package dev.cclash.android.vpn

import android.app.PendingIntent
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.net.VpnService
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
        val tile = qsTile ?: return
        val currentlyActive = tile.state == Tile.STATE_ACTIVE
        if (currentlyActive) {
            val stop = Intent(this, CClashVpnService::class.java).apply {
                action = CClashVpnService.ACTION_STOP
            }
            startService(stop)
            tile.state = Tile.STATE_INACTIVE
            tile.label = "cclash"
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                tile.subtitle = "待机"
            }
            tile.updateTile()
        } else {
            val prep = VpnService.prepare(this)
            if (prep != null || !CClashVpnService.hasSavedTunnelConfig(this)) {
                launchMainActivityAndCollapse()
                refreshTile()
            } else {
                val toggle = Intent(this, CClashVpnService::class.java).apply {
                    action = CClashVpnService.ACTION_TOGGLE
                }
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    startForegroundService(toggle)
                } else {
                    startService(toggle)
                }
                tile.state = Tile.STATE_ACTIVE
                tile.label = "cclash"
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    val savedNode = CClashVpnService.loadLastTunnelParams(this)?.activeNode.orEmpty()
                    val rawNode = CClashVpnService.activeNodeInProcess.ifBlank { savedNode }
                    tile.subtitle = CClashWidgetProvider.normalizeChinaDisplayName(rawNode).ifBlank { "运行中" }
                }
                tile.updateTile()
            }
        }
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
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            tile.subtitle = if (active) {
                CClashWidgetProvider.normalizeChinaDisplayName(CClashVpnService.activeNodeInProcess).ifBlank { "运行中" }
            } else {
                "待机"
            }
        }
        tile.updateTile()
    }
}
