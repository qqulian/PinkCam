package com.pinkcam.app

import java.nio.ByteBuffer

/** Одна плоскость YUV-кадра (Y, U или V) с её раскладкой в памяти. */
class Plane(val buffer: ByteBuffer, val rowStride: Int, val pixelStride: Int, val width: Int, val height: Int)

/**
 * Поворачивает плоскость по часовой стрелке и вписывает её в [dst] с сохранением
 * пропорций. Свободные поля (портретный кадр в 16:9) заливаются значением fill.
 * Рабочие буферы переиспользуются, поэтому экземпляр — для одного потока.
 */
class PlaneScaler {
    private var source = ByteArray(0)
    private var row = ByteArray(0)

    fun fit(src: Plane, rotationDegrees: Int, dst: Plane, fill: Byte) {
        val input = src.buffer.duplicate().apply { rewind() }
        if (source.size < input.remaining()) source = ByteArray(input.remaining())
        input.get(source, 0, input.remaining())
        if (row.size < dst.width) row = ByteArray(dst.width)

        val sideways = rotationDegrees % 180 != 0
        val rotatedW = if (sideways) src.height else src.width
        val rotatedH = if (sideways) src.width else src.height
        val widthLimited = rotatedW * dst.height >= rotatedH * dst.width
        val fitW = if (widthLimited) dst.width else rotatedW * dst.height / rotatedH
        val fitH = if (widthLimited) rotatedH * dst.width / rotatedW else dst.height
        val left = (dst.width - fitW) / 2
        val top = (dst.height - fitH) / 2

        // Поворот раскладывается на сумму: смещение столбца + смещение строки.
        fun alongX(i: Int) = i * src.pixelStride
        fun alongY(i: Int) = i * src.rowStride
        val columns = IntArray(fitW) { x ->
            val rx = x * rotatedW / fitW
            when (rotationDegrees) {
                90 -> alongY(src.height - 1 - rx)
                180 -> alongX(src.width - 1 - rx)
                270 -> alongY(rx)
                else -> alongX(rx)
            }
        }
        val output = dst.buffer.duplicate()
        for (y in 0 until dst.height) {
            row.fill(fill, 0, dst.width)
            if (y in top until top + fitH) {
                val ry = (y - top) * rotatedH / fitH
                val base = when (rotationDegrees) {
                    90 -> alongX(ry)
                    180 -> alongY(src.height - 1 - ry)
                    270 -> alongX(src.width - 1 - ry)
                    else -> alongY(ry)
                }
                for (x in 0 until fitW) row[left + x] = source[base + columns[x]]
            }
            val start = y * dst.rowStride
            if (dst.pixelStride == 1) {
                output.position(start)
                output.put(row, 0, dst.width)
            } else {
                // U и V чередуются в одном буфере: соседние байты трогать нельзя.
                for (x in 0 until dst.width) output.put(start + x * dst.pixelStride, row[x])
            }
        }
    }
}
