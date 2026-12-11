package com.visorcraft.sugar1toolbox.helper

enum class FanMode(val wire: String) {
    AUTO("auto"),
    QUIET("quiet"),
    QUICK("quick"),
    MANUAL("manual");

    companion object {
        fun fromWire(s: String): FanMode? = entries.firstOrNull { it.wire == s }
    }
}

data class HelperStatus(
    val mode: FanMode,
    val hottestMc: Int,
    val duty: Int,
    val rpm: Int,
    val floor: Int,
    val manualDuty: Int,
) {
    /** The helper reports millidegrees; people read degrees. */
    val hottestC: Int get() = hottestMc / 1000
}

data class HelperConf(val port: Int, val token: String)

/**
 * Classifies a reply to a command other than `status`.
 *
 * The helper answers `OK ...` or `ERR <reason>`. Refusals used to be dropped
 * on the floor, so a user could tap Quick and be told nothing at all when the
 * helper refused.
 */
object HelperReply {
    private const val ERROR_PREFIX = "ERR "

    fun isError(line: String): Boolean = line.startsWith(ERROR_PREFIX)

    fun message(line: String): String =
        if (isError(line)) line.removePrefix(ERROR_PREFIX).trim() else ""
}

/**
 * Parses one `OK status ...` line from the helper.
 *
 * Throws [IllegalArgumentException] for anything that is not a complete status
 * line, so a malformed reply surfaces as an error the UI can show rather than
 * as a plausible-looking set of wrong numbers.
 */
object HelperStatusParser {

    private const val PREFIX = "OK status "

    fun parse(line: String): HelperStatus {
        require(line.startsWith(PREFIX)) { "not an OK status line: '$line'" }

        val fields = line.substring(PREFIX.length)
            .trim()
            .split(Regex("\\s+"))
            .filter { it.isNotEmpty() }
            .associate { field ->
                val eq = field.indexOf('=')
                require(eq > 0) { "field without a value: '$field'" }
                field.substring(0, eq) to field.substring(eq + 1)
            }

        fun num(key: String): Int {
            val raw = fields[key] ?: throw IllegalArgumentException("missing field: $key")
            return raw.toIntOrNull()
                ?: throw IllegalArgumentException("field $key is not a number: '$raw'")
        }

        val modeRaw = fields["mode"] ?: throw IllegalArgumentException("missing field: mode")
        val mode = FanMode.fromWire(modeRaw)
            ?: throw IllegalArgumentException("unknown mode: '$modeRaw'")

        return HelperStatus(
            mode = mode,
            hottestMc = num("hottest"),
            duty = num("duty"),
            rpm = num("rpm"),
            floor = num("floor"),
            manualDuty = num("manual"),
        )
    }
}
