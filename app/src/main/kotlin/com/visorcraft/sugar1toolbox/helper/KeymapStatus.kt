package com.visorcraft.sugar1toolbox.helper

data class KeymapStatus(
    val actions: Map<String, String>,
)

object KeymapStatusParser {
    private const val PREFIX = "OK keymap "
    val buttons = listOf(
        "btn_a", "btn_b", "btn_x", "btn_y", "btn_tl", "btn_tr",
        "btn_select", "btn_start", "btn_mode", "btn_thumbl", "btn_thumbr",
    )

    fun parse(line: String): KeymapStatus {
        require(line.startsWith(PREFIX)) { "not an OK keymap line: '$line'" }

        val actions = mutableMapOf<String, String>()
        val fields = line.substring(PREFIX.length)
            .trim()
            .split(Regex("\\s+"))
            .filter { it.isNotEmpty() }
        for (field in fields) {
            val eq = field.indexOf('=')
            require(eq > 0) { "field without a value: '$field'" }
            val name = field.substring(0, eq)
            require(name in buttons) { "unknown button: $name" }
            require(actions.put(name, field.substring(eq + 1)) == null) {
                "duplicate button: $name"
            }
        }
        require(actions.keys == buttons.toSet()) { "keymap does not contain every button" }
        return KeymapStatus(actions)
    }
}
