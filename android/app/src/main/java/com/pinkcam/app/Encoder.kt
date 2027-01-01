package com.pinkcam.app

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import androidx.camera.core.ImageProxy

private const val INPUT_TIMEOUT_US = 5_000L
private const val OUTPUT_TIMEOUT_US = 10_000L

/**
 * Обёртка над аппаратным MediaCodec H.264. Принимает YUV-кадры от
 * ImageAnalysis, поворачивает и вписывает их в 1280x720 (этот размер ждёт ПК),
 * отдаёт готовые Annex-B NAL-пакеты в NetworkClient.
 */
class Encoder(
    private val width: Int = 1280,
    private val height: Int = 720,
    private val bitrate: Int = 4_000_000,
    private val fps: Int = 30,
    private val onNal: (ByteArray, Boolean) -> Unit,
) {
    private var codec: MediaCodec? = null
    private val scaler = PlaneScaler()
    private val info = MediaCodec.BufferInfo()
    private var spsPps = ByteArray(0)

    @Synchronized
    fun start() {
        val format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible)
            setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
            setInteger(MediaFormat.KEY_FRAME_RATE, fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
            // Камера отдаёт BT.601 full range; так же его переводит в RGB Decoder.cpp.
            setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT601_PAL)
            setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_FULL)
            setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
        }
        val c = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
        try {
            c.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            c.start()
        } catch (e: Exception) {
            c.release()
            throw e
        }
        codec = c
    }

    /** Кодирует кадр камеры. Вызывается из потока ImageAnalysis; кадр закрывает вызывающий. */
    @Synchronized
    fun encode(image: ImageProxy) {
        val c = codec ?: return
        drain(c, 0)
        val index = c.dequeueInputBuffer(INPUT_TIMEOUT_US)
        if (index < 0) return // кодек занят — пропускаем кадр, а не копим задержку
        val size = c.getInputBuffer(index)?.capacity() ?: 0
        val target = c.getInputImage(index)
        if (target == null) {
            c.queueInputBuffer(index, 0, 0, 0, 0)
            return
        }
        for (i in 0..2) {
            val shift = if (i == 0) 0 else 1
            val from = image.planes[i]
            val to = target.planes[i]
            scaler.fit(
                Plane(from.buffer, from.rowStride, from.pixelStride, image.width shr shift, image.height shr shift),
                image.imageInfo.rotationDegrees,
                Plane(to.buffer, to.rowStride, to.pixelStride, width shr shift, height shr shift),
                fill = if (i == 0) 0 else 128.toByte(),
            )
        }
        c.queueInputBuffer(index, 0, size, image.imageInfo.timestamp / 1000, 0)
        drain(c, OUTPUT_TIMEOUT_US)
    }

    private fun drain(c: MediaCodec, firstTimeoutUs: Long) {
        var timeout = firstTimeoutUs
        while (true) {
            val index = c.dequeueOutputBuffer(info, timeout)
            if (index == MediaCodec.INFO_TRY_AGAIN_LATER) return
            if (index < 0) continue // смена формата: SPS/PPS придут отдельным буфером
            val data = ByteArray(info.size)
            c.getOutputBuffer(index)?.apply { position(info.offset) }?.get(data)
            val flags = info.flags
            c.releaseOutputBuffer(index, false)
            if (flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) {
                spsPps = data
                continue
            }
            timeout = 0
            if (data.isEmpty()) continue
            // SPS/PPS повторяем с каждым keyframe: ПК сможет начать с любого из них.
            val keyframe = flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0
            onNal(if (keyframe) spsPps + data else data, keyframe)
        }
    }

    @Synchronized
    fun stop() {
        runCatching { codec?.stop() }
        runCatching { codec?.release() }
        codec = null
    }
}
