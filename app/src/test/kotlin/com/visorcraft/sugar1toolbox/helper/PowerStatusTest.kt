package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class PowerStatusTest {

    private val fullLine =
        "OK power bypass=1 max_capacity=80 charger_online=1 bypass_allowed=1"

    @Test
    fun parsesAWellFormedPowerLine() {
        val p = PowerStatusParser.parse(fullLine)
        assertTrue(p.bypass)
        assertEquals(80, p.maxCapacity)
        assertTrue(p.chargerOnline)
        assertTrue(p.bypassAllowed)
    }

    @Test
    fun parsesEveryFieldOff() {
        val p = PowerStatusParser.parse(
            "OK power bypass=0 max_capacity=100 charger_online=0 bypass_allowed=0"
        )
        assertFalse(p.bypass)
        assertEquals(100, p.maxCapacity)
        assertFalse(p.chargerOnline)
        assertFalse(p.bypassAllowed)
    }

    @Test
    fun toleratesTrailingWhitespace() {
        val p = PowerStatusParser.parse("$fullLine   \n")
        assertTrue(p.bypass)
        assertEquals(80, p.maxCapacity)
    }

    @Test
    fun rejectsAnythingThatIsNotAnOkPowerLine() {
        val bad = listOf(
            "ERR bad token",
            "ERR no charger online, refusing bypass",
            "",
            "   ",
            // A field missing entirely.
            "OK power bypass=1 max_capacity=80 charger_online=1",
            // The payload without the OK prefix.
            "power bypass=1 max_capacity=80 charger_online=1 bypass_allowed=1",
            // A boolean that is not 0 or 1.
            "OK power bypass=2 max_capacity=80 charger_online=1 bypass_allowed=1",
            "OK power bypass=1 max_capacity=80 charger_online=yes bypass_allowed=1",
            // A field that is not a number.
            "OK power bypass=1 max_capacity=eighty charger_online=1 bypass_allowed=1",
            // A capacity outside what the driver accepts.
            "OK power bypass=1 max_capacity=0 charger_online=1 bypass_allowed=1",
            "OK power bypass=1 max_capacity=101 charger_online=1 bypass_allowed=1",
        )
        for (line in bad) {
            try {
                PowerStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun aPollDoesNotMoveTheSliderWhileItIsBeingDragged() {
        // The poll runs at 1 Hz and a drag can outlast it. Adopting the
        // driver's value mid-drag snaps the thumb back under the finger, and
        // the release then sends that value instead of the one dragged to.
        assertEquals(42f, adoptPolledSlider(current = 42f, polled = 100, dragging = true))
    }

    @Test
    fun aPollMovesTheSliderWhenNobodyIsDraggingIt() {
        assertEquals(100f, adoptPolledSlider(current = 42f, polled = 100, dragging = false))
        assertEquals(1f, adoptPolledSlider(current = 42f, polled = 1, dragging = false))
    }
}
