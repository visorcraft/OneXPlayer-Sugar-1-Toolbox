package com.visorcraft.sugar1toolbox.helper

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class PerfStatusTest {

    @Test
    fun parsesAQuietPerformanceLine() {
        val status = PerfStatusParser.parse(
            "OK perf mode=quiet cpu_capped=1 gpu_capped=1 power_save=1"
        )
        assertEquals("quiet", status.mode)
        assertTrue(status.cpuCapped)
        assertTrue(status.gpuCapped)
        assertTrue(status.powerSave)
    }

    @Test
    fun parsesEveryModeAndEveryFlagOff() {
        for (mode in listOf("quiet", "balanced", "performance")) {
            val status = PerfStatusParser.parse(
                "OK perf mode=$mode cpu_capped=0 gpu_capped=0 power_save=0"
            )
            assertEquals(mode, status.mode)
            assertFalse(status.cpuCapped)
            assertFalse(status.gpuCapped)
            assertFalse(status.powerSave)
        }
    }

    @Test
    fun rejectsMalformedPerformanceLines() {
        val bad = listOf(
            "ERR bad token",
            "perf mode=quiet cpu_capped=1 gpu_capped=1 power_save=1",
            "OK performance mode=quiet cpu_capped=1 gpu_capped=1 power_save=1",
            "OK perf mode=quiet cpu_capped=1 gpu_capped=1",
            "OK perf mode=quiet cpu_capped=1 power_save=1",
            "OK perf mode=quiet gpu_capped=1 power_save=1",
            "OK perf cpu_capped=1 gpu_capped=1 power_save=1",
            "OK perf mode=quiet cpu_capped=2 gpu_capped=1 power_save=1",
            "OK perf mode=quiet cpu_capped=1 gpu_capped=yes power_save=1",
            "OK perf mode=quiet cpu_capped=1 gpu_capped=1 power_save=-1",
            "OK perf mode=turbo cpu_capped=1 gpu_capped=1 power_save=1",
            "OK perf mode=unknown cpu_capped=0 gpu_capped=0 power_save=0",
        )
        for (line in bad) {
            try {
                PerfStatusParser.parse(line)
                fail("expected IllegalArgumentException for: '$line'")
            } catch (e: IllegalArgumentException) {
                // expected
            }
        }
    }

    @Test
    fun aPollDoesNotMoveTheModeWhileTheUserIsInteracting() {
        assertEquals(
            "performance",
            adoptPolledMode(current = "performance", polled = "quiet", interacting = true)
        )
    }

    @Test
    fun aPollMovesTheModeWhenTheUserIsNotInteracting() {
        assertEquals(
            "quiet",
            adoptPolledMode(current = "performance", polled = "quiet", interacting = false)
        )
    }
}
