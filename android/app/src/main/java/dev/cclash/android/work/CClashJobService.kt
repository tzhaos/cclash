package dev.cclash.android.work

import android.app.job.JobInfo
import android.app.job.JobParameters
import android.app.job.JobScheduler
import android.app.job.JobService
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.util.Log

class CClashJobService : JobService() {
    companion object {
        private const val TAG = "CClashJobService"
        const val JOB_ID_MAINTENANCE = 202601
        const val ACTION_BG_MAINT_TICK = "dev.cclash.android.BG_MAINT_TICK"
        const val EXTRA_TASK_MASK = "task_mask"

        const val PREFS_NAME = "cclash_mobile"
        const val KEY_SUB_HOURS = "bg_sub_hours"
        const val KEY_SYNC_HOURS = "bg_sync_hours"
        const val KEY_GEO_HOURS = "bg_geo_hours"
        const val KEY_AUTO_START_BOOT = "auto_start_boot"
        const val KEY_LAST_RUN_MS = "bg_last_run_ms"
        const val KEY_LAST_SUB_MS = "bg_last_sub_ms"
        const val KEY_LAST_SYNC_MS = "bg_last_sync_ms"
        const val KEY_LAST_GEO_MS = "bg_last_geo_ms"

        const val TASK_SUB = 1
        const val TASK_SYNC = 2
        const val TASK_GEO = 4

        fun scheduleOrCancel(
            context: Context,
            subHours: Int,
            syncHours: Int,
            geoHours: Int,
            autoStartBoot: Boolean
        ) {
            val safeSub = subHours.coerceAtLeast(0)
            val safeSync = syncHours.coerceAtLeast(0)
            val safeGeo = geoHours.coerceAtLeast(0)

            val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            prefs.edit()
                .putInt(KEY_SUB_HOURS, safeSub)
                .putInt(KEY_SYNC_HOURS, safeSync)
                .putInt(KEY_GEO_HOURS, safeGeo)
                .putBoolean(KEY_AUTO_START_BOOT, autoStartBoot)
                .apply()

            val scheduler = context.getSystemService(Context.JOB_SCHEDULER_SERVICE) as? JobScheduler ?: return
            val positiveHours = listOf(safeSub, safeSync, safeGeo).filter { it > 0 }
            val minHours = positiveHours.minOrNull()
            if (minHours == null) {
                runCatching { scheduler.cancel(JOB_ID_MAINTENANCE) }
                Log.i(TAG, "Cancelled background maintenance job (all intervals disabled)")
                return
            }

            val minPeriodMs = JobInfo.getMinPeriodMillis().coerceAtLeast(15L * 60L * 1000L)
            val periodMs = (minHours.toLong() * 60L * 60L * 1000L).coerceAtLeast(minPeriodMs)

            val jobInfo = JobInfo.Builder(
                JOB_ID_MAINTENANCE,
                ComponentName(context, CClashJobService::class.java)
            )
                .setPeriodic(periodMs)
                .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY)
                .setPersisted(true)
                .build()

            val rc = runCatching { scheduler.schedule(jobInfo) }.getOrDefault(JobScheduler.RESULT_FAILURE)
            Log.i(
                TAG,
                "Scheduled maintenance job rc=$rc periodMs=$periodMs (sub=${safeSub}h sync=${safeSync}h geo=${safeGeo}h boot=$autoStartBoot)"
            )
        }
    }

    override fun onStartJob(params: JobParameters?): Boolean {
        val now = System.currentTimeMillis()
        val prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val subHours = prefs.getInt(KEY_SUB_HOURS, 0)
        val syncHours = prefs.getInt(KEY_SYNC_HOURS, 0)
        val geoHours = prefs.getInt(KEY_GEO_HOURS, 0)

        var mask = 0
        val editor = prefs.edit().putLong(KEY_LAST_RUN_MS, now)

        if (subHours > 0) {
            val lastSub = prefs.getLong(KEY_LAST_SUB_MS, 0L)
            if (lastSub == 0L || now - lastSub >= subHours.toLong() * 3_600_000L) {
                mask = mask or TASK_SUB
                editor.putLong(KEY_LAST_SUB_MS, now)
            }
        }
        if (syncHours > 0) {
            val lastSync = prefs.getLong(KEY_LAST_SYNC_MS, 0L)
            if (lastSync == 0L || now - lastSync >= syncHours.toLong() * 3_600_000L) {
                mask = mask or TASK_SYNC
                editor.putLong(KEY_LAST_SYNC_MS, now)
            }
        }
        if (geoHours > 0) {
            val lastGeo = prefs.getLong(KEY_LAST_GEO_MS, 0L)
            if (lastGeo == 0L || now - lastGeo >= geoHours.toLong() * 3_600_000L) {
                mask = mask or TASK_GEO
                editor.putLong(KEY_LAST_GEO_MS, now)
            }
        }
        if (mask == 0) {
            if (subHours > 0) mask = mask or TASK_SUB
            if (syncHours > 0) mask = mask or TASK_SYNC
            if (geoHours > 0) mask = mask or TASK_GEO
        }
        editor.apply()

        Log.i(TAG, "onStartJob recorded run ts=$now taskMask=$mask")
        runCatching {
            val tickIntent = Intent(ACTION_BG_MAINT_TICK).apply {
                setPackage(packageName)
                putExtra(EXTRA_TASK_MASK, mask)
            }
            sendBroadcast(tickIntent)
        }

        if (params != null) {
            jobFinished(params, false)
        }
        return false
    }

    override fun onStopJob(params: JobParameters?): Boolean = false
}
