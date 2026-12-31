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
    external fun nativePrepare(
        homeDir: String,
        configYaml: String,
        controllerAddr: String,
        secret: String
    ): String
    external fun nativeApplyPrepared(): String
    external fun nativeUsesDns(): Boolean
    external fun nativeAttach(tunFd: Int, newInterface: Boolean): String
    external fun nativeStop()
    external fun nativeNotifyNetworkChanged()
}
