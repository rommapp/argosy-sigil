// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"
#include <stdlib.h>

int sigil_sfo_find(const uint8_t *data, size_t len, const char *key, size_t *offset, size_t *size) {
    if (!data || !key || !offset || !size) return SIGIL_ERR_INVALID_ARG;
    if (len < 20) return SIGIL_ERR_NOT_FOUND;

    uint32_t magic            = sigil_read_le32(data + 0);
    uint32_t key_table_start  = sigil_read_le32(data + 8);
    uint32_t data_table_start = sigil_read_le32(data + 12);
    uint32_t entries          = sigil_read_le32(data + 16);

    if (magic != SIGIL_SFO_MAGIC) return SIGIL_ERR_NOT_FOUND;
    if (key_table_start >= len || data_table_start >= len) return SIGIL_ERR_NOT_FOUND;
    if ((size_t)entries * 16 + 20 > len) return SIGIL_ERR_NOT_FOUND;

    size_t key_len = strlen(key);

    for (uint32_t i = 0; i < entries; i++) {
        const uint8_t *e = data + 20 + (size_t)i * 16;
        uint16_t key_off  = (uint16_t)(e[0] | (e[1] << 8));
        uint32_t data_len = sigil_read_le32(e + 4);
        uint32_t data_off = sigil_read_le32(e + 12);

        size_t k_abs = (size_t)key_table_start + key_off;
        if (k_abs >= len) continue;
        size_t k_max = len - k_abs;
        if (k_max < key_len + 1) continue;
        if (data[k_abs + key_len] != 0) continue;
        if (memcmp(data + k_abs, key, key_len) != 0) continue;

        size_t d_abs = (size_t)data_table_start + data_off;
        if (d_abs >= len) return SIGIL_ERR_IO;
        *offset = d_abs;
        *size = data_len < len - d_abs ? data_len : len - d_abs;
        return SIGIL_OK;
    }
    return SIGIL_ERR_NOT_FOUND;
}

int sigil_sfo_get_string(const uint8_t *data, size_t len,
                         const char *key,
                         char *out, size_t out_cap) {
    if (!data || !key || !out || out_cap == 0) return SIGIL_ERR_INVALID_ARG;
    size_t at = 0, size = 0;
    int rc = sigil_sfo_find(data, len, key, &at, &size);
    if (rc != SIGIL_OK) return rc;
    size_t copy = size < out_cap - 1 ? size : out_cap - 1;

    size_t out_i = 0;
    for (size_t j = 0; j < copy; j++) {
        uint8_t c = data[at + j];
        if (c == 0) break;
        if (c < 0x20 || c > 0x7E) break;
        out[out_i++] = (char)c;
    }
    out[out_i] = '\0';
    return out_i > 0 ? SIGIL_OK : SIGIL_ERR_NOT_FOUND;
}

#define TITLE_SFO_MAX   (256u * 1024u)
#define CONTENT_ID_LEN  36   /* UP9000-CUSA00005_00-RESOGUN000000000 */
#define CONTENT_ID_AT   7    /* its title id, nine characters after the first dash */
#define CONTENT_ID_NAME 9

int sigil_sfo_title(const sigil_io *io, sigil_platform platform, sigil_result *out) {
    if (!io || !io->read || !io->size) return SIGIL_ERR_NOT_FOUND;
    int64_t total = io->size(io->ctx);
    if (total <= 0) return SIGIL_ERR_NOT_FOUND;
    size_t want = (uint64_t)total < TITLE_SFO_MAX ? (size_t)total : TITLE_SFO_MAX;
    uint8_t *buf = (uint8_t *)malloc(want);
    if (!buf) return SIGIL_ERR_NOT_FOUND;

    int got = io->read(io->ctx, 0, buf, want);
    size_t len = got > 0 ? (size_t)got : 0;
    char title_id[sizeof(out->title_id) + 1] = {0};
    char content_id[CONTENT_ID_LEN + 1] = {0};
    /* One byte over save_id, so a value too long to fit reads as too long
     * instead of coming back cut to a folder name the game never used. */
    char save_dir[sizeof(out->save_id) + 1] = {0};
    bool found = len >= 4 && sigil_read_le32(buf) == SIGIL_SFO_MAGIC
        && sigil_sfo_get_string(buf, len, "TITLE_ID", title_id, sizeof(title_id)) == SIGIL_OK
        && title_id[0] != '\0' && strlen(title_id) < sizeof(out->title_id);
    if (found && (sigil_sfo_get_string(buf, len, "INSTALL_DIR_SAVEDATA", save_dir, sizeof(save_dir)) != SIGIL_OK
                  || strlen(save_dir) >= sizeof(out->save_id))) {
        save_dir[0] = '\0';
    }
    if (found && platform == SIGIL_PLATFORM_PS4 && !save_dir[0]
        && sigil_sfo_get_string(buf, len, "CONTENT_ID", content_id, sizeof(content_id)) == SIGIL_OK
        && strlen(content_id) >= CONTENT_ID_AT + CONTENT_ID_NAME) {
        memcpy(save_dir, content_id + CONTENT_ID_AT, CONTENT_ID_NAME);
        save_dir[CONTENT_ID_NAME] = '\0';
    }
    free(buf);
    if (!found) return SIGIL_ERR_NOT_FOUND;

    sigil_result_init(out);
    out->platform = platform;
    out->usage = SIGIL_USAGE_FOLDER_EXACT;
    size_t n = strlen(title_id);
    memcpy(out->title_id, title_id, n + 1);
    memcpy(out->raw_serial, title_id, n + 1);
    const char *save = save_dir[0] ? save_dir : title_id;
    memcpy(out->save_id, save, strlen(save) + 1);
    out->source = SIGIL_SOURCE_BINARY;
    return SIGIL_OK;
}
