package dev.cclash.android

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import java.nio.ByteBuffer
import kotlin.math.ceil
import kotlin.math.max
import kotlin.math.min

class TextRasterResult(
    @JvmField val width: Int,
    @JvmField val height: Int,
    @JvmField val lineHeight: Float,
    @JvmField val lineCount: Int,
    @JvmField val alphaBytes: ByteArray
)

object AndroidTextRasterizer {
    private fun resolveTypeface(weight: Int, mono: Boolean): Typeface {
        val base = if (mono) Typeface.MONOSPACE else Typeface.SANS_SERIF
        val clampedWeight = weight.coerceIn(100, 900)
        return Typeface.create(base, clampedWeight, false)
    }

    fun layoutAndRasterize(
        text: String,
        fontSizePx: Float,
        fontWeight: Int,
        mono: Boolean,
        maxWidthPx: Float,
        ellipsis: Boolean
    ): TextRasterResult? {
        if (text.isEmpty()) return null
        val safeFontPx = max(1f, fontSizePx)
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
            color = Color.WHITE
            textSize = safeFontPx
            typeface = resolveTypeface(fontWeight, mono)
        }

        val desiredW = max(1f, Layout.getDesiredWidth(text, paint))
        val targetW = if (maxWidthPx > 0f) {
            min(ceil(desiredW).toInt(), max(1, ceil(maxWidthPx).toInt()))
        } else {
            ceil(desiredW).toInt()
        }.coerceIn(1, 2048)

        val builder = StaticLayout.Builder.obtain(text, 0, text.length, paint, targetW)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
            .setIncludePad(false)
            .setLineSpacing(0f, 1.15f)
        if (ellipsis) {
            builder.setMaxLines(1)
            builder.setEllipsize(TextUtils.TruncateAt.END)
        }
        val layout = builder.build()

        var actualMaxW = 0f
        for (i in 0 until layout.lineCount) {
            actualMaxW = max(actualMaxW, layout.getLineWidth(i))
        }
        val bmpW = max(1, ceil(min(targetW.toFloat(), actualMaxW + 1f)).toInt()).coerceAtMost(2048)
        val bmpH = max(1, layout.height).coerceAtMost(2048)

        val bitmap = Bitmap.createBitmap(bmpW, bmpH, Bitmap.Config.ALPHA_8)
        val canvas = Canvas(bitmap)
        layout.draw(canvas)

        val rowBytes = bitmap.rowBytes
        val raw = ByteArray(rowBytes * bmpH)
        bitmap.copyPixelsToBuffer(ByteBuffer.wrap(raw))
        bitmap.recycle()

        val packed = if (rowBytes == bmpW) {
            raw
        } else {
            ByteArray(bmpW * bmpH).also { out ->
                for (y in 0 until bmpH) {
                    System.arraycopy(raw, y * rowBytes, out, y * bmpW, bmpW)
                }
            }
        }

        val lineH = if (layout.lineCount > 0) {
            bmpH.toFloat() / layout.lineCount.toFloat()
        } else {
            safeFontPx * 1.3f
        }
        return TextRasterResult(bmpW, bmpH, lineH, max(1, layout.lineCount), packed)
    }
}
