package com.visorcraft.sugar1toolbox.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class KeymapInteractionTest {
    @Test
    fun blurringTheActiveFieldReleasesInteraction() {
        val focused = updateKeymapFocusedField(current = null, field = "btn_a.code", focused = true)
        assertEquals("btn_a.code", focused)
        assertNull(updateKeymapFocusedField(focused, field = "btn_a.code", focused = false))
    }

    @Test
    fun staleBlurDoesNotClearAnotherFieldsFocus() {
        val focused = updateKeymapFocusedField(current = null, field = "btn_a.y", focused = true)
        assertEquals(
            "btn_a.y",
            updateKeymapFocusedField(focused, field = "btn_a.x", focused = false),
        )
    }
}
