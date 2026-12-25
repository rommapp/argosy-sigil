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

/* The device information at 0x38 gives the disc's place in its set, or
 * nothing when it doesn't read as `CD-<n>/<m>` with n from 1 to m. */
static void expect_disc(const char info[8], uint32_t number, uint32_t count, const char *label) {
    uint8_t s[SECTOR];
    write_ip_bin(s, "SEGA SEGASATURN ", "T-20702G  V1.000");
    memcpy(s + 0x38, info, 8);
    sigil_result r;
    int rc = extract(s, SIGIL_PLATFORM_SATURN, &r);
    if (rc != SIGIL_OK || r.disc_number != number || r.disc_count != count || strcmp(r.title_id, "T-20702G") != 0) {
        fprintf(stderr, "FAIL disc %s: rc=%d disc %u of %u\n", label, rc, r.disc_number, r.disc_count);
        g_fails++;
    }
}

int main(void) {
    expect_disc("CD-1/2  ", 1, 2, "first of two");
    expect_disc("CD-2/2  ", 2, 2, "second of two");
    expect_disc("CD-1/1  ", 1, 1, "one disc");
    expect_disc("CD-10/12", 10, 12, "two digits");
    expect_disc("CD-3/2  ", 0, 0, "number past the count");
    expect_disc("CD-0/2  ", 0, 0, "disc zero");
    expect_disc("CD-1/   ", 0, 0, "no count");
    expect_disc("CD-1/2 X", 0, 0, "trailing text");
    expect_disc("GD-1/2  ", 0, 0, "not CD-");
    expect_disc(" CD-1/1 ", 1, 1, "a space before (BattleSport)");
    expect_disc("  CD-1/1", 1, 1, "two spaces before (NFL '97)");
    expect_disc("CD 1/1  ", 1, 1, "a space for the hyphen (Contra)");
    expect_disc("CD-1\\1  ", 1, 1, "a backslash (Ghen War)");
    expect_disc("2CD-1/1 ", 0, 0, "a digit before (Rise 2)");
    expect_disc("CD_1/1  ", 0, 0, "another mark for the hyphen");
    expect_disc("\0\0\0\0\0\0\0\0", 0, 0, "blank");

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

    /* The game name at 0x60 comes back as header_title, trailing spaces
     * dropped; a header that ends before it still gives the product. */
    static const char *const NAMES[] = { "Thunder Storm", "Airs Adventure" };
    for (size_t i = 0; i < 2; i++) {
        uint8_t t[SECTOR];
        write_ip_bin(t, "SEGA SEGASATURN ", "T-20701G  V1.000");
        memset(t + 0x60, ' ', 112);
        memcpy(t + 0x60, NAMES[i], strlen(NAMES[i]));
        sigil_result h;
        if (extract(t, SIGIL_PLATFORM_SATURN, &h) != SIGIL_OK || strcmp(h.title_id, "T-20701G") != 0 ||
            strcmp(h.header_title, NAMES[i]) != 0) {
            fprintf(stderr, "FAIL header title: '%s'\n", h.header_title);
            g_fails++;
        }
    }
    uint8_t short_header[SECTOR];
    write_ip_bin(short_header, "SEGA SEGASATURN ", "T-20701G  V1.000");
    mem_ctx short_ctx = { short_header, 0x30 };
    sigil_io short_io = { mem_read, mem_size, NULL, &short_ctx };
    sigil_options none = { 0 };
    sigil_result cut;
    if (sigil_extract_from_io(&short_io, "game.chd", SIGIL_PLATFORM_SATURN, &none, &cut) != SIGIL_OK ||
        strcmp(cut.title_id, "T-20701G") != 0 || cut.header_title[0]) {
        fprintf(stderr, "FAIL a header ending before the name wasn't read as before\n");
        g_fails++;
    }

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
