package dev.cclash.android.vpn

interface VpnHostCallbacks {
    fun protectFd(fd: Int): Boolean
    fun resolveProcessName(protocol: Int, srcIp: String, srcPort: Int, dstIp: String, dstPort: Int): String
    fun onLog(level: String, message: String)
}

object CProxyBridge {
    @Volatile
    var loaded: Boolean = false
        private set

    init {
        loaded = try {
            System.loadLibrary("cproxy_vpn")
            true
        } catch (_: UnsatisfiedLinkError) {
            false
        }
    }

    external fun nativeVersion(): String
    external fun nativeStart(
        homeDir: String,
        configYaml: String,
        tunFd: Int,
        controllerAddr: String,
        secret: String,
        callbacks: VpnHostCallbacks
    ): String

    external fun nativeReload(configYaml: String): String
    external fun nativeStop(): String
    external fun nativeTestConfig(homeDir: String, configYaml: String): String
    external fun nativeNotifyNetworkChanged()
    external fun nativeIsRunning(): Boolean
}
