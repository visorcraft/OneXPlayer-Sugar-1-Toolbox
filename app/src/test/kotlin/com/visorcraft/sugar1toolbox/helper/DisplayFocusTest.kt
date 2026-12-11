package com.visorcraft.sugar1toolbox.helper

import com.visorcraft.sugar1toolbox.ui.Area
import com.visorcraft.sugar1toolbox.ui.areaRows
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DisplayFocusTest {

    @Test
    fun homeGridDownFromBottomRowOnTopScreenTargetsLowerScreen() {
        val rows = areaRows()
        for (area in rows.last()) {
            assertEquals(
                1,
                crossDisplayTargetForHomeGrid(0, rows, area, VerticalNavDirection.DOWN),
            )
        }
    }

    @Test
    fun homeGridDownFromTopRowOnTopScreenStaysInGrid() {
        val rows = areaRows()
        for (area in rows.first()) {
            assertNull(
                crossDisplayTargetForHomeGrid(0, rows, area, VerticalNavDirection.DOWN),
            )
        }
    }

    @Test
    fun homeGridUpFromTopRowOnLowerScreenTargetsTopScreen() {
        val rows = areaRows()
        for (area in rows.first()) {
            assertEquals(
                0,
                crossDisplayTargetForHomeGrid(1, rows, area, VerticalNavDirection.UP),
            )
        }
    }

    @Test
    fun homeGridUpOnTopScreenAndDownOnLowerScreenStayInGrid() {
        val rows = areaRows()
        for (area in Area.entries) {
            assertNull(crossDisplayTargetForHomeGrid(0, rows, area, VerticalNavDirection.UP))
            assertNull(crossDisplayTargetForHomeGrid(1, rows, area, VerticalNavDirection.DOWN))
        }
    }

    @Test
    fun edgeFallbackMapsOnlyPhysicalBoundaryDirections() {
        assertEquals(1, crossDisplayTargetForEdge(0, VerticalNavDirection.DOWN))
        assertEquals(0, crossDisplayTargetForEdge(1, VerticalNavDirection.UP))
        assertNull(crossDisplayTargetForEdge(0, VerticalNavDirection.UP))
        assertNull(crossDisplayTargetForEdge(1, VerticalNavDirection.DOWN))
        assertNull(crossDisplayTargetForEdge(2, VerticalNavDirection.DOWN))
    }

    @Test
    fun parseFocusDisplayArgAcceptsOnlyZeroAndOne() {
        assertEquals(0, parseFocusDisplayArg("0"))
        assertEquals(1, parseFocusDisplayArg("1"))
        assertNull(parseFocusDisplayArg(null))
        assertNull(parseFocusDisplayArg(""))
        assertNull(parseFocusDisplayArg("2"))
        assertNull(parseFocusDisplayArg("-1"))
        assertNull(parseFocusDisplayArg("01"))
    }

    @Test
    fun authAllowsSelfAndPinnedGhostGalleonOnly() {
        val self = "com.visorcraft.sugar1toolbox"
        assertTrue(DisplayFocusAuth.isCallerAuthorized(self, self) { _, _ -> false })
        assertTrue(
            DisplayFocusAuth.isCallerAuthorized(
                DisplayFocusAuth.GHOST_GALLEON_PACKAGE,
                self,
            ) { pkg, hex ->
                pkg == DisplayFocusAuth.GHOST_GALLEON_PACKAGE &&
                    hex == DisplayFocusAuth.GHOST_GALLEON_CERT_SHA256
            },
        )
        assertFalse(
            DisplayFocusAuth.isCallerAuthorized(
                DisplayFocusAuth.GHOST_GALLEON_PACKAGE,
                self,
            ) { _, _ -> false },
        )
        assertFalse(
            DisplayFocusAuth.isCallerAuthorized("com.example.untrusted", self) { _, _ -> true },
        )
        assertFalse(DisplayFocusAuth.isCallerAuthorized(null, self) { _, _ -> true })
    }

    @Test
    fun hexToBytesDecodesSha256Cert() {
        val bytes = DisplayFocusAuth.hexToBytes(DisplayFocusAuth.GHOST_GALLEON_CERT_SHA256)
        assertEquals(32, bytes.size)
        assertEquals(0x80.toByte(), bytes[0])
        assertEquals(0x22.toByte(), bytes[31])
    }
}
