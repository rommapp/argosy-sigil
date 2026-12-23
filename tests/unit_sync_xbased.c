// SPDX-License-Identifier: MPL-2.0
/* Xbox saves between emulators whose games sign them differently: xbased,
 * whose hard disk is a folder and whose title key is zeros, and xemu and
 * X1 BOX on the console's own kernel, each with an EEPROM of its own. The
 * signatures are made here from the keys, not by the code under test. */
#include "sync_internal.h"
#include "mem_root.h"
#include "xbox_drive.h"

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

#define CHECK(cond, where, what) do { if (!(cond)) fail(where, what); } while (0)

#define DRIVE "xbox_hdd.qcow2"
#define SIG   20u
#define SAVE  "UDATA/4d530004/0A1B2C3D4E5F/"
#define ROOT  "Partition1/"

/* A disc's signature key and the title key a retail console makes of it
 * (unit_xbox_seal.c checks the pair). */
#define SIGNATURE_KEY "101112131415161718191A1B1C1D1E1F"
static const uint8_t RETAIL[16] = {
    0x5D, 0x95, 0x94, 0x51, 0x18, 0xEC, 0x31, 0x68, 0x25, 0x75, 0x91, 0xA4, 0x96, 0x50, 0x99, 0xB7,
};
static const uint8_t ZEROS[16] = { 0 };

/* Two consoles' EEPROMs and their hard-drive keys, 0x40 up and 0x50 up. */
static const uint8_t EEPROM_A[48] = {
    0x13, 0xF7, 0xCD, 0x04, 0xA5, 0x83, 0x0D, 0xD0, 0x1D, 0x44, 0xE6, 0xA7, 0x59, 0xD4, 0x40, 0x47,
    0xC1, 0x68, 0x7E, 0xD0, 0x19, 0xD1, 0x6D, 0x63, 0x95, 0x29, 0x71, 0x03, 0x9E, 0x92, 0xAB, 0x18,
    0x12, 0xF6, 0x85, 0x08, 0x03, 0x2B, 0x9F, 0x22, 0xFE, 0x22, 0xE1, 0xBF, 0x4F, 0x28, 0x47, 0x22,
};
static const uint8_t EEPROM_B[48] = {
    0x3E, 0x33, 0x5E, 0x1E, 0xD0, 0x7B, 0xFD, 0x50, 0x20, 0x6C, 0x1F, 0x64, 0x67, 0x6C, 0x7F, 0x10,
    0xEA, 0x30, 0x11, 0x87, 0x26, 0x08, 0xE1, 0x5A, 0x18, 0x45, 0x53, 0xB5, 0xBF, 0x8E, 0x49, 0x67,
    0xB1, 0x89, 0xBE, 0x2D, 0x34, 0x40, 0x80, 0x4A, 0x37, 0xE6, 0x04, 0x81, 0x9A, 0xBA, 0xF9, 0x5D,
};
/* The key every xbased install has. */
static const uint8_t HD_XBASED[16] = {
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x31, 0x00, 0x50, 0xF2, 0x00, 0x00, 0x01,
};

typedef struct { const uint8_t *title; uint8_t hd[16]; } keys;

static keys keys_of(const uint8_t *title, int hd_from) {
    keys k = { title, { 0 } };
    for (int i = 0; i < 16; i++) k.hd[i] = hd_from ? (uint8_t)(hd_from + i) : HD_XBASED[i];
    return k;
}

/* What a unit's files are signed with: the retail title key, and a hard-drive key of zeros. */
static keys unit_keys(void) {
    keys k = { RETAIL, { 0 } };
    return k;
}

/* ---- the game's saves, signed ------------------------------------------------------ */

#define FILE_COUNT 6

typedef struct { const char *name; uint8_t data[2048]; size_t len; } save_file;
typedef struct { save_file f[FILE_COUNT]; } saves;

static void sign(const keys *k, bool locked, const uint8_t *data, size_t len, uint8_t *at) {
    uint8_t mac[SIG];
    sigil_hmac_sha1(k->title, 16, data, len, mac);
    if (locked) sigil_hmac_sha1(k->hd, 16, mac, SIG, mac);
    memcpy(at, mac, SIG);
}

/* One save as a game on the console with `k` leaves it: a profile locked to
 * the console, a checkpoint that isn't, and the files the console writes. */
static saves *made_on(const keys *k, unsigned seed) {
    static const char *const NAMES[FILE_COUNT] = {
        "UDATA/4d530004/TitleMeta.xbx", SAVE "SaveMeta.xbx", SAVE "SaveImage.xbx", SAVE "profile.dat",
        SAVE "check=point. ", "TDATA/4d530004/con.log",
    };
    static const size_t LENS[FILE_COUNT] = { 40, 60, 900, 1024, 2000, 12 };
    saves *s = (saves *)calloc(1, sizeof(*s));
    for (size_t i = 0; i < FILE_COUNT; i++) {
        s->f[i].name = NAMES[i];
        s->f[i].len = LENS[i];
        for (size_t n = 0; n < LENS[i]; n++) s->f[i].data[n] = (uint8_t)(1 + (n * 31 + i * 7 + seed) % 250);
    }
    sign(k, true, s->f[3].data, 1004, s->f[3].data + 1004);
    sign(k, false, s->f[4].data + SIG, 1980, s->f[4].data);
    return s;
}

/* How xbased names each of them under its hard-disk folder. */
static const char *const HOST[FILE_COUNT] = {
    ROOT "UDATA/4d530004/TitleMeta.xbx", ROOT SAVE "SaveMeta.xbx", ROOT SAVE "SaveImage.xbx", ROOT SAVE "profile.dat",
    ROOT SAVE "check=3Dpoint=2E=20", ROOT "TDATA/4d530004/=63on.log",
};

static void put_folder(mem_root *root, const saves *s) {
    for (size_t i = 0; i < FILE_COUNT; i++) root_put(root, HOST[i], s->f[i].data, s->f[i].len);
    root_put(root, ROOT "UDATA/454d0009/TitleMeta.xbx", (const uint8_t *)"another game's", 14);
    root_put(root, "Partition2/xboxdash.xbe", (const uint8_t *)"the console's", 13);
}

static void put_eeprom(mem_root *root, const char *name, const uint8_t section[48]) {
    uint8_t image[256] = { 0 };
    if (section) memcpy(image, section, 48);
    root_put(root, name, image, sizeof(image));
}

static void put_drive_as(mem_root *root, const char *name, const saves *s) {
    xb_guest g;
    xb_init(&g);
    xb_format(&g);
    xb_put_text(&g, "UDATA/454d0009/TitleMeta.xbx", "another game's");
    for (size_t i = 0; s && i < FILE_COUNT; i++) xb_put(&g, s->f[i].name, s->f[i].data, s->f[i].len);
    uint8_t *img = NULL;
    size_t len = 0;
    xb_qcow2(&g, 16, 2, 3, &img, &len);
    root_put(root, name, img, len);
    free(img);
    xb_free(&g);
}

static void put_drive(mem_root *root, const saves *s) { put_drive_as(root, DRIVE, s); }

static bool folder_holds(mem_root *root, const saves *s) {
    for (size_t i = 0; i < FILE_COUNT; i++) {
        const mem_file *f = root_find(root, HOST[i]);
        if (!f || f->len != s->f[i].len || memcmp(f->data, s->f[i].data, f->len) != 0) return false;
    }
    return true;
}

static bool drive_holds(mem_root *root, const saves *s) {
    xb_guest g;
    xb_tree t;
    xb_check check;
    const mem_file *f = root_find(root, DRIVE);
    xb_read_image(f->data, f->len, &g, &check);
    xb_walk(&g, &t);
    bool all = check.faults == 0 && t.faults == 0;
    for (size_t i = 0; i < FILE_COUNT; i++) all = all && xb_file_is(&g, &t, s->f[i].name, s->f[i].data, s->f[i].len);
    xb_free(&g);
    return all;
}

/* The unit holds exactly these files. */
static bool unit_holds(const sigil_sync_result *r, const saves *s) {
    sigil_zip_member *m = NULL;
    size_t n = 0, found = 0;
    if (!r || !r->data || sigil_zip_read_mem(r->data, r->len, 1u << 24, &m, &n) != SIGIL_OK) return false;
    for (size_t i = 0; i < n; i++) {
        for (size_t k = 0; k < FILE_COUNT; k++) {
            found += strcmp(m[i].name, s->f[k].name) == 0 && m[i].len == s->f[k].len &&
                     memcmp(m[i].data, s->f[k].data, m[i].len) == 0;
        }
    }
    sigil_zip_members_free(m, n);
    return found == FILE_COUNT && n == FILE_COUNT;
}

/* The unit's comment says its locked signatures use a key of zeros. Units are kept, so its form is fixed. */
static bool locked_zero(const sigil_sync_result *r) {
    static const char NOTE[] = "sigil xbox-locked-zero";
    size_t n = 0;
    const char *text = r && r->data ? sigil_zip_comment(r->data, r->len, &n) : NULL;
    return text && n == sizeof(NOTE) - 1 && memcmp(text, NOTE, n) == 0;
}

/* ---- requests --------------------------------------------------------------------- */

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    sigil_save_option  options[2];
    const char        *claimed[2];
} game;

/* xemu's drive and EEPROM are the files its settings name; `eeprom` false leaves eeprom_path out, as before it was read. */
static void make_game(game *g, mem_root *root, const char *layout, bool eeprom) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V5;
    g->result.platform = SIGIL_PLATFORM_XBOX;
    snprintf(g->result.title_id, sizeof(g->result.title_id), "MS-004");
    snprintf(g->result.save_id, sizeof(g->result.save_id), "4D530004");
    snprintf(g->result.xbox_signature_key, sizeof(g->result.xbox_signature_key), SIGNATURE_KEY);
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = layout;
    g->req.save.platform = "xbox";
    g->req.save.content_path = "Halo (USA).iso";
    g->req.save.result = &g->result;
    g->req.save.listing = root->listing;
    g->req.save.listing_count = root->count;
    g->req.save.open = root_open;
    g->req.save.open_ctx = root;
    g->req.write = root_write;
    g->req.remove = root_remove;
    g->req.write_ctx = root;
    if (strcmp(layout, "xemu") == 0) {
        g->options[0] = (sigil_save_option){ "hdd_path", "/home/me/xemu/" DRIVE };
        g->options[1] = (sigil_save_option){ "eeprom_path", "/home/me/xemu/eeprom.bin" };
        g->req.save.options = g->options;
        g->req.save.option_count = eeprom ? 2 : 1;
    }
}

static void use_state(game *g, const sigil_sync_result *r) {
    g->req.state = r->state;
    g->req.state_len = r->state_len;
}

/* ---- crossing ----------------------------------------------------------------------- */

/* A save made in xemu goes into xbased signed as xbased's games sign, and a
 * collect there gives the same unit back, byte for byte. */
static void check_xemu_to_xbased(void) {
    const char *where = "xemu to xbased";
    keys a = keys_of(RETAIL, 0x40), x = keys_of(ZEROS, 0), u = unit_keys();
    saves *theirs = made_on(&a, 1), *ours = made_on(&x, 1), *in_unit = made_on(&u, 1);
    mem_root xemu = { 0 }, xbased = { 0 };
    put_drive(&xemu, theirs);
    put_eeprom(&xemu, "eeprom.bin", EEPROM_A);
    game g;
    make_game(&g, &xemu, "xemu", true);
    sigil_sync_result *unit = NULL, *in = NULL, *out = NULL;
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK && unit_holds(unit, in_unit), where,
          "xemu's profile wasn't locked under the key of zeros in the unit");
    CHECK(locked_zero(unit), where, "the unit doesn't say its profile is locked under the key of zeros");

    /* An empty root, before xbased's first run: its EEPROM is the one every install makes. */
    make_game(&g, &xbased, "xbased", false);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &in) == SIGIL_OK && folder_holds(&xbased, ours), where,
          "the saves in xbased's folder aren't what a game there would have signed");
    CHECK(in && unit && strcmp(in->identity_hash, unit->identity_hash) == 0, where, "restore reports another identity");
    if (in) {
        make_game(&g, &xbased, "xbased", false);
        use_state(&g, in);
        CHECK(sigil_collect(&g.req, &out) == SIGIL_OK && out && !out->changed && out->len == unit->len &&
                  unit_holds(out, in_unit) && locked_zero(out),
              where, "a collect after the restore gives another unit");
        int writes = xbased.writes;
        sigil_sync_result *again = NULL;
        CHECK(sigil_restore(&g.req, unit->data, unit->len, &again) == SIGIL_OK && xbased.writes == writes, where,
              "restoring what is there wrote files");
        sigil_sync_result_free(again);
    }
    sigil_sync_result_free(out);
    sigil_sync_result_free(in);
    sigil_sync_result_free(unit);
    root_free(&xbased);
    root_free(&xemu);
    free(theirs);
    free(ours);
    free(in_unit);
}

/* A save made in xbased goes into xemu signed for the console its EEPROM is. */
static void check_xbased_to_xemu(void) {
    const char *where = "xbased to xemu";
    keys a = keys_of(RETAIL, 0x40), x = keys_of(ZEROS, 0), u = unit_keys();
    saves *ours = made_on(&x, 2), *theirs = made_on(&a, 2), *in_unit = made_on(&u, 2);
    mem_root xemu = { 0 }, xbased = { 0 };
    put_folder(&xbased, ours);
    game g;
    make_game(&g, &xbased, "xbased", false);
    sigil_sync_result *unit = NULL, *in = NULL, *out = NULL;
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK && unit_holds(unit, in_unit) && locked_zero(unit),
          where, "the unit isn't signed with the retail title key and the key of zeros");
    put_drive(&xemu, NULL);
    put_eeprom(&xemu, "eeprom.bin", EEPROM_A);
    make_game(&g, &xemu, "xemu", true);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &in) == SIGIL_OK && drive_holds(&xemu, theirs), where,
          "the saves on the drive aren't what a game on that console would have signed");
    if (in) {
        use_state(&g, in);
        CHECK(sigil_collect(&g.req, &out) == SIGIL_OK && out && !out->changed && unit_holds(out, in_unit) &&
                  locked_zero(out),
              where, "a collect after the restore gives another unit");
    }
    sigil_sync_result_free(out);
    sigil_sync_result_free(in);
    sigil_sync_result_free(unit);
    root_free(&xbased);
    root_free(&xemu);
    free(ours);
    free(theirs);
    free(in_unit);
}

/* Between two consoles' drives only the locked signatures change, and a
 * console's own save comes back as it was. Locking a save again needs the
 * game's key on any console, its own too. */
static void check_two_consoles(void) {
    const char *where = "between two xemu consoles";
    keys a = keys_of(RETAIL, 0x40), b = keys_of(RETAIL, 0x50);
    saves *on_a = made_on(&a, 3), *on_b = made_on(&b, 3);
    mem_root one = { 0 }, two = { 0 }, same = { 0 };
    put_drive(&one, on_a);
    put_eeprom(&one, "eeprom.bin", EEPROM_A);
    put_drive(&two, NULL);
    put_eeprom(&two, "eeprom.bin", EEPROM_B);
    put_drive(&same, NULL);
    put_eeprom(&same, "eeprom.bin", EEPROM_A);
    game g;
    make_game(&g, &one, "xemu", true);
    sigil_sync_result *unit = NULL, *r = NULL;
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK, where, "collect failed");
    make_game(&g, &two, "xemu", true);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_OK && drive_holds(&two, on_b), where,
          "the saves aren't locked to the other console");
    sigil_sync_result_free(r);
    r = NULL;
    make_game(&g, &same, "xemu", true);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_OK && drive_holds(&same, on_a), where,
          "the console the saves are from didn't get them back as they were");
    sigil_sync_result_free(r);
    r = NULL;
    put_drive(&same, NULL);
    same.writes = 0;
    make_game(&g, &same, "xemu", true);
    g.result.xbox_signature_key[0] = '\0';
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_ERR_NEEDS_KEY && r &&
              strcmp(r->problem, "xbox_signature_key") == 0 && same.writes == 0,
          where, "a save was locked again without the game's key");
    sigil_sync_result_free(r);
    sigil_sync_result_free(unit);
    root_free(&one);
    root_free(&two);
    root_free(&same);
    free(on_a);
    free(on_b);
}

/* X1 BOX keeps its EEPROM as eeprom.bin beside hdd.img, so it needs no setting. */
static void check_x1box(void) {
    const char *where = "x1box to xbased";
    keys b = keys_of(RETAIL, 0x50), x = keys_of(ZEROS, 0), u = unit_keys();
    saves *theirs = made_on(&b, 12), *ours = made_on(&x, 12), *in_unit = made_on(&u, 12);
    mem_root x1box = { 0 }, xbased = { 0 };
    put_drive_as(&x1box, "hdd.img", theirs);
    put_eeprom(&x1box, "eeprom.bin", EEPROM_B);
    game g;
    make_game(&g, &x1box, "x1box", false);
    sigil_sync_result *unit = NULL, *r = NULL;
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK && unit_holds(unit, in_unit) && locked_zero(unit), where,
          "X1 BOX's eeprom.bin wasn't read to take its console's lock off");
    make_game(&g, &xbased, "xbased", false);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_OK && folder_holds(&xbased, ours), where,
          "the saves aren't signed for xbased");
    sigil_sync_result_free(r);
    sigil_sync_result_free(unit);
    root_free(&x1box);
    root_free(&xbased);
    free(theirs);
    free(ours);
    free(in_unit);
}

/* ---- what older units and requests still do ---------------------------------------------- */

static void check_without_keys(void) {
    const char *where = "without keys";
    keys a = keys_of(RETAIL, 0x40), u = unit_keys();
    saves *on_a = made_on(&a, 4), *in_unit = made_on(&u, 4);
    mem_root xemu = { 0 }, other = { 0 };
    put_drive(&xemu, on_a);
    put_eeprom(&xemu, "eeprom.bin", EEPROM_A);
    game g;
    make_game(&g, &xemu, "xemu", false);
    sigil_sync_result *unit = NULL, *noted = NULL, *r = NULL;
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK && unit_holds(unit, on_a) && !locked_zero(unit), where,
          "with no eeprom_path the unit isn't what it was before the option");
    make_game(&g, &xemu, "xemu", true);
    CHECK(sigil_collect(&g.req, &noted) == SIGIL_OK && noted && unit_holds(noted, in_unit) && locked_zero(noted), where,
          "with eeprom_path the profile wasn't locked under the key of zeros");

    /* A unit from before the comment restores as it did, with keys and without. */
    for (int eeprom = 0; eeprom < 2; eeprom++) {
        put_drive(&other, NULL);
        put_eeprom(&other, "eeprom.bin", EEPROM_B);
        make_game(&g, &other, "xemu", eeprom);
        CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_OK && drive_holds(&other, on_a), where,
              "an older unit didn't restore as it is");
        sigil_sync_result_free(r);
        r = NULL;
    }

    /* One locked under the key of zeros needs the drive's EEPROM and the game's key. */
    put_drive(&other, NULL);
    other.writes = 0;
    make_game(&g, &other, "xemu", false);
    CHECK(noted && sigil_restore(&g.req, noted->data, noted->len, &r) == SIGIL_ERR_NEEDS_KEY && r &&
              strcmp(r->problem, "eeprom_path") == 0 && other.writes == 0,
          where, "a locked save was restored to a console sigil can't tell");
    sigil_sync_result_free(r);
    r = NULL;
    for (int older = 0; older < 2; older++) {
        make_game(&g, &other, "xemu", true);
        if (older) g.result.struct_version = SIGIL_RESULT_V4;
        else g.result.xbox_signature_key[0] = '\0';
        CHECK(noted && sigil_restore(&g.req, noted->data, noted->len, &r) == SIGIL_ERR_NEEDS_KEY && r &&
                  strcmp(r->problem, "xbox_signature_key") == 0 && other.writes == 0,
              where, "a save was locked to a console without the game's key");
        sigil_sync_result_free(r);
        r = NULL;
    }
    sigil_sync_result_free(noted);
    sigil_sync_result_free(unit);
    root_free(&xemu);
    root_free(&other);
    free(on_a);
    free(in_unit);
}

/* ---- refusals on xbased -------------------------------------------------------------------- */

static void check_refusals(void) {
    const char *where = "refusals";
    keys x = keys_of(ZEROS, 0), a = keys_of(RETAIL, 0x40);
    saves *ours = made_on(&x, 5), *theirs = made_on(&a, 5);
    mem_root root = { 0 };
    put_folder(&root, ours);
    game g;
    sigil_sync_result *r = NULL;

    make_game(&g, &root, "xbased", false);
    g.result.xbox_signature_key[0] = '\0';
    CHECK(sigil_collect(&g.req, &r) == SIGIL_ERR_NEEDS_KEY && r && strcmp(r->problem, "xbox_signature_key") == 0, where,
          "collect signed for a retail console without the game's key");
    sigil_sync_result_free(r);
    r = NULL;

    /* Files nothing signs: named, and copied as they are once the user says so. */
    static const uint8_t PLAIN[] = "a file its game never signed, or signs in a place sigil doesn't look";
    root_put(&root, ROOT SAVE "Notes.txt", PLAIN, sizeof(PLAIN));
    root_put(&root, ROOT SAVE "other.txt", PLAIN, sizeof(PLAIN));
    make_game(&g, &root, "xbased", false);
    CHECK(sigil_collect(&g.req, &r) == SIGIL_ERR_CRYPTO && r && !r->data &&
              strcmp(r->problem, SAVE "Notes.txt\n" SAVE "other.txt") == 0,
          where, "collect didn't name the files it can't sign again");
    sigil_sync_result_free(r);
    r = NULL;
    g.claimed[0] = SAVE "Notes.txt";
    g.claimed[1] = SAVE "other.txt";
    g.req.claimed = g.claimed;
    g.req.claimed_count = 2;
    CHECK(sigil_collect(&g.req, &r) == SIGIL_OK && r && r->data, where, "files the user claimed stopped the collect");
    sigil_sync_result *unit = r;
    r = NULL;

    mem_root empty = { 0 };
    make_game(&g, &empty, "xbased", false);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_ERR_CRYPTO && r && empty.writes == 0 &&
              strcmp(r->problem, SAVE "Notes.txt\n" SAVE "other.txt") == 0,
          where, "restore didn't name the files it can't sign again");
    sigil_sync_result_free(r);
    r = NULL;
    g.claimed[0] = SAVE "Notes.txt";
    g.claimed[1] = SAVE "other.txt";
    g.req.claimed = g.claimed;
    g.req.claimed_count = 2;
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_OK && folder_holds(&empty, ours) &&
              root_find(&empty, ROOT SAVE "Notes.txt") &&
              memcmp(root_find(&empty, ROOT SAVE "Notes.txt")->data, PLAIN, sizeof(PLAIN)) == 0,
          where, "claimed files weren't copied as they are beside the signed ones");
    sigil_sync_result_free(r);
    r = NULL;
    sigil_sync_result_free(unit);
    unit = NULL;
    root_free(&empty);

    /* A locked save whose unit doesn't name its console can't be told from a broken one. */
    mem_root xemu = { 0 };
    put_drive(&xemu, theirs);
    make_game(&g, &xemu, "xemu", false);
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK, where, "collect failed");
    make_game(&g, &empty, "xbased", false);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_ERR_CRYPTO && r &&
              strcmp(r->problem, SAVE "profile.dat") == 0 && empty.writes == 0,
          where, "a save locked to a console the unit doesn't name went in");
    sigil_sync_result_free(r);
    r = NULL;
    sigil_sync_result_free(unit);
    root_free(&xemu);
    root_free(&empty);

    /* An EEPROM no console's key opens. */
    put_drive(&xemu, theirs);
    uint8_t junk[256];
    memset(junk, 7, sizeof(junk));
    root_put(&xemu, "eeprom.bin", junk, sizeof(junk));
    make_game(&g, &xemu, "xemu", true);
    CHECK(sigil_collect(&g.req, &r) == SIGIL_ERR_DAMAGED && r && strcmp(r->problem, "eeprom.bin") == 0, where,
          "an EEPROM that doesn't open wasn't named");
    sigil_sync_result_free(r);
    root_free(&xemu);
    root_free(&root);
    free(ours);
    free(theirs);
}

/* ---- xbased's folder ------------------------------------------------------------------------- */

/* xbased looks names up without case, so a folder spelled another way is the
 * game's: its files are read, and restore writes into it. */
static void check_folder(void) {
    const char *where = "xbased's folder";
    keys x = keys_of(ZEROS, 0);
    saves *old = made_on(&x, 6), *newer = made_on(&x, 7);
    mem_root from = { 0 }, root = { 0 };
    put_folder(&from, newer);
    game g;
    make_game(&g, &from, "xbased", false);
    sigil_sync_result *unit = NULL, *r = NULL;
    CHECK(sigil_collect(&g.req, &unit) == SIGIL_OK, where, "collect failed");

    root_put(&root, "Partition1/UDATA/4D530004/0a1b2c3d4e5f/PROFILE.dat", old->f[3].data, old->f[3].len);
    root_put(&root, "Partition1/UDATA/4D530004/0a1b2c3d4e5f/old.dat", old->f[3].data, old->f[3].len);
    root_put(&root, "Partition1/UDATA/454d0009/TitleMeta.xbx", (const uint8_t *)"another game's", 14);
    root_put(&root, "Partition1/UDATA/4d53000/TitleMeta.xbx", (const uint8_t *)"a longer id's start", 19);
    make_game(&g, &root, "xbased", false);
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_ERR_CONFLICT && root.writes == 0, where,
          "a save under a folder in another case was overwritten without asking");
    sigil_sync_result_free(r);
    r = NULL;
    g.req.overwrite_local = 1;
    CHECK(unit && sigil_restore(&g.req, unit->data, unit->len, &r) == SIGIL_OK, where, "restore failed");
    const mem_file *f = root_find(&root, "Partition1/UDATA/4D530004/0a1b2c3d4e5f/PROFILE.dat");
    CHECK(f && memcmp(f->data, newer->f[3].data, f->len) == 0, where, "the file there wasn't the one written");
    CHECK(!root_find(&root, HOST[3]), where, "a second folder of the game's was made beside the one there");
    CHECK(root_find(&root, "Partition1/UDATA/4D530004/0a1b2c3d4e5f/check=3Dpoint=2E=20"), where,
          "a new file didn't go in the folder there");
    CHECK(!root_find(&root, "Partition1/UDATA/4D530004/0a1b2c3d4e5f/old.dat"), where, "a file the unit doesn't have stayed");
    CHECK(root_find(&root, "Partition1/UDATA/454d0009/TitleMeta.xbx") && root_find(&root, "Partition1/UDATA/4d53000/TitleMeta.xbx"),
          where, "another game's file went");
    sigil_sync_result_free(r);
    r = NULL;

    /* One file under two spellings of its folder is one name to the console. */
    root_put(&root, HOST[3], old->f[3].data, old->f[3].len);
    make_game(&g, &root, "xbased", false);
    CHECK(sigil_collect(&g.req, &r) == SIGIL_ERR_UNSUPPORTED_FORMAT, where, "two files of one name went in a unit");
    sigil_sync_result_free(r);
    r = NULL;

    /* An EEPROM of xbased's older versions, which kept its section in the clear. */
    keys own = { ZEROS, { 0 } }, u = unit_keys();
    for (int i = 0; i < 16; i++) own.hd[i] = (uint8_t)(0x90 + i);
    saves *mine = made_on(&own, 8), *mine_in_unit = made_on(&u, 8);
    mem_root legacy = { 0 };
    put_folder(&legacy, mine);
    uint8_t image[256] = { 0 };
    memcpy(image + 0x36, own.hd, 16);
    root_put(&legacy, "eeprom.bin", image, sizeof(image));
    make_game(&g, &legacy, "xbased", false);
    CHECK(sigil_collect(&g.req, &r) == SIGIL_OK && unit_holds(r, mine_in_unit) && locked_zero(r), where,
          "the key of an older eeprom.bin wasn't read");
    sigil_sync_result_free(r);
    r = NULL;

    /* No saves is no unit, with no key asked for. */
    mem_root none = { 0 };
    root_put(&none, "Partition1/UDATA/454d0009/TitleMeta.xbx", (const uint8_t *)"another game's", 14);
    make_game(&g, &none, "xbased", false);
    g.result.xbox_signature_key[0] = '\0';
    CHECK(sigil_collect(&g.req, &r) == SIGIL_OK && r && !r->data, where, "a folder with none of the game's saves gave a unit");
    sigil_sync_result_free(r);

    sigil_sync_result_free(unit);
    root_free(&none);
    root_free(&legacy);
    root_free(&root);
    root_free(&from);
    free(mine);
    free(mine_in_unit);
    free(old);
    free(newer);
}

/* A save changed in xbased after a restore stops the next restore, and one the game didn't touch doesn't. */
static void check_conflict(void) {
    const char *where = "conflict";
    keys a = keys_of(RETAIL, 0x40), x = keys_of(ZEROS, 0);
    saves *first = made_on(&a, 9), *second = made_on(&a, 10), *played = made_on(&x, 11), *second_here = made_on(&x, 10);
    mem_root xemu = { 0 }, xbased = { 0 };
    put_eeprom(&xemu, "eeprom.bin", EEPROM_A);
    game g;
    sigil_sync_result *one = NULL, *two = NULL, *in = NULL, *r = NULL;
    put_drive(&xemu, first);
    make_game(&g, &xemu, "xemu", true);
    CHECK(sigil_collect(&g.req, &one) == SIGIL_OK, where, "collect failed");
    put_drive(&xemu, second);
    make_game(&g, &xemu, "xemu", true);
    CHECK(sigil_collect(&g.req, &two) == SIGIL_OK, where, "collect failed");
    make_game(&g, &xbased, "xbased", false);
    CHECK(one && sigil_restore(&g.req, one->data, one->len, &in) == SIGIL_OK, where, "restore failed");
    if (one && two && in) {
        make_game(&g, &xbased, "xbased", false);
        use_state(&g, in);
        CHECK(sigil_restore(&g.req, two->data, two->len, &r) == SIGIL_OK && folder_holds(&xbased, second_here), where,
              "a newer unit didn't go over saves the game hadn't touched");
        sigil_sync_result_free(in);
        in = r;
        r = NULL;
        put_folder(&xbased, played);
        make_game(&g, &xbased, "xbased", false);
        use_state(&g, in);
        CHECK(sigil_restore(&g.req, one->data, one->len, &r) == SIGIL_ERR_CONFLICT && r && r->conflict &&
                  folder_holds(&xbased, played),
              where, "a restore went over saves the game had written");
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(in);
    sigil_sync_result_free(one);
    sigil_sync_result_free(two);
    root_free(&xemu);
    root_free(&xbased);
    free(first);
    free(second);
    free(played);
    free(second_here);
}

int main(void) {
    check_xemu_to_xbased();
    check_xbased_to_xemu();
    check_two_consoles();
    check_x1box();
    check_without_keys();
    check_refusals();
    check_folder();
    check_conflict();
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("ok unit_sync_xbased\n");
    return 0;
}
