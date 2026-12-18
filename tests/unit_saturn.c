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

/* IP.BIN: hardware id at 0x00, maker at 0x10, 16 raw bytes of product and
 * version from 0x20. */
static void write_ip_bin(uint8_t *s, const char *magic, const char id[16]) {
    memset(s, 0, SECTOR);
    memcpy(s, magic, 16);
    memcpy(s + 0x10, "SEGA ENTERPRISES", 16);
    memcpy(s + 0x20, id, 16);
}

static int extract(const uint8_t *s, sigil_platform hint, sigil_result *r) {
    mem_ctx ctx = { s, SECTOR };
    sigil_io io = { mem_read, mem_size, NULL, &ctx };
    sigil_options opts = { 0 };
    return sigil_extract_from_io(&io, "game.chd", hint, &opts, r);
}

static void expect_id(const char id[16], const char *want, const char *label) {
    uint8_t s[SECTOR];
    write_ip_bin(s, "SEGA SEGASATURN ", id);
    sigil_result r;
    int rc = extract(s, SIGIL_PLATFORM_SATURN, &r);
    if (rc != SIGIL_OK || strcmp(r.title_id, want) != 0 || strcmp(r.raw_serial, want) != 0
        || strcmp(r.save_id, want) != 0 || r.platform != SIGIL_PLATFORM_SATURN
        || r.usage != SIGIL_USAGE_FILE_PREFIX || r.source != SIGIL_SOURCE_BINARY) {
        fprintf(stderr, "FAIL %s: rc=%d title_id='%s' raw='%s' save_id='%s' platform=%d\n", label, rc,
                r.title_id, r.raw_serial, r.save_id, (int)r.platform);
        g_fails++;
    }
}

static void expect_reject(const char *magic, const char id[16], const char *label) {
    uint8_t s[SECTOR];
    write_ip_bin(s, magic, id);
    sigil_result r;
    if (extract(s, SIGIL_PLATFORM_SATURN, &r) == SIGIL_OK) {
        fprintf(stderr, "FAIL %s: accepted title_id='%s'\n", label, r.title_id);
        g_fails++;
    }
}

int main(void) {
    if (sigil_platform_from_slug("saturn") != SIGIL_PLATFORM_SATURN
        || strcmp(sigil_platform_to_slug(SIGIL_PLATFORM_SATURN), "saturn") != 0) {
        fprintf(stderr, "FAIL slug: saturn does not round trip\n");
        g_fails++;
    }

    expect_id("T-17701G  V1.000", "T-17701G", "version at 0x2A");
    expect_id("MK-81029V1.000  ", "MK-81029", "version at 0x28");
    expect_id("T-11502H-5      ", "T-11502H-5", "no version");
    expect_id("T-11308H-50V1.00", "T-11308H-50", "product past 0x2A");
    expect_id("MK-81022\0\0V1.002", "MK-81022", "nul padding");

    expect_reject("SEGA SEGAKATANA ", "T-17701G  V1.000", "a Dreamcast header");
    expect_reject("SEGA SEGASATURN ", "          V1.000", "blank product");
    expect_reject("SEGA SEGASATURN ", "T-17\x01" "01G  V1.000", "a control byte in the product");

    uint8_t s[SECTOR];
    write_ip_bin(s, "SEGA SEGASATURN ", "T-17701G  V1.000");
    sigil_result r;
    if (extract(s, SIGIL_PLATFORM_AUTO, &r) != SIGIL_ERR_UNKNOWN_PLATFORM) {
        fprintf(stderr, "FAIL a .chd with no platform named was read as one\n");
        g_fails++;
    }

    if (g_fails) return 1;
    printf("ok unit_saturn\n");
    return 0;
}
