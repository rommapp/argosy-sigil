// SPDX-License-Identifier: MPL-2.0
/* The streaming sync calls on a layout with profiles, with synthetic saves
 * under Strato's folders laid out as Eden keeps a large save (a folder of
 * multi-megabyte stage files beside small ones). sigil_collect_to writes the
 * unit through a sink in chunks and gives the bytes and hashes sigil_collect
 * gives; a hash-only collect gives the same hashes and state; and
 * sigil_restore_from restores a unit file through write_from, or through
 * write for an older request. Files past 4 GiB, files that read shorter or
 * longer than they say, and a sigil_zip_store past 4 GiB are refused. */
#include "mem_root.h"
#include "sigil_internal.h"
#include "sync_internal.h"
#include "test_fs.h"
#include <zlib.h>

#define SKY_SAVES   "switch/nand/user/save/0000000000000000/"
#define SKY_USER    "00000000000000000000000000000001"
#define ZERO_USER   "00000000000000000000000000000000"
#define TITLE       "0100ABCD12345000"
#define GAME_DIR    SKY_SAVES SKY_USER "/" TITLE "/"
#define DEVICE_DIR  SKY_SAVES ZERO_USER "/" TITLE "/"
#define BIG         (5u * 1024u * 1024u)
#define BIG_FILES   3
#define FILES       (BIG_FILES + 3)
#define CHUNK_MAX   (2u * 1024u * 1024u)
#define WRITE_STEP  (256u * 1024u)

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

static void expect_rc(const char *where, int got, int want) {
    if (got == want) return;
    char what[64];
    snprintf(what, sizeof(what), "rc %d, want %d", got, want);
    fail(where, what);
}

typedef struct {
    sigil_sync_request req;
    sigil_result       result;
    mem_root          *root;
} game;

static void make_game(game *g, mem_root *root) {
    memset(g, 0, sizeof(*g));
    g->root = root;
    g->result.struct_version = SIGIL_RESULT_V4;
    g->result.platform = SIGIL_PLATFORM_SWITCH;
    snprintf(g->result.title_id, sizeof(g->result.title_id), "%s", TITLE);
    snprintf(g->result.save_id, sizeof(g->result.save_id), "%s", TITLE);
    g->req.struct_version = SIGIL_SYNC_REQUEST_V1;
    g->req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    g->req.save.layout = "strato";
    g->req.save.platform = "switch";
    g->req.save.content_path = "game.nsp";
    g->req.save.result = &g->result;
    g->req.save.listing = root->listing;
    g->req.save.open = root_open;
    g->req.save.open_ctx = root;
    g->req.write = root_write;
    g->req.remove = root_remove;
    g->req.write_ctx = root;
}

static void list(game *g) {
    g->req.save.listing_count = g->root->count;
}

/* `len` bytes no two seeds share, the same each run. */
static uint8_t *pattern(size_t len, uint32_t seed) {
    uint8_t *p = (uint8_t *)malloc(len);
    for (size_t i = 0; p && i < len; i++) {
        seed = seed * 1103515245u + 12345u;
        p[i] = (uint8_t)(seed >> 16);
    }
    return p;
}

static void put_text(mem_root *root, const char *path, const char *text) {
    root_put(root, path, (const uint8_t *)text, strlen(text));
}

/* Three 5 MiB stage files and two small files in the account save, and a
 * device save. */
static void big_root(mem_root *root) {
    for (int i = 0; i < BIG_FILES; i++) {
        char path[SIGIL_SAVE_PATH_MAX];
        snprintf(path, sizeof(path), GAME_DIR "NX6400000-GAME/STGDAT0%d.BIN", i + 1);
        uint8_t *data = pattern(BIG, (uint32_t)i + 1);
        root_put(root, path, data, BIG);
        free(data);
    }
    put_text(root, GAME_DIR "NX6400000-GAME/CMNDAT.BIN", "common data");
    put_text(root, GAME_DIR "NX6400000-SYSTEM/SYDAT.BIN", "system data");
    put_text(root, DEVICE_DIR "shared.bin", "device save");
}

/* ---- a stream that notes the largest read sigil asks for ---------------------- */

static size_t g_largest_read = 0;

static int watched_read(void *ctx, uint64_t off, void *buf, size_t len) {
    sigil_io *inner = (sigil_io *)ctx;
    if (len > g_largest_read) g_largest_read = len;
    return inner->read(inner->ctx, off, buf, len);
}

static int64_t watched_size(void *ctx) {
    sigil_io *inner = (sigil_io *)ctx;
    return inner->size(inner->ctx);
}

static void watched_close(void *ctx) {
    sigil_io_close((sigil_io *)ctx);
}

static sigil_io *watched_open(void *ctx, const char *path) {
    sigil_io *inner = root_open(ctx, path);
    if (!inner) return NULL;
    sigil_io *io = (sigil_io *)malloc(sizeof(*io));
    io->read = watched_read;
    io->size = watched_size;
    io->close = watched_close;
    io->ctx = inner;
    return io;
}

/* ---- a sink that keeps the unit and notes the largest write -------------------- */

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
    size_t   largest;
} test_sink;

static int sink_write(void *ctx, uint64_t offset, const void *data, size_t len) {
    test_sink *s = (test_sink *)ctx;
    if (len > s->largest) s->largest = len;
    size_t end = (size_t)offset + len;
    if (end > s->cap) {
        size_t cap = end * 2;
        uint8_t *grown = (uint8_t *)realloc(s->data, cap);
        if (!grown) return -1;
        memset(grown + s->cap, 0, cap - s->cap);
        s->data = grown;
        s->cap = cap;
    }
    memcpy(s->data + offset, data, len);
    if (end > s->len) s->len = end;
    return 0;
}

static sigil_unit_sink sink_of(test_sink *s) {
    sigil_unit_sink sink = { SIGIL_UNIT_SINK_V1, sink_write, s };
    return sink;
}

/* The CRC of `comp` deflated bytes at `in` once inflated, or -1 when they
 * don't inflate to exactly `size` bytes. */
static int64_t inflated_crc(const uint8_t *in, uint32_t comp, uint32_t size) {
    uint8_t *out = (uint8_t *)malloc(size ? size : 1);
    if (!out) return -1;
    z_stream z;
    memset(&z, 0, sizeof(z));
    int64_t crc = -1;
    if (inflateInit2(&z, -MAX_WBITS) == Z_OK) {
        z.next_in = (Bytef *)in;
        z.avail_in = comp;
        z.next_out = out;
        z.avail_out = size;
        if (inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == size && z.avail_in == 0) {
            crc = (int64_t)(uint32_t)crc32(0L, out, (uInt)size);
        }
        inflateEnd(&z);
    }
    free(out);
    return crc;
}

/* Walks the local headers front to back, as a reader that never looks at the
 * central directory does (Apache Commons Compress's ZipArchiveInputStream):
 * each file is deflated, states its CRC and sizes up front with no data
 * descriptor, and inflates to bytes its CRC matches. The count of files, or -1. */
static int walk_local_headers(const uint8_t *zip, size_t len) {
    size_t at = 0;
    int files = 0;
    while (at + 4 <= len && sigil_read_le32(zip + at) == 0x04034b50u) {
        if (at + 30 > len) return -1;
        uint16_t flags = sigil_read_le16(zip + at + 6), method = sigil_read_le16(zip + at + 8);
        uint32_t crc = sigil_read_le32(zip + at + 14), comp = sigil_read_le32(zip + at + 18);
        uint32_t size = sigil_read_le32(zip + at + 22);
        size_t data = at + 30 + sigil_read_le16(zip + at + 26) + sigil_read_le16(zip + at + 28);
        if ((flags & 0x8) || method != 8 || data > len || comp > len - data) return -1;
        if (inflated_crc(zip + data, comp, size) != (int64_t)crc) return -1;
        at = data + comp;
        files++;
    }
    return at + 4 <= len && sigil_read_le32(zip + at) == 0x02014b50u ? files : -1;
}

/* ---- collect ----------------------------------------------------------------- */

static void check_collect_to(sigil_sync_result **unit) {
    mem_root root = {0};
    big_root(&root);
    game g;
    make_game(&g, &root);
    list(&g);
    sigil_sync_result *whole = NULL;
    expect_rc("collect", sigil_collect(&g.req, &whole), SIGIL_OK);
    if (!whole || !whole->data || whole->len < BIG_FILES * BIG) fail("collect", "unit misses the stage files");
    if (whole && whole->unit_size != whole->len) fail("collect", "unit_size is not len");
    if (whole && whole->struct_version < SIGIL_SYNC_RESULT_V3) fail("collect", "result older than V3");

    g.req.save.open = watched_open;
    g_largest_read = 0;
    test_sink s = {0};
    sigil_unit_sink sink = sink_of(&s);
    sigil_sync_result *streamed = NULL;
    expect_rc("collect_to", sigil_collect_to(&g.req, &sink, &streamed), SIGIL_OK);
    if (!streamed || streamed->data || streamed->len) fail("collect_to", "the unit came back in the result");
    if (!whole || !streamed || s.len != whole->len || memcmp(s.data, whole->data, s.len) != 0) {
        fail("collect_to", "the sink's unit differs from sigil_collect's");
    }
    if (whole && streamed && (strcmp(streamed->content_hash, whole->content_hash) != 0 ||
                              strcmp(streamed->identity_hash, whole->identity_hash) != 0)) {
        fail("collect_to", "hashes differ from sigil_collect's");
    }
    if (streamed && streamed->unit_size != s.len) fail("collect_to", "unit_size is not what the sink got");
    if (s.largest > CHUNK_MAX) fail("collect_to", "wrote more than 2 MiB at once");
    if (g_largest_read > CHUNK_MAX) fail("collect_to", "asked a file for more than 2 MiB at once");
    if (walk_local_headers(s.data, s.len) != FILES) fail("collect_to", "a streaming reader can't walk the unit");

    sigil_sync_result *hashed = NULL;
    expect_rc("hash-only collect", sigil_collect_to(&g.req, NULL, &hashed), SIGIL_OK);
    if (!hashed || hashed->data || hashed->len) fail("hash-only collect", "the unit came back in the result");
    if (whole && hashed &&
        (strcmp(hashed->content_hash, whole->content_hash) != 0 ||
         strcmp(hashed->identity_hash, whole->identity_hash) != 0 || hashed->changed != whole->changed ||
         hashed->shape != whole->shape || strcmp(hashed->artifact, whole->artifact) != 0 ||
         strcmp(hashed->profile, whole->profile) != 0)) {
        fail("hash-only collect", "differs from sigil_collect");
    }
    if (hashed && hashed->unit_size < (uint64_t)BIG_FILES * BIG) {
        fail("hash-only collect", "unit_size is not the length of the files stored");
    }
    if (whole && hashed &&
        (hashed->state_len != whole->state_len || memcmp(hashed->state, whole->state, whole->state_len) != 0)) {
        fail("hash-only collect", "state differs from sigil_collect's");
    }

    sigil_unit_sink stale = { SIGIL_UNIT_SINK_V1 + 1, sink_write, &s };
    sigil_sync_result *r = NULL;
    expect_rc("sink of another version", sigil_collect_to(&g.req, &stale, &r), SIGIL_ERR_INVALID_ARG);
    sigil_sync_result_free(r);

    sigil_sync_result_free(hashed);
    sigil_sync_result_free(streamed);
    free(s.data);
    *unit = whole;
    root_free(&root);
}

/* ---- streams that lie about their size ---------------------------------------- */

typedef struct {
    int64_t  stated;   /* what size() says */
    uint64_t real;     /* the bytes read() gives */
    uint64_t served;   /* the bytes read() gave */
} fake_file;

static fake_file g_fake;

static int fake_read(void *ctx, uint64_t off, void *buf, size_t len) {
    fake_file *f = (fake_file *)ctx;
    if (off >= f->real) return 0;
    uint64_t left = f->real - off;
    size_t n = len < left ? len : (size_t)left;
    if (n > CHUNK_MAX) n = CHUNK_MAX;
    memset(buf, 0x5A, n);
    f->served += n;
    return (int)n;
}

static int64_t fake_size(void *ctx) {
    return ((fake_file *)ctx)->stated;
}

static sigil_io *fake_open(void *ctx, const char *path) {
    if (strcmp(path, GAME_DIR "NX6400000-GAME/AUTOSTGDAT.BIN") != 0) return root_open(ctx, path);
    sigil_io *io = (sigil_io *)malloc(sizeof(*io));
    io->read = fake_read;
    io->size = fake_size;
    io->close = NULL;
    io->ctx = &g_fake;
    return io;
}

static int collect_fake(const char *where, int64_t stated, uint64_t real, int want) {
    mem_root root = {0};
    put_text(&root, GAME_DIR "NX6400000-GAME/CMNDAT.BIN", "common data");
    put_text(&root, GAME_DIR "NX6400000-GAME/AUTOSTGDAT.BIN", "listed; fake_open serves it");
    game g;
    make_game(&g, &root);
    g.req.save.open = fake_open;
    list(&g);
    memset(&g_fake, 0, sizeof(g_fake));
    g_fake.stated = stated;
    g_fake.real = real;
    test_sink s = {0};
    sigil_unit_sink sink = sink_of(&s);
    sigil_sync_result *r = NULL;
    int rc = sigil_collect_to(&g.req, &sink, &r);
    expect_rc(where, rc, want);
    sigil_sync_result_free(r);
    free(s.data);
    root_free(&root);
    return rc;
}

static void check_limits(void) {
    collect_fake("5 GiB file", (int64_t)5 << 30, (uint64_t)5 << 30, SIGIL_ERR_UNSUPPORTED_FORMAT);
    if (g_fake.served > 64) fail("5 GiB file", "read the file before refusing it");
    collect_fake("short read", 100, 50, SIGIL_ERR_IO);
    collect_fake("long read", 10, 20, SIGIL_ERR_IO);
    collect_fake("size as stated", 100, 100, SIGIL_OK);

    static uint8_t tiny[16];
    sigil_zip_member members[2];
    memset(members, 0, sizeof(members));
    snprintf(members[0].name, sizeof(members[0].name), "a.bin");
    snprintf(members[1].name, sizeof(members[1].name), "b.bin");
    members[0].data = members[1].data = tiny;
    members[0].len = members[1].len = (size_t)0xC0000000u;
    uint8_t *zip = NULL;
    size_t len = 0;
    expect_rc("zip_store past 4 GiB", sigil_zip_store(members, 2, &zip, &len), SIGIL_ERR_UNSUPPORTED_FORMAT);
    if (zip) fail("zip_store past 4 GiB", "returned a zip");
    free(zip);
}

/* ---- restore ----------------------------------------------------------------- */

static int g_stream_writes = 0;
static int g_flip_write = 0;

/* write_from as the bindings give it: the stream read in steps into the file. */
static int stream_write(void *ctx, const char *path, const sigil_io *src) {
    mem_root *r = (mem_root *)ctx;
    g_stream_writes++;
    uint8_t *buf = NULL;
    size_t len = 0, cap = 0;
    for (;;) {
        if (len + WRITE_STEP > cap) {
            cap = (len + WRITE_STEP) * 2;
            uint8_t *grown = (uint8_t *)realloc(buf, cap);
            if (!grown) {
                free(buf);
                return -1;
            }
            buf = grown;
        }
        int n = src->read(src->ctx, len, buf + len, WRITE_STEP);
        if (n < 0) {
            free(buf);
            return -1;
        }
        if (n == 0) break;
        len += (size_t)n;
    }
    if (g_stream_writes == g_flip_write && len) buf[len / 2] ^= 0xFF;
    root_put(r, path, buf, len);
    free(buf);
    return 0;
}

static int write_file(const char *path, const uint8_t *a, size_t a_len, const uint8_t *b, size_t b_len) {
    FILE *fp = test_fopen(path, "wb");
    if (!fp) return -1;
    bool ok = fwrite(a, 1, a_len, fp) == a_len && (!b_len || fwrite(b, 1, b_len, fp) == b_len);
    return fclose(fp) == 0 && ok ? 0 : -1;
}

static bool same_files(mem_root *a, mem_root *b) {
    if (a->count != b->count) return false;
    for (size_t i = 0; i < a->count; i++) {
        mem_file *x = &a->files[i], *y = root_find(b, x->path);
        if (!y || x->len != y->len || memcmp(x->data, y->data, x->len) != 0) return false;
    }
    return true;
}

static int restore_file(mem_root *target, uint32_t version, const char *path, sigil_sync_result **out) {
    game g;
    make_game(&g, target);
    g.req.struct_version = version;
    g.req.write_from = stream_write;
    list(&g);
    sigil_io *io = sigil_io_open_file(path);
    if (!io) return SIGIL_ERR_IO;
    *out = NULL;
    int rc = sigil_restore_from(&g.req, io, out);
    sigil_io_close(io);
    return rc;
}

static void check_restore_from(const sigil_sync_result *unit, const char *dir) {
    mem_root source = {0};
    big_root(&source);
    char path[1024];
    snprintf(path, sizeof(path), "%s/unit.zip", dir);
    if (write_file(path, unit->data, unit->len, NULL, 0) != 0) {
        fail("restore_from", "could not write the unit file");
        root_free(&source);
        return;
    }

    mem_root fresh = {0};
    g_stream_writes = 0;
    sigil_sync_result *r = NULL;
    expect_rc("restore_from", restore_file(&fresh, SIGIL_SYNC_REQUEST_V3, path, &r), SIGIL_OK);
    if (g_stream_writes != FILES || fresh.writes != 0) fail("restore_from", "not every file went through write_from");
    if (!same_files(&source, &fresh)) fail("restore_from", "the files differ from the collected ones");
    if (!r || strcmp(r->identity_hash, unit->identity_hash) != 0 || strcmp(r->content_hash, unit->content_hash) != 0) {
        fail("restore_from", "hashes differ from the collect's");
    }
    if (r) {
        game g;
        make_game(&g, &fresh);
        g.req.state = r->state;
        g.req.state_len = r->state_len;
        list(&g);
        sigil_sync_result *back = NULL;
        expect_rc("restore_from collect", sigil_collect(&g.req, &back), SIGIL_OK);
        if (!back || back->changed) fail("restore_from collect", "the restored save reads back changed");
        sigil_sync_result_free(back);
    }
    sigil_sync_result_free(r);
    root_free(&fresh);

    mem_root older = {0};
    g_stream_writes = 0;
    r = NULL;
    expect_rc("V2 restore_from", restore_file(&older, SIGIL_SYNC_REQUEST_V2, path, &r), SIGIL_OK);
    if (g_stream_writes != 0) fail("V2 restore_from", "write_from read past a V2 request's end");
    if (older.writes != FILES || !same_files(&source, &older)) fail("V2 restore_from", "files not written through write");
    sigil_sync_result_free(r);
    root_free(&older);

    mem_root torn = {0};
    g_stream_writes = 0;
    g_flip_write = 2;
    r = NULL;
    expect_rc("restore_from read-back", restore_file(&torn, SIGIL_SYNC_REQUEST_V3, path, &r), SIGIL_ERR_IO);
    g_flip_write = 0;
    sigil_sync_result_free(r);
    root_free(&torn);

    static const uint8_t MARKER[] = { '{', '"', 'h', '"', ':', 't', 'r', 'u', 'e', '}', 10, 0, 0, 0,
                                      'A', 'R', 'G', 'O', 'S', 'Y', 0x01, 0x00 };
    snprintf(path, sizeof(path), "%s/marked.zip", dir);
    mem_root marked = {0};
    r = NULL;
    if (write_file(path, unit->data, unit->len, MARKER, sizeof(MARKER)) != 0) {
        fail("restore_from marked", "could not write the unit file");
    } else {
        expect_rc("restore_from marked", restore_file(&marked, SIGIL_SYNC_REQUEST_V3, path, &r), SIGIL_OK);
        if (!r || !r->hardcore_marker || !same_files(&source, &marked)) fail("restore_from marked", "marker");
    }
    sigil_sync_result_free(r);
    root_free(&marked);
    root_free(&source);
}

/* A zip of `count` files, each deflated, as a client may zip a save. */
static uint8_t *deflated_zip(const char *const *names, uint8_t *const *datas, const size_t *lens, size_t count,
                             size_t *out_len) {
    size_t cap = 1024;
    for (size_t i = 0; i < count; i++) cap += 2 * (compressBound((uLong)lens[i]) + 128 + strlen(names[i]));
    uint8_t *zip = (uint8_t *)calloc(1, cap);
    uint32_t offsets[8];
    uLong comps[8];
    size_t at = 0;
    for (size_t i = 0; zip && i < count; i++) {
        size_t name = strlen(names[i]);
        offsets[i] = (uint32_t)at;
        uint8_t *h = zip + at;
        sigil_write_le32(h, 0x04034b50u);
        sigil_write_le16(h + 4, 20);
        sigil_write_le16(h + 8, 8);
        sigil_write_le32(h + 14, (uint32_t)crc32(0L, datas[i], (uInt)lens[i]));
        sigil_write_le32(h + 22, (uint32_t)lens[i]);
        sigil_write_le16(h + 26, (uint16_t)name);
        memcpy(h + 30, names[i], name);
        z_stream z;
        memset(&z, 0, sizeof(z));
        deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
        z.next_in = datas[i];
        z.avail_in = (uInt)lens[i];
        z.next_out = h + 30 + name;
        z.avail_out = (uInt)(cap - at - 30 - name);
        deflate(&z, Z_FINISH);
        comps[i] = z.total_out;
        deflateEnd(&z);
        sigil_write_le32(h + 18, (uint32_t)comps[i]);
        at += 30 + name + comps[i];
    }
    size_t central = at;
    for (size_t i = 0; zip && i < count; i++) {
        size_t name = strlen(names[i]);
        uint8_t *c = zip + at;
        sigil_write_le32(c, 0x02014b50u);
        sigil_write_le16(c + 4, 20);
        sigil_write_le16(c + 6, 20);
        sigil_write_le16(c + 10, 8);
        sigil_write_le32(c + 16, (uint32_t)crc32(0L, datas[i], (uInt)lens[i]));
        sigil_write_le32(c + 20, (uint32_t)comps[i]);
        sigil_write_le32(c + 24, (uint32_t)lens[i]);
        sigil_write_le16(c + 28, (uint16_t)name);
        sigil_write_le32(c + 42, offsets[i]);
        memcpy(c + 46, names[i], name);
        at += 46 + name;
    }
    if (zip) {
        uint8_t *e = zip + at;
        sigil_write_le32(e, 0x06054b50u);
        sigil_write_le16(e + 8, (uint16_t)count);
        sigil_write_le16(e + 10, (uint16_t)count);
        sigil_write_le32(e + 12, (uint32_t)(at - central));
        sigil_write_le32(e + 16, (uint32_t)central);
        at += 22;
    }
    *out_len = at;
    return zip;
}

/* A deflated file comes back inflated as write_from reads it. */
static void check_deflated(const char *dir) {
    uint8_t *big = pattern(3u * 1024u * 1024u, 7);
    for (size_t i = 0; big && i < 3u * 1024u * 1024u; i += 2) big[i] = 0;
    uint8_t little[] = "small file";
    const char *const names[] = { TITLE "/NX6400000-GAME/STGDAT01.BIN", TITLE "/small.bin" };
    uint8_t *const datas[] = { big, little };
    const size_t lens[] = { 3u * 1024u * 1024u, sizeof(little) - 1 };
    size_t len = 0;
    uint8_t *zip = big ? deflated_zip(names, datas, lens, 2, &len) : NULL;
    char path[1024];
    snprintf(path, sizeof(path), "%s/deflated.zip", dir);
    if (!zip || write_file(path, zip, len, NULL, 0) != 0) {
        fail("deflated restore_from", "could not write the unit file");
    } else {
        mem_root fresh = {0};
        sigil_sync_result *r = NULL;
        expect_rc("deflated restore_from", restore_file(&fresh, SIGIL_SYNC_REQUEST_V3, path, &r), SIGIL_OK);
        mem_file *f = root_find(&fresh, GAME_DIR "NX6400000-GAME/STGDAT01.BIN");
        if (!f || f->len != lens[0] || memcmp(f->data, big, lens[0]) != 0) fail("deflated restore_from", "large file");
        sigil_sync_result_free(r);

        zip[30 + strlen(names[0]) + 100] ^= 0xFF;
        if (write_file(path, zip, len, NULL, 0) == 0) {
            mem_root bad = {0};
            r = NULL;
            expect_rc("deflated restore_from, damaged", restore_file(&bad, SIGIL_SYNC_REQUEST_V3, path, &r),
                      SIGIL_ERR_UNSUPPORTED_FORMAT);
            if (bad.count) fail("deflated restore_from, damaged", "wrote");
            sigil_sync_result_free(r);
            root_free(&bad);
        }
        root_free(&fresh);
    }
    free(zip);
    free(big);
}

/* A save that is mostly zeros, as Dragon Quest Builders 2's stage files are:
 * sigil's unit of it is a fraction of the files' size, RomM's hash over the
 * unit is the files' hash, and it restores to the same files. */
static void check_compressible(void) {
    const size_t big = 4u * 1024u * 1024u;
    uint8_t *zeros = (uint8_t *)calloc(1, big);
    mem_root root = {0};
    if (zeros) root_put(&root, GAME_DIR "NX6400000-GAME/STGDAT01.BIN", zeros, big);
    put_text(&root, GAME_DIR "NX6400000-GAME/CMNDAT.BIN", "common data");
    put_text(&root, GAME_DIR "NX6400000-SYSTEM/SYDAT.BIN", "system data");
    game g;
    make_game(&g, &root);
    list(&g);
    sigil_sync_result *r = NULL;
    expect_rc("compressible collect", sigil_collect(&g.req, &r), SIGIL_OK);
    if (!r || !r->data || r->len > big / 16) fail("compressible collect", "the unit isn't compressed");
    char romm[33] = "";
    if (!r || !r->data || sigil_content_hash_mem(r->data, r->len, romm) != SIGIL_OK ||
        strcmp(romm, r->content_hash) != 0) {
        fail("compressible collect", "RomM's hash over the unit isn't the files' hash");
    }
    if (r && r->data) {
        mem_root fresh = {0};
        game f;
        make_game(&f, &fresh);
        sigil_sync_result *w = NULL;
        expect_rc("compressible restore", sigil_restore(&f.req, r->data, r->len, &w), SIGIL_OK);
        mem_file *stage = root_find(&fresh, GAME_DIR "NX6400000-GAME/STGDAT01.BIN");
        if (!stage || !zeros || stage->len != big || memcmp(stage->data, zeros, big) != 0) {
            fail("compressible restore", "the stage file came back different");
        }
        sigil_sync_result_free(w);
        root_free(&fresh);
    }
    sigil_sync_result_free(r);
    root_free(&root);
    free(zeros);
}

/* RomM's hash reads every deflated member to its end, however its last input
 * lines up with the 64 KiB buffers it inflates into: members from a few
 * hundred bytes under to a few hundred over each boundary, alternating 512
 * bytes of noise with 512 zeros. */
static void check_hash_boundaries(void) {
    for (size_t blocks = 1; blocks <= 3; blocks++) {
        for (int delta = -300; delta <= 300; delta += 7) {
            size_t len = blocks * 65536u + (size_t)(ptrdiff_t)delta;
            uint8_t *data = pattern(len, (uint32_t)len);
            for (size_t i = 0; data && i < len; i++) {
                if ((i / 512) % 2 == 0) data[i] = 0;
            }
            sigil_zip_member m;
            snprintf(m.name, sizeof(m.name), "%s", "STGDAT01.BIN");
            m.data = data;
            m.len = len;
            uint8_t *zip = NULL;
            size_t zip_len = 0;
            char romm[33] = "", files[33] = "";
            bool ok = data && sigil_zip_store(&m, 1, &zip, &zip_len) == SIGIL_OK &&
                      sigil_content_hash_mem(zip, zip_len, romm) == SIGIL_OK &&
                      sigil_sync_members_hash(&m, 1, files) == SIGIL_OK && strcmp(romm, files) == 0;
            if (!ok) {
                fprintf(stderr, "  member of %zu bytes\n", len);
                fail("hash boundaries", "RomM's hash didn't read a deflated member to its end");
            }
            free(zip);
            free(data);
        }
    }
}

int main(void) {
    char dir[1024];
    if (test_temp_dir(dir, sizeof(dir)) != 0) {
        fprintf(stderr, "FAIL: no temporary folder\n");
        return 1;
    }
    sigil_sync_result *unit = NULL;
    check_collect_to(&unit);
    check_limits();
    if (unit && unit->data) check_restore_from(unit, dir);
    else fail("restore_from", "no unit from collect");
    check_deflated(dir);
    check_compressible();
    check_hash_boundaries();
    sigil_sync_result_free(unit);
    test_remove_tree(dir);
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("ok unit_sync_stream\n");
    return 0;
}
