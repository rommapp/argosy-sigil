// SPDX-License-Identifier: MPL-2.0
/* sigil(1) collects a real PS1 card (sample ctr-srm) out of one save folder
 * into a unit file, restores it into an empty one, and collects that back
 * to the same identity. argv[1] is the CLI. */
#include "cli_run.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAMPLE SIGIL_SAVE_FIXTURES "/psx/files/ctr-srm/argosy-latest.srm"
#define CARD   "CTR - Crash Team Racing (USA).srm"
#define GAME   "--platform=psx --id=SCUS-94426 \"--content=CTR - Crash Team Racing (USA).cue\" --core=pcsx_rearmed"

static int g_fails = 0;

#define CHECK(cond, what)                                              \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__, what); \
            g_fails++;                                                 \
        }                                                              \
    } while (0)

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

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: cli_sync <sigil>\n");
        return 1;
    }
    const char *cli = argv[1];
    if (cli_file_size(SAMPLE) != 131072) {
        printf("SKIP: sample ctr-srm missing (%s)\n", SAMPLE);
        return 77;
    }
    char tmp[1024], src[1100], dst[1100], card[1200], unit[1100], state[1100], restored[1200];
    if (test_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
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
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "collect failed");
    CHECK(strncmp(out, "{\"schema\":1,\"command\":\"collect\"", 31) == 0, "collect's JSON doesn't start with its schema");
    char identity[64];
    snprintf(identity, sizeof(identity), "%s", cli_field(out, "identity_hash"));
    CHECK(strlen(identity) == 32, "collect gave no identity_hash");
    CHECK(strstr(out, "\"unit_size\":131072") != NULL, "collect's unit_size is not the card's");
    CHECK(cli_file_size(unit) == 131072, "the unit file is not the card");
    CHECK(strlen(out) < 4096, "collect printed the unit's bytes");

    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s\" \"--unit-name=" CARD "\" \"--state-out=%s\"",
             dst, unit, state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "restore failed");
    CHECK(strcmp(cli_field(out, "identity_hash"), identity) == 0, "restore received another identity");
    CHECK(cli_file_size(restored) == 131072, "restore did not write the card");
    CHECK(cli_file_size(state) > 0, "restore wrote no state");

    snprintf(args, sizeof(args), "collect " GAME " \"--root=%s\" \"--state=%s\"", dst, state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "collect after restore failed");
    CHECK(strcmp(cli_field(out, "identity_hash"), identity) == 0, "the restored card collects to another identity");
    CHECK(strstr(out, "\"changed\":false") != NULL, "the restored card counts as changed");
    CHECK(strstr(out, "\"unit\":null") != NULL, "collect without --unit-out named a unit file");

    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s/missing\"", dst, tmp);
    CHECK(cli_run(cli, args, out, sizeof(out)) != 0, "restore from a missing unit succeeded");
    CHECK(strcmp(cli_field(out, "name"), "io") == 0, "a missing unit is not an io error");

    test_remove_tree(tmp);
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("cli sync: ok\n");
    return 0;
}
