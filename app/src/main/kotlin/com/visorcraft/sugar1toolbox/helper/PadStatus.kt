package com.visorcraft.sugar1toolbox.helper

data class PadStatus(
    val present: Boolean,
    val abxyStyle: Boolean,
    val l1l2Swap: Boolean,
    val lockedMask: Int,
    val deadzone: Int,
    val calScale: List<Double>,
    val calOffset: List<Double>,
    val rapidFireHz: Int,
    val rapidFireMask: Int,
    val mouseMode: Boolean,
)

object PadStatusParser {
    private const val PREFIX = "OK gamepad "
    private const val BUTTON_MASK_MAX = (1 shl 11) - 1

    fun parse(line: String): PadStatus {
        require(line.startsWith(PREFIX)) { "not an OK gamepad line: '$line'" }

        val fields = line.substring(PREFIX.length)
            .trim()
            .split(Regex("\\s+"))
            .filter { it.isNotEmpty() }
            .associate { field ->
                val eq = field.indexOf('=')
                require(eq > 0) { "field without a value: '$field'" }
                field.substring(0, eq) to field.substring(eq + 1)
            }

        fun int(key: String): Int {
            val raw = fields[key] ?: throw IllegalArgumentException("missing field: $key")
            return raw.toIntOrNull()
                ?: throw IllegalArgumentException("field $key is not a number: '$raw'")
        }

        fun flag(key: String): Boolean = when (val value = int(key)) {
            0 -> false
            1 -> true
            else -> throw IllegalArgumentException("field $key is not 0 or 1: '$value'")
        }

        fun doubles(key: String): List<Double> {
            val raw = fields[key] ?: throw IllegalArgumentException("missing field: $key")
            val values = raw.split(',')
            require(values.size == 4) { "field $key does not have four values: '$raw'" }
            return values.map { text ->
                val value = text.toDoubleOrNull()
                    ?: throw IllegalArgumentException("field $key is not a number: '$text'")
                require(value.isFinite()) { "field $key is not finite: '$text'" }
                value
            }
        }

        val present = flag("present")
        val abxyStyle = flag("abxy_style")
        val l1l2Swap = flag("l1l2_swap")
        val lockedMask = int("locked")
        val deadzone = int("deadzone")
        val calScale = doubles("cal_scale")
        val calOffset = doubles("cal_offset")
        val rapidFireHz = int("rapid_fire_hz")
        val rapidFireMask = int("rapid_fire_mask")
        val mouseMode = flag("mouse_mode")

        require(lockedMask in 0..BUTTON_MASK_MAX) { "locked mask out of range: $lockedMask" }
        require(deadzone in 0..32768) { "deadzone out of range: $deadzone" }
        require(calScale.all { it in 0.25..4.0 }) { "calibration scale out of range: $calScale" }
        require(rapidFireHz in 0..30) { "rapid-fire rate out of range: $rapidFireHz" }
        require(rapidFireMask in 0..BUTTON_MASK_MAX) { "rapid-fire mask out of range: $rapidFireMask" }

        return PadStatus(
            present = present,
            abxyStyle = abxyStyle,
            l1l2Swap = l1l2Swap,
            lockedMask = lockedMask,
            deadzone = deadzone,
            calScale = calScale,
            calOffset = calOffset,
            rapidFireHz = rapidFireHz,
            rapidFireMask = rapidFireMask,
            mouseMode = mouseMode,
        )
    }
}
