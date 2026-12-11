package com.visorcraft.sugar1toolbox.helper

data class PerfStatus(
    val mode: String,
    val cpuCapped: Boolean,
    val gpuCapped: Boolean,
    val powerSave: Boolean,
)

/** Parses one complete `OK perf ...` reply from the helper. */
object PerfStatusParser {

    private const val PREFIX = "OK perf "
    private val modes = setOf("quiet", "balanced", "performance")

    fun parse(line: String): PerfStatus {
        require(line.startsWith(PREFIX)) { "not an OK perf line: '$line'" }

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
            return when (raw) {
                "0" -> false
                "1" -> true
                else -> throw IllegalArgumentException("field $key is not 0 or 1: '$raw'")
            }
        }

        val mode = fields["mode"] ?: throw IllegalArgumentException("missing field: mode")
        require(mode in modes) { "unknown performance mode: '$mode'" }

        return PerfStatus(
            mode = mode,
            cpuCapped = flag("cpu_capped"),
            gpuCapped = flag("gpu_capped"),
            powerSave = flag("power_save"),
        )
    }
}
