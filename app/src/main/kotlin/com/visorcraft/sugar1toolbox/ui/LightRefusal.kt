package com.visorcraft.sugar1toolbox.ui

/**
 * Where the lighting screen draws a refused command.
 *
 * The screen scrolls: the brightness slider, the colour sliders and the effect
 * list all sit below the Lights switch. A refusal drawn inside the scrolling
 * column is above the top of what the user can see once they have scrolled
 * down to those controls, so the tap looks like it did nothing. The column is
 * therefore not a placement this screen has: a refusal is drawn over it,
 * pinned to the screen, wherever the column is scrolled to.
 */
enum class RefusalPlacement {
    /** Nothing to report. */
    Hidden,

    /** Over the scrolling column, pinned to the bottom of the screen. */
    Pinned,
}

/** What has happened to a lighting command since the last refusal was shown. */
sealed interface LightCommandEvent {
    /** The helper answered with an error, or the request itself failed. */
    data class Refused(val message: String) : LightCommandEvent

    /** The helper accepted the command. */
    data object Accepted : LightCommandEvent

    /** The once-a-second status poll came back. */
    data object Polled : LightCommandEvent

    /** The user dismissed the refusal. */
    data object Dismissed : LightCommandEvent
}

/**
 * The refusal to show after [event], given the one being shown now.
 *
 * A refusal stands until the next command or a dismissal. The poll reports
 * what the controller holds, never the fate of a command, so it must not
 * clear one: a refusal that vanishes on the next poll is no better than one
 * drawn off-screen.
 */
fun nextRefusal(current: String?, event: LightCommandEvent): String? = when (event) {
    is LightCommandEvent.Refused -> event.message
    LightCommandEvent.Accepted -> null
    LightCommandEvent.Polled -> current
    LightCommandEvent.Dismissed -> null
}

/**
 * Where a refusal with this text is drawn, or [RefusalPlacement.Hidden] when
 * there is nothing to report.
 */
fun refusalPlacement(message: String?): RefusalPlacement =
    if (message.isNullOrBlank()) RefusalPlacement.Hidden else RefusalPlacement.Pinned
