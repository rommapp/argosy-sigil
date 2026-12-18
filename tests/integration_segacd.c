// SPDX-License-Identifier: MPL-2.0
#include "integration_helpers.h"
#include "save_names_check.h"

/* The discs src/save_names.c has rows for, by Redump name, with a save name
 * each writes and the other products that write it too. The id read from
 * the disc has to be one the table gives that name to; for a shared name,
 * the table has to give it to this id and those products together and to
 * neither alone. Each listed set present is checked, whatever
 * SIGIL_SAMPLE_LIMIT is. */
static const struct { const char *disc; const char *save; const char *with[3]; } NAMED[] = {
    { "Adventures of Willy Beamish, The (USA)", "WILLYB__000", { NULL } },
    { "Annett Futatabi (Japan)", "AISLE_LORD_", { "T-32074", "T-141014", NULL } },
    { "Dark Wizard - Yomigaeri Shiyami no Madoushi (Japan)", "DW__DATA_01", { NULL } },
    { "Devastator (Japan)", "AISLE_LORD_", { "T-32104", "T-141014", NULL } },
    { "Dungeon Explorer (USA)", "BACKUP_DBG0", { NULL } },
    { "Dungeon Explorer (USA)", "DUN_EXPL_00", { NULL } },
    { "FIFA International Soccer (USA)", "FIFASOCCD94", { NULL } },
    { "Game no Kandume Vol. 1 (Japan)", "KAN_FLICKY_", { NULL } },
    { "Game no Kandume Vol. 1 (Japan)", "KAN_PYRAMID", { NULL } },
    { "Heavenly Symphony - Formula One World Championship 1993 (Japan)", "F1_HEAVENLY", { NULL } },
    { "Joe Montana's NFL Football (USA)", "JOE1_CD_001", { NULL } },
    { "Kamen Rider ZO (Japan)", "AISLE_LORD_", { "T-32104", "T-32074", NULL } },
    { "Mighty Morphin Power Rangers (USA)", "POWER_RANGR", { NULL } },
    { "Mortal Kombat Kanzenban (Japan)", "MORT_KOMBAT", { NULL } },
    { "Record of Lodoss War (Japan)", "LODOSS_SAVE", { NULL } },
    { "Rise of the Dragon - A Blade Hunter Mystery (Japan)", "SEGA_RISE_1", { NULL } },
    { "Rise of the Dragon (USA) (RE)", "SEGAUSRISE1", { NULL } },
};

static int g_absent;

/* A sheet whose data track file isn't beside it: a set that kept the sheet
 * and not the tracks, which no reader could identify. */
static bool track_absent(const char *path) {
    char ext[16];
    ext_of(path, ext);
    char track[1024];
    if (strcmp(ext, "cue") != 0 || sigil_sheet_data_track(path, false, track, sizeof(track)) != SIGIL_OK) return false;
    FILE *fp = test_fopen(track, "rb");
    if (fp) fclose(fp);
    return fp == NULL;
}

static int check(const char *path, const char *name) {
    sigil_result r;
    int rc = sigil_extract_from_path(path, SIGIL_PLATFORM_SEGACD, NULL, &r);
    if (rc != SIGIL_OK) {
        if (track_absent(path)) {
            g_absent++;
            fprintf(stdout, "  --  %s: data track absent\n", name);
            return 0;
        }
        fprintf(stderr, "  FAIL %s: %s\n", name, sigil_strerror(rc));
        return -1;
    }
    if (r.source != SIGIL_SOURCE_BINARY || !r.title_id[0] || strchr(r.title_id, ' ')
        || strncmp(r.raw_serial, "GM ", 3) != 0) {
        fprintf(stderr, "  FAIL %s: source=%d title_id='%s' raw='%s'\n", name, r.source, r.title_id, r.raw_serial);
        return -1;
    }
    sigil_result known;
    if (sigil_result_from_id(SIGIL_PLATFORM_SEGACD, r.title_id, &known) != SIGIL_OK
        || strcmp(known.title_id, r.title_id) != 0 || strcmp(known.save_id, r.save_id) != 0
        || known.usage != r.usage) {
        fprintf(stderr, "  FAIL %s: sigil_result_from_id doesn't take '%s' back\n", name, r.title_id);
        return -1;
    }
    fprintf(stdout, "  ok  %s -> %s (%s)\n", name, r.title_id, r.raw_serial);
    return 0;
}

/* Failures among the listed sets present; `checked` counts the sets read. */
static int check_named(const char *rom_dir, int *checked) {
    int failed = 0;
    for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/segacd/%s/%s.cue", rom_dir, NAMED[i].disc, NAMED[i].disc);
        FILE *fp = test_fopen(path, "rb");
        if (!fp) continue;
        fclose(fp);
        sigil_result r = { 0 };
        int rc = sigil_extract_from_path(path, SIGIL_PLATFORM_SEGACD, NULL, &r);
        if (rc != SIGIL_OK || !named_rows_hold("segacd", r.title_id, NAMED[i].save, NAMED[i].with)) {
            fprintf(stderr, "  FAIL %s: the save-name table doesn't give %s to '%s' as listed\n", NAMED[i].disc,
                    NAMED[i].save, r.title_id);
            failed++;
        }
        (*checked)++;
    }
    return failed;
}

int main(void) {
    const char *rom_dir = get_rom_dir();
    if (!rom_dir) { fprintf(stderr, "SIGIL_ROM_DIR not set; skipping\n"); return TEST_SKIP; }
    char path[512];
    if (build_subdir(rom_dir, "segacd", path) != 0) return 1;
    const char *exts[] = { "chd", "iso", "cue", NULL };
    walk_stats st = walk_tree(path, check, exts);
    int named = 0;
    int named_failed = check_named(rom_dir, &named);
    fprintf(stdout, "Sega CD: processed=%d passed=%d failed=%d absent=%d save-name checks=%d failed=%d\n",
            st.processed, st.passed, st.failed, g_absent, named, named_failed);
    if (st.processed == g_absent) { fprintf(stderr, "no Sega CD samples\n"); return TEST_SKIP; }
    return st.failed || named_failed ? 1 : 0;
}
