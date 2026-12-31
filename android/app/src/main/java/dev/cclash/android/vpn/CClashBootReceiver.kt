package dev.cclash.android.vpn

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.net.VpnService
import android.util.Log
import dev.cclash.android.work.CClashJobService

class CClashBootReceiver : BroadcastReceiver() {
    companion object {
        private const val TAG = "CClashBootReceiver"
    }

    override fun onReceive(context: Context, intent: Intent?) {
        if (intent?.action != Intent.ACTION_BOOT_COMPLETED) return

        val prefs = context.getSharedPreferences(CClashJobService.PREFS_NAME, Context.MODE_PRIVATE)
        if (!prefs.getBoolean(CClashJobService.KEY_AUTO_START_BOOT, false)) {
            return
        }

        if (VpnService.prepare(context) != null) {
            Log.w(TAG, "Skipping boot auto-start: VPN permission not granted")
            return
        }

        if (!CClashVpnService.hasSavedTunnelConfig(context)) return
        runCatching {
            context.startForegroundService(Intent(context, CClashVpnService::class.java).apply {
                action = CClashVpnService.ACTION_RESTORE
            })
        }.onFailure {
            Log.w(TAG, "Failed to auto-start CClashVpnService on boot: ${it.message}")
        }
    }
}
