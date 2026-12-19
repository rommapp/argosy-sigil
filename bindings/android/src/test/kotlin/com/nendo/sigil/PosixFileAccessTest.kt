// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import java.nio.file.Files
import java.nio.file.attribute.PosixFilePermissions
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * [PosixFileAccess.write] and [PosixFileAccess.writeFrom] replace a file whole, through a
 * temporary file renamed over it; [PosixFileAccess.writeAt] writes part of a file that is there,
 * and makes none; [PosixFileAccess.open] reads a file at any position.
 */
class PosixFileAccessTest {
    private fun root() = Files.createTempDirectory("sigil-posix").toFile().apply { deleteOnExit() }

    @Test
    fun aWriteReplacesTheFileAndKeepsItsPermissions() {
        val root = root()
        val card = java.io.File(root, "Chrono Cross.srm")
        card.writeBytes(byteArrayOf(1, 2, 3))
        val mode = PosixFilePermissions.fromString("rw-r-----")
        Files.setPosixFilePermissions(card.toPath(), mode)

        assertTrue(PosixFileAccess.write(root.path, "Chrono Cross.srm", byteArrayOf(4, 5)))
        assertArrayEquals(byteArrayOf(4, 5), card.readBytes())
        assertEquals(mode, Files.getPosixFilePermissions(card.toPath()))
        assertEquals(listOf("Chrono Cross.srm"), root.list()!!.toList())
    }

    @Test
    fun theListingLeavesOutALinkThatLeadsOutsideTheRoot() {
        // PosixFileAccess lists through the C save folder; walking it through list() would follow the link.
        val root = root()
        val outside = root()
        java.io.File(outside, "secret.srm").writeBytes(byteArrayOf(1))
        java.io.File(root, "real").mkdir()
        java.io.File(root, "real/game.srm").writeBytes(byteArrayOf(2))
        Files.createSymbolicLink(java.io.File(root, "fbneo").toPath(), java.io.File(root, "real").toPath())
        Files.createSymbolicLink(java.io.File(root, "escape.srm").toPath(), java.io.File(outside, "secret.srm").toPath())

        assertEquals(listOf("fbneo/game.srm"), Sigil.listSaveRoot(root.path, "fbneo").sorted())
        val walked = Sigil.listSaveRoot(root.path, "fbneo", object : SigilFileAccess by PosixFileAccess {})
        assertEquals(listOf("escape.srm", "fbneo/game.srm"), walked.sorted())
    }

    @Test
    fun aWriteMakesTheFoldersAboveTheFile() {
        val root = root()
        assertTrue(PosixFileAccess.write(root.path, "User/Card A/save.gci", byteArrayOf(7)))
        assertArrayEquals(byteArrayOf(7), java.io.File(root, "User/Card A/save.gci").readBytes())
    }

    @Test
    fun aWriteThatFailsLeavesTheFileAsItWas() {
        val root = root()
        val card = java.io.File(root, "Chrono Cross.srm")
        card.writeBytes(byteArrayOf(1, 2, 3))
        root.setWritable(false)
        try {
            assertFalse(PosixFileAccess.write(root.path, "Chrono Cross.srm", byteArrayOf(4, 5)))
        } finally {
            root.setWritable(true)
        }
        assertArrayEquals(byteArrayOf(1, 2, 3), card.readBytes())
        assertEquals(listOf("Chrono Cross.srm"), root.list()!!.toList())
    }

    @Test
    fun aPartWriteChangesOnlyItsBytesAndGrowsTheFile() {
        val root = root()
        val drive = java.io.File(root, "hdd.img")
        drive.writeBytes(byteArrayOf(0, 1, 2, 3))
        assertTrue(PosixFileAccess.writeAt(root.path, "hdd.img", 2, byteArrayOf(9, 9, 9)))
        assertArrayEquals(byteArrayOf(0, 1, 9, 9, 9), drive.readBytes())
    }

    @Test
    fun aPartWriteNeverMakesAFile() {
        val root = root()
        assertFalse(PosixFileAccess.writeAt(root.path, "hdd.img", 0, byteArrayOf(1)))
        assertEquals(emptyList<String>(), root.list()!!.toList())
    }

    /** [size] bytes, each its position's low byte, handed out at most [step] at a time. */
    private class CountingSource(override val size: Long, private val step: Int) : SigilReadable {
        override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int {
            if (position >= size) return -1
            val n = minOf(length.toLong(), step.toLong(), size - position).toInt()
            for (i in 0 until n) buffer[offset + i] = (position + i).toByte()
            return n
        }

        override fun close() {}
    }

    @Test
    fun aStreamedWriteReplacesTheFileAndKeepsItsPermissions() {
        val root = root()
        val save = java.io.File(root, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN")
        save.parentFile.mkdirs()
        save.writeBytes(byteArrayOf(1, 2, 3))
        val mode = PosixFilePermissions.fromString("rw-r-----")
        Files.setPosixFilePermissions(save.toPath(), mode)

        val size = 3L * (1 shl 20) + 17
        val path = "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN"
        assertTrue(PosixFileAccess.writeFrom(root.path, path, CountingSource(size, 70_000)))
        val written = save.readBytes()
        assertEquals(size, written.size.toLong())
        assertTrue(written.withIndex().all { (i, b) -> b == i.toByte() })
        assertEquals(mode, Files.getPosixFilePermissions(save.toPath()))
        assertEquals(listOf("DATA.BIN"), save.parentFile.list()!!.toList())
    }

    @Test
    fun aStreamedWriteWhoseSourceThrowsLeavesTheFileAsItWas() {
        val root = root()
        val save = java.io.File(root, "DATA.BIN")
        save.writeBytes(byteArrayOf(1, 2, 3))
        val failing = object : SigilReadable {
            override val size: Long = 1L shl 20

            override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int {
                if (position > 0) throw java.io.IOException("the source broke part way")
                buffer[offset] = 9
                return 1
            }

            override fun close() {}
        }
        assertFalse(PosixFileAccess.writeFrom(root.path, "DATA.BIN", failing))
        assertArrayEquals(byteArrayOf(1, 2, 3), save.readBytes())
        assertEquals(listOf("DATA.BIN"), root.list()!!.toList())
    }

    @Test
    fun aStreamedWriteWhoseSourceEndsEarlyLeavesTheFileAsItWas() {
        val root = root()
        val save = java.io.File(root, "DATA.BIN")
        save.writeBytes(byteArrayOf(1, 2, 3))
        val short = object : SigilReadable by CountingSource(10, 4) {
            override val size: Long = 20
        }
        assertFalse(PosixFileAccess.writeFrom(root.path, "DATA.BIN", short))
        assertArrayEquals(byteArrayOf(1, 2, 3), save.readBytes())
        assertEquals(listOf("DATA.BIN"), root.list()!!.toList())
    }

    @Test
    fun anOpenedFileReadsAtAnyPosition() {
        val root = root()
        java.io.File(root, "DATA.BIN").writeBytes(ByteArray(300) { it.toByte() })
        PosixFileAccess.open(root.path, "DATA.BIN")!!.use { file ->
            assertEquals(300L, file.size)
            val buffer = ByteArray(8)
            assertEquals(4, file.read(296, buffer, 2, 6))
            assertArrayEquals(byteArrayOf(0, 0, 40, 41, 42, 43, 0, 0), buffer)
            assertEquals(-1, file.read(300, buffer, 0, 8))
        }
        assertEquals(null, PosixFileAccess.open(root.path, "MISSING.BIN"))
        assertEquals(null, PosixFileAccess.open(root.path, ""))
    }
}
