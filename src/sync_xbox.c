// SPDX-License-Identifier: MPL-2.0
/* Collect and restore on the original Xbox. The console keeps every game's
 * saves on its hard drive, in E:\UDATA\<title id>\ and E:\TDATA\<title id>\,
 * and an emulator keeps that drive as one image file, or as a folder with
 * the drive's files in it (xbased). The unit is a zip of
 * the game's two folders as they sit on E:, `UDATA/<id>/...` and
 * `TDATA/<id>/...`, each file with the time the drive has for it: the tree
 * X1 BOX's own save manager exports for a game and takes back
 * (izzy2lost/xemu at 57bc6d6, XboxSaveManager.kt exportZip and importZip).
 * Restore replaces those two folders on the drive and nothing else on it,
 * and writes the image back as the parts that changed where the request
 * can write part of a file, as the whole file where it can't.
 *
 * Games sign their saves (xbox_seal.h). The unit holds them as a retail
 * console signs them. A signature locked to the console is made with that
 * console's hard-drive key, so a unit with one names the key in its zip
 * comment, and restore makes the signature again for the console it writes
 * to. */
#include "fatx.h"
#include "sync_internal.h"
#include "xbox_seal.h"

#define XBOX_MAX_MEMBER (512u * 1024u * 1024u)
#define XBOX_MAX_UNIT   0x7FFFFFFFu   /* what a zip without zip64 holds, with room for its records */
#define XBOX_MAX_DEPTH  32u
#define XBOX_ID_MAX     sizeof(((sigil_result *)0)->save_id)
#define COMPARE_CHUNK   (1u << 20)
#define EEPROM_MAX      4096u
#define LOCK_COMMENT    "sigil xbox-hd-key "     /* and the key in hex: a unit's zip comment */
#define LOCK_STATE      "console"                /* the state's tag for the key the game's unit is locked to */
#define KEY_HEX         (2 * SIGIL_XBOX_KEY + 1)

static const char *const FOLDERS[] = { "UDATA", "TDATA" };
#define FOLDER_COUNT (sizeof(FOLDERS) / sizeof(FOLDERS[0]))

/* ---- the game's files ---------------------------------------------------------- */

typedef struct {
    sigil_zip_member *items;    /* named as in a unit */
    sigil_zip_stamp  *stamps;
    size_t            count;
    size_t            cap;
    uint64_t          bytes;
} file_list;

static void files_free(file_list *l) {
    if (l->items) sigil_zip_members_free(l->items, l->count);
    free(l->stamps);
    memset(l, 0, sizeof(*l));
}

/* Takes `data`. */
static int files_add(file_list *l, const char *name, uint8_t *data, size_t len, sigil_zip_stamp stamp) {
    if (l->count == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        sigil_zip_member *items = (sigil_zip_member *)realloc(l->items, cap * sizeof(*items));
        if (items) l->items = items;
        sigil_zip_stamp *stamps = (sigil_zip_stamp *)realloc(l->stamps, cap * sizeof(*stamps));
        if (stamps) l->stamps = stamps;
        if (!items || !stamps) {
            free(data);
            return SIGIL_ERR_OOM;
        }
        l->cap = cap;
    }
    sigil_zip_member *m = &l->items[l->count];
    memset(m, 0, sizeof(*m));
    snprintf(m->name, sizeof(m->name), "%s", name);
    m->data = data;
    m->len = len;
    l->stamps[l->count] = stamp;
    l->count++;
    l->bytes += len;
    return SIGIL_OK;
}

typedef struct {
    sigil_zip_member member;
    sigil_zip_stamp  stamp;
} sorted_file;

static int by_name(const void *a, const void *b) {
    return strcmp(((const sorted_file *)a)->member.name, ((const sorted_file *)b)->member.name);
}

/* By name in byte order, so the same saves give the same unit whatever order the drive holds them in. */
static int files_sort(file_list *l) {
    sorted_file *all = (sorted_file *)malloc((l->count ? l->count : 1) * sizeof(*all));
    if (!all) return SIGIL_ERR_OOM;
    for (size_t i = 0; i < l->count; i++) {
        all[i].member = l->items[i];
        all[i].stamp = l->stamps[i];
    }
    qsort(all, l->count, sizeof(*all), by_name);
    for (size_t i = 0; i < l->count; i++) {
        l->items[i] = all[i].member;
        l->stamps[i] = all[i].stamp;
    }
    free(all);
    return SIGIL_OK;
}

/* The hash over each file's unit name and bytes: RomM's hash of the unit. "" for no files. */
static int files_identity(const file_list *l, char out[33]) {
    out[0] = '\0';
    return l->count ? sigil_sync_members_identity(l->items, l->count, out) : SIGIL_OK;
}

/* FATX counts years from 2000, zip from 1980. */
static sigil_zip_stamp zip_stamp(const sigil_fatx_entry *e) {
    unsigned year = (e->date >> 9) + 20u;
    if (year > 127) year = 127;
    sigil_zip_stamp s = { e->time, (uint16_t)((year << 9) | (e->date & 0x1FFu)) };
    return s;
}

/* A zip date from before 2000, as sigil's own fixed one is, is the drive's earliest. */
static sigil_zip_stamp fatx_stamp(sigil_zip_stamp zip) {
    unsigned year = zip.date >> 9;
    sigil_zip_stamp s = { zip.time, (uint16_t)(((year - 20u) << 9) | (zip.date & 0x1FFu)) };
    if (year < 20 || !(zip.date & 0x1Fu) || !(zip.date & 0x1E0u)) {
        s.time = 0;
        s.date = (1u << 5) | 1u;
    }
    return s;
}

static int read_tree(sigil_fatx *fs, uint32_t dir, const char *prefix, unsigned depth, file_list *out) {
    if (depth > XBOX_MAX_DEPTH) return SIGIL_ERR_DAMAGED;
    sigil_fatx_entry *entries = NULL;
    size_t n = 0;
    int rc = sigil_fatx_list(fs, dir, &entries, &n);
    for (size_t i = 0; rc == SIGIL_OK && i < n; i++) {
        const sigil_fatx_entry *e = &entries[i];
        char name[SIGIL_SAVE_ENTRY_MAX];
        bool folder = (e->attr & SIGIL_FATX_ATTR_DIR) != 0;
        if (snprintf(name, sizeof(name), "%s%s%s", prefix, e->name, folder ? "/" : "") >= (int)sizeof(name)) {
            rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
        } else if (folder) {
            rc = read_tree(fs, e->first, name, depth + 1, out);
        } else if (e->size > XBOX_MAX_MEMBER || out->bytes + e->size > XBOX_MAX_UNIT) {
            rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
        } else {
            uint8_t *data = NULL;
            size_t len = 0;
            rc = sigil_fatx_read(fs, e, &data, &len);
            if (rc == SIGIL_OK) rc = files_add(out, name, data, len, zip_stamp(e));
        }
    }
    free(entries);
    return rc;
}

/* The directory `name` in directory `dir`; `*found` is false when there is none. */
static int find_dir(sigil_fatx *fs, uint32_t dir, const char *name, sigil_fatx_entry *out, bool *found) {
    int rc = sigil_fatx_find(fs, dir, name, out);
    *found = rc == SIGIL_OK;
    if (rc == SIGIL_ERR_NOT_FOUND) return SIGIL_OK;
    /* A file where the console keeps a folder: not a drive it wrote. */
    if (rc == SIGIL_OK && !(out->attr & SIGIL_FATX_ATTR_DIR)) return SIGIL_ERR_DAMAGED;
    return rc;
}

/* The game's folder under UDATA or TDATA; `*found` is false when the drive has none. */
static int game_dir(sigil_fatx *fs, const char *folder, const char *id, sigil_fatx_entry *out, bool *found) {
    sigil_fatx_entry top;
    int rc = find_dir(fs, sigil_fatx_root(fs), folder, &top, found);
    if (rc != SIGIL_OK || !*found) return rc;
    return find_dir(fs, top.first, id, out, found);
}

/* Every file of the game on the drive, under its unit name, sorted. */
static int game_files(sigil_fatx *fs, const char *id, file_list *out) {
    memset(out, 0, sizeof(*out));
    int rc = SIGIL_OK;
    for (size_t f = 0; rc == SIGIL_OK && f < FOLDER_COUNT; f++) {
        sigil_fatx_entry dir;
        bool found = false;
        rc = game_dir(fs, FOLDERS[f], id, &dir, &found);
        if (rc != SIGIL_OK || !found) continue;
        char prefix[SIGIL_SAVE_ENTRY_MAX];
        snprintf(prefix, sizeof(prefix), "%s/%s/", FOLDERS[f], id);
        rc = read_tree(fs, dir.first, prefix, 0, out);
    }
    if (rc == SIGIL_OK) rc = files_sort(out);
    if (rc != SIGIL_OK) files_free(out);
    return rc;
}

/* ---- the drive ------------------------------------------------------------------ */

typedef struct {
    char        path[SIGIL_SAVE_PATH_MAX];
    sigil_io   *io;
    sigil_disk *disk;
    sigil_fatx *fs;
} drive;

static void drive_close(drive *v) {
    sigil_fatx_close(v->fs);
    sigil_disk_close(v->disk);
    if (v->io) sigil_io_close(v->io);
    v->fs = NULL;
    v->disk = NULL;
    v->io = NULL;
}

/* Opens `path` as a drive. A file that isn't one, or whose tables don't hold
 * together, is damaged; `problem` names it. */
static int drive_open_path(const sigil_sync_request *req, const char *path, drive *v, char problem[SIGIL_SAVE_PATH_MAX]) {
    memset(v, 0, sizeof(*v));
    snprintf(v->path, sizeof(v->path), "%s", path);
    v->io = req->save.open(req->save.open_ctx, path);
    if (!v->io) return SIGIL_ERR_IO;
    int rc = sigil_disk_open(v->io, &v->disk);
    if (rc == SIGIL_OK) rc = sigil_fatx_open(v->disk, &v->fs);
    if (rc == SIGIL_ERR_DAMAGED && problem) snprintf(problem, SIGIL_SAVE_PATH_MAX, "%s", path);
    if (rc != SIGIL_OK) drive_close(v);
    return rc;
}

/* The drive the layout row names; v->fs stays NULL when the save root holds
 * none. SIGIL_ERR_INVALID_ARG when the row names none. */
static int drive_open(const sigil_sync_ctx *x, drive *v, sigil_sync_result *r) {
    memset(v, 0, sizeof(*v));
    char shared[SYNC_MAX_SHARED][SIGIL_SAVE_PATH_MAX];
    if (!sigil_save_shared_paths(&x->req->save, shared, NULL, SYNC_MAX_SHARED)) return SIGIL_ERR_INVALID_ARG;
    if (!sigil_sync_listed(x->req, shared[0])) {
        snprintf(v->path, sizeof(v->path), "%s", shared[0]);
        return SIGIL_OK;
    }
    return drive_open_path(x->req, shared[0], v, r->problem);
}

/* The folder the console names after the game: the title id as eight
 * lowercase hex digits. The kernel spells it so (TDATA/454d0009 on
 * flatout-cabinetos, which the game made), and X1 BOX imports into the
 * lowercase name (XboxSaveManager.kt importZip). */
static int game_id(const sigil_sync_ctx *x, char id[XBOX_ID_MAX]) {
    const sigil_result *game = x->req->save.result;
    if (!game || !game->save_id[0]) return SIGIL_ERR_INVALID_ARG;
    size_t n = 0;
    for (; game->save_id[n] && n + 1 < XBOX_ID_MAX; n++) {
        char c = game->save_id[n];
        id[n] = c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
    }
    id[n] = '\0';
    return sigil_fatx_name_ok(id) ? SIGIL_OK : SIGIL_ERR_INVALID_ARG;
}

static void artifact_of(const sigil_sync_ctx *x, sigil_sync_result *r) {
    snprintf(r->artifact, sizeof(r->artifact), "%s.zip", x->req->save.result->save_id);
    r->shape = SIGIL_SAVE_SHAPE_FOLDER;
}

/* ---- the folder that stands for the drive ---------------------------------------- */

/* Every file of the game under the save root, under its unit name, sorted.
 * `paths`, when given, gets the listed path of each, malloc'd, in no order.
 * The listing gives no times, so each file has the time sigil's zips give
 * every entry. */
static int folder_files(const sigil_sync_request *req, const sigil_profile_root *p, file_list *out,
                        sigil_profile_file **paths) {
    memset(out, 0, sizeof(*out));
    sigil_profile_file *files = NULL;
    size_t count = 0;
    int rc = sigil_profile_files(p, "", &files, &count);
    for (size_t i = 0; rc == SIGIL_OK && i < count; i++) {
        static const sigil_zip_stamp UNKNOWN = { 0, 0x21 };
        uint8_t *data = NULL;
        size_t len = 0;
        if (i && strcasecmp(files[i].entry, files[i - 1].entry) == 0) rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
        if (rc == SIGIL_OK) rc = sigil_sync_read_file(req, files[i].path, XBOX_MAX_MEMBER, &data, &len);
        if (rc == SIGIL_OK) rc = files_add(out, files[i].entry, data, len, UNKNOWN);
        if (rc == SIGIL_OK && out->bytes > XBOX_MAX_UNIT) rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
    if (rc == SIGIL_OK) rc = files_sort(out);
    if (rc != SIGIL_OK) files_free(out);
    if (rc == SIGIL_OK && paths) *paths = files;
    else free(files);
    return rc;
}

/* ---- signatures -------------------------------------------------------------------- */

typedef struct {
    const sigil_layout_xbox *row;
    bool               has_game;               /* the request's result holds the game's signature key */
    uint8_t            retail[SIGIL_XBOX_KEY]; /* the title key a retail console gives the game */
    sigil_xbox_console here;                   /* what the game signs with on the request's emulator */
} console;

/* The console a unit's locked signatures were made on. */
typedef struct {
    bool    known;
    uint8_t hd[SIGIL_XBOX_KEY];
} lock;

static bool key_from_hex(const char *hex, size_t len, uint8_t key[SIGIL_XBOX_KEY]) {
    if (len != 2 * SIGIL_XBOX_KEY) return false;
    for (size_t i = 0; i < len; i++) {
        char c = hex[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        key[i / 2] = (uint8_t)(i % 2 ? key[i / 2] | v : v << 4);
    }
    return true;
}

static void key_to_hex(const uint8_t key[SIGIL_XBOX_KEY], char hex[KEY_HEX]) {
    for (size_t i = 0; i < SIGIL_XBOX_KEY; i++) snprintf(hex + 2 * i, 3, "%02x", key[i]);
}

/* The keys of the request's game on its emulator. `folder` is where the save
 * root sits on a row whose drive is a folder, else NULL. xbased makes its
 * eeprom.bin at its first run with a hard-drive key every install gets
 * (ex.c k_legacy_hd_key, eeprom_create); an image from an older version
 * keeps the section in the clear, the key at 0x36 (nc_kernel_set_hd_key). */
static int console_of(const sigil_sync_ctx *x, const sigil_layout_xbox *row, const sigil_profile_root *folder,
                      console *c, sigil_sync_result *r) {
    static const uint8_t XBASED_HD_KEY[SIGIL_XBOX_KEY] = {
        0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x31, 0x00, 0x50, 0xF2, 0x00, 0x00, 0x01,
    };
    const sigil_sync_request *req = x->req;
    const sigil_result *game = req->save.result;
    memset(c, 0, sizeof(*c));
    c->row = row;
    uint8_t key[SIGIL_XBOX_KEY];
    if (game->struct_version >= SIGIL_RESULT_V5 &&
        key_from_hex(game->xbox_signature_key, strlen(game->xbox_signature_key), key)) {
        c->has_game = true;
        sigil_xbox_title_key(key, c->retail);
    }
    if (!row->zero_title_key) memcpy(c->here.title, c->retail, sizeof(c->here.title));

    char name[SIGIL_SAVE_PATH_MAX], path[2 * SIGIL_SAVE_PATH_MAX];
    if (!sigil_save_expand(&req->save, row->eeprom, name) || (folder && folder->below[0])) return SIGIL_OK;
    snprintf(path, sizeof(path), "%s%s", folder ? folder->above : "", name);
    if (!sigil_sync_listed(req, path)) {
        c->here.has_hd = !row->drive;
        if (!row->drive) memcpy(c->here.hd, XBASED_HD_KEY, sizeof(c->here.hd));
        return SIGIL_OK;
    }
    uint8_t *image = NULL;
    size_t len = 0;
    int rc = sigil_sync_read_file(req, path, EEPROM_MAX, &image, &len);
    if (rc == SIGIL_OK) {
        c->here.has_hd = sigil_xbox_eeprom_key(image, len, c->here.hd);
        if (!c->here.has_hd && !row->drive && len == 256) {
            memcpy(c->here.hd, image + 0x36, sizeof(c->here.hd));
            c->here.has_hd = true;
        }
        if (!c->here.has_hd) rc = SIGIL_ERR_DAMAGED;
    }
    if (rc != SIGIL_OK) snprintf(r->problem, sizeof(r->problem), "%.*s", (int)sizeof(r->problem) - 1, path);
    free(image);
    return rc;
}

/* What holds the key `c` lacks to sign again, or NULL when it has both. */
static const char *missing_key(const console *c) {
    if (!c->has_game) return "xbox_signature_key";
    if (!c->here.has_hd) return c->row->drive ? "eeprom_path" : "eeprom.bin";
    return NULL;
}

static int needs_key(const char *what, sigil_sync_result *r) {
    snprintf(r->problem, sizeof(r->problem), "%s", what);
    return SIGIL_ERR_NEEDS_KEY;
}

/* sigil_xbox_reseal over `l`. With `r`, a file it can't account for that the
 * user didn't say to copy as it is is SIGIL_ERR_CRYPTO, naming each. */
static int reseal(const sigil_sync_ctx *x, file_list *l, const sigil_xbox_console *from, const sigil_xbox_console *to,
                  size_t *locked, sigil_sync_result *r) {
    bool *loose = (bool *)calloc(l->count ? l->count : 1, sizeof(*loose));
    if (!loose) return SIGIL_ERR_OOM;
    int rc = sigil_xbox_reseal(l->items, l->count, from, to, locked, loose);
    size_t n = 0;
    for (size_t i = 0; rc == SIGIL_OK && r && i < l->count; i++) {
        if (!loose[i] || sigil_sync_claimed(x->req, l->items[i].name) || n >= sizeof(r->problem)) continue;
        int w = snprintf(r->problem + n, sizeof(r->problem) - n, "%s%s", n ? "\n" : "", l->items[i].name);
        if (w > 0) n += (size_t)w;
    }
    free(loose);
    return rc == SIGIL_OK && n ? SIGIL_ERR_CRYPTO : rc;
}

/* The emulator's files as the unit holds them: signed as a retail console
 * signs them, the locked signatures under `was`, the key the game's last
 * unit was locked to, so a save the emulator didn't touch gives that unit
 * again, else under this console's own. `*out` says which when there is a
 * locked signature. On a drive whose console the request doesn't give the
 * keys of, the files are taken as they are and `*out` is unknown. With `r`
 * NULL nothing is refused: what can't be signed again stays as it is. */
static int to_unit(const sigil_sync_ctx *x, const console *c, file_list *l, const lock *was, lock *out,
                   sigil_sync_result *r) {
    memset(out, 0, sizeof(*out));
    const char *missing = missing_key(c);
    if (c->row->drive && missing) return r && was->known && l->count ? needs_key(missing, r) : SIGIL_OK;
    if (!c->has_game && l->count) return r ? needs_key(missing, r) : SIGIL_OK;
    sigil_xbox_console retail = { .has_hd = true };
    memcpy(retail.title, c->retail, sizeof(retail.title));
    memcpy(retail.hd, was->known ? was->hd : c->here.hd, sizeof(retail.hd));
    bool as_it_is = memcmp(&retail, &c->here, sizeof(retail)) == 0;
    size_t locked = 0;
    int rc = reseal(x, l, &c->here, as_it_is ? NULL : &retail, &locked, as_it_is ? NULL : r);
    if (rc == SIGIL_ERR_CRYPTO && !c->here.has_hd) return needs_key(missing, r);
    if (rc == SIGIL_OK && locked) {
        out->known = true;
        memcpy(out->hd, retail.hd, sizeof(out->hd));
    }
    return rc;
}

/* The unit's files as the emulator's game signs them, in place. `made` is
 * the console the unit's locked signatures name, when it names one. */
static int from_unit(const sigil_sync_ctx *x, const console *c, file_list *l, const lock *made, sigil_sync_result *r) {
    const char *missing = missing_key(c);
    if (c->row->drive) {
        if (!made->known || (c->here.has_hd && memcmp(made->hd, c->here.hd, sizeof(made->hd)) == 0)) return SIGIL_OK;
        if (missing) return needs_key(missing, r);
    }
    if (!c->has_game) return needs_key(missing, r);
    sigil_xbox_console from = { .has_hd = made->known };
    memcpy(from.title, c->retail, sizeof(from.title));
    memcpy(from.hd, made->hd, sizeof(from.hd));
    size_t locked = 0;
    int rc = reseal(x, l, &from, &c->here, &locked, r);
    return rc == SIGIL_OK && locked && missing ? needs_key(missing, r) : rc;
}

/* The console a unit's zip comment names. */
static void lock_of_unit(const uint8_t *unit, size_t len, lock *out) {
    size_t n = 0, lead = strlen(LOCK_COMMENT);
    const char *text = sigil_zip_comment(unit, len, &n);
    memset(out, 0, sizeof(*out));
    out->known = text && n > lead && memcmp(text, LOCK_COMMENT, lead) == 0 && key_from_hex(text + lead, n - lead, out->hd);
}

static void lock_of_state(const sigil_sync_ctx *x, lock *out) {
    const char *hex = sigil_sync_state_get(&x->state, LOCK_STATE, x->game);
    memset(out, 0, sizeof(*out));
    out->known = hex && key_from_hex(hex, strlen(hex), out->hd);
}

static int lock_to_state(sigil_sync_ctx *x, const lock *l) {
    char hex[KEY_HEX];
    key_to_hex(l->hd, hex);
    return sigil_sync_state_put(&x->state, LOCK_STATE, x->game, l->known ? hex : NULL);
}

/* ---- collect ------------------------------------------------------------------- */

/* Where the game's files are: on the drive image, or in the folder that stands for one. */
typedef struct {
    char               id[XBOX_ID_MAX];
    drive              v;        /* a drive row's; v.fs is NULL when the save root holds none */
    sigil_profile_root folder;   /* any other row's */
    console            c;
} source;

static int source_open(const sigil_sync_ctx *x, const sigil_layout *layout, source *s, sigil_sync_result *r) {
    memset(s, 0, sizeof(*s));
    int rc = game_id(x, s->id);
    if (rc == SIGIL_OK) {
        rc = layout->xbox->drive ? drive_open(x, &s->v, r)
                                 : sigil_profile_root_open(&x->req->save, layout->profiles, &s->folder, r->problem);
    }
    if (rc == SIGIL_OK) rc = console_of(x, layout->xbox, layout->xbox->drive ? NULL : &s->folder, &s->c, r);
    if (rc != SIGIL_OK) drive_close(&s->v);
    return rc;
}

/* The game's files as the emulator has them; none when there is no drive. */
static int source_files(const sigil_sync_ctx *x, const source *s, file_list *out, sigil_sync_result *r) {
    memset(out, 0, sizeof(*out));
    if (!s->c.row->drive) return folder_files(x->req, &s->folder, out, NULL);
    int rc = s->v.fs ? game_files(s->v.fs, s->id, out) : SIGIL_OK;
    if (rc == SIGIL_ERR_DAMAGED) snprintf(r->problem, sizeof(r->problem), "%s", s->v.path);
    return rc;
}

int sigil_sync_collect_xbox(sigil_sync_ctx *x, const sigil_layout *layout, sigil_sync_result *r) {
    source s;
    file_list files;
    lock was, made;
    int rc = source_open(x, layout, &s, r);
    if (rc != SIGIL_OK) return rc;
    rc = source_files(x, &s, &files, r);
    drive_close(&s.v);
    lock_of_state(x, &was);
    if (rc == SIGIL_OK) rc = to_unit(x, &s.c, &files, &was, &made, r);
    if (rc == SIGIL_OK && files.count) {
        rc = sigil_zip_store(files.items, files.count, &r->data, &r->len);
        if (rc == SIGIL_OK) rc = sigil_zip_set_stamps(r->data, r->len, files.stamps, files.count);
        if (rc == SIGIL_OK && made.known) {
            char comment[sizeof(LOCK_COMMENT) + KEY_HEX] = LOCK_COMMENT;
            key_to_hex(made.hd, comment + strlen(LOCK_COMMENT));
            rc = sigil_zip_set_comment(&r->data, &r->len, comment);
        }
        if (rc == SIGIL_OK) rc = files_identity(&files, r->identity_hash);
        if (rc == SIGIL_OK) rc = sigil_sync_members_hash(files.items, files.count, r->content_hash);
        artifact_of(x, r);
    }
    files_free(&files);
    return rc;
}

/* ---- restore ------------------------------------------------------------------- */

/* The first `n` characters of `a` and `b` are the same, compared without case as FATX compares names. */
static bool same_start(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y || !x) return false;
    }
    return true;
}

/* The start of the path segment after `segment` when `name` begins with it; else NULL. */
static const char *after_segment(const char *name, const char *segment) {
    size_t n = strlen(segment);
    return same_start(name, segment, n) && name[n] == '/' ? name + n + 1 : NULL;
}

/* Every path segment of `rest` can be a FATX name, and it names a file. */
static bool path_ok(const char *rest) {
    char segment[SIGIL_SAVE_ENTRY_MAX];
    unsigned depth = 0;
    for (const char *s = rest;; depth++) {
        size_t n = strcspn(s, "/");
        memcpy(segment, s, n);
        segment[n] = '\0';
        if (!sigil_fatx_name_ok(segment) || depth > XBOX_MAX_DEPTH) return false;
        if (!s[n]) return true;
        s += n + 1;
    }
}

/* One of two names is the other, or a folder the other lies in, compared without case. */
static bool same_place(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    const char *shorter = na <= nb ? a : b, *longer = na <= nb ? b : a;
    size_t n = na <= nb ? na : nb;
    return same_start(shorter, longer, n) && (longer[n] == '\0' || longer[n] == '/');
}

/* The unit's files that are the game's, under the names collect gives them.
 * Files of another game are left out. A member FATX can't name is
 * SIGIL_ERR_NO_TARGET, naming it; two members for one place are
 * SIGIL_ERR_UNSUPPORTED_FORMAT. */
static int read_unit(const uint8_t *unit, size_t len, const char *id, file_list *out, sigil_sync_result *r) {
    memset(out, 0, sizeof(*out));
    sigil_zip_member *members = NULL;
    sigil_zip_stamp *stamps = NULL;
    size_t count = 0, stamp_count = 0;
    int rc = sigil_zip_read_mem(unit, len, XBOX_MAX_MEMBER, &members, &count);
    if (rc == SIGIL_OK) rc = sigil_zip_get_stamps(unit, len, &stamps, &stamp_count);
    if (rc == SIGIL_OK && stamp_count != count) rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
    for (size_t i = 0; rc == SIGIL_OK && i < count; i++) {
        sigil_zip_member *m = &members[i];
        char path[sizeof(m->name)];
        snprintf(path, sizeof(path), "%s", m->name);
        for (char *c = path; *c; c++) {
            if (*c == '\\') *c = '/';
        }
        for (size_t f = 0; rc == SIGIL_OK && f < FOLDER_COUNT; f++) {
            const char *in_folder = after_segment(path, FOLDERS[f]);
            const char *rest = in_folder ? after_segment(in_folder, id) : NULL;
            if (!rest) continue;
            char name[SIGIL_SAVE_ENTRY_MAX];
            if (!path_ok(rest) || snprintf(name, sizeof(name), "%s/%s/%s", FOLDERS[f], id, rest) >= (int)sizeof(name)) {
                snprintf(r->problem, sizeof(r->problem), "%s", m->name);
                rc = SIGIL_ERR_NO_TARGET;
                break;
            }
            for (size_t k = 0; k < out->count; k++) {
                if (same_place(out->items[k].name, name)) rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
            }
            if (rc != SIGIL_OK) break;
            rc = files_add(out, name, m->data, m->len, stamps[i]);
            m->data = NULL;
            break;
        }
    }
    if (rc == SIGIL_OK && !out->count) rc = SIGIL_ERR_NOT_FOUND;
    free(stamps);
    if (members) sigil_zip_members_free(members, count);
    if (rc == SIGIL_OK) rc = files_sort(out);
    if (rc != SIGIL_OK) files_free(out);
    return rc;
}

/* The newest stamp among the files under folder `prefix`: the stamp the folder gets. */
static sigil_zip_stamp newest_under(const file_list *in, const char *prefix) {
    sigil_zip_stamp best = { 0, 0 };
    size_t n = strlen(prefix);
    for (size_t i = 0; i < in->count; i++) {
        sigil_zip_stamp s = in->stamps[i];
        if (strncmp(in->items[i].name, prefix, n) != 0) continue;
        if (s.date > best.date || (s.date == best.date && s.time > best.time)) best = s;
    }
    return fatx_stamp(best);
}

typedef struct {
    char     path[SIGIL_SAVE_ENTRY_MAX];   /* as a unit names it, ending in '/' */
    uint32_t cluster;
} made_dir;

typedef struct {
    sigil_fatx *fs;
    made_dir   *dirs;
    size_t      count;
    size_t      cap;
} placer;

/* The cluster of folder `path`, which ends in '/': made when it isn't there
 * yet, in its parent, which is. A folder spelled two ways in one unit is
 * SIGIL_ERR_UNSUPPORTED_FORMAT, since the drive holds it once. */
static int place_dir(placer *p, const file_list *in, const char *path, uint32_t *cluster) {
    for (size_t i = 0; i < p->count; i++) {
        if (strcasecmp(p->dirs[i].path, path) != 0) continue;
        if (strcmp(p->dirs[i].path, path) != 0) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        *cluster = p->dirs[i].cluster;
        return SIGIL_OK;
    }
    char parent[SIGIL_SAVE_ENTRY_MAX], name[SIGIL_SAVE_ENTRY_MAX];
    size_t n = strlen(path) - 1;
    size_t cut = n;
    while (cut > 0 && path[cut - 1] != '/') cut--;
    memcpy(parent, path, cut);
    parent[cut] = '\0';
    memcpy(name, path + cut, n - cut);
    name[n - cut] = '\0';
    uint32_t in_dir = sigil_fatx_root(p->fs);
    int rc = cut ? place_dir(p, in, parent, &in_dir) : SIGIL_OK;
    if (rc != SIGIL_OK) return rc;
    sigil_fatx_entry there;
    bool found = false;
    rc = find_dir(p->fs, in_dir, name, &there, &found);
    if (rc != SIGIL_OK) return rc;
    if (found) {
        *cluster = there.first;
    } else {
        sigil_zip_stamp s = newest_under(in, path);
        rc = sigil_fatx_mkdir(p->fs, in_dir, name, s.time, s.date, cluster);
        if (rc != SIGIL_OK) return rc;
    }
    if (p->count == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 16;
        made_dir *grown = (made_dir *)realloc(p->dirs, cap * sizeof(*grown));
        if (!grown) return SIGIL_ERR_OOM;
        p->dirs = grown;
        p->cap = cap;
    }
    snprintf(p->dirs[p->count].path, sizeof(p->dirs[p->count].path), "%s", path);
    p->dirs[p->count].cluster = *cluster;
    p->count++;
    return SIGIL_OK;
}

/* Stages the game's two folders as the unit has them: what the drive holds
 * of them is taken out, then each file of the unit is written, its folders
 * made as they come, and the flush puts the new folders where the old ones
 * were and frees the old ones (fatx.h has the order). Nothing else on the
 * drive is touched. SIGIL_ERR_NO_SPACE, naming the file that didn't fit and
 * the clusters it lacked, when E: is too full: written in parts, the unit's
 * files need room beside the ones they replace. */
static int stage_game(sigil_fatx *fs, const char *id, const file_list *in, sigil_sync_result *r) {
    int rc = SIGIL_OK;
    for (size_t f = 0; rc == SIGIL_OK && f < FOLDER_COUNT; f++) {
        /* A drive some tool wrote can hold the folder twice, in two spellings: both go. */
        for (unsigned pass = 0; rc == SIGIL_OK && pass < 16; pass++) {
            sigil_fatx_entry dir;
            bool found = false;
            rc = game_dir(fs, FOLDERS[f], id, &dir, &found);
            if (rc != SIGIL_OK || !found) break;
            rc = sigil_fatx_remove(fs, &dir);
        }
    }
    placer p = { fs, NULL, 0, 0 };
    uint32_t cluster_size = sigil_fatx_cluster_size(fs);
    for (size_t i = 0; rc == SIGIL_OK && i < in->count; i++) {
        const sigil_zip_member *m = &in->items[i];
        char folder[SIGIL_SAVE_ENTRY_MAX];
        const char *base = strrchr(m->name, '/') + 1;
        memcpy(folder, m->name, (size_t)(base - m->name));
        folder[base - m->name] = '\0';
        uint32_t dir = 0;
        uint32_t free_before = sigil_fatx_free_clusters(fs);
        rc = place_dir(&p, in, folder, &dir);
        sigil_zip_stamp s = fatx_stamp(in->stamps[i]);
        if (rc == SIGIL_OK) rc = sigil_fatx_put(fs, dir, base, m->data, m->len, s.time, s.date);
        if (rc == SIGIL_ERR_NO_SPACE) {
            uint64_t need = (m->len + cluster_size - 1) / cluster_size;
            snprintf(r->problem, sizeof(r->problem), "%s", m->name);
            r->blocks_short = need > free_before ? (uint32_t)(need - free_before) : 0;
        }
    }
    free(p.dirs);
    if (rc == SIGIL_OK) rc = sigil_fatx_flush(fs);
    return rc;
}

/* The file at `path` holds exactly `data`, read through a fresh open. */
static bool file_holds(const sigil_sync_request *req, const char *path, const uint8_t *data, size_t len) {
    sigil_io *io = req->save.open(req->save.open_ctx, path);
    if (!io) return false;
    uint8_t *chunk = (uint8_t *)malloc(COMPARE_CHUNK);
    bool same = chunk && io->size && io->size(io->ctx) == (int64_t)len;
    for (size_t at = 0; same && at < len;) {
        size_t n = len - at < COMPARE_CHUNK ? len - at : COMPARE_CHUNK, got = 0;
        same = sigil_io_read_upto(io, at, chunk, n, &got) == SIGIL_OK && got == n && memcmp(chunk, data + at, n) == 0;
        at += n;
    }
    free(chunk);
    sigil_io_close(io);
    return same;
}

/* The drive at `path`, opened afresh, holds the game's saves with identity `identity`. */
static int verify_drive(const sigil_sync_request *req, const char *path, const char *id, const char *identity) {
    drive v;
    file_list files;
    char found[33];
    int rc = drive_open_path(req, path, &v, NULL);
    if (rc == SIGIL_OK) rc = game_files(v.fs, id, &files);
    if (rc == SIGIL_OK) {
        rc = files_identity(&files, found);
        files_free(&files);
    }
    drive_close(&v);
    return rc == SIGIL_OK && strcmp(found, identity) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
}

typedef struct {
    const sigil_sync_request *req;
    const char               *path;
    sigil_io                 *io;      /* the written file, when reading it back */
    uint8_t                  *chunk;
} part_writer;

static int write_part(void *ctx, uint64_t off, const uint8_t *data, size_t len) {
    part_writer *w = (part_writer *)ctx;
    return w->req->write_at(w->req->write_ctx, w->path, off, data, len) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
}

static int check_part(void *ctx, uint64_t off, const uint8_t *data, size_t len) {
    part_writer *w = (part_writer *)ctx;
    size_t got = 0;
    bool same = sigil_io_read_upto(w->io, off, w->chunk, len, &got) == SIGIL_OK && got == len &&
                memcmp(w->chunk, data, len) == 0;
    return same ? SIGIL_OK : SIGIL_ERR_IO;
}

/* Writes the parts of the drive the staged changes touch, then reads each
 * back through a fresh open. */
static int write_parts(const sigil_sync_ctx *x, drive *v) {
    part_writer w = { x->req, v->path, NULL, NULL };
    int rc = sigil_disk_runs(v->disk, true, write_part, &w);
    if (rc != SIGIL_OK) return SIGIL_ERR_IO;
    w.io = x->req->save.open(x->req->save.open_ctx, v->path);
    w.chunk = (uint8_t *)malloc(COMPARE_CHUNK);
    rc = w.io && w.chunk ? sigil_disk_runs(v->disk, false, check_part, &w) : SIGIL_ERR_IO;
    free(w.chunk);
    if (w.io) sigil_io_close(w.io);
    return rc == SIGIL_OK ? SIGIL_OK : SIGIL_ERR_IO;
}

/* Writes the drive with its staged changes through the request, then reads
 * it back: what was written, and the game's saves on it. A request that can
 * write part of a file gets only the parts that changed; any other gets the
 * whole file. The drive's stream is closed first, since a client may replace
 * or reopen the file it had open. */
static int write_drive(const sigil_sync_ctx *x, drive *v, const char *id, const char *identity) {
    int rc = sigil_sync_path_inside(v->path) ? SIGIL_OK : SIGIL_ERR_IO;
    if (rc == SIGIL_OK && x->req->write_at) {
        sigil_fatx_close(v->fs);
        v->fs = NULL;
        sigil_disk_detach(v->disk);
        sigil_io_close(v->io);
        v->io = NULL;
        rc = write_parts(x, v);
        drive_close(v);
    } else if (rc == SIGIL_OK) {
        uint8_t *file = NULL;
        size_t len = 0;
        rc = sigil_disk_file(v->disk, &file, &len);
        drive_close(v);
        if (rc == SIGIL_OK && (x->req->write(x->req->write_ctx, v->path, file, len) != 0 ||
                               !file_holds(x->req, v->path, file, len))) {
            rc = SIGIL_ERR_IO;
        }
        free(file);
    }
    if (rc == SIGIL_OK) rc = verify_drive(x->req, v->path, id, identity);
    return rc;
}

/* Puts the game's files, signed for the drive's console, on the drive and writes it back. */
static int restore_drive(const sigil_sync_ctx *x, source *s, const file_list *files, sigil_sync_result *r) {
    char identity[33], found[33];
    file_list staged;
    int rc = files_identity(files, identity);
    if (rc != SIGIL_OK) return rc;
    /* Written back whole, in one write no stop shows half done, the new
     * saves may take the old ones' clusters; written in parts, they may not. */
    if (!x->req->write_at) sigil_fatx_free_at_once(s->v.fs);
    rc = stage_game(s->v.fs, s->id, files, r);
    if (rc == SIGIL_ERR_DAMAGED) snprintf(r->problem, sizeof(r->problem), "%s", s->v.path);
    /* What is staged must read back as the files before any of it is written. */
    if (rc == SIGIL_OK) rc = game_files(s->v.fs, s->id, &staged);
    if (rc == SIGIL_OK) {
        rc = files_identity(&staged, found);
        files_free(&staged);
        if (rc == SIGIL_OK && strcmp(found, identity) != 0) rc = SIGIL_ERR_IO;
    }
    return rc == SIGIL_OK ? write_drive(x, &s->v, s->id, identity) : rc;
}

/* Writes the game's files, signed for the emulator, under the save root, and
 * then removes the ones there the unit doesn't have. */
static int restore_folder(const sigil_sync_ctx *x, const source *s, const file_list *files, sigil_sync_result *r) {
    sigil_profile_file *there = NULL, *to = (sigil_profile_file *)calloc(files->count, sizeof(*to));
    size_t there_count = 0;
    int rc = to ? sigil_profile_files(&s->folder, "", &there, &there_count) : SIGIL_ERR_OOM;
    for (size_t i = 0; rc == SIGIL_OK && i < files->count; i++) {
        bool skip = false;
        rc = sigil_profile_place(&s->folder, files->items[i].name, &to[i], &skip);
        if (rc == SIGIL_ERR_NO_TARGET) snprintf(r->problem, sizeof(r->problem), "%s", files->items[i].name);
    }
    for (int writing = 0; writing < 2; writing++) {
        for (size_t i = 0; rc == SIGIL_OK && writing && i < files->count; i++) {
            const sigil_zip_member *m = &files->items[i];
            if (!sigil_sync_listed(x->req, to[i].path) || !sigil_sync_file_holds(x->req, to[i].path, m->data, m->len)) {
                rc = sigil_sync_put(x->req, to[i].path, m->data, m->len);
            }
        }
        for (size_t i = 0; rc == SIGIL_OK && i < there_count; i++) {
            bool kept = false;
            for (size_t k = 0; k < files->count && !kept; k++) kept = strcmp(to[k].path, there[i].path) == 0;
            if (kept) continue;
            if (writing) rc = sigil_sync_drop(x->req, there[i].path);
            else if (!x->req->remove) rc = SIGIL_ERR_INVALID_ARG;
        }
    }
    free(there);
    free(to);
    return rc;
}

int sigil_sync_restore_xbox(sigil_sync_ctx *x, const sigil_layout *layout, const uint8_t *unit, size_t len,
                            sigil_sync_result *r, char local_identity[33]) {
    source s;
    file_list incoming, local;
    lock was, made, unused;
    int rc = source_open(x, layout, &s, r);
    if (rc == SIGIL_OK && layout->xbox->drive && !s.v.fs) {
        /* sigil makes no drive: the console's own files and its other
         * partitions are the user's. Said before the unit is read, so a
         * restore into an empty root always names the drive it needs. */
        snprintf(r->problem, sizeof(r->problem), "%s", s.v.path);
        rc = SIGIL_ERR_NO_TARGET;
    }
    if (rc != SIGIL_OK) return rc;
    rc = read_unit(unit, len, s.id, &incoming, r);
    if (rc != SIGIL_OK) {
        drive_close(&s.v);
        return rc;
    }
    rc = files_identity(&incoming, r->identity_hash);
    r->shape = SIGIL_SAVE_SHAPE_FOLDER;
    lock_of_unit(unit, len, &made);
    lock_of_state(x, &was);

    /* The saves there, as collect gave them last, for the conflict rule, and
     * as it would once they are locked as this unit is. */
    char last_identity[33] = "";
    bool same = false;
    if (rc == SIGIL_OK) rc = source_files(x, &s, &local, r);
    if (rc == SIGIL_OK) {
        rc = to_unit(x, &s.c, &local, &was, &unused, NULL);
        if (rc == SIGIL_OK) rc = files_identity(&local, last_identity);
        files_free(&local);
    }
    if (rc == SIGIL_OK) rc = source_files(x, &s, &local, r);
    if (rc == SIGIL_OK) {
        rc = to_unit(x, &s.c, &local, &made, &unused, NULL);
        if (rc == SIGIL_OK) rc = files_identity(&local, local_identity);
        files_free(&local);
    }
    if (rc == SIGIL_OK) same = strcmp(local_identity, r->identity_hash) == 0;
    bool unmoved = false;
    if (rc == SIGIL_OK && !same &&
        sigil_sync_blocks_restore(x, last_identity, r->identity_hash, sigil_sync_state_get(&x->state, "synced", x->game),
                                  &unmoved)) {
        r->conflict = 1;
        rc = SIGIL_ERR_CONFLICT;
    }
    if (rc == SIGIL_OK) rc = from_unit(x, &s.c, &incoming, &made, r);
    if (rc == SIGIL_OK && !same) {
        rc = layout->xbox->drive ? restore_drive(x, &s, &incoming, r) : restore_folder(x, &s, &incoming, r);
    }
    if (rc == SIGIL_OK) rc = lock_to_state(x, &made);
    drive_close(&s.v);
    files_free(&incoming);
    return rc;
}
