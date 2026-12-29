// SPDX-License-Identifier: MPL-2.0
#include "sigil.h"
#include <stdio.h>
#include <string.h>

/* Which folder a PS4 game's saves are in, as shadPS4 works it out from the
 * game's param.sfo: INSTALL_DIR_SAVEDATA, else the title id inside
 * CONTENT_ID, else TITLE_ID. */

typedef struct { const char *key; const char *value; } sfo_entry;

static void write_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Builds a param.sfo holding `n` utf8 string entries. */
static size_t build_sfo(uint8_t *buf, size_t cap, const sfo_entry *e, size_t n) {
    size_t key_table = 20 + n * 16;
    size_t key_size = 0;
    for (size_t i = 0; i < n; i++) key_size += strlen(e[i].key) + 1;
    while (key_size % 4 != 0) key_size++;
    size_t data_table = key_table + key_size;
    size_t data_size = 0;
    for (size_t i = 0; i < n; i++) data_size += strlen(e[i].value) + 1;
    if (data_table + data_size > cap) return 0;

    memset(buf, 0, data_table + data_size);
    buf[1] = 'P'; buf[2] = 'S'; buf[3] = 'F';
    write_le32(buf + 4, 0x00000101);
    write_le32(buf + 8, (uint32_t)key_table);
    write_le32(buf + 12, (uint32_t)data_table);
    write_le32(buf + 16, (uint32_t)n);

    size_t key_off = 0, data_off = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t *x = buf + 20 + i * 16;
        size_t len = strlen(e[i].value) + 1;
        x[0] = (uint8_t)key_off; x[1] = (uint8_t)(key_off >> 8);
        x[2] = 0x04; x[3] = 0x02;
        write_le32(x + 4, (uint32_t)len);
        write_le32(x + 8, (uint32_t)len);
        write_le32(x + 12, (uint32_t)data_off);
        memcpy(buf + key_table + key_off, e[i].key, strlen(e[i].key) + 1);
        memcpy(buf + data_table + data_off, e[i].value, len);
        key_off += strlen(e[i].key) + 1;
        data_off += len;
    }
    return data_table + data_size;
}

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

static int extract(const sfo_entry *e, size_t n, sigil_result *r) {
    uint8_t blob[1024];
    size_t len = build_sfo(blob, sizeof(blob), e, n);
    mem_ctx ctx = { blob, len };
    sigil_io io = { mem_read, mem_size, NULL, &ctx };
    const sigil_options off = { SIGIL_OPTIONS_V1, NULL, 0 };
    memset(r, 0, sizeof(*r));
    return len ? sigil_extract_from_io(&io, "param.sfo", SIGIL_PLATFORM_PS4, &off, r) : SIGIL_ERR_IO;
}

static int expect(const char *label, const sfo_entry *e, size_t n, const char *title_id, const char *save_id) {
    sigil_result r;
    int rc = extract(e, n, &r);
    if (rc == SIGIL_OK && r.platform == SIGIL_PLATFORM_PS4 && r.usage == SIGIL_USAGE_FOLDER_EXACT
        && r.source == SIGIL_SOURCE_BINARY && strcmp(r.title_id, title_id) == 0
        && strcmp(r.raw_serial, title_id) == 0 && strcmp(r.save_id, save_id) == 0) {
        return 0;
    }
    fprintf(stderr, "FAIL %s: rc=%d platform=%d title_id='%s' save_id='%s' (want '%s')\n", label, rc,
            (int)r.platform, r.title_id, r.save_id, save_id);
    return 1;
}

int main(void) {
    int fails = 0;

    const sfo_entry title_only[] = { { "TITLE", "Game" }, { "TITLE_ID", "CUSA00005" } };
    fails += expect("TITLE_ID alone", title_only, 2, "CUSA00005", "CUSA00005");

    /* A Game of the Year disc that keeps the first release's saves. */
    const sfo_entry shared[] = { { "CONTENT_ID", "UP9000-CUSA03173_00-BLOODBORNE000000" },
                                 { "INSTALL_DIR_SAVEDATA", "CUSA00207" }, { "TITLE_ID", "CUSA03173" } };
    fails += expect("INSTALL_DIR_SAVEDATA names another title", shared, 3, "CUSA03173", "CUSA00207");

    const sfo_entry content[] = { { "CONTENT_ID", "UP9000-CUSA11111_00-GAME000000000000" },
                                  { "TITLE_ID", "CUSA22222" } };
    fails += expect("CONTENT_ID before TITLE_ID", content, 2, "CUSA22222", "CUSA11111");

    const sfo_entry cut[] = { { "CONTENT_ID", "UP9000-CUSA111" }, { "TITLE_ID", "CUSA22222" } };
    fails += expect("CONTENT_ID without a whole title id", cut, 2, "CUSA22222", "CUSA22222");

    const sfo_entry oversized[] = { { "INSTALL_DIR_SAVEDATA", "CUSA00207CUSA00207CUSA00207CUSA00207" },
                                    { "TITLE_ID", "CUSA03173" } };
    fails += expect("INSTALL_DIR_SAVEDATA too long for save_id", oversized, 2, "CUSA03173", "CUSA03173");

    const sfo_entry none[] = { { "TITLE", "Game" } };
    sigil_result r;
    int rc = extract(none, 1, &r);
    if (rc != SIGIL_ERR_NOT_FOUND) {
        fprintf(stderr, "FAIL no TITLE_ID: rc=%d\n", rc);
        fails++;
    }

    if (fails == 0) printf("unit_ps4: ok\n");
    return fails == 0 ? 0 : 1;
}
