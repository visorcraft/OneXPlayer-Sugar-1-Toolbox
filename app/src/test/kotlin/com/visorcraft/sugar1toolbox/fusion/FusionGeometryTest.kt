package com.visorcraft.sugar1toolbox.fusion

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class FusionGeometryTest {

    @Test
    fun theTopPanelShowsTheLeftOfTheCanvas() {
        assertEquals(0f, FusionGeometry.cropLeft(0), 0.0001f)
        assertEquals(2160f / 3400f, FusionGeometry.cropRight(0), 0.0001f)
    }

    @Test
    fun theLowerPanelShowsTheRightOfTheCanvas() {
        assertEquals(2160f / 3400f, FusionGeometry.cropLeft(1), 0.0001f)
        assertEquals(1f, FusionGeometry.cropRight(1), 0.0001f)
    }

    @Test
    fun aTouchOnTheTopPanelIsNotShifted() {
        assertEquals(0f, FusionGeometry.canvasX(0, 0f, 2160), 0.001f)
        assertEquals(1080f, FusionGeometry.canvasX(0, 1080f, 2160), 0.001f)
        assertEquals(2160f, FusionGeometry.canvasX(0, 2160f, 2160), 0.001f)
    }

    @Test
    fun aTouchOnTheLowerPanelLandsPastTheTopPanel() {
        assertEquals(2160f, FusionGeometry.canvasX(1, 0f, 1240), 0.001f)
        assertEquals(2780f, FusionGeometry.canvasX(1, 620f, 1240), 0.001f)
        assertEquals(3400f, FusionGeometry.canvasX(1, 1240f, 1240), 0.001f)
    }

    @Test
    fun aViewWithNoSizeDoesNotDivideByZero() {
        assertEquals(2160f, FusionGeometry.canvasX(1, 10f, 0), 0.001f)
        assertEquals(0f, FusionGeometry.canvasY(10f, 0), 0.001f)
    }

    @Test
    fun verticalPositionScalesToTheCanvasHeight() {
        assertEquals(540f, FusionGeometry.canvasY(540f, 1080), 0.001f)
        assertEquals(1080f, FusionGeometry.canvasY(1080f, 1080), 0.001f)
    }

    @Test
    fun onlyTheTopLeftCornerOfTheTopPanelStopsFusion() {
        assertTrue(FusionGeometry.inStopHotspot(10f, 10f))
        assertFalse(FusionGeometry.inStopHotspot(220f, 10f))
        assertFalse(FusionGeometry.inStopHotspot(10f, 220f))
        assertFalse(FusionGeometry.inStopHotspot(2160f, 10f))
        assertFalse(FusionGeometry.inStopHotspot(-1f, 10f))
    }
}

class FusionTouchTest {

    @Test
    fun onePointerBecomesOneArgument() {
        val csv = FusionTouch.encode(
            action = 0,
            actionIndex = 0,
            pointerIds = intArrayOf(0),
            xs = floatArrayOf(300f),
            ys = floatArrayOf(200f),
            pressures = floatArrayOf(1f),
            tools = intArrayOf(1),
        )
        assertEquals("0,0,1,0:300.0:200.0:1.0:1", csv)
    }

    @Test
    fun twoPointersKeepTheirOrder() {
        val csv = FusionTouch.encode(
            action = 5,
            actionIndex = 1,
            pointerIds = intArrayOf(0, 1),
            xs = floatArrayOf(100f, 2500f),
            ys = floatArrayOf(200f, 300f),
            pressures = floatArrayOf(0.5f, 1f),
            tools = intArrayOf(1, 1),
        )
        assertEquals("5,1,2,0:100.0:200.0:0.5:1,1:2500.0:300.0:1.0:1", csv)
    }

    @Test
    fun theLineNeverContainsASpace() {
        val csv = FusionTouch.encode(
            2, 0, intArrayOf(0), floatArrayOf(1.5f), floatArrayOf(2.5f), floatArrayOf(0f), intArrayOf(1),
        )
        assertTrue(csv != null && !csv.contains(' '))
    }

    @Test
    fun morePointersThanTheLineHoldsAreRefused() {
        val n = FusionTouch.MAX_POINTERS + 1
        assertNull(
            FusionTouch.encode(2, 0, IntArray(n), FloatArray(n), FloatArray(n), FloatArray(n), IntArray(n)),
        )
    }

    @Test
    fun anActionIndexOutsideThePointersIsRefused() {
        assertNull(
            FusionTouch.encode(5, 1, intArrayOf(0), floatArrayOf(1f), floatArrayOf(1f), floatArrayOf(1f), intArrayOf(1)),
        )
    }

    @Test
    fun mismatchedArraysAreRefused() {
        assertNull(
            FusionTouch.encode(0, 0, intArrayOf(0, 1), floatArrayOf(1f), floatArrayOf(1f, 2f), floatArrayOf(1f, 1f), intArrayOf(1, 1)),
        )
    }

    @Test
    fun noPointersAtAllAreRefused() {
        assertNull(
            FusionTouch.encode(0, 0, IntArray(0), FloatArray(0), FloatArray(0), FloatArray(0), IntArray(0)),
        )
    }
}
