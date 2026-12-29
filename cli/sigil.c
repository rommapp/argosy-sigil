// SPDX-License-Identifier: MPL-2.0
/* sigil(1): identify a rom, and resolve, collect and restore a game's saves
 * in a save folder. docs/cli.md documents every command and JSON field. */
#include "sigil.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>

/* The arguments in UTF-8, as sigil takes paths; Windows hands main() the
 * ANSI code page, which can't spell most non-Latin file names. */
static char **utf8_argv(int *argc) {
    wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), argc);
    if (!wargv) return NULL;
    char **argv = (char **)calloc((size_t)*argc + 1, sizeof(char *));
    for (int i = 0; argv && i < *argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        argv[i] = n > 0 ? (char *)malloc((size_t)n) : NULL;
        if (!argv[i] || !WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], n, NULL, NULL)) {
            argv = NULL;
        }
    }
    LocalFree(wargv);
    return argv;
}
#endif

/* The version of the JSON the commands print; it changes when a field is
 * removed or changes meaning. */
#define CLI_SCHEMA 1

#define MAX_REPEATS 64

static const char *usage_to_str(sigil_usage u) {
    switch (u) {
    case SIGIL_USAGE_FOLDER_EXACT:  return "folder-exact";
    case SIGIL_USAGE_FOLDER_PREFIX: return "folder-prefix";
    case SIGIL_USAGE_FILE_EXACT:    return "file-exact";
    case SIGIL_USAGE_FILE_PREFIX:   return "file-prefix";
    case SIGIL_USAGE_FOLDER_SPLIT:  return "folder-split";
    default:                         return "?";
    }
}

static const char *source_to_str(sigil_source s) {
    switch (s) {
    case SIGIL_SOURCE_BINARY:   return "binary";
    case SIGIL_SOURCE_FILENAME: return "filename";
    case SIGIL_SOURCE_ID:       return "id";
    default:                    return "?";
    }
}

static const char *content_type_to_str(int t) {
    switch (t) {
    case SIGIL_SWITCH_CONTENT_APPLICATION: return "application";
    case SIGIL_SWITCH_CONTENT_PATCH:       return "patch";
    case SIGIL_SWITCH_CONTENT_ADDON:       return "addon";
    default:                                return "unknown";
    }
}

static const char *shape_to_str(int s) {
    switch (s) {
    case SIGIL_SAVE_SHAPE_SINGLE: return "single";
    case SIGIL_SAVE_SHAPE_MULTI:  return "multi";
    case SIGIL_SAVE_SHAPE_FOLDER: return "folder";
    default:                      return "none";
    }
}

static const char *role_to_str(int r) {
    switch (r) {
    case SIGIL_SAVE_ROLE_SIDECAR: return "sidecar";
    case SIGIL_SAVE_ROLE_RTC:     return "rtc";
    default:                      return "primary";
    }
}

static const char *area_to_str(int a) {
    switch (a) {
    case SIGIL_SAVE_AREA_ACCOUNT: return "account";
    case SIGIL_SAVE_AREA_DEVICE:  return "device";
    default:                      return "none";
    }
}

static const char *error_name(int code) {
    switch (code) {
    case SIGIL_ERR_INVALID_ARG:        return "invalid_arg";
    case SIGIL_ERR_IO:                 return "io";
    case SIGIL_ERR_UNKNOWN_PLATFORM:   return "unknown_platform";
    case SIGIL_ERR_UNSUPPORTED_FORMAT: return "unsupported_format";
    case SIGIL_ERR_NOT_FOUND:          return "not_found";
    case SIGIL_ERR_NEEDS_KEY:          return "needs_key";
    case SIGIL_ERR_CRYPTO:             return "crypto";
    case SIGIL_ERR_OOM:                return "oom";
    case SIGIL_ERR_CONFLICT:           return "conflict";
    case SIGIL_ERR_EXISTS:             return "exists";
    case SIGIL_ERR_NO_SPACE:           return "no_space";
    case SIGIL_ERR_UNCOLLECTED:        return "uncollected";
    case SIGIL_ERR_DAMAGED:            return "damaged";
    case SIGIL_ERR_REGION:             return "region";
    case SIGIL_ERR_NO_TARGET:          return "no_target";
    case SIGIL_ERR_AMBIGUOUS:          return "ambiguous";
    case SIGIL_ERR_KEYS_INCOMPATIBLE:  return "keys_incompatible";
    default:                           return "unknown";
    }
}

static const struct { uint32_t bit; const char *name; } FEATURE_NAMES[] = {
    { SIGIL_FEATURE_RTC, "rtc" },
    { SIGIL_FEATURE_MBC2, "mbc2" },
    { SIGIL_FEATURE_GBA_SRAM, "gba-sram" },
    { SIGIL_FEATURE_GBA_FLASH, "gba-flash" },
    { SIGIL_FEATURE_GBA_FLASH1M, "gba-flash1m" },
    { SIGIL_FEATURE_GBA_EEPROM, "gba-eeprom" },
    { SIGIL_FEATURE_GB_SCRATCH_GEN1, "gb-scratch-gen1" },
    { SIGIL_FEATURE_GB_SCRATCH_GOLD_SILVER, "gb-scratch-gold-silver" },
    { SIGIL_FEATURE_GB_SCRATCH_CRYSTAL, "gb-scratch-crystal" },
    { SIGIL_FEATURE_SAVES_DECLARED, "saves-declared" },
    { SIGIL_FEATURE_ACCOUNT_SAVE, "account-save" },
    { SIGIL_FEATURE_DEVICE_SAVE, "device-save" },
};
#define FEATURE_COUNT (sizeof(FEATURE_NAMES) / sizeof(FEATURE_NAMES[0]))

/* The SIGIL_FEATURE_* names set in `f`, comma-separated, or "-" for none. */
static void features_to_str(uint32_t f, char *out, size_t cap) {
    size_t n = 0;
    out[0] = '\0';
    for (size_t i = 0; i < FEATURE_COUNT; i++) {
        if (!(f & FEATURE_NAMES[i].bit)) continue;
        int w = snprintf(out + n, cap - n, "%s%s", n ? "," : "", FEATURE_NAMES[i].name);
        if (w < 0 || (size_t)w >= cap - n) break;
        n += (size_t)w;
    }
    if (!n) snprintf(out, cap, "-");
}

/* The bits a comma-separated list of feature names sets; false for a name it doesn't know. */
static bool features_from_str(const char *s, uint32_t *out) {
    *out = 0;
    while (*s) {
        size_t n = strcspn(s, ",");
        bool known = false;
        for (size_t i = 0; i < FEATURE_COUNT; i++) {
            if (strlen(FEATURE_NAMES[i].name) == n && strncmp(FEATURE_NAMES[i].name, s, n) == 0) {
                *out |= FEATURE_NAMES[i].bit;
                known = true;
            }
        }
        if (!known && n) return false;
        s += n;
        if (*s) s++;
    }
    return true;
}

/* ---- JSON --------------------------------------------------------------------- */

/* A string as JSON. Bytes that aren't UTF-8 are written as the lone surrogate
 * U+DC80 to U+DCFF, as Python's surrogateescape reads them, so a name read
 * back that way is the same bytes. */
static void json_str(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    putchar('"');
    while (*p) {
        unsigned char c = *p;
        size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        bool valid = len > 0 && (len == 1 || c >= 0xC2) && c <= 0xF4;
        for (size_t i = 1; valid && i < len; i++) valid = (p[i] & 0xC0) == 0x80;
        if (valid && len == 3) {
            unsigned cp = ((c & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6);
            valid = cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF);
        }
        if (valid && len == 4) {
            unsigned cp = ((c & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12);
            valid = cp >= 0x10000 && cp <= 0x10FFFF;
        }
        if (!valid) {
            printf("\\u%04X", 0xDC00u | c);
            p++;
        } else if (c == '"' || c == '\\') {
            printf("\\%c", c);
            p++;
        } else if (c < 0x20) {
            printf("\\u%04X", c);
            p++;
        } else {
            fwrite(p, 1, len, stdout);
            p += len;
        }
    }
    putchar('"');
}

static void json_key(const char *key, bool *first) {
    printf("%s", *first ? "" : ",");
    *first = false;
    json_str(key);
    putchar(':');
}

static void field_str(const char *key, const char *value, bool *first) {
    json_key(key, first);
    if (value) json_str(value);
    else printf("null");
}

static void field_bool(const char *key, int value, bool *first) {
    json_key(key, first);
    printf("%s", value ? "true" : "false");
}

static void field_num(const char *key, unsigned long long value, bool *first) {
    json_key(key, first);
    printf("%llu", value);
}

static void json_begin(const char *command, bool *first) {
    *first = true;
    putchar('{');
    field_num("schema", CLI_SCHEMA, first);
    field_str("command", command, first);
}

static void json_end(void) {
    printf("}\n");
}

static void json_features(uint32_t f) {
    putchar('[');
    bool first = true;
    for (size_t i = 0; i < FEATURE_COUNT; i++) {
        if (!(f & FEATURE_NAMES[i].bit)) continue;
        printf("%s", first ? "" : ",");
        first = false;
        json_str(FEATURE_NAMES[i].name);
    }
    putchar(']');
}

static void json_result(const sigil_result *r) {
    bool first = true;
    putchar('{');
    field_str("platform", sigil_platform_to_slug(r->platform), &first);
    field_str("title_id", r->title_id, &first);
    field_str("raw_serial", r->raw_serial, &first);
    field_str("save_id", r->save_id, &first);
    field_str("usage", usage_to_str(r->usage), &first);
    field_str("source", source_to_str(r->source), &first);
    field_bool("experimental", r->experimental, &first);
    field_str("switch_content_type", content_type_to_str(r->switch_content_type), &first);
    field_num("title_version", r->title_version, &first);
    json_key("features", &first);
    json_features(r->features);
    field_str("n64_header", r->n64_header, &first);
    field_str("n64_md5", r->n64_md5, &first);
    field_str("n64_md5_n64", r->n64_md5_n64, &first);
    field_str("n64_sha256", r->n64_sha256, &first);
    field_str("n64_gopher64_name", r->n64_gopher64_name, &first);
    field_str("xbox_signature_key", r->xbox_signature_key, &first);
    field_str("header_title", r->header_title, &first);
    field_num("genesis_ram_type", r->genesis_ram_type, &first);
    field_num("genesis_ram_start", r->genesis_ram_start, &first);
    field_num("genesis_ram_end", r->genesis_ram_end, &first);
    field_num("disc_number", r->disc_number, &first);
    field_num("disc_count", r->disc_count, &first);
    putchar('}');
}

static void json_members(const sigil_save_member *m, size_t count) {
    putchar('[');
    for (size_t i = 0; i < count; i++) {
        bool first = true;
        printf("%s{", i ? "," : "");
        field_str("path", m[i].path, &first);
        field_str("entry", m[i].entry, &first);
        field_str("role", role_to_str(m[i].role), &first);
        field_bool("present", m[i].present, &first);
        field_str("area", area_to_str(m[i].area), &first);
        putchar('}');
    }
    putchar(']');
}

static void json_alternates(const sigil_save_alternate *a, size_t count) {
    putchar('[');
    for (size_t i = 0; i < count; i++) {
        bool first = true;
        printf("%s{", i ? "," : "");
        field_str("path", a[i].path, &first);
        field_bool("shared", a[i].shared, &first);
        json_key("options", &first);
        putchar('{');
        bool ofirst = true;
        for (size_t k = 0; k < a[i].option_count; k++) field_str(a[i].options[k].key, a[i].options[k].value, &ofirst);
        printf("}}");
    }
    putchar(']');
}

static void json_profiles(const sigil_save_profile *p, size_t count) {
    putchar('[');
    for (size_t i = 0; i < count; i++) {
        bool first = true;
        printf("%s{", i ? "," : "");
        field_str("id", p[i].id, &first);
        field_str("name", p[i].name, &first);
        putchar('}');
    }
    putchar(']');
}

static void json_names(const char (*names)[SIGIL_CARD_NAME_MAX], size_t count) {
    putchar('[');
    for (size_t i = 0; i < count; i++) {
        printf("%s", i ? "," : "");
        json_str(names[i]);
    }
    putchar(']');
}

static int print_error_state(const char *command, int code, const sigil_sync_result *r, const char *state_path) {
    bool first;
    json_begin(command, &first);
    json_key("error", &first);
    bool efirst = true;
    putchar('{');
    json_key("code", &efirst);
    printf("%d", code);
    field_str("name", error_name(code), &efirst);
    field_str("message", sigil_strerror(code), &efirst);
    field_str("problem", r ? r->problem : "", &efirst);
    field_str("state", state_path, &efirst);
    field_num("blocks_short", r ? r->blocks_short : 0, &efirst);
    json_key("profiles", &efirst);
    json_profiles(r ? r->profiles : NULL, r ? r->profile_count : 0);
    putchar('}');
    json_end();
    return 1;
}

static int print_error(const char *command, int code, const sigil_sync_result *r) {
    return print_error_state(command, code, r, NULL);
}

/* ---- arguments ------------------------------------------------------------------ */

typedef struct {
    const char *items[MAX_REPEATS];
    size_t      count;
} repeated;

typedef struct {
    const char    *command;
    const char    *rom;
    const char    *platform;
    const char    *id;
    const char    *prod_keys;
    const char    *features;
    const char    *content;
    const char    *core;
    const char    *root;
    const char    *profile;
    const char    *n64_goodname;
    const char    *state;
    const char    *state_out;
    const char    *unit;
    const char    *unit_out;
    const char    *unit_name;
    bool           overwrite_local;
    bool           repair;
    bool           hash;
    repeated       game_ids;
    repeated       companions;
    repeated       claimed;
    repeated       options;
} cli_args;

static bool take(const char *arg, const char *name, const char **out) {
    size_t n = strlen(name);
    if (strncmp(arg, name, n) != 0 || arg[n] != '=') return false;
    *out = arg + n + 1;
    return true;
}

static bool take_repeated(const char *arg, const char *name, repeated *out, bool *full) {
    const char *value;
    if (!take(arg, name, &value)) return false;
    if (out->count == MAX_REPEATS) *full = true;
    else out->items[out->count++] = value;
    return true;
}

static void print_usage(void) {
    fprintf(stderr,
        "sigil %s. Reads the platform-native title ID from a ROM file, and resolves,\n"
        "collects and restores a game's saves in a save folder.\n"
        "\n"
        "Usage:\n"
        "  sigil [--platform=<slug>] [--prod-keys=<path>] <rom>\n"
        "  sigil identify [--platform=<slug>] [--prod-keys=<path>] <rom>\n"
        "  sigil resolve  <game> --core=<layout> --root=<folder> [<save options>] [--hash]\n"
        "  sigil collect  <game> --core=<layout> --root=<folder> [<save options>] [<sync options>]\n"
        "                 [--unit-out=<file>]\n"
        "  sigil restore  <game> --core=<layout> --root=<folder> [<save options>] [<sync options>]\n"
        "                 --unit=<file> [--unit-name=<name>] [--overwrite-local]\n"
        "\n"
        "The bare form prints key=value text; the commands print JSON (docs/cli.md).\n"
        "\n"
        "<game>, one of:\n"
        "  --rom=<path>          Identify this rom; every disc of an .m3u goes in the game ids.\n"
        "  --platform=<slug> --id=<id>   A game whose id is already known.\n"
        "  --platform=<slug>     A cartridge game, keyed by its content file.\n"
        "  --features=<names>    SIGIL_FEATURE_* names, comma-separated, without --rom.\n"
        "  --content=<path>      The path the emulator loaded; defaults to --rom.\n"
        "  --n64-goodname=<name> The ROM's goodname, for mupen64plus_standalone.\n"
        "\n"
        "<save options>:\n"
        "  --option=<key>=<value>  A core option or emulator setting; repeatable.\n"
        "  --profile=<id>          The profile whose saves to take.\n"
        "\n"
        "<sync options>:\n"
        "  --game-id=<id>        Another id the game's saves carry; repeatable.\n"
        "  --companion=<ids>     A companion's ids, comma-separated; repeatable.\n"
        "  --claimed=<name>      A save the user claimed for the game; repeatable.\n"
        "  --state=<file>        The state blob the last call wrote.\n"
        "  --state-out=<file>    Where to write the new state blob.\n"
        "  --repair              Rebuild damaged structures sigil can rebuild.\n"
        "\n"
        "Options:\n"
        "  --platform=<slug>   Force a platform (psp, psx, ps2, ps3, ps4, switch, 3ds,\n"
        "                      wii, wiiu, gamecube, psvita, xbox, xbox360,\n"
        "                      dreamcast, saturn, segacd, genesis, gb, gbc, gba,\n"
        "                      snes, n64).\n"
        "                      Default: auto-detect.\n"
        "  --prod-keys=<path>  Switch prod.keys file for NCA decryption.\n"
        "  --help              Show this message.\n",
        sigil_version());
}

static int usage_error(const char *fmt, const char *arg) {
    fprintf(stderr, "sigil: ");
    fprintf(stderr, fmt, arg);
    fprintf(stderr, "\n");
    return 2;
}

static int parse_args(int argc, char **argv, int from, cli_args *a) {
    bool full = false;
    for (int i = from; i < argc; i++) {
        const char *s = argv[i];
        if (strcmp(s, "--help") == 0 || strcmp(s, "-h") == 0) {
            print_usage();
            return 0;
        }
        if (take(s, "--rom", &a->rom) || take(s, "--platform", &a->platform) || take(s, "--id", &a->id) ||
            take(s, "--prod-keys", &a->prod_keys) || take(s, "--features", &a->features) ||
            take(s, "--content", &a->content) || take(s, "--core", &a->core) || take(s, "--root", &a->root) ||
            take(s, "--profile", &a->profile) || take(s, "--n64-goodname", &a->n64_goodname) ||
            take(s, "--state", &a->state) || take(s, "--state-out", &a->state_out) ||
            take(s, "--unit", &a->unit) || take(s, "--unit-out", &a->unit_out) ||
            take(s, "--unit-name", &a->unit_name) || take_repeated(s, "--game-id", &a->game_ids, &full) ||
            take_repeated(s, "--companion", &a->companions, &full) ||
            take_repeated(s, "--claimed", &a->claimed, &full) || take_repeated(s, "--option", &a->options, &full)) {
            if (full) return usage_error("too many '%s'", s);
            continue;
        }
        if (strcmp(s, "--overwrite-local") == 0) a->overwrite_local = true;
        else if (strcmp(s, "--repair") == 0) a->repair = true;
        else if (strcmp(s, "--hash") == 0) a->hash = true;
        else if (s[0] == '-') return usage_error("unknown option '%s'", s);
        else if (!a->rom && (!a->command || strcmp(a->command, "identify") == 0)) a->rom = s;
        else return usage_error("unexpected argument '%s'", s);
    }
    return -1;
}

/* ---- files ------------------------------------------------------------------------ */

/* The folder and name of `path`; the folder is "." for a bare name. */
static bool split_path(const char *path, char *dir, size_t cap, const char **name) {
    const char *slash = strrchr(path, '/');
#ifdef _WIN32
    const char *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
#endif
    *name = slash ? slash + 1 : path;
    if (!**name) return false;
    int n = slash ? snprintf(dir, cap, "%.*s", slash == path ? 1 : (int)(slash - path), path) : snprintf(dir, cap, ".");
    return n > 0 && (size_t)n < cap;
}

/* Writes `data` as the file at `path`, whole, through a save folder for its folder. */
static bool write_file(const char *path, const uint8_t *data, size_t len) {
    char dir[4096];
    const char *name;
    if (!split_path(path, dir, sizeof(dir), &name)) return false;
    sigil_sync_request req = { .struct_version = SIGIL_SYNC_REQUEST_V5 };
    const char *none[1] = { NULL };
    req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.save.listing = none;
    sigil_save_folder *folder = NULL;
    if (sigil_sync_folder_open(dir, &req, &folder) != SIGIL_OK) return false;
    bool ok = req.write(req.write_ctx, name, data, len) == 0;
    sigil_save_folder_free(folder);
    return ok;
}

/* The whole file at `path`; false when it can't be read. */
static bool read_file(const char *path, uint8_t **out, size_t *len) {
    sigil_io *io = sigil_io_open_file(path);
    if (!io) return false;
    int64_t size = io->size(io->ctx);
    uint8_t *buf = size >= 0 ? (uint8_t *)malloc(size ? (size_t)size : 1) : NULL;
    size_t at = 0;
    while (buf && at < (size_t)size) {
        int got = io->read(io->ctx, at, buf + at, (size_t)size - at);
        if (got <= 0) break;
        at += (size_t)got;
    }
    sigil_io_close(io);
    if (!buf || at != (size_t)size) {
        free(buf);
        return false;
    }
    *out = buf;
    *len = at;
    return true;
}

/* ---- the game ---------------------------------------------------------------------- */

typedef struct {
    sigil_result   result;
    sigil_result  *discs;
    size_t         disc_count;
    const char    *content;
    const char    *ids[MAX_REPEATS * 2];
    size_t         id_count;
    sigil_save_option options[MAX_REPEATS];
    char           option_keys[MAX_REPEATS][128];
    size_t         option_count;
    char           root[4096];
    char           profile[SIGIL_PROFILE_ID_MAX];
} game_ctx;

static void add_id(game_ctx *g, const char *id) {
    if (!id || !id[0] || g->id_count == sizeof(g->ids) / sizeof(g->ids[0])) return;
    for (size_t i = 0; i < g->id_count; i++) {
        if (strcmp(g->ids[i], id) == 0) return;
    }
    g->ids[g->id_count++] = id;
}

static sigil_options extract_options(const cli_args *a, sigil_support *sup) {
    *sup = (sigil_support){ .struct_version = SIGIL_SUPPORT_V1, .switch_prod_keys_path = a->prod_keys };
    return (sigil_options){ .struct_version = SIGIL_OPTIONS_V1, .support = a->prod_keys ? sup : NULL,
                            .flags = SIGIL_FLAG_FILENAME_FALLBACK };
}

/* Fills `g` from the <game> arguments. 0, 1 with a JSON error printed, or 2 for a usage error. */
static int load_game(const cli_args *a, game_ctx *g) {
    sigil_platform platform = SIGIL_PLATFORM_AUTO;
    if (a->platform) {
        platform = sigil_platform_from_slug(a->platform);
        if (platform == SIGIL_PLATFORM_AUTO && strcmp(a->platform, "auto") != 0) {
            return usage_error("unknown platform '%s'", a->platform);
        }
    }
    if (a->rom) {
        sigil_support sup;
        sigil_options opts = extract_options(a, &sup);
        int rc = sigil_extract_discs(a->rom, platform, &opts, &g->discs, &g->disc_count);
        if (rc != SIGIL_OK) return print_error(a->command, rc, NULL);
        g->result = g->discs[0];
        for (size_t i = 0; i < g->disc_count; i++) add_id(g, g->discs[i].title_id);
    } else if (a->id) {
        if (!a->platform) return usage_error("%s needs --platform", "--id");
        int rc = sigil_result_from_id(platform, a->id, &g->result);
        if (rc != SIGIL_OK) return print_error(a->command, rc, NULL);
        add_id(g, g->result.title_id);
    } else if (a->platform && platform != SIGIL_PLATFORM_AUTO) {
        g->result = (sigil_result){ .struct_version = SIGIL_RESULT_V7, .platform = platform };
    } else {
        return usage_error("%s needs --rom, or --platform with or without --id", a->command);
    }
    if (a->features) {
        uint32_t bits;
        if (!features_from_str(a->features, &bits)) return usage_error("unknown feature in '%s'", a->features);
        g->result.features = bits;
    }
    g->content = a->content ? a->content : a->rom;
    if (!g->content) return usage_error("%s needs --content without --rom", a->command);
    if (!a->core || !a->root) return usage_error("%s needs --core and --root", a->command);
    for (size_t i = 0; i < a->game_ids.count; i++) add_id(g, a->game_ids.items[i]);
    for (size_t i = 0; i < a->options.count; i++) {
        const char *eq = strchr(a->options.items[i], '=');
        size_t n = eq ? (size_t)(eq - a->options.items[i]) : 0;
        if (!eq || n == 0 || n >= sizeof(g->option_keys[0])) {
            return usage_error("--option takes <key>=<value>, not '%s'", a->options.items[i]);
        }
        memcpy(g->option_keys[i], a->options.items[i], n);
        g->option_keys[i][n] = '\0';
        g->options[i] = (sigil_save_option){ g->option_keys[i], eq + 1 };
        g->option_count++;
    }
    int rc = sigil_save_base(a->core, a->root, g->root, sizeof(g->root), g->profile, sizeof(g->profile));
    if (rc != SIGIL_OK) return print_error(a->command, rc, NULL);
    if (a->profile) snprintf(g->profile, sizeof(g->profile), "%s", a->profile);
    return 0;
}

static void fill_save(const cli_args *a, game_ctx *g, sigil_save_request *save) {
    save->struct_version = SIGIL_SAVE_REQUEST_V1;
    save->layout = a->core;
    save->platform = g->result.platform != SIGIL_PLATFORM_AUTO ? sigil_platform_to_slug(g->result.platform) : NULL;
    save->content_path = g->content;
    save->result = &g->result;
    save->features = g->result.features;
    save->options = g->options;
    save->option_count = g->option_count;
    save->profile = g->profile[0] ? g->profile : NULL;
    save->n64_goodname = a->n64_goodname;
}

/* ---- commands ------------------------------------------------------------------------ */

static int cmd_identify(const cli_args *a) {
    if (!a->rom) return usage_error("%s needs a rom", "identify");
    sigil_platform platform = SIGIL_PLATFORM_AUTO;
    if (a->platform) {
        platform = sigil_platform_from_slug(a->platform);
        if (platform == SIGIL_PLATFORM_AUTO && strcmp(a->platform, "auto") != 0) {
            return usage_error("unknown platform '%s'", a->platform);
        }
    }
    sigil_support sup;
    sigil_options opts = extract_options(a, &sup);
    sigil_result *discs = NULL;
    size_t count = 0;
    int rc = sigil_extract_discs(a->rom, platform, &opts, &discs, &count);
    if (rc != SIGIL_OK) return print_error("identify", rc, NULL);
    bool first;
    json_begin("identify", &first);
    json_key("result", &first);
    json_result(&discs[0]);
    json_key("discs", &first);
    putchar('[');
    for (size_t i = 0; i < count; i++) {
        printf("%s", i ? "," : "");
        json_result(&discs[i]);
    }
    putchar(']');
    json_end();
    sigil_discs_free(discs);
    return 0;
}

static int cmd_resolve(const cli_args *a, game_ctx *g) {
    sigil_save_request req = { 0 };
    fill_save(a, g, &req);
    sigil_save_folder *folder = NULL;
    int rc = sigil_save_folder_open(g->root, &req, &folder);
    sigil_save_open_fn open = req.open;
    if (!sigil_save_layout_top(a->core)) req.open = NULL;
    sigil_save_unit *unit = NULL;
    if (rc == SIGIL_OK) rc = sigil_save_resolve(&req, &unit);
    if (rc == SIGIL_OK && a->hash && !req.open) rc = sigil_save_hash(unit, open, req.open_ctx);
    if (rc != SIGIL_OK) {
        sigil_save_unit_free(unit);
        sigil_save_folder_free(folder);
        return print_error("resolve", rc, NULL);
    }
    bool first;
    json_begin("resolve", &first);
    field_str("root", g->root, &first);
    field_str("profile", g->profile, &first);
    json_key("unit", &first);
    bool ufirst = true;
    putchar('{');
    field_str("key", unit->key, &ufirst);
    field_str("shape", shape_to_str(unit->shape), &ufirst);
    json_key("members", &ufirst);
    json_members(unit->members, unit->member_count);
    json_key("expected", &ufirst);
    json_members(unit->expected, unit->expected_count);
    json_key("unkeyed", &ufirst);
    putchar('[');
    for (size_t i = 0; i < unit->unkeyed_count; i++) {
        printf("%s", i ? "," : "");
        json_str(unit->unkeyed[i]);
    }
    putchar(']');
    field_str("artifact", unit->artifact, &ufirst);
    field_str("content_hash", unit->content_hash, &ufirst);
    field_str("identity_hash", unit->identity_hash, &ufirst);
    json_key("alternates", &ufirst);
    json_alternates(unit->alternates, unit->alternate_count);
    putchar('}');
    json_end();
    sigil_save_unit_free(unit);
    sigil_save_folder_free(folder);
    return 0;
}

static void print_sync(const char *command, const sigil_sync_result *r, const char *unit_path,
                       const char *state_path) {
    bool first;
    json_begin(command, &first);
    field_str("unit", unit_path, &first);
    field_str("state", state_path, &first);
    field_str("artifact", r->artifact, &first);
    field_str("shape", shape_to_str(r->shape), &first);
    field_num("unit_size", r->unit_size, &first);
    field_str("content_hash", r->content_hash, &first);
    field_str("identity_hash", r->identity_hash, &first);
    field_bool("changed", r->changed, &first);
    field_bool("conflict", r->conflict, &first);
    json_key("unowned", &first);
    json_names((const char (*)[SIGIL_CARD_NAME_MAX])r->unowned, r->unowned_count);
    field_num("unowned_changed", r->unowned_changed, &first);
    field_bool("restore_again", r->restore_again, &first);
    json_key("other_ids", &first);
    putchar('[');
    for (size_t i = 0; i < r->other_id_count; i++) {
        bool ofirst = true;
        printf("%s{", i ? "," : "");
        field_str("id", r->other_ids[i].id, &ofirst);
        field_num("saves", r->other_ids[i].saves, &ofirst);
        putchar('}');
    }
    putchar(']');
    json_key("profiles", &first);
    json_profiles(r->profiles, r->profile_count);
    field_str("profile", r->profile, &first);
    field_str("maker_profile", r->maker_profile, &first);
    json_key("alternates", &first);
    json_alternates(r->alternates, r->alternate_count);
    field_bool("hardcore_marker", r->hardcore_marker, &first);
    json_end();
}

static int cmd_sync(const cli_args *a, game_ctx *g, bool restore) {
    const char *command = restore ? "restore" : "collect";
    if (restore && !a->unit) return usage_error("%s needs --unit", command);
    if (!restore && (a->unit || a->unit_name || a->overwrite_local)) {
        return usage_error("%s takes no --unit, --unit-name or --overwrite-local", command);
    }
    if (restore && a->unit_out) return usage_error("%s takes no --unit-out", command);

    sigil_sync_companion companions[MAX_REPEATS];
    char *companion_ids[MAX_REPEATS] = { 0 };
    const char *companion_lists[MAX_REPEATS][MAX_REPEATS];
    for (size_t i = 0; i < a->companions.count; i++) {
        companion_ids[i] = (char *)malloc(strlen(a->companions.items[i]) + 1);
        if (!companion_ids[i]) return print_error(command, SIGIL_ERR_OOM, NULL);
        strcpy(companion_ids[i], a->companions.items[i]);
        size_t n = 0;
        for (char *tok = strtok(companion_ids[i], ","); tok && n < MAX_REPEATS; tok = strtok(NULL, ",")) {
            companion_lists[i][n++] = tok;
        }
        companions[i] = (sigil_sync_companion){ companion_lists[i], n };
    }

    uint8_t *state = NULL;
    size_t state_len = 0;
    if (a->state && !read_file(a->state, &state, &state_len)) {
        for (size_t i = 0; i < a->companions.count; i++) free(companion_ids[i]);
        return usage_error("can't read the state file '%s'", a->state);
    }

    sigil_sync_request req = { .struct_version = SIGIL_SYNC_REQUEST_V5 };
    fill_save(a, g, &req.save);
    req.game_ids = g->ids;
    req.game_id_count = g->id_count;
    req.state = state;
    req.state_len = state_len;
    req.overwrite_local = a->overwrite_local;
    req.claimed = a->claimed.items;
    req.claimed_count = a->claimed.count;
    req.companions = a->companions.count ? companions : NULL;
    req.companion_count = a->companions.count;
    req.repair = a->repair;
    req.unit_name = a->unit_name;

    sigil_save_folder *folder = NULL;
    sigil_sync_result *r = NULL;
    int rc = sigil_sync_folder_open(g->root, &req, &folder);
    if (rc == SIGIL_OK && restore) {
        sigil_io *unit = sigil_io_open_file(a->unit);
        rc = unit ? sigil_restore_from(&req, unit, &r) : SIGIL_ERR_IO;
        if (unit) sigil_io_close(unit);
    } else if (rc == SIGIL_OK) {
        rc = sigil_collect(&req, &r);
    }

    const char *unit_written = NULL, *state_written = NULL;
    bool unit_lost = false;
    if (rc == SIGIL_OK && !restore && a->unit_out && r->data) {
        unit_lost = !write_file(a->unit_out, r->data, r->len);
        if (unit_lost) rc = SIGIL_ERR_IO;
        else unit_written = a->unit_out;
    }
    if (r && r->state && a->state_out && !unit_lost) {
        if (!write_file(a->state_out, r->state, r->state_len)) rc = rc == SIGIL_OK ? SIGIL_ERR_IO : rc;
        else state_written = a->state_out;
    }
    int exit_code = rc == SIGIL_OK ? (print_sync(command, r, unit_written, state_written), 0)
                                   : print_error_state(command, rc, r, state_written);
    sigil_sync_result_free(r);
    sigil_save_folder_free(folder);
    free(state);
    for (size_t i = 0; i < a->companions.count; i++) free(companion_ids[i]);
    return exit_code;
}

/* The original form, `sigil <rom>`: identify, printed as key=value text. */
static int identify_text(const cli_args *a) {
    if (!a->rom) {
        print_usage();
        return 2;
    }
    sigil_platform hint = SIGIL_PLATFORM_AUTO;
    if (a->platform) {
        hint = sigil_platform_from_slug(a->platform);
        if (hint == SIGIL_PLATFORM_AUTO && strcmp(a->platform, "auto") != 0) {
            return usage_error("unknown platform '%s'", a->platform);
        }
    }
    sigil_support sup;
    sigil_options opts = extract_options(a, &sup);
    sigil_result r;
    int rc = sigil_extract_from_path(a->rom, hint, &opts, &r);
    if (rc != SIGIL_OK) {
        fprintf(stderr, "sigil: %s (%s)\n", sigil_strerror(rc), a->rom);
        return 1;
    }

    char features[96];
    features_to_str(r.features, features, sizeof(features));
    printf("platform=%s title_id=%s raw_serial=%s save_id=%s usage=%s source=%s experimental=%d content_type=%s title_version=%u features=%s\n",
           sigil_platform_to_slug(r.platform),
           r.title_id, r.raw_serial, r.save_id,
           usage_to_str(r.usage), source_to_str(r.source), r.experimental,
           content_type_to_str(r.switch_content_type), r.title_version, features);
    if (r.platform == SIGIL_PLATFORM_N64) {
        printf("n64_header=%s n64_md5=%s n64_md5_n64=%s\n", r.n64_header, r.n64_md5, r.n64_md5_n64);
    }
    if (r.header_title[0]) printf("header_title=%s\n", r.header_title);
    if (r.platform == SIGIL_PLATFORM_GENESIS) {
        printf("genesis_ram_type=%04x genesis_ram_start=%06x genesis_ram_end=%06x\n", r.genesis_ram_type,
               r.genesis_ram_start, r.genesis_ram_end);
    }
    if (r.disc_number) printf("disc_number=%u disc_count=%u\n", r.disc_number, r.disc_count);
    return 0;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    argv = utf8_argv(&argc);
    if (!argv) {
        fprintf(stderr, "sigil: could not read the command line\n");
        return 2;
    }
    SetConsoleOutputCP(CP_UTF8);
#endif
    cli_args a = { 0 };
    static const char *const COMMANDS[] = { "identify", "resolve", "collect", "restore" };
    int from = 1;
    for (size_t i = 0; argc > 1 && i < sizeof(COMMANDS) / sizeof(COMMANDS[0]); i++) {
        if (strcmp(argv[1], COMMANDS[i]) == 0) {
            a.command = COMMANDS[i];
            from = 2;
        }
    }
    int rc = parse_args(argc, argv, from, &a);
    if (rc >= 0) return rc;
    if (!a.command) return identify_text(&a);
    if (strcmp(a.command, "identify") == 0) return cmd_identify(&a);

    static game_ctx game;
    rc = load_game(&a, &game);
    if (rc == 0) {
        if (strcmp(a.command, "resolve") == 0) rc = cmd_resolve(&a, &game);
        else rc = cmd_sync(&a, &game, strcmp(a.command, "restore") == 0);
    }
    sigil_discs_free(game.discs);
    return rc;
}
