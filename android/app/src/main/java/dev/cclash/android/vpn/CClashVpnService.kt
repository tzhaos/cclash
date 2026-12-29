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
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.VpnService
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.ParcelFileDescriptor
import android.system.OsConstants
import android.util.Log
import androidx.core.app.NotificationCompat
import dev.cclash.android.MainActivity
import dev.cclash.android.R
import dev.cclash.android.widget.CClashWidgetProvider
import java.io.File
import java.io.IOException
import java.io.FileInputStream
import java.io.FileOutputStream
import java.net.InetSocketAddress
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.Properties
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean

class CClashVpnService : VpnService(), VpnHostCallbacks {
    companion object {
        private const val TAG = "CClashVpnService"
        private const val CHANNEL_ID = "cclash_vpn_channel"
        private const val NOTIFICATION_ID = 1001

        const val ACTION_START = "dev.cclash.android.vpn.START"
        const val ACTION_STOP = "dev.cclash.android.vpn.STOP"
        const val ACTION_RELOAD = "dev.cclash.android.vpn.RELOAD"
        const val ACTION_TOGGLE = "dev.cclash.android.vpn.TOGGLE"
        const val ACTION_OPEN_NODES = "dev.cclash.android.vpn.OPEN_NODES"

        const val EXTRA_YAML_PATH = "yaml_path"
        const val EXTRA_CONTROLLER_ADDR = "controller_addr"
        const val EXTRA_SECRET = "secret"
        const val EXTRA_SCOPE_MODE = "scope_mode"
        const val EXTRA_PACKAGES_CSV = "packages_csv"
        const val EXTRA_IPV6_ENABLED = "ipv6_enabled"
        const val EXTRA_TUN_MTU = "tun_mtu"
        const val EXTRA_ACTIVE_NODE = "active_node"
        const val EXTRA_TAB = "extra_tab"

        // IPC message types (:app <-> :vpn)
        const val MSG_REGISTER_CLIENT = 1
        const val MSG_UNREGISTER_CLIENT = 2
        const val MSG_QUERY_STATE = 3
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

        private const val LAST_PARAMS_FILE = "vpn_last_params.properties"
        private const val FALLBACK_RUNTIME_YAML = "runtime.yaml"
        private const val DEFAULT_CONTROLLER_ADDR = "127.0.0.1:9090"

        private const val PROP_YAML_PATH = "yaml_path"
        private const val PROP_CONTROLLER_ADDR = "controller_addr"
        private const val PROP_SECRET = "secret"
        private const val PROP_SCOPE_MODE = "scope_mode"
        private const val PROP_PACKAGES_CSV = "packages_csv"
        private const val PROP_IPV6_ENABLED = "ipv6_enabled"
        private const val PROP_TUN_MTU = "tun_mtu"
        private const val PROP_ACTIVE_NODE = "active_node"

        data class LastTunnelParams(
            val yamlPath: String,
            val controllerAddr: String,
            val secret: String,
            val scopeMode: Int,
            val packagesCsv: String,
            val ipv6Enabled: Boolean = false,
            val tunMtu: Int = 9000,
            val activeNode: String = ""
        )

        fun loadLastTunnelParams(context: Context): LastTunnelParams? {
            val propsFile = File(context.filesDir, LAST_PARAMS_FILE)
            if (propsFile.isFile) {
                val props = Properties()
                val loaded = runCatching {
                    FileInputStream(propsFile).use { props.load(it) }
                }.isSuccess
                if (loaded) {
                    val yamlPath = props.getProperty(PROP_YAML_PATH).orEmpty().trim()
                    if (yamlPath.isNotEmpty() && File(yamlPath).isFile) {
                        val controllerAddr = props.getProperty(PROP_CONTROLLER_ADDR)
                            ?.trim()
                            ?.ifEmpty { null }
                            ?: props.getProperty("ctrl_addr").orEmpty().trim()
                        val secret = props.getProperty(PROP_SECRET).orEmpty()
                        val scopeMode = props.getProperty(PROP_SCOPE_MODE)?.trim()?.toIntOrNull() ?: 0
                        val packagesCsv = props.getProperty(PROP_PACKAGES_CSV).orEmpty()
                        val ipv6Enabled = props.getProperty(PROP_IPV6_ENABLED)?.trim()?.toBoolean() ?: false
                        val tunMtu = (props.getProperty(PROP_TUN_MTU)?.trim()?.toIntOrNull() ?: 9000).coerceIn(1280, 9000)
                        val activeNode = props.getProperty(PROP_ACTIVE_NODE).orEmpty().trim()
                        return LastTunnelParams(yamlPath, controllerAddr, secret, scopeMode, packagesCsv, ipv6Enabled, tunMtu, activeNode)
                    }
                }
            }
            val fallbackYaml = File(context.filesDir, FALLBACK_RUNTIME_YAML)
            if (fallbackYaml.isFile) {
                return LastTunnelParams(fallbackYaml.absolutePath, DEFAULT_CONTROLLER_ADDR, "", 0, "", false, 9000, "")
            }
            return null
        }

        fun hasSavedTunnelConfig(context: Context): Boolean = loadLastTunnelParams(context) != null

        @Volatile
        var runningInProcess: Boolean = false
            private set

        @Volatile
        var activeNodeInProcess: String = ""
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

    private var tunInterface: ParcelFileDescriptor? = null
    private var networkCallback: ConnectivityManager.NetworkCallback? = null
    private val isActive = AtomicBoolean(false)
    private val clients = ConcurrentHashMap.newKeySet<Messenger>()
    private val ownerLookupDenied = AtomicBoolean(false)

    @Volatile
    private var currentControllerAddr: String = ""

    @Volatile
    private var currentSecret: String = ""

    @Volatile
    private var currentVersion: String = "Mihomo v1.19.36"

    @Volatile
    private var lastError: String = ""

    private val incomingMessenger = Messenger(object : Handler(Looper.getMainLooper()) {
        override fun handleMessage(msg: Message) {
            when (msg.what) {
                MSG_REGISTER_CLIENT -> {
                    msg.replyTo?.let {
                        clients.add(it)
                        sendStateToClient(it, replayError = true)
                    }
                }
                MSG_UNREGISTER_CLIENT -> {
                    msg.replyTo?.let { clients.remove(it) }
                }
                MSG_QUERY_STATE -> {
                    msg.replyTo?.let { sendStateToClient(it) }
                }
                MSG_UPDATE_NOTIFICATION -> {
                    if (isActive.get()) {
                        val b = msg.data
                        val downBps = b.getLong(KEY_DOWN_BPS, 0L)
                        val upBps = b.getLong(KEY_UP_BPS, 0L)
                        val connCount = b.getInt(KEY_CONN_COUNT, 0).coerceAtLeast(0)
                        val node = b.getString(KEY_ACTIVE_NODE).orEmpty().trim()
                        if (node.isNotEmpty() && node != activeNodeInProcess) {
                            activeNodeInProcess = node
                            CClashTileService.requestTileSync(this@CClashVpnService)
                            CClashWidgetProvider.syncFromVpnService(this@CClashVpnService, true, node)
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

    override fun onBind(intent: Intent?): IBinder? {
        if (intent?.action == SERVICE_INTERFACE) {
            return super.onBind(intent)
        }
        return incomingMessenger.binder
    }

    override fun onCreate() {
        super.onCreate()
        ensureNotificationChannel()
        if (MihomoBridge.loaded) {
            currentVersion = runCatching { MihomoBridge.nativeVersion() }.getOrDefault(currentVersion)
        }
        Log.i(TAG, "CClashVpnService onCreate (:vpn) version=$currentVersion loaded=${MihomoBridge.loaded}")
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> {
                val yamlPath = intent.getStringExtra(EXTRA_YAML_PATH).orEmpty()
                val controllerAddr = intent.getStringExtra(EXTRA_CONTROLLER_ADDR).orEmpty()
                val secret = intent.getStringExtra(EXTRA_SECRET).orEmpty()
                val scopeMode = intent.getIntExtra(EXTRA_SCOPE_MODE, 0)
                val packagesCsv = intent.getStringExtra(EXTRA_PACKAGES_CSV).orEmpty()
                val ipv6Enabled = intent.getBooleanExtra(EXTRA_IPV6_ENABLED, false)
                val tunMtu = intent.getIntExtra(EXTRA_TUN_MTU, 9000).coerceIn(1280, 9000)
                val activeNode = intent.getStringExtra(EXTRA_ACTIVE_NODE).orEmpty().trim()
                startTunnel(yamlPath, controllerAddr, secret, scopeMode, packagesCsv, ipv6Enabled, tunMtu, activeNode)
            }
            ACTION_RELOAD -> {
                val yamlPath = intent.getStringExtra(EXTRA_YAML_PATH).orEmpty()
                reloadTunnel(yamlPath)
            }
            ACTION_STOP -> {
                stopTunnel()
                stopSelf()
            }
            ACTION_TOGGLE -> {
                if (isActive.get()) {
                    stopTunnel()
                    stopSelf()
                } else {
                    val saved = loadLastTunnelParams(this)
                    if (saved != null) {
                        val controllerAddr = saved.controllerAddr.ifEmpty { currentControllerAddr.ifEmpty { DEFAULT_CONTROLLER_ADDR } }
                        val secret = saved.secret.ifEmpty { currentSecret }
                        Log.i(
                            TAG,
                            "ACTION_TOGGLE starting tunnel from persisted params: yaml=${saved.yamlPath} ctrl=$controllerAddr scope=${saved.scopeMode} ipv6=${saved.ipv6Enabled} mtu=${saved.tunMtu}"
                        )
                        startTunnel(
                            saved.yamlPath,
                            controllerAddr,
                            secret,
                            saved.scopeMode,
                            saved.packagesCsv,
                            saved.ipv6Enabled,
                            saved.tunMtu,
                            saved.activeNode
                        )
                    } else {
                        val notif = buildNotification("请先在应用中启动一次隧道")
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                            startForeground(NOTIFICATION_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
                        } else {
                            startForeground(NOTIFICATION_ID, notif)
                        }
                        Log.w(TAG, "ACTION_TOGGLE aborted: no persisted vpn_last_params.properties or runtime.yaml")
                        broadcastLog("warning", "未找到上次运行配置，请先在应用内启动隧道")
                        stopForeground(STOP_FOREGROUND_REMOVE)
                        CClashTileService.requestTileSync(this)
                        runCatching {
                            val launch = Intent(this, MainActivity::class.java).apply {
                                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                            }
                            startActivity(launch)
                        }
                        stopSelf()
                    }
                }
            }
        }
        return START_STICKY
    }

    override fun onRevoke() {
        stopTunnel()
        super.onRevoke()
    }

    override fun onDestroy() {
        stopTunnel()
        super.onDestroy()
    }

    private fun ensureGeodataExtracted(): File {
        val geodataDir = File(filesDir, "geodata").apply { mkdirs() }
        val assetsToCopy = listOf("geoip.metadb", "geosite.dat", "country.mmdb")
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

    private fun startTunnel(
        yamlPath: String,
        controllerAddr: String,
        secret: String,
        scopeMode: Int,
        packagesCsv: String,
        ipv6Enabled: Boolean = false,
        tunMtu: Int = 9000,
        activeNode: String = ""
    ) {
        lastError = ""
        stopTunnelInternal(broadcast = false)

        val notif = buildNotification("正在启动隧道...")
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            startForeground(NOTIFICATION_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        } else {
            startForeground(NOTIFICATION_ID, notif)
        }

        val homeDir = ensureGeodataExtracted()
        val yamlContent = try {
            File(yamlPath).readText(Charsets.UTF_8)
        } catch (t: Throwable) {
            lastError = "无法读取运行配置: ${t.message}"
            broadcastLog("error", lastError)
            stopTunnelInternal(broadcast = true)
            stopSelf()
            return
        }

        val effectiveMtu = tunMtu.coerceIn(1280, 9000)
        val builder = Builder()
            .setSession("cclash")
            .addAddress("198.18.0.1", 30)
            .addRoute("0.0.0.0", 0)
            .addDnsServer("198.18.0.2")
            .setMtu(effectiveMtu)

        if (ipv6Enabled) {
            runCatching {
                builder.addAddress("fdfe:dcba:9876::1", 126)
                builder.addRoute("::", 0)
            }.onFailure {
                Log.w(TAG, "IPv6 TUN address/route setup warning: ${it.message}")
            }
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            builder.setMetered(false)
        }

        val pkgList = packagesCsv.split(',').map { it.trim() }.filter { it.isNotEmpty() }
        try {
            when (scopeMode) {
                1 -> {
                    for (pkg in pkgList) {
                        if (pkg != packageName) runCatching { builder.addAllowedApplication(pkg) }
                    }
                }
                2 -> {
                    runCatching { builder.addDisallowedApplication(packageName) }
                    for (pkg in pkgList) runCatching { builder.addDisallowedApplication(pkg) }
                }
                else -> runCatching { builder.addDisallowedApplication(packageName) }
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Per-app VPN filter warning: ${t.message}")
        }

        val pfd = builder.establish()
        if (pfd == null) {
            lastError = "VpnService.Builder.establish() 返回空句柄，请确认已授予 VPN 权限"
            broadcastLog("error", lastError)
            stopTunnelInternal(broadcast = true)
            stopSelf()
            return
        }
        tunInterface = pfd
        currentControllerAddr = controllerAddr
        currentSecret = secret

        if (MihomoBridge.loaded) {
            MihomoBridge.setCallbacks(this)
            val err = try {
                // sing-tun closes its fd. Keep the service's original open for reloads.
                val coreTunFd = ParcelFileDescriptor.dup(pfd.fileDescriptor).detachFd()
                MihomoBridge.nativeStart(homeDir.absolutePath, yamlContent, coreTunFd, controllerAddr, secret)
            } catch (e: IOException) {
                e.toString()
            }
            if (err.isNotEmpty()) {
                lastError = "Mihomo 内核启动失败: $err"
                broadcastLog("error", lastError)
                stopTunnelInternal(broadcast = true)
                stopSelf()
                return
            }
            broadcastLog(
                "info",
                "TUN ready 198.18.0.1/30 (MTU $effectiveMtu${if (ipv6Enabled) ", IPv6" else ""}) · $currentVersion"
            )
        } else {
            lastError = "未检测到 libmihomo_vpn.so 内核动态库"
            broadcastLog("error", lastError)
            stopTunnelInternal(broadcast = true)
            stopSelf()
            return
        }

        isActive.set(true)
        runningInProcess = true
        activeNodeInProcess = activeNode
        saveLastTunnelParams(yamlPath, controllerAddr, secret, scopeMode, packagesCsv, ipv6Enabled, effectiveMtu, activeNode)
        registerNetworkCallback()
        val initTitle = if (activeNode.isNotEmpty()) {
            "${getString(R.string.vpn_running_title)} · $activeNode"
        } else {
            getString(R.string.vpn_running_title)
        }
        updateNotification("↓ 0 B/s ↑ 0 B/s · 0 连接", initTitle)
        broadcastState()
        CClashTileService.requestTileSync(this)
        CClashWidgetProvider.syncFromVpnService(this, true, activeNode)
    }

    private fun saveLastTunnelParams(
        yamlPath: String,
        controllerAddr: String,
        secret: String,
        scopeMode: Int,
        packagesCsv: String,
        ipv6Enabled: Boolean,
        tunMtu: Int,
        activeNode: String
    ) {
        runCatching {
            val props = Properties().apply {
                setProperty(PROP_YAML_PATH, yamlPath)
                setProperty(PROP_CONTROLLER_ADDR, controllerAddr)
                setProperty(PROP_SECRET, secret)
                setProperty(PROP_SCOPE_MODE, scopeMode.toString())
                setProperty(PROP_PACKAGES_CSV, packagesCsv)
                setProperty(PROP_IPV6_ENABLED, ipv6Enabled.toString())
                setProperty(PROP_TUN_MTU, tunMtu.toString())
                setProperty(PROP_ACTIVE_NODE, activeNode)
            }
            val target = File(filesDir, LAST_PARAMS_FILE)
            val tmp = File(filesDir, "$LAST_PARAMS_FILE.tmp")
            FileOutputStream(tmp).use { out ->
                props.store(out, "cclash last tunnel parameters")
                out.fd.sync()
            }
            try {
                Files.move(
                    tmp.toPath(),
                    target.toPath(),
                    StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE
                )
            } catch (_: AtomicMoveNotSupportedException) {
                if (!tmp.renameTo(target)) {
                    Files.move(tmp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
                }
            }
            Log.i(TAG, "Persisted $LAST_PARAMS_FILE: yaml=$yamlPath ctrl=$controllerAddr scope=$scopeMode ipv6=$ipv6Enabled mtu=$tunMtu")
        }.onFailure {
            Log.w(TAG, "Failed to persist $LAST_PARAMS_FILE: ${it.message}")
        }
    }

    private fun reloadTunnel(yamlPath: String) {
        if (!isActive.get() || !MihomoBridge.loaded) return
        val pfd = tunInterface ?: return
        val yamlContent = runCatching { File(yamlPath).readText(Charsets.UTF_8) }.getOrNull() ?: return
        val homeDir = File(filesDir, "geodata").apply { mkdirs() }
        val testErr = MihomoBridge.nativeTestConfig(homeDir.absolutePath, yamlContent)
        if (testErr.isNotEmpty()) {
            Log.w(TAG, "Pre-flight nativeTestConfig failed; keeping active tunnel: $testErr")
            broadcastLog("error", "配置预检未通过，已保留原隧道: $testErr")
            return
        }
        val err = try {
            val coreTunFd = ParcelFileDescriptor.dup(pfd.fileDescriptor).detachFd()
            MihomoBridge.nativeReload(yamlContent, coreTunFd, currentControllerAddr, currentSecret)
        } catch (e: IOException) {
            e.toString()
        }
        if (err.isNotEmpty()) {
            broadcastLog("warning", "热重载失败: $err")
        } else {
            broadcastLog("info", "运行配置已热重载")
            broadcastState()
        }
    }

    private fun stopTunnel() {
        val lastNode = activeNodeInProcess.ifBlank { loadLastTunnelParams(this)?.activeNode.orEmpty() }
        stopTunnelInternal(broadcast = true)
        CClashTileService.requestTileSync(this)
        CClashWidgetProvider.syncFromVpnService(this, false, lastNode)
    }

    private fun stopTunnelInternal(broadcast: Boolean) {
        unregisterNetworkCallback()
        if (MihomoBridge.loaded && isActive.get()) {
            runCatching { MihomoBridge.nativeStop() }
        }
        MihomoBridge.setCallbacks(null)
        runCatching { tunInterface?.close() }
        tunInterface = null
        isActive.set(false)
        runningInProcess = false
        activeNodeInProcess = ""
        stopForeground(STOP_FOREGROUND_REMOVE)
        if (broadcast) {
            broadcastState()
        }
    }

    private fun registerNetworkCallback() {
        val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return
        val req = NetworkRequest.Builder()
            .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
            .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
            .build()
        val cb = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) {
                if (isActive.get() && MihomoBridge.loaded) {
                    runCatching { MihomoBridge.nativeNotifyNetworkChanged() }
                }
            }

            override fun onLost(network: Network) {
                if (isActive.get() && MihomoBridge.loaded) {
                    runCatching { MihomoBridge.nativeNotifyNetworkChanged() }
                }
            }
        }
        networkCallback = cb
        runCatching { cm.registerNetworkCallback(req, cb) }
    }

    private fun unregisterNetworkCallback() {
        val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return
        networkCallback?.let { runCatching { cm.unregisterNetworkCallback(it) } }
        networkCallback = null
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
        broadcastLog(level, message)
    }

    private fun sendStateToClient(client: Messenger, replayError: Boolean = false) {
        if (replayError && !isActive.get()) {
            val pendingErr = lastError
            if (pendingErr.isNotEmpty()) {
                lastError = ""
                val errMsg = Message.obtain(null, MSG_LOG_LINE).apply {
                    data = Bundle().apply {
                        putString(KEY_LOG_LEVEL, "error")
                        putString(KEY_LOG_MSG, pendingErr)
                    }
                }
                runCatching { client.send(errMsg) }
            }
        }
        val msg = Message.obtain(null, MSG_STATE_CHANGED).apply {
            data = Bundle().apply {
                putBoolean(KEY_RUNNING, isActive.get())
                putString(KEY_CONTROLLER_ADDR, currentControllerAddr)
                putString(KEY_SECRET, currentSecret)
                putString(KEY_VERSION, currentVersion)
            }
        }
        runCatching { client.send(msg) }.onFailure { clients.remove(client) }
    }

    private fun broadcastState() {
        for (client in clients) {
            sendStateToClient(client)
        }
    }

    private fun broadcastLog(level: String, message: String) {
        when (level.lowercase()) {
            "error" -> Log.e(TAG, message)
            "warning", "warn" -> Log.w(TAG, message)
            else -> Log.i(TAG, message)
        }
        val msg = Message.obtain(null, MSG_LOG_LINE).apply {
            data = Bundle().apply {
                putString(KEY_LOG_LEVEL, level)
                putString(KEY_LOG_MSG, message)
            }
        }
        for (client in clients) {
            runCatching { client.send(Message.obtain(msg)) }.onFailure { clients.remove(client) }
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
