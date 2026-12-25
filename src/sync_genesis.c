// SPDX-License-Identifier: MPL-2.0
/* Collect and restore for Mega Drive, 32X, Master System and Game Gear carts,
 * read from Genesis Plus GX at a7985a9 and PicoDrive at 733c711. Both cores
 * keep each byte of a cart's save RAM at the address the game wrote it to.
 * On Master System and Game Gear, and for an EEPROM, that is the same offset
 * in both files. For Mega Drive RAM it is when the save's start address,
 * made even, is a multiple of 64 KiB, as 0x200000 is: Genesis Plus GX indexes
 * the address's low 16 bits (core/cart_hw/sram.c sram_read_byte), PicoDrive
 * the address less its start made even (pico/memory.c PicoRead8_sram,
 * pico/cart.c PicoCartDetect). They differ in what they fill the rest with
 * and how much of it they save:
 *
 * - Genesis Plus GX keeps the cart's 64 KiB save window (core/cart_hw/sram.c,
 *   eeprom_i2c.c, sms_cart.c), 0xFF where the game never wrote, and saves up
 *   to the last byte that isn't 0xFF (libretro.c retro_get_memory_size).
 * - PicoDrive keeps the window from the save's start address at the size the
 *   ROM header gives, 8 KiB for an EEPROM and 32 KiB for every Master System
 *   and Game Gear cart (pico/cart.c PicoCartDetect, PicoCartDetectMS), 0x00
 *   where the game never wrote (0xFF on the carts carthw.cfg marks
 *   filled_sram), and saves all of it.
 *
 * A frontend reads a file into the start of the core's RAM, up to the core's
 * size (RetroArch save.c content_load_ram_file at v1.22.2), and leaves the
 * rest as the core filled it. The unit is the RAM as the emulator's file
 * holds it. Its identity leaves out trailing 0xFF, so Genesis Plus GX's file
 * and the file restore pads with 0xFF for PicoDrive share one, as does the
 * file PicoDrive saves after loading one padded to PicoDrive's whole size. A
 * save PicoDrive starts from nothing, or from a shorter file, has 0x00 where
 * Genesis Plus GX has 0xFF, and an identity of its own. A RAM of 0xFF alone
 * holds no save: Genesis Plus GX writes no file for one
 * (retro_get_memory_size gives 0).
 *
 * Restore writes Genesis Plus GX's file without the trailing 0xFF, within its
 * 64 KiB window, and PicoDrive's padded with 0xFF, so the game reads in
 * PicoDrive the bytes it read in Genesis Plus GX: to 32 KiB, PicoDrive's size,
 * on Master System and Game Gear; on Mega Drive and 32X, where sigil doesn't
 * know PicoDrive's size, to the length of the file already there when that
 * file holds the whole save, else not at all. There PicoDrive's file can be
 * shorter or longer than PicoDrive's RAM. Restore also takes a zip of the one
 * save, under RomM's neutral name save.sram or an emulator's.
 *
 * Pizza Boy SC, which publishes no source, keeps a Mega Drive cart's 8-bit
 * RAM on the odd addresses packed: the RAM's own bytes alone, as many as the
 * header's range holds, 0x00 where the game never wrote. Collect spreads
 * them to the odd offsets with 0xFF between, the form above; restore packs
 * the odd offsets, 0xFF past the end of a shorter unit. That rests on real
 * files (tests/fixtures/saves/genesis/manifest.tsv, pizzaboy-sf-*): Shining
 * Force (USA), header range 0x200001-0x203FFF, saved by Pizza Boy SC Basic
 * 1.2.21 as 8,192 bytes, and Genesis Plus GX loaded it spread, as Pizza Boy
 * loaded a Genesis Plus GX save packed. Other carts refuse until a real file
 * shows their form. */
#include "sync_internal.h"

/* Sigil's own limit on a save file for these carts, not a size either core
 * keeps: a longer file is refused. Genesis Plus GX keeps at most 64 KiB
 * (core/cart_hw/sram.c sram_init). PicoDrive keeps 8 KiB for an EEPROM
 * whatever its range, and every carthw.cfg range wider than 64 KiB is an
 * EEPROM's; 32 KiB on Master System and Game Gear; and otherwise the range
 * carthw.cfg or the ROM header gives (pico/cart.c PicoCartDetect), at most
 * 64 KiB in carthw.cfg. A header may name more than the limit, and sigil
 * refuses that save. */
#define SEGA_MAX_RAM   (1024u * 1024u)
#define SEGA_GPGX_RAM  0x10000u  /* Genesis Plus GX's save window */
#define SEGA_8BIT_RAM  0x8000u   /* PicoDrive's Master System and Game Gear size */
#define SEGA_SRAM_NAME "save.sram"

typedef enum { FORM_AS_IS, FORM_GPGX, FORM_PICODRIVE, FORM_PIZZABOY } sega_form;

/* The form a core keeps the save in, by layout id (Genesis Plus GX Wide saves
 * as Genesis Plus GX does); a core sigil hasn't read keeps the bytes as they
 * came. */
static sega_form form_of(const char *layout) {
    if (!layout) return FORM_AS_IS;
    if (strcmp(layout, "genesis_plus_gx") == 0 || strcmp(layout, "genesis_plus_gx_wide") == 0) return FORM_GPGX;
    if (strcmp(layout, "picodrive") == 0) return FORM_PICODRIVE;
    if (strcmp(layout, "pizzaboysc_standalone") == 0) return FORM_PIZZABOY;
    return FORM_AS_IS;
}

/* The header's RAM type bits for 8-bit RAM on the odd addresses (BlastEm
 * romdb.h RAM_FLAG_ODD and RAM_FLAG_MASK at 3d3f23d70170), and PicoDrive's
 * EEPROM bit in the byte after (pico/cart.c PicoCartDetect at 733c711). */
#define SEGA_RAM_BUS_MASK 0x1800u
#define SEGA_RAM_ODD      0x1800u
#define SEGA_RAM_EEPROM   0x0040u

/* The number of bytes Pizza Boy SC keeps for the request's cart, from the ROM
 * header the request's result carries. SIGIL_ERR_INVALID_ARG without a
 * Genesis result of SIGIL_RESULT_V7; SIGIL_ERR_UNSUPPORTED_FORMAT, naming the
 * save, for a cart whose form no real file has shown: anything but 8-bit RAM
 * on the odd addresses from a start that, made even, is a multiple of 64 KiB
 * below 0x800000, and every Master System, Game Gear and 32X cart. */
static int pizzaboy_size(const sigil_sync_request *req, size_t *size, sigil_sync_result *r) {
    const sigil_result *game = req->save.result;
    if (!game || game->struct_version < SIGIL_RESULT_V7 || game->platform != SIGIL_PLATFORM_GENESIS) {
        return SIGIL_ERR_INVALID_ARG;
    }
    uint32_t start = game->genesis_ram_start & 0xFFFFFEu;
    uint32_t end = (game->genesis_ram_end & 0xFFFFFFu) | 1u;
    bool odd = (game->genesis_ram_type & SEGA_RAM_BUS_MASK) == SEGA_RAM_ODD &&
               !(game->genesis_ram_type & SEGA_RAM_EEPROM);
    const char *slug = sigil_layout_platform(req->save.platform);
    if (strcmp(slug, "genesis") != 0 || !odd || start & 0xFFFFu || start >= 0x800000u || end < start ||
        end - start >= SEGA_GPGX_RAM) {
        sigil_sync_cart_name(req, ".sav", r->problem, sizeof(r->problem));
        return SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
    *size = (end - start + 1) / 2;
    return SIGIL_OK;
}

/* Pizza Boy SC's packed file spread to the odd offsets, 0xFF between, into
 * `*ram` (malloc'd). A file that isn't the cart's size is one sigil can't
 * place: SIGIL_ERR_UNSUPPORTED_FORMAT, naming it. */
static int pizzaboy_spread(const sigil_sync_request *req, size_t size, const uint8_t *packed, size_t len,
                           uint8_t **ram, size_t *ram_len, sigil_sync_result *r) {
    if (len != size) {
        sigil_sync_cart_name(req, ".sav", r->problem, sizeof(r->problem));
        return SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
    *ram = (uint8_t *)malloc(size * 2);
    if (!*ram) return SIGIL_ERR_OOM;
    memset(*ram, 0xFF, size * 2);
    for (size_t n = 0; n < size; n++) (*ram)[2 * n + 1] = packed[n];
    *ram_len = size * 2;
    return SIGIL_OK;
}

/* The length up to the last byte that isn't 0xFF, as Genesis Plus GX saves. */
static size_t trimmed_len(const uint8_t *ram, size_t len) {
    while (len && ram[len - 1] == 0xFF) len--;
    return len;
}

/* The save's identity; empty for an erased RAM, which holds no save. */
static void identity_of(const uint8_t *ram, size_t len, char out[33]) {
    out[0] = '\0';
    if (!sigil_sync_cart_erased(ram, len)) sigil_md5_of(ram, trimmed_len(ram, len), out);
}

/* The length restore pads PicoDrive's file for the save `ram` to; 0 writes
 * the save as it came. On Master System and Game Gear it is PicoDrive's size,
 * 32 KiB for every cart (pico/cart.c PicoCartDetectMS). On Mega Drive and 32X
 * PicoDrive's size comes from the ROM header and carthw.cfg (PicoCartDetect),
 * which sigil doesn't read, so it is the length of the file already there,
 * and only when that file holds the whole save. That file is PicoDrive's size
 * only if PicoDrive wrote it: in a saves folder both cores share, Genesis
 * Plus GX may have written it, trimmed or at its whole 64 KiB. */
static size_t picodrive_len(const sigil_sync_request *req, const uint8_t *ram, size_t len, size_t local_len) {
    const char *slug = sigil_layout_platform(req->save.platform);
    if (strcmp(slug, "sms") == 0 || strcmp(slug, "gamegear") == 0) return SEGA_8BIT_RAM;
    return local_len >= trimmed_len(ram, len) ? local_len : 0;
}

/* The bytes restore writes: the RAM in the form of the request's core, cut
 * to the RAM the core keeps where sigil knows it (Genesis Plus GX's 64 KiB
 * window, PicoDrive's 32 KiB on Master System and Game Gear), since a byte
 * past it is one the game can't read there. A RAM of 0xFF alone keeps its
 * length for Genesis Plus GX, which reads the same either way, so the file
 * isn't empty. Pizza Boy SC gets the odd offsets packed to `packed_size`. */
static int file_bytes(const sigil_sync_request *req, const uint8_t *ram, size_t len, size_t local_len,
                      size_t packed_size, uint8_t **out, size_t *out_len) {
    switch (form_of(req->save.layout)) {
    case FORM_PIZZABOY:
        *out = (uint8_t *)malloc(packed_size);
        if (!*out) return SIGIL_ERR_OOM;
        for (size_t n = 0; n < packed_size; n++) (*out)[n] = 2 * n + 1 < len ? ram[2 * n + 1] : 0xFF;
        *out_len = packed_size;
        return SIGIL_OK;
    case FORM_GPGX: {
        size_t kept = len < SEGA_GPGX_RAM ? len : SEGA_GPGX_RAM;
        size_t used = trimmed_len(ram, kept);
        *out_len = used ? used : kept;
        break;
    }
    case FORM_PICODRIVE: {
        size_t size = picodrive_len(req, ram, len, local_len);
        *out_len = size ? size : len;
        break;
    }
    default:
        *out_len = len;
        break;
    }
    *out = (uint8_t *)malloc(*out_len ? *out_len : 1);
    if (!*out) return SIGIL_ERR_OOM;
    memset(*out, 0xFF, *out_len);
    memcpy(*out, ram, len < *out_len ? len : *out_len);
    return SIGIL_OK;
}

/* The RAM a unit carries: the raw file, or a zip of the one save under RomM's
 * neutral name `save.sram` or as an emulator's `.srm` or `.sav`. `*ram` is
 * malloc'd. */
static int read_unit(const uint8_t *unit, size_t len, uint8_t **ram, size_t *ram_len, sigil_sync_result *r) {
    *ram = NULL;
    *ram_len = 0;
    if (len < 4 || sigil_read_le32(unit) != 0x04034b50u) {
        if (!len) return SIGIL_ERR_NOT_FOUND;
        if (len > SEGA_MAX_RAM) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        r->shape = SIGIL_SAVE_SHAPE_SINGLE;
        *ram = (uint8_t *)malloc(len);
        if (!*ram) return SIGIL_ERR_OOM;
        memcpy(*ram, unit, len);
        *ram_len = len;
        return SIGIL_OK;
    }
    sigil_zip_member *members = NULL;
    size_t count = 0;
    int rc = sigil_zip_read_mem(unit, len, SEGA_MAX_RAM, &members, &count);
    if (rc == SIGIL_OK && count != 1) rc = count ? SIGIL_ERR_UNSUPPORTED_FORMAT : SIGIL_ERR_NOT_FOUND;
    if (rc == SIGIL_OK) {
        const sigil_zip_member *m = &members[0];
        if (strcmp(m->name, SEGA_SRAM_NAME) != 0 && !sigil_ends_with(m->name, ".srm") &&
            !sigil_ends_with(m->name, ".sav")) {
            snprintf(r->problem, sizeof(r->problem), "%s", m->name);
            rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
        } else if (!m->len) {
            rc = SIGIL_ERR_NOT_FOUND;
        } else {
            r->shape = SIGIL_SAVE_SHAPE_MULTI;
            *ram = members[0].data;
            *ram_len = m->len;
            members[0].data = NULL;
        }
    }
    if (members) sigil_zip_members_free(members, count);
    return rc;
}

int sigil_sync_collect_genesis(sigil_sync_ctx *x, sigil_sync_result *r) {
    sigil_sync_cart_file f;
    uint8_t *ram = NULL;
    size_t len = 0;
    size_t packed_size = 0;
    bool packed = form_of(x->req->save.layout) == FORM_PIZZABOY;
    int rc = packed ? pizzaboy_size(x->req, &packed_size, r) : SIGIL_OK;
    if (rc == SIGIL_OK) rc = sigil_sync_cart_file_of(x->req, &f);
    if (rc == SIGIL_OK) rc = sigil_sync_cart_read(x->req, &f, SEGA_MAX_RAM, &ram, &len);
    if (rc == SIGIL_OK && ram && packed) {
        uint8_t *spread = NULL;
        rc = pizzaboy_spread(x->req, packed_size, ram, len, &spread, &len, r);
        free(ram);
        ram = spread;
    }
    if (rc == SIGIL_OK && ram && !sigil_sync_cart_erased(ram, len)) {
        identity_of(ram, len, r->identity_hash);
        sigil_md5_of(ram, len, r->content_hash);
        r->data = ram;
        r->len = len;
        r->shape = SIGIL_SAVE_SHAPE_SINGLE;
        sigil_sync_cart_name(x->req, ".srm", r->artifact, sizeof(r->artifact));
        ram = NULL;
    }
    free(ram);
    return rc;
}

int sigil_sync_restore_genesis(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                               char local_identity[33]) {
    size_t packed_size = 0;
    bool packed = form_of(x->req->save.layout) == FORM_PIZZABOY;
    int rc = packed ? pizzaboy_size(x->req, &packed_size, r) : SIGIL_OK;
    if (rc != SIGIL_OK) return rc;
    uint8_t *ram = NULL;
    size_t ram_len = 0;
    rc = read_unit(unit, len, &ram, &ram_len, r);
    if (rc != SIGIL_OK) return rc;
    identity_of(ram, ram_len, r->identity_hash);

    sigil_sync_cart_file f;
    uint8_t *local = NULL;
    size_t local_len = 0;
    rc = sigil_sync_cart_file_of(x->req, &f);
    if (rc == SIGIL_OK) rc = sigil_sync_cart_read(x->req, &f, SEGA_MAX_RAM, &local, &local_len);
    if (rc == SIGIL_OK && local && packed) {
        uint8_t *spread = NULL;
        size_t spread_len = 0;
        rc = pizzaboy_spread(x->req, packed_size, local, local_len, &spread, &spread_len, r);
        if (rc == SIGIL_OK) identity_of(spread, spread_len, local_identity);
        free(spread);
    } else if (rc == SIGIL_OK && local) {
        identity_of(local, local_len, local_identity);
    }
    free(local);
    bool already = false;
    if (rc == SIGIL_OK && sigil_sync_blocks_restore(x, local_identity, r->identity_hash,
                                                    sigil_sync_state_get(&x->state, "synced", x->game), &already)) {
        r->conflict = 1;
        rc = SIGIL_ERR_CONFLICT;
    }
    if (rc == SIGIL_OK && !f.path[0]) {
        sigil_sync_cart_name(x->req, ".srm", r->problem, sizeof(r->problem));
        rc = SIGIL_ERR_NO_TARGET;
    }
    /* The same save in the other core's form is written again, so the file
     * is the one the request's core reads. */
    uint8_t *file = NULL;
    size_t file_len = 0;
    if (rc == SIGIL_OK) rc = file_bytes(x->req, ram, ram_len, local_len, packed_size, &file, &file_len);
    if (rc == SIGIL_OK && !sigil_sync_file_holds(x->req, f.path, file, file_len)) {
        rc = sigil_sync_put(x->req, f.path, file, file_len);
    }
    free(file);
    free(ram);
    return rc;
}
