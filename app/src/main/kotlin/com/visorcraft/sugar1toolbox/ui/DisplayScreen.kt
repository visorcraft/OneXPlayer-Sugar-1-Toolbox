package com.visorcraft.sugar1toolbox.ui

import android.app.Activity
import android.app.ActivityOptions
import android.content.Intent
import android.content.pm.PackageManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.MainActivity
import com.visorcraft.sugar1toolbox.helper.DisplayChangeResult
import com.visorcraft.sugar1toolbox.helper.DisplayStateReply
import com.visorcraft.sugar1toolbox.helper.DisplayStatus
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.canStartDisplayChange
import com.visorcraft.sugar1toolbox.helper.changeDisplayPanels
import com.visorcraft.sugar1toolbox.helper.parseDisplayStateReply
import com.visorcraft.sugar1toolbox.launch.LaunchEntry
import com.visorcraft.sugar1toolbox.launch.LaunchStore
import com.visorcraft.sugar1toolbox.launch.buildLaunchIntent
import com.visorcraft.sugar1toolbox.launch.resolveLaunchTarget
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private data class InstalledApp(
    val packageName: String,
    val activityName: String,
    val label: String,
)

private data class PanelChoice(
    val label: String,
    val command: String,
    val state: Int?,
)

private val PANEL_CHOICES = listOf(
    PanelChoice("Both panels", "set-display-state 0", 0),
    PanelChoice("Main only", "set-display-state 2", 2),
    PanelChoice("Lower only", "set-display-state 3", 3),
    PanelChoice("Use the device's own state", "set-display-state reset", null),
)

@Composable
fun DisplayScreen(client: HelperClient, store: LaunchStore, onBack: () -> Unit) {
    val context = LocalContext.current
    var apps by remember { mutableStateOf<List<InstalledApp>>(emptyList()) }
    var entries by remember { mutableStateOf(store.load()) }
    var loaded by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var launchError by remember { mutableStateOf<String?>(null) }
    var displayStatus by remember { mutableStateOf<DisplayStatus?>(null) }
    var displayProblem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var stale by remember { mutableStateOf(false) }
    var pollTrigger by remember { mutableStateOf(0) }
    var panelChangeRunning by remember { mutableStateOf(false) }
    var fusionOpen by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    if (fusionOpen) {
        FusionScreen(client = client, onBack = { fusionOpen = false })
        return
    }

    fun changePanels(choice: PanelChoice) {
        if (!canStartDisplayChange(panelChangeRunning)) return
        val currentDisplayId = context.display.displayId
        // Captured before the command is sent: a poll landing in between would
        // otherwise report the state we are trying to roll back to.
        val previousState = displayStatus?.state
        panelChangeRunning = true
        scope.launch {
            var activityFinished = false
            try {
                val result = changeDisplayPanels(
                    command = choice.command,
                    currentDisplayId = currentDisplayId,
                    previousState = previousState,
                    request = { command ->
                        withContext(Dispatchers.IO) { client.request(command) }
                    },
                    move = { target ->
                        val intent = Intent(context, MainActivity::class.java)
                            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                        val options = ActivityOptions.makeBasic()
                            .setLaunchDisplayId(target)
                            .toBundle()
                        context.startActivity(intent, options)
                        (context as? Activity)?.let {
                            it.finish()
                            activityFinished = true
                        }
                    },
                )
                commandError = when (result) {
                    is DisplayChangeResult.Stay -> result.problem
                    is DisplayChangeResult.Relocated -> null
                }
            } catch (e: Exception) {
                commandError = e.message ?: e::class.java.simpleName
            } finally {
                if (!activityFinished) {
                    panelChangeRunning = false
                    pollTrigger++
                }
            }
        }
    }

    LaunchedEffect(pollTrigger) {
        while (true) {
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.request("display-state"))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            result.fold(
                onSuccess = { reply ->
                    stale = false
                    when (val parsed = parseDisplayStateReply(reply)) {
                        is DisplayStateReply.Status -> {
                            displayStatus = parsed.status
                            displayProblem = null
                        }
                        is DisplayStateReply.Problem -> {
                            displayProblem = parsed.message
                        }
                    }
                },
                onFailure = {
                    displayProblem = it.message ?: it::class.java.simpleName
                    stale = true
                },
            )
            delay(5000)
        }
    }

    LaunchedEffect(Unit) {
        val result = withContext(Dispatchers.IO) {
            try {
                val intent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
                val resolved = context.packageManager.queryIntentActivities(
                    intent,
                    PackageManager.ResolveInfoFlags.of(0),
                )
                Result.success(
                    resolved.map {
                        InstalledApp(
                            packageName = it.activityInfo.packageName,
                            activityName = it.activityInfo.name,
                            label = it.loadLabel(context.packageManager).toString(),
                        )
                    }.distinctBy { it.packageName }.sortedBy { it.label.lowercase() },
                )
            } catch (e: Exception) {
                Result.failure(e)
            }
        }
        result.fold(
            onSuccess = {
                apps = it
                problem = null
            },
            onFailure = { problem = it.message ?: it::class.java.simpleName },
        )
        loaded = true
    }

    fun saveChoice(app: InstalledApp, displayId: Int): LaunchEntry? {
        val entry = LaunchEntry(app.packageName, app.activityName, app.label, displayId)
        return try {
            entries = store.upsert(entry)
            launchError = null
            entry
        } catch (e: Exception) {
            launchError = "Could not save ${app.label}: ${e.message ?: e::class.java.simpleName}"
            null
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
        Text("Display", fontSize = 24.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(12.dp))
        Text("Panels", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(4.dp))
        displayStatus?.let {
            Text(
                "Helper reports ${it.name} (state ${it.state}).",
                style = MaterialTheme.typography.bodySmall,
            )
        } ?: Text("Display state unavailable.", style = MaterialTheme.typography.bodySmall)

        if (stale) {
            Text(
                "Helper not responding — showing the last display state it reported.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        }
        displayProblem?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }
        commandError?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }

        Spacer(Modifier.height(8.dp))
        for (choice in PANEL_CHOICES) {
            val selected = when (choice.state) {
                0 -> displayStatus?.state == 0 || displayStatus?.state == 1
                null -> false
                else -> choice.state == displayStatus?.state
            }
            Button(
                onClick = { changePanels(choice) },
                enabled = !panelChangeRunning,
                colors = ButtonDefaults.buttonColors(
                    containerColor = if (selected) {
                        MaterialTheme.colorScheme.primary
                    } else {
                        MaterialTheme.colorScheme.secondaryContainer
                    },
                ),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(choice.label)
            }
        }

        Spacer(Modifier.height(8.dp))
        Text(
            "This choice lasts until the next reboot.",
            style = MaterialTheme.typography.bodySmall,
        )
        Spacer(Modifier.height(8.dp))
        Button(
            onClick = { fusionOpen = true },
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text("Fusion — one picture across both panels")
        }
        Spacer(Modifier.height(20.dp))
        HorizontalDivider()
        Spacer(Modifier.height(20.dp))
        Text(
            "This launches apps from the Toolbox only; it does not change where the system " +
                "launcher or a recents tap puts a window.",
            style = MaterialTheme.typography.bodySmall,
        )
        Spacer(Modifier.height(20.dp))

        problem?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            Spacer(Modifier.height(8.dp))
        }
        launchError?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            Spacer(Modifier.height(8.dp))
        }

        if (loaded && apps.isEmpty()) {
            Text("No launchable apps found.")
        }

        for (app in apps) {
            val displayId = entries.firstOrNull { it.packageName == app.packageName }?.displayId ?: 0
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(vertical = 10.dp),
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(app.label, modifier = Modifier.weight(1f))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(0 to "Main", 1 to "Lower").forEach { (display, label) ->
                        Button(
                            onClick = { saveChoice(app, display) },
                            colors = ButtonDefaults.buttonColors(
                                containerColor = if (displayId == display) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.secondaryContainer
                                },
                            ),
                        ) {
                            Text(label)
                        }
                    }
                    Button(
                        onClick = {
                            val entry = saveChoice(app, displayId) ?: return@Button
                            val target = resolveLaunchTarget(entry.packageName, entry.activityName)
                            if (target == null) {
                                launchError = "Could not launch ${app.label}: invalid activity name"
                                return@Button
                            }
                            try {
                                val options = ActivityOptions.makeBasic()
                                    .setLaunchDisplayId(entry.displayId)
                                    .toBundle()
                                context.startActivity(buildLaunchIntent(target), options)
                                launchError = null
                            } catch (e: Exception) {
                                launchError = "Could not launch ${app.label}: " +
                                    (e.message ?: e::class.java.simpleName)
                            }
                        },
                    ) {
                        Text("Launch")
                    }
                }
            }
            HorizontalDivider()
        }
    }
}
