package dev.cclash.android

import android.graphics.Bitmap
import android.graphics.Canvas
import android.view.Surface
import com.caverock.androidsvg.SVG
import com.caverock.androidsvg.SVGParseException
import java.nio.ByteBuffer
import androidx.annotation.Keep

interface NativeHostDelegate {
    fun requestVsyncFrame()
    fun scheduleTimer(delayMs: Int)
    fun setClipboardText(text: String)
    fun getClipboardText(): String?
    fun startVpn(
        runtimeYamlPath: String,
        controllerAddr: String,
        secret: String,
        scopeMode: Int,
        packagesCsv: String,
        ipv6Enabled: Boolean,
        tunMtu: Int,
        activeNode: String
    ): String
    fun stopVpn()
    fun reloadVpn(runtimeYamlPath: String): String
    fun isVpnRunning(): Boolean
    fun updateVpnNotification(downBps: Long, upBps: Long, connCount: Int, activeNode: String)
    fun openPerAppPicker(mode: Int, packagesJson: String)
    fun openTextPrompt(promptId: String, title: String, hint: String, initialValue: String)
    fun openFilePicker()
    fun exportFileSaf(suggestedName: String, tempFilePath: String)
    fun openBackupZipPicker()
    fun installApk(apkPath: String)
    fun scheduleBackgroundJobs(subHours: Int, syncHours: Int, geoHours: Int, autoStartBoot: Boolean)
    fun copyToClipboard(text: String)
    fun notifyThemeChanged(isDark: Boolean)
    fun showToast(message: String)
}

class NativeBridge(private val delegate: NativeHostDelegate) {
    companion object {
        @Volatile
        var loaded: Boolean = false
            private set

        init {
            loaded = try {
                System.loadLibrary("cclash_android")
                true
            } catch (_: UnsatisfiedLinkError) {
                false
            }
        }
    }

    // Callbacks invoked from C++ JNI (android_jni.cpp)
    @Suppress("unused")
    fun requestVsyncFrame() = delegate.requestVsyncFrame()

    @Suppress("unused")
    fun scheduleTimer(delayMs: Int) = delegate.scheduleTimer(delayMs)

    @Suppress("unused")
    fun setClipboardText(text: String) = delegate.setClipboardText(text)

    @Suppress("unused")
    fun getClipboardText(): String? = delegate.getClipboardText()

    @Suppress("unused")
    fun rasterizeSvg(xml: String, width: Int, height: Int): ByteArray? {
        val svg = try {
            SVG.getFromString(xml)
        } catch (_: SVGParseException) {
            return null
        }
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        try {
            svg.renderToCanvas(Canvas(bitmap))
            // Bitmap stores premultiplied RGBA. cgui consumes premultiplied BGRA.
            val bytes = ByteArray(bitmap.byteCount)
            bitmap.copyPixelsToBuffer(ByteBuffer.wrap(bytes))
            for (i in bytes.indices step 4) {
                val red = bytes[i]
                bytes[i] = bytes[i + 2]
                bytes[i + 2] = red
            }
            return bytes
        } finally {
            bitmap.recycle()
        }
    }

    @Suppress("unused")
    fun rasterizeText(
        text: String,
        fontSizePx: Float,
        fontWeight: Int,
        mono: Boolean,
        maxWidthPx: Float,
        ellipsis: Boolean
    ): TextRasterResult? = AndroidTextRasterizer.layoutAndRasterize(
        text, fontSizePx, fontWeight, mono, maxWidthPx, ellipsis
    )

    @Suppress("unused")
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
    ): HttpBridgeResult = PlatformHostBridge.httpSend(
        method, url, userAgent, headersText, bodyBytes, proxyPort, timeoutMs, maxResponseBytes, followRedirects
    )

    @Suppress("unused")
    fun httpDownload(
        url: String,
        destPath: String,
        userAgent: String,
        proxyPort: Int,
        timeoutMs: Int
    ): HttpBridgeResult = PlatformHostBridge.httpDownload(url, destPath, userAgent, proxyPort, timeoutMs)

    @Suppress("unused")
    fun protectSecret(plaintext: String): String = PlatformHostBridge.protectSecret(plaintext)

    @Suppress("unused")
    fun unprotectSecret(b64Cipher: String): String = PlatformHostBridge.unprotectSecret(b64Cipher)

    @Suppress("unused")
    fun startVpn(
        runtimeYamlPath: String,
        controllerAddr: String,
        secret: String,
        scopeMode: Int,
        packagesCsv: String,
        ipv6Enabled: Boolean,
        tunMtu: Int,
        activeNode: String
    ): String = delegate.startVpn(
        runtimeYamlPath, controllerAddr, secret, scopeMode, packagesCsv, ipv6Enabled, tunMtu, activeNode
    )

    @Suppress("unused")
    fun stopVpn() = delegate.stopVpn()

    @Suppress("unused")
    fun reloadVpn(runtimeYamlPath: String): String = delegate.reloadVpn(runtimeYamlPath)

    @Suppress("unused")
    fun isVpnRunning(): Boolean = delegate.isVpnRunning()

    @Suppress("unused")
    fun updateVpnNotification(downBps: Long, upBps: Long, connCount: Int, activeNode: String) =
        delegate.updateVpnNotification(downBps, upBps, connCount, activeNode)

    @Suppress("unused")
    fun openPerAppPicker(mode: Int, packagesJson: String) = delegate.openPerAppPicker(mode, packagesJson)

    @Suppress("unused")
    fun openTextPrompt(promptId: String, title: String, hint: String, initialValue: String) =
        delegate.openTextPrompt(promptId, title, hint, initialValue)

    @Suppress("unused")
    fun openFilePicker() = delegate.openFilePicker()

    @Keep
    @Suppress("unused")
    fun exportFileSaf(suggestedName: String, tempFilePath: String) =
        delegate.exportFileSaf(suggestedName, tempFilePath)

    @Keep
    @Suppress("unused")
    fun openBackupZipPicker() = delegate.openBackupZipPicker()

    @Keep
    @Suppress("unused")
    fun installApk(apkPath: String) = delegate.installApk(apkPath)

    @Keep
    @Suppress("unused")
    fun scheduleBackgroundJobs(subHours: Int, syncHours: Int, geoHours: Int, autoStartBoot: Boolean) =
        delegate.scheduleBackgroundJobs(subHours, syncHours, geoHours, autoStartBoot)

    @Keep
    @Suppress("unused")
    fun copyToClipboard(text: String) = delegate.copyToClipboard(text)

    @Suppress("unused")
    fun notifyThemeChanged(isDark: Boolean) = delegate.notifyThemeChanged(isDark)

    @Suppress("unused")
    fun showToast(message: String) = delegate.showToast(message)

    // Native C++23 entry points
    external fun nativeInit(dataDir: String, deviceName: String, isZh: Boolean, systemDark: Boolean)
    external fun nativeShutdown()
    external fun nativeSurfaceCreated(surface: Surface, width: Int, height: Int, density: Float, safeTop: Float, safeBottom: Float)
    external fun nativeSurfaceChanged(surface: Surface, width: Int, height: Int, density: Float, safeTop: Float, safeBottom: Float)
    external fun nativeSurfaceDestroyed()
    external fun nativeInsetsChanged(safeTop: Float, safeBottom: Float, imeBottom: Float)
    external fun nativeOnVsync()
    external fun nativeOnTimer()
    external fun nativeOnTouch(pointerId: Int, action: Int, xPx: Float, yPx: Float)
    external fun nativeOnBackPressed(): Boolean
    external fun nativeOnSystemDarkChanged(isDark: Boolean)
    external fun nativeOnVpnStateChanged(running: Boolean, ctrlAddr: String, secret: String, version: String)
    external fun nativeOnVpnLog(level: String, message: String)
    external fun nativeOnTrafficTick(upBps: Long, downBps: Long, totalDl: Long, totalUl: Long, connCount: Int)
    external fun nativeOnPerAppResult(mode: Int, packagesJson: String)
    external fun nativeOnTextPromptResult(promptId: String, value: String)
    external fun nativeOnLocalYamlImported(name: String, yamlContent: String)
    external fun nativeOnBackupZipPicked(zipPath: String)
    external fun nativeApplySyncZip(zipBytes: ByteArray)
    external fun nativeOnBackgroundTick(taskMask: Int)
    external fun nativeOnDeepLink(url: String)
    external fun nativeSelectTab(tabIndex: Int)
    external fun nativeRendererBackend(): String
}
