package com.pinkcam.app.ui

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.pinkcam.app.BlurMode
import com.pinkcam.app.ControlState

/**
 * Плавающая панель с мягкими тенями и анимированным появлением — цветокоррекция,
 * выбор режима блюра, сброс зума. Используется поверх превью камеры.
 */
@Composable
fun ControlPanel(
    state: ControlState,
    onChange: (ControlState) -> Unit,
    onResetZoom: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        modifier = modifier.padding(16.dp),
        shape = RoundedCornerShape(24.dp),
        tonalElevation = 6.dp,
        shadowElevation = 10.dp,
    ) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text("Цветокоррекция", style = MaterialTheme.typography.titleSmall)
            LabeledSlider("Яркость", state.brightness) { onChange(state.copy(brightness = it)) }
            LabeledSlider("Контраст", state.contrast) { onChange(state.copy(contrast = it)) }
            LabeledSlider("Насыщенность", state.saturation) { onChange(state.copy(saturation = it)) }
            LabeledSlider("Температура", state.temperature) { onChange(state.copy(temperature = it)) }
            LabeledSlider("Виньетка", state.vignette, range = 0f..1f) { onChange(state.copy(vignette = it)) }

            TextButton(onClick = {
                onChange(state.copy(brightness = 0f, contrast = 0f, saturation = 0f, temperature = 0f, vignette = 0f))
            }) { Text("Сбросить цветокоррекцию") }

            Divider()
            Text("Размытие", style = MaterialTheme.typography.titleSmall)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                BlurChip("Выкл", state.blurMode == "off") { onChange(state.copy(blurMode = "off")) }
                BlurChip("Фон", state.blurMode == "background") { onChange(state.copy(blurMode = "background")) }
                BlurChip("Объект", state.blurMode == "subject") { onChange(state.copy(blurMode = "subject")) }
                BlurChip("Весь кадр", state.blurMode == "full") { onChange(state.copy(blurMode = "full")) }
            }

            Divider()
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Зум: ${"%.1f".format(state.zoom)}x", modifier = Modifier.weight(1f))
                TextButton(onClick = onResetZoom) { Text("Сброс в центр") }
            }
        }
    }
}

@Composable
private fun LabeledSlider(label: String, value: Float, range: ClosedFloatingPointRange<Float> = -1f..1f, onValueChange: (Float) -> Unit) {
    Column {
        Text(label, style = MaterialTheme.typography.labelMedium)
        Slider(value = value, onValueChange = onValueChange, valueRange = range)
    }
}

@Composable
private fun BlurChip(label: String, selected: Boolean, onClick: () -> Unit) {
    FilterChip(selected = selected, onClick = onClick, label = { Text(label) })
}
