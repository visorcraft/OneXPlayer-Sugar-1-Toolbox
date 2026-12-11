package com.visorcraft.sugar1toolbox.record

import java.io.File

sealed interface RecordState {
    data object Idle : RecordState
    data object AwaitingConsent : RecordState
    data class Recording(val displayId: Int) : RecordState
    data class Failed(val reason: String) : RecordState
}

class RecordController {
    var state: RecordState = RecordState.Idle
        private set

    fun start(displayId: Int): Boolean {
        if (displayId !in 0..1 || state is RecordState.Recording ||
            state is RecordState.AwaitingConsent
        ) {
            return false
        }
        state = RecordState.AwaitingConsent
        return true
    }

    fun onConsentGranted(displayId: Int): Boolean {
        if (state !is RecordState.AwaitingConsent) return false
        state = RecordState.Recording(0)
        return true
    }

    fun onConsentDenied(): Boolean {
        if (state !is RecordState.AwaitingConsent) return false
        state = RecordState.Failed("permission denied")
        return true
    }

    fun stop(): Boolean {
        if (state !is RecordState.Recording) return false
        state = RecordState.Idle
        return true
    }

    fun onError(reason: String): Boolean {
        if (state !is RecordState.AwaitingConsent && state !is RecordState.Recording) return false
        state = RecordState.Failed(reason)
        return true
    }
}

fun shouldDeletePartialFile(failure: String?): Boolean = failure != null

fun shouldStartForConsent(state: RecordState): Boolean = state is RecordState.AwaitingConsent

fun temporaryRecordingFile(finalFile: File): File =
    File(finalFile.parentFile, "${finalFile.name.removeSuffix(".mp4")}.partial")

fun deleteStaleTemporaryRecordings(directory: File): Boolean {
    var deleted = true
    directory.listFiles().orEmpty().forEach { file ->
        if (file.isFile && file.name.startsWith("toolbox-") && file.name.endsWith(".partial") &&
            !file.delete()
        ) {
            deleted = false
        }
    }
    return deleted
}
