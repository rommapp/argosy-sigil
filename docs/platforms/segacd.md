# Sega CD / Mega CD

Status: synced
sigil collects and restores genesis_plus_gx's backup RAM volumes, per game and shared per BIOS region, with the internal BRAM and the RAM cart.

## Identification

sigil reads the product field from the header in the first sector of the
disc's data track, from a `.chd`, a `.cue` and its data track, a
data-track `.bin` or an `.iso`. These extensions are shared with other
consoles, so the platform has to be named (`segacd`). The sector must
start with `SEGADISCSYSTEM`. Genesis Plus GX reads it as a Mega Drive
header: a 2-byte type at 0x180 and a 12-byte product field at 0x182.

- `raw_serial` is the 14 bytes from 0x180 as the disc spells them, trailing
  spaces trimmed: `GM G-6005  -00`.
- `title_id` (and `save_id`) is the product field with every space
  removed: `G-6005-00`. Discs place the spaces anywhere (`T-93175 -00`,
  `G-6034- 00`), so removing them is the only form two spellings of
  one code share. The version suffix stays: some discs have none
  (`MK-4657`), and on others the product runs past 0x18D and the field cuts
  it (`T-153015-0` for Loadstar (USA), `T-23015-` for Mansion of Hidden
  Souls (USA)), so nothing in the field says where the code ends.

The save-name table keys Sega CD rows by the code alone (`G-6005`) and
matches an id that is that code followed by nothing or by `-` and a
version, after dropping spaces and a `GM ` or `AI ` type, so it matches
`title_id` and `raw_serial` alike. A header with no printable product
field gives no id.

An `.m3u` gives its first disc's id, and `sigil_extract_discs` gives every
disc's ([playlists](../identification.md#playlists)). A library that
stored `title_id` gets the result back from `sigil_result_from_id`
([known ids](../identification.md#known-ids)).

`sigil_platform_from_slug` and layout rows both take `segacd` and the
caller's own forms: `scd`, `sega_cd`, `sega-cd`, `mega_cd`, `mega-cd`,
`megacd` resolve to `segacd`.

`header_title` is the header's overseas name, the 48 bytes at 0x150, or its
domestic name at 0x120 when the overseas one is empty. Unrelated discs can
share a product number, so `title_id` names a game together with it
([shared product numbers](../identification.md#shared-product-numbers)).

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `genesis_plus_gx` | `{stem}.brm` primary when `genesis_plus_gx_system_bram` = `per game`; `{stem}_{cart_size}_cart.brm` sidecar when `genesis_plus_gx_cart_bram` = `per game`. No `.srm`: the core writes none for a disc | `scd_E.brm`, `scd_U.brm`, `scd_J.brm` when `system_bram` = `per bios` (default), one per disc region; `{cart_size}_cart.brm` when `cart_bram` = `per cart` (default) | emulator source; live save files |

`{cart_size}` comes from `genesis_plus_gx_cart_size` in the core's own
spelling: `128k` to `128Kbit`, `256k` to `256Kbit`, `512k` to `512Kbit`,
`1meg` to `1Mbit`, `2meg` to `2Mbit`, `4meg` to `4Mbit`, absent to
`4Mbit`. A cart file restore creates is that size (16 KiB for `128k` to
512 KiB for `4meg`), as is a Kronos cart for `kronos_addon_cartridge`,
whatever size the unit's cart was; saves that don't fit return
`SIGIL_ERR_NO_SPACE`.

genesis_plus_gx reads and writes its `.brm` files only when a game loads
and unloads, so a crash loses that session's backup RAM writes. A Mode 1
cartridge's own SRAM goes through `.srm` as usual.

## Sync

The generic collect and restore rules, unclaimed saves, claims and state
are in [Sync](../sync.md).

`sigil_card_list` reads Sega CD backup RAM (`SIGIL_CARD_FORMAT_SEGACD_BRAM`,
`.brm` or `.srm`, internal or cart).

On Saturn and Sega CD it is the one volume holding the game's saves,
`backup.ram` or `cart.ram`, else a zip named `<stem>.zip` holding both. The size never
places a volume. A raw volume goes to internal memory unless the name it
was stored under places it on the cart (`cart.ram`, `_cart.brm`; [The
unit's stored name](../sync.md#the-units-stored-name)), and is refused
with `SIGIL_ERR_NO_SPACE` when its saves don't fit there. Every
volume in a unit is raw, whatever form the emulator stores it in; restore
writes each file back in the emulator's form (gzip, byte expansion), and a
file the emulator hasn't created yet in the form and size its layout row
names.

Saturn, Sega CD and Dreamcast saves carry no game id. Every save on a
per-game volume (Beetle Saturn's `<stem>.srm` and `.bcr`, genesis_plus_gx
with `system_bram` = `per game`, flycast's per-game VMUs) is the game's. On
a shared volume (genesis_plus_gx's default `scd_U.brm`, Beetle's shared
volumes, Yaba Sanshiro's `backup.bin`, flycast's `vmu_save_A1.bin`) a save
belongs to the game the user claimed it for, else to the game the state
learned it belongs to, else to the game the save-name table gives it by one
of the ids in `title_id` or `game_ids` (`src/save_names.c`; Saturn and
Sega CD product codes as the disc header spells them, Dreamcast product
numbers). `unowned` names the rest, which stay on the volume until the
user claims them; `claimed` takes the names from `unowned` the user gave
this game.

Restore injects the game's saves into each volume as it is, keeping every
other save and the file's form (gzip, byte expansion), and only when a
shared volume is as the last collect or restore saw it: otherwise it
refuses with `SIGIL_ERR_UNCOLLECTED`, naming the volume. A volume sigil
has no record of is taken as it stands. A save on the volume that isn't
the game's under the owner rules but has the name of a unit save refuses
with `SIGIL_ERR_EXISTS`, naming it, until the client passes it in
`claimed` ([sync.md](../sync.md#restoring-into-a-volume)). The 8 KiB
internal volume fills up quickly: a game's save that doesn't fit beside
the others returns `SIGIL_ERR_NO_SPACE`, naming it. A collect that then
finds the old saves back sets `restore_again`. Another game's corrupt save
on a shared volume stays in place.
A volume file sigil can't read as what its path holds (no card magic, cut
short, an internal volume where a cart goes) is damaged. Restore returns
`SIGIL_ERR_NO_TARGET` for a `cart.ram` when the core's settings keep no
cart file. Content named like the shared cart (`4Mbit_cart.cue`, with
`system_bram` = `per game` and `cart_bram` = `per cart`) makes the internal
`{stem}.brm` and the cart one file, which genesis_plus_gx opens as both
volumes, each write replacing the other's. Collect and restore refuse with
`SIGIL_ERR_AMBIGUOUS`, naming the file; the user changes one of the two
options or renames the content.

genesis_plus_gx picks `scd_E`, `scd_U` or `scd_J` by the disc's region.
sigil takes the region from `genesis_plus_gx_region_detect` when it is
forced, else from the content file name's first region tag, such as
`(USA)`, else from the only one of the three files present. Otherwise
collect and restore return `SIGIL_ERR_NOT_FOUND`.

The Sega CD backup RAM reader (`src/card_segacd.c`) takes its ECC layout
table and format-block bytes from superctr/buram, Copyright (c) 2022 Ian
Karlsson, used under the MIT license; the notice is in
[licenses/buram-MIT.txt](../../licenses/buram-MIT.txt).

## Open items

- The save-name table has rows for 15 of the 71 complete Sega CD sets in the test corpus, 12 of them with a name no other product writes (three Wolf Team discs share `AISLE_LORD_`, which matches only when the request passes all three product codes). A save no name matches comes back in `unowned` for the user to claim. The rows come from real saves and from `scripts/scan_save_names.py`, which finds the file info a disc's sub CPU code passes to `BRMWRITE`, either stored whole on the disc or copied from the disc into the buffer it passes. The scan finds nothing on a disc that builds the file info any other way.
