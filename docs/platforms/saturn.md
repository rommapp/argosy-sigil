# Saturn

Status: synced
sigil collects and restores the backup RAM volumes of Beetle Saturn, Kronos, yabause and Yaba Sanshiro, internal memory and cart, per game and shared.

## Identification

sigil reads the product number from the IP.BIN header in the first sector
of the disc's data track, from a `.chd`, a `.cue` and its data track, a
data-track `.bin` or an `.iso`. These extensions are shared with other
consoles, so the platform has to be named (`saturn`). The header must start
with `SEGA SEGASATURN`; the product number begins at 0x20 and ends at the
version that follows it (`T-17701G  V1.000` gives `T-17701G`), as Beetle
Saturn reads it. The version doesn't sit at the same offset on every disc
(`MK-81029V1.000` on Battle Arena Toshinden Remix (USA)), and a disc with
no version gives the 16 bytes from 0x20, trimmed. A header with no
printable product number gives no id. `title_id`, `raw_serial` and
`save_id` are all the product number; `usage` is `file-prefix`, since the
cores name saves after the content file. The save-name table reads
`title_id` as it is. Layout rows take `saturn` as the platform slug.

An `.m3u` gives its first disc's id, and `sigil_extract_discs` gives every
disc's ([playlists](../identification.md#playlists)). A library that
stored `title_id` gets the result back from `sigil_result_from_id`
([known ids](../identification.md#known-ids)).

`header_title` is the header's game name, the 112 bytes at 0x60. Unrelated
discs can share a product number, so `title_id` names a game together with
it ([shared product numbers](../identification.md#shared-product-numbers)).

### Disc numbers

`disc_number` and `disc_count` come from the device information at 0x38,
`CD-1/2` for the first of two discs (`Cs2GetIP`, Yabause/yabause at
`7e38821`), or are 0 when it reads otherwise
([disc numbers](../identification.md#disc-numbers)). Yabause decodes
nothing in the field, and some discs spell it otherwise. Sigil reads these
spellings, each seen on a disc:

- spaces before it: BattleSport (USA) ` CD-1/1 `, NFL '97 (USA) (Rev A) `  CD-1/1`;
- a space for the hyphen: Contra - Legacy of War (USA) `CD 1/1  `;
- a backslash for the slash: Ghen War (USA) and Congo - The Movie - The Lost City of Zinj (USA) `CD-1\1  `.

Anything else gives 0: Rise 2 - Resurrection (USA) writes `2CD-1/1 `. Of
the 282 Saturn discs in the local Redump set, 281 give a number. Time Gal &
Ninja Hayate (Japan) (Disc 1) reads 1 of 2, and Thunder Storm & Road
Blaster (Japan) (Disc 1) (Thunder Storm) reads 2 of 2, its header and its
name disagreeing.

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `mednafen_saturn` | `{stem}.srm` primary when `beetle_saturn_save_method` = `libretro` (default); `{stem}.bkr` primary when `mednafen` and `beetle_saturn_shared_int` = `disabled` (default); `{stem}.bcr` sidecar when `beetle_saturn_shared_ext` = `disabled` (default); `{stem}.smpc` sidecar when `shared_int` = `disabled` | `mednafen_saturn_libretro_shared.bkr` when `shared_int` = `enabled` and `save_method` = `mednafen`; `.smpc` when `shared_int` = `enabled`; `.bcr` when `shared_ext` = `enabled`. A new `.bkr` is 32 KiB and a new `.bcr` a 512 KiB cart; restore refuses with `SIGIL_ERR_NO_SPACE` saves that don't fit | emulator source; live save files |
| `kronos` | `kronos/saturn/{stem}.ram` primary when `kronos_use_beetle_saves` = `disabled` (default); `{stem}.bkr` primary when `enabled`; `kronos/saturn/{stem}-ext512K.ram`, `-ext1M.ram`, `-ext2M.ram` or `-ext4M.ram` sidecar by `kronos_addon_cartridge` (`512K_backup_ram` default, `1M_`, `2M_`, `4M_backup_ram`); `{stem}.bcr` sidecar when `kronos_use_beetle_saves` = `enabled`, always a 512 KiB cart. Mode follows the content, not an option: a disc or `.m3u` is Saturn; an ST-V romset writes `kronos/stv/`, which has no row yet | | emulator source; live save files |
| `yabause` | `{stem}.srm` primary, 64 KiB byte-expanded | | emulator source |
| `yabasanshiro` | | `yabasanshiro/backup.bin`, one 8 MiB byte-expanded volume for every game | emulator source |

Kronos's files sit under `kronos/saturn/` and Yaba Sanshiro's under
`yabasanshiro/`, which `sigil_save_layout_subdirs()` names. The yabause
core writes its `.srm` itself.

A cart file restore creates is that size (16 KiB for `128k` to
512 KiB for `4meg`), as is a Kronos cart for `kronos_addon_cartridge`,
whatever size the unit's cart was; saves that don't fit return
`SIGIL_ERR_NO_SPACE`.

The internal save's file depends on the Beetle Saturn build, and with no
option sent, `mednafen_saturn` takes the current one:

| Build | Internal save | Send |
|---|---|---|
| 2026-05-26 on | `{stem}.srm`, or `{stem}.bkr` with `beetle_saturn_save_method` = `mednafen` | nothing, or the user's value |
| 2026-05-25 | `{stem}.bkr` unless the option says `libretro` | `beetle_saturn_save_method` = `mednafen` |
| 2026-05-11 to 05-24 | both, the same bytes; RetroArch loads `.srm` over `.bkr` | nothing |
| before 2026-05-11 | `{stem}.bkr` alone; the option doesn't exist | `beetle_saturn_save_method` = `mednafen` |

sigil reads only the request, never the core, so the value works on
builds that predate the option. A collect or restore with no options on
a root holding `{stem}.bkr` and no `{stem}.srm` reports the `.bkr` in
`alternates` with that value ([alternates](../save-units.md#alternates)).

## Sync

The generic collect and restore rules, unclaimed saves, claims and state
are in [Sync](../sync.md).

`sigil_card_list` reads Saturn backup RAM (`SIGIL_CARD_FORMAT_SATURN_BACKUP`,
`.bkr`, `.bcr`, `.srm` or `backup.bin`, internal or cart).

On Saturn and Sega CD it is the one volume holding the game's saves,
`backup.ram` or `cart.ram`, else a zip named `<stem>.zip` holding both. The size never
places a volume, since a 4 MiB Saturn volume can be Yaba Sanshiro's
internal memory or a 32 Mbit cart. A zip's member name places each volume.
A raw volume goes to internal memory unless the name it was stored under
places it on the cart (`cart.ram`, `.bcr`, Kronos's `-ext4M.ram`;
[The unit's stored name](../sync.md#the-units-stored-name)), and is
refused with `SIGIL_ERR_NO_SPACE` when its saves don't fit there. Every
volume in a unit is raw, whatever form the emulator stores it in; restore
writes each file back in the emulator's form (gzip, byte expansion), and a
file the emulator hasn't created yet in the form and size its layout row
names. Every Saturn core but Yaba Sanshiro keeps 32 KiB of internal memory,
so a unit whose internal saves need more returns `SIGIL_ERR_NO_SPACE` there
with the blocks they lack, and so does a shared internal volume too full for
the game's saves beside the other games' it keeps.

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
`claimed` ([sync.md](../sync.md#restoring-into-a-volume)). A collect that
then finds the old saves back sets `restore_again`. Another game's
corrupt save on a shared volume stays in place.
A volume file sigil can't read as what its path holds (no card magic, cut
short, an internal volume where a cart goes) is damaged. Restore returns
`SIGIL_ERR_NO_TARGET` for a `cart.ram` when the core's settings keep no
cart file.

## Open items

- The save-name table has rows for 60 of the 282 Saturn discs in the test corpus, 58 of them with a name no other product writes (the Japanese and US boxing releases share `BOXING_____`, which matches only when the request passes both product codes). A save no name matches comes back in `unowned` for the user to claim. The rows come from real saves and from `scripts/scan_save_names.py`, which finds the names a disc's code copies into the BupDir it passes to `BUP_Write`. The scan finds nothing on a disc whose code builds the name somewhere it doesn't follow: in another function, in an overlay whose load address no pointer in it gives away, or behind a function pointer table.
- ST-V under Kronos (`kronos/stv/{stem}.ram`) is not a Saturn volume and has no row.
