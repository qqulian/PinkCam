package com.pinkcam.app

import org.junit.Assert.assertEquals
import org.junit.Test
import java.nio.ByteBuffer

class PlaneScalerTest {
    // 1 2 3
    // 4 5 6   (rowStride 4, последняя строка без хвоста — как у камеры)
    private val source = Plane(ByteBuffer.wrap(byteArrayOf(1, 2, 3, 0, 4, 5, 6)), 4, 1, 3, 2)

    private fun fit(rotation: Int, w: Int, h: Int): List<Int> {
        val out = ByteArray(w * h)
        PlaneScaler().fit(source, rotation, Plane(ByteBuffer.wrap(out), w, 1, w, h), 9)
        return out.map { it.toInt() }
    }

    @Test
    fun rotatesClockwise() {
        assertEquals(listOf(1, 2, 3, 4, 5, 6), fit(0, 3, 2))
        assertEquals(listOf(4, 1, 5, 2, 6, 3), fit(90, 2, 3))
        assertEquals(listOf(6, 5, 4, 3, 2, 1), fit(180, 3, 2))
        assertEquals(listOf(3, 6, 2, 5, 1, 4), fit(270, 2, 3))
    }

    @Test
    fun padsPortraitFrame() {
        assertEquals(listOf(9, 4, 1, 9, 9, 5, 2, 9, 9, 6, 3, 9), fit(90, 4, 3))
    }

    @Test
    fun keepsInterleavedNeighbourUntouched() {
        val out = ByteArray(12) { 7 }
        PlaneScaler().fit(source, 0, Plane(ByteBuffer.wrap(out), 6, 2, 3, 2), 0)
        assertEquals(listOf(1, 7, 2, 7, 3, 7, 4, 7, 5, 7, 6, 7), out.map { it.toInt() })
    }
}
