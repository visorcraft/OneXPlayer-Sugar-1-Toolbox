package com.visorcraft.sugar1toolbox.launch

import java.io.File
import java.io.IOException
import java.util.Base64

class LaunchStore(private val file: File) {

    fun load(): List<LaunchEntry> = try {
        if (!file.exists()) {
            emptyList()
        } else {
            file.readLines().map { line -> parseEntry(line) }
        }
    } catch (_: Exception) {
        emptyList()
    }

    fun save(entries: List<LaunchEntry>) {
        val temporary = File(file.path + ".tmp")
        try {
            temporary.writeText(entries.joinToString(separator = "\n", postfix = "\n") { entry ->
                listOf(
                    entry.packageName,
                    entry.activityName.orEmpty(),
                    encodeLabel(entry.label),
                    entry.displayId.toString(),
                ).joinToString("\t")
            })
            if (!temporary.renameTo(file)) {
                throw IOException("could not replace ${file.path}")
            }
        } finally {
            if (temporary.exists()) temporary.delete()
        }
    }

    fun upsert(entry: LaunchEntry): List<LaunchEntry> {
        val entries = load().toMutableList()
        if (entry.displayId !in 0..1) return entries

        val index = entries.indexOfFirst { it.packageName == entry.packageName }
        if (index < 0) {
            entries.add(entry)
        } else {
            entries[index] = entry
        }
        save(entries)
        return entries
    }

    fun remove(packageName: String): List<LaunchEntry> {
        val entries = load().filterNot { it.packageName == packageName }
        save(entries)
        return entries
    }

    private fun parseEntry(line: String): LaunchEntry {
        val fields = line.split('\t')
        require(fields.size == 4)
        require(fields[0].isNotEmpty())
        val displayId = fields[3].toInt()
        require(displayId in 0..1)
        return LaunchEntry(
            packageName = fields[0],
            activityName = fields[1].ifEmpty { null },
            label = decodeLabel(fields[2]),
            displayId = displayId,
        )
    }

    private fun encodeLabel(label: String): String =
        Base64.getUrlEncoder().withoutPadding().encodeToString(label.toByteArray(Charsets.UTF_8))

    private fun decodeLabel(label: String): String =
        String(Base64.getUrlDecoder().decode(label), Charsets.UTF_8)
}
