package com.pinkcam.app

import kotlinx.coroutines.*
import java.io.DataOutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.Socket
import java.util.concurrent.atomic.AtomicLong

private const val MAX_FRAGMENT_PAYLOAD = 1200

class NetworkClient(
    private val host: String,
    private val controlPort: Int = 5950,
    private val videoPort: Int = 5951,
    private val maskPort: Int = 5952,
) {
    private val scope = CoroutineScope(Dispatchers.IO + SupervisorJob())
    private var controlSocket: Socket? = null
    private var controlOut: DataOutputStream? = null
    private val videoSocket = DatagramSocket()
    private val maskSocket = DatagramSocket()
    private val seqCounter = AtomicLong(0)
    private var frameIdCounter = 0u
    private val address: InetAddress = InetAddress.getByName(host)

    var connected: Boolean = false
        private set

    fun connect() = scope.launch {
        try {
            val s = Socket(host, controlPort)
            s.tcpNoDelay = true
            controlSocket = s
            controlOut = DataOutputStream(s.getOutputStream())
            connected = true
        } catch (e: Exception) {
            connected = false
        }
    }

    fun disconnect() {
        connected = false
        runCatching { controlSocket?.close() }
        runCatching { videoSocket.close() }
        runCatching { maskSocket.close() }
        scope.cancel()
    }

    /** Отправить обновление состояния управления (вызывается при любом изменении настроек UI) */
    fun sendControl(state: ControlState) = scope.launch {
        val out = controlOut ?: return@launch
        val withSeq = state.copy(seq = seqCounter.incrementAndGet())
        val body = withSeq.toJsonBytes()
        try {
            synchronized(out) {
                out.writeInt(body.size)
                out.write(body)
                out.flush()
            }
        } catch (_: Exception) {
            connected = false
        }
    }

    /** Отправить один закодированный NAL-пакет видео, фрагментируя по MTU. codec=0 H264, keyframe=1/0 */
    fun sendVideoNal(nal: ByteArray, keyframe: Boolean) = sendFragmented(videoSocket, videoPort, nal, codec = 0, keyframe)

    /** Отправить RLE-сжатую alpha-маску для текущего кадра */
    fun sendMask(rle: ByteArray, frameIdForMask: UInt) = sendFragmented(maskSocket, maskPort, rle, codec = 1, keyframe = true, explicitFrameId = frameIdForMask)

    private fun sendFragmented(
        socket: DatagramSocket,
        port: Int,
        payload: ByteArray,
        codec: Int,
        keyframe: Boolean,
        explicitFrameId: UInt? = null,
    ) {
        val frameId = explicitFrameId ?: frameIdCounter++
        val fragCount = ((payload.size + MAX_FRAGMENT_PAYLOAD - 1) / MAX_FRAGMENT_PAYLOAD).coerceAtLeast(1)
        for (frag in 0 until fragCount) {
            val start = frag * MAX_FRAGMENT_PAYLOAD
            val end = minOf(start + MAX_FRAGMENT_PAYLOAD, payload.size)
            val header = buildHeader(frameId, frag, fragCount, end - start, codec, keyframe)
            val packetBytes = header + payload.copyOfRange(start, end)
            try {
                socket.send(DatagramPacket(packetBytes, packetBytes.size, address, port))
            } catch (_: Exception) {
                // UDP: тихо теряем пакет, следующий keyframe восстановит картинку
            }
        }
    }

    /** uint32 frameId, uint16 fragIndex, uint16 fragCount, uint32 payloadLen, uint8 codec, uint8 keyframe */
    private fun buildHeader(frameId: UInt, fragIndex: Int, fragCount: Int, payloadLen: Int, codec: Int, keyframe: Boolean): ByteArray {
        val b = java.nio.ByteBuffer.allocate(16)
        b.putInt(frameId.toInt())
        b.putShort(fragIndex.toShort())
        b.putShort(fragCount.toShort())
        b.putInt(payloadLen)
        b.put(codec.toByte())
        b.put(if (keyframe) 1 else 0)
        return b.array()
    }
}
