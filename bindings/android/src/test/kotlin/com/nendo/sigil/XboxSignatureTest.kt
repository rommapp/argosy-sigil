// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import java.io.File
import java.util.zip.ZipInputStream
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.BeforeClass
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/**
 * xbased signs a game's saves with a title key of zeros, so its unit is signed again with the key a
 * retail console makes from the disc's, which the client stores with the result. Skips without the
 * host library, as [FileAccessTest] does.
 */
class XboxSignatureTest {
    companion object {
        @BeforeClass
        @JvmStatic
        fun hostLibrary() = FileAccessTest.hostLibrary()

        private const val NAME = "UDATA/4d530004/0A1B2C3D4E5F/check.dat"
        private val DATA = ByteArray(64) { it.toByte() }

        private fun signed(key: ByteArray): ByteArray {
            val mac = Mac.getInstance("HmacSHA1")
            mac.init(SecretKeySpec(key, "HmacSHA1"))
            return DATA + mac.doFinal(DATA)
        }
    }

    @get:Rule
    val temp = TemporaryFolder()

    private fun game(key: String) = SigilResult.persisted("xbox", "MS-004", "4D530004", 0, xboxSignatureKey = key)

    private fun collect(game: SigilResult, claimed: List<String> = emptyList()): ByteArray {
        val unit = Sigil.collect(game, "xbased", "Halo (USA).iso", temp.root.path, claimed = claimed)
        ZipInputStream(unit.data!!.inputStream()).use { zip ->
            assertEquals(NAME, zip.nextEntry.name)
            return zip.readBytes()
        }
    }

    private fun writeSave(bytes: ByteArray) =
        File(temp.root, "Partition1/UDATA/4d530004/0A1B2C3D4E5F/check=2Edat").run {
            parentFile.mkdirs()
            writeBytes(bytes)
        }

    @Test
    fun aStoredResultSignsTheSaves() {
        writeSave(signed(ByteArray(16)))
        val refused = assertThrows(SigilException::class.java) { collect(game("")) }
        assertEquals(SigilException.NEEDS_KEY, refused.code)
        assertEquals("xbox_signature_key", refused.problem)
        val titleKey = "5D95945118EC3168257591A4965099B7".chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        assertArrayEquals(signed(titleKey), collect(game("101112131415161718191A1B1C1D1E1F")))
    }

    @Test
    fun aFileNoSignatureAccountsForIsCopiedOnceClaimed() {
        writeSave(DATA)
        val game = game("101112131415161718191A1B1C1D1E1F")
        val refused = assertThrows(SigilException::class.java) { collect(game) }
        assertEquals(SigilException.CRYPTO, refused.code)
        assertEquals(NAME, refused.problem)
        assertArrayEquals(DATA, collect(game, claimed = listOf(refused.problem)))
    }
}
