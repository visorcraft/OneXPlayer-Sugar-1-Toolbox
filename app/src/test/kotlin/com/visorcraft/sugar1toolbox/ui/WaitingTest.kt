package com.visorcraft.sugar1toolbox.ui

import org.junit.Assert.assertEquals
import org.junit.Test

class WaitingTest {
    @Test
    fun beforeTheFirstPollNothingHasGoneWrong() {
        assertEquals(WAITING_CONNECTING, waitingHeadline(null))
    }

    @Test
    fun aFailedPollSaysSo() {
        assertEquals(WAITING_UNREACHABLE, waitingHeadline("connection refused"))
    }

    @Test
    fun aFailureWithNoMessageIsStillAFailure() {
        // Hiding it behind "connecting" would leave a screen that can never
        // reach the helper looking like one that has not got round to asking.
        assertEquals(WAITING_UNREACHABLE, waitingHeadline(""))
    }

    @Test
    fun theTwoHeadlinesAreDifferent() {
        assertEquals(2, setOf(WAITING_CONNECTING, WAITING_UNREACHABLE).size)
    }
}
