# C

`#include <sigil.h>`, link `libsigil` and its bundled decompression and
crypto libs ([building.md](../building.md)). Every call returns `SIGIL_OK` or a
negative `SIGIL_ERR_*`; `sigil_strerror(code)` names it. The caller sets
`struct_version` on every struct it passes. Paths are UTF-8 on every
system, Windows included ([building.md](../building.md#windows)).

## 0. Install

Each GitHub release carries an archive for Linux x86_64 and arm64, macOS
arm64 and Windows x86_64 (MSVC), holding `include/sigil.h`, the static
libraries in `static/`, the shared library in `shared/`, and the `sigil`
CLI ([building.md](../building.md#release-packages)). A static link
takes every archive in `static/`.

A CMake project can build sigil from source in its own tree instead.
Take a recursive clone of the release tag, or the release's
`sigil-<tag>-source.tar.gz`, which holds the submodules, and add it as a
subdirectory ([building.md](../building.md#embedding)):

```cmake
add_subdirectory(third_party/sigil)
target_link_libraries(app PRIVATE sigil)
```

## 1. Identify the game

Once, at import. Skip when the result is already stored.

```c
int sigil_extract_from_path(
    const char *path,             /* required. Rom file. */
    sigil_platform hint,          /* required. SIGIL_PLATFORM_PSP etc., or sigil_platform_from_slug(slug).
                                     SIGIL_PLATFORM_AUTO sniffs the extension; a bare .iso or .zip needs one. */
    const sigil_options *opts,    /* optional, NULL for defaults. */
    sigil_result *out             /* required. struct_version = SIGIL_RESULT_V5. */
);                                /* SIGIL_ERR_* when nothing identified the file. */

typedef struct {
    uint32_t struct_version;      /* SIGIL_OPTIONS_V1 */
    const sigil_support *support; /* optional. Switch key material, below. */
    uint32_t flags;               /* optional. SIGIL_FLAG_FILENAME_FALLBACK (on when opts is NULL): scan the
                                     file name when the binary gives nothing, source reports which happened.
                                     SIGIL_FLAG_3DS_ALLOW_HOMEBREW. */
} sigil_options;

typedef struct {
    uint32_t struct_version;              /* SIGIL_SUPPORT_V1 */
    const uint8_t *switch_header_key;     /* optional. 32 bytes. Wins over both below. */
    const char *switch_prod_keys_path;    /* optional. prod.keys file. */
    const char *switch_prod_keys_text;    /* optional. prod.keys contents. Wins over the path. */
    size_t switch_prod_keys_text_len;
} sigil_support;
```

A Switch XCI or NSP needs keys unless it carries a ticket: without them
extract gives the game its tickets name, or `SIGIL_ERR_NEEDS_KEY` when they
name none, and with keys that don't open the content (a key file
older than the dump's key generation, or a wrong header key)
`SIGIL_ERR_KEYS_INCOMPATIBLE`.

```c
typedef struct {
    uint32_t struct_version;
    char title_id[32];            /* "" on gb, gbc, gba, snes. A Switch update or DLC gives its game's id. */
    char raw_serial[32];          /* As found in the binary; a Switch update's or DLC's own id. */
    char save_id[32];             /* On-disk name the emulator keys the save by. "" on gb, gbc, gba, snes. */
    sigil_platform platform;      /* sigil_platform_to_slug() for the slug. */
    sigil_source source;          /* SIGIL_SOURCE_BINARY, SIGIL_SOURCE_FILENAME, SIGIL_SOURCE_ID. */
    sigil_usage usage;            /* SIGIL_USAGE_FOLDER_EXACT, _FOLDER_PREFIX, _FILE_EXACT, _FILE_PREFIX,
                                     _FOLDER_SPLIT. identification.md, "usage", says how to apply save_id for each. */
    int experimental;
    int switch_content_type;      /* SIGIL_SWITCH_CONTENT_UNKNOWN, _APPLICATION, _PATCH, _ADDON. */
    uint32_t title_version;       /* Switch only. */
    uint32_t features;            /* Bit set. SIGIL_FEATURE_RTC: cart has a clock. SIGIL_FEATURE_MBC2: MBC2 RAM. SIGIL_FEATURE_GBA_*: a GBA cart's save chip. SIGIL_FEATURE_SAVES_DECLARED, _ACCOUNT_SAVE, _DEVICE_SAVE: a Switch game's saves. */
    char n64_header[24];          /* N64 only. The cart's name; "" when not plain ASCII. */
    char n64_md5[33];             /* N64 only. The ROM's MD5 in .z64 byte order, uppercase. */
    char n64_md5_n64[33];         /* N64 only. The same in .n64 byte order, as Project64 hashes it. */
    char n64_sha256[65];          /* N64 only (V5). The ROM's SHA-256 in .z64 byte order, uppercase. */
    char n64_gopher64_name[24];   /* N64 only (V5). The name Gopher64 puts before that hash. */
    char xbox_signature_key[33];  /* Xbox only (V5). The disc's key for the game's saves, in hex. */
    char header_title[129];       /* Dreamcast, Saturn, Sega CD (V6). The game's name in the disc header. */
    uint32_t genesis_ram_type;    /* Genesis (V7). The header's backup RAM type, bytes 0x1B2-0x1B3. */
    uint32_t genesis_ram_start;   /* Genesis (V7). The backup RAM's first address. */
    uint32_t genesis_ram_end;     /* Genesis (V7). The backup RAM's last address. */
    uint32_t disc_number;         /* V7. Which disc of its set, from 1, as the disc's header says; 0 if not. */
    uint32_t disc_count;          /* V7. How many discs the set has, as the header says; 0 if not. */
} sigil_result;
```

For an N64 ROM, extract reads the whole file to fill the two MD5s; the
standalone N64 emulators name saves from them.

An `.m3u` of a disc platform gives its first disc's result. Every disc's
id goes in `game_ids` at sync time
([playlists](../identification.md#playlists)):

```c
int sigil_extract_discs(
    const char *path,             /* required. An .m3u, or any rom sigil_extract_from_path takes. */
    sigil_platform hint,          /* as for sigil_extract_from_path. */
    const sigil_options *opts,    /* as for sigil_extract_from_path. */
    sigil_result **out,           /* required. One per disc, in the playlist's order; free with
                                     sigil_discs_free. A later disc that can't be read has platform
                                     SIGIL_PLATFORM_AUTO and every id empty. */
    size_t *count);               /* required. */
/* The first disc's error from sigil_extract_from_path, with *out NULL. */
```

Store `title_id`, `save_id`, `raw_serial`, the platform slug, `features`,
for N64 the `n64_*` fields, for Xbox `xbox_signature_key`, and for Dreamcast, Saturn and Sega CD
`header_title` ([shared product numbers](../identification.md#shared-product-numbers)), and for Genesis the
`genesis_ram_*` fields Pizza Boy SC's saves need ([genesis](../platforms/genesis.md#pizza-boy-sc)). Rebuild the result from them
later, or build one for a platform sigil cannot extract (Nintendo DS
returns `SIGIL_ERR_UNKNOWN_PLATFORM`), by filling a zeroed result:

```c
sigil_result game = { .struct_version = SIGIL_RESULT_V5, .features = stored_features };
strncpy(game.title_id, stored_title_id, sizeof(game.title_id) - 1);       /* or leave "" */
strncpy(game.save_id, stored_save_id, sizeof(game.save_id) - 1);          /* or leave "" */
strncpy(game.raw_serial, stored_raw_serial, sizeof(game.raw_serial) - 1); /* pcsx_rearmed's serial cards */
strncpy(game.n64_md5, stored_n64_md5, sizeof(game.n64_md5) - 1);          /* and the other n64_* fields */
```

When the file can't be read but the game's serial is known (RomM's
`title_id`), build the result from the serial; `source` is
`SIGIL_SOURCE_ID`. See [identification.md](../identification.md#known-ids)
for the forms it reads:

```c
int sigil_result_from_id(
    sigil_platform platform,      /* required. Not SIGIL_PLATFORM_AUTO (SIGIL_ERR_UNKNOWN_PLATFORM). */
    const char *id,               /* required. The whole serial: "SLUS-20152", "ULUS10064", a 16-hex title id;
                                     for Saturn and Sega CD the stored title_id, as written. */
    sigil_result *out             /* required. */
);                                /* SIGIL_ERR_NOT_FOUND when the platform's pattern doesn't read all of it. */
```

## 2. Locate the saves

At sync time. No save is read.

```c
int sigil_save_resolve(
    const sigil_save_request *req,   /* required. */
    sigil_save_unit **out            /* required. Free with sigil_save_unit_free(). */
);                                   /* Hashes empty unless req->open is set. */

typedef struct {
    uint32_t struct_version;              /* SIGIL_SAVE_REQUEST_V1 */
    const char *layout;                   /* required. Layout id of the emulator running the game; see
                                             below. */
    const char *platform;                 /* optional. Slug from identification.md, or nds, fds.
                                             Rows limited to one platform match only when it is given. */
    const char *content_path;             /* required. The path you handed the emulator, verbatim: rom,
                                             .m3u, .cue, .chd, or archive.zip#member.ext when a member was
                                             loaded. Only the file name part is used. */
    const sigil_result *result;           /* optional. Step 1, for the ids and features. */
    uint32_t features;                    /* optional. Stored features when result is NULL. */
    const sigil_save_option *options;     /* optional. Core option key to value, the strings the core defines
                                             and RetroArch writes to <core>.opt, never display labels:
                                             {"genesis_plus_gx_system_bram", "per game"}. Pass all of them;
                                             only the keys the row names are read. */
    size_t option_count;
    const char *const *listing;           /* required. Every file directly in the save root plus every file
                                             under sigil_save_layout_subdirs(layout), twelve levels deep, as
                                             root-relative / paths. The root: the directory the emulator
                                             writes this game's save into; RetroArch: savefile_directory,
                                             plus the core-named subfolder when sort_savefiles_enable is on.
                                             Layouts with profiles: the emulator's base folder, see below. */
    size_t listing_count;
    sigil_save_open_fn open;              /* optional. Set with open_ctx to hash in this call (step 3). Layouts
                                             with profiles read the emulator's profile list through it. */
    void *open_ctx;
    const char *root_path;                /* optional. The root's own path, / or \ separated. Layouts with
                                             profiles read from it where the root sits. */
    const char *profile;                  /* optional. Layouts with profiles: the profile whose saves to take,
                                             by sigil_save_profile.id. */
    const char *n64_goodname;             /* optional. mupen64plus_standalone: the ROM's goodname as
                                             mupen64plus-core holds it; restore then names the game's first
                                             save. save-units.md, {m64p_save_name}. */
} sigil_save_request;
```

```c
typedef struct {
    uint32_t struct_version;
    char key[256];                        /* Stem, or save_id for folder layouts. */
    int shape;                            /* SIGIL_SAVE_SHAPE_SINGLE, _MULTI, _FOLDER. _NONE when nothing
                                             is there. */
    sigil_save_member *members;           /* Files present. */
    size_t member_count;
    sigil_save_member *expected;          /* Files the core should have written but has not: every applicable
                                             primary, plus the rtc file when the cart has a clock. */
    size_t expected_count;
    char (*unkeyed)[512];                 /* Root files shared by every game. Never bundle them. */
    size_t unkeyed_count;
    char artifact[256];                   /* File name the upload travels under. */
    char content_hash[33];                /* "" until step 3. */
    char identity_hash[33];               /* "" until step 3. */
    sigil_save_alternate *alternates;     /* Listed files other option values would take. */
    size_t alternate_count;
} sigil_save_unit;

typedef struct {
    char path[512];                       /* Root-relative. */
    int shared;                           /* 1 for a file every game shares. */
    sigil_save_option options[2];         /* The values that take it; send them to read it. */
    size_t option_count;
} sigil_save_alternate;

typedef struct {
    char path[512];      /* Root-relative. */
    char entry[256];     /* Archive entry name. */
    int role;            /* SIGIL_SAVE_ROLE_PRIMARY, _SIDECAR, _RTC. */
    int present;
    int area;            /* SIGIL_SAVE_AREA_ACCOUNT or _DEVICE on layouts with profiles, _NONE elsewhere. */
} sigil_save_member;
```

`layout` names the emulator, because each keeps its saves differently.
For a libretro core, pass the core's name without `_libretro`
(`genesis_plus_gx`, `mednafen_psx_hw`). For a standalone emulator, pass
its layout id (`dolphin_standalone`, `pcsx2_standalone`, `eden`).
[platforms/](../platforms/README.md#layouts) lists every id with its
emulator. An id with no row gets the libretro default (`<stem>.srm`, plus
`<stem>.rtc` when the cart has a clock), which fits an unlisted libretro
core but names nothing an unlisted standalone emulator writes.

If `alternate_count` is not 0, the root holds this game's saves under
other option values, such as Beetle Saturn's `.bkr` from a build older
than its save-method option. Ask the user, or call again with each
alternate's `options`; sigil never picks one itself.

`sigil_save_folder_open` builds the listing from a folder on disk
([Upload and restore](#upload-and-restore)). A listing you build yourself
has to recurse into folders as well as files, twelve levels below each of
`sigil_save_layout_subdirs`, as the save folder does. Sigil tells a PCSX2 folder card from a file card by its contents:
`memcards/Mcd001.ps2` is a folder card when the listing holds paths below
it (`memcards/Mcd001.ps2/_pcsx2_superblock`), and a file card when it is
listed alone.

### Layouts with profiles

The Switch, Wii U, PS Vita and PS3 emulators keep a game's saves in folders
per user profile, and the Switch and Wii U also keep device saves every
profile shares. The PSP and 3DS emulators keep save folders the same way
with no profiles, so everything below applies to them except picking a
profile. [platforms/](../platforms/README.md#layouts) lists the layout ids
and [save-units.md](../save-units.md#profiles) the folders. The root is the emulator's base folder, the one holding
`nand/`, `bis/`, `mlc01/`, `ux0/`, `dev_hdd0/`, `PSP/` or `sdmc/`; a root above it works when the
listing reaches below, and a root inside it works when `root_path` says
where it is. `sigil_save_base` turns any path into the base and the
profile the path lies in, so a caller can list the base instead:

```c
int sigil_save_base(
    const char *layout,           /* required. */
    const char *path,             /* required. Any path around the emulator's folders. */
    char *base, size_t base_cap,  /* required. path cut above the top folder, or path itself. */
    char *profile, size_t profile_cap   /* required. The profile folder path lies in, or "". */
);                                /* SIGIL_ERR_INVALID_ARG when a buffer is too small. */

const char *sigil_save_layout_top(const char *layout);   /* "nand", "bis", "mlc01", "ux0", "dev_hdd0", "home", "PSP", "sdmc", ... or NULL. */
```

```c
int sigil_save_profiles(
    const sigil_save_request *req,  /* required. layout, listing, root_path, and open for the yuzu forks;
                                       the game fields are not read. */
    sigil_save_profile **out,       /* required. Free with sigil_save_profiles_free. NULL when none. */
    size_t *count                   /* required. */
);                                  /* SIGIL_ERR_UNSUPPORTED_FORMAT on a layout without profiles. */
```

The profile is the request's, else the one the root lies in, else the only
one the emulator lists. Resolve returns `SIGIL_ERR_AMBIGUOUS` when two or
more are listed, none is picked and one holds the game's saves. If you
don't know which profile the user plays as, list them with
`sigil_save_profiles`, ask the user, and pass the answer as `profile`;
keep it per user so the question comes once. Without
`open`, a yuzu fork's list can't be read, so pass `profile` or a root inside
the profile's folder.

## 3. Hash the saves

When you need to compare with the server.

```c
int sigil_save_hash(
    sigil_save_unit *unit,        /* required. Step 2. Filled in place. */
    sigil_save_open_fn open,      /* required. Returns a sigil_io for one root-relative path, or NULL.
                                     sigil closes what it opens. */
    void *open_ctx                /* Passed to open. */
);                                /* SIGIL_ERR_IO when a member cannot be opened. */

typedef sigil_io *(*sigil_save_open_fn)(void *ctx, const char *relative_path);

/* The save folder's open, for saves on disk: */
sigil_save_request save = { .struct_version = SIGIL_SAVE_REQUEST_V1, .layout = layout };
sigil_save_folder *folder = NULL;
if (sigil_save_folder_open(root, &save, &folder) == SIGIL_OK) {
    sigil_save_hash(unit, save.open, save.open_ctx);
    sigil_save_folder_free(folder);
}
```

```c
unit->content_hash    /* What RomM stores for the artifact and compares against. */
unit->identity_hash   /* The same over the saves alone, leaving out the clock file. */
```

Compare `content_hash` with RomM's. `identity_hash` is sigil's own: RomM
never sees it, and sync's `changed` is already built on it, so a clock
that ticked doesn't read as a new save. Most clients never read it.

## Upload and restore

`sigil_collect` and `sigil_restore` (see [Sync](#sync)) build and unpack
the artifact for you. One round trip, with `romm_*`, `stored_state`,
`store_state` and `ask_user` standing for your own server client,
storage and UI:

```c
/* Lists root and fills the callbacks. The listing is root as it is now, so open one folder per call. */
static int open_root(const char *root, sigil_sync_request *req, sigil_save_folder **folder) {
    req->save.listing = NULL;         /* the folder fills both; a freed folder's pointers dangle */
    req->save.root_path = NULL;
    return sigil_sync_folder_open(root, req, folder);
}

sigil_sync_request req = { .struct_version = SIGIL_SYNC_REQUEST_V5 };
req.save = save_request;              /* as for sigil_save_resolve */
sigil_save_folder *folder = NULL;

/* After the game closes: collect, upload what changed, then keep the state. */
if (open_root(root, &req, &folder) != SIGIL_OK) return;
req.state = stored_state(game, &req.state_len);
sigil_sync_result *r = NULL;
if (sigil_collect(&req, &r) == SIGIL_OK && r->changed && r->data) {
    if (romm_upload(game, r->artifact, r->data, r->len, r->content_hash) == 0) {
        store_state(game, r->state, r->state_len);       /* only once the upload succeeded */
    }
}
sigil_sync_result_free(r);
sigil_save_folder_free(folder);

/* Before the next launch: put the server's save back. */
size_t unit_len = 0;
uint8_t *unit = romm_download(game, &unit_len);
if (open_root(root, &req, &folder) != SIGIL_OK) return;
req.state = stored_state(game, &req.state_len);
r = NULL;
int rc = sigil_restore(&req, unit, unit_len, &r);
if (rc == SIGIL_ERR_CONFLICT) {
    /* The saves on disk changed since the last sync. Ask the user, then: */
    req.overwrite_local = 1;
} else if (rc == SIGIL_ERR_UNCOLLECTED) {
    /* The shared volume r->problem names changed since the last collect or restore: collect for the game
     * that ran last, upload, then restore again. */
} else if (rc == SIGIL_ERR_AMBIGUOUS) {
    /* More than one profile could take the saves. Ask which is theirs: */
    req.save.profile = ask_user(r->profiles, r->profile_count);   /* returns a copy of the id */
}
if (rc == SIGIL_ERR_CONFLICT || rc == SIGIL_ERR_AMBIGUOUS) {
    sigil_sync_result_free(r);
    r = NULL;
    sigil_save_folder_free(folder);
    if (open_root(root, &req, &folder) != SIGIL_OK) return;
    rc = sigil_restore(&req, unit, unit_len, &r);
}
if (rc == SIGIL_OK) store_state(game, r->state, r->state_len);
sigil_sync_result_free(r);
sigil_save_folder_free(folder);
```

Upload `data` under the name `artifact`; RomM computes the same
`content_hash`. Pass back the `state` the last call returned every time,
so sigil can tell a local change from its own last restore.

The save folder is the default for saves in a folder on a local file
system: it lists the root, reads, writes each file through a temporary
file renamed over it, and refuses paths and links that leave the root
([sync.md, Save folders](../sync.md#save-folders)). Open it once per
call that lists, since the listing is taken when it opens.
`sigil_save_folder_open` does the same for a `sigil_save_request` alone,
for `sigil_save_resolve`, `sigil_save_hash` and `sigil_save_profiles`.
Write your own `open`, `write`, `remove`, `rename`, `make_dir`, `write_at`
and `write_from` only when the saves sit somewhere no path reaches.

```c
int sigil_sync_folder_open(
    const char *root,             /* required. The save root, UTF-8, / or \ separated. It need not exist. */
    sigil_sync_request *req,      /* required. Fills save.listing when it is NULL, save.open, save.open_ctx,
                                     save.root_path when it is NULL, write, write_at, write_from, remove,
                                     rename, make_dir and write_ctx. Clear write_at to have restore write whole files.
                                     Deletes the .sigil-<...>.tmp files a killed write left as it lists. */
    sigil_save_folder **out       /* required. Free with sigil_save_folder_free once the call is done. */
);                                /* SIGIL_ERR_IO when root is a file or can't be listed. */
int sigil_save_folder_open(const char *root, sigil_save_request *req, sigil_save_folder **out);
void sigil_save_folder_free(sigil_save_folder *folder);
```

### Without collect and restore

`sigil_save_resolve` doesn't build an upload. It gives you `members`, the
files that make up the game's save, and you package them yourself:

1. Upload by `shape`. `SIGIL_SAVE_SHAPE_SINGLE`: send the one member's
   file as it is. `SIGIL_SAVE_SHAPE_MULTI`: zip the members yourself,
   each stored at the zip's root under its `entry`.
   `SIGIL_SAVE_SHAPE_FOLDER`: zip the `key` folder so entries read
   `<key>/<file>`. Name the upload `artifact`.
2. Compare with RomM by the `content_hash` from step 3; it matches what
   RomM computes for that upload.
3. To restore, unpack the artifact yourself. Single: write it to the
   member's `path`. Multi: write each zip entry to the `path` of the
   member with that `entry`. Folder: unzip into the key folder's parent.
   When the emulator hasn't created a primary yet, `expected` gives its
   `path`.

This path writes whole files. That is safe for a file that holds one
game's save, such as a cartridge or DS save, but it can't
merge a game's saves into a shared memory card or a profile folder the way
`sigil_restore` does. For a one-game file, `sigil_collect` adds only a
conversion, and only where emulators store the same save differently
([the rule](../sync.md#the-rule)). Use `sigil_collect` and `sigil_restore`
wherever they cover the system. Hash rules:
[save-units.md](../save-units.md#hash).

## Sync

`sigil_collect` gathers one game's saves into the unit that travels to RomM;
`sigil_restore` puts a unit back and reads it back. [sync.md](../sync.md) has
the rules every system shares (whose saves, restoring into a volume,
damaged files, companions, refusals); each system's page under
[platforms/](../platforms/README.md) has what its unit holds.

```c
typedef struct {
    uint32_t struct_version;          /* SIGIL_SYNC_REQUEST_V5; sync calls refuse any other. */
    sigil_save_request save;          /* As for sigil_save_resolve. save.open is required. */
    const char *const *game_ids;      /* Every id the game's saves may carry: all discs of a set,
                                         which sigil_extract_discs reads from the playlist. */
    size_t game_id_count;
    const uint8_t *state;             /* The blob the last call returned for this platform and emulator. */
    size_t state_len;
    int overwrite_local;              /* restore: the user chose to replace saves that changed locally. */
    sigil_save_write_fn write;        /* restore: writes one file of the save root, returns 0 on success.
                                         write and remove only ever get relative paths with no ".."
                                         segment; sigil fails the restore with SIGIL_ERR_IO before
                                         passing any other. */
    void *write_ctx;
    const char *const *claimed;       /* Saturn, Sega CD, Dreamcast: names from `unowned` the user gave
                                         this game. Xbox: files from `problem` with SIGIL_ERR_CRYPTO the
                                         user said to copy as they are. */
    size_t claimed_count;
    sigil_save_remove_fn remove;      /* restore: removes one file of the save root (called with write_ctx).
                                         Dolphin's GCI folder and PCSX2 folder cards need it to drop a
                                         save the unit lacks; restore refuses with SIGIL_ERR_INVALID_ARG,
                                         writing nothing, when it must remove a file and this is NULL.
                                         A path ending in '/' is a directory sigil emptied (a dropped
                                         PCSX2 save folder, which PCSX2 would still show): remove it. */
    const sigil_sync_companion *companions;   /* collect: games whose saves this game reads; their saves on a
                                                 card travel in the game's unit. */
    size_t companion_count;
    int repair;                       /* Rebuild the damaged structures SIGIL_ERR_DAMAGED named instead of
                                         refusing. */
    sigil_save_write_at_fn write_at;  /* restore, optional: writes part of one file
                                         of the save root that is there at a byte offset (called with
                                         write_ctx), growing it when the range ends past its end, and returns
                                         once the bytes are stored. An Xbox drive image then gets only the
                                         parts that change, in place, instead of going to `write` whole; see
                                         docs/sync.md, "Writing and removing", for what a stop leaves. */
    sigil_save_write_from_fn write_from; /* restore, optional: writes one file of
                                         the save root whole from a stream, under write's contract; a unit
                                         member never has to sit in memory. docs/sync.md, "Large saves". */
    const char *unit_name;            /* restore, optional: the file name the unit
                                         was stored under, as RomM reports it. A hint: it places a lone N64
                                         pak or a raw volume off the main device, and picks N64 SRAM's and
                                         flash's byte order; the unit's bytes decide its kind. docs/sync.md,
                                         "The unit's stored name". */
    sigil_save_rename_fn rename;      /* restore, optional: moves one file of the save root over another in
                                         the same folder in one step (called with write_ctx). With it a
                                         restore writes every file to a temporary file first and renames
                                         them only once all are written and read back, so a failure changes
                                         none. docs/sync.md, "Writing and removing". */
    sigil_save_make_dir_fn make_dir;  /* restore, optional: makes a folder of the save root and those above
                                         it, 0 also when it is there (called with write_ctx). Some saves
                                         need their empty folders; NULL leaves them out. docs/sync.md,
                                         "Writing and removing". */
} sigil_sync_request;

typedef struct {
    const char *const *game_ids;      /* The companion's ids, as for the game's own game_ids. */
    size_t game_id_count;
} sigil_sync_companion;

int sigil_collect(const sigil_sync_request *req, sigil_sync_result **out);
int sigil_restore(const sigil_sync_request *req, const uint8_t *unit, size_t unit_len,
                  sigil_sync_result **out);
/* The same calls for a unit too large to hold: collect_to writes the unit through a sink (NULL for
 * hashes only), restore_from reads it from a sigil_io. docs/sync.md, "Large saves". */
int sigil_collect_to(const sigil_sync_request *req, const sigil_unit_sink *sink, sigil_sync_result **out);
int sigil_restore_from(const sigil_sync_request *req, const sigil_io *unit, sigil_sync_result **out);
void sigil_sync_result_free(sigil_sync_result *result);

typedef struct {
    uint32_t struct_version;          /* SIGIL_SYNC_RESULT_V4 */
    char artifact[256];               /* collect: file name the unit travels under; "" from restore. */
    int shape;                        /* Of the unit collect built, or restore received. */
    uint8_t *data;                    /* collect: the unit. NULL when the game has no saves. */
    size_t len;
    char content_hash[33];            /* RomM content_hash of the unit collect built, or restore received. */
    char identity_hash[33];           /* Over the game's saves themselves; placement, timestamps and
                                         carried saves don't move it. */
    int changed;                      /* identity_hash differs from the last sync. */
    int conflict;                     /* restore wrote nothing because local saves changed; set exactly
                                         when it returns SIGIL_ERR_CONFLICT. The bindings raise the
                                         error and carry no such field. */
    uint8_t *state;                   /* Store it once every upload succeeded; pass it back next time. */
    size_t state_len;
    char (*unowned)[64];              /* collect, Saturn, Sega CD and Dreamcast: the saves on a shared volume
                                         no owner rule gives a game. They stay on the volume. */
    size_t unowned_count;
    size_t unowned_changed;           /* How many names at the front of unowned are new or rewritten
                                         since the last collect (further down the struct). */
    int restore_again;                /* collect: the saves the last restore wrote were overwritten, or it
                                         stopped with some files written. Restore again instead of
                                         uploading. */
    char problem[512];                /* The save or file at fault; see the refusals below. */
    uint32_t blocks_short;            /* SIGIL_ERR_NO_SPACE: the blocks the save lacked; 0 when there were
                                         enough free blocks but no directory slot, or other saves hold
                                         the blocks a Dreamcast game file must start at. */
    sigil_save_profile *profiles;     /* Layouts with profiles: every profile the emulator lists. */
    size_t profile_count;
    char profile[64];                 /* The profile whose saves collect took or restore wrote. */
    sigil_save_alternate *alternates; /* Listed files other option values would take, as on the unit. */
    size_t alternate_count;
    int hardcore_marker;              /* restore: the unit ended in Argosy's legacy hardcore marker. */
    char maker_profile[64];           /* The profile the account
                                         saves' own records name as the one they were made under (a
                                         Xenia Canary save's header); "" when they name none or differ.
                                         Collect reads the saves, restore the unit. */
    uint64_t unit_size;               /* collect: the unit's length, also when it went to a sink;
                                         hash-only, its length with every file stored. */
    sigil_sync_other_id *other_ids;   /* collect, card platforms: ids on the game's own card that are neither
                                         the game's nor a companion's, sorted. */
    size_t other_id_count;
} sigil_sync_result;

typedef struct {
    char id[16];                      /* As the card's saves carry it: SLUS-00453, 47465A45. */
    size_t saves;                     /* The saves on the card that carry it. */
} sigil_sync_other_id;

typedef struct {
    char id[64];                      /* As its save folder is named: Switch 125D2DBAEBDEB11000296E1E1ECBF401,
                                         Wii U 80000001, Vita3K 00, RPCS3 00000001. */
    char name[64];                    /* The nickname, UTF-8; "" when the emulator keeps none. */
} sigil_save_profile;
```

Restore refuses, writing nothing, with the codes in
[sync.md, Refusals](../sync.md#refusals), which also says what `problem`
names for each. Collect refuses with `SIGIL_ERR_DAMAGED`,
`SIGIL_ERR_AMBIGUOUS`, `SIGIL_ERR_CRYPTO`, `SIGIL_ERR_NEEDS_KEY`,
`SIGIL_ERR_IO` and `SIGIL_ERR_INVALID_ARG` naming an
option in the same way. With each of these the call still sets `*out`;
free it as usual.

## Memory cards

List the saves on a memory card or backup RAM volume: PS1 cards (the raw
card as `.mcr`, `.mcd` or `.srm`, DexDrive `.gme`, PSP or Vita `.vmp`),
PS2 `.ps2` file cards, GameCube raw cards, Dreamcast VMUs, and Saturn and
Sega CD backup RAM. Sync doesn't need it; it's for showing the user
what a card holds.

```c
int sigil_card_list(
    const sigil_io *io,             /* required. The card file. Its format is detected from the content. */
    sigil_card_listing **out        /* required. Free with sigil_card_listing_free. */
);                                  /* SIGIL_ERR_UNSUPPORTED_FORMAT when the stream is not a card sigil reads. */

typedef struct {
    uint32_t struct_version;
    int format;                     /* SIGIL_CARD_FORMAT_PS1_RAW, _PS1_GME, _PS1_VMP, _PS2, _GAMECUBE_RAW,
                                       _DREAMCAST_VMU, _SATURN_BACKUP, _SEGACD_BRAM. */
    uint32_t total_blocks;
    uint32_t free_blocks;           /* Blocks a new save can use. */
    uint32_t free_slots;            /* Directory slots a new save can use. */
    uint32_t corrupt_count;         /* Saves left out because their block chain is broken. */
    sigil_card_entry *entries;      /* Live saves, in directory order. */
    size_t entry_count;
    sigil_card_entry *corrupt_entries;  /* The left-out saves the card still names; blocks is 0. */
    size_t corrupt_entry_count;
} sigil_card_listing;

typedef struct {
    char name[64];                  /* As stored on the card, e.g. "BASLUSP01041USCHRO00". */
    char owner_id[16];              /* The game id the save carries, as disc identification reports it:
                                       PS1 and PS2 "SLUS-01041", GameCube "47465A45". "" when the
                                       format has none. */
    uint32_t blocks;                /* In the card's own block size. */
    uint32_t first_block;
} sigil_card_entry;
```

### Repairing a damaged card

When collect returns `SIGIL_ERR_DAMAGED` for a card holding a corrupt
save, pass the file `problem` names to `sigil_card_repair`. It fixes what
the card's own records prove and reports the rest; it writes nothing. If
the user agrees, keep the original, write `data` back, and collect again.
What each format repairs is in [sync](../sync.md#damaged-files).

```c
int sigil_card_repair(
    const sigil_io *io,             /* required. The card file. */
    sigil_card_repair_report **out  /* required. Free with sigil_card_repair_report_free. */
);                                  /* SIGIL_OK whenever the card reads, the report empty for a whole card;
                                       the errors sigil_card_list gives otherwise. */

typedef struct {
    uint32_t struct_version;        /* SIGIL_CARD_REPAIR_V1 */
    int format;                     /* As sigil_card_listing has it. */
    uint8_t *data;                  /* The whole card with every repair applied, in the form it was read;
                                       NULL when nothing was repaired. */
    size_t len;
    sigil_card_repair_entry *entries;  /* Everything damaged, repaired or not. */
    size_t entry_count;
} sigil_card_repair_report;

typedef struct {
    char name[64];                  /* The save, as corrupt_entries names it; "" for the card's own
                                       structures. */
    char owner_id[16];
    uint32_t first_block;
    int damage;                     /* SIGIL_CARD_DAMAGE_CHAIN_UNWRITTEN, _COPY_DAMAGED (repairable), or
                                       _CHAIN, _CHAIN_BROKEN, _SIZE_MISMATCH, _BLOCKS_SHARED,
                                       _BLOCKS_IN_USE, _CHECKSUM_MISMATCH, _UNVERIFIABLE. */
    int repaired;                   /* 1 when data holds the fix, 0 when it can't be recovered. */
} sigil_card_repair_entry;
```

## Helpers

```c
const char *sigil_content_stem(const char *content_path, char *out, size_t cap);   /* Stem the save is named after. */
size_t sigil_save_layout_subdirs(const char *layout, const char **out, size_t cap); /* Subfolders the core writes into. */
int sigil_layouts(const char *platform, sigil_layout_info **out, size_t *count);   /* Layout rows, their options and
                                                                                     region option; NULL for all. */
void sigil_layouts_free(sigil_layout_info *layouts);
sigil_platform sigil_platform_from_slug(const char *slug);   /* SIGIL_PLATFORM_AUTO when unknown. */
const char *sigil_platform_to_slug(sigil_platform p);
int sigil_load_header_key_from_prod_keys(const char *path, uint8_t out[32]);
int sigil_extract_from_io(const sigil_io *io, const char *filename_hint, sigil_platform hint,
                          const sigil_options *opts, sigil_result *out);   /* Step 1 over your own stream. */
sigil_io *sigil_io_open_file(const char *path);   /* Also _chd, _cso, _raw_cd, _zip, _zip_member, _zar. */
void sigil_io_close(sigil_io *io);
const char *sigil_strerror(int code);
const char *sigil_version(void);
```
