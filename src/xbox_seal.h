// SPDX-License-Identifier: MPL-2.0
/* The signatures original Xbox games put on their saves: finding them under
 * one console's keys and making them again under another's. */
#ifndef SIGIL_XBOX_SEAL_H
#define SIGIL_XBOX_SEAL_H

#include "sigil_internal.h"

#define SIGIL_XBOX_KEY 16u

/* What a game signs its saves with on one console. */
typedef struct {
    uint8_t title[SIGIL_XBOX_KEY];   /* the title key the kernel gives the game */
    uint8_t hd[SIGIL_XBOX_KEY];      /* the console's hard-drive key, from its EEPROM */
    bool    has_hd;                  /* false when no EEPROM says it: a console-locked signature can't be told */
} sigil_xbox_console;

/** The title key a retail console gives the game whose XBE certificate holds `signature_key`. */
void sigil_xbox_title_key(const uint8_t signature_key[SIGIL_XBOX_KEY], uint8_t key[SIGIL_XBOX_KEY]);

/** The hard-drive key in the encrypted section of a 256-byte EEPROM image; false when no console's key opens it. */
bool sigil_xbox_eeprom_key(const uint8_t *eeprom, size_t len, uint8_t key[SIGIL_XBOX_KEY]);

/**
 * Finds each signature in a game's files made under `from`, and with `to` makes it again under that console's
 * keys, in place. `files` are the game's, named as in a unit. `*locked` counts the signatures locked to the
 * console. `loose[i]` is true for a file holding bytes no signature found accounts for, which may hold one
 * this can't find or none at all; a file over 128 MiB is not searched and is loose. The files the console
 * writes itself (TitleMeta.xbx, SaveImage.xbx) and downloaded content other than its ContentMeta.xbx carry no
 * signature of the game's and are never loose.
 */
int sigil_xbox_reseal(sigil_zip_member *files, size_t count, const sigil_xbox_console *from,
                      const sigil_xbox_console *to, size_t *locked, bool *loose);

#endif
