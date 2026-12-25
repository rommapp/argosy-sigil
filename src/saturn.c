// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* A Saturn disc boots from the IP.BIN header in the first sector of its data
 * track, which starts with the hardware id "SEGA SEGASATURN" and holds the
 * product number at 0x20 (Cs2GetIP in yabause/src/cs2.c, libretro/yabause
 * at 80f30eb). The product number's width varies: the version that follows
 * it ("V1.000") starts at 0x2A on most discs, at 0x28 on Battle Arena
 * Toshinden Remix (USA) ("MK-81029V1.000"), and is missing on Swagman
 * (Europe). Beetle Saturn takes the 16 bytes from 0x20, cuts them at the
 * last 'V' and trims what precedes it (CalcGameID in disc.c,
 * libretro/beetle-saturn-libretro at 0094b49); sigil does the same, and
 * trims the whole 16 bytes when there is no 'V'. The game's name is the 112
 * bytes at 0x60, and the device information the 8 bytes at 0x38, `CD-1/2`
 * for the first of two discs (Cs2GetIP, Yabause/yabause at 7e38821).
 *
 * Yabause takes the device information as a string and decodes nothing, and
 * some discs spell it otherwise. Read from the local Redump set
 * (docs/platforms/saturn.md, "Disc numbers"): spaces before it (BattleSport
 * (USA) ` CD-1/1 `, NFL '97 (USA) (Rev A) `  CD-1/1`), a space for the
 * hyphen (Contra - Legacy of War (USA) `CD 1/1  `), and a backslash for the
 * slash (Ghen War (USA), Congo - The Movie (USA) `CD-1\1  `). Sigil reads
 * those as the disc and count they spell, and nothing from any other
 * spelling (Rise 2 - Resurrection (USA) `2CD-1/1 `). */

#define SATURN_MAGIC       "SEGA SEGASATURN"
#define SATURN_MAGIC_LEN   15
#define SATURN_PRODUCT_OFF 0x20
#define SATURN_ID_LEN      SIGIL_SATURN_PRODUCT_LEN
#define SATURN_TITLE_OFF   0x60
#define SATURN_TITLE_LEN   112
#define SATURN_DISC_OFF    0x38
#define SATURN_DISC_LEN    8

/* The device information's disc and count, in the spellings the comment
 * above lists. */
static void read_disc(const uint8_t info[SATURN_DISC_LEN], uint32_t *number, uint32_t *count) {
    size_t i = 0;
    while (i < SATURN_DISC_LEN && info[i] == ' ') i++;
    if (i + 3 > SATURN_DISC_LEN || info[i] != 'C' || info[i + 1] != 'D' || (info[i + 2] != '-' && info[i + 2] != ' ')) {
        return;
    }
    uint8_t field[SATURN_DISC_LEN];
    size_t len = SATURN_DISC_LEN - i - 3;
    for (size_t k = 0; k < len; k++) field[k] = info[i + 3 + k] == '\\' ? '/' : info[i + 3 + k];
    sigil_sega_disc_field(field, len, number, count);
}

static size_t up_to_version(const uint8_t *field) {
    size_t len = 0;
    while (len < SATURN_ID_LEN && field[len] != '\0') len++;
    for (size_t i = len; i > 0; i--) {
        if (field[i - 1] == 'V') return i - 1;
    }
    return len;
}

int sigil_extract_saturn(const sigil_io *io, const char *filename_hint,
                         const sigil_options *opts, sigil_result *out) {
    (void)filename_hint;
    (void)opts;

    sigil_result_init(out);
    out->platform = SIGIL_PLATFORM_SATURN;
    out->usage    = SIGIL_USAGE_FILE_PREFIX;

    if (!io || !io->read) return SIGIL_ERR_INVALID_ARG;

    uint8_t header[SATURN_PRODUCT_OFF + SATURN_ID_LEN];
    int rc = sigil_io_read_exact(io, 0, header, sizeof(header));
    if (rc != SIGIL_OK) return rc;
    if (memcmp(header, SATURN_MAGIC, SATURN_MAGIC_LEN) != 0) return SIGIL_ERR_NOT_FOUND;

    const uint8_t *field = header + SATURN_PRODUCT_OFF;
    rc = sigil_sega_product_field(field, up_to_version(field), out->title_id, sizeof(out->title_id));
    if (rc != SIGIL_OK) return rc;
    uint8_t title[SATURN_TITLE_LEN];
    if (sigil_io_read_exact(io, SATURN_TITLE_OFF, title, sizeof(title)) == SIGIL_OK) {
        sigil_sega_title_field(title, sizeof(title), out->header_title, sizeof(out->header_title));
    }
    uint8_t disc[SATURN_DISC_LEN];
    if (sigil_io_read_exact(io, SATURN_DISC_OFF, disc, sizeof(disc)) == SIGIL_OK) {
        read_disc(disc, &out->disc_number, &out->disc_count);
    }

    memcpy(out->raw_serial, out->title_id, strlen(out->title_id) + 1);
    out->source = SIGIL_SOURCE_BINARY;
    return SIGIL_OK;
}
