package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class PadStatusTest {
    private val fullLine =
        "OK gamepad present=1 abxy_style=1 l1l2_swap=1 locked=17 deadzone=5000 " +
            "cal_scale=1.1000000000000001,0.25,4,1 cal_offset=100.5,-200.25,0,1e3 " +
            "rapid_fire_hz=10 rapid_fire_mask=6 mouse_mode=1"

    @Test
    fun parsesEveryField() {
        val status = PadStatusParser.parse(fullLine)
        assertTrue(status.present)
        assertTrue(status.abxyStyle)
        assertTrue(status.l1l2Swap)
        assertEquals(17, status.lockedMask)
        assertEquals(5000, status.deadzone)
        assertEquals(listOf(1.1, 0.25, 4.0, 1.0), status.calScale)
        assertEquals(listOf(100.5, -200.25, 0.0, 1000.0), status.calOffset)
        assertEquals(10, status.rapidFireHz)
        assertEquals(6, status.rapidFireMask)
        assertTrue(status.mouseMode)
    }

    @Test
    fun parsesDefaultsWithAnAbsentController() {
        val status = PadStatusParser.parse(
            "OK gamepad present=0 abxy_style=0 l1l2_swap=0 locked=0 deadzone=0 " +
                "cal_scale=1,1,1,1 cal_offset=0,0,0,0 " +
                "rapid_fire_hz=0 rapid_fire_mask=0 mouse_mode=0"
        )
        assertFalse(status.present)
        assertFalse(status.abxyStyle)
        assertFalse(status.l1l2Swap)
        assertEquals(0, status.lockedMask)
        assertEquals(0, status.deadzone)
        assertEquals(List(4) { 1.0 }, status.calScale)
        assertEquals(List(4) { 0.0 }, status.calOffset)
        assertEquals(0, status.rapidFireHz)
        assertEquals(0, status.rapidFireMask)
        assertFalse(status.mouseMode)
    }

    @Test
    fun rejectsIncompleteOrMalformedLines() {
        val bad = listOf(
            "ERR helper unavailable",
            "gamepad present=1 abxy_style=0 l1l2_swap=0 locked=0 deadzone=0 " +
                "rapid_fire_hz=0 rapid_fire_mask=0 mouse_mode=0",
            "OK gamepad present=1 abxy_style=0 l1l2_swap=0 locked=0 deadzone=0 " +
                "rapid_fire_hz=0 rapid_fire_mask=0",
            "OK gamepad present=1 abxy_style=0 l1l2_swap=0 locked=0 deadzone=none " +
                "cal_scale=1,1,1,1 cal_offset=0,0,0,0 " +
                "rapid_fire_hz=0 rapid_fire_mask=0 mouse_mode=0",
            "OK gamepad present=2 abxy_style=0 l1l2_swap=0 locked=0 deadzone=0 " +
                "cal_scale=1,1,1,1 cal_offset=0,0,0,0 " +
                "rapid_fire_hz=0 rapid_fire_mask=0 mouse_mode=0",
            fullLine.replace("1.1000000000000001,0.25,4,1", "1,2,3"),
            fullLine.replace("1.1000000000000001,0.25,4,1", "1,0.2,4,1"),
            fullLine.replace("100.5,-200.25,0,1e3", "0,0,NaN,0"),
        )
        for (line in bad) {
            try {
                PadStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun aPollDoesNotReplaceGamepadControlsDuringInteraction() {
        val current = PadStatusParser.parse(fullLine)
        val polled = current.copy(present = false, deadzone = 0)
        assertSame(current, adoptPolledPad(current, polled, interacting = true))
        assertSame(polled, adoptPolledPad(current, polled, interacting = false))
    }
}
