# Dart

`import 'package:argosy_sigil/argosy_sigil.dart';` from `bindings/dart`, a
Flutter FFI plugin for Android, Linux, macOS and Windows. Failures throw a
`SigilException` subclass per C code (`SigilNotFoundException`,
`SigilNeedsKeyException`, `SigilIoException`, ...) with the code on `.code`.

Every call blocks the isolate it runs on, and `collect` and `restore` read
and write whole saves. Run them off the UI isolate:

```dart
final result = await Isolate.run(() => collect(game, core, content, root));
```

## 0. Install

No prebuilt package exists for Dart. The plugin builds sigil from the
repository it sits in, so add sigil to your app as a git submodule at the
release tag and depend on the plugin by path; pub's git dependencies
don't fetch sigil's own submodules:

```sh
git submodule add https://github.com/rommapp/argosy-sigil.git third_party/argosy-sigil
git -C third_party/argosy-sigil checkout v2.2.0
git submodule update --init --recursive third_party/argosy-sigil
```

```yaml
dependencies:
  argosy_sigil:
    path: third_party/argosy-sigil/bindings/dart
```

Android, Linux and Windows build sigil with CMake through Flutter's own
build. macOS builds it from a CocoaPods script phase, which needs `cmake` on
the `PATH` or from Homebrew.

## 1. Identify the game

Once, at import. Skip when the result is already stored.

```dart
SigilResult extract(
  String path, {                 // required. Rom file.
  String platform = 'auto',      // optional. Slug from identification.md. 'auto' sniffs the
                                 //   extension; a bare .iso or .zip needs it.
  String? prodKeysPath,          // optional. Switch prod.keys file.
  String? prodKeysText,          // optional. Switch prod.keys contents. Wins over prodKeysPath.
  Uint8List? headerKey,          // optional. Switch header key, 32 bytes. Wins over both.
  bool filenameFallback = true,  // optional. Scan the file name when the binary gives nothing;
                                 //   source reports which happened.
  bool allow3dsHomebrew = false, // optional.
})                               // Throws when nothing identified the file.
```

```dart
class SigilResult {
  final String titleId;          // "" on gb, gbc, gba, snes. A Switch update or DLC gives its game's id.
  final String rawSerial;        // As found in the binary; a Switch update's or DLC's own id.
  final String saveId;           // On-disk name the emulator keys the save by. "" on gb, gbc, gba, snes.
  final String platformSlug;
  final SigilSource source;      // binary, filename.
  final SigilUsage usage;        // folderExact, folderPrefix, fileExact, filePrefix, folderSplit.
                                 //   identification.md, "usage", says how to apply saveId for each.
  final bool experimental;
  final SigilSwitchContentType switchContentType;  // unknown, application, patch, addon.
  final int titleVersion;        // Switch only.
  final int features;            // Bit set. featureRtc: cart has a clock. hasRtc reads it. featureSavesDeclared, featureAccountSave, featureDeviceSave: a Switch game's saves.
                                 //   featureGba*: a GBA cart's save chip.
  final String n64Header;        // N64 only. The cart's name; "" when not plain ASCII.
  final String n64Md5;           // N64 only. The ROM's MD5 in .z64 byte order, uppercase.
  final String n64Md5N64;        // N64 only. The same in .n64 byte order, as Project64 hashes it.
  final String n64Sha256;        // N64 only. The ROM's SHA-256 in .z64 byte order, uppercase.
  final String n64Gopher64Name;  // N64 only. The name Gopher64 puts before that hash.
  final String xboxSignatureKey; // Xbox only. The disc's key for the game's saves, in hex.
  final String headerTitle;      // Dreamcast, Saturn, Sega CD. The game's name in the disc header.
  final int genesisRamType;      // Genesis. The header's backup RAM type, bytes 0x1B2-0x1B3.
  final int genesisRamStart;     // Genesis. The backup RAM's first address.
  final int genesisRamEnd;       // Genesis. The backup RAM's last address.
  final int discNumber;          // Which disc of its set, from 1, as the disc's header says; 0 if not.
  final int discCount;           // How many discs the set has, as the header says; 0 if not.
}
```

For an N64 ROM, `extract` reads the whole file to fill the two MD5s; the
standalone N64 emulators name saves from them.

An `.m3u` of a disc platform gives its first disc's result. Every disc's
id goes in `gameIds` at sync time
([playlists](../identification.md#playlists)):

```dart
List<SigilResult> extractDiscs(
  String path, {             // required. An .m3u, or any rom extract takes.
  String platform = 'auto',  // as for extract; the rest of extract's options follow.
})                           // One per disc, in the playlist's order. Throws what extract throws for
                             //   the first disc; a later disc that can't be read gives platform
                             //   'auto' and every id ''.
```

A Switch XCI or NSP needs keys unless it carries a ticket: without them
`extract` gives the game its tickets name, or throws
`SigilNeedsKeyException` when they name none, and with keys that don't open
the content (a key file older than the dump, or a wrong header key)
`SigilKeysIncompatibleException`.

Store `titleId`, `saveId`, `rawSerial`, `platformSlug`, `features`, for
N64 the `n64*` fields, for Xbox `xboxSignatureKey`, and for Dreamcast, Saturn and Sega CD
`headerTitle` ([shared product numbers](../identification.md#shared-product-numbers)), and for Genesis the `genesisRam*` fields
Pizza Boy SC's saves need ([genesis](../platforms/genesis.md#pizza-boy-sc)). Rebuild the result from them later, or build
one for a platform sigil cannot extract (Nintendo DS throws):

```dart
SigilResult.persisted({
  required String platformSlug,  // Slug from identification.md, or nds, fds.
  required String titleId,       // Stored titleId, or "" when the platform has none.
  required String saveId,        // Stored saveId, or "" when the platform has none.
  required int features,         // Stored features, or 0.
  String rawSerial = '',         // optional. pcsx_rearmed's serial cards are named from it.
  String n64Header = '',         // optional. The stored N64 fields; the standalone N64
  String n64Md5 = '',            //   emulators' saves are named from them.
  String n64Md5N64 = '',
  String n64Goodname = '',       // optional. mupen64plus's goodname for the ROM; restore then
                                 //   names its first save. See save-units.md, {m64p_save_name}.
  String n64Sha256 = '',
  String n64Gopher64Name = '',
  String xboxSignatureKey = '',  // optional. The stored Xbox field; xbased's saves need it, and
                                 //   saves locked to a console do to move to another.
  String headerTitle = '',       // optional. The stored disc header's name, kept with the result.
  int genesisRamType = 0,        // optional. The stored Genesis backup RAM entry, kept with the result.
  int genesisRamStart = 0,
  int genesisRamEnd = 0,
})
```

When the file can't be read but the game's serial is known (RomM's
`title_id`), build the result from the serial; `source` is `SigilSource.id`.
See [identification.md](../identification.md#known-ids) for the forms it
reads:

```dart
SigilResult resultFromId(
  String platform,  // Slug from identification.md; not 'auto'.
  String gameId,    // The whole serial: 'SLUS-20152', 'ULUS10064', a 16-hex title id;
                    //   for saturn and segacd the stored titleId, as written.
)                   // throws SigilNotFoundException when the pattern doesn't read all of it
```

## 2. Locate the saves

At sync time. No save is read.

```dart
SigilSaveUnit locateSaves(
  SigilResult game,              // required. Step 1.
  String core,                   // required. Layout id of the emulator running the game; see below.
  String contentPath, {          // required. The path you handed the emulator, verbatim: rom, .m3u,
                                 //   .cue, .chd, or archive.zip#member.ext when a member was loaded.
                                 //   Only the file name part is used.
  String? saveRoot,              // optional. Directory the emulator writes this game's save into.
                                 //   RetroArch: savefile_directory, plus the core-named subfolder
                                 //   when sort_savefiles_enable is on. Sigil lists it and the
                                 //   subfolders the core writes into.
  List<String>? listing,         // optional. Instead of saveRoot: every file directly in the root
                                 //   plus every file under layoutSubdirs(core), twelve levels deep,
                                 //   as root-relative / paths. listSaveRoot builds this.
  Map<String, String>? options,  // optional. Core option key to value, the strings the core defines
                                 //   and RetroArch writes to <core>.opt, never display labels:
                                 //   {'genesis_plus_gx_system_bram': 'per game'}. Pass all of them;
                                 //   only the keys the row names are read.
  String? profile,               // optional. Layouts with profiles: the profile whose saves to take,
                                 //   by SigilProfile.id.
})                               // Hashes empty, except on a layout with profiles given a saveRoot,
                                 //   where sigil reads the profile list and fills them.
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

With two or more profiles and none picked, collect and restore throw
`SigilAmbiguousException`. If you don't know which profile the user plays
as, ask them: `listProfiles(core, saveRoot)` lists the emulator's profiles
without a game, and the exception's `profiles` holds the same list. Pass
the answer as `profile` and keep it per user.

```dart
class SigilSaveUnit {
  final String key;                         // Stem, or saveId for folder layouts.
  final SigilSaveShape shape;               // single, multi, folder. none when nothing is there.
  final List<SigilSaveMember> members;      // Files present.
  final List<SigilSaveMember> expected;     // Files the core should have written but has not: every
                                            //   applicable primary, plus the rtc file when the cart
                                            //   has a clock.
  final List<String> unkeyed;               // Root files shared by every game. Never bundle them.
  final String artifact;                    // File name the upload travels under.
  final String contentHash;                 // "" until step 3.
  final String identityHash;                // "" until step 3.
  final List<SigilSaveAlternate> alternates;  // Listed files other option values would take.
}

class SigilSaveAlternate {
  final String path;                        // Root-relative.
  final bool shared;                        // A file every game shares.
  final Map<String, String> options;        // The values that take it; pass them as options to read it.
}

class SigilSaveMember {
  final String path;                        // Root-relative.
  final String entry;                       // Archive entry name.
  final SigilSaveRole role;                 // primary, sidecar, rtc.
  final bool present;
  final SigilSaveArea area;                 // account or device on a layout with profiles, none elsewhere.
}
```

## 3. Hash the saves

When you need to compare with the server.

```dart
SigilSaveUnit hashSaves(
  SigilSaveUnit saves,           // required. Step 2.
  String saveRoot,               // required. Directory its paths are relative to.
)                                // The same unit with contentHash and identityHash filled.
                                 //   Throws SigilIoException when a member cannot be opened.
```

Compare `contentHash` with RomM's. `identityHash` is sigil's own: RomM
never sees it, and sync's `changed` is already built on it, so a clock
that ticked doesn't read as a new save. Most clients never read it.

## Upload and restore

`collect` and `restore` (see [Sync](#sync)) build and unpack the artifact
for you. One round trip, with `romm` and `store` standing for your own
server client and storage:

```dart
const core = 'pcsx_rearmed', content = 'Chrono Cross (USA).cue', root = '/saves/psx';

// After the game closes: collect, upload what changed, then keep the state.
final result = await Isolate.run(() => collect(game, core, content, root, state: store.state(game)));
if (result.changed && result.data != null) {
  await romm.uploadSave(game, result.artifact, result.data!, result.contentHash);
  store.setState(game, result.state);       // only once the upload succeeded
}

// Before the next launch: put the server's save back.
final unit = await romm.downloadSave(game);
SigilSyncResult restored;
try {
  restored = await Isolate.run(() => restore(unit, game, core, content, root, state: store.state(game)));
} on SigilConflictException {
  // The saves on disk changed since the last sync. Ask the user, then:
  restored = await Isolate.run(
      () => restore(unit, game, core, content, root, state: store.state(game), overwriteLocal: true));
} on SigilAmbiguousException catch (e) {
  // More than one profile could take the saves. Ask which is theirs:
  final choice = await askUser(e.profiles);
  restored = await Isolate.run(
      () => restore(unit, game, core, content, root, state: store.state(game), profile: choice.id));
}
store.setState(game, restored.state);
```

Upload `data` under the name `artifact`; RomM computes the same
`contentHash`. Pass back the `state` the last call returned every time,
so sigil can tell a local change from its own last restore.

Pass the save folder's path as `saveRoot`; that is the way to sync a
folder. The C library opens it as a save folder: it lists the root,
writes each file through a temporary file renamed over it, and refuses a
path or link that leads outside the root
([sync.md, Save folders](../sync.md#save-folders)). `listSaveRoot`
returns the same listing.

### Without collect and restore

`locateSaves` doesn't build an upload. It gives you `members`, the files
that make up the game's save, and you package them yourself:

1. Upload by `shape`. `single`: send the one member's file as it is.
   `multi`: zip the members yourself, each stored at the zip's root under
   its `entry`. `folder`: zip the `key` folder so entries read
   `<key>/<file>`. Name the upload `artifact`.
2. Compare with RomM by the `contentHash` from step 3; it matches what
   RomM computes for that upload.
3. To restore, unpack the artifact yourself. `single`: write it to the
   member's `path`. `multi`: write each zip entry to the `path` of the
   member with that `entry`. `folder`: unzip into the key folder's parent.
   When the emulator hasn't created a primary yet, `expected` gives its
   `path`.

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
keep per user profile, and PSP save folders work today. `restore` throws
`SigilNotFoundException` for a unit holding none of the game's saves, and
carries other games' saves inside a card unit onto a card holding none of
their id. The rules every system shares are
in [sync.md](../sync.md); what a unit holds, how Saturn and Sega CD saves find
their owner, and how genesis_plus_gx's region file is picked are on each
system's page under [platforms/](../platforms/README.md). For Saturn and Sega CD, build the game with
`SigilResult.persisted(platformSlug: 'saturn', titleId: '', saveId: '', features: 0)`, or `'segacd'`.

```dart
SigilSyncResult collect(
  SigilResult game, String core, String contentPath, String saveRoot, {
  List<String>? listing,                  // Root-relative paths; null lists saveRoot.
  Map<String, String>? options,
  List<String> gameIds = const [],        // Every id the game's saves may carry: all discs of a set,
                                          //   which extractDiscs reads from the playlist.
  Uint8List? state,                       // What the last call returned for this platform and emulator.
  List<String> claimed = const [],        // Saturn, Sega CD, Dreamcast: names from unowned the user
                                          //   gave this game. Xbox: files SigilCryptoException
                                          //   named, to copy as they are.
  List<SigilCompanion> companions = const [],  // Games whose saves this game reads, carried in its unit
                                               //   on a card.
  bool repair = false,                    // Rebuild what SigilDamagedException named, where sigil can.
  String? profile,                        // Layouts with profiles: the profile whose saves to take.
})

SigilSyncResult restore(Uint8List unit, ..., {..., bool overwriteLocal = false,
                        bool writesParts = false,    // writesParts: an Xbox drive image's changed
                                                     //   parts alone, in place (sync.md).
                        String? unitName})           // unitName: the file name RomM stored the unit
                                                     //   under (sync.md).

SigilSyncResult collectTo(String? into, ...)  // collect's inputs after into. The unit goes to into,
                                              //   created or emptied, and is synced to storage before
                                              //   this returns; into is deleted when it throws. null:
                                              //   hash alone, writing nothing. data is null either way;
                                              //   unitSize is the unit's length, or hash-only its length
                                              //   with every file stored. SigilIoException when into
                                              //   won't open; SigilUnsupportedFormatException for a
                                              //   unit that would reach 4 GiB.

SigilSyncResult restoreFrom(String unitFile, ...)  // restore's inputs after unitFile: restore, reading
                                                   //   the unit from a file. SigilIoException when it
                                                   //   won't open.

class SigilCompanion {
  final List<String> gameIds;             // The companion's ids, as for gameIds.
}

class SigilOtherId {
  final String id;                        // An id on the game's own card, neither the game's nor a
                                          //   companion's.
  final int saves;                        // The saves on the card that carry it.
}

class SigilSyncResult {
  final String artifact;                  // collect: file name the unit travels under; "" from restore.
  final SigilSaveShape shape;             // Of the unit collect built, or restore received.
  final Uint8List? data;                  // collect: the unit. null when the game has no saves.
  final String contentHash;               // RomM content_hash of the unit collect built, or restore
                                          //   received.
  final String identityHash;              // Over the game's saves themselves; placement, timestamps
                                          //   and carried saves don't move it.
  final bool changed;                     // identityHash differs from the last sync.
  final Uint8List state;                  // Store it once the upload succeeded; pass it back next time.
  final List<String> unowned;             // Saturn, Sega CD, Dreamcast: the saves on a shared volume no
                                          //   owner rule gives a game, decoded as SigilCardEntry.name
                                          //   is. They stay on the volume; pass them to claimed as they are.
  final int unownedChanged;               // How many names at the front of unowned are new or rewritten
                                          //   since the last collect.
  final bool restoreAgain;                // The saves the last restore wrote were overwritten, or it
                                          //   stopped with some files written. Restore again instead
                                          //   of uploading.
  final List<SigilOtherId> otherIds;      // collect, card platforms: other ids on the game's own card.
  final List<SigilProfile> profiles;      // Layouts with profiles: every profile the emulator lists.
  final String profile;                   // The profile whose saves were taken or written; "" for none.
  final List<SigilSaveAlternate> alternates;  // Listed files other option values would take, as on
                                              //   SigilSaveUnit.
  final bool hardcoreMarker;              // Restore: the unit ended in Argosy's legacy hardcore marker.
  final String makerProfile;              // The profile the account saves' own records name as their
                                          //   maker (a Xenia Canary save's header); "" when they name
                                          //   none or differ.
  final int unitSize;                     // collect: the unit's length, written or not; 0 when the
                                          //   game has no saves.
}

class SigilProfile {
  final String id;                        // As its save folder is named.
  final String name;                      // The nickname; "" when the emulator keeps none.
}
```

A companion's saves on a card travel in the game's unit beside the game's
own, outside its identity, and go back only where no save of their id is
there; [sync.md](../sync.md#companions) has the rules.

A save too large to hold in memory (a folder of a gigabyte) syncs through
files: `collectTo(null, ...)` to compare hashes, `collectTo(path, ...)` to
write the unit for upload, and `restoreFrom(path, ...)` for a unit
downloaded to a file. On a layout with profiles sigil then reads and
writes each save file in pieces and never holds a file or the unit whole.
[sync.md](../sync.md#large-saves) has the rules.

### Refusals

`restore` writes nothing when it throws one of these. `collect` throws
`SigilDamagedException`, `SigilAmbiguousException`, `SigilCryptoException`,
`SigilNeedsKeyException`, `SigilIoException` and
`SigilInvalidArgException` naming an option the same way. Every exception
carries `problem`, naming the save, member, files or option at fault when
there is one. [sync.md](../sync.md#refusals) has when each one happens.

| Exception | Meaning |
|---|---|
| `SigilConflictException` | the saves under `saveRoot` changed since the last sync; pass `overwriteLocal: true` once the user agrees |
| `SigilUncollectedException` | the shared volume `problem` names changed since the last collect or restore; collect for the game that ran last first. A volume with no record in `state` never refuses this way |
| `SigilNoSpaceException` | the saves don't fit; `blocksShort` says by how much |
| `SigilRegionException` | a carried save is from another region |
| `SigilNoTargetException` | the unit holds a volume or member with no file to go in |
| `SigilAmbiguousException` | more than one card file or profile could take the saves; `profiles` lists the profiles, so ask the user and pass the choice |
| `SigilDamagedException` | a file the saves are in is damaged; pass `repair: true` once the user agrees |
| `SigilExistsException` | Dolphin's GCI folder has no free name for a new save, or saves on a shared volume that aren't the game's have a unit save's name; `problem` lists them, one per line. Ask the user and pass the game's in `claimed` |
| `SigilCryptoException` | an Xbox save has to be signed again for the emulator and sigil can't find every signature in the files `problem` lists, one per line; the game may refuse them. Pass them in `claimed` once the user says to copy them as they are |
| `SigilNeedsKeyException` | on Xbox, a key to sign the saves again is missing: `problem` names the result's `xbox_signature_key` or the option `eeprom_path` |
| `SigilIoException` | a file the listing holds won't open, or a member's path would leave the root |
| `SigilInvalidArgException` | with `problem` set, the emulator needs a setting the call didn't pass and has no default for (`xemu`'s `hdd_path`); ask the user and pass it in `options` |

## Memory cards

List the saves on a memory card or backup RAM volume: PS1 cards (the raw
card as `.mcr`, `.mcd` or `.srm`, DexDrive `.gme`, PSP or Vita `.vmp`),
PS2 `.ps2` file cards, GameCube raw cards, Dreamcast VMUs, and Saturn and
Sega CD backup RAM. Sync doesn't need it; it's for showing the user
what a card holds.

```dart
SigilCardListing listCard(
  String path,                   // required. The card file. Its format is detected from the content.
)                                // Throws SigilUnsupportedFormatException when the file is not a
                                 //   card sigil reads.

class SigilCardListing {
  final SigilCardFormat format;  // ps1Raw, ps1Gme, ps1Vmp, ps2, gamecubeRaw, dreamcastVmu,
                                 //   saturnBackup, segacdBram.
  final int totalBlocks;
  final int freeBlocks;          // Blocks a new save can use.
  final int freeSlots;           // Directory slots a new save can use.
  final int corruptCount;        // Saves left out because their block chain is broken.
  final List<SigilCardEntry> entries;         // Live saves, in directory order.
  final List<SigilCardEntry> corruptEntries;  // The left-out saves the card still names; blocks is 0.
}

class SigilCardEntry {
  final String name;             // As stored on the card, e.g. "BASLUSP01041USCHRO00". A byte that
                                 //   isn't UTF-8 decodes to the lone surrogate U+DC00 plus the byte,
                                 //   as Python's surrogateescape does, so the name goes back as the
                                 //   same bytes.
  final String ownerId;          // The game id the save carries, as extract reports it: PS1 and PS2
                                 //   "SLUS-01041", GameCube "47465A45". "" when the format has none.
  final int blocks;              // In the card's own block size.
  final int firstBlock;
}
```

### Repairing a damaged card

When collect throws `SigilDamagedException` for a card holding a corrupt
save, pass the file `problem` names to `repairCard`. It fixes what the
card's own records prove and reports the rest; it writes nothing. If the
user agrees, keep the original, write `data` back, and collect again. What
each format repairs is in [sync](../sync.md#damaged-files).

```dart
SigilCardRepair repairCard(
  String path,                   // required. The card file.
)                                // Throws what listCard throws for a file that isn't a card.

class SigilCardRepair {
  final SigilCardFormat format;  // As SigilCardListing has it.
  final Uint8List? data;         // The whole card with every repair applied, in the form it was
                                 //   read; null when nothing was repaired.
  final List<SigilCardRepairEntry> entries;   // Everything damaged, repaired or not.
}

class SigilCardRepairEntry {
  final String name;             // The save, as corruptEntries names it; "" for the card's own
                                 //   structures.
  final String ownerId;
  final int firstBlock;
  final SigilCardDamage damage;  // chainUnwritten, copyDamaged (repairable), or chain, chainBroken,
                                 //   sizeMismatch, blocksShared, blocksInUse, checksumMismatch,
                                 //   unverifiable.
  final bool repaired;
}
```

## Helpers

```dart
String contentStem(String contentPath)                  // Stem the save is named after.
List<String> layoutSubdirs(String core)                 // Subfolders the core writes into.
List<SigilLayout> layouts([String? platform])           // Layout rows, their options and region option.
List<String> listSaveRoot(String root, String core)     // Below root too, where a layout with
                                                        //   profiles has its base.
(String, String) saveBase(String core, String path)     // (base, profile) for a path.
List<SigilProfile> listProfiles(String core, String saveRoot)
                                                        // The emulator's profiles;
                                                        //   SigilUnsupportedFormatException for a
                                                        //   core without profiles.
int platformFromSlug(String slug)                       // 0 (auto) when unknown.
String platformToSlug(int platform)
Uint8List loadHeaderKeyFromProdKeys(String path)        // 32 bytes.
String version()
```
