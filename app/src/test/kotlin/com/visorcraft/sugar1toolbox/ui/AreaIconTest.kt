package com.visorcraft.sugar1toolbox.ui

import java.io.File
import javax.xml.parsers.DocumentBuilderFactory
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.w3c.dom.Document
import org.w3c.dom.Element

class AreaIconTest {
    private val iconNames = listOf(
        "fan",
        "power",
        "performance",
        "light",
        "display",
        "gamepad",
        "mapping",
        "overlay",
    )

    @Test
    fun allAreaIconsAreVectorsWith24UnitViewports() {
        for (name in iconNames) {
            val document = readIcon(name)
            val root = document.documentElement

            assertEquals(name, "vector", root.tagName)
            assertEquals(name, "24", root.getAttribute("android:viewportWidth"))
            assertEquals(name, "24", root.getAttribute("android:viewportHeight"))
        }
    }

    @Test
    fun allAreaIconColoursUseTheSharedPalette() {
        val sharedColours = setOf("#FFFFFF", "#5A3418")
        // The Display tile depicts the white OneXPlayer Sugar 1 silhouette
        // (wide top screen over compact lower screen + white controller wings).
        val displayColours = setOf(
            "#FFFFFF", "#E2E8F0", "#94A3B8", "#475569",
            "#334155", "#1E293B", "#141C28", "#223044", "#38BDF8",
        )

        for (name in iconNames) {
            val allowedColours = if (name == "display") displayColours else sharedColours
            for (element in readIcon(name).elements()) {
                val attributes = element.attributes
                for (index in 0 until attributes.length) {
                    val attribute = attributes.item(index)
                    if (attribute.nodeName.substringAfter(':').endsWith("color", ignoreCase = true)) {
                        assertTrue(
                            "ic_area_$name.xml has a disallowed colour: ${attribute.nodeValue}",
                            attribute.nodeValue in allowedColours,
                        )
                    }
                }
            }
        }
    }

    @Test
    fun allAreaIconsAreSelfContained() {
        for (name in iconNames) {
            val document = readIcon(name)
            for (element in document.elements()) {
                assertFalse(
                    "ic_area_$name.xml contains a bitmap",
                    element.tagName.substringAfter(':') == "bitmap",
                )
                val attributes = element.attributes
                for (index in 0 until attributes.length) {
                    val value = attributes.item(index).nodeValue
                    assertFalse("ic_area_$name.xml references a resource: $value", value.startsWith("@"))
                    assertFalse("ic_area_$name.xml references a theme attribute: $value", value.startsWith("?"))
                }
            }
        }
    }

    @Test
    fun allAreaIconsHaveEqual24DpDimensions() {
        for (name in iconNames) {
            val root = readIcon(name).documentElement
            val width = root.getAttribute("android:width")
            val height = root.getAttribute("android:height")

            assertEquals(name, "24dp", width)
            assertEquals(name, width, height)
        }
    }

    private fun readIcon(name: String): Document {
        val file = File("src/main/res/drawable/ic_area_$name.xml")
        assertTrue("Missing area icon: ${file.path}", file.isFile)
        return DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file)
    }

    private fun Document.elements(): List<Element> {
        val descendants = getElementsByTagName("*")
        return listOf(documentElement) + (0 until descendants.length).map { descendants.item(it) as Element }
    }
}
