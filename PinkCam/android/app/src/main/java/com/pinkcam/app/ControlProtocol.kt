package com.pinkcam.app

import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

/** Единое состояние канала управления — см. docs/PROTOCOL.md */
@Serializable
data class ControlState(
    val seq: Long,
    val active: Boolean,
    val blurMode: String = "off",       // off | background | subject | full
    val zoom: Float = 1.0f,
    val panX: Float = 0f,
    val panY: Float = 0f,
    val focusMode: String = "auto",      // auto | center | manual
    val focusPoint: FocusPoint = FocusPoint(0.5f, 0.5f),
    val brightness: Float = 0f,
    val contrast: Float = 0f,
    val saturation: Float = 0f,
    val temperature: Float = 0f,
    val vignette: Float = 0f,
    val requestKeyframe: Boolean = false,
) {
    @Serializable
    data class FocusPoint(val x: Float, val y: Float)

    fun toJsonBytes(): ByteArray = Json.encodeToString(serializer(), this).toByteArray(Charsets.UTF_8)
}

/** Ограничение пана: при zoom==1.0 пан невозможен, см. docs/ARCHITECTURE.md */
fun clampPan(zoom: Float, panX: Float, panY: Float): Pair<Float, Float> {
    val maxPan = if (zoom <= 1f) 0f else (zoom - 1f) / (2f * zoom)
    return panX.coerceIn(-maxPan, maxPan) to panY.coerceIn(-maxPan, maxPan)
}
