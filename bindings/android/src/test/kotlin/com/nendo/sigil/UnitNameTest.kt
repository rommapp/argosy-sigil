// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertArrayEquals
import org.junit.BeforeClass
import org.junit.Test
import java.io.File
import java.nio.file.Files

/**
 * The name a unit was stored under reaches restore through JNI as a hint: a 32 KiB N64 SRAM unit
 * named .sra, RomM's version tag in it, is in the emulators' word-swapped order, and with no name
 * it is in bus order. Skips without the host library, as [FileAccessTest] does.
 */
class UnitNameTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() = FileAccessTest.hostLibrary()
    }

    private val game = SigilResult.persisted("n64", "NTEA", "NTEA", 0)
    private val sram = ByteArray(0x8000) { (it * 5 + 1).toByte() }

    @Test
    fun theStoredNameSaysA32KiBUnitIsWordSwapped() {
        val root = Files.createTempDirectory("sigil-n64").toFile()
        Sigil.restore(sram, game, "mupen64plus_next", "1080.z64", root.path, overwriteLocal = true,
            unitName = "1080 [2026-12-16_10-00-00-123].sra")
        val srm = File(root, "1080.srm").readBytes()
        assertArrayEquals(sram, srm.copyOfRange(0x20800, 0x28800))
    }

    @Test
    fun withoutTheNameA32KiBUnitIsInBusOrder() {
        val root = Files.createTempDirectory("sigil-n64").toFile()
        Sigil.restore(sram, game, "mupen64plus_next", "1080.z64", root.path, overwriteLocal = true)
        val swapped = ByteArray(sram.size) { sram[it - it % 4 + 3 - it % 4] }
        val srm = File(root, "1080.srm").readBytes()
        assertArrayEquals(swapped, srm.copyOfRange(0x20800, 0x28800))
    }
}
