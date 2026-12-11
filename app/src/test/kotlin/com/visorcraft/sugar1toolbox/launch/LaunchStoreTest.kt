package com.visorcraft.sugar1toolbox.launch

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class LaunchStoreTest {

    @Rule
    @JvmField
    val temporaryFolder = TemporaryFolder()

    private lateinit var storeFile: File
    private lateinit var store: LaunchStore

    @Before
    fun setUp() {
        storeFile = File(temporaryFolder.root, "launches.txt")
        store = LaunchStore(storeFile)
    }

    private fun entry(
        packageName: String = "com.example.game",
        activityName: String? = "com.example.game.MainActivity",
        label: String = "Example game",
        displayId: Int = 0,
    ) = LaunchEntry(packageName, activityName, label, displayId)

    @Test
    fun launchEntryHoldsTheAppAndDisplayChoice() {
        val entry = entry(displayId = 1)

        assertEquals("com.example.game", entry.packageName)
        assertEquals("com.example.game.MainActivity", entry.activityName)
        assertEquals("Example game", entry.label)
        assertEquals(1, entry.displayId)
    }

    @Test
    fun anEmptyDirectoryLoadsAnEmptyList() {
        assertEquals(emptyList<LaunchEntry>(), store.load())
    }

    @Test
    fun upsertAppendsANewPackageAndReplacesAnExistingPackageInPlace() {
        val first = entry(packageName = "com.example.first", label = "First")
        val second = entry(packageName = "com.example.second", label = "Second")
        store.upsert(first)
        store.upsert(second)

        val replacement = first.copy(label = "Replacement", displayId = 1)
        val result = store.upsert(replacement)

        assertEquals(listOf(replacement, second), result)
        assertEquals(result, store.load())
    }

    @Test
    fun removeDropsOnlyTheNamedPackageAndPreservesOrder() {
        val first = entry(packageName = "com.example.first")
        val second = entry(packageName = "com.example.second")
        val third = entry(packageName = "com.example.third")
        store.save(listOf(first, second, third))

        val result = store.remove(second.packageName)

        assertEquals(listOf(first, third), result)
        assertEquals(result, store.load())
    }

    @Test
    fun saveAndLoadRoundTripEveryFieldInOrder() {
        val entries = listOf(
            entry(),
            entry(
                packageName = "com.example.other",
                activityName = null,
                label = "Other game",
                displayId = 1,
            ),
        )

        store.save(entries)

        assertEquals(entries, store.load())
    }

    @Test
    fun corruptOrTruncatedFilesLoadAnEmptyList() {
        val badContents = listOf(
            "not a launch entry",
            "com.example.game\tcom.example.game.Main",
            "com.example.game\tcom.example.game.Main\tExample\t",
        )

        for (contents in badContents) {
            storeFile.writeText(contents)
            assertEquals("contents: '$contents'", emptyList<LaunchEntry>(), store.load())
        }
    }

    @Test
    fun upsertRejectsAnUnknownDisplayWithoutChangingTheList() {
        val existing = entry()
        store.save(listOf(existing))

        for (displayId in listOf(-1, 2)) {
            val result = store.upsert(entry(packageName = "com.example.bad", displayId = displayId))
            assertEquals(listOf(existing), result)
            assertEquals(listOf(existing), store.load())
        }
    }
}
