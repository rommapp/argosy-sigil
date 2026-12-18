// SPDX-License-Identifier: MPL-2.0
/* sigil(1) collects a real PS1 card (sample ctr-srm) out of one save folder
 * into a unit file, restores it into an empty one, and collects that back
 * to the same identity. It restores Tekken 6's two PPSSPP save folders
 * (sample tekken-6-ppsspp) with one of them read-only, which changes
 * neither. argv[1] is the CLI. */
#include "test_fs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#endif

#define SAMPLE SIGIL_SAVE_FIXTURES "/psx/files/ctr-srm/argosy-latest.srm"
#define CARD   "CTR - Crash Team Racing (USA).srm"
#define GAME   "--platform=psx --id=SCUS-94426 \"--content=CTR - Crash Team Racing (USA).cue\" --core=pcsx_rearmed"
#define TEKKEN      SIGIL_SAVE_FIXTURES "/psp/files/tekken-6-ppsspp"
#define TEKKEN_GAME "--platform=psp --id=ULUS10466 --content=Tekken6.iso --core=ppsspp"
#define SYSDATA     "ULUS10466SYSDATA"
#define MYGHOST     "ULUS10466MYGHOST_LIL"

static const char *const TEKKEN_FILES[] = {
    SYSDATA "/ICON0.PNG", SYSDATA "/MAINDATA.SAV", SYSDATA "/PARAM.SFO",
    MYGHOST "/ICON0.PNG", MYGHOST "/GHDATA.SAV", MYGHOST "/PARAM.SFO",
};
#define TEKKEN_COUNT (sizeof(TEKKEN_FILES) / sizeof(TEKKEN_FILES[0]))

static int g_fails = 0;

#define CHECK(cond, what)                                              \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__, what); \
            g_fails++;                                                 \
        }                                                              \
    } while (0)

/* Runs the CLI with `args`, its stdout in `out`; the exit status. */
static int run(const char *cli, const char *args, char *out, size_t cap) {
    char command[8192];
#ifdef _WIN32
    snprintf(command, sizeof(command), "\"\"%s\" %s\"", cli, args);
#else
    snprintf(command, sizeof(command), "\"%s\" %s", cli, args);
#endif
    FILE *p = popen(command, "r");
    if (!p) return -1;
    size_t n = fread(out, 1, cap - 1, p);
    out[n] = '\0';
    return pclose(p);
}

/* The string value of `"key":"..."` in `json`, or "". */
static const char *field(const char *json, const char *key) {
    static char value[256];
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    const char *at = strstr(json, pattern);
    value[0] = '\0';
    if (!at) return value;
    at += strlen(pattern);
    size_t n = strcspn(at, "\"");
    if (n >= sizeof(value)) n = sizeof(value) - 1;
    memcpy(value, at, n);
    value[n] = '\0';
    return value;
}

static long file_size(const char *path) {
    FILE *f = test_fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

static bool copy(const char *from, const char *to) {
    FILE *in = test_fopen(from, "rb"), *out = test_fopen(to, "wb");
    bool ok = in && out;
    char buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = false;
    return ok;
}

static bool same_bytes(const char *a, const char *b) {
    FILE *x = test_fopen(a, "rb"), *y = test_fopen(b, "rb");
    bool same = x && y;
    char bx[65536], by[65536];
    size_t nx, ny;
    while (same && (nx = fread(bx, 1, sizeof(bx), x)) > 0) {
        ny = fread(by, 1, nx, y);
        same = nx == ny && memcmp(bx, by, nx) == 0;
    }
    if (same) same = fread(by, 1, 1, y) == 0;
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}

static bool append(const char *path, const char *text) {
    FILE *f = test_fopen(path, "ab");
    bool ok = f && fwrite(text, 1, strlen(text), f) == strlen(text);
    if (f && fclose(f) != 0) ok = false;
    return ok;
}

/* Copies the sample into `<root>/PSP/SAVEDATA`. */
static bool put_tekken(const char *root) {
    char dir[1200], from[1200], to[1300];
    snprintf(dir, sizeof(dir), "%s/PSP", root);
    test_make_dir(root);
    test_make_dir(dir);
    snprintf(dir, sizeof(dir), "%s/PSP/SAVEDATA", root);
    test_make_dir(dir);
    bool ok = true;
    for (size_t i = 0; i < TEKKEN_COUNT; i++) {
        snprintf(to, sizeof(to), "%s/%.*s", dir, (int)(strchr(TEKKEN_FILES[i], '/') - TEKKEN_FILES[i]), TEKKEN_FILES[i]);
        test_make_dir(to);
        snprintf(from, sizeof(from), TEKKEN "/%s", TEKKEN_FILES[i]);
        snprintf(to, sizeof(to), "%s/%s", dir, TEKKEN_FILES[i]);
        ok = ok && copy(from, to);
    }
    return ok;
}

/* Every file of the game's folders under `root` holds the sample's bytes, or
 * with `played` the bytes of the local saves put there before the restore. */
static bool tekken_is(const char *root, const char *played) {
    bool ok = true;
    for (size_t i = 0; i < TEKKEN_COUNT; i++) {
        char at[1300];
        snprintf(at, sizeof(at), "%s/PSP/SAVEDATA/%s", root, TEKKEN_FILES[i]);
        if (played && strstr(TEKKEN_FILES[i], ".SAV")) {
            snprintf(at, sizeof(at), "%s/PSP/SAVEDATA/%s", played, TEKKEN_FILES[i]);
            char here[1300];
            snprintf(here, sizeof(here), "%s/PSP/SAVEDATA/%s", root, TEKKEN_FILES[i]);
            ok = ok && same_bytes(here, at);
            continue;
        }
        char from[1200];
        snprintf(from, sizeof(from), TEKKEN "/%s", TEKKEN_FILES[i]);
        ok = ok && same_bytes(at, from);
    }
    return ok;
}

static bool no_temp_in(const char *dir) {
    test_entries e = { NULL, NULL, 0, 0 };
    test_dir_each(dir, test_gather_entry, &e);
    bool clean = true;
    for (size_t i = 0; i < e.count; i++) clean = clean && strncmp(e.names[i], ".sigil-", 7) != 0;
    free(e.names);
    free(e.dirs);
    return clean;
}

/* The server's Tekken 6 unit restored over older local saves while the
 * SYSDATA folder is read-only: the restore fails naming the file, changes
 * neither folder, and leaves no temporary file; once the folder is
 * writable, the restore with the state the failure gave finishes. */
static void check_tekken(const char *cli, const char *tmp) {
#ifdef _WIN32
    (void)cli;
    (void)tmp;
    printf("cli sync: Tekken 6 read-only folder skipped on Windows\n");
#else
    if (geteuid() == 0) {
        printf("cli sync: Tekken 6 read-only folder skipped as root\n");
        return;
    }
    char server[1100], local[1100], before[1100], unit[1100], state[1100], state2[1100], state3[1100];
    char locked[1300], at[1300];
    snprintf(server, sizeof(server), "%s/tekken-server", tmp);
    snprintf(local, sizeof(local), "%s/tekken-local", tmp);
    snprintf(before, sizeof(before), "%s/tekken-before", tmp);
    snprintf(unit, sizeof(unit), "%s/tekken.zip", tmp);
    snprintf(state, sizeof(state), "%s/tekken.state", tmp);
    snprintf(state2, sizeof(state2), "%s/tekken.state2", tmp);
    snprintf(state3, sizeof(state3), "%s/tekken.state3", tmp);
    CHECK(put_tekken(server) && put_tekken(local) && put_tekken(before), "could not copy the Tekken sample");
    const char *saves[] = { local, before };
    for (size_t i = 0; i < 2; i++) {
        snprintf(at, sizeof(at), "%s/PSP/SAVEDATA/" SYSDATA "/MAINDATA.SAV", saves[i]);
        CHECK(append(at, "older"), "could not age MAINDATA.SAV");
        snprintf(at, sizeof(at), "%s/PSP/SAVEDATA/" MYGHOST "/GHDATA.SAV", saves[i]);
        CHECK(append(at, "older"), "could not age GHDATA.SAV");
    }

    static char out[65536];
    char args[4096];
    snprintf(args, sizeof(args), "collect " TEKKEN_GAME " \"--root=%s\" \"--unit-out=%s\"", server, unit);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "collect of the server's saves failed");
    snprintf(args, sizeof(args), "collect " TEKKEN_GAME " \"--root=%s\" \"--state-out=%s\"", local, state);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "collect of the local saves failed");

    snprintf(locked, sizeof(locked), "%s/PSP/SAVEDATA/" SYSDATA, local);
    CHECK(chmod(locked, 0555) == 0, "could not make SYSDATA read-only");
    snprintf(args, sizeof(args), "restore " TEKKEN_GAME " \"--root=%s\" \"--unit=%s\" \"--state=%s\" \"--state-out=%s\"",
             local, unit, state, state2);
    CHECK(run(cli, args, out, sizeof(out)) != 0, "restore into a read-only folder succeeded");
    CHECK(strcmp(field(out, "name"), "io") == 0, "the read-only folder is not an io error");
    CHECK(strcmp(field(out, "problem"), "PSP/SAVEDATA/" SYSDATA "/MAINDATA.SAV") == 0, "problem doesn't name the file");
    CHECK(tekken_is(local, before), "a failed restore changed a save folder");
    snprintf(at, sizeof(at), "%s/PSP/SAVEDATA/" MYGHOST, local);
    CHECK(no_temp_in(at) && no_temp_in(locked), "a failed restore left a temporary file");
    chmod(locked, 0755);

    snprintf(args, sizeof(args), "restore " TEKKEN_GAME " \"--root=%s\" \"--unit=%s\" \"--state=%s\" \"--state-out=%s\"",
             local, unit, state2, state3);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "the restore again failed");
    CHECK(tekken_is(local, NULL), "the restore again didn't write the server's saves");
    snprintf(args, sizeof(args), "collect " TEKKEN_GAME " \"--root=%s\" \"--state=%s\"", local, state3);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "collect after the restore failed");
    CHECK(strstr(out, "\"changed\":false") && strstr(out, "\"restore_again\":false"), "the restored saves count as changed");
#endif
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: cli_sync <sigil>\n");
        return 1;
    }
    const char *cli = argv[1];
    char tekken_param[1200];
    snprintf(tekken_param, sizeof(tekken_param), TEKKEN "/" SYSDATA "/PARAM.SFO");
    bool has_tekken = file_size(tekken_param) > 0;
    if (file_size(SAMPLE) != 131072 && !has_tekken) {
        printf("SKIP: samples ctr-srm and tekken-6-ppsspp missing (%s)\n", SAMPLE);
        return 77;
    }
    char tmp[1024], src[1100], dst[1100], card[1200], unit[1100], state[1100], restored[1200];
    if (test_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    if (has_tekken) check_tekken(cli, tmp);
    if (file_size(SAMPLE) != 131072) {
        printf("cli sync: sample ctr-srm missing, its round trip skipped\n");
        test_remove_tree(tmp);
        return g_fails ? 1 : 0;
    }
    snprintf(src, sizeof(src), "%s/src", tmp);
    snprintf(dst, sizeof(dst), "%s/dst", tmp);
    snprintf(card, sizeof(card), "%s/" CARD, src);
    snprintf(unit, sizeof(unit), "%s/unit.srm", tmp);
    snprintf(state, sizeof(state), "%s/state", tmp);
    snprintf(restored, sizeof(restored), "%s/" CARD, dst);
    test_make_dir(src);
    CHECK(copy(SAMPLE, card), "could not copy the sample");

    static char out[65536];
    char args[4096];
    snprintf(args, sizeof(args), "collect " GAME " \"--root=%s\" \"--unit-out=%s\"", src, unit);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "collect failed");
    CHECK(strncmp(out, "{\"schema\":1,\"command\":\"collect\"", 31) == 0, "collect's JSON doesn't start with its schema");
    char identity[64];
    snprintf(identity, sizeof(identity), "%s", field(out, "identity_hash"));
    CHECK(strlen(identity) == 32, "collect gave no identity_hash");
    CHECK(strstr(out, "\"unit_size\":131072") != NULL, "collect's unit_size is not the card's");
    CHECK(file_size(unit) == 131072, "the unit file is not the card");
    CHECK(strlen(out) < 4096, "collect printed the unit's bytes");

    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s\" \"--unit-name=" CARD "\" \"--state-out=%s\"",
             dst, unit, state);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "restore failed");
    CHECK(strcmp(field(out, "identity_hash"), identity) == 0, "restore received another identity");
    CHECK(file_size(restored) == 131072, "restore did not write the card");
    CHECK(file_size(state) > 0, "restore wrote no state");

    snprintf(args, sizeof(args), "collect " GAME " \"--root=%s\" \"--state=%s\"", dst, state);
    CHECK(run(cli, args, out, sizeof(out)) == 0, "collect after restore failed");
    CHECK(strcmp(field(out, "identity_hash"), identity) == 0, "the restored card collects to another identity");
    CHECK(strstr(out, "\"changed\":false") != NULL, "the restored card counts as changed");
    CHECK(strstr(out, "\"unit\":null") != NULL, "collect without --unit-out named a unit file");

    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s/missing\"", dst, tmp);
    CHECK(run(cli, args, out, sizeof(out)) != 0, "restore from a missing unit succeeded");
    CHECK(strcmp(field(out, "name"), "io") == 0, "a missing unit is not an io error");

    test_remove_tree(tmp);
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("cli sync: ok\n");
    return 0;
}
