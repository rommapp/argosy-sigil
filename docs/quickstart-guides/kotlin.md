# Kotlin

`com.nendo.sigil.Sigil` from `bindings/android`. Every call blocks on
I/O; run it on `Dispatchers.IO`. Failures raise
`SigilException(code: Int, message: String)`, the C error code and
`sigil_strerror` for it. `extract` alone returns null instead.

## 0. Install

Each GitHub release carries `sigil-<tag>-android.aar`, built for
arm64-v8a, armeabi-v7a, x86_64 and x86. Put it in your app module's
`libs/` and depend on the file:

```kotlin
// app/build.gradle.kts
dependencies {
    implementation(files("libs/sigil-v2.0.0-android.aar"))
}
```

To build sigil with your app instead, add the repository as a submodule
checked out at the release tag and include `bindings/android` as a module
([bindings/android/README.md](../../bindings/android/README.md#integrating-into-a-gradle-build)):

```kotlin
// settings.gradle.kts
include(":sigil")
project(":sigil").projectDir = file("sigil/bindings/android")
```

## 1. Identify the game

Once, at import. Skip when the result is already stored.

```kotlin
Sigil.extract(
    path: String,                       // required. Rom file.
    platformSlug: String? = null,       // optional. Slug from identification.md. null sniffs the
                                        //   extension; a bare .iso or .zip needs it.
    prodKeysPath: String? = null,       // optional. Switch prod.keys file.
    prodKeysText: ByteArray? = null,    // optional. Switch prod.keys contents. Wins over prodKeysPath.
    headerKey: ByteArray? = null,       // optional. Switch header key, 32 bytes. Wins over both.
    filenameFallback: Boolean = true,   // optional. Scan the file name when the binary gives nothing;
                                        //   source reports which happened.
    allow3dsHomebrew: Boolean = false,  // optional.
): SigilResult?                         // null when nothing identified the file.
                                        //   extractOrThrow: same inputs, raises SigilException instead.
```

```kotlin
SigilResult(
    titleId: String,                      // "" on gb, gbc, gba, snes. A Switch update or DLC gives its game's id.
    rawSerial: String,                    // As found in the binary; a Switch update's or DLC's own id.
    saveId: String,                       // On-disk name the emulator keys the save by. "" on gb, gbc, gba, snes.
    platformSlug: String,
    source: Source,                       // Binary, Filename.
    usage: Usage,                         // FolderExact, FolderPrefix, FileExact, FilePrefix, FolderSplit.
                                          //   identification.md, "usage", says how to apply saveId for each.
    experimental: Boolean,
    switchContentType: SwitchContentType, // Unknown, Application, Patch, Addon.
    titleVersion: Long,                   // Switch only.
    features: Int,                        // Bit set. FEATURE_RTC: cart has a clock. hasRtc reads it. FEATURE_GBA_*: a GBA cart's save chip. FEATURE_SAVES_DECLARED, _ACCOUNT_SAVE, _DEVICE_SAVE: a Switch game's saves.
    n64Header: String,                    // N64 only. The cart's name; "" when not plain ASCII.
    n64Md5: String,                       // N64 only. The ROM's MD5 in .z64 byte order, uppercase.
    n64Md5N64: String,                    // N64 only. The same in .n64 byte order, as Project64 hashes it.
    n64Sha256: String,                    // N64 only. The ROM's SHA-256 in .z64 byte order, uppercase.
    n64Gopher64Name: String,              // N64 only. The name Gopher64 puts before that hash.
    xboxSignatureKey: String,             // Xbox only. The disc's key for the game's saves, in hex.
    headerTitle: String,                  // Dreamcast, Saturn, Sega CD. The game's name in the disc header.
    genesisRamType: Long,                 // Genesis. The header's backup RAM type, bytes 0x1B2-0x1B3.
    genesisRamStart: Long,                // Genesis. The backup RAM's first address.
    genesisRamEnd: Long,                  // Genesis. The backup RAM's last address.
    discNumber: Int,                      // Which disc of its set, from 1, as the disc's header says; 0 if not.
    discCount: Int,                       // How many discs the set has, as the header says; 0 if not.
)
```

For an N64 ROM, `extract` reads the whole file to fill the two MD5s; the
standalone N64 emulators name saves from them.

An `.m3u` of a disc platform gives its first disc's result. Every disc's
id goes in `gameIds` at sync time
([playlists](../identification.md#playlists)):

```kotlin
Sigil.extractDiscs(
    path: String,                       // required. An .m3u, or any rom extract takes.
    platformSlug: String? = null,       // as for extract; the rest of extract's options follow.
): List<SigilResult>                    // One per disc, in the playlist's order. Raises what extractOrThrow
                                        //   raises for the first disc; a later disc that can't be read
                                        //   gives platform "auto" and every id "".
```

A Switch XCI or NSP needs keys unless it carries a ticket: without them
`extractOrThrow` gives the game its tickets name, or raises
`SigilException.NEEDS_KEY` when they name none, and with keys that don't
open the content (a key file older than the dump, or a wrong header key)
`KEYS_INCOMPATIBLE`; `extract` returns null for both.

Store `titleId`, `saveId`, `rawSerial`, `platformSlug`, `features`,
for N64 the `n64*` fields, for Xbox `xboxSignatureKey`, and for Dreamcast, Saturn and Sega CD
`headerTitle` ([shared product numbers](../identification.md#shared-product-numbers)), and for Genesis the `genesisRam*` fields
Pizza Boy SC's saves need ([genesis](../platforms/genesis.md#pizza-boy-sc)). Rebuild the result from them later, or
build one for a platform sigil cannot extract (Nintendo DS returns null):

```kotlin
SigilResult.persisted(
    platformSlug: String,     // required. Slug from identification.md, or nds, fds.
    titleId: String,          // required. Stored titleId, or "" when the platform has none.
    saveId: String,           // required. Stored saveId, or "" when the platform has none.
    features: Int,            // required. Stored features, or 0.
    rawSerial: String = "",   // optional. Stored rawSerial; pcsx_rearmed's serial cards are named from it.
    n64Header: String = "",   // optional. The stored N64 fields; the standalone N64 emulators'
    n64Md5: String = "",      //   saves are named from them.
    n64Md5N64: String = "",
    n64Goodname: String = "", // optional. mupen64plus's goodname for the ROM; restore then names its
                              //   first save. See save-units.md, {m64p_save_name}.
    n64Sha256: String = "",
    n64Gopher64Name: String = "",
    xboxSignatureKey: String = "", // optional. The stored Xbox field; xbased's saves need it, and
                              //   saves locked to a console do to move to another.
    headerTitle: String = "",     // optional. The stored disc header's name, kept with the result.
    genesisRamType: Long = 0,     // optional. The stored Genesis backup RAM entry, kept with the result.
    genesisRamStart: Long = 0,
    genesisRamEnd: Long = 0,
): SigilResult
```

When the file can't be read but the game's serial is known (RomM's
`title_id`), build the result from the serial; `source` is `Source.Id`. See
[identification.md](../identification.md#known-ids) for the forms it reads:

```kotlin
Sigil.resultFromId(
    platformSlug: String,  // required. Slug from identification.md; not "auto".
    gameId: String,        // required. The whole serial: "SLUS-20152", "ULUS10064", a 16-hex title id;
                           //   for saturn and segacd the stored titleId, as written.
): SigilResult             // throws SigilException(NOT_FOUND) when the pattern doesn't read all of it
```

## 2. Locate the saves

At sync time. No save is read.

```kotlin
Sigil.locateSaves(
    game: SigilResult,                          // required. Step 1.
    core: String,                               // required. Layout id of the emulator running the game;
                                                //   see below.
    contentPath: String,                        // required. The path you handed the emulator, verbatim:
                                                //   rom, .m3u, .cue, .chd, or archive.zip#member.ext when a
                                                //   member was loaded. Only the file name part is used.
    saveRoot: String? = null,                   // optional. Directory the emulator writes this game's save
                                                //   into. RetroArch: savefile_directory, plus the core-named
                                                //   subfolder when sort_savefiles_enable is on. Sigil lists
                                                //   it and the subfolders the core writes into.
    listing: List<String>? = null,              // optional. Instead of saveRoot: every file directly in the
                                                //   root plus every file under layoutSubdirs(core), twelve
                                                //   levels deep, as root-relative / paths. listSaveRoot
                                                //   builds this.
    options: Map<String, String> = emptyMap(),  // optional. Core option key to value, the strings the core
                                                //   defines and RetroArch writes to <core>.opt, never display
                                                //   labels: "genesis_plus_gx_system_bram" to "per game".
                                                //   Pass all of them; only the keys the row names are read.
    profile: String? = null,                    // optional. Layouts with profiles: the profile whose saves
                                                //   to take, by SigilProfile.id.
    fileAccess: SigilFileAccess = PosixFileAccess,  // optional. How sigil reaches the files; see File
                                                //   access below.
): SigilSaveUnit                                // Hashes empty, except on a layout with profiles given a
                                                //   saveRoot, where sigil reads the profile list and fills
                                                //   them.
```

`core` names the emulator, because each keeps its saves differently. For
a libretro core, pass the core's name without `_libretro`
(`genesis_plus_gx`, `mednafen_psx_hw`). For a standalone emulator, pass
its layout id (`dolphin_standalone`, `pcsx2_standalone`, `eden`).
[platforms/](../platforms/README.md#layouts) lists every id with its
emulator. An id with no row gets the libretro default (`<stem>.srm`, plus
`<stem>.rtc` when the cart has a clock), which fits an unlisted libretro
core but names nothing an unlisted standalone emulator writes.

If `alternates` is not empty, the root holds this game's saves under
other option values, such as Beetle Saturn's `.bkr` from a build older
than its save-method option. Ask the user, or call again with each
alternate's `options`; sigil never picks one itself.

A listing you build yourself has to recurse the way `listSaveRoot` does,
into folders as well as files. Sigil tells a PCSX2 folder card from a file
card by its contents: `memcards/Mcd001.ps2` is a folder card when the
listing holds paths below it (`memcards/Mcd001.ps2/_pcsx2_superblock`), and
a file card when it is listed alone.

On a folder layout (the Switch, Wii U, PS Vita, PS3, PSP and 3DS
emulators; [platforms/](../platforms/README.md#layouts) lists them),
`saveRoot` may be any folder around the emulator's own: its base (the
folder holding `nand/`, `bis/`, `mlc01/`, `ux0/`, `dev_hdd0/`, `PSP/` or
`sdmc/`), a folder above it, or one inside it such as a profile's save
folder. Sigil re-roots at the base and takes the profile the root lies in.
Member paths are then relative to the base, which `saveBase` returns.
[save-units.md](../save-units.md#profiles) has the folders and the profile rules.

With two or more profiles and none picked, `collect` and `restore` raise
`SigilException.AMBIGUOUS`. If you don't know which profile the user plays
as, ask them: `listProfiles(core, saveRoot)` lists the emulator's profiles
without a game, and the exception's `profiles` holds the same list. Pass
the answer as `profile` and keep it per user.

```kotlin
SigilSaveUnit(
    key: String,                        // Stem, or saveId for folder layouts.
    shape: Shape,                       // Single, Multi, Folder. None when nothing is there.
    members: List<SigilSaveMember>,     // Files present.
    expected: List<SigilSaveMember>,    // Files the core should have written but has not: every applicable
                                        //   primary, plus the rtc file when the cart has a clock.
    unkeyed: List<String>,              // Root files shared by every game. Never bundle them.
    artifact: String,                   // File name the upload travels under.
    contentHash: String,                // "" until step 3.
    identityHash: String,               // "" until step 3.
    alternates: List<SigilSaveAlternate>, // Listed files other option values would take.
)

SigilSaveAlternate(
    path: String,                 // Root-relative.
    shared: Boolean,              // A file every game shares.
    options: Map<String, String>, // The values that take it; pass them as options to read it.
)

SigilSaveMember(
    path: String,      // Root-relative.
    entry: String,     // Archive entry name.
    role: Role,        // Primary, Sidecar, Rtc.
    present: Boolean,
    area: Area,        // Account or Device on a layout with profiles, None elsewhere.
)
```

## 3. Hash the saves

When you need to compare with the server.

```kotlin
Sigil.hashSaves(
    saves: SigilSaveUnit,   // required. Step 2.
    saveRoot: String,       // required. Directory its paths are relative to.
    fileAccess: SigilFileAccess = PosixFileAccess,  // optional.
): SigilSaveUnit            // Same unit with contentHash and identityHash filled.
                            //   Raises SigilException (I/O code) when a member cannot be opened.
```

```kotlin
contentHash: String     // What RomM stores for the artifact and compares against.
identityHash: String    // The same over the saves alone, leaving out the clock file.
```

Compare `contentHash` with RomM's. `identityHash` is sigil's own: RomM
never sees it, and sync's `changed` is already built on it, so a clock
that ticked doesn't read as a new save. Most clients never read it.

## Upload and restore

`collect` and `restore` (see [Sync](#sync)) build and unpack the
artifact for you. One round trip, with `romm` and `store` standing for
your own server client and storage, on `Dispatchers.IO`:

```kotlin
val core = "pcsx_rearmed"
val content = "Chrono Cross (USA).cue"
val root = "/storage/emulated/0/RetroArch/saves/psx"

// After the game closes: collect, upload what changed, then keep the state.
val collected = Sigil.collect(game, core, content, root, state = store.state(game))
val data = collected.data
if (collected.changed && data != null) {
    romm.uploadSave(game, collected.artifact, data, collected.contentHash)
    store.setState(game, collected.state)     // only once the upload succeeded
}

// Before the next launch: put the server's save back.
val unit = romm.downloadSave(game)
val restored = try {
    Sigil.restore(unit, game, core, content, root, state = store.state(game))
} catch (e: SigilException) {
    when (e.code) {
        // The saves on disk changed since the last sync. Ask the user, then:
        SigilException.CONFLICT ->
            Sigil.restore(unit, game, core, content, root, state = store.state(game), overwriteLocal = true)
        // More than one profile could take the saves. Ask which is theirs:
        SigilException.AMBIGUOUS ->
            Sigil.restore(unit, game, core, content, root, state = store.state(game),
                profile = askUser(e.profiles).id)
        else -> throw e
    }
}
store.setState(game, restored.state)
```

Upload `data` under the name `artifact`; RomM computes the same
`contentHash`. Pass back the `state` the last call returned every time,
so sigil can tell a local change from its own last restore.

### Without collect and restore

`locateSaves` doesn't build an upload. It gives you `members`, the files
that make up the game's save, and you package them yourself:

1. Upload by `shape`. `Single`: send the one member's file as it is.
   `Multi`: zip the members yourself, each stored at the zip's root
   under its `entry`. `Folder`: zip the `key` folder so entries read
   `<key>/<file>`. Name the upload `artifact`.
2. Compare with RomM by the `contentHash` from step 3; it matches what
   RomM computes for that upload.
3. To restore, unpack the artifact yourself. `Single`: write it to the
   member's `path`. `Multi`: write each zip entry to the `path` of the
   member with that `entry`. `Folder`: unzip into the key folder's
   parent. When the emulator hasn't created a primary yet, `expected`
   gives its `path`.

This path writes whole files, so it can't merge a game's saves into a
shared memory card or a profile folder the way `restore` does. Use
`collect` and `restore` wherever they cover the system. Hash rules:
[save-units.md](../save-units.md#hash).

## Sync

`collect` gathers one game's saves into the unit that travels to RomM;
`restore` puts a unit back and reads it back, removing files where a save
folder holds a save the unit lacks. PS1 and PS2 memory cards, PCSX2 folder
cards, GameCube cards and Dolphin's GCI folder, Saturn and Sega CD backup RAM,
Dreamcast VMUs, the save folders the yuzu forks, Cemu, Vita3K and RPCS3
keep per user profile, and PSP save folders work today. `restore` raises `SigilException`
with code `SigilException.NOT_FOUND` for a unit holding none of the game's
saves, and carries other games' saves inside a card unit onto a card holding
none of their id. The rules every system
shares are in [sync.md](../sync.md); what a unit holds, how Saturn and Sega CD
saves find their owner, and how genesis_plus_gx's region file is picked are
on each system's page under [platforms/](../platforms/README.md). For Saturn and Sega CD, build the
game with `SigilResult.persisted("saturn", "", "", 0)` or `("segacd", ...)`.

```kotlin
Sigil.collect(
    game: SigilResult, core: String, contentPath: String, saveRoot: String,
    listing: List<String>? = null,          // Root-relative paths; null lists saveRoot.
    options: Map<String, String> = emptyMap(),
    gameIds: List<String> = emptyList(),    // Every id the game's saves may carry: all discs of a set,
                                            //   which Sigil.extractDiscs reads from the playlist.
    state: ByteArray? = null,               // What the last call returned for this platform and emulator.
    claimed: List<String> = emptyList(),    // Saturn, Sega CD, Dreamcast: names from `unowned` the user gave this game.
                                            //   Xbox: files CRYPTO named, to copy as they are.
    companions: List<SigilCompanion> = emptyList(),   // Games whose saves this game reads, carried in its unit on a card.
    repair: Boolean = false,                // Rebuild what SigilException.DAMAGED named, where sigil can.
    profile: String? = null,                // Layouts with profiles: the profile whose saves to take.
    fileAccess: SigilFileAccess = PosixFileAccess,   // How sigil reads, writes and removes the files.
): SigilSyncResult

Sigil.restore(unit: ByteArray, /* same inputs */, overwriteLocal: Boolean = false,
              writesParts: Boolean = false,                    // writesParts: an Xbox drive image's changed
                                                               //   parts alone, through a SigilPartFileAccess.
              unitName: String?): SigilSyncResult              // unitName: the file name RomM stored the unit
                                                               //   under, a placement and byte-order hint
                                                               //   (sync.md); the overloads without it put a
                                                               //   lone pak in pak 1, a raw volume on the
                                                               //   main device.

Sigil.collectTo(into: File?, /* collect's inputs */): SigilSyncResult
                                // The unit goes to `into`, created or emptied, and is synced to storage
                                //   before this returns; `into` is deleted when it raises. null: hash
                                //   alone, writing nothing. data is null either way; unitSize is the
                                //   unit's length, or hash-only its length with every file stored.
                                //   UNSUPPORTED_FORMAT for a unit that would reach 4 GiB.

Sigil.restoreFrom(unitFile: File, /* restore's inputs */): SigilSyncResult
                                // restore, reading the unit from a file. IO when it won't open.

class SigilCompanion(
    gameIds: List<String>,      // The companion's ids, as for gameIds.
)

class SigilOtherId(
    id: String,                 // An id on the game's own card, neither the game's nor a companion's.
    saves: Int,                 // The saves on the card that carry it.
)

class SigilSyncResult(
    artifact: String,           // collect: file name the unit travels under; "" from restore.
    shape: SigilSaveUnit.Shape, // Of the unit collect built, or restore received.
    data: ByteArray?,           // collect: the unit. null when the game has no saves.
    contentHash: String,        // RomM content_hash of the unit collect built, or restore received.
    identityHash: String,       // Over the game's saves themselves; placement, timestamps and carried
                                //   saves don't move it.
    changed: Boolean,           // identityHash differs from the last sync.
    state: ByteArray,           // Store it once the upload succeeded; pass it back next time.
    unowned: List<String>,      // Saturn, Sega CD, Dreamcast: the saves on a shared volume no owner rule
                                //   gives a game, escaped as SigilCardEntry.name is. They stay on the
                                //   volume; pass them to `claimed` as they are.
    unownedChanged: Int,        // How many names at the front of unowned are new or rewritten since
                                //   the last collect.
    restoreAgain: Boolean,      // The saves the last restore wrote were overwritten, or it
                                //   stopped with some files written. Restore again instead of
                                //   uploading.
    otherIds: List<SigilOtherId>, // collect, card platforms: other ids on the game's own card.
    profiles: List<SigilProfile>,   // Layouts with profiles: every profile the emulator lists.
    profile: String,            // The profile whose saves were taken or written; "" for none.
    alternates: List<SigilSaveAlternate>, // Listed files other option values would take, as on SigilSaveUnit.
    hardcoreMarker: Boolean,    // Restore: the unit ended in Argosy's legacy hardcore marker.
    makerProfile: String,       // The profile the account saves' own records name as their maker
                                //   (a Xenia Canary save's header); "" when they name none or differ.
    unitSize: Long,             // Collect: the unit's length, written or not; 0 when the game has no saves.
)

data class SigilProfile(
    id: String,                 // As its save folder is named.
    name: String,               // The nickname; "" when the emulator keeps none.
)
```

A companion's saves on a card travel in the game's unit beside the game's
own, outside its identity, and go back only where no save of their id is
there; [sync.md](../sync.md#companions) has the rules.

A save too large to hold in memory (a folder of a gigabyte) syncs through
files: `collectTo(null, ...)` to compare hashes, `collectTo(file, ...)` to
write the unit for upload, and `restoreFrom(file, ...)` for a unit
downloaded to a file. On a layout with profiles, with a
`SigilStreamFileAccess` (see [File access](#file-access)), sigil then
reads and writes each save file in pieces and never holds a file or the
unit whole. [sync.md](../sync.md#large-saves) has the rules.

### Refusals

`restore` writes nothing when it raises `SigilException` with one of
these codes. `collect` raises `DAMAGED`, `AMBIGUOUS`, `CRYPTO`,
`NEEDS_KEY`, `IO` and `INVALID_ARG` naming an option the same way. The exception's `problem`
names the save, member, files or option at fault when there is one, each
line escaped as `SigilCardEntry.name` is.
[sync.md](../sync.md#refusals) has when each one happens.

| Code | Meaning |
|---|---|
| `CONFLICT` | the saves under `saveRoot` changed since the last sync; pass `overwriteLocal = true` once the user agrees |
| `UNCOLLECTED` | the shared volume `problem` names changed since the last collect or restore; collect for the game that ran last first. A volume with no record in `state` never refuses this way |
| `NO_SPACE` | the saves don't fit; `blocksShort` says by how much |
| `REGION` | a carried save is from another region |
| `NO_TARGET` | the unit holds a volume or member with no file to go in |
| `AMBIGUOUS` | more than one card file or profile could take the saves; `profiles` lists the profiles, so ask the user and pass the choice |
| `DAMAGED` | a file the saves are in is damaged; pass `repair = true` once the user agrees |
| `EXISTS` | Dolphin's GCI folder has no free name for a new save, or saves on a shared volume that aren't the game's have a unit save's name; `problem` lists them, one per line. Ask the user and pass the game's in `claimed` |
| `CRYPTO` | an Xbox save has to be signed again for the emulator and sigil can't find every signature in the files `problem` lists, one per line; the game may refuse them. Pass them in `claimed` once the user says to copy them as they are |
| `NEEDS_KEY` | on Xbox, a key to sign the saves again is missing: `problem` names the result's `xbox_signature_key` or the option `eeprom_path` |
| `IO` | a file the listing holds won't open, or a member's path would leave the root |
| `INVALID_ARG` | with `problem` set, the emulator needs a setting the call didn't pass and has no default for (`xemu`'s `hdd_path`); ask the user and pass it in `options` |

## Memory cards

List the saves on a memory card or backup RAM volume: PS1 cards (the raw
card as `.mcr`, `.mcd` or `.srm`, DexDrive `.gme`, PSP or Vita `.vmp`),
PS2 `.ps2` file cards, GameCube raw cards, Dreamcast VMUs, and Saturn and
Sega CD backup RAM. Sync doesn't need it; it's for showing the user
what a card holds.

```kotlin
Sigil.listCard(
    path: String,               // required. The card file. Its format is detected from the content.
    fileAccess: SigilFileAccess = PosixFileAccess,  // optional. Reads the card as (folder, name).
): SigilCardListing             // Raises SigilException with UNSUPPORTED_FORMAT when the file is
                                //   not a card sigil reads.

data class SigilCardListing(
    format: Format,             // Ps1Raw, Ps1Gme, Ps1Vmp, Ps2, GamecubeRaw, DreamcastVmu, SaturnBackup,
                                //   SegacdBram.
    totalBlocks: Int,
    freeBlocks: Int,            // Blocks a new save can use.
    freeSlots: Int,             // Directory slots a new save can use.
    corruptCount: Int,          // Saves left out because their block chain is broken.
    entries: List<SigilCardEntry>,         // Live saves, in directory order.
    corruptEntries: List<SigilCardEntry>,  // The left-out saves the card still names; blocks is 0.
)

data class SigilCardEntry(
    name: String,               // As stored on the card, e.g. "BASLUSP01041USCHRO00". Bytes outside
                                //   printable ASCII, and '%', read as %XX.
    ownerId: String,            // The game id the save carries, as extract reports it: PS1 and PS2
                                //   "SLUS-01041", GameCube "47465A45". "" when the format has none.
    blocks: Int,                // In the card's own block size.
    firstBlock: Int,
)
```

### Repairing a damaged card

When collect throws `SigilException` with `DAMAGED` for a card holding a
corrupt save, pass the file `problem` names to `repairCard`. It fixes what
the card's own records prove and reports the rest; it writes nothing. If
the user agrees, keep the original, write `data` back, and collect again.
What each format repairs is in [sync](../sync.md#damaged-files).

```kotlin
Sigil.repairCard(
    path: String,               // required. The card file.
    fileAccess: SigilFileAccess = PosixFileAccess,  // optional. Reads the card as (folder, name).
): SigilCardRepair              // Throws what listCard throws for a file that isn't a card.

class SigilCardRepair(
    format: SigilCardListing.Format,  // As SigilCardListing has it.
    data: ByteArray?,           // The whole card with every repair applied, in the form it was read;
                                //   null when nothing was repaired.
    entries: List<SigilCardRepairEntry>,  // Everything damaged, repaired or not.
)

data class SigilCardRepairEntry(
    name: String,               // The save, as corruptEntries names it; "" for the card's own structures.
    ownerId: String,
    firstBlock: Int,
    damage: Damage,             // ChainUnwritten, CopyDamaged (repairable), or Chain, ChainBroken,
                                //   SizeMismatch, BlocksShared, BlocksInUse, ChecksumMismatch,
                                //   Unverifiable.
    repaired: Boolean,
)
```

## File access

Every call that touches files reads, writes, lists and removes them
through a `SigilFileAccess`. The default, `PosixFileAccess`, uses
`java.io.File`. On Android 11 and later an app can't open files under
another app's `Android/data` that way, even with storage permission, so
pass your own implementation: a DocumentsContract layer or a root shell.

```kotlin
interface SigilFileAccess {
    fun list(root: String, path: String): List<SigilFileEntry>?   // The folder's entries; null when no
                                                                  //   folder is there.
    fun read(root: String, path: String): ByteArray?              // The whole file; null when unreadable.
    fun write(root: String, path: String, data: ByteArray): Boolean   // Makes the folders above it.
    fun remove(root: String, path: String): Boolean               // A path ending in / is a folder sigil
                                                                  //   emptied first.
}

interface SigilPartFileAccess : SigilFileAccess {
    fun writeAt(root: String, path: String, offset: Long,         // Writes data at a byte offset of a file
                data: ByteArray): Boolean                         //   that is there, growing it when the
                                                                  //   range ends past its end; returns once
                                                                  //   the bytes are stored.
}

interface SigilStreamFileAccess : SigilFileAccess {
    fun open(root: String, path: String): SigilReadable?          // Used instead of read for every file;
                                                                  //   null when it can't be opened. Sigil
                                                                  //   closes what it gets.
    fun writeFrom(root: String, path: String,                     // Used instead of write for each member a
                  source: SigilReadable): Boolean                 //   restore puts on a layout with profiles:
                                                                  //   read source from 0 to its size, with
                                                                  //   write's contract. source can't be read
                                                                  //   after this returns.
}

interface SigilRenameFileAccess : SigilFileAccess {
    fun rename(root: String, from: String, to: String): Boolean   // Moves from over to, both in one folder,
                                                                  //   in one step; a move that fails leaves
                                                                  //   both as they were.
}

interface SigilFolderFileAccess : SigilFileAccess {
    fun makeFolder(root: String, path: String): Boolean           // Makes the folder and those above it;
                                                                  //   true when it is there already. Without
                                                                  //   this interface a restore leaves out
                                                                  //   the empty folders a save carries.
}

interface SigilReadable : Closeable {
    val size: Long
    fun read(position: Long, buffer: ByteArray, offset: Int,      // Up to length bytes at position; how many
             length: Int): Int                                    //   it read, or -1 at the end.
}

data class SigilFileEntry(name: String, isDirectory: Boolean)
```

`PosixFileAccess` implements `SigilStreamFileAccess`; `writeFrom` writes a
temporary file beside the target and renames it over, so a source that
fails part way leaves the file as it was.

A call given `PosixFileAccess`, the default, doesn't call its methods: the
C library opens the save root as a save folder, which lists it, reads it,
writes each file through a temporary file renamed over it, and refuses a
path or link that leads outside the root
([sync.md, Save folders](../sync.md#save-folders)). Any other
`SigilFileAccess` is walked and called from Kotlin as described here,
since Android's storage access framework names files by URI, not path.

A restore through a `SigilRenameFileAccess`, as `PosixFileAccess` is,
changes every file or none: it writes each to `.sigil-stage-<n>.tmp`
beside it, reads it back, and renames them all only once every one is
written. Without `rename` it writes each file in place, so a failure part
way leaves some new and some old. Either way a write that fails raises
`SigilException.IO` with `problem` naming the file and `state` to store as
after a restore that succeeded; when files had changed, the next collect
sets `restoreAgain` ([sync](../sync.md#writing-and-removing)). The
listing leaves out files named `.sigil-<...>.tmp`, so a write a killed
process never finished isn't collected.

A restore writes whole files. `restore(..., writesParts = true)` with an
access that implements `SigilPartFileAccess`, as `PosixFileAccess` does,
gets an Xbox drive image's changed parts alone, which is the only way an
image over 2 GiB restores ([sync](../sync.md#writing-and-removing)).

Each call gets the save root as you passed it and a path relative to it:
`/`-separated, never starting with `/`, never holding a `..` segment, and
`""` for the root itself. `list` must name folders as well as files,
since sigil recurses into them. A call that throws, or returns `null` or
`false` for a file that's there, raises `SigilException.IO`; sigil never
takes a failed read as "no saves". `null` from `list` means the folder
doesn't exist, which is not an error.

## Helpers

```kotlin
Sigil.contentStem(contentPath: String): String        // Stem the save is named after.
Sigil.layoutSubdirs(core: String): List<String>       // Subfolders the core writes into.
Sigil.layouts(platform: String? = null): List<SigilLayout>   // Layout rows, their options and
                                                             //   region option.
Sigil.listSaveRoot(root: String, core: String,              // Below root too, where a layout with
    fileAccess: SigilFileAccess = PosixFileAccess): List<String>   //   profiles has its base.
Sigil.saveBase(core: String, path: String): Pair<String, String>   // (base, profile) for a path.
Sigil.listProfiles(core: String, saveRoot: String,            // The emulator's profiles;
    fileAccess: SigilFileAccess = PosixFileAccess): List<SigilProfile>   //   UNSUPPORTED_FORMAT without profiles.
Sigil.platformSlug(slug: String?): String             // Canonical slug, or "auto".
Sigil.loadHeaderKeyFromProdKeys(prodKeysPath: String): ByteArray   // 32 bytes.
Sigil.version(): String
```
