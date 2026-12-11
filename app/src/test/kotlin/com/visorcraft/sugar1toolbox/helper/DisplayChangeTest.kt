package com.visorcraft.sugar1toolbox.helper

import java.io.IOException
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DisplayChangeTest {

    @Test
    fun onlyAnIdleSelectorCanStartAChange() {
        assertTrue(canStartDisplayChange(changeRunning = false))
        assertFalse(canStartDisplayChange(changeRunning = true))
    }

    @Test
    fun errorReplyStillReadsStateAndMovesOffDarkPanel() = runBlocking {
        val requests = mutableListOf<String>()
        var movedTo: Int? = null

        val result = changeDisplayPanels(
            command = "set-display-state 3",
            currentDisplayId = 0,
            previousState = 0,
            request = { command ->
                requests += command
                if (command == "display-state") {
                    "OK display-state 3 SECONDARY_ONLY"
                } else {
                    "ERR command timed out"
                }
            },
            move = { movedTo = it },
        )

        assertEquals(listOf("set-display-state 3", "display-state"), requests)
        assertEquals(1, movedTo)
        assertEquals(DisplayChangeResult.Relocated(1), result)
    }

    @Test
    fun commandExceptionStillReadsStateAndMovesOffDarkPanel() = runBlocking {
        val requests = mutableListOf<String>()
        var movedTo: Int? = null

        val result = changeDisplayPanels(
            command = "set-display-state 2",
            currentDisplayId = 1,
            previousState = 3,
            request = { command ->
                requests += command
                if (command == "display-state") {
                    "OK display-state 2 PRIMARY_ONLY"
                } else {
                    throw IOException("socket read timed out")
                }
            },
            move = { movedTo = it },
        )

        assertEquals(listOf("set-display-state 2", "display-state"), requests)
        assertEquals(0, movedTo)
        assertEquals(DisplayChangeResult.Relocated(0), result)
    }

    @Test
    fun reportedStateOverridesRequestedState() = runBlocking {
        var movedTo: Int? = null

        val result = changeDisplayPanels(
            command = "set-display-state 2",
            currentDisplayId = 0,
            previousState = 0,
            request = { command ->
                if (command == "display-state") {
                    "OK display-state 3 SECONDARY_ONLY"
                } else {
                    "OK set-display-state"
                }
            },
            move = { movedTo = it },
        )

        assertEquals(1, movedTo)
        assertEquals(DisplayChangeResult.Relocated(1), result)
    }

    @Test
    fun safeReportedStateKeepsActivityAndReturnsCommandError() = runBlocking {
        val requests = mutableListOf<String>()
        var movedTo: Int? = null

        val result = changeDisplayPanels(
            command = "set-display-state 2",
            currentDisplayId = 0,
            previousState = 0,
            request = { command ->
                requests += command
                if (command == "display-state") {
                    "OK display-state 0 PRIMARY_MODE"
                } else {
                    "ERR command rejected"
                }
            },
            move = { movedTo = it },
        )

        assertEquals(listOf("set-display-state 2", "display-state"), requests)
        assertNull(movedTo)
        assertEquals(DisplayChangeResult.Stay("command rejected"), result)
    }

    @Test
    fun successfulCommandWithSafeReportedStateHasNoError() = runBlocking {
        val result = changeDisplayPanels(
            command = "set-display-state reset",
            currentDisplayId = 0,
            previousState = 2,
            request = { command ->
                if (command == "display-state") {
                    "OK display-state 0 PRIMARY_MODE"
                } else {
                    "OK set-display-state reset"
                }
            },
            move = { },
        )

        assertEquals(DisplayChangeResult.Stay(null), result)
    }

    @Test
    fun readBackFailureResetsThePanelsSoTheAppIsNeverLeftOnADarkOne() = runBlocking {
        val requests = mutableListOf<String>()
        var movedTo: Int? = null

        val result = changeDisplayPanels(
            command = "set-display-state 3",
            currentDisplayId = 0,
            previousState = 0,
            request = { command ->
                requests += command
                when (command) {
                    "display-state" -> "ERR could not read the display state"
                    "set-display-state reset" -> "OK"
                    else -> "OK"
                }
            },
            move = { movedTo = it },
        )

        assertEquals(
            listOf("set-display-state 3", "display-state", "set-display-state reset"),
            requests,
        )
        assertNull(movedTo)
        val problem = (result as DisplayChangeResult.Stay).problem.orEmpty()
        assertTrue(problem.contains("could not be read back"))
        assertFalse(problem.contains("putting the panels back failed"))
    }

    @Test
    fun errorReadBackIsPlainlyReportedAndThePanelsAreReset() = runBlocking {
        val requests = mutableListOf<String>()
        var movedTo: Int? = null

        val result = changeDisplayPanels(
            command = "set-display-state 3",
            currentDisplayId = 0,
            previousState = 0,
            request = { command ->
                requests += command
                if (command == "display-state") {
                    "ERR could not read the display state"
                } else {
                    "ERR command timed out"
                }
            },
            move = { movedTo = it },
        )

        // The panel this activity is on may already be off and the state is
        // unknown, so both panels are turned on before anything is reported.
        assertEquals(
            listOf("set-display-state 3", "display-state", "set-display-state reset"),
            requests,
        )
        assertNull(movedTo)
        val problem = (result as DisplayChangeResult.Stay).problem.orEmpty()
        assertTrue(problem.contains("could not be read back"))
        assertTrue(problem.contains("putting the panels back failed"))
        assertTrue(problem.contains("could not read the display state"))
        assertTrue(problem.contains("command timed out"))
    }

    @Test
    fun failedMoveRestoresPreviousState() = runBlocking {
        val requests = mutableListOf<String>()

        val result = changeDisplayPanels(
            command = "set-display-state 3",
            currentDisplayId = 0,
            previousState = 0,
            request = { command ->
                requests += command
                when (command) {
                    "display-state" -> "OK display-state 3 SECONDARY_ONLY"
                    else -> "OK"
                }
            },
            move = { throw IllegalStateException("display unavailable") },
        )

        assertEquals(
            listOf("set-display-state 3", "display-state", "set-display-state 0"),
            requests,
        )
        val problem = (result as DisplayChangeResult.Stay).problem.orEmpty()
        assertTrue(problem.contains("panel setting was put back"))
        assertTrue(problem.contains("display unavailable"))
    }

    @Test
    fun failedMoveAndFailedRollbackAreBothReported() = runBlocking {
        val result = changeDisplayPanels(
            command = "set-display-state 3",
            currentDisplayId = 0,
            previousState = null,
            request = { command ->
                when (command) {
                    "display-state" -> "OK display-state 3 SECONDARY_ONLY"
                    "set-display-state reset" -> throw IOException("helper gone")
                    else -> "OK"
                }
            },
            move = { throw IllegalStateException("display unavailable") },
        )

        val problem = (result as DisplayChangeResult.Stay).problem.orEmpty()
        assertTrue(problem.contains("putting the panels back failed too"))
        assertTrue(problem.contains("helper gone"))
        assertTrue(problem.contains("display unavailable"))
    }
}
