# Changelog

What changes for an application that calls sigil, release by release.
Versions follow [semver](https://semver.org): a major version may change
the C API, a binding's API or a unit's shape; a minor version adds to
them; a patch fixes behaviour without changing any of them. Every binding
releases in lockstep with the C library, and units collected by an older
version keep restoring ([sync.md](docs/sync.md)).

## Unreleased

### Fixed

- Restore no longer loses a file whose name on disk differs from the
  unit's only in letter case (`PARAM.sfo` on the device, `PARAM.SFO` in the
  unit) on a file system that ignores case (FAT, exFAT, NTFS, APFS). Restore
  wrote the unit's file and then removed the old name, which there is the
  same file. It now removes the old name first, and the save ends spelled as
  the unit spells it. This covers the layouts with profiles (3DS, Wii,
  Wii U, Switch, PSP, Vita, PS3, PS4, Xbox 360) and PCSX2 folder cards
  ([sync.md](docs/sync.md#writing-and-removing)).

## 2.3.0

### Added

- `SIGIL_PLATFORM_PS4` (`ps4`) and the `shadps4` layout. Extraction reads a
  game's id from `sce_sys/param.sfo`, in a game folder or a `.zar`; a `.zar`
  needs the `ps4` hint, since the extension alone still reads as Xbox 360.
  `save_id` is the folder shadPS4 saves in, which for some releases is
  another release's id. Collect and restore carry the game's save folder
  from and to one shadPS4 user; four exist from its first start, so pass
  `profile` ([ps4](docs/platforms/ps4.md)).
- `sigil_io_open_zar` takes a member inside a folder of the archive
  (`sce_sys/param.sfo`), not only one in its root.

### Fixed

- PSP: the installs Monster Hunter Freedom Unite (Europe, `ULES01213DAT`)
  and Metal Gear Solid: Peace Walker (USA, `ULUS10509DAT`) write through the
  savedata dialog are left out of the unit, as installs from the game-data
  installer already were. Collect no longer carries hundreds of MB of
  game data beside the save; restore leaves the folders on the stick, and a
  unit from before that carries one restores it whole
  ([psp](docs/platforms/psp.md#sync)).
- 3DS: a bundle Azahar writes (`.bcci`, `.bcxi`, `.bcia`) yields its game's
  id. Azahar's tar headers carry no `ustar` magic, and sigil required it, so
  these bundles came back not found; only rom-converto's read. Entries whose
  name starts with a dot (a macOS `._` companion) are skipped, as Azahar
  skips them ([3ds](docs/platforms/3ds.md)).

## 2.2.0

### Added

- `SIGIL_PLATFORM_GENESIS` (`genesis`): extraction reads a Mega Drive ROM
  header's backup RAM entry into `SIGIL_RESULT_V7`'s `genesis_ram_type`,
  `genesis_ram_start` and `genesis_ram_end`. `.md` and `.gen` name the
  platform; a file without `SEGA` at 0x100, an interleaved `.smd` among
  them, is refused. Every binding sets V7 and carries the fields
  (`genesis_ram_*` in Python, `GenesisRAM*` in Go, `genesisRam*` in Kotlin
  and Dart), and `persisted` takes them. The struct grows by the fields: a
  C caller that allocates `sigil_result` itself and sets V7 needs the new
  header; V6 and older keep working as before.
- The `pizzaboysc_standalone` layout, `{stem}.sav`: Pizza Boy SC's Mega Drive
  saves of 8-bit RAM on the odd addresses, which it keeps packed. Collect
  spreads them into the unit genesis_plus_gx's saves make, and restore packs
  it; pass the extract result in the save request. Other carts, and 32X,
  Master System and Game Gear, refuse ([genesis](docs/platforms/genesis.md#pizza-boy-sc)).
  Units already on servers are unchanged.
- `disc_number` and `disc_count` on the result (`SIGIL_RESULT_V7`): which
  disc of a set this is, counted from 1, and how many discs the set has,
  as the disc's own header says. Saturn and Dreamcast give both, GameCube
  and Wii discs the number alone, and both are 0 elsewhere or when the
  header doesn't say ([disc numbers](docs/identification.md#disc-numbers)).
  Every binding carries them (`disc_number` and `disc_count` in Python,
  `DiscNumber` and `DiscCount` in Go, `discNumber` and `discCount` in
  Kotlin and Dart).

### Changed

- Original Xbox: the signature search tries every start only in files up
  to 1 MiB, as xbased's importer does, and doesn't search a file over
  128 MiB, which it reports in `problem` like any file it can't account
  for. A 4 MiB file with no signature takes a quarter of the time it did.

## 2.1.2

### Fixed

- The Python binding declares `SIGIL_RESULT_V6`, so `extract` and every
  call that builds a result work; in 2.1.1 they raised `AttributeError`,
  and the release has no Python wheels.

## 2.1.1

### Added

- `SIGIL_RESULT_V6`: the result gains `header_title`, the game's name as a
  Dreamcast, Saturn or Sega CD disc header spells it. Unrelated discs can
  share a product number on those platforms, so `title_id` names a game
  together with it ([shared product numbers](docs/identification.md#shared-product-numbers)).
  Every binding sets V6 and carries it (`header_title` in Python,
  `HeaderTitle` in Go, `headerTitle` in Kotlin and Dart), and `persisted`
  takes it. The struct grows by the field: a C caller that allocates
  `sigil_result` itself and sets V6 needs the new header; V5 and older keep
  working as before.

## 2.1.0

### Added

- The `gopher64` layout: Gopher64's `.eep`, `.sra`, `.fla` and `.mpk` in
  its `saves/` folder, collected into the same N64 unit as the other
  emulators' files and restored with SRAM and flash in the byte order
  Gopher64 keeps them ([n64](docs/platforms/n64.md)).
- The `redream` layout: redream's shared VMUs, `vmu0.bin` to `vmu3.bin`
  for ports A1 to D1, collected and restored as the same unit as
  flycast's ([dreamcast](docs/platforms/dreamcast.md)).
- The `xbased` layout: xbased's hard-disk folder, collected into the same
  Xbox unit as xemu's. Saves are signed again between emulators that sign
  them differently: the unit holds them as a retail console signs them,
  with signatures locked to a console under a key of zeros, so no
  console's key goes in a unit ([xbox](docs/platforms/xbox.md#signatures)).
  The `eeprom_path` option on `xemu` names the console's EEPROM; `x1box`
  reads its `eeprom.bin`. A file sigil can't sign again is refused with
  `SIGIL_ERR_CRYPTO`, and `claimed` copies it as it is.
- `SIGIL_RESULT_V5`: the result gains `n64_sha256`, the ROM's SHA-256 in
  `.z64` order, and `n64_gopher64_name`, the name Gopher64 gives the
  game's saves, and `xbox_signature_key`, the key from the XBE
  certificate an Xbox game's saves are signed with. Store them with the
  other platform fields. Every binding sets V5 and carries them
  (`n64_sha256`, `n64_gopher64_name` and `xbox_signature_key` in Python,
  `N64SHA256`, `N64Gopher64Name` and `XboxSignatureKey` in Go, `n64Sha256`,
  `n64Gopher64Name` and `xboxSignatureKey` in Kotlin and Dart). The struct
  grows by the three fields: a C caller that allocates `sigil_result`
  itself and sets V5 needs the new header; V4 and older keep working as
  before. A result stored before V5 has none of them, so a game needs its
  ROM identified again before Gopher64's saves can be found or an Xbox
  save signed again.

### Changed

- On a card platform, restore of a unit holding none of the game's saves
  takes the saves it holds under other ids as the game's, where it was
  `SIGIL_ERR_NOT_FOUND`, and names those ids in `other_ids` so a client
  can ask whose they are. A re-release's saves often carry its first
  release's id. Ids the request lists as companions are never taken.
- sigil opens no file outside the save root through the request's `open`,
  as it already wrote none: a path a request value leads out of the root
  (an option's file name, a member path) reads as missing. A `profile`
  that isn't one folder name (`..`, or holding `/`, `\` or `:`) is
  `SIGIL_ERR_INVALID_ARG`.

## 2.0.0

[Migrating to 2.0](docs/migrating-to-v2.md) walks through the changes
for each client, from the calls it makes today.

### Breaking

- The sync request is `SIGIL_SYNC_REQUEST_V5` and the result
  `SIGIL_SYNC_RESULT_V4`; the sync calls refuse any other request version
  with `SIGIL_ERR_INVALID_ARG`. Set the new constant and zero the request
  before filling it. The bindings set it themselves.
- `mode` and `sigil_sync_mode` are gone (`mode=` in Python, `Unmanaged`
  in Go, `unmanaged` in Kotlin, `mode:` and `SigilSyncMode` in Dart).
  Restore always injects the game's saves into a shared volume beside the
  others, as an unmanaged restore did, and never swaps the volume. Delete
  the argument.
- `holding` and `holding_len` are gone. Unclaimed saves stay on their
  volume, and `unowned` still names them; delete the code that stored or
  uploaded `holding`.
- Companions travel in the game's unit. On a card platform, collect
  carries each companion's saves on the game's card in the game's own
  unit; restore writes a carried save only where no save of its id is
  there, and leaves carried saves out of `identity_hash`, `changed` and
  the conflict check. `sigil_sync_companion.unit`, the result's
  `companions` and `sigil_sync_companion_result` are gone, with their
  forms in each binding (`SigilCompanion(unit=)`, `SigilCompanionResult`,
  `Companion.Unit`, `CompanionResult`). Stop uploading companion units;
  ones already on a server keep restoring under their own titles.
- `companions` on a layout of plain files (a cart, a layout with
  profiles, an Xbox drive) is `SIGIL_ERR_INVALID_ARG`; 1.x refused it only
  on layouts with profiles.
- Restore leaves `artifact` empty, and its `shape` and `content_hash`
  describe the unit it received. Take a file name from the server's
  stored name instead.
- `SIGIL_ERR_UNCOLLECTED` sets `*out` and names the volume in `problem`,
  and covers a shared Dreamcast VMU as well as Saturn and Sega CD volumes.
  A C client frees the result as for the other refusals.
- Go: the module is `github.com/rommapp/argosy-sigil/bindings/go/v2`.
  Change the import path, and point a `replace` directive at a checkout
  of the release tag ([Go quickstart](docs/quickstart-guides/go.md#0-add-the-module)).
- Every package is versioned 2.0.0, and the shared library's SONAME is
  `libsigil.so.2`. Pin the `v2.0.0` tag
  ([building.md](docs/building.md#versions)).

### Changed

- A shared volume too full for the game's saves beside the others refuses
  with `SIGIL_ERR_NO_SPACE`, naming the save. Saturn's 32 KiB internal
  volume and a full VMU fill up this way. A shared volume the state has no
  record of is taken as it stands, where 1.x refused it with
  `SIGIL_ERR_UNCOLLECTED`: the game's saves on it go through the conflict
  check and other games' saves stay. `SIGIL_ERR_UNCOLLECTED` is left for
  a volume that changed since sigil last saw it.
- A save on a shared Saturn, Sega CD or Dreamcast volume that isn't the
  game's under the owner rules but has the name of a unit save refuses
  the restore with `SIGIL_ERR_EXISTS` before writing, naming each such
  save in `problem`, one per line; 1.x returned the code with `problem`
  empty after reading the volume. Ask the user and restore again with the
  game's in `claimed` ([sync.md](docs/sync.md#restoring-into-a-volume)).- `restore_again` can follow any restore, not only an unmanaged one.
- A save of another game inside a card platform's unit is carried and
  seeds the card, where 1.x ignored it. Restore labels each save from the
  unit, whatever `companions` the request lists.
- `unit_name` is a hint. A one-file unit's bytes decide its kind: an N64
  unit of 0x8000 bytes is a pak when any copy of its id block passes the
  console's check and SRAM otherwise, and one of 0x20000 bytes is four
  paks or flash the same way, where 1.x took the kind from the name and
  refused without one. The name places a lone pak (pak 1 without one) and
  picks SRAM's and flash's byte order (`.sra`, `.fla`, `.srm` word-swapped,
  anything else bus order). A name of another save type than the bytes
  hold refuses with `SIGIL_ERR_UNSUPPORTED_FORMAT`, setting `*out` with
  the name in `problem`, and a lone N64 file changes only its own save type's file. A
  raw Saturn, Sega CD or Dreamcast volume goes to the device its name
  gives, or the main one; its size never places it
  ([sync.md](docs/sync.md#the-units-stored-name)).
- A member template that spells a shared file's path (content named
  `4Mbit_cart` under genesis_plus_gx) leaves that file in `unkeyed`, with
  no member or expected file, and sync treats it as a volume every game
  shares ([save-units.md](docs/save-units.md)). When the options make that
  file two of the game's volumes, collect and restore refuse with
  `SIGIL_ERR_AMBIGUOUS`, naming it
  ([Sega CD](docs/platforms/segacd.md#sync)).
- A GB, GBC, GBA, DS, Mega Drive, 32X, Master System or Game Gear save with
  every byte 0xFF, which an emulator can write before the game has saved,
  counts as no save: collect gives no unit, restore writes over it without
  `SIGIL_ERR_CONFLICT`, and `sigil_unit_identity` gives an empty string for
  it ([gba](docs/platforms/gba.md#sync)).
- Kotlin: the JNI library links with 16 KiB page alignment, so it loads
  on Android 15 devices that use 16 KiB pages.
- Collect and restore for a game that gained an id (a Saturn or Sega CD
  disc's product number, a `title_id` RomM now sends) take the state
  sigil kept under the content's stem. Saves claimed before stay the
  game's, and its first restore reports no false `SIGIL_ERR_CONFLICT`
  ([sync.md](docs/sync.md#state)).
- Python, Go and Dart, and Kotlin given `PosixFileAccess`: a save root is
  listed, read and written by the C library's save folder
  ([sync.md, Save folders](docs/sync.md#save-folders)). A symbolic link
  that leads outside the save root is no longer listed, and collect and
  restore refuse a path through one with the IO error; move the saves into
  the root, or pass the folder the link leads to as the root. A link inside
  the root is followed as before, and a write through it now replaces the
  file it leads to instead of the link.
- Python, Go and Dart: restore on a layout with profiles streams each unit
  member into its file instead of holding it whole, as Kotlin's
  `SigilStreamFileAccess` does.
- A restore that writes more than one file (two PPSSPP save folders, a
  Saturn's internal volume and cart, an N64 game's paks) changes all of
  them or none when the request gives the new `rename` callback, as the
  save folder, Python, Go, Dart and Kotlin's `PosixFileAccess` do: it
  writes each to `.sigil-stage-<n>.tmp` beside it, reads it back, and
  renames them only once every one is written
  ([sync.md](docs/sync.md#writing-and-removing)). A restore whose write
  fails is `SIGIL_ERR_IO` naming the file in `problem`, where 1.x left
  `problem` empty, and the result carries `state`: store it as after a
  restore that succeeded. When the restore had changed files (a rename
  failed after another went through, or a request without `rename`
  stopped part way), that state has the next collect set `restore_again`
  instead of `changed`, and the next restore raises no
  `SIGIL_ERR_CONFLICT` over sigil's own writes. Python's `SigilError`,
  Go's `ProblemError`, Kotlin's `SigilException` and Dart's
  `SigilIoException` carry it as `state` (`State` in Go); the CLI writes
  it to `--state-out`.
- The save folder leaves the temporary files sigil writes,
  `.sigil-<...>.tmp`, out of its listing, so a write the process never
  finished is neither collected nor restored over, and
  `sigil_sync_folder_open` deletes them. Kotlin's walker for another
  `SigilFileAccess` leaves them out too.

### Added

- `sigil_sync_request.rename` (`sigil_save_rename_fn`), and in Kotlin
  `SigilRenameFileAccess`, which `PosixFileAccess` implements: give it,
  and a restore commits its files all or none.
- Empty folders in a save travel on layouts with profiles, which Mario
  Kart 7 on 3DS needs. A listing names one by a path ending in `/`, as the
  save folder and Kotlin's walker do; the unit carries it as a zip folder
  entry that no hash covers; and restore makes it through the new
  `sigil_sync_request.make_dir` (`sigil_save_make_dir_fn`), in Kotlin
  `SigilFolderFileAccess`, which `PosixFileAccess` implements
  ([save-units.md](docs/save-units.md#profiles)).
- A card platform's collect result lists in `other_ids` (`OtherIDs` in
  Go, `otherIds` in Kotlin and Dart) the ids on the game's own card that
  are neither the game's, a disc id in `game_ids`, nor a companion's, each
  with its save count. Pass one in `companions` to carry its saves
  ([sync.md](docs/sync.md#companions)).
- `sigil_extract_from_path` reads an `.m3u` as the first disc it lists,
  for PSX, PS2, Dreamcast, Saturn and Sega CD, dropping a double quote at
  either end of an entry as yabause and Flycast do. `sigil_extract_discs`
  and `sigil_discs_free` give every disc's result (`extract_discs`,
  `ExtractDiscs`, `extractDiscs`); pass each `title_id` in `game_ids`
  ([identification.md](docs/identification.md#playlists)).
- With `prod.keys`, a Switch game's result says in `features` whether the
  game declares a save per user, one for the whole console, or both:
  `SIGIL_FEATURE_SAVES_DECLARED`, `SIGIL_FEATURE_ACCOUNT_SAVE` and
  `SIGIL_FEATURE_DEVICE_SAVE`
  ([switch](docs/platforms/switch.md#declared-saves)).
- `sigil_result_from_id` takes a Saturn or Sega CD product number as the
  disc reader gives it (`T-17701G`, `G-6005-00`).
- Save-name rows scanned from disc code: the table now gives a save name
  to 58 of the 282 Saturn discs and 12 of the 71 Sega CD sets in the test
  corpus
  ([saturn](docs/platforms/saturn.md#open-items),
  [segacd](docs/platforms/segacd.md#open-items)).
- Prebuilt packages on each GitHub release, beside the C archives:
  - Python wheels for CPython 3.10 and later on Linux x86_64 and aarch64
    (glibc and musl), macOS arm64 and Windows x86_64;
  - a Kotlin AAR built for arm64-v8a, armeabi-v7a, x86_64 and x86;
  - `sigil-<tag>-source.tar.gz`, the source with the submodules that
    GitHub's generated archives leave out.

  Python and Kotlin ship prebuilt. Go and Dart build from a checkout of
  the release tag, as each quickstart's install section shows.
- Every release package carries `THIRD_PARTY_LICENSES`, the licenses of
  the libraries linked into sigil, beside `LICENSE`.
- Python: `pip install .` in `bindings/python` builds the extension into
  the package once sigil's static libraries are built.
- C: `sigil_sync_folder_open` and `sigil_save_folder_open` open a folder
  on a local file system as a save root, listing it and filling the
  request's callbacks; `sigil_save_folder_free` ends them. A C client with
  its saves on disk needs no file code of its own.
- CLI: `sigil identify`, `resolve`, `collect` and `restore` print JSON
  with a `schema` version, and read and write units and the state blob as
  files ([cli.md](docs/cli.md)). `sigil <rom>` prints the same line as
  before.

### Since 1.0.0, before the 2.0 break

These changes reached `main` after `v1.0.0` and ship for the first time
in 2.0.0.

- Sync for more systems: Mega Drive, 32X, Master System and Game Gear
  between genesis_plus_gx and picodrive; GBA between mGBA, gpSP, VBA Next
  and standalone mGBA; DS between melonDS and DeSmuME; Xbox saves on
  xemu's drive image; Xenia's Xbox 360 saves per profile; the CD-i's NVRAM
  between OpenCDi and SAME CDi.
- New layouts: ARMSX1's PSX Lab cards, Switch 2 on the Switch layouts,
  Peanuts, and flycast standalone's `PerGameVmu`.
- Identification: Saturn and Sega CD product numbers; a PSN package's id
  with no key; a Switch dump's id from its ticket with no keys, and `.nup`,
  `.nsz` and `.xcz` containers; a Wii disc's ticket category and a Wii U
  demo's folder; a 3DS CIA's and an Azahar bundle's title id; PS2 `.cso`,
  `.zso`, raw BINs and cue sheets; cue and gdi sheets for PSX and
  Dreamcast; gzipped PS1 and PS2 discs read in place.
- `sigil_result_from_id` builds a result from an id the client already
  holds, and `n64_goodname` names a first mupen64plus save.
- `sigil_collect_to` and `sigil_restore_from` stream a unit through a
  sink and an io, so a save too large for memory syncs, and the result's
  `unit_size` gives the unit's length. The bindings stream through a file:
  `collect_to` and `restore_from` in Python, `CollectTo` and `RestoreFrom`
  in Go, `collectTo` and `restoreFrom` in Kotlin (with
  `SigilStreamFileAccess`) and Dart.
- `sigil_card_repair` fixes what a card's own records prove (VMU
  unwritten chains, GameCube damaged copies).
- A Dart binding, a Flutter FFI plugin over the C API.
- The bundled zlib's symbols are prefixed, so sigil links beside a system
  zlib, and `add_subdirectory` works for embedders.
- One RomM content hash rule for collect, restore and `sigil_save_hash`.

### Migration

[Migrating to 2.0](docs/migrating-to-v2.md) has each breaking change in C
and every binding, the sync contract, and a checklist for Argosy, RomM and
Batocera ES.
