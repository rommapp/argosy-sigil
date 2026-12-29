# SPDX-License-Identifier: MPL-2.0
"""cffi API-mode builder for the sigil C library.

Compiles the sigil._sigil extension against the static libs in
../../build-python. Run via `make build` (or directly after the cmake step).
"""

import os

from cffi import FFI

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
INCLUDE_DIR = os.path.join(ROOT, "include")
LIB_DIR = os.environ.get("SIGIL_LIB_DIR", os.path.join(ROOT, "build-python"))

ffibuilder = FFI()

ffibuilder.cdef(
    """
#define SIGIL_RESULT_V1 ...
#define SIGIL_RESULT_V2 ...
#define SIGIL_RESULT_V3 ...
#define SIGIL_RESULT_V4 ...
#define SIGIL_RESULT_V5 ...
#define SIGIL_RESULT_V6 ...
#define SIGIL_RESULT_V7 ...
#define SIGIL_FEATURE_RTC ...
#define SIGIL_FEATURE_MBC2 ...
#define SIGIL_FEATURE_GBA_SRAM ...
#define SIGIL_FEATURE_GBA_FLASH ...
#define SIGIL_FEATURE_GBA_FLASH1M ...
#define SIGIL_FEATURE_GBA_EEPROM ...
#define SIGIL_FEATURE_GB_SCRATCH_GEN1 ...
#define SIGIL_FEATURE_GB_SCRATCH_GOLD_SILVER ...
#define SIGIL_FEATURE_GB_SCRATCH_CRYSTAL ...
#define SIGIL_FEATURE_SAVES_DECLARED ...
#define SIGIL_FEATURE_ACCOUNT_SAVE ...
#define SIGIL_FEATURE_DEVICE_SAVE ...
#define SIGIL_SUPPORT_V1 ...
#define SIGIL_OPTIONS_V1 ...
#define SIGIL_SAVE_REQUEST_V1 ...
#define SIGIL_SAVE_UNIT_V1 ...
#define SIGIL_SAVE_PATH_MAX ...
#define SIGIL_SAVE_ENTRY_MAX ...

#define SIGIL_OK ...
#define SIGIL_ERR_INVALID_ARG ...
#define SIGIL_ERR_IO ...
#define SIGIL_ERR_UNKNOWN_PLATFORM ...
#define SIGIL_ERR_UNSUPPORTED_FORMAT ...
#define SIGIL_ERR_NOT_FOUND ...
#define SIGIL_ERR_NEEDS_KEY ...
#define SIGIL_ERR_CRYPTO ...
#define SIGIL_ERR_OOM ...
#define SIGIL_ERR_CONFLICT ...
#define SIGIL_ERR_EXISTS ...
#define SIGIL_ERR_NO_SPACE ...
#define SIGIL_ERR_UNCOLLECTED ...
#define SIGIL_ERR_DAMAGED ...
#define SIGIL_ERR_REGION ...
#define SIGIL_ERR_NO_TARGET ...
#define SIGIL_ERR_AMBIGUOUS ...
#define SIGIL_ERR_KEYS_INCOMPATIBLE ...

#define SIGIL_FLAG_FILENAME_FALLBACK ...
#define SIGIL_FLAG_3DS_ALLOW_HOMEBREW ...

typedef enum {
    SIGIL_PLATFORM_AUTO,
    SIGIL_PLATFORM_PSP,
    SIGIL_PLATFORM_PSX,
    SIGIL_PLATFORM_PS2,
    SIGIL_PLATFORM_PSVITA,
    SIGIL_PLATFORM_SWITCH,
    SIGIL_PLATFORM_3DS,
    SIGIL_PLATFORM_WII,
    SIGIL_PLATFORM_WIIU,
    SIGIL_PLATFORM_GAMECUBE,
    SIGIL_PLATFORM_PS3,
    SIGIL_PLATFORM_XBOX360,
    SIGIL_PLATFORM_DREAMCAST,
    SIGIL_PLATFORM_XBOX,
    SIGIL_PLATFORM_GB,
    SIGIL_PLATFORM_GBC,
    SIGIL_PLATFORM_SNES,
    SIGIL_PLATFORM_N64,
    SIGIL_PLATFORM_GBA,
    SIGIL_PLATFORM_SATURN,
    SIGIL_PLATFORM_SEGACD,
    SIGIL_PLATFORM_GENESIS,
    SIGIL_PLATFORM_PS4,
    ...
} sigil_platform;

typedef enum {
    SIGIL_SOURCE_BINARY,
    SIGIL_SOURCE_FILENAME,
    SIGIL_SOURCE_ID,
    ...
} sigil_source;

typedef enum {
    SIGIL_USAGE_FOLDER_EXACT,
    SIGIL_USAGE_FOLDER_PREFIX,
    SIGIL_USAGE_FILE_EXACT,
    SIGIL_USAGE_FILE_PREFIX,
    SIGIL_USAGE_FOLDER_SPLIT,
    ...
} sigil_usage;

enum sigil_switch_content_type {
    SIGIL_SWITCH_CONTENT_UNKNOWN,
    SIGIL_SWITCH_CONTENT_APPLICATION,
    SIGIL_SWITCH_CONTENT_PATCH,
    SIGIL_SWITCH_CONTENT_ADDON,
    ...
};

typedef struct {
    uint32_t       struct_version;
    char           title_id[32];
    char           raw_serial[32];
    char           save_id[32];
    sigil_platform platform;
    sigil_source   source;
    sigil_usage    usage;
    int            experimental;
    int            switch_content_type;
    uint32_t       title_version;
    uint32_t       features;
    char           n64_header[24];
    char           n64_md5[33];
    char           n64_md5_n64[33];
    char           n64_sha256[65];
    char           n64_gopher64_name[24];
    char           xbox_signature_key[33];
    char           header_title[129];
    uint32_t       genesis_ram_type;
    uint32_t       genesis_ram_start;
    uint32_t       genesis_ram_end;
    uint32_t       disc_number;
    uint32_t       disc_count;
} sigil_result;

typedef struct {
    uint32_t       struct_version;
    const uint8_t *switch_header_key;
    const char    *switch_prod_keys_path;
    const char    *switch_prod_keys_text;
    size_t         switch_prod_keys_text_len;
} sigil_support;

typedef struct {
    uint32_t              struct_version;
    const sigil_support  *support;
    uint32_t              flags;
} sigil_options;

int sigil_extract_from_path(const char *path,
                            sigil_platform hint,
                            const sigil_options *opts,
                            sigil_result *out);

int  sigil_extract_discs(const char *path, sigil_platform hint, const sigil_options *opts,
                         sigil_result **out, size_t *count);
void sigil_discs_free(sigil_result *discs);

int sigil_result_from_id(sigil_platform platform, const char *id, sigil_result *out);

sigil_platform sigil_platform_from_slug(const char *slug);
const char *sigil_platform_to_slug(sigil_platform p);

int sigil_load_header_key_from_prod_keys(const char *path, uint8_t *out);

typedef struct sigil_io sigil_io;
struct sigil_io {
    int     (*read)(void *ctx, uint64_t off, void *buf, size_t len);
    int64_t (*size)(void *ctx);
    void    (*close)(void *ctx);
    void     *ctx;
};

sigil_io *sigil_io_open_file(const char *path);
void      sigil_io_close(sigil_io *io);

typedef enum {
    SIGIL_SAVE_SHAPE_NONE,
    SIGIL_SAVE_SHAPE_SINGLE,
    SIGIL_SAVE_SHAPE_MULTI,
    SIGIL_SAVE_SHAPE_FOLDER,
    ...
} sigil_save_shape;

typedef enum {
    SIGIL_SAVE_ROLE_PRIMARY,
    SIGIL_SAVE_ROLE_SIDECAR,
    SIGIL_SAVE_ROLE_RTC,
    ...
} sigil_save_role;

typedef enum {
    SIGIL_SAVE_AREA_NONE,
    SIGIL_SAVE_AREA_ACCOUNT,
    SIGIL_SAVE_AREA_DEVICE,
    ...
} sigil_save_area;

#define SIGIL_PROFILE_ID_MAX ...
#define SIGIL_PROFILE_NAME_MAX ...

typedef struct {
    char path[...];
    char entry[...];
    int  role;
    int  present;
    int  area;
} sigil_save_member;

typedef struct {
    char id[...];
    char name[...];
} sigil_save_profile;

typedef struct {
    const char *key;
    const char *value;
} sigil_save_option;

typedef struct {
    char              path[512];
    int               shared;
    sigil_save_option options[2];
    size_t            option_count;
} sigil_save_alternate;

typedef sigil_io *(*sigil_save_open_fn)(void *ctx, const char *relative_path);

typedef struct {
    uint32_t                  struct_version;
    const char               *layout;
    const char               *platform;
    const char               *content_path;
    const sigil_result       *result;
    uint32_t                  features;
    const sigil_save_option  *options;
    size_t                    option_count;
    const char *const        *listing;
    size_t                    listing_count;
    sigil_save_open_fn        open;
    void                     *open_ctx;
    const char               *root_path;
    const char               *profile;
    const char               *n64_goodname;
} sigil_save_request;

typedef struct {
    uint32_t           struct_version;
    char               key[...];
    int                shape;
    sigil_save_member *members;
    size_t             member_count;
    sigil_save_member *expected;
    size_t             expected_count;
    char             (*unkeyed)[512];
    size_t             unkeyed_count;
    char               artifact[...];
    char               content_hash[33];
    char               identity_hash[33];
    sigil_save_alternate *alternates;
    size_t             alternate_count;
} sigil_save_unit;

int  sigil_save_resolve(const sigil_save_request *req, sigil_save_unit **out);
void sigil_save_unit_free(sigil_save_unit *unit);
int  sigil_save_hash(sigil_save_unit *unit, sigil_save_open_fn open, void *open_ctx);
size_t sigil_save_layout_subdirs(const char *layout, const char **out, size_t cap);
int    sigil_save_base(const char *layout, const char *path, char *base, size_t base_cap, char *profile,
                       size_t profile_cap);
const char *sigil_save_layout_top(const char *layout);
int    sigil_save_profiles(const sigil_save_request *req, sigil_save_profile **out, size_t *count);
void   sigil_save_profiles_free(sigil_save_profile *profiles);

#define SIGIL_LAYOUT_OPTION_VALUES ...
#define SIGIL_LAYOUT_OPTIONS ...

typedef struct {
    char   key[64];
    char   values[...][32];
    size_t value_count;
    char   default_value[32];
} sigil_layout_option;

typedef struct {
    char   id[64];
    char   platform[16];
    sigil_layout_option options[...];
    size_t option_count;
    char   region_option[64];
    int    profiles;
    int    needs_existing;
} sigil_layout_info;

int  sigil_layouts(const char *platform, sigil_layout_info **out, size_t *count);
void sigil_layouts_free(sigil_layout_info *layouts);
const char *sigil_content_stem(const char *content_path, char *out, size_t cap);

#define SIGIL_CARD_LISTING_V1 ...

typedef enum {
    SIGIL_CARD_FORMAT_UNKNOWN,
    SIGIL_CARD_FORMAT_PS1_RAW,
    SIGIL_CARD_FORMAT_PS1_GME,
    SIGIL_CARD_FORMAT_PS1_VMP,
    SIGIL_CARD_FORMAT_PS2,
    SIGIL_CARD_FORMAT_GAMECUBE_RAW,
    SIGIL_CARD_FORMAT_DREAMCAST_VMU,
    SIGIL_CARD_FORMAT_SATURN_BACKUP,
    SIGIL_CARD_FORMAT_SEGACD_BRAM,
    ...
} sigil_card_format;

typedef struct {
    char     name[...];
    char     owner_id[...];
    uint32_t blocks;
    uint32_t first_block;
} sigil_card_entry;

typedef struct {
    uint32_t          struct_version;
    int               format;
    uint32_t          total_blocks;
    uint32_t          free_blocks;
    uint32_t          free_slots;
    uint32_t          corrupt_count;
    sigil_card_entry *entries;
    size_t            entry_count;
    sigil_card_entry *corrupt_entries;
    size_t            corrupt_entry_count;
} sigil_card_listing;

int  sigil_card_list(const sigil_io *io, sigil_card_listing **out);
void sigil_card_listing_free(sigil_card_listing *listing);

typedef enum {
    SIGIL_CARD_DAMAGE_CHAIN = 1,
    SIGIL_CARD_DAMAGE_CHAIN_UNWRITTEN,
    SIGIL_CARD_DAMAGE_CHAIN_BROKEN,
    SIGIL_CARD_DAMAGE_SIZE_MISMATCH,
    SIGIL_CARD_DAMAGE_BLOCKS_SHARED,
    SIGIL_CARD_DAMAGE_BLOCKS_IN_USE,
    SIGIL_CARD_DAMAGE_CHECKSUM_MISMATCH,
    SIGIL_CARD_DAMAGE_UNVERIFIABLE,
    SIGIL_CARD_DAMAGE_COPY_DAMAGED,
    ...
} sigil_card_damage;

typedef struct {
    char     name[...];
    char     owner_id[...];
    uint32_t first_block;
    int      damage;
    int      repaired;
} sigil_card_repair_entry;

#define SIGIL_CARD_REPAIR_V1 ...

typedef struct {
    uint32_t                 struct_version;
    int                      format;
    uint8_t                 *data;
    size_t                   len;
    sigil_card_repair_entry *entries;
    size_t                   entry_count;
} sigil_card_repair_report;

int  sigil_card_repair(const sigil_io *io, sigil_card_repair_report **out);
void sigil_card_repair_report_free(sigil_card_repair_report *report);

#define SIGIL_SYNC_REQUEST_V5 ...
#define SIGIL_SYNC_RESULT_V4 ...
#define SIGIL_UNIT_SINK_V1 ...

typedef int (*sigil_save_write_fn)(void *ctx, const char *relative_path, const uint8_t *data, size_t len);
typedef int (*sigil_save_remove_fn)(void *ctx, const char *relative_path);
typedef int (*sigil_save_write_at_fn)(void *ctx, const char *relative_path, uint64_t offset, const uint8_t *data,
                                      size_t len);
typedef int (*sigil_save_write_from_fn)(void *ctx, const char *relative_path, const sigil_io *src);
typedef int (*sigil_save_rename_fn)(void *ctx, const char *from, const char *to);
typedef int (*sigil_save_make_dir_fn)(void *ctx, const char *relative_path);

typedef struct {
    uint32_t struct_version;
    int    (*write_at)(void *ctx, uint64_t offset, const void *data, size_t len);
    void    *ctx;
} sigil_unit_sink;

typedef struct {
    const char *const *game_ids;
    size_t             game_id_count;
} sigil_sync_companion;

typedef struct {
    char   id[...];
    size_t saves;
} sigil_sync_other_id;

typedef struct {
    uint32_t              struct_version;
    sigil_save_request    save;
    const char *const    *game_ids;
    size_t                game_id_count;
    const uint8_t        *state;
    size_t                state_len;
    int                   overwrite_local;
    sigil_save_write_fn   write;
    void                 *write_ctx;
    const char *const    *claimed;
    size_t                claimed_count;
    sigil_save_remove_fn  remove;
    const sigil_sync_companion *companions;
    size_t                companion_count;
    int                   repair;
    sigil_save_write_at_fn write_at;
    sigil_save_write_from_fn write_from;
    const char           *unit_name;
    sigil_save_rename_fn  rename;
    sigil_save_make_dir_fn make_dir;
} sigil_sync_request;

typedef struct {
    uint32_t  struct_version;
    char      artifact[...];
    int       shape;
    uint8_t  *data;
    size_t    len;
    char      content_hash[33];
    char      identity_hash[33];
    int       changed;
    int       conflict;
    uint8_t  *state;
    size_t    state_len;
    char    (*unowned)[64];
    size_t    unowned_count;
    int       restore_again;
    char      problem[...];
    uint32_t  blocks_short;
    sigil_save_profile *profiles;
    size_t    profile_count;
    char      profile[...];
    sigil_save_alternate *alternates;
    size_t    alternate_count;
    int       hardcore_marker;
    size_t    unowned_changed;
    char      maker_profile[...];
    uint64_t  unit_size;
    sigil_sync_other_id *other_ids;
    size_t    other_id_count;
} sigil_sync_result;

int  sigil_collect(const sigil_sync_request *req, sigil_sync_result **out);
int  sigil_collect_to(const sigil_sync_request *req, const sigil_unit_sink *sink, sigil_sync_result **out);
extern "Python" int _sigil_unit_file_write_at(void *ctx, uint64_t offset, const void *data, size_t len);
int  sigil_restore(const sigil_sync_request *req, const uint8_t *unit, size_t unit_len, sigil_sync_result **out);
int  sigil_restore_from(const sigil_sync_request *req, const sigil_io *unit, sigil_sync_result **out);
void sigil_sync_result_free(sigil_sync_result *result);
int  sigil_unit_identity(const char *platform, uint32_t features, const uint8_t *unit, size_t unit_len, char out[33]);

typedef struct sigil_save_folder sigil_save_folder;
int  sigil_save_folder_open(const char *root, sigil_save_request *req, sigil_save_folder **out);
int  sigil_sync_folder_open(const char *root, sigil_sync_request *req, sigil_save_folder **out);
void sigil_save_folder_free(sigil_save_folder *folder);

const char *sigil_strerror(int code);
const char *sigil_version(void);
"""
)

ffibuilder.set_source(
    "sigil._sigil",
    '#include "sigil.h"',
    include_dirs=[INCLUDE_DIR],
    library_dirs=[LIB_DIR],
    # Link order matters: sigil first, then its decompression/crypto deps.
    libraries=[
        "sigil",
        "sigil_chdr",
        "sigil_zstd",
        "sigil_zlib",
        "sigil_lzma",
        "sigil_aes",
    ],
)

if __name__ == "__main__":
    ffibuilder.compile(tmpdir=HERE, verbose=True)
