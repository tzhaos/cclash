package dev.cclash.android.vpn

import android.app.Activity
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.net.VpnService
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.ParcelFileDescriptor
import android.os.RemoteException
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import dev.cclash.android.NativeBridge
import java.io.File
import java.util.UUID
import java.util.concurrent.CompletableFuture

// Only the native kernel worker waits for replies. Binding, authorization and
// service events run on the activity looper, which also cancels the wait on exit.
internal class VpnClient(
    private val activity: ComponentActivity,
    private val bridge: () -> NativeBridge,
    private val onLaunch: () -> Unit
) : ServiceConnection {
    private data class Session(val controller: String, val secret: String, val version: String, val revision: Long)
    private data class Reply(val error: String, val version: String = "")
    private enum class Stage { Binding, Authorizing, Delivered, Checking }
    private class Command(val expectedSecret: String?, val send: (String) -> Unit) {
        val id = UUID.randomUUID().toString()
        val result = CompletableFuture<Reply>()
        var stage = Stage.Binding
    }

    private val main = Handler(Looper.getMainLooper())
    @Volatile private var service: Messenger? = null
    @Volatile private var pending: Command? = null
    @Volatile private var published: Session? = null
    private var bound = false
    private var closed = false
    private var connecting = true
    private var registered = false
    private var config: IVpnConfig? = null
    private var observed: Session? = null
    private var permissionRequest: Intent? = null

    private val permission = activity.registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        val intent = permissionRequest ?: return@registerForActivityResult
        permissionRequest = null
        if (closed || intent.getStringExtra(CClashVpnService.KEY_REQUEST_ID) != pending?.id) {
            return@registerForActivityResult
        }
        if (result.resultCode == Activity.RESULT_OK) {
            dispatch { launch(intent) }
        } else {
            finish("未授予 VPN 权限，已取消启动")
        }
    }

    private val client = Messenger(object : Handler(Looper.getMainLooper()) {
        override fun handleMessage(msg: Message) {
            if (closed || msg.replyTo != service) return
            val b = msg.data
            when (msg.what) {
                CClashVpnService.MSG_STATE_CHANGED -> {
                    registered = true
                    config = IVpnConfig.Stub.asInterface(b.getBinder(CClashVpnService.KEY_CONFIG_BINDER))
                    observed = if (b.getBoolean(CClashVpnService.KEY_RUNNING)) Session(
                        b.getString(CClashVpnService.KEY_CONTROLLER_ADDR).orEmpty(),
                        b.getString(CClashVpnService.KEY_SECRET).orEmpty(),
                        b.getString(CClashVpnService.KEY_VERSION).orEmpty(),
                        b.getLong(CClashVpnService.KEY_REVISION)
                    ) else null
                    val command = pending
                    val id = b.getString(CClashVpnService.KEY_REQUEST_ID)
                    when {
                        command == null -> publishExternalState()
                        command.stage == Stage.Checking -> {
                            if (id == "check-${command.id}") finish("VPN 操作回执超时，已重新读取服务状态")
                        }
                        command.stage == Stage.Delivered && command.id == id -> {
                            val error = b.getString(CClashVpnService.KEY_ERROR).orEmpty()
                            finish(if (error.isEmpty() && observed?.secret != command.expectedSecret)
                                "VPN 会话已变更" else error)
                        }
                        else -> dispatchPending()
                    }
                }
                CClashVpnService.MSG_LOG_LINE -> if (NativeBridge.loaded) {
                    bridge().nativeOnVpnLog(
                        b.getString(CClashVpnService.KEY_LOG_LEVEL).orEmpty(),
                        b.getString(CClashVpnService.KEY_LOG_MSG).orEmpty()
                    )
                }
            }
        }
    })

    fun bind() {
        connecting = true
        bound = activity.bindService(Intent(activity, CClashVpnService::class.java), this, Context.BIND_AUTO_CREATE)
    }

    override fun onServiceConnected(name: ComponentName, binder: IBinder) {
        if (closed) return
        connecting = false
        registered = false
        config = null
        service = Messenger(binder)
        try {
            register()
        } catch (_: RemoteException) {
            onServiceDisconnected(name)
        }
    }

    private fun register(queryId: String? = null) {
        service!!.send(Message.obtain(null, CClashVpnService.MSG_REGISTER_CLIENT).apply {
            replyTo = client
            if (queryId != null) data = Bundle().apply { putString(CClashVpnService.KEY_REQUEST_ID, queryId) }
        })
    }

    override fun onServiceDisconnected(name: ComponentName) {
        if (closed) return
        connecting = false
        service = null
        registered = false
        config = null
        observed = null
        finish("VPN 服务连接中断")
    }

    override fun onBindingDied(name: ComponentName) {
        if (closed) return
        onServiceDisconnected(name)
        activity.unbindService(this)
        bind()
    }

    override fun onNullBinding(name: ComponentName) {
        if (closed) return
        onServiceDisconnected(name)
        activity.unbindService(this)
        bound = false
    }

    fun cancelCommands() {
        val command = synchronized(this) {
            closed = true
            pending.also { pending = null }
        }
        command?.result?.complete(Reply("窗口已关闭"))
        permissionRequest = null
        main.removeCallbacksAndMessages(null)
    }

    fun close() {
        try {
            service?.send(Message.obtain(null, CClashVpnService.MSG_UNREGISTER_CLIENT).apply { replyTo = client })
        } catch (_: RemoteException) {
            // The service process has already exited.
        }
        if (bound) activity.unbindService(this)
        service = null
        published = null
    }

    private fun publishExternalState() {
        val current = observed
        val previous = published
        if (previous == current || !NativeBridge.loaded) return
        published = current
        val session = current ?: previous ?: return
        bridge().nativeOnVpnStateChanged(current != null, session.controller, session.secret, session.version)
    }

    private fun finish(error: String) {
        val command = synchronized(this) { pending.also { pending = null } }
        // Successful commands are committed by the kernel worker. Only unsolicited
        // transitions (including losing a tunnel on failure) need a second event.
        if (error.isEmpty()) published = observed else publishExternalState()
        if (command != null) main.removeCallbacksAndMessages(command)
        command?.result?.complete(Reply(error, observed?.version.orEmpty()))
    }

    private fun submit(expectedSecret: String?, send: (String) -> Unit): Reply {
        val command = Command(expectedSecret, send)
        synchronized(this) {
            if (closed) return Reply("窗口已关闭")
            if (pending != null) return Reply("已有 VPN 请求正在处理")
            pending = command
            main.post { dispatchPending() }
            // A crashed service may never deliver the initial binding callback.
            main.postDelayed({
                if (pending === command && command.stage == Stage.Binding) finish("VPN 服务连接超时")
            }, command, 10_000L)
        }
        return command.result.join()
    }

    private fun dispatchPending() {
        val command = pending ?: return
        if (!bound || (!connecting && service == null)) return finish("VPN 服务未连接")
        if (command.stage != Stage.Binding) return
        if (!registered) {
            if (service != null) {
                try {
                    register()
                } catch (_: RemoteException) {
                    finish("VPN 服务未连接")
                }
            }
            return
        }
        dispatch { command.send(command.id) }
    }

    private fun dispatch(block: () -> Unit) {
        val command = pending ?: return
        try {
            block()
        } catch (e: Exception) {
            return finish("无法提交 VPN 请求：${e.message}")
        }
        if (pending !== command) return
        main.removeCallbacksAndMessages(command)
        if (permissionRequest?.getStringExtra(CClashVpnService.KEY_REQUEST_ID) == command.id) {
            command.stage = Stage.Authorizing
            return
        }

        command.stage = Stage.Delivered
        main.postDelayed({
            // Re-register in case the service dropped this client after a failed
            // reply. Query with a distinct ID and never replay a delivered action.
            command.stage = Stage.Checking
            registered = false
            try {
                register("check-${command.id}")
            } catch (_: RemoteException) {
                finish("VPN 操作回执超时，服务未连接")
                return@postDelayed
            }
            main.postDelayed({ finish("VPN 服务未响应，操作结果未知") }, command, 5_000L)
        }, command, 30_000L)
    }

    fun start(
        replacing: Boolean, forceReconnect: Boolean, yamlPath: String, controller: String,
        secret: String, scopeMode: Int, packagesCsv: String, ipv6Enabled: Boolean, tunMtu: Int
    ): Array<String> {
        val reply = submit(secret) { id ->
            val options = Bundle().apply {
                putString(CClashVpnService.KEY_REQUEST_ID, id)
                putBinder(CClashVpnService.KEY_OWNER, client.binder)
                putString(CClashVpnService.KEY_REVISION_FILE, File(yamlPath).name)
                putString(CClashVpnService.EXTRA_CONTROLLER_ADDR, controller)
                putString(CClashVpnService.EXTRA_SECRET, secret)
                putInt(CClashVpnService.EXTRA_SCOPE_MODE, scopeMode)
                putString(CClashVpnService.EXTRA_PACKAGES_CSV, packagesCsv)
                putBoolean(CClashVpnService.EXTRA_IPV6_ENABLED, ipv6Enabled)
                putInt(CClashVpnService.EXTRA_TUN_MTU, tunMtu)
                putBoolean(CClashVpnService.EXTRA_RECONNECT, forceReconnect)
            }
            if (replacing) {
                val binder = config ?: return@submit finish("VPN 未运行")
                ParcelFileDescriptor.open(File(yamlPath), ParcelFileDescriptor.MODE_READ_ONLY).use { fd ->
                    binder.reconfigure(options, fd)
                }
                return@submit
            }
            if (observed != null) return@submit finish("VPN 会话已变更")
            if (permissionRequest != null) return@submit finish("正在等待 VPN 授权")
            val intent = Intent(activity, CClashVpnService::class.java).apply {
                action = CClashVpnService.ACTION_START
                putExtras(options)
                putExtra(CClashVpnService.EXTRA_YAML_PATH, yamlPath)
            }
            val consent = VpnService.prepare(activity)
            if (consent == null) {
                launch(intent)
            } else {
                permission.launch(consent)
                permissionRequest = intent
            }
        }
        return arrayOf(reply.error, reply.version)
    }

    private fun launch(intent: Intent) {
        checkNotNull(activity.startForegroundService(intent)) { "找不到 VPN 服务" }
        onLaunch()
    }

    fun stop(secret: String): String = submit(null) { id ->
        val intent = Intent(activity, CClashVpnService::class.java).apply {
            action = CClashVpnService.ACTION_STOP
            putExtra(CClashVpnService.KEY_REQUEST_ID, id)
            putExtra(CClashVpnService.EXTRA_SECRET, secret)
        }
        checkNotNull(activity.startService(intent)) { "找不到 VPN 服务" }
    }.error

    fun updateNotification(downBps: Long, upBps: Long, connCount: Int, activeNode: String, nodeDelayMs: Int) {
        val session = published ?: return
        val target = service ?: return
        try {
            target.send(Message.obtain(null, CClashVpnService.MSG_UPDATE_NOTIFICATION).apply {
                data = Bundle().apply {
                    putString(CClashVpnService.KEY_SECRET, session.secret)
                    putLong(CClashVpnService.KEY_DOWN_BPS, downBps)
                    putLong(CClashVpnService.KEY_UP_BPS, upBps)
                    putInt(CClashVpnService.KEY_CONN_COUNT, connCount)
                    putString(CClashVpnService.KEY_ACTIVE_NODE, activeNode)
                    putInt(CClashVpnService.KEY_NODE_DELAY_MS, nodeDelayMs)
                }
            })
        } catch (_: RemoteException) {
            // onServiceDisconnected owns the state transition.
        }
    }
}
