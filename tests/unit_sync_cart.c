// SPDX-License-Identifier: MPL-2.0
/* What the cartridge converters share (sync_cart.c and the suffix tests in
 * sigil_util.h), through collect and restore: each converter names its unit
 * for the content with its own extension, the file is the row's primary
 * member, an empty file holds no save, N64 takes an emulator file's
 * extension in either case, and a zipped unit's members reach the converter
 * in order, hashed as RomM hashes a zip. */
#include "legacy_units.h"
#include "sync_internal.h"
#include <stdio.h>

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    const char        *ids[1];
} game;

static void make_game(game *g, mem_root *root, const char *platform, const char *layout, const char *content,
                      uint32_t features) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V4;
    g->result.platform = sigil_platform_from_slug(platform);
    g->result.features = features;
    snprintf(g->result.title_id, sizeof(g->result.title_id), "%s", "NXXE");
    snprintf(g->result.n64_header, sizeof(g->result.n64_header), "%s", "GAME");
    g->ids[0] = "NXXE";
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = layout;
    g->req.save.platform = platform;
    g->req.save.content_path = content;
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
}

static sigil_sync_result *collect(mem_root *root, const char *platform, const char *layout, const char *content,
                                  uint32_t features) {
    game g;
    make_game(&g, root, platform, layout, content, features);
    sigil_sync_result *r = NULL;
    if (sigil_collect(&g.req, &r) != SIGIL_OK) {
        sigil_sync_result_free(r);
        return NULL;
    }
    return r;
}

static int restore(mem_root *root, const char *platform, const char *layout, const char *content, const uint8_t *unit,
                   size_t len) {
    game g;
    make_game(&g, root, platform, layout, content, 0);
    sigil_sync_result *w = NULL;
    int rc = sigil_restore(&g.req, unit, len, &w);
    sigil_sync_result_free(w);
    return rc;
}

/* Each converter's unit is named for the content: GB's RAM .srm, also on a
 * clock cart with no clock file, N64's .zip, DS's and the Sega carts' .srm. */
static void check_names(void) {
    static const struct {
        const char *platform, *layout, *content, *file;
        size_t      len;
        uint32_t    features;
        const char *artifact;
    } CASES[] = {
        { "gb", "gambatte", "Game.gb", "Game.srm", 0x2000, 0, "Game.srm" },
        { "gb", "gambatte", "Game.gb", "Game.srm", 0x2000, SIGIL_FEATURE_RTC, "Game.srm" },
        { "n64", "mupen64plus_next", "Game (USA).z64", "Game (USA).srm", 0x48800, 0, "Game (USA).zip" },
        { "nds", "melonds", "Game.nds", "Game.sav", 0x10000, 0, "Game.srm" },
        { "genesis", "genesis_plus_gx", "Game.md", "Game.srm", 0x400, 0, "Game.srm" },
    };
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        uint8_t *data = (uint8_t *)malloc(CASES[i].len);
        memset(data, 0x22, CASES[i].len);
        mem_root root = {0};
        root_put(&root, CASES[i].file, data, CASES[i].len);
        sigil_sync_result *r = collect(&root, CASES[i].platform, CASES[i].layout, CASES[i].content, CASES[i].features);
        if (!r || !r->data || strcmp(r->artifact, CASES[i].artifact) != 0) {
            fail(CASES[i].artifact, "the unit is named for the content with the converter's extension");
        }
        sigil_sync_result_free(r);
        root_free(&root);
        free(data);
    }
}

/* An empty file, or a DeSmuME .dsv of its footer alone, holds no save. */
static void check_empty(void) {
    static const char NOTE[] = "|<--Snip above here to create a raw sav by excluding this DeSmuME savedata footer:";
    static const char COOKIE[] = "|-DESMUME SAVE-|";
    uint8_t footer[sizeof(NOTE) - 1 + 24 + sizeof(COOKIE) - 1];
    memset(footer, 0, sizeof(footer));
    memcpy(footer, NOTE, sizeof(NOTE) - 1);
    memcpy(footer + sizeof(NOTE) - 1 + 24, COOKIE, sizeof(COOKIE) - 1);
    static const struct { const char *platform, *layout, *content, *file; bool footer; } CASES[] = {
        { "nds", "melonds", "Game.nds", "Game.sav", false },
        { "nds", "desmume", "Game.nds", "Game.dsv", true },
        { "genesis", "picodrive", "Game.md", "Game.srm", false },
    };
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        mem_root root = {0};
        if (CASES[i].footer) root_put(&root, CASES[i].file, footer, sizeof(footer));
        else root_put(&root, CASES[i].file, (const uint8_t *)"", 0);
        sigil_sync_result *r = collect(&root, CASES[i].platform, CASES[i].layout, CASES[i].content, 0);
        if (!r || r->data || r->identity_hash[0]) fail(CASES[i].file, "holds no save");
        sigil_sync_result_free(r);
        root_free(&root);
    }
}

/* N64 takes an emulator file's extension in either case; another extension is refused. */
static void check_n64_case(void) {
    static const char *const NAMES[][1] = { { "GAME.EEP" }, { "game.eep" }, { "GAME.TXT" } };
    uint8_t eep[0x200];
    memset(eep, 0x33, sizeof(eep));
    uint8_t *data[1] = { eep };
    size_t lens[1] = { sizeof(eep) };
    for (size_t i = 0; i < 3; i++) {
        size_t zip_len = 0;
        uint8_t *zip = legacy_zip(NAMES[i], data, lens, 1, &zip_len);
        mem_root root = {0};
        int want = i < 2 ? SIGIL_OK : SIGIL_ERR_UNSUPPORTED_FORMAT;
        if (restore(&root, "n64", "mupen64plus_next", "Game (USA).z64", zip, zip_len) != want) {
            fail(NAMES[i][0], i < 2 ? "an EEPROM file restores whatever the case" : "refused");
        }
        root_free(&root);
        free(zip);
    }
}

/* mupen64plus with none of the game's files there: restore names the save
 * from the goodname the request carries, and without one has nowhere to
 * write it. */
static void check_m64p_first_save(void) {
    static const char *const NAMES[1] = { "GAME.EEP" };
    uint8_t eep[0x200];
    memset(eep, 0x33, sizeof(eep));
    uint8_t *data[1] = { eep };
    size_t lens[1] = { sizeof(eep) };
    size_t zip_len = 0;
    uint8_t *zip = legacy_zip(NAMES, data, lens, 1, &zip_len);
    static const struct { const char *goodname; int rc; const char *file; } CASES[] = {
        { "Game (U) [!]", SIGIL_OK, "Game (U) [!]-ABCDEF01.eep" },
        { "GAME (unknown rom)", SIGIL_OK, "GAME-ABCDEF01.eep" },
        { NULL, SIGIL_ERR_NO_TARGET, NULL },
    };
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        mem_root root = {0};
        game g;
        make_game(&g, &root, "n64", "mupen64plus_standalone", "Game (USA).z64", 0);
        snprintf(g.result.n64_md5, sizeof(g.result.n64_md5), "%s", "ABCDEF0123456789ABCDEF0123456789");
        g.req.save.n64_goodname = CASES[i].goodname;
        sigil_sync_result *w = NULL;
        int rc = sigil_restore(&g.req, zip, zip_len, &w);
        mem_file *f = CASES[i].file ? root_find(&root, CASES[i].file) : NULL;
        bool written = f && f->len >= sizeof(eep) && memcmp(f->data, eep, sizeof(eep)) == 0;
        if (rc != CASES[i].rc || (CASES[i].file ? !written || root.count != 1 : root.writes != 0)) {
            fprintf(stderr, "  rc %d, problem '%s', %zu files:\n", rc, w ? w->problem : "", root.count);
            for (size_t k = 0; k < root.count; k++) fprintf(stderr, "    %s (%zu bytes)\n", root.files[k].path, root.files[k].len);
            fail(CASES[i].goodname ? CASES[i].goodname : "no goodname",
                 CASES[i].file ? "the eeprom goes in the file mupen64plus names" : "SIGIL_ERR_NO_TARGET, nothing written");
        }
        sigil_sync_result_free(w);
        root_free(&root);
    }
    free(zip);
}

/* The file is the row's primary member, never a sidecar: on the fbneo row,
 * which has no platform and so serves these carts too, collect takes no save
 * from fbneo/{romset}.nv alone, and restore writes fbneo/{romset}.fs. */
static void check_primary_member(void) {
    static const struct { const char *platform, *content, *primary, *sidecar; } CASES[] = {
        { "genesis", "Game.md", "fbneo/Game.fs", "fbneo/Game.nv" },
        { "nds", "Game.nds", "fbneo/Game.fs", "fbneo/Game.nv" },
    };
    uint8_t side[0x40], save[0x2000];
    memset(side, 0x11, sizeof(side));
    memset(save, 0x22, sizeof(save));
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        mem_root root = {0};
        root_put(&root, CASES[i].sidecar, side, sizeof(side));
        sigil_sync_result *r = collect(&root, CASES[i].platform, "fbneo", CASES[i].content, 0);
        if (!r || r->data) fail(CASES[i].platform, "collect takes no save from the sidecar alone");
        sigil_sync_result_free(r);
        mem_file *p = NULL, *n = NULL;
        if (restore(&root, CASES[i].platform, "fbneo", CASES[i].content, save, sizeof(save)) != SIGIL_OK ||
            !(p = root_find(&root, CASES[i].primary)) || p->len != sizeof(save) || memcmp(p->data, save, sizeof(save)) ||
            !(n = root_find(&root, CASES[i].sidecar)) || n->len != sizeof(side) || memcmp(n->data, side, sizeof(side))) {
            fail(CASES[i].platform, "restore writes the primary file and leaves the sidecar as it was");
        }
        root_free(&root);
    }
}

static void check_suffixes(void) {
    if (!sigil_ends_with("Game.srm", ".srm") || sigil_ends_with("Game.SRM", ".srm") || sigil_ends_with("srm", ".srm") ||
        sigil_ends_with(NULL, ".srm")) {
        fail("sigil_ends_with", "byte for byte, false for a shorter or NULL name");
    }
    if (!sigil_ends_with_nocase("Game.XISO.ISO", ".xiso.iso") || sigil_ends_with_nocase("Game.iso", ".xiso.iso") ||
        sigil_ends_with_nocase(NULL, ".iso")) {
        fail("sigil_ends_with_nocase", "letters without case, false for a shorter or NULL name");
    }
}

/* What a converter's take saw of a zipped unit's members. */
typedef struct {
    size_t calls;
    char   names[4][32];
    size_t lens[4];
    size_t refuse_at;   /* the call that refuses, from 0; 4 for none */
} taker;

static int take(void *ctx, const sigil_zip_member *m) {
    taker *t = (taker *)ctx;
    size_t i = t->calls++;
    if (i < 4) {
        snprintf(t->names[i], sizeof(t->names[i]), "%s", m->name);
        t->lens[i] = m->len;
    }
    return i == t->refuse_at ? SIGIL_ERR_UNSUPPORTED_FORMAT : SIGIL_OK;
}

/* GB, N64 and GBA read a zipped unit through sigil_sync_cart_read_zip: each
 * member reaches the converter in the zip's order; a refusal stops the read
 * and names its member in problem; the shape stays the caller's. The unit's
 * content hash is RomM's over every member (RomM's rule, computed with
 * Python's hashlib: the MD5 of
 * "clock.rtc:d41d8cd98f00b204e9800998ecf8427e\nsave.sram:900150983cd24fb0d6963f7d28e17f72"). */
static void check_read_zip(void) {
    static const char *const NAMES[] = { "save.sram", "clock.rtc", "notes.txt" };
    uint8_t *data[3] = { (uint8_t *)"abc", (uint8_t *)"", (uint8_t *)"x" };
    size_t lens[3] = { 3, 0, 1 };
    size_t zip_len = 0;
    uint8_t *zip = legacy_zip(NAMES, data, lens, 2, &zip_len);
    sigil_sync_result r;
    memset(&r, 0, sizeof(r));
    r.shape = 77;
    taker t = { 0, { { 0 } }, { 0 }, 4 };
    int rc = zip ? sigil_sync_cart_read_zip(zip, zip_len, 64, take, &t, &r) : SIGIL_ERR_OOM;
    if (rc != SIGIL_OK || t.calls != 2 || strcmp(t.names[0], "save.sram") || strcmp(t.names[1], "clock.rtc") ||
        t.lens[0] != 3 || t.lens[1] != 0) {
        fail("zipped unit", "every member reaches the converter in order");
    }
    if (r.problem[0] || r.shape != 77) fail("zipped unit", "no problem, the caller's shape");
    char hash[33] = "";
    if (!zip || sigil_content_hash_mem(zip, zip_len, hash) != SIGIL_OK ||
        strcmp(hash, "6d731c07bd8148601064e4434951f803") != 0) {
        fail("zipped unit", "RomM's content hash over every member");
    }
    free(zip);

    zip = legacy_zip(NAMES, data, lens, 3, &zip_len);
    memset(&r, 0, sizeof(r));
    taker refused = { 0, { { 0 } }, { 0 }, 1 };
    rc = zip ? sigil_sync_cart_read_zip(zip, zip_len, 64, take, &refused, &r) : SIGIL_ERR_OOM;
    if (rc != SIGIL_ERR_UNSUPPORTED_FORMAT || refused.calls != 2 || strcmp(r.problem, "clock.rtc") != 0 ||
        r.content_hash[0]) {
        fail("zipped unit, a member refused", "the read stops there and names it in problem");
    }
    free(zip);

    static const uint8_t NOT_A_ZIP[] = { 'P', 'K', 3, 4, 0, 0, 0, 0 };
    memset(&r, 0, sizeof(r));
    taker none = { 0, { { 0 } }, { 0 }, 4 };
    if (sigil_sync_cart_read_zip(NOT_A_ZIP, sizeof(NOT_A_ZIP), 64, take, &none, &r) == SIGIL_OK || none.calls) {
        fail("a broken zip", "refused before any member reaches the converter");
    }
}

int main(void) {
    check_names();
    check_empty();
    check_n64_case();
    check_m64p_first_save();
    check_primary_member();
    check_suffixes();
    check_read_zip();
    printf("cart sync: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
