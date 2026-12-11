package com.visorcraft.sugar1toolbox.helper

data class PowerStatus(
    val bypass: Boolean,
    val maxCapacity: Int,
    val chargerOnline: Boolean,
    val bypassAllowed: Boolean,
)

/**
 * The value a slider should take when a poll arrives.
 *
 * The poll runs at 1 Hz and a drag can outlast it. Adopting the helper's
 * value mid-drag snaps the thumb back under the finger, and the release then
 * sends the helper's value rather than the one dragged to — the drag does
 * nothing and the screen still says OK.
 *
 * Only sliders use this. A switch or a mode has no drag to fight, so those
 * must follow the helper unconditionally: gating them on a drag flag means a
 * gesture that never finishes leaves them frozen.
 */
fun adoptPolledSlider(current: Float, polled: Int, dragging: Boolean): Float =
    if (dragging) current else polled.toFloat()

fun adoptPolledPad(current: PadStatus, polled: PadStatus, interacting: Boolean): PadStatus =
    if (interacting) current else polled

fun adoptPolledKeymap(current: KeymapStatus, polled: KeymapStatus, interacting: Boolean): KeymapStatus =
    if (interacting) current else polled

fun adoptPolledMode(current: String, polled: String, interacting: Boolean): String =
    if (interacting) current else polled

/**
 * Parses one `OK power ...` line from the helper.
 *
 * Throws [IllegalArgumentException] for anything that is not a complete power
 * line, including a capacity outside the range the driver accepts, so a
 * malformed reply surfaces as an error the UI can show rather than as a
 * plausible-looking set of wrong numbers.
 */
object PowerStatusParser {

    private const val PREFIX = "OK power "
    private const val CAPACITY_MIN = 1
    private const val CAPACITY_MAX = 100

    fun parse(line: String): PowerStatus {
        require(line.startsWith(PREFIX)) { "not an OK power line: '$line'" }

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

        val capacityRaw = fields["max_capacity"]
            ?: throw IllegalArgumentException("missing field: max_capacity")
        val capacity = capacityRaw.toIntOrNull()
            ?: throw IllegalArgumentException("field max_capacity is not a number: '$capacityRaw'")
        require(capacity in CAPACITY_MIN..CAPACITY_MAX) {
            "max_capacity out of range: $capacity"
        }

        return PowerStatus(
            bypass = flag("bypass"),
            maxCapacity = capacity,
            chargerOnline = flag("charger_online"),
            bypassAllowed = flag("bypass_allowed"),
        )
    }
}
