// SPDX-License-Identifier: MPL-2.0
/* The saves a Switch game declares, read from the control.nacp of synthetic
 * NSPs and XCIs. */
#include "sigil_internal.h"
#include "aes.h"
#include <stdio.h>
#include <stdlib.h>

#define HEADER      SIGIL_NCA_HEADER_SIZE
#define META_BODY   0x400u
#define CTRL_BODY   0x4600u
#define ROMFS_AT    0x100u   /* past the section's hash levels */
#define ROMFS_DATA  0x108u   /* not on an AES block */
#define NACP_AT     0x10u    /* past the icon */
#define TICKET_SIZE 0x400u
#define XCI_ROOT    0xF000u
#define IMAGE_MAX   0x40000u
#define FILES_MAX   8u

#define GAME  0x0100000000010000ull
#define PATCH 0x0100000000010800ull
#define OTHER 0x0100000000050000ull

#define DECLARED SIGIL_FEATURE_SAVES_DECLARED
#define ACCOUNT  SIGIL_FEATURE_ACCOUNT_SAVE
#define DEVICE   SIGIL_FEATURE_DEVICE_SAVE

static const uint8_t HEADER_KEY[32] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
                                        17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32 };
static const uint8_t KAEK[16] = { 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
                                  0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F };
static const uint8_t TITLEKEK[16] = { 0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67,
                                      0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F };
static const uint8_t BODY_KEY[16] = { 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57,
                                      0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F };

static int g_fails = 0;

static void put16(uint8_t *p, uint16_t v) { for (int i = 0; i < 2; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static void wrap_key(const uint8_t kek[16], uint8_t out[16]) {
    struct AES_ctx ecb;
    memcpy(out, BODY_KEY, 16);
    AES_init_ctx(&ecb, kek);
    AES_ECB_encrypt(&ecb, out);
}

static void rights_id(uint64_t title, uint8_t out[16]) {
    memset(out, 0, 16);
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(title >> (56 - 8 * i));
}

typedef struct {
    uint8_t *data;
    size_t   len;
    char     name[48];
} file;

typedef struct {
    file   files[FILES_MAX];
    size_t count;
} package;

static file *add(package *p, size_t len, const char *ext) {
    file *f = &p->files[p->count];
    f->data = (uint8_t *)calloc(1, len);
    f->len = len;
    snprintf(f->name, sizeof(f->name), "%032x%s", (unsigned)p->count, ext);
    p->count++;
    return f;
}

/* Encrypts the NCA in `f`: its body with BODY_KEY, then its header. The key
 * sits in the key area, or in the ticket of `title` when that isn't 0. */
static void seal(file *f, uint8_t content, uint64_t program, uint64_t title) {
    uint8_t *h = f->data;
    memcpy(h + 0x200, "NCA3", 4);
    h[0x205] = content;
    put64(h + 0x210, program);
    put32(h + 0x240, HEADER / 0x200);
    put32(h + 0x244, (uint32_t)(f->len / 0x200));
    if (title) rights_id(title, h + 0x230);
    else wrap_key(KAEK, h + 0x320);
    h[0x404] = 3;
    put32(h + 0x540, 0x01020304);
    put32(h + 0x544, 0x05060708);
    uint8_t ctr[16] = { 5, 6, 7, 8, 1, 2, 3, 4 };
    put16(ctr + 14, (uint16_t)((HEADER >> 4) >> 8 | (HEADER >> 4) << 8));
    sigil_aes_ctr_crypt(BODY_KEY, ctr, f->data + HEADER, f->len - HEADER);
    sigil_aes_xts_encrypt_nintendo(HEADER_KEY, 0, f->data, HEADER);
}

static void add_meta(package *p, uint8_t type, uint64_t id) {
    file *f = add(p, HEADER + META_BODY, ".cnmt.nca");
    uint8_t *pfs = f->data + HEADER + 0x20;
    memcpy(pfs, "PFS0", 4);
    put32(pfs + 4, 1);
    put32(pfs + 8, 8);
    put64(pfs + 24, 0x30);
    memcpy(pfs + 40, "a.cnmt", 6);
    uint8_t *cnmt = pfs + 48;
    put64(cnmt, id);
    cnmt[0x0C] = type;
    put16(cnmt + 0x0E, 0x10);
    put64(cnmt + 0x20, GAME);
    seal(f, 1, id, 0);
}

static void add_control(package *p, uint64_t program, uint64_t account, uint64_t device, uint64_t title) {
    file *f = add(p, HEADER + CTRL_BODY, ".nca");
    uint8_t *ivfc = f->data + 0x408;
    memcpy(ivfc, "IVFC", 4);
    put64(ivfc + 0x10 + 5 * 0x18, ROMFS_AT);

    uint8_t *romfs = f->data + HEADER + ROMFS_AT;
    put64(romfs, 0x50);
    put64(romfs + 0x38, 0x50);
    put64(romfs + 0x48, ROMFS_DATA);
    uint8_t *e = romfs + 0x50;
    put64(e + 0x10, 4);
    put32(e + 0x1C, 13);
    memcpy(e + 0x20, "icon_Test.dat", 13);
    e += 0x20 + 16;
    put64(e + 0x08, NACP_AT);
    put64(e + 0x10, 0x4000);
    put32(e + 0x1C, 12);
    memcpy(e + 0x20, "control.nacp", 12);
    put64(romfs + 0x40, (uint64_t)(e + 0x20 + 12 - (romfs + 0x50)));

    uint8_t *nacp = romfs + ROMFS_DATA + NACP_AT;
    put64(nacp + 0x3080, account);
    put64(nacp + 0x3088, 0x111);   /* the journal sizes say nothing about a save */
    put64(nacp + 0x3090, device);
    put64(nacp + 0x3098, 0x222);
    seal(f, 2, program, title);
}

static void add_ticket(package *p, uint64_t title, uint8_t key_type) {
    file *f = add(p, TICKET_SIZE, ".tik");
    put32(f->data, 0x10004);
    uint8_t *t = f->data + 4 + 0x100 + 0x3C;
    memcpy(t, "Root-CA00000003-XS00000020", 26);
    wrap_key(TITLEKEK, t + 0x40);
    t[0x141] = key_type;
    rights_id(title, t + 0x160);
}

/* A PFS0 (entries of 24 bytes) or HFS0 (64) of `p` at `out`; its length. */
static size_t table(uint8_t *out, const package *p, const char *magic, size_t entry) {
    size_t names = 0, data = 0;
    for (size_t i = 0; i < p->count; i++) names += strlen(p->files[i].name) + 1;
    memcpy(out, magic, 4);
    put32(out + 4, (uint32_t)p->count);
    put32(out + 8, (uint32_t)names);
    uint8_t *strings = out + 16 + p->count * entry, *body = strings + names;
    size_t at = 0;
    for (size_t i = 0; i < p->count; i++) {
        uint8_t *e = out + 16 + i * entry;
        put64(e, data);
        put64(e + 8, p->files[i].len);
        put32(e + 16, (uint32_t)at);
        strcpy((char *)strings + at, p->files[i].name);
        memcpy(body + data, p->files[i].data, p->files[i].len);
        at += strlen(p->files[i].name) + 1;
        data += p->files[i].len;
    }
    return (size_t)(body - out) + data;
}

static char g_keys[512], g_no_titlekek[512];

static void hex(char *out, const uint8_t *key, size_t n) {
    for (size_t i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", key[i]);
}

static uint32_t read_image(const char *where, const uint8_t *image, size_t len, const char *keys) {
    sigil_support sup = { .struct_version = SIGIL_SUPPORT_V1, .switch_prod_keys_text = keys,
                          .switch_prod_keys_text_len = strlen(keys) };
    sigil_options opts = { .struct_version = SIGIL_OPTIONS_V1, .support = &sup };
    sigil_mem_view view;
    sigil_io io;
    sigil_io_over_mem(&io, &view, image, len);
    sigil_result r;
    int rc = sigil_extract_from_io(&io, "game.nsp", SIGIL_PLATFORM_SWITCH, &opts, &r);
    if (rc != SIGIL_OK || strcmp(r.title_id, "0100000000010000") != 0) {
        fprintf(stderr, "FAIL %s: rc=%d title_id=%s\n", where, rc, rc == SIGIL_OK ? r.title_id : "");
        g_fails++;
        return 0;
    }
    return r.features;
}

/* `p` reads as the game with `want`, as an NSP and as a card. Frees it. */
static void expect(const char *where, package *p, const char *keys, uint32_t want) {
    uint8_t *image = (uint8_t *)calloc(1, IMAGE_MAX), *secure = (uint8_t *)calloc(1, IMAGE_MAX);
    size_t len = table(image, p, "PFS0", 24);
    uint32_t got = read_image(where, image, len, keys);
    if (got != want) {
        fprintf(stderr, "FAIL %s: NSP features %#x, want %#x\n", where, got, want);
        g_fails++;
    }

    package root = { { { secure, 0, "secure" } }, 1 };
    root.files[0].len = table(secure, p, "HFS0", 64);
    memset(image, 0, IMAGE_MAX);
    len = XCI_ROOT + table(image + XCI_ROOT, &root, "HFS0", 64);
    got = read_image(where, image, len, keys);
    if (got != want) {
        fprintf(stderr, "FAIL %s: XCI features %#x, want %#x\n", where, got, want);
        g_fails++;
    }
    for (size_t i = 0; i < p->count; i++) free(p->files[i].data);
    memset(p, 0, sizeof(*p));
    free(image);
    free(secure);
}

int main(void) {
    char header_key[65], kaek[33], titlekek[33];
    hex(header_key, HEADER_KEY, 32);
    hex(kaek, KAEK, 16);
    hex(titlekek, TITLEKEK, 16);
    snprintf(g_no_titlekek, sizeof(g_no_titlekek), "header_key = %s\nkey_area_key_application_00 = %s\n", header_key, kaek);
    snprintf(g_keys, sizeof(g_keys), "%stitlekek_00 = %s\n", g_no_titlekek, titlekek);

    static const struct { const char *name; uint64_t account, device; uint32_t want; } KINDS[] = {
        { "account", 0x4000, 0, DECLARED | ACCOUNT },
        { "device", 0, 0x4000, DECLARED | DEVICE },
        { "both", 0x100000000ull, 0x4000, DECLARED | ACCOUNT | DEVICE },
        { "neither", 0, 0, DECLARED },
    };
    package p = {0};
    for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
        add_meta(&p, 0x80, GAME);
        add_control(&p, GAME, KINDS[i].account, KINDS[i].device, 0);
        expect(KINDS[i].name, &p, g_keys, KINDS[i].want);
    }

    /* A ticketed game's key comes from its own ticket, not another's. */
    add_ticket(&p, OTHER, 0);
    p.files[0].data[4 + 0x100 + 0x3C + 0x40] ^= 0xFF;
    add_meta(&p, 0x80, GAME);
    add_control(&p, GAME, 0, 0x4000, GAME);
    add_ticket(&p, GAME, 0);
    expect("ticketed", &p, g_keys, DECLARED | DEVICE);
    /* Content with no rights id uses its key area, whatever a blank ticket holds. */
    add_ticket(&p, 0, 0);
    p.files[0].data[4 + 0x100 + 0x3C + 0x40] ^= 0xFF;
    add_meta(&p, 0x80, GAME);
    add_control(&p, GAME, 0, 0x4000, 0);
    expect("blank ticket", &p, g_keys, DECLARED | DEVICE);

    /* What can't be read is unknown, and the id still reads. */
    add_meta(&p, 0x80, GAME);
    add_control(&p, GAME, 0, 0x4000, GAME);
    add_ticket(&p, GAME, 0);
    expect("no titlekek", &p, g_no_titlekek, 0);
    add_meta(&p, 0x80, GAME);
    add_control(&p, GAME, 0, 0x4000, GAME);
    add_ticket(&p, GAME, 1);
    expect("personalized ticket", &p, g_keys, 0);
    add_meta(&p, 0x80, GAME);
    add_control(&p, GAME, 0, 0x4000, GAME);
    expect("no ticket", &p, g_keys, 0);
    add_meta(&p, 0x80, GAME);
    expect("no control data", &p, g_keys, 0);

    /* An update declares for its game, and adds to what the game declares;
     * another game's control data doesn't count. */
    add_meta(&p, 0x81, PATCH);
    add_control(&p, GAME, 0x4000, 0, 0);
    expect("update alone", &p, g_keys, DECLARED | ACCOUNT);
    add_meta(&p, 0x80, GAME);
    add_control(&p, GAME, 0x4000, 0, 0);
    add_control(&p, GAME, 0, 0x4000, PATCH);
    add_ticket(&p, PATCH, 0);
    add_control(&p, OTHER, 0, 0x4000, 0);
    expect("game and update", &p, g_keys, DECLARED | ACCOUNT | DEVICE);
    add_meta(&p, 0x80, GAME);
    add_control(&p, OTHER, 0, 0x4000, 0);
    add_control(&p, GAME, 0x4000, 0, 0);
    expect("another game's", &p, g_keys, DECLARED | ACCOUNT);

    if (g_fails) return 1;
    printf("ok unit_switch_control\n");
    return 0;
}
