package dev.cclash.android.vpn

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.ConnectivityManager
import android.net.InetAddresses
import android.net.Network
import android.net.VpnService
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.HandlerThread
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.ParcelFileDescriptor
import android.os.RemoteException
import android.system.OsConstants
import android.util.Log
import androidx.core.app.NotificationCompat
import dev.cclash.android.MainActivity
import dev.cclash.android.R
import dev.cclash.android.widget.CClashWidgetProvider
import java.io.File
import java.io.IOException
import java.io.FileOutputStream
import java.net.InetSocketAddress
import java.util.concurrent.atomic.AtomicBoolean

class CClashVpnService : VpnService(), VpnHostCallbacks {
    companion object {
        private const val TAG = "CClashVpnService"
        private const val CHANNEL_ID = "cclash_vpn_channel"
        private const val NOTIFICATION_ID = 1001

        const val ACTION_START = "dev.cclash.android.vpn.START"
        const val ACTION_STOP = "dev.cclash.android.vpn.STOP"
        const val ACTION_RESTORE = "dev.cclash.android.vpn.RESTORE"
        const val ACTION_OPEN_NODES = "dev.cclash.android.vpn.OPEN_NODES"

        const val EXTRA_YAML_PATH = "yaml_path"
        const val KEY_REQUEST_ID = "request_id"
        const val KEY_REVISION = "revision"
        const val KEY_ERROR = "error"
        const val KEY_CONFIG_BINDER = "config_binder"
        const val KEY_OWNER = "owner"
        const val KEY_REVISION_FILE = "revision_file"
        const val EXTRA_CONTROLLER_ADDR = "controller_addr"
        const val EXTRA_SECRET = "secret"
        const val EXTRA_SCOPE_MODE = "scope_mode"
        const val EXTRA_PACKAGES_CSV = "packages_csv"
        const val EXTRA_IPV6_ENABLED = "ipv6_enabled"
        const val EXTRA_TUN_MTU = "tun_mtu"
        const val EXTRA_RECONNECT = "reconnect"
        const val EXTRA_TAB = "extra_tab"

        // IPC message types (:app <-> :vpn)
        const val MSG_REGISTER_CLIENT = 1
        const val MSG_UNREGISTER_CLIENT = 2
        const val MSG_UPDATE_NOTIFICATION = 4
        const val MSG_STATE_CHANGED = 10
        const val MSG_LOG_LINE = 11

        const val KEY_RUNNING = "running"
        const val KEY_CONTROLLER_ADDR = "controller_addr"
        const val KEY_SECRET = "secret"
        const val KEY_VERSION = "version"
        const val KEY_LOG_LEVEL = "log_level"
        const val KEY_LOG_MSG = "log_msg"
        const val KEY_DOWN_BPS = "down_bps"
        const val KEY_UP_BPS = "up_bps"
        const val KEY_CONN_COUNT = "conn_count"
        const val KEY_ACTIVE_NODE = "active_node"
        const val KEY_NODE_DELAY_MS = "node_delay_ms"

        // One queue also orders teardown against a new VpnService in this process.
        private val worker by lazy { Handler(HandlerThread("vpn").apply { start() }.looper) }

        fun hasSavedTunnelConfig(context: Context) = TunnelConfig.exists(context)

        // The tile and widget run in :vpn and observe only confirmed service state.
        fun requestToggle(context: Context): Boolean {
            val intent = Intent(context, CClashVpnService::class.java)
            if (runningInProcess) {
                context.startService(intent.setAction(ACTION_STOP))
            } else {
                if (VpnService.prepare(context) != null || !hasSavedTunnelConfig(context)) return false
                context.startForegroundService(intent.setAction(ACTION_RESTORE))
            }
            return true
        }

        @Volatile
        var runningInProcess: Boolean = false
            private set

        @Volatile
        var activeNodeInProcess: String = ""
            private set

        @Volatile
        var nodeDelayMs: Int = 0
            private set

        private fun formatSpeed(bps: Long): String {
            val v = bps.coerceAtLeast(0L).toDouble()
            return when {
                v >= 1024.0 * 1024.0 * 1024.0 -> String.format("%.1f GB/s", v / (1024.0 * 1024.0 * 1024.0))
                v >= 1024.0 * 1024.0 -> String.format("%.1f MB/s", v / (1024.0 * 1024.0))
                v >= 1024.0 -> String.format("%.1f KB/s", v / 1024.0)
                else -> "${bps.coerceAtLeast(0L)} B/s"
            }
        }
    }

    private class InterfacePlan(val builder: Builder, val routes: TunnelRoutes)
    private class Device(val descriptor: ParcelFileDescriptor, val routes: TunnelRoutes, val managedDns: Boolean)

    private val main = Handler(Looper.getMainLooper())
    @Volatile private var destroyed = false
    @Volatile private var revoked = false
    private var device: Device? = null
    private var active: TunnelConfig? = null
    private var revision = 0L
    private var networkCallback: ConnectivityManager.NetworkCallback? = null
    private val clients = mutableMapOf<Messenger, IBinder.DeathRecipient>()
    private class Publication(val owner: Messenger, val file: String, val replacing: Boolean)
    private var publication: Publication? = null
    private val ownerLookupDenied = AtomicBoolean(false)
    private var currentVersion = ""
    private var lastStartId = 0

    private val configBinder = object : IVpnConfig.Stub() {
        override fun reconfigure(options: Bundle, yaml: ParcelFileDescriptor) {
            worker.post {
                if (destroyed) {
                    yaml.close()
                    return@post
                }
                process(options.getString(KEY_REQUEST_ID)) {
                    val content = ParcelFileDescriptor.AutoCloseInputStream(yaml).bufferedReader().use { input ->
                        val session = active ?: return@process "VPN 未运行"
                        if (options.getString(EXTRA_SECRET) != session.secret ||
                            options.getString(EXTRA_CONTROLLER_ADDR) != session.controllerAddr
                        ) return@process "VPN 会话已变更"
                        input.readText()
                    }
                    applyCandidate(options, TunnelConfig.from(options, content))
                }
            }
        }
    }

    private val incomingMessenger = Messenger(object : Handler(worker.looper) {
        override fun handleMessage(msg: Message) {
            if (destroyed) return
            when (msg.what) {
                MSG_REGISTER_CLIENT -> {
                    msg.replyTo?.let {
                        registerClient(it, msg.data.getString(KEY_REQUEST_ID))
                    }
                }
                MSG_UNREGISTER_CLIENT -> {
                    msg.replyTo?.let(::releaseClient)
                }
                MSG_UPDATE_NOTIFICATION -> {
                    val b = msg.data
                    if (runningInProcess && b.getString(KEY_SECRET) == active?.secret) {
                        val downBps = b.getLong(KEY_DOWN_BPS, 0L)
                        val upBps = b.getLong(KEY_UP_BPS, 0L)
                        val connCount = b.getInt(KEY_CONN_COUNT, 0).coerceAtLeast(0)
                        val node = b.getString(KEY_ACTIVE_NODE).orEmpty().trim()
                        val delay = b.getInt(KEY_NODE_DELAY_MS)
                        if (node != activeNodeInProcess || delay != nodeDelayMs) {
                            activeNodeInProcess = node
                            nodeDelayMs = delay
                            syncSystemSurfaces()
                        }
                        val title = if (activeNodeInProcess.isNotEmpty()) {
                            "${getString(R.string.vpn_running_title)} · $activeNodeInProcess"
                        } else {
                            getString(R.string.vpn_running_title)
                        }
                        val subtitle = "↓ ${formatSpeed(downBps)} ↑ ${formatSpeed(upBps)} · $connCount 连接"
                        updateNotification(subtitle, title)
                    }
                }
                else -> super.handleMessage(msg)
            }
        }
    })

    private fun registerClient(client: Messenger, requestId: String?) {
        if (client !in clients) {
            val death = IBinder.DeathRecipient { worker.post { releaseClient(client) } }
            try {
                client.binder.linkToDeath(death, 0)
            } catch (_: RemoteException) {
                return
            }
            clients[client] = death
        }
        sendStateToClient(client, requestId)
    }

    private fun applyCandidate(options: Bundle, config: TunnelConfig): String {
        val owner = options.getBinder(KEY_OWNER)?.let { Messenger(it) } ?: return "VPN 请求缺少客户端"
        val name = options.getString(KEY_REVISION_FILE) ?: return "VPN 请求缺少配置版本"
        if (owner !in clients || !owner.binder.isBinderAlive) return "VPN 客户端已退出"
        val replacing = active != null
        val error = configure(config, options.getBoolean(EXTRA_RECONNECT))
        if (error.isEmpty()) publication = Publication(owner, name, replacing)
        return error
    }

    // Binder death and normal Activity teardown are serialized with service
    // commands. Never restore an older shortcut over a failed first start.
    private fun releaseClient(client: Messenger) {
        val death = clients.remove(client) ?: return
        client.binder.unlinkToDeath(death, 0)
        if (destroyed || revoked) return
        val last = publication?.takeIf { it.owner == client } ?: return
        publication = null
        val running = active ?: return
        val committed = try {
            TunnelConfig.recover(this, last.file, running, last.replacing)
        } catch (e: IOException) {
            Log.w(TAG, "Unable to read committed VPN revision", e)
            null
        }
        if (committed == running) return
        val error = if (committed == null) "VPN 配置未提交" else configure(committed)
        if (error.isNotEmpty()) stopTunnel()
        finishCommand(null, error)
    }

    override fun onBind(intent: Intent?): IBinder? {
        if (intent?.action == SERVICE_INTERFACE) {
            return super.onBind(intent)
        }
        return incomingMessenger.binder
    }

    override fun onCreate() {
        super.onCreate()
        ensureNotificationChannel()
        if (MihomoBridge.loaded) currentVersion = MihomoBridge.nativeVersion()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val action = intent?.action
        if (action != ACTION_STOP) {
            val notification = buildNotification(if (runningInProcess) "正在应用配置" else "正在启动隧道")
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
            } else {
                startForeground(NOTIFICATION_ID, notification)
            }
        }
        worker.post {
            if (destroyed) return@post
            lastStartId = startId
            val redelivered = action == ACTION_START &&
                (flags and (START_FLAG_REDELIVERY or START_FLAG_RETRY)) != 0
            process(if (redelivered) null else intent?.getStringExtra(KEY_REQUEST_ID)) {
                when (action) {
                    ACTION_START -> when {
                        active != null -> "VPN 会话已变更"
                        redelivered -> configure(TunnelConfig.restore(this, intent?.getStringExtra(KEY_REVISION_FILE).orEmpty()))
                        else -> {
                            val options = intent?.extras ?: return@process "VPN 请求缺少配置"
                            applyCandidate(options, TunnelConfig.start(this, intent))
                        }
                    }
                    ACTION_STOP -> {
                        val expected = intent?.getStringExtra(EXTRA_SECRET)
                        if (expected != null && active != null && expected != active?.secret) {
                            return@process "VPN 会话已变更"
                        }
                        stopTunnel()
                        ""
                    }
                    ACTION_RESTORE, SERVICE_INTERFACE, null ->
                        if (active == null) configure(TunnelConfig.restore(this)) else ""
                    else -> "无法识别的 VPN 请求"
                }
            }
        }
        // A null sticky restart could otherwise start an unrelated, older
        // subscription if this service died before the first publication.
        return when (action) {
            ACTION_START -> START_REDELIVER_INTENT
            ACTION_STOP -> START_NOT_STICKY
            else -> START_STICKY
        }
    }

    override fun onRevoke() {
        revoked = true
        worker.post {
            if (destroyed) return@post
            stopTunnel()
            revoked = false
            finishCommand(null, "")
        }
    }

    override fun onDestroy() {
        destroyed = true
        worker.post {
            if (active != null) {
                stopTunnel()
                broadcastState(null, "")
            }
            for ((client, death) in clients) client.binder.unlinkToDeath(death, 0)
            clients.clear()
        }
        super.onDestroy()
    }

    private fun process(requestId: String?, command: () -> String) {
        val error = try {
            command()
        } catch (e: IOException) {
            "读取 VPN 配置失败：${e.message}"
        }
        finishCommand(requestId, error)
    }

    private fun finishCommand(requestId: String?, error: String) {
        if (active == null) {
            MihomoBridge.setCallbacks(null)
            val completed = lastStartId
            main.post {
                if (!destroyed && stopSelfResult(completed)) stopForeground(STOP_FOREGROUND_REMOVE)
            }
        } else if (error.isNotEmpty()) {
            updateNotification("正在运行")
        }
        if (requestId == null && error.isNotEmpty()) broadcastLog("error", error)
        broadcastState(requestId, error)
    }

    private fun ensureGeodataExtracted(): File {
        val geodataDir = File(filesDir, "geodata").apply { mkdirs() }
        val assetsToCopy = listOf("geoip.metadb", "geosite.dat")
        for (name in assetsToCopy) {
            val dst = File(geodataDir, name)
            if (dst.exists() && dst.length() > 0L) continue
            try {
                assets.open("core/$name").use { input ->
                    FileOutputStream(dst).use { output ->
                        input.copyTo(output, 32 * 1024)
                    }
                }
            } catch (t: Throwable) {
                Log.w(TAG, "Optional geodata asset core/$name not extracted: ${t.message}")
            }
        }
        return geodataDir
    }

    private fun configure(config: TunnelConfig, forceReconnect: Boolean = false): String {
        if (!MihomoBridge.loaded) return "未检测到 libmihomo_vpn.so 内核动态库"
        val previous = active
        val original = device
        val plan = try {
            buildInterface(config.routes)
        } catch (e: Exception) {
            return "无法配置 VPN：${e.message}"
        }
        if (!forceReconnect && previous == config && plan.routes == original?.routes) return ""

        val home = ensureGeodataExtracted().absolutePath
        MihomoBridge.setCallbacks(this)
        fun prepare(candidate: TunnelConfig) = MihomoBridge.nativePrepare(
            home, candidate.yaml, candidate.controllerAddr, candidate.secret
        )

        val parsed = prepare(config)
        if (parsed.isNotEmpty()) return parsed
        val error = applyPrepared(plan, forceReconnect)
        if (destroyed || revoked) {
            stopTunnel()
            return "VPN 已断开"
        }
        if (error.isNotEmpty()) {
            if (previous != null) {
                val switched = device !== original
                if (!switched && previous.yaml == config.yaml) return error
                // Before establish the old fd still receives packets. After it,
                // Android requires a fresh interface even to restore the old routes.
                val restored = try {
                    val restorePlan = if (switched) buildInterface(previous.routes) else null
                    prepare(previous).ifEmpty { applyPrepared(restorePlan, switched) }
                } catch (e: Exception) {
                    e.toString()
                }
                if (restored.isEmpty()) return "$error，已恢复原配置"
                stopTunnel()
                return "$error，恢复失败：$restored"
            }
            stopTunnel()
            return error
        }

        // A late update in the same session must be observable without
        // treating its expired request ID as a successful acknowledgement.
        if (previous != config) ++revision
        active = config
        runningInProcess = true
        if (previous == null) {
            activeNodeInProcess = ""
            nodeDelayMs = 0
            registerNetworkCallback()
            updateNotification("↓ 0 B/s ↑ 0 B/s · 0 连接")
        }
        broadcastLog("info", if (device !== original) "VPN 已连接，MTU ${plan.routes.mtu}" else "已重载运行配置")
        return ""
    }

    private fun applyPrepared(plan: InterfacePlan?, forceReconnect: Boolean): String {
        val error = MihomoBridge.nativeApplyPrepared()
        if (error.isNotEmpty()) return error
        if (destroyed || revoked) return "VPN 已断开"
        val previous = device
        if (plan == null) return MihomoBridge.nativeAttach(previous!!.descriptor.fd, false)
        val managedDns = MihomoBridge.nativeUsesDns()
        if (!forceReconnect && previous != null &&
            previous.routes == plan.routes && previous.managedDns == managedDns
        ) return MihomoBridge.nativeAttach(previous.descriptor.fd, false)

        // Omitting addDnsServer selects Android's default network DNS. Sending
        // to the TUN peer with Mihomo DNS disabled would return SERVFAIL.
        val descriptor = try {
            if (managedDns) plan.builder.addDnsServer("198.18.0.2")
            plan.builder.establish() ?: return "未授予 VPN 权限"
        } catch (e: Exception) {
            return "无法建立 VPN：${e.message}"
        }
        device = Device(descriptor, plan.routes, managedDns)
        val result = MihomoBridge.nativeAttach(descriptor.fd, true)
        runCatching { previous?.descriptor?.close() }
        return result
    }

    private fun buildInterface(routes: TunnelRoutes): InterfacePlan {
        val builder = Builder()
            .setSession("cclash")
            .addAddress("198.18.0.1", 30)
            .addRoute("0.0.0.0", 0)
            .setMtu(routes.mtu)
            .setMetered(false)
        if (routes.ipv6Enabled) {
            builder.addAddress("fdfe:dcba:9876::1", 126)
            builder.addRoute("::", 0)
        }

        val scope = routes.scopeMode
        if (scope != 1) builder.addDisallowedApplication(packageName)
        val installed = mutableSetOf<String>()
        if (scope != 0) for (pkg in routes.packages) {
            if (pkg == packageName) continue
            try {
                if (scope == 1) builder.addAllowedApplication(pkg)
                else builder.addDisallowedApplication(pkg)
                installed.add(pkg)
            } catch (_: android.content.pm.PackageManager.NameNotFoundException) {
                // A selected package may have been uninstalled.
            }
        }
        if (scope == 1 && installed.isEmpty()) {
            throw IllegalArgumentException("请选择已安装的代理应用")
        }
        val mode = if (installed.isEmpty()) 0 else scope
        return InterfacePlan(builder, routes.copy(scopeMode = mode, packages = installed))
    }

    private fun stopTunnel() {
        unregisterNetworkCallback()
        if (MihomoBridge.loaded) MihomoBridge.nativeStop()
        MihomoBridge.setCallbacks(null)
        runCatching { device?.descriptor?.close() }
        device = null
        active = null
        publication = null
        revision = 0L
        runningInProcess = false
        activeNodeInProcess = ""
        nodeDelayMs = 0
    }

    private fun registerNetworkCallback() {
        val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return
        // This application is excluded from its own VPN, so its default network
        // follows the underlying route. Ignore the initial availability callback.
        val cb = object : ConnectivityManager.NetworkCallback() {
            private var previous: Network? = null

            override fun onAvailable(network: Network) {
                val old = previous
                previous = network
                if (old != null && old != network && networkCallback === this) {
                    MihomoBridge.nativeNotifyNetworkChanged()
                }
            }
        }
        networkCallback = cb
        cm.registerDefaultNetworkCallback(cb, worker)
    }

    private fun unregisterNetworkCallback() {
        val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return
        val callback = networkCallback ?: return
        networkCallback = null
        cm.unregisterNetworkCallback(callback)
    }

    // VpnHostCallbacks implementation
    override fun protectFd(fd: Int): Boolean = protect(fd)

    override fun resolveProcessName(
        protocol: Int,
        srcIp: String,
        srcPort: Int,
        dstIp: String,
        dstPort: Int
    ): String {
        if (!InetAddresses.isNumericAddress(srcIp) || !InetAddresses.isNumericAddress(dstIp)) return ""
        return try {
            val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return ""
            val proto = if (protocol == 17) OsConstants.IPPROTO_UDP else OsConstants.IPPROTO_TCP
            val uid = cm.getConnectionOwnerUid(
                proto,
                InetSocketAddress(InetAddresses.parseNumericAddress(srcIp), srcPort),
                InetSocketAddress(InetAddresses.parseNumericAddress(dstIp), dstPort)
            )
            if (uid <= 0) return ""
            packageManager.getPackagesForUid(uid)?.firstOrNull()
                ?: packageManager.getNameForUid(uid).orEmpty()
        } catch (e: SecurityException) {
            if (ownerLookupDenied.compareAndSet(false, true)) {
                Log.w(TAG, "Connection owner lookup denied", e)
            }
            ""
        } catch (_: IllegalArgumentException) {
            ""
        }
    }

    override fun onLog(level: String, message: String) {
        worker.post { broadcastLog(level, message) }
    }

    private fun sendStateToClient(client: Messenger, requestId: String? = null, error: String = "") {
        val session = active
        val msg = Message.obtain(null, MSG_STATE_CHANGED).apply {
            replyTo = incomingMessenger
            data = Bundle().apply {
                putString(KEY_REQUEST_ID, requestId)
                putString(KEY_ERROR, error)
                putBoolean(KEY_RUNNING, session != null)
                if (session != null) {
                    putBinder(KEY_CONFIG_BINDER, configBinder)
                    putLong(KEY_REVISION, revision)
                    putString(KEY_CONTROLLER_ADDR, session.controllerAddr)
                    putString(KEY_SECRET, session.secret)
                    putString(KEY_VERSION, currentVersion)
                }
            }
        }
        try {
            client.send(msg)
        } catch (e: RemoteException) {
            Log.w(TAG, "Unable to deliver VPN state", e)
        }
    }

    private fun syncSystemSurfaces() {
        CClashTileService.requestTileSync(this)
        CClashWidgetProvider.syncFromVpnService(this)
    }

    private fun broadcastState(requestId: String?, error: String) {
        for (client in clients.keys) {
            sendStateToClient(client, requestId, error)
        }
        syncSystemSurfaces()
    }

    private fun broadcastLog(level: String, message: String) {
        when (level.lowercase()) {
            "error" -> Log.e(TAG, message)
            "warning", "warn" -> Log.w(TAG, message)
            else -> Log.i(TAG, message)
        }
        val msg = Message.obtain(null, MSG_LOG_LINE).apply {
            replyTo = incomingMessenger
            data = Bundle().apply {
                putString(KEY_LOG_LEVEL, level)
                putString(KEY_LOG_MSG, message)
            }
        }
        for (client in clients.keys) {
            try {
                client.send(Message.obtain(msg))
            } catch (_: RemoteException) {
                // Binder death handles client removal on the service worker.
            }
        }
    }

    private fun ensureNotificationChannel() {
        val nm = getSystemService(NotificationManager::class.java) ?: return
        if (nm.getNotificationChannel(CHANNEL_ID) == null) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                getString(R.string.vpn_channel_name),
                NotificationManager.IMPORTANCE_LOW
            ).apply {
                setShowBadge(false)
            }
            nm.createNotificationChannel(ch)
        }
    }

    private fun buildNotification(
        subtitle: String,
        title: String = getString(R.string.vpn_running_title)
    ): Notification {
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java).apply {
                addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP)
            },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val stopIntent = PendingIntent.getService(
            this,
            1,
            Intent(this, CClashVpnService::class.java).apply { action = ACTION_STOP },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val nodesIntent = PendingIntent.getActivity(
            this,
            2,
            Intent(this, MainActivity::class.java).apply {
                action = ACTION_OPEN_NODES
                putExtra(EXTRA_TAB, "nodes")
                addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP)
            },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_qs_cat)
            .setContentTitle(title)
            .setContentText(subtitle)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(openIntent)
            .addAction(0, getString(R.string.vpn_action_pause), stopIntent)
            .addAction(0, "切换节点", nodesIntent)
            .setCategory(NotificationCompat.CATEGORY_SERVICE)
            .build()
    }

    private fun updateNotification(
        subtitle: String,
        title: String = getString(R.string.vpn_running_title)
    ) {
        val nm = getSystemService(NotificationManager::class.java) ?: return
        nm.notify(NOTIFICATION_ID, buildNotification(subtitle, title))
    }
}
