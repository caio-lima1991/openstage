// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

private val StageColors = darkColorScheme(
    primary = Color(0xFFFFB454),
    onPrimary = Color(0xFF241400),
    primaryContainer = Color(0xFF4B3212),
    onPrimaryContainer = Color(0xFFFFDDB0),
    secondary = Color(0xFF7FD3FF),
    tertiary = Color(0xFF9BE3A8),
    background = Color(0xFF0B0F14),
    onBackground = Color(0xFFE7EDF3),
    surface = Color(0xFF141B23),
    onSurface = Color(0xFFE7EDF3),
    surfaceVariant = Color(0xFF1E2833),
    onSurfaceVariant = Color(0xFFB8C6D4),
    error = Color(0xFFFF8A80),
    outline = Color(0xFF46566A),
)

@Composable
fun OpenStageTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = StageColors,
        content = content,
    )
}
