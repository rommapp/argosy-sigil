// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

import org.junit.Assert.assertEquals
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
import org.junit.BeforeClass
import org.junit.Test

/**
 * A unit larger than the free Java heap. Sigil builds it in native memory, then the binding
 * cannot hand it to Java; that must reach the caller as SigilException(OOM), never abort the VM.
 */
class HeapLimitTest {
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

        private const val MEMBER_BYTES = 1 shl 20
        private const val MEMBER_COUNT = 96
        private const val HEADROOM_BYTES = 48L shl 20
        private const val FOLDER = "PSP/SAVEDATA/ULUS10064DATA00"
    }

    /**
     * A PSP save folder of [MEMBER_COUNT] one-megabyte files of noise, which deflate cannot
     * shrink, made on each read and never kept.
     */
    private class GeneratedSaveFolder : SigilFileAccess {
        private val names = (0 until MEMBER_COUNT).map { "PART$it.BIN" }

        override fun list(root: String, path: String): List<SigilFileEntry>? = when (path) {
            "" -> listOf(SigilFileEntry("PSP", true))
            "PSP" -> listOf(SigilFileEntry("SAVEDATA", true))
            "PSP/SAVEDATA" -> listOf(SigilFileEntry("ULUS10064DATA00", true))
            FOLDER -> names.map { SigilFileEntry(it, false) }
            else -> null
        }

        override fun read(root: String, path: String): ByteArray? {
            val name = path.removePrefix("$FOLDER/")
            val index = names.indexOf(name).takeIf { it >= 0 } ?: return null
            return ByteArray(MEMBER_BYTES).also { java.util.Random(index.toLong()).nextBytes(it) }
        }

        override fun write(root: String, path: String, data: ByteArray): Boolean = false

        override fun remove(root: String, path: String): Boolean = false
    }

    @Test
    fun aUnitTooLargeForTheHeapIsARefusalNotAnAbort() {
        val runtime = Runtime.getRuntime()
        val ballast = ArrayList<ByteArray>()
        while (runtime.maxMemory() - (runtime.totalMemory() - runtime.freeMemory()) > HEADROOM_BYTES) {
            ballast.add(ByteArray(MEMBER_BYTES))
        }
        try {
            Sigil.collect(
                SigilResult.persisted("psp", "ULUS10064", "ULUS10064", 0),
                "ppsspp", "game.iso", "mem:/stick", fileAccess = GeneratedSaveFolder()
            )
            fail("expected SigilException.OOM for a unit larger than the free heap")
        } catch (e: SigilException) {
            assertEquals(SigilException.OOM, e.code)
        } finally {
            ballast.clear()
        }
    }
}
