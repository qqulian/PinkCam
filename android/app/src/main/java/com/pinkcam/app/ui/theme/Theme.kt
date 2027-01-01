package com.pinkcam.app.ui.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

val PinkPrimary = Color(0xFFE89BC2)
val PinkPrimaryDark = Color(0xFFD47AAE)
val PinkBackground = Color(0xFFF6F2F6)
val PinkSurface = Color(0xFFFBE3EF)
val PinkOnSurface = Color(0xFF4A2E3D)

private val LightColors = lightColorScheme(
    primary = PinkPrimary,
    secondary = PinkPrimaryDark,
    background = PinkBackground,
    surface = PinkSurface,
    onSurface = PinkOnSurface,
)

private val DarkColors = darkColorScheme(
    primary = PinkPrimaryDark,
    secondary = PinkPrimary,
    background = Color(0xFF221A20),
    surface = Color(0xFF332530),
    onSurface = Color(0xFFF2DCEA),
)

/** Поддержка «режима потухания экрана» — тёмная тема почти не светит экраном во время стрима */
@Composable
fun PinkCamTheme(darkTheme: Boolean = isSystemInDarkTheme(), content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = if (darkTheme) DarkColors else LightColors,
        typography = MaterialTheme.typography,
        content = content,
    )
}
