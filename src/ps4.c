// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* A PS4 title is identified by sce_sys/param.sfo, as shadPS4 0.22.0 (f8a5e86)
 * reads it: its serial is the title id inside CONTENT_ID, else TITLE_ID
 * (src/emulator.cpp), and its saves sit in one folder named by
 * INSTALL_DIR_SAVEDATA, else by that serial (initialize() in
 * src/core/libraries/save_data/savedata.cpp).
 *
 * As for a Vita title, an io without a param.sfo that has a TITLE_ID is
 * SIGIL_ERR_NOT_FOUND, and the caller scans the file name when its options
 * allow the fallback. */
int sigil_extract_ps4(const sigil_io *io, const char *filename_hint,
                      const sigil_options *opts, sigil_result *out) {
    (void)filename_hint;
    (void)opts;
    return sigil_sfo_title(io, SIGIL_PLATFORM_PS4, out);
}
