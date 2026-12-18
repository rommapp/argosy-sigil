# Game Boy and Game Boy Color

Status: synced

## Identification

| Slug | Platform | Inputs | `title_id` example | `usage` | Status |
|---|---|---|---|---|---|
| `gb` | Game Boy | `.gb`, `.sgb` | none; sets `features` | file-prefix | |
| `gbc` | Game Boy Color | `.gbc` | none; sets `features` | file-prefix | |

Game Boy and SNES carts carry no title id. Sigil validates the header
and reports what the cart holds in `features` (see
[Save units](../save-units.md)); `title_id` and `save_id` stay empty and
the emulator names the save after the content file.

### Features

`SIGIL_FEATURE_RTC` on `gb` / `gbc`: header byte `0x147` is `0x0F`
(MBC3+TIMER+BATTERY), `0x10` (MBC3+TIMER+RAM+BATTERY), `0xFD` (TAMA5) or
`0xFE` (HuC3). The header checksum over `0x134..0x14C` has to match byte
`0x14D` first; the boot ROM refuses a cart that fails it, so a mismatch
means the bytes are not a Game Boy header. gambatte, mGBA and VBA-M key
their `RETRO_MEMORY_RTC` region on the same values.

`SIGIL_FEATURE_MBC2`: header byte `0x147` is `0x05` (MBC2) or `0x06`
(MBC2+BATTERY).

`SIGIL_FEATURE_GB_SCRATCH_GEN1`, `_GOLD_SILVER` and `_CRYSTAL`: header
byte `0x14A` is `0x01` (outside Japan) and the 15 bytes at `0x134` hold
one of these titles and manufacturer codes, padded with `0x00`, as
`rgbfix` writes them in the pret builds (the Makefiles of `pokered` at
`ba9c056`, `pokeyellow` at `b452f2a`, `pokegold` at `2bbfba6` and
`pokecrystal` at `9ce4c4e`):

| Bit | Title | Code |
|---|---|---|
| `GEN1` | `POKEMON RED`, `POKEMON BLUE`, `POKEMON YELLOW` | none |
| `GOLD_SILVER` | `POKEMON_GLD`, `POKEMON_SLV` | `AAUE`, `AAXE` |
| `CRYSTAL` | `PM_CRYSTAL` | `BYTE`, or `BYTU` for Australia |

See [Scratch RAM](#scratch-ram).

## Save layouts

Rows from the [layout table](../save-units.md). The default row applies to any cart core with no row of its own.

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| default | `{stem}.srm` primary; `{stem}.rtc` rtc | | emulator source |
| `vba_next`, `gpsp` | `{stem}.srm` primary | | emulator source |
| `mgba_standalone`, `vbam_standalone`, `sameboy_standalone`, `gearboy_standalone` | `{stem}.sav` primary: the RAM, then the clock on a clock cart | | emulator source |

`vba_next` and `gpsp` expose no clock region, so their rows have no
`.rtc`.

The standalone emulators keep the clock at the end of the `.sav` in the
48-byte VBA layout: VBA-M, SameBoy and Gearboy pair the time with the
current registers, mGBA with the latched ones. None writes a separate
`.rtc`. mGBA, VBA-M and SameBoy save beside the ROM unless a save folder
is set (mGBA `savegamePath`, VBA-M `BatteryDir`; SameBoy has no setting).
Gearboy saves in its own folder by default (`SaveFilesDirOption`), its
preferences folder unless set to the ROM's. Pass whichever folder holds
the `.sav` as the save root. mGBA leaves an empty `.sav` for a cart
without RAM; it holds no save.

## RetroArch behaviour

These apply to every libretro core that exposes save memory.

- RetroArch writes `RETRO_MEMORY_SAVE_RAM` as `{stem}.srm` and
  `RETRO_MEMORY_RTC` as `{stem}.rtc`, the bytes exactly as the core
  exposes them, with no header.
- With `save_file_compression` on (off by default), RetroArch wraps the
  file in RZIP, which starts with `#RZIPv`. Collect, restore and
  `sigil_save_hash` read through it ([sync](../sync.md#compressed-saves)).
  RetroArch reads uncompressed files either way.
- `sort_savefiles_enable` (on by default), `sort_savefiles_by_content_enable`
  and `savefiles_in_content_dir` change the folder, not the bytes.
- Some cores write their own files through the save folder instead
  (bsnes, DeSmuME, the legacy melonDS core, Nestopia FDS, Mesen FDS,
  Citra/Azahar). RetroArch's compression setting doesn't apply to those.

## Clock formats

Cart RAM is the same raw bytes in every emulator. The MBC3 clock is not:
mGBA, VBA-M, SameBoy and Gearboy write the same 48-byte layout (as a
footer on `.sav` standalone, or a separate `.rtc` in the mGBA and VBA-M
cores), gambatte stores only an 8-byte anchor time, Mesen2 a 13-byte
form, and TGB Dual a 4-byte emulated count. The 48-byte forms pair the
timestamp with different registers, so the same bytes can mean
different clocks between emulators; roadmap section 3 defines one
neutral clock for conversion.

## Sync

A save travels as its RAM, one file named `{stem}.srm`, unless the
emulator kept a clock for a clock cart (`SIGIL_FEATURE_RTC`). Then it
travels as a zip of `save.sram` and `clock.rtc`: the current registers
valid at the UTC time in its stamp, in the 48-byte VBA layout. A clock
cart with no clock file is one file, never a zip of one member. The
identity covers the RAM only, so a clock that ticked isn't a new save,
and a clock cart's identity is the same with or without `clock.rtc`.
Restore takes the raw RAM or either zip.

Collect reads the clock in the format of the core the request names:
`gambatte` 8 bytes, `mgba` 48 (its time paired with the latched
registers), `sameboy` 32, `tgbdual` 4, `vbam` 48. For another core it
goes by the `.rtc`'s size, 48 bytes reading as VBA. Restore writes the RAM
to the `.srm` and the clock in the format of the `.rtc` already there,
else the core's. For a core sigil has no format for and no `.rtc` there,
it writes the RAM alone. A unit without `clock.rtc` leaves the clock on
disk as it is.

MBC2's RAM is 512 four-bit cells, stored three ways: mGBA packs two cells
to a byte (256 bytes, the even cell in the low nibble); SameBoy, VBA-M,
Gearboy and Mesen2 keep one per byte in the low nibble (512, with 0xF, 0x0
or whatever the game wrote above it); gambatte and TGB Dual keep the
cart's whole 8 KiB range, the cells in its first 512 bytes. None of them
reads another's form: VBA-M stops saving the cart for the session when
the file isn't 512 bytes, and mGBA reads a 512-byte file as packed pairs.
The unit holds the 512 cells, each in the low nibble with 0xF above it,
so the same save gives the same unit from any of them. Restore writes the
form of the file already there, else the core's: 256 for `mgba` and
`mgba_standalone`, 8 KiB for `gambatte` and `tgbdual` (0xFF past the
cells), 512 for any other. A 256 or 512-byte RAM is taken as MBC2's
whatever the request says, since no other cart has RAM of that size; an
8 KiB RAM only with `SIGIL_FEATURE_MBC2`.

On the standalone rows restore writes one `.sav`: the RAM, and on a clock
cart the unit's clock in the emulator's footer, or the clock already there
when the unit has none. A cart without a clock never gets a footer, since
VBA-M stops saving a cart whose file runs past its RAM.

Restore also reads a `.sav` with the clock appended and a zip of an
emulator's `.srm` and `.rtc`, as clients uploaded before sigil.

A RAM with every byte 0xFF holds no save, with or without a clock: collect
gives no unit, and restore writes over it without a conflict. The
emulators fill RAM that no game has written with 0xFF: mGBA at `e31759b2`
(`src/gb/gb.c` `GBResizeSram`), gambatte at `c0d68b55`
(`libgambatte/src/initstate.cpp` `setInitState`), SameBoy at `ea667ad7`
(`Core/mbc.c` `GB_configure_cart`), TGB Dual at `0392c9c4`
(`gb_core/rom.cpp` `load_rom`), Gearboy at `c4097072`
(`src/MBC1MemoryRule.cpp` and `src/MBC3MemoryRule.cpp` `Reset`) and VBA-M
v2.2.3 (`src/core/gb/gb.cpp` `gbInitializeRom`, which fills a TAMA5 cart's
with 0x00). MBC2's is read by its cells, whatever sits above them. A RAM of
0x00 is a save. A blank unit already on a server still restores, with an
empty `identity_hash`, which `sigil_unit_identity` gives it too.

### Scratch RAM

Pokemon Red, Blue, Yellow, Gold, Silver and Crystal keep buffers in cart
RAM bank 0 that the game overwrites before it reads them back: sprites
decompress there, and Gold and Silver keep their window stack there. The
RAM changes on a menu or a battle with no in-game save. On a cart with a
`SIGIL_FEATURE_GB_SCRATCH_*` bit, the identity reads these ranges as
zeros, so a write there alone is not a new save. File offsets, bank n at
n * 0x2000:

| Bit | Scratch | Checksum | Source |
|---|---|---|---|
| `GEN1` | `0x0000-0x0497`: `sSpriteBuffer0-2`, 3 x 0x188 bytes | complement of the 8-bit sum of `0x2598-0x3522`, at `0x3523` | pret `pokered` at `ba9c056` `ram/sram.asm`, `engine/menus/save.asm` `CalcCheckSum`; PKHeX at `a5311f9` `SAV1Offsets.cs` |
| `GOLD_SILVER` | `0x0000-0x05FF`: `sScratch`; `0x1800-0x1FFF`: `sWindowStack` | 16-bit sum of `0x2009-0x2D68`, low byte first, at `0x2D69` | pret `pokegold` at `2bbfba6` `ram/sram.asm`, `layout.link`; PKHeX `SAV2Offsets.cs`, `SAV2.cs` |
| `CRYSTAL` | `0x0000-0x05FF`: `sScratch` | 16-bit sum of `0x2009-0x2B82`, low byte first, at `0x2D0D` | pret `pokecrystal` at `9ce4c4e` `ram/sram.asm`, `layout.link`, `engine/menus/save.asm` `SaveChecksum`; PKHeX `SAV2Offsets.cs`, `SAV2.cs` |

The ranges apply only to a RAM of exactly 32 KiB whose main-data
checksum validates; any other RAM hashes whole. A new game before its
first in-game save fails the checksum, so its scratch writes still read
as new saves. Gold and Silver's `sStackTop` and `sRTCHaltCheckValue` sit
just below `0x1800` and stay in the identity. `content_hash` is always
the md5 of the RAM as it is.

`sigil_unit_identity` gives the same identity for a unit as RomM stores
it, a raw RAM or a clock cart's zip, so a server compares an upload with
the save it holds by the rule collect and restore use.

Samples `yellow-gambatte-loaded`, `-sprite` and `-saved` are three copies
of one cart's RAM: a sprite-buffer write between the first two, an
in-game save between the last two. `gold-mgba-unsaved` and
`gold-mgba-saved` are a new game before and after its first save.

## Open items

- A game that fills its whole RAM with 0xFF to delete its save leaves the same bytes as a RAM never written, so the deletion doesn't sync, and the next restore brings the old save back.
- A clock format can't hold all of the neutral clock: gambatte drops halt and carry, Mesen2 the latched registers, TGB Dual the wall time. Restore writes what the format holds and doesn't report what it dropped.
- A header saying 2 KiB of RAM (`0x149` = `0x01`, unused by licensed carts) gives 8 KiB in mGBA and Gearboy and 2 KiB in SameBoy and VBA-M; sigil doesn't convert between them.
- A game that writes MBC2's RAM through its mirrors (`0xA200` to `0xBFFF`) lands elsewhere in gambatte's and TGB Dual's 8 KiB file than in the 512-byte emulators; sigil takes the first 512 bytes.
- HuC3, TAMA5 and TPP1 clocks are left in the RAM file as each emulator wrote them, not converted.
- Scratch RAM covers the English releases only. The Japanese, Korean and other-language Pokemon releases differ in destination, title or manufacturer code, so their saves hash whole.

- Pizza Boy A/C: closed source, format and RTC handling unknown.
- When RetroArch's `sort_savefiles_enable` default became `true`.
