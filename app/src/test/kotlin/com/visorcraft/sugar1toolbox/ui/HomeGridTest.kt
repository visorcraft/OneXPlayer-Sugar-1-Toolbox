package com.visorcraft.sugar1toolbox.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class HomeGridTest {
    @Test
    fun areaRowsReturnsTheFixedFourColumnTwoRowOrder() {
        assertEquals(
            listOf(
                listOf(Area.FAN, Area.POWER, Area.PERFORMANCE, Area.LIGHT),
                listOf(Area.DISPLAY, Area.GAMEPAD, Area.MAPPING, Area.OVERLAY),
            ),
            areaRows(),
        )
    }

    @Test
    fun areaRowsContainsEveryAreaExactlyOnce() {
        val areas = areaRows().flatten()

        assertEquals(Area.entries.size, areas.size)
        assertEquals(Area.entries.toSet(), areas.toSet())
    }

    @Test
    fun everyAreaHasANonEmptyLabelAndDistinctIcon() {
        assertTrue(Area.entries.all { it.label.isNotBlank() })
        assertEquals(Area.entries.size, Area.entries.map { it.iconRes }.distinct().size)
    }

    /**
     * The bug this pins: the tiles were a quarter of the width square, so on
     * the large screen in landscape two rows of them were taller than the
     * window and the bottom row's labels fell off the screen.
     */
    @Test
    fun theWholeGridFitsTheLargeScreenInLandscape() {
        // 2160x1080 at 320 dpi, less the status and navigation bars and the
        // grid's own 24 dp padding: 984 dp wide, 420 dp tall.
        val tile = homeTileSize(widthDp = 984f, heightDp = 420f, rows = 2, columns = 4)

        assertTrue("grid taller than the window", gridHeight(tile) <= 420f)
        assertTrue("grid wider than the window", gridWidth(tile) <= 984f)
        // Height is what binds here, so the tile must shrink below the width
        // it could have had; a tile that is only width-bound is the old bug.
        assertEquals(146f, tile, 0.01f)
    }

    @Test
    fun theGridFitsEveryWindowItIsGiven() {
        val windows = listOf(
            984f to 420f,   // large screen, landscape
            572f to 420f,   // small screen, landscape
            492f to 960f,   // large screen, portrait
            320f to 300f,   // a small window in split screen
        )

        for ((width, height) in windows) {
            val tile = homeTileSize(widthDp = width, heightDp = height, rows = 2, columns = 4)
            assertTrue("$width x $height: grid taller than the window", gridHeight(tile) <= height)
            assertTrue("$width x $height: grid wider than the window", gridWidth(tile) <= width)
        }
    }

    @Test
    fun aTallWindowKeepsTheWidthItHas() {
        // Portrait binds on width, so the tile is a quarter of it and no
        // smaller: shrinking to fit a height that has room to spare would
        // waste the screen.
        assertEquals(111f, homeTileSize(widthDp = 492f, heightDp = 960f, rows = 2, columns = 4), 0.01f)
    }

    @Test
    fun aWindowTooShortForTheLabelsStillGetsAUsableTile() {
        // Nothing can fit here, so the grid overflows on purpose rather than
        // laying out a tile with a zero or negative edge.
        val tile = homeTileSize(widthDp = 984f, heightDp = 100f, rows = 2, columns = 4)

        assertEquals(HOME_TILE_MIN_DP, tile, 0.01f)
        assertTrue(tile > 0f)
    }

    @Test
    fun reservingHandleSpaceStillFitsEveryWindow() {
        val chrome = HOME_LABEL_DP + HOME_HANDLE_DP
        val windows = listOf(
            984f to 420f,   // large screen, landscape
            572f to 420f,   // small screen, landscape
            492f to 960f,   // large screen, portrait
            320f to 300f,   // a small window in split screen
        )

        for ((width, height) in windows) {
            val tile = homeTileSize(
                widthDp = width,
                heightDp = height,
                rows = 2,
                columns = 4,
                labelDp = chrome,
            )
            assertTrue("$width x $height: grid with handle taller than window", 2f * (tile + chrome) + HOME_GAP_DP <= height)
            assertTrue("$width x $height: grid wider than window", gridWidth(tile) <= width)
        }
    }

    @Test
    fun backdropRotationIs45DegreesCounterClockwise() {
        assertEquals(-45f, BACKDROP_EMBLEM_ROTATION_DEG, 0.001f)
    }

    private fun gridHeight(tile: Float) = 2f * (tile + HOME_LABEL_DP) + HOME_GAP_DP
    private fun gridWidth(tile: Float) = 4f * tile + 3f * HOME_GAP_DP
}
