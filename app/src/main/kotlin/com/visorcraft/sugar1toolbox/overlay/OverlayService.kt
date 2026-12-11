package com.visorcraft.sugar1toolbox.overlay

import android.app.ActivityOptions
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.hardware.display.DisplayManager
import android.os.IBinder
import android.os.SystemClock
import android.provider.Settings
import android.util.Log
import android.view.Display
import android.view.Gravity
import android.view.MotionEvent
import android.view.WindowManager
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.platform.ComposeView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.ViewModelStore
import androidx.lifecycle.ViewModelStoreOwner
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.lifecycle.setViewTreeViewModelStoreOwner
import androidx.savedstate.SavedStateRegistry
import androidx.savedstate.SavedStateRegistryController
import androidx.savedstate.SavedStateRegistryOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import com.visorcraft.sugar1toolbox.MainActivity
import com.visorcraft.sugar1toolbox.R
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.HelperStatus
import com.visorcraft.sugar1toolbox.helper.PerfStatus
import com.visorcraft.sugar1toolbox.helper.PerfStatusParser
import com.visorcraft.sugar1toolbox.helper.PowerStatus
import com.visorcraft.sugar1toolbox.helper.PowerStatusParser
import com.visorcraft.sugar1toolbox.helper.adoptPolledMode
import com.visorcraft.sugar1toolbox.record.RecordingToggleDispatcher
import java.io.File
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.math.roundToInt

class OverlayService : Service() {
    private val controller = OverlayController()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val refreshRequests = Channel<Unit>(Channel.CONFLATED)
    private val client by lazy { HelperClient(File(filesDir, "helper.conf")) }

    private var displayId = Display.DEFAULT_DISPLAY
    private var windowManager: WindowManager? = null
    private var composeView: ComposeView? = null
    private var layoutParams: WindowManager.LayoutParams? = null
    private var lifecycleOwner: OverlayLifecycleOwner? = null
    private var attached = false
    private var displayWidth = 0
    private var displayHeight = 0
    private var idleJob: Job? = null
    private var pollJob: Job? = null

    private var overlayState by mutableStateOf<OverlayState?>(null)
    private var expanded by mutableStateOf(false)
    private var commandInFlight by mutableStateOf(false)
    private var commandRevision = 0L
    private var stale by mutableStateOf(false)
    private var helperOutageStartedAt: Long? = null
    private var pollProblem by mutableStateOf<String?>(null)
    private var commandError by mutableStateOf<String?>(null)

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        startForeground(
            NOTIFICATION_ID,
            createNotification(),
            ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE,
        )

        if (!Settings.canDrawOverlays(this)) {
            reportAndStop("Overlay permission is missing; the floating console cannot start.")
            return START_NOT_STICKY
        }

        val requestedDisplay = intent?.getIntExtra(EXTRA_DISPLAY_ID, Display.DEFAULT_DISPLAY)
            ?: Display.DEFAULT_DISPLAY
        if (composeView != null && requestedDisplay == displayId) return START_NOT_STICKY

        removeOverlay()
        showOverlay(requestedDisplay)
        return START_NOT_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        mutableRunning.value = false
        idleJob?.cancel()
        pollJob?.cancel()
        scope.cancel()
        refreshRequests.close()
        removeOverlay()
        super.onDestroy()
    }

    private fun showOverlay(requestedDisplay: Int) {
        val display = if (requestedDisplay >= 0) {
            getSystemService(DisplayManager::class.java).getDisplay(requestedDisplay)
        } else {
            null
        }
        if (display == null || !display.isValid) {
            reportAndStop("Display $requestedDisplay is not available; the floating console cannot start.")
            return
        }

        try {
            val windowContext = createDisplayContext(display).createWindowContext(
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                null,
            )
            val manager = windowContext.getSystemService(WindowManager::class.java)
            val preferences = getSharedPreferences(POSITION_PREFERENCES, MODE_PRIVATE)
            val params = WindowManager.LayoutParams(
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                OverlayController.windowFlags(false),
                android.graphics.PixelFormat.TRANSLUCENT,
            ).apply {
                gravity = Gravity.TOP or Gravity.START
                x = preferences.getInt(positionKey(requestedDisplay, "x"), INITIAL_X)
                y = preferences.getInt(positionKey(requestedDisplay, "y"), INITIAL_Y)
            }
            val owner = OverlayLifecycleOwner()
            owner.create()
            val view = ComposeView(windowContext).apply {
                setViewTreeLifecycleOwner(owner)
                setViewTreeViewModelStoreOwner(owner)
                setViewTreeSavedStateRegistryOwner(owner)
                setContent {
                    OverlayContent(
                        state = overlayState,
                        expanded = expanded,
                        commandInFlight = commandInFlight,
                        statusText = currentStatusText(),
                        onToggleExpanded = ::toggleExpanded,
                        onDrag = ::dragOverlay,
                        onDragEnd = ::savePosition,
                        onCycleMode = ::cyclePerformanceMode,
                        onToggleBypass = ::toggleBypass,
                        onOpenToolbox = { openToolbox(false) },
                        onToggleRecording = { openToolbox(true) },
                    )
                }
                setOnTouchListener { _, event ->
                    if (event.action == MotionEvent.ACTION_OUTSIDE && controller.expanded) {
                        controller.onOutsideTap()
                        collapseOverlay()
                        true
                    } else {
                        false
                    }
                }
            }

            displayId = requestedDisplay
            displayWidth = windowContext.resources.displayMetrics.widthPixels
            displayHeight = windowContext.resources.displayMetrics.heightPixels
            windowManager = manager
            layoutParams = params
            lifecycleOwner = owner
            composeView = view
            manager.addView(view, params)
            attached = true
            view.post {
                val restored = restoreOverlayPosition(
                    saved = OverlayPosition(params.x, params.y),
                    default = OverlayPosition(INITIAL_X, INITIAL_Y),
                    bubbleWidth = view.width,
                    bubbleHeight = view.height,
                    displayWidth = displayWidth,
                    displayHeight = displayHeight,
                )
                params.x = restored.x
                params.y = restored.y
                if (attached && composeView === view) {
                    manager.updateViewLayout(view, params)
                    savePosition()
                }
            }
            owner.resume()
            mutableRunning.value = true
            startPolling()
        } catch (e: Exception) {
            removeOverlay()
            reportAndStop("Could not create the floating console: ${e.message ?: e.javaClass.simpleName}")
        }
    }

    private fun toggleExpanded() {
        val restartIdle = controller.onTap()
        if (restartIdle) restartIdleCollapse() else idleJob?.cancel()
        updateWindowFlags()
        if (!controller.expanded) return

        val manager = windowManager ?: return
        val view = composeView ?: return
        val params = layoutParams ?: return
        view.post {
            if (!attached || composeView !== view || layoutParams !== params || !controller.expanded) {
                return@post
            }
            val position = expandedOverlayPosition(
                anchor = OverlayPosition(params.x, params.y),
                displayWidth = displayWidth,
                displayHeight = displayHeight,
                panelWidth = view.width,
                panelHeight = view.height,
            )
            params.x = position.x
            params.y = position.y
            manager.updateViewLayout(view, params)
        }
    }

    private fun collapseOverlay() {
        controller.collapse()
        idleJob?.cancel()
        updateWindowFlags()
    }

    private fun restartIdleCollapse() {
        if (!controller.expanded) return
        idleJob?.cancel()
        idleJob = scope.launch {
            delay(IDLE_TIMEOUT_MS)
            controller.onIdleTimeout()
            collapseOverlay()
        }
    }

    private fun updateWindowFlags() {
        expanded = controller.expanded
        val manager = windowManager ?: return
        val view = composeView ?: return
        val params = layoutParams ?: return
        params.flags = OverlayController.windowFlags(controller.expanded)
        if (attached) manager.updateViewLayout(view, params)
    }

    private fun dragOverlay(amount: Offset) {
        val manager = windowManager ?: return
        val view = composeView ?: return
        val params = layoutParams ?: return
        val position = dragOverlayPosition(
            current = OverlayPosition(params.x, params.y),
            deltaX = amount.x.roundToInt(),
            deltaY = amount.y.roundToInt(),
            bubbleWidth = view.width,
            bubbleHeight = view.height,
            displayWidth = displayWidth,
            displayHeight = displayHeight,
        )
        params.x = position.x
        params.y = position.y
        if (attached) manager.updateViewLayout(view, params)
    }

    private fun savePosition() {
        val params = layoutParams ?: return
        getSharedPreferences(POSITION_PREFERENCES, MODE_PRIVATE).edit()
            .putInt(positionKey(displayId, "x"), params.x)
            .putInt(positionKey(displayId, "y"), params.y)
            .apply()
    }

    private fun startPolling() {
        if (pollJob != null) return
        pollJob = scope.launch {
            while (isActive) {
                val pollStartedAt = SystemClock.elapsedRealtime()
                pollHelper()
                val elapsedMs = SystemClock.elapsedRealtime() - pollStartedAt
                val waitMs = remainingPollDelay(elapsedMs)
                if (waitMs > 0) {
                    withTimeoutOrNull(waitMs) { refreshRequests.receive() }
                } else {
                    refreshRequests.tryReceive()
                }
            }
        }
    }

    private suspend fun pollHelper() {
        val pollRevision = commandRevision
        val pollBeganDuringCommand = commandInFlight
        val outcome = withContext(Dispatchers.IO) {
            try {
                Result.success(
                    PolledStatus(
                        helper = client.status(),
                        performance = PerfStatusParser.parse(client.request("perf")),
                        power = PowerStatusParser.parse(client.request("power")),
                    ),
                )
            } catch (e: Exception) {
                Result.failure(e)
            }
        }

        val nowMs = SystemClock.elapsedRealtime()
        helperOutageStartedAt = nextHelperOutage(
            succeeded = outcome.isSuccess,
            currentStartedAt = helperOutageStartedAt,
            nowMs = nowMs,
        )
        if (shouldStopForHelperOutage(helperOutageStartedAt, nowMs)) {
            reportAndStop("The helper has been unreachable for 5 seconds; stopping the floating console.")
            return
        }

        val decision = pollDecision(
            pollRevision = pollRevision,
            commandRevision = commandRevision,
            pollBeganDuringCommand = pollBeganDuringCommand,
            commandInFlight = commandInFlight,
        )
        if (!decision.apply) return
        val preserveControls = decision.preserveControls

        outcome.fold(
            onSuccess = { polled ->
                val current = overlayState
                overlayState = OverlayState(
                    duty = polled.helper.duty,
                    rpm = polled.helper.rpm,
                    temperatureC = polled.helper.hottestC,
                    mode = adoptPolledMode(
                        current?.mode ?: polled.performance.mode,
                        polled.performance.mode,
                        preserveControls,
                    ),
                    bypass = if (preserveControls && current != null) {
                        current.bypass
                    } else {
                        polled.power.bypass
                    },
                    bypassAllowed = polled.power.bypassAllowed,
                )
                stale = false
                pollProblem = null
            },
            onFailure = {
                stale = true
                pollProblem = it.message ?: it.javaClass.simpleName
            },
        )
    }

    private fun cyclePerformanceMode() {
        val current = overlayState ?: return
        if (commandInFlight) return
        val next = nextPerformanceMode(current.mode)
        sendCommand("set-perf-mode $next") { it.copy(mode = next) }
    }

    private fun toggleBypass() {
        val current = overlayState ?: return
        if (commandInFlight || (!current.bypassAllowed && !current.bypass)) return
        val enabled = !current.bypass
        sendCommand("set-bypass ${if (enabled) 1 else 0}") { it.copy(bypass = enabled) }
    }

    private fun sendCommand(command: String, optimisticUpdate: (OverlayState) -> OverlayState) {
        val current = overlayState ?: return
        commandRevision++
        commandInFlight = true
        overlayState = optimisticUpdate(current)
        commandError = null
        restartIdleCollapse()
        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.request(command))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            commandInFlight = false
            outcome.fold(
                onSuccess = { reply ->
                    commandError = if (HelperReply.isError(reply)) HelperReply.message(reply) else null
                },
                onFailure = {
                    commandError = it.message ?: it.javaClass.simpleName
                },
            )
            refreshRequests.trySend(Unit)
        }
    }

    private fun currentStatusText(): String? = when {
        commandError != null -> commandError
        stale -> "Helper poll failed; showing the last good values. $pollProblem"
        overlayState == null -> pollProblem ?: "Connecting to helper…"
        else -> null
    }

    private fun openToolbox(requestRecordingToggle: Boolean) {
        restartIdleCollapse()
        if (requestRecordingToggle) RecordingToggleDispatcher.request(Display.DEFAULT_DISPLAY)
        val intent = Intent(this, MainActivity::class.java).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_REORDER_TO_FRONT)
        }
        val options = ActivityOptions.makeBasic().setLaunchDisplayId(displayId)
        startActivity(intent, options.toBundle())
    }

    private fun removeOverlay() {
        idleJob?.cancel()
        val view = composeView
        if (view != null && attached) {
            try {
                windowManager?.removeView(view)
            } catch (_: IllegalArgumentException) {
            }
        }
        attached = false
        view?.disposeComposition()
        lifecycleOwner?.destroy()
        composeView = null
        lifecycleOwner = null
        windowManager = null
        layoutParams = null
        displayWidth = 0
        displayHeight = 0
        controller.collapse()
        expanded = false
    }

    private fun createNotificationChannel() {
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Floating console",
            NotificationManager.IMPORTANCE_LOW,
        )
        getSystemService(NotificationManager::class.java).createNotificationChannel(channel)
    }

    private fun createNotification(): Notification = Notification.Builder(this, CHANNEL_ID)
        .setContentTitle("Toolbox floating console")
        .setContentText("The floating console is active.")
        .setSmallIcon(R.mipmap.ic_launcher)
        .setCategory(Notification.CATEGORY_SERVICE)
        .setOngoing(true)
        .build()

    private fun reportAndStop(message: String) {
        Log.w(TAG, message)
        Toast.makeText(this, message, Toast.LENGTH_LONG).show()
        stopSelf()
    }

    private fun positionKey(display: Int, axis: String) = "display_$display.$axis"

    private data class PolledStatus(
        val helper: HelperStatus,
        val performance: PerfStatus,
        val power: PowerStatus,
    )

    companion object {
        private val mutableRunning = MutableStateFlow(false)
        val running: StateFlow<Boolean> = mutableRunning.asStateFlow()

        const val EXTRA_DISPLAY_ID = "com.visorcraft.sugar1toolbox.extra.OVERLAY_DISPLAY_ID"

        private const val TAG = "OverlayService"
        private const val CHANNEL_ID = "floating_console"
        private const val NOTIFICATION_ID = 41
        private const val POSITION_PREFERENCES = "overlay-positions"
        private const val INITIAL_X = 24
        private const val INITIAL_Y = 24
        private const val IDLE_TIMEOUT_MS = 10_000L
    }
}

private class OverlayLifecycleOwner : LifecycleOwner, ViewModelStoreOwner, SavedStateRegistryOwner {
    private val lifecycleRegistry = LifecycleRegistry(this)
    private val store = ViewModelStore()
    private val savedStateController = SavedStateRegistryController.create(this)

    override val lifecycle: Lifecycle get() = lifecycleRegistry
    override val viewModelStore: ViewModelStore get() = store
    override val savedStateRegistry: SavedStateRegistry get() = savedStateController.savedStateRegistry

    fun create() {
        savedStateController.performRestore(null)
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_CREATE)
    }

    fun resume() {
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_START)
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_RESUME)
    }

    fun destroy() {
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_PAUSE)
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_STOP)
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_DESTROY)
        store.clear()
    }
}
