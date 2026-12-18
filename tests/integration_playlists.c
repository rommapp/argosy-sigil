// SPDX-License-Identifier: MPL-2.0
#include "integration_helpers.h"
#include "sigil_internal.h"

/* Every .m3u under each disc platform's folder: the playlist gives its first
 * disc's result, and sigil_extract_discs gives each listed disc what reading
 * that disc alone gives, or no id where that disc gives none. A playlist
 * whose first disc can't be read (missing, or a sheet without its tracks)
 * fails as that disc does. */

#ifndef TEST_PATH_CAP
#define TEST_PATH_CAP 1024
#endif

#define MAX_PLAYLISTS 256

typedef struct {
    const char    *dir;
    sigil_platform platform;
    char           seen[MAX_PLAYLISTS][TEST_PATH_CAP];
    int            seen_count;
    int            checked;
    int            absent;
    int            discs;
    int            failed;
} walk;

static bool file_exists(const char *path) {
    FILE *fp = test_fopen(path, "rb");
    if (fp) fclose(fp);
    return fp != NULL;
}

static bool already_seen(walk *w, const char *path) {
    for (int i = 0; i < w->seen_count; i++) {
        if (strcmp(w->seen[i], path) == 0) return true;
    }
    if (w->seen_count < MAX_PLAYLISTS) snprintf(w->seen[w->seen_count++], TEST_PATH_CAP, "%s", path);
    return false;
}

static int check_discs(walk *w, const char *path, const char *name, size_t listed) {
    sigil_result *discs = NULL;
    size_t count = 0;
    int rc = sigil_extract_discs(path, w->platform, NULL, &discs, &count);
    if (rc != SIGIL_OK || count != listed) {
        fprintf(stderr, "  FAIL %s: extract_discs rc=%s count=%zu of %zu\n", name, sigil_strerror(rc), count, listed);
        if (rc == SIGIL_OK) sigil_discs_free(discs);
        return -1;
    }
    int failed = 0;
    for (size_t i = 0; i < count; i++) {
        char disc[TEST_PATH_CAP];
        size_t n = 0;
        sigil_playlist_disc(path, i, disc, sizeof(disc), &n);
        sigil_result alone;
        bool present = sigil_extract_from_path(disc, w->platform, NULL, &alone) == SIGIL_OK;
        const char *want = present ? alone.title_id : "";
        sigil_platform want_platform = present ? alone.platform : SIGIL_PLATFORM_AUTO;
        if (strcmp(discs[i].title_id, want) != 0 || discs[i].platform != want_platform) {
            fprintf(stderr, "  FAIL %s: disc %zu gave '%s' (alone '%s')\n", name, i + 1, discs[i].title_id, want);
            failed = -1;
            continue;
        }
        if (present) w->discs++;
        fprintf(stdout, "        disc %zu: %s\n", i + 1, present ? discs[i].title_id : "(absent)");
    }
    sigil_discs_free(discs);
    return failed;
}

static int check(walk *w, const char *path, const char *name) {
    char first[TEST_PATH_CAP];
    size_t listed = 0;
    if (sigil_playlist_disc(path, 0, first, sizeof(first), &listed) != SIGIL_OK) {
        fprintf(stderr, "  FAIL %s: lists no disc\n", name);
        return -1;
    }
    sigil_result r;
    int rc = sigil_extract_from_path(path, w->platform, NULL, &r);
    sigil_result alone;
    int alone_rc = sigil_extract_from_path(first, w->platform, NULL, &alone);
    if (alone_rc != SIGIL_OK) {
        if (rc != alone_rc) {
            fprintf(stderr, "  FAIL %s: rc=%s, first disc alone rc=%s\n", name, sigil_strerror(rc),
                    sigil_strerror(alone_rc));
            return -1;
        }
        w->absent++;
        fprintf(stdout, "  --  %s: first disc %s: %s\n", name, file_exists(first) ? "unreadable" : "absent",
                sigil_strerror(rc));
        return 0;
    }
    if (rc != SIGIL_OK || strcmp(r.title_id, alone.title_id) != 0 || r.platform != w->platform
        || r.source != SIGIL_SOURCE_BINARY) {
        fprintf(stderr, "  FAIL %s: rc=%s title_id='%s' source=%d\n", name, sigil_strerror(rc),
                rc == SIGIL_OK ? r.title_id : "", (int)r.source);
        return -1;
    }
    fprintf(stdout, "  ok  %s -> %s (%zu discs)\n", name, r.title_id, listed);
    return check_discs(w, path, name, listed);
}

static bool visit(void *ctx, const char *name, bool is_dir) {
    walk *w = (walk *)ctx;
    if (name[0] == '.') return true;
    char full[TEST_PATH_CAP];
    snprintf(full, sizeof(full), "%s/%s", w->dir, name);
    if (is_dir) {
        const char *parent = w->dir;
        w->dir = full;
        test_dir_each(full, visit, w);
        w->dir = parent;
        return true;
    }
    char ext[16];
    ext_of(name, ext);
    if (strcmp(ext, "m3u") != 0 || already_seen(w, full)) return true;
    w->checked++;
    if (check(w, full, name) != 0) w->failed++;
    return true;
}

int main(void) {
    const char *rom_dir = get_rom_dir();
    if (!rom_dir) { fprintf(stderr, "SIGIL_ROM_DIR not set; skipping\n"); return TEST_SKIP; }
    static const struct { const char *sub; sigil_platform platform; } SETS[] = {
        { "psx", SIGIL_PLATFORM_PSX },       { "ps2", SIGIL_PLATFORM_PS2 },
        { "dc", SIGIL_PLATFORM_DREAMCAST },  { "saturn", SIGIL_PLATFORM_SATURN },
        { "segacd", SIGIL_PLATFORM_SEGACD },
    };
    static walk w;
    int checked = 0, failed = 0;
    for (size_t i = 0; i < sizeof(SETS) / sizeof(SETS[0]); i++) {
        char dir[512];
        if (build_subdir(rom_dir, SETS[i].sub, dir) != 0) return 1;
        memset(&w, 0, sizeof(w));
        w.dir = dir;
        w.platform = SETS[i].platform;
        test_dir_each(dir, visit, &w);
        fprintf(stdout, "%s: playlists=%d failed=%d first disc unread=%d discs read=%d\n", SETS[i].sub, w.checked,
                w.failed, w.absent, w.discs);
        checked += w.checked;
        failed += w.failed;
    }
    if (checked == 0) { fprintf(stderr, "no playlists\n"); return TEST_SKIP; }
    return failed ? 1 : 0;
}
