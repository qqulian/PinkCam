package com.pinkcam.app

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long
import java.io.DataInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

// Байтовый формат из docs/PROTOCOL.md. Все числа little-endian, структуры без
// выравнивания — зеркало PacketHeader в windows/core/NetworkReceiver.h.

internal const val MAX_FRAGMENT_PAYLOAD = 1200
internal const val PACKET_HEADER_SIZE = 14
internal const val MAX_CONTROL_BODY = 64 * 1024
internal const val CODEC_H264 = 0
internal const val CODEC_MASK_RLE = 1

private fun littleEndian(size: Int) = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN)

/** uint32 длина + JSON */
internal fun encodeControlFrame(body: ByteArray): ByteArray =
    littleEndian(4 + body.size).putInt(body.size).put(body).array()

/** Читает приветствие сервера `{"seq": N}` в той же обёртке, что и control-пакеты */
internal fun readSeqFrame(input: DataInputStream): Long {
    val length = Integer.reverseBytes(input.readInt())
    if (length !in 1..MAX_CONTROL_BODY) throw IOException("Некорректная длина control-пакета: $length")
    val body = ByteArray(length).also { input.readFully(it) }
    return Json.parseToJsonElement(body.decodeToString()).jsonObject.getValue("seq").jsonPrimitive.long
}

/** Режет кадр на пакеты: заголовок (14 байт) + до 1200 байт данных */
internal fun encodeMediaPackets(payload: ByteArray, codec: Int, keyframe: Boolean, frameId: UInt): List<ByteArray> {
    val fragCount = (payload.size + MAX_FRAGMENT_PAYLOAD - 1) / MAX_FRAGMENT_PAYLOAD
    return List(fragCount) { frag ->
        val start = frag * MAX_FRAGMENT_PAYLOAD
        val length = minOf(MAX_FRAGMENT_PAYLOAD, payload.size - start)
        littleEndian(PACKET_HEADER_SIZE + length)
            .putInt(frameId.toInt())
            .putShort(frag.toShort())
            .putShort(fragCount.toShort())
            .putInt(length)
            .put(codec.toByte())
            .put((if (keyframe) 1 else 0).toByte())
            .put(payload, start, length)
            .array()
    }
}
