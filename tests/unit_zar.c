// SPDX-License-Identifier: MPL-2.0
#include "sigil.h"
#include "test_fs.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

/* Builds a ZArchive by hand around a synthetic default.xex and reads the title
 * id back through the .zar path. The member is deliberately pushed past the
 * first block so the test exercises the offset-record arithmetic rather than
 * only block zero, which is where the interesting failure lives: a wrong base
 * offset or a missing size+1 still reads block zero correctly. */

#define ZAR_MAGIC       0x169F52D6u
#define ZAR_VERSION_1   0x61BF3A01u
#define ZAR_FOOTER      144
#define ZAR_BLOCK       (64u * 1024u)
#define ZAR_PER_RECORD  16
#define ZAR_RECORD_SIZE (8 + 2 * ZAR_PER_RECORD)

#define XEX_EXEC_INFO   0x00040006u
#define SAMPLE_TITLE_ID 0x4D5307DCu   /* Crackdown, read from a real redump */
#define SAMPLE_HEX      "4D5307DC"

/* The member starts three blocks in, so reaching it requires summing the
 * preceding compressed sizes out of the offset record. */
#define MEMBER_BLOCK    3
#define TOTAL_BLOCKS    5

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}
static void put_be64(uint8_t *p, uint64_t v) {
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static void build_xex(uint8_t *p) {
    memcpy(p, "XEX2", 4);
    put_be32(p + 0x14, 1);            /* one optional header */
    put_be32(p + 0x18, XEX_EXEC_INFO);
    put_be32(p + 0x1C, 0x100);        /* exec info at +0x100 from XEX start */
    put_be32(p + 0x100 + 0x0C, SAMPLE_TITLE_ID);
}

#define SFO_TITLE_ID "CUSA00005"

/* A param.sfo with TITLE_ID alone. */
static void build_sfo(uint8_t *p, const char *title_id) {
    p[1] = 'P'; p[2] = 'S'; p[3] = 'F';
    p[4] = 0x01; p[5] = 0x01;
    p[8]  = 36;                       /* key table: 20-byte header, one 16-byte entry */
    p[12] = 48;                       /* data table */
    p[16] = 1;
    p[22] = 0x04; p[23] = 0x02;       /* utf8 */
    p[24] = p[28] = (uint8_t)(strlen(title_id) + 1);
    memcpy(p + 36, "TITLE_ID", 9);
    memcpy(p + 48, title_id, strlen(title_id) + 1);
}

/* A name table entry; returns its offset in the table. */
static uint32_t put_name(uint8_t *names, size_t *len, const char *name) {
    uint32_t at = (uint32_t)*len;
    names[(*len)++] = (uint8_t)strlen(name);
    memcpy(names + *len, name, strlen(name));
    *len += strlen(name);
    return at;
}

/* A file tree entry: a file's offset and size, or a folder's first child and
 * their count. */
static void put_node(uint8_t *tree, size_t index, bool file, uint32_t name, uint32_t a, uint32_t b) {
    put_be32(tree + index * 16, (file ? 0x80000000u : 0) | name);
    put_be32(tree + index * 16 + 4, a);
    put_be32(tree + index * 16 + 8, b);
}

/* Writes the archive to `path`: with `ps4`, a game folder whose
 * sce_sys/param.sfo is the member, else default.xex in the root. */
static int write_zar(const char *path, bool ps4) {
    /* --- uncompressed content space -------------------------------------- */
    size_t raw_len = (size_t)TOTAL_BLOCKS * ZAR_BLOCK;
    uint8_t *raw = calloc(1, raw_len);
    if (!raw) return 1;
    /* Fill earlier blocks with something that compresses differently per block
     * so the per-block sizes in the record genuinely differ. */
    for (size_t i = 0; i < (size_t)MEMBER_BLOCK * ZAR_BLOCK; i++) {
        raw[i] = (uint8_t)(i * 7 + (i / ZAR_BLOCK) * 31);
    }
    uint64_t member_off = (uint64_t)MEMBER_BLOCK * ZAR_BLOCK;
    if (ps4) build_sfo(raw + member_off, SFO_TITLE_ID);
    else build_xex(raw + member_off);
    if (ps4) build_sfo(raw + member_off + 0x400, "CUSA99999");
    uint64_t member_size = 0x200;

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(raw); return 1; }

    /* --- compressed data section ----------------------------------------- */
    uint8_t *cbuf = malloc(ZSTD_compressBound(ZAR_BLOCK) + ZAR_BLOCK);
    uint16_t sizes[TOTAL_BLOCKS];
    if (!cbuf) { fclose(fp); free(raw); return 1; }

    for (int b = 0; b < TOTAL_BLOCKS; b++) {
        size_t got = ZSTD_compress(cbuf, ZSTD_compressBound(ZAR_BLOCK),
                                   raw + (size_t)b * ZAR_BLOCK, ZAR_BLOCK, 3);
        if (ZSTD_isError(got) || got >= ZAR_BLOCK) {
            /* Store raw when compression does not pay, exactly as the writer
             * does; the reader detects it by size == block size. */
            memcpy(cbuf, raw + (size_t)b * ZAR_BLOCK, ZAR_BLOCK);
            got = ZAR_BLOCK;
        }
        sizes[b] = (uint16_t)(got - 1);
        fwrite(cbuf, 1, got, fp);
    }
    uint64_t compressed_size = (uint64_t)ftell(fp);
    free(cbuf);

    /* --- offset records --------------------------------------------------- */
    uint64_t records_off = (uint64_t)ftell(fp);
    uint8_t rec[ZAR_RECORD_SIZE];
    memset(rec, 0, sizeof(rec));
    put_be64(rec, 0);                        /* first block starts at 0 */
    for (int b = 0; b < TOTAL_BLOCKS; b++) {
        rec[8 + b * 2]     = (uint8_t)(sizes[b] >> 8);
        rec[8 + b * 2 + 1] = (uint8_t)sizes[b];
    }
    fwrite(rec, 1, sizeof(rec), fp);
    uint64_t records_size = ZAR_RECORD_SIZE;

    /* --- name table ------------------------------------------------------- */
    uint64_t names_off = (uint64_t)ftell(fp);
    uint8_t names[64], tree[6 * 16];
    size_t names_size = 0, nodes = 0;
    memset(tree, 0, sizeof(tree));
    if (ps4) {
        /* A param.sfo in the root and a folder of that name sit before the
         * member, so only the whole path finds it. */
        uint32_t sfo = put_name(names, &names_size, "param.sfo");
        uint32_t sys = put_name(names, &names_size, "sce_sys");
        put_node(tree, nodes++, false, 0, 1, 2);
        put_node(tree, nodes++, true, sfo, (uint32_t)member_off + 0x400, (uint32_t)member_size);
        put_node(tree, nodes++, false, sys, 3, 2);
        put_node(tree, nodes++, false, sfo, 5, 0);
        put_node(tree, nodes++, true, sfo, (uint32_t)member_off, (uint32_t)member_size);
    } else {
        uint32_t xex = put_name(names, &names_size, "default.xex");
        put_node(tree, nodes++, false, 0, 1, 1);
        put_node(tree, nodes++, true, xex, (uint32_t)member_off, (uint32_t)member_size);
    }
    fwrite(names, 1, names_size, fp);

    /* --- file tree -------------------------------------------------------- */
    uint64_t tree_off = (uint64_t)ftell(fp);
    uint64_t tree_size = nodes * 16;
    fwrite(tree, 1, (size_t)tree_size, fp);

    /* --- footer ----------------------------------------------------------- */
    uint8_t footer[ZAR_FOOTER];
    memset(footer, 0, sizeof(footer));
    put_be64(footer + 0x00, 0);              /* compressed data starts at 0 */
    put_be64(footer + 0x08, compressed_size);
    put_be64(footer + 0x10, records_off);
    put_be64(footer + 0x18, records_size);
    put_be64(footer + 0x20, names_off);
    put_be64(footer + 0x28, names_size);
    put_be64(footer + 0x30, tree_off);
    put_be64(footer + 0x38, tree_size);
    put_be32(footer + 0x88, ZAR_VERSION_1);
    put_be32(footer + 0x8C, ZAR_MAGIC);
    fwrite(footer, 1, sizeof(footer), fp);
    fclose(fp);
    free(raw);
    return 0;
}

int main(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/sigil_test.zar", test_temp_root());
    if (write_zar(path, false) != 0) return 1;

    sigil_result r;
    int rc = sigil_extract_from_path(path, SIGIL_PLATFORM_AUTO, NULL, &r);
    remove(path);

    if (rc != SIGIL_OK) {
        fprintf(stderr, "FAIL zar: rc=%d\n", rc);
        return 1;
    }
    if (r.platform != SIGIL_PLATFORM_XBOX360) {
        fprintf(stderr, "FAIL zar platform: got %d\n", (int)r.platform);
        return 1;
    }
    if (strcmp(r.title_id, SAMPLE_HEX) != 0 || strcmp(r.save_id, SAMPLE_HEX) != 0) {
        fprintf(stderr, "FAIL zar id: title_id='%s' save_id='%s'\n",
                r.title_id, r.save_id);
        return 1;
    }
    if (r.source != SIGIL_SOURCE_BINARY) {
        fprintf(stderr, "FAIL zar: expected binary source\n");
        return 1;
    }
    /* shadPS4 reads a .zar too: the same container around a game folder, whose
     * member is one folder down. Only a caller that names PS4 gets it read. */
    const sigil_options off = { .struct_version = SIGIL_OPTIONS_V1 };
    if (write_zar(path, true) != 0) return 1;
    rc = sigil_extract_from_path(path, SIGIL_PLATFORM_PS4, &off, &r);
    if (rc != SIGIL_OK || r.platform != SIGIL_PLATFORM_PS4 || strcmp(r.title_id, SFO_TITLE_ID) != 0
        || strcmp(r.save_id, SFO_TITLE_ID) != 0 || r.source != SIGIL_SOURCE_BINARY) {
        fprintf(stderr, "FAIL ps4 zar: rc=%d platform=%d title_id='%s'\n", rc, (int)r.platform, r.title_id);
        return 1;
    }
    rc = sigil_extract_from_path(path, SIGIL_PLATFORM_AUTO, &off, &r);
    remove(path);
    if (rc == SIGIL_OK) {
        fprintf(stderr, "FAIL ps4 zar, nothing named: title_id='%s'\n", r.title_id);
        return 1;
    }
    printf("ok unit_zar (member at block %d)\n", MEMBER_BLOCK);
    return 0;
}
