// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* A Mega Drive ROM holds "SEGA" at 0x100. Genesis Plus GX takes a file
 * without it whose size is an odd number of 512-byte blocks for an
 * interleaved .smd dump, with a 512-byte header before blocks whose bytes
 * are reordered (core/loadrom.c load_rom, lines 673-688 at a7985a9), so
 * sigil reads only a file with "SEGA" there.
 *
 * The header's backup RAM entry is "RA" at 0x1B0, then a type at 0x1B2 and
 * the RAM's first and last addresses as big-endian words at 0x1B4 and 0x1B8
 * (Genesis Plus GX core/cart_hw/sram.c sram_init at a7985a9; PicoDrive
 * pico/cart.c PicoCartDetect at 733c711, where bit 0x40 of 0x1B3 marks an
 * EEPROM; BlastEm romdb.c read_ram_header at 3d3f23d70170, where 0x1B2 &
 * 0x18 is 0x18 for RAM on the odd addresses, 0x10 the even ones, and 0x00
 * both). */

#define GENESIS_MAGIC_OFF 0x100
#define GENESIS_RAM_OFF   0x1B0
#define GENESIS_HEADER_LEN 0x1BC

int sigil_extract_genesis(const sigil_io *io, const char *filename_hint,
                          const sigil_options *opts, sigil_result *out) {
    (void)filename_hint;
    (void)opts;

    sigil_result_init(out);
    out->platform = SIGIL_PLATFORM_GENESIS;
    out->usage    = SIGIL_USAGE_FILE_PREFIX;

    if (!io || !io->read) return SIGIL_ERR_INVALID_ARG;

    uint8_t rom[GENESIS_HEADER_LEN];
    if (sigil_io_read_exact(io, 0, rom, sizeof(rom)) != SIGIL_OK) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    if (memcmp(rom + GENESIS_MAGIC_OFF, "SEGA", 4) != 0) return SIGIL_ERR_UNSUPPORTED_FORMAT;

    const uint8_t *ram = rom + GENESIS_RAM_OFF;
    if (ram[0] == 'R' && ram[1] == 'A') {
        out->genesis_ram_type  = (uint32_t)ram[2] << 8 | ram[3];
        out->genesis_ram_start = sigil_read_be32(ram + 4);
        out->genesis_ram_end   = sigil_read_be32(ram + 8);
    }
    out->source = SIGIL_SOURCE_BINARY;
    return SIGIL_OK;
}
