package com.visorcraft.sugar1toolbox.helper

/** One `OK light ...` reply: what the helper last got the controller to accept. */
data class LightStatus(
    val on: Boolean,
    val brightness: Int,
    val model: Int,
    val r: Int,
    val g: Int,
    val b: Int,
)

/** Model bytes that stand for a setting rather than an animated effect. */
private const val MODEL_SWITCH = 253
private const val MODEL_SOLID = 254

/**
 * The name of a model byte the helper and this app both know, or null for any
 * other, so the screen can show the raw byte instead of inventing a name.
 *
 * All 20 Sugar 1 controller firmware effects (0x01–0x14) were mapped directly
 * on hardware (0x15+ produce no effect). Unknown bytes remain non-errors so
 * the raw-id probe field can still test any byte.
 */
fun lightEffectName(model: Int): String? = when (model) {
    0x01 -> "Lollipop"
    0x02 -> "Juice"
    0x03 -> "Fast Cycle"
    0x04 -> "Color Step"
    0x05 -> "Spectrum"
    0x06 -> "Breathe"
    0x07 -> "Ring Pulse"
    0x08 -> "Orange"
    0x09 -> "Devil"
    0x0A -> "Mint"
    0x0B -> "Berry Spin"
    0x0C -> "Rainbow"
    0x0D -> "Red Blink"
    0x0E -> "Green Blink"
    0x0F -> "Blue Blink"
    0x10 -> "Yellow Blink"
    0x11 -> "Cyan Blink"
    0x12 -> "Purple Blink"
    0x13 -> "White Blink"
    0x14 -> "Solid Pink"
    MODEL_SWITCH -> "switch"
    MODEL_SOLID -> "solid"
    else -> null
}

/** What the helper answers to any lighting command while it has no controller. */
private const val CONTROLLER_MISSING = "lighting controller not found"

/** True for the helper's reply when it is running without the lighting controller. */
fun isLightControllerMissing(reply: String): Boolean =
    HelperReply.isError(reply) && HelperReply.message(reply) == CONTROLLER_MISSING

/**
 * Thrown for a poll that the helper answered, but that carries no state
 * because the helper has no lighting controller.
 */
class LightControllerMissing : IllegalStateException(CONTROLLER_MISSING)

/**
 * Thrown for a poll the helper refused for any other reason, with the
 * helper's own words: the helper is up, so "not reachable" would be the wrong
 * thing to tell the user.
 */
class LightingUnavailable(message: String) : IllegalStateException(message)

/**
 * Turns the helper's reply to `light` into the state it reports.
 *
 * Throws [LightControllerMissing] when the helper has no lighting controller,
 * [LightingUnavailable] when it refused for any other reason, and
 * [IllegalArgumentException] when the line is not a complete light line.
 */
fun parseLightReply(reply: String): LightStatus {
    if (HelperReply.isError(reply)) {
        if (isLightControllerMissing(reply)) throw LightControllerMissing()
        throw LightingUnavailable(HelperReply.message(reply))
    }
    return LightStatusParser.parse(reply)
}

/**
 * Parses one `OK light ...` line from the helper.
 *
 * Throws [IllegalArgumentException] for anything that is not a complete light
 * line, including a value outside the range the controller accepts, so a
 * malformed reply surfaces as an error the UI can show rather than as a
 * plausible-looking set of wrong numbers.
 */
object LightStatusParser {

    private const val PREFIX = "OK light "
    private const val BRIGHTNESS_MIN = 1
    private const val BRIGHTNESS_MAX = 4
    private const val MODEL_MIN = 1
    private const val MODEL_MAX = 255
    private const val CHANNEL_MAX = 255

    fun parse(line: String): LightStatus {
        require(line.startsWith(PREFIX)) { "not an OK light line: '$line'" }

        val fields = line.substring(PREFIX.length)
            .trim()
            .split(Regex("\\s+"))
            .filter { it.isNotEmpty() }
            .associate { field ->
                val eq = field.indexOf('=')
                require(eq > 0) { "field without a value: '$field'" }
                field.substring(0, eq) to field.substring(eq + 1)
            }

        fun flag(key: String): Boolean {
            val raw = fields[key] ?: throw IllegalArgumentException("missing field: $key")
            // The helper sends 0 or 1 and nothing else; anything else is a
            // reply we do not understand.
            return when (raw) {
                "0" -> false
                "1" -> true
                else -> throw IllegalArgumentException("field $key is not 0 or 1: '$raw'")
            }
        }

        fun number(key: String, min: Int, max: Int): Int {
            val raw = fields[key] ?: throw IllegalArgumentException("missing field: $key")
            val value = raw.toIntOrNull()
                ?: throw IllegalArgumentException("field $key is not a number: '$raw'")
            require(value in min..max) { "$key out of range: $value" }
            return value
        }

        return LightStatus(
            on = flag("on"),
            brightness = number("brightness", BRIGHTNESS_MIN, BRIGHTNESS_MAX),
            model = number("model", MODEL_MIN, MODEL_MAX),
            r = number("r", 0, CHANNEL_MAX),
            g = number("g", 0, CHANNEL_MAX),
            b = number("b", 0, CHANNEL_MAX),
        )
    }
}
