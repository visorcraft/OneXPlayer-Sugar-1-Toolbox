package com.visorcraft.sugar1toolbox.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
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
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.helper.FanMode
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.HelperStatus
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** fan1_state clamps to 0..99. There is no 100, so the slider stops at 99. */
private const val DUTY_MAX = 99

@Composable
fun FanScreen(client: HelperClient, onBack: () -> Unit) {
    var status by remember { mutableStateOf<HelperStatus?>(null) }
    var stale by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var pollTrigger by remember { mutableStateOf(0) }
    val scope = rememberCoroutineScope()

    // Positional: the Kotlin parameter names on this overload do not match the
    // JVM signature, so naming them fails to resolve.
    val sliderState = rememberSliderState(20f, DUTY_MAX - 1, 0f..DUTY_MAX.toFloat())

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
                        // The helper refused. Say so, rather than letting the
                        // user believe the tap worked.
                        commandError = HelperReply.message(reply)
                    } else {
                        commandError = null
                        // Show the new state now instead of up to a second later.
                        pollTrigger++
                    }
                },
                onFailure = {
                    commandError = it.message ?: it::class.java.simpleName
                },
            )
        }
    }

    // Keyed on pollTrigger so a successful command re-polls immediately.
    LaunchedEffect(pollTrigger) {
        while (true) {
            // The socket is blocking I/O, so it must not run on the main thread.
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.status())
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }

            result.fold(
                onSuccess = {
                    status = it
                    stale = false
                    problem = null
                    // In manual mode the slider belongs to the user. Syncing it
                    // from the poll would fight their finger mid-drag, so the
                    // helper's echo is only adopted outside manual mode.
                    if (it.mode != FanMode.MANUAL) {
                        sliderState.value = it.manualDuty.toFloat()
                    }
                },
                onFailure = {
                    // Keep the last known readings and the controls. One flaky
                    // second must not blank the screen.
                    stale = true
                    problem = it.message ?: it::class.java.simpleName
                },
            )
            delay(1000)
        }
    }

    Column(
        // The panels are short in landscape and the content is taller than
        // one screen, so without this the last controls sit under the
        // navigation bar with no way to reach them.
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(24.dp),
    ) {
        TextButton(onClick = onBack) {
            Text("Back")
        }
        Text("Sugar 1 Toolbox", fontSize = 24.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(20.dp))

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

        StatRow("Mode", current.mode.wire)
        HorizontalDivider()
        StatRow("Hottest", "${current.hottestC} °C")
        StatRow("Fan duty", "${current.duty} %")
        StatRow("Fan speed", "${current.rpm} rpm")
        HorizontalDivider()
        StatRow("Temperature demands", "${current.floor} %")

        Spacer(Modifier.height(24.dp))
        Text("Fan mode", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(8.dp))

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (mode in FanMode.entries) {
                Button(
                    onClick = { send("set-mode ${mode.wire}") },
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (mode == current.mode) {
                            MaterialTheme.colorScheme.primary
                        } else {
                            MaterialTheme.colorScheme.secondaryContainer
                        },
                    ),
                    modifier = Modifier.weight(1f),
                ) {
                    Text(mode.wire)
                }
            }
        }

        commandError?.let {
            Spacer(Modifier.height(8.dp))
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }

        Spacer(Modifier.height(24.dp))
        Text("Manual duty", style = MaterialTheme.typography.titleMedium)
        Text(
            "${sliderState.value.toInt()} % — the temperature demands " +
                "${current.floor} %, and that wins if it is higher.",
            style = MaterialTheme.typography.bodySmall,
        )
        Slider(
            state = sliderState,
            // This overload does not write the value back itself; without
            // this the thumb never moves and no duty is ever sent.
            onValueChange = { sliderState.value = it },
            onValueChangeFinished = {
                send("set-manual ${sliderState.value.toInt()}")
            },
            enabled = current.mode == FanMode.MANUAL,
            modifier = Modifier.fillMaxWidth(),
        )

        if (current.duty != current.floor) {
            Spacer(Modifier.height(12.dp))
            Text(
                "The fan is at ${current.duty}% while the temperature asks for " +
                    "${current.floor}%.",
                style = MaterialTheme.typography.bodySmall,
            )
        }
    }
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
