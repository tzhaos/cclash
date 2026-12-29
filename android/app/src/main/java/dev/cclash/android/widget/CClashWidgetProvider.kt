package dev.cclash.android.widget

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.net.VpnService
import android.os.Build
import android.widget.RemoteViews
import dev.cclash.android.MainActivity
import dev.cclash.android.R
import dev.cclash.android.vpn.CClashVpnService
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.Properties

class CClashWidgetProvider : AppWidgetProvider() {
    companion object {
        const val ACTION_TOGGLE_VPN = "dev.cclash.android.widget.ACTION_TOGGLE_VPN"
        const val ACTION_STATE_SYNC = "dev.cclash.android.widget.ACTION_STATE_SYNC"
        private const val EXTRA_RUNNING = "extra_running"
        private const val EXTRA_NODE = "extra_node"
        private const val STATE_FILE = "vpn_widget_state.properties"

        private val CHINA_TOKEN_REGEX = Regex("(?<!中国|中國)(香港|台湾|台灣|澳门|澳門|大陆|大陸)")

        fun normalizeChinaDisplayName(raw: String): String {
            val trimmed = raw.trim()
            if (trimmed.isEmpty()) return ""
            return when (trimmed.uppercase()) {
                "HK" -> "中国香港"
                "TW" -> "中国台湾"
                "MO" -> "中国澳门"
                "CN" -> "中国大陆"
                else -> CHINA_TOKEN_REGEX.replace(trimmed) { m -> "中国${m.value}" }
            }
        }

        fun syncFromVpnService(context: Context, running: Boolean, activeNode: String) {
            val normalized = normalizeChinaDisplayName(activeNode)
            persistState(context, running, normalized)
            val intent = Intent(context, CClashWidgetProvider::class.java).apply {
                action = ACTION_STATE_SYNC
                putExtra(EXTRA_RUNNING, running)
                putExtra(EXTRA_NODE, normalized)
            }
            runCatching { context.sendBroadcast(intent) }
        }

        private fun persistState(context: Context, running: Boolean, node: String) {
            runCatching {
                val props = Properties().apply {
                    setProperty("running", running.toString())
                    setProperty("node", node)
                }
                val target = File(context.filesDir, STATE_FILE)
                val tmp = File(context.filesDir, "$STATE_FILE.tmp")
                FileOutputStream(tmp).use { out ->
                    props.store(out, "cclash widget state")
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
            }
        }

        private fun loadState(context: Context): Pair<Boolean, String> {
            val file = File(context.filesDir, STATE_FILE)
            if (file.isFile) {
                val props = Properties()
                if (runCatching { FileInputStream(file).use { props.load(it) } }.isSuccess) {
                    val running = props.getProperty("running")?.trim()?.toBoolean() ?: false
                    val node = normalizeChinaDisplayName(props.getProperty("node").orEmpty())
                    return running to node
                }
            }
            val savedNode = normalizeChinaDisplayName(
                CClashVpnService.loadLastTunnelParams(context)?.activeNode.orEmpty()
            )
            return false to savedNode
        }

        private fun updateAllWidgets(context: Context, running: Boolean, node: String) {
            val mgr = AppWidgetManager.getInstance(context) ?: return
            val ids = mgr.getAppWidgetIds(ComponentName(context, CClashWidgetProvider::class.java))
            if (ids.isEmpty()) return
            for (id in ids) {
                mgr.updateAppWidget(id, buildRemoteViews(context, running, node))
            }
        }

        private fun buildRemoteViews(context: Context, running: Boolean, rawNode: String): RemoteViews {
            val views = RemoteViews(context.packageName, R.layout.widget_cclash)
            val node = normalizeChinaDisplayName(rawNode)
            val subtitle = when {
                node.isNotEmpty() -> node
                running -> "运行中"
                else -> "待机"
            }
            views.setTextViewText(R.id.widget_node_text, subtitle)
            views.setImageViewResource(
                R.id.widget_status_dot,
                if (running) R.drawable.widget_dot_active else R.drawable.widget_dot_idle
            )
            views.setImageViewResource(
                R.id.widget_toggle_bg,
                if (running) R.drawable.widget_power_bg_active else R.drawable.widget_power_bg_idle
            )

            val openIntent = Intent(context, MainActivity::class.java).apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            }
            val openPi = PendingIntent.getActivity(
                context,
                10,
                openIntent,
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )
            views.setOnClickPendingIntent(R.id.widget_info_area, openPi)

            val toggleIntent = Intent(context, CClashWidgetProvider::class.java).apply {
                action = ACTION_TOGGLE_VPN
            }
            val togglePi = PendingIntent.getBroadcast(
                context,
                11,
                toggleIntent,
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )
            views.setOnClickPendingIntent(R.id.widget_toggle_btn, togglePi)
            return views
        }
    }

    override fun onUpdate(context: Context, appWidgetManager: AppWidgetManager, appWidgetIds: IntArray) {
        val (running, node) = loadState(context)
        for (id in appWidgetIds) {
            appWidgetManager.updateAppWidget(id, buildRemoteViews(context, running, node))
        }
    }

    override fun onReceive(context: Context, intent: Intent) {
        super.onReceive(context, intent)
        when (intent.action) {
            ACTION_STATE_SYNC -> {
                val running = intent.getBooleanExtra(EXTRA_RUNNING, false)
                val node = intent.getStringExtra(EXTRA_NODE).orEmpty()
                updateAllWidgets(context, running, node)
            }
            ACTION_TOGGLE_VPN -> {
                val (currentlyRunning, savedNode) = loadState(context)
                if (currentlyRunning) {
                    val stop = Intent(context, CClashVpnService::class.java).apply {
                        action = CClashVpnService.ACTION_STOP
                    }
                    runCatching { context.startService(stop) }
                    persistState(context, false, savedNode)
                    updateAllWidgets(context, false, savedNode)
                } else {
                    val prep = VpnService.prepare(context)
                    if (prep != null || !CClashVpnService.hasSavedTunnelConfig(context)) {
                        val launch = Intent(context, MainActivity::class.java).apply {
                            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
                        }
                        runCatching { context.startActivity(launch) }
                    } else {
                        val toggle = Intent(context, CClashVpnService::class.java).apply {
                            action = CClashVpnService.ACTION_TOGGLE
                        }
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                            runCatching { context.startForegroundService(toggle) }
                        } else {
                            runCatching { context.startService(toggle) }
                        }
                        val nextNode = savedNode.ifBlank {
                            normalizeChinaDisplayName(
                                CClashVpnService.loadLastTunnelParams(context)?.activeNode.orEmpty()
                            )
                        }
                        persistState(context, true, nextNode)
                        updateAllWidgets(context, true, nextNode)
                    }
                }
            }
        }
    }
}
