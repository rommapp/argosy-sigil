// SPDX-License-Identifier: MPL-2.0
#include "sigil.h"
#include "test_fs.h"

#include <stdint.h>

#ifndef TEST_PATH_CAP
#define TEST_PATH_CAP 1024
#endif

#define SECTOR      2048
#define TRACK_FRAMES 20

static char g_dir[TEST_PATH_CAP];

static void path_in(char *out, const char *name) {
    snprintf(out, TEST_PATH_CAP, "%s/%s", g_dir, name);
}

static int write_file(const char *name, const void *data, size_t len) {
    char path[TEST_PATH_CAP];
    path_in(path, name);
    FILE *fp = test_fopen(path, "wb");
    if (!fp) return -1;
    size_t put = fwrite(data, 1, len, fp);
    fclose(fp);
    return put == len ? 0 : -1;
}

static int write_text(const char *name, const char *text) {
    return write_file(name, text, strlen(text));
}

/* A cooked Saturn data track: IP.BIN's hardware id, then the product
 * number at 0x20 and its version. */
static int write_saturn_iso(const char *name, const char *product) {
    static uint8_t buf[TRACK_FRAMES * SECTOR];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "SEGA SEGASATURN ", 16);
    memset(buf + 0x20, ' ', 16);
    memcpy(buf + 0x20, product, strlen(product));
    memcpy(buf + 0x2A, "V1.000", 6);
    return write_file(name, buf, sizeof(buf));
}

static int write_dc_track(const char *name, const char *product) {
    static uint8_t buf[TRACK_FRAMES * SECTOR];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "SEGA SEGAKATANA ", 16);
    memcpy(buf + 0x10, "SEGA ENTERPRISES", 16);
    memset(buf + 0x40, ' ', 10);
    memcpy(buf + 0x40, product, strlen(product));
    return write_file(name, buf, sizeof(buf));
}

static int expect_first(const char *playlist, sigil_platform hint, int want_rc, const char *want_id,
                        sigil_platform want_platform, const char *label) {
    char path[TEST_PATH_CAP];
    path_in(path, playlist);
    sigil_result r;
    memset(&r, 0, sizeof(r));
    int rc = sigil_extract_from_path(path, hint, NULL, &r);
    if (rc != want_rc) {
        fprintf(stderr, "FAIL %s: rc=%s (want %s)\n", label, sigil_strerror(rc), sigil_strerror(want_rc));
        return 1;
    }
    if (rc == SIGIL_OK && (strcmp(r.title_id, want_id) != 0 || r.platform != want_platform
                           || r.source != SIGIL_SOURCE_BINARY)) {
        fprintf(stderr, "FAIL %s: title_id='%s' platform=%d source=%d (want %s)\n", label, r.title_id,
                (int)r.platform, (int)r.source, want_id);
        return 1;
    }
    printf("ok %s\n", label);
    return 0;
}

/* `want` holds one id per disc, "" for a disc that gives none; NULL with
 * `want_rc` set for a call that fails. */
static int expect_discs(const char *playlist, sigil_platform hint, int want_rc, const char *const *want,
                        size_t want_count, sigil_platform want_platform, const char *label) {
    char path[TEST_PATH_CAP];
    path_in(path, playlist);
    sigil_result *discs = (sigil_result *)&discs;
    size_t count = 99;
    int rc = sigil_extract_discs(path, hint, NULL, &discs, &count);
    if (rc != want_rc) {
        fprintf(stderr, "FAIL %s: rc=%s (want %s)\n", label, sigil_strerror(rc), sigil_strerror(want_rc));
        if (rc == SIGIL_OK) sigil_discs_free(discs);
        return 1;
    }
    if (rc != SIGIL_OK) {
        if (discs != NULL || count != 0) {
            fprintf(stderr, "FAIL %s: a failed call left out=%p count=%zu\n", label, (void *)discs, count);
            return 1;
        }
        printf("ok %s\n", label);
        return 0;
    }
    int failed = 0;
    if (count != want_count) {
        fprintf(stderr, "FAIL %s: count=%zu (want %zu)\n", label, count, want_count);
        failed = 1;
    }
    for (size_t i = 0; !failed && i < count; i++) {
        sigil_platform p = want[i][0] ? want_platform : SIGIL_PLATFORM_AUTO;
        if (strcmp(discs[i].title_id, want[i]) != 0 || discs[i].platform != p
            || discs[i].struct_version != SIGIL_RESULT_V4) {
            fprintf(stderr, "FAIL %s: disc %zu title_id='%s' platform=%d (want '%s', %d)\n", label, i,
                    discs[i].title_id, (int)discs[i].platform, want[i], (int)p);
            failed = 1;
        }
    }
    sigil_discs_free(discs);
    if (!failed) printf("ok %s\n", label);
    return failed;
}

static int run(void) {
    char sub[TEST_PATH_CAP];
    path_in(sub, "sub");
    char absolute_line[TEST_PATH_CAP + 32];
    snprintf(absolute_line, sizeof(absolute_line), "%s/sub/Disc 3.iso\n", g_dir);
    char set[TEST_PATH_CAP * 2];
    snprintf(set, sizeof(set),
             "\xEF\xBB\xBF" "#EXTM3U\r\n"
             "\r\n"
             "Disc 1.iso  \r\n"
             "sub/Disc 2.iso\r\n"
             "%s", absolute_line);

    if (test_make_dir(sub) != 0
        || write_saturn_iso("Disc 1.iso", "T-1001G") != 0
        || write_saturn_iso("sub/Disc 2.iso", "T-1002G") != 0
        || write_saturn_iso("sub/Disc 3.iso", "T-1003G") != 0
        || write_dc_track("track03.bin", "T-8111N") != 0
        || write_dc_track("track13.bin", "T-8112N") != 0
        || write_text("disc1.gdi", "1\n1 45000 4 2352 track03.bin 0\n") != 0
        || write_text("disc2.gdi", "1\n1 45000 4 2352 track13.bin 0\n") != 0
        || write_text("set.m3u", set) != 0
        || write_text("Game.M3U", "disc1.gdi\ndisc2.gdi\n") != 0
        || write_text("later-missing.m3u", "Disc 1.iso\ngone.iso\nsub/Disc 2.iso\n") != 0
        || write_text("first-missing.m3u", "gone.iso\nDisc 1.iso\n") != 0
        || write_text("empty.m3u", "#EXTM3U\n\n   \n") != 0
        || write_text("quoted.m3u", "\"Disc 1.iso\"\r\n\"\"\n\"sub/Disc 2.iso\"\n") != 0
        || write_text("nested.m3u", "set.m3u\n") != 0
        || write_text("later-nested.m3u", "Disc 1.iso\nset.m3u\n") != 0
        || write_text("other-console.m3u", "Disc 1.iso\ndisc1.gdi\n") != 0) {
        fprintf(stderr, "FAIL fixture write\n");
        return 1;
    }

    int failed = 0;
    failed += expect_first("set.m3u", SIGIL_PLATFORM_SATURN, SIGIL_OK, "T-1001G", SIGIL_PLATFORM_SATURN,
                           "the first disc is the game");
    failed += expect_first("Game.M3U", SIGIL_PLATFORM_AUTO, SIGIL_OK, "T-8111N", SIGIL_PLATFORM_DREAMCAST,
                           "a disc's extension names the platform");
    failed += expect_first("set.m3u", SIGIL_PLATFORM_AUTO, SIGIL_ERR_UNKNOWN_PLATFORM, NULL, SIGIL_PLATFORM_AUTO,
                           "an .iso names no platform");
    failed += expect_first("first-missing.m3u", SIGIL_PLATFORM_SATURN, SIGIL_ERR_IO, NULL, SIGIL_PLATFORM_AUTO,
                           "a missing first disc");
    failed += expect_first("empty.m3u", SIGIL_PLATFORM_SATURN, SIGIL_ERR_NOT_FOUND, NULL, SIGIL_PLATFORM_AUTO,
                           "a playlist listing no disc");
    failed += expect_first("nested.m3u", SIGIL_PLATFORM_SATURN, SIGIL_ERR_UNSUPPORTED_FORMAT, NULL,
                           SIGIL_PLATFORM_AUTO, "a playlist listing a playlist");
    failed += expect_first("gone.m3u", SIGIL_PLATFORM_SATURN, SIGIL_ERR_IO, NULL, SIGIL_PLATFORM_AUTO,
                           "a missing playlist");

    sigil_result r;
    char path[TEST_PATH_CAP];
    path_in(path, "set.m3u");
    if (sigil_extract_from_path(path, SIGIL_PLATFORM_PSP, NULL, &r) == SIGIL_OK) {
        fprintf(stderr, "FAIL a platform whose emulators load no playlist read one: %s\n", r.title_id);
        failed++;
    }

    const char *set_ids[] = { "T-1001G", "T-1002G", "T-1003G" };
    failed += expect_discs("set.m3u", SIGIL_PLATFORM_SATURN, SIGIL_OK, set_ids, 3, SIGIL_PLATFORM_SATURN,
                           "every disc, relative and absolute");
    const char *dc_ids[] = { "T-8111N", "T-8112N" };
    failed += expect_discs("Game.M3U", SIGIL_PLATFORM_AUTO, SIGIL_OK, dc_ids, 2, SIGIL_PLATFORM_DREAMCAST,
                           "every disc, platform from each");
    const char *quoted_ids[] = { "T-1001G", "T-1002G" };
    failed += expect_discs("quoted.m3u", SIGIL_PLATFORM_SATURN, SIGIL_OK, quoted_ids, 2, SIGIL_PLATFORM_SATURN,
                           "quotes around an entry name the disc inside them");
    const char *later_ids[] = { "T-1001G", "", "T-1002G" };
    failed += expect_discs("later-missing.m3u", SIGIL_PLATFORM_SATURN, SIGIL_OK, later_ids, 3,
                           SIGIL_PLATFORM_SATURN, "a missing later disc gives no id");
    const char *nested_ids[] = { "T-1001G", "" };
    failed += expect_discs("later-nested.m3u", SIGIL_PLATFORM_SATURN, SIGIL_OK, nested_ids, 2,
                           SIGIL_PLATFORM_SATURN, "a later playlist gives no id");
    const char *other_ids[] = { "T-1001G", "" };
    failed += expect_discs("other-console.m3u", SIGIL_PLATFORM_SATURN, SIGIL_OK, other_ids, 2,
                           SIGIL_PLATFORM_SATURN, "another console's disc gives no id under a named platform");
    failed += expect_discs("first-missing.m3u", SIGIL_PLATFORM_SATURN, SIGIL_ERR_IO, NULL, 0,
                           SIGIL_PLATFORM_AUTO, "a missing first disc fails the set");
    failed += expect_discs("empty.m3u", SIGIL_PLATFORM_SATURN, SIGIL_ERR_NOT_FOUND, NULL, 0, SIGIL_PLATFORM_AUTO,
                           "an empty set");
    const char *one_id[] = { "T-8111N" };
    failed += expect_discs("disc1.gdi", SIGIL_PLATFORM_AUTO, SIGIL_OK, one_id, 1, SIGIL_PLATFORM_DREAMCAST,
                           "a lone disc is a set of one");
    return failed ? 1 : 0;
}

int main(void) {
    if (test_temp_dir(g_dir, sizeof(g_dir)) != 0) {
        fprintf(stderr, "FAIL temp dir\n");
        return 1;
    }
    int rc = run();
    test_remove_tree(g_dir);
    if (rc == 0) printf("ok unit_playlist\n");
    return rc;
}
