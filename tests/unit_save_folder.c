// SPDX-License-Identifier: MPL-2.0
/* sigil_save_folder_open and sigil_sync_folder_open over a real temporary
 * folder: the listing, each callback's contract from sigil.h, and the paths
 * that would leave the root. */
#include "sigil.h"
#include "test_fs.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

static int g_fails = 0;

#define CHECK(cond, what)                                         \
    do {                                                          \
        if (!(cond)) {                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__, what); \
            g_fails++;                                            \
        }                                                         \
    } while (0)

static char g_tmp[1024];

static void path_of(char *out, size_t cap, const char *rel) {
    snprintf(out, cap, "%s/%s", g_tmp, rel);
}

static void make_dirs_for(const char *rel) {
    char path[1024];
    path_of(path, sizeof(path), rel);
    for (char *p = path + strlen(g_tmp) + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        test_make_dir(path);
        *p = '/';
    }
}

static void put(const char *rel, const char *text) {
    make_dirs_for(rel);
    char path[1024];
    path_of(path, sizeof(path), rel);
    FILE *f = test_fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "could not write %s\n", path);
        g_fails++;
        return;
    }
    fwrite(text, 1, strlen(text), f);
    fclose(f);
}

/* The file's bytes as text, or "" when it can't be read. */
static const char *read_text(const char *rel) {
    static char buf[4096];
    char path[1024];
    path_of(path, sizeof(path), rel);
    buf[0] = '\0';
    FILE *f = test_fopen(path, "rb");
    if (!f) return buf;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

static bool exists(const char *rel) {
    char path[1024];
    path_of(path, sizeof(path), rel);
    FILE *f = test_fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static bool listed(const sigil_save_request *req, const char *rel) {
    for (size_t i = 0; i < req->listing_count; i++) {
        if (strcmp(req->listing[i], rel) == 0) return true;
    }
    return false;
}

static bool no_temp_left(const char *rel_dir) {
    char dir[1024];
    path_of(dir, sizeof(dir), rel_dir);
    test_entries e = { NULL, NULL, 0, 0 };
    test_dir_each(dir, test_gather_entry, &e);
    bool clean = true;
    for (size_t i = 0; i < e.count; i++) clean = clean && strncmp(e.names[i], ".sigil-", 7) != 0;
    free(e.names);
    free(e.dirs);
    return clean;
}

static void open_sync(const char *rel_root, sigil_sync_request *req, sigil_save_folder **folder, const char *layout) {
    char root[1024];
    path_of(root, sizeof(root), rel_root);
    memset(req, 0, sizeof(*req));
    req->struct_version = SIGIL_SYNC_REQUEST_V5;
    req->save.struct_version = SIGIL_SAVE_REQUEST_V1;
    req->save.layout = layout;
    int rc = sigil_sync_folder_open(root, req, folder);
    CHECK(rc == SIGIL_OK && *folder, "sigil_sync_folder_open failed");
}

static void test_listing(void) {
    put("list/game.srm", "a");
    put("list/User/GC/USA/Card A/01-GALE-gzle.gci", "b");
    put("list/User/Wii/title/x.dat", "c");
    put("list/other/ignored.srm", "d");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("list", &req, &folder, "dolphin");
    CHECK(listed(&req.save, "game.srm"), "root file not listed");
    CHECK(listed(&req.save, "User/GC/USA/Card A/01-GALE-gzle.gci"), "subfolder file not listed");
    CHECK(!listed(&req.save, "other/ignored.srm"), "a folder the layout doesn't name was listed");
    CHECK(req.save.root_path && strstr(req.save.root_path, "list"), "root_path not set");
    CHECK(req.save.open && req.write && req.write_at && req.write_from && req.remove, "callbacks not filled");
    sigil_save_folder_free(folder);

    const char *given[] = { "kept.srm" };
    sigil_save_request save = { .struct_version = SIGIL_SAVE_REQUEST_V1, .layout = "dolphin", .listing = given,
                                .listing_count = 1 };
    char root[1024];
    path_of(root, sizeof(root), "list");
    CHECK(sigil_save_folder_open(root, &save, &folder) == SIGIL_OK, "sigil_save_folder_open failed");
    CHECK(save.listing == given && save.listing_count == 1, "a listing the caller gave was replaced");
    sigil_io *io = save.open(save.open_ctx, "game.srm");
    CHECK(io && io->size(io->ctx) == 1, "open did not read a listed file");
    if (io) sigil_io_close(io);
    sigil_save_folder_free(folder);
}

static void test_bases_below(void) {
    const char *top = sigil_save_layout_top("ryujinx");
    CHECK(top && strcmp(top, "bis") == 0, "ryujinx's top folder is not bis");
    put("based/Ryujinx/bis/user/save/0000000000000001/0/save.bin", "x");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("based", &req, &folder, "ryujinx");
    CHECK(listed(&req.save, "Ryujinx/bis/user/save/0000000000000001/0/save.bin"), "base below the root not listed");
    sigil_save_folder_free(folder);
}

static void test_missing_root(void) {
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("missing/root", &req, &folder, "dolphin");
    CHECK(req.save.listing_count == 0, "a missing root listed files");
    CHECK(req.write(req.write_ctx, "saves/new.srm", (const uint8_t *)"n", 1) == 0, "write into a missing root failed");
    CHECK(strcmp(read_text("missing/root/saves/new.srm"), "n") == 0, "write did not make the root and its folders");
    sigil_save_folder_free(folder);

    put("afile", "f");
    char root[1024];
    path_of(root, sizeof(root), "afile");
    sigil_save_request save = { .struct_version = SIGIL_SAVE_REQUEST_V1 };
    CHECK(sigil_save_folder_open(root, &save, &folder) == SIGIL_ERR_IO && !folder, "a file opened as a root");
    CHECK(sigil_save_folder_open(NULL, &save, &folder) == SIGIL_ERR_INVALID_ARG, "a NULL root opened");
}

static void test_atomic_replace(void) {
    put("atomic/card.mcd", "old");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("atomic", &req, &folder, NULL);
#ifndef _WIN32
    char path[1024];
    path_of(path, sizeof(path), "atomic/card.mcd");
    chmod(path, 0640);
    struct stat before;
    stat(path, &before);
#endif
    CHECK(req.write(req.write_ctx, "card.mcd", (const uint8_t *)"new bytes", 9) == 0, "write failed");
    CHECK(strcmp(read_text("atomic/card.mcd"), "new bytes") == 0, "write did not replace the file");
    CHECK(no_temp_left("atomic"), "write left its temporary file");
#ifndef _WIN32
    struct stat after;
    stat(path, &after);
    CHECK(after.st_ino != before.st_ino, "write changed the file in place instead of renaming over it");
    CHECK((after.st_mode & 07777) == 0640, "write lost the file's permissions");
#endif
    sigil_save_folder_free(folder);
}

static void test_rename(void) {
    put("mv/sub/card.mcd", "old");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("mv", &req, &folder, NULL);
    CHECK(req.rename, "rename not filled");
    put("mv/sub/.sigil-stage-0.tmp", "new");
#ifndef _WIN32
    char path[1024];
    path_of(path, sizeof(path), "mv/sub/card.mcd");
    chmod(path, 0640);
#endif
    CHECK(req.rename && req.rename(req.write_ctx, "sub/.sigil-stage-0.tmp", "sub/card.mcd") == 0, "rename failed");
    CHECK(strcmp(read_text("mv/sub/card.mcd"), "new") == 0, "rename did not replace the file");
    CHECK(!exists("mv/sub/.sigil-stage-0.tmp"), "rename left its source");
#ifndef _WIN32
    struct stat after;
    stat(path, &after);
    CHECK((after.st_mode & 07777) == 0640, "rename lost the file's permissions");
#endif
    CHECK(req.rename && req.rename(req.write_ctx, "sub/missing.tmp", "sub/card.mcd") != 0, "renaming a missing file worked");
    CHECK(req.rename && req.rename(req.write_ctx, "sub/card.mcd", "../out.mcd") != 0, "rename left the root");
    CHECK(strcmp(read_text("mv/sub/card.mcd"), "new") == 0, "a failed rename changed the file");
    sigil_save_folder_free(folder);
}

/* `data` holds `needle`. */
static bool holds_text(const uint8_t *data, size_t len, const char *needle) {
    size_t n = strlen(needle);
    for (size_t i = 0; data && i + n <= len; i++) {
        if (memcmp(data + i, needle, n) == 0) return true;
    }
    return false;
}

/* The temporary files a killed write leaves are never listed or collected,
 * and opening the folder for sync deletes them. */
static void test_temp_files(void) {
    put("tmpf/PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN", "data");
    put("tmpf/PSP/SAVEDATA/ULUS10064DATA00/.sigil-0badf00d.tmp", "half a write");
    put("tmpf/PSP/SAVEDATA/ULUS10064DATA00/.sigil-stage-3.tmp", "a staged file");
    put("tmpf/.sigil-1234abcd.tmp", "half a write");
    put("tmpf/sigil-kept.tmp", "a name sigil doesn't write");

    sigil_result game = { .struct_version = SIGIL_RESULT_V3 };
    game.platform = sigil_platform_from_slug("psp");
    snprintf(game.title_id, sizeof(game.title_id), "ULUS10064");
    snprintf(game.save_id, sizeof(game.save_id), "ULUS10064");
    sigil_sync_request req;
    memset(&req, 0, sizeof(req));
    req.struct_version = SIGIL_SYNC_REQUEST_V5;
    req.save.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.save.layout = "ppsspp";
    req.save.platform = "psp";
    req.save.content_path = "game.iso";
    req.save.result = &game;
    char root[1024];
    path_of(root, sizeof(root), "tmpf");
    sigil_save_folder *folder = NULL;
    CHECK(sigil_save_folder_open(root, &req.save, &folder) == SIGIL_OK, "sigil_save_folder_open failed");
    CHECK(listed(&req.save, "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN"), "the save isn't listed");
    CHECK(listed(&req.save, "sigil-kept.tmp"), "a file sigil didn't write isn't listed");
    CHECK(!listed(&req.save, "PSP/SAVEDATA/ULUS10064DATA00/.sigil-0badf00d.tmp") &&
          !listed(&req.save, "PSP/SAVEDATA/ULUS10064DATA00/.sigil-stage-3.tmp") && !listed(&req.save, ".sigil-1234abcd.tmp"),
          "a temporary file is listed");
    sigil_sync_result *r = NULL;
    CHECK(sigil_collect(&req, &r) == SIGIL_OK && r && r->data, "collect failed");
    CHECK(r && !holds_text(r->data, r->len, ".sigil-"), "collect took a temporary file into the unit");
    CHECK(exists("tmpf/.sigil-1234abcd.tmp"), "a listing not opened for sync deleted a temporary file");
    sigil_save_folder_free(folder);

    sigil_sync_request sync;
    open_sync("tmpf", &sync, &folder, "ppsspp");
    CHECK(!exists("tmpf/.sigil-1234abcd.tmp") && !exists("tmpf/PSP/SAVEDATA/ULUS10064DATA00/.sigil-0badf00d.tmp") &&
          !exists("tmpf/PSP/SAVEDATA/ULUS10064DATA00/.sigil-stage-3.tmp"),
          "opening for sync kept a temporary file");
    CHECK(exists("tmpf/sigil-kept.tmp") && strcmp(read_text("tmpf/PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN"), "data") == 0,
          "opening for sync deleted a save");
    sigil_save_folder_free(folder);
    sigil_sync_result_free(r);
}

static int failing_read(void *ctx, uint64_t off, void *buf, size_t len) {
    (void)ctx;
    if (off > 0) return -1;
    memset(buf, 'z', len);
    return (int)len;
}

static int64_t failing_size(void *ctx) {
    (void)ctx;
    return 3u << 20;
}

typedef struct {
    const uint8_t *data;
    size_t         len;
} mem_src;

static int mem_read(void *ctx, uint64_t off, void *buf, size_t len) {
    mem_src *m = (mem_src *)ctx;
    if (off >= m->len) return 0;
    size_t n = m->len - (size_t)off < len ? m->len - (size_t)off : len;
    memcpy(buf, m->data + off, n);
    return (int)n;
}

static int64_t mem_size(void *ctx) {
    return (int64_t)((mem_src *)ctx)->len;
}

static bool read_all(sigil_io *io, uint8_t *out, size_t len) {
    size_t at = 0;
    while (at < len) {
        int got = io->read(io->ctx, at, out + at, len - at);
        if (got <= 0) return false;
        at += (size_t)got;
    }
    return true;
}

static void test_write_from(void) {
    put("stream/big.bin", "keep");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("stream", &req, &folder, NULL);

    sigil_io broken = { failing_read, failing_size, NULL, NULL };
    CHECK(req.write_from(req.write_ctx, "big.bin", &broken) != 0, "a stream that fails part way was written");
    CHECK(strcmp(read_text("stream/big.bin"), "keep") == 0, "a failed write_from changed the file");
    CHECK(no_temp_left("stream"), "a failed write_from left its temporary file");

    size_t len = (5u << 20) / 2;
    uint8_t *data = (uint8_t *)malloc(len);
    for (size_t i = 0; i < len; i++) data[i] = (uint8_t)(i * 7);
    mem_src src = { data, len };
    sigil_io io = { mem_read, mem_size, NULL, &src };
    CHECK(req.write_from(req.write_ctx, "deep/big.bin", &io) == 0, "write_from failed");
    sigil_io *back = req.save.open(req.save.open_ctx, "deep/big.bin");
    CHECK(back && back->size(back->ctx) == (int64_t)len, "write_from wrote the wrong length");
    if (back) {
        uint8_t *got = (uint8_t *)malloc(len);
        CHECK(read_all(back, got, len) && memcmp(got, data, len) == 0, "write_from wrote other bytes");
        free(got);
        sigil_io_close(back);
    }
    free(data);
    sigil_save_folder_free(folder);
}

static void test_write_at(void) {
    put("parts/drive.img", "0123456789");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("parts", &req, &folder, NULL);
    CHECK(req.write_at(req.write_ctx, "drive.img", 2, (const uint8_t *)"ab", 2) == 0, "write_at failed");
    CHECK(strcmp(read_text("parts/drive.img"), "01ab456789") == 0, "write_at changed other bytes");
    CHECK(req.write_at(req.write_ctx, "drive.img", 9, (const uint8_t *)"XYZ", 3) == 0, "write_at past the end failed");
    CHECK(strcmp(read_text("parts/drive.img"), "01ab45678XYZ") == 0, "write_at did not grow the file");
    CHECK(req.write_at(req.write_ctx, "none.img", 0, (const uint8_t *)"q", 1) != 0, "write_at to a missing file worked");
    CHECK(!exists("parts/none.img"), "write_at created a missing file");
    sigil_save_folder_free(folder);
}

static void test_remove(void) {
    put("rm/memcards/Mcd001.ps2/BASLUS-1/file", "x");
    put("rm/single.srm", "y");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("rm", &req, &folder, NULL);
    CHECK(req.remove(req.write_ctx, "memcards/Mcd001.ps2/BASLUS-1/") != 0, "a folder that isn't empty was removed");
    CHECK(req.remove(req.write_ctx, "memcards/Mcd001.ps2/BASLUS-1/file") == 0, "removing a file failed");
    CHECK(req.remove(req.write_ctx, "memcards/Mcd001.ps2/BASLUS-1/") == 0, "removing an empty folder failed");
    char dir[1024];
    path_of(dir, sizeof(dir), "rm/memcards/Mcd001.ps2/BASLUS-1");
    test_entries e = { NULL, NULL, 0, 0 };
    CHECK(test_dir_each(dir, test_gather_entry, &e) != 0, "the folder is still there");
    free(e.names);
    free(e.dirs);
    CHECK(req.remove(req.write_ctx, "single.srm") == 0 && !exists("rm/single.srm"), "removing a root file failed");
    CHECK(req.remove(req.write_ctx, "single.srm") != 0, "removing a missing file reported success");
    sigil_save_folder_free(folder);
}

static bool is_folder(const char *rel) {
    char dir[1024];
    path_of(dir, sizeof(dir), rel);
    test_entries e = { NULL, NULL, 0, 0 };
    bool there = test_dir_each(dir, test_gather_entry, &e) == 0;
    free(e.names);
    free(e.dirs);
    return there;
}

#define MK7_DATA "sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/" \
                 "title/00040000/00030800/data/00000001/"

/* A 3DS save with two empty folders, from one real folder to another. */
static void test_empty_folders(void) {
    put("mk7/" MK7_DATA "system1.dat", "one");
    put("mk7/" MK7_DATA "system2.dat", "two");
    put("mk7/" MK7_DATA "replay_/.sigil-0badf00d.tmp", "a write that never finished");
    make_dirs_for("mk7/" MK7_DATA "replay/");
    make_dirs_for("mk7/" MK7_DATA "full/inner/");
    sigil_result game = { .struct_version = SIGIL_RESULT_V3, .platform = sigil_platform_from_slug("3ds"),
                          .save_id = "00040000/00030800" };
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("mk7", &req, &folder, "azahar");
    CHECK(listed(&req.save, MK7_DATA "replay/"), "an empty folder was not listed");
    CHECK(listed(&req.save, MK7_DATA "replay_/"), "a folder holding a temporary file was not listed");
    CHECK(listed(&req.save, MK7_DATA "full/inner/") && !listed(&req.save, MK7_DATA "full/"), "a folder that isn't empty was listed");
    req.save.platform = "3ds";
    req.save.content_path = "game.3ds";
    req.save.result = &game;
    sigil_sync_result *unit = NULL, *restored = NULL;
    CHECK(sigil_collect(&req, &unit) == SIGIL_OK && unit->data, "collect failed");
    sigil_save_folder_free(folder);

    open_sync("mk7copy", &req, &folder, "azahar");
    req.save.platform = "3ds";
    req.save.content_path = "game.3ds";
    req.save.result = &game;
    CHECK(unit && sigil_restore(&req, unit->data, unit->len, &restored) == SIGIL_OK, "restore failed");
    CHECK(strcmp(read_text("mk7copy/" MK7_DATA "system1.dat"), "one") == 0, "a file was not restored");
    CHECK(is_folder("mk7copy/" MK7_DATA "replay") && is_folder("mk7copy/" MK7_DATA "replay_"), "an empty folder was not restored");
    CHECK(is_folder("mk7copy/" MK7_DATA "full/inner"), "a nested empty folder was not restored");
    sigil_sync_result_free(restored);
    sigil_sync_result_free(unit);

    CHECK(req.make_dir(req.write_ctx, "sdmc") == 0, "making a folder that is there failed");
    CHECK(req.make_dir(req.write_ctx, MK7_DATA "system1.dat") != 0, "a folder was made over a file");
    CHECK(req.make_dir(req.write_ctx, "../mk7out") != 0 && !is_folder("mk7out"), "make_dir left the root");
    sigil_save_folder_free(folder);

    /* Dolphin's layout id has a profile row for the Wii, so its empty GCI folder is listed; it is no GameCube save. */
    make_dirs_for("gci/User/GC/USA/Card A/");
    open_sync("gci", &req, &folder, "dolphin");
    CHECK(listed(&req.save, "User/GC/USA/Card A/"), "the empty GCI folder was not listed");
    sigil_result cube = { .struct_version = SIGIL_RESULT_V3, .platform = sigil_platform_from_slug("ngc"), .raw_serial = "GFZE" };
    req.save.platform = "ngc";
    req.save.content_path = "game (USA).iso";
    req.save.result = &cube;
    sigil_save_unit *none = NULL;
    CHECK(sigil_save_resolve(&req.save, &none) == SIGIL_OK, "resolving over an empty GCI folder failed");
    CHECK(none && none->member_count == 0 && none->unkeyed_count == 0, "an empty GCI folder counts as a save file");
    sigil_save_unit_free(none);
    sigil_save_folder_free(folder);

    put("ps2/memcards/Mcd001.ps2", "card");
    make_dirs_for("ps2/memcards/empty/");
    open_sync("ps2", &req, &folder, "pcsx2_standalone");
    CHECK(listed(&req.save, "memcards/Mcd001.ps2") && !listed(&req.save, "memcards/empty/"),
          "a layout without profiles listed an empty folder");
    sigil_save_folder_free(folder);
}

static void test_dot_dot_refused(void) {
    put("dots/root/in.srm", "in");
    put("dots/outside.srm", "outside");
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("dots/root", &req, &folder, NULL);
    const char *bad[] = { "../outside.srm", "a/../../outside.srm", "..", "/etc/hosts", "" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        sigil_io *io = req.save.open(req.save.open_ctx, bad[i]);
        CHECK(!io, "open left the root");
        if (io) sigil_io_close(io);
        CHECK(req.write(req.write_ctx, bad[i], (const uint8_t *)"w", 1) != 0, "write left the root");
        CHECK(req.write_at(req.write_ctx, bad[i], 0, (const uint8_t *)"w", 1) != 0, "write_at left the root");
        CHECK(req.remove(req.write_ctx, bad[i]) != 0, "remove left the root");
    }
    CHECK(strcmp(read_text("dots/outside.srm"), "outside") == 0, "a file outside the root changed");
    sigil_save_folder_free(folder);
}

#ifndef _WIN32
static void link_at(const char *target, const char *rel) {
    char path[1024];
    path_of(path, sizeof(path), rel);
    make_dirs_for(rel);
    if (symlink(target, path) != 0) {
        fprintf(stderr, "symlink %s failed\n", path);
        g_fails++;
    }
}

static void unlink_at(const char *rel) {
    char path[1024];
    path_of(path, sizeof(path), rel);
    unlink(path);
}

static void test_symlinks(void) {
    put("links/outside/secret.srm", "secret");
    put("links/root/real/card.mcd", "card");
    link_at("../outside/secret.srm", "links/root/escape.srm");
    link_at("../../outside", "links/root/User/GC");
    link_at("real/card.mcd", "links/root/inside.mcd");
    link_at("nowhere.srm", "links/root/dangling.srm");

    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("links/root", &req, &folder, "dolphin");
    CHECK(!listed(&req.save, "escape.srm"), "a link leaving the root was listed");
    CHECK(!listed(&req.save, "User/GC/secret.srm"), "a folder link leaving the root was listed");
    CHECK(listed(&req.save, "inside.mcd"), "a link inside the root was not listed");
    CHECK(!listed(&req.save, "dangling.srm"), "a dangling link was listed");

    sigil_io *io = req.save.open(req.save.open_ctx, "escape.srm");
    CHECK(!io, "open followed a link out of the root");
    if (io) sigil_io_close(io);
    CHECK(req.write(req.write_ctx, "escape.srm", (const uint8_t *)"w", 1) != 0, "write followed a link out");
    CHECK(req.write(req.write_ctx, "User/GC/new.gci", (const uint8_t *)"w", 1) != 0, "write went through a folder link out");
    CHECK(req.write_at(req.write_ctx, "escape.srm", 0, (const uint8_t *)"w", 1) != 0, "write_at followed a link out");
    CHECK(req.write(req.write_ctx, "dangling.srm", (const uint8_t *)"w", 1) != 0, "write followed a dangling link");
    CHECK(strcmp(read_text("links/outside/secret.srm"), "secret") == 0, "a file outside the root changed");
    CHECK(!exists("links/outside/new.gci"), "a file was made outside the root");
    CHECK(!exists("links/nowhere.srm") && !exists("links/root/nowhere.srm"), "a dangling link's target was made");

    CHECK(req.write(req.write_ctx, "inside.mcd", (const uint8_t *)"rewritten", 9) == 0, "write through an inside link failed");
    CHECK(strcmp(read_text("links/root/real/card.mcd"), "rewritten") == 0, "write did not reach the link's target");
    char path[1024];
    path_of(path, sizeof(path), "links/root/inside.mcd");
    struct stat st;
    CHECK(lstat(path, &st) == 0 && S_ISLNK(st.st_mode), "write replaced the link with a file");

    CHECK(req.remove(req.write_ctx, "escape.srm") != 0, "remove took a link leading out of the root");
    CHECK(strcmp(read_text("links/outside/secret.srm"), "secret") == 0, "remove deleted a file outside the root");
    CHECK(req.remove(req.write_ctx, "inside.mcd") == 0, "removing a link inside the root failed");
    CHECK(lstat(path, &st) != 0, "remove left the link");
    CHECK(strcmp(read_text("links/root/real/card.mcd"), "rewritten") == 0, "remove deleted the link's target");
    sigil_save_folder_free(folder);

    unlink_at("links/root/escape.srm");
    unlink_at("links/root/User/GC");
    unlink_at("links/root/dangling.srm");
}

/* On a case-insensitive file system a write under another case reaches the
 * file there and keeps its name as the directory spells it. */
static void test_case_insensitive(void) {
    put("case/game.srm", "old");
    if (!exists("case/GAME.SRM")) return;
    sigil_sync_request req;
    sigil_save_folder *folder = NULL;
    open_sync("case", &req, &folder, NULL);
    CHECK(req.write(req.write_ctx, "GAME.SRM", (const uint8_t *)"new", 3) == 0, "write under another case failed");
    sigil_save_folder_free(folder);
    open_sync("case", &req, &folder, NULL);
    CHECK(listed(&req.save, "game.srm") && !listed(&req.save, "GAME.SRM"), "write renamed the file");
    CHECK(strcmp(read_text("case/game.srm"), "new") == 0, "write under another case missed the file");
    sigil_save_folder_free(folder);
}
#endif

int main(void) {
    if (test_temp_dir(g_tmp, sizeof(g_tmp)) != 0) {
        fprintf(stderr, "no temporary folder\n");
        return 1;
    }
    test_listing();
    test_bases_below();
    test_missing_root();
    test_atomic_replace();
    test_rename();
    test_temp_files();
    test_write_from();
    test_write_at();
    test_remove();
    test_empty_folders();
    test_dot_dot_refused();
#ifndef _WIN32
    test_symlinks();
    test_case_insensitive();
#endif
    test_remove_tree(g_tmp);
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("save folder: ok\n");
    return 0;
}
