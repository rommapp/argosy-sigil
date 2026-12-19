# Nintendo Switch

Status: synced
sigil identifies Switch XCI and NSP dumps with the user's keys, NUP dumps and dumps carrying a ticket without them, and collects and restores the save folders the yuzu forks (Eden, Citron, Sudachi, yuzu) keep per profile and per device.

## Identification

| Slug | Platform | Inputs | `title_id` example | `usage` | Status |
|---|---|---|---|---|---|
| `switch` | Nintendo Switch | `.nsp`, `.xci`, `.nsz`, `.xcz`, `.nup` | `0100ABCD12345000` | folder-exact | |

| Value | Meaning | Example |
|---|---|---|
| `folder-exact` | One folder per game named exactly `save_id` | `Switch/saves/0100ABCD12345000/` |

See [Identification](../identification.md) for the result fields. The result also carries two Switch-only fields: `switch_content_type` (`SIGIL_SWITCH_CONTENT_UNKNOWN`, `_APPLICATION`, `_PATCH`, `_ADDON`) and `title_version`.

An update or a DLC reads as the game it belongs to. Its saves live in the
game's folder, so `title_id` and `save_id` are the game's id, the one the
CNMT's extended header names (`0100152000022000` for a Mario Kart 8 Deluxe
DLC). `raw_serial` keeps the content's own id (`0100152000023001`), and
`switch_content_type` and `title_version` describe the content itself. A
dump that holds the game beside its update or DLC reads as the game, its
version included. Read from a file name or a ticket, an id ending in `800` is an update
of the game ending in `000`, and any other id not ending in `000` is a DLC of
the game `0x1000` below its block, as Eden builds them (at `56e628a`:
`registered_cache.h` `GetUpdateTitleID`, `common_funcs.h`
`GetAOCBaseTitleID` and `GetAOCID`).

`.nsz` and `.xcz` are the NSP and XCI containers with their large NCAs
compressed and renamed `.ncz`. The Meta NCA stays an uncompressed `.nca`, so
the id is read from its CNMT exactly as in the uncompressed dump.

`.nup` is the [NUP](https://github.com/a55uka/nup/blob/meow/SPEC.md) v1
container (spec 1.0-draft) for unencrypted Switch 1 and Switch 2 dumps. Its
package records carry each content's title id verbatim, so it needs no
keys. sigil checks the TOC's SHA-256 before trusting it, skips a record with
a zero id, and reads the base package ahead of an update or add-on. Switch 2
ids start `04` (`0400E88025B1A000`); the result's platform is still
`switch`. NUP stores a Switch 2 update under its game's own id, ending in
`000`, so it reads as that game.

### Switch keys

Switch NCAs are encrypted; reading the CNMT of a retail XCI or NSP
requires the `header_key` from a `prod.keys` file. Pass it via
the support struct in any of three forms. Sigil resolves them in
this priority order:

```c
sigil_support sup = {
    .struct_version = SIGIL_SUPPORT_V1,

    /* (1) Highest priority: a raw 32-byte key, for callers that
     *     already loaded prod.keys themselves. */
    .switch_header_key = my_header_key_bytes,

    /* (2) An in-memory text blob, for sandboxed environments like
     *     Android SAF where direct file I/O is mediated. */
    .switch_prod_keys_text = prod_keys_blob,
    .switch_prod_keys_text_len = prod_keys_blob_len,

    /* (3) A path on disk; sigil opens and parses the file. */
    .switch_prod_keys_path = "/path/to/prod.keys",
};
sigil_options opts = { .struct_version = SIGIL_OPTIONS_V1, .support = &sup };
sigil_extract_from_path("game.xci", SIGIL_PLATFORM_SWITCH, &opts, &r);
```

Without a key, sigil reads only an XCI's or NSP's tickets, and returns
`SIGIL_ERR_NEEDS_KEY` when they give no id. It never guesses a title id
from NCA file names, which in a retail dump are content ids; the id it
reads without keys is the rights ID inside a ticket, which is file
content (see [Tickets](#tickets)). When keys are given but don't
open the content, because the key file lacks the key for the dump's key
generation or its header key is wrong, it returns
`SIGIL_ERR_KEYS_INCOMPATIBLE`; a newer `prod.keys` fixes that. With keys
the keys decide the id and the tickets don't, so a caller whose keys don't
fit a dump can call again without them for its tickets' id. Either
error falls through to the file-name source when the caller sets
`SIGIL_FLAG_FILENAME_FALLBACK`, and the result then says
`source = filename`.

### Declared saves

A Switch game can keep a save per user (an account save), one every user
of the console shares (a device save), or both. Its control data,
`control.nacp` in the Control NCA, declares a size for each, and 0 for a
kind it doesn't keep. With a `prod.keys` text or path sigil reads it and
sets these `features`:

| Feature | Meaning |
|---|---|
| `SIGIL_FEATURE_SAVES_DECLARED` | the control data was read; without this bit the other two say nothing |
| `SIGIL_FEATURE_ACCOUNT_SAVE` | the game declares an account save |
| `SIGIL_FEATURE_DEVICE_SAVE` | the game declares a device save |

Animal Crossing: New Horizons declares a device save alone. Mario Kart 8
Deluxe, Nintendo Switch Sports and Ring Fit Adventure declare both. The
bits say what to expect before a save exists, such as whether a game needs
a user picked. What collect carries still comes from the files on disk.

An update's control data counts for its game, and a dump holding both sets
what either declares. A DLC has none. `key_area_key_application_XX` opens
the Control NCA, or, for a game that uses a title key, `titlekek_XX` and
its [ticket](#tickets). When a key is missing, or the ticket is
personalized to one console, the bits stay unset and the rest of the result
is the same. A raw `switch_header_key` alone reads no control data.

The layouts are hactool's (`nca.h`, `ivfc.h` at `1d64a83`) and libnx's
(`nacp.h` at `846b36e`). All 281 games and updates read in a library of 357
dumps set `SIGIL_FEATURE_SAVES_DECLARED`.

### Tickets

A dump of a title that uses a title key carries the title's ticket, a
`.tik` file beside its NCAs, and the ticket's rights ID starts with the
content's title id. Most eShop NSPs carry one; a dump converted to
standard crypto doesn't. A game card carries one only for an update
bundled with the game, in the XCI's secure partition (nxdumptool
`dumper.c` at `e33408b`). NSZ and XCZ keep the tickets unchanged (nsz
`SolidCompressor.py` at `148218f`).

Without keys sigil reads them as Eden does (at `56e628a`:
`submission_package.cpp` `NSP::SetTicketKeys`, `key_manager.cpp`
`Ticket::Read` and `KeyManager::ParseTicketTitleKey`), from an NSP's or
NSZ's file table and an XCI's or XCZ's secure partition: every file whose
extension is exactly `tik`, skipping a ticket whose signature type Eden
doesn't read or whose issuer or rights ID is all zero. For the id it reads
the signature type, the issuer and the rights ID. With keys it also reads
the title key, to open the game's [control data](#declared-saves). It never
reads the device ID or the account ID. The id comes from the ticket's content,
never its file name, so `source` is `binary`.

Every ticket must name the same game, by the rule above for an id read
from a ticket; `title_id` and `save_id` are that game. `raw_serial` is the
game's own id when its ticket is there, else the first ticket's, an
update's or a DLC's, as with keys. On an XCI or XCZ it is always the game's
id, as with keys: a card holds its game, and the only ticket it carries is a
bundled update's. Tickets naming two games give no id:
with keys, the CNMTs decide. `switch_content_type` stays
`SIGIL_SWITCH_CONTENT_UNKNOWN` and `title_version` 0, since only a CNMT
names them.

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `eden`, `citron`, `sudachi`, `yuzu` | folders per profile, see Profiles: `nand/user/save/0000000000000000/{profile}/{save_id}/` account, `.../00000000000000000000000000000000/{save_id}/` device | | emulator source; on device (Eden and Citron on Android) |
| `lemon` | as the yuzu forks; Lemon is an Eden fork | | emulator source |
| `skyline`, `strato` | `switch/nand/user/save/0000000000000000/00000000000000000000000000000001/{save_id}/` account, `.../00000000000000000000000000000000/{save_id}/` device; one fixed user, no profile list | | emulator source |
| `peanuts` | `saves/{save_id}/` account (the first user, `78626c000000000153574e4154495645`), `saves/{save_id}_device/` device, in the app's files folder; other users' `{save_id}_user_<uid>/` and a save transaction's `.work` and `.new` copies are left out | | emulator source |
| `ryujinx`, `kenjinx` | `bis/user/save/<id>/0/`, where `bis/system/save/8000000000000000/0/imkvdb.arc` gives the game's account save of each user and its device save their `<id>`; users from `system/Profiles.json` | | emulator source |

Ryujinx names a save folder by the id its save index allocated, not by the
title. sigil reads the index to find the game's folders and takes only
each folder's committed copy (`0/`), leaving the working copy, the lock and
Kenji-NX's `TITLEID.txt` out. A unit uses the yuzu forks' names, so it
moves between Ryujinx and the yuzu forks unchanged. A profile id is the
user's `user_id` as `Profiles.json` writes it.

A game Ryujinx hasn't run has no folder. Restore then gives the unit's
account and device saves their entries as Ryujinx does on the game's first
run. Each new folder id goes past every id in `lastPublishedId`, in the
index and among the folders under `bis/user/save/`, since Ryujinx wipes the
folder of an id it hands out again. Restore writes the raised
`lastPublishedId` first and the index, with its entries in LibHac's key
order, last. The saves go in `<id>/0/`; Ryujinx writes the folder's extra
data the next time it starts. Restore refuses with `SIGIL_ERR_NO_TARGET`
naming the member when the index is missing (Ryujinx never started) or
already holds the save's key, as for one marked for deletion. Ryujinx keeps
the index in memory while it runs and writes it back over sigil's, so
restore only while it is closed.

The layouts list `nand/user/save/0000000000000000` and
`nand/system/save/8000000000000010/su/avators`, which
`sigil_save_layout_subdirs()` names.

The yuzu forks keep a game's saves per user profile, and also keep saves every profile on the device shares. [Save units](../save-units.md#profiles) has the rules for picking a profile.

| Layout | Account | Device | Profile list |
|---|---|---|---|
| yuzu forks | `nand/user/save/0000000000000000/{profile}/{save_id}/` | the same under the all-zero user | `nand/system/save/8000000000000010/su/avators/profiles.dat`; the folder is the profile's UUID with its bytes reversed |

A profile id is named as its save folder is, such as `125D2DBAEBDEB11000296E1E1ECBF401`. The root is the emulator's base folder, the one holding `nand/`.

A
yuzu-fork unit holds `<save_id>/...` for the account save and
`device/<save_id>/...` for the device save. The size file each yuzu fork keeps in a save folder
(`.yuzu_save_size`, `.citron_save_size`, `.sudachi_save_size`,
`.suyu_save_size`) is never collected, written or removed.

A folder under the user save root that matches no profile in
`profiles.dat` is not a user's; Eden can leave such a folder holding only
its size file. Animal Crossing: New Horizons is a device save: the whole
island travels as one device save with no profile.

## Sync

On a layout
with profiles the unit is a zip of the game's save folders under the names
above, and `companions` is `SIGIL_ERR_INVALID_ARG`.

Without
`open`, a yuzu fork's list can't be read, so pass `profile` or a root inside
the profile's folder.

[Sync](../sync.md) has the rest of collect and restore.

## Open items

sigil has no layout for the yuzu forks' newer layout.

- Tickets: read without keys from 78 real NSPs, every ticket RSA-2048 with SHA-256 from one issuer. That a rights ID starts with its content's title id rests on those dumps (the 31 that also hold a plain `.cnmt.xml` name the same ids) and is the rule sigil applies to an NCA header's rights ID. With keys on real XCIs, every card read by its tickets gave the same `title_id` and `raw_serial` as its CNMT, the four that hold only a bundled update's ticket included. Snipperclips Plus gives no id with keys ([#32](https://github.com/rommapp/argosy-sigil/issues/32)), and three cards needed newer keys than the run had, so none of those was compared. The XCIs' signature types weren't recorded, and no real NSZ or XCZ was checked.
- Ryujinx: the index entries restore adds for a game never run follow Ryujinx.LibHac 0.20.0. They are unchecked against a device running the emulators' 0.21 builds, as are a size of 0 in the entry's value, the extra data Ryujinx writes on its next start, and whether Kenji-NX wants its `TITLEID.txt` in the new folder. When `0/` is missing Ryujinx loads `1/`, which sigil doesn't read. Cache storage on the emulated SD card has its own index, which sigil doesn't read. The rows follow LibHac copies vendored in other projects, since the pinned Ryujinx.LibHac builds weren't reachable.
- Lemon moves to the newer layout (`user/save/account/<uuid>/<TITLEID>/0`) when that folder exists, and lets the user move its NAND folder; the `lemon` row knows the default yuzu tree only.
- Skyline's source is no longer published; its row follows the last version visible in Strato's history (May 2023).
- Mario Kart 8 Deluxe declares a device save of its own beside its account save; what it keeps in each isn't shown.
