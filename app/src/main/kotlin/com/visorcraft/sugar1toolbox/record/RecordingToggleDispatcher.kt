package com.visorcraft.sugar1toolbox.record

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

data class RecordingToggleRequest(val id: Long, val displayId: Int)

object RecordingToggleDispatcher {
    private val mutableRequests = MutableStateFlow<RecordingToggleRequest?>(null)
    private var nextRequestId = 0L

    val requests: StateFlow<RecordingToggleRequest?> = mutableRequests.asStateFlow()

    fun request(displayId: Int) {
        mutableRequests.value = RecordingToggleRequest(++nextRequestId, displayId)
    }

    fun handled() {
        mutableRequests.value = null
    }
}
