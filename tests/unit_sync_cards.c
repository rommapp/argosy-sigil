// SPDX-License-Identifier: MPL-2.0
/* Restoring into PS1 and PS2 cards built here through the card code, so CI
 * runs the card merge rules without the save samples. Restore replaces the
 * game's save and keeps another game's; a card too full refuses
 * SIGIL_ERR_NO_SPACE writing nothing; and a carried save only seeds: it is
 * written where the card holds no save of its id, and a copy already there
 * stays as it is. */
#include "mem_root.h"
#include "card_ps2.h"
#include "sync_internal.h"
#include <stdio.h>

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

typedef enum { PS1, PS2 } card_kind;

typedef struct {
    const char *where;
    card_kind   kind;
    const char *layout, *platform, *content, *card;
    int         result_platform;
    const char *opt_key, *opt_value;
    const char *game_id, *game_save;
    const char *companion_id, *companion_save;
    const char *other_save;
    size_t      capacity;    /* the blocks or clusters a fresh card has for saves */
    size_t      unit;        /* bytes per block or cluster */
} plat;

static const plat PLATS[] = {
    { "ps1", PS1, "pcsx_rearmed", "psx", "Game (USA).cue", "Game (USA).srm", SIGIL_PLATFORM_PSX, NULL, NULL,
      "SLUS-01334", "BASLUS-01334GAME", "SLUS-00453", "BASLUS-00453PREQ", "BASLUS-00067OTHER", 15, 8192 },
    { "ps2", PS2, "pcsx2", "ps2", "Game (USA).iso", "Game (USA).ps2", SIGIL_PLATFORM_PS2, "pcsx2_shared_memory_cards",
      "disabled", "SLUS-20152", "BASLUS-20152GAME", "SLUS-20001", "BASLUS-20001PREQ", "BASLUS-20067OTHER", 0, 1024 },
};

typedef struct {
    const char *name;
    size_t      blocks;   /* PS1 blocks, or for PS2 the data file's size in clusters */
    uint8_t     fill;
} save_spec;

/* A raw PS1 card holding `saves` in order, each block filled from its byte. */
static uint8_t *ps1_card(const save_spec *saves, size_t n, size_t *len) {
    uint8_t *card = (uint8_t *)calloc(1, PS1_CARD_SIZE);
    card[0] = 'M';
    card[1] = 'C';
    for (size_t frame = 1; frame < 16; frame++) {
        card[frame * 128] = 0xA0;
        card[frame * 128 + 8] = card[frame * 128 + 9] = 0xFF;
    }
    size_t block = 1;
    for (size_t s = 0; s < n; s++) {
        if (block + saves[s].blocks > 16) {
            free(card);
            return NULL;
        }
        for (size_t i = 0; i < saves[s].blocks; i++) {
            uint8_t *frame = card + (block + i) * 128;
            bool last = i + 1 == saves[s].blocks;
            sigil_write_le32(frame, i == 0 ? 0x51 : last ? 0x53 : 0x52);
            sigil_write_le32(frame + 4, i == 0 ? (uint32_t)(saves[s].blocks * PS1_BLOCK_SIZE) : 0);
            sigil_write_le16(frame + 8, last ? 0xFFFF : (uint16_t)(block + i));
            if (i == 0) memcpy(frame + 10, saves[s].name, strlen(saves[s].name));
            uint8_t x = 0;
            for (size_t k = 0; k < 127; k++) x ^= frame[k];
            frame[127] = x;
            memset(card + (block + i) * PS1_BLOCK_SIZE, saves[s].fill + (uint8_t)i, PS1_BLOCK_SIZE);
        }
        block += saves[s].blocks;
    }
    *len = PS1_CARD_SIZE;
    return card;
}

static const uint8_t TOD[PS2_TOD_SIZE] = { 0, 1, 2, 3, 4, 5, 0xEA, 0x07 };

/* A formatted 8 MB PS2 card with ECC holding `saves`, each a folder of one
 * file of `blocks` KiB filled from its byte. */
static uint8_t *ps2_card(const save_spec *saves, size_t n, size_t *len) {
    sigil_ps2_card card;
    if (sigil_ps2_card_format(&card, TOD) != SIGIL_OK) return NULL;
    bool ok = true;
    for (size_t s = 0; s < n && ok; s++) {
        sigil_ps2_folder_file file;
        memset(&file, 0, sizeof(file));
        snprintf(file.path, sizeof(file.path), "%s", "data.bin");
        file.len = saves[s].blocks * 1024;
        file.data = (uint8_t *)malloc(file.len);
        for (size_t i = 0; i < file.len; i++) file.data[i] = (uint8_t)(saves[s].fill + i / 1024);
        sigil_ps2_save save;
        ok = sigil_ps2_pack(saves[s].name, &file, 1, &save) == SIGIL_OK;
        if (ok) {
            ok = sigil_ps2_inject(&card, &save) == SIGIL_OK;
            sigil_ps2_save_free(&save);
        }
        free(file.data);
    }
    uint8_t *out = NULL;
    if (ok) {
        *len = sigil_ps2_card_file_size(&card);
        out = (uint8_t *)malloc(*len);
        if (sigil_ps2_card_write(&card, out) != SIGIL_OK) {
            free(out);
            out = NULL;
        }
    }
    sigil_ps2_card_free(&card);
    return out;
}

static uint8_t *card_of(const plat *p, const save_spec *saves, size_t n, size_t *len) {
    return p->kind == PS1 ? ps1_card(saves, n, len) : ps2_card(saves, n, len);
}

/* The free blocks or clusters a fresh card has. */
static size_t capacity(const plat *p) {
    if (p->capacity) return p->capacity;
    size_t len = 0;
    uint8_t *card = card_of(p, NULL, 0, &len);
    sigil_io *io = card ? mem_root_io(card, len) : NULL;
    sigil_card_listing *l = NULL;
    size_t free_blocks = io && sigil_card_list(io, &l) == SIGIL_OK ? l->free_blocks : 0;
    sigil_card_listing_free(l);
    if (io) sigil_io_close(io);
    free(card);
    return free_blocks;
}

/* The identity of the save named `name` on a card; empty when it isn't there. */
static void identity_on(const plat *p, const uint8_t *card, size_t len, const char *name, char md5[33]) {
    const sigil_sync_kind *kind = p->kind == PS1 ? &sigil_sync_ps1_kind : &sigil_sync_ps2_kind;
    md5[0] = '\0';
    sigil_io *io = mem_root_io(card, len);
    void *c = NULL;
    int format = 0;
    sigil_card_listing *l = NULL;
    if (kind->load(io, SIGIL_DEVICE_NONE, &c, &format) == SIGIL_OK && kind->list(c, format, &l) == SIGIL_OK) {
        for (size_t i = 0; i < l->entry_count; i++) {
            void *save = NULL;
            if (strcmp(l->entries[i].name, name) != 0 || kind->extract(c, &l->entries[i], &save) != SIGIL_OK) continue;
            kind->identity(save, md5);
            kind->free_save(save);
        }
    }
    sigil_card_listing_free(l);
    if (c) kind->free_card(c);
    sigil_io_close(io);
}

static bool same_save(const plat *p, const uint8_t *card, size_t len, const uint8_t *like, size_t like_len,
                      const char *name) {
    char a[33], b[33];
    identity_on(p, card, len, name, a);
    identity_on(p, like, like_len, name, b);
    return a[0] && strcmp(a, b) == 0;
}

typedef struct {
    sigil_sync_request   req;
    sigil_result         result;
    const char          *ids[1];
    sigil_save_option    option;
    sigil_sync_companion companion;
    const char          *companion_ids[1];
} game;

static void make_game(game *g, const plat *p, mem_root *root) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V3;
    g->result.platform = p->result_platform;
    snprintf(g->result.title_id, sizeof(g->result.title_id), "%s", p->game_id);
    g->ids[0] = p->game_id;
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = p->layout;
    g->req.save.platform = p->platform;
    g->req.save.content_path = p->content;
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
    if (p->opt_key) {
        g->option.key = p->opt_key;
        g->option.value = p->opt_value;
        g->req.save.options = &g->option;
        g->req.save.option_count = 1;
    }
}

static void with_companion(game *g, const plat *p) {
    g->companion_ids[0] = p->companion_id;
    g->companion.game_ids = g->companion_ids;
    g->companion.game_id_count = 1;
    g->req.companions = &g->companion;
    g->req.companion_count = 1;
}

/* The game's unit collected from its own card holding `saves`. */
static sigil_sync_result *unit_from(const plat *p, const save_spec *saves, size_t n, bool companion) {
    size_t len = 0;
    uint8_t *card = card_of(p, saves, n, &len);
    if (!card) return NULL;
    mem_root root = {0};
    root_put(&root, p->card, card, len);
    free(card);
    game g;
    make_game(&g, p, &root);
    if (companion) with_companion(&g, p);
    sigil_sync_result *r = NULL;
    if (sigil_collect(&g.req, &r) != SIGIL_OK || !r->data) {
        sigil_sync_result_free(r);
        r = NULL;
    }
    root_free(&root);
    return r;
}

/* Restore replaces the game's save and keeps the other game's as it was. */
static void check_restore_keeps_others(const plat *p) {
    const save_spec local[] = { { p->game_save, 1, 0x11 }, { p->other_save, 2, 0x33 } };
    const save_spec newer[] = { { p->game_save, 2, 0x22 } };
    size_t len = 0;
    uint8_t *card = card_of(p, local, 2, &len);
    sigil_sync_result *unit = unit_from(p, newer, 1, false), *r = NULL;
    mem_root root = {0};
    if (!card || !unit) {
        fail(p->where, "setup failed");
        goto done;
    }
    root_put(&root, p->card, card, len);
    game g;
    make_game(&g, p, &root);
    g.req.overwrite_local = 1;
    mem_file *f = NULL;
    if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK || !(f = root_find(&root, p->card)) ||
        !same_save(p, f->data, f->len, card, len, p->other_save) ||
        !same_save(p, f->data, f->len, unit->data, unit->len, p->game_save)) {
        fail(p->where, "restore didn't replace the game's save beside the other game's, kept as it was");
    }
done:
    sigil_sync_result_free(r);
    sigil_sync_result_free(unit);
    root_free(&root);
    free(card);
}

/* A unit whose save doesn't fit beside the other game's refuses
 * SIGIL_ERR_NO_SPACE naming the save, and writes nothing. */
static void check_no_space(const plat *p) {
    size_t room = capacity(p);
    size_t slack = p->kind == PS1 ? 3 : 8;
    const save_spec local[] = { { p->game_save, 1, 0x11 }, { p->other_save, room - slack, 0x33 } };
    const save_spec too_big[] = { { p->game_save, slack + 4, 0x22 } };
    size_t len = 0;
    uint8_t *card = room > slack ? card_of(p, local, 2, &len) : NULL;
    sigil_sync_result *unit = unit_from(p, too_big, 1, false), *r = NULL;
    mem_root root = {0};
    if (!card || !unit) {
        fail(p->where, "no space: setup failed");
    } else {
        root_put(&root, p->card, card, len);
        root.writes = 0;
        game g;
        make_game(&g, p, &root);
        g.req.overwrite_local = 1;
        if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_ERR_NO_SPACE || root.writes || !r ||
            strcmp(r->problem, p->game_save) != 0) {
            fail(p->where, "a save too big for the card didn't refuse SIGIL_ERR_NO_SPACE naming it, writing nothing");
        }
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(unit);
    root_free(&root);
    free(card);
}

/* A carried save seeds: restore writes it onto a card with no save of its
 * id, and leaves the companion's own copy on a card that has one. */
static void check_carried_seeds(const plat *p) {
    const save_spec source[] = { { p->game_save, 1, 0x11 }, { p->companion_save, 1, 0x44 } };
    const save_spec has_own[] = { { p->companion_save, 1, 0x55 } };
    sigil_sync_result *unit = unit_from(p, source, 2, true), *r = NULL;
    size_t own_len = 0;
    uint8_t *own = card_of(p, has_own, 1, &own_len);
    mem_root with = {0}, without = {0};
    if (!unit || !own) {
        fail(p->where, "carried: setup failed");
        goto done;
    }
    root_put(&with, p->card, own, own_len);
    game g;
    make_game(&g, p, &with);
    g.req.overwrite_local = 1;
    mem_file *f = NULL;
    if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK || !(f = root_find(&with, p->card)) ||
        !same_save(p, f->data, f->len, own, own_len, p->companion_save) ||
        !same_save(p, f->data, f->len, unit->data, unit->len, p->game_save)) {
        fail(p->where, "a carried save replaced the companion's own copy on the card");
    }
    sigil_sync_result_free(r);
    r = NULL;
    make_game(&g, p, &without);
    if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK || !(f = root_find(&without, p->card)) ||
        !same_save(p, f->data, f->len, unit->data, unit->len, p->companion_save)) {
        fail(p->where, "a carried save wasn't written to a card holding none of its id");
    }
done:
    sigil_sync_result_free(r);
    sigil_sync_result_free(unit);
    root_free(&with);
    root_free(&without);
    free(own);
}

/* A card name an option gives can't make collect read a card outside the
 * save root, though the caller's open would give it. */
static void check_reads_stay_inside(void) {
    const plat *p = &PLATS[1];
    const save_spec saves[] = { { p->game_save, 1, 0x11 } };
    size_t len = 0;
    uint8_t *card = card_of(p, saves, 1, &len);
    mem_root root = {0};
    if (!card) {
        fail("reads stay inside", "setup failed");
        return;
    }
    root_put(&root, "memcards/../../outside.ps2", card, len);
    free(card);
    game g;
    make_game(&g, p, &root);
    g.req.save.layout = "pcsx2_standalone";
    g.option.key = "Slot1_Filename";
    g.option.value = "../../outside.ps2";
    sigil_sync_result *r = NULL;
    int rc = sigil_collect(&g.req, &r);
    if (rc == SIGIL_OK && r && r->data) fail("reads stay inside", "collect read a card outside the save root");
    sigil_sync_result_free(r);
    root_free(&root);
}

/* A unit holding only saves under another id, as a re-release's own saves
 * carry its first release's id: restore takes them as the game's, an older
 * copy on the card a conflict as the game's own save would be and replaced
 * with overwrite_local, the other game's save kept, and names the id in
 * other_ids. A client that says the id is a companion's gets
 * SIGIL_ERR_NOT_FOUND and nothing written. */
static void check_unit_of_another_id(const plat *p) {
    char where[64];
    snprintf(where, sizeof(where), "%s, a unit of another id", p->where);
    const save_spec theirs[] = { { p->companion_save, 2, 0x22 } };
    const save_spec local[] = { { p->companion_save, 1, 0x11 }, { p->other_save, 2, 0x33 } };
    size_t unit_len = 0, local_len = 0;
    uint8_t *unit = card_of(p, theirs, 1, &unit_len), *card = card_of(p, local, 2, &local_len);
    mem_root root = {0}, fresh = {0};
    sigil_sync_result *r = NULL;
    if (!unit || !card) {
        fail(where, "setup failed");
        goto done;
    }
    root_put(&root, p->card, card, local_len);
    game g;
    make_game(&g, p, &root);
    mem_file *f = NULL;
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_CONFLICT || root.writes != 0) {
        fail(where, "an older copy on the card wasn't a conflict, as the game's own save is");
    }
    sigil_sync_result_free(r);
    r = NULL;
    g.req.overwrite_local = 1;
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_OK || !(f = root_find(&root, p->card)) ||
        !same_save(p, f->data, f->len, unit, unit_len, p->companion_save) ||
        !same_save(p, f->data, f->len, card, local_len, p->other_save)) {
        fail(where, "restore didn't take the unit's saves as the game's beside the other game's");
    } else if (r->other_id_count != 1 || strcmp(r->other_ids[0].id, p->companion_id) != 0 || r->other_ids[0].saves != 1) {
        fail(where, "restore didn't name the id it took as the game's");
    }
    sigil_sync_result_free(r);
    r = NULL;

    make_game(&g, p, &fresh);
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_OK || !(f = root_find(&fresh, p->card)) ||
        !same_save(p, f->data, f->len, unit, unit_len, p->companion_save)) {
        fail(where, "a fresh card didn't get the unit's saves");
    }
    sigil_sync_result_free(r);
    r = NULL;

    root_put(&root, p->card, card, local_len);
    root.writes = 0;
    make_game(&g, p, &root);
    with_companion(&g, p);
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_NOT_FOUND || root.writes != 0) {
        fail(where, "a companion's saves alone were restored as the game's");
    }
done:
    sigil_sync_result_free(r);
    root_free(&root);
    root_free(&fresh);
    free(unit);
    free(card);
}

int main(void) {
    check_reads_stay_inside();
    for (size_t i = 0; i < sizeof(PLATS) / sizeof(PLATS[0]); i++) {
        check_unit_of_another_id(&PLATS[i]);
        check_restore_keeps_others(&PLATS[i]);
        check_no_space(&PLATS[i]);
        check_carried_seeds(&PLATS[i]);
    }
    printf("card merges: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
