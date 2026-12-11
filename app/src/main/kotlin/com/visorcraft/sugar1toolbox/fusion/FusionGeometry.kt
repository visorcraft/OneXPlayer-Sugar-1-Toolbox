package com.visorcraft.sugar1toolbox.fusion

/**
 * The merged canvas and the two panels that show it.
 *
 * Stock's fusion_settings.xml puts the top panel at offset 0 and the lower
 * panel at 2160 on a 3400x1080 canvas. Nothing here reads the device: a
 * presenter measures its own view and asks this to translate, so the mapping
 * is testable without a panel.
 */
object FusionGeometry {

    const val CANVAS_WIDTH = 3400
    const val CANVAS_HEIGHT = 1080
    const val TOP_PANEL_WIDTH = 2160
    const val LOWER_PANEL_WIDTH = 1240
    const val DENSITY_DPI = 320

    /** The corner that stops fusion instead of reaching the app, in canvas pixels. */
    const val STOP_HOTSPOT = 220f

    fun panelOffset(panelIndex: Int): Int = if (panelIndex == 0) 0 else TOP_PANEL_WIDTH

    fun panelWidth(panelIndex: Int): Int =
        if (panelIndex == 0) TOP_PANEL_WIDTH else LOWER_PANEL_WIDTH

    /** The part of the canvas a panel shows, as fractions of the canvas width. */
    fun cropLeft(panelIndex: Int): Float =
        panelOffset(panelIndex).toFloat() / CANVAS_WIDTH.toFloat()

    fun cropRight(panelIndex: Int): Float =
        (panelOffset(panelIndex) + panelWidth(panelIndex)).toFloat() / CANVAS_WIDTH.toFloat()

    /**
     * A touch at viewX in a view viewWidth wide, in canvas pixels. A view with
     * no width maps to the panel's own origin rather than dividing by zero.
     */
    fun canvasX(panelIndex: Int, viewX: Float, viewWidth: Int): Float {
        if (viewWidth <= 0) return panelOffset(panelIndex).toFloat()
        return panelOffset(panelIndex) + (viewX / viewWidth) * panelWidth(panelIndex)
    }

    fun canvasY(viewY: Float, viewHeight: Int): Float {
        if (viewHeight <= 0) return 0f
        return (viewY / viewHeight) * CANVAS_HEIGHT.toFloat()
    }

    /** Only the top-left corner of the top panel stops fusion. */
    fun inStopHotspot(canvasX: Float, canvasY: Float): Boolean =
        canvasX >= 0f && canvasX < STOP_HOTSPOT && canvasY >= 0f && canvasY < STOP_HOTSPOT
}
