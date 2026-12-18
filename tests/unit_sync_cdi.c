// SPDX-License-Identifier: MPL-2.0
/* CD-i saves through collect and restore: OpenCDi's {stem}.srm and SAME
 * CDi's cdimono1/mk48t08 hold the same 8 KiB NVRAM, which is the unit;
 * restore writes it unchanged to either emulator's file. The clock's eight
 * bytes at the end are left out of the identity. */
#include "legacy_units.h"
#include <stdio.h>

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

#define NVRAM 8192u
#define CLOCK 8184u
#define SAME  "same_cdi/nvram/Game/cdimono1/mk48t08"

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    const char        *ids[1];
} game;

static void make_game(game *g, mem_root *root, const char *layout, const char *platform) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V4;
    g->ids[0] = "Game";
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = layout;
    g->req.save.platform = platform;
    g->req.save.content_path = "Game.chd";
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

static int collect_rc(mem_root *root, const char *layout, sigil_sync_result **out) {
    game g;
    make_game(&g, root, layout, "cdi");
    *out = NULL;
    return sigil_collect(&g.req, out);
}

static sigil_sync_result *collect(mem_root *root, const char *layout) {
    sigil_sync_result *r = NULL;
    if (collect_rc(root, layout, &r) != SIGIL_OK) {
        sigil_sync_result_free(r);
        return NULL;
    }
    return r;
}

static int restore_as(mem_root *root, const char *layout, const char *platform, const uint8_t *unit, size_t len,
                      bool overwrite, int *shape) {
    game g;
    make_game(&g, root, layout, platform);
    g.req.overwrite_local = overwrite;
    sigil_sync_result *w = NULL;
    int rc = sigil_restore(&g.req, unit, len, &w);
    if (shape) *shape = w ? w->shape : -1;
    sigil_sync_result_free(w);
    return rc;
}

static int restore(mem_root *root, const char *layout, const uint8_t *unit, size_t len, bool overwrite) {
    return restore_as(root, layout, "cdi", unit, len, overwrite, NULL);
}

/* An NVRAM image with every byte set, the clock's included. */
static uint8_t *nvram_of(uint8_t seed) {
    uint8_t *b = (uint8_t *)malloc(NVRAM);
    for (size_t i = 0; i < NVRAM; i++) b[i] = (uint8_t)(i * 31 + seed + (i >> 8));
    return b;
}

static bool holds(mem_root *root, const char *path, const uint8_t *data) {
    mem_file *f = root_find(root, path);
    return f && f->len == NVRAM && memcmp(f->data, data, NVRAM) == 0;
}

/* OpenCDi's file is the unit; restore for SAME CDi writes it to SAME CDi's
 * file unchanged; that collects back to the same unit and restores to
 * OpenCDi's file. */
static void check_round_trip(void) {
    uint8_t *nvram = nvram_of(1);
    char identity[33], content[33];
    sigil_md5_of(nvram, CLOCK, identity);
    sigil_md5_of(nvram, NVRAM, content);

    mem_root opencdi = {0};
    root_put(&opencdi, "Game.srm", nvram, NVRAM);
    sigil_sync_result *r = collect(&opencdi, "opencdi");
    if (!r || r->len != NVRAM || memcmp(r->data, nvram, NVRAM) != 0 || r->shape != SIGIL_SAVE_SHAPE_SINGLE ||
        strcmp(r->artifact, "Game.srm") != 0 || strcmp(r->identity_hash, identity) != 0 ||
        strcmp(r->content_hash, content) != 0) {
        fail("opencdi", "the .srm collects as the NVRAM, its identity without the clock");
    }

    mem_root same = {0};
    if (!r || restore(&same, "same_cdi", r->data, r->len, true) != SIGIL_OK || !holds(&same, SAME, nvram) ||
        same.count != 1) {
        fail("same_cdi", "restore writes SAME CDi's file, unchanged");
    }
    sigil_sync_result *back = collect(&same, "same_cdi");
    if (!back || back->len != NVRAM || memcmp(back->data, nvram, NVRAM) != 0 ||
        strcmp(back->identity_hash, identity) != 0 || strcmp(back->artifact, "Game.srm") != 0) {
        fail("same_cdi", "SAME CDi's file collects as the same unit");
    }
    mem_root again = {0};
    if (!back || restore(&again, "opencdi", back->data, back->len, true) != SIGIL_OK ||
        !holds(&again, "Game.srm", nvram) || again.count != 1) {
        fail("opencdi", "the SAME CDi unit restores to OpenCDi's .srm");
    }
    if (restore_as(&again, "opencdi", "philips-cd-i", nvram, NVRAM, true, NULL) != SIGIL_OK) {
        fail("philips-cd-i", "RomM's slug names the CD-i");
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(back);
    root_free(&opencdi);
    root_free(&same);
    root_free(&again);
    free(nvram);
}

/* Both emulators set the clock when a game starts: a tick changes the
 * content and not the identity; a byte before the clock changes both. */
static void check_clock(void) {
    uint8_t *nvram = nvram_of(2);
    mem_root root = {0};
    root_put(&root, "Game.srm", nvram, NVRAM);
    sigil_sync_result *before = collect(&root, "opencdi");
    nvram[CLOCK + 1] ^= 0x01;
    root_put(&root, "Game.srm", nvram, NVRAM);
    sigil_sync_result *tick = collect(&root, "opencdi");
    nvram[CLOCK - 1] ^= 0x01;
    root_put(&root, "Game.srm", nvram, NVRAM);
    sigil_sync_result *saved = collect(&root, "opencdi");
    if (!before || !tick || !saved || strcmp(before->identity_hash, tick->identity_hash) != 0 ||
        strcmp(before->content_hash, tick->content_hash) == 0) {
        fail("clock", "a tick keeps the identity and changes the content");
    }
    if (before && saved && strcmp(before->identity_hash, saved->identity_hash) == 0) {
        fail("clock", "the last byte before the clock is part of the identity");
    }
    sigil_sync_result_free(before);
    sigil_sync_result_free(tick);
    sigil_sync_result_free(saved);
    root_free(&root);
    free(nvram);
}

/* SAME CDi's NVRAM folder zipped, as clients uploaded the folder before
 * sigil, restores to either emulator's file; a zip of anything else, or of
 * more than the one file, is refused. */
static void check_folder_zip(void) {
    uint8_t *nvram = nvram_of(3);
    const char *names[] = { "Game/cdimono1/mk48t08" };
    uint8_t *data[] = { nvram, nvram };
    size_t lens[] = { NVRAM, NVRAM };
    size_t zip_len = 0;
    uint8_t *zip = legacy_zip(names, data, lens, 1, &zip_len);
    mem_root root = {0};
    int shape = -1;
    if (!zip || restore_as(&root, "opencdi", "cdi", zip, zip_len, true, &shape) != SIGIL_OK ||
        !holds(&root, "Game.srm", nvram) || shape != SIGIL_SAVE_SHAPE_FOLDER) {
        fail("folder zip", "SAME CDi's zipped folder restores to OpenCDi's .srm");
    }
    if (!zip || restore(&root, "same_cdi", zip, zip_len, true) != SIGIL_OK || !holds(&root, SAME, nvram)) {
        fail("folder zip", "and to SAME CDi's file");
    }
    free(zip);

    const char *other[] = { "Game/cdimono1/other" };
    zip = legacy_zip(other, data, lens, 1, &zip_len);
    mem_root none = {0};
    if (!zip || restore(&none, "opencdi", zip, zip_len, true) != SIGIL_ERR_UNSUPPORTED_FORMAT || none.count) {
        fail("other zip", "a zip of another file is refused");
    }
    free(zip);

    const char *two[] = { "Game/cdimono1/mk48t08", "Other/cdimono1/mk48t08" };
    zip = legacy_zip(two, data, lens, 2, &zip_len);
    if (!zip || restore(&none, "opencdi", zip, zip_len, true) != SIGIL_ERR_UNSUPPORTED_FORMAT || none.count) {
        fail("two files", "a zip of two NVRAMs is refused");
    }
    free(zip);
    root_free(&root);
    root_free(&none);
    free(nvram);
}

/* Only the 8 KiB NVRAM is read: a unit or a local file of another size is
 * refused, and the local file is left alone. An empty
 * file holds no save. */
static void check_sizes(void) {
    uint8_t *big = (uint8_t *)calloc(1, 4 * NVRAM);
    mem_root root = {0};
    if (restore(&root, "opencdi", big, 4 * NVRAM, true) != SIGIL_ERR_UNSUPPORTED_FORMAT || root.count) {
        fail("32 KiB unit", "refused");
    }
    if (restore(&root, "opencdi", big, NVRAM - 1, true) != SIGIL_ERR_UNSUPPORTED_FORMAT || root.count) {
        fail("short unit", "refused");
    }
    if (restore(&root, "opencdi", (const uint8_t *)"", 0, true) != SIGIL_ERR_NOT_FOUND) {
        fail("empty unit", "holds no save");
    }

    root_put(&root, "Game.srm", big, 4 * NVRAM);
    sigil_sync_result *r = NULL;
    if (collect_rc(&root, "opencdi", &r) != SIGIL_ERR_UNSUPPORTED_FORMAT) fail("32 KiB file", "collect refuses it");
    sigil_sync_result_free(r);
    uint8_t *nvram = nvram_of(4);
    mem_file *f = NULL;
    if (restore(&root, "opencdi", nvram, NVRAM, true) != SIGIL_ERR_UNSUPPORTED_FORMAT ||
        !(f = root_find(&root, "Game.srm")) || f->len != 4 * NVRAM) {
        fail("32 KiB file", "restore leaves a file it can't read alone");
    }

    mem_root empty = {0};
    root_put(&empty, "Game.srm", (const uint8_t *)"", 0);
    r = collect(&empty, "opencdi");
    if (!r || r->data || r->identity_hash[0]) fail("empty file", "holds no save");
    sigil_sync_result_free(r);
    root_free(&root);
    root_free(&empty);
    free(big);
    free(nvram);
}

/* A save changed on disk since the last sync isn't replaced unless asked;
 * one that differs only in its clock is the same save. */
static void check_conflict(void) {
    uint8_t *ours = nvram_of(5), *theirs = nvram_of(5);
    theirs[0] ^= 0xFF;
    mem_root root = {0};
    root_put(&root, SAME, ours, NVRAM);
    if (restore(&root, "same_cdi", theirs, NVRAM, false) != SIGIL_ERR_CONFLICT || !holds(&root, SAME, ours)) {
        fail("conflict", "a changed local save refuses the restore and stays");
    }
    if (restore(&root, "same_cdi", theirs, NVRAM, true) != SIGIL_OK || !holds(&root, SAME, theirs)) {
        fail("conflict", "overwrite_local replaces it");
    }
    uint8_t *ticked = nvram_of(5);
    ticked[0] ^= 0xFF;
    ticked[CLOCK + 2] ^= 0x11;
    if (restore(&root, "same_cdi", ticked, NVRAM, false) != SIGIL_OK || !holds(&root, SAME, ticked)) {
        fail("clock only", "a save differing in its clock alone restores without a conflict");
    }
    root_free(&root);
    free(ours);
    free(theirs);
    free(ticked);
}

int main(void) {
    check_round_trip();
    check_clock();
    check_folder_zip();
    check_sizes();
    check_conflict();
    printf("cdi sync: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
