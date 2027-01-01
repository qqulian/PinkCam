package com.pinkcam.app

import kotlinx.coroutines.*
import java.io.DataInputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.Executors

private const val CONNECT_TIMEOUT_MS = 3000

/**
 * Управление и видео идут через отдельные однопоточные очереди: порядок
 * отправки совпадает с порядком вызовов, и сеть не трогает главный поток.
 */
class NetworkClient(
    private val host: String,
    private val controlPort: Int = 5950,
    private val videoPort: Int = 5951,
    private val maskPort: Int = 5952,
) {
    private val controlQueue = Executors.newSingleThreadExecutor().asCoroutineDispatcher()
    private val mediaQueue = Executors.newSingleThreadExecutor().asCoroutineDispatcher()
    private val scope = CoroutineScope(SupervisorJob())

    // Используются только из controlQueue
    private var controlSocket: Socket? = null
    private var controlOut: OutputStream? = null
    private var seq = 0L

    // Используются только из mediaQueue
    private val videoSocket = DatagramSocket()
    private val maskSocket = DatagramSocket()
    private var frameIdCounter = 0u
    private val address: InetAddress by lazy { InetAddress.getByName(host) }

    @Volatile
    var connected: Boolean = false
        private set

    fun connect() = scope.launch(controlQueue) {
        val s = Socket()
        try {
            s.connect(InetSocketAddress(host, controlPort), CONNECT_TIMEOUT_MS)
            s.tcpNoDelay = true
            s.soTimeout = CONNECT_TIMEOUT_MS
            // Сервер первым присылает последний применённый seq — продолжаем с него.
            seq = readSeqFrame(DataInputStream(s.getInputStream()))
            controlSocket = s
            controlOut = s.getOutputStream()
            connected = true
        } catch (_: Exception) {
            runCatching { s.close() }
            connected = false
        }
    }

    /** Закрывает сокеты после отправки всего, что уже стоит в очередях. */
    fun disconnect() {
        connected = false
        scope.launch(controlQueue) {
            runCatching { controlSocket?.close() }
            controlOut = null
        }
        scope.launch(mediaQueue) {
            videoSocket.close()
            maskSocket.close()
        }
        controlQueue.close()
        mediaQueue.close()
    }

    /** Отправить обновление состояния управления (вызывается при любом изменении настроек UI) */
    fun sendControl(state: ControlState) = scope.launch(controlQueue) {
        val out = controlOut ?: return@launch
        try {
            out.write(encodeControlFrame(state.copy(seq = ++seq).toJsonBytes()))
            out.flush()
        } catch (_: Exception) {
            connected = false
        }
    }

    /** Отправить один закодированный NAL-пакет видео, фрагментируя по MTU. codec=0 H264, keyframe=1/0 */
    fun sendVideoNal(nal: ByteArray, keyframe: Boolean) = scope.launch(mediaQueue) {
        sendFragmented(videoSocket, videoPort, nal, CODEC_H264, keyframe, frameIdCounter++)
    }

    /** Отправить RLE-сжатую alpha-маску для текущего кадра */
    fun sendMask(rle: ByteArray, frameIdForMask: UInt) = scope.launch(mediaQueue) {
        sendFragmented(maskSocket, maskPort, rle, CODEC_MASK_RLE, keyframe = true, frameIdForMask)
    }

    private fun sendFragmented(
        socket: DatagramSocket,
        port: Int,
        payload: ByteArray,
        codec: Int,
        keyframe: Boolean,
        frameId: UInt,
    ) {
        for (packet in encodeMediaPackets(payload, codec, keyframe, frameId)) {
            try {
                socket.send(DatagramPacket(packet, packet.size, address, port))
            } catch (_: Exception) {
                // UDP: тихо теряем пакет, следующий keyframe восстановит картинку
            }
        }
    }
}
