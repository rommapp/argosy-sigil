# Philips CD-i

Status: synced
Sigil names the NVRAM file OpenCDi and SAME CDi keep for a disc, and
collect and restore carry it between them. It reads no CD-i disc header.

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `opencdi` | `{stem}.srm` primary when `opencdi_nvram_mode` = `per_game` (default) | | emulator source, emulator run |
| `same_cdi` | `same_cdi/nvram/{stem}/cdimono1/mk48t08` primary when `same_cdi_nvram_saves` = `enabled` (default) | | emulator source, emulator run |

OpenCDi hands the NVRAM to the frontend as `RETRO_MEMORY_SAVE_RAM`, which
RetroArch writes as `{stem}.srm`. SAME CDi runs the `cdimono1` machine and
points MAME's NVRAM folder at `same_cdi/nvram/{stem}/`, where MAME writes
the timekeeper as `cdimono1/mk48t08`. The layout writes into
`same_cdi/nvram`, which `sigil_save_layout_subdirs()` names.

## Save format

A CD-i keeps every game's saves in the player's NVRAM, an MK48T08
timekeeper: 8 KiB, the last 8 bytes (0x1FF8 to 0x1FFF) its clock
registers. The player's OS-9 keeps the saves in it as files, beside the
player's own configuration record. Both emulators map the timekeeper at
0x320000 to 0x323FFF on the even byte of each word, the NVRAM offset being
the address less 0x320000, halved: OpenCDi in `src/bus.rs` and
`src/nvram.rs` at `12b4a2b` (v0.4.4), SAME CDi with `umask16(0xff00)` in
`src/mame/drivers/cdi.cpp` at `5c1e80d`. Each file holds the 8 KiB as they
are, with nothing before or after (OpenCDi's save RAM; MAME's
`timekeeper_device::nvram_write`).

Both set the clock registers when a game starts: OpenCDi from the host's
local time on its first frame (`seed_rtc_from_host`), SAME CDi from the
system time after reading the file (`nvram_read`, `counters_to_ram`).

## Sync

The unit is the NVRAM as the file holds it, 8 KiB, one file named
`{stem}.srm`. Its identity leaves out the clock registers, which every
start sets, so a start that changes nothing else keeps it. Collect reads
the layout's file; restore writes the unit to it unchanged, for either
emulator.

Restore also reads SAME CDi's NVRAM folder zipped, as clients uploaded the
folder before sigil: one member, `<stem>/cdimono1/mk48t08`.

A file or unit of any size other than 8 KiB is refused with
`SIGIL_ERR_UNSUPPORTED_FORMAT`, and a local file of another size is left
as it is.

## Open items

- The player rewrites its configuration record at its first start after a save crosses: OpenCDi and SAME CDi list the same devices in a different order. That start changes the save's identity with no game's save changed, so the next collect gives a new unit.
- A game can rewrite its save files' dates in the NVRAM with no save made. The Wand of Gamelon does at its Load Game screen: three files' modification dates, from the player's clock. The identity changes, so the next collect gives a new unit.
- OpenCDi on a CD-i 490 BIOS keeps 32 KiB of NVRAM in another layout (`src/mono4/nvram.rs`); sigil refuses it.
- No row for the shared NVRAM files: OpenCDi's with `opencdi_nvram_mode` = `shared`, SAME CDi's with `same_cdi_nvram_saves` = `disabled`.
