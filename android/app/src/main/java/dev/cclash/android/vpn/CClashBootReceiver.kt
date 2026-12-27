package dev.cclash.android.vpn

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.net.VpnService
import android.os.Build
import android.util.Log
import dev.cclash.android.work.CClashJobService
import java.io.File

class CClashBootReceiver : BroadcastReceiver() {
    companion object {
        private const val TAG = "CClashBootReceiver"
        private const val LAST_PARAMS_FILE = "vpn_last_params.properties"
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

        val paramsFile = File(context.filesDir, LAST_PARAMS_FILE)
        if (!paramsFile.isFile) {
            Log.w(TAG, "Skipping boot auto-start: $LAST_PARAMS_FILE missing")
            return
        }

        val svc = Intent(context, CClashVpnService::class.java).apply {
            action = CClashVpnService.ACTION_TOGGLE
        }
        runCatching {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                context.startForegroundService(svc)
            } else {
                context.startService(svc)
            }
            Log.i(TAG, "Triggered CClashVpnService ACTION_TOGGLE on BOOT_COMPLETED")
        }.onFailure {
            Log.w(TAG, "Failed to auto-start CClashVpnService on boot: ${it.message}")
        }
    }
}
