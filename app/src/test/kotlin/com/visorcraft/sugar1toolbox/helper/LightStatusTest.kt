package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class LightStatusTest {

    private val fullLine = "OK light on=1 brightness=3 model=253 r=0 g=0 b=0"

    @Test
    fun parsesAWellFormedLightLine() {
        val light = LightStatusParser.parse(fullLine)
        assertTrue(light.on)
        assertEquals(3, light.brightness)
        assertEquals(253, light.model)
        assertEquals(0, light.r)
        assertEquals(0, light.g)
        assertEquals(0, light.b)
    }

    @Test
    fun parsesASolidColour() {
        val light = LightStatusParser.parse(
            "OK light on=1 brightness=1 model=254 r=64 g=128 b=255"
        )
        assertTrue(light.on)
        assertEquals(1, light.brightness)
        assertEquals(254, light.model)
        assertEquals(64, light.r)
        assertEquals(128, light.g)
        assertEquals(255, light.b)
    }

    @Test
    fun parsesAnEffectIdThatHasNoName() {
        // An id outside the six known ones is still a state. Trying bytes by
        // hand is how the unnamed effects are found, so the line must not be
        // refused for naming one.
        val light = LightStatusParser.parse(
            "OK light on=0 brightness=4 model=123 r=9 g=8 b=7"
        )
        assertFalse(light.on)
        assertEquals(4, light.brightness)
        assertEquals(123, light.model)
        assertEquals(9, light.r)
        assertEquals(8, light.g)
        assertEquals(7, light.b)
    }

    @Test
    fun toleratesTrailingWhitespace() {
        val light = LightStatusParser.parse("$fullLine   \n")
        assertTrue(light.on)
        assertEquals(3, light.brightness)
    }

    @Test
    fun rejectsAnythingThatIsNotACompleteLightLine() {
        val bad = listOf(
            "ERR bad token",
            "ERR lighting controller not found",
            "",
            "   ",
            // A field missing entirely, one at a time.
            "OK light brightness=3 model=253 r=0 g=0 b=0",
            "OK light on=1 model=253 r=0 g=0 b=0",
            "OK light on=1 brightness=3 r=0 g=0 b=0",
            "OK light on=1 brightness=3 model=253 g=0 b=0",
            "OK light on=1 brightness=3 model=253 r=0 b=0",
            "OK light on=1 brightness=3 model=253 r=0 g=0",
            // The payload without the OK prefix, and another command's line.
            "light on=1 brightness=3 model=253 r=0 g=0 b=0",
            "OK power on=1 brightness=3 model=253 r=0 g=0 b=0",
            // Fields that are not numbers.
            "OK light on=on brightness=3 model=253 r=0 g=0 b=0",
            "OK light on=1 brightness=three model=253 r=0 g=0 b=0",
            "OK light on=1 brightness=3 model=zero r=0 g=0 b=0",
            "OK light on=1 brightness=3 model=253 r=red g=0 b=0",
            "OK light on=1 brightness=3 model=253 r=0 g=green b=0",
            "OK light on=1 brightness=3 model=253 r=0 g=0 b=blue",
            // Too large to be a number at all.
            "OK light on=1 brightness=3 model=99999999999999999999 r=0 g=0 b=0",
            // on outside 0..1.
            "OK light on=2 brightness=3 model=253 r=0 g=0 b=0",
            "OK light on=-1 brightness=3 model=253 r=0 g=0 b=0",
            // brightness outside 1..4.
            "OK light on=1 brightness=0 model=253 r=0 g=0 b=0",
            "OK light on=1 brightness=5 model=253 r=0 g=0 b=0",
            "OK light on=1 brightness=-1 model=253 r=0 g=0 b=0",
            // model outside 1..255.
            "OK light on=1 brightness=3 model=0 r=0 g=0 b=0",
            "OK light on=1 brightness=3 model=256 r=0 g=0 b=0",
            // A channel outside 0..255.
            "OK light on=1 brightness=3 model=253 r=256 g=0 b=0",
            "OK light on=1 brightness=3 model=253 r=-1 g=0 b=0",
            "OK light on=1 brightness=3 model=253 r=0 g=300 b=0",
            "OK light on=1 brightness=3 model=253 r=0 g=0 b=-5",
        )
        for (line in bad) {
            try {
                LightStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun namesTheModelsTheHelperAndThisAppShare() {
        assertEquals("switch", lightEffectName(253))
        assertEquals("solid", lightEffectName(254))
        assertEquals("Lollipop", lightEffectName(0x01))
        assertEquals("Juice", lightEffectName(0x02))
        assertEquals("Fast Cycle", lightEffectName(0x03))
        assertEquals("Color Step", lightEffectName(0x04))
        assertEquals("Spectrum", lightEffectName(0x05))
        assertEquals("Breathe", lightEffectName(0x06))
        assertEquals("Ring Pulse", lightEffectName(0x07))
        assertEquals("Orange", lightEffectName(0x08))
        assertEquals("Devil", lightEffectName(0x09))
        assertEquals("Mint", lightEffectName(0x0A))
        assertEquals("Berry Spin", lightEffectName(0x0B))
        assertEquals("Rainbow", lightEffectName(0x0C))
        assertEquals("Red Blink", lightEffectName(0x0D))
        assertEquals("Green Blink", lightEffectName(0x0E))
        assertEquals("Blue Blink", lightEffectName(0x0F))
        assertEquals("Yellow Blink", lightEffectName(0x10))
        assertEquals("Cyan Blink", lightEffectName(0x11))
        assertEquals("Purple Blink", lightEffectName(0x12))
        assertEquals("White Blink", lightEffectName(0x13))
        assertEquals("Solid Pink", lightEffectName(0x14))
    }

    @Test
    fun leavesEveryOtherModelForTheScreenToShowAsItsRawByte() {
        for (model in listOf(0, 21, 42, 123, 252, 255, 256, -1)) {
            assertNull("expected no name for model $model", lightEffectName(model))
        }
    }

    @Test
    fun aColourChannelAtItsMaximumIsAccepted() {
        // Reported on the device: with blue at 255 the Lights switch stopped
        // responding. The cause was not the value — it parses and the helper
        // accepts it — but the screen gating the whole status on a drag flag.
        // This pins the value itself as valid so a future change cannot
        // quietly reject it.
        val parsed = LightStatusParser.parse(
            "OK light on=1 brightness=3 model=254 r=255 g=255 b=255"
        )
        assertEquals(255, parsed.r)
        assertEquals(255, parsed.g)
        assertEquals(255, parsed.b)
    }

    @Test
    fun recognisesTheReplyThatMeansThereIsNoLightingController() {
        // The screen shows "Lighting controller not found" for this one, and
        // something else for any other reply that is not a status.
        assertTrue(isLightControllerMissing("ERR lighting controller not found"))
        assertFalse(isLightControllerMissing("OK light on=0 brightness=1 model=253 r=0 g=0 b=0"))
        assertFalse(isLightControllerMissing("ERR could not write the light frame"))
        assertFalse(isLightControllerMissing("ERR bad token"))
        assertFalse(isLightControllerMissing("ERR invalid light state"))
        assertFalse(isLightControllerMissing(""))
    }

    @Test
    fun turnsAStatusReplyIntoItsState() {
        val light = parseLightReply(fullLine)
        assertTrue(light.on)
        assertEquals(3, light.brightness)
        assertEquals(253, light.model)
    }

    @Test
    fun tellsAMissingControllerApartFromAnyOtherRefusal() {
        // Each is a different thing for the screen to say: no controller, a
        // controller that would not take the frame, or a line that is broken.
        try {
            parseLightReply("ERR lighting controller not found")
            fail("expected LightControllerMissing")
        } catch (e: LightControllerMissing) {
            assertEquals("lighting controller not found", e.message)
        }

        try {
            parseLightReply("ERR could not write the light frame")
            fail("expected LightingUnavailable")
        } catch (e: LightingUnavailable) {
            assertEquals("could not write the light frame", e.message)
        }

        try {
            parseLightReply("OK light on=5 brightness=1 model=253 r=0 g=0 b=0")
            fail("expected IllegalArgumentException")
        } catch (e: IllegalArgumentException) {
            // expected
        }
    }
}
