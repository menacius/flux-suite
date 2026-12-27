package com.omniatv.flux.prompterremote.ui

import android.os.Build
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext

/* The wallpaper's colours from Android 12, Flux blue before it. */
@Composable
fun RemoteTheme(dark: Boolean, content: @Composable () -> Unit) {
    val context = LocalContext.current
    val colors = when {
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.S ->
            if (dark) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
        dark -> darkColorScheme(primary = Color(0xFFB4C5FF), onPrimary = Color(0xFF00297A))
        else -> lightColorScheme(primary = Color(0xFF1D4ED8))
    }
    MaterialTheme(colorScheme = colors, content = content)
}
