// SPDX-License-Identifier: MPL-2.0
#include "sigil.h"
#include <stdio.h>
#include <string.h>

/* An id the caller holds gives what the same id in a file name gives
 * (tests/unit_filename.c), marked as the caller's. */
static int expect(sigil_platform platform, const char *id, const char *want_title,
                  const char *want_serial, const char *want_save, sigil_usage want_usage,
                  const char *label) {
    sigil_result r;
    memset(&r, 0xAB, sizeof(r));
    int rc = sigil_result_from_id(platform, id, &r);
    if (rc != SIGIL_OK || r.source != SIGIL_SOURCE_ID || r.platform != platform
        || r.struct_version != SIGIL_RESULT_V4 || strcmp(r.title_id, want_title) != 0
        || strcmp(r.raw_serial, want_serial) != 0 || strcmp(r.save_id, want_save) != 0
        || r.usage != want_usage) {
        fprintf(stderr, "FAIL %s: rc=%d source=%d platform=%d title_id='%s' raw_serial='%s' save_id='%s' usage=%d\n",
                label, rc, (int)r.source, (int)r.platform, rc == SIGIL_OK ? r.title_id : "",
                rc == SIGIL_OK ? r.raw_serial : "", rc == SIGIL_OK ? r.save_id : "", (int)r.usage);
        return 1;
    }
    printf("ok %s -> %s\n", label, r.save_id);
    return 0;
}

static int refuse(sigil_platform platform, const char *id, int want_rc, const char *label) {
    sigil_result r;
    memset(&r, 0, sizeof(r));
    int rc = sigil_result_from_id(platform, id, &r);
    if (rc != want_rc || r.title_id[0] != '\0') {
        fprintf(stderr, "FAIL %s: rc=%d (want %d) title_id='%s'\n", label, rc, want_rc, r.title_id);
        return 1;
    }
    printf("ok %s: %s\n", label, sigil_strerror(rc));
    return 0;
}

int main(void) {
    int failures = 0;

    failures += expect(SIGIL_PLATFORM_PS2, "SLUS-20152", "SLUS-20152", "SLUS-20152", "BASLUS-20152",
                       SIGIL_USAGE_FOLDER_PREFIX, "ps2");
    failures += expect(SIGIL_PLATFORM_PSX, "SCUS-94228", "SCUS-94228", "SCUS-94228", "SCUS-94228",
                       SIGIL_USAGE_FILE_PREFIX, "psx");
    failures += expect(SIGIL_PLATFORM_PSP, "ULUS10335", "ULUS10335", "ULUS10335", "ULUS10335",
                       SIGIL_USAGE_FOLDER_PREFIX, "psp");
    failures += expect(SIGIL_PLATFORM_PS3, "BLUS31426", "BLUS31426", "BLUS31426", "BLUS31426",
                       SIGIL_USAGE_FOLDER_PREFIX, "ps3");
    failures += expect(SIGIL_PLATFORM_PSVITA, "PCSE00123", "PCSE00123", "PCSE00123", "PCSE00123",
                       SIGIL_USAGE_FOLDER_EXACT, "psvita");
    failures += expect(SIGIL_PLATFORM_SWITCH, "0100152000023001", "0100152000022000", "0100152000023001",
                       "0100152000022000", SIGIL_USAGE_FOLDER_EXACT, "switch dlc saves under its game");
    failures += expect(SIGIL_PLATFORM_3DS, "0004000000030800", "0004000000030800", "0004000000030800",
                       "00040000/00030800", SIGIL_USAGE_FOLDER_SPLIT, "3ds");
    failures += expect(SIGIL_PLATFORM_3DS, "00030800", "00030800", "00030800", "",
                       SIGIL_USAGE_FOLDER_SPLIT, "3ds low half names no save location");
    failures += expect(SIGIL_PLATFORM_WIIU, "000500001010EC00", "1010EC00", "000500001010EC00",
                       "00050000/1010ec00", SIGIL_USAGE_FOLDER_SPLIT, "wiiu");
    failures += expect(SIGIL_PLATFORM_WII, "RMCE", "524D4345", "RMCE", "524d4345",
                       SIGIL_USAGE_FOLDER_EXACT, "wii");
    failures += expect(SIGIL_PLATFORM_GAMECUBE, "GZLE", "475A4C45", "GZLE", "GZLE",
                       SIGIL_USAGE_FILE_PREFIX, "gamecube");
    failures += expect(SIGIL_PLATFORM_PS2, "slus-20152", "SLUS-20152", "SLUS-20152", "BASLUS-20152",
                       SIGIL_USAGE_FOLDER_PREFIX, "lowercase id");
    failures += expect(SIGIL_PLATFORM_WIIU, "000500001010ec00", "1010EC00", "000500001010EC00",
                       "00050000/1010ec00", SIGIL_USAGE_FOLDER_SPLIT, "lowercase hex");

    failures += refuse(SIGIL_PLATFORM_AUTO, "SLUS-20152", SIGIL_ERR_UNKNOWN_PLATFORM, "no platform named");
    failures += refuse(SIGIL_PLATFORM_GB, "SLUS-20152", SIGIL_ERR_NOT_FOUND, "a platform with no id pattern");
    failures += refuse(SIGIL_PLATFORM_DREAMCAST, "T-8101N", SIGIL_ERR_NOT_FOUND, "dreamcast has no id pattern");
    failures += refuse(SIGIL_PLATFORM_PS3, "SLUS-20152", SIGIL_ERR_NOT_FOUND, "another console's serial");
    failures += refuse(SIGIL_PLATFORM_PS2, "SLUS-20152X", SIGIL_ERR_NOT_FOUND, "an id that only contains one");
    failures += refuse(SIGIL_PLATFORM_PS2, "XSLUS-20152", SIGIL_ERR_NOT_FOUND, "an id that only ends with one");
    failures += refuse(SIGIL_PLATFORM_PSP, "ULUS10335ULUS10335", SIGIL_ERR_NOT_FOUND, "two ids");
    failures += refuse(SIGIL_PLATFORM_PS2, "[SLUS-20152]", SIGIL_ERR_NOT_FOUND, "an id in brackets");
    failures += refuse(SIGIL_PLATFORM_PS2, "SLUS-20152 ", SIGIL_ERR_NOT_FOUND, "an id with a space");
    failures += refuse(SIGIL_PLATFORM_GAMECUBE, "GZLE01", SIGIL_ERR_NOT_FOUND, "a gamecube id with its maker code");
    failures += refuse(SIGIL_PLATFORM_SWITCH, "0004000000030800", SIGIL_ERR_NOT_FOUND, "a 3ds id named switch");
    failures += refuse(SIGIL_PLATFORM_PS2, "", SIGIL_ERR_NOT_FOUND, "an empty id");
    failures += refuse(SIGIL_PLATFORM_PS2, "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", SIGIL_ERR_NOT_FOUND, "an id too long");
    failures += refuse(SIGIL_PLATFORM_PS2, NULL, SIGIL_ERR_INVALID_ARG, "no id");
    if (sigil_result_from_id(SIGIL_PLATFORM_PS2, "SLUS-20152", NULL) != SIGIL_ERR_INVALID_ARG) {
        fprintf(stderr, "FAIL no result: rc not INVALID_ARG\n");
        failures++;
    }

    if (failures) {
        fprintf(stderr, "unit_result_from_id: %d failed\n", failures);
        return 1;
    }
    printf("ok unit_result_from_id\n");
    return 0;
}
