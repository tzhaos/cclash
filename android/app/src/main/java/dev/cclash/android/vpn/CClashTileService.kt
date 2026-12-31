package dev.cclash.android.vpn

import android.app.PendingIntent
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.os.Build
import android.service.quicksettings.Tile
import android.service.quicksettings.TileService
import dev.cclash.android.MainActivity
import dev.cclash.android.widget.CClashWidgetProvider

class CClashTileService : TileService() {
    companion object {
        fun requestTileSync(context: Context) {
            runCatching {
                requestListeningState(context, ComponentName(context, CClashTileService::class.java))
            }
        }
    }

    override fun onStartListening() {
        super.onStartListening()
        refreshTile()
    }

    override fun onClick() {
        super.onClick()
        if (!CClashVpnService.requestToggle(this)) launchMainActivityAndCollapse()
    }

    private fun launchMainActivityAndCollapse() {
        val launch = Intent(this, MainActivity::class.java).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            val pi = PendingIntent.getActivity(
                this,
                2,
                launch,
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )
            startActivityAndCollapse(pi)
        } else {
            @Suppress("DEPRECATION")
            startActivityAndCollapse(launch)
        }
    }

    private fun refreshTile() {
        val tile = qsTile ?: return
        val active = CClashVpnService.runningInProcess
        tile.state = if (active) Tile.STATE_ACTIVE else Tile.STATE_INACTIVE
        tile.label = "cclash"
        tile.subtitle = if (active) {
            CClashWidgetProvider.normalizeChinaDisplayName(CClashVpnService.activeNodeInProcess).ifBlank { "运行中" }
        } else {
            "待机"
        }
        tile.updateTile()
    }
}
