// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.fail
import org.junit.BeforeClass
import org.junit.Test
import java.io.File
import java.nio.file.Files

/**
 * The name a unit was stored under reaches restore through JNI: a 32 KiB N64 unit is SRAM when its
 * name ends in .sra, RomM's version tag in it, and is refused without a name, as SRAM and a
 * controller pak are the same size. Skips without the host library, as [FileAccessTest] does.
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
    fun theStoredNameSaysA32KiBUnitIsSram() {
        val root = Files.createTempDirectory("sigil-n64").toFile()
        Sigil.restore(sram, game, "mupen64plus_next", "1080.z64", root.path, overwriteLocal = true,
            unitName = "1080 [2026-12-16_10-00-00-123].sra")
        val srm = File(root, "1080.srm").readBytes()
        assertArrayEquals(sram, srm.copyOfRange(0x20800, 0x28800))
    }

    @Test
    fun withoutTheNameA32KiBUnitIsRefused() {
        val root = Files.createTempDirectory("sigil-n64").toFile()
        try {
            Sigil.restore(sram, game, "mupen64plus_next", "1080.z64", root.path, overwriteLocal = true)
            fail("a 32 KiB unit with no name was taken")
        } catch (e: SigilException) {
            assertEquals(SigilException.UNSUPPORTED_FORMAT, e.code)
            assertFalse(File(root, "1080.srm").exists())
        }
    }
}
