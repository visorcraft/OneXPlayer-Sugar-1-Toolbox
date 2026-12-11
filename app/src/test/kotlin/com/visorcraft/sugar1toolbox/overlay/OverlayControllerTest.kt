package com.visorcraft.sugar1toolbox.overlay

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class OverlayControllerTest {

    @Test
    fun startsCollapsed() {
        assertFalse(OverlayController().expanded)
    }

    @Test
    fun tapTogglesExpandedAndSignalsWhetherIdleShouldRestart() {
        val controller = OverlayController()

        assertTrue(controller.onTap())
        assertTrue(controller.expanded)

        assertFalse(controller.onTap())
        assertFalse(controller.expanded)
    }

    @Test
    fun collapsedFlagsDoNotTakeFocusAndExpandedFlagsDo() {
        val collapsed = OverlayController.windowFlags(false)
        assertTrue(collapsed and FLAG_NOT_FOCUSABLE != 0)
        assertTrue(collapsed and FLAG_NOT_TOUCH_MODAL != 0)

        val expanded = OverlayController.windowFlags(true)
        assertTrue(expanded and FLAG_NOT_FOCUSABLE == 0)
        assertTrue(expanded and FLAG_NOT_TOUCH_MODAL == 0)
    }

    @Test
    fun outsideTapCollapsesOnlyAnExpandedOverlay() {
        val controller = OverlayController()
        controller.onOutsideTap()
        assertFalse(controller.expanded)

        controller.onTap()
        controller.onOutsideTap()
        assertFalse(controller.expanded)
    }

    @Test
    fun idleTimeoutCollapsesOnlyAnExpandedOverlay() {
        val controller = OverlayController()
        controller.onIdleTimeout()
        assertFalse(controller.expanded)

        controller.onTap()
        controller.onIdleTimeout()
        assertFalse(controller.expanded)
    }

    @Test
    fun collapsedTextHelperFormatsOnlyDutyAndTemperature() {
        val state = OverlayState(
            duty = 37,
            rpm = 2450,
            temperatureC = 63,
            mode = "performance",
            bypass = true,
        )

        assertEquals("37% · 63°C", collapsedText(state))
    }

    @Test
    fun permissionStateOverridesHelperErrorsWhenDecidingWhetherOverlayCanStart() {
        assertNull(
            overlayStartProblem(
                permissionHeld = true,
                reply = "ERR could not grant overlay",
                requestFailure = null,
            ),
        )
        assertNull(overlayStartProblem(true, null, "read timed out"))
        assertEquals(
            "The overlay cannot start: could not grant overlay",
            overlayStartProblem(false, "ERR could not grant overlay", null),
        )
        assertEquals(
            "The overlay cannot start: read timed out",
            overlayStartProblem(false, null, "read timed out"),
        )
    }

    @Test
    fun performanceModesCycleInOrder() {
        assertEquals("balanced", nextPerformanceMode("quiet"))
        assertEquals("performance", nextPerformanceMode("balanced"))
        assertEquals("quiet", nextPerformanceMode("performance"))
    }

    @Test
    fun pollDecisionUsesTheRevisionFromBeforeTheSocketRequest() {
        val accepted = pollDecision(
            pollRevision = 4,
            commandRevision = 4,
            pollBeganDuringCommand = false,
            commandInFlight = false,
        )
        assertTrue(accepted.apply)
        assertFalse(accepted.preserveControls)

        val stale = pollDecision(
            pollRevision = 3,
            commandRevision = 4,
            pollBeganDuringCommand = false,
            commandInFlight = false,
        )
        assertFalse(stale.apply)
    }

    @Test
    fun pollDecisionPreservesControlsForCommandsAtEitherEndOfTheRequest() {
        assertTrue(
            pollDecision(4, 4, pollBeganDuringCommand = true, commandInFlight = false)
                .preserveControls
        )
        assertTrue(
            pollDecision(4, 4, pollBeganDuringCommand = false, commandInFlight = true)
                .preserveControls
        )
    }

    @Test
    fun draggingKeepsOneQuarterOfTheBubbleVisibleAtAnyDisplaySize() {
        assertEquals(
            OverlayPosition(975, 775),
            dragOverlayPosition(
                current = OverlayPosition(24, 24),
                deltaX = 5000,
                deltaY = 5000,
                bubbleWidth = 100,
                bubbleHeight = 100,
                displayWidth = 1000,
                displayHeight = 800,
            ),
        )
        assertEquals(
            OverlayPosition(-75, -75),
            dragOverlayPosition(OverlayPosition(24, 24), -5000, -5000, 100, 100, 400, 300),
        )
    }

    @Test
    fun expandingMovesTheWholePanelOnScreenWithoutChangingTheCollapsedDragLimit() {
        assertEquals(
            OverlayPosition(708, 400),
            expandedOverlayPosition(
                anchor = OverlayPosition(975, 775),
                displayWidth = 1000,
                displayHeight = 800,
                panelWidth = 292,
                panelHeight = 400,
            ),
        )
        assertEquals(
            OverlayPosition(24, 24),
            expandedOverlayPosition(OverlayPosition(24, 24), 1000, 800, 292, 400),
        )
        assertEquals(
            OverlayPosition(975, 775),
            dragOverlayPosition(OverlayPosition(24, 24), 5000, 5000, 100, 100, 1000, 800),
        )
    }

    @Test
    fun anUnreachableSavedPositionFallsBackToTheDefault() {
        val default = OverlayPosition(24, 24)
        assertEquals(
            default,
            restoreOverlayPosition(OverlayPosition(980, 24), default, 100, 100, 1000, 800),
        )
        assertEquals(
            default,
            restoreOverlayPosition(OverlayPosition(24, -80), default, 100, 100, 400, 300),
        )
        assertEquals(
            OverlayPosition(350, 200),
            restoreOverlayPosition(OverlayPosition(350, 200), default, 100, 100, 400, 300),
        )
    }

    @Test
    fun onlyAContinuousFiveSecondHelperOutageStopsTheOverlay() {
        val startedAt = nextHelperOutage(succeeded = false, currentStartedAt = null, nowMs = 1000)
        assertEquals(1000L, startedAt)
        assertEquals(1000L, nextHelperOutage(false, startedAt, 2000))
        assertNull(nextHelperOutage(true, startedAt, 2000))

        assertFalse(shouldStopForHelperOutage(startedAt, nowMs = 5999))
        assertTrue(shouldStopForHelperOutage(startedAt, nowMs = 6000))
        assertFalse(shouldStopForHelperOutage(null, nowMs = 6000))
    }

    private companion object {
        const val FLAG_NOT_FOCUSABLE = 0x00000008
        const val FLAG_NOT_TOUCH_MODAL = 0x00000020
    }
}
