package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HelperReplyTest {

    @Test
    fun recognisesEveryRefusal() {
        assertTrue(HelperReply.isError("ERR bad token"))
        assertTrue(HelperReply.isError("ERR unknown mode"))
        assertTrue(HelperReply.isError("ERR could not save config"))
        assertTrue(HelperReply.isError("ERR duty must be 0 to 99"))
        assertTrue(HelperReply.isError("ERR malformed request"))
        assertTrue(HelperReply.isError("ERR unknown command"))
    }

    @Test
    fun doesNotMistakeSuccessForAnError() {
        assertFalse(HelperReply.isError("OK"))
        assertFalse(HelperReply.isError("OK status mode=auto hottest=45600 duty=35 rpm=2200 floor=35 manual=20"))
        assertFalse(HelperReply.isError(""))
    }

    @Test
    fun doesNotMatchErrInsideAWord() {
        // A payload that merely contains "ERR" is not a refusal.
        assertFalse(HelperReply.isError("OK status mode=auto note=ERRNOENT"))
    }

    @Test
    fun extractsTheReasonWithoutThePrefix() {
        assertEquals("bad token", HelperReply.message("ERR bad token"))
        assertEquals("duty must be 0 to 99", HelperReply.message("ERR duty must be 0 to 99"))
        assertEquals("could not save config", HelperReply.message("ERR could not save config"))
    }

    @Test
    fun hasNoMessageForASuccess() {
        assertEquals("", HelperReply.message("OK"))
        assertEquals("", HelperReply.message(""))
    }
}
