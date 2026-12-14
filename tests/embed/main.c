// SPDX-License-Identifier: MPL-2.0
#include <stdio.h>
#include <string.h>

#include <zlib.h>

#include "sigil.h"

int main(void) {
    int failures = 0;

    if (strcmp(zlibVersion(), ZLIB_VERSION) != 0) {
        fprintf(stderr, "zlibVersion() is %s, the system zlib.h is %s: "
                        "the application's zlib calls reach sigil's copy\n",
                zlibVersion(), ZLIB_VERSION);
        failures++;
    }

    static const char check[] = "123456789";
    uLong crc = crc32(crc32(0L, Z_NULL, 0), (const Bytef *)check, (uInt)strlen(check));
    if (crc != 0xCBF43926UL) {
        fprintf(stderr, "crc32(\"123456789\") is %08lx, expected cbf43926\n", crc);
        failures++;
    }

    const char *version = sigil_version();
    if (version == NULL || version[0] == '\0') {
        fprintf(stderr, "sigil_version() is empty\n");
        failures++;
    }

    const char *slug = sigil_platform_to_slug(sigil_platform_from_slug("psx"));
    if (slug == NULL || strcmp(slug, "psx") != 0) {
        fprintf(stderr, "the psx slug did not round-trip through sigil\n");
        failures++;
    }

    if (failures == 0)
        printf("ok: zlib %s, sigil %s\n", zlibVersion(), version);
    return failures == 0 ? 0 : 1;
}
