package com.visorcraft.sugar1toolbox.ui

import android.content.Intent
import android.content.pm.PackageManager
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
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
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.fusion.FusionController
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.launch.resolveLaunchTarget
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private data class FusionApp(
    val packageName: String,
    val activityName: String,
    val label: String,
)

/**
 * Fusion: one picture across both panels.
 *
 * The app picks what goes on the canvas; the helper creates the display and
 * injects the touch this app forwards from the two panels.
 */
@Composable
fun FusionScreen(client: HelperClient, onBack: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var apps by remember { mutableStateOf<List<FusionApp>>(emptyList()) }
    var loaded by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var running by remember { mutableStateOf(FusionController.isRunning()) }
    var starting by remember { mutableStateOf(false) }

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
                        FusionApp(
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

    fun start(app: FusionApp) {
        if (starting) return
        val target = resolveLaunchTarget(app.packageName, app.activityName)
        if (target == null) {
            problem = "${app.label} has no launchable activity."
            return
        }
        starting = true
        scope.launch {
            val failure = withContext(Dispatchers.IO) {
                FusionController.start(context, client, target)
            }
            problem = failure
            running = FusionController.isRunning()
            starting = false
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(24.dp),
    ) {
        TextButton(onClick = onBack) { Text("Back") }
        Text("Fusion", fontSize = 24.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(12.dp))
        Text(
            "One picture across both panels. The app runs on a single " +
                "3400x1080 canvas; the top panel shows its left 2160 pixels and the " +
                "lower panel the rest. Touches on either panel reach the app, except " +
                "the top-left corner of the top panel, which stops fusion.",
            style = MaterialTheme.typography.bodySmall,
        )
        Spacer(Modifier.height(12.dp))

        if (running) {
            Button(
                onClick = {
                    scope.launch {
                        withContext(Dispatchers.IO) { FusionController.stop(client) }
                        running = FusionController.isRunning()
                    }
                },
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text("Stop fusion")
            }
            Spacer(Modifier.height(12.dp))
        }

        problem?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            Spacer(Modifier.height(12.dp))
        }

        if (!loaded) {
            Text("Reading the installed apps…", style = MaterialTheme.typography.bodySmall)
        } else if (apps.isEmpty()) {
            Text("No launchable apps found.", style = MaterialTheme.typography.bodySmall)
        } else {
            HorizontalDivider()
            Spacer(Modifier.height(8.dp))
            for (app in apps) {
                Button(
                    onClick = { start(app) },
                    enabled = !starting && !running,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(app.label)
                }
                Spacer(Modifier.height(8.dp))
            }
        }
    }
}
