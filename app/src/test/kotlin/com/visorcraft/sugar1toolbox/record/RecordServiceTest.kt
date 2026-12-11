package com.visorcraft.sugar1toolbox.record

import android.content.Context
import android.media.MediaRecorder
import java.io.File
import java.nio.file.Files
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class RecordServiceTest {

    @Test
    fun releaseFailureDeletesThePartialPublishesFailureAndAllowsAnotherStop() {
        val directory = Files.createTempDirectory("recording-teardown").toFile()
        val partial = File(directory, "toolbox-test.partial").apply { writeText("partial") }
        val finalFile = File(directory, "toolbox-test.mp4")
        val service = Robolectric.buildService(RecordService::class.java).create().get()
        val recorder = ThrowingMediaRecorder(RuntimeEnvironment.getApplication())

        try {
            RecordService.requestStart(0)
            controller().onConsentGranted(0)
            setField(service, "recorder", recorder)
            setField(service, "outputFile", partial)
            setField(service, "finalOutputFile", finalFile)

            finishRecording(service)

            assertEquals(1, recorder.releaseCalls)
            assertFalse(partial.exists())
            assertFalse(finalFile.exists())
            val state = RecordService.uiState.value.state
            assertTrue(state is RecordState.Failed)
            assertTrue((state as RecordState.Failed).reason.contains("Could not release the media recorder"))
            assertFalse(stopping(service))

            finishRecording(service)
            assertFalse(stopping(service))
        } finally {
            directory.deleteRecursively()
        }
    }

    private class ThrowingMediaRecorder(context: Context) : MediaRecorder(context) {
        var releaseCalls = 0

        override fun release() {
            releaseCalls++
            throw RuntimeException("release failed")
        }
    }

    private companion object {
        fun controller(): RecordController {
            val field = RecordService::class.java.getDeclaredField("controller")
            field.isAccessible = true
            return field.get(null) as RecordController
        }

        fun setField(service: RecordService, name: String, value: Any?) {
            val field = RecordService::class.java.getDeclaredField(name)
            field.isAccessible = true
            field.set(service, value)
        }

        fun stopping(service: RecordService): Boolean {
            val field = RecordService::class.java.getDeclaredField("stopping")
            field.isAccessible = true
            return field.getBoolean(service)
        }

        fun finishRecording(service: RecordService) {
            val method = RecordService::class.java.getDeclaredMethod(
                "finishRecording",
                String::class.java,
                Boolean::class.javaPrimitiveType,
            )
            method.isAccessible = true
            method.invoke(service, null, false)
        }
    }
}
