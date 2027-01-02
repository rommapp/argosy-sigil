# Sync

`sigil_collect` gathers one game's saves into the unit that travels to
RomM; `sigil_restore` puts a unit back and reads it back. Sigil keeps what
it must remember between calls in an opaque state blob the caller stores
and passes back. The calls and their fields are on each language's page
([C](quickstart-guides/c.md#sync), [Python](quickstart-guides/python.md#sync),
[Go](quickstart-guides/go.md#sync), [Kotlin](quickstart-guides/kotlin.md#sync),
[Dart](quickstart-guides/dart.md#sync)); this page has the rules they share.
A client written for sigil 1.x starts with
[Migrating to 2.0](migrating-to-v2.md).

## The rule

A file that holds one game's save (cart SRAM, EEPROM or flash, a DS
save, a per-game NVRAM) moves whole. Sigil converts its bytes only where
emulators store the same save differently (N64's word order, DeSmuME's
footer, a Game Boy clock), and a client can upload and restore that file
as it is without sigil ([save-units.md](save-units.md)).

A file that holds many games' saves (a memory card, a VMU, a backup RAM
volume, a drive image) never moves whole. Sigil reads a file with a card
or volume header as a container wherever it sits: collect takes the
game's saves out of it into the unit, and restore merges them back beside
the other games' saves. A file name never decides what a unit holds. The
bytes, or a zip's member names, do; a stored name only places a save or
picks a byte order ([The unit's stored name](#the-units-stored-name)).
A zip holds a set of files, never one save alone.

The client restores before it launches a game and collects after the game
exits. Sigil trusts a unit as the client wrote it: every save in the unit
is the game's or one it carries ([Companions](#companions)), and a save a session wrote that no rule gives a game comes
back in `unowned` for the client to claim
([Unclaimed saves](#unclaimed-saves)).

## What syncs

| System | Unit | Page |
|---|---|---|
| PS1 | one per-game raw card | [psx](platforms/psx.md#sync) |
| PS2 | one per-game 8 MB `.ps2` card with ECC, from a file or PCSX2 folder card | [ps2](platforms/ps2.md#sync) |
| GameCube | the game's `.gci` files, one or a zip, from a raw card or Dolphin's GCI folder | [gamecube](platforms/gamecube.md#sync) |
| Saturn, Sega CD | `backup.ram` or `cart.ram` alone, or a zip of both | [saturn](platforms/saturn.md#sync), [segacd](platforms/segacd.md#sync) |
| Dreamcast | the one VMU holding the game's saves (`vmu_A1.bin`, `vmu_B1.bin`), or a zip of the VMUs present | [dreamcast](platforms/dreamcast.md#sync) |
| Switch, Wii U, PS Vita, PS3, PS4, Xbox 360 | a zip of the game's save folders, without the profile id | [switch](platforms/switch.md#sync), [wiiu](platforms/wiiu.md#sync), [psvita](platforms/psvita.md#sync), [ps3](platforms/ps3.md#sync), [ps4](platforms/ps4.md#sync), [xbox360](platforms/xbox360.md#sync) |
| PSP | a zip of the game's save folders | [psp](platforms/psp.md#sync) |
| Wii | a zip of the title's `data/` folder, under its code | [wii](platforms/wii.md#sync) |
| 3DS | a zip of the title's save folder, its metadata and its extdata | [3ds](platforms/3ds.md#sync) |
| GB, GBC | the cart RAM; a zip of `save.sram` and `clock.rtc` when the emulator kept a clock file for a clock cart | [gb](platforms/gb.md#sync) |
| GBA | the save chip's bytes at the chip's size; a zip of `save.sram` and `clock.rtc` when an emulator kept the clock | [gba](platforms/gba.md#sync) |
| N64 | the one save type the game uses as its neutral member alone (`eeprom`, `pak1` to `pak4`, `sram`, `flash`), or a zip of the types it uses under those names, whichever emulator wrote them | [n64](platforms/n64.md#sync) |
| DS | the raw save, without DeSmuME's footer | [nds](platforms/nds.md#sync) |
| Mega Drive, 32X, Master System, Game Gear | the cart's save RAM as the emulator's file holds it; Pizza Boy SC's packed file spread to the odd offsets | [genesis](platforms/genesis.md#sync) |
| CD-i | the player's 8 KiB NVRAM | [cdi](platforms/cdi.md#sync) |
| Xbox | a zip of the game's `UDATA` and `TDATA` folders off the hard disk's E:, signed as a retail console signs them, a signature locked to the console under a key of zeros | [xbox](platforms/xbox.md#sync) |

What restore writes for each layout, and which options change it, is in
[restore targets](platforms/README.md#restore-targets).

Every volume in a unit is raw, whatever form the emulator stores it in;
restore writes each file back in the emulator's form (gzip, byte
expansion), and a file the emulator hasn't created yet in the form and
size its layout row names.

### The unit's stored name

A unit's bytes say what kind of save it holds. Its name is a hint: it
places a save or picks a byte order, and never decides the kind. Collect
names a unit in `artifact`, and RomM keeps that name as the save's
`file_name`. Pass it back to restore as `unit_name` (`unit_name=`,
`UnitName`, `unitName` in the bindings), exactly as the server reports
it; a unit restores without it too. Restore's result describes the unit
as it received it: its `content_hash` and `shape`, with `artifact` empty.

Restore first takes out the version tag RomM puts before the extension,
` [YYYY-MM-DD_HH-MM-SS-mmm]` with or without the milliseconds
(`backend/utils/uploads.py` `DATETIME_TAG_PATTERN` at `11d04bf`). It then
reads the name as an exact neutral member name, an emulator file's
extension, or the tail of a file name the layout row gives:

- N64: a lone file of 0x8000 bytes is a controller pak when the console
  reads it as one, any copy of its id block passing libultra's checksums
  (`src/io/contpfs.c` `__osGetId` at decompals/ultralib `e24c836`), and
  SRAM when it doesn't; one of 0x20000 bytes is four paks when its first
  0x8000 bytes pass and flash when they don't. EEPROM (0x200 or 0x800
  bytes) and a libretro `.srm` (0x48800 bytes or more) read by their size.
  Any other size is refused with `SIGIL_ERR_UNSUPPORTED_FORMAT`. The name
  places a lone pak: `pak2` or Project64's `_Cont_2.mpk` puts it in pak 2,
  and any other name or none in pak 1. The name picks SRAM's and flash's
  byte order: an emulator's `.sra`, `.fla` or `.srm` means the emulators'
  word-swapped order, and any other name or none means bus order, the
  neutral form collect uploads. A name of one save type on bytes of
  another (`pak1` or `.mpk` on bytes that aren't a pak, `sram` or `.sra`
  on a pak) is refused with `SIGIL_ERR_UNSUPPORTED_FORMAT`, naming the
  unit's stored name in `problem`. A lone file touches only its own save
  type's file, or its place in the `.srm` or `.mpk`; a zip is the game's
  whole save and clears the types it lacks.
- Saturn, Sega CD, Dreamcast: the device name (`cart.ram`,
  `vmu_B1.bin`), or the end of a file name the layout row gives a device
  (`.bcr`, `_cart.brm`, `.B1.bin`), places a raw volume on that device.
  Any other name, or none, places it on the platform's main device
  (internal memory, VMU A1). The volume's size never places it: Yaba
  Sanshiro's 4 MiB internal volume is a 32 Mbit cart's size. A volume
  whose saves don't fit where it goes is refused with
  `SIGIL_ERR_NO_SPACE`, the save that didn't fit in `problem`.

A unit of one save file is that file raw, never a zip of one member. A
zip unit holds two or more files, or a save folder under its paths.

### Units from before sigil

Restore also reads the shapes clients uploaded before they used sigil's
units, and writes the save exactly as it would from sigil's own unit. The
next collect then gives the save in sigil's form; upload that.

| System | Shape restore reads |
|---|---|
| PS1 | a raw card, or a flat zip of cards under any names (Beetle's `{stem}.0.mcr` and `{stem}.1.mcr`) |
| PS2 | a zip of PCSX2 save folders, `<folder>/<file>`, or the same under `<card>.ps2/` |
| GameCube | a raw `.gci`, or a flat zip of `.gci` files; of two files with one identity, the first by name, as Dolphin loads a folder |
| Saturn, Sega CD, Dreamcast | a raw volume file as the emulator stored it (gzip and byte expansion included), the main volume unless its stored name ends as the layout names another device's file, or a flat zip of them under their on-disk names, each matched to its volume by the layout's file names |
| Wii U | a zip naming the account folder by its id (`<save_id>/user/80000001/`) |
| Wii | the title folder zipped from its code (`<code>/data/...`, `<code>/content/...`); `content/` is left out |
| 3DS | a zip rooted at `data/` and `extdata/` |
| Xbox 360 | Xenia's `content/` folder zipped as it is (`<XUID>/<title id>/00000001/...`, `<XUID>/<title id>/Headers/00000001/...`, `0000000000000000/<title id>/...`); each profile folder and the gamer pictures (`<XUID>/FFFE07D1/`) are left out |
| GB, GBC | a raw `.srm`, a `.sav` with its clock appended, or a zip of an emulator's `.srm` and `.rtc` |
| GBA | any emulator's file (gpSP's 128 KiB, mGBA's 128 KiB with its clock inside when the ROM names the chip and the clock and the chip isn't 128 KiB flash, VBA Next's 136 KiB, a standalone mGBA `.sav` with its clock), a zip of one, or a zip of `save.sram` and a `clock.rtc` of any size (one that isn't mGBA's 16 bytes is left out) |
| N64 | a libretro `.srm`, or any one emulator file at its full size (`.eep`, `.sra`, `.fla`, `.mpk`, `_Cont_<n>.mpk`) read by its bytes as [The unit's stored name](#the-units-stored-name) says, or a zip of an emulator's files (`.srm`, `.eep`, `.sra`, `.fla`, `.mpk`, `_Cont_<n>.mpk`) |
| DS | a raw save, or a DeSmuME `.dsv` with its footer |
| Mega Drive, 32X, Master System, Game Gear | a raw `.srm` from genesis_plus_gx or picodrive, or a zip of the one save as `save.sram`, `.srm` or `.sav` |
| Xbox | a zip of `UDATA/` and `TDATA/` as they sit on a drive's E:, in any case, other games' folders left out |
| CD-i | the raw NVRAM, or SAME CDi's NVRAM folder zipped (`<stem>/cdimono1/mk48t08`) |
| Any | any of the above, or sigil's own unit, ending in the hardcore marker Argosy appended (`{"h":true,...}`, its length as a little-endian u32, then `ARGOSY` 01 00). Restore leaves the marker out of the saves and sets `hardcore_marker`; `content_hash` still covers it |
| PS1, PS2, GameCube | a companion's own unit, uploaded under the companion's title before sigil 2.0 carried companions in the game's unit: it restores as that title's unit, since its saves carry that title's ids |
| Switch | one folder rooted at `<title>/`, in a zip whose entries aren't dated 1980-01-01 as sigil's are: the device save for the titles that keep theirs on the device (Animal Crossing: New Horizons, Nintendo Switch Sports, 1-2-Switch, Ring Fit Adventure, the four Labo kits, Go Vacation), the account save for any other |

## Whose saves

A game's saves are the ones carrying one of its ids, on its own card and on
the shared cards beside it; on an Xbox drive, the two folders named
after its title id ([xbox](platforms/xbox.md#sync)). Restore puts each save back on the card it was
on, or on the game's own card when it is new; it never touches another
game's save, and refuses with `SIGIL_ERR_NO_SPACE` before writing when the
saves don't fit. A unit holding none of the game's saves is refused with
`SIGIL_ERR_NOT_FOUND`. A save of another game inside a card platform's
unit is carried (see [Companions](#companions)).

Saturn, Sega CD and Dreamcast saves carry no game id. Every save on a
per-game volume (Beetle Saturn's `<stem>.srm` and `.bcr`, genesis_plus_gx
with `system_bram` = `per game`, flycast's per-game VMUs) is the game's. On
a shared volume (genesis_plus_gx's default `scd_U.brm`, Beetle's shared
volumes, Yaba Sanshiro's `backup.bin`, flycast's `vmu_save_A1.bin`,
redream's `vmu0.bin`) a save belongs to the game the user claimed it for,
else to the game the state
learned it belongs to, else to the game the save-name table gives it by one
of the ids in `title_id` or `game_ids` (`src/save_names.c`; Saturn and
Sega CD product codes as the disc header spells them, Dreamcast product
numbers), else to the companion the table gives it by one of that
companion's `game_ids`. A companion's save stays on the volume and out of
the game's unit. The rest are unclaimed saves; see below. Restore records
every save the game's unit holds as the game's, so a save the table gives
another game stays in this game's unit once restored from it.

For a shared volume, set the emulator to keep a volume per game where it
can (genesis_plus_gx's `system_bram`, Beetle Saturn's save method,
flycast's per-game VMUs): every save on it is then the game's. Without
that, the user's claims decide first, then the owners the state learned,
then the save-name table.

### Unclaimed saves

Collect names the saves on a shared volume that no rule gives a game in
`unowned`. They stay on the volume: restore injects the game's saves
beside them and never takes them off. They're real saves of a game sigil
couldn't identify. Call them unclaimed saves to the user.

- A client claims a save by passing its name, exactly as `unowned` gave
  it, in `claimed` on that game's collect. From then on the save is that
  game's: it travels in that game's unit, and the state remembers the
  owner. A later claim for another game moves it, so a wrong claim is
  undone by claiming the save for the right game.
- `unowned_changed` counts the names at the front of `unowned` that are
  new or rewritten since the last collect saw their volume; it is 0 on a
  volume no collect has seen. To claim what a session wrote, collect once
  before launching the game, then claim the first `unowned_changed`
  names from the collect after it exits. Without the collect before
  launch, those names include whatever any other game wrote since.

On layouts with profiles, the profile decides whose saves are taken: see
[save-units.md](save-units.md#profiles).

## Restoring into a volume

The client restores before launch and collects after exit. Restore
injects the unit's saves into each volume as it is: it removes the
game's saves there, puts the unit's in, and keeps every other save and
the file's form (gzip, byte expansion). A volume too full for the game's
saves beside the others refuses with `SIGIL_ERR_NO_SPACE`, naming the
save in `problem`: Saturn's 32 KiB internal volume and a full VMU fill
up this way.

A shared volume takes the inject only when it is as the last collect or
restore saw it. Otherwise restore refuses with `SIGIL_ERR_UNCOLLECTED`,
naming the volume in `problem`: call collect for the game that ran last,
upload, then restore again. A volume the state holds no record of, as on
a client's first sync, is taken as it stands, as a collect would record
it. The game's saves on it still go through the conflict check: one that
differs from the unit refuses with `SIGIL_ERR_CONFLICT` until the user
agrees to `overwrite_local`, so a first restore never overwrites progress
the server lacks.

A volume holds one save under a name. When a save on the volume that the
owner rules don't give the game has the name of a save in the unit (the
game's save from before this device claimed it, or another game's save
of the same name), restore refuses with `SIGIL_ERR_EXISTS` before
writing, naming each such save in `problem`, one per line, spelled as
`unowned` spells it. Ask the user whether it is this game's save. If it
is, restore again with it in `claimed`: the save is then the game's, the
conflict check weighs it against the unit, and the unit's save replaces
it. If it isn't, the two games' saves can't share the volume.

Every restore records what it wrote and what it replaced. A collect that
then finds the replaced saves back, as a core that unloads after the
restore writes them, sets `restore_again`: restore again instead of
uploading.

## Compressed saves

RetroArch's `save_file_compression` writes saves in RZIP: `#RZIPv`, a
version byte (1 for deflate, 2 for Zstandard, which current builds write
where it's compiled in), `#`, the chunk and total sizes, then the
compressed chunks. Collect, restore and `sigil_save_hash` read any save
file, card or volume through it, so a compressed save gives the same unit
and hash as the same save uncompressed. Restore writes uncompressed files,
which RetroArch reads either way. An RZIP file whose chunks don't
decompress is read as it is, and so as damaged where a card or volume
belongs.

## Damaged files

A card or volume file sigil can't read as what its path holds (no card
magic, cut short, an internal volume where a cart goes) is damaged, and so
is a save folder of the game or a companion that sigil can't pack. So is a
card or volume holding a corrupt save that may be the game's or a
companion's (one carrying their id, one the owner rules give them, or one
whose name the card lost), since collect would read that save as deleted.
Restore keeps another game's corrupt save on a shared volume in place.
`repair` rebuilds
the structures sigil can rebuild (a `.vmp` signature, a PCSX2 index or
superblock) and changes none of the rest: sigil never writes over saves it
can't read.

A card refused for a corrupt save goes through a separate call,
`sigil_card_repair` (`repair_card` in the bindings). It repairs only what
the card's own records prove and reports everything damaged, each save
marked repaired or unrecoverable. It writes nothing. The client keeps the
original, writes the repaired card back if the user agrees, and collects
again; a save left unrecoverable keeps the card refused.

| Format | Repaired | Reported unrecoverable |
|---|---|---|
| Dreamcast VMU | a data save whose chain was never written (`chain-unwritten`), when its blocks sit free from its first block down, where the BIOS allocates them, and pass the save's VMS header CRC | a chain that loops or ends early, one whose length disagrees with the directory, blocks two saves share, blocks in use, a CRC mismatch, and a save with no CRC to check (a game file, or a CRC of 0) |
| GameCube | a directory or block table copy that fails its checksum, from the copy that passes, as the console's `__CARDCheck` does (`copy-damaged`) | a save whose chain only the damaged copy held |
| PS1, PS2, Saturn, Sega CD | | every corrupt save the listing names (`chain`) | An empty card file counts as no card, and so does one with
every byte 0xFF, the erased card AetherSX2, NetherSX2 and ARMSX2 create for
a slot never used: collect passes over it and restore may format it.
A GB, GBC, GBA, DS, Mega Drive, 32X, Master System or Game Gear save with
every byte 0xFF counts as no save too, since that is how an emulator fills
save RAM no game has written ([gba](platforms/gba.md#sync)).

## Writing and removing

`write` and `remove` only ever get relative paths with no `..` segment;
sigil fails the restore with `SIGIL_ERR_IO` before passing any other.

`write` replaces a whole file, and a write that fails must leave the file
as it was: one file can hold every game's saves (a shared card or volume).
The [save folder](#save-folders) writes a temporary file beside it, named
`.sigil-<random>.tmp`, and renames it over the file, keeping its
permissions. A caller with its own `write` does the same.

A restore that changes more than one file (a game's two PPSSPP save
folders, a Saturn's internal volume and cart, an N64 game's paks, a PCSX2
folder card) changes them all or none when the request gives `rename`,
which moves a file over another in one step. Restore then writes each
file to a temporary file beside it, `.sigil-stage-<n>.tmp`, through
`write` or `write_from`, and reads it back from there. Removals wait. Only
once every file is written and verified does it rename each temporary
file over its file and make the removals, in the order it made them, so
an order a format needs (the Switch save index's `lastPublishedId` before
the index) holds.
A write or read-back that fails before then is `SIGIL_ERR_IO` naming the
file in `problem`; restore removes its temporary files through `remove`
and every file is as it was. A folder it made for a new file can stay
behind, empty.

What can still fail is a rename or a removal once the first has gone
through. Restore stops there with `SIGIL_ERR_IO`, `problem` naming the
file, and removes the temporary files left. The result carries `state`,
which the client stores as after a restore that succeeded: it records the
restore as unfinished. The next collect sets `restore_again` instead of
`changed`, so the client restores again instead of uploading the mix, and
the next restore takes the files on disk as sigil's own writes: no
`SIGIL_ERR_CONFLICT` and no `SIGIL_ERR_UNCOLLECTED` over them. A collect
that finds the files as the restore would have left them clears the
record.

Without `rename`, restore writes each file in place, one after another,
and a failure part way leaves some files new and some old. It reports
that the same way: `SIGIL_ERR_IO` naming the file, with the state that
records the restore as unfinished. The save folder and Kotlin's
`PosixFileAccess` give `rename`; a Kotlin `SigilFileAccess` gives it by
implementing `SigilRenameFileAccess`.
Where saves are files of their own (Dolphin's GCI folder, PCSX2 folder
cards, layouts with profiles), restore removes the files of the game's
saves the unit lacks through `remove`; it refuses with
`SIGIL_ERR_INVALID_ARG`, writing nothing, when it must remove a file and
`remove` is `NULL`. A path ending in `/` is a directory sigil emptied (a
dropped PCSX2 save folder, which PCSX2 would still show): remove it. A file
the unit holds in other letter case (`PARAM.sfo` on disk, `PARAM.SFO` in
the unit) is removed before the unit's file is written, not after: on a
file system that ignores case the two are one file. The save ends spelled
as the unit spells it, on either kind of file system.

Some games keep empty folders in their save and call it corrupted without
them, as Mario Kart 7 on 3DS does. On a layout with profiles a unit carries
them ([Profiles](save-units.md#profiles)), and restore makes the ones the
listing doesn't show through `make_dir`, after the files. It makes them
also when the files on disk already match the unit, so a save that lost
its empty folders gets them back. Restore never removes an empty folder the
unit lacks. Without `make_dir` it leaves the unit's empty folders out and
restores the files. The save folder and `PosixFileAccess` give `make_dir`;
a Kotlin `SigilFileAccess` gives it by implementing
`SigilFolderFileAccess`.

`write` takes a whole file. Where every game's saves sit inside one large
file, an Xbox hard-disk image, a request may also give `write_at`,
which writes part of a file that is there at a
byte offset and returns once the bytes are stored. Restore then writes
only the parts of the image that change, in place, each run at most
1 MiB, and reads them back. Without `write_at`, restore holds the image in
memory and hands it to `write` whole, which it refuses to do for an image
over 2 GiB. The Python, Go, Kotlin and Dart bindings write whole files
unless the caller asks for parts: `writes_parts=True`, `WritesParts`,
`writesParts = true` with a `SigilPartFileAccess`, or `writesParts: true`.

The parts go out in an order that keeps the image whole after each of
them ([xbox.md](platforms/xbox.md#writing-in-parts), which also says how
that was checked). A restore through `write_at` that stops part way,
because the process ends, the power goes or a write fails
(`SIGIL_ERR_IO`), leaves every reference in the image counted and every
chain on the drive whole, with each of the game's two save folders either
as it was or as the unit has it. What it can leave behind is space nothing
uses, never a broken save: clusters the image counts that nothing refers
to, which `qemu-img check` reports as leaked and `qemu-img check -r leaks`
frees, and clusters E:'s FAT marks used that no file holds. Restoring again
finishes the job and leaves that space as it is. A power cut keeps the
order only when each `write_at` is stored before it returns, as the
save folder's are.

## Save folders

A client whose saves sit in a folder on a local file system doesn't write
these callbacks itself. `sigil_sync_folder_open` opens the folder as the
save root of a sync request, lists it when the request holds no listing,
and fills `open`, `write`, `write_at`, `write_from`, `remove`, `rename` and
`make_dir`;
`sigil_save_folder_open` does the same for a `sigil_save_request`, with
`open` alone. `sigil_save_folder_free` ends both. The Python, Go and Dart
bindings reach every save root through it, and so does Kotlin's
`PosixFileAccess`.

- The listing holds the files directly in the root, and the files under
  each folder `sigil_save_layout_subdirs` names, 12 levels deep. On a layout
  with profiles whose top folder (`nand`, `bis`, `mlc01`, ...) isn't in the
  root, it takes those folders under each folder up to 5 levels below the
  root that holds the top folder. Paths are `/` separated.
- On a layout with profiles the listing also holds each empty folder, its
  path ending in `/`. A folder holding only sigil's temporary files is empty.
  A client that builds its own listing lists them the same way; one it
  leaves out isn't collected.
- Each name is as the directory spells it, under the subfolder as the layout
  spells it. On a case-insensitive file system a layout's `User/GC` found as
  `user/gc` lists as `User/GC/...`, and a write under another case reaches
  the file there and keeps its name: the save folder renames over the path
  the file system resolves.
- Every path resolves under the root. A path with a `..` segment or an
  absolute one fails, and so does one whose symbolic links lead outside the
  root: open, write and remove refuse it, and the listing leaves it out. A
  link that stays inside the root is followed, and a write through it
  replaces the file it leads to, so the link stays. `remove` takes a link
  itself away, never what it leads to.
- `write` and `write_from` write a temporary file in the target's folder,
  store it (`fsync`, `FlushFileBuffers`), and rename it over the target
  (`rename`, or `ReplaceFileW` keeping the target's attributes on Windows),
  making the folders above it. `write_at` writes in place and stores before
  it returns. `remove` with a trailing `/` removes an empty folder.
  `rename` moves a file over another the same way, keeping the target's
  permissions, and stores the folder. `make_dir` makes a folder with the
  folders above it, and succeeds when it is there already.
- The temporary files sigil writes, named `.sigil-<...>.tmp`, are never
  listed, so a write the process never finished isn't collected or
  restored over. `sigil_sync_folder_open` deletes the ones it passes while
  it lists; `sigil_save_folder_open` leaves them. Kotlin's walker for
  another `SigilFileAccess` leaves them out of its listing too.
- On Windows the save folder takes `\` or `/` and reaches every path in the
  `\\?\` form, so paths past `MAX_PATH` work.

Kotlin keeps its own walker for any other `SigilFileAccess`: Android's
storage access framework names files by document URIs, not paths, so no
C call can reach them. This is the one binding that walks a save root
itself.

## Large saves

`sigil_collect` returns the unit in memory and `sigil_restore` takes it
in memory, so a save of a gigabyte costs a gigabyte of memory at least.
Two more calls move the unit as a stream instead, and give the same unit
and the same hashes:

- `sigil_collect_to` writes the unit through a `sigil_unit_sink`, a
  `write_at(offset, bytes)` callback, instead of returning it in `data`,
  which stays `NULL`. On a layout with profiles each file is read from
  `open` and written to the sink in 1 MiB chunks: the local header, the
  bytes deflated, then the CRC and sizes written again into that header,
  12 bytes at a lower offset. No file carries a data descriptor, so a
  reader that walks the local headers without the central directory
  reads the unit. The unit is whole only when the call returns
  `SIGIL_OK`.
- Every zip unit sigil writes deflates its files, in memory or to a sink,
  with the same bytes either way. A save that is mostly empty, as some
  games' stage files are, travels at a fraction of its size on disk.
  Hashes cover the files' own bytes, never the zip's, so a unit hashes
  the same whether its files are stored or deflated.
- `sigil_collect_to` with no sink is a hash-only collect: it reads and
  hashes every file and writes nothing. The result is the collect's,
  hashes, `changed` and state included, with no `data`. Use it to learn
  whether a save changed before writing a large unit anywhere.
- `unit_size` gives the unit's length from every
  collect: the length of `data`, or of what the sink got. Hash-only, it is
  the length the unit would have with every file stored, since nothing
  is compressed.
- `sigil_restore_from` reads the unit through a `sigil_io` of known size.
  On a layout with profiles it reads the central directory, then each
  member in chunks: a stored member as a range of the stream, a deflated
  one inflated as it is read. The files on disk are hashed in chunks, and
  the hardcore marker is looked for in the last 1036 bytes alone.
- `write_from` writes a file of the save root
  from a stream, with `write`'s contract: a temporary file renamed over
  the old one, 0 once stored. With `rename` it writes to restore's own
  temporary file, so a large save is on disk twice, the old and the new,
  until the restore renames it ([Writing and removing](#writing-and-removing)).
  On a layout with profiles,
  `sigil_restore_from` hands each member to it as a stream over the unit,
  then reads the file back in chunks and checks its length and MD5.
  Without `write_from` each member is read whole, one at a time, and
  handed to `write`.

The bindings write the unit to a file and read it from one:
`collect_to` and `restore_from` in Python, `CollectTo` and `RestoreFrom`
in Go, `collectTo` and `restoreFrom` in Kotlin and Dart.

The streaming calls stream only where saves can be large, the layouts
with profiles (Switch, Wii U, PS Vita, PS3, PS4, PSP, Wii, 3DS, Xbox 360).
Every other unit (a card, a volume, a cartridge's save, an Xbox drive's
folders) is built or read whole, as `sigil_collect` and `sigil_restore`
do, then written to the sink or restored. On layouts with profiles, Xbox
360 content headers are read whole too, since restore rewrites each in
the form the target emulator keeps.

`sigil_collect` and `sigil_restore` cap each file of a layout with
profiles at 512 MiB, since they hold it in memory. The streaming calls
take any file that fits the unit.

A unit is a zip without zip64, so it holds less than 4 GiB and at most
65535 files. A collect that would pass either refuses with
`SIGIL_ERR_UNSUPPORTED_FORMAT`, and refuses before writing a file whose
stream says it won't fit. A file whose stream gives more or fewer bytes
than its size says refuses with `SIGIL_ERR_IO`: the file changed while it
was read.

## Companions

A game that reads an earlier title's save, as a sequel reads its prequel's,
lists that title in `companions` on collect. On a card platform (PS1, PS2,
GameCube), collect carries the companion's saves beside the game's in the
game's own unit, one card (or GCI files) uploaded under the game's title
only. Carried saves:

- stay out of `identity_hash`, `changed` and the conflict check;
- go back on restore only where none of the game's cards (or its GCI
  folder) holds a save of their id: a copy already there is the
  companion's own, and restore leaves it as it is;
- are never removed by a restore.

The unit decides on restore: a save carrying one of the game's ids is the
game's, and a save carrying any other id is carried, whatever
`companions` the restoring request lists. A GameCube carried save from
another region than the game is refused with `SIGIL_ERR_REGION`.

Collect names, in `other_ids`, the ids on the game's own card (the
layout's per-game card, not a shared one) that are neither the game's, a
disc id in `game_ids`, nor a companion's, each with its save count. Pass
one in `companions` to carry its saves. Saves whose name carries no id,
such as PS2's system saves (`BADATA-SYSTEM`, `BWNETCNF`), aren't listed. A
PCSX2 folder card shows the game only its own, its companions' and the
system's folders, so it lists none.

A unit holding none of the game's saves, only saves under other ids,
restores those saves as the game's: a re-release often keeps its first
release's id on the saves it reads and writes (Resident Evil 2 Dual
Shock Ver., `SLUS-00748`, loads the original's `SLUS-00421` saves).
Restore names those ids in `other_ids`, so a client can ask the user
whose they are and pass each in `game_ids` or `companions` from then on.
An id the request lists as a companion's is never taken as the game's:
a unit of a companion's saves alone is `SIGIL_ERR_NOT_FOUND`.

On a volume platform (Saturn, Sega CD, Dreamcast) saves carry no id: a
companion's saves on a shared volume are told apart by the save-name table
and claims, as in [Whose saves](#whose-saves), and stay on the volume.
Layouts of plain files (carts, profiles, an Xbox drive) take no companions
(`SIGIL_ERR_INVALID_ARG`).

## State

One state blob serves every game of a platform and emulator. It files a
game's last sync and its last restore under the lowest of `title_id` and
`game_ids`, so every disc of a set shares them, or under the content's
stem when the request has no id. The owners it learned for saves on a
shared volume name a game the same way.

When a game first syncs with an id and the blob holds nothing under that
id, sigil reads the records filed under the content's stem as the game's:
the last sync, the last restore, and every save claimed or learned for it.
The state that call returns holds them under the id and no longer under
the stem, so a save claimed before the id appeared stays in the game's
unit, and a restore compares against the last sync instead of reporting a
conflict. For a disc set, that is the stem of the disc being synced; once
the id holds records, another disc's stem records stay where they are.

A restore that stopped with some of its files written files that under
the game too, with the identity the restore would have left. Until a
restore finishes or a collect finds that identity on disk, collect sets
`restore_again` and restore raises no conflict over the files.

## Refusals

Restore refuses, writing nothing, with:

| Code | When | `problem` |
|---|---|---|
| `SIGIL_ERR_CONFLICT` | the saves on disk changed since the last sync and `overwrite_local` is 0 | |
| `SIGIL_ERR_UNCOLLECTED` | a shared volume changed since the last collect or restore saw it; one the state has no record of never refuses this way | the volume |
| `SIGIL_ERR_NO_SPACE` | the saves don't fit; `blocks_short` says by how much | the save |
| `SIGIL_ERR_REGION` | a GameCube carried save is from another Dolphin region than the game | the save |
| `SIGIL_ERR_DAMAGED` | a file the saves go in is damaged and `repair` is 0, it isn't a card sigil can read, or it holds a corrupt save of the game or a companion (above) | the file |
| `SIGIL_ERR_AMBIGUOUS` | more than one file could be the emulator's card and the options don't say which: Dolphin raw cards of two sizes with no `MemoryCardSize`. On layouts with profiles, two or more profiles and none picked, for a unit with an account save (ask the user which profile is theirs; `profiles` or `sigil_save_profiles` lists them); or two emulator folders under the root. Or one file the options make two of the game's volumes: Sega CD content named like genesis_plus_gx's shared cart ([Sega CD](platforms/segacd.md#sync)). Collect refuses the same way | the files, the profiles as `id name` (the id alone where the emulator keeps no name), or the folders, one per line |
| `SIGIL_ERR_NO_TARGET` | the unit holds a volume the emulator's settings keep no file for: a `cart.ram` for a core with no cart, a VMU port flycast doesn't keep per game or redream has no file for. On layouts with profiles, a member no folder of the game takes, an account save with no profile there, or a folder outside the root. On Xbox, the save root holds no drive image, or a file's name can't be a FATX name | the unit member; the drive image's name when there is none |
| `SIGIL_ERR_UNSUPPORTED_FORMAT` | layouts with profiles: two unit members go to one file. N64: a lone file's stored name names another save type than its bytes hold ([The unit's stored name](#the-units-stored-name)) | N64: the unit's stored name, as `unit_name` gave it |
| `SIGIL_ERR_CRYPTO` | Xbox: the saves have to be signed again for the emulator, and a file holds bytes no signature sigil finds accounts for ([Signatures](platforms/xbox.md#signatures)). Pass it in `claimed` once the user says to copy it as it is: the game may refuse it. Collect refuses the same way | each such file, one per line |
| `SIGIL_ERR_NEEDS_KEY` | Xbox: the saves have to be signed again, and a key for it is missing. Collect refuses the same way | what holds the key: `xbox_signature_key`, the result's field, or `eeprom_path`, the option |
| `SIGIL_ERR_IO` | a unit member's path would leave the save root, or a file the listing holds won't open through `open`. Collect refuses the same way, so a file it can't read never counts as no saves | |
| `SIGIL_ERR_EXISTS` | Dolphin's GCI folder holds other games' files under the name Dolphin gives a new save and each of its ten `0`-inserted forms, so Dolphin would write over one. Saturn, Sega CD, Dreamcast: a save the owner rules don't give the game has the name of a unit save ([Restoring into a volume](#restoring-into-a-volume)); pass it in `claimed` once the user says it is the game's | the save; on a volume each save in the way, one per line |
| `SIGIL_ERR_INVALID_ARG` | a file the layout row names comes from an option the request doesn't send, or sends empty, and the emulator has no default for: `xemu`'s `hdd_path`. Ask the user for the setting and pass it in the options. Any other bad request returns this code with no `problem` | the option's key |

Collect refuses with `SIGIL_ERR_DAMAGED`, `SIGIL_ERR_AMBIGUOUS`,
`SIGIL_ERR_CRYPTO`, `SIGIL_ERR_NEEDS_KEY`, `SIGIL_ERR_IO` and
`SIGIL_ERR_INVALID_ARG` naming an option in the same
way. With each of these the call still sets `*out`; free it as usual.

Restore also fails, once it has begun to write, with:

| Code | When | `problem` |
|---|---|---|
| `SIGIL_ERR_IO` | a write, read-back, rename, removal or new folder failed. With `rename`, nothing changed unless a rename, removal or new folder failed after the first went through; without it, the files before the one named are written. Either way `*out` carries `state` to store, which records a restore that changed files as unfinished ([Writing and removing](#writing-and-removing)) | the file |
sigil reports and the client decides: re-run with `overwrite_local` or
`repair` once the user agreed, or leave the saves as they are.
