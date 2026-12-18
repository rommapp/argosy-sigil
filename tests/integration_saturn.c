// SPDX-License-Identifier: MPL-2.0
#include "integration_helpers.h"
#include "sigil_internal.h"

/* Discs whose save names src/save_names.c lists, by the start of their
 * Redump name: the id read from the disc has to be one the table pairs
 * with that name. */
static const struct { const char *disc; const char *save; } NAMED[] = {
    { "Rayman (USA)", "RAYMAN_NTS" },
    { "Panzer Dragoon II Zwei (USA)", "PANDRA_ZWEI" },
    { "Three Dirty Dwarves (USA)", "THREE_DIRTY" },
    { "Burning Rangers (USA)", "B_RANGERS__" },
    { "Guardian Heroes (USA)", "GUARDIAN_HE" },
};

static int g_named;

static bool is_product_number(const char *id) {
    if (!id[0]) return false;
    for (const char *p = id; *p; p++) {
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-')) return false;
    }
    return true;
}

static int check(const char *path, const char *name) {
    sigil_result r;
    int rc = sigil_extract_from_path(path, SIGIL_PLATFORM_SATURN, NULL, &r);
    if (rc != SIGIL_OK) {
        fprintf(stderr, "  FAIL %s: %s\n", name, sigil_strerror(rc));
        return -1;
    }
    if (r.source != SIGIL_SOURCE_BINARY || !is_product_number(r.title_id) || strcmp(r.raw_serial, r.title_id) != 0) {
        fprintf(stderr, "  FAIL %s: source=%d title_id='%s' raw='%s'\n", name, r.source, r.title_id, r.raw_serial);
        return -1;
    }
    sigil_result known;
    if (sigil_result_from_id(SIGIL_PLATFORM_SATURN, r.title_id, &known) != SIGIL_OK
        || strcmp(known.title_id, r.title_id) != 0 || strcmp(known.save_id, r.save_id) != 0
        || known.usage != r.usage) {
        fprintf(stderr, "  FAIL %s: sigil_result_from_id doesn't take '%s' back\n", name, r.title_id);
        return -1;
    }
    for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); i++) {
        if (strncmp(name, NAMED[i].disc, strlen(NAMED[i].disc)) != 0) continue;
        const char *ids[] = { r.title_id };
        if (!sigil_save_names_match(sigil_save_name_table, sigil_save_name_table_count, "saturn", NAMED[i].save, ids,
                                    1)) {
            fprintf(stderr, "  FAIL %s: the save-name table doesn't give %s to '%s'\n", name, NAMED[i].save,
                    r.title_id);
            return -1;
        }
        g_named++;
    }
    fprintf(stdout, "  ok  %s -> %s\n", name, r.title_id);
    return 0;
}

int main(void) {
    const char *rom_dir = get_rom_dir();
    if (!rom_dir) { fprintf(stderr, "SIGIL_ROM_DIR not set; skipping\n"); return TEST_SKIP; }
    char path[512];
    if (build_subdir(rom_dir, "saturn", path) != 0) return 1;
    const char *exts[] = { "chd", "iso", "cue", NULL };
    walk_stats st = walk_tree(path, check, exts);
    fprintf(stdout, "Saturn: processed=%d passed=%d failed=%d save-name checks=%d\n", st.processed, st.passed,
            st.failed, g_named);
    if (st.processed == 0) { fprintf(stderr, "no Saturn samples\n"); return TEST_SKIP; }
    return st.failed ? 1 : 0;
}
