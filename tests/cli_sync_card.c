// SPDX-License-Identifier: MPL-2.0
/* sigil(1) over a synthetic PS1 card: collect writes the unit and the state,
 * restore puts the card into an empty save folder, a collect of it is
 * unchanged, and a restore over a save changed since then refuses with the
 * conflict error object and writes no state. argv[1] is the CLI. */
#include "cli_run.h"
#include "ps1_card_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CARD "Chrono Cross (USA).srm"
#define GAME "--platform=psx --id=SLUS-01041 \"--content=Chrono Cross (USA).cue\" --core=pcsx_rearmed"

static int g_fails = 0;

#define CHECK(cond, what)                                                  \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __func__, __LINE__, what); \
            g_fails++;                                                     \
        }                                                                  \
    } while (0)

static bool write_card(const char *path, uint8_t seed) {
    static uint8_t card[PS1_FIXTURE_CARD_SIZE];
    ps1_fixture_card(card, "BASLUSP01041CROSS", 2, seed);
    FILE *f = test_fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(card, 1, sizeof(card), f) == sizeof(card);
    return fclose(f) == 0 && ok;
}

static bool starts_with(const char *json, const char *command) {
    char head[128];
    snprintf(head, sizeof(head), "{\"schema\":1,\"command\":\"%s\",", command);
    return strncmp(json, head, strlen(head)) == 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: cli_sync_card <sigil>\n");
        return 1;
    }
    const char *cli = argv[1];
    char tmp[1024], src[1100], dst[1100], unit[1100], state[1100], refused_state[1100], restored[1200], card[1200];
    if (test_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    snprintf(src, sizeof(src), "%s/src", tmp);
    snprintf(dst, sizeof(dst), "%s/dst", tmp);
    snprintf(card, sizeof(card), "%s/" CARD, src);
    snprintf(unit, sizeof(unit), "%s/unit.srm", tmp);
    snprintf(state, sizeof(state), "%s/state", tmp);
    snprintf(refused_state, sizeof(refused_state), "%s/refused-state", tmp);
    snprintf(restored, sizeof(restored), "%s/" CARD, dst);
    test_make_dir(src);
    CHECK(write_card(card, 0), "could not write the card");

    static char out[65536];
    char args[4096];
    snprintf(args, sizeof(args), "collect " GAME " \"--root=%s\" \"--unit-out=%s\" \"--state-out=%s\"", src, unit, state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "collect failed");
    CHECK(starts_with(out, "collect"), "collect's JSON doesn't start with its schema and command");
    char identity[64];
    snprintf(identity, sizeof(identity), "%s", cli_field(out, "identity_hash"));
    CHECK(strlen(identity) == 32, "collect gave no identity_hash");
    CHECK(strstr(out, "\"changed\":true") != NULL, "a first collect is not a change");
    CHECK(strstr(out, "\"unit_size\":131072") != NULL, "collect's unit_size is not the card's");
    CHECK(cli_file_size(unit) == PS1_FIXTURE_CARD_SIZE, "the unit file is not the card");
    CHECK(strstr(out, "\"state\":null") == NULL, "collect named no state file");
    CHECK(cli_file_size(state) > 0, "collect wrote no state");
    test_remove_file(state);

    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s\" \"--state-out=%s\"", dst, unit, state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "restore failed");
    CHECK(starts_with(out, "restore"), "restore's JSON doesn't start with its schema and command");
    CHECK(strcmp(cli_field(out, "identity_hash"), identity) == 0, "restore received another identity");
    CHECK(strstr(out, "\"error\"") == NULL, "a restore that succeeded holds an error");
    CHECK(cli_file_size(restored) == PS1_FIXTURE_CARD_SIZE, "restore did not write the card");
    CHECK(cli_file_size(state) > 0, "restore wrote no state");

    snprintf(args, sizeof(args), "collect " GAME " \"--root=%s\" \"--state=%s\"", dst, state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "collect after restore failed");
    CHECK(strcmp(cli_field(out, "identity_hash"), identity) == 0, "the restored card collects to another identity");
    CHECK(strstr(out, "\"changed\":false") != NULL, "the restored card counts as changed");

    CHECK(write_card(restored, 1), "could not change the restored card");
    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s\" \"--state=%s\" \"--state-out=%s\"", dst,
             unit, state, refused_state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 1, "a restore over a changed save didn't exit 1");
    CHECK(starts_with(out, "restore"), "the refusal's JSON doesn't start with its schema and command");
    CHECK(strstr(out, "\"error\":{\"code\":") != NULL, "the refusal holds no error object");
    CHECK(strcmp(cli_field(out, "name"), "conflict") == 0, "a restore over a changed save is not a conflict");
    CHECK(strlen(cli_field(out, "message")) > 0, "the refusal has no message");
    CHECK(cli_file_size(refused_state) < 0, "a refused restore wrote a state");

    snprintf(args, sizeof(args), "restore " GAME " \"--root=%s\" \"--unit=%s\" \"--state=%s\" \"--state-out=%s\" --overwrite-local",
             dst, unit, state, refused_state);
    CHECK(cli_run(cli, args, out, sizeof(out)) == 0, "a restore the user chose failed");
    CHECK(cli_file_size(refused_state) > 0, "a restore the user chose wrote no state");

    test_remove_tree(tmp);
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("cli sync card: ok\n");
    return 0;
}
