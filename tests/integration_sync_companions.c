// SPDX-License-Identifier: MPL-2.0
/* Companions on a card: a game that reads an earlier title's save carries
 * that save in its own unit. Collect folds the companion's saves into the
 * game's card, outside the game's identity; restore takes every id the unit
 * holds, writing a carried save only where the card holds none of its id;
 * and collect names the other ids on the game's own card. */
#include "save_corpus.h"
#include "legacy_units.h"
#include "card_ps1.h"
#include <stdbool.h>

#define TEST_SKIP 77

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

static corpus_table g_psx;

#define MML2 "SLUS-01334"
#define MML1 "SLUS-00453"
#define MMX  "SLUS-01395"
#define MML2_CUE "Mega Man Legends 2 (USA).cue"
#define MML2_CARD "Mega Man Legends 2 (USA).srm"
#define MML1_CUE "Mega Man Legends (USA).cue"
#define MML1_CARD "Mega Man Legends (USA).srm"

typedef struct {
    sigil_sync_request   req;
    sigil_result         result;
    const char          *ids[2];
    sigil_sync_companion companion;
    const char          *companion_ids[1];
    sigil_save_option    option;
} game;

static void make_game(game *g, mem_root *root, const char *content, const char *id) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V3;
    g->result.platform = SIGIL_PLATFORM_PSX;
    snprintf(g->result.title_id, sizeof(g->result.title_id), "%s", id);
    g->ids[0] = id;
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = "pcsx_rearmed";
    g->req.save.platform = "psx";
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
}

static void with_companion(game *g, const char *id) {
    g->companion_ids[0] = id;
    g->companion.game_ids = g->companion_ids;
    g->companion.game_id_count = 1;
    g->req.companions = &g->companion;
    g->req.companion_count = 1;
}

static void refresh(game *g, mem_root *root) {
    g->req.save.listing = root->listing;
    g->req.save.listing_count = root->count;
}

static void use_state(game *g, const sigil_sync_result *r) {
    g->req.state = r ? r->state : NULL;
    g->req.state_len = r ? r->state_len : 0;
}

static size_t saves_of(const uint8_t *card, size_t len, const char *owner) {
    sigil_card_listing *l = NULL;
    sigil_io *io = mem_root_io(card, len);
    size_t n = 0;
    if (sigil_card_list(io, &l) == SIGIL_OK) {
        for (size_t i = 0; i < l->entry_count; i++) n += strcmp(l->entries[i].owner_id, owner) == 0;
    }
    sigil_card_listing_free(l);
    sigil_io_close(io);
    return n;
}

/* The first data byte of `owner`'s save on a raw PS1 card, or -1. */
static int first_byte_of(const uint8_t *card, const char *owner) {
    sigil_card_listing *l = NULL;
    int b = -1;
    if (sigil_ps1_card_list(card, SIGIL_CARD_FORMAT_PS1_RAW, &l) != SIGIL_OK) return -1;
    for (size_t i = 0; i < l->entry_count && b < 0; i++) {
        if (strcmp(l->entries[i].owner_id, owner) == 0) b = card[(size_t)l->entries[i].first_block * PS1_BLOCK_SIZE + 300];
    }
    sigil_card_listing_free(l);
    return b;
}

/* Flips byte `at` of `owner`'s save data on a raw PS1 card. */
static void flip_save(uint8_t *card, const char *owner, size_t at) {
    sigil_card_listing *l = NULL;
    if (sigil_ps1_card_list(card, SIGIL_CARD_FORMAT_PS1_RAW, &l) != SIGIL_OK) return;
    for (size_t i = 0; i < l->entry_count; i++) {
        if (strcmp(l->entries[i].owner_id, owner) == 0) card[(size_t)l->entries[i].first_block * PS1_BLOCK_SIZE + at] ^= 0xFF;
    }
    sigil_card_listing_free(l);
}

static bool other_ids_are(const sigil_sync_result *r, const char *const *ids, size_t n) {
    if (!r || r->other_id_count != n) return false;
    for (size_t i = 0; i < n; i++) {
        if (strcmp(r->other_ids[i].id, ids[i]) != 0 || r->other_ids[i].saves != 1) return false;
    }
    return true;
}

/* Collect names the ids on the game's own card that are neither the game's,
 * a disc id it passes, nor a companion's, sorted, with their save counts;
 * on a shared card it names none. */
static void check_other_ids(const uint8_t *card, size_t len) {
    mem_root root = {0};
    root_put(&root, MML2_CARD, card, len);
    game g;
    make_game(&g, &root, MML2_CUE, MML2);
    sigil_sync_result *r = NULL;
    static const char *const BOTH[] = { MML1, MMX }, *const MMX_ONLY[] = { MMX }, *const MML1_ONLY[] = { MML1 };
    if (sigil_collect(&g.req, &r) != SIGIL_OK || !other_ids_are(r, BOTH, 2)) fail("other ids", "the card's other ids weren't named");
    sigil_sync_result_free(r);
    r = NULL;

    with_companion(&g, MML1);
    if (sigil_collect(&g.req, &r) != SIGIL_OK || !other_ids_are(r, MMX_ONLY, 1)) fail("other ids", "an accepted id was named");
    sigil_sync_result_free(r);
    r = NULL;

    g.req.companions = NULL;
    g.req.companion_count = 0;
    g.ids[1] = MMX;
    g.req.game_id_count = 2;
    if (sigil_collect(&g.req, &r) != SIGIL_OK || !other_ids_are(r, MML1_ONLY, 1)) fail("other ids", "a disc id the game passes was named");
    sigil_sync_result_free(r);
    r = NULL;
    root_free(&root);

    mem_root shared = {0};
    root_put(&shared, "pcsx-card1.mcd", card, len);
    make_game(&g, &shared, MML2_CUE, MML2);
    g.option.key = "pcsx_rearmed_memcard1";
    g.option.value = "shared";
    g.req.save.options = &g.option;
    g.req.save.option_count = 1;
    if (sigil_collect(&g.req, &r) != SIGIL_OK || !r->data || r->other_id_count != 0) {
        fail("other ids", "ids on a shared card were named");
    }
    sigil_sync_result_free(r);
    root_free(&shared);
}

/* Collect carries the companion's save on the game's card, outside its
 * identity and `changed`; a change to the carried save changes the unit but
 * not the game's identity. */
static void check_collect(const uint8_t *card, size_t len, sigil_sync_result **carrying, sigil_sync_result **alone) {
    mem_root root = {0};
    root_put(&root, MML2_CARD, card, len);
    game g;
    make_game(&g, &root, MML2_CUE, MML2);
    sigil_collect(&g.req, alone);
    with_companion(&g, MML1);
    sigil_sync_result *changed = NULL;
    if (!*alone || !(*alone)->data || sigil_collect(&g.req, carrying) != SIGIL_OK || !(*carrying)->data) {
        fail("companion collect", "setup failed");
    } else if (saves_of((*carrying)->data, (*carrying)->len, MML1) != 1 || saves_of((*carrying)->data, (*carrying)->len, MML2) != 1 ||
               saves_of((*carrying)->data, (*carrying)->len, MMX) != 0) {
        fail("companion collect", "the unit isn't the game's save with the companion's beside it");
    } else if (strcmp((*carrying)->identity_hash, (*alone)->identity_hash) != 0) {
        fail("companion collect", "the carried save went into the game's identity");
    } else {
        use_state(&g, *carrying);
        flip_save(root_find(&root, MML2_CARD)->data, MML1, 300);
        if (sigil_collect(&g.req, &changed) != SIGIL_OK || changed->changed ||
            strcmp(changed->content_hash, (*carrying)->content_hash) == 0) {
            fail("companion collect", "a change to the carried save read as the game's, or left the unit as it was");
        }
    }
    sigil_sync_result_free(changed);
    root_free(&root);
}

/* Restore takes every id the unit holds, whatever companions the request
 * lists: a carried save goes on a card holding none of its id, never over
 * one that holds that id, never into the conflict check, and a restore
 * carrying no save of the game is refused. */
static void check_restore(const sigil_sync_result *carrying, const sigil_sync_result *alone) {
    mem_root empty = {0};
    game g;
    make_game(&g, &empty, MML2_CUE, MML2);
    with_companion(&g, MMX);
    sigil_sync_result *r = NULL, *back = NULL;
    if (sigil_restore(&g.req, carrying->data, carrying->len, &r) != SIGIL_OK) {
        fail("companion restore", "restore of a carrying unit failed");
    } else {
        mem_file *f = root_find(&empty, MML2_CARD);
        if (!f || saves_of(f->data, f->len, MML1) != 1 || saves_of(f->data, f->len, MML2) != 1) {
            fail("companion restore", "the carried save didn't go on a card holding none of its id");
        }
        if (strcmp(r->identity_hash, alone->identity_hash) != 0) fail("companion restore", "the carried save went into the identity");
        g.req.companions = NULL;
        g.req.companion_count = 0;
        refresh(&g, &empty);
        use_state(&g, r);
        if (sigil_collect(&g.req, &back) != SIGIL_OK || back->changed || strcmp(back->identity_hash, alone->identity_hash) != 0 ||
            saves_of(back->data, back->len, MML1) != 0) {
            fail("companion restore", "the carried save came back in a unit collected without the companion");
        }
    }
    sigil_sync_result_free(back);
    sigil_sync_result_free(r);
    root_free(&empty);

    uint8_t *mine = (uint8_t *)malloc(carrying->len);
    if (!mine) return;
    memcpy(mine, carrying->data, carrying->len);
    flip_save(mine, MML1, 300);
    flip_save(mine, MML2, 300);
    mem_root held = {0};
    root_put(&held, MML2_CARD, mine, carrying->len);
    make_game(&g, &held, MML2_CUE, MML2);
    with_companion(&g, MML1);
    sigil_sync_result *seen = NULL;
    sigil_collect(&g.req, &seen);
    use_state(&g, seen);
    flip_save(root_find(&held, MML2_CARD)->data, MML1, 301);
    int kept = first_byte_of(root_find(&held, MML2_CARD)->data, MML1);
    r = NULL;
    if (sigil_restore(&g.req, carrying->data, carrying->len, &r) != SIGIL_OK) {
        fail("companion restore", "a carried save changed locally stopped the restore");
    } else {
        mem_file *f = root_find(&held, MML2_CARD);
        if (first_byte_of(f->data, MML1) != kept) fail("companion restore", "a carried save went over the card's own save of that id");
        if (first_byte_of(f->data, MML2) != first_byte_of(carrying->data, MML2)) fail("companion restore", "the game's save wasn't replaced");
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(seen);
    root_free(&held);
    free(mine);

    uint8_t *theirs = (uint8_t *)malloc(PS1_CARD_SIZE);
    if (theirs) {
        sigil_ps1_format(theirs);
        mem_root other = {0};
        root_put(&other, MML1_CARD, theirs, PS1_CARD_SIZE);
        make_game(&g, &other, MML1_CUE, "SLUS-99999");
        r = NULL;
        if (sigil_restore(&g.req, carrying->data, carrying->len, &r) != SIGIL_OK || other.writes == 0 ||
            r->other_id_count != 2) {
            fail("companion restore", "a unit holding none of the game's saves didn't restore them with both ids named");
        }
        sigil_sync_result_free(r);
        root_free(&other);
    }
    free(theirs);
}

/* A unit uploaded for the companion under its own title before 2.0 holds its
 * saves alone, and restores as that title's own unit. */
static void check_companion_unit_from_before(const uint8_t *card, size_t len) {
    mem_root src = {0};
    root_put(&src, MML1_CARD, card, len);
    game a;
    make_game(&a, &src, MML1_CUE, MML1);
    sigil_sync_result *unit = NULL, *r = NULL;
    mem_root root = {0};
    if (sigil_collect(&a.req, &unit) != SIGIL_OK || !unit->data || saves_of(unit->data, unit->len, MML1) != 1 ||
        saves_of(unit->data, unit->len, MML2) != 0) {
        fail("companion unit from before", "setup failed");
    } else {
        game g;
        make_game(&g, &root, MML1_CUE, MML1);
        mem_file *f = NULL;
        if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK || !(f = root_find(&root, MML1_CARD)) ||
            saves_of(f->data, f->len, MML1) != 1 || strcmp(r->identity_hash, unit->identity_hash) != 0) {
            fail("companion unit from before", "a companion's own unit didn't restore under its own title");
        }
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(unit);
    root_free(&root);
    root_free(&src);
}

/* A full card refuses a unit whose game save and carried save don't fit,
 * writing nothing. */
static void check_full_card(const sigil_sync_result *carrying) {
    size_t full_len = 0;
    uint8_t *full = corpus_sample(&g_psx, "psx", "xenogears-full-mcd", NULL, &full_len);
    if (!full) return;
    mem_root crowded = {0};
    root_put(&crowded, MML2_CARD, full, full_len);
    game g;
    make_game(&g, &crowded, MML2_CUE, MML2);
    g.req.overwrite_local = 1;
    sigil_sync_result *r = NULL;
    if (sigil_restore(&g.req, carrying->data, carrying->len, &r) != SIGIL_ERR_NO_SPACE || !r || !r->problem[0] ||
        crowded.writes != 0) {
        fail("companion full card", "a full card took the saves");
    }
    sigil_sync_result_free(r);
    root_free(&crowded);
    free(full);
}

int main(void) {
    char path[1024];
    if (corpus_platform_path("psx", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_psx) != 0) {
        fprintf(stderr, "SKIP: manifest missing\n");
        return TEST_SKIP;
    }
    if (!corpus_present(&g_psx, "psx", "megaman-bad-link-mcd")) {
        fprintf(stderr, "SKIP: samples missing\n");
        corpus_free(&g_psx);
        return TEST_SKIP;
    }
    size_t len = 0;
    uint8_t *card = corpus_sample(&g_psx, "psx", "megaman-bad-link-mcd", NULL, &len);
    sigil_sync_result *carrying = NULL, *alone = NULL;
    if (card) {
        check_other_ids(card, len);
        check_collect(card, len, &carrying, &alone);
        if (carrying && alone && carrying->data && alone->data) {
            check_restore(carrying, alone);
            check_full_card(carrying);
        }
        check_companion_unit_from_before(card, len);
    }
    sigil_sync_result_free(carrying);
    sigil_sync_result_free(alone);
    free(card);
    corpus_free(&g_psx);
    printf("companion sync: %d failures\n", g_fails);
    return corpus_exit(g_fails);
}
