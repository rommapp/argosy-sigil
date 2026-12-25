// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.BeforeClass
import org.junit.Test

/** A Genesis cart's backup RAM, read through JNI and handed back to Pizza Boy SC's collect. Skips without the host library, as [FileAccessTest] does. */
class GenesisRamTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() = FileAccessTest.hostLibrary()
    }

    @Test
    fun theHeaderRamReachesPizzaBoy() {
        val dir = java.nio.file.Files.createTempDirectory("sigil-genesis").toFile()
        val rom = ByteArray(0x400)
        "SEGA GENESIS    ".toByteArray().copyInto(rom, 0x100)
        byteArrayOf(0x52, 0x41, 0xF8.toByte(), 0x20, 0x00, 0x20, 0x00, 0x01, 0x00, 0x20, 0x3F, 0xFF.toByte())
            .copyInto(rom, 0x1B0)
        val path = java.io.File(dir, "Game.md").apply { writeBytes(rom) }.path
        val read = Sigil.extract(path)!!
        assertEquals(listOf("genesis", 0xF820L, 0x200001L, 0x203FFFL),
            listOf(read.platformSlug, read.genesisRamType, read.genesisRamStart, read.genesisRamEnd))

        val saves = java.io.File(dir, "saves").apply { mkdirs() }
        java.io.File(saves, "Game.sav").writeBytes(ByteArray(0x2000) { 0x42 })
        val game = SigilResult.persisted(
            "genesis", "", "", 0, genesisRamType = 0xF820, genesisRamStart = 0x200001, genesisRamEnd = 0x203FFF
        )
        val unit = Sigil.collect(game, "pizzaboysc_standalone", "Game.md", saves.path)
        assertArrayEquals(ByteArray(0x4000) { if (it % 2 == 0) 0xFF.toByte() else 0x42 }, unit.data)
    }
}
