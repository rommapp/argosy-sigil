# Python

`import sigil` from the `argosy-sigil` package. Failures raise a
`SigilError` subclass per C code (`SigilNotFoundError`,
`SigilNeedsKeyError`, `SigilIOError`, ...) with the code on `.code`.

## 0. Install

Each GitHub release carries a prebuilt abi3 wheel for CPython 3.10 and
later on Linux x86_64 and aarch64 (glibc and musl), macOS arm64 and
Windows x86_64. The release's asset list names each wheel; this one is
for musl on x86_64, as in an Alpine image:

```sh
pip install https://github.com/rommapp/argosy-sigil/releases/download/v2.0.0/argosy_sigil-2.0.0-cp310-abi3-musllinux_1_2_x86_64.whl
```

Elsewhere, build it from a recursive clone of the release tag, with
CMake, a C compiler and cffi
([bindings/python/README.md](../../bindings/python/README.md#build)):

```sh
git clone --branch v2.0.0 --recurse-submodules https://github.com/rommapp/argosy-sigil.git
make -C argosy-sigil/bindings/python lib
pip install ./argosy-sigil/bindings/python
```

## 1. Identify the game

Once, at import. Skip when the result is already stored.

```python
sigil.extract(
    path: str | PathLike,                   # required. Rom file.
    platform: str = "auto",                 # optional. Slug from identification.md. "auto" sniffs
                                            #   the extension; a bare .iso or .zip needs it.
    *,
    prod_keys_path: str | PathLike = None,  # optional. Switch prod.keys file.
    prod_keys_text: str | bytes = None,     # optional. Switch prod.keys contents. Wins over prod_keys_path.
    header_key: bytes = None,               # optional. Switch header key, 32 bytes. Wins over both.
    filename_fallback: bool = True,         # optional. Scan the file name when the binary gives nothing;
                                            #   source reports which happened.
    allow_3ds_homebrew: bool = False,       # optional.
) -> SigilResult                            # Raises when nothing identified the file.
```

```python
SigilResult(
    title_id: str,              # "" on gb, gbc, gba, snes. A Switch update or DLC gives its game's id.
    raw_serial: str,            # As found in the binary; a Switch update's or DLC's own id.
    save_id: str,               # On-disk name the emulator keys the save by. "" on gb, gbc, gba, snes.
    platform: str,
    source: str,                # "binary", "filename".
    usage: str,                 # "folder-exact", "folder-prefix", "file-exact", "file-prefix",
                                #   "folder-split". identification.md, "usage", says how to apply save_id for each.
    experimental: bool,
    switch_content_type: str,   # "unknown", "application", "patch", "addon".
    title_version: int,         # Switch only.
    features: int,              # Bit set. FEATURE_RTC: cart has a clock. has_rtc reads it. FEATURE_GBA_*: a GBA cart's save chip. FEATURE_SAVES_DECLARED, _ACCOUNT_SAVE, _DEVICE_SAVE: a Switch game's saves.
    n64_header: str,            # N64 only. The cart's name; "" when not plain ASCII.
    n64_md5: str,               # N64 only. The ROM's MD5 in .z64 byte order, uppercase.
    n64_md5_n64: str,           # N64 only. The same in .n64 byte order, as Project64 hashes it.
    n64_sha256: str,            # N64 only. The ROM's SHA-256 in .z64 byte order, uppercase.
    n64_gopher64_name: str,     # N64 only. The name Gopher64 puts before that hash.
    xbox_signature_key: str,    # Xbox only. The disc's key for the game's saves, in hex.
    header_title: str,          # Dreamcast, Saturn, Sega CD. The game's name in the disc header.
    genesis_ram_type: int,      # Genesis. The header's backup RAM type, bytes 0x1B2-0x1B3.
    genesis_ram_start: int,     # Genesis. The backup RAM's first address.
    genesis_ram_end: int,       # Genesis. The backup RAM's last address.
    disc_number: int,           # Which disc of its set, from 1, as the disc's header says; 0 if not.
    disc_count: int,            # How many discs the set has, as the header says; 0 if not.
)
```

For an N64 ROM, `extract` reads the whole file to fill the two MD5s; the
standalone N64 emulators name saves from them.

An `.m3u` of a disc platform gives its first disc's result. Every disc's
id goes in `game_ids` at sync time
([playlists](../identification.md#playlists)):

```python
sigil.extract_discs(
    path: str | PathLike,       # required. An .m3u, or any rom extract takes.
    platform: str = "auto",     # optional. As for extract; the rest of extract's options follow.
) -> tuple[SigilResult, ...]    # One per disc, in the playlist's order. Raises what extract raises
                                #   for the first disc; a later disc that can't be read gives
                                #   platform "auto" and every id "".
```

A Switch XCI or NSP needs keys unless it carries a ticket: without them
`extract` gives the game its tickets name, or raises `SigilNeedsKeyError`
when they name none, and with keys that don't open the content (a key
file older than the dump, or a wrong header key)
`SigilKeysIncompatibleError`.

Store `title_id`, `save_id`, `raw_serial`, `platform`, `features`,
for N64 the `n64_*` fields, for Xbox `xbox_signature_key`, and for Dreamcast, Saturn and Sega CD
`header_title` ([shared product numbers](../identification.md#shared-product-numbers)), and for Genesis the `genesis_ram_*`
fields Pizza Boy SC's saves need ([genesis](../platforms/genesis.md#pizza-boy-sc)). Rebuild the result from them later, or
build one for a platform sigil cannot extract (Nintendo DS raises):

```python
sigil.SigilResult.persisted(
    platform: str,      # required. Slug from identification.md, or nds, fds.
    title_id: str,      # required. Stored title_id, or "" when the platform has none.
    save_id: str,       # required. Stored save_id, or "" when the platform has none.
    features: int,      # required. Stored features, or 0.
    raw_serial: str = "",  # optional. Stored raw_serial; pcsx_rearmed's serial cards are named from it.
    n64_header: str = "",  # optional. The stored N64 fields; the standalone N64 emulators'
    n64_md5: str = "",     #   saves are named from them.
    n64_md5_n64: str = "",
    n64_goodname: str = "",  # optional. mupen64plus's goodname for the ROM; restore then names its
                             #   first save. See save-units.md, {m64p_save_name}.
    n64_sha256: str = "",
    n64_gopher64_name: str = "",
    xbox_signature_key: str = "",  # optional. The stored Xbox field; xbased's saves need it, and
                             #   saves locked to a console do to move to another.
    header_title: str = "",  # optional. The stored disc header's name, kept with the result.
    genesis_ram_type: int = 0,   # optional. The stored Genesis backup RAM entry, kept with the result.
    genesis_ram_start: int = 0,
    genesis_ram_end: int = 0,
) -> SigilResult
```

When the file can't be read but the game's serial is known (RomM's
`title_id`), build the result from the serial; `source` is `"id"`. See
[identification.md](../identification.md#known-ids) for the forms it reads:

```python
sigil.result_from_id(
    platform: str,   # required. Slug from identification.md; not "auto".
    game_id: str,    # required. The whole serial: "SLUS-20152", "ULUS10064", a 16-hex title id;
                     #   for saturn and segacd the stored title_id, as written.
) -> SigilResult     # raises SigilNotFoundError when the platform's pattern doesn't read all of it
```

## 2. Locate the saves

At sync time. No save is read.

```python
sigil.locate_saves(
    game: SigilResult,                          # required. Step 1.
    core: str,                                  # required. Layout id of the emulator running the game;
                                                #   see below.
    content_path: str,                          # required. The path you handed the emulator, verbatim:
                                                #   rom, .m3u, .cue, .chd, or archive.zip#member.ext when a
                                                #   member was loaded. Only the file name part is used.
    *,
    save_root: str | PathLike = None,           # optional. Directory the emulator writes this game's save
                                                #   into. RetroArch: savefile_directory, plus the core-named
                                                #   subfolder when sort_savefiles_enable is on. Sigil lists
                                                #   it and the subfolders the core writes into.
    listing: Iterable[str] = None,              # optional. Instead of save_root: every file directly in the
                                                #   root plus every file under layout_subdirs(core), twelve
                                                #   levels deep, as root-relative / paths. list_save_root
                                                #   builds this.
    options: Mapping[str, str] = None,          # optional. Core option key to value, the strings the core
                                                #   defines and RetroArch writes to <core>.opt, never display
                                                #   labels: {"genesis_plus_gx_system_bram": "per game"}.
                                                #   Pass all of them; only the keys the row names are read.
    profile: str = None,                        # optional. Layouts with profiles: the profile whose saves
                                                #   to take, by SigilProfile.id.
) -> SigilSaveUnit                              # Hashes empty, except on a layout with profiles given a
                                                #   save_root, where sigil reads the profile list and fills
                                                #   them.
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

A listing you build yourself has to recurse the way `list_save_root`
does, into folders as well as files. Sigil tells a PCSX2 folder card from
a file card by its contents: `memcards/Mcd001.ps2` is a folder card when
the listing holds paths below it (`memcards/Mcd001.ps2/_pcsx2_superblock`),
and a file card when it is listed alone.

On a folder layout (the Switch, Wii U, PS Vita, PS3, PSP and 3DS
emulators; [platforms/](../platforms/README.md#layouts) lists them),
`save_root` may be any folder around the emulator's own: its base (the
folder holding `nand/`, `bis/`, `mlc01/`, `ux0/`, `dev_hdd0/`, `PSP/` or
`sdmc/`), a folder above it, or one inside it such as a profile's save
folder. Sigil re-roots at the base and takes the profile the root lies in.
Member paths are then relative to the base, which `save_base` returns.
[save-units.md](../save-units.md#profiles) has the folders and the profile rules.

With two or more profiles and none picked, collect and restore raise
`SigilAmbiguousError`. If you don't know which profile the user plays as,
ask them: `list_profiles(core, save_root)` lists the emulator's profiles
without a game, and the error's `profiles` holds the same list. Pass the
answer as `profile` and keep it per user.

```python
SigilSaveUnit(
    key: str,                               # Stem, or save_id for folder layouts.
    shape: str,                             # "single", "multi", "folder". "none" when nothing is there.
    members: tuple[SigilSaveMember, ...],   # Files present.
    expected: tuple[SigilSaveMember, ...],  # Files the core should have written but has not: every
                                            #   applicable primary, plus the rtc file when the cart has a clock.
    unkeyed: tuple[str, ...],               # Root files shared by every game. Never bundle them.
    artifact: str,                          # File name the upload travels under.
    content_hash: str,                      # "" until step 3.
    identity_hash: str,                     # "" until step 3.
    alternates: tuple[SigilSaveAlternate, ...],  # Listed files other option values would take.
)

SigilSaveAlternate(
    path: str,                  # Root-relative.
    shared: bool,               # A file every game shares.
    options: Mapping[str, str], # The values that take it; pass them as options to read it.
)

SigilSaveMember(
    path: str,      # Root-relative.
    entry: str,     # Archive entry name.
    role: str,      # "primary", "sidecar", "rtc".
    present: bool,
    area: str,      # "account" or "device" on a layout with profiles, "none" elsewhere.
)
```

## 3. Hash the saves

When you need to compare with the server.

```python
sigil.hash_saves(
    saves: SigilSaveUnit,           # required. Step 2.
    save_root: str | PathLike,      # required. Directory its paths are relative to.
) -> SigilSaveUnit                  # Same unit with content_hash and identity_hash filled.
                                    #   Raises SigilIOError when a member cannot be opened.
```

```python
content_hash: str     # What RomM stores for the artifact and compares against.
identity_hash: str    # The same over the saves alone, leaving out the clock file.
```

Compare `content_hash` with RomM's. `identity_hash` is sigil's own: RomM
never sees it, and sync's `changed` is already built on it, so a clock
that ticked doesn't read as a new save. Most clients never read it.

## Upload and restore

`collect` and `restore` (see [Sync](#sync)) build and unpack the
artifact for you. One round trip, with `romm` and `store` standing for
your own server client and storage:

```python
import sigil

CORE, CONTENT, ROOT = "pcsx_rearmed", "Chrono Cross (USA).cue", "/saves/psx"

# After the game closes: collect, upload what changed, then keep the state.
result = sigil.collect(game, CORE, CONTENT, ROOT, state=store.state(game))
if result.changed and result.data is not None:
    romm.upload_save(game, result.artifact, result.data, result.content_hash)
    store.set_state(game, result.state)      # only once the upload succeeded

# Before the next launch: put the server's save back.
unit = romm.download_save(game)
try:
    result = sigil.restore(unit, game, CORE, CONTENT, ROOT, state=store.state(game))
except sigil.SigilConflictError:
    # The saves on disk changed since the last sync. Ask the user, then:
    result = sigil.restore(unit, game, CORE, CONTENT, ROOT, state=store.state(game),
                           overwrite_local=True)
except sigil.SigilAmbiguousError as e:
    # More than one profile could take the saves. Ask which is theirs:
    choice = ask_user(e.profiles)
    result = sigil.restore(unit, game, CORE, CONTENT, ROOT, state=store.state(game),
                           profile=choice.id)
store.set_state(game, result.state)
```

Upload `data` under the name `artifact`; RomM computes the same
`content_hash`. Pass back the `state` the last call returned every time,
so sigil can tell a local change from its own last restore.

Pass the save folder's path as `save_root`; that is the way to sync a
folder. The C library opens it as a save folder: it lists the root,
writes each file through a temporary file renamed over it, and refuses a
path or link that leads outside the root
([sync.md, Save folders](../sync.md#save-folders)). `list_save_root`
returns the same listing.

### Without collect and restore

`locate_saves` doesn't build an upload. It gives you `members`, the
files that make up the game's save, and you package them yourself:

1. Upload by `shape`. `"single"`: send the one member's file as it is.
   `"multi"`: zip the members yourself, each stored at the zip's root
   under its `entry`. `"folder"`: zip the `key` folder so entries read
   `<key>/<file>`. Name the upload `artifact`.
2. Compare with RomM by the `content_hash` from step 3; it matches what
   RomM computes for that upload.
3. To restore, unpack the artifact yourself. `"single"`: write it to
   the member's `path`. `"multi"`: write each zip entry to the `path` of
   the member with that `entry`. `"folder"`: unzip into the key folder's
   parent. When the emulator hasn't created a primary yet, `expected`
   gives its `path`.

This path writes whole files. That is safe for a file that holds one
game's save, such as a cartridge or DS save, but it can't
merge a game's saves into a shared memory card or a profile folder the way
`restore` does. For a one-game file, `collect` adds only a conversion, and
only where emulators store the same save differently
([the rule](../sync.md#the-rule)). Use `collect` and `restore` wherever
they cover the system. Hash rules: [save-units.md](../save-units.md#hash).

## Sync

`collect` gathers one game's saves into the unit that travels to RomM;
`restore` puts a unit back and reads it back, removing files where a save
folder holds a save the unit lacks. PS1 and PS2 memory cards, PCSX2 folder
cards, GameCube cards and Dolphin's GCI folder, Saturn and Sega CD backup RAM,
Dreamcast VMUs, the save folders the yuzu forks, Cemu, Vita3K and RPCS3
keep per user profile, and PSP save folders work today. `restore` raises
`SigilNotFoundError` for a unit holding none of the game's saves, and
carries other games' saves inside a card unit onto a card holding none of
their id. The rules every system shares are
in [sync.md](../sync.md); what a unit holds, how Saturn and Sega CD saves find
their owner, and how genesis_plus_gx's region file is picked are on each
system's page under [platforms/](../platforms/README.md). For Saturn and Sega CD, build the game with
`SigilResult.persisted("saturn", "", "", 0)` or `("segacd", ...)`.

```python
sigil.collect(
    game: SigilResult, core: str, content_path: str, save_root: str | PathLike,
    *,
    listing: Iterable[str] | None = None,   # Root-relative paths; None lists save_root.
    options: Mapping[str, str] | None = None,
    game_ids: Iterable[str] = (),           # Every id the game's saves may carry: all discs of a set,
                                            #   which sigil.extract_discs reads from the playlist.
    state: bytes | None = None,             # What the last call returned for this platform and emulator.
    claimed: Iterable[str] = (),            # Saturn, Sega CD, Dreamcast: names from `unowned` the user gave this game.
                                            #   Xbox: files SigilCryptoError named, to copy as they are.
    companions: Iterable[SigilCompanion] = (),   # Games whose saves this game reads, carried in its unit on a card.
    repair: bool = False,                   # Rebuild what SigilDamagedError named, where sigil can.
    profile: str | None = None,             # Layouts with profiles: the profile whose saves to take.
) -> SigilSyncResult

sigil.restore(unit: bytes, ..., overwrite_local: bool = False,
              writes_parts: bool = False,                      # writes_parts: an Xbox drive image's changed
                                                               #   parts alone, in place (sync.md).
              unit_name: str | None = None) -> SigilSyncResult # unit_name: the file name RomM stored the unit
                                                               #   under (sync.md, "The unit's stored name").

sigil.collect_to(into: str | PathLike | None, ...) -> SigilSyncResult   # collect's inputs after `into`.
                                # The unit goes to `into`, created or emptied, and is synced to storage
                                #   before this returns; `into` is deleted when it raises. None: hash
                                #   alone, writing nothing. data is None either way; unit_size is the
                                #   unit's length, or hash-only its length with every file stored.
                                #   SigilIOError when `into` won't open; SigilUnsupportedFormatError
                                #   for a unit that would reach 4 GiB.

sigil.restore_from(unit_file: str | PathLike, ...) -> SigilSyncResult  # restore's inputs after `unit_file`.
                                # restore, reading the unit from a file. SigilIOError when it won't open.

SigilCompanion(
    game_ids: tuple[str, ...],  # The companion's ids, as for game_ids.
)

SigilOtherId(
    id: str,                    # An id on the game's own card, neither the game's nor a companion's.
    saves: int,                 # The saves on the card that carry it.
)

SigilSyncResult(
    artifact: str,              # collect: file name the unit travels under; "" from restore.
    shape: str,                 # Of the unit collect built, or restore received.
    data: bytes | None,         # collect: the unit. None when the game has no saves.
    content_hash: str,          # RomM content_hash of the unit collect built, or restore received.
    identity_hash: str,         # Over the game's saves themselves; placement, timestamps and carried
                                #   saves don't move it.
    changed: bool,              # identity_hash differs from the last sync.
    state: bytes,               # Store it once the upload succeeded; pass it back next time.
    unowned: tuple[str, ...],   # Saturn, Sega CD, Dreamcast: the saves on a shared volume no owner rule
                                #   gives a game, decoded as SigilCardEntry.name is. They stay on the
                                #   volume; pass them to `claimed` as they are.
    unowned_changed: int,       # How many names at the front of unowned are new or rewritten since
                                #   the last collect.
    restore_again: bool,        # The saves the last restore wrote were overwritten, or it
                                #   stopped with some files written. Restore again instead of
                                #   uploading.
    other_ids: tuple[SigilOtherId, ...],  # collect, card platforms: other ids on the game's own card.
    profiles: tuple[SigilProfile, ...],   # Layouts with profiles: every profile the emulator lists.
    profile: str,               # The profile whose saves were taken or written; "" for none.
    alternates: tuple[SigilSaveAlternate, ...],  # Listed files other option values would take, as on SigilSaveUnit.
    hardcore_marker: bool,      # Restore: the unit ended in Argosy's legacy hardcore marker.
    maker_profile: str,         # The profile the account saves' own records name as their maker
                                #   (a Xenia Canary save's header); "" when they name none or differ.
    unit_size: int,             # collect: the unit's length, written or not; 0 when the game has no saves.
)

SigilProfile(
    id: str,                    # As its save folder is named.
    name: str,                  # The nickname; "" when the emulator keeps none.
)
```

A companion's saves on a card travel in the game's unit beside the game's
own, outside its identity, and go back only where no save of their id is
there; [sync.md](../sync.md#companions) has the rules.

A save too large to hold in memory (a folder of a gigabyte) syncs through
files: `collect_to(None, ...)` to compare hashes, `collect_to(path, ...)`
to write the unit for upload, and `restore_from(path, ...)` for a unit
downloaded to a file. On a layout with profiles sigil then reads and
writes each save file in pieces and never holds a file or the unit whole.
[sync.md](../sync.md#large-saves) has the rules.

### Refusals

`restore` writes nothing when it raises one of these. `collect` raises
`SigilDamagedError`, `SigilAmbiguousError`, `SigilCryptoError`,
`SigilNeedsKeyError`, `SigilIOError` and
`SigilInvalidArgError` naming an option the same way. Every error carries
`problem`, naming the save, member, files or option at fault when there
is one. [sync.md](../sync.md#refusals) has when each one
happens.

| Error | Meaning |
|---|---|
| `SigilConflictError` | the saves under `save_root` changed since the last sync; pass `overwrite_local=True` once the user agrees |
| `SigilUncollectedError` | the shared volume `problem` names changed since the last collect or restore; collect for the game that ran last first. A volume with no record in `state` never refuses this way |
| `SigilNoSpaceError` | the saves don't fit; `blocks_short` says by how much |
| `SigilRegionError` | a carried save is from another region |
| `SigilNoTargetError` | the unit holds a volume or member with no file to go in |
| `SigilAmbiguousError` | more than one card file or profile could take the saves; `profiles` lists the profiles, so ask the user and pass the choice |
| `SigilDamagedError` | a file the saves are in is damaged; pass `repair=True` once the user agrees |
| `SigilExistsError` | Dolphin's GCI folder has no free name for a new save, or saves on a shared volume that aren't the game's have a unit save's name; `problem` lists them, one per line. Ask the user and pass the game's in `claimed` |
| `SigilCryptoError` | an Xbox save has to be signed again for the emulator and sigil can't find every signature in the files `problem` lists, one per line; the game may refuse them. Pass them in `claimed` once the user says to copy them as they are |
| `SigilNeedsKeyError` | on Xbox, a key to sign the saves again is missing: `problem` names the result's `xbox_signature_key` or the option `eeprom_path` |
| `SigilIOError` | a file the listing holds won't open, or a member's path would leave the root |
| `SigilInvalidArgError` | with `problem` set, the emulator needs a setting the call didn't pass and has no default for (`xemu`'s `hdd_path`); ask the user and pass it in `options` |

## Memory cards

List the saves on a memory card or backup RAM volume: PS1 cards (the raw
card as `.mcr`, `.mcd` or `.srm`, DexDrive `.gme`, PSP or Vita `.vmp`),
PS2 `.ps2` file cards, GameCube raw cards, Dreamcast VMUs, and Saturn and
Sega CD backup RAM. Sync doesn't need it; it's for showing the user
what a card holds.

```python
sigil.list_card(
    path: str | PathLike,           # required. The card file. Its format is detected from the content.
) -> SigilCardListing               # Raises SigilUnsupportedFormatError when the file is not a card
                                    #   sigil reads.

SigilCardListing(
    format: str,                    # "ps1-raw", "ps1-gme", "ps1-vmp", "ps2", "gamecube-raw",
                                    #   "dreamcast-vmu", "saturn-backup", "segacd-bram".
    total_blocks: int,
    free_blocks: int,               # Blocks a new save can use.
    free_slots: int,                # Directory slots a new save can use.
    corrupt_count: int,             # Saves left out because their block chain is broken.
    entries: tuple[SigilCardEntry, ...],          # Live saves, in directory order.
    corrupt_entries: tuple[SigilCardEntry, ...],  # The left-out saves the card still names; blocks is 0.
)

SigilCardEntry(
    name: str,                      # As stored on the card, e.g. "BASLUSP01041USCHRO00". Bytes that
                                    #   aren't UTF-8 decode with surrogateescape.
    owner_id: str,                  # The game id the save carries, as extract reports it: PS1 and PS2
                                    #   "SLUS-01041", GameCube "47465A45". "" when the format has none.
    blocks: int,                    # In the card's own block size.
    first_block: int,
)
```

### Repairing a damaged card

When collect raises `SigilDamagedError` for a card holding a corrupt save,
pass the file `problem` names to `repair_card`. It fixes what the card's
own records prove and reports the rest; it writes nothing. If the user
agrees, keep the original, write `data` back, and collect again. What each
format repairs is in [sync](../sync.md#damaged-files).

```python
sigil.repair_card(
    path: str | PathLike,           # required. The card file.
) -> SigilCardRepair                # Raises what list_card raises for a file that isn't a card.

SigilCardRepair(
    format: str,                    # As SigilCardListing has it.
    data: bytes | None,             # The whole card with every repair applied, in the form it was
                                    #   read; None when nothing was repaired.
    entries: tuple[SigilCardRepairEntry, ...],   # Everything damaged, repaired or not.
)

SigilCardRepairEntry(
    name: str,                      # The save, as corrupt_entries names it; "" for the card's own
                                    #   structures.
    owner_id: str,
    first_block: int,
    damage: str,                    # "chain-unwritten", "copy-damaged" (repairable), or "chain",
                                    #   "chain-broken", "size-mismatch", "blocks-shared",
                                    #   "blocks-in-use", "checksum-mismatch", "unverifiable".
    repaired: bool,
)
```

## Helpers

```python
sigil.content_stem(content_path: str) -> str                  # Stem the save is named after.
sigil.layout_subdirs(core: str) -> list[str]                   # Subfolders the core writes into.
sigil.layouts(platform: str | None = None) -> tuple[SigilLayout, ...]   # Layout rows, their options
                                                                        #   and region option.
sigil.list_save_root(root: str | PathLike, core: str) -> list[str]   # Below root too, where a
                                                                     #   layout with profiles has its base.
sigil.save_base(core: str, path: str | PathLike) -> tuple[str, str]  # (base, profile) for a path.
sigil.list_profiles(core: str, save_root: str | PathLike) -> tuple[SigilProfile, ...]
                                                     # The emulator's profiles; SigilUnsupportedFormatError
                                                     #   for a core without profiles.
sigil.platform_from_slug(slug: str) -> int                     # PLATFORM_AUTO when unknown.
sigil.platform_to_slug(platform: int) -> str
sigil.load_header_key_from_prod_keys(path: str | PathLike) -> bytes   # 32 bytes.
sigil.version() -> str
```
