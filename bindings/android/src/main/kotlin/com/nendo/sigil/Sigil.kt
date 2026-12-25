// SPDX-License-Identifier: MPL-2.0
package com.nendo.sigil

/**
 * Result of a successful title-id extraction.
 *
 * @property n64Header N64 only: the header name, "" when not plain ASCII.
 * @property n64Md5 N64 only: the ROM's MD5 in .z64 byte order, uppercase, as mupen64plus computes it.
 * @property n64Md5N64 N64 only: the ROM's MD5 in .n64 byte order, uppercase, as Project64 computes it.
 * Standalone N64 emulators name saves from these three; store them with the result.
 * @property n64Goodname mupen64plus's goodname for the ROM, as mupen64plus-core holds it: the GoodName
 * from mupen64plus.ini, or for a ROM the database lacks the header name followed by " (unknown rom)".
 * Extraction leaves it ""; set it ([persisted] or copy) to let restore name a mupen64plus save no
 * file is there for yet.
 * @property n64Sha256 N64 only: the ROM's SHA-256 in .z64 byte order, uppercase, as Gopher64 computes it.
 * @property n64Gopher64Name N64 only: the name Gopher64 puts before that hash in a save's file name.
 * Gopher64 names saves from these two; store them with the result.
 * @property xboxSignatureKey Xbox only: the disc's key for the game's saves, 32 uppercase hex digits.
 * Moving signed saves between emulators that sign differently needs it; store it with the result.
 * @property headerTitle Dreamcast, Saturn and Sega CD: the game's name as the disc header spells it.
 * Unrelated discs can share a product number; [titleId] with [headerTitle] tells them apart.
 * @property genesisRamType Genesis only: the ROM header's backup RAM type, the bytes at 0x1B2 and
 * 0x1B3; 0 when the header has no RAM entry.
 * @property genesisRamStart Genesis only: the backup RAM's first address as the header writes it.
 * @property genesisRamEnd Genesis only: the backup RAM's last address as the header writes it.
 * Pizza Boy SC keeps a save in a form these decide; pass the result to its collect and restore.
 * @property discNumber Which disc of its set this is, counted from 1, as the disc's header says; 0 when
 * it doesn't say. Saturn, Dreamcast, GameCube and Wii.
 * @property discCount How many discs the set has, as the disc's header says; 0 when it doesn't say.
 * Saturn and Dreamcast.
 */
data class SigilResult(
    val titleId: String,
    val rawSerial: String,
    val saveId: String,
    val platformSlug: String,
    private val sourceCode: Int,
    private val usageCode: Int,
    val experimental: Boolean = false,
    val features: Int = 0,
    private val switchContentTypeCode: Int = 0,
    val titleVersion: Long = 0,
    val n64Header: String = "",
    val n64Md5: String = "",
    val n64Md5N64: String = "",
    val n64Goodname: String = "",
    val n64Sha256: String = "",
    val n64Gopher64Name: String = "",
    val xboxSignatureKey: String = "",
    val headerTitle: String = "",
    val genesisRamType: Long = 0,
    val genesisRamStart: Long = 0,
    val genesisRamEnd: Long = 0,
    val discNumber: Int = 0,
    val discCount: Int = 0
) {
    /** The fields one platform has, in the order the native side reads them. */
    internal val platformFields: Array<String>
        get() = arrayOf(
            n64Header, n64Md5, n64Md5N64, n64Sha256, n64Gopher64Name, xboxSignatureKey, headerTitle,
            genesisRamType.toString(), genesisRamStart.toString(), genesisRamEnd.toString(), n64Goodname
        )

    val source: Source get() = Source.fromCode(sourceCode)
    val usage: Usage get() = Usage.fromCode(usageCode)
    val switchContentType: SwitchContentType get() = SwitchContentType.fromCode(switchContentTypeCode)

    /** The cart carries a real-time clock; a libretro frontend persists it as `<stem>.rtc`. */
    val hasRtc: Boolean get() = (features and FEATURE_RTC) != 0

    enum class Source(val code: Int) {
        Binary(0),
        Filename(1),
        Id(2);
        companion object {
            fun fromCode(c: Int): Source = values().firstOrNull { it.code == c } ?: Filename
        }
    }

    /** EXACT vs PREFIX is load-bearing; SPLIT nests saveId as path segments. See README. */
    enum class Usage(val code: Int) {
        FolderExact(0),
        FolderPrefix(1),
        FileExact(2),
        FilePrefix(3),
        FolderSplit(4);
        companion object {
            fun fromCode(c: Int): Usage = values().firstOrNull { it.code == c } ?: FolderExact
        }
    }

    enum class SwitchContentType(val code: Int) {
        Unknown(0),
        Application(1),
        Patch(2),
        Addon(3);
        companion object {
            fun fromCode(c: Int): SwitchContentType = values().firstOrNull { it.code == c } ?: Unknown
        }
    }

    companion object {
        const val FEATURE_RTC = 1
        const val FEATURE_MBC2 = 2
        const val FEATURE_GBA_SRAM = 4
        const val FEATURE_GBA_FLASH = 8
        const val FEATURE_GBA_FLASH1M = 16
        const val FEATURE_GBA_EEPROM = 32
        const val FEATURE_GB_SCRATCH_GEN1 = 64
        const val FEATURE_GB_SCRATCH_GOLD_SILVER = 128
        const val FEATURE_GB_SCRATCH_CRYSTAL = 256

        /**
         * A Switch game's control data was read with prod.keys, so [FEATURE_ACCOUNT_SAVE] and
         * [FEATURE_DEVICE_SAVE] hold what the game declares. Without this bit nothing is known.
         */
        const val FEATURE_SAVES_DECLARED = 512

        /** The game declares a save per user. */
        const val FEATURE_ACCOUNT_SAVE = 1024

        /** The game declares a save every user of the console shares. */
        const val FEATURE_DEVICE_SAVE = 2048

        /**
         * A result rebuilt from stored columns, or built for a platform that has no title id.
         * [platformSlug] selects the save layout; the rest is what [Sigil.extract] returned.
         * [rawSerial] names pcsx_rearmed's per-disc cards, which follow the boot file as written.
         * The `n64` fields name the standalone N64 emulators' saves; [xboxSignatureKey] signs Xbox ones.
         * [headerTitle] tells apart Dreamcast, Saturn and Sega CD discs that share a product number.
         * The `genesis` fields give a Genesis cart's backup RAM, which Pizza Boy SC's saves need.
         */
        fun persisted(
            platformSlug: String,
            titleId: String,
            saveId: String,
            features: Int,
            rawSerial: String = "",
            n64Header: String = "",
            n64Md5: String = "",
            n64Md5N64: String = "",
            n64Goodname: String = "",
            n64Sha256: String = "",
            n64Gopher64Name: String = "",
            xboxSignatureKey: String = "",
            headerTitle: String = "",
            genesisRamType: Long = 0,
            genesisRamStart: Long = 0,
            genesisRamEnd: Long = 0
        ) = SigilResult(
            titleId, rawSerial, saveId, platformSlug, Source.Binary.code, Usage.FolderExact.code, false, features,
            n64Header = n64Header, n64Md5 = n64Md5, n64Md5N64 = n64Md5N64, n64Goodname = n64Goodname,
            n64Sha256 = n64Sha256, n64Gopher64Name = n64Gopher64Name, xboxSignatureKey = xboxSignatureKey,
            headerTitle = headerTitle, genesisRamType = genesisRamType, genesisRamStart = genesisRamStart,
            genesisRamEnd = genesisRamEnd
        )
    }
}

/**
 * A failed sigil call; [code] is the C error code and the message is `sigil_strerror` for it.
 * After collect or restore, [problem] names what is at fault when the error has one: the save
 * that didn't fit ([NO_SPACE], with [blocksShort] the blocks it lacked, 0 when the free blocks
 * were there but a directory slot or a Dreamcast game file's starting blocks weren't), the
 * carried save from another region ([REGION]), the volume that changed since the last collect
 * or restore ([UNCOLLECTED]), the damaged file ([DAMAGED]), the unit member
 * with no file to go in ([NO_TARGET]), the files that could each be the emulator's card or the
 * profiles that could each take the saves, one per line ([AMBIGUOUS]), the save Dolphin's GCI
 * folder has no free name for or the saves on a shared volume in the way of a unit save of the
 * same name, one per line ([EXISTS]), the file a restore's write, read-back, rename or removal
 * failed on ([IO]), the Xbox files whose signature sigil can't make again, one per line
 * ([CRYPTO]), what holds the key an Xbox save has to be signed again with ([NEEDS_KEY]:
 * `xbox_signature_key`, the result's field, `eeprom_path`, the option, or `eeprom.bin`, the
 * file), or the key of an option the emulator has no default for that `options`
 * lacks or gives empty ([INVALID_ARG]; empty for any other bad call). Each line is
 * escaped as [SigilCardEntry.name] is.
 * [profiles] lists every profile the emulator lists, on a layout with profiles: when you don't
 * know which one the user plays as, ask them from it (or [Sigil.listProfiles]) and pass `profile`.
 * [state] is set when a restore's write failed on a file: store it as after a restore that
 * succeeded.
 */
class SigilException(
    val code: Int,
    message: String,
    val problem: String = "",
    val blocksShort: Int = 0,
    val state: ByteArray? = null,
    val profiles: List<SigilProfile> = emptyList()
) : Exception(message) {
    companion object {
        const val INVALID_ARG = -1
        const val IO = -2
        const val UNKNOWN_PLATFORM = -3
        /** The file isn't in a format sigil reads, or a unit holds a corrupt save. */
        const val UNSUPPORTED_FORMAT = -4
        /** Nothing identified the file, or a unit holds none of the game's saves. */
        const val NOT_FOUND = -5
        /** A key is missing: for a Switch dump's titles, or to sign an Xbox game's saves again. */
        const val NEEDS_KEY = -6
        /**
         * A Switch dump doesn't decrypt, or an Xbox save that has to be signed again holds bytes no
         * signature sigil finds accounts for: pass its files in `claimed` once the user says to copy
         * them as they are.
         */
        const val CRYPTO = -7
        const val OOM = -8
        /** The saves on disk changed since the last sync; restore wrote nothing. */
        const val CONFLICT = -9
        const val EXISTS = -10
        const val NO_SPACE = -11
        /** A shared volume changed since the last collect or restore saw it; restore wrote nothing. */
        const val UNCOLLECTED = -12
        /** A file the saves are in is damaged; `repair` rebuilds it where sigil can. */
        const val DAMAGED = -13
        /** A carried save belongs to another region than the game; restore wrote nothing. */
        const val REGION = -14
        /**
         * The unit holds a volume or member with no file to go in: the emulator's settings keep
         * none, no profile is there for an account save, or the folder lies outside the save root.
         */
        const val NO_TARGET = -15
        /**
         * More than one file could be the emulator's card, more than one profile and none picked,
         * more than one emulator folder under the save root, or the options make one file two of
         * the game's volumes.
         */
        const val AMBIGUOUS = -16
        /** The key file doesn't open this content: it lacks the key for its generation, or its header key is wrong. */
        const val KEYS_INCOMPATIBLE = -17
    }
}

/**
 * One file of a save unit. [path] is relative to the save root; [entry] is its archive name.
 * [area] says whose it is on an emulator that keeps saves per user profile.
 */
data class SigilSaveMember(
    val path: String,
    val entry: String,
    private val roleCode: Int,
    val present: Boolean,
    private val areaCode: Int = 0
) {
    val role: Role get() = Role.fromCode(roleCode)
    val area: Area get() = Area.fromCode(areaCode)

    enum class Role(val code: Int) {
        Primary(0),
        Sidecar(1),
        Rtc(2);
        companion object {
            fun fromCode(c: Int): Role = values().firstOrNull { it.code == c } ?: Sidecar
        }
    }

    enum class Area(val code: Int) {
        None(0),
        Account(1),
        Device(2);
        companion object {
            fun fromCode(c: Int): Area = values().firstOrNull { it.code == c } ?: None
        }
    }
}

/** A user profile the emulator lists. [id] is how its save folder is named. */
data class SigilProfile(val id: String, val name: String)

/**
 * A core option a layout reads. [values] is empty for a free-form value. [default] is the value an
 * absent option counts as, "" when the layout's files need it set.
 */
data class SigilLayoutOption(val key: String, val values: List<String>, val default: String)

/**
 * One layout row. [id] is what collect and restore take as `core`; [platform] is "" for a row that
 * applies to any platform. [regionOption] names the option that picks a shared file by the disc's
 * region, or "". [profiles] is true when an account save needs a user profile; [needsExisting] when
 * restore can name a new file only after one of the game's files already there, or the emulator's
 * save index.
 */
data class SigilLayout(
    val id: String,
    val platform: String,
    val options: List<SigilLayoutOption>,
    val regionOption: String,
    val profiles: Boolean,
    val needsExisting: Boolean,
)

/**
 * A file under the save root the layout would take with other option values: a save kept under
 * another mode or by an older build of the core. Passing [options] takes it. [shared] marks a
 * file every game shares, as in [SigilSaveUnit.unkeyed].
 */
data class SigilSaveAlternate(
    val path: String,
    val shared: Boolean,
    private val optionKeys: List<String>,
    private val optionValues: List<String>
) {
    val options: Map<String, String> get() = optionKeys.zip(optionValues).toMap()
}

/**
 * Every file under a save root that belongs to one game, the archive shape it
 * travels in, and the content hash the RomM server computes for that artifact.
 */
data class SigilSaveUnit(
    val key: String,
    private val shapeCode: Int,
    val members: List<SigilSaveMember>,
    val expected: List<SigilSaveMember>,
    val unkeyed: List<String>,
    val artifact: String,
    val contentHash: String,
    val identityHash: String,
    val alternates: List<SigilSaveAlternate> = emptyList()
) {
    val shape: Shape get() = Shape.fromCode(shapeCode)

    enum class Shape(val code: Int) {
        None(0),
        Single(1),
        Multi(2),
        Folder(3);
        companion object {
            fun fromCode(c: Int): Shape = values().firstOrNull { it.code == c } ?: None
        }
    }
}

/**
 * One save on a memory card. [ownerId] is the product code it carries, or empty when it has none.
 * [name] holds the stored bytes with those outside printable ASCII, and '%', written as %XX.
 */
data class SigilCardEntry(
    val name: String,
    val ownerId: String,
    val blocks: Int,
    val firstBlock: Int
)

/**
 * The saves on a memory card and the space left on it. [corruptEntries] are the saves left out
 * as corrupt that the card still names, with blocks 0.
 */
data class SigilCardListing(
    private val formatCode: Int,
    val totalBlocks: Int,
    val freeBlocks: Int,
    val freeSlots: Int,
    val corruptCount: Int,
    val entries: List<SigilCardEntry>,
    val corruptEntries: List<SigilCardEntry>
) {
    val format: Format get() = Format.fromCode(formatCode)

    enum class Format(val code: Int) {
        Unknown(0),
        Ps1Raw(1),
        Ps1Gme(2),
        Ps1Vmp(3),
        Ps2(4),
        GamecubeRaw(5),
        DreamcastVmu(6),
        SaturnBackup(7),
        SegacdBram(8);
        companion object {
            fun fromCode(c: Int): Format = values().firstOrNull { it.code == c } ?: Unknown
        }
    }
}

/**
 * One damaged item on a card. [name] is the save as [SigilCardListing.corruptEntries] names it,
 * empty for the card's own structures. [repaired] says whether [SigilCardRepair.data] holds the fix.
 */
data class SigilCardRepairEntry(
    val name: String,
    val ownerId: String,
    val firstBlock: Int,
    private val damageCode: Int,
    val repaired: Boolean
) {
    val damage: Damage get() = Damage.fromCode(damageCode)

    enum class Damage(val code: Int) {
        Chain(1),
        ChainUnwritten(2),
        ChainBroken(3),
        SizeMismatch(4),
        BlocksShared(5),
        BlocksInUse(6),
        ChecksumMismatch(7),
        Unverifiable(8),
        CopyDamaged(9);
        companion object {
            fun fromCode(c: Int): Damage = values().firstOrNull { it.code == c } ?: Chain
        }
    }
}

/**
 * What [Sigil.repairCard] found. [data] is the whole card with every repair applied, in the form
 * it was read, or null when nothing was repaired. [entries] lists everything damaged.
 */
class SigilCardRepair(
    private val formatCode: Int,
    val data: ByteArray?,
    val entries: List<SigilCardRepairEntry>
) {
    val format: SigilCardListing.Format get() = SigilCardListing.Format.fromCode(formatCode)
}

/**
 * What [Sigil.collect] or [Sigil.restore] produced. Store [state] and pass it to the next call
 * for this game.
 *
 * After a restore it describes the unit as received: [contentHash] and [shape] are the unit's, and
 * [artifact] is empty.
 *
 * [unowned] names, for Saturn, Sega CD and Dreamcast, the saves on a shared volume no owner rule
 * gives a game, with bytes outside printable ASCII, and '%', written as %XX; they stay on the
 * volume. Pass a name back in `claimed` as it is.
 * [restoreAgain] is true when the saves the last restore wrote were overwritten, or it stopped with
 * some of its files written: restore again instead of uploading.
 * [otherIds] lists, after a collect on a card platform, the ids on the game's own card that are
 * neither the game's nor a companion's, each with its save count; pass one as a companion to carry
 * its saves in the game's unit.
 * [profiles] lists every profile the emulator lists on a layout with profiles, and [profile] is
 * the one whose saves were taken or written.
 * [hardcoreMarker] is true after a restore whose unit ended in the hardcore marker Argosy appended to
 * uploads before it used sigil; restore left the marker out of the saves.
 * [unownedChanged] is how many of the first [unowned] names are new or rewritten since the last
 * collect saw their volume: the saves a session that just ended wrote, when that collect came right
 * before it.
 * [makerProfile] is, on a layout with profiles, the profile the account saves' own records name as
 * the one they were made under, as Xenia keeps it in a save's header: collect reads the saves,
 * restore the unit. Empty when the records name none, or name different ones.
 * [unitSize] is, after a collect, the unit's length in bytes: [data]'s, the file's that
 * [Sigil.collectTo] wrote, or, for a collectTo that hashes only, the length the unit would have
 * with every file stored uncompressed.
 * 0 when the game has no saves. [data] is always null after collectTo.
 */
class SigilSyncResult(
    val artifact: String,
    private val shapeCode: Int,
    val data: ByteArray?,
    val contentHash: String,
    val identityHash: String,
    val changed: Boolean,
    val state: ByteArray,
    val unowned: List<String>,
    val restoreAgain: Boolean,
    val otherIds: List<SigilOtherId>,
    val profiles: List<SigilProfile>,
    val profile: String,
    val alternates: List<SigilSaveAlternate>,
    val hardcoreMarker: Boolean,
    val unownedChanged: Int,
    val makerProfile: String,
    val unitSize: Long = 0
) {
    val shape: SigilSaveUnit.Shape get() = SigilSaveUnit.Shape.fromCode(shapeCode)
}

/**
 * File access under a save root, for a caller that reaches its files some way other than
 * java.io.File: Android's DocumentsContract, a root shell. Each call gets the save root as the
 * caller passed it and a path relative to that root, '/'-separated, never starting with '/' and
 * never holding a ".." segment; "" names the root itself. A call that fails throws, or returns
 * null or false, and sigil raises [SigilException] with [SigilException.IO] for it rather than
 * taking the files as absent.
 */
interface SigilFileAccess {
    /** The entries of the folder at [path], or null when no folder is there. */
    fun list(root: String, path: String): List<SigilFileEntry>?

    /** The whole file at [path], or null when it can't be read. */
    fun read(root: String, path: String): ByteArray?

    /**
     * Writes [data] as the whole file at [path], making the folders above it. A write that fails
     * leaves the file as it was, as writing a temporary file beside it and renaming it over does.
     */
    fun write(root: String, path: String, data: ByteArray): Boolean

    /** Removes the file at [path], or the folder when [path] ends in '/' (sigil empties it first). */
    fun remove(root: String, path: String): Boolean
}

/**
 * A [SigilFileAccess] that can also write part of a file. A restore given one with
 * `writesParts = true` writes only the parts that change of a file every game's saves sit in
 * (an Xbox hard-disk image), in place; docs/sync.md, "Writing and removing", says what a restore
 * stopped part way leaves.
 */
interface SigilPartFileAccess : SigilFileAccess {
    /**
     * Writes [data] at byte [offset] of the file at [path], which is there already, and returns
     * once the bytes are stored, as FileChannel.force does: the rest of the file stays as it is,
     * and it grows when the range ends past its end. A missing file is a failure; nothing is
     * created.
     */
    fun writeAt(root: String, path: String, offset: Long, data: ByteArray): Boolean
}

/**
 * A file read at any position, without holding it whole: what [SigilStreamFileAccess.open]
 * returns, which sigil closes when it is done, and what [SigilStreamFileAccess.writeFrom] is
 * given, which sigil closes once writeFrom returns, so it can't be read after that.
 */
interface SigilReadable : java.io.Closeable {
    /** The length in bytes. */
    val size: Long

    /**
     * Reads up to [length] bytes at byte [position] into [buffer] from [offset], and returns how
     * many it read, or -1 at the end. Throws, as [SigilFileAccess] does, when it can't read.
     */
    fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int

    override fun close()
}

/**
 * A [SigilFileAccess] that reads and writes files in pieces, so sigil never holds a file whole:
 * a save folder of a gigabyte collects and restores in a few megabytes of memory. Sigil calls
 * [open] instead of [SigilFileAccess.read] for every file it reads, and, on a layout with
 * profiles, [writeFrom] instead of [SigilFileAccess.write] for every unit member it restores.
 */
interface SigilStreamFileAccess : SigilFileAccess {
    /** The file at [path], or null when it can't be opened. */
    fun open(root: String, path: String): SigilReadable?

    /**
     * Writes [source], from byte 0 to [SigilReadable.size], as the whole file at [path], making
     * the folders above it, with [SigilFileAccess.write]'s contract: a write that fails, or a
     * source that throws part way, leaves the file as it was.
     */
    fun writeFrom(root: String, path: String, source: SigilReadable): Boolean
}

/**
 * A [SigilFileAccess] that can move a file over another. A restore given one is all or nothing:
 * it writes each file to a temporary file beside it (`.sigil-stage-<n>.tmp`) and reads it back,
 * and only once every file is written does it [rename] each over its file and make its
 * removals, in the order it wrote them; a restore that fails before then removes its temporary
 * files and leaves every file as it was. Without it a restore writes each file in place, one
 * after another. docs/sync.md, "Writing and removing", says what each leaves.
 */
interface SigilRenameFileAccess : SigilFileAccess {
    /**
     * Moves the file at [from] over the file at [to], both in one folder, replacing [to] in one
     * step, as java.nio.file.Files.move with ATOMIC_MOVE does. A move that fails leaves both as
     * they were.
     */
    fun rename(root: String, from: String, to: String): Boolean
}

/**
 * A [SigilFileAccess] that can make a folder. Some games keep empty folders in their save and call
 * it corrupted without them (Mario Kart 7 on 3DS); a restore given one makes the empty folders the
 * unit carries. Without it a restore leaves them out.
 */
interface SigilFolderFileAccess : SigilFileAccess {
    /**
     * Makes the folder at [path], which has no '/' at its end, with the folders above it. True once
     * the folder is there, one that was there already included.
     */
    fun makeFolder(root: String, path: String): Boolean
}

/** One entry of a folder, as [SigilFileAccess.list] returns it. */
data class SigilFileEntry(val name: String, val isDirectory: Boolean)

/**
 * [SigilFileAccess] through java.io.File, what every call uses unless given another. A call given
 * it reaches the folder through the C library's save folder (sigil.h, "Save folders"), which
 * lists, reads and writes the files itself and refuses a link that leads outside the root; these
 * methods serve a [SigilFileAccess] that delegates to them.
 */
object PosixFileAccess : SigilPartFileAccess, SigilStreamFileAccess, SigilRenameFileAccess, SigilFolderFileAccess {
    private const val COPY_CHUNK = 1 shl 20

    private class FileReadable(private val channel: java.nio.channels.FileChannel) : SigilReadable {
        override val size: Long get() = channel.size()

        override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int =
            channel.read(java.nio.ByteBuffer.wrap(buffer, offset, length), position)

        override fun close() = channel.close()
    }

    private fun file(root: String, path: String) = if (path.isEmpty()) java.io.File(root) else java.io.File(root, path)

    override fun list(root: String, path: String): List<SigilFileEntry>? {
        val dir = file(root, path)
        if (!dir.isDirectory) return null
        val children = dir.listFiles() ?: throw java.io.IOException("can't list $dir")
        return children.mapNotNull { child ->
            when {
                child.isDirectory -> SigilFileEntry(child.name, true)
                child.isFile -> SigilFileEntry(child.name, false)
                else -> null
            }
        }
    }

    override fun read(root: String, path: String): ByteArray? = runCatching { file(root, path).readBytes() }.getOrNull()

    override fun open(root: String, path: String): SigilReadable? = runCatching {
        val target = file(root, path)
        if (!target.isFile) return null
        FileReadable(java.nio.channels.FileChannel.open(target.toPath(), java.nio.file.StandardOpenOption.READ))
    }.getOrNull()

    /**
     * The bytes go to a temporary file beside the target, which is renamed over it, so a write
     * that fails leaves the file as it was. The file keeps its POSIX permissions.
     */
    override fun write(root: String, path: String, data: ByteArray): Boolean = replace(root, path) { channel ->
        val buffer = java.nio.ByteBuffer.wrap(data)
        while (buffer.hasRemaining()) channel.write(buffer)
    }

    /**
     * As [write]: the bytes go to a temporary file renamed over the target, so a source that
     * throws or ends before its size leaves the file as it was.
     */
    override fun writeFrom(root: String, path: String, source: SigilReadable): Boolean =
        replace(root, path) { channel ->
            val chunk = ByteArray(COPY_CHUNK)
            val size = source.size
            var position = 0L
            while (position < size) {
                val read = source.read(position, chunk, 0, minOf(chunk.size.toLong(), size - position).toInt())
                if (read <= 0) throw java.io.IOException("source ended at byte $position of $size")
                val buffer = java.nio.ByteBuffer.wrap(chunk, 0, read)
                while (buffer.hasRemaining()) channel.write(buffer)
                position += read
            }
        }

    private fun replace(root: String, path: String, fill: (java.nio.channels.FileChannel) -> Unit): Boolean {
        val target = file(root, path).toPath()
        val parent = target.parent ?: return false
        val temp = parent.resolve(".sigil-${java.util.UUID.randomUUID().toString().replace("-", "").take(16)}.tmp")
        return runCatching {
            java.nio.file.Files.createDirectories(parent)
            java.nio.channels.FileChannel.open(
                temp,
                java.nio.file.StandardOpenOption.CREATE_NEW,
                java.nio.file.StandardOpenOption.WRITE
            ).use { channel ->
                fill(channel)
                channel.force(true)
            }
            if (java.nio.file.Files.exists(target)) {
                runCatching { java.nio.file.Files.getPosixFilePermissions(target) }.getOrNull()?.let {
                    java.nio.file.Files.setPosixFilePermissions(temp, it)
                }
            }
            java.nio.file.Files.move(
                temp,
                target,
                java.nio.file.StandardCopyOption.REPLACE_EXISTING,
                java.nio.file.StandardCopyOption.ATOMIC_MOVE
            )
        }.onFailure { runCatching { java.nio.file.Files.deleteIfExists(temp) } }.isSuccess
    }

    override fun remove(root: String, path: String): Boolean = file(root, path.trimEnd('/')).delete()

    override fun makeFolder(root: String, path: String): Boolean =
        runCatching { java.nio.file.Files.createDirectories(file(root, path).toPath()) }.isSuccess

    /** The file keeps the target's POSIX permissions. */
    override fun rename(root: String, from: String, to: String): Boolean = runCatching {
        val source = file(root, from).toPath()
        val target = file(root, to).toPath()
        if (!java.nio.file.Files.isRegularFile(source)) return false
        if (java.nio.file.Files.exists(target)) {
            runCatching { java.nio.file.Files.getPosixFilePermissions(target) }.getOrNull()?.let {
                java.nio.file.Files.setPosixFilePermissions(source, it)
            }
        }
        java.nio.file.Files.move(
            source,
            target,
            java.nio.file.StandardCopyOption.REPLACE_EXISTING,
            java.nio.file.StandardCopyOption.ATOMIC_MOVE
        )
    }.isSuccess

    override fun writeAt(root: String, path: String, offset: Long, data: ByteArray): Boolean = runCatching {
        java.nio.channels.FileChannel.open(file(root, path).toPath(), java.nio.file.StandardOpenOption.WRITE)
            .use { channel ->
                val buffer = java.nio.ByteBuffer.wrap(data)
                while (buffer.hasRemaining()) channel.write(buffer, offset + buffer.position())
                channel.force(true)
            }
    }.isSuccess
}

/**
 * A game whose saves this game reads, as a sequel reads its prequel's. On a card platform collect
 * carries its saves in the game's unit; on a volume platform the save-name table tells its saves on
 * a shared volume from unclaimed ones.
 */
class SigilCompanion(val gameIds: List<String>)

/** An id on the game's own card that is neither the game's nor a companion's, with its save count. */
class SigilOtherId(val id: String, val saves: Int)

/**
 * Sigil — extract platform-native title IDs from console ROM files, and
 * resolve the save unit an emulator keeps for one under a save root.
 * Calls block on I/O; invoke from a background thread. Failures raise
 * [SigilException]; [extract] alone returns null instead, since an
 * unidentified rom is an ordinary outcome at import.
 */
object Sigil {
    init {
        System.loadLibrary("sigil-jni")
    }

    const val FLAG_FILENAME_FALLBACK = 1
    const val FLAG_3DS_ALLOW_HOMEBREW = 2

    @JvmStatic private external fun nativeVersion(): String

    @JvmStatic private external fun nativeExtract(
        path: String,
        platformSlug: String?,
        prodKeysPath: String?,
        prodKeysText: ByteArray?,
        headerKey: ByteArray?,
        flags: Int
    ): SigilResult

    @JvmStatic private external fun nativeExtractDiscs(
        path: String,
        platformSlug: String?,
        prodKeysPath: String?,
        prodKeysText: ByteArray?,
        headerKey: ByteArray?,
        flags: Int
    ): List<SigilResult>

    @JvmStatic private external fun nativeResultFromId(platformSlug: String, gameId: String): SigilResult

    @JvmStatic private external fun nativeLocateSaves(
        layout: String,
        platformSlug: String?,
        contentPath: String,
        titleId: String?,
        rawSerial: String?,
        saveId: String?,
        features: Int,
        platformFields: Array<String>,
        optionKeys: Array<String>,
        optionValues: Array<String>,
        listing: Array<String>,
        rootPath: String?,
        profile: String?,
        fileAccess: SigilFileAccess
    ): SigilSaveUnit

    @JvmStatic private external fun nativeHashSaves(
        rootPath: String,
        key: String,
        shape: Int,
        memberPaths: Array<String>,
        memberEntries: Array<String>,
        memberRoles: IntArray,
        fileAccess: SigilFileAccess
    ): Array<String>

    @JvmStatic private external fun nativeRepairCard(
        rootPath: String,
        name: String,
        fileAccess: SigilFileAccess
    ): SigilCardRepair
    @JvmStatic private external fun nativeListCard(
        rootPath: String,
        name: String,
        fileAccess: SigilFileAccess
    ): SigilCardListing

    @JvmStatic private external fun nativeSync(
        unit: ByteArray?,
        rootPath: String,
        layout: String,
        platformSlug: String?,
        contentPath: String,
        titleId: String?,
        rawSerial: String?,
        saveId: String?,
        features: Int,
        platformFields: Array<String>,
        optionKeys: Array<String>,
        optionValues: Array<String>,
        listing: Array<String>,
        gameIds: Array<String>,
        state: ByteArray?,
        overwriteLocal: Boolean,
        claimed: Array<String>,
        companionIds: Array<Array<String>>,
        repair: Boolean,
        profile: String?,
        writesParts: Boolean,
        fileAccess: SigilFileAccess,
        unitName: String?
    ): SigilSyncResult

    @JvmStatic private external fun nativeCollectTo(
        unitPath: String?,
        rootPath: String,
        layout: String,
        platformSlug: String?,
        contentPath: String,
        titleId: String?,
        rawSerial: String?,
        saveId: String?,
        features: Int,
        platformFields: Array<String>,
        optionKeys: Array<String>,
        optionValues: Array<String>,
        listing: Array<String>,
        gameIds: Array<String>,
        state: ByteArray?,
        overwriteLocal: Boolean,
        claimed: Array<String>,
        companionIds: Array<Array<String>>,
        repair: Boolean,
        profile: String?,
        writesParts: Boolean,
        fileAccess: SigilFileAccess,
        unitName: String?
    ): SigilSyncResult

    @JvmStatic private external fun nativeRestoreFrom(
        unitPath: String,
        rootPath: String,
        layout: String,
        platformSlug: String?,
        contentPath: String,
        titleId: String?,
        rawSerial: String?,
        saveId: String?,
        features: Int,
        platformFields: Array<String>,
        optionKeys: Array<String>,
        optionValues: Array<String>,
        listing: Array<String>,
        gameIds: Array<String>,
        state: ByteArray?,
        overwriteLocal: Boolean,
        claimed: Array<String>,
        companionIds: Array<Array<String>>,
        repair: Boolean,
        profile: String?,
        writesParts: Boolean,
        fileAccess: SigilFileAccess,
        unitName: String?
    ): SigilSyncResult

    @JvmStatic private external fun nativeStreamRead(
        handle: Long,
        position: Long,
        buffer: ByteArray,
        offset: Int,
        length: Int
    ): Int

    /**
     * The stream a restore hands [SigilStreamFileAccess.writeFrom]: a native sigil_io at [handle],
     * valid until the binding closes this once writeFrom returns.
     */
    private class NativeReadable(private val handle: Long, private val byteCount: Long) : SigilReadable {
        @Volatile private var open = true

        override val size: Long get() = byteCount

        override fun read(position: Long, buffer: ByteArray, offset: Int, length: Int): Int {
            if (!open) throw java.io.IOException("sigil: the stream was read after writeFrom returned")
            if (offset < 0 || length < 0 || offset > buffer.size - length) throw IndexOutOfBoundsException()
            require(position >= 0) { "position must not be negative" }
            return nativeStreamRead(handle, position, buffer, offset, length)
        }

        override fun close() {
            open = false
        }
    }

    @JvmStatic private external fun nativeLayoutSubdirs(layout: String): Array<String>
    @JvmStatic private external fun nativeLayouts(platform: String?): List<SigilLayout>
    @JvmStatic private external fun nativeSaveBase(layout: String, path: String): Array<String>
    @JvmStatic private external fun nativeLayoutTop(layout: String): String?
    @JvmStatic private external fun nativeListSaveRoot(root: String, layout: String): Array<String>
    @JvmStatic private external fun nativeListProfiles(
        layout: String,
        rootPath: String,
        listing: Array<String>,
        fileAccess: SigilFileAccess
    ): List<SigilProfile>
    @JvmStatic private external fun nativeContentStem(contentPath: String): String
    @JvmStatic private external fun nativePlatformSlug(slug: String?): String
    @JvmStatic private external fun nativeLoadHeaderKey(prodKeysPath: String): ByteArray
    @JvmStatic private external fun nativeUnitIdentity(platform: String, features: Int, unit: ByteArray): String

    fun version(): String = nativeVersion()

    /** The canonical slug for [slug], or `auto` when sigil does not know it. */
    fun platformSlug(slug: String?): String = nativePlatformSlug(slug)

    /** The base name RetroArch names save files after; see docs/save-units.md, "Stem". */
    fun contentStem(contentPath: String): String = nativeContentStem(contentPath)

    /**
     * The identity hash collect and restore give [unit], a unit as RomM stores it, for a game on
     * [platform] (`gb` or `gbc`) whose ROM has the `FEATURE_*` bits [features].
     */
    fun unitIdentity(platform: String, features: Int, unit: ByteArray): String =
        nativeUnitIdentity(platform, features, unit)

    /** The 32-byte Switch header key read from a prod.keys file. */
    fun loadHeaderKeyFromProdKeys(prodKeysPath: String): ByteArray = nativeLoadHeaderKey(prodKeysPath)

    /**
     * Extracts the title id from [path]. [platformSlug] null sniffs from the extension.
     * Switch decryption takes [prodKeysPath], [prodKeysText] or a 32-byte [headerKey]. An `.m3u`
     * playlist of a disc platform gives its first disc's result.
     */
    fun extractOrThrow(
        path: String,
        platformSlug: String? = null,
        prodKeysPath: String? = null,
        prodKeysText: ByteArray? = null,
        headerKey: ByteArray? = null,
        filenameFallback: Boolean = true,
        allow3dsHomebrew: Boolean = false
    ): SigilResult {
        val flags = extractFlags(headerKey, filenameFallback, allow3dsHomebrew)
        return nativeExtract(path, platformSlug, prodKeysPath, prodKeysText, headerKey, flags)
    }

    /**
     * One result per disc an `.m3u` playlist lists, in its order, and one result for any other
     * path. The first is what [extractOrThrow] gives, and its [SigilException] is thrown. A later
     * disc that can't be read gives a result with platform `auto` and every id empty. Pass every
     * non-empty [SigilResult.titleId] in `gameIds`.
     */
    fun extractDiscs(
        path: String,
        platformSlug: String? = null,
        prodKeysPath: String? = null,
        prodKeysText: ByteArray? = null,
        headerKey: ByteArray? = null,
        filenameFallback: Boolean = true,
        allow3dsHomebrew: Boolean = false
    ): List<SigilResult> {
        val flags = extractFlags(headerKey, filenameFallback, allow3dsHomebrew)
        return nativeExtractDiscs(path, platformSlug, prodKeysPath, prodKeysText, headerKey, flags)
    }

    private fun extractFlags(headerKey: ByteArray?, filenameFallback: Boolean, allow3dsHomebrew: Boolean): Int {
        require(headerKey == null || headerKey.size == 32) { "headerKey must be 32 bytes" }
        var flags = 0
        if (filenameFallback) flags = flags or FLAG_FILENAME_FALLBACK
        if (allow3dsHomebrew) flags = flags or FLAG_3DS_ALLOW_HOMEBREW
        return flags
    }

    fun extract(
        path: String,
        platformSlug: String? = null,
        prodKeysPath: String? = null,
        prodKeysText: ByteArray? = null,
        headerKey: ByteArray? = null,
        filenameFallback: Boolean = true,
        allow3dsHomebrew: Boolean = false
    ): SigilResult? = try {
        extractOrThrow(path, platformSlug, prodKeysPath, prodKeysText, headerKey, filenameFallback, allow3dsHomebrew)
    } catch (e: SigilException) {
        null
    }

    /**
     * The result for a game whose id is already known, such as a library's stored serial.
     * [gameId] is the whole id in the form a file name carries it (`SLUS-20152`, `ULUS10064`, a
     * 16-hex title id), or for Saturn and Sega CD the [SigilResult.titleId] their disc gives, as
     * written (`T-17701G`, `G-6005-00`); [SigilResult.source] is [SigilResult.Source.Id]. Throws
     * [SigilException] with `NOT_FOUND` for an id the platform's pattern doesn't read in full,
     * and `UNKNOWN_PLATFORM` for `auto`.
     */
    fun resultFromId(platformSlug: String, gameId: String): SigilResult = nativeResultFromId(platformSlug, gameId)

    /**
     * The files under a save root that belong to [game] when [core] runs [contentPath]. No save
     * is read; on a layout with profiles the emulator's profile list is, when [saveRoot] is
     * given, and the hashes are filled. docs/quickstart-guides/kotlin.md defines every input.
     */
    fun locateSaves(
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String? = null,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess
    ): SigilSaveUnit {
        val root = saveRoot?.let { rooted(core, it, profile) }
        val paths = listing ?: root?.let { listSaveRoot(it.first, core, fileAccess) } ?: emptyList()
        return nativeLocateSaves(
            core,
            game.platformSlug,
            contentPath,
            game.titleId.ifEmpty { null },
            game.rawSerial.ifEmpty { null },
            game.saveId.ifEmpty { null },
            game.features,
            game.platformFields,
            options.keys.toTypedArray(),
            options.values.toTypedArray(),
            paths.toTypedArray(),
            root?.first,
            root?.second ?: profile,
            fileAccess
        )
    }

    /**
     * On a layout with profiles, the emulator's base folder for [path] and the profile folder
     * [path] lies in ("" for none); collect and restore re-root there themselves. On other
     * layouts, [path] itself and "".
     */
    fun saveBase(layout: String, path: String): Pair<String, String> {
        val out = nativeSaveBase(layout, path)
        return out[0] to out[1]
    }

    /**
     * The profiles the emulator lists around [saveRoot], for asking the user which one they play
     * as when collect or restore raised [SigilException.AMBIGUOUS]. Raises [SigilException] with
     * [SigilException.UNSUPPORTED_FORMAT] for a core whose saves aren't kept per profile.
     */
    fun listProfiles(core: String, saveRoot: String, fileAccess: SigilFileAccess = PosixFileAccess): List<SigilProfile> {
        val (root, _) = rooted(core, saveRoot, null)
        return nativeListProfiles(core, root, listSaveRoot(root, core, fileAccess).toTypedArray(), fileAccess)
    }

    /** The folder to list and write under for [saveRoot], and the profile: one given wins. */
    private fun rooted(core: String, saveRoot: String, profile: String?): Pair<String, String?> {
        val (base, implied) = saveBase(core, saveRoot)
        return base to (profile?.ifEmpty { null } ?: implied.ifEmpty { null })
    }

    /** [saves] with [SigilSaveUnit.contentHash] and [SigilSaveUnit.identityHash] computed from the files under [saveRoot]. */
    fun hashSaves(saves: SigilSaveUnit, saveRoot: String, fileAccess: SigilFileAccess = PosixFileAccess): SigilSaveUnit {
        if (saves.members.isEmpty()) return saves
        val hashes = nativeHashSaves(
            saveRoot,
            saves.key,
            saves.shape.code,
            saves.members.map { it.path }.toTypedArray(),
            saves.members.map { it.entry }.toTypedArray(),
            saves.members.map { it.role.code }.toIntArray(),
            fileAccess
        )
        return saves.copy(contentHash = hashes[0], identityHash = hashes[1])
    }

    /**
     * [game]'s saves under [saveRoot] gathered into the unit that travels to RomM, each
     * companion's saves on a card carried beside them. Store the result's state once the unit
     * reached RomM. Raises [SigilException] with [SigilException.DAMAGED], [SigilException.AMBIGUOUS]
     * and [SigilException.INVALID_ARG] naming an option as [restore] does.
     * docs/quickstart-guides/kotlin.md defines every input.
     */
    fun collect(
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess
    ): SigilSyncResult =
        sync(UnitSource.Bytes(null), game, core, contentPath, saveRoot, listing, options, gameIds, state,
            false, claimed, companions, repair, profile, false, fileAccess)

    /**
     * [collect], with the unit written to [into] instead of returned: the file is created or
     * emptied, and holds the unit, synced to storage, once this returns; when this raises, [into]
     * is deleted. A null [into] reads and hashes the saves and writes nothing. The result's
     * [SigilSyncResult.data] is null either way, and [SigilSyncResult.unitSize] is the unit's
     * length. On a layout with profiles, given a [SigilStreamFileAccess], no save file and no unit
     * is ever held whole in memory. Raises what [collect] raises, and
     * [SigilException.UNSUPPORTED_FORMAT] for a unit that would reach 4 GiB or hold more than
     * 65535 files.
     */
    fun collectTo(
        into: java.io.File?,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess
    ): SigilSyncResult = try {
        sync(UnitSource.ToFile(into?.absolutePath), game, core, contentPath, saveRoot, listing, options, gameIds,
            state, false, claimed, companions, repair, profile, false, fileAccess)
    } catch (e: Throwable) {
        into?.delete()
        throw e
    }

    /**
     * Puts [unit] back under [saveRoot] and reads it back. On a card platform a save in the unit
     * carrying another game's id is carried: written only where no save of that id is there, and
     * left out of the conflict check, whatever [companions] lists.
     * Each of these raises [SigilException] and writes nothing: [SigilException.CONFLICT] when the
     * saves there changed since the last sync and [overwriteLocal] is false;
     * [SigilException.UNCOLLECTED] when a shared Saturn, Sega CD or Dreamcast volume changed since
     * the last collect or restore saw it (one with no record in [state] is taken as it stands);
     * [SigilException.NO_SPACE] when the saves don't fit;
     * [SigilException.REGION] for a carried save from another region;
     * [SigilException.NO_TARGET] when the unit holds a volume or member with no file to go in;
     * [SigilException.AMBIGUOUS] when more than one file could be the emulator's card, more
     * than one profile could take the saves, or the options make one file two of the game's
     * volumes;
     * and [SigilException.DAMAGED] when a file the saves go in is damaged and [repair]
     * is false, isn't a card sigil can read at all, or holds a corrupt save of the game or a
     * companion (repair changes neither of the last two); [SigilException.EXISTS] when Dolphin's
     * GCI folder has no free name for a new save, or a save on a shared volume that isn't the
     * game's has a unit save's name (pass it in [claimed] once the user says it is the game's).
     * The last seven name the volume, save, member or files in [SigilException.problem].
     * [SigilException.INVALID_ARG] with a [SigilException.problem] names an option the emulator
     * has no default for that [options] lacks.
     *
     * Files are written whole through [SigilFileAccess.write]; the overload below that takes
     * writesParts can write a drive image in parts instead. With a [SigilRenameFileAccess], such
     * as [PosixFileAccess], each goes to a temporary file first and they are renamed over their
     * files only once every one is written, so a restore that fails changes none of them. A write,
     * rename or removal that fails is [SigilException.IO] naming the file in
     * [SigilException.problem], with [SigilException.state] to store: when it left some files
     * written, the next collect sets [SigilSyncResult.restoreAgain].
     */
    fun restore(
        unit: ByteArray,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        overwriteLocal: Boolean = false,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess
    ): SigilSyncResult =
        restore(unit, game, core, contentPath, saveRoot, listing, options, gameIds, state, overwriteLocal,
            claimed, companions, repair, profile, fileAccess, writesParts = false)

    /**
     * [restore] as above. With [writesParts], a file every game's saves sit in (an Xbox
     * hard-disk image) gets only the parts that change, through [SigilPartFileAccess.writeAt],
     * which [fileAccess] must then implement; docs/sync.md, "Writing and removing", says what a
     * restore stopped part way leaves. Without it, files are written whole. writesParts has no
     * default, so a call that leaves it out takes the overload above, whose shape callers
     * compiled before it existed still link against.
     */
    fun restore(
        unit: ByteArray,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        overwriteLocal: Boolean = false,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess,
        writesParts: Boolean
    ): SigilSyncResult =
        restore(unit, game, core, contentPath, saveRoot, listing, options, gameIds, state, overwriteLocal,
            claimed, companions, repair, profile, fileAccess, writesParts, unitName = null)

    /**
     * [restore] as above, given the file name the unit was stored under: [unitName], as RomM
     * reports it (its file_name). The name is a hint: it places a save (a lone N64 pak, a Saturn,
     * Sega CD or Dreamcast volume off the main device) or picks N64 SRAM's and flash's byte order,
     * and never decides what kind of save the unit holds. A null [unitName] places a lone pak in
     * pak 1 and a raw volume on the main device, as the overloads above do. unitName has no
     * default, so the overloads callers compiled before it existed keep their shape.
     */
    fun restore(
        unit: ByteArray,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        overwriteLocal: Boolean = false,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess,
        writesParts: Boolean = false,
        unitName: String?
    ): SigilSyncResult {
        require(!writesParts || fileAccess is SigilPartFileAccess) { "writesParts needs a SigilPartFileAccess" }
        return sync(UnitSource.Bytes(unit), game, core, contentPath, saveRoot, listing, options, gameIds, state,
            overwriteLocal, claimed, companions, repair, profile, writesParts, fileAccess, unitName)
    }

    /**
     * [restore], with the unit read from [unitFile] instead of memory. On a layout with profiles,
     * given a [SigilStreamFileAccess], each member goes to [SigilStreamFileAccess.writeFrom] as a
     * stream over the file and is read back in pieces, so no member and no unit is held whole;
     * other units are read whole, as [restore] reads them. Raises what [restore] raises, and
     * [SigilException.IO] when [unitFile] won't open. [writesParts] is [restore]'s.
     */
    fun restoreFrom(
        unitFile: java.io.File,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        overwriteLocal: Boolean = false,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess,
        writesParts: Boolean = false
    ): SigilSyncResult =
        restoreFrom(unitFile, game, core, contentPath, saveRoot, listing, options, gameIds, state,
            overwriteLocal, claimed, companions, repair, profile, fileAccess, writesParts, unitName = null)

    /** [restoreFrom], given the name the unit was stored under, as the [restore] that takes unitName reads it. */
    fun restoreFrom(
        unitFile: java.io.File,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>? = null,
        options: Map<String, String> = emptyMap(),
        gameIds: List<String> = emptyList(),
        state: ByteArray? = null,
        overwriteLocal: Boolean = false,
        claimed: List<String> = emptyList(),
        companions: List<SigilCompanion> = emptyList(),
        repair: Boolean = false,
        profile: String? = null,
        fileAccess: SigilFileAccess = PosixFileAccess,
        writesParts: Boolean = false,
        unitName: String?
    ): SigilSyncResult {
        require(!writesParts || fileAccess is SigilPartFileAccess) { "writesParts needs a SigilPartFileAccess" }
        return sync(UnitSource.FromFile(unitFile.absolutePath), game, core, contentPath, saveRoot, listing, options,
            gameIds, state, overwriteLocal, claimed, companions, repair, profile, writesParts, fileAccess,
            unitName)
    }

    /** Where a sync's unit comes from or goes to: memory, or a file by its path. */
    private sealed interface UnitSource {
        class Bytes(val unit: ByteArray?) : UnitSource
        class ToFile(val path: String?) : UnitSource
        class FromFile(val path: String) : UnitSource
    }

    private fun sync(
        source: UnitSource,
        game: SigilResult,
        core: String,
        contentPath: String,
        saveRoot: String,
        listing: List<String>?,
        options: Map<String, String>,
        gameIds: List<String>,
        state: ByteArray?,
        overwriteLocal: Boolean,
        claimed: List<String>,
        companions: List<SigilCompanion>,
        repair: Boolean,
        profile: String?,
        writesParts: Boolean,
        fileAccess: SigilFileAccess,
        unitName: String? = null
    ): SigilSyncResult {
        val (root, picked) = rooted(core, saveRoot, profile)
        val paths = (listing ?: listSaveRoot(root, core, fileAccess)).toTypedArray()
        val platform = game.platformSlug
        val titleId = game.titleId.ifEmpty { null }
        val rawSerial = game.rawSerial.ifEmpty { null }
        val saveId = game.saveId.ifEmpty { null }
        val keys = options.keys.toTypedArray()
        val values = options.values.toTypedArray()
        val ids = gameIds.toTypedArray()
        val names = claimed.toTypedArray()
        val companionIds = companions.map { it.gameIds.toTypedArray() }.toTypedArray()
        return when (source) {
            is UnitSource.Bytes -> nativeSync(source.unit, root, core, platform, contentPath, titleId, rawSerial,
                saveId, game.features, game.platformFields, keys, values, paths, ids, state, overwriteLocal,
                names, companionIds, repair, picked, writesParts, fileAccess, unitName)
            is UnitSource.ToFile -> nativeCollectTo(source.path, root, core, platform, contentPath, titleId, rawSerial,
                saveId, game.features, game.platformFields, keys, values, paths, ids, state, overwriteLocal,
                names, companionIds, repair, picked, writesParts, fileAccess, unitName)
            is UnitSource.FromFile -> nativeRestoreFrom(source.path, root, core, platform, contentPath, titleId,
                rawSerial, saveId, game.features, game.platformFields, keys, values, paths, ids, state,
                overwriteLocal, names, companionIds, repair, picked, writesParts, fileAccess, unitName)
        }
    }

    /** The saves on the memory card at [path]. The card format is detected from its content. */
    fun listCard(path: String, fileAccess: SigilFileAccess = PosixFileAccess): SigilCardListing {
        val slash = path.lastIndexOf('/')
        val root = if (slash > 0) path.substring(0, slash) else if (slash == 0) "/" else "."
        return nativeListCard(root, path.substring(slash + 1), fileAccess)
    }

    /**
     * Repairs what the memory card at [path] proves about itself and reports the rest as
     * unrecoverable, for a card collect refused with [SigilException.DAMAGED]. Writes nothing:
     * write [SigilCardRepair.data] back if you choose, keeping the original, then collect again.
     */
    fun repairCard(path: String, fileAccess: SigilFileAccess = PosixFileAccess): SigilCardRepair {
        val slash = path.lastIndexOf('/')
        val root = if (slash > 0) path.substring(0, slash) else if (slash == 0) "/" else "."
        return nativeRepairCard(root, path.substring(slash + 1), fileAccess)
    }

    /** Subfolders under the save root a layout writes into, so the caller knows what to list. */
    fun layoutSubdirs(layout: String): List<String> = nativeLayoutSubdirs(layout).toList()

    /**
     * The layout rows for [platform] (a slug, aliases accepted), or every row when it is null: the
     * libretro default row first, then each row limited to that platform and each row that applies
     * to any.
     */
    fun layouts(platform: String? = null): List<SigilLayout> = nativeLayouts(platform)

    /**
     * Root-relative paths of the files directly in [root] plus those under the layout's
     * subfolders, the listing [locateSaves] expects. On a layout with profiles whose base sits
     * below [root], the subfolders under each such base; there an empty folder is listed too, its
     * path ending in '/'. Raises [SigilException] with
     * [SigilException.IO] when [fileAccess] fails to list a folder. With [PosixFileAccess] the
     * C library lists the folder itself (sigil.h, "Save folders") and leaves out a link that
     * leads outside [root]; another [SigilFileAccess], such as one over Android's
     * DocumentsContract, is walked here through [SigilFileAccess.list].
     */
    fun listSaveRoot(root: String, layout: String, fileAccess: SigilFileAccess = PosixFileAccess): List<String> {
        if (fileAccess === PosixFileAccess) return nativeListSaveRoot(root, layout).toList()
        val out = ArrayList<String>()
        entries(fileAccess, root, "")?.forEach { if (!it.isDirectory) out.add(it.name) }
        val top = nativeLayoutTop(layout)
        val bases = if (top != null && entries(fileAccess, root, top) == null) {
            basesBelow(fileAccess, root, top).ifEmpty { listOf("") }
        } else {
            listOf("")
        }
        for (base in bases) {
            layoutSubdirs(layout).forEach { subdir ->
                val relative = if (base.isEmpty()) subdir else "$base/$subdir"
                listRecursive(fileAccess, root, relative, SUBDIR_LIST_DEPTH, top != null, out)
            }
        }
        return out
    }

    /**
     * The folder's entries but the temporary files sigil and [PosixFileAccess] write
     * (`.sigil-<...>.tmp`), as the C save folder leaves them out; null when there is no folder. A
     * failed listing is [SigilException.IO].
     */
    private fun entries(fileAccess: SigilFileAccess, root: String, path: String): List<SigilFileEntry>? = try {
        fileAccess.list(root, path)?.filterNot { !it.isDirectory && isTempName(it.name) }
    } catch (e: Exception) {
        throw SigilException(SigilException.IO, e.message ?: "can't list $path")
    }

    private fun isTempName(name: String): Boolean =
        name.length > TEMP_PREFIX.length + TEMP_SUFFIX.length && name.startsWith(TEMP_PREFIX) && name.endsWith(TEMP_SUFFIX)

    /** Root-relative folders under [root] that hold the layout's [top] folder. */
    private fun basesBelow(fileAccess: SigilFileAccess, root: String, top: String): List<String> {
        val found = ArrayList<String>()
        fun walk(relative: String, depth: Int) {
            if (depth == 0) return
            entries(fileAccess, root, relative)?.filter { it.isDirectory }?.forEach { child ->
                if (child.name == top) {
                    if (relative.isNotEmpty()) found.add(relative)
                } else {
                    walk(if (relative.isEmpty()) child.name else "$relative/${child.name}", depth - 1)
                }
            }
        }
        walk("", BASE_SEARCH_DEPTH)
        return found
    }

    /** True when the folder at [relative] was read and holds nothing. */
    private fun listRecursive(fileAccess: SigilFileAccess, root: String, relative: String, depth: Int,
                              emptyFolders: Boolean, out: MutableList<String>): Boolean {
        if (depth == 0) return false
        val children = entries(fileAccess, root, relative) ?: return false
        children.forEach { entry ->
            val rel = "$relative/${entry.name}"
            if (!entry.isDirectory) {
                out.add(rel)
            } else if (listRecursive(fileAccess, root, rel, depth - 1, emptyFolders, out) && emptyFolders) {
                out.add("$rel/")
            }
        }
        return children.isEmpty()
    }

    private const val SUBDIR_LIST_DEPTH = 12
    private const val BASE_SEARCH_DEPTH = 5
    private const val TEMP_PREFIX = ".sigil-"
    private const val TEMP_SUFFIX = ".tmp"
}
