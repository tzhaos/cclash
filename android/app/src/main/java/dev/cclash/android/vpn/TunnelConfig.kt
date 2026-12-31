package dev.cclash.android.vpn

import android.content.Context
import android.content.Intent
import android.os.Bundle
import java.io.File
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.file.Files
import java.nio.file.LinkOption
import java.util.UUID
import org.json.JSONException
import org.json.JSONObject

internal data class TunnelRoutes(
    val scopeMode: Int,
    val packages: Set<String>,
    val ipv6Enabled: Boolean,
    val mtu: Int
)

// The platform routes and the exact YAML acknowledged by Mihomo form one snapshot.
internal data class TunnelConfig(
    val yaml: String,
    val controllerAddr: String,
    val secret: String,
    val routes: TunnelRoutes
) {
    companion object {
        private val namePattern = Regex("[0-9a-f]{32}\\.yaml")

        private fun candidate(context: Context, name: String): File {
            val dir = File(context.filesDir, "vpn")
            val file = File(dir, name)
            if (!namePattern.matches(name) || Files.isSymbolicLink(dir.toPath()) ||
                !Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS)
            ) throw IOException("VPN 配置文件无效")
            return file
        }

        // Only the app's atomic settings commit publishes a restorable candidate.
        private fun published(context: Context, startedBy: String? = null): Pair<File, TunnelRoutes> = try {
            val snapshot = JSONObject(File(context.filesDir, "settings.json").readText()).getJSONObject("vpn")
            if (startedBy != null && (startedBy.isEmpty() || snapshot.optString("started_by") != startedBy)) {
                throw IOException("VPN 启动尚未提交或会话已更改")
            }
            val file = candidate(context, snapshot.getString("yaml_file"))
            file to TunnelRoutes(
                snapshot.getInt("scope"), packages(snapshot.getString("packages")),
                snapshot.getBoolean("ipv6"), snapshot.getInt("mtu")
            )
        } catch (e: JSONException) {
            throw IOException("未找到已保存的 VPN 配置", e)
        }

        fun exists(context: Context) = try {
            published(context)
            true
        } catch (_: IOException) {
            false
        }

        // Only a committed file name proves that the client finished its write.
        // Recovery of a running tunnel retains the same controller and credentials.
        fun recover(context: Context, candidate: String, running: TunnelConfig, replacing: Boolean): TunnelConfig? {
            val (file, routes) = published(context)
            if (file.name == candidate) return running
            if (!replacing) return null
            return running.copy(yaml = file.readText(), routes = routes)
        }

        fun restore(context: Context, startedBy: String? = null): TunnelConfig {
            val (file, routes) = published(context, startedBy)
            val port = ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")).use { it.localPort }
            return TunnelConfig(file.readText(), "127.0.0.1:$port", UUID.randomUUID().toString(), routes)
        }

        private fun packages(csv: String) = csv.split(',').filter { it.isNotBlank() }.toSet()

        fun from(options: Bundle, yaml: String) = TunnelConfig(
            yaml,
            options.getString(CClashVpnService.EXTRA_CONTROLLER_ADDR).orEmpty(),
            options.getString(CClashVpnService.EXTRA_SECRET).orEmpty(),
            TunnelRoutes(
                options.getInt(CClashVpnService.EXTRA_SCOPE_MODE),
                packages(options.getString(CClashVpnService.EXTRA_PACKAGES_CSV).orEmpty()),
                options.getBoolean(CClashVpnService.EXTRA_IPV6_ENABLED),
                options.getInt(CClashVpnService.EXTRA_TUN_MTU).coerceIn(1280, 9000)
            )
        )

        fun start(context: Context, intent: Intent): TunnelConfig {
            val path = intent.getStringExtra(CClashVpnService.EXTRA_YAML_PATH).orEmpty()
            val file = candidate(context, File(path).name)
            if (file.absolutePath != path) throw IOException("VPN 配置路径无效")
            return from(intent.extras!!, file.readText())
        }
    }
}
