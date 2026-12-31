package dev.cclash.android.widget

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.widget.RemoteViews
import dev.cclash.android.MainActivity
import dev.cclash.android.R
import dev.cclash.android.vpn.CClashVpnService

class CClashWidgetProvider : AppWidgetProvider() {
    companion object {
        private const val ACTION_TOGGLE_VPN = "dev.cclash.android.widget.ACTION_TOGGLE_VPN"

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

        fun syncFromVpnService(context: Context) {
            val manager = AppWidgetManager.getInstance(context)
            val provider = ComponentName(context, CClashWidgetProvider::class.java)
            manager.updateAppWidget(provider, buildRemoteViews(context))
        }

        private fun buildRemoteViews(context: Context): RemoteViews {
            val views = RemoteViews(context.packageName, R.layout.widget_cclash)
            val running = CClashVpnService.runningInProcess
            val subtitle = if (running) {
                normalizeChinaDisplayName(CClashVpnService.activeNodeInProcess).ifEmpty { "运行中" }
            } else {
                "待机"
            }
            views.setTextViewText(R.id.widget_node_text, subtitle)
            val delay = CClashVpnService.nodeDelayMs
            views.setTextViewText(R.id.widget_latency, if (running && delay > 0) " · ${delay} ms" else "")
            views.setTextColor(R.id.widget_latency, context.getColor(
                if (delay <= 200) R.color.widget_dot_active else R.color.widget_text_secondary
            ))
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
        appWidgetManager.updateAppWidget(appWidgetIds, buildRemoteViews(context))
    }

    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != ACTION_TOGGLE_VPN) {
            super.onReceive(context, intent)
            return
        }
        if (!CClashVpnService.requestToggle(context)) {
            context.startActivity(Intent(context, MainActivity::class.java).apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            })
        }
    }
}
