// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* A Vita title is identified by TITLE_ID in sce_sys/param.sfo, the same file
 * Vita3K reads to identify installed content (vita3k/interface.cpp). Dumps in
 * circulation carry it at app/<TITLEID>/sce_sys/param.sfo inside a zip, which
 * the archive member reader reaches directly, so the identifier comes from the
 * binary rather than from a bracket in the file name.
 *
 * Saves land in ux0:user/00/savedata/<SAVEDIR>, one exact directory per title
 * rather than a prefixed family. A title that shares another title's saves (a
 * sequel, another region) names that folder in INSTALL_DIR_SAVEDATA; firmware
 * and Vita3K both save there instead of under TITLE_ID.
 *
 * Only `io` is read: when it holds no param.sfo with a TITLE_ID, the result is
 * SIGIL_ERR_NOT_FOUND, and the caller scans the file name when its options
 * allow the fallback. */
int sigil_extract_psvita(const sigil_io *io, const char *filename_hint,
                         const sigil_options *opts, sigil_result *out) {
    (void)filename_hint;
    (void)opts;
    return sigil_sfo_title(io, SIGIL_PLATFORM_PSVITA, out);
}
