# Nintendo 3DS

Status: synced

## Identification

| Slug | Platform | Inputs | `title_id` example | `usage` | Status |
|---|---|---|---|---|---|
| `3ds` | Nintendo 3DS | `.3ds`, `.cci`, `.cxi`, `.app`, `.cia`, `.z3ds`, `.zcci`, `.zcxi`, `.zcia`, `.bcci`, `.bcxi`, `.bcia` | `0004000000123456` | folder-split | `.3dsx` / `.z3dsx` / `.elf` / `.axf` are homebrew and carry no title id; a bundle (`.bcci`, `.bcxi`, `.bcia`) is read as Azahar boots it, see below |

Callers may pass `n3ds` for `3ds`.

For the 3DS,
`save_id` is itself a `/`-separated path (`00040000/00033500`, the
16-hex title id split into two 32-bit halves) and `usage` is
`folder-split` to flag that: the consumer creates the nested folders
and never has to know where to split. Both 3DS segments are lowercase
hex because that is the case Azahar writes them in, and storage that
distinguishes case would otherwise hold two of every directory;
`title_id` and `raw_serial` stay uppercase. Everything above it (a user
directory, `sdmc/Nintendo 3DS`, the `title/` root, per-install id
folders) is the emulator's prefix and the consumer's to supply,
because the same title differs per emulator.
When only a filename is available and it carries the low half of a 3DS
id alone (`[0011C500]`), no path can be formed and `save_id` stays
empty; the high half is `0004xxxx`, not a fixed `00040000`, so it is
never assumed.

| Value | Meaning | Example |
|---|---|---|
| `folder-split` | `save_id` is a `/`-separated nested path, not a flat name; consumer creates the intermediate folders | 3DS: `save_id` = `00040000/00033500` |

**3DS filters on `0004` for retail.** Program IDs not starting with `0004`
are filtered as non-retail (system titles, CIAs, etc.). Set
`SIGIL_FLAG_3DS_ALLOW_HOMEBREW` in `opts.flags` to disable the gate
for CIA/homebrew workflows.

**3DS container shapes.** NCSD images (`.3ds`, `.cci`) hold the
program id inside partition 0's NCCH; NCCH images (`.cxi`, `.app`)
hold it at +0x118 of the file itself. A CIA (`.cia`) is an install
package: its header, certificate chain, ticket and TMD each start on a
0x40 boundary, and content 0's NCCH follows the TMD. Sigil reads the
program id from that NCCH, because Azahar keys the save folder by the
running NCCH's program id, not by the TMD title id. A CIA whose content 0
is encrypted, or marked absent, yields no id. The `z`-prefixed extensions are
an Azahar Z3DS wrapper (a 0x20-byte header, then metadata, then a
seekable-zstd payload), and the wrapper's `underlying_magic` names the
inner container, so a mislabelled extension still resolves. A bundle
(`.bcci`, `.bcxi`, `.bcia`) is a tar archive Azahar writes to carry a
game with its update and DLC CIAs; sigil reads the first entry named
`.3ds`, `.app`, `.cci`, `.cxi`, `.zcci` or `.zcxi`, as Azahar boots it,
and in a bundle of CIAs alone, the CIA whose id is a base game's
(`00040000…`). A bundle holding only updates or DLC yields no id. `.3dsx`,
`.z3dsx`, `.elf` and `.axf` are homebrew: they carry no title id and
sigil reports none rather than inventing one. `.elf` / `.axf` are too
generic to sniff, so they need an explicit `3ds` hint.

See [Identification](../identification.md) for the fields and `usage` values.

## Save formats

Citra, Azahar and Lime3DS keep a title's save as an unpacked folder
tree, `title/<high>/<low>/data/00000001/`, plus a small
`00000001.metadata` file beside it and any extra data (extdata) folders
the title uses. The libretro cores keep the same tree under the
frontend's save folder. Real-console tools (Checkpoint, JKSM) export the
same tree, so copying the folder moves a save without loss. The 3DS has
no user accounts.

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `azahar`, `citra`, `lime3ds` | folder: `sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/title/{save_id}/data/`, holding `00000001/` and `00000001.metadata`; folder: `sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/extdata/00000000/{extdata_id}/` | | emulator source |

The base folder is the one holding `sdmc/`: Azahar's user folder, or the
folder a libretro core keeps its tree in under the frontend's save folder.
`{save_id}` is the title id as its two folders (`00040000/00033500`).
`{extdata_id}` is the low half of the title id shifted right 8 bits, as 8
uppercase hex digits (`0000055D` for `00040000/00055d00`), while the title
folders are lowercase. Its case doesn't count when collect looks for it, and
restore writes into the folder already there under whatever spelling it has,
so storage that ignores case never holds the folder twice.

## Sync

The unit is a zip of the title's `data/` folder and its extdata folder
under the title id's two folders: `00040000/00033500/data/00000001/...`,
`00040000/00033500/data/00000001.metadata` and
`00040000/00033500/extdata/...`. Installed content beside them
(`content/`) stays out. A unit without `extdata/` members leaves the
extdata on disk alone, and restore doesn't count that extdata as a local
change. Empty folders in the save travel too: Mario Kart 7
(`00040000/00030800`) keeps `replay/` and `replay_/` empty beside its
files and calls the save corrupted without them, as seen on an Android
device. The rules for folder layouts are in [sync](../sync.md) and
[profiles](../save-units.md#profiles).

## Open items

- A title whose extdata id isn't its low title id shifted right 8 bits, or one that uses shared extdata, syncs its `data/` folder only.
- The libretro core's folder under the frontend's save folder is unconfirmed.
- How much key handling is in scope for reading the 3DS exheader?
