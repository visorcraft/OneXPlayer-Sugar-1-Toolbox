package com.visorcraft.sugar1toolbox.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class LightRefusalTest {

    @Test
    fun aRefusalIsPinnedToTheScreenRatherThanDrawnInsideTheScrollingColumn() {
        assertEquals(RefusalPlacement.Pinned, refusalPlacement("lighting busy"))
    }

    @Test
    fun nothingIsDrawnWhenThereIsNoRefusal() {
        assertEquals(RefusalPlacement.Hidden, refusalPlacement(null))
        assertEquals(RefusalPlacement.Hidden, refusalPlacement(""))
    }

    @Test
    fun aPollLeavesARefusalStanding() {
        val standing = nextRefusal(null, LightCommandEvent.Refused("lighting busy"))

        assertEquals("lighting busy", nextRefusal(standing, LightCommandEvent.Polled))
    }

    @Test
    fun theNextCommandReplacesARefusalAndAnAcceptedOneClearsIt() {
        val first = nextRefusal(null, LightCommandEvent.Refused("lighting busy"))
        val second = nextRefusal(first, LightCommandEvent.Refused("lighting controller not found"))

        assertEquals("lighting controller not found", second)
        assertNull(nextRefusal(second, LightCommandEvent.Accepted))
    }

    @Test
    fun dismissingClearsARefusal() {
        val standing = nextRefusal(null, LightCommandEvent.Refused("lighting busy"))

        assertNull(nextRefusal(standing, LightCommandEvent.Dismissed))
    }
}
