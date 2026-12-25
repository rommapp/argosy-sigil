// SPDX-License-Identifier: MPL-2.0
/* An Xbox game signs a save with XAPI's XCalculateSignature, whose result is
 * HMAC-SHA1(title key, data), and for a save locked to the console
 * HMAC-SHA1(hard-drive key, that). The kernel makes the title key from the
 * XBE certificate: the first 16 bytes of HMAC-SHA1(certificate key,
 * signature key). The hard-drive key is in the EEPROM. xbased
 * (crazyriddler/xbased at e560959) gives every game a title key of zeros and
 * takes the hard-drive key from its own EEPROM (native/kernel/ex.c), so a
 * save crossing between it and a console's own kernel is signed again.
 *
 * Where a game puts its signatures is the game's own choice. The places
 * looked at here are the ones xbased's importer documents, by game, in
 * native/app/ui/xemu_import.c. A signature is taken for one only when it
 * checks under the console's keys. Both keys and places were checked on the
 * samples flatout-cabinetos (locked to the console, at the end) and
 * orta-xemu (not locked, at the start). */
#include "xbox_seal.h"
#include <stdlib.h>

#define SIG          20u
#define EDGE         40u                    /* how far from a file's ends a signed range starts or stops */
#define HEADER_MAX   64u                    /* the longest header signed on its own */
#define BLOCK_SIZES  16u
#define NOTE_MAX     4096u                  /* the largest file taken for one that holds others' signatures */
#define ERF_HEADER   0xA0u

/* xbased's importer tries every start only in files up to 1 MiB
 * (find_sig_wide), and takes a file over 128 MiB for no save (MAX_FILE). */
#define EVERY_START  (1u * 1024u * 1024u)
#define SEARCH_MAX   (128u * 1024u * 1024u)

/* ---- keys ------------------------------------------------------------------------ */

/* A key by the SHA-1 states HMAC reaches after its inner and outer pads. */
typedef struct { uint32_t inner[5], outer[5]; } key_states;

/* The keys that open an EEPROM's encrypted section, by console revision:
 * 1.0, 1.1 to 1.4, 1.6, debug (xemu at v0.8.136, hw/xbox/eeprom_generation.c
 * xbox_sha1_reset; xbased ex.c k_eeprom_keys has the same four). */
static const key_states EEPROM_KEYS[] = {
    { { 0x72127625, 0x336472B9, 0xBE609BEA, 0xF55E226B, 0x99958DAC },
      { 0x76441D41, 0x4DE82659, 0x2E8EF85E, 0xB256FACA, 0xC4FE2DE8 } },
    { { 0x39B06E79, 0xC9BD25E8, 0xDBC6B498, 0x40B4389D, 0x86BBD7ED },
      { 0x9B49BED3, 0x84B430FC, 0x6B8749CD, 0xEBFE5FE5, 0xD96E7393 } },
    { { 0x8058763A, 0xF97D4E0E, 0x865A9762, 0x8A3D920D, 0x08995B2C },
      { 0x01075307, 0xA2F1E037, 0x1186EEEA, 0x88DA9992, 0x168A5609 } },
    { { 0x85F9E51A, 0xE04613D2, 0x6D86A50C, 0x77C32E3C, 0x4BD717A4 },
      { 0x5D7A9C6B, 0xE1922BEB, 0xB82CCDBC, 0x3137AB34, 0x486B52B3 } },
};

/* The certificate key every retail console has (xbased ex.c k_cert_key). */
static const key_states CERTIFICATE_KEY = {
    { 0x432B4992, 0x3BAB3F8D, 0x45A301C7, 0x256B055B, 0xAB7BAF97 },
    { 0xF380693E, 0x98ED4F6E, 0x739B79F9, 0x4A5FFC10, 0xC443D3B3 },
};

/* HMAC-SHA1 under one key: the hash after each pad. */
typedef struct { sigil_sha1 inner, outer; } mac_key;

static sigil_sha1 sha1_at(const uint32_t state[5]) {
    sigil_sha1 s;
    sigil_sha1_init(&s);
    memcpy(s.state, state, sizeof(s.state));
    s.length = 64;
    return s;
}

static mac_key key_from_states(const key_states *k) {
    mac_key m = { sha1_at(k->inner), sha1_at(k->outer) };
    return m;
}

static mac_key key_from_bytes(const uint8_t *key, size_t len) {
    uint8_t inner[64], outer[64];
    memset(inner, 0x36, sizeof(inner));
    memset(outer, 0x5C, sizeof(outer));
    for (size_t i = 0; i < len; i++) {
        inner[i] ^= key[i];
        outer[i] ^= key[i];
    }
    mac_key m;
    sigil_sha1_init(&m.inner);
    sigil_sha1_update(&m.inner, inner, sizeof(inner));
    sigil_sha1_init(&m.outer);
    sigil_sha1_update(&m.outer, outer, sizeof(outer));
    return m;
}

/* The MAC of what `running`, begun as k->inner, has hashed so far. */
static void mac_of(const mac_key *k, sigil_sha1 running, uint8_t out[SIG]) {
    sigil_sha1 outer = k->outer;
    uint8_t digest[SIG];
    sigil_sha1_final(&running, digest);
    sigil_sha1_update(&outer, digest, sizeof(digest));
    sigil_sha1_final(&outer, out);
}

static void mac(const mac_key *k, const uint8_t *data, size_t len, uint8_t out[SIG]) {
    sigil_sha1 s = k->inner;
    sigil_sha1_update(&s, data, len);
    mac_of(k, s, out);
}

static void rc4(const uint8_t *key, size_t key_len, uint8_t *data, size_t len) {
    uint8_t s[256];
    unsigned i, j = 0;
    for (i = 0; i < 256; i++) s[i] = (uint8_t)i;
    for (i = 0; i < 256; i++) {
        j = (j + s[i] + key[i % key_len]) & 0xFF;
        uint8_t t = s[i];
        s[i] = s[j];
        s[j] = t;
    }
    i = j = 0;
    for (size_t n = 0; n < len; n++) {
        i = (i + 1) & 0xFF;
        j = (j + s[i]) & 0xFF;
        uint8_t t = s[i];
        s[i] = s[j];
        s[j] = t;
        data[n] ^= s[(s[i] + s[j]) & 0xFF];
    }
}

void sigil_xbox_title_key(const uint8_t signature_key[SIGIL_XBOX_KEY], uint8_t key[SIGIL_XBOX_KEY]) {
    mac_key k = key_from_states(&CERTIFICATE_KEY);
    uint8_t out[SIG];
    mac(&k, signature_key, SIGIL_XBOX_KEY, out);
    memcpy(key, out, SIGIL_XBOX_KEY);
}

/* The section is its own MAC (20 bytes), then a confounder (8), the
 * hard-drive key (16) and the region (4), RC4-encrypted under the MAC of
 * that MAC (eeprom_generation.c xbox_eeprom_generate). */
bool sigil_xbox_eeprom_key(const uint8_t *eeprom, size_t len, uint8_t key[SIGIL_XBOX_KEY]) {
    if (len != 256) return false;
    for (size_t i = 0; i < sizeof(EEPROM_KEYS) / sizeof(EEPROM_KEYS[0]); i++) {
        mac_key k = key_from_states(&EEPROM_KEYS[i]);
        uint8_t stream[SIG], plain[28], check[SIG];
        mac(&k, eeprom, SIG, stream);
        memcpy(plain, eeprom + SIG, sizeof(plain));
        rc4(stream, sizeof(stream), plain, sizeof(plain));
        mac(&k, plain, sizeof(plain), check);
        if (memcmp(check, eeprom, SIG) != 0) continue;
        memcpy(key, plain + 8, SIGIL_XBOX_KEY);
        return true;
    }
    return false;
}

/* ---- finding signatures ----------------------------------------------------------- */

typedef struct {
    size_t   file;       /* whose bytes [from, to) are signed */
    size_t   from, to;
    size_t   holder;     /* the file the signature is in, at `at` */
    size_t   at;
    bool     locked;     /* to the console */
    bool     blank;      /* the range holds the signature's own place, zeros while it is signed */
    bool     sized;      /* the file's length, 4 bytes, is signed after the range */
} seal;

typedef struct {
    sigil_zip_member *files;
    size_t            count;
    mac_key           title, hd;
    bool              has_hd;
    seal             *seals;
    size_t            seal_count, cap;
    int               rc;
} finder;

/* A range's two possible signatures. */
typedef struct { uint8_t plain[SIG], locked[SIG]; } signatures;

static void lock(const finder *f, signatures *s) {
    if (f->has_hd) mac(&f->hd, s->plain, SIG, s->locked);
}

static void sign_range(const finder *f, const seal *s, signatures *out) {
    const sigil_zip_member *m = &f->files[s->file];
    sigil_sha1 h = f->title.inner;
    sigil_sha1_update(&h, m->data + s->from, s->to - s->from);
    if (s->sized) {
        uint8_t len[4];
        sigil_write_le32(len, (uint32_t)m->len);
        sigil_sha1_update(&h, len, sizeof(len));
    }
    mac_of(&f->title, h, out->plain);
    lock(f, out);
}

static bool signed_by(const finder *f, const signatures *s, const uint8_t *at, bool *locked) {
    *locked = false;
    if (memcmp(at, s->plain, SIG) == 0) return true;
    *locked = true;
    return f->has_hd && memcmp(at, s->locked, SIG) == 0;
}

static void add_seal(finder *f, seal s) {
    for (size_t i = 0; i < f->seal_count; i++) {
        if (f->seals[i].holder == s.holder && f->seals[i].at == s.at) return;
    }
    if (f->seal_count == f->cap) {
        size_t cap = f->cap ? f->cap * 2 : 32;
        seal *grown = (seal *)realloc(f->seals, cap * sizeof(*grown));
        if (!grown) {
            f->rc = SIGIL_ERR_OOM;
            return;
        }
        f->seals = grown;
        f->cap = cap;
    }
    f->seals[f->seal_count++] = s;
}

/* Looks for the range's signature in [lo, hi) of `holder`. */
static bool look_in(finder *f, seal s, const signatures *sig, size_t holder, size_t lo, size_t hi) {
    const sigil_zip_member *m = &f->files[holder];
    if (hi > m->len) hi = m->len;
    for (size_t at = lo; at + SIG <= hi; at++) {
        if (!signed_by(f, sig, m->data + at, &s.locked)) continue;
        s.holder = holder;
        s.at = at;
        add_seal(f, s);
        return true;
    }
    return false;
}

static size_t folder_len(const char *name) {
    const char *slash = strrchr(name, '/');
    return slash ? (size_t)(slash - name) + 1 : 0;
}

/* Looks for the range's signature in the small files beside its own. */
static bool look_beside(finder *f, seal s, const signatures *sig) {
    const char *name = f->files[s.file].name;
    size_t n = folder_len(name);
    for (size_t i = 0; i < f->count; i++) {
        const sigil_zip_member *m = &f->files[i];
        if (i == s.file || m->len > NOTE_MAX || folder_len(m->name) != n || strncmp(m->name, name, n) != 0) continue;
        if (look_in(f, s, sig, i, 0, m->len)) return true;
    }
    return false;
}

/* The file's length without the run of `pad` it ends in. */
static size_t unpadded(const sigil_zip_member *m, uint8_t pad) {
    size_t n = m->len;
    while (n > 0 && m->data[n - 1] == pad) n--;
    return n;
}

/* The lengths a game may have taken for the file's: all of it, or up to the
 * zeros or spaces it is padded with. */
static void lengths_of(const sigil_zip_member *m, size_t out[3]) {
    out[0] = m->len;
    out[1] = unpadded(m, 0x00);
    out[2] = unpadded(m, 0x20);
}

static int by_size(const void *a, const void *b) {
    size_t x = *(const size_t *)a, y = *(const size_t *)b;
    return x < y ? -1 : x > y;
}

/* Signatures over the ranges that start at `from` and stop near the file's
 * end, or, from the file's start, after a short header: before the range, or
 * within EDGE bytes after it; one over the whole file may be in a file
 * beside it. One pass over the file hashes them all. */
static void find_from(finder *f, size_t file, size_t from) {
    const sigil_zip_member *m = &f->files[file];
    size_t lengths[3], stops[HEADER_MAX + 3 * (EDGE + 1)], n = 0;
    lengths_of(m, lengths);
    for (size_t to = 4; from == 0 && to <= HEADER_MAX && to < m->len; to += 4) stops[n++] = to;
    for (size_t l = 0; l < 3; l++) {
        for (size_t back = 0; back <= EDGE && back < lengths[l]; back++) stops[n++] = lengths[l] - back;
    }
    qsort(stops, n, sizeof(stops[0]), by_size);
    sigil_sha1 running = f->title.inner;
    size_t at = from;
    for (size_t i = 0; i < n; i++) {
        if (stops[i] <= at) continue;
        sigil_sha1_update(&running, m->data + at, stops[i] - at);
        at = stops[i];
        signatures sig;
        mac_of(&f->title, running, sig.plain);
        lock(f, &sig);
        seal s = { .file = file, .from = from, .to = at };
        if (!look_in(f, s, &sig, file, 0, from) && !look_in(f, s, &sig, file, at, at + EDGE + SIG) && from == 0 &&
            at == m->len) {
            look_beside(f, s, &sig);
        }
    }
}

/* Signatures inside a signed header, over the blocks after it (EA's "20CM"
 * files: 56 bytes signed at 56, holding at 0x10 and 0x24 the signatures of
 * the two blocks that follow, whose sizes are at 8 and 12). A block starts
 * after the header's signature or after one block, and is as long as one of
 * the numbers in the header says, or runs to the file's end. */
static void find_blocks(finder *f, size_t file, size_t header) {
    const sigil_zip_member *m = &f->files[file];
    size_t first = header + SIG, sizes[BLOCK_SIZES], n = 0;
    for (size_t at = 0; at + 4 <= header && n < BLOCK_SIZES; at += 4) {
        size_t v = sigil_read_le32(m->data + at);
        if (v >= 4 && first < m->len && v <= m->len - first) sizes[n++] = v;
    }
    for (size_t i = 0; i <= n; i++) {
        size_t from = i ? first + sizes[i - 1] : first;
        for (size_t k = 0; k <= n && from < m->len; k++) {
            size_t to = k ? from + sizes[k - 1] : m->len;
            if (to > m->len) continue;
            seal s = { .file = file, .from = from, .to = to };
            signatures sig;
            sign_range(f, &s, &sig);
            look_in(f, s, &sig, file, 0, header);
        }
    }
}

/* A file in blocks of one power of two, the last one shorter, each its data
 * and then the data's signature (Scarface). */
static void find_chain(finder *f, size_t file) {
    const sigil_zip_member *m = &f->files[file];
    for (size_t size = 256; size <= 65536 && size < m->len; size *= 2) {
        size_t before = f->seal_count;
        for (size_t from = 0; from < m->len; from += size) {
            size_t end = m->len - from > size ? from + size : m->len;
            if (end - from <= SIG) break;
            seal s = { .file = file, .from = from, .to = end - SIG };
            signatures sig;
            sign_range(f, &s, &sig);
            if (!look_in(f, s, &sig, file, s.to, end) && from == 0) break;
        }
        if (f->seal_count > before) return;
    }
}

/* A signature over the whole file, its own place in it zeros while it is
 * signed (Tony Hawk's Underground at 0, Buffy the Vampire Slayer after a
 * 16-byte header). */
static void find_blank(finder *f, size_t file) {
    const sigil_zip_member *m = &f->files[file];
    static const uint8_t ZEROS[SIG] = { 0 };
    size_t lengths[3];
    lengths_of(m, lengths);
    for (size_t l = 0; l < 3; l++) {
        size_t len = lengths[l];
        if (len <= 2 * SIG || (l && len == lengths[0])) continue;
        for (size_t i = 0; i < 11; i++) {
            size_t at = i < 9 ? i * 4 : len - (i == 9 ? 24 : SIG);
            if (at + SIG > len) continue;
            sigil_sha1 h = f->title.inner;
            sigil_sha1_update(&h, m->data, at);
            sigil_sha1_update(&h, ZEROS, SIG);
            sigil_sha1_update(&h, m->data + at + SIG, len - at - SIG);
            signatures sig;
            mac_of(&f->title, h, sig.plain);
            lock(f, &sig);
            seal s = { .file = file, .from = 0, .to = len, .blank = true };
            if (look_in(f, s, &sig, file, at, at + SIG)) return;
        }
    }
}

/* BioWare's archives (Star Wars: Knights of the Old Republic), signed in
 * three parts, each in a file beside: the header with the file's length
 * after it, the two lists that follow, and the data after those. */
static void find_archive(finder *f, size_t file) {
    const sigil_zip_member *m = &f->files[file];
    static const char *const TYPES[] = { "MOD V1.0", "ERF V1.0", "SAV V1.0", "HAK V1.0" };
    bool archive = false;
    for (size_t i = 0; i < 4 && m->len >= ERF_HEADER; i++) archive |= memcmp(m->data, TYPES[i], 8) == 0;
    if (!archive) return;
    size_t entries = sigil_read_le32(m->data + 0x10), list = sigil_read_le32(m->data + 0x1C);
    if (list < ERF_HEADER || list > m->len || entries > (m->len - list) / 8) return;
    size_t data = list + entries * 8;
    const seal parts[] = {
        { .file = file, .from = 0, .to = ERF_HEADER, .sized = true },
        { .file = file, .from = 0, .to = ERF_HEADER },
        { .file = file, .from = ERF_HEADER, .to = data },
        { .file = file, .from = data, .to = m->len },
    };
    for (size_t i = 0; i < 4; i++) {
        signatures sig;
        sign_range(f, &parts[i], &sig);
        look_beside(f, parts[i], &sig);
    }
}

/* ---- what the signatures account for ------------------------------------------------ */

/* `len` bytes too few to hold a signature once the run of one value they end in is left out. */
static bool too_short_to_sign(const uint8_t *d, size_t len) {
    size_t n = len;
    while (n > 0 && d[n - 1] == d[len - 1]) n--;
    return n < SIG;
}

/* Every byte of the file is in a signed range or a signature, but for runs
 * that can't hold a signature. Anything else may be a part this didn't find
 * the signature of. */
static bool accounted(const finder *f, size_t file) {
    const sigil_zip_member *m = &f->files[file];
    size_t at = 0;
    while (at < m->len) {
        size_t covered = at, next = m->len;
        for (size_t i = 0; i < f->seal_count; i++) {
            const seal *s = &f->seals[i];
            size_t spans[2][2] = { { s->from, s->to }, { s->at, s->at + SIG } };
            bool in[2] = { s->file == file, s->holder == file };
            for (size_t k = 0; k < 2; k++) {
                if (!in[k]) continue;
                if (spans[k][0] <= at && spans[k][1] > covered) covered = spans[k][1];
                if (spans[k][0] > at && spans[k][0] < next) next = spans[k][0];
            }
        }
        if (covered > at) {
            at = covered;
            continue;
        }
        if (!too_short_to_sign(m->data + at, next - at)) return false;
        at = next;
    }
    return true;
}

/* The file's own signatures; ones over other files it holds come with those files. */
static void find_seals(finder *f, size_t file) {
    const sigil_zip_member *m = &f->files[file];
    static const size_t STARTS[] = { 0, 20, 24, 4 };
    size_t first = f->seal_count;
    for (size_t i = 0; i < 4 && STARTS[i] < m->len && !accounted(f, file); i++) {
        find_from(f, file, STARTS[i]);
        for (size_t k = first; i == 0 && k < f->seal_count; k++) {
            seal s = f->seals[k];
            if (s.holder == file && s.at == s.to && s.to <= HEADER_MAX) find_blocks(f, file, s.to);
        }
    }
    if (!accounted(f, file)) find_archive(f, file);
    if (!accounted(f, file)) find_chain(f, file);
    if (!accounted(f, file)) find_blank(f, file);
    for (size_t from = 1; from < EDGE && from < m->len && m->len <= EVERY_START && !accounted(f, file); from++) {
        find_from(f, file, from);
    }
}

/* ---- files of the console's own ------------------------------------------------------ */

static bool named(const char *path, const char *name) {
    return strcasecmp(path + folder_len(path), name) == 0;
}

/* What the console writes beside a save for its dashboard. */
static bool console_file(const char *path) {
    return named(path, "TitleMeta.xbx") || named(path, "TitleImage.xbx") || named(path, "SaveMeta.xbx") ||
           named(path, "SaveImage.xbx");
}

/* In a title's folder of downloaded content or of its update. */
static bool downloaded(const char *path) {
    return strstr(path, "/$c/") || strstr(path, "/$C/") || strstr(path, "/$u/") || strstr(path, "/$U/");
}

/* Dead or Alive 2 Ultimate encrypts ups.dat under the console's network
 * address (xbased native/kernel/save_mac.c), which signing it again leaves
 * another console unable to read. */
static bool tied_to_address(const char *path) {
    return named(path, "ups.dat") && strstr(path, "/54430006/");
}

/* The signature a console puts at 0 of a downloaded title's ContentMeta.xbx:
 * HMAC-SHA1(HMAC-SHA1(hard-drive key, title id), the header after it), the
 * title id at 0x24 and the header's size at 0x18 (xbased xemu_import.c
 * resign_content). False when the header doesn't hold together. */
static bool content_signature(const mac_key *hd, const sigil_zip_member *m, uint8_t out[SIG]) {
    if (m->len < 0x28) return false;
    size_t size = sigil_read_le32(m->data + 0x18);
    if (size < 0x28 || size > m->len) return false;
    uint8_t key[SIG];
    mac(hd, m->data + 0x24, 4, key);
    mac_key k = key_from_bytes(key, sizeof(key));
    mac(&k, m->data + SIG, size - SIG, out);
    return true;
}

/* ---- signing again --------------------------------------------------------------------- */

/* The signature of `s` lies in the bytes `t` signs. */
static bool signed_over(const seal *s, const seal *t) {
    return s != t && s->holder == t->file && s->at < t->to && s->at + SIG > t->from;
}

/* Makes each signature again under f's keys, one another covers before the
 * one that covers it. A ring of them leaves the files in it loose. */
static void sign_again(finder *f, bool *loose) {
    bool *done = (bool *)calloc(f->seal_count ? f->seal_count : 1, sizeof(*done));
    if (!done) {
        f->rc = SIGIL_ERR_OOM;
        return;
    }
    for (bool moved = true; moved;) {
        moved = false;
        for (size_t i = 0; i < f->seal_count; i++) {
            const seal *s = &f->seals[i];
            bool waits = done[i];
            for (size_t k = 0; k < f->seal_count && !waits; k++) waits = !done[k] && signed_over(&f->seals[k], s);
            if (waits) continue;
            uint8_t *place = f->files[s->holder].data + s->at;
            signatures sig;
            if (s->blank) memset(place, 0, SIG);
            sign_range(f, s, &sig);
            memcpy(place, s->locked ? sig.locked : sig.plain, SIG);
            done[i] = moved = true;
        }
    }
    for (size_t i = 0; i < f->seal_count; i++) {
        if (!done[i]) loose[f->seals[i].file] = true;
    }
    free(done);
}

static void use_keys(finder *f, const sigil_xbox_console *c) {
    f->title = key_from_bytes(c->title, sizeof(c->title));
    f->hd = key_from_bytes(c->hd, sizeof(c->hd));
    f->has_hd = c->has_hd;
}

int sigil_xbox_reseal(sigil_zip_member *files, size_t count, const sigil_xbox_console *from,
                      const sigil_xbox_console *to, size_t *locked, bool *loose) {
    finder f;
    memset(&f, 0, sizeof(f));
    f.files = files;
    f.count = count;
    use_keys(&f, from);
    *locked = 0;
    memset(loose, 0, count * sizeof(*loose));
    mac_key to_hd = to ? key_from_bytes(to->hd, sizeof(to->hd)) : f.hd;
    for (size_t i = 0; i < count; i++) {
        sigil_zip_member *m = &files[i];
        uint8_t sig[SIG];
        if (downloaded(m->name)) {
            if (!named(m->name, "ContentMeta.xbx")) continue;
            loose[i] = !f.has_hd || !content_signature(&f.hd, m, sig) || memcmp(sig, m->data, SIG) != 0;
            if (loose[i]) continue;
            (*locked)++;
            if (to && content_signature(&to_hd, m, sig)) memcpy(m->data, sig, SIG);
        } else if (!console_file(m->name) && m->len <= SEARCH_MAX) {
            find_seals(&f, i);
        }
    }
    /* A file of others' signatures is accounted for only once every file has been looked at. */
    for (size_t i = 0; i < count; i++) {
        const char *name = files[i].name;
        if (downloaded(name) || console_file(name)) continue;
        loose[i] = tied_to_address(name) || !accounted(&f, i);
    }
    for (size_t i = 0; i < f.seal_count; i++) *locked += f.seals[i].locked;
    if (to && f.rc == SIGIL_OK) {
        use_keys(&f, to);
        sign_again(&f, loose);
    }
    free(f.seals);
    return f.rc;
}
