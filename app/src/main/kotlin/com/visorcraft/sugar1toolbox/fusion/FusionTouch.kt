package com.visorcraft.sugar1toolbox.fusion

import java.util.Locale

/**
 * One touch event as the single argument the helper accepts.
 *
 * The line protocol allows two arguments and 512 bytes, so a whole event
 * travels as one comma-separated argument with no spaces:
 *   action,actionIndex,count,id:x:y:pressure:tool[,id:x:y:pressure:tool...]
 */
object FusionTouch {

    const val MAX_POINTERS = 10

    /**
     * Returns null when the event cannot be expressed: more pointers than the
     * line holds, arrays of different lengths, or an action index outside them.
     * The caller drops those rather than sending something the helper would
     * read as a different gesture.
     */
    fun encode(
        action: Int,
        actionIndex: Int,
        pointerIds: IntArray,
        xs: FloatArray,
        ys: FloatArray,
        pressures: FloatArray,
        tools: IntArray,
    ): String? {
        val count = pointerIds.size
        if (count < 1 || count > MAX_POINTERS) return null
        if (xs.size != count || ys.size != count || pressures.size != count || tools.size != count) {
            return null
        }
        if (actionIndex < 0 || actionIndex >= count) return null

        val out = StringBuilder(64 + count * 32)
        out.append(action).append(',').append(actionIndex).append(',').append(count)
        for (i in 0 until count) {
            out.append(',')
                .append(pointerIds[i]).append(':')
                .append(number(xs[i])).append(':')
                .append(number(ys[i])).append(':')
                .append(number(pressures[i])).append(':')
                .append(tools[i])
        }
        return out.toString()
    }

    /** One decimal, and never a comma: the helper reads this with a C parser. */
    private fun number(value: Float): String {
        if (!value.isFinite()) return "0.0"
        return String.format(Locale.US, "%.1f", value)
    }
}
