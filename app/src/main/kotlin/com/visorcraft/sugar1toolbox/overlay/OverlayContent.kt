package com.visorcraft.sugar1toolbox.overlay

import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import com.visorcraft.sugar1toolbox.ui.ToolboxTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp

data class OverlayState(
    val duty: Int,
    val rpm: Int,
    val temperatureC: Int,
    val mode: String,
    val bypass: Boolean,
    val bypassAllowed: Boolean = true,
)

fun collapsedText(state: OverlayState): String = "${state.duty}% · ${state.temperatureC}°C"

@Composable
fun OverlayContent(
    state: OverlayState?,
    expanded: Boolean,
    commandInFlight: Boolean,
    statusText: String?,
    onToggleExpanded: () -> Unit,
    onDrag: (Offset) -> Unit,
    onDragEnd: () -> Unit,
    onCycleMode: () -> Unit,
    onToggleBypass: () -> Unit,
    onOpenToolbox: () -> Unit,
    onToggleRecording: () -> Unit,
) {
    ToolboxTheme {
        if (expanded) {
            Surface(
                modifier = Modifier.width(292.dp),
                shape = RoundedCornerShape(18.dp),
                tonalElevation = 6.dp,
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Text(
                        "Toolbox",
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable(onClick = onToggleExpanded),
                        fontWeight = FontWeight.Bold,
                        textAlign = TextAlign.Center,
                    )
                    Spacer(Modifier.height(12.dp))

                    if (state == null) {
                        Text("Waiting for helper…")
                    } else {
                        Text("Fan duty: ${state.duty}%")
                        Text("RPM: ${state.rpm}")
                        Text("Hottest: ${state.temperatureC}°C")
                        Text("Performance mode: ${state.mode}")
                        Text("Bypass: ${if (state.bypass) "on" else "off"}")
                    }

                    statusText?.let {
                        Spacer(Modifier.height(6.dp))
                        Text(
                            it,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.error,
                        )
                    }

                    Spacer(Modifier.height(12.dp))
                    HorizontalDivider()
                    Spacer(Modifier.height(12.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Button(
                            onClick = onCycleMode,
                            enabled = state != null && !commandInFlight,
                            modifier = Modifier.weight(1f),
                        ) {
                            Text("Cycle mode", textAlign = TextAlign.Center)
                        }
                        Button(
                            onClick = onToggleBypass,
                            enabled = state != null && !commandInFlight &&
                                (state.bypassAllowed || state.bypass),
                            modifier = Modifier.weight(1f),
                        ) {
                            Text(
                                if (state?.bypass == true) "Bypass off" else "Bypass on",
                                textAlign = TextAlign.Center,
                            )
                        }
                    }
                    Spacer(Modifier.height(8.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Button(onClick = onOpenToolbox, modifier = Modifier.weight(1f)) {
                            Text("Open Toolbox", textAlign = TextAlign.Center)
                        }
                        Button(onClick = onToggleRecording, modifier = Modifier.weight(1f)) {
                            Text("Start/stop recording", textAlign = TextAlign.Center)
                        }
                    }
                }
            }
        } else {
            Surface(
                modifier = Modifier
                    .size(100.dp)
                    .pointerInput(Unit) {
                        detectDragGestures(
                            onDragEnd = onDragEnd,
                            onDrag = { change, dragAmount ->
                                change.consume()
                                onDrag(dragAmount)
                            },
                        )
                    }
                    .clickable(onClick = onToggleExpanded),
                shape = CircleShape,
                tonalElevation = 6.dp,
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.Center,
                ) {
                    Text(
                        state?.let(::collapsedText) ?: "--% · --°C",
                        style = MaterialTheme.typography.bodyMedium,
                        fontWeight = FontWeight.Bold,
                        textAlign = TextAlign.Center,
                    )
                }
            }
        }
    }
}
