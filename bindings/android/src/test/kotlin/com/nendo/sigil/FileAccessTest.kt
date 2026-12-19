// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
import org.junit.BeforeClass
import org.junit.Test

/**
 * Collect and restore through a caller's [SigilFileAccess]. The roots are names no file system
 * holds, so a call that reached for java.io.File or fopen would find nothing.
 *
 * The tests need the host build of libsigil-jni (docs/building.md, "Bindings"). Without it they
 * skip, so an app that includes this module runs its own tests unaffected; sigil's own harness
 * sets `sigil.requireHostJni` so a missing library fails there instead.
 */
class FileAccessTest {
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
    }

    /** Files in memory under one root, keyed by root-relative path; records every path it is handed. */
    private class MemoryAccess(val files: MutableMap<String, ByteArray> = HashMap()) : SigilFileAccess {
        val paths = ArrayList<String>()
        var unreadable: String? = null
        var listFails = false

        override fun list(root: String, path: String): List<SigilFileEntry>? {
            paths.add(path)
            if (listFails) throw java.io.IOException("listing refused")
            val prefix = if (path.isEmpty()) "" else "$path/"
            val entries = files.keys.filter { it.startsWith(prefix) }.map { it.removePrefix(prefix) }
            if (entries.isEmpty() && path.isNotEmpty()) return null
            return entries.map { rest ->
                val slash = rest.indexOf('/')
                if (slash < 0) SigilFileEntry(rest, false) else SigilFileEntry(rest.substring(0, slash), true)
            }.distinct()
        }

        override fun read(root: String, path: String): ByteArray? {
            paths.add(path)
            return if (path == unreadable) null else files[path]
        }

        override fun write(root: String, path: String, data: ByteArray): Boolean {
            paths.add(path)
            files[path] = data
            return true
        }

        override fun remove(root: String, path: String): Boolean {
            paths.add(path)
            return files.remove(path) != null || path.endsWith("/")
        }
    }

    private val cross = SigilResult.persisted("psx", "SLUS-01041", "SLUS-01041", 0)

    /** A raw PS1 card holding each (directory name, block count) in order. */
    private fun ps1Card(vararg saves: Pair<String, Int>): ByteArray {
        val card = ByteArray(128 * 1024)
        card[0] = 'M'.code.toByte()
        card[1] = 'C'.code.toByte()
        for (frame in 1 until 16) {
            card[frame * 128] = 0xA0.toByte()
            card[frame * 128 + 8] = 0xFF.toByte()
            card[frame * 128 + 9] = 0xFF.toByte()
        }
        var block = 1
        for ((name, blocks) in saves) {
            for (i in 0 until blocks) {
                val frame = (block + i) * 128
                val state = if (i == 0) 0x51 else if (i == blocks - 1) 0x53 else 0x52
                val link = if (i == blocks - 1) 0xFFFF else block + i
                val size = if (i == 0) blocks * 8192 else 0
                for (k in 0 until 4) card[frame + k] = (state shr (8 * k)).toByte()
                for (k in 0 until 4) card[frame + 4 + k] = (size shr (8 * k)).toByte()
                card[frame + 8] = link.toByte()
                card[frame + 9] = (link shr 8).toByte()
                if (i == 0) name.toByteArray(Charsets.US_ASCII).copyInto(card, frame + 10)
            }
            block += blocks
        }
        return card
    }

    private fun source() = MemoryAccess(
        hashMapOf("Chrono Cross.srm" to ps1Card("BASLUSP01041CROSS" to 2, "BASCUS-94426SLOTS" to 1))
    )

    @Test
    fun collectAndRestoreGoThroughTheCallersAccess() {
        val from = source()
        val unit = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = from)
        val data = unit.data
        assertNotNull("collect found no saves through the caller's access", data)

        val to = MemoryAccess()
        val json = """{"h":true,"v":1}""".toByteArray()
        val marker = json + byteArrayOf(json.size.toByte(), 0, 0, 0) + "ARGOSY".toByteArray() + byteArrayOf(1, 0)
        val restored = Sigil.restore(data!! + marker, cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/target", fileAccess = to)
        assertTrue("restore didn't report Argosy's hardcore marker", restored.hardcoreMarker)
        val written = to.files["Chrono Cross.srm"]
        assertNotNull("restore wrote nothing through the caller's access", written)

        val back = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/target", fileAccess = to)
        assertEquals(unit.identityHash, back.identityHash)
        assertArrayEquals(data, back.data)

        val card = Sigil.listCard("mem:/target/Chrono Cross.srm", to)
        assertEquals(listOf("BASLUSP01041CROSS"), card.entries.map { it.name })

        for (path in from.paths + to.paths) {
            assertFalse("absolute path $path", path.startsWith("/"))
            assertFalse("path $path leaves the root", path.split('/').contains(".."))
        }
    }

    @Test
    fun companionSavesTravelInTheGamesUnit() {
        val from = source()
        val alone = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = from)
        assertEquals(listOf("SCUS-94426" to 1), alone.otherIds.map { it.id to it.saves })
        val carrying = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source",
            companions = listOf(SigilCompanion(listOf("SCUS-94426"))), fileAccess = from)
        assertEquals(alone.identityHash, carrying.identityHash)
        assertTrue("the accepted id was still named", carrying.otherIds.isEmpty())

        val to = MemoryAccess()
        val restored = Sigil.restore(carrying.data!!, cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/target",
            fileAccess = to)
        assertEquals("", restored.artifact)
        assertEquals(carrying.contentHash, restored.contentHash)
        val card = Sigil.listCard("mem:/target/Chrono Cross.srm", to)
        assertEquals(listOf("BASLUSP01041CROSS", "BASCUS-94426SLOTS"), card.entries.map { it.name })
    }

    @Test
    fun aListedFileThatWontReadIsAnIoError() {
        val from = source()
        from.unreadable = "Chrono Cross.srm"
        expectIo { Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = from) }
    }

    @Test
    fun aListingThatFailsIsAnIoError() {
        val from = source()
        from.listFails = true
        expectIo { Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = from) }
    }

    @Test
    fun aWriteThatFailsIsAnIoError() {
        val unit = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = source()).data!!
        val refusing = object : SigilFileAccess by MemoryAccess() {
            override fun write(root: String, path: String, data: ByteArray): Boolean = false
        }
        expectIo { Sigil.restore(unit, cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/target", fileAccess = refusing) }
    }

    @Test
    fun posixAccessRestoresThroughTheCSaveFolder() {
        // The C save folder refuses a card that is a link out of the root; PosixFileAccess's own write replaces the link.
        val unit = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = source()).data!!
        val root = java.nio.file.Files.createTempDirectory("sigil-root").toFile()
        val outside = java.nio.file.Files.createTempDirectory("sigil-outside").toFile()
        val elsewhere = java.io.File(outside, "card.srm").apply { writeBytes(ps1Card()) }
        java.nio.file.Files.createSymbolicLink(java.io.File(root, "Chrono Cross.srm").toPath(), elsewhere.toPath())
        expectIo { Sigil.restore(unit, cross, "pcsx_rearmed", "Chrono Cross.cue", root.path) }
        assertArrayEquals(ps1Card(), elsewhere.readBytes())

        val delegating = object : SigilFileAccess by PosixFileAccess {}
        Sigil.restore(unit, cross, "pcsx_rearmed", "Chrono Cross.cue", root.path, fileAccess = delegating)
        assertFalse(java.nio.file.Files.isSymbolicLink(java.io.File(root, "Chrono Cross.srm").toPath()))

        java.io.File(root, "Chrono Cross.srm").delete()
        Sigil.restore(unit, cross, "pcsx_rearmed", "Chrono Cross.cue", root.path)
        val back = Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", root.path)
        assertEquals(Sigil.collect(cross, "pcsx_rearmed", "Chrono Cross.cue", "mem:/source", fileAccess = source()).identityHash,
            back.identityHash)
    }

    /** A [MemoryAccess] that renames, and refuses writes under [refused]. */
    private class RenamingAccess(val memory: MemoryAccess, var refused: String? = null) :
        SigilRenameFileAccess, SigilFileAccess by memory {
        var renames = 0

        override fun write(root: String, path: String, data: ByteArray): Boolean =
            refused?.let { path.startsWith(it) } != true && memory.write(root, path, data)

        override fun rename(root: String, from: String, to: String): Boolean {
            renames++
            memory.files[to] = memory.files.remove(from) ?: return false
            return true
        }
    }

    private val outrun = SigilResult.persisted("psp", "ULUS10064", "ULUS10064", 0)

    private fun pspStick(text: String) = MemoryAccess(
        hashMapOf(
            "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN" to text.toByteArray(),
            "PSP/SAVEDATA/ULUS10064SETTINGS/DATA.BIN" to text.toByteArray()
        )
    )

    @Test
    fun aRestoreThroughARenamingAccessChangesNoFileWhenOneWriteFails() {
        val unit = Sigil.collect(outrun, "ppsspp", "game.iso", "mem:/source", fileAccess = pspStick("new")).data!!
        val target = pspStick("old")
        val access = RenamingAccess(target, refused = "PSP/SAVEDATA/ULUS10064SETTINGS/")
        val local = Sigil.collect(outrun, "ppsspp", "game.iso", "mem:/target", fileAccess = access)
        val failed = try {
            Sigil.restore(unit, outrun, "ppsspp", "game.iso", "mem:/target", state = local.state, fileAccess = access)
            null
        } catch (e: SigilException) {
            e
        }
        assertEquals(SigilException.IO, failed?.code)
        assertEquals("PSP/SAVEDATA/ULUS10064SETTINGS/DATA.BIN", failed?.problem)
        assertNotNull("the failed restore gave no state", failed?.state)
        assertEquals("old", String(target.files["PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN"]!!))
        assertEquals(0, access.renames)
        assertTrue("a temporary file stayed", target.files.keys.none { it.contains("/.sigil-") })

        access.refused = null
        Sigil.restore(unit, outrun, "ppsspp", "game.iso", "mem:/target", state = failed!!.state, fileAccess = access)
        assertEquals("new", String(target.files["PSP/SAVEDATA/ULUS10064SETTINGS/DATA.BIN"]!!))
        assertEquals(2, access.renames)
    }

    private val kart = SigilResult.persisted("3ds", "0004000000030800", "00040000/00030800", 0)
    private val kartData = "sdmc/Nintendo 3DS/${"0".repeat(32)}/${"0".repeat(32)}/title/00040000/00030800/data/00000001"

    /** A [MemoryAccess] with empty folders, which [made] adds to. */
    private class FolderAccess(val memory: MemoryAccess, val made: MutableSet<String>) :
        SigilFolderFileAccess, SigilFileAccess by memory {
        override fun list(root: String, path: String): List<SigilFileEntry>? {
            if (path in made) return emptyList()
            val children = made.filter { it.substringBeforeLast('/') == path }
                .map { SigilFileEntry(it.substringAfterLast('/'), true) }
            return memory.list(root, path)?.plus(children)
        }

        override fun makeFolder(root: String, path: String): Boolean = made.add(path)
    }

    private fun kartAccess(vararg folders: String) = FolderAccess(
        MemoryAccess(hashMapOf("$kartData/system1.dat" to "one".toByteArray())),
        folders.map { "$kartData/$it" }.toMutableSet()
    )

    @Test
    fun emptyFoldersTravelThroughAnAccessThatMakesThem() {
        val from = kartAccess("replay", "replay_")
        assertTrue(Sigil.listSaveRoot("mem:/source", "azahar", from).contains("$kartData/replay/"))
        val unit = Sigil.collect(kart, "azahar", "game.3ds", "mem:/source", fileAccess = from)

        val lost = kartAccess()
        Sigil.restore(unit.data!!, kart, "azahar", "game.3ds", "mem:/target", fileAccess = lost)
        assertEquals(setOf("$kartData/replay", "$kartData/replay_"), lost.made)

        val plain = MemoryAccess()
        Sigil.restore(unit.data!!, kart, "azahar", "game.3ds", "mem:/plain", fileAccess = plain)
        assertEquals(setOf("$kartData/system1.dat"), plain.files.keys)
    }

    @Test
    fun emptyFoldersTravelThroughTheRealFolderAccess() {
        val source = java.nio.file.Files.createTempDirectory("sigil-kart").toFile()
        val target = java.nio.file.Files.createTempDirectory("sigil-kart").toFile()
        try {
            java.io.File(source, "$kartData/replay").mkdirs()
            java.io.File(source, "$kartData/system1.dat").writeText("one")
            val unit = Sigil.collect(kart, "azahar", "game.3ds", source.path).data!!
            Sigil.restore(unit, kart, "azahar", "game.3ds", target.path)
            assertTrue(java.io.File(target, "$kartData/replay").isDirectory)
        } finally {
            source.deleteRecursively()
            target.deleteRecursively()
        }
    }

    @Test
    fun theListingLeavesOutSigilsTemporaryFiles() {
        val stick = pspStick("data")
        stick.files["PSP/SAVEDATA/ULUS10064DATA00/.sigil-0badf00d.tmp"] = "half a write".toByteArray()
        stick.files["PSP/SAVEDATA/ULUS10064DATA00/sigil-kept.tmp"] = "a name sigil doesn't write".toByteArray()
        val listed = Sigil.listSaveRoot("mem:/stick", "ppsspp", stick)
        assertFalse(listed.any { it.endsWith(".sigil-0badf00d.tmp") })
        assertTrue(listed.contains("PSP/SAVEDATA/ULUS10064DATA00/sigil-kept.tmp"))
    }

    private fun expectIo(call: () -> Unit) {
        try {
            call()
            fail("expected SigilException.IO")
        } catch (e: SigilException) {
            assertEquals(SigilException.IO, e.code)
        }
    }
}
