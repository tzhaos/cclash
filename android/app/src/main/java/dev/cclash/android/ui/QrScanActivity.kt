package dev.cclash.android.ui

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ImageFormat
import android.graphics.Paint
import android.graphics.SurfaceTexture
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.media.ImageReader
import android.net.InetAddresses
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.text.InputType
import android.util.Base64
import android.util.Size
import android.view.Gravity
import android.view.Surface
import android.view.TextureView
import android.view.View
import android.view.ViewGroup
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.lifecycleScope
import com.google.android.material.button.MaterialButton
import com.google.android.material.tabs.TabLayout
import com.google.zxing.BarcodeFormat
import com.google.zxing.BinaryBitmap
import com.google.zxing.DecodeHintType
import com.google.zxing.MultiFormatReader
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.RGBLuminanceSource
import com.google.zxing.common.GlobalHistogramBinarizer
import com.google.zxing.common.HybridBinarizer
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import java.io.ByteArrayOutputStream
import java.net.Inet4Address
import java.net.Inet6Address
import java.net.Proxy
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

class QrScanActivity : AppCompatActivity() {
    companion object {
        const val EXTRA_RESULT_TYPE = "result_type"
        const val EXTRA_SCAN_URL = "scan_url"
        const val RESULT_TYPE_URL = "url"
        const val RESULT_TYPE_SYNC_ZIP = "sync_zip"

        private const val EXTRA_DARK = "dark"
        private const val EXTRA_ACCENT = "accent"
        private const val MAX_TRANSFER_BYTES = 32 * 1024 * 1024

        private val pendingSyncZip = AtomicReference<ByteArray?>(null)

        fun consumePendingSyncZip(): ByteArray? = pendingSyncZip.getAndSet(null)

        fun newIntent(context: Context, isDark: Boolean, accent: Int): Intent {
            return Intent(context, QrScanActivity::class.java).apply {
                putExtra(EXTRA_DARK, isDark)
                putExtra(EXTRA_ACCENT, accent)
            }
        }
    }

    private lateinit var colors: FluentColors
    private lateinit var textureView: TextureView
    private lateinit var statusView: TextView
    private lateinit var permissionBtn: MaterialButton

    private var cameraThread: HandlerThread? = null
    private var cameraHandler: Handler? = null
    private var cameraDevice: CameraDevice? = null
    private var captureSession: CameraCaptureSession? = null
    private var imageReader: ImageReader? = null
    private val handlingResult = AtomicBoolean(false)
    @Volatile
    private var lastDecodeMs: Long = 0L

    private val qrReader = MultiFormatReader().apply {
        setHints(
            mapOf(
                DecodeHintType.POSSIBLE_FORMATS to listOf(BarcodeFormat.QR_CODE),
                DecodeHintType.TRY_HARDER to true,
                DecodeHintType.CHARACTER_SET to "UTF-8"
            )
        )
    }

    private val lanClient = OkHttpClient.Builder()
        .proxy(Proxy.NO_PROXY)
        .connectTimeout(10, TimeUnit.SECONDS)
        .readTimeout(15, TimeUnit.SECONDS)
        .writeTimeout(10, TimeUnit.SECONDS)
        .followRedirects(false)
        .build()

    private val cameraPermissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (granted) {
                permissionBtn.visibility = View.GONE
                statusView.text = "将二维码置于框内"
                tryStartCamera()
            } else {
                permissionBtn.visibility = View.VISIBLE
                statusView.text = "未授予相机权限，可从相册选择或粘贴链接"
            }
        }

    private val galleryPickerLauncher =
        registerForActivityResult(ActivityResultContracts.GetContent()) { uri: Uri? ->
            if (uri == null || handlingResult.get()) return@registerForActivityResult
            decodeFromGalleryUri(uri)
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        val isDark = intent.getBooleanExtra(EXTRA_DARK, false)
        val accent = intent.getIntExtra(EXTRA_ACCENT, 0)
        colors = FluentColors(isDark, accent)

        WindowInsetsControllerCompat(window, window.decorView).apply {
            isAppearanceLightStatusBars = !isDark
            isAppearanceLightNavigationBars = !isDark
        }

        buildUi()
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
            permissionBtn.visibility = View.GONE
        } else {
            cameraPermissionLauncher.launch(Manifest.permission.CAMERA)
        }
    }

    override fun onResume() {
        super.onResume()
        startCameraThread()
        if (textureView.isAvailable &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED
        ) {
            tryStartCamera()
        }
    }

    override fun onPause() {
        stopCamera()
        stopCameraThread()
        super.onPause()
    }

    private fun buildUi() {
        val dp = resources.displayMetrics.density
        fun px(v: Int) = (v * dp).toInt()

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(colors.canvas)
            layoutParams = ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        }

        ViewCompat.setOnApplyWindowInsetsListener(root) { v, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            v.setPadding(px(16), bars.top + px(8), px(16), bars.bottom + px(16))
            insets
        }

        // Top Bar: Back + 扫码导入
        val topBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, px(4), 0, px(10))
        }
        val backBtn = TextView(this).apply {
            text = "←"
            textSize = 20f
            setTextColor(colors.text)
            setPadding(px(6), px(6), px(14), px(6))
            setOnClickListener { finish() }
        }
        val titleTv = TextView(this).apply {
            text = "扫码导入"
            textSize = 18f
            setTypeface(typeface, Typeface.BOLD)
            setTextColor(colors.text)
        }
        topBar.addView(backBtn)
        topBar.addView(titleTv)
        root.addView(topBar)

        // 2-mode header tabs (auto-detects both formats seamlessly)
        val tabs = TabLayout(this).apply {
            setBackgroundColor(colors.card)
            setTabTextColors(colors.secondary, colors.accent)
            setSelectedTabIndicatorColor(colors.accent)
            addTab(newTab().setText("订阅二维码"))
            addTab(newTab().setText("电脑局域网传输码"))
            addOnTabSelectedListener(object : TabLayout.OnTabSelectedListener {
                override fun onTabSelected(tab: TabLayout.Tab?) {
                    if (!handlingResult.get()) {
                        statusView.text = if (tab?.position == 1) {
                            "扫描电脑端局域网传输二维码"
                        } else {
                            "扫描订阅链接或局域网传输二维码"
                        }
                    }
                }
                override fun onTabUnselected(tab: TabLayout.Tab?) {}
                override fun onTabReselected(tab: TabLayout.Tab?) {}
            })
        }
        root.addView(tabs)

        // Viewfinder Card
        val previewCard = FrameLayout(this).apply {
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = px(18).toFloat()
                setColor(Color.parseColor("#182232"))
            }
            clipToOutline = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f
            ).apply {
                topMargin = px(14)
                bottomMargin = px(14)
            }
        }

        textureView = TextureView(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
            surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                override fun onSurfaceTextureAvailable(st: SurfaceTexture, w: Int, h: Int) {
                    if (ContextCompat.checkSelfPermission(this@QrScanActivity, Manifest.permission.CAMERA)
                        == PackageManager.PERMISSION_GRANTED
                    ) {
                        tryStartCamera()
                    }
                }
                override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, w: Int, h: Int) {}
                override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
                    stopCamera()
                    return true
                }
                override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}
            }
        }
        previewCard.addView(textureView)
        previewCard.addView(ViewfinderOverlay(this, colors.accent))

        permissionBtn = MaterialButton(this).apply {
            text = "授权相机"
            visibility = View.GONE
            colors.styleButton(this)
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER
            )
            setOnClickListener { cameraPermissionLauncher.launch(Manifest.permission.CAMERA) }
        }
        previewCard.addView(permissionBtn)
        root.addView(previewCard)

        statusView = TextView(this).apply {
            text = "扫描订阅链接或局域网传输二维码"
            textSize = 13f
            gravity = Gravity.CENTER
            setTextColor(colors.secondary)
            setPadding(0, 0, 0, px(12))
        }
        root.addView(statusView)

        // Bottom Actions: Gallery + Manual Paste
        val actionsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        val galleryBtn = MaterialButton(this).apply {
            text = "从相册选择"
            colors.styleButton(this)
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = px(8)
            }
            setOnClickListener { galleryPickerLauncher.launch("image/*") }
        }
        val pasteBtn = MaterialButton(this).apply {
            text = "手动粘贴"
            backgroundTintList = android.content.res.ColorStateList.valueOf(colors.card)
            setTextColor(colors.text)
            strokeColor = android.content.res.ColorStateList.valueOf(colors.inactive)
            strokeWidth = px(1)
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginStart = px(8)
            }
            setOnClickListener { openManualInputDialog() }
        }
        actionsRow.addView(galleryBtn)
        actionsRow.addView(pasteBtn)
        root.addView(actionsRow)

        setContentView(root)
    }

    private fun openManualInputDialog() {
        val input = EditText(this).apply {
            hint = "cclash-sync://v1?... 或 https://..."
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
            isSingleLine = true
            colors.styleInput(this)
        }
        AlertDialog.Builder(this)
            .setTitle("粘贴传输码或链接")
            .setView(input)
            .setNegativeButton("取消", null)
            .setPositiveButton("确定") { _, _ ->
                val text = input.text?.toString()?.trim().orEmpty()
                if (text.isNotEmpty()) {
                    handleDecodedText(text)
                }
            }
            .show()
    }

    private fun startCameraThread() {
        if (cameraThread != null) return
        cameraThread = HandlerThread("QrCameraThread").apply { start() }
        cameraHandler = Handler(cameraThread!!.looper)
    }

    private fun stopCameraThread() {
        cameraThread?.quitSafely()
        runCatching { cameraThread?.join(300) }
        cameraThread = null
        cameraHandler = null
    }

    @SuppressLint("MissingPermission")
    private fun tryStartCamera() {
        if (cameraDevice != null || !textureView.isAvailable) return
        val mgr = getSystemService(Context.CAMERA_SERVICE) as? CameraManager ?: return
        val cameraId = runCatching {
            mgr.cameraIdList.firstOrNull { id ->
                mgr.getCameraCharacteristics(id).get(CameraCharacteristics.LENS_FACING) ==
                    CameraCharacteristics.LENS_FACING_BACK
            } ?: mgr.cameraIdList.firstOrNull()
        }.getOrNull()

        if (cameraId == null) {
            statusView.text = "当前设备无可用相机，请使用相册选择或手动粘贴"
            return
        }

        val handler = cameraHandler ?: return
        runCatching {
            val chars = mgr.getCameraCharacteristics(cameraId)
            val map = chars.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)
            val yuvSize = map?.getOutputSizes(ImageFormat.YUV_420_888)
                ?.filter { it.width in 480..1280 && it.height in 360..960 }
                ?.minByOrNull { kotlin.math.abs(it.width * it.height - 640 * 480) }
                ?: Size(640, 480)

            imageReader?.close()
            imageReader = ImageReader.newInstance(yuvSize.width, yuvSize.height, ImageFormat.YUV_420_888, 2).apply {
                setOnImageAvailableListener({ reader ->
                    val img = runCatching { reader.acquireLatestImage() }.getOrNull() ?: return@setOnImageAvailableListener
                    try {
                        val now = System.currentTimeMillis()
                        if (!handlingResult.get() && now - lastDecodeMs >= 240L) {
                            lastDecodeMs = now
                            decodeYuvImage(img)?.let { decoded ->
                                runOnUiThread { handleDecodedText(decoded) }
                            }
                        }
                    } finally {
                        img.close()
                    }
                }, handler)
            }

            mgr.openCamera(cameraId, object : CameraDevice.StateCallback() {
                override fun onOpened(camera: CameraDevice) {
                    cameraDevice = camera
                    createPreviewSession(camera)
                }
                override fun onDisconnected(camera: CameraDevice) {
                    camera.close()
                    if (cameraDevice === camera) cameraDevice = null
                }
                override fun onError(camera: CameraDevice, error: Int) {
                    camera.close()
                    if (cameraDevice === camera) cameraDevice = null
                    runOnUiThread { statusView.text = "相机初始化失败，请使用相册选择或手动粘贴" }
                }
            }, handler)
        }.onFailure {
            statusView.text = "无法打开相机，请使用相册选择或手动粘贴"
        }
    }

    private fun createPreviewSession(camera: CameraDevice) {
        val st = textureView.surfaceTexture ?: return
        val reader = imageReader ?: return
        val handler = cameraHandler ?: return
        st.setDefaultBufferSize(reader.width, reader.height)
        val previewSurface = Surface(st)
        val analysisSurface = reader.surface

        runCatching {
            val req = camera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW).apply {
                addTarget(previewSurface)
                addTarget(analysisSurface)
                set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE)
            }
            @Suppress("DEPRECATION")
            camera.createCaptureSession(
                listOf(previewSurface, analysisSurface),
                object : CameraCaptureSession.StateCallback() {
                    override fun onConfigured(session: CameraCaptureSession) {
                        if (cameraDevice == null) {
                            session.close()
                            return
                        }
                        captureSession = session
                        runCatching { session.setRepeatingRequest(req.build(), null, handler) }
                    }
                    override fun onConfigureFailed(session: CameraCaptureSession) {
                        runOnUiThread { statusView.text = "预览启动失败，请使用相册选择或手动粘贴" }
                    }
                },
                handler
            )
        }
    }

    private fun stopCamera() {
        runCatching { captureSession?.close() }
        captureSession = null
        runCatching { cameraDevice?.close() }
        cameraDevice = null
        runCatching { imageReader?.close() }
        imageReader = null
    }

    private fun decodeYuvImage(image: android.media.Image): String? {
        val plane = image.planes.firstOrNull() ?: return null
        val w = image.width
        val h = image.height
        val rowStride = plane.rowStride
        val buf = plane.buffer
        val data = ByteArray(w * h)
        if (rowStride == w) {
            buf.get(data, 0, data.size)
        } else {
            val row = ByteArray(rowStride)
            for (y in 0 until h) {
                val remaining = buf.remaining()
                val toRead = minOf(rowStride, remaining)
                buf.get(row, 0, toRead)
                System.arraycopy(row, 0, data, y * w, minOf(w, toRead))
            }
        }
        val source = PlanarYUVLuminanceSource(data, w, h, 0, 0, w, h, false)
        return runCatching {
            qrReader.decodeWithState(BinaryBitmap(HybridBinarizer(source))).text
        }.getOrNull() ?: runCatching {
            qrReader.decodeWithState(BinaryBitmap(GlobalHistogramBinarizer(source))).text
        }.getOrNull().also { qrReader.reset() }
    }

    private fun decodeFromGalleryUri(uri: Uri) {
        statusView.text = "正在识别图片..."
        lifecycleScope.launch {
            val decoded = withContext(Dispatchers.IO) {
                runCatching {
                    val opts = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                    contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) }
                    if (opts.outWidth <= 0 || opts.outHeight <= 0) return@runCatching null
                    var sample = 1
                    while (maxOf(opts.outWidth, opts.outHeight) / sample > 1600) sample *= 2
                    val decOpts = BitmapFactory.Options().apply {
                        inSampleSize = sample
                        inPreferredConfig = Bitmap.Config.ARGB_8888
                    }
                    val bmp = contentResolver.openInputStream(uri)?.use {
                        BitmapFactory.decodeStream(it, null, decOpts)
                    } ?: return@runCatching null
                    try {
                        val w = bmp.width
                        val h = bmp.height
                        val pixels = IntArray(w * h)
                        bmp.getPixels(pixels, 0, w, 0, 0, w, h)
                        val src = RGBLuminanceSource(w, h, pixels)
                        runCatching {
                            qrReader.decodeWithState(BinaryBitmap(HybridBinarizer(src))).text
                        }.getOrNull() ?: runCatching {
                            qrReader.decodeWithState(BinaryBitmap(GlobalHistogramBinarizer(src))).text
                        }.getOrNull().also { qrReader.reset() }
                    } finally {
                        bmp.recycle()
                    }
                }.getOrNull()
            }
            if (decoded.isNullOrBlank()) {
                statusView.text = "未在图片中识别到二维码"
                Toast.makeText(this@QrScanActivity, "未识别到二维码", Toast.LENGTH_SHORT).show()
            } else {
                handleDecodedText(decoded)
            }
        }
    }

    private fun handleDecodedText(rawText: String) {
        val trimmed = rawText.trim()
        if (trimmed.isEmpty()) return
        if (!handlingResult.compareAndSet(false, true)) return

        if (trimmed.startsWith("cclash-sync://", ignoreCase = true)) {
            fetchAndDecryptLanSync(trimmed)
        } else {
            val res = Intent().apply {
                putExtra(EXTRA_RESULT_TYPE, RESULT_TYPE_URL)
                putExtra(EXTRA_SCAN_URL, trimmed)
            }
            setResult(RESULT_OK, res)
            finish()
        }
    }

    private data class LanSyncParams(
        val hostPort: String,
        val token: String,
        val keyBytes: ByteArray
    )

    private fun parseLanSyncUri(rawUri: String): Result<LanSyncParams> {
        val uri = runCatching { Uri.parse(rawUri) }.getOrNull()
            ?: return Result.failure(IllegalArgumentException("传输码格式无效"))
        if (!uri.scheme.equals("cclash-sync", ignoreCase = true) || uri.host != "v1") {
            return Result.failure(IllegalArgumentException("不支持的传输协议版本"))
        }
        val hostParam = uri.getQueryParameter("host")?.trim().orEmpty()
        val token = uri.getQueryParameter("t")?.trim().orEmpty()
        val keyB64 = uri.getQueryParameter("k")?.trim().orEmpty()
        if (hostParam.isEmpty() || token.isEmpty() || keyB64.isEmpty()) {
            return Result.failure(IllegalArgumentException("传输码缺少必要参数"))
        }
        if (!isValidPrivateLanHostPort(hostParam)) {
            return Result.failure(IllegalArgumentException("仅允许局域网私有地址传输"))
        }
        val keyBytes = runCatching {
            Base64.decode(keyB64, Base64.URL_SAFE or Base64.NO_PADDING or Base64.NO_WRAP)
        }.getOrNull()
        if (keyBytes == null || keyBytes.size != 32) {
            return Result.failure(IllegalArgumentException("传输密钥无效"))
        }
        return Result.success(LanSyncParams(hostParam, token, keyBytes))
    }

    private fun isValidPrivateLanHostPort(hostPort: String): Boolean {
        val ipStr: String
        val portStr: String
        if (hostPort.startsWith("[")) {
            val rb = hostPort.indexOf(']')
            if (rb <= 1 || rb + 2 >= hostPort.length || hostPort[rb + 1] != ':') return false
            ipStr = hostPort.substring(1, rb)
            portStr = hostPort.substring(rb + 2)
        } else {
            val colon = hostPort.lastIndexOf(':')
            if (colon <= 0 || colon != hostPort.indexOf(':')) return false
            ipStr = hostPort.substring(0, colon)
            portStr = hostPort.substring(colon + 1)
        }
        val port = portStr.toIntOrNull() ?: return false
        if (port !in 1..65535) return false
        if (!InetAddresses.isNumericAddress(ipStr)) return false
        val addr = runCatching { InetAddresses.parseNumericAddress(ipStr) }.getOrNull() ?: return false
        return when (addr) {
            is Inet4Address -> {
                val b = addr.address
                val b0 = b[0].toInt() and 0xFF
                val b1 = b[1].toInt() and 0xFF
                b0 == 10 ||
                    (b0 == 172 && b1 in 16..31) ||
                    (b0 == 192 && b1 == 168) ||
                    (b0 == 169 && b1 == 254) ||
                    (b0 == 100 && b1 in 64..127)
            }
            is Inet6Address -> {
                val b0 = addr.address[0].toInt() and 0xFF
                val b1 = addr.address[1].toInt() and 0xFF
                (b0 and 0xFE) == 0xFC || (b0 == 0xFE && (b1 and 0xC0) == 0x80)
            }
            else -> false
        }
    }

    private fun fetchAndDecryptLanSync(rawUri: String) {
        val parsed = parseLanSyncUri(rawUri)
        if (parsed.isFailure) {
            handlingResult.set(false)
            val msg = parsed.exceptionOrNull()?.message ?: "传输码无效"
            statusView.text = msg
            Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
            return
        }
        val params = parsed.getOrThrow()
        statusView.text = "正在从局域网接收配置..."
        lifecycleScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    val reqUrl = "http://${params.hostPort}/transfer?t=${Uri.encode(params.token)}"
                    val req = Request.Builder().url(reqUrl).get().build()
                    val envelope = lanClient.newCall(req).execute().use { resp ->
                        if (resp.code != 200) error("传输已过期或被拒绝 (HTTP ${resp.code})")
                        val body = resp.body ?: error("响应内容为空")
                        body.byteStream().use { inp ->
                            val out = ByteArrayOutputStream()
                            val buf = ByteArray(16 * 1024)
                            var total = 0
                            while (true) {
                                val n = inp.read(buf)
                                if (n <= 0) break
                                total += n
                                if (total > MAX_TRANSFER_BYTES) error("传输文件过大")
                                out.write(buf, 0, n)
                            }
                            out.toByteArray()
                        }
                    }
                    if (envelope.size < 28) error("加密数据包损坏")
                    val iv = envelope.copyOfRange(0, 12)
                    val cipherAndTag = envelope.copyOfRange(12, envelope.size)
                    val cipher = Cipher.getInstance("AES/GCM/NoPadding")
                    cipher.init(
                        Cipher.DECRYPT_MODE,
                        SecretKeySpec(params.keyBytes, "AES"),
                        GCMParameterSpec(128, iv)
                    )
                    val plain = cipher.doFinal(cipherAndTag)
                    if (plain.size < 4 || plain[0] != 0x50.toByte() || plain[1] != 0x4B.toByte()) {
                        error("解密后不是有效的配置压缩包")
                    }
                    plain
                }
            }
            outcome.onSuccess { zipBytes ->
                pendingSyncZip.set(zipBytes)
                val res = Intent().apply {
                    putExtra(EXTRA_RESULT_TYPE, RESULT_TYPE_SYNC_ZIP)
                }
                setResult(RESULT_OK, res)
                finish()
            }.onFailure { err ->
                handlingResult.set(false)
                val msg = err.message ?: "局域网接收失败"
                statusView.text = msg
                Toast.makeText(this@QrScanActivity, msg, Toast.LENGTH_LONG).show()
            }
        }
    }

    private class ViewfinderOverlay(context: Context, accentColor: Int) : View(context) {
        private val framePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = accentColor
            style = Paint.Style.STROKE
            strokeWidth = context.resources.displayMetrics.density * 3f
            strokeCap = Paint.Cap.ROUND
        }
        private val scrimPaint = Paint().apply {
            color = Color.argb(96, 10, 14, 24)
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val size = minOf(width, height) * 0.62f
            val left = (width - size) / 2f
            val top = (height - size) / 2f
            val right = left + size
            val bottom = top + size
            val corner = size * 0.14f

            canvas.drawRect(0f, 0f, width.toFloat(), top, scrimPaint)
            canvas.drawRect(0f, bottom, width.toFloat(), height.toFloat(), scrimPaint)
            canvas.drawRect(0f, top, left, bottom, scrimPaint)
            canvas.drawRect(right, top, width.toFloat(), bottom, scrimPaint)

            // Four corner brackets
            canvas.drawLine(left, top, left + corner, top, framePaint)
            canvas.drawLine(left, top, left, top + corner, framePaint)
            canvas.drawLine(right - corner, top, right, top, framePaint)
            canvas.drawLine(right, top, right, top + corner, framePaint)
            canvas.drawLine(left, bottom - corner, left, bottom, framePaint)
            canvas.drawLine(left, bottom, left + corner, bottom, framePaint)
            canvas.drawLine(right, bottom - corner, right, bottom, framePaint)
            canvas.drawLine(right - corner, bottom, right, bottom, framePaint)
        }
    }
}
