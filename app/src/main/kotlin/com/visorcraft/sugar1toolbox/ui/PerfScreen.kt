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
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import com.visorcraft.sugar1toolbox.helper.PerfStatus
import com.visorcraft.sugar1toolbox.helper.PerfStatusParser
import com.visorcraft.sugar1toolbox.helper.adoptPolledMode
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private val performanceModes = listOf("quiet", "balanced", "performance")

@Composable
fun PerfScreen(client: HelperClient, onBack: () -> Unit) {
    var status by remember { mutableStateOf<PerfStatus?>(null) }
    var selectedMode by remember { mutableStateOf("balanced") }
    var interacting by remember { mutableStateOf(false) }
    var stale by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var pollTrigger by remember { mutableStateOf(0) }
    val scope = rememberCoroutineScope()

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
                    interacting = false
                },
                onFailure = {
                    commandError = it.message ?: it::class.java.simpleName
                    interacting = false
                },
            )
        }
    }

    LaunchedEffect(pollTrigger) {
        while (true) {
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(PerfStatusParser.parse(client.request("perf")))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }

            result.fold(
                onSuccess = {
                    status = it
                    selectedMode = adoptPolledMode(selectedMode, it.mode, interacting)
                    stale = false
                    problem = null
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
        Text("Performance", fontSize = 24.sp, fontWeight = FontWeight.Bold)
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

        StatRow("Mode", current.mode)
        HorizontalDivider()
        StatRow("CPU cap", if (current.cpuCapped) "in force" else "not in force")
        StatRow("GPU cap", if (current.gpuCapped) "in force" else "not in force")
        StatRow("Power save", if (current.powerSave) "on" else "off")

        Spacer(Modifier.height(24.dp))
        Text("Performance mode", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (mode in performanceModes) {
                Button(
                    onClick = {
                        interacting = true
                        selectedMode = mode
                        send("set-perf-mode $mode")
                    },
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (mode == selectedMode) {
                            MaterialTheme.colorScheme.primary
                        } else {
                            MaterialTheme.colorScheme.secondaryContainer
                        },
                    ),
                    modifier = Modifier.weight(1f),
                ) {
                    Text(mode.replaceFirstChar { it.uppercase() })
                }
            }
        }

        Spacer(Modifier.height(10.dp))
        Text(
            when (selectedMode) {
                "quiet" -> "Max battery & silent zero-RPM fan below 58 °C (Power Save on, Cortex-X4 paused, sub-knee CPU/GPU clocks)."
                "balanced" -> "Efficiency sweet spot for cool sustained gaming (~85% peak speed at lower voltage/heat, 680 MHz GPU)."
                else -> "Full unlocked SG8350P clocks (3.30 GHz X4, 1050 MHz GPU) and Qualcomm WALT/bus performance tuning."
            },
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        commandError?.let {
            Spacer(Modifier.height(8.dp))
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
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
