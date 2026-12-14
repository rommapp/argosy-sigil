// SPDX-License-Identifier: MPL-2.0
#include "sigil.h"
#include "test_fs.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* Gzipped disc images read in place. SYSTEM.CNF sits ahead of the root
 * directory, so the walk reads the PVD, inflates forward past several
 * buffers to the root, then seeks back to the CNF. The sectors between hold
 * incompressible bytes, so the root's compressed bytes sit near the end of
 * the file and a cut through the middle loses them. */

#define SECTOR    2048u
#define PVD_LBA   16u
#define CNF_LBA   18u
#define ROOT_LBA  200u
#define SECTORS   (ROOT_LBA + 1u)

#define GZIP_WINDOW (MAX_WBITS + 16)
#define ZLIB_WINDOW MAX_WBITS

static int failures = 0;

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void dir_record(uint8_t *p, uint32_t lba, uint32_t len, const char *name) {
    size_t name_len = strlen(name);
    p[0] = (uint8_t)(33 + name_len + ((33 + name_len) & 1));
    put_le32(p + 2, lba);
    put_le32(p + 10, len);
    p[32] = (uint8_t)name_len;
    memcpy(p + 33, name, name_len);
}

static uint8_t *build_iso(const char *cnf) {
    uint8_t *iso = calloc(SECTORS, SECTOR);
    if (!iso) return NULL;
    uint32_t state = 0x2545F491u;
    for (uint32_t i = (PVD_LBA + 1) * SECTOR; i < ROOT_LBA * SECTOR; i++) {
        state = state * 1664525u + 1013904223u;
        iso[i] = (uint8_t)(state >> 24);
    }
    uint8_t *pvd = iso + PVD_LBA * SECTOR;
    pvd[0] = 0x01;
    memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 0x01;
    dir_record(pvd + 156, ROOT_LBA, SECTOR, "\0");
    dir_record(iso + ROOT_LBA * SECTOR, CNF_LBA, (uint32_t)strlen(cnf), "SYSTEM.CNF;1");
    memset(iso + CNF_LBA * SECTOR, 0, SECTOR);
    memcpy(iso + CNF_LBA * SECTOR, cnf, strlen(cnf));
    return iso;
}

static uint8_t *compress_image(const uint8_t *iso, int window_bits, size_t *out_len) {
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, window_bits, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK) {
        return NULL;
    }
    size_t cap = deflateBound(&z, SECTORS * SECTOR);
    uint8_t *out = malloc(cap);
    if (!out) { deflateEnd(&z); return NULL; }
    z.next_in = (Bytef *)iso;
    z.avail_in = SECTORS * SECTOR;
    z.next_out = out;
    z.avail_out = (uInt)cap;
    int zr = deflate(&z, Z_FINISH);
    *out_len = cap - z.avail_out;
    deflateEnd(&z);
    if (zr != Z_STREAM_END) { free(out); return NULL; }
    return out;
}

static int write_file(const char *path, const uint8_t *data, size_t len) {
    FILE *fp = test_fopen(path, "wb");
    if (!fp) return -1;
    size_t wrote = fwrite(data, 1, len, fp);
    return fclose(fp) == 0 && wrote == len ? 0 : -1;
}

static int write_image(const char *path, const char *cnf, int window_bits, size_t keep_num,
                       size_t keep_den, int break_header) {
    uint8_t *iso = build_iso(cnf);
    if (!iso) return -1;
    size_t len = 0;
    uint8_t *gz = compress_image(iso, window_bits, &len);
    free(iso);
    if (!gz) return -1;
    if (break_header) { gz[0] = 0; gz[1] = 0; }
    int rc = write_file(path, gz, len * keep_num / keep_den);
    free(gz);
    return rc;
}

static void expect_id(const char *label, const char *path, sigil_platform hint,
                      const char *title_id) {
    sigil_result r;
    int rc = sigil_extract_from_path(path, hint, NULL, &r);
    if (rc != SIGIL_OK) {
        fprintf(stderr, "FAIL %s: %s\n", label, sigil_strerror(rc));
        failures++;
        return;
    }
    if (strcmp(r.title_id, title_id) != 0 || r.source != SIGIL_SOURCE_BINARY
        || r.platform != hint) {
        fprintf(stderr, "FAIL %s: title_id=%s source=%d platform=%d\n",
                label, r.title_id, (int)r.source, (int)r.platform);
        failures++;
        return;
    }
    printf("ok %s -> %s\n", label, r.title_id);
}

static void expect_none(const char *label, const char *path, sigil_platform hint) {
    sigil_result r;
    int rc = sigil_extract_from_path(path, hint, NULL, &r);
    if (rc == SIGIL_OK) {
        fprintf(stderr, "FAIL %s: read %s\n", label, r.title_id);
        failures++;
        return;
    }
    printf("ok %s rejected (%s)\n", label, sigil_strerror(rc));
}

int main(void) {
    char dir[1024];
    if (test_temp_dir(dir, sizeof(dir)) != 0) {
        fprintf(stderr, "could not create temporary folder\n");
        return 1;
    }

    static const char ps2_cnf[] = "BOOT2 = cdrom0:\\SLUS_200.35;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n";
    static const char psx_cnf[] = "BOOT = cdrom:\\SCUS_944.55;1\r\nTCB = 4\r\n";

    char ps2[1200], ps2_zlib[1200], psx[1200], cut[1200], bad[1200];
    snprintf(ps2, sizeof(ps2), "%s/game.iso.gz", dir);
    snprintf(ps2_zlib, sizeof(ps2_zlib), "%s/zlib.iso.gz", dir);
    snprintf(psx, sizeof(psx), "%s/psx.iso.GZ", dir);
    snprintf(cut, sizeof(cut), "%s/cut.iso.gz", dir);
    snprintf(bad, sizeof(bad), "%s/bad.iso.gz", dir);

    if (write_image(ps2, ps2_cnf, GZIP_WINDOW, 1, 1, 0) != 0
        || write_image(ps2_zlib, ps2_cnf, ZLIB_WINDOW, 1, 1, 0) != 0
        || write_image(psx, psx_cnf, GZIP_WINDOW, 1, 1, 0) != 0
        || write_image(cut, ps2_cnf, GZIP_WINDOW, 1, 2, 0) != 0
        || write_image(bad, ps2_cnf, GZIP_WINDOW, 1, 1, 1) != 0) {
        fprintf(stderr, "could not write fixtures\n");
        test_remove_tree(dir);
        return 1;
    }

    expect_id("ps2 gzip", ps2, SIGIL_PLATFORM_PS2, "SLUS-20035");
    expect_id("ps2 zlib stream in .gz", ps2_zlib, SIGIL_PLATFORM_PS2, "SLUS-20035");
    expect_id("psx gzip, uppercase extension", psx, SIGIL_PLATFORM_PSX, "SCUS-94455");
    expect_none("gzip cut before the root directory", cut, SIGIL_PLATFORM_PS2);
    expect_none("gzip with a broken header", bad, SIGIL_PLATFORM_PS2);

    test_remove_tree(dir);
    if (failures) return 1;
    printf("unit_gz: ok\n");
    return 0;
}
