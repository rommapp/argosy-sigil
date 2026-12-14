// SPDX-License-Identifier: MPL-2.0
/* CD-i sync against NVRAM files OpenCDi and SAME CDi wrote: each emulator's
 * file is the unit, a save crosses to the other emulator's file byte for byte
 * and collects back to the same unit, a new game save is a new unit, and two
 * starts of a game that differ only in the clock are the same unit. */
#include "save_corpus.h"
#include "legacy_units.h"

#define TEST_SKIP 77
#define NVRAM 8192u

#define WOG         "Zelda - The Wand of Gamelon (USA).chd"
#define WOG_SRM     "Zelda - The Wand of Gamelon (USA).srm"
#define WOG_SAME    "same_cdi/nvram/Zelda - The Wand of Gamelon (USA)/cdimono1/mk48t08"
#define HOTEL       "Hotel Mario (Europe).chd"
#define HOTEL_SRM   "Hotel Mario (Europe).srm"

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

static corpus_table g_cdi;
static int g_ran = 0;

/* True, counting one more check that ran, when each sample named (b may be
 * NULL) is on disk, so each check runs on its own samples and skips
 * without them. */
static bool have(const char *a, const char *b) {
    if (!corpus_present(&g_cdi, "cdi", a) || (b && !corpus_present(&g_cdi, "cdi", b))) return false;
    g_ran++;
    return true;
}

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    const char        *ids[1];
} game;

static void make_game(game *g, mem_root *root, const char *layout, const char *content) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V4;
    g->ids[0] = content;
    g->req.struct_version = SIGIL_SYNC_REQUEST_V1;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = layout;
    g->req.save.platform = "philips-cd-i";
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

static sigil_sync_result *collect(mem_root *root, const char *layout, const char *content) {
    game g;
    make_game(&g, root, layout, content);
    sigil_sync_result *r = NULL;
    if (sigil_collect(&g.req, &r) != SIGIL_OK) {
        sigil_sync_result_free(r);
        return NULL;
    }
    return r;
}

static bool restore(mem_root *root, const char *layout, const char *content, const uint8_t *unit, size_t len) {
    game g;
    make_game(&g, root, layout, content);
    sigil_sync_result *w = NULL;
    int rc = sigil_restore(&g.req, unit, len, &w);
    sigil_sync_result_free(w);
    return rc == SIGIL_OK;
}

static sigil_sync_result *collect_sample(const char *id, const char *layout, const char *content, const char *file) {
    size_t len = 0;
    uint8_t *data = corpus_sample(&g_cdi, "cdi", id, NULL, &len);
    if (!data) return NULL;
    mem_root root = {0};
    root_put(&root, file, data, len);
    sigil_sync_result *r = collect(&root, layout, content);
    if (!r || r->len != NVRAM || len != NVRAM || memcmp(r->data, data, NVRAM) != 0) {
        fail(id, "the emulator's file is the unit");
        sigil_sync_result_free(r);
        r = NULL;
    }
    root_free(&root);
    free(data);
    return r;
}

/* The save one emulator wrote, restored for the other, is the same 8 KiB at
 * the other's file and collects back to the same unit. */
static void check_crossing(const char *id, const char *from, const char *from_file, const char *to,
                           const char *to_file) {
    if (!have(id, NULL)) return;
    sigil_sync_result *a = collect_sample(id, from, WOG, from_file);
    if (!a) return;
    mem_root t = {0};
    mem_file *f = NULL;
    sigil_sync_result *back = NULL;
    if (!restore(&t, to, WOG, a->data, a->len) || !(f = root_find(&t, to_file)) || f->len != NVRAM ||
        memcmp(f->data, a->data, NVRAM) != 0) {
        fail(id, "restore writes the same NVRAM to the other emulator's file");
    } else if (!(back = collect(&t, to, WOG)) || strcmp(back->identity_hash, a->identity_hash) != 0 ||
               strcmp(back->content_hash, a->content_hash) != 0) {
        fail(id, "the other emulator's file collects back to the same unit");
    }
    sigil_sync_result_free(a);
    sigil_sync_result_free(back);
    root_free(&t);
}

/* SAME CDi's own file from no save collects like any other. */
static void check_fresh(const char *id) {
    if (!have(id, NULL)) return;
    sigil_sync_result_free(collect_sample(id, "same_cdi", WOG, WOG_SAME));
}

/* A game saved to another slot is a new unit. */
static void check_new_save(const char *before_id, const char *after_id) {
    if (!have(before_id, after_id)) return;
    sigil_sync_result *one = collect_sample(before_id, "opencdi", WOG, WOG_SRM);
    sigil_sync_result *two = collect_sample(after_id, "same_cdi", WOG, WOG_SAME);
    if (one && two && strcmp(one->identity_hash, two->identity_hash) == 0) {
        fail(after_id, "a new game save changes the identity");
    }
    sigil_sync_result_free(one);
    sigil_sync_result_free(two);
}

/* Two starts of a game that differ only in the clock are one unit. */
static void check_clock_tick(const char *before_id, const char *after_id) {
    if (!have(before_id, after_id)) return;
    sigil_sync_result *b = collect_sample(before_id, "opencdi", HOTEL, HOTEL_SRM);
    sigil_sync_result *a = collect_sample(after_id, "opencdi", HOTEL, HOTEL_SRM);
    if (b && a && strcmp(b->identity_hash, a->identity_hash) != 0) fail(after_id, "a clock tick keeps the identity");
    if (b && a && strcmp(b->content_hash, a->content_hash) == 0) {
        fail(after_id, "a clock tick changes the content hash");
    }
    sigil_sync_result_free(b);
    sigil_sync_result_free(a);
}

int main(void) {
    char path[1024];
    if (corpus_platform_path("cdi", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_cdi) != 0) {
        fprintf(stderr, "SKIP: no cdi manifest\n");
        return TEST_SKIP;
    }
    check_crossing("wog-opencdi", "opencdi", WOG_SRM, "same_cdi", WOG_SAME);
    check_crossing("wog-samecdi", "same_cdi", WOG_SAME, "opencdi", WOG_SRM);
    check_fresh("wog-samecdi-new");
    check_new_save("wog-opencdi", "wog-samecdi");
    check_clock_tick("hotel-mario-opencdi-boot2", "hotel-mario-opencdi-boot3");
    corpus_free(&g_cdi);
    if (!g_ran) {
        fprintf(stderr, "SKIP: no cdi samples present\n");
        return TEST_SKIP;
    }
    printf("cdi sync: %d checks ran, %d failures\n", g_ran, g_fails);
    return corpus_exit(g_fails);
}
