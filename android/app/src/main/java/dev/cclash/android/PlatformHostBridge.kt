package dev.cclash.android

import android.content.ClipboardManager
import android.content.Context
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import android.util.LruCache
import androidx.annotation.Keep
import okhttp3.MediaType.Companion.toMediaTypeOrNull
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody
import okhttp3.RequestBody.Companion.toRequestBody
import okio.BufferedSink
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.net.InetSocketAddress
import java.net.Proxy
import java.security.KeyStore
import java.security.MessageDigest
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

@Keep
data class AppBadgeResult(
    val label: String,
    val bgraBytes: ByteArray,
    val width: Int,
    val height: Int
) {
    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is AppBadgeResult) return false
        return label == other.label &&
            width == other.width &&
            height == other.height &&
            bgraBytes.contentEquals(other.bgraBytes)
    }

    override fun hashCode(): Int {
        var result = label.hashCode()
        result = 31 * result + bgraBytes.contentHashCode()
        result = 31 * result + width
        result = 31 * result + height
        return result
    }
}

class HttpBridgeResult(
    @JvmField val ok: Boolean,
    @JvmField val statusCode: Int,
    @JvmField val bodyBytes: ByteArray,
    @JvmField val headersText: String,
    @JvmField val etag: String,
    @JvmField val error: String,
    @JvmField val bytesWritten: Long,
    @JvmField val sha256Hex: String
)

@Keep
object PlatformHostBridge {
    private const val KEYSTORE_PROVIDER = "AndroidKeyStore"
    private const val KEY_ALIAS = "cclash_secret_vault_v1"
    private const val GCM_TAG_BITS = 128

    @Volatile
    private var appContext: Context? = null

    private val appBadgeCache = LruCache<String, AppBadgeResult>(128)

    fun init(context: Context) {
        appContext = context.applicationContext
    }

    private fun straightBgra(bitmap: Bitmap): ByteArray {
        // getPixels returns straight ARGB ints even for a premultiplied Canvas.
        val pixels = IntArray(bitmap.width * bitmap.height)
        bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
        val bgra = ByteArray(pixels.size * 4)
        var idx = 0
        for (argb in pixels) {
            bgra[idx++] = argb.toByte()
            bgra[idx++] = (argb ushr 8).toByte()
            bgra[idx++] = (argb ushr 16).toByte()
            bgra[idx++] = (argb ushr 24).toByte()
        }
        return bgra
    }

    @Keep
    @JvmStatic
    fun decodeImageToBgra(bytes: ByteArray, targetSizePx: Int): ByteArray? {
        if (bytes.isEmpty() || targetSizePx !in 16..128) return null
        val opts = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts)
        if (opts.outWidth !in 1..4096 || opts.outHeight !in 1..4096) return null
        opts.inJustDecodeBounds = false
        opts.inSampleSize = 1
        val longest = maxOf(opts.outWidth, opts.outHeight)
        while (longest / opts.inSampleSize >= targetSizePx * 2) opts.inSampleSize *= 2
        val src = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts) ?: return null
        try {
            val dst = Bitmap.createBitmap(targetSizePx, targetSizePx, Bitmap.Config.ARGB_8888)
            try {
                val scale = targetSizePx.toFloat() / maxOf(src.width, src.height)
                val x = (targetSizePx - src.width * scale) / 2f
                val y = (targetSizePx - src.height * scale) / 2f
                val rect = RectF(x, y, targetSizePx - x, targetSizePx - y)
                Canvas(dst).drawBitmap(src, null, rect, Paint(Paint.FILTER_BITMAP_FLAG))
                return straightBgra(dst)
            } finally {
                dst.recycle()
            }
        } finally {
            src.recycle()
        }
    }

    @Keep
    @JvmStatic
    fun resolveAppBadge(packageName: String, sizePx: Int): AppBadgeResult {
        val pkg = packageName.trim()
        if (pkg.isEmpty()) {
            return AppBadgeResult("", ByteArray(0), 0, 0)
        }
        val s = sizePx.coerceIn(24, 128)
        val key = "$pkg@$s"
        appBadgeCache.get(key)?.let { return it }

        val ctx = appContext ?: return AppBadgeResult("", ByteArray(0), 0, 0)
        return try {
            val pm = ctx.packageManager
            val info = pm.getApplicationInfo(pkg, 0)
            val label = pm.getApplicationLabel(info)?.toString()?.trim().orEmpty()
            val drawable = pm.getApplicationIcon(info)
            val bitmap = Bitmap.createBitmap(s, s, Bitmap.Config.ARGB_8888)
            val bgra = try {
                drawable.setBounds(0, 0, s, s)
                drawable.draw(Canvas(bitmap))
                straightBgra(bitmap)
            } finally {
                bitmap.recycle()
            }
            val result = AppBadgeResult(label, bgra, s, s)
            appBadgeCache.put(key, result)
            result
        } catch (_: PackageManager.NameNotFoundException) {
            val empty = AppBadgeResult("", ByteArray(0), 0, 0)
            appBadgeCache.put(key, empty)
            empty
        } catch (_: Throwable) {
            AppBadgeResult("", ByteArray(0), 0, 0)
        }
    }

    @Keep
    @JvmStatic
    fun getClipboardText(): String {
        val ctx = appContext ?: return ""
        fun readClip(): String = runCatching {
            val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@runCatching ""
            val clip = cm.primaryClip ?: return@runCatching ""
            if (clip.itemCount <= 0) return@runCatching ""
            clip.getItemAt(0)?.coerceToText(ctx)?.toString().orEmpty()
        }.getOrDefault("")

        if (Looper.myLooper() == Looper.getMainLooper()) {
            return readClip()
        }
        val latch = CountDownLatch(1)
        var text = ""
        Handler(Looper.getMainLooper()).post {
            try {
                text = readClip()
            } finally {
                latch.countDown()
            }
        }
        runCatching { latch.await(500, TimeUnit.MILLISECONDS) }
        return text
    }

    @Keep
    @JvmStatic
    fun getDeviceAbi(): String = Build.SUPPORTED_ABIS.firstOrNull() ?: "arm64-v8a"

    private val baseClient: OkHttpClient = OkHttpClient.Builder()
        .followRedirects(true)
        .followSslRedirects(true)
        .build()

    private fun buildClient(proxyPort: Int, timeoutMs: Int, followRedirects: Boolean = true): OkHttpClient {
        val tMs = timeoutMs.coerceIn(1000, 120_000).toLong()
        val builder = baseClient.newBuilder()
            .connectTimeout(tMs, TimeUnit.MILLISECONDS)
            .readTimeout(tMs, TimeUnit.MILLISECONDS)
            .writeTimeout(tMs, TimeUnit.MILLISECONDS)
            .followRedirects(followRedirects)
            .followSslRedirects(followRedirects)
        if (proxyPort in 1..65535) {
            builder.proxy(Proxy(Proxy.Type.HTTP, InetSocketAddress("127.0.0.1", proxyPort)))
        } else {
            builder.proxy(Proxy.NO_PROXY)
        }
        return builder.build()
    }

    fun httpSend(
        method: String,
        url: String,
        userAgent: String,
        headersText: String,
        bodyBytes: ByteArray?,
        proxyPort: Int,
        timeoutMs: Int,
        maxResponseBytes: Int,
        followRedirects: Boolean
    ): HttpBridgeResult {
        return try {
            val client = buildClient(proxyPort, timeoutMs, followRedirects)
            val reqBuilder = Request.Builder().url(url)
            if (userAgent.isNotEmpty()) {
                reqBuilder.header("User-Agent", userAgent)
            }
            var contentTypeHeader: String? = null
            headersText.lineSequence().forEach { line ->
                val idx = line.indexOf(':')
                if (idx > 0) {
                    val k = line.substring(0, idx).trim()
                    val v = line.substring(idx + 1).trim()
                    if (k.isNotEmpty()) {
                        if (k.equals("Content-Type", ignoreCase = true)) {
                            contentTypeHeader = v
                            reqBuilder.header(k, v)
                        } else if (k.equals("User-Agent", ignoreCase = true)) {
                            reqBuilder.header(k, v)
                        } else {
                            reqBuilder.addHeader(k, v)
                        }
                    }
                }
            }
            val upper = method.uppercase()
            val mediaType = (contentTypeHeader ?: "application/octet-stream").toMediaTypeOrNull()
            val reqBody = when (upper) {
                "GET", "HEAD" -> null
                // A lost response does not mean a conditional WebDAV write failed.
                // Leave the next revision check to the sync operation.
                "PUT" -> object : RequestBody() {
                    private val bytes = bodyBytes ?: ByteArray(0)
                    override fun contentType() = mediaType
                    override fun contentLength() = bytes.size.toLong()
                    override fun isOneShot() = true
                    override fun writeTo(sink: BufferedSink) {
                        sink.write(bytes)
                    }
                }
                "POST", "PATCH", "PROPPATCH", "REPORT" -> (bodyBytes ?: ByteArray(0)).toRequestBody(mediaType)
                else -> if (bodyBytes != null && bodyBytes.isNotEmpty()) bodyBytes.toRequestBody(mediaType) else null
            }
            reqBuilder.method(upper, reqBody)

            client.newCall(reqBuilder.build()).execute().use { resp ->
                val limit = if (maxResponseBytes > 0) maxResponseBytes else 4 * 1024 * 1024
                val rawBytes = resp.body?.byteStream()?.use { input ->
                    val out = ByteArrayOutputStream()
                    val buf = ByteArray(16 * 1024)
                    var total = 0
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        total += n
                        if (total > limit) {
                            throw IllegalStateException("HTTP response exceeded maximum allowed size ($limit bytes)")
                        }
                        out.write(buf, 0, n)
                    }
                    out.toByteArray()
                } ?: ByteArray(0)
                val respHeaders = StringBuilder()
                for (i in 0 until resp.headers.size) {
                    respHeaders.append(resp.headers.name(i))
                        .append(": ")
                        .append(resp.headers.value(i))
                        .append('\n')
                }
                HttpBridgeResult(
                    ok = true,
                    statusCode = resp.code,
                    bodyBytes = rawBytes,
                    headersText = respHeaders.toString(),
                    etag = resp.header("ETag") ?: "",
                    error = "",
                    bytesWritten = rawBytes.size.toLong(),
                    sha256Hex = ""
                )
            }
        } catch (t: Throwable) {
            HttpBridgeResult(false, 0, ByteArray(0), "", "", t.message ?: t.javaClass.simpleName, 0L, "")
        }
    }

    fun httpDownload(
        url: String,
        destPath: String,
        userAgent: String,
        proxyPort: Int,
        timeoutMs: Int
    ): HttpBridgeResult {
        return try {
            val client = buildClient(proxyPort, timeoutMs, true)
            val req = Request.Builder().url(url).apply {
                if (userAgent.isNotEmpty()) header("User-Agent", userAgent)
            }.build()

            client.newCall(req).execute().use { resp ->
                val body = resp.body
                    ?: return HttpBridgeResult(false, resp.code, ByteArray(0), "", "", "Empty response body", 0L, "")
                val outFile = File(destPath)
                outFile.parentFile?.mkdirs()
                val md = MessageDigest.getInstance("SHA-256")
                var total = 0L
                body.byteStream().use { input ->
                    FileOutputStream(outFile).use { output ->
                        val buf = ByteArray(16 * 1024)
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            output.write(buf, 0, n)
                            md.update(buf, 0, n)
                            total += n
                        }
                    }
                }
                val hex = md.digest().joinToString("") { "%02x".format(it) }
                HttpBridgeResult(true, resp.code, ByteArray(0), "", resp.header("ETag") ?: "", "", total, hex)
            }
        } catch (t: Throwable) {
            HttpBridgeResult(false, 0, ByteArray(0), "", "", t.message ?: t.javaClass.simpleName, 0L, "")
        }
    }

    private fun getOrCreateKey(): SecretKey {
        val ks = KeyStore.getInstance(KEYSTORE_PROVIDER).apply { load(null) }
        val existing = ks.getKey(KEY_ALIAS, null) as? SecretKey
        if (existing != null) return existing
        val gen = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE_PROVIDER)
        val spec = KeyGenParameterSpec.Builder(
            KEY_ALIAS,
            KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
        )
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setKeySize(256)
            .build()
        gen.init(spec)
        return gen.generateKey()
    }

    fun protectSecret(plaintext: String): String {
        return try {
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(Cipher.ENCRYPT_MODE, getOrCreateKey())
            val iv = cipher.iv
            val enc = cipher.doFinal(plaintext.toByteArray(Charsets.UTF_8))
            val combined = ByteArray(1 + iv.size + enc.size)
            combined[0] = iv.size.toByte()
            System.arraycopy(iv, 0, combined, 1, iv.size)
            System.arraycopy(enc, 0, combined, 1 + iv.size, enc.size)
            Base64.encodeToString(combined, Base64.NO_WRAP)
        } catch (_: Throwable) {
            ""
        }
    }

    fun unprotectSecret(b64Cipher: String): String {
        return try {
            val combined = Base64.decode(b64Cipher, Base64.NO_WRAP)
            if (combined.size < 14) return ""
            val ivLen = combined[0].toInt() and 0xFF
            if (combined.size <= 1 + ivLen) return ""
            val iv = combined.copyOfRange(1, 1 + ivLen)
            val enc = combined.copyOfRange(1 + ivLen, combined.size)
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(Cipher.DECRYPT_MODE, getOrCreateKey(), GCMParameterSpec(GCM_TAG_BITS, iv))
            String(cipher.doFinal(enc), Charsets.UTF_8)
        } catch (_: Throwable) {
            ""
        }
    }
}
