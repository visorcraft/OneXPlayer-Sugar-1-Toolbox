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
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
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
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.PowerStatus
import com.visorcraft.sugar1toolbox.helper.PowerStatusParser
import com.visorcraft.sugar1toolbox.helper.adoptPolledSlider
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** The driver rejects anything below 1, so the slider does not offer 0. */
private const val CAPACITY_MIN = 1
private const val CAPACITY_MAX = 100

@Composable
fun PowerScreen(client: HelperClient, onBack: () -> Unit) {
    var status by remember { mutableStateOf<PowerStatus?>(null) }
    var stale by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var pollTrigger by remember { mutableStateOf(0) }
    var dragging by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    // Positional: the Kotlin parameter names on this overload do not match the
    // JVM signature, so naming them fails to resolve.
    val sliderState = rememberSliderState(
        CAPACITY_MAX.toFloat(), CAPACITY_MAX - CAPACITY_MIN, CAPACITY_MIN.toFloat()..CAPACITY_MAX.toFloat()
    )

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
                        commandError = HelperReply.message(reply)
                    } else {
                        commandError = null
                        pollTrigger++
                    }
                },
                onFailure = { commandError = it.message ?: it::class.java.simpleName },
            )
        }
    }

    LaunchedEffect(pollTrigger) {
        while (true) {
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(PowerStatusParser.parse(client.request("power")))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }

            result.fold(
                onSuccess = {
                    status = it
                    stale = false
                    problem = null
                    sliderState.value =
                        adoptPolledSlider(sliderState.value, it.maxCapacity, dragging)
                },
                onFailure = {
                    // Keep the last known values and the controls. One flaky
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
        Text("Power", fontSize = 24.sp, fontWeight = FontWeight.Bold)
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

        StatRow("Charger", if (current.chargerOnline) "connected" else "not connected")
        StatRow("Bypass", if (current.bypass) "on" else "off")
        StatRow("Charge limit", "${current.maxCapacity} %")
        HorizontalDivider()

        Spacer(Modifier.height(24.dp))
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text("Bypass", style = MaterialTheme.typography.titleMedium)
                Text(
                    if (current.bypassAllowed) {
                        "Routes power around the battery. Needs a charger."
                    } else {
                        "Unavailable: no charger is connected."
                    },
                    style = MaterialTheme.typography.bodySmall,
                )
            }
            Switch(
                checked = current.bypass,
                // Bypass with no charger would leave the device with no power
                // path, so the control is disabled rather than left to fail.
                enabled = current.bypassAllowed || current.bypass,
                onCheckedChange = { send("set-bypass ${if (it) 1 else 0}") },
            )
        }

        commandError?.let {
            Spacer(Modifier.height(8.dp))
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }

        Spacer(Modifier.height(24.dp))
        Text("Charge limit", style = MaterialTheme.typography.titleMedium)
        Text(
            "${sliderState.value.toInt()} % — the driver accepts 1 to 100.",
            style = MaterialTheme.typography.bodySmall,
        )
        Slider(
            state = sliderState,
            // This overload does not write the value back itself.
            onValueChange = {
                dragging = true
                sliderState.value = it
            },
            onValueChangeFinished = {
                // Send before clearing the flag: a poll that lands between
                // the two would otherwise put the driver's value back and
                // this would send that instead of what was dragged to.
                send("set-charge-limit ${sliderState.value.toInt()}")
                dragging = false
            },
            modifier = Modifier.fillMaxWidth(),
        )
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
