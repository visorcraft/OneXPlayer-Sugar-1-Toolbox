package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.fail
import org.junit.Test

class KeymapStatusTest {
    private val buttons = listOf(
        "btn_a", "btn_b", "btn_x", "btn_y", "btn_tl", "btn_tr",
        "btn_select", "btn_start", "btn_mode", "btn_thumbl", "btn_thumbr",
    )
    private val actions = mapOf(
        "btn_a" to "none",
        "btn_b" to "button:305",
        "btn_x" to "key:28",
        "btn_y" to "touch:1:540:620",
        "btn_tl" to "button:310",
        "btn_tr" to "key:1",
        "btn_select" to "none",
        "btn_start" to "touch:0:100:200",
        "btn_mode" to "none",
        "btn_thumbl" to "button:317",
        "btn_thumbr" to "key:30",
    )
    private val fullLine = "OK keymap " + buttons.joinToString(" ") { "$it=${actions.getValue(it)}" }

    @Test
    fun parsesEveryButtonAction() {
        assertEquals(actions, KeymapStatusParser.parse(fullLine).actions)
    }

    @Test
    fun rejectsWrongPrefixMissingAndDuplicateButtons() {
        val missing = buttons.dropLast(1).joinToString(" ") { "$it=${actions.getValue(it)}" }
        val duplicate = fullLine + " btn_a=key:28"
        val bad = listOf(
            "ERR bad token",
            fullLine.removePrefix("OK "),
            "OK keymap $missing",
            duplicate,
        )
        for (line in bad) {
            try {
                KeymapStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun aPollDoesNotReplaceTheMapWhileTheUserIsEditing() {
        val current = KeymapStatus(actions)
        val polled = KeymapStatus(buttons.associateWith { "none" })
        assertEquals(current, adoptPolledKeymap(current, polled, interacting = true))
        assertEquals(polled, adoptPolledKeymap(current, polled, interacting = false))
    }
}
