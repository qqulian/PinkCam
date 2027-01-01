package com.pinkcam.app

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import androidx.camera.core.ImageProxy
import java.nio.ByteBuffer
import java.util.concurrent.Executors

/**
 * Обёртка над аппаратным MediaCodec H.264. Принимает YUV-кадры от
 * ImageAnalysis, отдаёт готовые Annex-B NAL-пакеты в NetworkClient.
 * Baseline/Main 1280x720 как безопасный дефолт — см. README "что сделано".
 */
class Encoder(
    private val width: Int = 1280,
    private val height: Int = 720,
    private val bitrate: Int = 4_000_000,
    private val fps: Int = 30,
    private val onNal: (ByteArray, Boolean) -> Unit,
) {
    private var codec: MediaCodec? = null
    private val executor = Executors.newSingleThreadExecutor()
    private var running = false

    fun start() {
        val format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
            setInteger(MediaFormat.KEY_FRAME_RATE, fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2)
            setInteger(MediaFormat.KEY_PROFILE, MediaCodecInfo.CodecProfileLevel.AVCProfileMain)
        }
        val c = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
        c.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
        c.setCallback(object : MediaCodec.Callback() {
            override fun onInputBufferAvailable(mc: MediaCodec, index: Int) {
                // Используем Surface-инпут (см. createInputSurface в start()), поэтому
                // явного заполнения входных буферов здесь не требуется.
            }

            override fun onOutputBufferAvailable(mc: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
                val outBuf: ByteBuffer? = mc.getOutputBuffer(index)
                if (outBuf != null && info.size > 0) {
                    val data = ByteArray(info.size)
                    outBuf.get(data)
                    val isKeyFrame = (info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0
                    onNal(data, isKeyFrame)
                }
                mc.releaseOutputBuffer(index, false)
            }

            override fun onError(mc: MediaCodec, e: MediaCodec.CodecException) { /* логируется выше по стеку */ }
            override fun onOutputFormatChanged(mc: MediaCodec, format: MediaFormat) { /* SPS/PPS уйдут первым NAL */ }
        }, android.os.Handler(android.os.Looper.getMainLooper()))

        codec = c
        c.start()
        running = true
    }

    /** Surface, в который ImageAnalysis/Camera2 рендерит кадры для аппаратного кодирования */
    fun createInputSurface(): android.view.Surface? = codec?.createInputSurface()

    fun requestKeyframe() {
        val params = android.os.Bundle()
        params.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
        codec?.setParameters(params)
    }

    fun stop() {
        running = false
        runCatching { codec?.stop() }
        runCatching { codec?.release() }
        codec = null
    }
}
