# Identifying a game

You hand sigil a path to a ROM. Sigil reads the platform-native
identifier directly from the disc or cart binary and hands back a
`sigil_result`. Each platform's page under [platforms/](platforms/README.md)
says how it finds the id and where its `save_id` diverges.

## Fields

- `title_id` is the canonical identity of the game (`ULUS10064`,
  `SLUS-12345`, `0100ABCD12345000`). Use this for matching game
  records, deduplication, RomM/IGDB lookups, UI display. A Switch update
  or DLC gives its game's id.
- `save_id` is **the literal on-disk save folder/file name the emulator
  will create.** Use this for any filesystem operation against the
  save directory. For most platforms it equals `title_id`. Where it
  diverges, the platform's page says why: PS2 adds a region prefix
  ([ps2](platforms/ps2.md)), 3DS splits the id into a nested path
  ([3ds](platforms/3ds.md)), Wii and Wii U lowercase it
  ([wii](platforms/wii.md), [wiiu](platforms/wiiu.md)), GameCube uses the
  ASCII game id ([gamecube](platforms/gamecube.md)), a Vita title that
  or PS4 release that shares another one's saves names that one
  ([psvita](platforms/psvita.md), [ps4](platforms/ps4.md)), and the original Xbox uses the raw hex
  of a number `title_id` prints in decimal ([xbox](platforms/xbox.md)).
  Everything above it (a user directory, the emulator's save root,
  per-install id folders) is the emulator's prefix and the consumer's to
  supply, because the same title differs per emulator.
- `raw_serial` is the ID exactly as it appears in the binary, before
  any normalization (`ULUS-10064`, `SLUS_123.45`, `RZTE`). For a Switch
  update or DLC it is the content's own id. pcsx_rearmed names its
  per-disc cards from it, so store it with `title_id`.
- `usage` is how the platform uses `save_id` to lay out save artifacts
  on disk (one folder per game, multiple folders sharing a prefix,
  one file, multiple files sharing a prefix). See below.
- `source` is `binary` if the ID came from the file content
  (high-confidence, lockable), `filename` if it had to fall back to
  scanning the filename for a community-naming bracket pattern, or `id`
  if the caller supplied it (see [Known ids](#known-ids)).
- `experimental` is `1` for extractors that haven't been validated
  against real-world samples (PS3, Xbox, Xbox 360, Dreamcast).
  Consumers should surface this to users so a low-confidence
  result can be flagged in UI / logs.
- `features` holds `SIGIL_FEATURE_*` facts read from the game, such as a
  real-time clock on Game Boy, SNES and GBA carts, a GBA cart's save
  chip, or whether a Switch game keeps a save per user, one for the
  whole console, or both; see [save-units.md](save-units.md#features).
- `header_title` is the game's name as a Dreamcast, Saturn or Sega CD disc
  header spells it, from `SIGIL_RESULT_V6`; see
  [Shared product numbers](#shared-product-numbers).
- `genesis_ram_type`, `genesis_ram_start` and `genesis_ram_end` are a Mega
  Drive ROM header's backup RAM entry, from `SIGIL_RESULT_V7`; see
  [genesis](platforms/genesis.md#identification).
- `disc_number` and `disc_count` say which disc of a set this is and how
  many discs the set has, from `SIGIL_RESULT_V7`; see
  [Disc numbers](#disc-numbers).

Persist `save_id`, `raw_serial` and `usage` alongside `title_id` on your
game record once you extract them. `title_id` doesn't change, and
re-reading the disc to recompute `save_id` on every save sync is wasteful.

### Shared product numbers

On Dreamcast, Saturn and Sega CD, `title_id` is the product number the
disc header carries, and nothing on those consoles keeps two games from
carrying the same one: their saves are named by the game, never by the
product number. Some unrelated discs do share one, most often where one
publisher released both and one disc took the other's number. Among them,
read from the dumps' headers (the Dreamcast ones from 1,135 discs in
[rommapp/romm#6102](https://github.com/rommapp/romm/issues/6102)):

| Product number | Discs |
|---|---|
| `T-9706D-50` | 4 Wheel Thunder (Europe), NBA Showtime - NBA on NBC (Europe) |
| `T7005D  50` | Plasma Sword - Nightmare of Bilstein (Europe), Street Fighter Alpha 3 (Europe) |
| `T9504M` | Dancing Blade Katte ni Momotenshi! Kanzenban (Japan), Nightmare Creatures II (USA) |
| `MK-4419-00` | Silpheed (USA), Double Switch (USA) |
| `MK-4656-00` | Eye of the Beholder (USA), Shining Force CD (USA) |
| `T-20701G` | Airs Adventure (Japan), Thunder Storm & Road Blaster (Japan) |

So on these platforms `title_id` names a game only together with
`header_title`, the name in the same header: the Dreamcast IP.BIN's
software name at 0x80, the Saturn header's game name at 0x60, the Sega CD
header's overseas name at 0x150 or, when that is empty, its domestic name
at 0x120. A record that has to be unique per game, such as one a library
matches a moved file back to, keys on both. `save_id` stays the product
number, as the emulators name their files: flycast's per-game VMU for
two discs sharing a number is one file.

### Disc numbers

A multi-disc game's saves belong to one file, and the file name is a poor
guide to which disc a file is. `disc_number` (counted from 1) and
`disc_count` come from the disc's own header, never from its name, and are
0 when the header doesn't say:

| Platform | Header field | Gives |
|---|---|---|
| Saturn | IP.BIN device information at 0x38, `CD-1/2` (`Cs2GetIP` in `yabause/src/cs2.c`, Yabause/yabause at `7e38821`) | number and count |
| Dreamcast | IP.BIN at 0x2B, after `GD-ROM`, `1/2` (`ip_meta_t.disk_num` in `core/reios/reios.h`, flyinghead/flycast at `b515623`) | number and count |
| GameCube, Wii | disc header byte 6, counted from 0 (`VolumeDisc::GetDiscNumber` in `Source/Core/DiscIO/VolumeDisc.cpp`, dolphin-emu/dolphin at `a6519f7`) | number only |
| everything else | none read | neither |

A Saturn or Dreamcast field that doesn't read as `<n>/<m>`, or gives a
number of 0 or past the count, gives neither. A Wii WAD is no disc and gives
neither. The header is the disc's own claim and can disagree with the name:
Thunder Storm & Road Blaster (Japan) "(Disc 1) (Thunder Storm)" says
`CD-2/2`. PlayStation and PlayStation 2 discs carry no number, and sigil
doesn't infer one from the serials of a set.

In a playlist, `sigil_extract_discs` reads each disc's own header, so each
result carries that disc's number.

## What `usage` means for `save_id`

| Value | Meaning | Example |
|---|---|---|
| `folder-exact` | One folder per game named exactly `save_id` | `Switch/saves/0100ABCD12345000/` |
| `folder-prefix` | Multiple folders per game, all starting with `save_id` and a profile/slot suffix. Consumers MUST enumerate and bundle all matches. | PSP: `ULUS10064DATA00`, `ULUS10064SETTINGS`; PS2: `BASLUS-20642SYS`, `BASLUS-20642RD0` |
| `file-exact` | One file per game named with `save_id` | rare; emulator-specific |
| `file-prefix` | Multiple files per game, all containing `save_id` in the basename | GameCube GCI: `<maker>-<gameId>-<name>.gci` (e.g. `01-GZLE-Animal Crossing.gci`) |
| `folder-split` | `save_id` is a `/`-separated nested path, not a flat name; consumer creates the intermediate folders | 3DS: `save_id` = `00040000/00033500` |

Treating a `prefix` platform as `exact` silently misses every save for
that platform. Sigil emits this classification so dispatch is correct
without you re-deriving it.

## Platforms and slugs

| Slug | Platform | Inputs | `title_id` example | `usage` | Status |
|---|---|---|---|---|---|
| `psp` | PSP | `.iso`, `.chd`, `.cso` / `.ciso` | `ULUS10064` | folder-prefix | |
| `psx` | PlayStation | `.iso`, `.bin`, `.chd`, `.cue`, `.m3u` | `SLUS-12345` | file-prefix | |
| `ps2` | PlayStation 2 | `.iso`, `.bin`, `.chd`, `.cue`, `.cso` / `.ciso`, `.zso`, `.gz`, `.m3u` | `SLUS-20675` | folder-prefix | BIN: cooked or raw MODE1/MODE2 |
| `ps3` | PlayStation 3 | `.iso` or `.pkg` (needs hint), game folder (recursive) or `.sfo` | `BLUS31426` (TITLE_ID from PARAM.SFO; a `.pkg`'s from its content id) | folder-prefix | experimental |
| `ps4` | PlayStation 4 | `.zar` or `.sfo` (needs hint), extracted game folder | `CUSA00005` (TITLE_ID from `sce_sys/param.sfo`) | folder-exact | filename fallback when no `param.sfo` is reachable |
| `psvita` | PS Vita | `.zip` dump, extracted folder, or `param.sfo` | `PCSE12345` (TITLE_ID from `sce_sys/param.sfo`) | folder-exact | filename fallback when no `param.sfo` is reachable |
| `switch` | Nintendo Switch | `.nsp`, `.xci`, `.nsz`, `.xcz`, `.nup` | `0100ABCD12345000` | folder-exact | |
| `3ds` | Nintendo 3DS | `.3ds`, `.cci`, `.cxi`, `.app`, `.z3ds`, `.zcci`, `.zcxi`, `.cia`, `.zcia`, `.bcci`, `.bcxi`, `.bcia` | `0004000000123456` | folder-split | `.3dsx` / `.z3dsx` / `.elf` / `.axf` are homebrew and carry no title id |
| `wii` | Wii | `.iso`, `.rvz`, `.wia`, `.wbfs`, `.wad` | `525A5445` (hex of ASCII gameId); `.wad`: `00010001574B5445` (full 16-hex title id) | folder-split (`save_id` is `<category>/<code>` from the ticket) | |
| `wiiu` | Wii U | `.wua` | `10143500` (last 8 of folder name) | folder-split (`save_id` is `<high>/<low>`) | |
| `gamecube` | GameCube | `.iso`, `.rvz`, `.wia`, `.wbfs` | `475A4C45` (hex of ASCII gameId) | file-prefix | |
| `xbox` | Xbox | `.xiso`, `.xiso.iso`, `.iso` (needs hint), extracted game folder or `.xbe` | `TT-027` (XBE certificate title id) | folder-exact | experimental |
| `xbox360` | Xbox 360 | `.zar`, `.iso` (needs hint), extracted game folder or `.xex` | `4D5307DC` (4-byte XEX title_id, hex) | folder-exact | experimental |
| `dreamcast` | Dreamcast | `.chd`, `.iso`, `.gdi`, `.cue`, data track `.bin`, `.m3u` | `T-8111N` (IP.BIN product number) | file-prefix | experimental |
| `saturn` | Saturn | `.chd`, `.iso`, `.cue`, data track `.bin`, `.m3u` (needs hint) | `T-17701G` (IP.BIN product number) | file-prefix | |
| `segacd` | Sega CD / Mega CD | `.chd`, `.iso`, `.cue`, data track `.bin`, `.m3u` (needs hint) | `G-6005-00` (header product field without spaces; `raw_serial` `GM G-6005  -00`) | file-prefix | |
| `gb` | Game Boy | `.gb`, `.sgb` | none; sets `features` | file-prefix | |
| `gbc` | Game Boy Color | `.gbc` | none; sets `features` | file-prefix | |
| `snes` | Super Nintendo | `.sfc`, `.smc` | none; sets `features` | file-prefix | |
| `n64` | Nintendo 64 | `.z64`, `.v64`, `.n64` | `NSME` (the cart header's game code) | file-prefix | homebrew without a game code gives an empty `title_id` |
| `genesis` | Mega Drive / Genesis | `.md`, `.gen`, `.bin` (needs hint) | none; sets `genesis_ram_type`, `genesis_ram_start`, `genesis_ram_end` from the header's backup RAM entry | file-prefix | an interleaved `.smd` dump, or any file without `SEGA` at 0x100, is refused |

Game Boy and SNES carts carry no title id. Sigil validates the header
and reports what the cart holds in `features` (see
[save-units.md](save-units.md#features)); `title_id` and `save_id` stay empty and
the emulator names the save after the content file.

An N64 cart's game code is the category, the two-letter game and the
region (`NSME` is Super Mario 64 for North America), read in whichever
byte order the dump uses. The libretro cores name the save after the
content file, so the code identifies the game for RomM and the save
still follows the file.

The slugs are stable. Argosy's shorter internal identifiers (`dc`,
`ngc`, `gc`, `vita`, `n3ds`, `nsw`, `x360`, `xbx`, `sfc`, `sfam`) and
`ps1`, `playstation`, `scd`, `sega_cd`, `sega-cd`, `mega_cd`, `mega-cd`,
`megacd` resolve as aliases of the canonical slugs above.

A `.zip` holding any of the formats above is read in place, with no
extraction step: sigil opens the archive's member, resolves the platform
from it, and runs the normal extractor against it. Pass a platform hint
when the inner name is itself ambiguous (a bare `.iso`), exactly as you
would for a loose file. A gzipped image (`Game.iso.gz`, as PCSX2 loads
it) is read the same way, with the name less `.gz` standing in for the
member's. `.wua` and `.zar` are both ZArchive and are read the same way.
See [containers.md](containers.md) for what each costs
and how the member is chosen.

The C API uses the `sigil_platform` enum; `sigil_platform_from_slug()`
converts strings if your binding accepts user input.

## Hints and fallbacks

Pass `SIGIL_PLATFORM_AUTO` to sniff from the file extension. Extensions
that name a container rather than a console (`.zip`, a bare `.iso`) still
need a hint unless the contents identify the platform on their own, as a
Vita dump's `param.sfo` does. An extension two consoles share is settled
the same way, but for `.zar`: it reads as Xbox 360, and a PS4 game's needs the
`ps4` hint. `.rvz`, `.wia` and `.wbfs` hold either a Wii or a GameCube disc, and
the header magic decides which. A platform you pass is never
second-guessed: it names the console outright, and the magic is consulted
only when you name nothing. Check `source` on the result: `binary` means
the id came from file content, `filename` means every binary path failed
and a naming pattern was scanned instead. Only the named platform's own
pattern is scanned, whether you or the extension named it. PS3 reads the
PSP pattern (`[BLUS31426]`); Xbox, Xbox 360, Dreamcast, Saturn, Sega CD
and the cartridge consoles have none, so a name gives them no id. Every pattern is tried
only when nothing names the platform.

## Playlists

An `.m3u` lists a set's discs, one per line, and the emulator boots the
first. Beetle Saturn, Beetle PSX, Genesis Plus GX, yabause, Flycast,
DuckStation, LRPS2 and pcsx_rearmed all read it the same way: a line
starting with `#` and a blank line are skipped, and an entry is a path
relative to the playlist's folder, or an absolute one. `\` separates
folders only on Windows. yabause and Flycast also drop a double quote at
either end of an entry, and sigil does too. The function comments in
`src/disc_sheet.c` and `src/sigil.c` cite each reader.

Sigil reads an `.m3u` for PSX, PS2, Dreamcast, Saturn and Sega CD, and
when nothing names the platform. `sigil_extract_from_path` gives the
first disc's result, which is the game: `title_id` is disc 1's id, the one
a multi-disc PS1 game saves under on every disc. Each disc is read with
the platform you pass, so a set of `.chd` or `.cue` discs still needs it,
and a set of `.gdi` discs doesn't. A playlist whose first disc can't be
read fails as that disc would (`SIGIL_ERR_IO` when it's missing). One that
lists no disc gives `SIGIL_ERR_NOT_FOUND`. An entry that is itself an
`.m3u` gives `SIGIL_ERR_UNSUPPORTED_FORMAT`: only Beetle follows one.

`sigil_extract_discs` gives every disc's result, in the playlist's order,
and one result for any other path. Pass each `title_id` that isn't empty
in the sync request's `game_ids`, since a game's saves may carry any of
its discs' ids. Its first result is what `sigil_extract_from_path` gives,
and it fails the same way. A later disc that can't be read, or is itself
a playlist, gets a result with platform `auto` and every id empty.
Sigil doesn't fill it in from the other discs. With no platform named, each
disc's platform comes from its own extension, so a result can name
another console than the first; sigil reports it as read.

## Known ids

A library that already stores a game's serial (RomM's `title_id`) can get
the result without the file: `sigil_result_from_id()` reads the id through
the named platform's filename pattern, as if the file were named
`[<id>]`, and gives the same `title_id`, `save_id` and `usage` with
`source` set to `id`. The id must be the pattern's whole match, in any
letter case: `SLUS-20152`, `ULUS10064`, a 16-hex Switch, 3DS or Wii U
title id, an 8-hex 3DS or Wii U low half, a 4-character Wii or GameCube
game id. A longer string that only contains one (`GZLE01`, with its maker
code) is refused, as are `auto` and a platform with no pattern. A 3DS low
half names no save location, so its `save_id` stays empty and sync refuses
it, as it does for the same id in a file name.

Saturn and Sega CD file names carry no product number, so they have no
filename pattern. Their known id is the `title_id` the disc reader gives,
taken as written, since the save-name table compares it byte for byte:
`T-17701G` or `MK-81029` for Saturn, `G-6005-00` or `T-153015-0` for Sega
CD. Sigil accepts only what its reader can give. That is printable ASCII
holding an uppercase letter or a digit, with no trailing space. A Saturn id
is at most 16 characters, the header field's width, and never holds a `V`
followed by a digit, since the reader cuts the field where the version
starts. A Sega CD id is at most 12 characters with no space, so its
`raw_serial` spelling (`GM G-6005  -00`) is refused. `title_id`,
`raw_serial` and `save_id` are the id.

## What sigil isn't

- Not a hash-based game identifier. CRC32/MD5/SHA-1 matching against
  No-Intro / Redump / RetroAchievements is a different problem;
  hashing tells you "which dump is this," sigil tells you "what does
  the platform call this game."
- Not a generic ROM info library. Sigil extracts the identifier the
  platform's own save subsystem keys on, plus the few header facts save
  handling needs (a cart's clock, a Switch content's type and version).
  It does not give you region, language, a hash or a header dump.
