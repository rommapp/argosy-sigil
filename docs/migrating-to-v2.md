# Migrating to 2.0

Sigil 2.0.0 changes what a sync request holds, what a result holds, and
how restore treats a shared card or volume. This page takes each change a
1.x client acts on, then the sync contract 2.0 assumes, then a checklist
for each client sigil knows of, built from the calls it makes.
[CHANGELOG.md](../CHANGELOG.md) lists every change in the release.

The bindings set struct versions themselves. Where a section shows only
C, the bindings need nothing beyond a rebuild against 2.0.0.

## Breaking changes

### Request and result versions

1.x had `SIGIL_SYNC_REQUEST_V1` to `_V4` and `SIGIL_SYNC_RESULT_V1` to
`_V3`, and read `write_at`, `write_from` and `unit_name` only from a
request new enough to hold them. 2.0 removes fields from both structs, so
it has one layout each: `SIGIL_SYNC_REQUEST_V5` and `SIGIL_SYNC_RESULT_V4`.
`sigil_collect`, `sigil_collect_to`, `sigil_restore` and
`sigil_restore_from` refuse any other request version with
`SIGIL_ERR_INVALID_ARG`.

```c
req.struct_version = SIGIL_SYNC_REQUEST_V5;   /* was SIGIL_SYNC_REQUEST_V1 to _V4 */
```

Every field of the request is read, so zero the struct before filling it.
A result always holds `maker_profile`, `unit_size` and `other_ids`; drop
any `struct_version >= SIGIL_SYNC_RESULT_V2` or `_V3` guard around them.

### One restore behavior

1.x had two modes. A managed restore swapped a shared Saturn, Sega CD or
Dreamcast volume for one holding only the game's saves; an unmanaged one
injected the game's saves beside the others. 2.0 keeps only the
unmanaged behavior. Restore removes the game's saves from each volume, puts
the unit's in, and keeps every other save and the file's form. `mode` and
`sigil_sync_mode` are gone.

| | 1.x | 2.0 |
|---|---|---|
| C | `req.mode = SIGIL_SYNC_MANAGED;` or `SIGIL_SYNC_UNMANAGED` | delete the line |
| Python | `mode="managed"` or `mode="unmanaged"` | delete the argument |
| Go | `SyncOptions{Unmanaged: true}` | delete the field |
| Kotlin | `unmanaged = true` | delete the argument |
| Dart | `mode: SigilSyncMode.unmanaged` | delete the argument; `SigilSyncMode` is gone |

What a client that ran managed sees now:

- A volume too full for the game's saves beside the others refuses with
  `SIGIL_ERR_NO_SPACE`, the save that didn't fit in `problem`. Saturn's
  32 KiB internal volume and a full VMU fill up this way.
- A shared volume takes the inject only when it is as the last collect or
  restore saw it; otherwise restore refuses with `SIGIL_ERR_UNCOLLECTED`.
  A shared volume the state has no record of, as on a first sync, is taken
  as it stands: the game's saves on it go through the conflict check, and
  other games' saves stay.
- A save on a shared volume that isn't the game's under the owner rules
  but has the name of a unit save refuses with `SIGIL_ERR_EXISTS`, naming
  it in `problem` (one per line). Ask the user whether it is the game's
  and restore again with it in `claimed`
  ([sync.md](sync.md#restoring-into-a-volume)).
- `restore_again` can be set by the collect after any restore, not only an
  unmanaged one ([sync.md](sync.md#restoring-into-a-volume)).

### `holding` removed

1.x collect returned the unclaimed saves of a shared volume as a zip in
`holding`, because a managed restore took them off the volume. Restore no
longer does, so `holding` and `holding_len` are gone. The names stay in
`unowned`, and the saves stay on the volume
([sync.md](sync.md#unclaimed-saves)). Delete the code that stored or
uploaded `holding` (`holding` in Python, Kotlin and Dart, `Holding` in
Go). Sigil 2.0 reads no holding unit; the saves one copied are still on
the volume they came from.

### Companions travel in the game's unit

In 1.x a companion came with its own unit on restore, and collect returned
one unit per companion in `companions`, each with its own `changed`. In
2.0, on a card platform (PS1, PS2, GameCube), collect carries a companion's
saves on the game's card in the game's own unit, uploaded under the game's
title only. Carried saves:

- only seed a card, written where the game's cards hold no save of
  their id;
- stay out of `identity_hash`, `changed` and the conflict check;
- are labelled by the unit itself, so restore reads none of
  `companions`.

Collect lists, in `other_ids`, each id on the game's own card that is
neither the game's, a disc id in `game_ids`, nor a companion's, with its
save count. Show them to the user, and pass the ones they pick in
`companions` on the next collect. On a volume platform (Saturn, Sega CD,
Dreamcast) a companion's saves stay on the volume, told apart by the
save-name table and claims as before. A layout of plain files (a cart,
a layout with profiles, an Xbox drive) refuses `companions` with
`SIGIL_ERR_INVALID_ARG`; 1.x refused them only on layouts with profiles.

| | 1.x | 2.0 |
|---|---|---|
| C | `sigil_sync_companion.unit`, `unit_len`; `sigil_sync_result.companions`, `companion_count`; `sigil_sync_companion_result` | removed; `other_ids`, `other_id_count` and `sigil_sync_other_id` (`id`, `saves`) added |
| Python | `SigilCompanion(game_ids, unit=...)`; `result.companions`, `SigilCompanionResult` | `SigilCompanion(game_ids)`; `result.other_ids`, `SigilOtherId(id, saves)` |
| Go | `Companion{GameIDs, Unit}`; `SyncResult.Companions`, `CompanionResult` | `Companion{GameIDs}`; `SyncResult.OtherIDs`, `OtherID{ID, Saves}` |
| Kotlin | `SigilCompanion(gameIds, unit)`; `result.companions`, `SigilCompanionResult` | `SigilCompanion(gameIds)`; `result.otherIds`, `SigilOtherId(id, saves)` |
| Dart | `SigilCompanion(gameIds:, unit:)`; `result.companions`, `SigilCompanionResult` | `SigilCompanion(gameIds:)`; `result.otherIds`, `SigilOtherId` |

Stop uploading companion units and stop keeping a sync record per
companion. A companion unit already on a server keeps restoring as its own
title's unit: restore it with the companion as the game
([sync.md](sync.md#units-from-before-sigil)).

### Restore describes the unit it received

1.x restore set `artifact`, `shape` and `content_hash` to the unit
collect would build from the saves it wrote. 2.0 restore leaves
`artifact` empty and sets `shape` and `content_hash` from the unit as it
received it. A client that named a file after restore's `artifact` takes
the name the server stored the unit under instead.

### `SIGIL_ERR_UNCOLLECTED` returns a result

1.x returned `SIGIL_ERR_UNCOLLECTED` with `*out` left `NULL`, and only for
Saturn and Sega CD. 2.0 also refuses for a shared Dreamcast VMU, sets
`*out`, and names the volume in `problem`. A C client frees the result as
it does for the other refusals. The fix is the same as before. Collect for
the game that ran last, upload, then restore again.

```c
sigil_sync_result *r = NULL;
int rc = sigil_restore(&req, unit, unit_len, &r);
if (rc == SIGIL_ERR_UNCOLLECTED) report_volume(r->problem);
sigil_sync_result_free(r);
```

| Binding | Where the volume is |
|---|---|
| Python | `SigilUncollectedError.problem` |
| Go | `errors.Is(err, sigil.ErrUncollected)`, then `errors.As` into `*sigil.ProblemError` for `Problem` |
| Kotlin | `SigilException.problem` with `code == SigilException.UNCOLLECTED` |
| Dart | `SigilUncollectedException.problem` |

### The unit's name is a hint

In 1.x `unit_name` decided what a one-file unit held where its size
couldn't: an N64 file of 0x8000 or 0x20000 bytes was SRAM or a pak, flash
or four paks, by its extension, and refused with
`SIGIL_ERR_UNSUPPORTED_FORMAT` without one. In 2.0 the bytes decide the
kind, and the name only places a save or picks a byte order
([sync.md](sync.md#the-units-stored-name)):

- N64: 0x8000 bytes are a controller pak when any copy of the id block
  passes the console's check, else SRAM; 0x20000 bytes are four paks when
  the first 0x8000 pass, else flash. The name puts a lone pak in pak n
  (`pak2`, `_Cont_2.mpk`), and any other name or none puts it in pak 1.
  `.sra`, `.fla` and `.srm` mean the emulators' word-swapped order; any
  other name or none means bus order, the neutral form collect uploads. A
  name of another save type than the bytes hold (`sram` on a pak, `pak1`
  on SRAM) refuses with `SIGIL_ERR_UNSUPPORTED_FORMAT`, the name in
  `problem`. A lone file changes only its own save type's file.
- Saturn, Sega CD, Dreamcast: the device name or the layout's file-name
  tail puts a raw volume on that device. Any other name or none puts it
  on the main device. Its size never places it, and a volume whose saves
  don't fit there refuses with `SIGIL_ERR_NO_SPACE`.

Pass the name the server stored the unit under whenever there is one
(`unit_name` in C and Python, `UnitName` in Go, `unitName` in Kotlin and
Dart). Without it, an N64 SRAM or flash unit stored in an emulator's
word-swapped order restores in bus order.

### Content named like a shared file

A content name can make a member template spell a file every game shares:
a stem of `4Mbit_cart` makes genesis_plus_gx's `{stem}.brm` its shared
`4Mbit_cart.brm`. In 1.x that file became the game's member. In 2.0
`sigil_save_resolve` lists it in `unkeyed` with no member or expected
file, and sync treats it as a volume every game shares
([save-units.md](save-units.md)). With `system_bram` = `per game` and
`cart_bram` = `per cart`, that one file would be two of the game's
volumes, so collect and restore refuse with `SIGIL_ERR_AMBIGUOUS` naming
it ([Sega CD](platforms/segacd.md#sync)). Show `problem` to the user; they
change one of the two options or rename the content.

### Symbolic links out of the save root

Python, Go and Dart, and Kotlin's `PosixFileAccess`, now reach the save
root through the C save folder. A symbolic link that leads outside the
root is no longer listed, and a path through one fails with the IO error.
Move the saves into the root, or pass the folder the link leads to as the
root. A link inside the root is still followed, and a write through it now
replaces the file it leads to instead of the link
([sync.md](sync.md#save-folders)).

### Go module path

The module was `github.com/rommforge/argosy-sigil/bindings/go`. It is
`github.com/rommapp/argosy-sigil/bindings/go/v2`. `go get` can't build it,
since cgo links the static libraries of the checkout it sits in. Clone
the release tag with its submodules, build the libraries there, and point
a `replace` directive at the checkout
([Go quickstart](quickstart-guides/go.md#0-add-the-module)):

```
require github.com/rommapp/argosy-sigil/bindings/go/v2 v2.0.0

replace github.com/rommapp/argosy-sigil/bindings/go/v2 => ../argosy-sigil/bindings/go
```

### Versions and pinning

Every package is 2.0.0: `CMakeLists.txt`, `pyproject.toml`,
`pubspec.yaml` and the Kotlin build. `sigil_version()` returns `2.0.0`,
and the shared library's SONAME is `libsigil.so.2`. Pin the release tag
`v2.0.0`, not a commit. A pre-release tag spells its version per package
(`v2.0.0-rc.1` is Python's `2.0.0rc1`;
[building.md](building.md#versions)). Each release carries the C
archives, Python abi3 wheels (glibc and musl), the Kotlin AAR for four
ABIs, and a source tarball with the submodules
([building.md](building.md#release-packages)).

## Changes that need no code

### State keys move to the game's id

A game synced without an id has its records filed under its content's
stem. When it first syncs with an id (a Saturn or Sega CD product number,
a `title_id` the server now sends), sigil reads the stem's records as the
game's, and the state that call returns holds them under the id. Saves
claimed before stay the game's, and the first restore reports no false
`SIGIL_ERR_CONFLICT` ([sync.md](sync.md#state)). Store the returned state
as usual.

### Playlists and known ids

`sigil_extract_from_path` reads an `.m3u` as its first disc, and
`sigil_extract_discs` (`extract_discs`, `ExtractDiscs`, `extractDiscs`)
gives every disc's result ([identification.md](identification.md#playlists)).
Pass each non-empty `title_id` in `game_ids`. `sigil_result_from_id`
takes a Saturn or Sega CD product number as its disc reader gives it
(`T-17701G`, `G-6005-00`).

## The sync contract

Sigil 2.0 assumes the client does this for every launch:

1. Restore the server's unit before launch, passing the stored state and
   the unit's stored name.
2. Collect after the game exits. When `restore_again` is set, the
   emulator wrote back what the restore replaced. Restore again instead of
   uploading.
3. Upload the unit when `changed` is set, and store the returned state
   once the upload succeeded.

Sigil trusts a unit as written. It writes only the current game's saves
and the carried saves the unit holds, and never replaces a save of another
title.

On a shared Saturn, Sega CD or Dreamcast volume, collect once more before
launch. `unowned_changed` then counts the unclaimed saves the session
wrote, at the front of `unowned`. After the game exits, claim those names
for the game that ran by passing them in `claimed` on its collect. Without
the collect before launch, those names include whatever any other game
wrote since ([sync.md](sync.md#unclaimed-saves)).

### Shared volumes, in order

1. Recommend the emulator's per-game setting (genesis_plus_gx's
   `system_bram` = `per game`, Beetle Saturn's per-game save method,
   flycast's per-game VMUs). Every save on a per-game volume is the game's,
   with nothing to claim.
2. The save-name table gives a save on a shared volume to the game whose
   id it lists ([Whose saves](sync.md#whose-saves)). Its Saturn and Sega CD
   coverage is on each platform page under Open items.
3. The client's claim covers the rest, from `unowned_changed` as above.

## Client checklists

The line numbers below are from Argosy at `b381ade`, RomM at `f9b9f53`,
and Batocera ES `master` at `78699e4`.

### Argosy

Argosy builds the Kotlin binding from its `sigil` submodule.

- Move the `sigil` submodule to the `v2.0.0` tag.
- Drop `unmanaged = true` from every collect and restore:
  `SigilSaveHandler.kt:918`, `:926`, `:1086`, `:1131` and `:1137`.
- Pass every disc's id. `titleIdCandidates` (`SigilSaveHandler.kt:1208`)
  returns no ids outside Switch, and `TitleIdExtractor.kt:64` reads one
  file. For an `.m3u`, call `Sigil.extractDiscs` and pass each non-empty
  `titleId` in `gameIds`, so saves a later disc wrote stay the game's.
- Handle `SigilException.UNCOLLECTED`. `place` (`SigilSaveHandler.kt:1018`)
  already puts `problem` in the refusal through `describe`, and it now
  names the volume. `refusalFor` (`CrossEmulatorSaveMigrator.kt:315`)
  maps the code to `IO`; give it its own refusal that says to collect for
  the game that ran last and restore again. A root with no stored state
  restores without a collect first.
- Handle `SigilException.EXISTS` on a volume platform: `problem` lists the
  saves in the way, one per line. Ask the user whether each is the game's
  and restore again with them in `claimed`.
- Act on `restoreAgain`. `collect` (`SigilSaveHandler.kt:874`) logs it and
  still returns the unit for upload; restore the game's unit again instead.
- Store `SigilException.state` when a restore raises `SigilException.IO`
  with it set, as after a restore that succeeded. A restore that stopped
  with some files written records that there, so the next collect asks
  for the restore again instead of uploading the mix.
- Implement `SigilRenameFileAccess` on the storage-framework access, so a
  restore of several files (two PPSSPP save folders, a Saturn's internal
  volume and cart) writes them all or none. The storage framework's
  `renameDocument` won't replace a file; copy the staged file over the
  target with `write` and remove it if no move does.
- Implement `SigilFolderFileAccess` on the storage-framework access.
  Mario Kart 7 on 3DS calls its save corrupted without its two empty
  folders, and a restore makes them only through `makeFolder`. A unit
  stored without the folders still settles as unchanged, so it goes
  without them until the game writes its save again and collect uploads
  it.
- Read a Switch game's kinds of save from `features`:
  `FEATURE_SAVES_DECLARED` with `FEATURE_ACCOUNT_SAVE` and
  `FEATURE_DEVICE_SAVE`
  ([Declared saves](platforms/switch.md#declared-saves)). Extract sets
  them when it is given the whole `prod.keys`, not the header key alone.
  `DEVICE_SAVE_TITLE_IDS` in `SwitchSaveHandler.kt` names Ring Fit
  Adventure and Nintendo Switch Sports, which declare an account save too.
- Claim from `unownedChanged`. `claimNewSaves` (`SigilSaveHandler.kt:862`)
  claims names absent from the previous collect's `unowned`, which misses
  an unclaimed save the session rewrote. Collect before launch and claim
  the first `unownedChanged` names after exit.
- State keys: Argosy passes RomM's `titleId`, so Saturn and Sega CD state
  sits under the content stem until RomM sends an id. It moves on its own.
- `convertNative` (`SigilSaveHandler.kt:1065`) collects a scratch folder
  through `PosixFileAccess`, which now goes through the C save folder. It
  holds no links, so nothing changes.

### RomM

RomM collects and restores server-side through the Python binding, built
from `SIGIL_VERSION`, a commit, in two places: `docker/Dockerfile:142` for
the release image and the root `Dockerfile:77` for the dev image.

- Pin `SIGIL_VERSION` to the `v2.0.0` tag in both Dockerfiles, which must
  name the same version, or install the release's musllinux abi3 wheel,
  and run the backend tests against `v2.0.0-rc.2` first.
- Drop `mode`. `sigil_restore.py:20` (`_UNMANAGED`), the `mode` parameter
  and argument at `:212` and `:225`, and the `mode=_UNMANAGED` collect and
  restore in `_merge` at `:339` and `:351`; also `mode="unmanaged"` in
  `sigil_card.py:122`. Merging into a client's volume keeps the other
  games' saves without it.
- Drop companion units. The convert endpoint's `companion` query
  parameter (`endpoints/saves.py:878`, carried through `ConversionParams`
  at `:851` and `:899`, read by `_companions` at `:906` and `:997`), the
  companion units `restore.py:95` reads, `RestoreCompanion.unit`
  (`sigil_restore.py:71`) and `unit=c.unit` (`:222`). Carried saves arrive
  in the game's unit. A companion unit already stored keeps restoring
  when the endpoint converts that save under its own ROM. The
  `INVALID_ARG` message about companions (`sigil_restore.py:147`) goes
  with them. `_merge` may keep passing companions' `game_ids` to collect
  (`:341`), so the save-name table tells their saves on a volume.
- The unkeyed change. `_shared_file` (`sigil_restore.py:194`) and
  `_restore_per_game` (`:262`) read `unkeyed`; a content name that spells
  a shared file now lands there, so the restore raises
  `SharedContainerRequired` instead of writing a per-game file. Sega CD
  content named like the shared cart with per-game and per-cart options
  set is `SIGIL_ERR_AMBIGUOUS`, which `_REFUSAL_STATUS` already maps to
  400.
- Pass `unit_name`. `restore_for_core` (`restore.py:111`) has the save's
  `file_name`; hand it to `binding.restore` in `_restore`
  (`sigil_restore.py:218`).
- Playlists. `extract_title_id` (`sigil.py:186`) reads an `.m3u` by
  hand; `sigil.extract_discs` gives every disc's `title_id` for
  `playlist_title_ids`.
- RomM 5.5.1 checks the member names of a unit uploaded as neutral
  (`backend/handler/snapshots/neutral.py` at 5.5.1), and every unit 2.0
  collects passes it: a one-file cart or DS unit is `{stem}.srm`, an N64
  unit's members are `eeprom`, `pak1` to `pak4`, `sram` and `flash`, and a
  volume unit's are `backup.ram`, `cart.ram` and `vmu_A1.bin` to
  `vmu_D2.bin`. romm#6032 removes the check.

### Batocera ES

Batocera ES merged sigil in pull request #2363. Its `master` vendors
sigil at `8acf4ac` (`external/sigil/VERSION`), a `main` commit from
before 2.0, and writes its own save callbacks in
`es-app/src/romm/RommSigil.cpp`.

- Vendor the `v2.0.0` tag from its source tarball and set
  `SIGIL_VERSION_STRING` to `2.0.0` (`external/sigil/CMakeLists.txt:107`).
- Add the seven sources 2.0 has beyond `8acf4ac` to `SIGIL_SOURCES`
  (`external/sigil/CMakeLists.txt:10` to `:91`): `src/inflate_seek.c`,
  `src/io_gz.c`, `src/saturn.c`, `src/save_folder.c`, `src/segacd.c`,
  `src/sync_cdi.c` and `src/zip_stream.c`. A missing one fails the link
  with an undefined symbol.
- Building sigil through `add_subdirectory`
  ([building.md](building.md#embedding)) takes the source list from
  sigil's own `CMakeLists.txt`, so no later release can leave a file out.
  That build links its own libchdr and tiny-AES under their upstream
  names, though, and the list at `:10` exists to share libcheevos's
  libchdr and to rename tiny-AES away from libcheevos's copy (`:110` to
  `:112`). Until sigil's build can take an outside libchdr and prefix
  tiny-AES, keep the hand list and compare it with
  `git diff --name-status <old tag> <new tag> -- src` at each update.
- Set `SIGIL_SYNC_REQUEST_V5` (`RommSigil.cpp:641`) and drop
  `r.req.mode` (`:657`).
- Replace `listRoot`, `openMember`, `writeMember` and `removeMember`
  (`:466` to `:547`, filled in at `:618`, `:652` to `:653` and `:807` to
  `:809`) with `sigil_sync_folder_open(target.root, &r.req, &folder)` and
  `sigil_save_folder_free` after the call. The save folder writes through
  a temporary file renamed over the target, which `writeBinaryFile` at
  `:530` doesn't, and handles a trailing `/` on remove. Open a folder for
  each collect or restore: it lists the root when it opens.
- Keep callbacks for the targets that move a layout folder:
  `pcsx2_standalone` (`memcards` in `ps2/pcsx2`, `:218`), `cemu` (`mlc01`
  as the root, `:232`) and the Xenia layouts (`content` as the root,
  `:243`). The save folder takes the root as given and doesn't remap a
  layout's folders.
- Read playlists with `sigil_extract_discs` instead of splitting the
  `.m3u` (`:383`); sigil reads gzipped images itself, so `gunzipHead`
  (`:315`, called at `:404`) can go.
- Use `sigil_result_from_id(platform, titleId, &out)` in `fromTitleId`
  (`:432`) instead of writing an empty `[titleId]` file.
- For `mupen64plus_standalone`, set `r.req.save.n64_goodname` to the
  GoodName from `mupen64plus.ini`, or the header name followed by
  ` (unknown rom)`, and drop the placeholder `.eep` restore
  (`:840` to `:856`); sigil names a new save as mupen64plus does.
- Pass the server's `file_name` as `unit_name`. `placeSave`
  (`RommSaveLayout.cpp:664`) has it as `serverFileName` and doesn't hand
  it to `RommSigil::restore` (`:672`).
- `failure` (`:592`) already prints `problem`, which now names the volume
  for `SIGIL_ERR_UNCOLLECTED`.
