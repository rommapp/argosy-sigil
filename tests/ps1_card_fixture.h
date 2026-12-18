// SPDX-License-Identifier: MPL-2.0
#ifndef SIGIL_TEST_PS1_CARD_FIXTURE_H
#define SIGIL_TEST_PS1_CARD_FIXTURE_H

#include <stdint.h>
#include <string.h>

#define PS1_FIXTURE_CARD_SIZE (128 * 1024)

/* A raw PS1 card holding one save of `blocks` blocks named `name`, its data
 * bytes `i * 13 + seed`, as the Kotlin binding's FileAccessTest builds one. */
static void ps1_fixture_card(uint8_t card[PS1_FIXTURE_CARD_SIZE], const char *name, int blocks, uint8_t seed) {
    memset(card, 0, PS1_FIXTURE_CARD_SIZE);
    card[0] = 'M';
    card[1] = 'C';
    for (int frame = 1; frame < 16; frame++) {
        card[frame * 128] = 0xA0;
        card[frame * 128 + 8] = 0xFF;
        card[frame * 128 + 9] = 0xFF;
    }
    for (int i = 0; i < blocks; i++) {
        uint8_t *f = card + (1 + i) * 128;
        uint8_t state = i == 0 ? 0x51 : i == blocks - 1 ? 0x53 : 0x52;
        uint32_t size = i == 0 ? (uint32_t)blocks * 8192 : 0;
        uint32_t link = i == blocks - 1 ? 0xFFFF : (uint32_t)(1 + i);
        f[0] = state;
        f[4] = (uint8_t)size;
        f[5] = (uint8_t)(size >> 8);
        f[6] = (uint8_t)(size >> 16);
        f[7] = (uint8_t)(size >> 24);
        f[8] = (uint8_t)link;
        f[9] = (uint8_t)(link >> 8);
        if (i == 0) memcpy(f + 10, name, strlen(name));
    }
    for (int i = 0; i < blocks * 8192; i++) card[8192 + i] = (uint8_t)(i * 13 + seed);
}

#endif
