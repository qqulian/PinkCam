package com.pinkcam.app

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Test
import java.io.DataInputStream

class WireFormatTest {
    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    @Test
    fun controlLengthIsLittleEndian() {
        val frame = encodeControlFrame(ByteArray(0x0102))
        assertArrayEquals(bytes(0x02, 0x01, 0, 0), frame.copyOf(4))
        assertEquals(4 + 0x0102, frame.size)
    }

    @Test
    fun packetHeaderMatchesProtocol() {
        val packets = encodeMediaPackets(ByteArray(1201) { 7 }, CODEC_MASK_RLE, keyframe = true, frameId = 0x01020304u)
        assertEquals(listOf(1214, 15), packets.map { it.size })
        assertArrayEquals(bytes(4, 3, 2, 1, 1, 0, 2, 0, 1, 0, 0, 0, 1, 1, 7), packets[1])
    }

    @Test
    fun readsServerSeq() {
        val frame = encodeControlFrame("""{"seq":4294967301}""".toByteArray())
        assertEquals(4294967301L, readSeqFrame(DataInputStream(frame.inputStream())))
    }
}
