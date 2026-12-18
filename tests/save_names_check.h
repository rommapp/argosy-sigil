// SPDX-License-Identifier: MPL-2.0
#ifndef SIGIL_TEST_SAVE_NAMES_CHECK_H
#define SIGIL_TEST_SAVE_NAMES_CHECK_H

#include "sigil_internal.h"

static bool table_gives(const char *platform, const char *save, const char *const *ids, size_t count) {
    return sigil_save_names_match(sigil_save_name_table, sigil_save_name_table_count, platform, save, ids, count);
}

/* The shipped table gives `save` to `id`; or, when `with` lists the other
 * products that write it (NULL-terminated, up to two), to `id` and them
 * together and to neither `id` nor them alone, so each has its row. */
static bool named_rows_hold(const char *platform, const char *id, const char *save, const char *const with[3]) {
    const char *ids[4] = { id };
    size_t n = 1;
    while (n < 4 && with[n - 1]) {
        ids[n] = with[n - 1];
        n++;
    }
    if (n == 1) return table_gives(platform, save, ids, 1);
    return table_gives(platform, save, ids, n) && !table_gives(platform, save, ids, 1)
        && !table_gives(platform, save, ids + 1, n - 1);
}

#endif
