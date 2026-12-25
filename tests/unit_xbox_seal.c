// SPDX-License-Identifier: MPL-2.0
/* The signatures Xbox games put on their saves: the keys against answers an
 * implementation outside sigil gave, and each place a signature is looked
 * for, made on one console and made again for another. */
#include "xbox_seal.h"
#include <stdlib.h>

static int g_fails = 0;

static void fail(const char *where, const char *what) {
    fprintf(stderr, "FAIL %s: %s\n", where, what);
    g_fails++;
}

#define CHECK(cond, where, what) do { if (!(cond)) fail(where, what); } while (0)

#define SIG 20u

/* ---- keys --------------------------------------------------------------------- */

static void check_title_key(void) {
    static const uint8_t WANT[16] = {
        0x5D, 0x95, 0x94, 0x51, 0x18, 0xEC, 0x31, 0x68, 0x25, 0x75, 0x91, 0xA4, 0x96, 0x50, 0x99, 0xB7,
    };
    uint8_t signature_key[16], got[16];
    for (size_t i = 0; i < 16; i++) signature_key[i] = (uint8_t)(0x10 + i);
    sigil_xbox_title_key(signature_key, got);
    CHECK(memcmp(got, WANT, 16) == 0, "title key", "not the one a retail console gives the game");
}

/* The first 48 bytes of an EEPROM of each console revision, whose
 * hard-drive key counts up from 0x40, 0x50, 0x60 and 0x70. */
static const uint8_t EEPROMS[4][48] = {
    { 0x13, 0xF7, 0xCD, 0x04, 0xA5, 0x83, 0x0D, 0xD0, 0x1D, 0x44, 0xE6, 0xA7, 0x59, 0xD4, 0x40, 0x47,
      0xC1, 0x68, 0x7E, 0xD0, 0x19, 0xD1, 0x6D, 0x63, 0x95, 0x29, 0x71, 0x03, 0x9E, 0x92, 0xAB, 0x18,
      0x12, 0xF6, 0x85, 0x08, 0x03, 0x2B, 0x9F, 0x22, 0xFE, 0x22, 0xE1, 0xBF, 0x4F, 0x28, 0x47, 0x22 },
    { 0x3E, 0x33, 0x5E, 0x1E, 0xD0, 0x7B, 0xFD, 0x50, 0x20, 0x6C, 0x1F, 0x64, 0x67, 0x6C, 0x7F, 0x10,
      0xEA, 0x30, 0x11, 0x87, 0x26, 0x08, 0xE1, 0x5A, 0x18, 0x45, 0x53, 0xB5, 0xBF, 0x8E, 0x49, 0x67,
      0xB1, 0x89, 0xBE, 0x2D, 0x34, 0x40, 0x80, 0x4A, 0x37, 0xE6, 0x04, 0x81, 0x9A, 0xBA, 0xF9, 0x5D },
    { 0x0F, 0x2A, 0xEF, 0x9B, 0x3F, 0x34, 0xD4, 0x03, 0xFD, 0xDE, 0x64, 0x28, 0x6D, 0xEA, 0x77, 0x02,
      0xEE, 0x06, 0xE9, 0xFD, 0x8E, 0x0E, 0x81, 0x15, 0xF4, 0x6F, 0x7B, 0x43, 0x46, 0x6B, 0x4B, 0x5C,
      0xFC, 0x4D, 0xE6, 0x07, 0xAD, 0x0B, 0x0E, 0xF5, 0x8C, 0xA5, 0x4E, 0x39, 0xC9, 0x6E, 0x89, 0x02 },
    { 0x0F, 0x6C, 0x22, 0x5E, 0x76, 0x0D, 0x05, 0x75, 0x6E, 0xD5, 0xA6, 0x58, 0x54, 0x0F, 0x09, 0x25,
      0xE6, 0x77, 0x70, 0xD5, 0x80, 0xF5, 0xCB, 0xB0, 0x16, 0xA8, 0xEB, 0x47, 0x44, 0x27, 0x76, 0x0D,
      0x8B, 0xFE, 0x7B, 0x5B, 0x88, 0x92, 0x65, 0xBA, 0x4B, 0x04, 0x28, 0xA9, 0x6E, 0x04, 0xFB, 0x45 },
};

static void check_eeproms(void) {
    for (int rev = 0; rev < 4; rev++) {
        uint8_t image[256] = { 0 }, want[16], key[16];
        memcpy(image, EEPROMS[rev], 48);
        for (int i = 0; i < 16; i++) want[i] = (uint8_t)(0x40 + 16 * rev + i);
        CHECK(sigil_xbox_eeprom_key(image, 256, key) && memcmp(key, want, 16) == 0, "eeprom",
              "a console revision's hard-drive key wasn't read");
        CHECK(!sigil_xbox_eeprom_key(image, 255, key), "eeprom", "a short image was taken");
        image[30] ^= 1;
        CHECK(!sigil_xbox_eeprom_key(image, 256, key), "eeprom", "a damaged section was taken");
    }
}

/* ---- saves made on a console ----------------------------------------------------- */

#define FILES 4
#define FILE_MAX_LEN 9000

typedef struct {
    char             names[FILES][64];
    uint8_t          data[FILES][FILE_MAX_LEN];
    sigil_zip_member m[FILES];
    size_t           n;
} saves;

static uint8_t *add(saves *s, const char *name, size_t len) {
    sigil_zip_member *m = &s->m[s->n];
    memset(m, 0, sizeof(*m));
    snprintf(m->name, sizeof(m->name), "%s", name);
    m->data = s->data[s->n];
    m->len = len;
    unsigned seed = (unsigned)(s->n * 977 + len);
    for (size_t i = 0; i < len; i++) {
        seed = seed * 1103515245u + 12345u;
        m->data[i] = (uint8_t)(1 + (seed >> 16) % 250);
    }
    s->n++;
    return m->data;
}

/* XCalculateSignature over `data`: of the game's own, or locked to the console. */
static void sign(const sigil_xbox_console *c, bool locked, const uint8_t *data, size_t len, uint8_t *at) {
    uint8_t mac[SIG];
    sigil_hmac_sha1(c->title, sizeof(c->title), data, len, mac);
    if (locked) sigil_hmac_sha1(c->hd, sizeof(c->hd), mac, SIG, mac);
    memcpy(at, mac, SIG);
}

typedef void (*maker)(saves *s, const sigil_xbox_console *c);

static void at_the_end(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 8192);
    sign(c, false, d, 8172, d + 8172);
}
static void at_the_end_locked(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 8192);
    sign(c, true, d, 8172, d + 8172);
}
static void at_the_start(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 4096);
    sign(c, false, d + 20, 4076, d);
}
static void at_the_start_locked(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 4096);
    sign(c, true, d + 20, 4076, d);
}
static void after_a_size(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 1024);
    memset(d, 0, 4);
    sign(c, false, d + 24, 1000, d + 4);
}
static void before_padding(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 4096);
    sign(c, true, d, 1000, d + 1000);
    memset(d + 1020, 0, 4096 - 1020);
}
static void before_spaces(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 700);
    sign(c, false, d, 500, d + 500);
    memset(d + 520, ' ', 180);
}
static void from_an_odd_start(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 2000);
    memset(d, 7, 9);
    sign(c, false, d + 29, 1971, d + 9);
}
static void in_a_file_beside(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 5000);
    uint8_t *note = add(s, "UDATA/1/A/save.sig", 20);
    sign(c, true, d, 5000, note);
}
/* The file the signature is in is signed itself, so its own comes second. */
static void in_a_signed_file_beside(saves *s, const sigil_xbox_console *c) {
    uint8_t *index = add(s, "UDATA/1/A/index.dat", 200);
    uint8_t *d = add(s, "UDATA/1/A/world.dat", 5000);
    sign(c, true, d, 5000, index + 40);
    sign(c, false, index, 180, index + 180);
}
/* EA: a signed header that holds the signatures of the two blocks after it. */
static void header_and_blocks(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 56 + 20 + 300 + 900);
    memcpy(d, "20CM", 4);
    sigil_write_le32(d + 8, 300);
    sigil_write_le32(d + 12, 900);
    sign(c, false, d + 76, 300, d + 0x10);
    sign(c, false, d + 376, 900, d + 0x24);
    sign(c, false, d, 56, d + 56);
}
static void chain(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 1024 * 3 + 500);
    for (size_t at = 0; at < 1024 * 3 + 500; at += 1024) {
        size_t len = at + 1024 <= 1024 * 3 + 500 ? 1024 : 500;
        sign(c, false, d + at, len - SIG, d + at + len - SIG);
    }
}
static void blank_at_the_start(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 600);
    memset(d, 0, SIG);
    sign(c, false, d, 600, d);
}
static void blank_after_a_header(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "UDATA/1/A/save.dat", 600);
    memset(d + 16, 0, SIG);
    sign(c, true, d, 600, d + 16);
}
/* BioWare: the header with the file's length after it, the lists, the data. */
static void archive(saves *s, const sigil_xbox_console *c) {
    size_t len = 0xA0 + 64 + 900;
    uint8_t *d = add(s, "UDATA/1/A/savegame.sav", len);
    memcpy(d, "SAV V1.0", 8);
    sigil_write_le32(d + 0x10, 4);            /* entries */
    sigil_write_le32(d + 0x1C, 0xA0 + 32);    /* where their 8-byte records start */
    uint8_t head[0xA4];
    memcpy(head, d, 0xA0);
    sigil_write_le32(head + 0xA0, (uint32_t)len);
    sign(c, false, head, sizeof(head), add(s, "UDATA/1/A/header.sig", 20));
    sign(c, false, d + 0xA0, 64, add(s, "UDATA/1/A/keyres.sig", 20));
    sign(c, false, d + 0xA0 + 64, 900, add(s, "UDATA/1/A/data.sig", 20));
}
static void content(saves *s, const sigil_xbox_console *c) {
    uint8_t *d = add(s, "TDATA/1/$c/0001/ContentMeta.xbx", 300);
    sigil_write_le32(d + 0x18, 200);
    uint8_t key[SIG];
    sigil_hmac_sha1(c->hd, 16, d + 0x24, 4, key);
    sigil_hmac_sha1(key, SIG, d + SIG, 200 - SIG, d);
    add(s, "TDATA/1/$c/0001/track.xpr", 400);   /* content itself carries no signature */
}

typedef struct {
    const char *name;
    maker       make;
    size_t      locked;   /* signatures of its locked to the console */
} form;

static const form FORMS[] = {
    { "at the end", at_the_end, 0 },
    { "at the end, locked", at_the_end_locked, 1 },
    { "at the start", at_the_start, 0 },
    { "at the start, locked", at_the_start_locked, 1 },
    { "after a size", after_a_size, 0 },
    { "before zeros", before_padding, 1 },
    { "before spaces", before_spaces, 0 },
    { "from an odd start", from_an_odd_start, 0 },
    { "in a file beside", in_a_file_beside, 1 },
    { "in a signed file beside", in_a_signed_file_beside, 1 },
    { "in a signed header", header_and_blocks, 0 },
    { "a chain of blocks", chain, 0 },
    { "over its own blank place", blank_at_the_start, 0 },
    { "over its own blank place after a header", blank_after_a_header, 1 },
    { "an archive's three", archive, 0 },
    { "downloaded content", content, 1 },
};

static sigil_xbox_console console(uint8_t seed) {
    sigil_xbox_console c = { .has_hd = true };
    for (int i = 0; i < 16; i++) {
        c.title[i] = (uint8_t)(seed + i);
        c.hd[i] = (uint8_t)(seed * 3 + i);
    }
    return c;
}

static saves *make(maker f, const sigil_xbox_console *c) {
    saves *s = (saves *)calloc(1, sizeof(*s));
    f(s, c);
    return s;
}

static bool same(const saves *a, const saves *b) {
    for (size_t i = 0; i < a->n; i++) {
        if (memcmp(a->m[i].data, b->m[i].data, a->m[i].len) != 0) return false;
    }
    return a->n == b->n;
}

static size_t loose_in(const saves *s, const bool *loose) {
    size_t n = 0;
    for (size_t i = 0; i < s->n; i++) n += loose[i];
    return n;
}

static void check_forms(void) {
    sigil_xbox_console a = console(5), b = console(90), none = a;
    memset(b.title, 0, sizeof(b.title));   /* xbased's */
    none.has_hd = false;
    for (size_t i = 0; i < sizeof(FORMS) / sizeof(FORMS[0]); i++) {
        const form *f = &FORMS[i];
        saves *on_a = make(f->make, &a), *on_b = make(f->make, &b), *s = make(f->make, &a);
        bool loose[FILES];
        size_t locked = 99;
        CHECK(sigil_xbox_reseal(s->m, s->n, &a, NULL, &locked, loose) == SIGIL_OK && loose_in(s, loose) == 0 &&
                  locked == f->locked && same(s, on_a),
              f->name, "the save wasn't told as signed on its own console, or looking changed it");
        CHECK(sigil_xbox_reseal(s->m, s->n, &a, &b, &locked, loose) == SIGIL_OK && loose_in(s, loose) == 0 && same(s, on_b),
              f->name, "the save isn't what the other console would have signed");
        CHECK(sigil_xbox_reseal(s->m, s->n, &b, &a, &locked, loose) == SIGIL_OK && same(s, on_a), f->name,
              "a round trip changed the save");
        CHECK(sigil_xbox_reseal(s->m, s->n, &b, &a, &locked, loose) == SIGIL_OK && loose_in(s, loose) > 0 && same(s, on_a),
              f->name, "a save signed on another console was taken for this one's");
        CHECK(sigil_xbox_reseal(s->m, s->n, &none, NULL, &locked, loose) == SIGIL_OK &&
                  (loose_in(s, loose) > 0) == (f->locked > 0),
              f->name, "a locked signature was told, or another wasn't, with no hard-drive key");
        free(on_a);
        free(on_b);
        free(s);
    }
}

/* ---- what no signature accounts for ------------------------------------------------ */

static void check_loose(void) {
    sigil_xbox_console a = console(5), b = console(90);
    const char *where = "loose";
    saves *s = (saves *)calloc(1, sizeof(*s));
    bool loose[FILES];
    size_t locked;

    uint8_t *d = add(s, "UDATA/1/A/unsigned.dat", 500);
    d = add(s, "UDATA/1/A/half.dat", 500);
    sign(&a, false, d, 40, d + 40);                      /* the header alone is signed */
    d = add(s, "UDATA/1/A/short.dat", 19);
    d = add(s, "UDATA/1/A/zeros.dat", 3000);
    memset(d, 0, 3000);
    CHECK(sigil_xbox_reseal(s->m, s->n, &a, &b, &locked, loose) == SIGIL_OK, where, "it failed");
    CHECK(loose[0], where, "a file with no signature wasn't reported");
    CHECK(loose[1], where, "a file whose header alone is signed wasn't reported");
    CHECK(!loose[2] && !loose[3], where, "a file that can't hold a signature was reported");

    s->n = 0;
    add(s, "UDATA/1/TitleMeta.xbx", 300);
    add(s, "UDATA/1/titleimage.xbx", 3000);
    add(s, "UDATA/1/A/SaveMeta.xbx", 300);
    add(s, "UDATA/1/A/saveimage.xbx", 3000);
    CHECK(sigil_xbox_reseal(s->m, s->n, &a, &b, &locked, loose) == SIGIL_OK && loose_in(s, loose) == 0, where,
          "a file the console writes itself was reported");

    s->n = 0;
    d = add(s, "UDATA/54430006/A/ups.dat", 500);
    sign(&a, false, d, 480, d + 480);
    d = add(s, "UDATA/54430006/A/other.dat", 500);
    sign(&a, false, d, 480, d + 480);
    CHECK(sigil_xbox_reseal(s->m, s->n, &a, &b, &locked, loose) == SIGIL_OK && loose[0] && !loose[1], where,
          "Dead or Alive 2 Ultimate's file tied to the console's address wasn't reported, or another was");
    free(s);
}

/* A file too large to try from every start is still tried from the usual
 * ones: after a signature at 0, after a size and one, and after a size. */
static void check_large(void) {
    enum { LEN = 2 * 1024 * 1024 };
    sigil_xbox_console a = console(5), b = console(90);
    static const size_t STARTS[] = { 20, 24, 4 };
    uint8_t *data = (uint8_t *)malloc(LEN), want[20];
    for (size_t i = 0; i < 3; i++) {
        size_t from = STARTS[i], at = from == 4 ? LEN - 20 : from - 20, to = from == 4 ? LEN - 20 : LEN;
        for (size_t n = 0; n < LEN; n++) data[n] = (uint8_t)(n * 31 + n / 251 + i);
        sign(&a, true, data + from, to - from, data + at);
        sign(&b, true, data + from, to - from, want);
        sigil_zip_member m = { 0 };
        snprintf(m.name, sizeof(m.name), "UDATA/1/A/large.dat");
        m.data = data;
        m.len = LEN;
        size_t locked = 0;
        bool loose = false;
        CHECK(sigil_xbox_reseal(&m, 1, &a, &b, &locked, &loose) == SIGIL_OK && locked == 1 &&
                  memcmp(data + at, want, 20) == 0,
              "a large file", "its signature wasn't made again");
    }
    free(data);
}

/* A file over 128 MiB is taken for no save: it isn't searched, even where
 * its signature is at the end, and is left as it is. */
static void check_too_large(void) {
    const size_t len = 128u * 1024u * 1024u + 1u;
    sigil_xbox_console a = console(5), b = console(90);
    uint8_t *data = (uint8_t *)malloc(len), was[20];
    for (size_t n = 0; n < len; n++) data[n] = (uint8_t)(n * 31 + n / 251);
    sign(&a, false, data, len - 20, data + len - 20);
    memcpy(was, data + len - 20, 20);
    sigil_zip_member m = { 0 };
    snprintf(m.name, sizeof(m.name), "UDATA/1/A/huge.dat");
    m.data = data;
    m.len = len;
    size_t locked = 0;
    bool loose = false;
    CHECK(sigil_xbox_reseal(&m, 1, &a, &b, &locked, &loose) == SIGIL_OK && loose &&
              memcmp(data + len - 20, was, 20) == 0,
          "a file over 128 MiB", "it was searched, or not reported");
    free(data);
}

int main(void) {
    check_title_key();
    check_eeproms();
    check_forms();
    check_loose();
    check_large();
    check_too_large();
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("ok unit_xbox_seal\n");
    return 0;
}
