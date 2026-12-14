// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertEquals
import org.junit.Assert.fail
import org.junit.BeforeClass
import org.junit.Test

/** A result for a known id, read through JNI. Skips without the host library, as [FileAccessTest] does. */
class ResultFromIdTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() = FileAccessTest.hostLibrary()
    }

    @Test
    fun aKnownIdGivesTheSaveLocation() {
        val r = Sigil.resultFromId("ps2", "slus-20152")
        assertEquals(SigilResult.Source.Id, r.source)
        assertEquals("SLUS-20152", r.titleId)
        assertEquals("BASLUS-20152", r.saveId)
        assertEquals(SigilResult.Usage.FolderPrefix, r.usage)
        assertEquals("ps2", r.platformSlug)
    }

    @Test
    fun anIdThePlatformCannotReadIsRefused() {
        try {
            Sigil.resultFromId("ps3", "SLUS-20152")
            fail("ps3 read a ps2 serial")
        } catch (e: SigilException) {
            assertEquals(SigilException.NOT_FOUND, e.code)
        }
    }
}
