package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.fail
import org.junit.Test
import java.io.File

class HelperStatusTest {

    private val fullLine =
        "OK status mode=auto hottest=45600 duty=35 rpm=2200 floor=35 manual=20"

    @Test
    fun parsesAWellFormedStatusLine() {
        val s = HelperStatusParser.parse(fullLine)
        assertEquals(FanMode.AUTO, s.mode)
        assertEquals(45600, s.hottestMc)
        assertEquals(35, s.duty)
        assertEquals(2200, s.rpm)
        assertEquals(35, s.floor)
        assertEquals(20, s.manualDuty)
    }

    @Test
    fun parsesEveryMode() {
        val expected = mapOf(
            "auto" to FanMode.AUTO,
            "quiet" to FanMode.QUIET,
            "quick" to FanMode.QUICK,
            "manual" to FanMode.MANUAL,
        )
        for ((name, mode) in expected) {
            val s = HelperStatusParser.parse(
                "OK status mode=$name hottest=45600 duty=35 rpm=2200 floor=35 manual=20"
            )
            assertEquals(mode, s.mode)
        }
    }

    @Test
    fun toleratesTrailingWhitespace() {
        val s = HelperStatusParser.parse("$fullLine   \n")
        assertEquals(FanMode.AUTO, s.mode)
        assertEquals(45600, s.hottestMc)
    }

    @Test
    fun rejectsAnythingThatIsNotAnOkStatusLine() {
        val bad = listOf(
            "ERR bad token",
            "ERR malformed request",
            "",
            "   ",
            // A field missing entirely.
            "OK status mode=auto hottest=45600 duty=35 rpm=2200 floor=35",
            // An unknown mode.
            "OK status mode=turbo hottest=45600 duty=35 rpm=2200 floor=35 manual=20",
            // The payload without the OK prefix.
            "status mode=auto hottest=45600 duty=35 rpm=2200 floor=35 manual=20",
            // A field that is not a number.
            "OK status mode=auto hottest=warm duty=35 rpm=2200 floor=35 manual=20",
        )
        for (line in bad) {
            try {
                HelperStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun readConfReturnsNullWhenTheFileIsMissing() {
        val client = HelperClient(File("/nonexistent-sugartoolbox/helper.conf"))
        assertNull(client.readConf())
    }

    @Test
    fun readConfReturnsPortAndToken() {
        val f = File.createTempFile("helper", ".conf")
        try {
            f.writeText("port=41339\ntoken=abcdef0123456789\n")
            val conf = HelperClient(f).readConf()
            assertEquals(41339, conf?.port)
            assertEquals("abcdef0123456789", conf?.token)
        } finally {
            f.delete()
        }
    }

    @Test
    fun readConfReturnsNullWhenATokenIsMissing() {
        val f = File.createTempFile("helper", ".conf")
        try {
            f.writeText("port=41339\n")
            assertNull(HelperClient(f).readConf())
        } finally {
            f.delete()
        }
    }

    @Test
    fun readConfReturnsNullWhenThePortIsNotANumber() {
        val f = File.createTempFile("helper", ".conf")
        try {
            f.writeText("port=not-a-port\ntoken=abcdef\n")
            assertNull(HelperClient(f).readConf())
        } finally {
            f.delete()
        }
    }

    @Test
    fun readConfReturnsNullOnAnEmptyFile() {
        val f = File.createTempFile("helper", ".conf")
        try {
            f.writeText("")
            assertNull(HelperClient(f).readConf())
        } finally {
            f.delete()
        }
    }
}
