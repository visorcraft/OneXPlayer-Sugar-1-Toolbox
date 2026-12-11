package com.visorcraft.sugar1toolbox.record

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import java.io.File
import java.nio.file.Files
import org.junit.Test

class RecordControllerTest {

    @Test
    fun startsIdle() {
        assertEquals(RecordState.Idle, RecordController().state)
    }

    @Test
    fun startWaitsForConsentFromIdleAndFailedButNotRecording() {
        val controller = RecordController()

        assertTrue(controller.start(0))
        assertEquals(RecordState.AwaitingConsent, controller.state)
        assertTrue(controller.onConsentGranted(0))
        assertFalse(controller.start(1))
        assertEquals(RecordState.Recording(0), controller.state)

        assertTrue(controller.onError("encoder failed"))
        assertTrue(controller.start(1))
        assertEquals(RecordState.AwaitingConsent, controller.state)
    }

    @Test
    fun consentIsAcceptedOnlyWhileAwaitingIt() {
        val controller = RecordController()
        assertFalse(controller.onConsentGranted(0))
        assertEquals(RecordState.Idle, controller.state)

        controller.start(0)
        assertTrue(controller.onConsentGranted(0))
        assertEquals(RecordState.Recording(0), controller.state)
        assertFalse(controller.onConsentGranted(0))
    }

    @Test
    fun deniedConsentIsANormalFailure() {
        val controller = RecordController()
        controller.start(0)

        assertTrue(controller.onConsentDenied())
        assertEquals(RecordState.Failed("permission denied"), controller.state)
        assertFalse(controller.onConsentDenied())
    }

    @Test
    fun stopIsAcceptedOnlyWhileRecording() {
        val controller = RecordController()
        assertFalse(controller.stop())

        controller.start(0)
        assertFalse(controller.stop())
        controller.onConsentGranted(0)
        assertTrue(controller.stop())
        assertEquals(RecordState.Idle, controller.state)
    }

    @Test
    fun startRejectsUnknownDisplayIdsWithoutChangingState() {
        val controller = RecordController()

        assertFalse(controller.start(-1))
        assertFalse(controller.start(2))
        assertEquals(RecordState.Idle, controller.state)
    }

    @Test
    fun recordingUsesAPartialNameUntilItFinalises() {
        val finalFile = File("/recordings", "toolbox-20261210-120000-000.mp4")

        assertEquals(
            "toolbox-20261210-120000-000.partial",
            temporaryRecordingFile(finalFile).name,
        )
    }

    @Test
    fun nextStartDeletesOnlyStalePartialRecordings() {
        val directory = Files.createTempDirectory("recording-cleanup").toFile()
        try {
            val partial = File(directory, "toolbox-old.partial").apply { writeText("partial") }
            val completed = File(directory, "toolbox-old.mp4").apply { writeText("video") }
            val unrelated = File(directory, "notes.partial").apply { writeText("notes") }

            assertTrue(deleteStaleTemporaryRecordings(directory))
            assertFalse(partial.exists())
            assertTrue(completed.exists())
            assertTrue(unrelated.exists())
        } finally {
            directory.deleteRecursively()
        }
    }

    @Test
    fun onlyPendingConsentCanStartTheRecordingService() {
        assertTrue(shouldStartForConsent(RecordState.AwaitingConsent))
        assertFalse(shouldStartForConsent(RecordState.Idle))
        assertFalse(shouldStartForConsent(RecordState.Recording(0)))
        assertFalse(shouldStartForConsent(RecordState.Failed("old failure")))
    }

    @Test
    fun lowerPanelRequestIsAcceptedForTopPanelRecording() {
        assertTrue(RecordService.requestStart(1))
        RecordService.onStartError("test complete")
    }

    @Test
    fun consentForAnotherDisplayStillRecordsTheTopPanel() {
        val controller = RecordController()
        controller.start(1)

        assertTrue(controller.onConsentGranted(1))
        assertEquals(RecordState.Recording(0), controller.state)
    }

}
