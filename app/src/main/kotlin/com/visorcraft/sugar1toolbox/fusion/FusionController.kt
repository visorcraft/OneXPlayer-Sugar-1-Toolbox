package com.visorcraft.sugar1toolbox.fusion

import android.app.Activity
import android.app.ActivityOptions
import android.content.Context
import android.content.Intent
import android.hardware.display.DisplayManager
import android.view.MotionEvent
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperConnection
import com.visorcraft.sugar1toolbox.launch.LaunchTarget
import java.lang.ref.WeakReference
import java.util.concurrent.Executors

/**
 * Owns one fusion session.
 *
 * The helper does the drawing and the launching: only root may create the
 * virtual display the app runs on, only root may put a layer on a physical
 * panel, and an app may not launch onto a display it does not own. So this
 * asks the helper for a session and names the app to put on the canvas, then
 * puts a transparent window on each panel whose only job is to forward the
 * touches the user makes there.
 *
 * The session lives as long as the connection that started it. The helper
 * stops the session when that connection closes, so an app that dies does not
 * leave the picture on both panels with no way to take it off.
 */
object FusionController {

    /** Touch has to keep its order, so one thread sends it. */
    private val touchQueue = Executors.newSingleThreadExecutor()

    /** Stopping and showing the picture talk to the helper, which a touch
     *  handler must not do on the main thread. */
    private val controlQueue = Executors.newSingleThreadExecutor()

    @Volatile private var running = false
    @Volatile private var displayId = -1
    @Volatile private var session: HelperConnection? = null
    @Volatile private var dialogOpen = false
    private val presenters = ArrayList<WeakReference<Activity>>()

    fun isRunning(): Boolean = running

    fun currentDisplayId(): Int = displayId

    /**
     * Starts a session and returns null, or returns why it could not start.
     * Nothing is left behind when it fails.
     */
    fun start(context: Context, client: HelperClient, target: LaunchTarget): String? {
        if (running) return "Fusion is already running."

        // The helper launches this: the canvas display is created by root,
        // and an app may not start anything on a display it does not own.
        val component = target.component ?: return "That app has no launchable activity."

        val panels = panelDisplays(context)
            ?: return "Both panels must be in landscape at 2160x1080 and 1240x1080."

        // The host stacks the canvas left to right in the order given, so the
        // top panel has to come first: it shows the canvas from zero.
        val geometry = buildString {
            append(FusionGeometry.CANVAS_WIDTH).append(',')
            append(FusionGeometry.CANVAS_HEIGHT).append(',')
            append(FusionGeometry.DENSITY_DPI)
            for (panel in panels) {
                append(',').append(panel.displayId).append(':').append(panel.width)
            }
        }

        val connection = try {
            client.open("fusion-start $geometry ${component.flattenToString()}", START_TIMEOUT_MS)
        } catch (e: Exception) {
            return "The helper is not reachable: " + (e.message ?: e::class.java.simpleName)
        }

        val reply = connection.reply
        if (!reply.startsWith("OK")) {
            connection.close()
            return reply
        }
        val id = reply.substringAfterLast(' ').toIntOrNull()
        if (id == null || id < 0) {
            connection.close()
            return "The helper reported no display."
        }

        session = connection
        displayId = id
        running = true
        dialogOpen = false

        try {
            // These are this app's own windows, so it may put them on the
            // panels itself. The canvas is the part it may not touch.
            panels.forEachIndexed { index, panel ->
                val presenter = Intent(context, FusionPresenterActivity::class.java)
                    .putExtra(FusionPresenterActivity.EXTRA_PANEL_INDEX, index)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                context.startActivity(
                    presenter,
                    ActivityOptions.makeBasic().setLaunchDisplayId(panel.displayId).toBundle(),
                )
            }
        } catch (e: Exception) {
            stop(client)
            return "The panels could not take the touch windows: " +
                (e.message ?: e::class.java.simpleName)
        }
        return null
    }

    /** Safe to call from a touch handler: the helper is told off the main thread. */
    fun stop(client: HelperClient) {
        if (!running) return
        running = false
        dialogOpen = false
        displayId = -1

        val connection = session
        session = null
        val live = presenters.mapNotNull { it.get() }
        presenters.clear()
        live.forEach { it.finish() }

        controlQueue.execute {
            try {
                client.request("fusion-stop", STOP_TIMEOUT_MS)
            } catch (_: Exception) {
                // closing the session connection ends it just the same
            }
            connection?.close()
        }
    }

    /**
     * Hides or shows the picture. A window the user has to read, such as the
     * stop question, is drawn behind the root layer otherwise.
     */
    fun setPanelsVisible(client: HelperClient, visible: Boolean) {
        controlQueue.execute {
            try {
                client.request(if (visible) "fusion-panels 1" else "fusion-panels 0")
            } catch (_: Exception) {
                // a picture that will not come back is ended by the next stop
            }
        }
    }

    /** While the picture is hidden, nothing on either panel should reach the canvas. */
    fun setDialogOpen(open: Boolean) {
        dialogOpen = open
    }

    fun attachPresenter(activity: Activity) {
        presenters.add(WeakReference(activity))
    }

    fun detachPresenter(activity: Activity) {
        presenters.removeAll { it.get() === activity || it.get() == null }
    }

    /**
     * Forwards one touch from a panel, translated into canvas pixels. A touch
     * the line cannot express is dropped rather than sent as a different
     * gesture.
     */
    fun forwardTouch(
        client: HelperClient,
        panelIndex: Int,
        event: MotionEvent,
        viewWidth: Int,
        viewHeight: Int,
    ) {
        if (!running || dialogOpen) return

        val count = minOf(event.pointerCount, FusionTouch.MAX_POINTERS)
        if (count < 1) return
        val ids = IntArray(count)
        val xs = FloatArray(count)
        val ys = FloatArray(count)
        val pressures = FloatArray(count)
        val tools = IntArray(count)
        for (i in 0 until count) {
            ids[i] = event.getPointerId(i)
            xs[i] = FusionGeometry.canvasX(panelIndex, event.getX(i), viewWidth)
            ys[i] = FusionGeometry.canvasY(event.getY(i), viewHeight)
            pressures[i] = event.getPressure(i).coerceIn(0f, 1f)
            tools[i] = event.getToolType(i)
        }

        val csv = FusionTouch.encode(
            event.actionMasked,
            event.actionIndex,
            ids,
            xs,
            ys,
            pressures,
            tools,
        ) ?: return

        touchQueue.execute {
            try {
                client.request("fusion-touch $csv")
            } catch (_: Exception) {
                // a dropped touch is better than a blocked panel
            }
        }
    }

    private data class Panel(val displayId: Int, val width: Int)

    /**
     * The two physical panels in fusion geometry, top first. A layer stack on
     * this device is the display's own id, so the id is what the host is told.
     */
    @Suppress("DEPRECATION")
    private fun panelDisplays(context: Context): List<Panel>? {
        val manager = context.getSystemService(Context.DISPLAY_SERVICE) as DisplayManager
        val top = manager.displays.firstOrNull {
            it.displayId != displayId &&
                it.width == FusionGeometry.TOP_PANEL_WIDTH &&
                it.height == FusionGeometry.CANVAS_HEIGHT
        } ?: return null
        val lower = manager.displays.firstOrNull {
            it.displayId != top.displayId &&
                it.displayId != displayId &&
                it.width == FusionGeometry.LOWER_PANEL_WIDTH &&
                it.height == FusionGeometry.CANVAS_HEIGHT
        } ?: return null
        return listOf(Panel(top.displayId, top.width), Panel(lower.displayId, lower.width))
    }

    /** Building the display and launching the app takes longer than a poll. */
    private const val START_TIMEOUT_MS = 15000
    private const val STOP_TIMEOUT_MS = 5000
}
