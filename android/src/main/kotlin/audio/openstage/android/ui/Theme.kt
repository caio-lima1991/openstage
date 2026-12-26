// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

// Palette derived from the OpenStage mark: orange waveform, amber circuit
// lines, white keys and deep charcoal background.
private val StageColors = darkColorScheme(
    primary = Color(0xFFFF8A1C),
    onPrimary = Color(0xFF241200),
    primaryContainer = Color(0xFF4A2706),
    onPrimaryContainer = Color(0xFFFFD9B8),
    secondary = Color(0xFFFFB454),
    onSecondary = Color(0xFF2A1700),
    secondaryContainer = Color(0xFF3A2A15),
    onSecondaryContainer = Color(0xFFFFE2C2),
    tertiary = Color(0xFFE8EDF2),
    onTertiary = Color(0xFF17191D),
    background = Color(0xFF13161B),
    onBackground = Color(0xFFF2F4F7),
    surface = Color(0xFF1D2026),
    onSurface = Color(0xFFF2F4F7),
    surfaceVariant = Color(0xFF282C34),
    onSurfaceVariant = Color(0xFFC3C9D2),
    error = Color(0xFFFF8A80),
    outline = Color(0xFF4E5561),
)

@Composable
fun OpenStageTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = StageColors,
        content = content,
    )
}
