// SPDX-License-Identifier: MPL-2.0
/* N64 units of one save type, synthetic: collect gives the type's neutral
 * member alone, named for it (eeprom, pak1-pak4, sram, flash) as RomM
 * requires of a neutral N64 unit of one file, with RomM's hash of a raw
 * file. Restore reads a lone file's kind from its bytes: 0x8000 bytes are a
 * controller pak when they carry a pak's id block and SRAM when they don't,
 * 0x20000 bytes four paks or flash the same way. The stored name places a
 * lone pak and picks SRAM's and flash's byte order: bus order unless it is
 * an emulator's .sra, .fla or .srm. A name of another kind than the bytes is
 * refused, and a lone unit touches only its own type's files. Units stored
 * under the neutral names and
 * under an earlier sigil's emulator file names keep restoring. Two or more
 * types stay a zip. */
#include "mem_root.h"
#include "n64_save.h"
#include "sync_internal.h"
#include <stdio.h>

#define CONTENT "Game (USA).z64"
#define SRM     "Game (USA).srm"

#define AT_EEPROM 0x0u
#define AT_PAK1   0x800u
#define AT_SRAM   0x20800u
#define AT_FLASH  0x28800u

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    const char        *ids[1];
    sigil_save_option  options[1];
} game;

#define MD5    "ABCDEF0123456789ABCDEF0123456789"
#define SHA256 "00112233445566778899AABBCCDDEEFF00112233445566778899AABBCCDDEEFF"
#define G64    "saves/GAME-" SHA256
#define M64P   "GAME-ABCDEF01"
#define OTHER_ROM "saves/GAME-0000000000000000000000000000000000000000000000000000000000000000"

static void make_game(game *g, mem_root *root, const char *layout) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V5;
    g->result.platform = SIGIL_PLATFORM_N64;
    snprintf(g->result.title_id, sizeof(g->result.title_id), "%s", "NXXE");
    snprintf(g->result.n64_header, sizeof(g->result.n64_header), "%s", "GAME");
    snprintf(g->result.n64_md5, sizeof(g->result.n64_md5), "%s", MD5);
    snprintf(g->result.n64_sha256, sizeof(g->result.n64_sha256), "%s", SHA256);
    snprintf(g->result.n64_gopher64_name, sizeof(g->result.n64_gopher64_name), "%s", "GAME");
    g->req.save.n64_goodname = "GAME (unknown rom)";
    g->ids[0] = "NXXE";
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = layout;
    g->req.save.platform = "n64";
    g->req.save.content_path = CONTENT;
    g->req.save.result = &g->result;
    g->req.save.listing = root->listing;
    g->req.save.listing_count = root->count;
    g->req.save.open = root_open;
    g->req.save.open_ctx = root;
    g->req.game_ids = g->ids;
    g->req.game_id_count = 1;
    g->req.write = root_write;
    g->req.remove = root_remove;
    g->req.write_ctx = root;
    g->req.overwrite_local = 1;
    if (strcmp(layout, "project64") == 0) {
        g->options[0].key = "Unique Game Dir";
        g->options[0].value = "0";
        g->req.save.options = g->options;
        g->req.save.option_count = 1;
    }
}

static void stored_as(game *g, const char *name) {
    g->req.unit_name = name;
}

/* A libretro .srm with every type blank: 0xFF, and each pak formatted. */
static uint8_t *blank_srm(void) {
    uint8_t *blob = (uint8_t *)malloc(N64_BLOB_SIZE);
    memset(blob, 0xFF, N64_BLOB_SIZE);
    for (size_t p = 0; p < N64_PAKS; p++) n64_pak_formatted(blob + AT_PAK1 + p * N64_PAK_SIZE);
    return blob;
}

/* A pak with one note in its index and a pattern in its pages. */
static void used_pak(uint8_t out[N64_PAK_SIZE], uint8_t seed) {
    n64_pak_formatted(out);
    out[0x10A] = 0x00;
    out[0x10B] = 0x05;
    for (size_t i = 0x500; i < N64_PAK_SIZE; i++) out[i] = (uint8_t)(i * 7 + seed);
}

static void pattern(uint8_t *out, size_t len, uint8_t seed) {
    for (size_t i = 0; i < len; i++) out[i] = (uint8_t)(i * 13 + seed);
}

/* One save type, the bytes its own file holds, and where the .srm keeps them. */
typedef struct {
    const char *where;
    int         region;
    size_t      at, len;
    const char *tail;
} one_type;

static const one_type TYPES[] = {
    { "eeprom", N64_EEPROM, AT_EEPROM, N64_EEPROM_4K, ".eep" },
    { "pak1", N64_PAK1, AT_PAK1, N64_PAK_SIZE, "_Cont_1.mpk" },
    { "pak3", N64_PAK3, AT_PAK1 + 2 * N64_PAK_SIZE, N64_PAK_SIZE, "_Cont_3.mpk" },
    { "sram", N64_SRAM, AT_SRAM, N64_SRAM_SIZE, ".sra" },
    { "flash", N64_FLASH, AT_FLASH, N64_FLASH_SIZE, ".fla" },
};

/* The file the type alone is kept in, as every emulator stores it: the
 * libretro .srm holds the same bytes at the type's offset. */
static uint8_t *type_file(const one_type *t) {
    uint8_t *file = (uint8_t *)malloc(t->len);
    if (t->region >= N64_PAK1 && t->region <= N64_PAK4) used_pak(file, 0x40);
    else pattern(file, t->len, 0x21);
    return file;
}

/* The type's neutral member: its own file in bus order, SRAM and flash
 * swapped back from the word order the emulators store them in. */
static uint8_t *neutral_of(const one_type *t, const uint8_t *file) {
    uint8_t *out = (uint8_t *)malloc(t->len);
    memcpy(out, file, t->len);
    if (t->region == N64_SRAM || t->region == N64_FLASH) n64_swap32(out, t->len);
    return out;
}

static sigil_sync_result *collect_srm(const uint8_t *blob) {
    mem_root root = {0};
    root_put(&root, SRM, blob, N64_BLOB_SIZE);
    game g;
    make_game(&g, &root, "mupen64plus_next");
    sigil_sync_result *r = NULL;
    if (sigil_collect(&g.req, &r) != SIGIL_OK) {
        sigil_sync_result_free(r);
        r = NULL;
    }
    root_free(&root);
    return r;
}

/* Restores `unit` under `name` (NULL: none) into an empty libretro root;
 * `*srm` gets the .srm written, or NULL. */
static int restore_srm(const uint8_t *unit, size_t len, const char *name, uint32_t version, uint8_t **srm) {
    mem_root root = {0};
    game g;
    make_game(&g, &root, "mupen64plus_next");
    if (name) stored_as(&g, name);
    if (version) g.req.struct_version = version;
    sigil_sync_result *r = NULL;
    int rc = sigil_restore(&g.req, unit, len, &r);
    mem_file *f = root_find(&root, SRM);
    *srm = NULL;
    if (f && f->len == N64_BLOB_SIZE) {
        *srm = (uint8_t *)malloc(N64_BLOB_SIZE);
        memcpy(*srm, f->data, N64_BLOB_SIZE);
    }
    sigil_sync_result_free(r);
    root_free(&root);
    return rc;
}

/* A game using one type: the unit is that type's neutral member alone,
 * named for it, its content hash RomM's for a raw file (the MD5 of its
 * bytes), its identity the same as a zip of that type would carry. */
static void check_collect_lone(void) {
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) {
        const one_type *t = &TYPES[i];
        uint8_t *blob = blank_srm(), *file = type_file(t);
        uint8_t *neutral = neutral_of(t, file);
        memcpy(blob + t->at, file, t->len);
        sigil_sync_result *r = collect_srm(blob);
        char hash[33] = "";
        if (!r || !r->data || r->shape != SIGIL_SAVE_SHAPE_SINGLE || strcmp(r->artifact, t->where) != 0 ||
            r->len != t->len || memcmp(r->data, neutral, t->len) != 0) {
            fail(t->where, "a lone type's unit is its neutral member alone, named for it");
        } else if (sigil_content_hash_mem(r->data, r->len, hash) != SIGIL_OK || strcmp(hash, r->content_hash) != 0) {
            fail(t->where, "the lone unit's content hash isn't RomM's hash of its bytes");
        }
        sigil_sync_result_free(r);
        free(neutral);
        free(file);
        free(blob);
    }
}

/* Two types used: the unit stays the neutral zip. */
static void check_two_types_zip(void) {
    uint8_t *blob = blank_srm();
    pattern(blob + AT_EEPROM, N64_EEPROM_4K, 0x11);
    pattern(blob + AT_SRAM, N64_SRAM_SIZE, 0x22);
    sigil_sync_result *r = collect_srm(blob);
    if (!r || r->shape != SIGIL_SAVE_SHAPE_MULTI || strcmp(r->artifact, "Game (USA).zip") != 0 || r->len < 4 ||
        sigil_read_le32(r->data) != 0x04034b50u) {
        fail("eeprom and sram", "two types travel as a zip");
    }
    sigil_sync_result_free(r);
    free(blob);
}

/* Restore of units already stored: each type's neutral member under its
 * neutral name, RomM's version tag in it or not, and with no name but for a
 * pak past pak 1 (check_pak_or_sram), and an
 * earlier sigil's raw emulator file under its stored name with and without
 * the tag, lands at the type's offset in the .srm and nowhere else. The
 * request's unit_name is read only from a V5 request. */
static void check_restore_by_name(void) {
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) {
        const one_type *t = &TYPES[i];
        uint8_t *file = type_file(t);
        uint8_t *neutral = neutral_of(t, file), *by_neutral = NULL, *want_neutral = blank_srm();
        memcpy(want_neutral + t->at, file, t->len);
        char neutral_tagged[64];
        snprintf(neutral_tagged, sizeof(neutral_tagged), "%s [2026-12-16_10-00-00-123]", t->where);
        const char *neutral_names[] = { t->where, neutral_tagged, NULL };
        size_t named_only = t->region > N64_PAK1 && t->region <= N64_PAK4;
        for (size_t n = 0; n < 3 - named_only; n++) {
            int neutral_rc = restore_srm(neutral, t->len, neutral_names[n], 0, &by_neutral);
            if (neutral_rc != SIGIL_OK || !by_neutral || memcmp(by_neutral, want_neutral, N64_BLOB_SIZE) != 0) {
                fprintf(stderr, "  %s: rc %d\n", neutral_names[n] ? neutral_names[n] : "(no name)", neutral_rc);
                fail(t->where, "the neutral member under its name didn't land at its type's place in the .srm");
            }
            free(by_neutral);
            by_neutral = NULL;
        }
        free(want_neutral);
        free(neutral);
        char plain[96], tagged[96];
        snprintf(plain, sizeof(plain), "Game (USA)%s", t->tail);
        const char *dot = strrchr(t->tail, '.');
        snprintf(tagged, sizeof(tagged), "Game (USA)%.*s [2026-12-16_10-00-00-123]%s", (int)(dot - t->tail), t->tail, dot);
        const char *names[] = { plain, tagged };
        for (size_t n = 0; n < 2; n++) {
            uint8_t *srm = NULL, *want = blank_srm();
            memcpy(want + t->at, file, t->len);
            int rc = restore_srm(file, t->len, names[n], 0, &srm);
            if (rc != SIGIL_OK || !srm || memcmp(srm, want, N64_BLOB_SIZE) != 0) {
                fprintf(stderr, "  %s: rc %d\n", names[n], rc);
                fail(t->where, "the named raw unit didn't land at its type's place in the .srm");
            }
            free(srm);
            free(want);
        }
        uint8_t *srm = NULL;
        for (uint32_t old = 1; old < SIGIL_SYNC_REQUEST_V5; old++) {
            if (restore_srm(file, t->len, plain, old, &srm) != SIGIL_ERR_INVALID_ARG || srm) {
                fail(t->where, "a request laid out as sigil 1.x lays it out wasn't refused");
            }
            free(srm);
            srm = NULL;
        }
        free(srm);
        free(file);
    }
}

/* Restores `unit` under each of `names` (NULL: no name) and wants the .srm
 * to hold `want` at `at` and every other region blank. */
static void expect_lands(const char *where, const uint8_t *unit, size_t len, const char *const *names, size_t count,
                         size_t at, const uint8_t *want, size_t want_len) {
    for (size_t n = 0; n < count; n++) {
        uint8_t *srm = NULL, *expect = blank_srm();
        memcpy(expect + at, want, want_len);
        int rc = restore_srm(unit, len, names[n], 0, &srm);
        if (rc != SIGIL_OK || !srm || memcmp(srm, expect, N64_BLOB_SIZE) != 0) {
            fprintf(stderr, "  under %s: rc %d\n", names[n] ? names[n] : "(no name)", rc);
            fail(where, "the lone file didn't land where its bytes and name place it");
        }
        free(srm);
        free(expect);
    }
}

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Restores `unit` under each of `names` into a libretro root holding a .srm
 * and wants SIGIL_ERR_UNSUPPORTED_FORMAT naming the unit, nothing written. */
static void expect_refused(const char *where, const uint8_t *unit, size_t len, const char *const *names, size_t count) {
    for (size_t n = 0; n < count; n++) {
        mem_root root = {0};
        uint8_t *blob = blank_srm();
        root_put(&root, SRM, blob, N64_BLOB_SIZE);
        game g;
        make_game(&g, &root, "mupen64plus_next");
        stored_as(&g, names[n]);
        sigil_sync_result *r = NULL;
        int rc = sigil_restore(&g.req, unit, len, &r);
        if (rc != SIGIL_ERR_UNSUPPORTED_FORMAT || !r || strcmp(r->problem, names[n]) != 0 || root.writes) {
            fprintf(stderr, "  under %s: rc %d\n", names[n], rc);
            fail(where, "a name of another kind than the bytes wasn't refused, naming the unit, writing nothing");
        }
        sigil_sync_result_free(r);
        root_free(&root);
        free(blob);
    }
}

/* 0x8000 bytes: a pak when any copy of its id block passes the console's
 * check, in pak 1 unless the name places it; SRAM otherwise, in bus order
 * unless the name is an emulator's .sra or .srm. A name of another kind
 * than the bytes is refused, in either direction. */
static void check_pak_or_sram(void) {
    uint8_t pak[N64_PAK_SIZE];
    used_pak(pak, 0x40);
    static const char *const TO_PAK1[] = { NULL, "pak1", "Game (USA).srm", "Game (USA).mpk", "save.bin" };
    expect_lands("pak to pak 1", pak, sizeof(pak), TO_PAK1, COUNT(TO_PAK1), AT_PAK1, pak, sizeof(pak));
    static const char *const TO_PAK3[] = { "pak3", "pak3 [2026-12-16_10-00-00-123]", "Game (USA)_Cont_3.mpk" };
    expect_lands("pak to pak 3", pak, sizeof(pak), TO_PAK3, COUNT(TO_PAK3), AT_PAK1 + 2 * N64_PAK_SIZE, pak, sizeof(pak));
    static const char *const NOT_PAK[] = {
        "sram", "Game (USA).sra", "Game (USA) [2026-12-16_10-00-00-123].sra", "Game (USA).fla", "eeprom", "flash",
    };
    expect_refused("pak under another kind's name", pak, sizeof(pak), NOT_PAK, COUNT(NOT_PAK));

    uint8_t damaged[N64_PAK_SIZE];
    memcpy(damaged, pak, sizeof(pak));
    damaged[0xC4] ^= 0x01;
    static const char *const DAMAGED[] = { NULL, "pak1", "Game (USA).mpk" };
    expect_lands("pak with its last id copy damaged", damaged, sizeof(damaged), DAMAGED, COUNT(DAMAGED), AT_PAK1,
                 damaged, sizeof(damaged));
    static const char *const DAMAGED_AS_SRAM[] = { "sram", "Game (USA).sra" };
    expect_refused("damaged pak as sram", damaged, sizeof(damaged), DAMAGED_AS_SRAM, COUNT(DAMAGED_AS_SRAM));

    uint8_t blank[N64_PAK_SIZE];
    n64_pak_formatted(blank);
    static const char *const BLANK[] = { NULL, "pak1" };
    expect_lands("blank formatted pak", blank, sizeof(blank), BLANK, COUNT(BLANK), AT_PAK1, blank, sizeof(blank));
    static const char *const BLANK_AS_SRAM[] = { "sram" };
    expect_refused("blank pak as sram", blank, sizeof(blank), BLANK_AS_SRAM, COUNT(BLANK_AS_SRAM));

    uint8_t bus[N64_SRAM_SIZE], swapped[N64_SRAM_SIZE];
    pattern(bus, sizeof(bus), 0x21);
    memcpy(swapped, bus, sizeof(bus));
    n64_swap32(swapped, sizeof(swapped));
    static const char *const BUS[] = { NULL, "sram", "save.bin" };
    expect_lands("sram in bus order", bus, sizeof(bus), BUS, COUNT(BUS), AT_SRAM, swapped, sizeof(swapped));
    static const char *const SWAPPED[] = {
        "Game (USA).sra", "Game (USA).srm", "Game (USA) [2026-12-16_10-00-00-123].sra",
    };
    expect_lands("sram swapped", swapped, sizeof(swapped), SWAPPED, COUNT(SWAPPED), AT_SRAM, swapped, sizeof(swapped));
    static const char *const NOT_SRAM[] = {
        "pak1", "pak2", "Game (USA)_Cont_2.mpk", "Game (USA).mpk", "Game (USA).eep", "Game (USA).fla",
    };
    expect_refused("sram under another kind's name", bus, sizeof(bus), NOT_SRAM, COUNT(NOT_SRAM));
}

/* 0x20000 bytes: four paks when the first 0x8000 pass as a pak, flash
 * otherwise; flash in bus order unless the name is an emulator's .fla or
 * .srm. A name of another kind than the bytes is refused. */
static void check_paks_or_flash(void) {
    uint8_t *paks = (uint8_t *)malloc(N64_PAKS * N64_PAK_SIZE);
    for (size_t p = 0; p < N64_PAKS; p++) used_pak(paks + p * N64_PAK_SIZE, (uint8_t)(0x10 + p));
    static const char *const PAKS[] = { NULL, "Game (USA).mpk", "pak2", "Game (USA).srm" };
    expect_lands("four paks", paks, N64_PAKS * N64_PAK_SIZE, PAKS, COUNT(PAKS), AT_PAK1, paks, N64_PAKS * N64_PAK_SIZE);
    static const char *const NOT_PAKS[] = { "flash", "Game (USA).fla" };
    expect_refused("four paks under a flash name", paks, N64_PAKS * N64_PAK_SIZE, NOT_PAKS, COUNT(NOT_PAKS));
    free(paks);

    uint8_t *bus = (uint8_t *)malloc(N64_FLASH_SIZE), *swapped = (uint8_t *)malloc(N64_FLASH_SIZE);
    pattern(bus, N64_FLASH_SIZE, 0x33);
    memcpy(swapped, bus, N64_FLASH_SIZE);
    n64_swap32(swapped, N64_FLASH_SIZE);
    static const char *const BUS[] = { NULL, "flash" };
    expect_lands("flash in bus order", bus, N64_FLASH_SIZE, BUS, COUNT(BUS), AT_FLASH, swapped, N64_FLASH_SIZE);
    static const char *const SWAPPED[] = { "Game (USA).fla", "Game (USA).srm" };
    expect_lands("flash swapped", swapped, N64_FLASH_SIZE, SWAPPED, COUNT(SWAPPED), AT_FLASH, swapped, N64_FLASH_SIZE);
    static const char *const NOT_FLASH[] = { "pak1", "Game (USA).mpk", "Game (USA)_Cont_1.mpk", "Game (USA).sra" };
    expect_refused("flash under a pak or sram name", bus, N64_FLASH_SIZE, NOT_FLASH, COUNT(NOT_FLASH));
    free(bus);
    free(swapped);
}

/* A lone unit touches only the save type it holds: a lone pak restored
 * into a .srm keeps the EEPROM and SRAM there, and a lone SRAM unit beside
 * mupen64plus's .mpk leaves the .mpk as it was. A zip unit is the game's
 * whole save and still removes the types it lacks. */
static void check_lone_touches_its_type(void) {
    uint8_t *blob = blank_srm();
    pattern(blob + AT_EEPROM, N64_EEPROM_4K, 0x11);
    pattern(blob + AT_SRAM, N64_SRAM_SIZE, 0x22);
    uint8_t pak[N64_PAK_SIZE];
    used_pak(pak, 0x40);
    mem_root root = {0};
    root_put(&root, SRM, blob, N64_BLOB_SIZE);
    game g;
    make_game(&g, &root, "mupen64plus_next");
    sigil_sync_result *r = NULL;
    mem_file *f = NULL;
    if (sigil_restore(&g.req, pak, sizeof(pak), &r) != SIGIL_OK || !(f = root_find(&root, SRM)) ||
        memcmp(f->data + AT_PAK1, pak, sizeof(pak)) != 0 || memcmp(f->data, blob, AT_PAK1) != 0 ||
        memcmp(f->data + AT_SRAM, blob + AT_SRAM, N64_BLOB_SIZE - AT_SRAM) != 0) {
        fail("lone pak into a .srm", "the EEPROM or SRAM there changed");
    }
    sigil_sync_result_free(r);
    root_free(&root);

    uint8_t *mpk = (uint8_t *)malloc(N64_PAKS * N64_PAK_SIZE);
    for (size_t p = 0; p < N64_PAKS; p++) used_pak(mpk + p * N64_PAK_SIZE, (uint8_t)(0x10 + p));
    uint8_t sram[N64_SRAM_SIZE];
    pattern(sram, sizeof(sram), 0x21);
    mem_root split = {0};
    root_put(&split, "GAME-ABCDEF01.mpk", mpk, N64_PAKS * N64_PAK_SIZE);
    make_game(&g, &split, "mupen64plus_standalone");
    snprintf(g.result.n64_md5, sizeof(g.result.n64_md5), "%s", "ABCDEF0123456789ABCDEF0123456789");
    stored_as(&g, "sram");
    r = NULL;
    if (sigil_restore(&g.req, sram, sizeof(sram), &r) != SIGIL_OK || !(f = root_find(&split, "GAME-ABCDEF01.mpk")) ||
        f->len != N64_PAKS * N64_PAK_SIZE || memcmp(f->data, mpk, N64_PAKS * N64_PAK_SIZE) != 0 ||
        !root_find(&split, "GAME-ABCDEF01.sra") || split.removes) {
        fail("lone sram beside a .mpk", "the .mpk didn't stay as it was");
    }
    sigil_sync_result_free(r);
    root_free(&split);
    free(mpk);
    free(blob);
}

/* A lone file of no save type's size is refused, whatever its name. */
static void check_other_sizes(void) {
    static const size_t SIZES[] = { 0x100, 0x4000, 0x8001, 0x10000, 0x1FFFF, 0x20001 };
    static const char *const NAMES[] = { NULL, "sram", "Game (USA).sra", "Game (USA).mpk" };
    uint8_t *data = (uint8_t *)malloc(0x20001);
    pattern(data, 0x20001, 0x44);
    for (size_t i = 0; i < COUNT(SIZES); i++) {
        for (size_t n = 0; n < COUNT(NAMES); n++) {
            uint8_t *srm = NULL;
            if (restore_srm(data, SIZES[i], NAMES[n], 0, &srm) != SIGIL_ERR_UNSUPPORTED_FORMAT || srm) {
                fprintf(stderr, "  0x%zx under %s\n", SIZES[i], NAMES[n] ? NAMES[n] : "(no name)");
                fail("other sizes", "a lone file of no save type's size wasn't refused");
            }
            free(srm);
        }
    }
    free(data);
}

/* A server name with text before the extension that isn't RomM's tag still
 * resolves where the extension alone says the type. */
static void check_other_decoration(void) {
    const one_type *sram = &TYPES[3];
    uint8_t *file = type_file(sram), *srm = NULL;
    if (restore_srm(file, sram->len, "Game [2026-12-16 10-00-00].sra", 0, &srm) != SIGIL_OK || !srm ||
        memcmp(srm + AT_SRAM, file, sram->len) != 0) {
        fail("decorated .sra", "the extension says SRAM");
    }
    free(srm);
    free(file);
}

/* Project64 keeps a file per type: an earlier sigil's raw SRAM unit goes to
 * its own file, Save/GAME.sra, and collects back as the neutral sram member.
 * A lone pak has no file to go in until the game makes one, in either unit
 * shape. */
static void check_project64_files(void) {
    static const struct { int type; const char *path; } CASES[] = { { 3, "Save/GAME.sra" } };
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        uint8_t pak2[N64_PAK_SIZE];
        used_pak(pak2, 0x55);
        const uint8_t *file = pak2;
        size_t len = N64_PAK_SIZE;
        uint8_t *sram = NULL;
        if (CASES[i].type >= 0) {
            sram = type_file(&TYPES[CASES[i].type]);
            file = sram;
            len = TYPES[CASES[i].type].len;
        }
        char name[64];
        snprintf(name, sizeof(name), "Game (USA)%s", CASES[i].type >= 0 ? ".sra" : "_Cont_2.mpk");
        mem_root root = {0};
        game g;
        make_game(&g, &root, "project64");
        stored_as(&g, name);
        sigil_sync_result *r = NULL, *back = NULL;
        mem_file *f = NULL;
        if (sigil_restore(&g.req, file, len, &r) != SIGIL_OK || !(f = root_find(&root, CASES[i].path)) || f->len != len ||
            memcmp(f->data, file, len) != 0 || root.count != 1) {
            fail(CASES[i].path, "the raw unit didn't go to its type's own Project64 file");
        } else {
            game again;
            make_game(&again, &root, "project64");
            const one_type *t = &TYPES[CASES[i].type];
            uint8_t *neutral = neutral_of(t, file);
            if (sigil_collect(&again.req, &back) != SIGIL_OK || !back->data || back->len != len ||
                memcmp(back->data, neutral, len) != 0 || strcmp(back->artifact, t->where) != 0) {
                fail(CASES[i].path, "collect doesn't give the neutral sram member back");
            }
            free(neutral);
        }
        sigil_sync_result_free(back);
        sigil_sync_result_free(r);
        root_free(&root);
        free(sram);
    }
}

/* ---- Gopher64 ----------------------------------------------------------------- */

/* One save type's file as Gopher64 and mupen64plus keep it, by name tail. */
typedef struct {
    const char *tail;
    uint8_t    *g64;    /* Gopher64's bytes: SRAM and flash in bus order */
    uint8_t    *m64p;   /* mupen64plus's: SRAM and flash each 32-bit word reversed */
    size_t      len;
} g64_file;

/* A game's four files: a 4 Kbit EEPROM padded to 0x800 with 0xFF as
 * Gopher64 keeps it (src/device/cart.rs format_eeprom at gopher64 922368c),
 * SRAM, flash, and four paks in one .mpk; then a .mpk with only pak 1 in
 * use, the others formatted. */
static void g64_files(g64_file out[5]) {
    static const char *const TAILS[] = { ".eep", ".sra", ".fla", ".mpk" };
    static const size_t LENS[] = { N64_EEPROM_MAX, N64_SRAM_SIZE, N64_FLASH_SIZE, N64_PAKS * N64_PAK_SIZE };
    for (size_t i = 0; i < 4; i++) {
        out[i].tail = TAILS[i];
        out[i].len = LENS[i];
        out[i].g64 = (uint8_t *)malloc(LENS[i]);
        out[i].m64p = (uint8_t *)malloc(LENS[i]);
    }
    memset(out[0].g64, 0xFF, N64_EEPROM_MAX);
    pattern(out[0].g64, N64_EEPROM_4K, 0x11);
    pattern(out[1].g64, N64_SRAM_SIZE, 0x22);
    pattern(out[2].g64, N64_FLASH_SIZE, 0x33);
    for (size_t p = 0; p < N64_PAKS; p++) used_pak(out[3].g64 + p * N64_PAK_SIZE, (uint8_t)(0x50 + p));
    out[4] = out[3];
    out[4].g64 = (uint8_t *)malloc(N64_PAKS * N64_PAK_SIZE);
    out[4].m64p = (uint8_t *)malloc(N64_PAKS * N64_PAK_SIZE);
    used_pak(out[4].g64, 0x50);
    for (size_t p = 1; p < N64_PAKS; p++) n64_pak_formatted(out[4].g64 + p * N64_PAK_SIZE);
    memcpy(out[4].m64p, out[4].g64, N64_PAKS * N64_PAK_SIZE);
    for (size_t i = 0; i < 4; i++) memcpy(out[i].m64p, out[i].g64, LENS[i]);
    n64_swap32(out[1].m64p, N64_SRAM_SIZE);
    n64_swap32(out[2].m64p, N64_FLASH_SIZE);
}

static void g64_files_free(g64_file f[5]) {
    for (size_t i = 0; i < 5; i++) {
        free(f[i].g64);
        free(f[i].m64p);
    }
}

static sigil_sync_result *collect_layout(mem_root *root, const char *layout) {
    game g;
    make_game(&g, root, layout);
    sigil_sync_result *r = NULL;
    if (sigil_collect(&g.req, &r) != SIGIL_OK) {
        sigil_sync_result_free(r);
        r = NULL;
    }
    return r;
}

static int restore_layout(mem_root *root, const char *layout, const sigil_sync_result *unit) {
    game g;
    make_game(&g, root, layout);
    stored_as(&g, unit->artifact);
    sigil_sync_result *r = NULL;
    int rc = sigil_restore(&g.req, unit->data, unit->len, &r);
    sigil_sync_result_free(r);
    return rc;
}

static bool holds(mem_root *root, const char *path, const uint8_t *want, size_t len) {
    mem_file *f = root_find(root, path);
    return f && f->len == len && memcmp(f->data, want, len) == 0;
}

/* Gopher64's files collect into the unit mupen64plus's give; that unit
 * restores to mupen64plus with SRAM and flash word-swapped, and the unit
 * mupen64plus's files give restores to Gopher64 as the files it began as,
 * named saves/{name}-{SHA-256}. Each type alone does the same as a lone
 * unit. */
static void check_gopher64_round_trip(void) {
    g64_file f[5];
    g64_files(f);
    for (size_t only = 0; only <= 4; only++) {
        char where[64], path[SIGIL_SAVE_PATH_MAX];
        snprintf(where, sizeof(where), "gopher64 %s", only < 4 ? f[only].tail : "all four");
        mem_root g64 = {0}, m64p = {0}, back = {0};
        const g64_file *files[4] = { &f[0], &f[1], &f[2], only == 3 ? &f[4] : &f[3] };
        for (size_t i = 0; i < 4; i++) {
            if (only < 4 && i != only) continue;
            snprintf(path, sizeof(path), G64 "%s", files[i]->tail);
            root_put(&g64, path, files[i]->g64, files[i]->len);
        }
        sigil_sync_result *unit = collect_layout(&g64, "gopher64");
        if (!unit || unit->shape != (only < 4 ? SIGIL_SAVE_SHAPE_SINGLE : SIGIL_SAVE_SHAPE_MULTI)) {
            fail(where, "collect from Gopher64's files");
        } else if (restore_layout(&m64p, "mupen64plus_standalone", unit) != SIGIL_OK) {
            fail(where, "restore to mupen64plus");
        } else {
            for (size_t i = 0; i < 4; i++) {
                if (only < 4 && i != only) continue;
                snprintf(path, sizeof(path), M64P "%s", files[i]->tail);
                if (!holds(&m64p, path, files[i]->m64p, files[i]->len)) {
                    fprintf(stderr, "  %s\n", path);
                    fail(where, "mupen64plus's file isn't the save as mupen64plus keeps it");
                }
            }
            sigil_sync_result *again = collect_layout(&m64p, "mupen64plus_standalone");
            if (!again || strcmp(again->identity_hash, unit->identity_hash) != 0) {
                fail(where, "mupen64plus's files give another unit than Gopher64's");
            } else if (restore_layout(&back, "gopher64", again) != SIGIL_OK) {
                fail(where, "restore to Gopher64");
            } else {
                size_t want = only < 4 ? 1 : 4;
                if (back.count != want) fail(where, "restore to Gopher64 wrote another set of files");
                for (size_t i = 0; i < 4; i++) {
                    if (only < 4 && i != only) continue;
                    snprintf(path, sizeof(path), G64 "%s", files[i]->tail);
                    if (!holds(&back, path, files[i]->g64, files[i]->len)) {
                        fprintf(stderr, "  %s\n", path);
                        fail(where, "Gopher64's file didn't come back as it began");
                    }
                }
            }
            sigil_sync_result_free(again);
        }
        sigil_sync_result_free(unit);
        root_free(&g64);
        root_free(&m64p);
        root_free(&back);
    }
    g64_files_free(f);
}

/* Units from other layouts restore to Gopher64 with SRAM and flash in bus
 * order: a libretro .srm's zip, the neutral sram member, an earlier sigil's
 * raw mupen64plus .sra, and a zip of mupen64plus's files from before sigil.
 * A 0x200 EEPROM goes to Gopher64 at 0x800, padded with 0xFF. */
static void check_units_to_gopher64(void) {
    g64_file f[5];
    g64_files(f);

    uint8_t *blob = blank_srm();
    memcpy(blob + AT_SRAM, f[1].m64p, N64_SRAM_SIZE);
    memcpy(blob + AT_FLASH, f[2].m64p, N64_FLASH_SIZE);
    sigil_sync_result *zip = collect_srm(blob);
    mem_root root = {0};
    if (!zip || restore_layout(&root, "gopher64", zip) != SIGIL_OK || !holds(&root, G64 ".sra", f[1].g64, N64_SRAM_SIZE) ||
        !holds(&root, G64 ".fla", f[2].g64, N64_FLASH_SIZE) || root.count != 2) {
        fail("srm unit to gopher64", "SRAM and flash aren't in bus order");
    }
    sigil_sync_result_free(zip);
    root_free(&root);
    free(blob);

    static const char *const SRAM_NAMES[] = { "sram", "Game (USA).sra" };
    const uint8_t *const SRAM_BYTES[] = { f[1].g64, f[1].m64p };
    for (size_t n = 0; n < COUNT(SRAM_NAMES); n++) {
        mem_root one = {0};
        game g;
        make_game(&g, &one, "gopher64");
        stored_as(&g, SRAM_NAMES[n]);
        sigil_sync_result *r = NULL;
        if (sigil_restore(&g.req, SRAM_BYTES[n], N64_SRAM_SIZE, &r) != SIGIL_OK ||
            !holds(&one, G64 ".sra", f[1].g64, N64_SRAM_SIZE)) {
            fprintf(stderr, "  %s\n", SRAM_NAMES[n]);
            fail("lone sram to gopher64", "SRAM isn't in bus order");
        }
        sigil_sync_result_free(r);
        root_free(&one);
    }

    sigil_zip_member files[2] = {
        { .name = M64P ".sra", .data = f[1].m64p, .len = N64_SRAM_SIZE },
        { .name = M64P ".eep", .data = f[0].g64, .len = N64_EEPROM_4K },
    };
    uint8_t *old = NULL;
    size_t old_len = 0;
    mem_root from_zip = {0};
    game g;
    make_game(&g, &from_zip, "gopher64");
    stored_as(&g, "Game (USA).zip");
    sigil_sync_result *r = NULL;
    if (sigil_zip_store(files, 2, &old, &old_len) != SIGIL_OK || sigil_restore(&g.req, old, old_len, &r) != SIGIL_OK ||
        !holds(&from_zip, G64 ".sra", f[1].g64, N64_SRAM_SIZE) || !holds(&from_zip, G64 ".eep", f[0].g64, N64_EEPROM_MAX)) {
        fail("zip of mupen64plus files to gopher64", "SRAM in bus order and EEPROM at 0x800");
    }
    sigil_sync_result_free(r);
    root_free(&from_zip);
    free(old);

    mem_root eep = {0};
    make_game(&g, &eep, "gopher64");
    stored_as(&g, "eeprom");
    r = NULL;
    if (sigil_restore(&g.req, f[0].g64, N64_EEPROM_4K, &r) != SIGIL_OK || !holds(&eep, G64 ".eep", f[0].g64, N64_EEPROM_MAX)) {
        fail("4 Kbit eeprom to gopher64", "Gopher64's .eep is 0x800, padded with 0xFF");
    }
    sigil_sync_result_free(r);
    root_free(&eep);
    g64_files_free(f);
}

/* A new Gopher64 file takes the name Gopher64 spells for the ROM, whatever
 * another file there is named, and a file of another ROM's hash stays as
 * it is; a result from before the Gopher64 fields spells none, so restore
 * refuses naming the member. */
static void check_gopher64_names(void) {
    uint8_t sram[N64_SRAM_SIZE];
    pattern(sram, sizeof(sram), 0x21);
    mem_root beside = {0};
    uint8_t eep[N64_EEPROM_MAX];
    memset(eep, 0xFF, sizeof(eep));
    pattern(eep, N64_EEPROM_4K, 0x10);
    root_put(&beside, "saves/Other Name-" SHA256 ".eep", eep, sizeof(eep));
    uint8_t other[N64_SRAM_SIZE];
    pattern(other, sizeof(other), 0x77);
    root_put(&beside, OTHER_ROM ".sra", other, sizeof(other));
    game g;
    make_game(&g, &beside, "gopher64");
    stored_as(&g, "sram");
    sigil_sync_result *r = NULL;
    if (sigil_restore(&g.req, sram, sizeof(sram), &r) != SIGIL_OK || !holds(&beside, G64 ".sra", sram, sizeof(sram)) ||
        !holds(&beside, "saves/Other Name-" SHA256 ".eep", eep, sizeof(eep)) ||
        !holds(&beside, OTHER_ROM ".sra", other, sizeof(other)) || beside.count != 3) {
        fail("gopher64 beside other files", "the new file isn't named as Gopher64 names it");
    }
    sigil_sync_result_free(r);
    root_free(&beside);

    mem_root old = {0};
    make_game(&g, &old, "gopher64");
    g.result.struct_version = SIGIL_RESULT_V4;
    stored_as(&g, "sram");
    r = NULL;
    if (sigil_restore(&g.req, sram, sizeof(sram), &r) != SIGIL_ERR_NO_TARGET || !r || strcmp(r->problem, "sram") != 0 ||
        old.writes) {
        fail("gopher64 from a v4 result", "a file sigil can't name wasn't refused");
    }
    sigil_sync_result_free(r);
    root_free(&old);
}

int main(void) {
    check_collect_lone();
    check_two_types_zip();
    check_restore_by_name();
    check_pak_or_sram();
    check_paks_or_flash();
    check_lone_touches_its_type();
    check_other_sizes();
    check_other_decoration();
    check_project64_files();
    check_gopher64_round_trip();
    check_units_to_gopher64();
    check_gopher64_names();
    printf("n64 sync: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
