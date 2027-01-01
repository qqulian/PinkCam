package com.pinkcam.app

import android.content.Context
import androidx.camera.core.*
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.lifecycle.LifecycleOwner
import kotlin.math.max
import kotlin.math.min

/** Точка расширения под реальную сегментацию фона — см. docs/ARCHITECTURE.md */
interface SegmentationProvider {
    /** Возвращает alpha-маску 0..255 для последнего кадра или null если ещё не готова */
    fun maskFor(image: ImageProxy): ByteArray?
}

class NoOpSegmentation : SegmentationProvider {
    override fun maskFor(image: ImageProxy): ByteArray? = null
}

enum class FocusMode { AUTO, CENTER, MANUAL }
enum class BlurMode { OFF, BACKGROUND, SUBJECT, FULL }

class CameraController(
    private val context: Context,
    private val lifecycleOwner: LifecycleOwner,
) {
    private var cameraProvider: ProcessCameraProvider? = null
    private var camera: Camera? = null
    private var preview: Preview? = null
    private var analysis: ImageAnalysis? = null

    var zoom: Float = 1.0f
        private set
    var panX: Float = 0f
        private set
    var panY: Float = 0f
        private set
    var focusMode: FocusMode = FocusMode.AUTO
        private set

    var isActive: Boolean = false
        private set

    fun start(previewView: androidx.camera.view.PreviewView, onFrame: (ImageProxy) -> Unit) {
        val providerFuture = ProcessCameraProvider.getInstance(context)
        providerFuture.addListener({
            val provider = providerFuture.get()
            cameraProvider = provider

            val newPreview = Preview.Builder().build().also { it.setSurfaceProvider(previewView.surfaceProvider) }
            val newAnalysis = ImageAnalysis.Builder()
                .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                .build()
                .also { it.setAnalyzer(java.util.concurrent.Executors.newSingleThreadExecutor()) { img -> onFrame(img) } }

            val selector = CameraSelector.DEFAULT_BACK_CAMERA
            provider.unbindAll()
            camera = provider.bindToLifecycle(lifecycleOwner, selector, newPreview, newAnalysis)
            preview = newPreview
            analysis = newAnalysis
            isActive = true
            applyZoomPan()
        }, androidx.core.content.ContextCompat.getMainExecutor(context))
    }

    /**
     * Честное выключение: разрывает привязку use-case'ов, индикатор камеры в
     * шторке Android гаснет, а не просто скрывается превью в UI.
     */
    fun release() {
        cameraProvider?.unbindAll()
        camera = null
        preview = null
        analysis = null
        isActive = false
    }

    fun setZoomPan(newZoom: Float, requestedPanX: Float, requestedPanY: Float) {
        zoom = newZoom.coerceIn(1.0f, cameraMaxZoom())
        val (cx, cy) = clampPan(zoom, requestedPanX, requestedPanY)
        panX = cx
        panY = cy
        applyZoomPan()
    }

    fun resetZoom() = setZoomPan(1.0f, 0f, 0f)

    private fun cameraMaxZoom(): Float =
        camera?.cameraInfo?.zoomState?.value?.maxZoomRatio ?: 8.0f

    private fun applyZoomPan() {
        val cam = camera ?: return
        // Базовый зум через стандартный CameraX zoom-ratio (использует сенсорный crop,
        // а не программный апскейл — важно для качества, см. docs/ARCHITECTURE.md).
        cam.cameraControl.setZoomRatio(zoom)
        // Пан реализуется через дополнительный sensor crop region смещением
        // относительно центра; CameraX 1.3+ предоставляет Camera2Interop для
        // прямого управления SCALER_CROP_REGION при необходимости более точного
        // контроля, чем даёт setZoomRatio. Оставлено как расширяемая точка:
        // applyManualCropRegion(cam, zoom, panX, panY)
    }

    fun setFocusMode(mode: FocusMode, point: Pair<Float, Float>? = null) {
        focusMode = mode
        val cam = camera ?: return
        when (mode) {
            FocusMode.AUTO -> cam.cameraControl.cancelFocusAndMetering()
            FocusMode.CENTER -> focusAtNormalizedPoint(0.5f, 0.5f)
            FocusMode.MANUAL -> point?.let { focusAtNormalizedPoint(it.first, it.second) }
        }
    }

    private fun focusAtNormalizedPoint(x: Float, y: Float) {
        val cam = camera ?: return
        val factory = androidx.camera.core.SurfaceOrientedMeteringPointFactory(1f, 1f)
        val point = factory.createPoint(x, y)
        val action = FocusMeteringAction.Builder(point, FocusMeteringAction.FLAG_AF or FocusMeteringAction.FLAG_AE).build()
        cam.cameraControl.startFocusAndMetering(action)
    }
}
