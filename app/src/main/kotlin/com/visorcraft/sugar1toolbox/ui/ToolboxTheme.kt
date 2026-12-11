package com.visorcraft.sugar1toolbox.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import com.visorcraft.sugar1toolbox.R

/** Degrees counter-clockwise the oversized background emblem is rotated. */
internal const val BACKDROP_EMBLEM_ROTATION_DEG = -45f

private val SugarToolboxColorScheme = darkColorScheme(
    primary = Color(0xFFEB5232),
    onPrimary = Color(0xFFFFFFFF),
    primaryContainer = Color(0xFF4D1D13),
    onPrimaryContainer = Color(0xFFFFDBD2),
    secondary = Color(0xFF38BDF8),
    onSecondary = Color(0xFF06202E),
    secondaryContainer = Color(0xFF233042),
    onSecondaryContainer = Color(0xFFE2EBF5),
    background = Color(0xFF121822),
    onBackground = Color(0xFFF1F5F9),
    surface = Color(0xFF121822),
    onSurface = Color(0xFFF1F5F9),
    surfaceVariant = Color(0xFF1C2534),
    onSurfaceVariant = Color(0xFFA7B5C8),
    surfaceContainerLowest = Color(0xFF0D121A),
    surfaceContainerLow = Color(0xFF151C27),
    surfaceContainer = Color(0xFF192230),
    surfaceContainerHigh = Color(0xFF212D3E),
    surfaceContainerHighest = Color(0xFF2A384D),
    outline = Color(0xFF3E4E66),
    outlineVariant = Color(0xFF273345),
)

@Composable
fun ToolboxTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = SugarToolboxColorScheme,
        content = content,
    )
}

/**
 * Full-screen artistic backdrop featuring an oversized Sugar 1 Toolbox emblem
 * rotated 45 degrees counter-clockwise over a deep matte-slate gradient so
 * both portrait and landscape orientations feel balanced and intentional.
 */
@Composable
fun ToolboxBackdrop(
    prominent: Boolean,
    modifier: Modifier = Modifier,
) {
    val gradient = Brush.linearGradient(
        colors = listOf(
            Color(0xFF172030),
            Color(0xFF111824),
            Color(0xFF0C1119),
        ),
    )
    BoxWithConstraints(
        modifier = modifier
            .fillMaxSize()
            .background(gradient)
            .clipToBounds(),
        contentAlignment = Alignment.Center,
    ) {
        // Oversized square keyed to the larger screen dimension so the -45 deg
        // diagonal motif fills the canvas artistically in every orientation.
        val emblemSize = maxOf(maxWidth, maxHeight) * 0.92f
        Image(
            painter = painterResource(R.drawable.bg_toolbox_emblem),
            contentDescription = null,
            contentScale = ContentScale.Fit,
            modifier = Modifier
                .size(emblemSize)
                .rotate(BACKDROP_EMBLEM_ROTATION_DEG)
                .alpha(if (prominent) 0.24f else 0.11f),
        )
    }
}
