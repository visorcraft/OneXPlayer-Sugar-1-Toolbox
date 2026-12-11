package com.visorcraft.sugar1toolbox.helper

data class DisplayStatus(
    val state: Int,
    val name: String,
)

sealed interface DisplayStateReply {
    data class Status(val status: DisplayStatus) : DisplayStateReply
    data class Problem(val message: String) : DisplayStateReply
}

fun parseDisplayStateReply(reply: String): DisplayStateReply {
    if (HelperReply.isError(reply)) {
        return DisplayStateReply.Problem(HelperReply.message(reply))
    }
    return try {
        DisplayStateReply.Status(DisplayStatusParser.parse(reply))
    } catch (e: IllegalArgumentException) {
        DisplayStateReply.Problem(e.message ?: e::class.java.simpleName)
    }
}

object DisplayStatusParser {
    private const val PREFIX = "OK display-state "
    private val NAMES = listOf(
        "PRIMARY_MODE",
        "SECONDARY_MODE",
        "PRIMARY_ONLY",
        "SECONDARY_ONLY",
    )

    fun parse(line: String): DisplayStatus {
        require(line.startsWith(PREFIX)) { "not an OK display-state line: '$line'" }
        val fields = line.substring(PREFIX.length).trim().split(Regex("\\s+"))
        require(fields.size == 2) { "display-state needs a state and a name: '$line'" }

        val state = NAMES.indexOfFirst { it == fields[1] }
        require(state >= 0 && fields[0] == state.toString()) {
            "inconsistent display state: '$line'"
        }
        return DisplayStatus(state, NAMES[state])
    }
}

fun relocationDisplayId(state: Int, currentDisplayId: Int): Int? = when {
    state == 2 && currentDisplayId == 1 -> 0
    state == 3 && currentDisplayId == 0 -> 1
    else -> null
}

fun startupRelocationDisplayId(
    state: Int,
    currentDisplayId: Int,
    relocationAttempted: Boolean,
): Int? = if (relocationAttempted) null else relocationDisplayId(state, currentDisplayId)

/**
 * The command that puts the panels back after a change whose follow-up move
 * failed. The panel the app is on is already off at that point, so the app is
 * dark until this lands. With no known previous state the only safe way back
 * is the device's own state, which leaves both panels on and the app visible.
 */
fun restoreCommand(previousState: Int?): String =
    if (previousState != null) "set-display-state $previousState" else "set-display-state reset"
