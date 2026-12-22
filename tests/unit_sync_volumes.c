// SPDX-License-Identifier: MPL-2.0
/* Restoring into shared Saturn, Sega CD and Dreamcast volumes, on volumes
 * built here through the card code, so CI runs every merge rule without the
 * save samples. Each platform's shared volume holds the game's save,
 * claimed, beside another game's unclaimed save. Restore replaces the
 * game's save and keeps the other; the next collect gives the restored save
 * to the game without a claim; a volume too full refuses SIGIL_ERR_NO_SPACE
 * writing nothing; a volume changed since sigil saw it refuses
 * SIGIL_ERR_UNCOLLECTED; a volume sigil never saw is taken as it stands; and
 * an incoming save whose name an unclaimed save on the volume holds refuses
 * SIGIL_ERR_EXISTS naming it, until the client claims it. */
#include "mem_root.h"
#include "card_saturn.h"
#include "card_segacd.h"
#include "card_dreamcast.h"
#include "sync_internal.h"
#include <stdio.h>

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

typedef enum { SATURN, SEGACD, VMU } volume_kind;

typedef struct {
    const char *where;
    volume_kind kind;
    const char *layout, *platform, *content, *shared;
    const char *opt_key[2], *opt_value[2];
    size_t      opts;
    size_t      blocks;        /* the room a fresh volume has, in this test's save units */
} plat;

static const plat PLATS[] = {
    { "saturn", SATURN, "mednafen_saturn", "saturn", "Game (USA).cue", "mednafen_saturn_libretro_shared.bkr",
      { "beetle_saturn_save_method", "beetle_saturn_shared_int" }, { "mednafen", "enabled" }, 2, 580 },
    { "segacd", SEGACD, "genesis_plus_gx", "segacd", "Game (USA).cue", "scd_U.brm", { NULL, NULL }, { NULL, NULL }, 0,
      120 },
    { "dreamcast", VMU, "flycast", "dc", "Game (USA).cue", "vmu_save_A1.bin", { NULL, NULL }, { NULL, NULL }, 0, 200 },
    { "redream", VMU, "redream", "dc", "Game (USA).cue", "vmu0.bin", { NULL, NULL }, { NULL, NULL }, 0, 200 },
};

/* A save to put on a volume: its name, how many blocks it takes, and the
 * byte its data starts from. */
typedef struct {
    const char *name;
    size_t      blocks;
    uint8_t     fill;
} save_spec;

static uint8_t *saturn_bup(const save_spec *s, size_t *len) {
    uint32_t size = (uint32_t)(s->blocks * 50);
    *len = SATURN_BUP_HEADER_SIZE + size;
    uint8_t *bup = (uint8_t *)calloc(1, *len);
    memcpy(bup, "Vmem", 4);
    memcpy(bup + 0x10, s->name, strlen(s->name));
    memcpy(bup + 0x1C, "TEST", 4);
    sigil_write_be32(bup + 0x2C, size);
    for (size_t i = 0; i < size; i++) bup[SATURN_BUP_HEADER_SIZE + i] = (uint8_t)(s->fill + i * 3);
    return bup;
}

static uint8_t *segacd_unit(const save_spec *s, size_t *len) {
    *len = SEGACD_UNIT_HEADER_SIZE + s->blocks * SEGACD_BLOCK_SIZE;
    uint8_t *unit = (uint8_t *)calloc(1, *len);
    memcpy(unit, "SCDU", 4);
    memset(unit + 4, ' ', SEGACD_NAME_LEN);
    memcpy(unit + 4, s->name, strlen(s->name));
    unit[0x10] = (uint8_t)(s->blocks >> 8);
    unit[0x11] = (uint8_t)s->blocks;
    for (size_t i = SEGACD_UNIT_HEADER_SIZE; i < *len; i++) unit[i] = (uint8_t)(s->fill + i * 5);
    return unit;
}

/* A data file in .dci form whose VMS header carries its CRC. */
static uint8_t *vmu_dci(const save_spec *s, size_t *len) {
    size_t data_len = s->blocks * VMU_BLOCK_SIZE;
    uint8_t *file = (uint8_t *)calloc(1, data_len);
    memcpy(file, "TEST SAVE       ", 16);
    for (size_t i = 0x80; i < data_len; i++) file[i] = (uint8_t)(s->fill + i * 7);
    uint32_t payload = (uint32_t)(data_len - 0x80);
    file[0x48] = (uint8_t)payload;
    file[0x49] = (uint8_t)(payload >> 8);
    uint16_t crc = sigil_dreamcast_vms_crc(file, data_len);
    file[0x46] = (uint8_t)crc;
    file[0x47] = (uint8_t)(crc >> 8);
    *len = sigil_dreamcast_dci_size((uint32_t)s->blocks);
    uint8_t *dci = (uint8_t *)calloc(1, *len);
    dci[0] = 0x33;
    memcpy(dci + 4, s->name, strlen(s->name));
    dci[0x18] = (uint8_t)s->blocks;
    for (size_t i = 0; i < data_len; i += 4) {
        for (size_t k = 0; k < 4; k++) dci[VMU_DIR_ENTRY_SIZE + i + k] = file[i + 3 - k];
    }
    free(file);
    return dci;
}

/* A raw volume of the platform's main device holding `saves`, or NULL when
 * one doesn't go on. */
static uint8_t *volume(const plat *p, const save_spec *saves, size_t n, size_t *len) {
    sigil_bram_storage raw;
    memset(&raw, 0, sizeof(raw));
    raw.filler = -1;
    uint8_t *out = NULL;
    bool ok = true;
    if (p->kind == SATURN) {
        sigil_saturn_volume v;
        if (sigil_saturn_volume_format(&v, SATURN_INTERNAL_SIZE, &raw) != SIGIL_OK) return NULL;
        for (size_t i = 0; i < n && ok; i++) {
            size_t blen = 0;
            uint8_t *bup = saturn_bup(&saves[i], &blen);
            ok = sigil_saturn_inject(&v, bup, blen) == SIGIL_OK;
            free(bup);
        }
        if (!ok || sigil_saturn_volume_write(&v, &out, len) != SIGIL_OK) out = NULL;
        sigil_saturn_volume_free(&v);
    } else if (p->kind == SEGACD) {
        sigil_segacd_volume v;
        if (sigil_segacd_volume_format(&v, SEGACD_INTERNAL_SIZE, &raw) != SIGIL_OK) return NULL;
        for (size_t i = 0; i < n && ok; i++) {
            size_t ulen = 0;
            uint8_t *unit = segacd_unit(&saves[i], &ulen);
            ok = sigil_segacd_inject(&v, unit, ulen) == SIGIL_OK;
            free(unit);
        }
        if (!ok || sigil_segacd_volume_write(&v, &out, len) != SIGIL_OK) out = NULL;
        sigil_segacd_volume_free(&v);
    } else {
        out = (uint8_t *)malloc(VMU_CARD_SIZE);
        sigil_dreamcast_format(out);
        for (size_t i = 0; i < n && ok; i++) {
            size_t dlen = 0;
            uint8_t *dci = vmu_dci(&saves[i], &dlen);
            ok = sigil_dreamcast_inject(out, dci, dlen) == SIGIL_OK;
            free(dci);
        }
        *len = VMU_CARD_SIZE;
        if (!ok) {
            free(out);
            out = NULL;
        }
    }
    return out;
}

static const sigil_sync_kind *kind_of(volume_kind k) {
    return k == SATURN ? &sigil_sync_saturn_kind : k == SEGACD ? &sigil_sync_segacd_kind : &sigil_sync_vmu_kind;
}

/* The identity of the save named `name` on a volume of `k` and the number
 * of saves on it; `md5` stays empty when the save isn't there. */
static size_t look_at(volume_kind k, const uint8_t *vol, size_t len, const char *name, char md5[33]) {
    const sigil_sync_kind *kind = kind_of(k);
    md5[0] = '\0';
    sigil_io *io = mem_root_io(vol, len);
    void *card = NULL;
    int format = 0;
    size_t n = SIZE_MAX;
    sigil_card_listing *l = NULL;
    if (kind->load(io, kind->main_device, &card, &format) == SIGIL_OK && kind->list(card, format, &l) == SIGIL_OK) {
        n = l->entry_count;
        for (size_t i = 0; i < l->entry_count && name; i++) {
            void *save = NULL;
            if (strcmp(l->entries[i].name, name) != 0 || kind->extract(card, &l->entries[i], &save) != SIGIL_OK) continue;
            kind->identity(save, md5);
            kind->free_save(save);
        }
    }
    sigil_card_listing_free(l);
    if (card) kind->free_card(card);
    sigil_io_close(io);
    return n;
}

static size_t saves_on(const plat *p, const uint8_t *vol, size_t len) {
    char unused[33];
    return look_at(p->kind, vol, len, NULL, unused);
}

/* Whether save `name` on `vol` holds the same bytes as on `like`. */
static bool same_save(const plat *p, const uint8_t *vol, size_t len, const uint8_t *like, size_t like_len,
                      const char *name) {
    char a[33], b[33];
    look_at(p->kind, vol, len, name, a);
    look_at(p->kind, like, like_len, name, b);
    return a[0] && strcmp(a, b) == 0;
}

typedef struct {
    sigil_sync_request req;
    sigil_save_option  options[2];
    const char        *claim[2];
} game;

static void make_game(game *g, const plat *p, mem_root *root) {
    memset(g, 0, sizeof(*g));
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = p->layout;
    g->req.save.platform = p->platform;
    g->req.save.content_path = p->content;
    g->req.save.listing = root->listing;
    g->req.save.listing_count = root->count;
    g->req.save.open = root_open;
    g->req.save.open_ctx = root;
    g->req.write = root_write;
    g->req.write_ctx = root;
    for (size_t i = 0; i < p->opts; i++) {
        g->options[i].key = p->opt_key[i];
        g->options[i].value = p->opt_value[i];
    }
    g->req.save.options = p->opts ? g->options : NULL;
    g->req.save.option_count = p->opts;
}

static void claim(game *g, const char *a, const char *b) {
    g->claim[0] = a;
    g->claim[1] = b;
    g->req.claimed = a ? g->claim : NULL;
    g->req.claimed_count = a ? (b ? 2 : 1) : 0;
}

static void use_state(game *g, const sigil_sync_result *r) {
    g->req.state = r ? r->state : NULL;
    g->req.state_len = r ? r->state_len : 0;
}

static void refresh(game *g, mem_root *root) {
    g->req.save.listing = root->listing;
    g->req.save.listing_count = root->count;
}

#define GAME_SAVE  "GAMESAVE_01"
#define GAME_SAVE2 "GAMESAVE_02"
#define OTHER_SAVE "OTHERGAME01"
#define NEW_SAVE   "NEWCOMER_01"

/* The shared volume with the game's save beside another game's, collected
 * once with the game's save claimed: the state the restores start from. */
static sigil_sync_result *collected(const plat *p, mem_root *root, game *g, const save_spec *on, size_t n) {
    size_t len = 0;
    uint8_t *vol = volume(p, on, n, &len);
    if (!vol) return NULL;
    root_put(root, p->shared, vol, len);
    free(vol);
    make_game(g, p, root);
    claim(g, GAME_SAVE, NULL);
    sigil_sync_result *r = NULL;
    if (sigil_collect(&g->req, &r) != SIGIL_OK || !r->data) {
        sigil_sync_result_free(r);
        return NULL;
    }
    claim(g, NULL, NULL);
    use_state(g, r);
    return r;
}

/* Restore replaces the game's save, keeps the other game's as it was, and
 * learns the restored save as the game's: the next collect takes it with no
 * claim and still names the other save for a claim. */
static void check_restore_keeps_others(const plat *p) {
    const save_spec before[] = { { GAME_SAVE, 4, 0x10 }, { OTHER_SAVE, 6, 0x20 } };
    const save_spec newer[] = { { GAME_SAVE, 5, 0x30 } };
    mem_root root = {0};
    game g;
    sigil_sync_result *seen = collected(p, &root, &g, before, 2), *r = NULL, *after = NULL;
    size_t unit_len = 0, was_len = 0;
    uint8_t *unit = volume(p, newer, 1, &unit_len), *was = volume(p, before, 2, &was_len);
    if (!seen || !unit || !was) {
        fail(p->where, "setup failed");
        goto done;
    }
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_OK || root.writes != 1) {
        fail(p->where, "restore into the volume the last collect saw failed");
        goto done;
    }
    mem_file *f = root_find(&root, p->shared);
    if (!same_save(p, f->data, f->len, was, was_len, OTHER_SAVE)) fail(p->where, "the other game's save changed");
    if (!same_save(p, f->data, f->len, unit, unit_len, GAME_SAVE)) fail(p->where, "the game's save isn't the unit's");
    refresh(&g, &root);
    use_state(&g, r);
    if (sigil_collect(&g.req, &after) != SIGIL_OK || !after->data || after->unowned_count != 1 ||
        strcmp(after->unowned[0], OTHER_SAVE) != 0 || after->changed) {
        fail(p->where, "the next collect didn't take the restored save as the game's, unclaimed");
    }
done:
    sigil_sync_result_free(after);
    sigil_sync_result_free(r);
    sigil_sync_result_free(seen);
    root_free(&root);
    free(unit);
    free(was);
}

/* A unit whose save doesn't fit beside the other game's refuses
 * SIGIL_ERR_NO_SPACE naming the save, and writes nothing. */
static void check_no_space(const plat *p) {
    size_t big = p->blocks * 4 / 5, room = p->blocks - big;
    const save_spec before[] = { { GAME_SAVE, 2, 0x10 }, { OTHER_SAVE, big, 0x20 } };
    const save_spec too_big[] = { { GAME_SAVE, room + room / 2 + 4, 0x40 } };
    mem_root root = {0};
    game g;
    sigil_sync_result *seen = collected(p, &root, &g, before, 2), *r = NULL;
    size_t unit_len = 0;
    uint8_t *unit = volume(p, too_big, 1, &unit_len);
    if (!seen || !unit) {
        fail(p->where, "no space: setup failed");
    } else if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_NO_SPACE || root.writes || !r ||
               strcmp(r->problem, GAME_SAVE) != 0) {
        fail(p->where, "a save too big for the volume didn't refuse SIGIL_ERR_NO_SPACE naming it, writing nothing");
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(seen);
    root_free(&root);
    free(unit);
}

/* A volume that changed since the last collect saw it refuses
 * SIGIL_ERR_UNCOLLECTED naming the volume, and writes nothing. */
static void check_uncollected(const plat *p) {
    const save_spec before[] = { { GAME_SAVE, 2, 0x10 }, { OTHER_SAVE, 3, 0x20 } };
    const save_spec later[] = { { GAME_SAVE, 2, 0x10 }, { OTHER_SAVE, 3, 0x20 }, { NEW_SAVE, 2, 0x50 } };
    const save_spec newer[] = { { GAME_SAVE, 3, 0x30 } };
    mem_root root = {0};
    game g;
    sigil_sync_result *seen = collected(p, &root, &g, before, 2), *r = NULL;
    size_t unit_len = 0, later_len = 0;
    uint8_t *unit = volume(p, newer, 1, &unit_len), *changed = volume(p, later, 3, &later_len);
    if (!seen || !unit || !changed) {
        fail(p->where, "uncollected: setup failed");
    } else {
        root_put(&root, p->shared, changed, later_len);
        root.writes = 0;
        if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_UNCOLLECTED || root.writes || !r ||
            strcmp(r->problem, p->shared) != 0) {
            fail(p->where, "a volume changed since the collect didn't refuse SIGIL_ERR_UNCOLLECTED naming it");
        }
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(seen);
    root_free(&root);
    free(unit);
    free(changed);
}

/* With no state, a volume holding another game's save is taken as it
 * stands: the game's save goes in beside it, and the restore learns it as
 * the game's, so the next collect takes it with no claim. One holding the game's own
 * save, claimed, newer than the unit, refuses SIGIL_ERR_CONFLICT, so a
 * first restore can't overwrite progress the server lacks; the user's
 * overwrite_local then replaces it. */
static void check_never_seen(const plat *p) {
    const save_spec others[] = { { OTHER_SAVE, 3, 0x20 } };
    const save_spec mine[] = { { OTHER_SAVE, 3, 0x20 }, { GAME_SAVE, 2, 0x77 } };
    const save_spec incoming[] = { { GAME_SAVE, 2, 0x10 } };
    size_t others_len = 0, mine_len = 0, unit_len = 0;
    uint8_t *vol = volume(p, others, 1, &others_len), *own = volume(p, mine, 2, &mine_len);
    uint8_t *unit = volume(p, incoming, 1, &unit_len);
    mem_root root = {0};
    game g;
    sigil_sync_result *r = NULL;
    if (!vol || !own || !unit) {
        fail(p->where, "never seen: setup failed");
        goto done;
    }
    root_put(&root, p->shared, vol, others_len);
    make_game(&g, p, &root);
    mem_file *f = NULL;
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_OK || root.writes != 1 ||
        !(f = root_find(&root, p->shared)) || saves_on(p, f->data, f->len) != 2 ||
        !same_save(p, f->data, f->len, vol, others_len, OTHER_SAVE) ||
        !same_save(p, f->data, f->len, unit, unit_len, GAME_SAVE)) {
        fail(p->where, "a first restore into a volume sigil never saw didn't go in beside the other save");
    } else {
        sigil_sync_result *after = NULL;
        refresh(&g, &root);
        use_state(&g, r);
        if (sigil_collect(&g.req, &after) != SIGIL_OK || !after->data || after->unowned_count != 1 ||
            strcmp(after->unowned[0], OTHER_SAVE) != 0) {
            fail(p->where, "the restore didn't learn its save as the game's for the next collect");
        }
        sigil_sync_result_free(after);
        use_state(&g, NULL);
    }
    sigil_sync_result_free(r);
    r = NULL;

    root_put(&root, p->shared, own, mine_len);
    root.writes = 0;
    claim(&g, GAME_SAVE, NULL);
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_CONFLICT || root.writes || !r || !r->conflict) {
        fail(p->where, "a first restore over the game's own newer save didn't refuse SIGIL_ERR_CONFLICT");
    }
done:
    sigil_sync_result_free(r);
    root_free(&root);
    free(vol);
    free(own);
    free(unit);
}

/* An incoming save whose name an unclaimed save on the volume holds (the
 * game's save from another device, before this one claimed it) refuses
 * SIGIL_ERR_EXISTS, naming each such save one per line and writing
 * nothing. Claimed, it is the game's: restore weighs it in the conflict
 * check, and with overwrite_local replaces it, the other game's save kept. */
static void check_exists(const plat *p) {
    const save_spec local[] = { { GAME_SAVE, 2, 0x77 }, { OTHER_SAVE, 3, 0x20 }, { GAME_SAVE2, 1, 0x66 } };
    const save_spec incoming[] = { { GAME_SAVE, 2, 0x10 }, { GAME_SAVE2, 1, 0x11 } };
    size_t vol_len = 0, unit_len = 0;
    uint8_t *vol = volume(p, local, 3, &vol_len), *unit = volume(p, incoming, 2, &unit_len);
    mem_root root = {0};
    game g;
    sigil_sync_result *seen = NULL, *r = NULL;
    if (!vol || !unit) {
        fail(p->where, "exists: setup failed");
        goto done;
    }
    root_put(&root, p->shared, vol, vol_len);
    make_game(&g, p, &root);
    if (sigil_collect(&g.req, &seen) != SIGIL_OK || seen->unowned_count != 3) {
        fail(p->where, "exists: the collect didn't name the three saves for a claim");
        goto done;
    }
    use_state(&g, seen);
    char want[64];
    snprintf(want, sizeof(want), "%s\n%s", GAME_SAVE, GAME_SAVE2);
    char want_swapped[64];
    snprintf(want_swapped, sizeof(want_swapped), "%s\n%s", GAME_SAVE2, GAME_SAVE);
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_EXISTS || root.writes || !r ||
        (strcmp(r->problem, want) != 0 && strcmp(r->problem, want_swapped) != 0)) {
        fprintf(stderr, "  problem: %s\n", r ? r->problem : "(no result)");
        fail(p->where, "colliding unclaimed saves didn't refuse SIGIL_ERR_EXISTS naming each, writing nothing");
    }
    sigil_sync_result_free(r);
    r = NULL;
    claim(&g, GAME_SAVE, GAME_SAVE2);
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_ERR_CONFLICT || root.writes) {
        fail(p->where, "the claimed saves, newer than the unit, didn't go through the conflict check");
    }
    sigil_sync_result_free(r);
    r = NULL;
    g.req.overwrite_local = 1;
    mem_file *f = NULL;
    if (sigil_restore(&g.req, unit, unit_len, &r) != SIGIL_OK || !(f = root_find(&root, p->shared)) ||
        saves_on(p, f->data, f->len) != 3 || !same_save(p, f->data, f->len, vol, vol_len, OTHER_SAVE) ||
        !same_save(p, f->data, f->len, unit, unit_len, GAME_SAVE) ||
        !same_save(p, f->data, f->len, unit, unit_len, GAME_SAVE2)) {
        fail(p->where, "with the saves claimed and overwrite_local, the unit's didn't replace them beside the other");
    }
done:
    sigil_sync_result_free(r);
    sigil_sync_result_free(seen);
    root_free(&root);
    free(vol);
    free(unit);
}

int main(void) {
    for (size_t i = 0; i < sizeof(PLATS) / sizeof(PLATS[0]); i++) {
        check_restore_keeps_others(&PLATS[i]);
        check_no_space(&PLATS[i]);
        check_uncollected(&PLATS[i]);
        check_never_seen(&PLATS[i]);
        check_exists(&PLATS[i]);
    }
    printf("volume merges: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
