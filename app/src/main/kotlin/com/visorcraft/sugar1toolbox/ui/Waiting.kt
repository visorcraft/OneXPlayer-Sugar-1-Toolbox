package com.visorcraft.sugar1toolbox.ui

/**
 * What a screen with no status to show says.
 *
 * A screen polls the helper once a second, and the first poll has not come
 * back when the screen first appears. Nothing has gone wrong at that point,
 * so "Helper not reachable" is a lie for the moment it is on screen; the
 * honest answer is that it is still asking. A poll that failed is a different
 * thing and keeps its message.
 */
internal const val WAITING_CONNECTING = "Connecting…"
internal const val WAITING_UNREACHABLE = "Helper not reachable"

/**
 * The headline for a screen with no status yet, given the last poll's error.
 *
 * Only a null error means nothing has been asked yet. A failure with no
 * message is still a failure: calling it "connecting" would leave a screen
 * that can never reach the helper looking like one that has not got round to
 * asking.
 */
internal fun waitingHeadline(problem: String?): String =
    if (problem == null) WAITING_CONNECTING else WAITING_UNREACHABLE
