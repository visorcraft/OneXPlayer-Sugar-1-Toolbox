package com.visorcraft.sugar1toolbox.ui

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.media.projection.MediaProjectionConfig
import android.media.projection.MediaProjectionManager
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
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
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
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
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.overlay.OverlayService
import com.visorcraft.sugar1toolbox.overlay.overlayStartProblem
import com.visorcraft.sugar1toolbox.record.RecordService
import com.visorcraft.sugar1toolbox.record.RecordState
import com.visorcraft.sugar1toolbox.record.RecordingToggleRequest
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
fun OverlayScreen(
    client: HelperClient,
    recordingToggleRequest: RecordingToggleRequest?,
    onRecordingToggleHandled: () -> Unit,
    onBack: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val preferences = remember {
        context.getSharedPreferences("overlay-screen", Context.MODE_PRIVATE)
    }
    val overlayRunning by OverlayService.running.collectAsState()
    val recordUi by RecordService.uiState.collectAsState()

    var overlayDisplayId by remember {
        mutableIntStateOf(preferences.getInt("overlay-panel", 0).coerceIn(0, 1))
    }
    var enablingOverlay by remember { mutableStateOf(false) }
    var overlayProblem by remember { mutableStateOf<String?>(null) }
    var recordControlProblem by remember { mutableStateOf<String?>(null) }
    var helperProblem by remember { mutableStateOf<String?>(null) }
    var hasOverlayPermission by remember { mutableStateOf(Settings.canDrawOverlays(context)) }

    fun overlayIntent(displayId: Int) = Intent(context, OverlayService::class.java)
        .putExtra(OverlayService.EXTRA_DISPLAY_ID, displayId)

    fun setOverlayEnabled(enabled: Boolean) {
        if (!enabled) {
            context.stopService(Intent(context, OverlayService::class.java))
            overlayProblem = null
            return
        }
        if (enablingOverlay) return

        enablingOverlay = true
        overlayProblem = null
        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.request("grant-overlay ${context.packageName}"))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            val problem = outcome.fold(
                onSuccess = { reply ->
                    overlayStartProblem(
                        permissionHeld = Settings.canDrawOverlays(context),
                        reply = reply,
                        requestFailure = null,
                    )
                },
                onFailure = {
                    overlayStartProblem(
                        permissionHeld = Settings.canDrawOverlays(context),
                        reply = null,
                        requestFailure = it.message ?: it.javaClass.simpleName,
                    )
                },
            )
            if (problem != null) {
                overlayProblem = problem
            } else {
                try {
                    context.startForegroundService(overlayIntent(overlayDisplayId))
                } catch (e: Exception) {
                    overlayProblem = "The overlay cannot start: ${e.message ?: e.javaClass.simpleName}"
                }
            }
            enablingOverlay = false
        }
    }

    fun selectOverlayPanel(displayId: Int) {
        overlayDisplayId = displayId
        preferences.edit().putInt("overlay-panel", displayId).apply()
        if (overlayRunning) {
            try {
                context.startForegroundService(overlayIntent(displayId))
                overlayProblem = null
            } catch (e: Exception) {
                overlayProblem = "Could not move the overlay: ${e.message ?: e.javaClass.simpleName}"
            }
        }
    }

    val consentLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        val resultData = result.data
        if (result.resultCode != Activity.RESULT_OK || resultData == null) {
            RecordService.onConsentDenied()
        } else if (RecordService.canAcceptConsent()) {
            try {
                context.startForegroundService(
                    RecordService.startIntent(context, result.resultCode, resultData, 0)
                )
            } catch (e: Exception) {
                RecordService.onStartError(
                    "Could not start the recording service: ${e.message ?: e.javaClass.simpleName}"
                )
            }
        }
    }

    fun toggleRecording() {
        recordControlProblem = null
        when (recordUi.state) {
            is RecordState.Recording -> try {
                RecordService.stop(context)
            } catch (e: Exception) {
                recordControlProblem = "Could not stop recording: ${e.message ?: e.javaClass.simpleName}"
            }
            RecordState.AwaitingConsent -> Unit
            else -> {
                if (!RecordService.requestStart(0)) return
                try {
                    val manager = context.getSystemService(MediaProjectionManager::class.java)
                    consentLauncher.launch(
                        manager.createScreenCaptureIntent(
                            MediaProjectionConfig.createConfigForDefaultDisplay()
                        )
                    )
                } catch (e: Exception) {
                    RecordService.onStartError(
                        "Could not ask for recording consent: ${e.message ?: e.javaClass.simpleName}"
                    )
                }
            }
        }
    }

    LaunchedEffect(recordingToggleRequest?.id) {
        recordingToggleRequest ?: return@LaunchedEffect
        toggleRecording()
        onRecordingToggleHandled()
    }

    LaunchedEffect(Unit) {
        while (true) {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.status())
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            helperProblem = outcome.exceptionOrNull()?.let { it.message ?: it.javaClass.simpleName }
            hasOverlayPermission = Settings.canDrawOverlays(context)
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
        Text("Overlay and recording", fontSize = 24.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(20.dp))

        helperProblem?.let {
            Text(
                "Helper not reachable: $it",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
            Spacer(Modifier.height(8.dp))
        }

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text("Floating console", style = MaterialTheme.typography.titleMedium)
                Text(
                    if (hasOverlayPermission) {
                        "Android reports the overlay permission as granted."
                    } else {
                        "The helper grant is checked before the overlay starts."
                    },
                    style = MaterialTheme.typography.bodySmall,
                )
            }
            Switch(
                checked = overlayRunning,
                onCheckedChange = ::setOverlayEnabled,
                enabled = !enablingOverlay,
            )
        }
        Spacer(Modifier.height(12.dp))
        Text("Overlay panel", style = MaterialTheme.typography.titleMedium)
        PanelSelector(
            selectedDisplayId = overlayDisplayId,
            enabled = !enablingOverlay,
            onSelect = ::selectOverlayPanel,
        )
        overlayProblem?.let {
            Spacer(Modifier.height(8.dp))
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }

        Spacer(Modifier.height(24.dp))
        HorizontalDivider()
        Spacer(Modifier.height(24.dp))
        Text("Screen recording", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(4.dp))
        Text(
            "This release records the top panel (Main, display 0), not the Lower panel. " +
                "Android asks for consent each time; denying it leaves no recording running.",
            style = MaterialTheme.typography.bodySmall,
        )
        Spacer(Modifier.height(12.dp))

        Button(
            onClick = ::toggleRecording,
            enabled = recordUi.state !is RecordState.AwaitingConsent,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                when (recordUi.state) {
                    is RecordState.Recording -> "Stop recording"
                    RecordState.AwaitingConsent -> "Waiting for Android consent"
                    else -> "Start recording"
                }
            )
        }
        Spacer(Modifier.height(8.dp))
        when (val state = recordUi.state) {
            is RecordState.Recording -> Text("Recording Main (display ${state.displayId}).")
            RecordState.AwaitingConsent -> Text("Waiting for the Android consent dialog.")
            is RecordState.Failed -> Text(
                state.reason,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
            RecordState.Idle -> recordUi.outputPath?.let { Text("Saved: $it") }
        }
        recordControlProblem?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }
        Spacer(Modifier.height(8.dp))
        Text(
            "Recordings are written to ${RecordService.recordingDirectory(context).absolutePath}",
            style = MaterialTheme.typography.bodySmall,
        )
    }
}

@Composable
private fun PanelSelector(
    selectedDisplayId: Int,
    enabled: Boolean,
    onSelect: (Int) -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        listOf(0 to "Main", 1 to "Lower").forEach { (displayId, label) ->
            Button(
                onClick = { onSelect(displayId) },
                enabled = enabled,
                colors = ButtonDefaults.buttonColors(
                    containerColor = if (selectedDisplayId == displayId) {
                        MaterialTheme.colorScheme.primary
                    } else {
                        MaterialTheme.colorScheme.secondaryContainer
                    },
                ),
                modifier = Modifier.weight(1f),
            ) {
                Text(label)
            }
        }
    }
}
