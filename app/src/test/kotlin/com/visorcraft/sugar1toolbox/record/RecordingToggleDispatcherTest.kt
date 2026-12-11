package com.visorcraft.sugar1toolbox.record

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class RecordingToggleDispatcherTest {
    @Test
    fun requestsStayInProcessUntilTheOverlayScreenHandlesThem() {
        RecordingToggleDispatcher.handled()

        RecordingToggleDispatcher.request(displayId = 0)
        val first = RecordingToggleDispatcher.requests.value
        assertEquals(0, first?.displayId)

        RecordingToggleDispatcher.request(displayId = 1)
        val second = RecordingToggleDispatcher.requests.value
        assertEquals(1, second?.displayId)
        assertTrue(second!!.id > first!!.id)

        RecordingToggleDispatcher.handled()
        assertNull(RecordingToggleDispatcher.requests.value)
    }
}
