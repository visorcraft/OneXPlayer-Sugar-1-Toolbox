package com.visorcraft.sugar1toolbox

import android.app.ActivityOptions
import android.content.Intent
import android.graphics.Color
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.lifecycle.lifecycleScope
import com.visorcraft.sugar1toolbox.helper.DisplayStatusParser
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.VerticalNavDirection
import com.visorcraft.sugar1toolbox.helper.crossDisplayTargetForEdge
import com.visorcraft.sugar1toolbox.helper.startupRelocationDisplayId
import com.visorcraft.sugar1toolbox.launch.LaunchStore
import com.visorcraft.sugar1toolbox.ui.Area
import com.visorcraft.sugar1toolbox.ui.DisplayScreen
import com.visorcraft.sugar1toolbox.ui.FanScreen
import com.visorcraft.sugar1toolbox.ui.HomeGrid
import com.visorcraft.sugar1toolbox.ui.KeymapScreen
import com.visorcraft.sugar1toolbox.ui.LightScreen
import com.visorcraft.sugar1toolbox.ui.OverlayScreen
import com.visorcraft.sugar1toolbox.ui.PadScreen
import com.visorcraft.sugar1toolbox.record.RecordingToggleDispatcher
import com.visorcraft.sugar1toolbox.ui.PerfScreen
import com.visorcraft.sugar1toolbox.ui.PowerScreen
import com.visorcraft.sugar1toolbox.ui.ToolboxBackdrop
import com.visorcraft.sugar1toolbox.ui.ToolboxTheme
import com.visorcraft.sugar1toolbox.ui.areaRows
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class MainActivity : ComponentActivity() {
    private var windowFocusTick by mutableIntStateOf(0)

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) windowFocusTick++
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        // The app draws edge to edge over a dark slate artistic backdrop, so
        // ask the system for crisp light status/navigation bar icons.
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
        )
        super.onCreate(savedInstanceState)

        // The helper writes its port and token here at start.
        val client = HelperClient(File(filesDir, "helper.conf"))
        val launchStore = LaunchStore(File(filesDir, "display-launches.txt"))

        setContent {
            ToolboxTheme {
                CompositionLocalProvider(
                    LocalContentColor provides MaterialTheme.colorScheme.onBackground,
                ) {
                    ToolboxScreens(
                        client = client,
                        launchStore = launchStore,
                        currentDisplayId = display?.displayId ?: 0,
                        windowFocusTick = windowFocusTick,
                    )
                }
            }
        }
        relocateIfCurrentPanelIsOff(client)
    }

    private fun relocateIfCurrentPanelIsOff(client: HelperClient) {
        val relocationAttempted = intent.getBooleanExtra(EXTRA_DISPLAY_RELOCATION_ATTEMPTED, false)
        lifecycleScope.launch {
            val reply = withContext(Dispatchers.IO) {
                try {
                    client.request("display-state")
                } catch (e: Exception) {
                    null
                }
            } ?: return@launch
            if (HelperReply.isError(reply)) return@launch
            val status = try {
                DisplayStatusParser.parse(reply)
            } catch (e: IllegalArgumentException) {
                return@launch
            }
            val currentDisplayId = display?.displayId ?: return@launch
            val target = startupRelocationDisplayId(
                status.state,
                currentDisplayId,
                relocationAttempted,
            ) ?: return@launch

            try {
                val relaunch = Intent(this@MainActivity, MainActivity::class.java)
                    .putExtra(EXTRA_DISPLAY_RELOCATION_ATTEMPTED, true)
                val options = ActivityOptions.makeBasic()
                    .setLaunchDisplayId(target)
                    .toBundle()
                startActivity(relaunch, options)
                finish()
            } catch (e: Exception) {
                // Leave this activity visible if the system refuses the move.
            }
        }
    }

    private companion object {
        const val EXTRA_DISPLAY_RELOCATION_ATTEMPTED =
            "com.visorcraft.sugar1toolbox.DISPLAY_RELOCATION_ATTEMPTED"
    }
}

@Composable
private fun ToolboxScreens(
    client: HelperClient,
    launchStore: LaunchStore,
    currentDisplayId: Int,
    windowFocusTick: Int,
) {
    val recordingToggleRequest by RecordingToggleDispatcher.requests.collectAsState()
    var area by rememberSaveable { mutableStateOf<Area?>(null) }
    var focusedHomeArea by rememberSaveable { mutableStateOf(Area.FAN) }
    val scope = rememberCoroutineScope()

    fun focusDisplay(targetDisplayId: Int) {
        scope.launch(Dispatchers.IO) {
            runCatching { client.request("focus-display $targetDisplayId") }
        }
    }

    LaunchedEffect(recordingToggleRequest?.id) {
        if (recordingToggleRequest != null) area = Area.OVERLAY
    }

    BackHandler(enabled = area != null) {
        area = null
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .onKeyEvent { keyEvent ->
                if (area == null ||
                    keyEvent.type != KeyEventType.KeyDown ||
                    keyEvent.nativeKeyEvent.repeatCount > 0
                ) {
                    return@onKeyEvent false
                }
                val direction = when (keyEvent.key) {
                    Key.DirectionDown -> VerticalNavDirection.DOWN
                    Key.DirectionUp -> VerticalNavDirection.UP
                    else -> return@onKeyEvent false
                }
                val target = crossDisplayTargetForEdge(currentDisplayId, direction)
                    ?: return@onKeyEvent false
                focusDisplay(target)
                true
            },
    ) {
        ToolboxBackdrop(prominent = area == null)

        // Apps targeting this SDK draw edge to edge by default, so without this the
        // grid and screens sit under the system bars. Padding the root covers both.
        Column(modifier = Modifier.fillMaxSize().systemBarsPadding()) {
            // Each screen polls the helper itself, so only the visible one is
            // composed and only one socket is open at a time.
            when (val selectedArea = area) {
                null -> HomeGrid(
                    rows = areaRows(),
                    selectedArea = focusedHomeArea,
                    currentDisplayId = currentDisplayId,
                    windowFocusTick = windowFocusTick,
                    onSelectedAreaChanged = { focusedHomeArea = it },
                    onCrossDisplayFocus = ::focusDisplay,
                    onAreaSelected = { area = it },
                )
                Area.FAN -> FanScreen(client, onBack = { area = null })
                Area.POWER -> PowerScreen(client, onBack = { area = null })
                Area.PERFORMANCE -> PerfScreen(client, onBack = { area = null })
                Area.LIGHT -> LightScreen(client, onBack = { area = null })
                Area.DISPLAY -> DisplayScreen(client, launchStore, onBack = { area = null })
                Area.GAMEPAD -> PadScreen(client, onBack = { area = null })
                Area.MAPPING -> KeymapScreen(client, onBack = { area = null })
                Area.OVERLAY -> OverlayScreen(
                    client,
                    recordingToggleRequest,
                    RecordingToggleDispatcher::handled,
                    onBack = { area = null },
                )
            }
        }
    }
}
