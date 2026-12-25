// SPDX-License-Identifier: MPL-2.0
/* Mega Drive carts: the header's backup RAM entry as the ROM writes it,
 * nothing without one, and a file without "SEGA" at 0x100 refused. */
#include "sigil.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define ROM_LEN 0x400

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

static void fail(const char *label, int rc, const sigil_result *r) {
    fprintf(stderr, "FAIL %s: rc=%d platform=%d type=%04x start=%06x end=%06x\n", label, rc, (int)r->platform,
            r->genesis_ram_type, r->genesis_ram_start, r->genesis_ram_end);
    g_fails++;
}

static int extract(const uint8_t *rom, size_t len, const char *name, sigil_platform hint, sigil_result *r) {
    mem_ctx ctx = { rom, len };
    sigil_io io = { mem_read, mem_size, NULL, &ctx };
    return sigil_extract_from_io(&io, name, hint, NULL, r);
}

/* Shining Force (USA)'s header: 8-bit RAM on the odd addresses,
 * 0x200001-0x203FFF. */
static void write_rom(uint8_t *rom, bool ram) {
    static const uint8_t entry[12] = { 0x52, 0x41, 0xF8, 0x20, 0x00, 0x20, 0x00, 0x01, 0x00, 0x20, 0x3F, 0xFF };
    memset(rom, 0, ROM_LEN);
    memcpy(rom + 0x100, "SEGA GENESIS    ", 16);
    if (ram) memcpy(rom + 0x1B0, entry, sizeof(entry));
}

static void check_ram_entry(void) {
    uint8_t rom[ROM_LEN];
    write_rom(rom, true);
    sigil_result r;
    int rc = extract(rom, sizeof(rom), "Shining Force (USA).md", SIGIL_PLATFORM_AUTO, &r);
    if (rc != SIGIL_OK || r.platform != SIGIL_PLATFORM_GENESIS || r.struct_version != SIGIL_RESULT_V7 ||
        r.genesis_ram_type != 0xF820u || r.genesis_ram_start != 0x200001u || r.genesis_ram_end != 0x203FFFu ||
        r.title_id[0] || r.save_id[0] || r.usage != SIGIL_USAGE_FILE_PREFIX || r.source != SIGIL_SOURCE_BINARY) {
        fail("ram entry from .md", rc, &r);
    }
    rc = extract(rom, sizeof(rom), "game.gen", SIGIL_PLATFORM_AUTO, &r);
    if (rc != SIGIL_OK || r.platform != SIGIL_PLATFORM_GENESIS || r.genesis_ram_type != 0xF820u) {
        fail("ram entry from .gen", rc, &r);
    }
    rc = extract(rom, sizeof(rom), "game.bin", SIGIL_PLATFORM_GENESIS, &r);
    if (rc != SIGIL_OK || r.genesis_ram_start != 0x200001u) fail("ram entry from a named .bin", rc, &r);
}

static void check_no_ram_entry(void) {
    uint8_t rom[ROM_LEN];
    write_rom(rom, false);
    sigil_result r;
    int rc = extract(rom, sizeof(rom), "game.md", SIGIL_PLATFORM_AUTO, &r);
    if (rc != SIGIL_OK || r.genesis_ram_type || r.genesis_ram_start || r.genesis_ram_end) {
        fail("no ram entry", rc, &r);
    }
}

/* An interleaved .smd dump, a short file and a file of another kind hold no
 * "SEGA" at 0x100. */
static void check_refused(void) {
    uint8_t rom[ROM_LEN + 512];
    write_rom(rom + 512, true);
    memset(rom, 0, 512);
    sigil_result r;
    int rc = extract(rom, sizeof(rom), "game.md", SIGIL_PLATFORM_GENESIS, &r);
    if (rc != SIGIL_ERR_UNSUPPORTED_FORMAT) fail("header behind 512 bytes", rc, &r);
    rc = extract(rom + 512, 0x1B0, "game.md", SIGIL_PLATFORM_GENESIS, &r);
    if (rc != SIGIL_ERR_UNSUPPORTED_FORMAT) fail("short file", rc, &r);
    if (sigil_platform_from_slug("genesis") != SIGIL_PLATFORM_GENESIS ||
        strcmp(sigil_platform_to_slug(SIGIL_PLATFORM_GENESIS), "genesis") != 0) {
        fail("genesis slug", 0, &r);
    }
}

int main(void) {
    check_ram_entry();
    check_no_ram_entry();
    check_refused();
    printf("genesis: %d failures\n", g_fails);
    return g_fails ? 1 : 0;
}
