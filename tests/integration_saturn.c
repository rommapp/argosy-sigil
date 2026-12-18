// SPDX-License-Identifier: MPL-2.0
#include "integration_helpers.h"
#include "save_names_check.h"

/* The discs src/save_names.c has rows for, by Redump name, with a save name
 * each writes and the other products that write it too. The id read from
 * the disc has to be one the table gives that name to; for a shared name,
 * the table has to give it to this id and those products together and to
 * neither alone. Each listed disc present is checked, whatever
 * SIGIL_SAMPLE_LIMIT is. */
static const struct { const char *disc; const char *save; const char *with[3]; } NAMED[] = {
    { "Rayman (USA) (R2)", "RAYMAN_NTS1", { NULL } },
    { "Three Dirty Dwarves (USA) (RE)", "THREE_DIRTY", { NULL } },
    { "All-Star Baseball '97 Featuring Frank Thomas (USA)", "DUMMYDAT", { "T-8138H", NULL } },
    { "Battle Arena Toshinden Remix (USA)", "TOSHINDEN__", { NULL } },
    { "BrainDead 13 (USA)", "BRAINDEAD01", { NULL } },
    { "BreakThru! (Japan)", "BRE_THRU_01", { NULL } },
    { "Bug Too! (USA)", "BUG_TOO_SAV", { NULL } },
    { "Burning Rangers (USA)", "B_RANGERS__", { NULL } },
    { "Bust-A-Move 2 - Arcade Edition (USA)", "PB2X_STATUS", { NULL } },
    { "Center Ring Boxing (USA)", "BOXING_____", { "T-6001G", NULL } },
    { "Christmas NiGHTS into Dreams... (USA)", "NIGHTS_GOUR", { "MK-81020", NULL } },
    { "Christmas NiGHTS into Dreams... (USA)", "NIGHTS_XMAS", { NULL } },
    { "Darius II (Europe)", "DAR2_CONFIG", { NULL } },
    { "DragonHeart - Fire & Steel (USA)", "DRAGON_H_", { NULL } },
    { "Final Fight Revenge (Japan)", "F_F_REVENGE", { NULL } },
    { "Frank Thomas Big Hurt Baseball (USA)", "DUMMYDAT", { "T-8150H", NULL } },
    { "Frankenstein - Through the Eyes of the Monster (Europe)", "FRANKENSTN", { NULL } },
    { "G Vector (Japan)", "GVECTOR____", { NULL } },
    { "Gale Racer (Japan) (En,Ja) (1A)", "GALE_RACER_", { NULL } },
    { "Gradius Deluxe Pack (Japan)", "GRADIUS_DP_", { NULL } },
    { "Guardian Heroes (USA)", "GUARDIAN_HE", { NULL } },
    { "Hang-On GP (USA)", "HANGONGP_02", { NULL } },
    { "Hebereke's Popoitto (Europe)", "POPOITTO___", { NULL } },
    { "Highway 2000 (USA)", "HIGHWAY2000", { NULL } },
    { "Keio Flying Squadron 2 (Europe)", "KEIO2______", { NULL } },
    { "King of Boxing, The (Japan)", "BOXING_____", { "T-6005H", NULL } },
    { "Last Gladiators - Digital Pinball (USA) (4S)", "PINBALLS__I", { NULL } },
    { "Legend of Oasis, The (USA)", "OASIS2__SYS", { NULL } },
    { "Legend of Oasis, The (USA)", "OASIS2_SVD0", { NULL } },
    { "Loaded (USA) (En,Fr)", "FILL_HER_UP", { NULL } },
    { "Loaded (USA) (En,Fr)", "FILL_HIM_UP", { NULL } },
    { "Loaded (USA) (En,Fr)", "LOADED___00", { NULL } },
    { "Mansion of Hidden Souls, The (USA)", "MANSION_01", { NULL } },
    { "Mass Destruction (USA)", "DESTRUCTION", { NULL } },
    { "Mega Man X4 (USA)", "MEGAMAN_X4_", { NULL } },
    { "Mighty Hits (Europe)", "MIGHTY_HITS", { NULL } },
    { "Myst (USA)", "SS_MYSTE_00", { NULL } },
    { "NASCAR 98 (USA)", "NASCAR_1998", { NULL } },
    { "NFL Quarterback Club '96 (USA) (5S)", "QTRBCK96SAV", { NULL } },
    { "NFL Quarterback Club 97 (USA)", "QTRBCK97SAV", { NULL } },
    { "NiGHTS into Dreams... (USA) (with 3D Control Pad) (RE)", "NIGHTS___01", { NULL } },
    { "NiGHTS into Dreams... (USA) (with 3D Control Pad) (RE)", "NIGHTS_GOUR", { "MK-81067", NULL } },
    { "Panzer Dragoon II Zwei (USA)", "PANDRA_ZWEI", { NULL } },
    { "Parodius (Europe)", "PARODIUS___", { NULL } },
    { "Pro-Pinball (USA)", "P_P_THE_WEB", { NULL } },
    { "Quake (USA)", "LOBOQUAKE__", { NULL } },
    { "Race Drivin' (Japan) (2M)", "RACE_DRIVIN", { NULL } },
    { "Real Bout Garou Densetsu Special (Japan) (Rev A)", "REALBOUT_SP", { NULL } },
    { "Road & Track Presents - The Need for Speed (USA)", "NFS______00", { NULL } },
    { "Road Rash (USA)", "ROADRASH001", { NULL } },
    { "Robo Pit (USA)", "ROBO_PIT___", { NULL } },
    { "Robo Pit (USA)", "TEST_PIT___", { NULL } },
    { "Samurai Spirits - Amakusa Kourin (Japan) (En,Ja,Es,Pt)", "SAMSUPI_AMA", { NULL } },
    { "Shanghai - Triple-Threat (USA)", "SHANG_TH_01", { NULL } },
    { "Shockwave Assault (USA)", "SHOCKWAVE__", { NULL } },
    { "Spot Goes to Hollywood (USA)", "_SPOT_G_T_H", { NULL } },
    { "Street Fighter - The Movie (USA)", "ACC_SFTM_01", { NULL } },
    { "Thunderstrike 2 (USA) (Rev A)", "THUNDER2_02", { NULL } },
    { "Tomb Raider (USA)", "TOMBRAIDER_", { NULL } },
    { "Virtua Cop (USA) (8S, 12S)", "VIRTUACOP_1", { NULL } },
    { "Virtua Cop 2 (USA)", "VIRTUACOP_2", { NULL } },
    { "Virtua Fighter Kids (USA)", "VF_KIDS_AJO", { NULL } },
    { "Virtual Golf (Europe)", "VIRTUALGOLF", { NULL } },
    { "VR Golf '97 (USA)", "ACTUAGOLFVL", { NULL } },
    { "VR Golf '97 (USA)", "VRGOLFGAME", { NULL } },
    { "VR Golf '97 (USA)", "VRGOLFPLAY", { NULL } },
    { "Winter Heat (USA)", "WINTER_HEAT", { NULL } },
    { "Worldwide Soccer - Sega International Victory Goal Edition (USA) (RE)", "VICTORYG", { NULL } },
    { "Worldwide Soccer '98 (USA) (En,Fr,Es)", "WWS98___", { NULL } },
    { "Zap! Snowboarding Trix (Japan)", "ZAP_SNOW_00", { NULL } },
};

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
    fprintf(stdout, "  ok  %s -> %s\n", name, r.title_id);
    return 0;
}

/* Failures among the listed discs present; `checked` counts the discs read. */
static int check_named(const char *rom_dir, int *checked) {
    int failed = 0;
    for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/saturn/%s.chd", rom_dir, NAMED[i].disc);
        FILE *fp = test_fopen(path, "rb");
        if (!fp) continue;
        fclose(fp);
        sigil_result r = { 0 };
        int rc = sigil_extract_from_path(path, SIGIL_PLATFORM_SATURN, NULL, &r);
        if (rc != SIGIL_OK || !named_rows_hold("saturn", r.title_id, NAMED[i].save, NAMED[i].with)) {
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
    if (build_subdir(rom_dir, "saturn", path) != 0) return 1;
    const char *exts[] = { "chd", "iso", "cue", NULL };
    walk_stats st = walk_tree(path, check, exts);
    int named = 0;
    int named_failed = check_named(rom_dir, &named);
    fprintf(stdout, "Saturn: processed=%d passed=%d failed=%d save-name checks=%d failed=%d\n", st.processed,
            st.passed, st.failed, named, named_failed);
    if (st.processed == 0) { fprintf(stderr, "no Saturn samples\n"); return TEST_SKIP; }
    return st.failed || named_failed ? 1 : 0;
}
