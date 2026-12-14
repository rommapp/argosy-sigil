// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertEquals
import org.junit.BeforeClass
import org.junit.Test

/** mupen64plus's name for a new save, read through JNI. Skips without the host library, as [FileAccessTest] does. */
class N64GoodnameTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() = FileAccessTest.hostLibrary()
    }

    @Test
    fun aGoodnameNamesTheFirstSave() {
        val game = SigilResult.persisted(
            "n64", "NTEA", "NTEA", 0,
            n64Md5 = "FA27089C425DBAB99F19245C5C997613", n64Goodname = "1080 Snowboarding (JU) [!]"
        )
        val unit = Sigil.locateSaves(game, "mupen64plus_standalone", "1080.z64", listing = emptyList())
        assertEquals("1080 Snowboarding (JU) [!]-FA27089C.eep", unit.expected.first().path)
        assertEquals(4, unit.expected.size)
    }

    @Test
    fun withoutAGoodnameNothingIsNamed() {
        val game = SigilResult.persisted("n64", "NTEA", "NTEA", 0, n64Md5 = "FA27089C425DBAB99F19245C5C997613")
        assertEquals(0, Sigil.locateSaves(game, "mupen64plus_standalone", "1080.z64", listing = emptyList()).expected.size)
    }
}
