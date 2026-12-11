package com.visorcraft.sugar1toolbox.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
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
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.PadStatus
import com.visorcraft.sugar1toolbox.helper.PadStatusParser
import com.visorcraft.sugar1toolbox.helper.adoptPolledPad
import com.visorcraft.sugar1toolbox.helper.adoptPolledSlider
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale

private val padButtons = listOf("A", "B", "X", "Y", "L1", "R1", "Select", "Start", "Mode", "L3", "R3")
private val padAxes = listOf("Left X", "Left Y", "Right X", "Right Y")

@Composable
fun PadScreen(client: HelperClient, onBack: () -> Unit) {
    var status by remember { mutableStateOf<PadStatus?>(null) }
    var stale by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var calibrationError by remember { mutableStateOf<String?>(null) }
    var calibrationLoaded by remember { mutableStateOf(false) }
    var pollTrigger by remember { mutableStateOf(0) }
    var interacting by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    val deadzoneState = rememberSliderState(0f, 0, 0f..32768f)
    val rapidRateState = rememberSliderState(0f, 29, 0f..30f)
    val scaleStates = listOf(
        rememberSliderState(1f, 0, 0.25f..4f),
        rememberSliderState(1f, 0, 0.25f..4f),
        rememberSliderState(1f, 0, 0.25f..4f),
        rememberSliderState(1f, 0, 0.25f..4f),
    )
    val offsetStates = listOf(
        remember { mutableStateOf("0") },
        remember { mutableStateOf("0") },
        remember { mutableStateOf("0") },
        remember { mutableStateOf("0") },
    )

    fun send(command: String, afterSuccess: () -> Unit = {}) {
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
                        commandError = HelperReply.message(reply)
                    } else {
                        commandError = null
                        afterSuccess()
                        pollTrigger++
                    }
                    interacting = false
                },
                onFailure = {
                    commandError = it.message ?: it::class.java.simpleName
                    interacting = false
                },
            )
        }
    }

    fun update(changed: PadStatus, command: String) {
        interacting = true
        status = changed
        send(command)
    }

    fun scaleValue(value: Float): String =
        String.format(Locale.US, "%.3f", value).trimEnd('0').trimEnd('.')

    fun sendScales() {
        send("set-gamepad cal_scale ${scaleStates.joinToString(",") { scaleValue(it.value) }}")
    }

    LaunchedEffect(pollTrigger) {
        while (true) {
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(PadStatusParser.parse(client.request("gamepad")))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }

            result.fold(
                onSuccess = {
                    if (!calibrationLoaded) {
                        scaleStates.forEachIndexed { axis, state -> state.value = it.calScale[axis].toFloat() }
                        offsetStates.forEachIndexed { axis, state ->
                            state.value = it.calOffset[axis].toString()
                        }
                        calibrationLoaded = true
                    }
                    status = adoptPolledPad(status ?: it, it, interacting)
                    stale = false
                    problem = null
                    deadzoneState.value = adoptPolledSlider(deadzoneState.value, it.deadzone, interacting)
                    rapidRateState.value =
                        adoptPolledSlider(rapidRateState.value, it.rapidFireHz, interacting)
                },
                onFailure = {
                    stale = true
                    problem = it.message ?: it::class.java.simpleName
                },
            )
            delay(1000)
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(24.dp),
    ) {
        TextButton(onClick = onBack) {
            Text("Back")
        }
        Text("Gamepad", fontSize = 24.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(8.dp))
        Text(
            "XInput/DInput switching is unavailable: it changes the controller's USB descriptor " +
                "and cannot be emulated by the helper.",
            style = MaterialTheme.typography.bodySmall,
        )
        Spacer(Modifier.height(12.dp))

        val current = status
        if (current == null) {
            Text(waitingHeadline(problem), fontSize = 18.sp, fontWeight = FontWeight.Medium)
            Spacer(Modifier.height(8.dp))
            problem?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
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

        if (!current.present) {
            Text(
                "Controller not found — reconnect it or power-cycle the MCU",
                fontSize = 18.sp,
                fontWeight = FontWeight.Medium,
            )
            Spacer(Modifier.height(8.dp))
            Text(
                "The helper keeps looking for the controller and power-cycles the MCU after a bus drop.",
                style = MaterialTheme.typography.bodySmall,
            )
            return@Column
        }

        Text("Controller connected", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(16.dp))
        PadSwitch("Swap ABXY", "Use the swapped Xbox face-button layout.", current.abxyStyle) {
            update(current.copy(abxyStyle = it), "set-gamepad abxy_style ${if (it) 1 else 0}")
        }
        PadSwitch("Swap L1/L2", "Each bumper acts as its trigger and each trigger as its bumper.", current.l1l2Swap) {
            update(current.copy(l1l2Swap = it), "set-gamepad l1l2_swap ${if (it) 1 else 0}")
        }
        PadSwitch(
            "Mouse mode",
            "The left stick moves the pointer on the main panel, A clicks, B right-clicks " +
                "and the D-pad scrolls.",
            current.mouseMode,
        ) {
            update(current.copy(mouseMode = it), "set-gamepad mouse_mode ${if (it) 1 else 0}")
        }

        Spacer(Modifier.height(16.dp))
        Text("Deadzone: ${deadzoneState.value.toInt()}", style = MaterialTheme.typography.titleMedium)
        Text("Applies symmetrically to the four stick axes only.", style = MaterialTheme.typography.bodySmall)
        Slider(
            state = deadzoneState,
            onValueChange = {
                interacting = true
                deadzoneState.value = it
            },
            onValueChangeFinished = {
                send("set-gamepad deadzone ${deadzoneState.value.toInt()}")
            },
            modifier = Modifier.fillMaxWidth(),
        )

        HorizontalDivider()
        Spacer(Modifier.height(16.dp))
        Text("Calibration", style = MaterialTheme.typography.titleMedium)
        Text("Scale is 0.25 to 4.0. Offset is added after scaling.", style = MaterialTheme.typography.bodySmall)
        for (axis in padAxes.indices) {
            Spacer(Modifier.height(12.dp))
            Text(padAxes[axis], style = MaterialTheme.typography.titleSmall)
            Text("Scale ${scaleValue(scaleStates[axis].value)}", style = MaterialTheme.typography.bodySmall)
            Slider(
                state = scaleStates[axis],
                onValueChange = {
                    interacting = true
                    scaleStates[axis].value = it
                },
                onValueChangeFinished = { sendScales() },
                modifier = Modifier.fillMaxWidth(),
            )
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                OutlinedTextField(
                    value = offsetStates[axis].value,
                    onValueChange = {
                        interacting = true
                        offsetStates[axis].value = it
                    },
                    label = { Text("Offset") },
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    singleLine = true,
                    modifier = Modifier.weight(1f),
                )
                Button(onClick = {
                    val parsed = offsetStates.map { it.value.toDoubleOrNull() }
                    if (parsed.any { it == null || !it.isFinite() }) {
                        calibrationError = "Every offset must be a finite number."
                    } else {
                        calibrationError = null
                        val values = parsed.filterNotNull().joinToString(",") { it.toString() }
                        send("set-gamepad cal_offset $values")
                    }
                }) {
                    Text("Apply")
                }
            }
        }
        calibrationError?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }

        HorizontalDivider()
        Spacer(Modifier.height(16.dp))
        Text("Rapid fire: ${rapidRateState.value.toInt()} Hz", style = MaterialTheme.typography.titleMedium)
        Text("0 Hz turns rapid fire off; the maximum is 30 Hz.", style = MaterialTheme.typography.bodySmall)
        Slider(
            state = rapidRateState,
            onValueChange = {
                interacting = true
                rapidRateState.value = it
            },
            onValueChangeFinished = {
                send("set-gamepad rapid_fire_hz ${rapidRateState.value.toInt()}")
            },
            modifier = Modifier.fillMaxWidth(),
        )
        MaskPicker("Rapid-fire buttons", current.rapidFireMask) { mask ->
            update(current.copy(rapidFireMask = mask), "set-gamepad rapid_fire_mask $mask")
        }

        Spacer(Modifier.height(16.dp))
        MaskPicker("Locked buttons", current.lockedMask) { mask ->
            update(current.copy(lockedMask = mask), "set-gamepad locked $mask")
        }

        commandError?.let {
            Spacer(Modifier.height(8.dp))
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }
        Spacer(Modifier.height(20.dp))
        Button(onClick = {
            interacting = true
            send("gamepad-reset") {
                scaleStates.forEach { it.value = 1f }
                offsetStates.forEach { it.value = "0" }
                deadzoneState.value = 0f
                rapidRateState.value = 0f
            }
        }) {
            Text("Reset gamepad settings")
        }
    }
}

@Composable
private fun PadSwitch(title: String, description: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 8.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            Text(description, style = MaterialTheme.typography.bodySmall)
        }
        Switch(checked = checked, onCheckedChange = onChange)
    }
}

@Composable
private fun MaskPicker(title: String, mask: Int, onChange: (Int) -> Unit) {
    Text(title, style = MaterialTheme.typography.titleMedium)
    Spacer(Modifier.height(8.dp))
    for (row in padButtons.withIndex().chunked(3)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            for ((index, name) in row) {
                val selected = mask and (1 shl index) != 0
                Button(
                    onClick = { onChange(mask xor (1 shl index)) },
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (selected) {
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
            repeat(3 - row.size) { Spacer(Modifier.weight(1f)) }
        }
        Spacer(Modifier.height(8.dp))
    }
}
