package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class DisplayStatusTest {

    @Test
    fun parsesEveryDisplayState() {
        val names = listOf(
            "PRIMARY_MODE",
            "SECONDARY_MODE",
            "PRIMARY_ONLY",
            "SECONDARY_ONLY",
        )
        for (state in 0..3) {
            val parsed = DisplayStatusParser.parse("OK display-state $state ${names[state]}")
            assertEquals(state, parsed.state)
            assertEquals(names[state], parsed.name)
        }
    }

    @Test
    fun toleratesTrailingWhitespace() {
        val parsed = DisplayStatusParser.parse("OK display-state 2 PRIMARY_ONLY  \n")
        assertEquals(2, parsed.state)
        assertEquals("PRIMARY_ONLY", parsed.name)
    }

    @Test
    fun rejectsMalformedOrInconsistentReplies() {
        val bad = listOf(
            "",
            "ERR could not read the display state",
            "display-state 2 PRIMARY_ONLY",
            "OK display-state",
            "OK display-state 2",
            "OK display-state two PRIMARY_ONLY",
            "OK display-state -1 PRIMARY_ONLY",
            "OK display-state 4 PRIMARY_MODE",
            "OK display-state 01 SECONDARY_MODE",
            "OK display-state 2 SECONDARY_ONLY",
            "OK display-state 2 PRIMARY_ONLY extra",
        )
        for (line in bad) {
            try {
                DisplayStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun relocatesOnlyWhenTheCurrentPanelWasTurnedOff() {
        assertEquals(0, relocationDisplayId(state = 2, currentDisplayId = 1))
        assertEquals(1, relocationDisplayId(state = 3, currentDisplayId = 0))
        assertNull(relocationDisplayId(state = 2, currentDisplayId = 0))
        assertNull(relocationDisplayId(state = 3, currentDisplayId = 1))
        assertNull(relocationDisplayId(state = 0, currentDisplayId = 0))
        assertNull(relocationDisplayId(state = 1, currentDisplayId = 1))
    }

    @Test
    fun errorReplyKeepsTheHelpersOwnProblem() {
        val result = parseDisplayStateReply("ERR could not read the display state")

        assertEquals(
            DisplayStateReply.Problem("could not read the display state"),
            result,
        )
    }

    @Test
    fun validReplyIsAReportedDisplayStatus() {
        val result = parseDisplayStateReply("OK display-state 2 PRIMARY_ONLY")

        assertEquals(
            DisplayStateReply.Status(DisplayStatus(2, "PRIMARY_ONLY")),
            result,
        )
    }

    @Test
    fun malformedReplySurfacesAsAProblemWithoutThrowing() {
        val result = parseDisplayStateReply("not a display-state reply")

        val problem = (result as DisplayStateReply.Problem).message
        assertTrue(problem.contains("not an OK display-state line"))
    }

    @Test
    fun startupUsesReportedStateToLeaveADarkPanel() {
        assertEquals(
            1,
            startupRelocationDisplayId(
                state = 3,
                currentDisplayId = 0,
                relocationAttempted = false,
            ),
        )
    }

    @Test
    fun startupDoesNotRelocateTwice() {
        assertNull(
            startupRelocationDisplayId(
                state = 3,
                currentDisplayId = 0,
                relocationAttempted = true,
            ),
        )
    }

    @Test
    fun restoresAKnownPreviousStateAndResetsWhenItIsUnknown() {
        assertEquals("set-display-state 0", restoreCommand(0))
        assertEquals("set-display-state 1", restoreCommand(1))
        assertEquals("set-display-state 2", restoreCommand(2))
        assertEquals("set-display-state 3", restoreCommand(3))
        // With no known previous state the only safe way back is the device's
        // own state, which leaves both panels on and the app visible.
        assertEquals("set-display-state reset", restoreCommand(null))
    }
}
