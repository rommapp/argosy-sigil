# CLI

`sigil(1)` is built alongside the library. It identifies a rom, and
resolves, collects and restores a game's saves in a save folder, so a
script or a client in another language can sync without linking sigil.
Build it with the library; `-DSIGIL_BUILD_CLI=OFF` skips it
([building.md](building.md)).

```sh
sigil [--platform=<slug>] [--prod-keys=<path>] <rom>
sigil identify [--platform=<slug>] [--prod-keys=<path>] <rom>
sigil resolve  <game> --core=<layout> --root=<folder> [<save options>] [--hash]
sigil collect  <game> --core=<layout> --root=<folder> [<save options>] [<sync options>] [--unit-out=<file>]
sigil restore  <game> --core=<layout> --root=<folder> [<save options>] [<sync options>]
               --unit=<file> [--unit-name=<name>] [--overwrite-local]
```

The commands print one JSON object on stdout. Unit bytes and the state
blob never go into it: they are read from and written to the files the
arguments name. `sigil <rom>` with no command prints the
[key=value line](#the-keyvalue-form) instead.

## Exit status

| Status | Meaning |
|---|---|
| 0 | The command succeeded; stdout holds its JSON. |
| 1 | sigil refused or failed; stdout holds an [error object](#errors). |
| 2 | The arguments were wrong; stderr says how, and stdout is empty. |

## Arguments

### The game

`resolve`, `collect` and `restore` take the game one of three ways:

| Argument | Meaning |
|---|---|
| `--rom=<path>` | Identify this rom, as `identify` does. Every disc of an `.m3u` goes into the game ids. |
| `--platform=<slug> --id=<id>` | A game whose id is already known, read as `sigil_result_from_id` reads it (`SLUS-20152`, `T-17701G`). |
| `--platform=<slug>` | A game with no id, such as a cartridge, keyed by its content file. |

and with them:

| Argument | Meaning |
|---|---|
| `--content=<path>` | The path the emulator loaded, verbatim; only its file name is read. Defaults to `--rom`, and is required without it. |
| `--features=<names>` | The cart's `SIGIL_FEATURE_*` bits by name, comma-separated (`rtc,gba-flash1m`), replacing what `--rom` read. The names are those of `features` below. |
| `--n64-goodname=<name>` | `mupen64plus_standalone`: the ROM's goodname ([save-units.md](save-units.md)). |
| `--prod-keys=<path>` | A Switch `prod.keys` for `--rom`. |

### The save folder

| Argument | Meaning |
|---|---|
| `--core=<layout>` | The layout id of the emulator ([platforms/](platforms/README.md#layouts)). |
| `--root=<folder>` | The save root. On a layout with profiles any folder around the emulator's own works: sigil re-roots at the base `sigil_save_base` gives, as the bindings do. The folder is opened as a [save folder](sync.md#save-folders), which lists it and refuses a path or link leading outside it. |
| `--option=<key>=<value>` | A core option or emulator setting; repeat for each. |
| `--profile=<id>` | The profile whose saves to take, overriding the one `--root` lies in. |

### Sync

| Argument | Command | Meaning |
|---|---|---|
| `--game-id=<id>` | both | Another id the game's saves carry; repeat for each. `--rom` and `--id` add theirs. |
| `--companion=<ids>` | collect | A companion's ids, comma-separated; repeat for each companion. |
| `--claimed=<name>` | both | A save from `unowned` the user gave this game; repeat for each. |
| `--state=<file>` | both | The state blob the last call wrote. Omit it on the first sync; a file that can't be read is an argument error. |
| `--state-out=<file>` | both | Where to write the new state blob, replaced whole. Written only on success. |
| `--repair` | both | Rebuild the damaged structures `damaged` named. |
| `--unit-out=<file>` | collect | Where to write the unit, replaced whole. Nothing is written when the game has no saves. Without it, collect reads and hashes the saves and writes nothing. |
| `--unit=<file>` | restore | The unit to put back. |
| `--unit-name=<name>` | restore | The file name the unit was stored under (RomM's `file_name`), as a hint ([sync.md](sync.md#the-units-stored-name)). Nothing stands in for it when it is left out. |
| `--overwrite-local` | restore | The user chose to replace saves that changed since the last sync. |

Store the state from `--state-out` once the unit reached the server, as
[sync.md](sync.md) says; the CLI writes it when sigil returns it.

## JSON

Every object starts with the same two fields:

| Field | Type | Meaning |
|---|---|---|
| `schema` | number | The version of this JSON, now `1`. It changes when a field is removed or changes meaning; a new field leaves it as it is. |
| `command` | string | `identify`, `resolve`, `collect` or `restore`. |

Strings are UTF-8. A byte that isn't UTF-8, as a name on a memory card
can hold, is written as the lone surrogate `\uDC80` to `\uDCFF`, as
Python's `surrogateescape` decodes it, so a name read that way and passed
back in `--claimed` is the same bytes.

### identify

| Field | Type | Meaning |
|---|---|---|
| `result` | [result](#result) | What `sigil_extract_from_path` gives the rom: for an `.m3u`, its first disc. |
| `discs` | array of [result](#result) | One per disc of an `.m3u`, in its order; the rom alone otherwise. A disc that can't be read has platform `auto` and every id empty. |

#### result

| Field | Type | Meaning |
|---|---|---|
| `platform` | string | The platform slug. |
| `title_id` | string | The game's id; empty on cartridge platforms. |
| `raw_serial` | string | The id as the binary spells it. |
| `save_id` | string | The name the emulator keys the save by. |
| `usage` | string | How `save_id` applies: `folder-exact`, `folder-prefix`, `file-exact`, `file-prefix`, `folder-split` ([identification.md](identification.md)). |
| `source` | string | `binary`, `filename` or `id`. |
| `experimental` | boolean | The extractor is unverified against real samples. |
| `switch_content_type` | string | Switch: `application`, `patch`, `addon`; `unknown` elsewhere. |
| `title_version` | number | Switch: the content's version; 0 elsewhere. |
| `features` | array of string | The `SIGIL_FEATURE_*` bits set: `rtc`, `mbc2`, `gba-sram`, `gba-flash`, `gba-flash1m`, `gba-eeprom`, `gb-scratch-gen1`, `gb-scratch-gold-silver`, `gb-scratch-crystal`, `saves-declared`, `account-save`, `device-save`. |
| `n64_header` | string | N64: the cart's internal name. |
| `n64_md5` | string | N64: the ROM's MD5 in `.z64` order. |
| `n64_md5_n64` | string | N64: the ROM's MD5 in `.n64` order. |
| `n64_sha256` | string | N64: the ROM's SHA-256 in `.z64` order. |
| `n64_gopher64_name` | string | N64: the name Gopher64 puts before that hash in a save's file name. |
| `xbox_signature_key` | string | Xbox: the disc's key for the game's saves, in hex ([xbox](platforms/xbox.md#signatures)). |
| `header_title` | string | Dreamcast, Saturn, Sega CD: the game's name as the disc header spells it ([identification](identification.md#shared-product-numbers)). |
| `genesis_ram_type` | number | Genesis: the header's backup RAM type, the bytes at `0x1B2` and `0x1B3`; 0 without a RAM entry ([genesis](platforms/genesis.md#identification)). |
| `genesis_ram_start` | number | Genesis: the backup RAM's first address as the header writes it. |
| `genesis_ram_end` | number | Genesis: the backup RAM's last address as the header writes it. |
| `disc_number` | number | Which disc of its set this is, counted from 1, as the disc's header says; 0 when it doesn't say ([disc numbers](identification.md#disc-numbers)). |
| `disc_count` | number | How many discs the set has, as the disc's header says; 0 when it doesn't say. |

### resolve

| Field | Type | Meaning |
|---|---|---|
| `root` | string | The folder the save folder opened, after re-rooting. |
| `profile` | string | The profile passed or the one `--root` lies in; empty for none. |
| `unit` | object | The `sigil_save_unit`, below. |

`unit`:

| Field | Type | Meaning |
|---|---|---|
| `key` | string | The stem, or `save_id` on folder layouts. |
| `shape` | string | `none`, `single`, `multi` or `folder`. |
| `members` | array of [member](#member) | The files present. |
| `expected` | array of [member](#member) | The files the emulator should have written and hasn't. |
| `unkeyed` | array of string | Root-relative files every game shares; never bundle them. |
| `artifact` | string | The file name the unit travels under. |
| `content_hash` | string | RomM's `content_hash` of the unit. Empty unless `--hash` is given or the layout has profiles. |
| `identity_hash` | string | The hash over the saves alone, filled as `content_hash` is. |
| `alternates` | array of [alternate](#alternate) | Files other option values would take. |

#### member

| Field | Type | Meaning |
|---|---|---|
| `path` | string | Root-relative, `/` separated. |
| `entry` | string | Its name inside the unit. |
| `role` | string | `primary`, `sidecar` or `rtc`. |
| `present` | boolean | The listing held it. |
| `area` | string | `account` or `device` on a layout with profiles; `none` elsewhere. |

#### alternate

| Field | Type | Meaning |
|---|---|---|
| `path` | string | Root-relative. |
| `shared` | boolean | A file every game shares. |
| `options` | object | The option values that select it, key to value; pass them as `--option` to read it. |

### collect and restore

| Field | Type | Meaning |
|---|---|---|
| `unit` | string or null | collect: the `--unit-out` file written; null when the game has no saves or no `--unit-out` was given. restore: null. |
| `state` | string or null | The `--state-out` file written, or null. |
| `artifact` | string | collect: the file name to upload the unit under; empty from restore. |
| `shape` | string | Of the unit collect built or restore received: `none`, `single`, `multi`, `folder`. |
| `unit_size` | number | collect: the unit's length in bytes; 0 when the game has no saves, and from restore. |
| `content_hash` | string | RomM's `content_hash` of the unit collect built or restore received. |
| `identity_hash` | string | The hash over the game's saves themselves; carried saves, placement and timestamps don't move it. |
| `changed` | boolean | `identity_hash` differs from the last sync. |
| `conflict` | boolean | false; a conflict is the `conflict` error. |
| `unowned` | array of string | collect, Saturn, Sega CD and Dreamcast: saves on a shared volume no owner rule gives a game ([sync.md](sync.md#unclaimed-saves)). |
| `unowned_changed` | number | How many names at the front of `unowned` are new or rewritten since the last collect. |
| `restore_again` | boolean | collect: the saves the last restore wrote were overwritten, or it stopped with some files written; restore again instead of uploading. |
| `other_ids` | array of object | collect, card platforms: `{"id", "saves"}` for each id on the game's own card that is neither the game's nor a companion's. |
| `profiles` | array of object | Layouts with profiles: `{"id", "name"}` for every profile the emulator lists. |
| `profile` | string | The profile whose saves collect took or restore wrote. |
| `maker_profile` | string | The profile the account saves' own records name; empty when they name none or differ. |
| `alternates` | array of [alternate](#alternate) | Files other option values would take. |
| `hardcore_marker` | boolean | restore: the unit ended in Argosy's legacy hardcore marker. |

### Errors

With exit status 1 the object holds `schema`, `command` and `error`:

| Field | Type | Meaning |
|---|---|---|
| `code` | number | The `SIGIL_ERR_*` value. |
| `name` | string | Its name in lower case without the prefix: `invalid_arg`, `io`, `unknown_platform`, `unsupported_format`, `not_found`, `needs_key`, `crypto`, `oom`, `conflict`, `exists`, `no_space`, `uncollected`, `damaged`, `region`, `no_target`, `ambiguous`, `keys_incompatible`. |
| `message` | string | `sigil_strerror`'s text. |
| `problem` | string | The file, save, member, option or candidates at fault, one per line ([sync.md, Refusals](sync.md#refusals)); empty when there is none. |
| `blocks_short` | number | `no_space`: the blocks the save lacked. |
| `state` | string or null | The `--state-out` file written, or null. A restore that fails with `io` naming a file in `problem` writes it: keep it as after a restore that succeeded ([sync.md](sync.md#writing-and-removing)). |
| `profiles` | array of object | `ambiguous` on a layout with profiles: `{"id", "name"}` for each, to ask the user and pass one as `--profile`. |

A unit file that can't be opened, or an output file that can't be
written, is `io`.

## A round trip

```sh
# After the game closes: collect, upload, then keep the state.
sigil collect --rom="/roms/psx/CTR - Crash Team Racing (USA).cue" --core=pcsx_rearmed \
  --root=/saves/psx --state=ctr.state --state-out=ctr.state.new --unit-out=ctr.unit
# Upload ctr.unit under the JSON's artifact, then: mv ctr.state.new ctr.state

# Before the next launch: put the server's save back.
sigil restore --rom="/roms/psx/CTR - Crash Team Racing (USA).cue" --core=pcsx_rearmed \
  --root=/saves/psx --state=ctr.state --state-out=ctr.state \
  --unit=downloaded.srm --unit-name="CTR - Crash Team Racing (USA).srm"
```

## The key=value form

`sigil <rom>`, with no command, prints the result on one line of
`key=value` pairs, and an N64 cart's header name and MD5s on a second:

```sh
$ sigil "/path/to/Ace Combat 04 (USA).chd" --platform=ps2
platform=ps2 title_id=SLUS-20152 raw_serial=SLUS_201.52 save_id=BASLUS-20152 usage=folder-prefix source=binary experimental=0 content_type=unknown title_version=0 features=-

$ sigil "/path/to/1080 Snowboarding (Japan, USA) (En,Ja).z64"
platform=n64 title_id=NTEA raw_serial=NTEA save_id=NTEA usage=file-prefix source=binary experimental=0 content_type=unknown title_version=0 features=-
n64_header=1080 SNOWBOARDING n64_md5=FA27089C425DBAB99F19245C5C997613 n64_md5_n64=10C93DD78B695CD32B6938534ED0EDD5
```

`features` names the bits as the JSON does, comma-separated, or `-` for
none. On a failure it prints the error on stderr and exits with 1.

## Platforms and hints

Pass `--platform=auto` (the default) to sniff from the file extension.
Extensions that name a container rather than a console (`.zip`, a bare
`.iso`) still need a hint unless the contents identify the platform on
their own, as a Vita dump does. An extension two consoles share is
settled the same way. `.rvz`, `.wia` and `.wbfs` hold either a Wii or a
GameCube disc, and the header magic decides which. A `--platform` you
pass is never second-guessed: it names the console outright, and the
magic is consulted only when you name nothing. Check `source` on the
result: `binary` means the id came from file content, `filename` means
every binary path failed and a naming pattern was scanned instead. Only
the named platform's own pattern is scanned, whether `--platform` or the
extension named it. PS3 reads the PSP pattern (`[BLUS31426]`); Xbox,
Xbox 360, Dreamcast and the cartridge consoles have none, so a name gives
them no id. Every pattern is tried only when nothing names the platform.
