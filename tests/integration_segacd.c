// SPDX-License-Identifier: MPL-2.0
#include "integration_helpers.h"
#include "sigil_internal.h"

/* Discs whose save names src/save_names.c lists, by the start of their
 * Redump name: the id read from the disc has to be one the table pairs
 * with that name. */
static const struct { const char *disc; const char *save; } NAMED[] = {
    { "Dark Wizard - Yomigaeri Shiyami no Madoushi (Japan)", "DW__DATA_" },
};

static int g_named;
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
    for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); i++) {
        if (strncmp(name, NAMED[i].disc, strlen(NAMED[i].disc)) != 0) continue;
        const char *ids[] = { r.title_id };
        if (!sigil_save_names_match(sigil_save_name_table, sigil_save_name_table_count, "segacd", NAMED[i].save, ids,
                                    1)) {
            fprintf(stderr, "  FAIL %s: the save-name table doesn't give %s to '%s'\n", name, NAMED[i].save,
                    r.title_id);
            return -1;
        }
        g_named++;
    }
    fprintf(stdout, "  ok  %s -> %s (%s)\n", name, r.title_id, r.raw_serial);
    return 0;
}

int main(void) {
    const char *rom_dir = get_rom_dir();
    if (!rom_dir) { fprintf(stderr, "SIGIL_ROM_DIR not set; skipping\n"); return TEST_SKIP; }
    char path[512];
    if (build_subdir(rom_dir, "segacd", path) != 0) return 1;
    const char *exts[] = { "chd", "iso", "cue", NULL };
    walk_stats st = walk_tree(path, check, exts);
    fprintf(stdout, "Sega CD: processed=%d passed=%d failed=%d absent=%d save-name checks=%d\n", st.processed,
            st.passed, st.failed, g_absent, g_named);
    if (st.processed == g_absent) { fprintf(stderr, "no Sega CD samples\n"); return TEST_SKIP; }
    return st.failed ? 1 : 0;
}
