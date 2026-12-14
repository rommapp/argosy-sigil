// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import java.io.File
import java.nio.file.Files
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
import org.junit.BeforeClass
import org.junit.Test

/**
 * [Sigil.collectTo] and [Sigil.restoreFrom]: a unit kept in a file, and members moved through
 * [SigilStreamFileAccess] in pieces. The save folders are generated on each read, so a test never
 * holds more of one than the piece sigil asks for.
 */
class StreamingTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() {
            val loaded = try {
                System.loadLibrary("sigil-jni")
                true
            } catch (e: UnsatisfiedLinkError) {
                false
            }
            if (!loaded && System.getProperty("sigil.requireHostJni") == "true") {
                fail("no host build of libsigil-jni on java.library.path")
            }
            assumeTrue("no host build of libsigil-jni on java.library.path", loaded)
        }

        private const val FOLDER = "PSP/SAVEDATA/ULUS10064DATA00"
        private const val MIB = 1L shl 20
        private const val HEADROOM_BYTES = 48L shl 20
        private const val SMALL_COUNT = 3
        private const val SMALL_BYTES = 3 * MIB + 17

        private val game = SigilResult.persisted("psp", "ULUS10064", "ULUS10064", 0)

        private fun byteAt(index: Int, position: Long): Byte = (position + 7 * index + (position shr 9)).toByte()

        private fun member(index: Int, bytes: Long) = ByteArray(bytes.toInt()) { byteAt(index, it.toLong()) }
    }

    /** Member [index] of a generated folder, made as it is read. */
    private class GeneratedReadable(private val index: Int, override val size: Long) : SigilReadable {
        override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int {
            if (position >= size) return -1
            val n = minOf(length.toLong(), size - position).toInt()
            for (i in 0 until n) buffer[offset + i] = byteAt(index, position + i)
            return n
        }

        override fun close() {}
    }

    /**
     * A PSP save folder of [count] generated files of [bytes] each. It records every whole-file
     * read, which a collect through [open] never makes.
     */
    private class GeneratedFolder(count: Int, private val bytes: Long) : SigilStreamFileAccess {
        val names = (0 until count).map { "PART$it.BIN" }
        val wholeReads = ArrayList<String>()

        private fun index(path: String) = names.indexOf(path.removePrefix("$FOLDER/"))

        override fun list(root: String, path: String): List<SigilFileEntry>? = when (path) {
            "" -> listOf(SigilFileEntry("PSP", true))
            "PSP" -> listOf(SigilFileEntry("SAVEDATA", true))
            "PSP/SAVEDATA" -> listOf(SigilFileEntry("ULUS10064DATA00", true))
            FOLDER -> names.map { SigilFileEntry(it, false) }
            else -> null
        }

        override fun read(root: String, path: String): ByteArray? {
            wholeReads.add(path)
            val i = index(path).takeIf { it >= 0 } ?: return null
            return member(i, bytes)
        }

        override fun open(root: String, path: String): SigilReadable? {
            val i = index(path).takeIf { it >= 0 } ?: return null
            return GeneratedReadable(i, bytes)
        }

        override fun write(root: String, path: String, data: ByteArray): Boolean = false

        override fun writeFrom(root: String, path: String, source: SigilReadable): Boolean = false

        override fun remove(root: String, path: String): Boolean = false
    }

    /** [SigilFileAccess] alone over a generated folder: whole-file reads, no streams. */
    private class PlainFolder(inner: GeneratedFolder) : SigilFileAccess by inner

    /** Files in memory under one root. Records whole-file reads and writes, and streamed writes. */
    private open class MemoryAccess : SigilFileAccess {
        val files = HashMap<String, ByteArray>()
        val wholeReads = ArrayList<String>()
        val wholeWrites = ArrayList<String>()

        override fun list(root: String, path: String): List<SigilFileEntry>? {
            val prefix = if (path.isEmpty()) "" else "$path/"
            val entries = files.keys.filter { it.startsWith(prefix) }.map { it.removePrefix(prefix) }
            if (entries.isEmpty() && path.isNotEmpty()) return null
            return entries.map { rest ->
                val slash = rest.indexOf('/')
                if (slash < 0) SigilFileEntry(rest, false) else SigilFileEntry(rest.substring(0, slash), true)
            }.distinct()
        }

        override fun read(root: String, path: String): ByteArray? {
            wholeReads.add(path)
            return files[path]
        }

        override fun write(root: String, path: String, data: ByteArray): Boolean {
            wholeWrites.add(path)
            files[path] = data
            return true
        }

        override fun remove(root: String, path: String): Boolean = files.remove(path) != null || path.endsWith("/")
    }

    private class MemoryStreamAccess : MemoryAccess(), SigilStreamFileAccess {
        val streamedWrites = ArrayList<String>()

        override fun open(root: String, path: String): SigilReadable? {
            val data = files[path] ?: return null
            return object : SigilReadable {
                override val size: Long = data.size.toLong()

                override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int {
                    if (position >= size) return -1
                    val n = minOf(length.toLong(), size - position).toInt()
                    data.copyInto(buffer, offset, position.toInt(), position.toInt() + n)
                    return n
                }

                override fun close() {}
            }
        }

        override fun writeFrom(root: String, path: String, source: SigilReadable): Boolean {
            streamedWrites.add(path)
            val out = ByteArray(source.size.toInt())
            var position = 0
            while (position < out.size) {
                val n = source.read(position.toLong(), out, position, minOf(out.size - position, 65_536))
                if (n <= 0) return false
                position += n
            }
            files[path] = out
            return true
        }
    }

    private fun unitFile(): File = Files.createTempFile("sigil-unit", ".zip").toFile().apply { deleteOnExit() }

    private fun collectTo(into: File?, access: SigilFileAccess) =
        Sigil.collectTo(into, game, "ppsspp", "game.iso", "mem:/stick", fileAccess = access)

    private fun assertHoldsTheGeneratedFolder(files: Map<String, ByteArray>, count: Int, bytes: Long) {
        for (i in 0 until count) {
            val written = files["$FOLDER/PART$i.BIN"]
            assertNotNull("restore wrote no PART$i.BIN", written)
            assertArrayEquals("PART$i.BIN", member(i, bytes), written)
        }
    }

    @Test
    fun aUnitLargerThanTheFreeHeapCollectsToAFile() {
        val count = 24
        val bytes = 4 * MIB
        val folder = GeneratedFolder(count, bytes)
        val into = unitFile()
        val runtime = Runtime.getRuntime()
        val ballast = ArrayList<ByteArray>()
        while (runtime.maxMemory() - (runtime.totalMemory() - runtime.freeMemory()) > HEADROOM_BYTES) {
            ballast.add(ByteArray(MIB.toInt()))
        }
        val result = try {
            collectTo(into, folder)
        } finally {
            ballast.clear()
        }
        assertNull(result.data)
        assertTrue("the unit is empty", result.unitSize > 0)
        assertTrue("the unit's members aren't deflated", result.unitSize < count * bytes)
        assertEquals(result.unitSize, into.length())
        assertEquals(emptyList<String>(), folder.wholeReads)
        val hashed = collectTo(null, folder)
        assertEquals(result.contentHash, hashed.contentHash)
        assertEquals(result.identityHash, hashed.identityHash)
    }

    @Test
    fun aUnitCollectedToAFileIsTheUnitCollectReturns() {
        val streamed = GeneratedFolder(SMALL_COUNT, SMALL_BYTES)
        val whole = Sigil.collect(game, "ppsspp", "game.iso", "mem:/stick", fileAccess = PlainFolder(streamed)).data
        assertNotNull(whole)
        val readsBefore = streamed.wholeReads.toList()
        val into = unitFile()
        val result = collectTo(into, streamed)
        assertArrayEquals(whole, into.readBytes())
        assertEquals(whole!!.size.toLong(), result.unitSize)
        assertEquals("collectTo read a member whole", readsBefore, streamed.wholeReads)
    }

    @Test
    fun aCollectWithNoFileHashesAlone() {
        val folder = GeneratedFolder(SMALL_COUNT, SMALL_BYTES)
        val collected = Sigil.collect(game, "ppsspp", "game.iso", "mem:/stick", fileAccess = folder)
        val hashed = collectTo(null, folder)
        assertNull(hashed.data)
        assertTrue("hash-only size isn't the members stored", hashed.unitSize >= SMALL_COUNT * SMALL_BYTES)
        assertEquals(collected.contentHash, hashed.contentHash)
        assertEquals(collected.identityHash, hashed.identityHash)
        assertEquals(collected.changed, hashed.changed)
    }

    @Test
    fun aRestoreFromAFileStreamsEveryMember() {
        val into = unitFile()
        collectTo(into, GeneratedFolder(SMALL_COUNT, SMALL_BYTES))
        val target = MemoryStreamAccess()
        Sigil.restoreFrom(into, game, "ppsspp", "game.iso", "mem:/target", fileAccess = target)
        assertHoldsTheGeneratedFolder(target.files, SMALL_COUNT, SMALL_BYTES)
        assertEquals(emptyList<String>(), target.wholeReads)
        assertEquals(emptyList<String>(), target.wholeWrites)
        assertEquals((0 until SMALL_COUNT).map { "$FOLDER/PART$it.BIN" }, target.streamedWrites.sorted())

        val back = collectTo(null, target)
        val source = collectTo(null, GeneratedFolder(SMALL_COUNT, SMALL_BYTES))
        assertEquals(source.identityHash, back.identityHash)
    }

    @Test
    fun anAccessWithoutStreamsCollectsAndRestoresThroughFiles() {
        val into = unitFile()
        val plain = PlainFolder(GeneratedFolder(SMALL_COUNT, SMALL_BYTES))
        collectTo(into, plain)
        val streamedInto = unitFile()
        collectTo(streamedInto, GeneratedFolder(SMALL_COUNT, SMALL_BYTES))
        assertArrayEquals(streamedInto.readBytes(), into.readBytes())

        val target = MemoryAccess()
        Sigil.restoreFrom(into, game, "ppsspp", "game.iso", "mem:/target", fileAccess = target)
        assertHoldsTheGeneratedFolder(target.files, SMALL_COUNT, SMALL_BYTES)
        assertTrue(target.wholeWrites.isNotEmpty())
    }

    @Test
    fun aStreamThatFailsIsAnIoErrorAndTheUnitFileIsGone() {
        val broken = object : SigilStreamFileAccess by GeneratedFolder(SMALL_COUNT, SMALL_BYTES) {
            override fun open(root: String, path: String): SigilReadable? = object : SigilReadable {
                override val size: Long = SMALL_BYTES

                override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int =
                    throw java.io.IOException("the card was pulled")

                override fun close() {}
            }
        }
        val into = unitFile()
        try {
            collectTo(into, broken)
            fail("expected SigilException.IO")
        } catch (e: SigilException) {
            assertEquals(SigilException.IO, e.code)
        }
        assertFalse(into.exists())
    }

    @Test
    fun aMissingUnitFileIsAnIoError() {
        val missing = File(unitFile().path + ".missing")
        try {
            Sigil.restoreFrom(missing, game, "ppsspp", "game.iso", "mem:/target", fileAccess = MemoryStreamAccess())
            fail("expected SigilException.IO")
        } catch (e: SigilException) {
            assertEquals(SigilException.IO, e.code)
        }
    }
}
