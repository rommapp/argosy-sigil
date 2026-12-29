# Save units

A save unit is every file under an emulator's save root that belongs to
one game, named so a client can archive it and hash it the way the RomM
server will. `sigil_save_resolve()` takes a `sigil_save_request` and
returns a `sigil_save_unit`. Sigil never touches the filesystem: the
caller lists the root (plus the subfolders `sigil_save_layout_subdirs()`
names for the layout) and passes the relative paths in; hashing opens
members through the request's `open` callback and is skipped when it is
`NULL`.

Each emulator's files are a layout row. The rows are listed per system in
[platforms/](platforms/README.md#layouts); this page has the rules every
row follows. [sync.md](sync.md) covers collect and restore, which build on
units.

## Request

| Field | Meaning |
|---|---|
| `layout` | libretro core id (`genesis_plus_gx`, `melonds`) or emulator id. An id with no row uses the libretro default row. |
| `platform` | platform slug, or `NULL`. Rows limited to one platform match through the aliases below. |
| `content_name` | the name the emulator loaded: rom, `.m3u`, `.cue`, `.chd`, or `archive.zip#member.ext` |
| `result` / `features` | the `sigil_result` for the content, or `NULL` with `features` carried from an earlier extraction |
| `options` | core option key/value pairs; only the keys the layout row names matter |
| `listing` | relative paths under the root, `/` separated |
| `root_path` | the root's own path, or `NULL`. Layouts with profiles read where the root sits from it (see [Profiles](#profiles)) |
| `profile` | layouts with profiles: the profile whose saves to take, or `NULL` |
| `n64_goodname` | `mupen64plus_standalone`: the ROM's goodname as mupen64plus-core holds it, or `NULL`; see `{m64p_save_name}` below |

## Unit

| Field | Meaning |
|---|---|
| `key` | the stem for file layouts, `save_id` for folder layouts |
| `shape` | `SINGLE` one member travels raw; `MULTI` two or more travel as a flat zip with every member at the root; `FOLDER` a zip of the `save_id` folder. `NONE` when nothing is present. |
| `members` | present members in archive order, each with its root-relative path, archive entry name, role and area (`ACCOUNT` or `DEVICE` on layouts with profiles, `NONE` elsewhere) |
| `expected` | absent members the layout says this game should have: every applicable primary, plus the rtc member when `features` has `SIGIL_FEATURE_RTC` (never on GBA, whose cores keep no clock file) |
| `unkeyed` | shared files seen in the root that belong to every game at once; reported, never bundled. A member template that expands to a shared file's path (a content stem of `4Mbit_cart` makes genesis_plus_gx's `{stem}.brm` the shared `4Mbit_cart.brm`) gives no member or expected file: the file stays here, and sync refuses it as two volumes in one file ([Sega CD](platforms/segacd.md#sync)) |
| `artifact` | the file name the unit travels under: the member's own name for `SINGLE`, the first member's name plus `.zip` for `MULTI`, `<key>.zip` for `FOLDER` |
| `content_hash` | RomM `content_hash` of the artifact |
| `identity_hash` | the same hash over the non-rtc members, so a clock tick alone does not read as a new save |
| `alternates` | listed files the layout would take with other option values, each with those values; see [alternates](#alternates) |

Roles: `PRIMARY` is the member that names the unit, `SIDECAR` is a
core-owned companion file, `RTC` is `RETRO_MEMORY_RTC`.

## Stem

`sigil_content_stem()` applies RetroArch's `runloop_path_set_basename`
rule: the loaded path's file name without its extension. For
`archive.zip#member.ext` the member name is the stem, so a rom loaded
from inside a zip saves under the entry name, not the archive name. An
`.m3u` saves under the playlist name.

## Hash

A unit [sync](sync.md) builds follows the same rule: one file travels raw,
never in a zip, under a name for what it holds (`cart.ram`, `vmu_B1.bin`,
`sram`, `pak2`). Restore reads the kind of save from the bytes and takes
the name back from the request's `unit_name` as a hint that places the
save or picks its byte order
([The unit's stored name](sync.md#the-units-stored-name)). An N64 unit of
one save type is that type's neutral member in bus order, so its
`identity_hash` is its content hash.

The server hashes with MD5 (RomM `assets_handler.compute_content_hash`
at `d9ebfed`). A raw file hashes as its bytes. A zip hashes as the MD5 of
the lines `<entry name>:<entry md5>`, one per file entry sorted by byte
order, joined with `\n` and no trailing newline, directories excluded
(`zip_archive_hash`). A file counts as a zip when Python's `zipfile`
reads it as one and its first entry starts at its first byte
(`open_zip_archive`); a raw save whose tail happens to hold an
end-of-central-directory record, or a zip behind other bytes, hashes as
its bytes. A card or volume restore and `sigil_save_hash` apply this rule
to the bytes they are given, Argosy's hardcore marker included;
`bindings/python/test_content_hash.py` checks every collect and restore
path against RomM's own function. Entry
names are part of the hash, which is why the archive shape is fixed per
layout. A `.pure.zip` is one raw member and hashes as a
zip because the server does the same.

`identity_hash` is `content_hash` computed as if the rtc members were
absent. With one non-rtc member left it is that member's raw hash.

## Features

`sigil_result.features` (struct version 3) is a bitfield read from the
game. `SIGIL_FEATURE_SAVES_DECLARED`, `_ACCOUNT_SAVE` and `_DEVICE_SAVE`
hold the saves a Switch game's control data declares
([Declared saves](platforms/switch.md#declared-saves)); they are for the
client, and collect and restore don't read them. The rest come from the
cart. `SIGIL_FEATURE_RTC` says the cart carries a real-time clock;
on Game Boy and SNES a libretro core exposes it as `RETRO_MEMORY_RTC` and
RetroArch persists it beside the save as `<stem>.rtc`. `SIGIL_FEATURE_MBC2`
says a Game Boy cart's RAM is MBC2's 512 four-bit cells, which emulators
store in three different forms. `SIGIL_FEATURE_GBA_SRAM`, `_FLASH`,
`_FLASH1M` and `_EEPROM` name a GBA cart's save chip, which sizes a save
an emulator padded. `SIGIL_FEATURE_GB_SCRATCH_GEN1`, `_GOLD_SILVER` and
`_CRYSTAL` name a Pokemon cart that keeps scratch buffers in its RAM; the
identity collect and restore give its save reads those ranges as zeros
([Scratch RAM](platforms/gb.md#scratch-ram)). The rules that set them are
on the [Game Boy](platforms/gb.md), [SNES](platforms/snes.md) and
[Game Boy Advance](platforms/gba.md#features) pages.

## Layout rows

Each row names one core (`layout`), optionally one platform, its member
templates, the shared files it may write, and the subfolders it writes
into. Template variables: `{stem}`, `{romset}` (same as the stem),
`{content_file}` (the content's file name, extension kept),
`{title_id}`, `{save_id}`, `{cart_size}`, `{nvram_version}`,
`{left_index}`, `{right_index}`, `{pcsx2_slot1}`, `{pcsx2_slot2}`, `{xemu_hdd}`, `{x1box_hdd}`, `{xemu_eeprom}`, `{x1box_eeprom}`, `{dc_vmu_id}`, `{disc_id}`,
`{pcsx_serial}`, `{gc_region}`, `{n64_header}`, `{n64_md5_8}`,
`{n64_md5}`, `{n64_md5_n64}`, `{n64_sha256}`, `{n64_gopher64_name}`,
`{m64p_save_name}`. A `*` in a template stands for any run
of characters within one path segment, never a `/`, for a name sigil can
only partly spell: every listed file that fits is a member. When none is
listed, the member is expected under the full name the row gives for a
new file, if the request's inputs spell it, and not expected otherwise,
since sigil can't name the file to create. A template with an option key applies
only while that core option holds the given value (a value of `yes` or
`no` is a flycast bool: `yes`, `true`, `on` and `1` in any case hold `yes`,
anything else holds `no`); the row's default
flag says whether an absent option counts as holding it, so a caller
sends only the options it has changed. Expansion fails, and the member
is skipped, when a variable has no value.

`{cart_size}` comes from `genesis_plus_gx_cart_size` in the core's own
spelling: `128k` to `128Kbit`, `256k` to `256Kbit`, `512k` to `512Kbit`,
`1meg` to `1Mbit`, `2meg` to `2Mbit`, `4meg` to `4Mbit`, absent to
`4Mbit`. A cart file restore creates is that size (16 KiB for `128k` to
512 KiB for `4meg`), as is a Kronos cart for `kronos_addon_cartridge`,
whatever size the unit's cart was; saves that don't fit return
`SIGIL_ERR_NO_SPACE`. `{nvram_version}` is `opera_nvram_version` (default `0`).
`{left_index}` and `{right_index}` are `beetle_psx_hw_memcard_left_index`
(default `0`) and `beetle_psx_hw_memcard_right_index` (default `1`), or
the `beetle_psx_` keys of the same names on `mednafen_psx`.
`{pcsx2_slot1}` and `{pcsx2_slot2}` are `Slot1_Filename` (default
`Mcd001.ps2`) and `Slot2_Filename` (default `Mcd002.ps2`), the card names
in PCSX2's `[MemoryCards]` section.
`{xemu_hdd}` and `{x1box_hdd}` are the file name of `hdd_path`, the
hard-disk image in xemu's `[sys.files]` section (no default: xemu has none),
and the image X1 BOX keeps (default `hdd.img`); a value that is a whole
path gives its last segment. `{xemu_eeprom}` and `{x1box_eeprom}` are the
file name of `eeprom_path` in the same way, the console's EEPROM, with no
default on xemu and `eeprom.bin` on X1 BOX. It is no save: sync reads the
key locked saves are signed with from it
([Xbox](platforms/xbox.md#signatures)).
`{dc_vmu_id}` is the Dreamcast product number (`title_id`) with each of
` /\:*?|<>` replaced by `_`, as flycast names a per-game VMU.
`{disc_id}` is `save_id` with only its letters and digits (`SLUS-01040`
gives `SLUS01040`), as a PSP EBOOT's `DISC_ID` names its save folder;
`title_id` when `save_id` is empty. A multi-disc set's later discs pass
the EBOOT's id as `save_id` ([PlayStation](platforms/psx.md#save-layouts)).
`{pcsx_serial}` is pcsx_rearmed's name for a disc: the letters and digits
of `raw_serial` as written (`title_id` when `raw_serial` is empty), cut at
nine, with a dash before the first digit. `slus_005.94` gives `slus-00594`
and `SLUSP012.06` gives `SLUSP-0120`.
`{gc_region}` is Dolphin's GameCube region folder from the region letter
ending the game code: `E` gives `USA`, `J` and `K` give `JAP`, any other
letter `EUR`. Dolphin reads the disc's region field, which follows the
letter on retail discs.
The `{n64_*}` variables come from the result's N64 fields:
`{n64_header}` is `n64_header`, `{n64_md5_8}` the first eight digits of
`n64_md5` as mupen64plus names a save, `{n64_md5}` the whole of
`n64_md5`, uppercase, as M64Plus FZ names a game's folder, and
`{n64_md5_n64}` is `n64_md5_n64` as Project64 names one. A result older
than `SIGIL_RESULT_V4` has none of them. `{n64_sha256}` and
`{n64_gopher64_name}` are `n64_sha256` and `n64_gopher64_name`, as
Gopher64 names a save; a result older than `SIGIL_RESULT_V5` has neither.
`{m64p_save_name}` is the name mupen64plus-core gives a save under its
default `SaveFilenameFormat` (`src/main/main.c` `get_save_filename` at
`eb40331`), from the request's `n64_goodname` and `{n64_md5_8}`: the
goodname's first 32 characters, a dash and the eight digits. For a
goodname ending in ` (unknown rom)`, which `src/main/rom.c` builds for a
ROM `mupen64plus.ini` lacks, the header name in front of that mark takes
the goodname's place. Each of `:<>"/\|?*` becomes `_`. It has no value
without a goodname, or when the header name in front of the mark is
empty: mupen64plus then writes `unknown-<md5>` for a ROM with no header
name, and a header of spaces, which sigil can't tell apart from none,
gives `-<md5>`. `mupen64plus_standalone` names a new `.eep`, `.sra`,
`.fla` or `.mpk` from it, so restore can write a game's first save
there.

Every row but `vita_pops` was read from the core's source or its libretro
docs page; the names are the core's literals. The PSP and Vita firmware
isn't open, so `vita_pops` was checked on a PS Vita running PS1 games under
Adrenaline: the folder names, the files POPS writes, its `.vmp` signatures
(a new card from sigil is byte-identical to the console's), and that POPS
boots a folder sigil created from nothing.

Row platforms use the slugs in the platform table plus `segacd` and
`fds`. Callers may pass their own forms: `scd`, `sega_cd`, `sega-cd`,
`mega_cd`, `mega-cd`, `megacd` resolve to `segacd`; `sfc`, `sfam` to
`snes`; `ps1`, `playstation` to `psx`; `famicom_disk_system` to `fds`;
`dc` to `dreamcast`; `ngc`, `gc` to `gamecube`; `vita` to `psvita`.

## Alternates

A row reads the files its options select, and an absent option counts as
the core's current default. A save kept under another mode, or by an
older build of the core that wrote another file, is then not one of the
unit's members. sigil reports it in `alternates` on the unit and on
collect and restore results. Each alternate gives the file, whether every
game shares it, and the option values that take it. A client can ask the
user, or send those values and call again. sigil never picks one on its
own, and a client that ignores `alternates` gets the modern default.

The files are the row's own templates expanded for this game with the
values sent, so a file another option value would rename (a different
card index) is not found. Folder members and layouts with profiles report
none.

Beetle Saturn is the case this exists for. Builds from before 2026-05-11
keep the internal save in `{stem}.bkr` and have no save-method option. A
collect with no options takes `{stem}.srm`, finds nothing, and reports
`{stem}.bkr` with `beetle_saturn_save_method=mednafen`. Sending that value
reads and writes the `.bkr`, whatever the core's age. See
[Saturn](platforms/saturn.md#save-layouts).

## Profiles

The Switch, Wii U, Vita, PS3, PS4 and Xbox 360 emulators keep a game's saves
per user profile, and the Switch, Wii U and Xbox 360 also keep saves every
profile on the device shares. Their rows name each folder a game's saves sit in, with the
area it belongs to:

| Layout | Account | Device | Profile list |
|---|---|---|---|
| yuzu forks | `nand/user/save/0000000000000000/{profile}/{save_id}/` | the same under the all-zero user | `nand/system/save/8000000000000010/su/avators/profiles.dat`; the folder is the profile's UUID with its bytes reversed |
| `cemu` | `mlc01/usr/save/{category}/{save_id}/user/{profile}/` | `user/common/` and `meta/` beside it | `mlc01/usr/save/system/act/{profile}/account.dat` (`PersistentId`, `MiiName`) |
| `vita3k` | `ux0/user/{profile}/savedata/{save_id}/` | | `ux0/user/{profile}/user.xml` |
| `rpcs3` | `dev_hdd0/home/{profile}/savedata/{save_id}*/` | | `dev_hdd0/home/{profile}/localusername` |
| `shadps4` | `home/{profile}/savedata/{save_id}/` | | `users.json` (`user_id`, `user_name`) |
| `xenia_canary`, `xenia_edge`, `xendroid` | `content/{profile}/{save_id}/00000001/` and `.../Headers/00000001/` | the same under the all-zero XUID | `content/{profile}/FFFE07D1/00010000/{profile}/Account`; encrypted, so ids only |
| `ryujinx`, `kenjinx` | `bis/user/save/<index id>/0/` | the same | `system/Profiles.json`; `bis/system/save/8000000000000000/0/imkvdb.arc` says whose each folder is |
| `ppsspp`, `ppsspp_standalone`, `psp_console` | | `PSP/SAVEDATA/{save_id}*/` | none |
| `azahar`, `citra`, `lime3ds` | | `sdmc/Nintendo 3DS/<id0>/<id1>/title/{save_id}/data/` and `.../extdata/00000000/{extdata_id}/` | none |
| `dolphin`, `dolphin_standalone` (Wii) | | `User/Wii/title/{category}/{save_id}/data/` (standalone: `Wii/title/...`) | none |

The PSP, 3DS and Wii keep no profiles: their rows have device folders alone, so
nothing below about picking a profile applies to them.

The profile comes from the request, else from the root path when the root
lies inside a profile's folder, else from the emulator's list when it holds
one profile. Folders the list doesn't name are not a profile's. A profile
id names a listed profile ignoring case, and its saves go to that profile's
folder. An id that names none, from the request or the root path, is used as
given, unless the emulator could never list it: then it is
`SIGIL_ERR_INVALID_ARG`. On Xenia's rows that is anything but 16 uppercase
hex digits, or the all-zero XUID ([xbox360](platforms/xbox360.md#save-layouts)), and on
shadPS4's anything but digits ([ps4](platforms/ps4.md#save-layouts)). With two or
more profiles and none picked, collect returns `SIGIL_ERR_AMBIGUOUS` when one
of them holds the game's saves, and restore when the unit holds an account
save, with `problem` listing them as `id name` (the id alone where the
emulator keeps no name, as Xenia), one per line; a device save
alone needs no profile. A client that doesn't know which profile the user
plays as should ask them: `sigil_save_profiles()` lists the emulator's
profiles without a game, and the result's `profiles` holds the same list.
Pass the answer as `profile` and store it per user.
With the list out of the root's reach, the profile folders holding files
stand for it. Results carry `profiles` and the `profile` chosen.
`maker_profile` is the profile the account saves' own records name as the
one they were made under, where the emulator keeps one (a Xenia Canary
save's header, [xbox360](platforms/xbox360.md#sync)); a client can offer
it when a game binds its save to the profile. Collect reads it from the
saves on disk, restore from the unit, and it is empty when the records name
none or name different ones.

A listing path ending in `/` names a folder with nothing in it. A unit
carries each one inside the game's save folders as a zip folder entry, a
name ending in `/` with no bytes, after its files. Neither `identity_hash` nor
`content_hash` covers these entries, and RomM's own hash skips them, so a
unit with them and one without are the same save: a unit stored without
them settles as unchanged, and isn't uploaded again until a file in the
save changes. Empty folders alone are no save and give no unit.

A unit's member names never carry a profile id, so it restores under any
profile. A
yuzu-fork unit holds `<save_id>/...` for the account save and
`device/<save_id>/...` for the device save. A Cemu unit holds
`<low>/meta/`, `<low>/user/account/` and `<low>/user/common/`, the title
id's low half without the category; an
older unit naming the account folder by its id restores as the account
save. A PSP unit holds each of the game's folders by its own name
(`ULUS10064DATA00/...`, `ULUS10064SETTINGS/...`). An Xbox 360 unit holds
`<title id>/00000001/...` and `<title id>/Headers/00000001/...`, and
`device/<title id>/...` for the all-zero XUID's saves, each header as its
emulator wrote it; restore writes each header as the target's row says, and
identity covers what both forms carry ([xbox360](platforms/xbox360.md#sync)). The size file each yuzu fork keeps in a save folder
(`.yuzu_save_size`, `.citron_save_size`, `.sudachi_save_size`,
`.suyu_save_size`) is never collected, written or removed.

Restore replaces each area the unit carries and leaves the others as they
are: a unit with no device save leaves the device's alone. It writes only
the files whose bytes differ, removes the area's files the unit lacks
through `remove`, and refuses with `SIGIL_ERR_CONFLICT` when an area changed
since its last sync. The state keeps the account area's hash per profile and
the device area's per device, so another profile's sync doesn't read as a
change. A unit member no folder of the game takes, or one whose folder lies
outside the root, is `SIGIL_ERR_NO_TARGET` naming it; Cemu's `meta/`, which
Cemu writes again by itself, is skipped instead. A 3DS unit without
extdata leaves the title's extdata alone. On Ryujinx, restore gives a game
the emulator never ran its save index entries
([switch](platforms/switch.md#save-layouts)).

The root may sit anywhere around the emulator's base folder, the one
holding the row's top folder (`nand`, `mlc01`, `ux0`, `dev_hdd0`, `home`, `content`). Above it,
sigil finds the base in the listing; two candidates are
`SIGIL_ERR_AMBIGUOUS` naming them. Inside it, `root_path` says where: a root
inside a profile's folder picks that profile, and folders outside the root
are out of reach. A root inside one of the game's save folders is
`SIGIL_ERR_INVALID_ARG`, since collect would take part of the save for all
of it. `sigil_save_base()` returns the base and profile for a path, and the
bindings re-root there themselves; `sigil_save_layout_top()` names the top
folder, so a binding can find a base below the root it was given.
