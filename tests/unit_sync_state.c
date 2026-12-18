// SPDX-License-Identifier: MPL-2.0
/* Moving a game's state records from one key to another (sync_state.c):
 * its synced and restored records and the owner records naming it move,
 * profile areas only where asked, and nothing of another game's moves. */
#include "sync_internal.h"
#include <stdio.h>

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

static const char BEFORE[] =
    "sigil-state 1\n"
    "synced\tsaturn/mednafen_saturn/Game\tAAA\n"
    "restored\tsaturn/mednafen_saturn/Game\tBBB\tAAA\n"
    "synced\tsaturn/mednafen_saturn/Game#account\tCCC\n"
    "synced\tsaturn/mednafen_saturn/Game@01%09#account\tDDD\n"
    "synced\tsaturn/mednafen_saturn/Game 2\tEEE\n"
    "owner\tsaturn/mednafen_saturn/shared.bkr\tSAVE_A\tsaturn/mednafen_saturn/Game\n"
    "owner\tsaturn/mednafen_saturn/shared.bkr\tSAVE_B\tsaturn/mednafen_saturn/Game 2\n"
    "seen\tsaturn/mednafen_saturn/Game\tFFF\n"
    "unknown\tsaturn/mednafen_saturn/Game\tGGG\n";

static const char AFTER_GAME[] =
    "sigil-state 1\n"
    "synced\tsaturn/mednafen_saturn/T-1\tAAA\n"
    "restored\tsaturn/mednafen_saturn/T-1\tBBB\tAAA\n"
    "synced\tsaturn/mednafen_saturn/Game#account\tCCC\n"
    "synced\tsaturn/mednafen_saturn/Game@01%09#account\tDDD\n"
    "synced\tsaturn/mednafen_saturn/Game 2\tEEE\n"
    "owner\tsaturn/mednafen_saturn/shared.bkr\tSAVE_A\tsaturn/mednafen_saturn/T-1\n"
    "owner\tsaturn/mednafen_saturn/shared.bkr\tSAVE_B\tsaturn/mednafen_saturn/Game 2\n"
    "seen\tsaturn/mednafen_saturn/Game\tFFF\n"
    "unknown\tsaturn/mednafen_saturn/Game\tGGG\n";

static const char AFTER_AREAS[] =
    "sigil-state 1\n"
    "synced\tsaturn/mednafen_saturn/T-1\tAAA\n"
    "restored\tsaturn/mednafen_saturn/T-1\tBBB\tAAA\n"
    "synced\tsaturn/mednafen_saturn/T-1#account\tCCC\n"
    "synced\tsaturn/mednafen_saturn/T-1@01%09#account\tDDD\n"
    "synced\tsaturn/mednafen_saturn/Game 2\tEEE\n"
    "owner\tsaturn/mednafen_saturn/shared.bkr\tSAVE_A\tsaturn/mednafen_saturn/T-1\n"
    "owner\tsaturn/mednafen_saturn/shared.bkr\tSAVE_B\tsaturn/mednafen_saturn/Game 2\n"
    "seen\tsaturn/mednafen_saturn/Game\tFFF\n"
    "unknown\tsaturn/mednafen_saturn/Game\tGGG\n";

static void check_rekey(const char *where, bool areas, const char *want) {
    sigil_sync_state s;
    uint8_t *blob = NULL;
    size_t len = 0;
    if (sigil_sync_state_parse(&s, (const uint8_t *)BEFORE, strlen(BEFORE)) != SIGIL_OK ||
        sigil_sync_state_rekey(&s, "saturn/mednafen_saturn/Game", "saturn/mednafen_saturn/T-1", areas) != SIGIL_OK ||
        sigil_sync_state_blob(&s, &blob, &len) != SIGIL_OK) {
        fail(where, "rekey failed");
    } else if (len != strlen(want) || memcmp(blob, want, len) != 0) {
        fail(where, "the records moved aren't exactly the game's");
        fprintf(stderr, "%.*s", (int)len, (const char *)blob);
    }
    free(blob);
    sigil_sync_state_free(&s);
}

static void check_has_game(void) {
    sigil_sync_state s;
    if (sigil_sync_state_parse(&s, (const uint8_t *)BEFORE, strlen(BEFORE)) != SIGIL_OK) { fail("has game", "parse failed"); return; }
    struct { const char *key; bool areas; bool want; } CASES[] = {
        { "saturn/mednafen_saturn/Game", false, true },
        { "saturn/mednafen_saturn/Game 2", false, true },
        { "saturn/mednafen_saturn/Gam", true, false },
        { "saturn/mednafen_saturn/shared.bkr", false, false },
        { "saturn/mednafen_saturn/Game#account", false, true },
    };
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        if (sigil_sync_state_has_game(&s, CASES[i].key, CASES[i].areas) != CASES[i].want) fail("has game", CASES[i].key);
    }
    static const char ONLY_OWNER[] = "sigil-state 1\nowner\tv\tSAVE\tsaturn/mednafen_saturn/T-1\n";
    sigil_sync_state o;
    if (sigil_sync_state_parse(&o, (const uint8_t *)ONLY_OWNER, strlen(ONLY_OWNER)) != SIGIL_OK ||
        sigil_sync_state_has_game(&o, "saturn/mednafen_saturn/T-1", false)) {
        fail("has game", "an owner record another game's collect wrote counts as the game's records");
    }
    sigil_sync_state_free(&o);
    sigil_sync_state_free(&s);
}

int main(void) {
    check_rekey("rekey", false, AFTER_GAME);
    check_rekey("rekey with areas", true, AFTER_AREAS);
    check_has_game();
    printf("sync state: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
