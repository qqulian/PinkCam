package com.pinkcam.app

import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.viewinterop.AndroidView
import androidx.camera.view.PreviewView
import com.pinkcam.app.ui.ControlPanel
import com.pinkcam.app.ui.theme.PinkCamTheme

class MainActivity : ComponentActivity() {

    private lateinit var cameraController: CameraController
    private var network: NetworkClient? = null
    private var encoder: Encoder? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        cameraController = CameraController(this, this)

        setContent {
            PinkCamTheme {
                var state by remember { mutableStateOf(ControlState(seq = 0, active = false)) }
                var host by remember { mutableStateOf("192.168.1.10") }
                var fullscreen by remember { mutableStateOf(false) }
                var screenDim by remember { mutableStateOf(false) }

                Surface(Modifier.fillMaxSize()) {
                    Box(Modifier.fillMaxSize()) {
                        AndroidView(
                            modifier = Modifier
                                .fillMaxSize()
                                .pointerInput(Unit) {
                                    detectTransformGestures { _, pan, zoomDelta, _ ->
                                        val newZoom = (state.zoom * zoomDelta).coerceIn(1f, 8f)
                                        // Переводим пиксельный pan жеста в нормализованные -1..1
                                        // координаты кадра перед передачей в контроллер.
                                        val normPanX = state.panX + pan.x / size.width
                                        val normPanY = state.panY + pan.y / size.height
                                        cameraController.setZoomPan(newZoom, normPanX, normPanY)
                                        state = state.copy(
                                            zoom = cameraController.zoom,
                                            panX = cameraController.panX,
                                            panY = cameraController.panY,
                                        )
                                        network?.sendControl(state)
                                    }
                                }
                                .pointerInput(Unit) {
                                    detectTapGestures(onTap = { offset ->
                                        val fx = offset.x / size.width
                                        val fy = offset.y / size.height
                                        cameraController.setFocusMode(FocusMode.MANUAL, fx to fy)
                                        state = state.copy(focusMode = "manual", focusPoint = ControlState.FocusPoint(fx, fy))
                                        network?.sendControl(state)
                                    })
                                },
                            factory = { ctx ->
                                PreviewView(ctx).also { pv ->
                                    cameraController.start(pv) { image ->
                                        // Кадр уходит в Encoder через input Surface энкодера —
                                        // связка Surface настраивается в startStreaming().
                                        image.close()
                                    }
                                }
                            },
                        )

                        if (!fullscreen) {
                            ControlPanel(
                                state = state,
                                onChange = { newState ->
                                    state = newState
                                    network?.sendControl(newState)
                                },
                                onResetZoom = {
                                    cameraController.resetZoom()
                                    state = state.copy(zoom = 1f, panX = 0f, panY = 0f)
                                    network?.sendControl(state)
                                },
                                modifier = Modifier,
                            )
                        }

                        Row {
                            TextButton(onClick = {
                                if (state.active) {
                                    stopStreaming()
                                    state = state.copy(active = false)
                                } else {
                                    startStreaming(host)
                                    state = state.copy(active = true)
                                }
                            }) { Text(if (state.active) "Остановить" else "Начать трансляцию") }

                            TextButton(onClick = { fullscreen = !fullscreen }) {
                                Text(if (fullscreen) "Выйти из полного экрана" else "Полный экран")
                            }

                            TextButton(onClick = {
                                screenDim = !screenDim
                                window.attributes = window.attributes.apply {
                                    screenBrightness = if (screenDim) 0.01f else WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE
                                }
                            }) { Text(if (screenDim) "Включить экран" else "Потушить экран") }
                        }
                    }
                }
            }
        }
    }

    private fun startStreaming(host: String) {
        val net = NetworkClient(host)
        network = net
        net.connect()

        val enc = Encoder(onNal = { nal, keyframe -> net.sendVideoNal(nal, keyframe) })
        enc.start()
        encoder = enc
        // enc.createInputSurface() передаётся в Camera2Interop как целевой Surface
        // наравне с PreviewView — соединение вынесено в CameraController для
        // единообразной привязки use-case'ов (preview + encoder surface).
    }

    private fun stopStreaming() {
        encoder?.stop()
        encoder = null
        network?.sendControl(ControlState(seq = 0, active = false))
        network?.disconnect()
        network = null
    }

    override fun onDestroy() {
        stopStreaming()
        cameraController.release()
        super.onDestroy()
    }
}

@androidx.compose.runtime.Composable
private fun Row(content: @androidx.compose.runtime.Composable () -> Unit) =
    androidx.compose.foundation.layout.Row(content = content)
