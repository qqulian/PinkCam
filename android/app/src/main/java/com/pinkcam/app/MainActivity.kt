package com.pinkcam.app

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Bundle
import android.provider.Settings
import android.util.Log
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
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
    @Volatile private var encoder: Encoder? = null // читается из потока ImageAnalysis
    private var cameraAllowed by mutableStateOf(false)
    private var askedForCamera = false
    private val cameraPermission = registerForActivityResult(ActivityResultContracts.RequestPermission()) {
        cameraAllowed = it
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        cameraController = CameraController(this, this)
        val prefs = getPreferences(MODE_PRIVATE)
        cameraAllowed = hasCameraPermission()
        if (!cameraAllowed) requestCamera()

        setContent {
            PinkCamTheme {
                var state by remember { mutableStateOf(ControlState(seq = 0, active = false)) }
                var host by remember { mutableStateOf(prefs.getString("host", null) ?: "192.168.1.10") }
                var fullscreen by remember { mutableStateOf(false) }
                var screenDim by remember { mutableStateOf(false) }

                Surface(Modifier.fillMaxSize()) {
                    Box(Modifier.fillMaxSize()) {
                        if (cameraAllowed) {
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
                                        cameraController.start(pv) { image -> encoder?.encode(image) }
                                    }
                                },
                            )
                        }

                        Column(Modifier.safeDrawingPadding().verticalScroll(rememberScrollState())) {
                            Row {
                                TextButton(enabled = state.active || (cameraAllowed && host.isNotBlank()), onClick = {
                                    if (state.active) {
                                        stopStreaming()
                                        state = state.copy(active = false)
                                    } else if (startStreaming(host.trim())) {
                                        state = state.copy(active = true)
                                        network?.sendControl(state)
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

                            if (!cameraAllowed) {
                                Button(onClick = ::requestCamera) { Text("Разрешить доступ к камере") }
                            }

                            if (!fullscreen) {
                                if (!state.active) {
                                    OutlinedTextField(
                                        value = host,
                                        onValueChange = {
                                            host = it
                                            prefs.edit().putString("host", it.trim()).apply()
                                        },
                                        label = { Text("IP-адрес компьютера") },
                                        singleLine = true,
                                    )
                                }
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
                                )
                            }
                        }
                    }
                }
            }
        }
    }

    /** После отказа «больше не спрашивать» системный диалог не появится — ведём в настройки. */
    private fun requestCamera() {
        if (askedForCamera && !shouldShowRequestPermissionRationale(Manifest.permission.CAMERA)) {
            startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null)))
        } else {
            askedForCamera = true
            cameraPermission.launch(Manifest.permission.CAMERA)
        }
    }

    private fun hasCameraPermission() =
        checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED

    override fun onResume() {
        super.onResume()
        cameraAllowed = hasCameraPermission()
    }

    private fun startStreaming(host: String): Boolean {
        val net = NetworkClient(host)
        val enc = Encoder(onNal = { nal, keyframe -> net.sendVideoNal(nal, keyframe) })
        try {
            enc.start()
        } catch (e: Exception) {
            Log.e("PinkCam", "Кодировщик H.264 не запустился", e)
            net.disconnect()
            return false
        }
        net.connect()
        network = net
        encoder = enc
        // Погасший экран остановил бы камеру вместе с трансляцией.
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        return true
    }

    private fun stopStreaming() {
        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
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
