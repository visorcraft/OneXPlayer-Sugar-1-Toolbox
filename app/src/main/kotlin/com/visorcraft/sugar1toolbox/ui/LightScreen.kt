package com.visorcraft.sugar1toolbox.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderState
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberSliderState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.LightControllerMissing
import com.visorcraft.sugar1toolbox.helper.LightStatus
import com.visorcraft.sugar1toolbox.helper.adoptPolledSlider
import com.visorcraft.sugar1toolbox.helper.LightingUnavailable
import com.visorcraft.sugar1toolbox.helper.lightEffectName
import com.visorcraft.sugar1toolbox.helper.parseLightReply
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private const val BRIGHTNESS_MIN = 1
private const val BRIGHTNESS_MAX = 4
private const val CHANNEL_MAX = 255
private const val EFFECT_MIN = 1
private const val EFFECT_MAX = 255

/** Animated firmware effects (0x01–0x0C), all hardware-verified on Sugar 1. */
private val effects = listOf(
    0x01 to "Lollipop",
    0x02 to "Juice",
    0x03 to "Fast Cycle",
    0x04 to "Color Step",
    0x05 to "Spectrum",
    0x06 to "Breathe",
    0x07 to "Ring Pulse",
    0x08 to "Orange",
    0x09 to "Devil",
    0x0A to "Mint",
    0x0B to "Berry Spin",
    0x0C to "Rainbow",
)

/** Blinking & static firmware presets (0x0D–0x14), hardware-verified on Sugar 1. */
private val blinkAndStaticEffects = listOf(
    0x0D to "Red Blink",
    0x0E to "Green Blink",
    0x0F to "Blue Blink",
    0x10 to "Yellow Blink",
    0x11 to "Cyan Blink",
    0x12 to "Purple Blink",
    0x13 to "White Blink",
    0x14 to "Solid Pink",
)

/** Three to a row so labels remain readable on both portrait and landscape panels. */
private val effectRows = effects.chunked(3)
private val blinkAndStaticRows = blinkAndStaticEffects.chunked(3)

@Composable
fun LightScreen(client: HelperClient, onBack: () -> Unit) {
    var status by remember { mutableStateOf<LightStatus?>(null) }
    // The helper is up in both of these, and each is a different thing to
    // tell the user from a poll that has not answered yet.
    var controllerMissing by remember { mutableStateOf(false) }
    var unavailable by remember { mutableStateOf<String?>(null) }
    var stale by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var pollTrigger by remember { mutableStateOf(0) }
    // True while one of the sliders is being dragged. The thumbs belong to
    // the user until they let go.
    var dragging by remember { mutableStateOf(false) }
    var effectText by remember { mutableStateOf("") }
    var effectError by remember { mutableStateOf<String?>(null) }
    val scope = rememberCoroutineScope()

    // Positional: the Kotlin parameter names on this overload do not match the
    // JVM signature, so naming them fails to resolve.
    val brightnessState = rememberSliderState(
        BRIGHTNESS_MIN.toFloat(), BRIGHTNESS_MAX - BRIGHTNESS_MIN,
        BRIGHTNESS_MIN.toFloat()..BRIGHTNESS_MAX.toFloat()
    )
    val redState = rememberSliderState(0f, 0, 0f..CHANNEL_MAX.toFloat())
    val greenState = rememberSliderState(0f, 0, 0f..CHANNEL_MAX.toFloat())
    val blueState = rememberSliderState(0f, 0, 0f..CHANNEL_MAX.toFloat())

    fun send(command: String) {
        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.request(command))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }

            outcome.fold(
                onSuccess = { reply ->
                    if (HelperReply.isError(reply)) {
                        commandError = nextRefusal(
                            commandError,
                            LightCommandEvent.Refused(HelperReply.message(reply)),
                        )
                    } else {
                        commandError = nextRefusal(commandError, LightCommandEvent.Accepted)
                        pollTrigger++
                    }
                },
                onFailure = {
                    commandError = nextRefusal(
                        commandError,
                        LightCommandEvent.Refused(it.message ?: it::class.java.simpleName),
                    )
                },
            )
        }
    }

    LaunchedEffect(pollTrigger) {
        while (true) {
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(parseLightReply(client.request("light")))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }

            result.fold(
                onSuccess = {
                    // The status always follows the helper. It used to be gated
                    // on `dragging`, which meant a gesture that never fired
                    // onValueChangeFinished — a cancelled drag, a pointer
                    // released outside the track, focus lost mid-drag — left
                    // the flag set and froze the Lights switch and the mode
                    // until the screen was left and reopened.
                    //
                    // Only the sliders are protected from the poll, because
                    // they are the controls a drag owns. The switch has no
                    // drag, so nothing can be fighting the user there.
                    status = it
                    controllerMissing = false
                    unavailable = null
                    stale = false
                    problem = null
                    brightnessState.value =
                        adoptPolledSlider(brightnessState.value, it.brightness, dragging)
                    redState.value = adoptPolledSlider(redState.value, it.r, dragging)
                    greenState.value = adoptPolledSlider(greenState.value, it.g, dragging)
                    blueState.value = adoptPolledSlider(blueState.value, it.b, dragging)
                },
                onFailure = {
                    // Keep the last known values and the controls. One flaky
                    // second must not blank the screen.
                    unavailable = (it as? LightingUnavailable)?.message
                    controllerMissing = it is LightControllerMissing
                    stale = true
                    problem = it.message ?: it::class.java.simpleName
                },
            )
            // The poll reports what the controller holds, never the fate of a
            // command, so a refusal stands until the next command or a
            // dismissal.
            commandError = nextRefusal(commandError, LightCommandEvent.Polled)
            delay(1000)
        }
    }

    // More here than on the other screens, so the column scrolls rather than
    // running off the bottom of the screen.
    Box(modifier = Modifier.fillMaxSize()) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .verticalScroll(rememberScrollState())
                .padding(24.dp),
        ) {
            TextButton(onClick = onBack) {
                Text("Back")
            }
            Text("Lighting", fontSize = 24.sp, fontWeight = FontWeight.Bold)
            Spacer(Modifier.height(20.dp))

            val current = status
            val refused = unavailable
            if (current == null) {
                // Nothing has been reported yet, so say which of the reasons for
                // that holds rather than showing controls that cannot work.
                if (controllerMissing) {
                    Text("Lighting controller not found", fontSize = 18.sp, fontWeight = FontWeight.Medium)
                    Spacer(Modifier.height(8.dp))
                    Text(
                        "The helper is running but cannot find this device's lighting " +
                            "controller, so the lighting cannot be controlled. It looks for " +
                            "the controller again on its own.",
                        style = MaterialTheme.typography.bodySmall,
                    )
                } else if (refused != null) {
                    Text("Lighting unavailable", fontSize = 18.sp, fontWeight = FontWeight.Medium)
                    Spacer(Modifier.height(8.dp))
                    Text(refused, style = MaterialTheme.typography.bodySmall)
                } else {
                    Text(waitingHeadline(problem), fontSize = 18.sp, fontWeight = FontWeight.Medium)
                    Spacer(Modifier.height(8.dp))
                    problem?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
                }
                return@Column
            }

            if (stale) {
                Text(
                    "Helper not responding — showing the last values it reported.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error,
                )
                problem?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
                Spacer(Modifier.height(8.dp))
            }

            StatRow("Lights", if (current.on) "on" else "off")
            StatRow("Brightness", "${current.brightness} of $BRIGHTNESS_MAX")
            // An id that has no name is shown as the byte it is, not hidden.
            StatRow("Mode", lightEffectName(current.model) ?: "effect ${current.model}")
            HorizontalDivider()

            Spacer(Modifier.height(24.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("Lights", style = MaterialTheme.typography.titleMedium)
                Switch(
                    checked = current.on,
                    onCheckedChange = { send("set-light-power ${if (it) 1 else 0}") },
                )
            }

            Spacer(Modifier.height(24.dp))
            Text("Brightness", style = MaterialTheme.typography.titleMedium)
            Text(
                "${brightnessState.value.toInt()} of $BRIGHTNESS_MAX",
                style = MaterialTheme.typography.bodySmall,
            )
            Slider(
                state = brightnessState,
                // This overload does not write the value back itself.
                onValueChange = {
                    dragging = true
                    brightnessState.value = it
                },
                onValueChangeFinished = {
                    // Send before clearing the flag: a poll that lands between the
                    // two would otherwise put the controller's value back and this
                    // would send that instead of what was dragged to.
                    send("set-light-brightness ${brightnessState.value.toInt()}")
                    dragging = false
                },
                modifier = Modifier.fillMaxWidth(),
            )

            Spacer(Modifier.height(24.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("Colour", style = MaterialTheme.typography.titleMedium)
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Box(
                        modifier = Modifier
                            .size(20.dp)
                            .background(
                                Color(redState.value.toInt(), greenState.value.toInt(), blueState.value.toInt()),
                                CircleShape,
                            )
                    )
                    Text(
                        "${redState.value.toInt()}, ${greenState.value.toInt()}, ${blueState.value.toInt()}",
                        style = MaterialTheme.typography.bodyLarge,
                        fontWeight = FontWeight.Medium,
                    )
                }
            }
            Text(
                "Picking a colour switches to solid colour and turns the lights on.",
                style = MaterialTheme.typography.bodySmall,
            )

            fun sendColour() {
                send(
                    "set-light-color ${redState.value.toInt()}," +
                        "${greenState.value.toInt()},${blueState.value.toInt()}"
                )
            }
            ChannelSlider("Red", redState, onDrag = { dragging = true }, onFinished = {
                sendColour()
                dragging = false
            })
            ChannelSlider("Green", greenState, onDrag = { dragging = true }, onFinished = {
                sendColour()
                dragging = false
            })
            ChannelSlider("Blue", blueState, onDrag = { dragging = true }, onFinished = {
                sendColour()
                dragging = false
            })

            Spacer(Modifier.height(24.dp))
            Text("Effects", style = MaterialTheme.typography.titleMedium)
            Text(
                "Picking an effect turns the lights on.",
                style = MaterialTheme.typography.bodySmall,
            )
            Spacer(Modifier.height(8.dp))
            for (row in effectRows) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    for ((id, name) in row) {
                        Button(
                            onClick = { send("set-light-effect $id") },
                            colors = ButtonDefaults.buttonColors(
                                containerColor = if (current.model == id) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.secondaryContainer
                                },
                            ),
                            modifier = Modifier.weight(1f),
                        ) {
                            Text(name)
                        }
                    }
                }
                Spacer(Modifier.height(8.dp))
            }

            Spacer(Modifier.height(16.dp))
            Text("Blinking & static presets", style = MaterialTheme.typography.titleMedium)
            Spacer(Modifier.height(8.dp))
            for (row in blinkAndStaticRows) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    for ((id, name) in row) {
                        Button(
                            onClick = { send("set-light-effect $id") },
                            colors = ButtonDefaults.buttonColors(
                                containerColor = if (current.model == id) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.secondaryContainer
                                },
                            ),
                            modifier = Modifier.weight(1f),
                        ) {
                            Text(name)
                        }
                    }
                    repeat(3 - row.size) {
                        Spacer(Modifier.weight(1f))
                    }
                }
                Spacer(Modifier.height(8.dp))
            }

            Spacer(Modifier.height(16.dp))
            Text("Effect by id", style = MaterialTheme.typography.titleMedium)
            Text(
                "All 20 Sugar 1 firmware effects (1–20) are mapped above. Higher ids " +
                    "(21–255) produced no effect on hardware, but the field remains " +
                    "available for probing.",
                style = MaterialTheme.typography.bodySmall,
            )
            Spacer(Modifier.height(8.dp))
            OutlinedTextField(
                value = effectText,
                onValueChange = { text ->
                    effectText = text.filter { it.isDigit() }.take(3)
                },
                label = { Text("Effect id, $EFFECT_MIN to $EFFECT_MAX") },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
            )
            Spacer(Modifier.height(8.dp))
            Button(
                onClick = {
                    val id = effectText.toIntOrNull()
                    if (id == null || id !in EFFECT_MIN..EFFECT_MAX) {
                        effectError = "Enter a whole number from $EFFECT_MIN to $EFFECT_MAX."
                    } else {
                        effectError = null
                        send("set-light-effect $id")
                    }
                },
            ) {
                Text("Apply effect id")
            }
            effectError?.let {
                Spacer(Modifier.height(8.dp))
                Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
        }

        // Drawn over the column rather than inside it. Everything below the
        // Lights switch is reached by scrolling, so a refusal drawn up there is
        // above the top of what the user can see by the time they have
        // scrolled down to the control they tapped, and the tap looks like it
        // did nothing.
        when (refusalPlacement(commandError)) {
            RefusalPlacement.Hidden -> Unit
            RefusalPlacement.Pinned -> RefusalBanner(
                message = commandError.orEmpty(),
                onDismiss = { commandError = nextRefusal(commandError, LightCommandEvent.Dismissed) },
                modifier = Modifier.align(Alignment.BottomCenter),
            )
        }
    }
}

/**
 * A refused command, pinned over the bottom of the screen so it is visible
 * wherever the column is scrolled to. It stands until the next command or
 * until it is dismissed.
 */
@Composable
private fun RefusalBanner(message: String, onDismiss: () -> Unit, modifier: Modifier = Modifier) {
    Row(
        modifier = modifier
            .fillMaxWidth()
            .background(MaterialTheme.colorScheme.surface)
            .padding(horizontal = 24.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            message,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.error,
            modifier = Modifier.weight(1f),
        )
        TextButton(onClick = onDismiss) {
            Text("Dismiss")
        }
    }
}

@Composable
private fun ChannelSlider(label: String, state: SliderState, onDrag: () -> Unit, onFinished: () -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(label, style = MaterialTheme.typography.bodySmall)
        Text("${state.value.toInt()}", style = MaterialTheme.typography.bodySmall)
    }
    Slider(
        state = state,
        // This overload does not write the value back itself.
        onValueChange = {
            onDrag()
            state.value = it
        },
        onValueChangeFinished = onFinished,
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun StatRow(label: String, value: String) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 10.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, style = MaterialTheme.typography.bodyLarge)
        Text(value, style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Medium)
    }
}
