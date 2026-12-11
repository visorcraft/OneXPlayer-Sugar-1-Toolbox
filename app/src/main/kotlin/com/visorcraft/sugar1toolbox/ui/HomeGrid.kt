package com.visorcraft.sugar1toolbox.ui

import androidx.annotation.DrawableRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.visorcraft.sugar1toolbox.R
import com.visorcraft.sugar1toolbox.helper.VerticalNavDirection
import com.visorcraft.sugar1toolbox.helper.crossDisplayTargetForHomeGrid

enum class Area(val label: String, @DrawableRes val iconRes: Int) {
    FAN("Fan", R.drawable.ic_area_fan),
    POWER("Power", R.drawable.ic_area_power),
    PERFORMANCE("Performance", R.drawable.ic_area_performance),
    LIGHT("Light", R.drawable.ic_area_light),
    DISPLAY("Display", R.drawable.ic_area_display),
    GAMEPAD("Gamepad", R.drawable.ic_area_gamepad),
    MAPPING("Key mapping", R.drawable.ic_area_mapping),
    OVERLAY("Overlay", R.drawable.ic_area_overlay),
}

fun areaRows(): List<List<Area>> = listOf(
    listOf(Area.FAN, Area.POWER, Area.PERFORMANCE, Area.LIGHT),
    listOf(Area.DISPLAY, Area.GAMEPAD, Area.MAPPING, Area.OVERLAY),
)

/** Between two tiles, and between the two rows. */
internal const val HOME_GAP_DP = 16f

/**
 * Reserved height above each tile for the active toolbox carry handle so
 * switching focus never shifts row geometry or clips the top row.
 */
internal const val HOME_HANDLE_DP = 18f

/**
 * What a tile needs under it for its label: the 8 dp spacer plus the two
 * lines the label is allowed. Reserving the worst case is what keeps the
 * last row on screen when a label wraps, because the tile is sized before
 * the label is laid out.
 *
 * This is the default theme's two-line label. [HomeGrid] passes the real
 * height, so a larger font scale shrinks the tiles rather than pushing the
 * bottom row off the screen.
 */
internal const val HOME_LABEL_DP = 56f

/** Below this a tile stops being a target a thumb can hit. */
internal const val HOME_TILE_MIN_DP = 48f

/**
 * The edge of a square tile, in dp, that lets every row of the grid fit the
 * space it is given.
 *
 * The tile is the smaller of what the width allows and what the height
 * allows. Sizing it from the width alone is what pushed the bottom row off
 * the large screen in landscape: four tiles a quarter of the width wide are
 * two rows taller than a 1080-pixel-high window.
 *
 * A window too short for the labels gets [HOME_TILE_MIN_DP] and overflows on
 * purpose, rather than laying out a tile with a zero or negative edge.
 */
internal fun homeTileSize(
    widthDp: Float,
    heightDp: Float,
    rows: Int,
    columns: Int,
    gapDp: Float = HOME_GAP_DP,
    labelDp: Float = HOME_LABEL_DP,
): Float {
    if (rows < 1 || columns < 1) return HOME_TILE_MIN_DP

    val widest = (widthDp - gapDp * (columns - 1)) / columns
    val tallest = (heightDp - gapDp * (rows - 1)) / rows - labelDp
    return minOf(widest, tallest).coerceAtLeast(HOME_TILE_MIN_DP)
}

@Composable
fun HomeGrid(
    rows: List<List<Area>>,
    selectedArea: Area = Area.FAN,
    currentDisplayId: Int = 0,
    windowFocusTick: Int = 0,
    onSelectedAreaChanged: (Area) -> Unit = {},
    onCrossDisplayFocus: (Int) -> Unit = {},
    onAreaSelected: (Area) -> Unit,
    modifier: Modifier = Modifier,
) {
    val gap = HOME_GAP_DP.dp
    val labelSpace = 8.dp + with(LocalDensity.current) {
        MaterialTheme.typography.bodyLarge.lineHeight.toDp()
    } * 2
    val chromeSpace = labelSpace + HOME_HANDLE_DP.dp
    val focusRequesters = remember(rows) {
        rows.flatten().associateWith { FocusRequester() }
    }

    LaunchedEffect(windowFocusTick) {
        runCatching { focusRequesters[selectedArea]?.requestFocus() }
    }

    // Sized to the window rather than scrolled: a grid that scrolls still
    // hides its bottom row, which is the thing this is here to stop.
    BoxWithConstraints(
        modifier = modifier
            .fillMaxSize()
            .onPreviewKeyEvent { keyEvent ->
                if (keyEvent.type != KeyEventType.KeyDown ||
                    keyEvent.nativeKeyEvent.repeatCount > 0
                ) {
                    return@onPreviewKeyEvent false
                }
                val direction = when (keyEvent.key) {
                    Key.DirectionDown -> VerticalNavDirection.DOWN
                    Key.DirectionUp -> VerticalNavDirection.UP
                    else -> return@onPreviewKeyEvent false
                }
                val target = crossDisplayTargetForHomeGrid(
                    currentDisplayId = currentDisplayId,
                    rows = rows,
                    selectedArea = selectedArea,
                    direction = direction,
                ) ?: return@onPreviewKeyEvent false
                onCrossDisplayFocus(target)
                true
            }
            .padding(24.dp),
        contentAlignment = Alignment.Center,
    ) {
        val tile = homeTileSize(
            widthDp = maxWidth.value,
            heightDp = maxHeight.value,
            rows = rows.size,
            columns = rows.maxOfOrNull { it.size } ?: 1,
            gapDp = HOME_GAP_DP,
            labelDp = chromeSpace.value,
        ).dp

        Column(verticalArrangement = Arrangement.spacedBy(gap)) {
            for (row in rows) {
                Row(horizontalArrangement = Arrangement.spacedBy(gap)) {
                    for (area in row) {
                        AreaTile(
                            area = area,
                            selected = area == selectedArea,
                            focusRequester = focusRequesters[area],
                            onFocused = { onSelectedAreaChanged(area) },
                            onAreaSelected = {
                                onSelectedAreaChanged(area)
                                onAreaSelected(area)
                            },
                            modifier = Modifier.width(tile),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun AreaTile(
    area: Area,
    selected: Boolean,
    focusRequester: FocusRequester?,
    onFocused: () -> Unit,
    onAreaSelected: (Area) -> Unit,
    modifier: Modifier = Modifier,
) {
    Column(modifier = modifier, horizontalAlignment = Alignment.CenterHorizontally) {
        // Reserve identical handle height above every box so focus changes
        // never shift tiles. The matte-black toolbox handle appears cleanly
        // on top of the active box, matching the Sugar 1 Toolbox app icon.
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(HOME_HANDLE_DP.dp),
            contentAlignment = Alignment.BottomCenter,
        ) {
            if (selected) {
                ToolboxHandle(
                    modifier = Modifier
                        .fillMaxWidth(0.56f)
                        .height(HOME_HANDLE_DP.dp),
                )
            }
        }

        Surface(
            onClick = { onAreaSelected(area) },
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(1f)
                .then(
                    if (focusRequester != null) {
                        Modifier.focusRequester(focusRequester)
                    } else {
                        Modifier
                    },
                )
                .onFocusChanged { state ->
                    if (state.isFocused) onFocused()
                }
                .semantics(mergeDescendants = true) {
                    contentDescription = area.label
                    this.selected = selected
                },
            shape = RoundedCornerShape(16.dp),
            color = if (selected) Color(0xFFF35B3A) else Color(0xFFEB5232),
            border = if (selected) {
                BorderStroke(2.5.dp, Color(0xFFF8FAFC).copy(alpha = 0.92f))
            } else {
                BorderStroke(1.dp, Color(0xFF0B0E14).copy(alpha = 0.45f))
            },
            shadowElevation = if (selected) 10.dp else 3.dp,
        ) {
            Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                val iconSize = if (area == Area.DISPLAY) 54.dp else 48.dp
                Icon(
                    painter = painterResource(area.iconRes),
                    contentDescription = null,
                    modifier = Modifier.size(iconSize),
                    tint = Color.Unspecified,
                )
            }
        }
        Spacer(Modifier.height(8.dp))
        Text(
            text = area.label,
            modifier = Modifier.clearAndSetSemantics {},
            style = MaterialTheme.typography.bodyLarge.copy(
                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            ),
            color = if (selected) {
                MaterialTheme.colorScheme.onBackground
            } else {
                MaterialTheme.colorScheme.onSurfaceVariant
            },
            textAlign = TextAlign.Center,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

/**
 * Sculpted matte-black carry handle mounted directly atop the selected tile,
 * mirroring the dark toolbox handle atop the Sugar 1 application icon.
 * A subtle slate-silver outer rim and top highlight keep the black arch crisp
 * against the dark watermarked background.
 */
@Composable
private fun ToolboxHandle(modifier: Modifier = Modifier) {
    Canvas(modifier = modifier) {
        val w = size.width
        val h = size.height
        val barThick = (h * 0.40f).coerceIn(5.dp.toPx(), 9.dp.toPx())
        val padX = barThick * 0.72f
        val topY = barThick * 0.62f
        val cornerR = (h * 0.46f).coerceAtMost(w * 0.24f)

        val arch = Path().apply {
            moveTo(padX, h + 2f)
            lineTo(padX, topY + cornerR)
            quadraticTo(padX, topY, padX + cornerR, topY)
            lineTo(w - padX - cornerR, topY)
            quadraticTo(w - padX, topY, w - padX, topY + cornerR)
            lineTo(w - padX, h + 2f)
        }

        // Crisp metallic-slate outer outline so the matte-black handle stands
        // out clearly over the dark slate backdrop.
        drawPath(
            path = arch,
            color = Color(0xFF94A3B8),
            style = Stroke(
                width = barThick + 2.6.dp.toPx(),
                cap = StrokeCap.Butt,
                join = StrokeJoin.Round,
            ),
        )
        // Matte-black toolbox handle body.
        drawPath(
            path = arch,
            color = Color(0xFF0B0E13),
            style = Stroke(
                width = barThick,
                cap = StrokeCap.Butt,
                join = StrokeJoin.Round,
            ),
        )
        // Subtle charcoal-metallic specular highlight along the top grip bar.
        val gripInset = padX + cornerR * 0.65f
        val gripW = (w - gripInset * 2f).coerceAtLeast(0f)
        if (gripW > 0f) {
            drawRoundRect(
                color = Color(0xFF334155),
                topLeft = Offset(gripInset, topY - barThick * 0.28f),
                size = Size(gripW, barThick * 0.30f),
                cornerRadius = CornerRadius(barThick * 0.15f, barThick * 0.15f),
            )
        }
    }
}
