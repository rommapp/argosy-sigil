// SPDX-License-Identifier: MPL-2.0
/* Folder saves kept per user profile: the yuzu forks, Cemu, Vita3K and RPCS3,
 * against the saves and profile lists pulled from an AYN Odin 3, Xenia Canary
 * and Edge against real Xbox 360 saves, and shadPS4 against its own. */
#include "save_corpus.h"
#include "legacy_units.h"
#include "x360_headers.h"
#include <inttypes.h>
#include <stdbool.h>

#define TEST_SKIP    77
#define EDEN_USER    "125D2DBAEBDEB11000296E1E1ECBF401"
#define CITRON_USER  "735DA01FA7EAE565C8FAA61E710195E5"
#define ZERO_USER    "00000000000000000000000000000000"
#define STRAY_USER   "1000296E1E1ECBF40100000000000000"
#define SAVE_ROOT    "nand/user/save/0000000000000000/"
#define EDEN_SAVES   SAVE_ROOT EDEN_USER "/"
#define DEVICE_SAVES SAVE_ROOT ZERO_USER "/"
#define PROFILES_DAT "nand/system/save/8000000000000010/su/avators/profiles.dat"
#define ANDROID_EDEN "Android/data/dev.eden.eden_emulator/files/"
#define BOTW         "01007EF00011E000"
#define ACNH         "01006F8002326000"
#define MK8D         "0100152000022000"
#define SSBU         "01006A800016E000"
#define CEMU_SAVES   "mlc01/usr/save/00050000/"
#define CEMU_ACT     "mlc01/usr/save/system/act/"
#define WIIU_BOTW    "101c9400"
#define WIIU_LAND    "10102000"

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

static void expect_rc(const char *where, int got, int want) {
    if (got == want) return;
    char what[96];
    snprintf(what, sizeof(what), "rc %d, want %d", got, want);
    fail(where, what);
}

static corpus_table g_switch, g_wiiu, g_vita, g_x360, g_psp, g_ps4;

/* True when sample `id` of `platform` is on disk; else check `check` says
 * so and is skipped, so whoever has some of the samples runs the checks
 * those cover. */
static bool present(const char *check, const corpus_table *t, const char *platform, const char *id) {
    if (corpus_present(t, platform, id)) return true;
    fprintf(stderr, "SKIP %s: sample %s/%s missing\n", check, platform, id);
    return false;
}
#define HAVE_SWITCH(check, id) present(check, &g_switch, "switch", id)
#define HAVE_WIIU(check, id)   present(check, &g_wiiu, "wiiu", id)
#define HAVE_VITA(check, id)   present(check, &g_vita, "psvita", id)
#define HAVE_PSP(check, id)    present(check, &g_psp, "psp", id)
#define HAVE_PS4(check, id)    present(check, &g_ps4, "ps4", id)

/* Puts every file of sample `id` into `root` under `prefix`, a path starting
 * with `strip` losing it first. Returns how many it put. */
static size_t put_sample(mem_root *root, const corpus_table *t, const char *platform, const char *id,
                         const char *strip, const char *prefix) {
    size_t put = 0;
    for (size_t r = 0; r < t->nrows; r++) {
        if (strcmp(corpus_get(t, r, "id"), id) != 0) continue;
        const char *path = corpus_get(t, r, "path");
        if (strip && strncmp(path, strip, strlen(strip)) != 0) continue;
        size_t len = 0;
        uint8_t *data = corpus_sample(t, platform, id, path, &len);
        if (!data) continue;
        char full[SIGIL_SAVE_PATH_MAX];
        snprintf(full, sizeof(full), "%s%s", prefix, path + (strip ? strlen(strip) : 0));
        root_put(root, full, data, len);
        free(data);
        put++;
    }
    return put;
}

static void put_text(mem_root *root, const char *path, const char *text) {
    root_put(root, path, (const uint8_t *)text, strlen(text));
}

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    mem_root          *root;
} game;

static void make_game(game *g, mem_root *root, const char *layout, const char *platform, const char *save_id) {
    memset(g, 0, sizeof(*g));
    g->root = root;
    g->result.struct_version = SIGIL_RESULT_V3;
    g->result.platform = sigil_platform_from_slug(platform);
    snprintf(g->result.title_id, sizeof(g->result.title_id), "%s", save_id);
    snprintf(g->result.save_id, sizeof(g->result.save_id), "%s", save_id);
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = layout;
    g->req.save.platform = platform;
    g->req.save.content_path = "game.bin";
    g->req.save.result = &g->result;
    g->req.save.listing = root->listing;
    g->req.save.open = root_open;
    g->req.save.open_ctx = root;
    g->req.write = root_write;
    g->req.remove = root_remove;
    g->req.write_ctx = root;
}

static int collect(game *g, sigil_sync_result **out) {
    g->req.save.listing_count = g->root->count;
    *out = NULL;
    return sigil_collect(&g->req, out);
}

static int restore(game *g, const sigil_sync_result *unit, sigil_sync_result **out) {
    g->req.save.listing_count = g->root->count;
    *out = NULL;
    return sigil_restore(&g->req, unit->data, unit->len, out);
}

static void keep_state(game *g, const sigil_sync_result *r) {
    g->req.state = r->state;
    g->req.state_len = r->state_len;
}

/* The unit's member names, or 0 when it isn't a zip. */
static size_t unit_names(const sigil_sync_result *r, char (*names)[SIGIL_SAVE_ENTRY_MAX], size_t cap) {
    sigil_zip_member *members = NULL;
    size_t count = 0;
    if (!r || !r->data || sigil_zip_read_mem(r->data, r->len, 1u << 30, &members, &count) != SIGIL_OK) return 0;
    for (size_t i = 0; i < count && i < cap; i++) snprintf(names[i], SIGIL_SAVE_ENTRY_MAX, "%s", members[i].name);
    sigil_zip_members_free(members, count);
    return count < cap ? count : cap;
}

/* The unit member `name` holds exactly `data`. */
static bool unit_member_is(const sigil_sync_result *r, const char *name, const uint8_t *data, size_t len) {
    sigil_zip_member *m = NULL;
    size_t n = 0;
    bool same = false;
    if (!r || !r->data || sigil_zip_read_mem(r->data, r->len, 1u << 30, &m, &n) != SIGIL_OK) return false;
    for (size_t i = 0; i < n; i++) {
        if (strcmp(m[i].name, name) == 0) same = m[i].len == len && memcmp(m[i].data, data, len) == 0;
    }
    sigil_zip_members_free(m, n);
    return same;
}

static bool unit_has(const sigil_sync_result *r, const char *name) {
    char names[160][SIGIL_SAVE_ENTRY_MAX];
    size_t n = unit_names(r, names, 160);
    for (size_t i = 0; i < n; i++) {
        if (strcmp(names[i], name) == 0) return true;
    }
    return false;
}

/* Every member of the unit starts with `prefix` and none holds `banned`. */
static bool unit_all(const sigil_sync_result *r, const char *prefix, const char *banned, size_t want) {
    char names[160][SIGIL_SAVE_ENTRY_MAX];
    size_t n = unit_names(r, names, 160);
    if (n != want) return false;
    for (size_t i = 0; i < n; i++) {
        if (strncmp(names[i], prefix, strlen(prefix)) != 0) return false;
        if (banned && strstr(names[i], banned)) return false;
    }
    return true;
}

/* A zip of `count` name and text pairs. */
static sigil_sync_result *unit_of(const char *const *pairs, size_t count) {
    sigil_zip_member members[16];
    for (size_t i = 0; i < count; i++) {
        snprintf(members[i].name, sizeof(members[i].name), "%s", pairs[2 * i]);
        members[i].data = (uint8_t *)pairs[2 * i + 1];
        members[i].len = strlen(pairs[2 * i + 1]);
    }
    sigil_sync_result *r = (sigil_sync_result *)calloc(1, sizeof(*r));
    sigil_zip_store(members, count, &r->data, &r->len);
    return r;
}

static void unit_of_free(sigil_sync_result *r) {
    if (r) free(r->data);
    free(r);
}

static bool root_holds(mem_root *root, const char *path, const char *text) {
    mem_file *f = root_find(root, path);
    return f && f->len == strlen(text) && memcmp(f->data, text, f->len) == 0;
}

static bool same_file(mem_root *a, const char *path_a, mem_root *b, const char *path_b) {
    mem_file *x = root_find(a, path_a), *y = root_find(b, path_b);
    return x && y && x->len == y->len && memcmp(x->data, y->data, x->len) == 0;
}

/* The Eden profile list, the Eden user's Breath of the Wild save, the device
 * save of Animal Crossing and the stray folder Eden keeps, under `prefix`. */
static size_t eden_root(mem_root *root, const char *prefix) {
    char at[SIGIL_SAVE_PATH_MAX];
    snprintf(at, sizeof(at), "%s%s", prefix, "nand/system/save/8000000000000010/su/avators/");
    put_sample(root, &g_switch, "switch", "eden-profile", NULL, at);
    snprintf(at, sizeof(at), "%s%s", prefix, EDEN_SAVES);
    size_t botw = put_sample(root, &g_switch, "switch", "botw-eden", NULL, at);
    snprintf(at, sizeof(at), "%s%s", prefix, DEVICE_SAVES);
    put_sample(root, &g_switch, "switch", "acnh-eden-jksv-meta", NULL, at);
    snprintf(at, sizeof(at), "%s%s%s/%s/.yuzu_save_size", prefix, SAVE_ROOT, STRAY_USER, BOTW);
    root_put(root, at, (const uint8_t *)"0123456789abcdef", 16);
    snprintf(at, sizeof(at), "%s%s%s/%s/option.sav", prefix, SAVE_ROOT, STRAY_USER, BOTW);
    put_text(root, at, "a folder the profile list doesn't name");
    return botw;
}

static size_t sample_count(const corpus_table *t, const char *id) {
    size_t n = 0;
    for (size_t r = 0; r < t->nrows; r++) n += strcmp(corpus_get(t, r, "id"), id) == 0;
    return n;
}

/* ---- yuzu forks ------------------------------------------------------------------ */

static void check_eden_collect(sigil_sync_result **botw_unit, sigil_sync_result **acnh_unit) {
    if (!(HAVE_SWITCH("eden collect", "acnh-eden-jksv-meta") &&
          HAVE_SWITCH("eden collect", "botw-eden") &&
          HAVE_SWITCH("eden collect", "eden-profile"))) {
        return;
    }
    mem_root root = {0};
    size_t botw = eden_root(&root, "");
    game g;
    make_game(&g, &root, "eden", "switch", BOTW);
    sigil_sync_result *r = NULL;
    expect_rc("eden collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, EDEN_USER) != 0) fail("eden collect", "profile is not Eden's");
    if (!r || r->profile_count != 1 || strcmp(r->profiles[0].name, "Eden") != 0) fail("eden collect", "profiles");
    if (!r || strcmp(r->artifact, BOTW ".zip") != 0 || r->shape != SIGIL_SAVE_SHAPE_FOLDER) {
        fail("eden collect", "artifact or shape");
    }
    if (!unit_all(r, BOTW "/", EDEN_USER, botw)) fail("eden collect", "members carry the profile or miss files");
    if (!unit_has(r, BOTW "/option.sav")) fail("eden collect", "option.sav missing");
    *botw_unit = r;

    make_game(&g, &root, "eden", "switch", ACNH);
    r = NULL;
    expect_rc("eden device collect", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, "device/" ACNH "/", NULL, sample_count(&g_switch, "acnh-eden-jksv-meta"))) {
        fail("eden device collect", "device save not under device/");
    }
    *acnh_unit = r;
    root_free(&root);
}

static void check_sidecar(void) {
    if (!(HAVE_SWITCH("sidecar", "citron-profile") &&
          HAVE_SWITCH("sidecar", "eden-profile") &&
          HAVE_SWITCH("sidecar", "ssbu-eden-sidecar"))) {
        return;
    }
    mem_root root = {0};
    put_sample(&root, &g_switch, "switch", "eden-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    size_t n = put_sample(&root, &g_switch, "switch", "ssbu-eden-sidecar", NULL, EDEN_SAVES);
    game g;
    make_game(&g, &root, "eden", "switch", SSBU);
    sigil_sync_result *r = NULL;
    expect_rc("sidecar collect", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, SSBU "/", NULL, n - 1) || unit_has(r, SSBU "/.yuzu_save_size")) {
        fail("sidecar collect", "size file travelled in the unit");
    }
    mem_root other = {0};
    put_sample(&other, &g_switch, "switch", "citron-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    root_put(&other, SAVE_ROOT CITRON_USER "/" SSBU "/.citron_save_size", (const uint8_t *)"citron-own-size", 15);
    game c;
    make_game(&c, &other, "citron", "switch", SSBU);
    c.req.overwrite_local = 1;
    sigil_sync_result *w = NULL;
    expect_rc("sidecar restore", restore(&c, r, &w), SIGIL_OK);
    if (!root_holds(&other, SAVE_ROOT CITRON_USER "/" SSBU "/.citron_save_size", "citron-own-size")) {
        fail("sidecar restore", "the target's own size file went");
    }
    if (root_find(&other, SAVE_ROOT CITRON_USER "/" SSBU "/.yuzu_save_size")) fail("sidecar restore", "size file written");
    sigil_sync_result_free(w);

    /* A unit that carries a size file, as one zipped by hand may: restore
     * leaves the emulator's own alone and reads back as what it wrote. */
    const char *const carried[] = { SSBU "/.yuzu_save_size", "the source's size", SSBU "/save.bin", "save" };
    sigil_sync_result *by_hand = unit_of(carried, 2);
    mem_root mine = {0};
    put_sample(&mine, &g_switch, "switch", "eden-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    put_text(&mine, EDEN_SAVES SSBU "/.yuzu_save_size", "own size");
    game e;
    make_game(&e, &mine, "eden", "switch", SSBU);
    w = NULL;
    expect_rc("carried size file", restore(&e, by_hand, &w), SIGIL_OK);
    if (!root_holds(&mine, EDEN_SAVES SSBU "/.yuzu_save_size", "own size")) fail("carried size file", "overwritten");
    if (mine.writes != 1) fail("carried size file", "write count");
    keep_state(&e, w);
    sigil_sync_result *back = NULL;
    expect_rc("carried size file collect", collect(&e, &back), SIGIL_OK);
    if (!back || !w || back->changed || strcmp(back->identity_hash, w->identity_hash) != 0) {
        fail("carried size file collect", "reads back changed");
    }
    sigil_sync_result_free(back);
    sigil_sync_result_free(w);
    unit_of_free(by_hand);
    root_free(&mine);
    sigil_sync_result_free(r);
    root_free(&other);
    root_free(&root);
}

static void check_cross_fork(const sigil_sync_result *botw) {
    if (!(HAVE_SWITCH("cross fork", "citron-profile"))) return;
    mem_root root = {0};
    put_sample(&root, &g_switch, "switch", "citron-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    game g;
    make_game(&g, &root, "citron", "switch", BOTW);
    sigil_sync_result *r = NULL;
    expect_rc("cross fork restore", restore(&g, botw, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, CITRON_USER) != 0) fail("cross fork restore", "profile is not citron's");
    if (!root_find(&root, SAVE_ROOT CITRON_USER "/" BOTW "/option.sav")) fail("cross fork restore", "option.sav");
    if (root.writes != (int)sample_count(&g_switch, "botw-eden")) fail("cross fork restore", "write count");
    if (r && strcmp(r->identity_hash, botw->identity_hash) != 0) fail("cross fork restore", "identity differs");
    keep_state(&g, r);
    sigil_sync_result *again = NULL;
    expect_rc("cross fork collect", collect(&g, &again), SIGIL_OK);
    if (!again || again->changed || strcmp(again->identity_hash, botw->identity_hash) != 0) {
        fail("cross fork collect", "the restored save reads back changed");
    }
    sigil_sync_result_free(again);
    sigil_sync_result_free(r);
    root_free(&root);
}

static void check_split(void) {
    if (!(HAVE_SWITCH("split", "citron-profile") &&
          HAVE_SWITCH("split", "eden-profile") &&
          HAVE_SWITCH("split", "mk8d-eden-split"))) {
        return;
    }
    mem_root root = {0};
    put_sample(&root, &g_switch, "switch", "eden-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    size_t user = put_sample(&root, &g_switch, "switch", "mk8d-eden-split", "user/", EDEN_SAVES);
    size_t device = put_sample(&root, &g_switch, "switch", "mk8d-eden-split", "device/", DEVICE_SAVES);
    game g;
    make_game(&g, &root, "eden", "switch", MK8D);
    sigil_sync_result *r = NULL;
    expect_rc("split collect", collect(&g, &r), SIGIL_OK);
    char names[16][SIGIL_SAVE_ENTRY_MAX];
    if (unit_names(r, names, 16) != user + device) fail("split collect", "member count");
    if (!unit_has(r, MK8D "/ghostlist.dat") || !unit_has(r, "device/" MK8D "/sg33.dat")) fail("split collect", "areas");

    mem_root other = {0};
    put_sample(&other, &g_switch, "switch", "citron-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    game c;
    make_game(&c, &other, "citron", "switch", MK8D);
    sigil_sync_result *w = NULL;
    expect_rc("split restore", restore(&c, r, &w), SIGIL_OK);
    if (!same_file(&root, DEVICE_SAVES MK8D "/sg33.dat", &other, DEVICE_SAVES MK8D "/sg33.dat")) {
        fail("split restore", "device save not in the device folder");
    }
    if (!same_file(&root, EDEN_SAVES MK8D "/userdata.dat", &other, SAVE_ROOT CITRON_USER "/" MK8D "/userdata.dat")) {
        fail("split restore", "account save not under the profile");
    }
    sigil_sync_result_free(w);

    /* A unit with only the account part leaves the device save alone. */
    mem_root account_only = {0};
    put_sample(&account_only, &g_switch, "switch", "eden-profile", NULL, "nand/system/save/8000000000000010/su/avators/");
    put_sample(&account_only, &g_switch, "switch", "mk8d-eden-split", "user/", EDEN_SAVES);
    put_text(&account_only, EDEN_SAVES MK8D "/userdata.dat", "played on another device");
    game a;
    make_game(&a, &account_only, "eden", "switch", MK8D);
    sigil_sync_result *part = NULL;
    expect_rc("account part collect", collect(&a, &part), SIGIL_OK);
    keep_state(&g, r);
    sigil_sync_result *back = NULL;
    expect_rc("account part restore", restore(&g, part, &back), SIGIL_OK);
    if (!root_holds(&root, EDEN_SAVES MK8D "/userdata.dat", "played on another device")) {
        fail("account part restore", "account part not written");
    }
    if (!root_find(&root, DEVICE_SAVES MK8D "/sg33.dat")) fail("account part restore", "device save removed");
    sigil_sync_result_free(back);
    sigil_sync_result_free(part);
    sigil_sync_result_free(r);
    root_free(&account_only);
    root_free(&other);
    root_free(&root);
}

static void check_root_too_high(const sigil_sync_result *botw) {
    if (!(HAVE_SWITCH("root too high", "citron-profile"))) return;
    mem_root root = {0};
    eden_root(&root, ANDROID_EDEN);
    game g;
    make_game(&g, &root, "eden", "switch", BOTW);
    sigil_sync_result *r = NULL;
    expect_rc("high collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->identity_hash, botw->identity_hash) != 0) fail("high collect", "not the save collected at base");
    sigil_sync_result_free(r);

    mem_root fresh = {0};
    put_sample(&fresh, &g_switch, "switch", "citron-profile", NULL,
               "Android/data/org.citron.emu/files/nand/system/save/8000000000000010/su/avators/");
    game c;
    make_game(&c, &fresh, "citron", "switch", BOTW);
    r = NULL;
    expect_rc("high restore", restore(&c, botw, &r), SIGIL_OK);
    if (!root_find(&fresh, "Android/data/org.citron.emu/files/" SAVE_ROOT CITRON_USER "/" BOTW "/option.sav")) {
        fail("high restore", "not written under the base the listing shows");
    }
    sigil_sync_result_free(r);

    put_text(&fresh, "Android/data/org.other.emu/files/" SAVE_ROOT CITRON_USER "/" BOTW "/x.sav", "x");
    r = NULL;
    expect_rc("two bases", collect(&c, &r), SIGIL_ERR_AMBIGUOUS);
    if (!r || !strstr(r->problem, "Android/data/org.citron.emu/files/") ||
        !strstr(r->problem, "Android/data/org.other.emu/files/")) {
        fail("two bases", "problem does not name both");
    }
    sigil_sync_result_free(r);
    root_free(&fresh);
    root_free(&root);
}

static void check_root_too_low(const sigil_sync_result *botw, const sigil_sync_result *acnh) {
    mem_root root = {0};
    put_sample(&root, &g_switch, "switch", "botw-eden", NULL, "");
    game g;
    make_game(&g, &root, "eden", "switch", BOTW);
    g.req.save.root_path = "/storage/emulated/0/" ANDROID_EDEN SAVE_ROOT EDEN_USER;
    sigil_sync_result *r = NULL;
    expect_rc("low collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, EDEN_USER) != 0) fail("low collect", "profile not taken from the root path");
    if (!r || strcmp(r->identity_hash, botw->identity_hash) != 0) fail("low collect", "not the save collected at base");
    sigil_sync_result_free(r);

    r = NULL;
    expect_rc("low device restore", restore(&g, acnh, &r), SIGIL_ERR_NO_TARGET);
    if (!r || strncmp(r->problem, "device/" ACNH "/", strlen("device/" ACNH "/")) != 0) {
        fail("low device restore", "problem does not name the device member");
    }
    if (root.writes) fail("low device restore", "wrote");
    sigil_sync_result_free(r);

    game d;
    make_game(&d, &root, "eden", "switch", ACNH);
    d.req.save.root_path = g.req.save.root_path;
    r = NULL;
    expect_rc("low device collect", collect(&d, &r), SIGIL_OK);
    if (!r || r->data) fail("low device collect", "found a device save out of reach");
    sigil_sync_result_free(r);

    g.req.save.root_path = "C:\\Users\\me\\AppData\\Roaming\\eden\\nand\\user\\save\\0000000000000000\\" EDEN_USER "\\";
    r = NULL;
    expect_rc("windows root", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->identity_hash, botw->identity_hash) != 0) fail("windows root", "not the same save");
    sigil_sync_result_free(r);

    /* Above the profiles, with the profile list out of reach: the profile
     * folders holding files stand for the profiles. */
    mem_root mid = {0};
    put_sample(&mid, &g_switch, "switch", "botw-eden", NULL, EDEN_USER "/");
    root_put(&mid, STRAY_USER "/" BOTW "/.yuzu_save_size", (const uint8_t *)"0123456789abcdef", 16);
    game m;
    make_game(&m, &mid, "eden", "switch", BOTW);
    m.req.save.root_path = "/data/eden/nand/user/save/0000000000000000";
    r = NULL;
    expect_rc("mid collect", collect(&m, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, EDEN_USER) != 0 || r->profile_count != 1) fail("mid collect", "folder profile");
    if (!r || strcmp(r->identity_hash, botw->identity_hash) != 0) fail("mid collect", "not the same save");
    sigil_sync_result_free(r);
    root_free(&mid);

    g.req.save.root_path = "/data/eden/nand/user/save/0000000000000000/" EDEN_USER "/" BOTW "/0";
    r = NULL;
    expect_rc("inside save folder", collect(&g, &r), SIGIL_ERR_INVALID_ARG);
    sigil_sync_result_free(r);
    root_free(&root);
}

/* Eden's profile list with the Citron profile added as a second user. */
static void two_profiles(mem_root *root) {
    size_t eden_len = 0, citron_len = 0;
    uint8_t *eden = corpus_sample(&g_switch, "switch", "eden-profile", "profiles.dat", &eden_len);
    uint8_t *citron = corpus_sample(&g_switch, "switch", "citron-profile", "profiles.dat", &citron_len);
    if (eden && citron && eden_len >= 0x10 + 2 * 0xC8 && citron_len >= 0x10 + 0xC8) {
        memcpy(eden + 0x10 + 0xC8, citron + 0x10, 0xC8);
        root_put(root, PROFILES_DAT, eden, eden_len);
    }
    free(eden);
    free(citron);
}

static void check_two_profiles(const sigil_sync_result *botw, const sigil_sync_result *acnh) {
    if (!(HAVE_SWITCH("two profiles", "citron-profile"))) return;
    mem_root root = {0};
    two_profiles(&root);
    put_sample(&root, &g_switch, "switch", "botw-eden", NULL, EDEN_SAVES);
    game g;
    make_game(&g, &root, "eden", "switch", BOTW);
    sigil_sync_result *r = NULL;
    expect_rc("two profiles collect", collect(&g, &r), SIGIL_ERR_AMBIGUOUS);
    if (!r || !strstr(r->problem, EDEN_USER " Eden") || !strstr(r->problem, CITRON_USER " citron")) {
        fail("two profiles collect", "problem does not list both profiles");
    }
    if (!r || r->profile_count != 2) fail("two profiles collect", "result does not list both");
    sigil_sync_result_free(r);

    g.req.save.profile = "125d2dbaebdeb11000296e1e1ecbf401";
    r = NULL;
    expect_rc("given profile", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, EDEN_USER) != 0) fail("given profile", "not matched to the listed id");
    if (!r || strcmp(r->identity_hash, botw->identity_hash) != 0) fail("given profile", "not the same save");
    sigil_sync_result_free(r);

    game d;
    make_game(&d, &root, "eden", "switch", ACNH);
    r = NULL;
    expect_rc("two profiles device collect", collect(&d, &r), SIGIL_OK);
    sigil_sync_result_free(r);
    r = NULL;
    expect_rc("two profiles device restore", restore(&d, acnh, &r), SIGIL_OK);
    sigil_sync_result_free(r);

    game n;
    make_game(&n, &root, "eden", "switch", BOTW);
    n.req.overwrite_local = 1;
    int writes = root.writes;
    r = NULL;
    expect_rc("two profiles restore", restore(&n, botw, &r), SIGIL_ERR_AMBIGUOUS);
    if (root.writes != writes) fail("two profiles restore", "wrote");
    sigil_sync_result_free(r);

    n.req.save.profile = CITRON_USER;
    r = NULL;
    expect_rc("two profiles restore given", restore(&n, botw, &r), SIGIL_OK);
    if (!root_find(&root, SAVE_ROOT CITRON_USER "/" BOTW "/option.sav")) fail("two profiles restore given", "target");
    sigil_sync_result_free(r);

    n.req.save.profile = ZERO_USER;
    r = NULL;
    expect_rc("device folder as profile", restore(&n, botw, &r), SIGIL_ERR_INVALID_ARG);
    sigil_sync_result_free(r);

    sigil_save_unit *unit = NULL;
    g.req.save.profile = NULL;
    g.req.save.listing_count = root.count;
    expect_rc("two profiles resolve", sigil_save_resolve(&g.req.save, &unit), SIGIL_ERR_AMBIGUOUS);
    sigil_save_unit_free(unit);

    const char *const ids[] = { ACNH };
    sigil_sync_companion companion = { ids, 1 };
    g.req.save.profile = EDEN_USER;
    g.req.companions = &companion;
    g.req.companion_count = 1;
    r = NULL;
    expect_rc("companion on a profile layout", collect(&g, &r), SIGIL_ERR_INVALID_ARG);
    sigil_sync_result_free(r);
    root_free(&root);
}

static void check_conflicts(void) {
    if (!(HAVE_SWITCH("conflicts", "acnh-eden-jksv-meta") &&
          HAVE_SWITCH("conflicts", "botw-eden") &&
          HAVE_SWITCH("conflicts", "eden-profile"))) {
        return;
    }
    mem_root root = {0};
    eden_root(&root, "");
    game g;
    make_game(&g, &root, "eden", "switch", BOTW);
    sigil_sync_result *first = NULL;
    expect_rc("conflict collect", collect(&g, &first), SIGIL_OK);
    keep_state(&g, first);

    sigil_sync_result *r = NULL;
    expect_rc("same unit", restore(&g, first, &r), SIGIL_OK);
    if (root.writes) fail("same unit", "wrote");
    sigil_sync_result_free(r);

    put_text(&root, EDEN_SAVES BOTW "/option.sav", "played since");
    root.writes = 0;
    r = NULL;
    expect_rc("local change", restore(&g, first, &r), SIGIL_ERR_CONFLICT);
    if (!r || !r->conflict) fail("local change", "conflict not flagged");
    if (root.writes) fail("local change", "wrote");
    sigil_sync_result_free(r);

    put_text(&root, EDEN_SAVES BOTW "/extra.sav", "new file");
    sigil_sync_result *second = NULL;
    expect_rc("second collect", collect(&g, &second), SIGIL_OK);
    keep_state(&g, second);
    g.req.remove = NULL;
    root.writes = 0;
    r = NULL;
    expect_rc("no remove", restore(&g, first, &r), SIGIL_ERR_INVALID_ARG);
    if (root.writes) fail("no remove", "wrote");
    sigil_sync_result_free(r);

    g.req.remove = root_remove;
    r = NULL;
    expect_rc("restore older", restore(&g, first, &r), SIGIL_OK);
    if (root_find(&root, EDEN_SAVES BOTW "/extra.sav")) fail("restore older", "extra file kept");
    if (root_holds(&root, EDEN_SAVES BOTW "/option.sav", "played since")) fail("restore older", "option.sav kept");
    if (!root_find(&root, DEVICE_SAVES ACNH "/main.dat")) fail("restore older", "another game's device save went");
    if (root.writes != 1) fail("restore older", "rewrote files that held the unit's bytes");
    sigil_sync_result_free(r);
    sigil_sync_result_free(second);
    sigil_sync_result_free(first);
    root_free(&root);
}

static void mk8d_root(mem_root *root, bool citron) {
    two_profiles(root);
    put_sample(root, &g_switch, "switch", "mk8d-eden-split", "user/", EDEN_SAVES);
    put_sample(root, &g_switch, "switch", "mk8d-eden-split", "device/", DEVICE_SAVES);
    if (citron) {
        put_sample(root, &g_switch, "switch", "mk8d-eden-split", "user/", SAVE_ROOT CITRON_USER "/");
        put_text(root, SAVE_ROOT CITRON_USER "/" MK8D "/userdata.dat", "citron played");
    }
}

static void make_mk8d(game *g, mem_root *root, const char *profile) {
    make_game(g, root, "eden", "switch", MK8D);
    g->req.save.profile = profile;
}

/* The device area's state belongs to the device and the account area's to
 * the profile, so syncing one profile doesn't stand in for another. */
static void check_area_state(void) {
    if (!(HAVE_SWITCH("area state", "citron-profile") &&
          HAVE_SWITCH("area state", "eden-profile") &&
          HAVE_SWITCH("area state", "mk8d-eden-split"))) {
        return;
    }
    mem_root root = {0}, newer = {0};
    mk8d_root(&root, false);
    mk8d_root(&newer, false);
    put_text(&newer, DEVICE_SAVES MK8D "/sg33.dat", "device moved on");
    game e, n, c;
    make_mk8d(&e, &root, EDEN_USER);
    make_mk8d(&n, &newer, EDEN_USER);
    make_mk8d(&c, &root, CITRON_USER);
    sigil_sync_result *first = NULL, *moved = NULL, *r = NULL;
    expect_rc("device state collect", collect(&e, &first), SIGIL_OK);
    expect_rc("device state newer", collect(&n, &moved), SIGIL_OK);
    keep_state(&c, first);
    expect_rc("device synced by another profile", restore(&c, moved, &r), SIGIL_OK);
    if (!root_holds(&root, DEVICE_SAVES MK8D "/sg33.dat", "device moved on")) fail("device state", "device save");
    sigil_sync_result_free(r);
    sigil_sync_result_free(moved);
    sigil_sync_result_free(first);

    mem_root both = {0};
    mk8d_root(&both, true);
    game ce, ee;
    make_mk8d(&ce, &both, CITRON_USER);
    make_mk8d(&ee, &both, EDEN_USER);
    sigil_sync_result *citron = NULL, *eden = NULL;
    expect_rc("account state citron", collect(&ce, &citron), SIGIL_OK);
    keep_state(&ee, citron);
    expect_rc("account state eden", collect(&ee, &eden), SIGIL_OK);
    keep_state(&ce, eden);
    r = NULL;
    expect_rc("account synced by its own profile", restore(&ce, eden, &r), SIGIL_OK);
    sigil_sync_result_free(r);
    sigil_sync_result_free(eden);
    sigil_sync_result_free(citron);
    root_free(&both);
    root_free(&newer);
    root_free(&root);
}

/* ---- Cemu ------------------------------------------------------------------------ */

static void cemu_root(mem_root *root) {
    put_sample(root, &g_wiiu, "wiiu", "cemu-account", "act/", CEMU_ACT);
    put_sample(root, &g_wiiu, "wiiu", "botw-cemu", NULL, CEMU_SAVES);
    put_sample(root, &g_wiiu, "wiiu", "nintendo-land-cemu", NULL, CEMU_SAVES);
}

static void check_cemu(void) {
    if (!(HAVE_WIIU("cemu", "botw-cemu") &&
          HAVE_WIIU("cemu", "cemu-account") &&
          HAVE_WIIU("cemu", "nintendo-land-cemu"))) {
        return;
    }
    mem_root root = {0};
    cemu_root(&root);
    game g;
    make_game(&g, &root, "cemu", "wiiu", "00050000/" WIIU_BOTW);
    sigil_sync_result *botw = NULL;
    expect_rc("cemu collect", collect(&g, &botw), SIGIL_OK);
    if (!botw || strcmp(botw->profile, "80000001") != 0 || botw->profile_count != 1 ||
        strcmp(botw->profiles[0].name, "default") != 0) {
        fail("cemu collect", "account or Mii name");
    }
    if (!unit_has(botw, WIIU_BOTW "/meta/meta.xml") || !unit_has(botw, WIIU_BOTW "/user/account/option.sav") ||
        !unit_all(botw, WIIU_BOTW "/", "80000001", sample_count(&g_wiiu, "botw-cemu"))) {
        fail("cemu collect", "unit names");
    }

    game l;
    make_game(&l, &root, "cemu", "wiiu", WIIU_LAND);
    sigil_sync_result *land = NULL;
    expect_rc("cemu common collect", collect(&l, &land), SIGIL_OK);
    if (!unit_has(land, WIIU_LAND "/user/common/save.dat")) fail("cemu common collect", "common save");

    /* An older unit names the account folder by its id: it restores as the
     * account part, under whatever account the target has. */
    mem_root target = {0};
    put_text(&target, CEMU_ACT "80000002/account.dat", "PersistentId=80000002\nMiiName=004d0069006b0075\n");
    sigil_zip_member members[16];
    size_t count = 0;
    for (size_t r = 0; r < g_wiiu.nrows && count < 16; r++) {
        if (strcmp(corpus_get(&g_wiiu, r, "id"), "botw-cemu") != 0) continue;
        const char *path = corpus_get(&g_wiiu, r, "path");
        snprintf(members[count].name, sizeof(members[count].name), "%s", path);
        members[count].data = corpus_sample(&g_wiiu, "wiiu", "botw-cemu", path, &members[count].len);
        count++;
    }
    sigil_sync_result old = {0};
    sigil_zip_store(members, count, &old.data, &old.len);
    for (size_t i = 0; i < count; i++) free(members[i].data);
    game t;
    make_game(&t, &target, "cemu", "wiiu", WIIU_BOTW);
    sigil_sync_result *r = NULL;
    expect_rc("old unit restore", restore(&t, &old, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, "80000002") != 0 || r->profile_count != 1 || strcmp(r->profiles[0].name, "Miku") != 0) {
        fail("old unit restore", "target account");
    }
    if (!same_file(&root, CEMU_SAVES WIIU_BOTW "/user/80000001/option.sav", &target,
                   CEMU_SAVES WIIU_BOTW "/user/80000002/option.sav")) {
        fail("old unit restore", "account save not under the target account");
    }
    if (r && botw && strcmp(r->identity_hash, botw->identity_hash) != 0) fail("old unit restore", "identity");
    keep_state(&t, r);
    sigil_sync_result *back = NULL;
    expect_rc("old unit collect", collect(&t, &back), SIGIL_OK);
    if (!back || back->changed) fail("old unit collect", "the restored save reads back changed");
    sigil_sync_result_free(back);
    sigil_sync_result_free(r);
    free(old.data);

    /* A root at the account folder reaches the account part only; Cemu
     * writes meta/ again itself, so it is skipped rather than refused. */
    mem_root low = {0};
    game a;
    make_game(&a, &low, "cemu", "wiiu", WIIU_BOTW);
    a.req.save.root_path = "/sdcard/Android/data/info.cemu.cemu/files/mlc01/usr/save/00050000/" WIIU_BOTW "/user/80000001";
    r = NULL;
    expect_rc("cemu account root", restore(&a, botw, &r), SIGIL_OK);
    if (!root_find(&low, "option.sav") || root_find(&low, "meta/meta.xml")) fail("cemu account root", "placement");
    sigil_sync_result_free(r);

    mem_root low_land = {0};
    game b;
    make_game(&b, &low_land, "cemu", "wiiu", WIIU_LAND);
    b.req.save.root_path = "/x/mlc01/usr/save/00050000/" WIIU_LAND "/user/80000001/";
    r = NULL;
    expect_rc("cemu common out of reach", restore(&b, land, &r), SIGIL_ERR_NO_TARGET);
    if (!r || strcmp(r->problem, WIIU_LAND "/user/common/save.dat") != 0) fail("cemu common out of reach", "problem");
    sigil_sync_result_free(r);

    sigil_sync_result_free(land);
    sigil_sync_result_free(botw);
    root_free(&low_land);
    root_free(&low);
    root_free(&target);
    root_free(&root);
}

/* A demo saves under usr/save/00050002/, which its save id carries; the same
 * code under 00050000 is another title's. */
static void check_cemu_demo(void) {
    if (!(HAVE_WIIU("cemu demo", "botw-cemu") && HAVE_WIIU("cemu demo", "cemu-account"))) return;
    mem_root root = {0};
    put_sample(&root, &g_wiiu, "wiiu", "cemu-account", "act/", CEMU_ACT);
    put_sample(&root, &g_wiiu, "wiiu", "botw-cemu", NULL, "mlc01/usr/save/00050002/");
    put_text(&root, CEMU_SAVES WIIU_BOTW "/user/common/full.dat", "the full game");
    game g;
    make_game(&g, &root, "cemu", "wiiu", "00050002/" WIIU_BOTW);
    sigil_sync_result *demo = NULL;
    expect_rc("cemu demo collect", collect(&g, &demo), SIGIL_OK);
    if (!unit_all(demo, WIIU_BOTW "/", "80000001", sample_count(&g_wiiu, "botw-cemu")) ||
        unit_has(demo, WIIU_BOTW "/user/common/full.dat")) {
        fail("cemu demo collect", "not the save under 00050002 alone");
    }

    mem_root target = {0};
    put_sample(&target, &g_wiiu, "wiiu", "cemu-account", "act/", CEMU_ACT);
    game t;
    make_game(&t, &target, "cemu", "wiiu", "00050002/" WIIU_BOTW);
    sigil_sync_result *r = NULL;
    expect_rc("cemu demo restore", restore(&t, demo, &r), SIGIL_OK);
    if (!root_find(&target, "mlc01/usr/save/00050002/" WIIU_BOTW "/user/80000001/option.sav") ||
        root_find(&target, CEMU_SAVES WIIU_BOTW "/user/80000001/option.sav")) {
        fail("cemu demo restore", "not written under 00050002");
    }
    sigil_sync_result_free(r);
    sigil_sync_result_free(demo);
    root_free(&target);
    root_free(&root);
}

/* ---- Vita3K and RPCS3 ------------------------------------------------------------- */

static void check_vita3k(void) {
    if (!(HAVE_VITA("vita3k", "isaac-rebirth-vita3k"))) return;
    mem_root root = {0};
    put_text(&root, "ux0/user/00/user.xml", "<?xml version=\"1.0\"?>\n<user id=\"00\" name=\"Kat &amp; Co\" avatar=\"default\">\n</user>\n");
    size_t n = put_sample(&root, &g_vita, "psvita", "isaac-rebirth-vita3k", NULL, "ux0/user/00/savedata/");
    put_text(&root, "ux0/user/00/savedata/PCSE00001/other.bin", "another game");
    put_text(&root, "ux0/user/00/savedata/PCSB00676-OTHER/other.bin", "a folder the id only starts");
    game g;
    make_game(&g, &root, "vita3k", "vita", "PCSB00676");
    sigil_sync_result *r = NULL;
    expect_rc("vita3k collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, "00") != 0 || r->profile_count != 1 || strcmp(r->profiles[0].name, "Kat & Co") != 0) {
        fail("vita3k collect", "user");
    }
    if (!unit_all(r, "PCSB00676/", NULL, n) || !unit_has(r, "PCSB00676/SlotParam_0.bin")) fail("vita3k collect", "unit");
    sigil_sync_result_free(r);
    root_free(&root);
}

static void check_rpcs3(void) {
    mem_root root = {0};
    put_text(&root, "dev_hdd0/home/00000001/localusername", "User\n");
    put_text(&root, "dev_hdd0/home/00000001/savedata/BLUS30443-AUTOSAVE/PARAM.SFO", "sfo");
    put_text(&root, "dev_hdd0/home/00000001/savedata/BLUS30443-AUTOSAVE/DATA.BIN", "data");
    put_text(&root, "dev_hdd0/home/00000001/savedata/BLUS30443-SYS/SYS.BIN", "sys");
    put_text(&root, "dev_hdd0/home/00000001/savedata/BLUS99999/OTHER.BIN", "other");
    game g;
    make_game(&g, &root, "rpcs3", "ps3", "BLUS30443");
    sigil_sync_result *r = NULL;
    expect_rc("rpcs3 collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profiles[0].name, "User") != 0) fail("rpcs3 collect", "user name");
    if (!unit_all(r, "BLUS30443-", NULL, 3)) fail("rpcs3 collect", "save folders by prefix");

    mem_root target = {0};
    put_text(&target, "dev_hdd0/home/00000002/localusername", "Second");
    game t;
    make_game(&t, &target, "rpcs3", "ps3", "BLUS30443");
    sigil_sync_result *w = NULL;
    expect_rc("rpcs3 restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&target, "dev_hdd0/home/00000002/savedata/BLUS30443-SYS/SYS.BIN", "sys")) fail("rpcs3 restore", "");
    sigil_sync_result_free(w);

    const char *const foreign[] = { "BLUS99999/OTHER.BIN", "other" };
    sigil_sync_result *bad = unit_of(foreign, 1);
    w = NULL;
    expect_rc("rpcs3 foreign unit", restore(&t, bad, &w), SIGIL_ERR_NO_TARGET);
    if (!w || strcmp(w->problem, "BLUS99999/OTHER.BIN") != 0) fail("rpcs3 foreign unit", "problem");
    sigil_sync_result_free(w);
    unit_of_free(bad);

    const char *const escape[] = { "BLUS30443-A/fine.bin", "fine", "BLUS30443-X/../../../../escape.bin", "x" };
    bad = unit_of(escape, 2);
    t.req.overwrite_local = 1;
    int writes = target.writes;
    w = NULL;
    expect_rc("rpcs3 escaping member", restore(&t, bad, &w), SIGIL_ERR_IO);
    if (target.writes != writes) fail("rpcs3 escaping member", "wrote before refusing");
    sigil_sync_result_free(w);
    unit_of_free(bad);

    const char *const twice[] = { "BLUS30443-A/x.bin", "one", "BLUS30443-A/x.bin", "two" };
    bad = unit_of(twice, 2);
    w = NULL;
    expect_rc("rpcs3 member twice", restore(&t, bad, &w), SIGIL_ERR_UNSUPPORTED_FORMAT);
    if (target.writes != writes) fail("rpcs3 member twice", "wrote");
    sigil_sync_result_free(w);
    unit_of_free(bad);

    sigil_sync_result_free(r);
    root_free(&target);
    root_free(&root);
}

/* ---- Skyline and Strato ----------------------------------------------------------- */

#define SKY_SAVES "switch/nand/user/save/0000000000000000/"
#define SKY_USER  "00000000000000000000000000000001"
#define SKY_TITLE "0100ABCD12345000"

/* One user every game runs as, no profile list: a save collects under the
 * yuzu forks' names and restores into a data folder that has no user folder
 * yet, and a yuzu-fork unit restores here unchanged. */
static void check_skyline(void) {
    mem_root root = {0};
    put_text(&root, SKY_SAVES SKY_USER "/" SKY_TITLE "/save.bin", "account");
    put_text(&root, SKY_SAVES "00000000000000000000000000000000/" SKY_TITLE "/shared.bin", "device");
    game g;
    make_game(&g, &root, "strato", "switch", SKY_TITLE);
    sigil_sync_result *r = NULL;
    expect_rc("strato collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, SKY_USER) != 0) fail("strato collect", "the fixed user");
    if (!unit_has(r, SKY_TITLE "/save.bin") || !unit_has(r, "device/" SKY_TITLE "/shared.bin")) {
        fail("strato collect", "unit names");
    }

    mem_root fresh = {0};
    game t;
    make_game(&t, &fresh, "skyline", "switch", SKY_TITLE);
    sigil_sync_result *w = NULL;
    expect_rc("skyline restore to a fresh folder", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, SKY_SAVES SKY_USER "/" SKY_TITLE "/save.bin", "account")) {
        fail("skyline restore to a fresh folder", "account save");
    }
    sigil_sync_result_free(w);

    const char *const yuzu_unit[] = { SKY_TITLE "/save.bin", "from eden" };
    sigil_sync_result *eden = unit_of(yuzu_unit, 1);
    mem_root other = {0};
    make_game(&t, &other, "strato", "switch", SKY_TITLE);
    w = NULL;
    expect_rc("yuzu-fork unit into strato", restore(&t, eden, &w), SIGIL_OK);
    if (!root_holds(&other, SKY_SAVES SKY_USER "/" SKY_TITLE "/save.bin", "from eden")) {
        fail("yuzu-fork unit into strato", "account save");
    }
    sigil_sync_result_free(w);
    unit_of_free(eden);
    sigil_sync_result_free(r);
    root_free(&other);
    root_free(&fresh);
    root_free(&root);
}

/* ---- Peanuts Native ------------------------------------------------------------ */

#define PN_USER  "78626c000000000153574e4154495645"
#define PN_TITLE "0100ABCD12345000"

/* The first user's save and its device save collect under the yuzu forks'
 * names; another user's save and a save transaction's leftovers stay out.
 * The unit restores into a fresh app folder and into Eden's tree, and an
 * Eden unit restores here unchanged. */
static void check_peanuts(void) {
    mem_root root = {0};
    put_text(&root, "saves/" PN_TITLE "/save.bin", "account");
    put_text(&root, "saves/" PN_TITLE "_device/shared.bin", "device");
    put_text(&root, "saves/" PN_TITLE "_user_0123456789abcdef0123456789abcdef/save.bin", "second user");
    put_text(&root, "saves/" PN_TITLE ".work/save.bin", "uncommitted");
    put_text(&root, "saves/" PN_TITLE ".new/save.bin", "mid commit");
    game g;
    make_game(&g, &root, "peanuts", "switch", PN_TITLE);
    sigil_sync_result *r = NULL;
    expect_rc("peanuts collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, PN_USER) != 0) fail("peanuts collect", "the first user");
    if (!unit_has(r, PN_TITLE "/save.bin") || !unit_has(r, "device/" PN_TITLE "/shared.bin")) {
        fail("peanuts collect", "unit names");
    }
    char names[16][SIGIL_SAVE_ENTRY_MAX];
    if (unit_names(r, names, 16) != 2) fail("peanuts collect", "only the first user's save and its device save");

    mem_root fresh = {0};
    game t;
    make_game(&t, &fresh, "peanuts", "switch", PN_TITLE);
    sigil_sync_result *w = NULL;
    expect_rc("peanuts restore to a fresh folder", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, "saves/" PN_TITLE "/save.bin", "account") ||
        !root_holds(&fresh, "saves/" PN_TITLE "_device/shared.bin", "device")) {
        fail("peanuts restore to a fresh folder", "account and device saves");
    }
    sigil_sync_result_free(w);

    mem_root eden = {0};
    make_game(&t, &eden, "skyline", "switch", PN_TITLE);
    w = NULL;
    expect_rc("peanuts unit into skyline", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&eden, SKY_SAVES SKY_USER "/" PN_TITLE "/save.bin", "account") ||
        !root_holds(&eden, SKY_SAVES "00000000000000000000000000000000/" PN_TITLE "/shared.bin", "device")) {
        fail("peanuts unit into skyline", "account and device saves");
    }
    sigil_sync_result_free(w);

    const char *const yuzu_unit[] = { PN_TITLE "/save.bin", "from eden" };
    sigil_sync_result *from_eden = unit_of(yuzu_unit, 1);
    mem_root other = {0};
    make_game(&t, &other, "peanuts", "switch", PN_TITLE);
    w = NULL;
    expect_rc("yuzu-fork unit into peanuts", restore(&t, from_eden, &w), SIGIL_OK);
    if (!root_holds(&other, "saves/" PN_TITLE "/save.bin", "from eden")) {
        fail("yuzu-fork unit into peanuts", "account save");
    }
    sigil_sync_result_free(w);
    unit_of_free(from_eden);
    sigil_sync_result_free(r);
    root_free(&other);
    root_free(&eden);
    root_free(&fresh);
    root_free(&root);
}

/* Diablo III keeps hero files in a heroes/ folder inside its save. The
 * nested folder travels in the unit and lands in every Switch layout. */
static void check_peanuts_nested_folders(void) {
    mem_root root = {0};
    put_text(&root, "saves/" PN_TITLE "/account.dat", "account");
    put_text(&root, "saves/" PN_TITLE "/heroes/03cc8e2c4c83a577.dat", "hero");
    game g;
    make_game(&g, &root, "peanuts", "switch", PN_TITLE);
    sigil_sync_result *r = NULL;
    expect_rc("peanuts nested collect", collect(&g, &r), SIGIL_OK);
    if (!unit_has(r, PN_TITLE "/heroes/03cc8e2c4c83a577.dat")) fail("peanuts nested collect", "hero file");

    mem_root eden = {0};
    game t;
    make_game(&t, &eden, "skyline", "switch", PN_TITLE);
    sigil_sync_result *w = NULL;
    expect_rc("peanuts nested into skyline", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&eden, SKY_SAVES SKY_USER "/" PN_TITLE "/heroes/03cc8e2c4c83a577.dat", "hero")) {
        fail("peanuts nested into skyline", "hero file");
    }
    sigil_sync_result_free(w);

    const char *const yuzu_unit[] = {
        PN_TITLE "/heroes/", "",
        PN_TITLE "/account.dat", "account",
        PN_TITLE "/heroes/03cc8e2c4c83a577.dat", "hero",
    };
    sigil_sync_result *from_eden = unit_of(yuzu_unit, 3);
    mem_root fresh = {0};
    make_game(&t, &fresh, "peanuts", "switch", PN_TITLE);
    w = NULL;
    expect_rc("nested yuzu-fork unit into peanuts", restore(&t, from_eden, &w), SIGIL_OK);
    if (!root_holds(&fresh, "saves/" PN_TITLE "/heroes/03cc8e2c4c83a577.dat", "hero")) {
        fail("nested yuzu-fork unit into peanuts", "hero file");
    }
    sigil_sync_result_free(w);
    unit_of_free(from_eden);
    sigil_sync_result_free(r);
    root_free(&fresh);
    root_free(&eden);
    root_free(&root);
}

#define BN_TITLE "040074A01BF12000"

/* Banana Native keeps Switch 2 saves in Peanuts' layout, and a Switch 2
 * platform slug reaches the same layout row. */
static void check_peanuts_switch2(void) {
    mem_root root = {0};
    put_text(&root, "saves/" BN_TITLE "/save.bin", "account");
    put_text(&root, "saves/" BN_TITLE "_device/shared.bin", "device");
    game g;
    make_game(&g, &root, "peanuts", "switch2", BN_TITLE);
    sigil_sync_result *r = NULL;
    expect_rc("switch2 peanuts collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, PN_USER) != 0) fail("switch2 peanuts collect", "the first user");
    if (!unit_has(r, BN_TITLE "/save.bin") || !unit_has(r, "device/" BN_TITLE "/shared.bin")) {
        fail("switch2 peanuts collect", "unit names");
    }

    mem_root fresh = {0};
    game t;
    make_game(&t, &fresh, "peanuts", "switch2", BN_TITLE);
    sigil_sync_result *w = NULL;
    expect_rc("switch2 peanuts restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, "saves/" BN_TITLE "/save.bin", "account") ||
        !root_holds(&fresh, "saves/" BN_TITLE "_device/shared.bin", "device")) {
        fail("switch2 peanuts restore", "account and device saves");
    }
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&fresh);
    root_free(&root);
}

/* Ring Fit Adventure keeps an account save and a device save. sigil's unit
 * of the account save alone restores as the account save. */
static void check_switch_account_save_alone(void) {
    const char *const path = SKY_SAVES SKY_USER "/01002FF008C24000/save.bin";
    mem_root root = {0}, fresh = {0};
    put_text(&root, path, "account");
    game g, t;
    make_game(&g, &root, "strato", "switch", "01002FF008C24000");
    make_game(&t, &fresh, "strato", "switch", "01002FF008C24000");
    sigil_sync_result *r = NULL, *w = NULL;
    expect_rc("ring fit collect", collect(&g, &r), SIGIL_OK);
    expect_rc("ring fit restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, path, "account") || fresh.count != 1) fail("ring fit restore", "not the account save alone");
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&fresh);
    root_free(&root);
}

/* Argosy's uploads from before it used sigil hold one folder rooted at
 * <title>/. For the titles that keep their save on the device it is the
 * device save; for every other title, the account save. */
static void check_switch_argosy_uploads(void) {
    const char *const acnh[] = { "01006F8002326000/main.dat", "island" };
    sigil_sync_result *old = unit_of(acnh, 1);
    date_entries(old->data, old->len);
    mem_root root = {0};
    game g;
    make_game(&g, &root, "strato", "switch", "01006F8002326000");
    sigil_sync_result *w = NULL;
    expect_rc("argosy switch device title", restore(&g, old, &w), SIGIL_OK);
    if (!root_holds(&root, SKY_SAVES "00000000000000000000000000000000/01006F8002326000/main.dat", "island")) {
        fail("argosy switch device title", "not the device save");
    }
    sigil_sync_result_free(w);
    unit_of_free(old);
    root_free(&root);

    const char *const other[] = { SKY_TITLE "/main.dat", "progress" };
    old = unit_of(other, 1);
    date_entries(old->data, old->len);
    memset(&root, 0, sizeof(root));
    make_game(&g, &root, "strato", "switch", SKY_TITLE);
    w = NULL;
    expect_rc("argosy switch other title", restore(&g, old, &w), SIGIL_OK);
    if (!root_holds(&root, SKY_SAVES SKY_USER "/" SKY_TITLE "/main.dat", "progress")) {
        fail("argosy switch other title", "not the account save");
    }
    sigil_sync_result_free(w);
    unit_of_free(old);
    root_free(&root);
}

/* ---- Ryujinx ---------------------------------------------------------------------- */

#define RYU_INDEX "bis/system/save/8000000000000000/0/imkvdb.arc"
#define RYU_SAVES "bis/user/save/"
#define RYU_TITLE "0100ABCD12345000"
#define RYU_USER  "00000000000000010000000000000000"

typedef struct {
    uint64_t program, user_high, user_low, id;
    uint8_t  type, space, state;
} ryu_entry;

/* An imkvdb.arc holding `n` save data entries (LibHac KeyValueArchive). */
static void put_ryu_index(mem_root *root, const ryu_entry *e, size_t n) {
    size_t len = 0xC + n * (0xC + 0x40 + 0x40);
    uint8_t *buf = (uint8_t *)calloc(1, len);
    sigil_write_le32(buf, 0x564B4D49u);
    sigil_write_le32(buf + 8, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        uint8_t *at = buf + 0xC + i * (0xC + 0x80);
        sigil_write_le32(at, 0x4E454D49u);
        sigil_write_le32(at + 4, 0x40);
        sigil_write_le32(at + 8, 0x40);
        uint8_t *key = at + 0xC, *value = key + 0x40;
        sigil_write_le64(key, e[i].program);
        sigil_write_le64(key + 0x08, e[i].user_high);
        sigil_write_le64(key + 0x10, e[i].user_low);
        key[0x20] = e[i].type;
        sigil_write_le64(value, e[i].id);
        value[0x18] = e[i].space;
        value[0x19] = e[i].state;
    }
    root_put(root, RYU_INDEX, buf, len);
    free(buf);
}

static void put_ryu_profiles(mem_root *root) {
    put_text(root, "system/Profiles.json",
             "{\n  \"profiles\": [\n    {\n      \"user_id\": \"" RYU_USER "\",\n      \"name\": \"Kat \\\"K\\\" Ryu\",\n"
             "      \"account_state\": \"Open\"\n    }\n  ],\n  \"last_opened\": \"" RYU_USER "\"\n}\n");
}

/* Folders are named by the id the index gives a save, not by the title: the
 * index says which folders are the game's, whose account save each is, and
 * which is the device save. Only a folder's committed copy (0/) is the save. */
static void check_ryujinx(void) {
    const uint64_t title = 0x0100ABCD12345000ull;
    const ryu_entry entries[] = {
        { title, 1, 0, 0x1, 1, 1, 0 },          /* account save of RYU_USER */
        { title, 0, 0, 0x2, 3, 1, 0 },          /* device save */
        { 0x0100000000099000ull, 1, 0, 0x3, 1, 1, 0 },
        { title, 1, 0, 0x4, 5, 1, 0 },          /* cache storage: not a save */
        { title, 7, 7, 0x5, 1, 1, 0 },          /* another user's account save */
    };
    mem_root root = {0};
    put_ryu_index(&root, entries, 5);
    put_ryu_profiles(&root);
    put_text(&root, RYU_SAVES "0000000000000001/0/save.bin", "account");
    put_text(&root, RYU_SAVES "0000000000000001/1/save.bin", "working copy");
    put_text(&root, RYU_SAVES "0000000000000001/TITLEID.txt", RYU_TITLE "\nGame\n");
    put_text(&root, RYU_SAVES "0000000000000002/0/shared.bin", "device");
    put_text(&root, RYU_SAVES "0000000000000003/0/other.bin", "another game");
    put_text(&root, RYU_SAVES "0000000000000004/0/cache.bin", "cache");
    put_text(&root, RYU_SAVES "0000000000000005/0/save.bin", "another user");
    game g;
    make_game(&g, &root, "ryujinx", "switch", RYU_TITLE);
    sigil_sync_result *r = NULL;
    expect_rc("ryujinx collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, RYU_USER) != 0 || r->profile_count != 1 || strcmp(r->profiles[0].name, "Kat \"K\" Ryu") != 0) {
        fail("ryujinx collect", "profile");
    }
    if (!unit_has(r, RYU_TITLE "/save.bin") || !unit_has(r, "device/" RYU_TITLE "/shared.bin") ||
        !unit_all(r, "", "Ryu", 2)) {
        fail("ryujinx collect", "the game's committed saves under the yuzu forks' names, nothing else");
    }

    /* Another install gave the game other ids: restore follows its index. */
    const ryu_entry other_ids[] = { { title, 1, 0, 0x9, 1, 1, 0 }, { title, 0, 0, 0xA, 3, 1, 0 } };
    mem_root target = {0};
    put_ryu_index(&target, other_ids, 2);
    put_ryu_profiles(&target);
    put_text(&target, RYU_SAVES "0000000000000009/0/save.bin", "older");
    game t;
    make_game(&t, &target, "kenjinx", "switch", RYU_TITLE);
    t.req.overwrite_local = 1;
    sigil_sync_result *w = NULL;
    expect_rc("ryujinx restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&target, RYU_SAVES "0000000000000009/0/save.bin", "account") ||
        !root_holds(&target, RYU_SAVES "000000000000000a/0/shared.bin", "device")) {
        fail("ryujinx restore", "the saves didn't go to the folders the index names");
    }
    sigil_sync_result_free(w);

    /* An emulator that never started has no index to add the game to: refused, nothing written. */
    mem_root fresh = {0};
    put_ryu_profiles(&fresh);
    make_game(&t, &fresh, "ryujinx", "switch", RYU_TITLE);
    w = NULL;
    expect_rc("ryujinx restore with no index", restore(&t, r, &w), SIGIL_ERR_NO_TARGET);
    if (fresh.writes != 0) fail("ryujinx restore with no index", "wrote");
    sigil_sync_result_free(w);

    sigil_sync_result_free(r);
    root_free(&fresh);
    root_free(&target);
    root_free(&root);
}

#define RYU_LAST "bis/system/save/8000000000000000/0/lastPublishedId"

static void put_ryu_last(mem_root *root, uint64_t id) {
    uint8_t raw[8];
    sigil_write_le64(raw, id);
    root_put(root, RYU_LAST, raw, sizeof(raw));
}

/* The index's entries in file order, `n` at most; returns how many it holds. */
static size_t read_ryu_index(mem_root *root, ryu_entry *out, size_t n) {
    mem_file *f = root_find(root, RYU_INDEX);
    if (!f || f->len < 0xC) return 0;
    size_t count = sigil_read_le32(f->data + 8), at = 0xC;
    for (size_t i = 0; i < count && i < n && at + 0x8C <= f->len; i++, at += 0x8C) {
        const uint8_t *key = f->data + at + 0xC, *value = key + 0x40;
        bool zeros = sigil_read_le64(key + 0x18) == 0 && sigil_read_le64(value + 0x08) == 0 &&
                     sigil_read_le64(value + 0x10) == 0 && key[0x21] == 0 && key[0x22] == 0 && key[0x23] == 0;
        for (size_t k = 0x24; k < 0x40 && zeros; k++) zeros = key[k] == 0;
        for (size_t k = 0x1A; k < 0x40 && zeros; k++) zeros = value[k] == 0;
        out[i] = (ryu_entry){ sigil_read_le64(key), sigil_read_le64(key + 0x08), sigil_read_le64(key + 0x10),
                              sigil_read_le64(value), key[0x20], value[0x18], zeros ? value[0x19] : 0xFF };
    }
    return count;
}

static bool same_entry(const ryu_entry *a, const ryu_entry *b) {
    return a->program == b->program && a->user_high == b->user_high && a->user_low == b->user_low &&
           a->id == b->id && a->type == b->type && a->space == b->space && a->state == b->state;
}

/* A game the emulator never ran gets the index entries the emulator would
 * give it: ids past every id the counter, the index and the save folders
 * hold, keys in LibHac's order, and the counter raised before anything else
 * is written. `counter` is 0 for no lastPublishedId file. */
static void check_ryujinx_first_run_ids(const char *name, uint64_t counter, uint64_t orphan, uint64_t first) {
    const uint64_t title = 0x0100ABCD12345000ull;
    const ryu_entry entries[] = {
        { 0x0100000000099000ull, 1, 0, 0x3, 1, 1, 0 },
        { title, 0, 0, 0x4, 5, 1, 0 },          /* the game's cache storage, after its saves */
        { 0x0100FFFF00000000ull, 0, 0, 0x6, 3, 1, 0 },
    };
    mem_root root = {0};
    put_ryu_index(&root, entries, 3);
    put_ryu_profiles(&root);
    if (counter) put_ryu_last(&root, counter);
    char orphan_path[SIGIL_SAVE_PATH_MAX];
    snprintf(orphan_path, sizeof(orphan_path), RYU_SAVES "%016" PRIx64 "/0/left.bin", orphan);
    if (orphan) put_text(&root, orphan_path, "a folder the index lost");

    const char *const pairs[] = { RYU_TITLE "/save.bin", "account", "device/" RYU_TITLE "/shared.bin", "device" };
    sigil_sync_result *unit = unit_of(pairs, 2);
    game g;
    make_game(&g, &root, "ryujinx", "switch", RYU_TITLE);
    sigil_sync_result *w = NULL;
    expect_rc(name, restore(&g, unit, &w), SIGIL_OK);
    if (strcmp(root.first_write, RYU_LAST) != 0) fail(name, "the counter wasn't written first");
    mem_file *last = root_find(&root, RYU_LAST);
    if (!last || last->len != 8 || sigil_read_le64(last->data) != first + 1) fail(name, "lastPublishedId");

    char account[SIGIL_SAVE_PATH_MAX], device[SIGIL_SAVE_PATH_MAX];
    snprintf(account, sizeof(account), RYU_SAVES "%016" PRIx64 "/0/save.bin", first);
    snprintf(device, sizeof(device), RYU_SAVES "%016" PRIx64 "/0/shared.bin", first + 1);
    if (!root_holds(&root, account, "account") || !root_holds(&root, device, "device")) fail(name, "save folders");

    const ryu_entry want[] = {
        entries[0],
        { title, 1, 0, first, 1, 1, 0 },
        { title, 0, 0, first + 1, 3, 1, 0 },
        entries[1],
        entries[2],
    };
    ryu_entry got[8];
    size_t n = read_ryu_index(&root, got, 8);
    bool same = n == 5;
    for (size_t i = 0; i < 5 && same; i++) same = same_entry(&got[i], &want[i]);
    if (!same) fail(name, "index entries");

    /* The next collect finds the saves through the new entries. */
    sigil_sync_result *back = NULL;
    expect_rc(name, collect(&g, &back), SIGIL_OK);
    if (!back || !w || strcmp(back->identity_hash, w->identity_hash) != 0) fail(name, "collect after restore");
    sigil_sync_result_free(back);
    sigil_sync_result_free(w);
    unit_of_free(unit);
    root_free(&root);
}

static void check_ryujinx_first_run(void) {
    check_ryujinx_first_run_ids("ryujinx first run, folder past the counter", 6, 7, 8);
    check_ryujinx_first_run_ids("ryujinx first run, counter past the folders", 0x20, 0, 0x21);
    check_ryujinx_first_run_ids("ryujinx first run, no counter", 0, 0, 7);

    /* An entry for the save on its way out (marked for deletion) keeps its key: refused, nothing written. */
    const uint64_t title = 0x0100ABCD12345000ull;
    const ryu_entry dying[] = { { title, 1, 0, 0x2, 1, 1, 3 } };
    mem_root root = {0};
    put_ryu_index(&root, dying, 1);
    put_ryu_profiles(&root);
    const char *const pairs[] = { RYU_TITLE "/save.bin", "account" };
    sigil_sync_result *unit = unit_of(pairs, 1);
    game g;
    make_game(&g, &root, "ryujinx", "switch", RYU_TITLE);
    sigil_sync_result *w = NULL;
    expect_rc("ryujinx key taken", restore(&g, unit, &w), SIGIL_ERR_NO_TARGET);
    if (root.writes != 0) fail("ryujinx key taken", "wrote");
    sigil_sync_result_free(w);
    unit_of_free(unit);
    root_free(&root);
}

/* ---- 3DS -------------------------------------------------------------------------- */

#define CTR_ROOT  "sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/"
#define CTR_TITLE CTR_ROOT "title/"
#define CTR_EXT   CTR_ROOT "extdata/00000000/"

/* Azahar keeps a title's save as data/00000001/ with 00000001.metadata beside
 * it, under the title id split in two folders, and its extra data under
 * extdata/00000000/<low id >> 8>: all of it travels, other titles' doesn't,
 * and a restore writes it back where there was none. */
static void check_3ds(void) {
    mem_root root = {0};
    put_text(&root, CTR_TITLE "00040000/00113200/data/00000001/main", "save");
    put_text(&root, CTR_TITLE "00040000/00113200/data/00000001.metadata", "meta");
    put_text(&root, CTR_EXT "00001132/00000000/00000001", "town");
    put_text(&root, CTR_EXT "00001133/00000000/00000001", "another title's town");
    put_text(&root, CTR_TITLE "00040000/00113300/data/00000001/main", "another title");
    put_text(&root, CTR_TITLE "00040000/00113200/content/00000000.app", "installed game");
    game g;
    make_game(&g, &root, "azahar", "3ds", "00040000/00113200");
    sigil_sync_result *r = NULL;
    expect_rc("3ds collect", collect(&g, &r), SIGIL_OK);
    if (!unit_has(r, "00040000/00113200/data/00000001/main") || !unit_has(r, "00040000/00113200/data/00000001.metadata") ||
        !unit_has(r, "00040000/00113200/extdata/00000000/00000001") || !unit_all(r, "00040000/00113200/", NULL, 3)) {
        fail("3ds collect", "the save, its metadata and its extdata, nothing else");
    }

    mem_root fresh = {0};
    game t;
    make_game(&t, &fresh, "citra", "3ds", "00040000/00113200");
    t.req.save.root_path = "/storage/emulated/0/citra-emu";
    sigil_sync_result *w = NULL;
    expect_rc("3ds restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, CTR_TITLE "00040000/00113200/data/00000001/main", "save") ||
        !root_holds(&fresh, CTR_TITLE "00040000/00113200/data/00000001.metadata", "meta") ||
        !root_holds(&fresh, CTR_EXT "00001132/00000000/00000001", "town")) {
        fail("3ds restore", "files");
    }
    sigil_sync_result_free(w);

    /* A unit without extdata leaves the extdata there alone. */
    const char *const data_only[] = { "00040000/00113200/data/00000001/main", "newer" };
    sigil_sync_result *partial = unit_of(data_only, 1);
    g.req.overwrite_local = 1;
    w = NULL;
    expect_rc("3ds unit without extdata", restore(&g, partial, &w), SIGIL_OK);
    if (!root_holds(&root, CTR_EXT "00001132/00000000/00000001", "town")) fail("3ds unit without extdata", "extdata removed");

    /* The extdata it kept is no local change against the next such unit. */
    keep_state(&g, w);
    const char *const data_next[] = { "00040000/00113200/data/00000001/main", "newest" };
    sigil_sync_result *next = unit_of(data_next, 1);
    g.req.overwrite_local = 0;
    sigil_sync_result *w2 = NULL;
    expect_rc("3ds second unit without extdata", restore(&g, next, &w2), SIGIL_OK);
    if (!root_holds(&root, CTR_TITLE "00040000/00113200/data/00000001/main", "newest")) {
        fail("3ds second unit without extdata", "save not written");
    }
    sigil_sync_result_free(w2);
    unit_of_free(next);
    sigil_sync_result_free(w);
    unit_of_free(partial);

    /* Argosy's uploads from before it used sigil are rooted at data/ and extdata/. */
    const char *const old_pairs[] = {
        "data/00000001/main", "save", "data/00000001.metadata", "meta", "extdata/00000000/00000001", "town",
    };
    sigil_sync_result *old = unit_of(old_pairs, 3);
    mem_root from_old = {0};
    make_game(&t, &from_old, "azahar", "3ds", "00040000/00113200");
    w = NULL;
    expect_rc("3ds argosy upload", restore(&t, old, &w), SIGIL_OK);
    if (!roots_same(&from_old, &fresh)) fail("3ds argosy upload", "restores other files than sigil's unit");
    if (!w || w->hardcore_marker) fail("3ds argosy upload", "hardcore_marker");
    sigil_sync_result_free(w);

    /* A hardcore upload ends in Argosy's marker: restore leaves it out and reports it. */
    sigil_sync_result marked = {0};
    marked.data = with_hardcore_marker(old->data, old->len, &marked.len);
    mem_root from_marked = {0};
    make_game(&t, &from_marked, "azahar", "3ds", "00040000/00113200");
    w = NULL;
    expect_rc("3ds hardcore upload", restore(&t, &marked, &w), SIGIL_OK);
    if (!roots_same(&from_marked, &fresh)) fail("3ds hardcore upload", "restores other files than sigil's unit");
    if (!w || !w->hardcore_marker) fail("3ds hardcore upload", "hardcore_marker");
    sigil_sync_result_free(w);
    free(marked.data);
    root_free(&from_marked);
    unit_of_free(old);

    sigil_sync_result_free(r);
    root_free(&from_old);
    root_free(&fresh);
    root_free(&root);
}

/* Azahar names the extdata folder in uppercase hex and the title folders in
 * lowercase: collect finds the extdata of a title whose id holds a letter,
 * and restore writes it back under the same name. */
static void check_3ds_extdata_hex(void) {
    mem_root root = {0};
    put_text(&root, CTR_TITLE "00040000/00055d00/data/00000001/main", "save");
    put_text(&root, CTR_TITLE "00040000/00055d00/data/00000001.metadata", "meta");
    put_text(&root, CTR_EXT "0000055D/00000000/00000001", "town");
    game g;
    make_game(&g, &root, "azahar", "3ds", "00040000/00055d00");
    sigil_sync_result *r = NULL;
    expect_rc("3ds hex extdata collect", collect(&g, &r), SIGIL_OK);
    if (!unit_has(r, "00040000/00055d00/extdata/00000000/00000001") || !unit_all(r, "00040000/00055d00/", NULL, 3)) {
        fail("3ds hex extdata collect", "extdata left out");
    }

    mem_root fresh = {0};
    game t;
    make_game(&t, &fresh, "azahar", "3ds", "00040000/00055d00");
    sigil_sync_result *w = NULL;
    expect_rc("3ds hex extdata restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, CTR_EXT "0000055D/00000000/00000001", "town")) {
        fail("3ds hex extdata restore", "extdata not under its uppercase id");
    }
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&fresh);
    root_free(&root);
}

/* ---- empty folders ------------------------------------------------------------------ */

#define MK7_ID    "00040000/00030800"
#define MK7_SAVE  CTR_TITLE MK7_ID "/data/00000001/"

/* How many folder entries the unit holds, and whether `name` is one. */
static size_t unit_folders(const sigil_sync_result *r, const char *name, bool *has) {
    sigil_mem_view view;
    sigil_io io;
    sigil_zip_entry *entries = NULL;
    size_t count = 0;
    *has = false;
    if (!r || !r->data) return 0;
    sigil_io_over_mem(&io, &view, r->data, r->len);
    if (sigil_zip_index_folders(&io, UINT64_MAX, &entries, &count) != SIGIL_OK) return 0;
    for (size_t i = 0; i < count; i++) *has = *has || strcmp(entries[i].name, name) == 0;
    free(entries);
    return count;
}

static void mk7_files(mem_root *root) {
    put_text(root, MK7_SAVE "system1.dat", "system one");
    put_text(root, MK7_SAVE "system2.dat", "system two");
}

/* Mario Kart 7 keeps two empty folders beside its save files and calls the
 * save corrupted without them. */
static void check_3ds_empty_folders(void) {
    mem_root root = {0}, bare = {0};
    mk7_files(&root);
    mk7_files(&bare);
    root_put_dir(&root, MK7_SAVE "replay");
    root_put_dir(&root, MK7_SAVE "replay_");
    root_put_dir(&root, CTR_TITLE "00040000/00030900/data/00000001/other");
    root_put_dir(&root, CTR_TITLE MK7_ID "/content");
    game g, b;
    make_game(&g, &root, "azahar", "3ds", MK7_ID);
    make_game(&b, &bare, "azahar", "3ds", MK7_ID);
    sigil_sync_result *unit = NULL, *old = NULL, *w = NULL;
    expect_rc("empty folders collect", collect(&g, &unit), SIGIL_OK);
    expect_rc("no folders collect", collect(&b, &old), SIGIL_OK);
    bool first = false, second = false;
    if (unit_folders(unit, MK7_ID "/data/00000001/replay/", &first) != 2 || !first) fail("empty folders collect", "replay/");
    if (unit_folders(unit, MK7_ID "/data/00000001/replay_/", &second) != 2 || !second) fail("empty folders collect", "replay_/");
    if (!unit_all(unit, MK7_ID "/data/", NULL, 2)) fail("empty folders collect", "files");
    if (unit_folders(old, "", &first) != 0) fail("no folders collect", "a folder entry");
    if (!unit || !old) return;
    if (strcmp(unit->identity_hash, old->identity_hash) != 0) fail("empty folders collect", "identity counts them");
    if (strcmp(unit->content_hash, old->content_hash) != 0) fail("empty folders collect", "content hash counts them");
    if (unit->unit_size != unit->len) fail("empty folders collect", "unit_size");

    /* The unit from before is the same save: nothing to sync, and restoring it keeps the folders. */
    keep_state(&g, old);
    expect_rc("empty folders old state", collect(&g, &w), SIGIL_OK);
    if (!w || w->changed) fail("empty folders old state", "reads as a change");
    sigil_sync_result_free(w);
    g.req.make_dir = root_make_dir;
    expect_rc("empty folders old unit", restore(&g, old, &w), SIGIL_OK);
    if (!root_find(&root, MK7_SAVE "replay/") || root.dirs_made || root.writes) fail("empty folders old unit", "changed the root");
    sigil_sync_result_free(w);

    mem_root fresh = {0};
    make_game(&g, &fresh, "citra", "3ds", MK7_ID);
    g.req.make_dir = root_make_dir;
    expect_rc("empty folders restore", restore(&g, unit, &w), SIGIL_OK);
    if (!root_find(&fresh, MK7_SAVE "replay/") || !root_find(&fresh, MK7_SAVE "replay_/") || fresh.dirs_made != 2 ||
        !root_holds(&fresh, MK7_SAVE "system1.dat", "system one")) {
        fail("empty folders restore", "files or folders");
    }
    sigil_sync_result_free(w);
    expect_rc("empty folders again", restore(&g, unit, &w), SIGIL_OK);
    if (fresh.dirs_made != 2) fail("empty folders again", "made a folder that is there");
    sigil_sync_result_free(w);
    root_free(&fresh);

    /* A root that lost them has every file the unit has. */
    b.req.make_dir = root_make_dir;
    b.req.rename = root_rename;
    expect_rc("empty folders lost", restore(&b, unit, &w), SIGIL_OK);
    if (!root_find(&bare, MK7_SAVE "replay/") || !root_find(&bare, MK7_SAVE "replay_/")) fail("empty folders lost", "not made");
    if (bare.writes) fail("empty folders lost", "wrote a file that matched");
    sigil_sync_result_free(w);

    make_game(&g, &fresh, "azahar", "3ds", MK7_ID);
    expect_rc("empty folders no callback", restore(&g, unit, &w), SIGIL_OK);
    if (!root_holds(&fresh, MK7_SAVE "system2.dat", "system two") || fresh.count != 2) fail("empty folders no callback", "files");
    sigil_sync_result_free(w);
    root_free(&fresh);

    make_game(&g, &fresh, "azahar", "3ds", MK7_ID);
    g.req.make_dir = root_make_dir;
    g.req.rename = root_rename;
    fresh.fail_make_dir = 1;
    expect_rc("empty folders fail", restore(&g, unit, &w), SIGIL_ERR_IO);
    if (!w || strcmp(w->problem, MK7_SAVE "replay") != 0 || !w->state) fail("empty folders fail", "problem or state");
    sigil_sync_result_free(w);
    root_free(&fresh);

    /* Empty folders alone are no save. */
    root_put_dir(&fresh, MK7_SAVE "replay");
    make_game(&g, &fresh, "azahar", "3ds", MK7_ID);
    expect_rc("only empty folders", collect(&g, &w), SIGIL_OK);
    if (!w || w->data || w->artifact[0]) fail("only empty folders", "gave a unit");
    sigil_sync_result_free(w);
    root_free(&fresh);

    sigil_sync_result_free(unit);
    sigil_sync_result_free(old);
    root_free(&root);
    root_free(&bare);
}

/* An empty folder travels in an account save's unit, under the save's own
 * name; a profile folder that holds only empty folders is no profile. */
static void check_switch_empty_folders(void) {
    mem_root root = {0}, other = {0};
    put_text(&root, EDEN_USER "/" MK8D "/save.dat", "kart");
    root_put_dir(&root, EDEN_USER "/" MK8D "/replays");
    root_put_dir(&root, STRAY_USER "/" MK8D "/replays");
    game g;
    make_game(&g, &root, "eden", "switch", MK8D);
    g.req.save.root_path = "/data/eden/" SAVE_ROOT;
    sigil_sync_result *r = NULL, *w = NULL;
    expect_rc("switch empty folders collect", collect(&g, &r), SIGIL_OK);
    bool has = false;
    if (unit_folders(r, MK8D "/replays/", &has) != 1 || !has) fail("switch empty folders collect", "folder entry");
    if (!r || r->profile_count != 1 || strcmp(r->profile, EDEN_USER) != 0) fail("switch empty folders collect", "profiles");

    make_game(&g, &other, "citron", "switch", MK8D);
    g.req.save.profile = CITRON_USER;
    g.req.make_dir = root_make_dir;
    if (r) expect_rc("switch empty folders restore", restore(&g, r, &w), SIGIL_OK);
    if (!root_find(&other, SAVE_ROOT CITRON_USER "/" MK8D "/replays/")) fail("switch empty folders restore", "not made");
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&other);
    root_free(&root);
}

/* A zip tool writes an entry for every folder. Restore makes the ones with
 * no file in them that lie in the game's save folders. */
static void check_hand_made_folder_entries(void) {
    const char *const zipped[] = {
        MK7_ID "/", "", MK7_ID "/data/", "", MK7_ID "/data/00000001/", "",
        MK7_ID "/data/00000001/system1.dat", "system one", MK7_ID "/data/00000001/replay/", "",
        MK7_ID "/extdata/00000000/old/", "", "notes/", "",
    };
    sigil_sync_result *unit = unit_of(zipped, 7), *w = NULL;
    mem_root root = {0};
    game g;
    make_game(&g, &root, "azahar", "3ds", MK7_ID);
    g.req.make_dir = root_make_dir;
    expect_rc("hand-made folders", restore(&g, unit, &w), SIGIL_OK);
    if (!root_find(&root, MK7_SAVE "replay/") || !root_find(&root, CTR_EXT "00000308/00000000/old/") || root.dirs_made != 2) {
        fail("hand-made folders", "not the empty ones alone");
    }
    sigil_sync_result_free(w);
    unit_of_free(unit);
    root_free(&root);

    const char *const acnh[] = { "01006F8002326000/main.dat", "island", "01006F8002326000/villager0/", "" };
    unit = unit_of(acnh, 2);
    date_entries(unit->data, unit->len);
    w = NULL;
    make_game(&g, &root, "strato", "switch", "01006F8002326000");
    g.req.make_dir = root_make_dir;
    expect_rc("argosy device folders", restore(&g, unit, &w), SIGIL_OK);
    if (!root_find(&root, SKY_SAVES ZERO_USER "/01006F8002326000/villager0/")) fail("argosy device folders", "not in the device save");
    sigil_sync_result_free(w);
    unit_of_free(unit);
    root_free(&root);
}

/* Empty folders name neither a second base nor a profile to choose. */
static void check_empty_folders_decide_nothing(void) {
    mem_root root = {0};
    mk7_files(&root);
    root_put_dir(&root, "backup/" MK7_SAVE "replay");
    game g;
    make_game(&g, &root, "azahar", "3ds", MK7_ID);
    sigil_sync_result *r = NULL;
    expect_rc("empty folder in a second base", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, MK7_ID "/data/", NULL, 2)) fail("empty folder in a second base", "files");
    sigil_sync_result_free(r);
    root_free(&root);

    put_text(&root, EDEN_USER "/" BOTW "/save.dat", "one");
    put_text(&root, STRAY_USER "/" BOTW "/save.dat", "two");
    root_put_dir(&root, EDEN_USER "/" MK8D "/replays");
    make_game(&g, &root, "eden", "switch", MK8D);
    g.req.save.root_path = "/data/eden/" SAVE_ROOT;
    r = NULL;
    expect_rc("empty folder in two profiles", collect(&g, &r), SIGIL_OK);
    if (!r || r->data || r->profile_count != 2) {
        fail("empty folder in two profiles", !r ? "no result" : r->data ? "a unit" : "not two profiles");
    }
    sigil_sync_result_free(r);
    root_free(&root);
}

/* ---- PSP -------------------------------------------------------------------------- */

/* A PARAM.SFO holding one empty string entry per key. */
static size_t build_sfo(uint8_t *buf, size_t cap, const char *const *keys, size_t count) {
    size_t key_table = 20 + count * 16, key_len = 0;
    for (size_t i = 0; i < count; i++) key_len += strlen(keys[i]) + 1;
    size_t data_table = key_table + ((key_len + 3) & ~(size_t)3);
    size_t len = data_table + count * 4;
    if (len > cap) return 0;
    memset(buf, 0, len);
    memcpy(buf, "\0PSF", 4);
    sigil_write_le32(buf + 4, 0x00000101);
    sigil_write_le32(buf + 8, (uint32_t)key_table);
    sigil_write_le32(buf + 12, (uint32_t)data_table);
    sigil_write_le32(buf + 16, (uint32_t)count);
    size_t key_off = 0;
    for (size_t i = 0; i < count; i++) {
        uint8_t *e = buf + 20 + i * 16;
        e[0] = (uint8_t)key_off;
        e[1] = (uint8_t)(key_off >> 8);
        e[2] = 0x04;
        e[3] = 0x02;
        sigil_write_le32(e + 4, 1);
        sigil_write_le32(e + 8, 4);
        sigil_write_le32(e + 12, (uint32_t)(i * 4));
        memcpy(buf + key_table + key_off, keys[i], strlen(keys[i]) + 1);
        key_off += strlen(keys[i]) + 1;
    }
    return len;
}

static void put_sfo(mem_root *root, const char *path, const char *const *keys, size_t count) {
    uint8_t sfo[512];
    size_t len = build_sfo(sfo, sizeof(sfo), keys, count);
    if (len) root_put(root, path, sfo, len);
}

/* PPSSPP's savedata utility writes both keys into every save's PARAM.SFO;
 * its game-data installer writes neither (PSPGamedataInstallDialog.cpp). A
 * folder whose PARAM.SFO is missing or isn't an SFO stays with the saves. */
static void check_psp_game_data(void) {
    static const char *const save_keys[] = { "CATEGORY", "SAVEDATA_FILE_LIST", "SAVEDATA_PARAMS", "TITLE" };
    static const char *const one_key[] = { "CATEGORY", "SAVEDATA_PARAMS" };
    static const char *const install_keys[] = { "CATEGORY", "SAVEDATA_DIRECTORY", "TITLE" };
    mem_root root = {0};
    put_sfo(&root, "PSP/SAVEDATA/ULUS10064DATA00/PARAM.SFO", save_keys, 4);
    put_text(&root, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "save");
    put_sfo(&root, "PSP/SAVEDATA/ULUS10064SYS/PARAM.SFO", one_key, 2);
    put_sfo(&root, "PSP/SAVEDATA/ULUS10064INSTALL/PARAM.SFO", install_keys, 3);
    put_text(&root, "PSP/SAVEDATA/ULUS10064INSTALL/DISC.DAT", "installed disc data");
    put_text(&root, "PSP/SAVEDATA/ULUS10064NOSFO/DATA.BIN", "no sfo");
    put_text(&root, "PSP/SAVEDATA/ULUS10064TEXT/PARAM.SFO", "SAVEDATA_PARAMS is only text here");
    game g;
    make_game(&g, &root, "ppsspp", "psp", "ULUS10064");
    sigil_sync_result *r = NULL;
    expect_rc("psp game data collect", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, "ULUS10064", "INSTALL", 5) || !unit_has(r, "ULUS10064NOSFO/DATA.BIN") ||
        !unit_has(r, "ULUS10064TEXT/PARAM.SFO") || !unit_has(r, "ULUS10064SYS/PARAM.SFO")) {
        fail("psp game data collect", "the install folder travels, or a save folder doesn't");
    }
    keep_state(&g, r);

    const char *const unit[] = { "ULUS10064DATA00/DATA.BIN", "played" };
    sigil_sync_result *only_data = unit_of(unit, 1);
    sigil_sync_result *w = NULL;
    g.req.overwrite_local = 1;
    expect_rc("psp game data restore", restore(&g, only_data, &w), SIGIL_OK);
    if (!root_holds(&root, "PSP/SAVEDATA/ULUS10064INSTALL/DISC.DAT", "installed disc data")) {
        fail("psp game data restore", "restore removed the install folder");
    }
    if (root_holds(&root, "PSP/SAVEDATA/ULUS10064NOSFO/DATA.BIN", "no sfo")) {
        fail("psp game data restore", "a save folder the unit lacks stayed");
    }
    sigil_sync_result_free(w);
    unit_of_free(only_data);

    sigil_save_unit *located = NULL;
    g.req.save.listing_count = root.count;
    expect_rc("psp game data locate", sigil_save_resolve(&g.req.save, &located), SIGIL_OK);
    for (size_t i = 0; located && i < located->member_count; i++) {
        if (strstr(located->members[i].path, "INSTALL")) fail("psp game data locate", "the install folder is a member");
    }
    sigil_save_unit_free(located);
    sigil_sync_result_free(r);
    root_free(&root);
}

/* A unit's PARAM.SFO over a PARAM.sfo on the device: on a drive that ignores
 * letter case the two are one file, which restore must not remove after
 * writing it. Either way the save ends as the unit spells it. */
static void check_respelled_restore(int fold_case) {
    const char *label = fold_case ? "respelled restore, case ignored" : "respelled restore, case kept";
    mem_root root = {0};
    root.fold_case = fold_case;
    put_text(&root, "PSP/SAVEDATA/ULUS10064DATA00/PARAM.sfo", "old sfo");
    put_text(&root, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "old save");
    game g;
    make_game(&g, &root, "ppsspp", "psp", "ULUS10064");
    const char *const unit[] = { "ULUS10064DATA00/PARAM.SFO", "new sfo", "ULUS10064DATA00/DATA.BIN", "new save" };
    sigil_sync_result *incoming = unit_of(unit, 2);
    sigil_sync_result *w = NULL;
    g.req.overwrite_local = 1;
    expect_rc(label, restore(&g, incoming, &w), SIGIL_OK);
    if (!root_holds(&root, "PSP/SAVEDATA/ULUS10064DATA00/PARAM.SFO", "new sfo")) fail(label, "PARAM.SFO lost");
    if (!root_find_spelled(&root, "PSP/SAVEDATA/ULUS10064DATA00/PARAM.SFO") ||
        root_find_spelled(&root, "PSP/SAVEDATA/ULUS10064DATA00/PARAM.sfo")) {
        fail(label, "not spelled as the unit spells it");
    }
    if (!root_holds(&root, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "new save")) fail(label, "DATA.BIN");
    sigil_sync_result_free(w);
    unit_of_free(incoming);
    root_free(&root);
}

/* Monster Hunter Freedom Unite writes its install through the savedata
 * dialog, so ULES01213DAT's PARAM.SFO carries both keys a save's does: the
 * row names it. A folder named only like it stays a save, locate leaves the
 * named one out without opening anything, restore leaves it on the stick,
 * and a unit from before that carries it restores it whole. */
static void check_psp_named_install(void) {
    static const char *const save_keys[] = { "CATEGORY", "SAVEDATA_FILE_LIST", "SAVEDATA_PARAMS", "TITLE" };
    mem_root root = {0};
    put_sfo(&root, "PSP/SAVEDATA/ULES01213/PARAM.SFO", save_keys, 4);
    put_text(&root, "PSP/SAVEDATA/ULES01213/MHP2NDG.BIN", "save");
    put_sfo(&root, "PSP/SAVEDATA/ULES01213DAT/PARAM.SFO", save_keys, 4);
    put_text(&root, "PSP/SAVEDATA/ULES01213DAT/DATA.BIN", "installed disc data");
    put_sfo(&root, "PSP/SAVEDATA/ULES01213DATA/PARAM.SFO", save_keys, 4);
    put_text(&root, "PSP/SAVEDATA/ULES01213DATA/DATA.BIN", "another save");
    game g;
    make_game(&g, &root, "ppsspp", "psp", "ULES01213");
    sigil_sync_result *r = NULL;
    expect_rc("psp named install collect", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, "ULES01213", NULL, 4) || unit_has(r, "ULES01213DAT/DATA.BIN") ||
        !unit_has(r, "ULES01213DATA/DATA.BIN") || !unit_has(r, "ULES01213/MHP2NDG.BIN")) {
        fail("psp named install collect", "the named install travels, or a save folder doesn't");
    }
    keep_state(&g, r);

    const char *const unit[] = { "ULES01213/MHP2NDG.BIN", "played" };
    sigil_sync_result *only_save = unit_of(unit, 1);
    sigil_sync_result *w = NULL;
    g.req.overwrite_local = 1;
    expect_rc("psp named install restore", restore(&g, only_save, &w), SIGIL_OK);
    if (!root_holds(&root, "PSP/SAVEDATA/ULES01213DAT/DATA.BIN", "installed disc data")) {
        fail("psp named install restore", "restore removed the named install");
    }
    sigil_sync_result_free(w);
    unit_of_free(only_save);

    const char *const before[] = { "ULES01213/MHP2NDG.BIN", "old save", "ULES01213DAT/DATA.BIN", "old install" };
    sigil_sync_result *old = unit_of(before, 2);
    w = NULL;
    expect_rc("psp named install old unit", restore(&g, old, &w), SIGIL_OK);
    if (!root_holds(&root, "PSP/SAVEDATA/ULES01213/MHP2NDG.BIN", "old save") ||
        !root_holds(&root, "PSP/SAVEDATA/ULES01213DAT/DATA.BIN", "old install")) {
        fail("psp named install old unit", "a unit from before that carries the install didn't restore whole");
    }
    sigil_sync_result_free(w);
    unit_of_free(old);

    sigil_save_unit *located = NULL;
    g.req.save.listing_count = root.count;
    g.req.save.open = NULL;
    expect_rc("psp named install locate", sigil_save_resolve(&g.req.save, &located), SIGIL_OK);
    bool save_kept = false;
    for (size_t i = 0; located && i < located->member_count; i++) {
        if (strstr(located->members[i].path, "ULES01213DAT/")) fail("psp named install locate", "the named install is a member");
        save_kept |= strstr(located->members[i].path, "ULES01213/MHP2NDG.BIN") != NULL;
    }
    if (!save_kept) fail("psp named install locate", "the save is not a member");
    sigil_save_unit_free(located);
    sigil_sync_result_free(r);
    root_free(&root);
}

/* The PARAM.SFO files PPSSPP wrote for three games' saves and installs, each
 * in a folder with its own name and beside a stand-in for its data: the saves
 * travel, and the installs stay, whether the game wrote them through the
 * installer (Patapon 3) or the savedata dialog (the other two). */
static void check_psp_install_samples(void) {
    static const char *const save_keys[] = { "CATEGORY", "SAVEDATA_FILE_LIST", "SAVEDATA_PARAMS", "TITLE" };
    if (!HAVE_PSP("psp install samples", "mhfu-ppsspp") || !HAVE_PSP("psp install samples", "mgspw-ppsspp") ||
        !HAVE_PSP("psp install samples", "patapon3-ppsspp")) {
        return;
    }
    static const struct { const char *id, *game, *save, *install; } cases[] = {
        { "mhfu-ppsspp", "ULES01213", "ULES01213/", "ULES01213DAT/" },
        { "mgspw-ppsspp", "ULUS10509", NULL, "ULUS10509DAT/" },
        { "patapon3-ppsspp", "UCES01421", "UCES01421_DATA00/", "UCES01421_INSDIR/" },
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        mem_root root = {0};
        put_sample(&root, &g_psp, "psp", cases[c].id, NULL, "PSP/SAVEDATA/");
        char path[SIGIL_SAVE_PATH_MAX];
        snprintf(path, sizeof(path), "PSP/SAVEDATA/%sDATA.BIN", cases[c].install);
        put_text(&root, path, "installed disc data");
        char save[SIGIL_SAVE_ENTRY_MAX];
        if (cases[c].save) {
            snprintf(save, sizeof(save), "%s", cases[c].save);
        } else {
            snprintf(save, sizeof(save), "%s/", cases[c].game);
            snprintf(path, sizeof(path), "PSP/SAVEDATA/%sPARAM.SFO", save);
            put_sfo(&root, path, save_keys, 4);
        }
        snprintf(path, sizeof(path), "PSP/SAVEDATA/%sSAVE.BIN", save);
        put_text(&root, path, "save");
        game g;
        make_game(&g, &root, "ppsspp", "psp", cases[c].game);
        sigil_sync_result *r = NULL;
        expect_rc(cases[c].id, collect(&g, &r), SIGIL_OK);
        char want[SIGIL_SAVE_ENTRY_MAX];
        snprintf(want, sizeof(want), "%sSAVE.BIN", save);
        if (!unit_all(r, save, NULL, 2) || !unit_has(r, want)) fail(cases[c].id, "the unit isn't the save alone");
        sigil_sync_result_free(r);
        root_free(&root);
    }
}

/* A memory stick: PPSSPP's, a PSP's ms0:/ or Adrenaline's ux0:pspemu/. */
static void psp_stick(mem_root *root, const char *at) {
    char path[SIGIL_SAVE_PATH_MAX];
    const char *const files[][2] = {
        { "PSP/SAVEDATA/ULUS10064DATA00/PARAM.SFO", "sfo" },
        { "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "data" },
        { "PSP/SAVEDATA/ULUS10064SETTINGS/PARAM.SFO", "settings" },
        { "PSP/SAVEDATA/ULUS10041DATA00/PARAM.SFO", "another game" },
        { "PSP/SAVEDATA/SLUS01040/SCEVMC0.VMP", "a PS1 classic's card" },
        { "PSP/GAME/ULUS10064/EBOOT.PBP", "the game" },
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s%s", at, files[i][0]);
        put_text(root, path, files[i][1]);
    }
}

/* ---- shadPS4 ----------------------------------------------------------------------- */

#define SHAD_BB     "CUSA00207"
#define SHAD_USER1  "home/1000/savedata/"
#define SHAD_USER2  "home/1001/savedata/"

/* users.json as shadPS4 0.22.0 writes it, less the keys sigil doesn't read:
 * four users from its first start, keys in alphabetical order. */
#define SHAD_USER(index, id, name) \
    "{ \"np_age\": 30, \"player_index\": " index ", \"user_color\": " index ", \"user_id\": " id \
    ", \"user_name\": \"" name "\" }"
static const char SHAD_USERS[] =
    "{ \"Users\": { \"commit_hash\": \"f8a5e86\", \"user\": [ " SHAD_USER("1", "1000", "shadPS4") ", "
    SHAD_USER("2", "1001", "Zo\\u00eb") ", " SHAD_USER("3", "1002", "shadPS4-3") ", "
    SHAD_USER("4", "1003", "shadPS4-4") " ] } }";

static void check_shadps4(void) {
    mem_root root = {0};
    put_text(&root, "users.json", SHAD_USERS);
    put_text(&root, SHAD_USER1 SHAD_BB "/SPRJ0005/userdata0010", "hunter");
    put_text(&root, SHAD_USER1 SHAD_BB "/SPRJ0005/sce_sys/param.sfo", "sfo");
    put_text(&root, SHAD_USER1 SHAD_BB "/sce_bu_SPRJ0005/userdata0010", "backup");
    put_text(&root, SHAD_USER1 SHAD_BB "9/x/other.bin", "a folder the id only starts");
    put_text(&root, SHAD_USER1 "CUSA00005/savedata/savedata.dat", "another game");
    put_text(&root, SHAD_USER2 SHAD_BB "/SPRJ0005/userdata0010", "their own");
    put_text(&root, "home/1000/trophy/data/trophy.xml", "trophies");
    game g;
    make_game(&g, &root, "shadps4", "ps4", SHAD_BB);
    sigil_sync_result *r = NULL;
    expect_rc("shadps4 collect, nobody picked", collect(&g, &r), SIGIL_ERR_AMBIGUOUS);
    if (!r || r->profile_count != 4 || strcmp(r->profiles[0].id, "1000") != 0 ||
        strcmp(r->profiles[0].name, "shadPS4") != 0 || strcmp(r->profiles[1].id, "1001") != 0 ||
        strcmp(r->profiles[1].name, "Zo\xC3\xAB") != 0) {
        fail("shadps4 users", "not the four of users.json with their names");
    }
    sigil_sync_result_free(r);

    g.req.save.profile = "1000";
    expect_rc("shadps4 collect", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, SHAD_BB "/", NULL, 3) || !unit_has(r, SHAD_BB "/SPRJ0005/userdata0010") ||
        !unit_has(r, SHAD_BB "/sce_bu_SPRJ0005/userdata0010")) {
        fail("shadps4 collect", "the user's folder for the game, without the user's number");
    }

    mem_root target = {0};
    put_text(&target, "users.json", SHAD_USERS);
    put_text(&target, SHAD_USER1 SHAD_BB "/SPRJ0005/userdata0010", "not this one");
    game t;
    make_game(&t, &target, "shadps4", "ps4", SHAD_BB);
    t.req.save.profile = "1001";
    sigil_sync_result *w = NULL;
    expect_rc("shadps4 restore", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&target, SHAD_USER2 SHAD_BB "/SPRJ0005/userdata0010", "hunter") ||
        !root_holds(&target, SHAD_USER2 SHAD_BB "/SPRJ0005/sce_sys/param.sfo", "sfo")) {
        fail("shadps4 restore", "another user's folder");
    }
    if (!root_holds(&target, SHAD_USER1 SHAD_BB "/SPRJ0005/userdata0010", "not this one")) {
        fail("shadps4 restore", "wrote over a user nobody picked");
    }
    sigil_sync_result_free(w);

    /* A user is a number: any other name is a folder shadPS4 never opens. */
    t.req.save.profile = "guest";
    w = NULL;
    expect_rc("shadps4 user not a number", restore(&t, r, &w), SIGIL_ERR_INVALID_ARG);
    sigil_sync_result_free(w);
    t.req.save.profile = "1001";

    const char *const foreign[] = { "CUSA00005/savedata/savedata.dat", "other" };
    sigil_sync_result *bad = unit_of(foreign, 1);
    w = NULL;
    expect_rc("shadps4 foreign unit", restore(&t, bad, &w), SIGIL_ERR_NO_TARGET);
    if (!w || strcmp(w->problem, foreign[0]) != 0) fail("shadps4 foreign unit", "problem");
    sigil_sync_result_free(w);
    unit_of_free(bad);

    sigil_sync_result_free(r);
    root_free(&target);
    root_free(&root);
}

/* The base is found through a path that starts with a `home` of its own, from
 * the root path and from the listing, and a root inside a user's folder needs
 * no users.json. */
static void check_shadps4_paths(void) {
    mem_root root = {0};
    put_text(&root, "users.json", SHAD_USERS);
    put_text(&root, SHAD_USER1 SHAD_BB "/SPRJ0005/userdata0010", "hunter");
    game g;
    make_game(&g, &root, "shadps4", "ps4", SHAD_BB);
    g.req.save.root_path = "/home/u/.local/share/shadPS4";
    g.req.save.profile = "1000";
    sigil_sync_result *r = NULL;
    expect_rc("shadps4 under /home", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, SHAD_BB "/", NULL, 1)) fail("shadps4 under /home", "unit");
    sigil_sync_result_free(r);
    root_free(&root);

    mem_root above = {0};
    put_text(&above, "home/u/.local/share/shadPS4/users.json", SHAD_USERS);
    put_text(&above, "home/u/.local/share/shadPS4/" SHAD_USER1 SHAD_BB "/SPRJ0005/userdata0010", "hunter");
    make_game(&g, &above, "shadps4", "ps4", SHAD_BB);
    g.req.save.profile = "1000";
    expect_rc("shadps4 above /home", collect(&g, &r), SIGIL_OK);
    if (!unit_all(r, SHAD_BB "/", NULL, 1)) fail("shadps4 above /home", "unit");
    sigil_sync_result_free(r);
    root_free(&above);

    mem_root inside = {0};
    put_text(&inside, SHAD_BB "/SPRJ0005/userdata0010", "hunter");
    make_game(&g, &inside, "shadps4", "ps4", SHAD_BB);
    g.req.save.root_path = "/home/u/.local/share/shadPS4/home/1002/savedata";
    expect_rc("shadps4 inside a user's saves", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, "1002") != 0 || !unit_all(r, SHAD_BB "/", NULL, 1)) {
        fail("shadps4 inside a user's saves", "user or unit");
    }
    sigil_sync_result_free(r);
    root_free(&inside);
}

/* Real saves: into the unit byte for byte, out to another user the same, and
 * the same unit collected there. */
static void check_shadps4_sample(const char *id, const char *save_id) {
    if (!HAVE_PS4("shadps4 sample", id)) return;
    mem_root root = {0}, target = {0};
    put_text(&root, "users.json", SHAD_USERS);
    put_text(&target, "users.json", SHAD_USERS);
    size_t n = put_sample(&root, &g_ps4, "ps4", id, NULL, SHAD_USER1);
    game g, t;
    make_game(&g, &root, "shadps4", "ps4", save_id);
    make_game(&t, &target, "shadps4", "ps4", save_id);
    g.req.save.profile = "1000";
    t.req.save.profile = "1001";
    sigil_sync_result *r = NULL, *w = NULL, *again = NULL;
    char lead[SIGIL_SAVE_ENTRY_MAX];
    snprintf(lead, sizeof(lead), "%s/", save_id);
    expect_rc(id, collect(&g, &r), SIGIL_OK);
    if (!n || !unit_all(r, lead, NULL, n)) fail(id, "unit");
    if (r) expect_rc(id, restore(&t, r, &w), SIGIL_OK);
    for (size_t i = 0; i < g_ps4.nrows; i++) {
        if (strcmp(corpus_get(&g_ps4, i, "id"), id) != 0) continue;
        const char *path = corpus_get(&g_ps4, i, "path");
        size_t len = 0;
        uint8_t *data = corpus_sample(&g_ps4, "ps4", id, path, &len);
        char full[SIGIL_SAVE_PATH_MAX];
        snprintf(full, sizeof(full), SHAD_USER2 "%s", path);
        const mem_file *f = root_find(&target, full);
        if (!data || !unit_member_is(r, path, data, len) || !f || f->len != len || memcmp(f->data, data, len) != 0) {
            fail(id, path);
        }
        free(data);
    }
    expect_rc(id, collect(&t, &again), SIGIL_OK);
    if (r && again && strcmp(r->content_hash, again->content_hash) != 0) fail(id, "another unit from the restored save");
    sigil_sync_result_free(r);
    sigil_sync_result_free(w);
    sigil_sync_result_free(again);
    root_free(&root);
    root_free(&target);
}

static void check_shadps4_samples(void) {
    check_shadps4_sample("resogun-shadps4", "CUSA00005");
    check_shadps4_sample("dariusburst-shadps4", "CUSA20675");
}

static void check_psp(void) {
    mem_root root = {0};
    psp_stick(&root, "");
    game g;
    make_game(&g, &root, "ppsspp", "psp", "ULUS10064");
    sigil_sync_result *r = NULL;
    expect_rc("psp collect", collect(&g, &r), SIGIL_OK);
    if (!r || r->profile[0] || r->profile_count) fail("psp collect", "a profile where PSP keeps none");
    if (!unit_all(r, "ULUS10064", NULL, 3) || !unit_has(r, "ULUS10064SETTINGS/PARAM.SFO")) {
        fail("psp collect", "every folder starting with the game's id, and only those");
    }
    if (!r || strcmp(r->artifact, "ULUS10064.zip") != 0) fail("psp collect", "artifact");
    keep_state(&g, r);

    mem_root fresh = {0};
    game t;
    make_game(&t, &fresh, "ppsspp_standalone", "psp", "ULUS10064");
    sigil_sync_result *w = NULL;
    expect_rc("psp restore to an empty stick", restore(&t, r, &w), SIGIL_OK);
    if (!root_holds(&fresh, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "data")) fail("psp restore to an empty stick", "");
    sigil_sync_result_free(w);

    mem_root vita = {0};
    psp_stick(&vita, "pspemu/");
    game v;
    make_game(&v, &vita, "psp_console", "psp", "ULUS10064");
    put_text(&vita, "pspemu/PSP/SAVEDATA/ULUS10064SETTINGS/PARAM.SFO", "changed on the Vita");
    v.req.overwrite_local = 1;
    w = NULL;
    expect_rc("psp restore under pspemu", restore(&v, r, &w), SIGIL_OK);
    if (!root_holds(&vita, "pspemu/PSP/SAVEDATA/ULUS10064SETTINGS/PARAM.SFO", "settings") ||
        !root_holds(&vita, "pspemu/PSP/SAVEDATA/ULUS10041DATA00/PARAM.SFO", "another game") ||
        !root_holds(&vita, "pspemu/PSP/SAVEDATA/SLUS01040/SCEVMC0.VMP", "a PS1 classic's card")) {
        fail("psp restore under pspemu", "the game's folders written, the others kept");
    }
    sigil_sync_result_free(w);

    put_text(&root, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "played since");
    w = NULL;
    expect_rc("psp conflict", restore(&g, r, &w), SIGIL_ERR_CONFLICT);
    sigil_sync_result_free(w);

    sigil_save_request req = g.req.save;
    req.listing_count = root.count;
    sigil_save_profile *profiles = NULL;
    size_t count = 1;
    expect_rc("psp profiles", sigil_save_profiles(&req, &profiles, &count), SIGIL_OK);
    if (profiles || count) fail("psp profiles", "a profile where PSP keeps none");

    sigil_sync_result_free(r);
    root_free(&vita);
    root_free(&fresh);
    root_free(&root);
}

#define PSP_DATA     "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN"
#define PSP_SETTINGS "PSP/SAVEDATA/ULUS10064SETTINGS/PARAM.SFO"

static bool psp_stick_is(mem_root *root, const char *data, const char *settings) {
    return root_holds(root, PSP_DATA, data) && root_holds(root, PSP_SETTINGS, settings);
}

static bool temp_left(mem_root *root) {
    for (size_t i = 0; i < root->count; i++) {
        if (strstr(root->files[i].path, "/.sigil-")) return true;
    }
    return false;
}

/* A restore that stopped with some files written: it names the file, hands
 * back the state, and the next collect asks for the restore again where it
 * would have counted the saves as changed; the next restore raises no
 * conflict over sigil's own writes. */
static void check_unfinished(const char *where, game *g, mem_root *root, const sigil_sync_result *newer) {
    sigil_sync_result *w = NULL;
    expect_rc(where, restore(g, newer, &w), SIGIL_ERR_IO);
    if (!w || strcmp(w->problem, PSP_SETTINGS) != 0) fail(where, "problem doesn't name the file that failed");
    if (!w || !w->state) fail(where, "no state to store");
    if (!psp_stick_is(root, "new data", "settings")) fail(where, "the first file isn't written");
    if (w && w->state) keep_state(g, w);

    root->fail_write = 0;
    root->fail_rename = 0;
    sigil_sync_result *c = NULL;
    expect_rc(where, collect(g, &c), SIGIL_OK);
    if (!c || !c->restore_again || c->changed) fail(where, "collect doesn't ask for the restore again");

    sigil_sync_result *again = NULL;
    expect_rc(where, restore(g, newer, &again), SIGIL_OK);
    if (!psp_stick_is(root, "new data", "new settings")) fail(where, "the restore again didn't finish");
    if (again) keep_state(g, again);
    sigil_sync_result *after = NULL;
    expect_rc(where, collect(g, &after), SIGIL_OK);
    if (!after || after->changed || after->restore_again) fail(where, "collect after the restore again");
    sigil_sync_result_free(after);
    sigil_sync_result_free(again);
    sigil_sync_result_free(c);
    sigil_sync_result_free(w);
}

/* A restore of two save folders changes both files or neither. */
static void check_psp_all_or_nothing(void) {
    const char *const pairs[] = {
        "ULUS10064DATA00/PARAM.SFO", "sfo",
        "ULUS10064DATA00/DATA.BIN", "new data",
        "ULUS10064SETTINGS/PARAM.SFO", "new settings",
    };
    sigil_sync_result *newer = unit_of(pairs, 3);
    sigil_sync_result *r = NULL, *w = NULL;

    mem_root root = {0};
    psp_stick(&root, "");
    game g;
    make_game(&g, &root, "ppsspp", "psp", "ULUS10064");
    g.req.rename = root_rename;
    expect_rc("psp staged collect", collect(&g, &r), SIGIL_OK);
    if (r) keep_state(&g, r);
    root.fail_write = root.writes + 2;
    expect_rc("psp staged write fails", restore(&g, newer, &w), SIGIL_ERR_IO);
    if (!psp_stick_is(&root, "data", "settings")) fail("psp staged write fails", "a file changed");
    if (temp_left(&root)) fail("psp staged write fails", "a temporary file stayed");
    if (root.renames) fail("psp staged write fails", "renamed before every file was written");
    if (!w || strcmp(w->problem, PSP_SETTINGS) != 0) fail("psp staged write fails", "problem");
    sigil_sync_result_free(w);
    root.fail_write = 0;
    w = NULL;
    expect_rc("psp staged restore", restore(&g, newer, &w), SIGIL_OK);
    if (!psp_stick_is(&root, "new data", "new settings") || temp_left(&root)) fail("psp staged restore", "files");
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&root);

    psp_stick(&root, "");
    make_game(&g, &root, "ppsspp", "psp", "ULUS10064");
    g.req.rename = root_rename;
    r = NULL;
    expect_rc("psp rename fails", collect(&g, &r), SIGIL_OK);
    if (r) keep_state(&g, r);
    root.fail_rename = 2;
    check_unfinished("psp rename fails", &g, &root, newer);
    if (temp_left(&root)) fail("psp rename fails", "a temporary file stayed");
    sigil_sync_result_free(r);
    root_free(&root);

    psp_stick(&root, "");
    make_game(&g, &root, "ppsspp", "psp", "ULUS10064");
    r = NULL;
    expect_rc("psp write in place fails", collect(&g, &r), SIGIL_OK);
    if (r) keep_state(&g, r);
    root.fail_write = root.writes + 2;
    check_unfinished("psp write in place fails", &g, &root, newer);
    sigil_sync_result_free(r);
    root_free(&root);
    unit_of_free(newer);
}

/* ---- names and the base ----------------------------------------------------------- */

static void expect_base(const char *layout, const char *path, const char *base, const char *profile) {
    char got[SIGIL_SAVE_PATH_MAX], got_profile[SIGIL_PROFILE_ID_MAX];
    int rc = sigil_save_base(layout, path, got, sizeof(got), got_profile, sizeof(got_profile));
    if (rc != SIGIL_OK || strcmp(got, base) != 0 || strcmp(got_profile, profile) != 0) {
        char what[1200];
        snprintf(what, sizeof(what), "%s gave rc %d base '%s' profile '%s'", path, rc, got, got_profile);
        fail("save base", what);
    }
}

static void check_save_base(void) {
    expect_base("eden", "/sdcard/" ANDROID_EDEN SAVE_ROOT EDEN_USER "/",
                "/sdcard/Android/data/dev.eden.eden_emulator/files", EDEN_USER);
    expect_base("eden", "/home/u/.local/share/eden/nand/user/save/0000000000000000/" EDEN_USER "/" BOTW,
                "/home/u/.local/share/eden", EDEN_USER);
    expect_base("eden", "/home/u/.local/share/eden/nand/user/save/0000000000000000/" ZERO_USER,
                "/home/u/.local/share/eden", "");
    expect_base("eden", "/home/u/.local/share/eden/", "/home/u/.local/share/eden", "");
    expect_base("citron", "C:\\Emu\\citron\\nand\\user\\save\\0000000000000000\\" CITRON_USER, "C:\\Emu\\citron",
                CITRON_USER);
    expect_base("cemu", "/x/mlc01/usr/save/00050000/" WIIU_BOTW "/user/80000001", "/x", "80000001");
    expect_base("cemu", "/x/mlc01/usr/save/00050000/" WIIU_BOTW "/user/common", "/x", "");
    expect_base("vita3k", "/v/ux0/user/00/savedata/PCSB00676", "/v", "00");
    expect_base("rpcs3", "/r/dev_hdd0/home/00000001", "/r", "00000001");
    expect_base("shadps4", "/r/shadPS4/home/1001/savedata/CUSA00005", "/r/shadPS4", "1001");
    /* `home` is where most paths on Linux start; only shadPS4's own counts. */
    expect_base("shadps4", "/home/u/.local/share/shadPS4", "/home/u/.local/share/shadPS4", "");
    expect_base("shadps4", "/home/u", "/home/u", "");
    expect_base("shadps4", "/home/1000/.local/share/shadPS4", "/home/1000/.local/share/shadPS4", "");
    expect_base("shadps4", "/home/u/.local/share/shadPS4/home/1000", "/home/u/.local/share/shadPS4", "1000");
    expect_base("shadps4", "C:\\shadPS4\\user\\home\\1000\\savedata", "C:\\shadPS4\\user", "1000");
    expect_base("ppsspp_standalone", "/storage/emulated/0/PSP/SAVEDATA", "/storage/emulated/0", "");
    expect_base("psp_console", "ux0:pspemu/PSP/SAVEDATA/ULUS10064DATA00", "ux0:pspemu", "");
    expect_base("mednafen_psx_hw", "/saves/psx/", "/saves/psx", "");
    char small[4], profile[SIGIL_PROFILE_ID_MAX];
    expect_rc("save base small", sigil_save_base("eden", "/a/long/path", small, sizeof(small), profile, sizeof(profile)),
              SIGIL_ERR_INVALID_ARG);
}

/* A listed save file or profile list the client can't open is an I/O error:
 * without the list, a collect would find no profile and report no saves. */
static void check_unopenable_files(void) {
    if (!(HAVE_SWITCH("unopenable files", "acnh-eden-jksv-meta") &&
          HAVE_SWITCH("unopenable files", "botw-eden") &&
          HAVE_SWITCH("unopenable files", "eden-profile"))) {
        return;
    }
    for (int which = 0; which < 2; which++) {
        mem_root root = {0};
        eden_root(&root, "");
        snprintf(root.unreadable, sizeof(root.unreadable), "%s",
                 which ? PROFILES_DAT : EDEN_SAVES BOTW "/option.sav");
        game g;
        make_game(&g, &root, "eden", "switch", BOTW);
        sigil_sync_result *r = NULL;
        expect_rc(which ? "unopenable profile list" : "unopenable save file", collect(&g, &r), SIGIL_ERR_IO);
        sigil_sync_result_free(r);
        root_free(&root);
    }
}

/* The profiles a client shows the user, with no game in the request. */
/* A name longer than a profile name holds ends on a whole character: 31
 * two-byte characters fill 62 bytes, and the three-byte one after them
 * doesn't fit in the one byte left; nor does a two-byte one after 62 ASCII
 * bytes. */
static void check_long_profile_names(void) {
    if (!(HAVE_SWITCH("long profile names", "eden-profile"))) return;
    char long_name[128] = "";
    for (int i = 0; i < 31; i++) strcat(long_name, "\xC3\xA9");
    char want[128];
    snprintf(want, sizeof(want), "%s", long_name);
    strcat(long_name, "\xE6\x97\xA5" "tail");

    char ascii_name[128] = "";
    for (int i = 0; i < 62; i++) strcat(ascii_name, "a");
    char ascii_want[128];
    snprintf(ascii_want, sizeof(ascii_want), "%s", ascii_name);
    strcat(ascii_name, "\xC3\xA9");

    struct { const char *layout; const char *file; const char *before; const char *after; const char *name;
             const char *want; } rows[] = {
        { "rpcs3", "dev_hdd0/home/00000001/localusername", "", "\n", long_name, want },
        { "rpcs3", "dev_hdd0/home/00000001/localusername", "", "\n", ascii_name, ascii_want },
        { "vita3k", "ux0/user/00/user.xml", "<?xml version=\"1.0\"?>\n<user id=\"00\" name=\"", "\" avatar=\"default\">\n</user>\n",
          long_name, want },
        { "shadps4", "users.json", "{\"Users\":{\"user\":[{\"user_id\": 1000, \"user_name\": \"", "\"}]}}", long_name, want },
    };
    for (size_t r = 0; r < sizeof(rows) / sizeof(rows[0]); r++) {
        char text[512];
        snprintf(text, sizeof(text), "%s%s%s", rows[r].before, rows[r].name, rows[r].after);
        mem_root root = {0};
        put_text(&root, rows[r].file, text);
        sigil_save_request req;
        memset(&req, 0, sizeof(req));
        req.struct_version = SIGIL_SAVE_REQUEST_V1;
        req.layout = rows[r].layout;
        req.listing = root.listing;
        req.listing_count = root.count;
        req.open = root_open;
        req.open_ctx = &root;
        sigil_save_profile *profiles = NULL;
        size_t count = 0;
        expect_rc(rows[r].layout, sigil_save_profiles(&req, &profiles, &count), SIGIL_OK);
        if (count != 1 || strcmp(profiles[0].name, rows[r].want) != 0) fail(rows[r].layout, "a long name ends mid-character");
        sigil_save_profiles_free(profiles);
        root_free(&root);
    }

    /* yuzu's 32-byte nickname field, filled to the end by a character cut short. */
    size_t len = 0;
    uint8_t *dat = corpus_sample(&g_switch, "switch", "eden-profile", "profiles.dat", &len);
    if (!dat || len < 0x10 + 0xC8) { free(dat); return; }
    uint8_t *field = dat + 0x10 + 0x28;
    char short_want[64] = "";
    for (int i = 0; i < 15; i++) {
        memcpy(field + 2 * i, "\xC3\xA9", 2);
        strcat(short_want, "\xC3\xA9");
    }
    memcpy(field + 30, "\xE6\x97", 2);
    mem_root root = {0};
    root_put(&root, PROFILES_DAT, dat, len);
    free(dat);
    sigil_save_request req;
    memset(&req, 0, sizeof(req));
    req.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.layout = "eden";
    req.listing = root.listing;
    req.listing_count = root.count;
    req.open = root_open;
    req.open_ctx = &root;
    sigil_save_profile *profiles = NULL;
    size_t count = 0;
    expect_rc("yuzu name", sigil_save_profiles(&req, &profiles, &count), SIGIL_OK);
    if (count != 1 || strcmp(profiles[0].name, short_want) != 0) fail("yuzu name", "a cut nickname ends mid-character");
    sigil_save_profiles_free(profiles);
    root_free(&root);
}

static void check_list_profiles(void) {
    if (!(HAVE_WIIU("list profiles", "cemu-account") &&
          HAVE_SWITCH("list profiles", "citron-profile") &&
          HAVE_SWITCH("list profiles", "eden-profile"))) {
        return;
    }
    mem_root root = {0};
    two_profiles(&root);
    sigil_save_request req;
    memset(&req, 0, sizeof(req));
    req.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.layout = "eden";
    req.listing = root.listing;
    req.listing_count = root.count;
    req.open = root_open;
    req.open_ctx = &root;
    sigil_save_profile *profiles = NULL;
    size_t count = 0;
    expect_rc("list profiles", sigil_save_profiles(&req, &profiles, &count), SIGIL_OK);
    if (count != 2 || strcmp(profiles[0].id, EDEN_USER) != 0 || strcmp(profiles[0].name, "Eden") != 0 ||
        strcmp(profiles[1].id, CITRON_USER) != 0 || strcmp(profiles[1].name, "citron") != 0) {
        fail("list profiles", "not both profiles with their names");
    }
    sigil_save_profiles_free(profiles);

    mem_root cemu = {0};
    put_sample(&cemu, &g_wiiu, "wiiu", "cemu-account", "act/", "files/" CEMU_ACT);
    req.layout = "cemu";
    req.listing = cemu.listing;
    req.listing_count = cemu.count;
    req.open_ctx = &cemu;
    profiles = NULL;
    expect_rc("list profiles below the root", sigil_save_profiles(&req, &profiles, &count), SIGIL_OK);
    if (count != 1 || strcmp(profiles[0].id, "80000001") != 0 || strcmp(profiles[0].name, "default") != 0) {
        fail("list profiles below the root", "Cemu account");
    }
    sigil_save_profiles_free(profiles);

    req.layout = "mednafen_psx_hw";
    profiles = NULL;
    expect_rc("list profiles without profiles", sigil_save_profiles(&req, &profiles, &count),
              SIGIL_ERR_UNSUPPORTED_FORMAT);
    if (profiles || count) fail("list profiles without profiles", "output set");
    root_free(&cemu);
    root_free(&root);
}

static void check_resolve(void) {
    if (!(HAVE_SWITCH("resolve", "acnh-eden-jksv-meta") &&
          HAVE_SWITCH("resolve", "botw-eden") &&
          HAVE_SWITCH("resolve", "eden-profile") &&
          HAVE_SWITCH("resolve", "mk8d-eden-split"))) {
        return;
    }
    mem_root root = {0};
    eden_root(&root, "");
    put_sample(&root, &g_switch, "switch", "mk8d-eden-split", "user/", EDEN_SAVES);
    put_sample(&root, &g_switch, "switch", "mk8d-eden-split", "device/", DEVICE_SAVES);
    game g;
    make_game(&g, &root, "eden", "switch", MK8D);
    g.req.save.listing_count = root.count;
    sigil_save_unit *unit = NULL;
    expect_rc("resolve", sigil_save_resolve(&g.req.save, &unit), SIGIL_OK);
    size_t account = 0, device = 0;
    for (size_t i = 0; unit && i < unit->member_count; i++) {
        const sigil_save_member *m = &unit->members[i];
        if (m->area == SIGIL_SAVE_AREA_ACCOUNT && strncmp(m->path, EDEN_SAVES MK8D "/", strlen(EDEN_SAVES MK8D "/")) == 0 &&
            strncmp(m->entry, MK8D "/", strlen(MK8D "/")) == 0) {
            account++;
        }
        if (m->area == SIGIL_SAVE_AREA_DEVICE && strcmp(m->entry, "device/" MK8D "/sg33.dat") == 0) device++;
    }
    if (account != 3 || device != 1) fail("resolve", "members and areas");
    if (!unit || unit->shape != SIGIL_SAVE_SHAPE_FOLDER || strcmp(unit->artifact, MK8D ".zip") != 0 ||
        !unit->content_hash[0]) {
        fail("resolve", "shape, artifact or hash");
    }
    sigil_save_unit_free(unit);
    root_free(&root);
}

/* ---- Xenia ------------------------------------------------------------------------ */

#define X360_EDGE     "forza-horizon-2-xenia-edge"
#define X360_CANARY   "forza-horizon-2-xenia-canary"
#define X360_CM       "charlie-murder-xenia-edge"
#define X360_G2_EDGE  "gears-of-war-2-xenia-edge-new"
#define X360_G2_CAN   "gears-of-war-2-xenia-canary-new"
#define X360_G2       "4D53082D"
#define X360_FH2      "4D530AA4"
#define X360_CMID     "58410B83"
#define X360_SAMPLE   "E030000043414231"
#define X360_OTHER    "E03000004B4F4E41"
#define X360_ZERO     "0000000000000000"
#define X360_PROFILE  "/FFFE07D1/00010000/"

/* The Account Xenia keeps in a profile's folder, so the profile is listed.
 * sigil reads only that it is there. */
static void put_x360_profile(mem_root *root, const char *xuid) {
    char path[SIGIL_SAVE_PATH_MAX];
    uint8_t account[404];
    memset(account, 0xA5, sizeof(account));
    snprintf(path, sizeof(path), "content/%s" X360_PROFILE "%s/Account", xuid, xuid);
    root_put(root, path, account, sizeof(account));
}

/* A sample's path is below Xenia's content folder, <XUID>/<title>/...; the
 * unit names it below the XUID, the all-zero XUID's under device/
 * (docs/platforms/xbox360.md, Sync). */
static void x360_entry(const char *path, char out[SIGIL_SAVE_ENTRY_MAX]) {
    const char *below = strchr(path, '/');
    snprintf(out, SIGIL_SAVE_ENTRY_MAX, "%s%s", strncmp(path, X360_ZERO "/", 17) == 0 ? "device/" : "",
             below ? below + 1 : path);
}

/* Where restore puts a sample's file for profile `xuid`. */
static void x360_target(const char *path, const char *xuid, char out[SIGIL_SAVE_PATH_MAX]) {
    const char *below = strchr(path, '/');
    snprintf(out, SIGIL_SAVE_PATH_MAX, "content/%s/%s", strncmp(path, X360_ZERO "/", 17) == 0 ? X360_ZERO : xuid,
             below ? below + 1 : path);
}

/* The unit holds every file of sample `id`, byte for byte under its unit
 * name, and nothing else. */
static bool x360_unit_is(const sigil_sync_result *r, const char *id) {
    size_t rows = 0;
    bool same = true;
    for (size_t i = 0; i < g_x360.nrows; i++) {
        if (strcmp(corpus_get(&g_x360, i, "id"), id) != 0) continue;
        const char *path = corpus_get(&g_x360, i, "path");
        size_t len = 0;
        uint8_t *data = corpus_sample(&g_x360, "xbox360", id, path, &len);
        char entry[SIGIL_SAVE_ENTRY_MAX];
        x360_entry(path, entry);
        same = same && data && unit_member_is(r, entry, data, len);
        free(data);
        rows++;
    }
    char names[160][SIGIL_SAVE_ENTRY_MAX];
    return same && unit_names(r, names, 160) == rows;
}

/* The save folder a header file is for: its name without ".header". */
static void x360_package(const char *path, char out[SIGIL_SAVE_ENTRY_MAX]) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(out, SIGIL_SAVE_ENTRY_MAX, "%.*s", (int)(strlen(base) - strlen(".header")), base);
}

enum { TO_EDGE, TO_CANARY, TO_XENDROID };

/* `root` holds every file of sample `id` under profile `xuid` and no other
 * save file, only the profile folders besides. A save's files are the
 * sample's bytes. A header is too for Edge, which reads either form and
 * writes one only for a save it creates; for Canary, a container header the
 * sample has is its bytes with the profile_id naming `xuid`, and an aggregate
 * what Canary's FillHeader makes of it; for XenDroid, an aggregate the sample
 * has is its bytes, and a container what Edge's ContentDataFromHeader makes
 * of it (x360_headers.h). */
static bool x360_root_is(mem_root *root, const char *id, const char *xuid, int to) {
    size_t rows = 0, saves = 0;
    bool same = true;
    for (size_t i = 0; i < g_x360.nrows; i++) {
        if (strcmp(corpus_get(&g_x360, i, "id"), id) != 0) continue;
        const char *path = corpus_get(&g_x360, i, "path");
        size_t len = 0;
        uint8_t *data = corpus_sample(&g_x360, "xbox360", id, path, &len);
        char at[SIGIL_SAVE_PATH_MAX], package[SIGIL_SAVE_ENTRY_MAX];
        x360_target(path, xuid, at);
        mem_file *f = root_find(root, at);
        size_t ends = strlen(path) > 7 ? strlen(path) - 7 : 0;
        bool header = strcmp(path + ends, ".header") == 0;
        bool container = len == X360_CANARY_SIZE, device = strncmp(path, X360_ZERO "/", 17) == 0;
        if (!data || !f) same = false;
        else if (!header || to == TO_EDGE || (to == TO_XENDROID && !container)) {
            same = same && f->len == len && memcmp(f->data, data, len) == 0;
        } else if (to == TO_CANARY && container) {
            same = same && x360_renamed(f->data, f->len, data, len, device ? 0 : strtoull(xuid, NULL, 16));
        } else {
            x360_package(path, package);
            same = same && x360_converted(f->data, f->len, data, len, package, to == TO_CANARY);
        }
        free(data);
        rows++;
    }
    for (size_t i = 0; i < root->count; i++) saves += strstr(root->files[i].path, X360_PROFILE) == NULL;
    return same && saves == rows;
}

/* Xenia's content folder as a console keeps it: sample `id` under the
 * sample's own XUID, with that profile's Account. */
static void x360_root(mem_root *root, const char *id) {
    put_x360_profile(root, X360_SAMPLE);
    put_sample(root, &g_x360, "xbox360", id, NULL, "content/");
}

/* True when the samples a check needs are on disk (b may be NULL); else the
 * check says which is missing and is skipped, so whoever has some of the
 * samples runs the checks those cover. */
static bool x360_have(const char *check, const char *a, const char *b) {
    return present(check, &g_x360, "xbox360", a) && (!b || present(check, &g_x360, "xbox360", b));
}

/* Forza Horizon 2 as the maintainer's console saved it in Edge: collect
 * takes the save folder and both headers, Edge's 328-byte form, under their
 * unit names and never the XUID; restored into a Canary whose one profile is
 * another, every file lands under that profile's id byte for byte. */
static void check_xenia_edge_to_canary(sigil_sync_result **edge_unit) {
    if (!x360_have("xenia edge to canary", X360_EDGE, NULL)) return;
    mem_root edge = {0};
    x360_root(&edge, X360_EDGE);
    game g;
    make_game(&g, &edge, "xenia_edge", "xbox360", X360_FH2);
    sigil_sync_result *r = NULL;
    expect_rc("xenia edge collect", collect(&g, &r), SIGIL_OK);
    if (!r || strcmp(r->profile, X360_SAMPLE) != 0) fail("xenia edge collect", "profile");
    if (!x360_unit_is(r, X360_EDGE)) fail("xenia edge collect", "unit isn't the sample under its unit names");
    if (!r || r->maker_profile[0]) fail("xenia edge collect", "maker");

    mem_root canary = {0};
    put_x360_profile(&canary, X360_OTHER);
    game c;
    make_game(&c, &canary, "xenia_canary", "xbox360", X360_FH2);
    sigil_sync_result *w = NULL;
    expect_rc("xenia edge to canary", restore(&c, r, &w), SIGIL_OK);
    if (!w || strcmp(w->profile, X360_OTHER) != 0) fail("xenia edge to canary", "profile");
    if (!x360_root_is(&canary, X360_EDGE, X360_OTHER, TO_CANARY)) fail("xenia edge to canary", "files");
    /* Canary itself rewrote this save's header from Edge's, in
     * forza-horizon-2-xenia-canary: restore writes those bytes exactly. */
    if (x360_have("xenia edge to canary, Canary's own header", X360_CANARY, NULL)) {
        size_t len = 0;
        const char *header = X360_SAMPLE "/" X360_FH2 "/Headers/00000001/ForzaProfile.header";
        uint8_t *theirs = corpus_sample(&g_x360, "xbox360", X360_CANARY, header, &len);
        mem_file *ours = root_find(&canary, "content/" X360_OTHER "/" X360_FH2 "/Headers/00000001/ForzaProfile.header");
        if (!theirs || !ours || ours->len != len || memcmp(ours->data, theirs, len) != 0) {
            fail("xenia edge to canary", "the header isn't the one Canary wrote from Edge's");
        }
        free(theirs);
    }
    sigil_sync_result_free(w);
    *edge_unit = r;
    root_free(&canary);
    root_free(&edge);
}

/* The same save after Canary bought a car on it, both headers rewritten in
 * Canary's 40,960-byte form, goes back to Edge's folder: Edge's files become
 * Canary's byte for byte, the thumbnail Canary added included, and Edge then
 * collects what Canary sent. */
static void check_xenia_canary_to_edge(void) {
    if (!x360_have("xenia canary to edge", X360_CANARY, X360_EDGE)) return;
    mem_root canary = {0};
    x360_root(&canary, X360_CANARY);
    game c;
    make_game(&c, &canary, "xenia_canary", "xbox360", X360_FH2);
    sigil_sync_result *unit = NULL;
    expect_rc("xenia canary collect", collect(&c, &unit), SIGIL_OK);
    if (!x360_unit_is(unit, X360_CANARY)) fail("xenia canary collect", "unit isn't the sample under its unit names");
    /* Canary rewrote these headers from Edge's (FillHeader), which names no XUID. */
    if (!unit || unit->maker_profile[0]) fail("xenia canary collect", "maker");

    mem_root edge = {0};
    x360_root(&edge, X360_EDGE);
    game e;
    make_game(&e, &edge, "xenia_edge", "xbox360", X360_FH2);
    sigil_sync_result *before = NULL, *w = NULL, *after = NULL;
    expect_rc("xenia edge before", collect(&e, &before), SIGIL_OK);
    if (before) keep_state(&e, before);
    expect_rc("xenia canary to edge", unit ? restore(&e, unit, &w) : SIGIL_ERR_INVALID_ARG, SIGIL_OK);
    if (!x360_root_is(&edge, X360_CANARY, X360_SAMPLE, TO_EDGE)) fail("xenia canary to edge", "files");
    expect_rc("xenia edge after", collect(&e, &after), SIGIL_OK);
    if (!after || !unit || strcmp(after->identity_hash, unit->identity_hash) != 0) {
        fail("xenia canary to edge", "Edge doesn't collect what Canary sent");
    }
    sigil_sync_result_free(after);
    sigil_sync_result_free(w);
    sigil_sync_result_free(before);
    sigil_sync_result_free(unit);
    root_free(&edge);
    root_free(&canary);
}

/* The console's upload before sigil, Xenia's content folder zipped as it is
 * with the profile folder in it, restores under another profile to exactly
 * what sigil's own unit restores to, and leaves the profile folder behind. */
static void check_xenia_console_upload(const sigil_sync_result *edge_unit) {
    const char *names[LEGACY_ZIP_MAX];
    uint8_t *data[LEGACY_ZIP_MAX];
    size_t lens[LEGACY_ZIP_MAX], n = 0;
    for (size_t i = 0; i < g_x360.nrows && n + 1 < LEGACY_ZIP_MAX; i++) {
        if (strcmp(corpus_get(&g_x360, i, "id"), X360_EDGE) != 0) continue;
        names[n] = corpus_get(&g_x360, i, "path");
        data[n] = corpus_sample(&g_x360, "xbox360", X360_EDGE, names[n], &lens[n]);
        if (data[n]) n++;
    }
    uint8_t account[404];
    memset(account, 0xA5, sizeof(account));
    names[n] = X360_SAMPLE X360_PROFILE X360_SAMPLE "/Account";
    data[n] = account;
    lens[n++] = sizeof(account);
    size_t len = 0;
    uint8_t *zip = legacy_zip(names, data, lens, n, &len);
    sigil_sync_result upload = { .data = zip, .len = len };

    mem_root older = {0}, own = {0};
    put_x360_profile(&older, X360_OTHER);
    put_x360_profile(&own, X360_OTHER);
    game a, b;
    make_game(&a, &older, "xenia_canary", "xbox360", X360_FH2);
    make_game(&b, &own, "xenia_canary", "xbox360", X360_FH2);
    sigil_sync_result *w = NULL, *v = NULL;
    expect_rc("xenia console upload", restore(&a, &upload, &w), SIGIL_OK);
    expect_rc("xenia own unit", restore(&b, edge_unit, &v), SIGIL_OK);
    if (!roots_same(&older, &own) || !x360_root_is(&older, X360_EDGE, X360_OTHER, TO_CANARY)) {
        fail("xenia console upload", "doesn't restore to what sigil's own unit restores to");
    }
    if (root_find(&older, "content/" X360_SAMPLE X360_PROFILE X360_SAMPLE "/Account")) {
        fail("xenia console upload", "its profile folder was written");
    }
    sigil_sync_result_free(w);
    sigil_sync_result_free(v);
    for (size_t i = 0; i + 1 < n; i++) free(data[i]);
    free(zip);
    root_free(&older);
    root_free(&own);
}

/* Charlie Murder's save, a folder named by 33 zeros, moves from Edge to a
 * Canary with another profile unchanged. */
static void check_xenia_charlie_murder(void) {
    if (!x360_have("charlie murder", X360_CM, NULL)) return;
    mem_root edge = {0};
    x360_root(&edge, X360_CM);
    game g;
    make_game(&g, &edge, "xenia_edge", "xbox360", X360_CMID);
    sigil_sync_result *r = NULL, *w = NULL;
    expect_rc("charlie murder collect", collect(&g, &r), SIGIL_OK);
    if (!x360_unit_is(r, X360_CM)) fail("charlie murder collect", "unit isn't the sample under its unit names");
    mem_root canary = {0};
    put_x360_profile(&canary, X360_OTHER);
    game c;
    make_game(&c, &canary, "xenia_canary", "xbox360", X360_CMID);
    expect_rc("charlie murder restore", r ? restore(&c, r, &w) : SIGIL_ERR_INVALID_ARG, SIGIL_OK);
    if (!x360_root_is(&canary, X360_CM, X360_OTHER, TO_CANARY)) fail("charlie murder restore", "files");
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&canary);
    root_free(&edge);
}

/* Saves each emulator made itself from no save: Edge's header holds XUID 0,
 * Canary's holds its maker's as the profile id. Each restores under another
 * profile into Edge, Canary and XenDroid, each header as that Xenia keeps it,
 * and collect reports the maker. */
static void check_xenia_new_saves(void) {
    const char *ids[] = { X360_G2_EDGE, X360_G2_CAN };
    const char *makers[] = { "", X360_SAMPLE };
    const char *layouts[] = { "xenia_edge", "xenia_canary", "xendroid" };
    for (size_t i = 0; i < 2; i++) {
        if (!x360_have(ids[i], ids[i], NULL)) continue;
        mem_root source = {0};
        x360_root(&source, ids[i]);
        game g;
        make_game(&g, &source, layouts[i], "xbox360", X360_G2);
        sigil_sync_result *r = NULL;
        expect_rc(ids[i], collect(&g, &r), SIGIL_OK);
        if (!x360_unit_is(r, ids[i])) fail(ids[i], "unit isn't the sample under its unit names");
        if (!r || strcmp(r->maker_profile, makers[i]) != 0) fail(ids[i], "maker");
        for (size_t k = 0; k < 3 && r; k++) {
            mem_root target = {0};
            put_x360_profile(&target, X360_OTHER);
            game t;
            make_game(&t, &target, layouts[k], "xbox360", X360_G2);
            sigil_sync_result *w = NULL;
            expect_rc(ids[i], restore(&t, r, &w), SIGIL_OK);
            if (!x360_root_is(&target, ids[i], X360_OTHER, (int)k)) fail(ids[i], layouts[k]);
            sigil_sync_result_free(w);
            root_free(&target);
        }
        sigil_sync_result_free(r);
        root_free(&source);
    }
}

/* Headers each emulator wrote itself for the same save: Edge's, and the one
 * Canary rewrote from it with FillHeader when the game closed the save. Built
 * for Canary from Edge's, a header is Canary's byte for byte; built for
 * XenDroid from Canary's, it is Edge's but for the padding Edge leaves unset
 * (0x134 and 0x144, 4 bytes each), which restore writes as 0. */
static const struct {
    const char *edge, *canary, *title, *header;
} X360_PAIRS[] = {
    { X360_EDGE, X360_CANARY, X360_FH2, "ForzaProfile.header" },
    { "gears-of-war-2-xenia-edge", "gears-of-war-2-xenia-canary-rewrite", X360_G2, "Gears2Checkpoint.header" },
    { X360_G2_EDGE, "gears-of-war-2-xenia-canary-rewrite-new", X360_G2, "Gears2Checkpoint.header" },
};

/* The header restore writes for `layout` from sample `id`'s, into `out`. */
static bool x360_restored_header(const char *id, const char *from, const char *layout, const char *title,
                                 const char *name, uint8_t **out, size_t *len) {
    mem_root source = {0}, target = {0};
    x360_root(&source, id);
    put_x360_profile(&target, X360_SAMPLE);
    game g, t;
    make_game(&g, &source, from, "xbox360", title);
    make_game(&t, &target, layout, "xbox360", title);
    sigil_sync_result *r = NULL, *w = NULL;
    bool ok = collect(&g, &r) == SIGIL_OK && restore(&t, r, &w) == SIGIL_OK;
    char at[SIGIL_SAVE_PATH_MAX];
    snprintf(at, sizeof(at), "content/" X360_SAMPLE "/%s/Headers/00000001/%s", title, name);
    mem_file *f = ok ? root_find(&target, at) : NULL;
    *out = f ? (uint8_t *)malloc(f->len) : NULL;
    if (*out) memcpy(*out, f->data, f->len);
    *len = f ? f->len : 0;
    sigil_sync_result_free(w);
    sigil_sync_result_free(r);
    root_free(&target);
    root_free(&source);
    return *out != NULL;
}

static void check_xenia_references(void) {
    for (size_t i = 0; i < sizeof(X360_PAIRS) / sizeof(X360_PAIRS[0]); i++) {
        if (!x360_have(X360_PAIRS[i].canary, X360_PAIRS[i].edge, X360_PAIRS[i].canary)) continue;
        char path[SIGIL_SAVE_PATH_MAX];
        snprintf(path, sizeof(path), X360_SAMPLE "/%s/Headers/00000001/%s", X360_PAIRS[i].title, X360_PAIRS[i].header);
        size_t edge_len = 0, canary_len = 0, built_len = 0;
        uint8_t *edge = corpus_sample(&g_x360, "xbox360", X360_PAIRS[i].edge, path, &edge_len);
        uint8_t *canary = corpus_sample(&g_x360, "xbox360", X360_PAIRS[i].canary, path, &canary_len);
        uint8_t *built = NULL;
        if (!x360_restored_header(X360_PAIRS[i].edge, "xenia_edge", "xenia_canary", X360_PAIRS[i].title,
                                  X360_PAIRS[i].header, &built, &built_len) ||
            !canary || built_len != canary_len || memcmp(built, canary, canary_len) != 0) {
            fail(X360_PAIRS[i].canary, "built for Canary, not the header Canary wrote");
        }
        free(built);
        built = NULL;
        bool same = x360_restored_header(X360_PAIRS[i].canary, "xenia_canary", "xendroid", X360_PAIRS[i].title,
                                         X360_PAIRS[i].header, &built, &built_len) &&
                    edge && built_len == edge_len;
        for (size_t k = 0; same && k < edge_len; k++) {
            bool unset = (k >= 0x134 && k < 0x138) || (k >= 0x144 && k < 0x148);
            same = unset ? built[k] == 0 : built[k] == edge[k];
        }
        if (!same) fail(X360_PAIRS[i].edge, "built for XenDroid, not the header Edge wrote");
        free(built);
        free(edge);
        free(canary);
    }
}

static void check_xenia(void) {
    sigil_sync_result *edge_unit = NULL;
    check_xenia_edge_to_canary(&edge_unit);
    if (edge_unit) check_xenia_console_upload(edge_unit);
    else fprintf(stderr, "SKIP xenia console upload: no unit from %s\n", X360_EDGE);
    check_xenia_canary_to_edge();
    check_xenia_charlie_murder();
    check_xenia_new_saves();
    check_xenia_references();
    sigil_sync_result_free(edge_unit);
}

/* Every row's cases but Xenia's. */
static void check_others(void) {
    sigil_sync_result *botw = NULL, *acnh = NULL;
    check_eden_collect(&botw, &acnh);
    if (botw && acnh) {
        check_cross_fork(botw);
        check_root_too_high(botw);
        check_root_too_low(botw, acnh);
        check_two_profiles(botw, acnh);
    } else {
        fprintf(stderr, "SKIP cross fork, root too high, root too low, two profiles: no units from eden collect\n");
    }
    check_sidecar();
    check_split();
    check_conflicts();
    check_area_state();
    check_cemu();
    check_cemu_demo();
    check_vita3k();
    check_rpcs3();
    check_shadps4();
    check_shadps4_paths();
    check_shadps4_samples();
    check_psp();
    check_psp_all_or_nothing();
    check_psp_game_data();
    check_respelled_restore(0);
    check_respelled_restore(1);
    check_psp_named_install();
    check_psp_install_samples();
    check_skyline();
    check_peanuts();
    check_peanuts_switch2();
    check_peanuts_nested_folders();
    check_switch_account_save_alone();
    check_switch_argosy_uploads();
    check_ryujinx();
    check_ryujinx_first_run();
    check_3ds();
    check_3ds_extdata_hex();
    check_3ds_empty_folders();
    check_switch_empty_folders();
    check_hand_made_folder_entries();
    check_empty_folders_decide_nothing();
    check_save_base();
    check_resolve();
    check_list_profiles();
    check_long_profile_names();
    check_unopenable_files();
    sigil_sync_result_free(botw);
    sigil_sync_result_free(acnh);
}

int main(void) {
    char path[1024];
    if (corpus_platform_path("switch", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_switch) != 0 ||
        corpus_platform_path("wiiu", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_wiiu) != 0 ||
        corpus_platform_path("psvita", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_vita) != 0 ||
        corpus_platform_path("xbox360", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_x360) != 0 ||
        corpus_platform_path("psp", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_psp) != 0 ||
        corpus_platform_path("ps4", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_ps4) != 0) {
        fprintf(stderr, "SKIP: manifests missing\n");
        return TEST_SKIP;
    }
    check_others();
    check_xenia();

    corpus_free(&g_switch);
    corpus_free(&g_wiiu);
    corpus_free(&g_vita);
    corpus_free(&g_x360);
    corpus_free(&g_psp);
    corpus_free(&g_ps4);
    if (g_fails) fprintf(stderr, "%d failure(s)\n", g_fails);
    return corpus_exit(g_fails);
}
