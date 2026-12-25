# Dreamcast

Status: synced
sigil reads the product number from a Dreamcast disc and collects and restores flycast's VMUs, per game and shared, and redream's, which are shared.

## Identification

| Slug | Platform | Inputs | `title_id` example | `usage` | Status |
|---|---|---|---|---|---|
| `dreamcast` | Dreamcast | `.chd`, `.iso`, `.gdi`, `.cue`, data track `.bin` | `T-8111N` (IP.BIN product number) | file-prefix | experimental |

Argosy's shorter identifier `dc` resolves as an alias of `dreamcast`, for
extraction and for layout rows. The extractor is flagged `experimental`
(see [Identification](../identification.md)).

### IP.BIN product number, found by scanning

The boot
header IP.BIN starts the data track: `SEGA SEGAKATANA ` at offset 0,
then a 10-byte ASCII product number at 0x40 (`T-8111N`, `MK-51035`,
`HDR-0038`) padded with trailing spaces. Flycast trims that padding and
then truncates at the first NUL, because some discs leave garbage after
the terminator; sigil reproduces that order exactly, since the result is
the name flycast gives the per-game VMU file. Composing the filename
(the `.A1.bin` port suffix) is the consumer's job, and because a game
can own more than one port's VMU the `usage` is `file-prefix`.

A GD-ROM keeps its data track third and a CHD packs tracks contiguously
from frame 0, so IP.BIN is neither at offset 0 nor at the physical
GD-area LBA 45000. Sigil checks offset 0 first, which covers a raw data
track or a plain ISO, then scans sector boundaries for the magic across
the first 20000 frames. Tracks 1 and 2 live in the single-density area,
which spans the first four minutes of the disc (18000 frames), so the
bound holds for any conformant dump while keeping a miss cheap.

A `.gdi` or `.cue` is a text sheet naming its track files. Sigil reads
the sheet and opens the first data track in the high-density area: in a
`.gdi` the first type-4 track at LBA 45000 or later, in a `.cue` the
first `MODE` track after a `REM HIGH-DENSITY AREA` line. A sheet without
that area falls back to its first data track, which on a GD-ROM is the
single-density track and carries the same IP.BIN. Track names resolve
beside the sheet. A sheet with no data track returns
`SIGIL_ERR_NOT_FOUND`; one naming a missing track returns `SIGIL_ERR_IO`.

`.bin` is ambiguous across platforms and needs an explicit `dreamcast`
hint; raw 2352-byte MODE1 tracks are cooked to 2048 on the way in.
`.gdi` and `.cdi` sniff as Dreamcast so the platform resolves without a
hint; `.cue` needs one. A `.cdi`'s own layout is not parsed: it only
extracts when its sectors happen to land on 2048-byte boundaries.

An `.m3u` gives its first disc's id, and `sigil_extract_discs` gives every
disc's ([playlists](../identification.md#playlists)). A playlist of
`.gdi` discs needs no hint.

`header_title` is IP.BIN's software name, the 128 bytes at 0x80. Unrelated
discs can share a product number, so `title_id` names a game together with
it ([shared product numbers](../identification.md#shared-product-numbers)).

`disc_number` and `disc_count` come from the 5 bytes at 0x2B, after
`GD-ROM`, `1/2` for the first of two discs (`ip_meta_t` in
`core/reios/reios.h`, flyinghead/flycast at `b515623`), or are 0 when they
read otherwise ([disc numbers](../identification.md#disc-numbers)).
Resident Evil 2 (USA) (Disc 1) reads 1 of 2.

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `flycast` | `{dc_vmu_id}.A1.bin` primary when `reicast_per_content_vmus` = `VMU A1` or `All VMUs`, else the legacy `{stem}.A1.bin` when only that exists; `{dc_vmu_id}.{A2..D2}.bin` (or legacy `{stem}.{port}.bin`) sidecars when `All VMUs` | `vmu_save_{A1..D2}.bin` when `disabled` (default). The core keeps them in `<system>/dc/`, so pass that folder as the save root. Under `VMU A1` the other ports stay there too and don't sync | emulator source |
| `flycast_standalone` | `{dc_vmu_id}_vmu_save_A1.bin` primary, or the legacy `{content_file}_vmu_save_A1.bin` when only that exists, when `PerGameVmu` = `yes` (default) | `vmu_save_A1.bin` when `PerGameVmu` = `no`; `vmu_save_{A2..D2}.bin` | emulator source |
| `redream` | | `vmu0.bin`, `vmu1.bin`, `vmu2.bin`, `vmu3.bin`: ports A1, B1, C1, D1 | emulator source, sample |

`{dc_vmu_id}` is the Dreamcast product number (`title_id`) with each of
` /\:*?|<>` replaced by `_`, as flycast names a per-game VMU. For
`flycast_standalone` the save root is the VMU folder.

Standalone flycast reads `PerGameVmu` from the `[config]` section of
`emu.cfg` and writes it there as `yes` or `no` when it saves its settings.
It takes `yes`, `true`, `on` and `1` in any case as on, and sigil reads the
value the same way. The default changed in v2.7: up to v2.6 it is `no`,
from v2.7 `yes`. The row takes `yes` when the request leaves the option
out, so a client syncing for flycast 2.6 or older sends the value from
`emu.cfg`, or `no` when the file doesn't name it.

The legacy per-game name is the content's file name with its extension
(`Game.gdi_vmu_save_A1.bin`), where the libretro core's drops it.

The flycast core copies a legacy `{stem}.A1.bin` to the product-number
name and deletes the old file, so a client watching the old name sees it
disappear.

redream keeps one raw 128 KiB VMU per controller port in its app folder,
so pass that folder as the save root. On macOS it is
`~/Library/Application Support/redream`. Every game shares the VMUs, and
there is no per-game setting. Its last public source is `ffb7302`, from 2018; the row
comes from it, and v1.5.0-1240 still writes the same four files in the
same form.

## Sync

The generic collect and restore rules, unclaimed saves, claims and state
are in [Sync](../sync.md).

`sigil_card_list` reads Dreamcast VMUs (`SIGIL_CARD_FORMAT_DREAMCAST_VMU`,
`.bin` or `.vmu`, a 128 KiB VMU flash image).

`sigil_card_repair` rebuilds a data save whose FAT chain was never
written, as when the emulator is killed after the game saves: the
directory entry still names the first block and the size, and the BIOS
allocates a data save's blocks from the top of the user area down. Sigil
rebuilds the chain only when those blocks are free and the save's VMS
header CRC, computed over them in that order, matches the stored one.
The `mvc2-unwritten-fat-vmu` sample is a real case from flycast on
Android. See [sync](../sync.md#damaged-files) for the flow.

On Dreamcast
it is the one VMU holding the game's saves (`vmu_A1.bin` to `vmu_D2.bin`),
else a zip of them as present. A raw VMU goes to A1 unless the name it
was stored under places it on another port (`vmu_B1.bin`, `.B1.bin`,
`vmu_save_B1.bin`; [The unit's stored
name](../sync.md#the-units-stored-name)), and is refused with
`SIGIL_ERR_NO_SPACE` when its saves don't fit there. Every
volume in a unit is raw, whatever form the emulator stores it in; restore
writes each file back in the emulator's form, and a
file the emulator hasn't created yet in the form and size its layout row
names.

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
numbers). `unowned` names the rest, which stay on the VMU until the user
claims them; `claimed` takes the names from `unowned` the user gave this
game.

Restore injects the game's saves into each VMU as it is, keeping every
other save and the VMU's layout, and only when a shared VMU is as the last
collect or restore saw it: otherwise it refuses with
`SIGIL_ERR_UNCOLLECTED`, naming the VMU. A VMU sigil has no record of is
taken as it stands. A file on the VMU that isn't the game's under the
owner rules but has the name of a unit file refuses with
`SIGIL_ERR_EXISTS`, naming it, until the client passes it in `claimed`
([sync.md](../sync.md#restoring-into-a-volume)). A full VMU refuses the game's
saves with `SIGIL_ERR_NO_SPACE`, naming the save. A collect that then
finds the old saves back sets `restore_again`. Another game's corrupt
save on a shared VMU stays in place.
Restore returns `SIGIL_ERR_NO_TARGET` for a VMU port flycast doesn't keep
per game, and for a port's second slot under redream. On
`SIGIL_ERR_NO_SPACE`, `blocks_short` is 0 when other saves
hold the blocks a Dreamcast game file must start at.

## Open items

- The extractor is `experimental`: it hasn't been validated against real-world samples.
- A `.cdi` container's own layout is not parsed.
- redream's app folder is confirmed on macOS only.