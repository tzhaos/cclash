package dev.cclash.android

import android.Manifest
import android.annotation.SuppressLint
import android.app.DownloadManager
import android.content.BroadcastReceiver
import android.content.ClipData
import android.content.ClipboardManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.graphics.Typeface
import android.net.Uri
import android.net.VpnService
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.PowerManager
import android.provider.OpenableColumns
import android.provider.Settings
import android.text.InputType
import android.view.Choreographer
import android.view.Gravity
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.Keep
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.content.FileProvider
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.lifecycleScope
import com.google.android.material.bottomsheet.BottomSheetDialog
import com.google.android.material.button.MaterialButton
import dev.cclash.android.ui.FluentColors
import dev.cclash.android.ui.PerAppPickerSheet
import dev.cclash.android.ui.QrScanActivity
import dev.cclash.android.vpn.CClashVpnService
import dev.cclash.android.work.CClashJobService
import java.io.File
import java.util.Locale
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class MainActivity : AppCompatActivity(), SurfaceHolder.Callback, NativeHostDelegate {
    private lateinit var surfaceView: SurfaceView
    private lateinit var nativeBridge: NativeBridge
    private val mainHandler = Handler(Looper.getMainLooper())
    private val vsyncScheduled = AtomicBoolean(false)

    private external fun nativeUiReady(accent: Int, sort: Boolean, hide: Boolean, exempt: Boolean)
    private external fun nativeRefreshConnections()
    private external fun nativeUpdateProgress(percent: Int)
    private external fun nativeTouchAt(pointer: Int, action: Int, x: Float, y: Float, eventMs: Long)

    private var connectionsVisible = false
    private var updatesVisible = false
    private var monitor: Job? = null
    private val preferences by lazy { getSharedPreferences("cclash_mobile", MODE_PRIVATE) }
    private var promptDialog: BottomSheetDialog? = null
    private var stylePrompt: (() -> Unit)? = null
    private var accent = 0
    @Volatile private var activeDark = false
    private var activePointer = MotionEvent.INVALID_POINTER_ID
    private var safeTopDp: Float = 0f
    private var safeBottomDp: Float = 0f
    private var imeBottomDp: Float = 0f

    @Volatile
    private var vpnRunning: Boolean = false
    private var vpnServiceMessenger: Messenger? = null
    private var pendingVpnStart: PendingVpnStart? = null
    private var pendingExportTempPath: String? = null
    private var notificationPermissionRequested: Boolean = false

    private val bgMaintReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            if (!NativeBridge.loaded) return
            val taskMask = intent?.getIntExtra(CClashJobService.EXTRA_TASK_MASK, 0) ?: 0
            nativeBridge.nativeOnBackgroundTick(taskMask)
        }
    }

    private data class PendingVpnStart(
        val runtimeYamlPath: String,
        val controllerAddr: String,
        val secret: String,
        val scopeMode: Int,
        val packagesCsv: String,
        val ipv6Enabled: Boolean,
        val tunMtu: Int,
        val activeNode: String
    )

    private val clientMessenger = Messenger(object : Handler(Looper.getMainLooper()) {
        override fun handleMessage(msg: Message) {
            when (msg.what) {
                CClashVpnService.MSG_STATE_CHANGED -> {
                    val b = msg.data
                    vpnRunning = b.getBoolean(CClashVpnService.KEY_RUNNING, false)
                    val ctrl = b.getString(CClashVpnService.KEY_CONTROLLER_ADDR).orEmpty()
                    val sec = b.getString(CClashVpnService.KEY_SECRET).orEmpty()
                    val ver = b.getString(CClashVpnService.KEY_VERSION).orEmpty()
                    if (NativeBridge.loaded) {
                        nativeBridge.nativeOnVpnStateChanged(vpnRunning, ctrl, sec, ver)
                        if (connectionsVisible && hasWindowFocus()) monitorVisiblePage()
                    }
                }
                CClashVpnService.MSG_LOG_LINE -> {
                    val b = msg.data
                    val lvl = b.getString(CClashVpnService.KEY_LOG_LEVEL).orEmpty()
                    val text = b.getString(CClashVpnService.KEY_LOG_MSG).orEmpty()
                    if (NativeBridge.loaded) {
                        nativeBridge.nativeOnVpnLog(lvl, text)
                    }
                }
                else -> super.handleMessage(msg)
            }
        }
    })

    private val vpnConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName?, service: IBinder?) {
            val m = Messenger(service)
            vpnServiceMessenger = m
            runCatching {
                val reg = Message.obtain(null, CClashVpnService.MSG_REGISTER_CLIENT).apply {
                    replyTo = clientMessenger
                }
                m.send(reg)
            }
        }

        override fun onServiceDisconnected(name: ComponentName?) {
            vpnServiceMessenger = null
        }
    }

    private val notificationPermissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { _ ->
            // Non-blocking: VPN still runs even if POST_NOTIFICATIONS is denied.
        }

    private fun maybeRequestNotificationPermission() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU || notificationPermissionRequested) return
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS)
            != PackageManager.PERMISSION_GRANTED
        ) {
            notificationPermissionRequested = true
            mainHandler.post {
                if (!isFinishing && !isDestroyed) {
                    notificationPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                }
            }
        }
    }

    private val vpnPermissionLauncher =
        registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
            val pending = pendingVpnStart
            pendingVpnStart = null
            if (result.resultCode == RESULT_OK && pending != null) {
                launchVpnService(pending)
                maybeRequestNotificationPermission()
            } else {
                showToast("未授予 VPN 权限，已取消启动")
                if (NativeBridge.loaded) {
                    nativeBridge.nativeOnVpnLog("error", "未授予 VPN 权限，已取消启动")
                    nativeBridge.nativeOnVpnStateChanged(false, "", "", "")
                }
            }
        }

    private val scanLauncher =
        registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
            if (result.resultCode != RESULT_OK || !NativeBridge.loaded) return@registerForActivityResult
            val data = result.data
            when (data?.getStringExtra(QrScanActivity.EXTRA_RESULT_TYPE)) {
                QrScanActivity.RESULT_TYPE_SYNC_ZIP -> {
                    val zipBytes = QrScanActivity.consumePendingSyncZip()
                    if (zipBytes != null && zipBytes.isNotEmpty()) {
                        nativeBridge.nativeApplySyncZip(zipBytes)
                    } else {
                        showToast("传输数据无效")
                    }
                }
                else -> {
                    val url = data?.getStringExtra(QrScanActivity.EXTRA_SCAN_URL)?.trim()
                        ?: data?.getStringExtra("SCAN_RESULT")?.trim().orEmpty()
                    if (url.isNotBlank()) nativeBridge.nativeOnTextPromptResult("scan_url", url)
                    else showToast("未识别到有效二维码")
                }
            }
        }

    // DownloadManager exposes this application's own downloads only.
    private fun updateProgress(): Int {
        val manager = getSystemService(DOWNLOAD_SERVICE) as? DownloadManager ?: return -1
        val query = DownloadManager.Query().setFilterByStatus(DownloadManager.STATUS_RUNNING)
        manager.query(query)?.use { rows ->
            val title = rows.getColumnIndexOrThrow(DownloadManager.COLUMN_TITLE)
            val total = rows.getColumnIndexOrThrow(DownloadManager.COLUMN_TOTAL_SIZE_BYTES)
            val done = rows.getColumnIndexOrThrow(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR)
            while (rows.moveToNext()) {
                val name = rows.getString(title).orEmpty()
                if (!name.startsWith("cclash", true) || !name.endsWith(".apk", true)) continue
                val size = rows.getLong(total)
                if (size > 0) return (rows.getLong(done) * 100.0 / size).toInt().coerceIn(0, 100)
            }
        }
        return -1
    }

    private fun monitorVisiblePage() {
        monitor?.cancel()
        if (connectionsVisible && vpnRunning) {
            monitor = lifecycleScope.launch {
                while (vpnRunning) {
                    delay(2000)
                    nativeRefreshConnections()
                }
            }
        } else if (updatesVisible) {
            monitor = lifecycleScope.launch {
                do {
                    val percent = withContext(Dispatchers.IO) { runCatching { updateProgress() }.getOrDefault(-1) }
                    nativeUpdateProgress(percent)
                    if (percent >= 0) delay(1000)
                } while (percent >= 0)
            }
        }
    }

    @Keep
    private fun onNativeUiAction(action: String, value: Int) {
        when (action) {
            "connections" -> {
                connectionsVisible = value != 0
                monitorVisiblePage()
            }
            "updates" -> {
                updatesVisible = value != 0
                monitorVisiblePage()
            }
            "accent" -> {
                accent = value
                preferences.edit().putInt("accent", value).apply()
            }
            "node_options" -> preferences.edit()
                .putBoolean("sort", (value and 1) != 0)
                .putBoolean("hide", (value and 2) != 0).apply()
            "scan" -> {
                val intent = QrScanActivity.newIntent(this, activeDark, accent)
                scanLauncher.launch(intent)
            }
            "battery" -> runCatching {
                startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
            }.onFailure { showToast("无法打开电池优化设置") }
            "update" -> runCatching {
                startActivity(Intent(Intent.ACTION_VIEW, Uri.parse("market://details?id=$packageName")))
            }.onFailure { showToast("未找到应用商店，请通过安装来源检查更新") }
        }
    }

    private val filePickerLauncher =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
            if (uri == null || !NativeBridge.loaded) return@registerForActivityResult
            try {
                val displayName = resolveFileName(uri).removeSuffix(".yaml").removeSuffix(".yml")
                val yaml = contentResolver.openInputStream(uri)?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }
                if (!yaml.isNullOrBlank()) {
                    nativeBridge.nativeOnLocalYamlImported(displayName, yaml)
                }
            } catch (t: Throwable) {
                showToast("读取本地文件失败: ${t.message}")
            }
        }

    private val exportSafLauncher =
        registerForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri: Uri? ->
            val tempPath = pendingExportTempPath
            pendingExportTempPath = null
            if (uri == null || tempPath.isNullOrBlank()) return@registerForActivityResult
            lifecycleScope.launch(Dispatchers.IO) {
                val res = runCatching {
                    val src = File(tempPath)
                    if (!src.isFile) error("源文件不存在")
                    contentResolver.openOutputStream(uri)?.use { out ->
                        src.inputStream().use { inp -> inp.copyTo(out, 32 * 1024) }
                    } ?: error("无法打开目标输出流")
                }
                withContext(Dispatchers.Main) {
                    res.onSuccess { showToast("已导出文件") }
                        .onFailure { showToast("导出文件失败: ${it.message}") }
                }
            }
        }

    private val importBackupZipLauncher =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
            if (uri == null || !NativeBridge.loaded) return@registerForActivityResult
            lifecycleScope.launch(Dispatchers.IO) {
                val dst = File(filesDir, "tmp_import_backup.zip")
                val res = runCatching {
                    contentResolver.openInputStream(uri)?.use { inp ->
                        dst.outputStream().use { out -> inp.copyTo(out, 32 * 1024) }
                    } ?: error("无法打开所选备份文件")
                    dst.absolutePath
                }
                withContext(Dispatchers.Main) {
                    res.onSuccess { path ->
                        if (NativeBridge.loaded) {
                            nativeBridge.nativeOnBackupZipPicked(path)
                        }
                    }.onFailure {
                        showToast("读取备份文件失败: ${it.message}")
                    }
                }
            }
        }

    private val vsyncCallback = Choreographer.FrameCallback {
        vsyncScheduled.set(false)
        if (NativeBridge.loaded) {
            nativeBridge.nativeOnVsync()
        }
    }

    private val timerRunnable = Runnable {
        if (NativeBridge.loaded) {
            nativeBridge.nativeOnTimer()
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        PlatformHostBridge.init(applicationContext)

        nativeBridge = NativeBridge(this)
        supportFragmentManager.setFragmentResultListener(PerAppPickerSheet.RESULT, this) { _, result ->
            if (NativeBridge.loaded) nativeBridge.nativeOnPerAppResult(
                result.getInt(PerAppPickerSheet.ARG_MODE),
                result.getString(PerAppPickerSheet.ARG_PKGS_JSON).orEmpty()
            )
        }
        surfaceView = SurfaceView(this).apply {
            holder.addCallback(this@MainActivity)
            setOnTouchListener { _, ev -> handleTouch(ev) }
        }
        setContentView(surfaceView)

        ViewCompat.setOnApplyWindowInsetsListener(surfaceView) { _, insets ->
            updateInsets(insets, notifyNative = true)
            insets
        }

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (NativeBridge.loaded && nativeBridge.nativeOnBackPressed()) {
                    return
                }
                moveTaskToBack(true)
            }
        })

        if (NativeBridge.loaded) {
            val isZh = Locale.getDefault().language.startsWith("zh", ignoreCase = true)
            val isDark = (resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) ==
                Configuration.UI_MODE_NIGHT_YES
            activeDark = isDark
            accent = preferences.getInt("accent", 0)
            nativeBridge.nativeInit(filesDir.absolutePath, Build.MODEL ?: "Android", isZh, isDark)
        } else {
            showToast("libcclash_android.so 加载失败")
        }

        bindService(
            Intent(this, CClashVpnService::class.java),
            vpnConnection,
            Context.BIND_AUTO_CREATE
        )

        ContextCompat.registerReceiver(
            this,
            bgMaintReceiver,
            IntentFilter(CClashJobService.ACTION_BG_MAINT_TICK),
            ContextCompat.RECEIVER_NOT_EXPORTED
        )

        handleIncomingIntent(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleIncomingIntent(intent)
    }

    private fun handleIncomingIntent(intent: Intent?) {
        if (intent == null || !NativeBridge.loaded) return
        when (intent.getStringExtra(CClashVpnService.EXTRA_TAB)) {
            "overview" -> nativeBridge.nativeSelectTab(0)
            "nodes" -> nativeBridge.nativeSelectTab(1)
            "settings" -> nativeBridge.nativeSelectTab(2)
            "rules" -> nativeBridge.nativeSelectTab(3)
        }
        if (intent.action == Intent.ACTION_VIEW) {
            val uri = intent.data ?: return
            val scheme = uri.scheme?.lowercase(Locale.ROOT).orEmpty()
            when (scheme) {
                "clash", "mihomo" -> {
                    nativeBridge.nativeOnDeepLink(uri.toString())
                }
                "content", "file" -> {
                    try {
                        val displayName = resolveFileName(uri).removeSuffix(".yaml").removeSuffix(".yml")
                        val yaml = contentResolver.openInputStream(uri)?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }
                        if (!yaml.isNullOrBlank()) {
                            nativeBridge.nativeOnLocalYamlImported(displayName, yaml)
                        }
                    } catch (t: Throwable) {
                        showToast("读取配置文件失败: ${t.message}")
                    }
                }
            }
        }
    }

    override fun onResume() {
        super.onResume()
        if (NativeBridge.loaded) {
            val exempt = getSystemService(PowerManager::class.java)?.isIgnoringBatteryOptimizations(packageName) == true
            nativeUiReady(accent, preferences.getBoolean("sort", true), preferences.getBoolean("hide", true), exempt)
            monitorVisiblePage()
        }
    }

    override fun onPause() {
        monitor?.cancel()
        super.onPause()
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        if (NativeBridge.loaded) {
            val isDark = (newConfig.uiMode and Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES
            nativeBridge.nativeOnSystemDarkChanged(isDark)
        }
    }

    override fun onDestroy() {
        promptDialog?.dismiss()
        stylePrompt = null
        mainHandler.removeCallbacksAndMessages(null)
        Choreographer.getInstance().removeFrameCallback(vsyncCallback)
        runCatching {
            vpnServiceMessenger?.send(Message.obtain(null, CClashVpnService.MSG_UNREGISTER_CLIENT).apply {
                replyTo = clientMessenger
            })
        }
        runCatching { unbindService(vpnConnection) }
        runCatching { unregisterReceiver(bgMaintReceiver) }
        if (NativeBridge.loaded) {
            nativeBridge.nativeShutdown()
        }
        super.onDestroy()
    }

    private fun handleTouch(ev: MotionEvent): Boolean {
        if (!NativeBridge.loaded) return false
        val action = ev.actionMasked
        if (action == MotionEvent.ACTION_DOWN) activePointer = ev.getPointerId(0)
        val idx = ev.findPointerIndex(activePointer)
        if (idx < 0 || action == MotionEvent.ACTION_POINTER_DOWN) return true
        if (action == MotionEvent.ACTION_POINTER_UP && ev.actionIndex != idx) return true
        val act = when (action) {
            MotionEvent.ACTION_DOWN -> 0
            MotionEvent.ACTION_UP -> 1
            MotionEvent.ACTION_MOVE -> 2
            else -> 3
        }
        nativeTouchAt(activePointer, act, ev.getX(idx), ev.getY(idx), ev.eventTime)
        if (act == 1 || act == 3) activePointer = MotionEvent.INVALID_POINTER_ID
        return true
    }

    private fun updateInsets(insets: WindowInsetsCompat?, notifyNative: Boolean) {
        if (insets == null) return
        val sysBars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
        val ime = insets.getInsets(WindowInsetsCompat.Type.ime())
        val density = resources.displayMetrics.density.coerceAtLeast(1f)
        val newTop = sysBars.top / density
        val newBot = sysBars.bottom / density
        val newIme = ime.bottom / density
        val changed = kotlin.math.abs(newTop - safeTopDp) >= 0.25f ||
            kotlin.math.abs(newBot - safeBottomDp) >= 0.25f ||
            kotlin.math.abs(newIme - imeBottomDp) >= 0.25f
        if (!changed) return
        safeTopDp = newTop
        safeBottomDp = newBot
        imeBottomDp = newIme
        if (notifyNative && NativeBridge.loaded) {
            nativeBridge.nativeInsetsChanged(safeTopDp, safeBottomDp, imeBottomDp)
        }
    }

    // SurfaceHolder.Callback
    override fun surfaceCreated(holder: SurfaceHolder) {
        if (!NativeBridge.loaded) return
        updateInsets(ViewCompat.getRootWindowInsets(window.decorView), notifyNative = false)
        val rect = holder.surfaceFrame
        val density = resources.displayMetrics.density.coerceAtLeast(1f)
        nativeBridge.nativeSurfaceCreated(
            holder.surface,
            rect.width().coerceAtLeast(1),
            rect.height().coerceAtLeast(1),
            density,
            safeTopDp,
            safeBottomDp
        )
        android.util.Log.i(
            "MainActivity",
            "SurfaceCreated ${rect.width()}x${rect.height()} density=$density safeTop=$safeTopDp safeBottom=$safeBottomDp renderer=${nativeBridge.nativeRendererBackend()}"
        )
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (!NativeBridge.loaded) return
        updateInsets(ViewCompat.getRootWindowInsets(window.decorView), notifyNative = false)
        val density = resources.displayMetrics.density.coerceAtLeast(1f)
        nativeBridge.nativeSurfaceChanged(
            holder.surface,
            width.coerceAtLeast(1),
            height.coerceAtLeast(1),
            density,
            safeTopDp,
            safeBottomDp
        )
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        if (NativeBridge.loaded) {
            nativeBridge.nativeSurfaceDestroyed()
        }
    }

    // NativeHostDelegate implementation
    override fun requestVsyncFrame() {
        if (vsyncScheduled.compareAndSet(false, true)) {
            mainHandler.post {
                Choreographer.getInstance().postFrameCallback(vsyncCallback)
            }
        }
    }

    override fun scheduleTimer(delayMs: Int) {
        mainHandler.removeCallbacks(timerRunnable)
        if (delayMs > 0) {
            mainHandler.postDelayed(timerRunnable, delayMs.toLong())
        }
    }

    override fun setClipboardText(text: String) {
        mainHandler.post {
            val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@post
            cm.setPrimaryClip(ClipData.newPlainText("cclash", text))
        }
    }

    override fun getClipboardText(): String? {
        return PlatformHostBridge.getClipboardText().ifEmpty { null }
    }

    override fun startVpn(
        runtimeYamlPath: String,
        controllerAddr: String,
        secret: String,
        scopeMode: Int,
        packagesCsv: String,
        ipv6Enabled: Boolean,
        tunMtu: Int,
        activeNode: String
    ): String {
        if (vpnServiceMessenger == null) {
            runCatching {
                bindService(
                    Intent(this, CClashVpnService::class.java),
                    vpnConnection,
                    Context.BIND_AUTO_CREATE
                )
            }
        }
        val req = PendingVpnStart(
            runtimeYamlPath, controllerAddr, secret, scopeMode, packagesCsv, ipv6Enabled, tunMtu, activeNode
        )
        val prep = VpnService.prepare(this)
        if (prep != null) {
            pendingVpnStart = req
            mainHandler.post { vpnPermissionLauncher.launch(prep) }
            return ""
        }
        maybeRequestNotificationPermission()
        launchVpnService(req)
        return ""
    }

    private fun launchVpnService(req: PendingVpnStart) {
        val intent = Intent(this, CClashVpnService::class.java).apply {
            action = CClashVpnService.ACTION_START
            putExtra(CClashVpnService.EXTRA_YAML_PATH, req.runtimeYamlPath)
            putExtra(CClashVpnService.EXTRA_CONTROLLER_ADDR, req.controllerAddr)
            putExtra(CClashVpnService.EXTRA_SECRET, req.secret)
            putExtra(CClashVpnService.EXTRA_SCOPE_MODE, req.scopeMode)
            putExtra(CClashVpnService.EXTRA_PACKAGES_CSV, req.packagesCsv)
            putExtra(CClashVpnService.EXTRA_IPV6_ENABLED, req.ipv6Enabled)
            putExtra(CClashVpnService.EXTRA_TUN_MTU, req.tunMtu)
            putExtra(CClashVpnService.EXTRA_ACTIVE_NODE, req.activeNode)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            startForegroundService(intent)
        } else {
            startService(intent)
        }
    }

    override fun stopVpn() {
        val intent = Intent(this, CClashVpnService::class.java).apply {
            action = CClashVpnService.ACTION_STOP
        }
        startService(intent)
    }

    override fun reloadVpn(runtimeYamlPath: String): String {
        val intent = Intent(this, CClashVpnService::class.java).apply {
            action = CClashVpnService.ACTION_RELOAD
            putExtra(CClashVpnService.EXTRA_YAML_PATH, runtimeYamlPath)
        }
        startService(intent)
        return ""
    }

    override fun isVpnRunning(): Boolean = vpnRunning

    override fun updateVpnNotification(downBps: Long, upBps: Long, connCount: Int, activeNode: String) {
        val m = vpnServiceMessenger ?: return
        runCatching {
            val msg = Message.obtain(null, CClashVpnService.MSG_UPDATE_NOTIFICATION).apply {
                data = Bundle().apply {
                    putLong(CClashVpnService.KEY_DOWN_BPS, downBps)
                    putLong(CClashVpnService.KEY_UP_BPS, upBps)
                    putInt(CClashVpnService.KEY_CONN_COUNT, connCount)
                    putString(CClashVpnService.KEY_ACTIVE_NODE, activeNode)
                }
            }
            m.send(msg)
        }
    }

    override fun openPerAppPicker(mode: Int, packagesJson: String) {
        mainHandler.post {
            if (isDestroyed || supportFragmentManager.isStateSaved ||
                supportFragmentManager.findFragmentByTag(PerAppPickerSheet.RESULT) != null) return@post
            PerAppPickerSheet.newInstance(mode, packagesJson, activeDark, accent)
                .show(supportFragmentManager, PerAppPickerSheet.RESULT)
        }
    }

    override fun openTextPrompt(promptId: String, title: String, hint: String, initialValue: String) {
        mainHandler.post {
            val dp = resources.displayMetrics.density
            fun px(v: Int) = (v * dp).toInt()
            if (isFinishing || isDestroyed) return@post
            promptDialog?.dismiss()
            val dialog = BottomSheetDialog(this)
            promptDialog = dialog
            val password = promptId == "webdav_pass"
            val multiline = promptId.startsWith("yaml_")
            val box = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(px(20), px(18), px(20), px(20))
            }
            val titleTv = TextView(this).apply {
                text = title
                textSize = 16f
                setTypeface(typeface, Typeface.BOLD)
            }
            val input = EditText(this).apply {
                this.hint = hint
                inputType = when {
                    password -> InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
                    multiline -> InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE
                    promptId.endsWith("_url") -> InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
                    else -> InputType.TYPE_CLASS_TEXT
                }
                imeOptions = if (multiline) {
                    EditorInfo.IME_FLAG_NO_EXTRACT_UI
                } else {
                    EditorInfo.IME_ACTION_DONE or EditorInfo.IME_FLAG_NO_EXTRACT_UI
                }
                if (password) importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
                if (multiline) {
                    isSingleLine = false
                    minLines = 5
                    maxLines = 10
                    typeface = Typeface.MONOSPACE
                    gravity = Gravity.TOP or Gravity.START
                    isVerticalScrollBarEnabled = true
                } else {
                    isSingleLine = true
                }
                setText(initialValue)
                setSelection(initialValue.length)
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = px(12)
                    bottomMargin = px(14)
                }
            }
            val confirmBtn = MaterialButton(this).apply {
                text = "确定"
                setOnClickListener {
                    val value = input.text?.toString().orEmpty()
                    dialog.dismiss()
                    if (NativeBridge.loaded) {
                        nativeBridge.nativeOnTextPromptResult(promptId, value)
                    }
                }
            }
            if (!multiline) {
                input.setOnEditorActionListener { _, actionId, _ ->
                    actionId == EditorInfo.IME_ACTION_DONE && confirmBtn.performClick()
                }
            }
            box.addView(titleTv)
            box.addView(input)
            box.addView(confirmBtn)
            dialog.setContentView(box)
            dialog.window?.apply {
                setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE)
                if (password) addFlags(WindowManager.LayoutParams.FLAG_SECURE)
            }
            stylePrompt = {
                val colors = FluentColors(activeDark, accent)
                box.setBackgroundColor(colors.card)
                titleTv.setTextColor(colors.text)
                colors.styleInput(input)
                colors.styleButton(confirmBtn)
                dialog.findViewById<View>(com.google.android.material.R.id.design_bottom_sheet)
                    ?.setBackgroundColor(colors.card)
            }
            dialog.setOnDismissListener {
                if (promptDialog === dialog) {
                    promptDialog = null
                    stylePrompt = null
                }
            }
            dialog.setOnShowListener {
                stylePrompt?.invoke()
                input.requestFocus()
                input.post { dialog.window?.let { WindowInsetsControllerCompat(it, input).show(WindowInsetsCompat.Type.ime()) } }
            }
            dialog.show()
        }
    }

    override fun openFilePicker() {
        mainHandler.post {
            filePickerLauncher.launch(arrayOf("text/*", "application/x-yaml", "application/octet-stream", "*/*"))
        }
    }

    override fun exportFileSaf(suggestedName: String, tempFilePath: String) {
        mainHandler.post {
            if (isFinishing || isDestroyed) return@post
            val src = File(tempFilePath)
            if (!src.isFile) {
                showToast("导出源文件不存在")
                return@post
            }
            pendingExportTempPath = tempFilePath
            runCatching {
                exportSafLauncher.launch(suggestedName.ifBlank { src.name })
            }.onFailure {
                pendingExportTempPath = null
                showToast("无法打开文件保存器: ${it.message}")
            }
        }
    }

    override fun openBackupZipPicker() {
        mainHandler.post {
            if (isFinishing || isDestroyed) return@post
            runCatching {
                importBackupZipLauncher.launch(
                    arrayOf("application/zip", "application/x-zip-compressed", "application/octet-stream", "*/*")
                )
            }.onFailure {
                showToast("无法打开备份文件选择器: ${it.message}")
            }
        }
    }

    override fun installApk(apkPath: String) {
        mainHandler.post {
            if (isFinishing || isDestroyed) return@post
            val apkFile = File(apkPath)
            val canonicalFilesDir = runCatching { filesDir.canonicalPath }.getOrDefault(filesDir.absolutePath)
            val canonicalApk = runCatching { apkFile.canonicalPath }.getOrDefault(apkFile.absolutePath)
            if (!apkFile.isFile || !canonicalApk.startsWith(canonicalFilesDir + File.separator)) {
                showToast("安装包文件无效或不存在")
                return@post
            }
            runCatching {
                val uri = FileProvider.getUriForFile(this, "$packageName.fileprovider", apkFile)
                val intent = Intent(Intent.ACTION_VIEW).apply {
                    setDataAndType(uri, "application/vnd.android.package-archive")
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                }
                startActivity(intent)
            }.onFailure {
                showToast("拉起安装包失败: ${it.message}")
            }
        }
    }

    override fun scheduleBackgroundJobs(subHours: Int, syncHours: Int, geoHours: Int, autoStartBoot: Boolean) {
        CClashJobService.scheduleOrCancel(
            applicationContext,
            subHours,
            syncHours,
            geoHours,
            autoStartBoot
        )
    }

    override fun copyToClipboard(text: String) {
        mainHandler.post {
            val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@post
            cm.setPrimaryClip(ClipData.newPlainText("cclash", text))
            Toast.makeText(this, "已复制", Toast.LENGTH_SHORT).show()
        }
    }

    override fun notifyThemeChanged(isDark: Boolean) {
        activeDark = isDark
        mainHandler.post {
            if (isDestroyed) return@post
            stylePrompt?.invoke()
            (supportFragmentManager.findFragmentByTag(PerAppPickerSheet.RESULT) as? PerAppPickerSheet)
                ?.updateTheme(activeDark, accent)
            val controller = WindowInsetsControllerCompat(window, window.decorView)
            controller.isAppearanceLightStatusBars = !activeDark
            controller.isAppearanceLightNavigationBars = !activeDark
        }
    }

    override fun showToast(message: String) {
        mainHandler.post {
            Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
        }
    }

    private fun resolveFileName(uri: Uri): String {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) {
                val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0) return c.getString(idx).orEmpty()
            }
        }
        return "imported.yaml"
    }
}
