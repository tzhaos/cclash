package dev.cclash.android.vpn

interface VpnHostCallbacks {
    fun protectFd(fd: Int): Boolean
    fun resolveProcessName(protocol: Int, srcIp: String, srcPort: Int, dstIp: String, dstPort: Int): String
    fun onLog(level: String, message: String)
}

object MihomoBridge {
    @Volatile
    var loaded: Boolean = false
        private set

    init {
        loaded = try {
            System.loadLibrary("mihomo_vpn")
            true
        } catch (_: UnsatisfiedLinkError) {
            false
        }
    }

    @Volatile
    private var activeCallbacks: VpnHostCallbacks? = null

    fun setCallbacks(callbacks: VpnHostCallbacks?) {
        activeCallbacks = callbacks
    }

    @JvmStatic
    fun onProtectSocket(fd: Int): Boolean =
        runCatching { activeCallbacks?.protectFd(fd) ?: false }.getOrDefault(false)

    @JvmStatic
    @Suppress("UNUSED_PARAMETER")
    fun onResolvePackageName(
        protocol: Int,
        srcIp: String,
        srcPort: Int,
        dstIp: String,
        dstPort: Int,
        uid: Int
    ): String? = runCatching {
        activeCallbacks?.resolveProcessName(protocol, srcIp, srcPort, dstIp, dstPort)
            ?.takeIf { it.isNotEmpty() }
    }.getOrNull()

    external fun nativeVersion(): String
    external fun nativeStart(
        homeDir: String,
        configYaml: String,
        tunFd: Int,
        controllerAddr: String,
        secret: String
    ): String

    external fun nativeReload(configYaml: String, tunFd: Int, controllerAddr: String, secret: String): String
    external fun nativeStop(): String
    external fun nativeTestConfig(homeDir: String, configYaml: String): String
    external fun nativeNotifyNetworkChanged()
    external fun nativeIsRunning(): Boolean
}
