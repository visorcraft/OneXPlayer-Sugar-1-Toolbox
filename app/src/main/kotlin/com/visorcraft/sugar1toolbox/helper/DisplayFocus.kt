package com.visorcraft.sugar1toolbox.helper

import com.visorcraft.sugar1toolbox.ui.Area

enum class VerticalNavDirection {
    UP,
    DOWN,
}

/**
 * Decides whether a fresh vertical navigation press from [selectedArea] in the
 * Toolbox home grid should transfer Android's focused display to the adjacent
 * Sugar 1 screen.
 *
 * Display 0 is the top 6.01" panel and Display 1 is the lower 3.92" panel:
 * - Bottom row on Display 0 + DOWN -> focus Display 1.
 * - Top row on Display 1 + UP -> focus Display 0.
 */
fun crossDisplayTargetForHomeGrid(
    currentDisplayId: Int,
    rows: List<List<Area>>,
    selectedArea: Area,
    direction: VerticalNavDirection,
): Int? {
    if (rows.isEmpty()) return null
    return when {
        currentDisplayId == 0 && direction == VerticalNavDirection.DOWN &&
            selectedArea in rows.last() -> 1
        currentDisplayId == 1 && direction == VerticalNavDirection.UP &&
            selectedArea in rows.first() -> 0
        else -> null
    }
}

/**
 * Fallback edge rule for non-grid screens when Compose did not consume a fresh
 * vertical D-pad press (already at the top or bottom focus boundary).
 */
fun crossDisplayTargetForEdge(
    currentDisplayId: Int,
    direction: VerticalNavDirection,
): Int? = when {
    currentDisplayId == 0 && direction == VerticalNavDirection.DOWN -> 1
    currentDisplayId == 1 && direction == VerticalNavDirection.UP -> 0
    else -> null
}

/** Strictly parses the focus-display argument: only internal panels 0 and 1. */
fun parseFocusDisplayArg(arg: String?): Int? = when (arg) {
    "0" -> 0
    "1" -> 1
    else -> null
}

object DisplayFocusAuth {
    const val AUTHORITY = "com.visorcraft.sugar1toolbox.displayfocus"
    const val METHOD_FOCUS_DISPLAY = "focus_display"
    const val KEY_OK = "ok"

    const val GHOST_GALLEON_PACKAGE = "com.visorcraft.ghostgalleon"
    const val GHOST_GALLEON_CERT_SHA256 =
        "80f3a2a92818d6f27ff8cff955b9ea8708fa05e2a3e16db155a8d793337a7d22"

    fun isCallerAuthorized(
        callingPackage: String?,
        selfPackage: String,
        hasPinnedCert: (pkg: String, sha256Hex: String) -> Boolean,
    ): Boolean {
        if (callingPackage.isNullOrEmpty()) return false
        if (callingPackage == selfPackage) return true
        return callingPackage == GHOST_GALLEON_PACKAGE &&
            hasPinnedCert(GHOST_GALLEON_PACKAGE, GHOST_GALLEON_CERT_SHA256)
    }

    fun hexToBytes(hex: String): ByteArray {
        require(hex.length % 2 == 0) { "hex length must be even" }
        return ByteArray(hex.length / 2) { i ->
            hex.substring(i * 2, i * 2 + 2).toInt(16).toByte()
        }
    }
}
