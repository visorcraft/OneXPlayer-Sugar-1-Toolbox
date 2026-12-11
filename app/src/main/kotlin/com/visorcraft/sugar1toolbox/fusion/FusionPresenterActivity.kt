package com.visorcraft.sugar1toolbox.fusion

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.os.Bundle
import android.view.MotionEvent
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import com.visorcraft.sugar1toolbox.helper.HelperClient
import java.io.File

/**
 * One panel of a fusion session.
 *
 * The helper draws the picture, so this window is transparent and does
 * nothing but catch the touches the user makes on its panel and hand them to
 * the helper in canvas coordinates. The top-left corner of the top panel is
 * the way out: it opens a stop dialog instead of reaching the app.
 */
class FusionPresenterActivity : Activity() {

    private var panelIndex = 0
    private val client by lazy { HelperClient(File(filesDir, "helper.conf")) }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        panelIndex = intent.getIntExtra(EXTRA_PANEL_INDEX, 0)

        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))

        setContentView(TouchCatcher(this) { event -> onPanelTouch(event) })

        // After setContentView on purpose: a window has no decor view until
        // then, and asking for its insets controller earlier crashes the
        // process, which takes the whole session down with it.
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }

        FusionController.attachPresenter(this)
    }

    private fun onPanelTouch(event: MotionEvent) {
        val view = window.decorView
        if (event.actionMasked == MotionEvent.ACTION_DOWN) {
            val canvasX = FusionGeometry.canvasX(panelIndex, event.x, view.width)
            val canvasY = FusionGeometry.canvasY(event.y, view.height)
            if (FusionGeometry.inStopHotspot(canvasX, canvasY)) {
                askToStop()
                return
            }
        }
        FusionController.forwardTouch(client, panelIndex, event, view.width, view.height)
    }

    private fun askToStop() {
        // The picture is a root layer drawn over this window, so a dialog
        // here would sit behind it. Hide the picture while it is up, and
        // keep the panels from reaching the canvas meanwhile.
        FusionController.setDialogOpen(true)
        FusionController.setPanelsVisible(client, false)

        AlertDialog.Builder(this)
            .setTitle("Fusion")
            .setMessage("Stop fusion and give both panels back?")
            .setPositiveButton("Stop") { _, _ ->
                FusionController.stop(client)
                finish()
            }
            .setNegativeButton("Keep going") { _, _ -> keepGoing() }
            .setOnCancelListener { keepGoing() }
            .show()
    }

    private fun keepGoing() {
        FusionController.setDialogOpen(false)
        FusionController.setPanelsVisible(client, true)
    }

    override fun onDestroy() {
        FusionController.detachPresenter(this)
        super.onDestroy()
    }

    /** A full-screen view that takes every touch and hands it on. */
    private class TouchCatcher(
        context: Context,
        private val onTouch: (MotionEvent) -> Unit,
    ) : View(context) {

        override fun onTouchEvent(event: MotionEvent): Boolean {
            onTouch(event)
            return true
        }
    }

    companion object {
        const val EXTRA_PANEL_INDEX = "com.visorcraft.sugar1toolbox.fusion.PANEL_INDEX"
    }
}
