// SPDX-License-Identifier: MPL-2.0
/* Xbox sync against real drive images: the image xemu publishes, and drives
 * xemu ran games on. Collect gives exactly the files the manifests list for
 * each title, and a title's saves restore into another drive, and into the
 * blank image, with that drive's own saves and everything else on it left
 * as they were. The images are read back by xbox_drive.h, not by sigil.
 * Saves xbased wrote cross to xemu and come back as they were. Each check
 * runs when its own samples are present (have), and the test skips when
 * none ran. */
#include "save_corpus.h"
#include "sync_internal.h"
#include "mem_root.h"
#include "xbox_drive.h"

#define TEST_SKIP 77
#define DRIVE "xbox_hdd.qcow2"

static int g_fails = 0;

/* Every restore runs twice: the drive written back as one file, then as the parts that changed. */
static int g_parts = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s%s: %s\n", where, g_parts ? " (written in parts)" : "", what);
    g_fails++;
}

static corpus_table g_manifest, g_entries;
static int g_ran = 0;

/* True, counting one more check that ran, when sample `a` and, unless NULL,
 * sample `b` are on disk. Only xemu-blank is public (the manifest's source
 * column); the other drives are the maintainer's captures, so each check
 * runs on its own samples and skips without them. */
static bool have(const char *a, const char *b) {
    if (!corpus_present(&g_manifest, "xbox", a) || (b && !corpus_present(&g_manifest, "xbox", b))) return false;
    g_ran++;
    return true;
}

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    sigil_save_option  option;
    sigil_save_option  console[2];
} game;

static void make_game(game *g, mem_root *root, const char *save_id) {
    memset(g, 0, sizeof(*g));
    g->result.struct_version = SIGIL_RESULT_V4;
    g->result.platform = SIGIL_PLATFORM_XBOX;
    snprintf(g->result.save_id, sizeof(g->result.save_id), "%s", save_id);
    g->req.struct_version = SIGIL_SYNC_REQUEST_V5;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = "xemu";
    g->req.save.platform = "xbox";
    g->req.save.content_path = "game.iso";
    g->req.save.result = &g->result;
    g->req.save.listing = root->listing;
    g->req.save.listing_count = root->count;
    g->req.save.open = root_open;
    g->req.save.open_ctx = root;
    g->req.write = root_write;
    g->req.write_ctx = root;
    g->req.overwrite_local = 1;
    g->option.key = "hdd_path";
    g->option.value = DRIVE;
    g->req.save.options = &g->option;
    g->req.save.option_count = 1;
    root->exclusive = 1;
    if (g_parts) g->req.write_at = root_write_at;
}

/* Puts sample `id`'s drive in `root`; false when the sample isn't on disk. */
static bool load_sample(mem_root *root, const char *id) {
    size_t len = 0;
    unsigned char *data = corpus_sample(&g_manifest, "xbox", id, NULL, &len);
    if (!data) return false;
    root_put(root, DRIVE, data, len);
    free(data);
    return true;
}

static void lower(const char *in, char *out) {
    size_t i = 0;
    for (; in[i]; i++) out[i] = in[i] >= 'A' && in[i] <= 'Z' ? (char)(in[i] + 32) : in[i];
    out[i] = '\0';
}

/* The unit holds exactly the files entries.tsv lists for `owner` on sample `id`, with their bytes. */
static void check_unit(const sigil_sync_result *r, const char *id, const char *owner, const char *where) {
    sigil_zip_member *m = NULL;
    size_t n = 0, listed = 0;
    if (!r || !r->data || sigil_zip_read_mem(r->data, r->len, 1u << 28, &m, &n) != SIGIL_OK) {
        fail(where, "collect gave no unit");
        return;
    }
    for (size_t row = 0; row < g_entries.nrows; row++) {
        if (strcmp(corpus_get(&g_entries, row, "id"), id) != 0 || strcmp(corpus_get(&g_entries, row, "owner_id"), owner) != 0) {
            continue;
        }
        listed++;
        const char *entry = corpus_get(&g_entries, row, "entry");
        bool found = false;
        for (size_t i = 0; i < n && !found; i++) {
            char md5[33];
            sigil_md5_of(m[i].data, m[i].len, md5);
            found = strcmp(m[i].name, entry) == 0 && strcmp(md5, corpus_get(&g_entries, row, "data_md5")) == 0;
        }
        if (!found) fail(where, entry);
    }
    if (listed != n || !n) fail(where, "the unit holds files the manifest doesn't list");
    sigil_zip_members_free(m, n);
}

static sigil_sync_result *collect_from(const char *id, const char *owner) {
    mem_root root = {0};
    sigil_sync_result *r = NULL;
    if (have(id, NULL) && load_sample(&root, id)) {
        game g;
        make_game(&g, &root, owner);
        if (sigil_collect(&g.req, &r) != SIGIL_OK) fail(id, "collect failed");
        if (root.writes) fail(id, "collect wrote to the save root");
        check_unit(r, id, owner, id);
    }
    root_free(&root);
    return r;
}

/* Restores `unit`, title `owner`'s saves collected from sample `from`, into
 * sample `into`, and checks the drive that comes out. */
static void restore_into(const sigil_sync_result *unit, const char *owner, const char *from, const char *into,
                         const char *where) {
    mem_root root = {0};
    if (!have(from, into)) return;
    if (!unit || !unit->data || !load_sample(&root, into)) {
        fail(where, "no unit, or no drive to restore into");
        root_free(&root);
        return;
    }
    xb_guest before, after;
    xb_check was, is;
    mem_file *f = root_find(&root, DRIVE);
    xb_read_image(f->data, f->len, &before, &was);
    game g;
    make_game(&g, &root, owner);
    sigil_sync_result *r = NULL;
    if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK || root.writes != 1) fail(where, "restore failed");
    f = root_find(&root, DRIVE);
    xb_read_image(f->data, f->len, &after, &is);
    xb_tree tree;
    xb_walk(&after, &tree);
    if (is.faults) fail(where, "the qcow2 reference counts or tables are wrong");
    if (is.leaks > was.leaks) fail(where, "the restore left clusters counted that nothing refers to");
    if (tree.faults || tree.lost) fail(where, "E:'s FAT chains are wrong");
    char folder[32];
    lower(owner, folder);
    sigil_zip_member *m = NULL;
    size_t n = 0;
    if (sigil_zip_read_mem(unit->data, unit->len, 1u << 28, &m, &n) == SIGIL_OK) {
        for (size_t i = 0; i < n; i++) {
            if (!xb_file_is(&after, &tree, m[i].name, m[i].data, m[i].len)) fail(where, m[i].name);
        }
        sigil_zip_members_free(m, n);
    }
    if (xb_others_changed(&before, &after, folder)) fail(where, "the drive's other files aren't as they were");
    if (!xb_only_game_changed(&before, &after, folder, false)) fail(where, "the restore changed something that isn't the game's");

    /* The restored drive gives the same unit back. */
    make_game(&g, &root, owner);
    sigil_sync_result *again = NULL;
    if (sigil_collect(&g.req, &again) != SIGIL_OK || !again || again->len != unit->len ||
        memcmp(again->data, unit->data, unit->len) != 0) {
        fail(where, "collecting the restored drive gave another unit");
    }
    sigil_sync_result_free(again);
    sigil_sync_result_free(r);
    xb_tree_free(&tree);
    xb_free(&before);
    xb_free(&after);
    root_free(&root);
}

/* The restore of `unit` into sample `into`, in parts, stopped after each of
 * its writes, the next one never made, then again with that write torn: only
 * its last 4 KiB stored, or only its first 512 bytes. What each stop leaves has every qcow2 reference
 * counted (clusters counted that nothing refers to are the only waste), E:'s
 * chains whole (clusters marked used that nothing holds are the only waste
 * there), each of the game's two folders holding all its old files or all
 * the unit's, and the drive's other files as they were. */
static void stop_each(const sigil_sync_result *unit, const char *owner, const char *from, const char *into,
                      const char *where) {
    mem_root root = {0};
    if (!have(from, into) || !unit || !unit->data || !load_sample(&root, into)) {
        root_free(&root);
        return;
    }
    g_parts = 1;
    mem_file *f = root_find(&root, DRIVE);
    size_t len = f->len;
    uint8_t *img = (uint8_t *)malloc(len);
    memcpy(img, f->data, len);
    xb_guest before, done;
    xb_check check;
    xb_read_image(img, len, &before, &check);
    game g;
    make_game(&g, &root, owner);
    sigil_sync_result *r = NULL;
    if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK) fail(where, "restore failed");
    sigil_sync_result_free(r);
    int calls = root.parts;
    f = root_find(&root, DRIVE);
    xb_read_image(f->data, f->len, &done, &check);
    root_free(&root);
    char folder[32];
    lower(owner, folder);
    xb_tree old, new;
    xb_walk(&before, &old);
    xb_walk(&done, &new);
    for (int k = 0; k < 3 * calls; k++) {
        int n = k % calls, torn = k / calls;
        char at[200];
        snprintf(at, sizeof(at), "%s, stopped after %d of %d writes%s", where, n, calls,
                 torn == 1 ? ", the next with only its last 4 KiB" : torn == 2 ? ", the next with only its first 512 bytes" : "");
        root_put(&root, DRIVE, img, len);
        root.fail_part = n + 1;
        root.torn = torn;
        make_game(&g, &root, owner);
        r = NULL;
        if (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_ERR_IO || root.parts != n + 1) {
            fail(at, "the restore didn't stop where its write failed");
        }
        sigil_sync_result_free(r);
        xb_guest after;
        xb_tree now;
        f = root_find(&root, DRIVE);
        xb_read_image(f->data, f->len, &after, &check);
        xb_walk(&after, &now);
        if (check.faults) fail(at, "a cluster is referenced more often than it is counted, or a table is wrong");
        if (now.faults) fail(at, "E:'s FAT chains are wrong");
        static const char *const tops[] = { "UDATA", "TDATA" };
        for (size_t t = 0; t < 2; t++) {
            bool is_new = xb_folder_same(&after, &now, &done, &new, tops[t], folder);
            if (!is_new && !xb_folder_same(&after, &now, &before, &old, tops[t], folder)) {
                fail(at, t ? "the game's TDATA folder is neither the old one nor the unit's" :
                             "the game's UDATA folder is neither the old one nor the unit's");
            }
            if (is_new && xb_named(&now, tops[t], folder) > 1) fail(at, "the unit's folder shows beside an old one");
        }
        if (xb_others_changed(&before, &after, folder)) fail(at, "the drive's other files aren't as they were");
        if (!xb_only_game_changed(&before, &after, folder, true)) fail(at, "the stop changed something that isn't the game's");
        make_game(&g, &root, owner);
        r = NULL;
        if (sigil_collect(&g.req, &r) != SIGIL_OK) fail(at, "sigil can't read the drive the stop left");
        sigil_sync_result_free(r);
        xb_tree_free(&now);
        xb_free(&after);
        root_free(&root);
    }
    g_parts = 0;
    xb_tree_free(&old);
    xb_tree_free(&new);
    xb_free(&before);
    xb_free(&done);
    free(img);
}

/* Points the game at xbased's folder, or at xemu's drive with its EEPROM. */
static void sign_for(game *g, mem_root *root, const char *layout, const char *save_id) {
    make_game(g, root, save_id);
    root->exclusive = 0;
    g->result.struct_version = SIGIL_RESULT_V5;
    /* Any key does: what xbased wrote is signed with a title key of zeros. */
    snprintf(g->result.xbox_signature_key, sizeof(g->result.xbox_signature_key), "101112131415161718191A1B1C1D1E1F");
    g->req.save.layout = layout;
    g->req.remove = root_remove;
    g->console[0] = g->option;
    g->console[1] = (sigil_save_option){ "eeprom_path", "eeprom.bin" };
    g->req.save.options = g->console;
    g->req.save.option_count = strcmp(layout, "xemu") == 0 ? 2 : 0;
}

/* The saves of xbased sample `id` go into the image xemu publishes, signed
 * for the console of `EEPROM`, and from there into an empty xbased folder,
 * where each file is the one xbased wrote. `locked` says whether the game
 * locks them to the console. */
static void cross(const char *id, const char *owner, bool locked) {
    static const uint8_t EEPROM[48] = {
        0x13, 0xF7, 0xCD, 0x04, 0xA5, 0x83, 0x0D, 0xD0, 0x1D, 0x44, 0xE6, 0xA7, 0x59, 0xD4, 0x40, 0x47,
        0xC1, 0x68, 0x7E, 0xD0, 0x19, 0xD1, 0x6D, 0x63, 0x95, 0x29, 0x71, 0x03, 0x9E, 0x92, 0xAB, 0x18,
        0x12, 0xF6, 0x85, 0x08, 0x03, 0x2B, 0x9F, 0x22, 0xFE, 0x22, 0xE1, 0xBF, 0x4F, 0x28, 0x47, 0x22,
    };
    if (!have(id, "xemu-blank")) return;
    mem_root from = {0}, xemu = {0}, back = {0};
    size_t files = 0;
    for (size_t row = 0; row < g_manifest.nrows; row++) {
        if (strcmp(corpus_get(&g_manifest, row, "id"), id) != 0) continue;
        const char *path = corpus_get(&g_manifest, row, "path");
        size_t len = 0;
        unsigned char *data = corpus_sample(&g_manifest, "xbox", id, path, &len);
        if (!data) { fail(id, path); continue; }
        root_put(&from, path, data, len);
        free(data);
        files += strcmp(path, "eeprom.bin") != 0;
    }
    uint8_t eeprom[256] = {0};
    memcpy(eeprom, EEPROM, sizeof(EEPROM));
    root_put(&xemu, "eeprom.bin", eeprom, sizeof(eeprom));
    if (!load_sample(&xemu, "xemu-blank")) fail(id, "no drive to restore into");
    game g;
    sigil_sync_result *unit = NULL, *there = NULL, *r = NULL;
    size_t comment = 0;
    sign_for(&g, &from, "xbased", owner);
    if (sigil_collect(&g.req, &unit) != SIGIL_OK || !unit || !unit->data) fail(id, "collect failed");
    else if ((sigil_zip_comment(unit->data, unit->len, &comment) && comment) != locked) fail(id, "the unit's lock isn't the game's");
    sign_for(&g, &xemu, "xemu", owner);
    if (unit && (sigil_restore(&g.req, unit->data, unit->len, &r) != SIGIL_OK || xemu.writes != 1)) fail(id, "restore into xemu failed");
    sigil_sync_result_free(r);
    r = NULL;
    if (sigil_collect(&g.req, &there) != SIGIL_OK || !there || !there->data) fail(id, "collect from xemu failed");
    else if (unit && (strcmp(there->identity_hash, unit->identity_hash) == 0) == locked) {
        fail(id, "only a locked save changes from one console to another");
    }
    sign_for(&g, &back, "xbased", owner);
    if (there && sigil_restore(&g.req, there->data, there->len, &r) != SIGIL_OK) fail(id, "restore into xbased failed");
    size_t same = 0;
    for (size_t row = 0; row < g_manifest.nrows; row++) {
        const char *path = corpus_get(&g_manifest, row, "path");
        if (strcmp(corpus_get(&g_manifest, row, "id"), id) != 0 || strcmp(path, "eeprom.bin") == 0) continue;
        const mem_file *was = root_find(&from, path), *now = root_find(&back, path);
        if (was && now && was->len == now->len && memcmp(was->data, now->data, was->len) == 0) same++;
        else fail(id, path);
    }
    if (!files || same != files || back.count != files) fail(id, "the folder isn't the one xbased wrote");
    sigil_sync_result_free(r);
    sigil_sync_result_free(there);
    sigil_sync_result_free(unit);
    root_free(&from);
    root_free(&xemu);
    root_free(&back);
}

int main(void) {
    char path[1024];
    if (corpus_platform_path("xbox", "manifest.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_manifest) != 0 ||
        corpus_platform_path("xbox", "entries.tsv", path, sizeof(path)) != 0 || corpus_load(path, &g_entries) != 0) {
        fprintf(stderr, "FAIL: can't read the xbox manifests\n");
        return 1;
    }
    /* Each title of every drive the manifests list, exactly as listed. */
    sigil_sync_result *flatout = collect_from("flatout-cabinetos", "454D0009");
    sigil_sync_result *orta = collect_from("orta-xemu", "53450007");
    /* A drive both games saved on in xemu: FlatOut's saves as the kernel rewrote them, Orta's beside them. */
    sigil_sync_result_free(collect_from("orta-flatout-xemu", "454D0009"));
    sigil_sync_result_free(collect_from("orta-flatout-xemu", "53450007"));

    /* The blank image holds no saves, and neither drive holds the other's game. */
    mem_root root = {0};
    if (have("xemu-blank", NULL) && load_sample(&root, "xemu-blank")) {
        game g;
        make_game(&g, &root, "454D0009");
        sigil_sync_result *r = NULL;
        if (sigil_collect(&g.req, &r) != SIGIL_OK || !r || r->data) fail("xemu-blank", "the blank image has saves");
        sigil_sync_result_free(r);
    }
    root_free(&root);

    for (g_parts = 0; g_parts < 2; g_parts++) {
        restore_into(flatout, "454D0009", "flatout-cabinetos", "orta-xemu", "FlatOut into Orta's drive");
        restore_into(flatout, "454D0009", "flatout-cabinetos", "xemu-blank", "FlatOut into the blank image");
        restore_into(orta, "53450007", "orta-xemu", "flatout-cabinetos", "Orta into FlatOut's drive");
        restore_into(orta, "53450007", "orta-xemu", "xemu-blank", "Orta into the blank image");
    }
    g_parts = 0;
    stop_each(flatout, "454D0009", "flatout-cabinetos", "orta-xemu", "FlatOut into Orta's drive");
    stop_each(flatout, "454D0009", "flatout-cabinetos", "xemu-blank", "FlatOut into the blank image");
    stop_each(orta, "53450007", "orta-xemu", "flatout-cabinetos", "Orta into FlatOut's drive");
    stop_each(orta, "53450007", "orta-xemu", "xemu-blank", "Orta into the blank image");

    cross("flatout-xbased", "454D0009", true);
    cross("orta-xbased", "53450007", false);

    sigil_sync_result_free(flatout);
    sigil_sync_result_free(orta);
    corpus_free(&g_manifest);
    corpus_free(&g_entries);
    if (!g_ran) {
        printf("SKIP: no xbox drive samples in %s/xbox/files\n", SIGIL_SAVE_FIXTURES);
        return TEST_SKIP;
    }
    if (g_fails) fprintf(stderr, "%d check(s) failed\n", g_fails);
    else printf("integration_sync_xbox: all checks passed\n");
    return corpus_exit(g_fails);
}
