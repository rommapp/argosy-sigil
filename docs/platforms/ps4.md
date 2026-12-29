# PlayStation 4

Status: synced
sigil reads the game's id from `sce_sys/param.sfo`, finds its save folder under the shadPS4 user profile, and syncs it with collect and restore.

## Identification

| Slug | Inputs | `title_id` example | `usage` | Status |
|---|---|---|---|---|
| `ps4` | `.zar` or `.sfo` (needs hint), extracted game folder | `CUSA00005` (TITLE_ID from `sce_sys/param.sfo`); `save_id` is the folder shadPS4 saves in | folder-exact | filename fallback when no `param.sfo` is reachable |

**PS4 reads param.sfo.** The id is `TITLE_ID` in `sce_sys/param.sfo`. In
a game folder sigil takes the shallowest `param.sfo`, the smaller path
when two are equally deep, as it does for PS Vita. A `.zar` is that
folder in a ZArchive, which shadPS4 0.22.0 plays without extracting it;
sigil reads the one member and nothing else. Xenia writes `.zar` for Xbox
360 games, so the extension alone reads as Xbox 360, and a PS4 one needs
an explicit `ps4` hint. Its update and add-ons in the same form read the
same way.

**`save_id` is the folder shadPS4 saves in**, which isn't always
`TITLE_ID`. shadPS4 0.22.0 (f8a5e86) takes the first of these that is
there:

1. `INSTALL_DIR_SAVEDATA`, which a release that shares another release's
   saves sets to that one's id. Bloodborne: Game of the Year Edition is
   `CUSA03173` and saves under `CUSA00207`.
2. The title id inside `CONTENT_ID` (`CUSA00005` in
   `UP9000-CUSA00005_00-...`).
3. `TITLE_ID`.

`title_id` and `raw_serial` stay the game's own `TITLE_ID`. A game
identified from its file name has no `param.sfo` to read, so its
`save_id` is the id in the name, the wrong folder for a release like
Bloodborne's.

```sh
$ sigil --platform=ps4 "Resogun.zar"
platform=ps4 title_id=CUSA00005 raw_serial=CUSA00005 save_id=CUSA00005 usage=folder-exact source=binary
```

## Save layouts

| Layout | Files (role, option) | Shared | Verified |
|---|---|---|---|
| `shadps4` | folders per profile: `home/{profile}/savedata/{save_id}/` | | emulator source, and saves 0.22.0 wrote |

The layout lists `home`, which `sigil_save_layout_subdirs()` names. The
row matches `ps4` only. shadPS4 keeps a game's saves per user profile,
with no device area:

| Layout | Account | Device | Profile list |
|---|---|---|---|
| `shadps4` | `home/{profile}/savedata/{save_id}/` | | `users.json` (`user_id`, `user_name`) |

The base folder is shadPS4's user folder, the one holding `users.json`
and `home/` (`~/.local/share/shadPS4` on Linux, or a portable install's
`user/`). On Linux a path to it starts with a `home` of its own, so
sigil takes a `home` in a path for shadPS4's only where what follows it
is a user's number and then `savedata`, as far as the path goes.

A profile id is the user's number (`1000`); anything but digits is
`SIGIL_ERR_INVALID_ARG`. shadPS4 makes four users at its first start,
`1000` to `1003`, one for each controller, so a client always has to say
which one plays: `1000` is player 1. Without a `profile`, collect and
restore return `SIGIL_ERR_AMBIGUOUS` with the list. How sigil picks the
profile is in [profiles](../save-units.md#profiles).

Each save is a folder inside `{save_id}/`, with its own
`sce_sys/param.sfo`. shadPS4 writes them unencrypted, so copying one
moves it between shadPS4 installs without loss.

## Sync

On a layout with profiles the unit is a zip of the game's save folders,
and `companions` is `SIGIL_ERR_INVALID_ARG`. The unit starts at
`{save_id}/` (`CUSA00005/savedata/savedata.dat`), without the user's
number, and holds everything shadPS4 keeps there, its own backups of a
save (`sce_bu_<save>/`) among it. The general rules for profile layouts
are in [sync](../sync.md).

Collect while shadPS4 is closed. It marks a save it has open for writing
with a `sce_sys/corrupted` file and takes it away when the game is done,
so a unit collected during play carries the mark, and shadPS4 reports
that save as corrupt or puts its backup back.

## Open items

- `.pkg` files aren't read. shadPS4 0.22.0 doesn't play one.
- shadPS4 can be set to keep `home` elsewhere (`home_dir`). The row covers a folder still named `home`, with `users.json` out of reach unless it sits beside it.
- Saves from a real PS4 are encrypted, and moving one to or from hardware needs a modded console's tools.
- A game identified by file name alone keeps `save_id` = the id in the name, which misses a release that saves under another's. See [identification](#identification).
- No sample has a save made by a second user, or one with shadPS4's backup beside it; both are covered by synthetic tests.
