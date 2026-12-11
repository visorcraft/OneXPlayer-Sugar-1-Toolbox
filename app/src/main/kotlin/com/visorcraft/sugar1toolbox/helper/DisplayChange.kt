package com.visorcraft.sugar1toolbox.helper

sealed interface DisplayChangeResult {
    data class Stay(val problem: String?) : DisplayChangeResult
    data class Relocated(val displayId: Int) : DisplayChangeResult
}

fun canStartDisplayChange(changeRunning: Boolean): Boolean = !changeRunning

suspend fun changeDisplayPanels(
    command: String,
    currentDisplayId: Int,
    previousState: Int?,
    request: suspend (String) -> String,
    move: (Int) -> Unit,
): DisplayChangeResult {
    val commandProblem = try {
        val reply = request(command)
        if (HelperReply.isError(reply)) HelperReply.message(reply) else null
    } catch (e: Exception) {
        e.message ?: e::class.java.simpleName
    }

    val stateReply = try {
        request("display-state")
    } catch (e: Exception) {
        return readBackFailure(commandProblem, e.message ?: e::class.java.simpleName, request)
    }
    if (HelperReply.isError(stateReply)) {
        return readBackFailure(commandProblem, HelperReply.message(stateReply), request)
    }
    val reported = try {
        DisplayStatusParser.parse(stateReply)
    } catch (e: IllegalArgumentException) {
        return readBackFailure(commandProblem, e.message ?: e::class.java.simpleName, request)
    }

    val target = relocationDisplayId(reported.state, currentDisplayId)
        ?: return DisplayChangeResult.Stay(commandProblem)

    return try {
        move(target)
        DisplayChangeResult.Relocated(target)
    } catch (e: Exception) {
        val moveFailure = e.message ?: e::class.java.simpleName
        val restored = try {
            request(restoreCommand(previousState))
        } catch (e2: Exception) {
            "ERR " + (e2.message ?: e2::class.java.simpleName)
        }
        val problem = if (HelperReply.isError(restored)) {
            "The Toolbox could not move panels, and putting the panels back failed too: " +
                HelperReply.message(restored) + ". The move failed because: " + moveFailure
        } else {
            "The Toolbox could not move panels, so the panel setting was put back: " + moveFailure
        }
        DisplayChangeResult.Stay(problem)
    }
}

/**
 * The state could not be read, so it is unknown whether the panel this
 * activity is on has already been turned off — and an error drawn on a panel
 * that is off is invisible. Both panels are turned on before anything is
 * reported, which is the only state in which the app is certainly visible.
 */
private suspend fun readBackFailure(
    commandProblem: String?,
    stateProblem: String,
    request: suspend (String) -> String,
): DisplayChangeResult.Stay {
    val restored = try {
        request("set-display-state reset")
    } catch (e: Exception) {
        "ERR " + (e.message ?: e::class.java.simpleName)
    }

    var problem = "The display state could not be read back after the panel command: $stateProblem"
    if (commandProblem != null) {
        problem += ". The panel command also failed: $commandProblem"
    }
    problem += if (HelperReply.isError(restored)) {
        "; putting the panels back failed: " + HelperReply.message(restored)
    } else {
        "; both panels were turned back on"
    }
    return DisplayChangeResult.Stay(problem)
}
