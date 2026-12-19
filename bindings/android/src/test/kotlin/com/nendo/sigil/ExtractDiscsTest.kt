// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertEquals
import org.junit.Assert.fail
import org.junit.BeforeClass
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** A playlist's discs, read through JNI. Skips without the host library, as [FileAccessTest] does. */
class ExtractDiscsTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() = FileAccessTest.hostLibrary()
    }

    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun aPlaylistGivesItsFirstDiscAndEveryDisc() {
        tmp.newFile("Game (Disc 1) [SLUS-20152].iso").writeBytes(ByteArray(4096))
        tmp.newFile("Game (Disc 2) [SLUS-20153].iso").writeBytes(ByteArray(4096))
        val playlist = tmp.newFile("Game.m3u")
        playlist.writeText("Game (Disc 1) [SLUS-20152].iso\nGame (Disc 2) [SLUS-20153].iso\nGame (Disc 3).iso\n")

        assertEquals("SLUS-20152", Sigil.extractOrThrow(playlist.path, "ps2").titleId)
        val discs = Sigil.extractDiscs(playlist.path, "ps2")
        assertEquals(listOf("SLUS-20152", "SLUS-20153", ""), discs.map { it.titleId })
        assertEquals(listOf("ps2", "ps2", "auto"), discs.map { it.platformSlug })

        playlist.writeText("Game (Disc 3).iso\n")
        try {
            Sigil.extractDiscs(playlist.path, "ps2")
            fail("a missing first disc gave a set")
        } catch (e: SigilException) {
            assertEquals(SigilException.IO, e.code)
        }
    }

    @Test
    fun aKnownSaturnIdIsTakenAsWritten() {
        assertEquals("T-17701G", Sigil.resultFromId("saturn", "T-17701G").saveId)
    }
}
