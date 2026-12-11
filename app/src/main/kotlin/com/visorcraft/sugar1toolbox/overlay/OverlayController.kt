package com.visorcraft.sugar1toolbox.overlay

import com.visorcraft.sugar1toolbox.helper.HelperReply

class OverlayController {
    var expanded: Boolean = false
        private set

    fun collapse() {
        expanded = false
    }

    fun onTap(): Boolean {
        expanded = !expanded
        return expanded
    }

    fun onOutsideTap() {
        if (expanded) collapse()
    }

    fun onIdleTimeout() {
        if (expanded) collapse()
    }

    companion object {
        private const val FLAG_NOT_FOCUSABLE = 0x00000008
        private const val FLAG_NOT_TOUCH_MODAL = 0x00000020
        private const val FLAG_WATCH_OUTSIDE_TOUCH = 0x00040000

        fun windowFlags(expanded: Boolean): Int {
            val collapsedFlags = if (expanded) 0 else FLAG_NOT_FOCUSABLE or FLAG_NOT_TOUCH_MODAL
            return FLAG_WATCH_OUTSIDE_TOUCH or collapsedFlags
        }
    }
}

fun overlayStartProblem(
    permissionHeld: Boolean,
    reply: String?,
    requestFailure: String?,
): String? {
    if (permissionHeld) return null
    requestFailure?.let { return "The overlay cannot start: $it" }
    if (reply != null && HelperReply.isError(reply)) {
        return "The overlay cannot start: ${HelperReply.message(reply)}"
    }
    return "The overlay cannot start: the helper replied '$reply', but Android still reports the permission missing."
}

fun nextPerformanceMode(mode: String): String = when (mode) {
    "quiet" -> "balanced"
    "balanced" -> "performance"
    else -> "quiet"
}

data class PollDecision(
    val apply: Boolean,
    val preserveControls: Boolean,
)

fun pollDecision(
    pollRevision: Long,
    commandRevision: Long,
    pollBeganDuringCommand: Boolean,
    commandInFlight: Boolean,
): PollDecision = PollDecision(
    apply = pollRevision == commandRevision,
    preserveControls = pollBeganDuringCommand || commandInFlight,
)

fun remainingPollDelay(elapsedMs: Long): Long = (1000L - elapsedMs).coerceAtLeast(0L)

private const val HELPER_OUTAGE_TIMEOUT_MS = 5000L

fun nextHelperOutage(succeeded: Boolean, currentStartedAt: Long?, nowMs: Long): Long? =
    if (succeeded) null else currentStartedAt ?: nowMs

fun shouldStopForHelperOutage(startedAt: Long?, nowMs: Long): Boolean =
    startedAt != null && nowMs - startedAt >= HELPER_OUTAGE_TIMEOUT_MS

data class OverlayPosition(val x: Int, val y: Int)

private fun clampAxis(value: Int, bubbleSize: Int, displaySize: Int): Int {
    if (bubbleSize <= 0 || displaySize <= 0) return value
    val minimumVisible = (bubbleSize + 3) / 4
    return value.coerceIn(minimumVisible - bubbleSize, displaySize - minimumVisible)
}

private fun clampOverlayPosition(
    position: OverlayPosition,
    bubbleWidth: Int,
    bubbleHeight: Int,
    displayWidth: Int,
    displayHeight: Int,
): OverlayPosition = OverlayPosition(
    x = clampAxis(position.x, bubbleWidth, displayWidth),
    y = clampAxis(position.y, bubbleHeight, displayHeight),
)

fun dragOverlayPosition(
    current: OverlayPosition,
    deltaX: Int,
    deltaY: Int,
    bubbleWidth: Int,
    bubbleHeight: Int,
    displayWidth: Int,
    displayHeight: Int,
): OverlayPosition = clampOverlayPosition(
    OverlayPosition(current.x + deltaX, current.y + deltaY),
    bubbleWidth,
    bubbleHeight,
    displayWidth,
    displayHeight,
)

fun expandedOverlayPosition(
    anchor: OverlayPosition,
    displayWidth: Int,
    displayHeight: Int,
    panelWidth: Int,
    panelHeight: Int,
): OverlayPosition = OverlayPosition(
    x = anchor.x.coerceIn(0, (displayWidth - panelWidth).coerceAtLeast(0)),
    y = anchor.y.coerceIn(0, (displayHeight - panelHeight).coerceAtLeast(0)),
)

fun restoreOverlayPosition(
    saved: OverlayPosition,
    default: OverlayPosition,
    bubbleWidth: Int,
    bubbleHeight: Int,
    displayWidth: Int,
    displayHeight: Int,
): OverlayPosition {
    val clamped = clampOverlayPosition(
        saved,
        bubbleWidth,
        bubbleHeight,
        displayWidth,
        displayHeight,
    )
    return if (clamped == saved) saved else clampOverlayPosition(
        default,
        bubbleWidth,
        bubbleHeight,
        displayWidth,
        displayHeight,
    )
}
