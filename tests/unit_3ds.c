// SPDX-License-Identifier: MPL-2.0
#include "threeds_fixture.h"
#include <stdbool.h>
#include <stdio.h>

/* NCSD keeps the first NCCH at partitions[0].offset * 0x200 (stock: 0x4000);
 * NCCH keeps program_id at +0x118 of the NCCH itself. */
#define NCSD_MAGIC_OFFSET      0x100
#define NCSD_PARTITION_TABLE   0x120
#define NCCH_PROGRAM_ID_OFFSET 0x118
#define NCSD_STOCK_PARTITION0  0x4000

/* Little-endian on disk; reversed it reads "0004000000033500". */
static const uint8_t PROGRAM_ID[8] = { 0x00, 0x35, 0x03, 0x00, 0x00, 0x00, 0x04, 0x00 };
static const char    EXPECT_TID[]  = "0004000000033500";
static const char    EXPECT_SAVE[] = "00040000/00033500";

/* An id with hex letters in both halves; reversed it reads "0004000E0011C500".
 * title_id keeps them uppercase, save_id must not: azahar writes the on-disk
 * directories with "{:08x}" and case-sensitive storage keeps the two apart. */
static const uint8_t PROGRAM_ID_ALPHA[8] = { 0x00, 0xC5, 0x11, 0x00, 0x0E, 0x00, 0x04, 0x00 };
static const char    ALPHA_TID[]         = "0004000E0011C500";
static const char    ALPHA_SAVE[]        = "0004000e/0011c500";

static int failures = 0;


static uint8_t *make_ncch_with_id(size_t *len, bool with_magic, const uint8_t pid[8]) {
    size_t n = NCCH_PROGRAM_ID_OFFSET + 8 + 0x100;
    uint8_t *b = (uint8_t *)calloc(1, n);
    if (with_magic) memcpy(b + NCSD_MAGIC_OFFSET, "NCCH", 4);
    memcpy(b + NCCH_PROGRAM_ID_OFFSET, pid, 8);
    *len = n;
    return b;
}

static uint8_t *make_ncch(size_t *len, bool with_magic) {
    return make_ncch_with_id(len, with_magic, PROGRAM_ID);
}

/* `partition0` of 0 leaves the NCSD header out entirely, reproducing the
 * headerless stock-layout image the extractor must still read at 0x4118. */
static uint8_t *make_ncsd(size_t *len, uint32_t partition0) {
    uint64_t ncch_off = partition0 ? (uint64_t)partition0 * 0x200 : NCSD_STOCK_PARTITION0;
    size_t n = (size_t)ncch_off + NCCH_PROGRAM_ID_OFFSET + 8 + 0x100;
    uint8_t *b = (uint8_t *)calloc(1, n);
    if (partition0) {
        memcpy(b + NCSD_MAGIC_OFFSET, "NCSD", 4);
        fx_put_le32(b + NCSD_PARTITION_TABLE, partition0);
        memcpy(b + ncch_off + NCSD_MAGIC_OFFSET, "NCCH", 4);
    }
    memcpy(b + ncch_off + NCCH_PROGRAM_ID_OFFSET, PROGRAM_ID, 8);
    *len = n;
    return b;
}

/* Section sizes from a real CIA: ticket and TMD are not multiples of 0x40, so
 * content 0 lands at AlignUp only if every section boundary is aligned. */
#define CIA_HEADER_SIZE   0x2020u
#define CIA_CERT_SIZE     0x0A00u
#define CIA_TIK_SIZE      0x0350u
#define CIA_TMD_SIZE      0x0B64u
#define CIA_CONTENT0      0x3940u

static uint8_t *make_cia(size_t *len, bool content0_present, bool encrypted) {
    size_t n = CIA_CONTENT0 + NCCH_PROGRAM_ID_OFFSET + 8 + 0x100;
    uint8_t *b = (uint8_t *)calloc(1, n);
    fx_put_le32(b + 0x00, CIA_HEADER_SIZE);
    fx_put_le32(b + 0x08, CIA_CERT_SIZE);
    fx_put_le32(b + 0x0C, CIA_TIK_SIZE);
    fx_put_le32(b + 0x10, CIA_TMD_SIZE);
    if (content0_present) b[0x20] = 0x80;
    if (encrypted) {
        memset(b + CIA_CONTENT0, 0xA5, 0x200);
    } else {
        memcpy(b + CIA_CONTENT0 + NCSD_MAGIC_OFFSET, "NCCH", 4);
        memcpy(b + CIA_CONTENT0 + NCCH_PROGRAM_ID_OFFSET, PROGRAM_ID, 8);
    }
    *len = n;
    return b;
}

static uint8_t *make_3dsx(size_t *len) {
    size_t n = 0x100;
    uint8_t *b = (uint8_t *)calloc(1, n);
    memcpy(b, "3DSX", 4);
    *len = n;
    return b;
}

static int run(const uint8_t *buf, size_t len, const char *name,
               const sigil_options *opts, sigil_result *out) {
    mem_ctx ctx = { buf, len };
    sigil_io io = { mem_read, mem_size, NULL, &ctx };
    return sigil_extract_from_io(&io, name, SIGIL_PLATFORM_3DS, opts, out);
}

static void expect_ids(const char *label, const uint8_t *buf, size_t len, const char *name,
                       const char *want_tid, const char *want_save) {
    sigil_result r;
    int rc = run(buf, len, name, NULL, &r);
    if (rc != SIGIL_OK) {
        fprintf(stderr, "FAIL %s: rc=%d (%s)\n", label, rc, sigil_strerror(rc));
        failures++;
        return;
    }
    if (strcmp(r.title_id, want_tid) != 0) {
        fprintf(stderr, "FAIL %s: title_id='%s' (want '%s')\n", label, r.title_id, want_tid);
        failures++;
        return;
    }
    if (strcmp(r.save_id, want_save) != 0) {
        fprintf(stderr, "FAIL %s: save_id='%s' (want '%s')\n", label, r.save_id, want_save);
        failures++;
        return;
    }
    if (r.usage != SIGIL_USAGE_FOLDER_SPLIT || r.source != SIGIL_SOURCE_BINARY) {
        fprintf(stderr, "FAIL %s: usage=%d source=%d\n", label, r.usage, r.source);
        failures++;
        return;
    }
    printf("ok  %s\n", label);
}

static void expect_title(const char *label, const uint8_t *buf, size_t len, const char *name) {
    expect_ids(label, buf, len, name, EXPECT_TID, EXPECT_SAVE);
}

static void expect_no_serial(const char *label, const uint8_t *buf, size_t len, const char *name) {
    sigil_options opts = { SIGIL_OPTIONS_V1, NULL, 0 };
    sigil_result r;
    int rc = run(buf, len, name, &opts, &r);
    if (rc == SIGIL_OK) {
        fprintf(stderr, "FAIL %s: expected no serial, got '%s'\n", label, r.title_id);
        failures++;
        return;
    }
    printf("ok  %s (%s)\n", label, sigil_strerror(rc));
}

#ifdef SIGIL_TEST_FILENAME_FALLBACK
/* Fed a container it cannot parse, so only the filename scanner can answer.
 * The 16-hex bracket must agree with the binary path exactly; an 8-hex bracket
 * holds the low half alone and must resolve no save location at all. */
static void expect_fallback(const char *label, const char *name,
                            const char *want_tid, const char *want_save) {
    uint8_t stub[0x100];
    memset(stub, 0, sizeof(stub));

    sigil_result r;
    int rc = run(stub, sizeof(stub), name, NULL, &r);
    if (rc != SIGIL_OK) {
        fprintf(stderr, "FAIL %s: rc=%d (%s)\n", label, rc, sigil_strerror(rc));
        failures++;
        return;
    }
    if (r.source != SIGIL_SOURCE_FILENAME) {
        fprintf(stderr, "FAIL %s: source=%d (want filename)\n", label, (int)r.source);
        failures++;
        return;
    }
    if (strcmp(r.title_id, want_tid) != 0) {
        fprintf(stderr, "FAIL %s: title_id='%s' (want '%s')\n", label, r.title_id, want_tid);
        failures++;
        return;
    }
    if (strcmp(r.save_id, want_save) != 0) {
        fprintf(stderr, "FAIL %s: save_id='%s' (want '%s')\n", label, r.save_id, want_save);
        failures++;
        return;
    }
    if (r.usage != SIGIL_USAGE_FOLDER_SPLIT) {
        fprintf(stderr, "FAIL %s: usage=%d (want folder-split)\n", label, (int)r.usage);
        failures++;
        return;
    }
    printf("ok  %s\n", label);
}
#endif

static void wrapped(const char *label, const uint8_t *inner, size_t inner_len,
                    const char magic[4], const uint8_t *meta, size_t meta_len,
                    size_t frame_size, const char *name, bool expect_ok) {
    size_t len = 0;
    uint8_t *z = z3ds_build(inner, inner_len, magic, meta, meta_len, frame_size, &len);
    if (!z) {
        fprintf(stderr, "FAIL %s: fixture allocation failed\n", label);
        failures++;
        return;
    }
    if (expect_ok) expect_title(label, z, len, name);
    else           expect_no_serial(label, z, len, name);
    free(z);
}

/* A tar archive of `n` files. Azahar's microtar writes a .bcci, .bcxi or .bcia
 * without the ustar magic; rom-converto writes it with the magic. */
static uint8_t *make_tar(const char *const *names, uint8_t *const *data, const size_t *lens, size_t n,
                         bool ustar, size_t *out_len) {
    size_t total = 2 * 512;
    for (size_t i = 0; i < n; i++) total += 512 + (lens[i] + 511) / 512 * 512;
    uint8_t *t = (uint8_t *)calloc(1, total);
    if (!t) return NULL;
    size_t off = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t *h = t + off;
        snprintf((char *)h, 100, "%s", names[i]);
        snprintf((char *)h + 100, 8, "%07o", 0644);
        snprintf((char *)h + 124, 12, "%011o", (unsigned)lens[i]);
        h[156] = '0';
        if (ustar) {
            memcpy(h + 257, "ustar", 6);
            memcpy(h + 263, "00", 2);
        }
        memset(h + 148, ' ', 8);
        unsigned sum = 0;
        for (int j = 0; j < 512; j++) sum += h[j];
        snprintf((char *)h + 148, 8, "%06o", sum);
        memcpy(h + 512, data[i], lens[i]);
        off += 512 + (lens[i] + 511) / 512 * 512;
    }
    *out_len = total;
    return t;
}

static uint8_t *cia_of(const uint8_t pid[8], size_t *len) {
    uint8_t *cia = make_cia(len, true, false);
    if (cia) memcpy(cia + CIA_CONTENT0 + NCCH_PROGRAM_ID_OFFSET, pid, 8);
    return cia;
}

static void bundles(const uint8_t *ncsd, size_t ncsd_len, bool ustar) {
    size_t update_len = 0, base_len = 0;
    uint8_t *update = cia_of(PROGRAM_ID_ALPHA, &update_len);
    uint8_t *base = cia_of(PROGRAM_ID, &base_len);

    const char *const bcci_names[] = { "update.cia", "Game (USA).cci", "dlc.cia" };
    uint8_t *const bcci_data[] = { update, (uint8_t *)ncsd, update };
    const size_t bcci_lens[] = { update_len, ncsd_len, update_len };
    size_t len = 0;
    uint8_t *bcci = make_tar(bcci_names, bcci_data, bcci_lens, 3, ustar, &len);
    expect_title("bcci reads its .cci, never the update CIA in front of it", bcci, len, "Game (USA).bcci");
    free(bcci);

    const char *const dot_names[] = { "metadata", "._Game.cci", "Game.cci" };
    uint8_t *const dot_data[] = { update, update, (uint8_t *)ncsd };
    const size_t dot_lens[] = { 64, 163, ncsd_len };
    uint8_t *dotted = make_tar(dot_names, dot_data, dot_lens, 3, ustar, &len);
    expect_title("bcci skips its metadata and a ._ companion", dotted, len, "Game.bcci");
    free(dotted);

    size_t z_len = 0;
    uint8_t *zcci = z3ds_build(ncsd, ncsd_len, "NCSD", NULL, 0, 0, &z_len);
    const char *const zb_names[] = { "Game.zcci", "update.cia" };
    uint8_t *const zb_data[] = { zcci, update };
    const size_t zb_lens[] = { z_len, update_len };
    uint8_t *zbundle = make_tar(zb_names, zb_data, zb_lens, 2, ustar, &len);
    expect_title("bcci holding a compressed .zcci", zbundle, len, "Game.bcci");
    free(zbundle);
    free(zcci);

    const char *const bcia_names[] = { "Game v1.2 update.cia", "Game.cia" };
    uint8_t *const bcia_data[] = { update, base };
    const size_t bcia_lens[] = { update_len, base_len };
    uint8_t *bcia = make_tar(bcia_names, bcia_data, bcia_lens, 2, ustar, &len);
    expect_title("bcia names the base game's CIA, not the update's", bcia, len, "Game.bcia");
    free(bcia);

    const char *const lone_names[] = { "update.cia" };
    uint8_t *const lone_data[] = { update };
    const size_t lone_lens[] = { update_len };
    uint8_t *lone = make_tar(lone_names, lone_data, lone_lens, 1, ustar, &len);
    expect_no_serial("bcia with no base game", lone, len, "Update only.bcia");
    free(lone);

    free(update);
    free(base);
}

int main(void) {
    size_t len;
    const uint8_t meta[] = { 1, 10, 4, 0, 'c', 'o', 'm', 'p', 'r', 'e', 's', 's', 'o', 'r',
                             't', 'e', 's', 't', 0 };

    uint8_t *ncsd_stock = make_ncsd(&len, 0);
    size_t   ncsd_stock_len = len;
    expect_title("ncsd stock layout (.3ds)", ncsd_stock, ncsd_stock_len, "game.3ds");

    uint8_t *ncsd_tab = make_ncsd(&len, 0x40);
    size_t   ncsd_tab_len = len;
    expect_title("ncsd partition table (.cci)", ncsd_tab, ncsd_tab_len, "game.cci");

    uint8_t *ncch = make_ncch(&len, true);
    size_t   ncch_len = len;
    expect_title("ncch magic (.cxi)", ncch, ncch_len, "game.cxi");
    expect_title("ncch magic (.app)", ncch, ncch_len, "00000000.app");

    uint8_t *ncch_alpha = make_ncch_with_id(&len, true, PROGRAM_ID_ALPHA);
    size_t   ncch_alpha_len = len;
    expect_ids("hex letters lowercase in save_id only", ncch_alpha, ncch_alpha_len,
               "game.cxi", ALPHA_TID, ALPHA_SAVE);
    {
        sigil_result r;
        int arc = run(ncch_alpha, ncch_alpha_len, "game.cxi", NULL, &r);
        if (arc != SIGIL_OK) {
            fprintf(stderr, "FAIL hex letters: rc=%d (%s)\n", arc, sigil_strerror(arc));
            failures++;
        } else if (strcmp(r.raw_serial, ALPHA_TID) != 0) {
            fprintf(stderr, "FAIL hex letters: raw_serial='%s' (want '%s')\n",
                    r.raw_serial, ALPHA_TID);
            failures++;
        } else {
            printf("ok  hex letters leave raw_serial uppercase\n");
        }
    }

    uint8_t *ncch_bare = make_ncch(&len, false);
    size_t   ncch_bare_len = len;
    expect_title("ncch by extension (.cxi)", ncch_bare, ncch_bare_len, "game.cxi");
    expect_no_serial("ncch bytes read as ncsd (.3ds)", ncch_bare, ncch_bare_len, "game.3ds");

    uint8_t *hb = make_3dsx(&len);
    size_t   hb_len = len;
    expect_no_serial("3dsx homebrew", hb, hb_len, "hello.3dsx");

    uint8_t *cia = make_cia(&len, true, false);
    size_t   cia_len = len;
    expect_title("cia content 0 ncch after aligned sections", cia, cia_len, "game.cia");

    uint8_t *cia_enc = make_cia(&len, true, true);
    expect_no_serial("cia with encrypted content 0", cia_enc, len, "game.cia");
    free(cia_enc);

    uint8_t *cia_absent = make_cia(&len, false, false);
    expect_no_serial("cia without content 0", cia_absent, len, "game.cia");
    free(cia_absent);

    wrapped("z3ds wraps ncsd, no metadata", ncsd_stock, ncsd_stock_len, "NCSD",
            NULL, 0, 0, "game.z3ds", true);
    wrapped("z3ds wraps ncsd, metadata + multi-frame", ncsd_tab, ncsd_tab_len, "NCSD",
            meta, sizeof(meta), 0x1000, "game.zcci", true);
    wrapped("zcxi wraps ncch", ncch, ncch_len, "NCCH",
            meta, sizeof(meta), 0x800, "game.zcxi", true);
    wrapped("underlying magic beats extension", ncch, ncch_len, "NCCH",
            meta, sizeof(meta), 0, "mislabelled.z3ds", true);
    wrapped("z3dsx wraps homebrew", hb, hb_len, "3DSX",
            NULL, 0, 0, "hello.z3dsx", false);
    wrapped("zcia wraps cia, metadata + multi-frame", cia, cia_len, "CIA",
            meta, sizeof(meta), 0x1000, "game.zcia", true);
    wrapped("cia underlying magic beats extension", cia, cia_len, "CIA",
            NULL, 0, 0, "mislabelled.zcci", true);

    /* A wrapper header whose payload offset ignored metadata_size would start
     * decompression inside the metadata block and decode nothing. */
    size_t zlen = 0;
    uint8_t *z = z3ds_build(ncsd_stock, ncsd_stock_len, "NCSD", meta, sizeof(meta), 0, &zlen);
    if (z) {
        if (z[12] == 0 && z[13] == 0 && z[14] == 0 && z[15] == 0) {
            fprintf(stderr, "FAIL fixture: metadata_size not recorded\n");
            failures++;
        }
        z[0] = 'X';
        expect_no_serial("corrupt wrapper magic falls through to raw", z, zlen, "game.z3ds");
        free(z);
    }

#ifdef SIGIL_TEST_FILENAME_FALLBACK
    expect_fallback("fallback 16-hex bracket matches the binary path",
                    "Kirby [0004000E0011C500].3ds", ALPHA_TID, ALPHA_SAVE);
    expect_fallback("fallback 8-hex bracket resolves no save location",
                    "Kirby [0011C500].3ds", "0011C500", "");
    expect_fallback("fallback 8-hex parens resolve no save location",
                    "Kirby (0011C500).3ds", "0011C500", "");
#endif

    bundles(ncsd_tab, ncsd_tab_len, false);
    bundles(ncsd_tab, ncsd_tab_len, true);

    free(ncsd_stock);
    free(ncsd_tab);
    free(ncch);
    free(ncch_alpha);
    free(ncch_bare);
    free(hb);
    free(cia);

    if (failures) {
        fprintf(stderr, "unit_3ds: %d failure(s)\n", failures);
        return 1;
    }
    printf("ok unit_3ds\n");
    return 0;
}
