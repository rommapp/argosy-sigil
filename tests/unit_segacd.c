// SPDX-License-Identifier: MPL-2.0
#include "sigil.h"
#include <stdio.h>
#include <string.h>

#define SECTOR 2048

typedef struct { const uint8_t *buf; size_t len; } mem_ctx;

static int mem_read(void *ctx, uint64_t off, void *buf, size_t len) {
    mem_ctx *m = (mem_ctx *)ctx;
    if (off >= m->len) return 0;
    size_t avail = m->len - (size_t)off;
    size_t n = len < avail ? len : avail;
    memcpy(buf, m->buf + off, n);
    return (int)n;
}
static int64_t mem_size(void *ctx) { return (int64_t)((mem_ctx *)ctx)->len; }

static int g_fails = 0;

/* The data track's first sector: the disc id at 0x00, then a Mega Drive
 * header from 0x100 whose 16 bytes at 0x180 hold the type and product. */
static void write_header(uint8_t *s, const char *magic, const char type_product[16]) {
    memset(s, 0, SECTOR);
    memcpy(s, magic, 14);
    memcpy(s + 0x100, "SEGA MEGA DRIVE ", 16);
    memcpy(s + 0x180, type_product, 16);
}

static int extract(const uint8_t *s, sigil_platform hint, sigil_result *r) {
    mem_ctx ctx = { s, SECTOR };
    sigil_io io = { mem_read, mem_size, NULL, &ctx };
    sigil_options opts = { 0 };
    return sigil_extract_from_io(&io, "game.cue", hint, &opts, r);
}

static void expect_id(const char type_product[16], const char *want_id, const char *want_raw, const char *label) {
    uint8_t s[SECTOR];
    write_header(s, "SEGADISCSYSTEM", type_product);
    sigil_result r;
    int rc = extract(s, SIGIL_PLATFORM_SEGACD, &r);
    if (rc != SIGIL_OK || strcmp(r.title_id, want_id) != 0 || strcmp(r.raw_serial, want_raw) != 0
        || strcmp(r.save_id, want_id) != 0 || r.platform != SIGIL_PLATFORM_SEGACD
        || r.usage != SIGIL_USAGE_FILE_PREFIX || r.source != SIGIL_SOURCE_BINARY) {
        fprintf(stderr, "FAIL %s: rc=%d title_id='%s' raw='%s' save_id='%s' platform=%d\n", label, rc,
                r.title_id, r.raw_serial, r.save_id, (int)r.platform);
        g_fails++;
    }
}

static void expect_reject(const char *magic, const char type_product[16], const char *label) {
    uint8_t s[SECTOR];
    write_header(s, magic, type_product);
    sigil_result r;
    if (extract(s, SIGIL_PLATFORM_SEGACD, &r) == SIGIL_OK) {
        fprintf(stderr, "FAIL %s: accepted title_id='%s'\n", label, r.title_id);
        g_fails++;
    }
}

int main(void) {
    const char *aliases[] = { "segacd", "scd", "sega_cd", "sega-cd", "mega_cd", "mega-cd", "megacd" };
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++) {
        if (sigil_platform_from_slug(aliases[i]) != SIGIL_PLATFORM_SEGACD) {
            fprintf(stderr, "FAIL slug: %s does not resolve to segacd\n", aliases[i]);
            g_fails++;
        }
    }
    if (strcmp(sigil_platform_to_slug(SIGIL_PLATFORM_SEGACD), "segacd") != 0) {
        fprintf(stderr, "FAIL slug: SEGACD is not segacd\n");
        g_fails++;
    }

    expect_id("GM G-6005  -00\0\0", "G-6005-00", "GM G-6005  -00", "spaces inside the product");
    expect_id("GM  G-6034- 00  ", "G-6034-00", "GM  G-6034- 00", "a space after the dash");
    expect_id("GM  MK-4657     ", "MK-4657", "GM  MK-4657", "no version");
    expect_id("GM T-36014 -00\x01\x00", "T-36014-00", "GM T-36014 -00", "bytes after 0x18D");
    expect_id("GM T-153015 -00 ", "T-153015-0", "GM T-153015 -0", "a product past 0x18D");

    expect_reject("SEGABOOTDISC  ", "GM G-6005  -00  ", "another disc id");
    expect_reject("SEGADISCSYSTEM", "GM              ", "blank product");
    expect_reject("SEGADISCSYSTEM", "GM G-60\x01" "5  -00  ", "a control byte in the product");

    /* header_title is the overseas name at 0x150, or the domestic name at
     * 0x120 when that is blank; a name that isn't ASCII gives "". */
    static const struct { const char *domestic, *overseas, *want; } NAMES[] = {
        { "SILPHEED", "SILPHEED", "SILPHEED" },
        { "DOUBLE SWITCH", "", "DOUBLE SWITCH" },
        { "\x83\x56\x83\x8b", "", "" },
    };
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        uint8_t t[SECTOR];
        write_header(t, "SEGADISCSYSTEM", "GM MK-4419 -00  ");
        memset(t + 0x120, ' ', 96);
        memcpy(t + 0x120, NAMES[i].domestic, strlen(NAMES[i].domestic));
        memcpy(t + 0x150, NAMES[i].overseas, strlen(NAMES[i].overseas));
        sigil_result h;
        if (extract(t, SIGIL_PLATFORM_SEGACD, &h) != SIGIL_OK || strcmp(h.title_id, "MK-4419-00") != 0 ||
            strcmp(h.header_title, NAMES[i].want) != 0) {
            fprintf(stderr, "FAIL header title %zu: '%s'\n", i, h.header_title);
            g_fails++;
        }
    }

    uint8_t s[SECTOR];
    write_header(s, "SEGADISCSYSTEM", "GM G-6005  -00  ");
    sigil_result r;
    if (extract(s, SIGIL_PLATFORM_SATURN, &r) == SIGIL_OK) {
        fprintf(stderr, "FAIL a Sega CD header read as Saturn: '%s'\n", r.title_id);
        g_fails++;
    }

    if (g_fails) return 1;
    printf("ok unit_segacd\n");
    return 0;
}
