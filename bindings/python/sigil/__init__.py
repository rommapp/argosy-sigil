# SPDX-License-Identifier: MPL-2.0
"""Pythonic facade over the sigil C library: title ID extraction and save units."""

from __future__ import annotations

import os
from collections.abc import Callable, Iterable, Iterator, Mapping
from contextlib import contextmanager, nullcontext, suppress
from dataclasses import dataclass, replace
from typing import Literal

from sigil._sigil import ffi, lib

__all__ = [
    "FEATURE_RTC",
    "PLATFORM_AUTO",
    "SigilCardEntry",
    "SigilCardListing",
    "SigilCardRepair",
    "SigilCardRepairEntry",
    "SigilConflictError",
    "SigilCryptoError",
    "SigilDamagedError",
    "SigilExistsError",
    "SigilRegionError",
    "SigilNoTargetError",
    "SigilAmbiguousError",
    "SigilNoSpaceError",
    "SigilCompanion",
    "SigilOtherId",
    "SigilSyncResult",
    "SigilUncollectedError",
    "collect",
    "collect_to",
    "restore",
    "restore_from",
    "SigilError",
    "SigilIOError",
    "SigilInvalidArgError",
    "SigilNeedsKeyError",
    "SigilKeysIncompatibleError",
    "SigilNotFoundError",
    "SigilOOMError",
    "SigilLayout",
    "SigilLayoutOption",
    "SigilProfile",
    "SigilResult",
    "SigilSaveAlternate",
    "SigilSaveMember",
    "SigilSaveUnit",
    "SigilUnknownPlatformError",
    "SigilUnsupportedFormatError",
    "content_stem",
    "extract",
    "extract_discs",
    "result_from_id",
    "hash_saves",
    "layout_subdirs",
    "layouts",
    "list_card",
    "repair_card",
    "list_profiles",
    "list_save_root",
    "load_header_key_from_prod_keys",
    "locate_saves",
    "platform_from_slug",
    "platform_to_slug",
    "save_base",
    "unit_identity",
    "version",
]

PLATFORM_AUTO: int = lib.SIGIL_PLATFORM_AUTO
FEATURE_RTC: int = lib.SIGIL_FEATURE_RTC
FEATURE_MBC2: int = lib.SIGIL_FEATURE_MBC2
# The GBA save chip the ROM's Nintendo library id names; at most one is set.
FEATURE_GBA_SRAM: int = lib.SIGIL_FEATURE_GBA_SRAM
FEATURE_GBA_FLASH: int = lib.SIGIL_FEATURE_GBA_FLASH
FEATURE_GBA_FLASH1M: int = lib.SIGIL_FEATURE_GBA_FLASH1M
FEATURE_GBA_EEPROM: int = lib.SIGIL_FEATURE_GBA_EEPROM
# A GB game that keeps scratch buffers in its RAM, which its save's identity leaves out.
FEATURE_GB_SCRATCH_GEN1: int = lib.SIGIL_FEATURE_GB_SCRATCH_GEN1
FEATURE_GB_SCRATCH_GOLD_SILVER: int = lib.SIGIL_FEATURE_GB_SCRATCH_GOLD_SILVER
FEATURE_GB_SCRATCH_CRYSTAL: int = lib.SIGIL_FEATURE_GB_SCRATCH_CRYSTAL
# The saves a Switch game's control data declares, read with prod.keys: one per user (ACCOUNT),
# one every user of the console shares (DEVICE), or both. Without SAVES_DECLARED nothing is known.
FEATURE_SAVES_DECLARED: int = lib.SIGIL_FEATURE_SAVES_DECLARED
FEATURE_ACCOUNT_SAVE: int = lib.SIGIL_FEATURE_ACCOUNT_SAVE
FEATURE_DEVICE_SAVE: int = lib.SIGIL_FEATURE_DEVICE_SAVE


class SigilError(Exception):
    """Base error for sigil failures. `code` holds the C error code. After collect or restore,
    `problem` names the save, unit member or files at fault when the error has one (no space,
    region, damaged, no target, ambiguous, exists, uncollected, crypto), the file a restore's write
    failed on (I/O), or the option or key the call lacks (invalid argument, needs key), decoded as
    SigilCardEntry.name is. `state` is set when a restore's write failed on a file: store it as
    after a restore that succeeded."""

    problem: str = ""
    profiles: tuple[SigilProfile, ...] = ()
    state: bytes | None = None

    def __init__(self, code: int, message: str):
        super().__init__(message)
        self.code = code


class SigilInvalidArgError(SigilError):
    """A bad call. After collect or restore, `problem` names an option the emulator's files are
    named from that the call didn't pass, or passed empty, and the emulator has no default for
    (xemu's hdd_path); it is empty for any other bad call. Nothing was written."""


class SigilIOError(SigilError):
    pass


class SigilUnknownPlatformError(SigilError):
    pass


class SigilUnsupportedFormatError(SigilError):
    pass


class SigilNotFoundError(SigilError):
    pass


class SigilNeedsKeyError(SigilError):
    """A key is missing: a Switch XCI or NSP whose tickets name no game, or an Xbox game's saves that
    have to be signed again, where `problem` names what holds the key: ``xbox_signature_key``, the
    result's field, ``eeprom_path``, the option, or ``eeprom.bin``, the file. Nothing was written."""


class SigilCryptoError(SigilError):
    """An Xbox save has to be signed again and holds bytes no signature sigil finds accounts for;
    `problem` names each such file, one per line. Pass them in `claimed` once the user says to copy
    them as they are: the game may refuse them. Nothing was written."""


class SigilOOMError(SigilError):
    pass


class SigilConflictError(SigilError):
    """The saves on disk changed since the last sync; restore wrote nothing."""


class SigilExistsError(SigilError):
    """A save is in the way of a new one; `problem` names it. Dolphin's GCI folder has no free
    name for a new save, or a save on a shared Saturn, Sega CD or Dreamcast volume that isn't the
    game's has the name of a unit save (one per line). Ask the user whether each is the game's and
    restore again with them in `claimed`."""


class SigilNoSpaceError(SigilError):
    """The saves don't fit; `problem` names the save that didn't and `blocks_short` the blocks
    it lacked (0 when the free blocks were there but a directory slot or a Dreamcast game file's
    starting blocks weren't)."""

    blocks_short: int = 0


class SigilUncollectedError(SigilError):
    """A shared volume, named in `problem`, changed since the last collect or restore saw it;
    restore wrote nothing. Collect for the game that ran last, then restore again. A volume the
    state has no record of is taken as it stands and never refuses this way."""


class SigilDamagedError(SigilError):
    """A file the saves are in is damaged; `problem` names it. `repair=True` rebuilds it
    where sigil can; a card sigil can't read at all stays refused."""


class SigilRegionError(SigilError):
    """A carried save, named in `problem`, belongs to another region than the game."""


class SigilNoTargetError(SigilError):
    """The unit holds a volume or member, named in `problem`, that has no file to go in: the
    emulator's settings keep none, no profile is there for an account save, or the folder lies
    outside the save root. Restore wrote nothing."""


class SigilAmbiguousError(SigilError):
    """More than one file could be the card the emulator uses, more than one profile and none
    picked, more than one emulator folder under the save root, or the options make one file two
    of the game's volumes; `problem` names them, one per line, and `profiles` lists the profiles. Nothing was written. When you don't know which
    profile the user plays as, ask them from `profiles` (or list_profiles) and pass `profile`."""


class SigilKeysIncompatibleError(SigilError):
    """The keys given don't open this content: the key file lacks the key for its key
    generation, or its header key is wrong."""


_ERROR_CLASSES = {
    lib.SIGIL_ERR_INVALID_ARG: SigilInvalidArgError,
    lib.SIGIL_ERR_IO: SigilIOError,
    lib.SIGIL_ERR_UNKNOWN_PLATFORM: SigilUnknownPlatformError,
    lib.SIGIL_ERR_UNSUPPORTED_FORMAT: SigilUnsupportedFormatError,
    lib.SIGIL_ERR_NOT_FOUND: SigilNotFoundError,
    lib.SIGIL_ERR_NEEDS_KEY: SigilNeedsKeyError,
    lib.SIGIL_ERR_CRYPTO: SigilCryptoError,
    lib.SIGIL_ERR_OOM: SigilOOMError,
    lib.SIGIL_ERR_CONFLICT: SigilConflictError,
    lib.SIGIL_ERR_EXISTS: SigilExistsError,
    lib.SIGIL_ERR_NO_SPACE: SigilNoSpaceError,
    lib.SIGIL_ERR_UNCOLLECTED: SigilUncollectedError,
    lib.SIGIL_ERR_DAMAGED: SigilDamagedError,
    lib.SIGIL_ERR_REGION: SigilRegionError,
    lib.SIGIL_ERR_NO_TARGET: SigilNoTargetError,
    lib.SIGIL_ERR_AMBIGUOUS: SigilAmbiguousError,
    lib.SIGIL_ERR_KEYS_INCOMPATIBLE: SigilKeysIncompatibleError,
}

Source = Literal["binary", "filename", "id"]

_SOURCE_NAMES: dict[int, Source] = {
    lib.SIGIL_SOURCE_BINARY: "binary",
    lib.SIGIL_SOURCE_FILENAME: "filename",
    lib.SIGIL_SOURCE_ID: "id",
}

_USAGE_NAMES = {
    lib.SIGIL_USAGE_FOLDER_EXACT: "folder-exact",
    lib.SIGIL_USAGE_FOLDER_PREFIX: "folder-prefix",
    lib.SIGIL_USAGE_FILE_EXACT: "file-exact",
    lib.SIGIL_USAGE_FILE_PREFIX: "file-prefix",
    lib.SIGIL_USAGE_FOLDER_SPLIT: "folder-split",
}

_SWITCH_CONTENT_NAMES: dict[int, Literal["unknown", "application", "patch", "addon"]] = {
    lib.SIGIL_SWITCH_CONTENT_UNKNOWN: "unknown",
    lib.SIGIL_SWITCH_CONTENT_APPLICATION: "application",
    lib.SIGIL_SWITCH_CONTENT_PATCH: "patch",
    lib.SIGIL_SWITCH_CONTENT_ADDON: "addon",
}

SaveShape = Literal["none", "single", "multi", "folder"]
SaveRole = Literal["primary", "sidecar", "rtc"]
SaveArea = Literal["none", "account", "device"]

_AREA_NAMES: dict[int, SaveArea] = {
    lib.SIGIL_SAVE_AREA_NONE: "none",
    lib.SIGIL_SAVE_AREA_ACCOUNT: "account",
    lib.SIGIL_SAVE_AREA_DEVICE: "device",
}

_SHAPE_NAMES: dict[int, SaveShape] = {
    lib.SIGIL_SAVE_SHAPE_NONE: "none",
    lib.SIGIL_SAVE_SHAPE_SINGLE: "single",
    lib.SIGIL_SAVE_SHAPE_MULTI: "multi",
    lib.SIGIL_SAVE_SHAPE_FOLDER: "folder",
}

_ROLE_NAMES: dict[int, SaveRole] = {
    lib.SIGIL_SAVE_ROLE_PRIMARY: "primary",
    lib.SIGIL_SAVE_ROLE_SIDECAR: "sidecar",
    lib.SIGIL_SAVE_ROLE_RTC: "rtc",
}

CardFormat = Literal[
    "unknown",
    "ps1-raw",
    "ps1-gme",
    "ps1-vmp",
    "ps2",
    "gamecube-raw",
    "dreamcast-vmu",
    "saturn-backup",
    "segacd-bram",
]

_CARD_FORMAT_NAMES: dict[int, CardFormat] = {
    lib.SIGIL_CARD_FORMAT_UNKNOWN: "unknown",
    lib.SIGIL_CARD_FORMAT_PS1_RAW: "ps1-raw",
    lib.SIGIL_CARD_FORMAT_PS1_GME: "ps1-gme",
    lib.SIGIL_CARD_FORMAT_PS1_VMP: "ps1-vmp",
    lib.SIGIL_CARD_FORMAT_PS2: "ps2",
    lib.SIGIL_CARD_FORMAT_GAMECUBE_RAW: "gamecube-raw",
    lib.SIGIL_CARD_FORMAT_DREAMCAST_VMU: "dreamcast-vmu",
    lib.SIGIL_CARD_FORMAT_SATURN_BACKUP: "saturn-backup",
    lib.SIGIL_CARD_FORMAT_SEGACD_BRAM: "segacd-bram",
}

CardDamage = Literal[
    "chain",
    "chain-unwritten",
    "chain-broken",
    "size-mismatch",
    "blocks-shared",
    "blocks-in-use",
    "checksum-mismatch",
    "unverifiable",
    "copy-damaged",
]

_CARD_DAMAGE_NAMES: dict[int, CardDamage] = {
    lib.SIGIL_CARD_DAMAGE_CHAIN: "chain",
    lib.SIGIL_CARD_DAMAGE_CHAIN_UNWRITTEN: "chain-unwritten",
    lib.SIGIL_CARD_DAMAGE_CHAIN_BROKEN: "chain-broken",
    lib.SIGIL_CARD_DAMAGE_SIZE_MISMATCH: "size-mismatch",
    lib.SIGIL_CARD_DAMAGE_BLOCKS_SHARED: "blocks-shared",
    lib.SIGIL_CARD_DAMAGE_BLOCKS_IN_USE: "blocks-in-use",
    lib.SIGIL_CARD_DAMAGE_CHECKSUM_MISMATCH: "checksum-mismatch",
    lib.SIGIL_CARD_DAMAGE_UNVERIFIABLE: "unverifiable",
    lib.SIGIL_CARD_DAMAGE_COPY_DAMAGED: "copy-damaged",
}

_SUBDIR_CAP = 16
_PATH_CAP = 4096


@dataclass(frozen=True)
class SigilResult:
    """A successful extraction."""

    title_id: str
    raw_serial: str
    save_id: str
    platform: str
    source: Source
    usage: str
    experimental: bool
    switch_content_type: Literal["unknown", "application", "patch", "addon"]
    title_version: int
    features: int = 0
    n64_header: str = ""
    n64_md5: str = ""
    n64_md5_n64: str = ""
    n64_goodname: str = ""  # mupen64plus's goodname for the ROM; extract leaves it "" (see persisted)
    n64_sha256: str = ""
    n64_gopher64_name: str = ""
    xbox_signature_key: str = ""
    header_title: str = ""  # Dreamcast, Saturn, Sega CD: the game's name as the disc header spells it
    genesis_ram_type: int = 0  # Genesis: the ROM header's backup RAM type, bytes 0x1B2-0x1B3; 0 without one
    genesis_ram_start: int = 0  # Genesis: the backup RAM's first address as the header writes it
    genesis_ram_end: int = 0  # Genesis: the backup RAM's last address as the header writes it
    disc_number: int = 0  # which disc of its set, from 1, as the disc's header says; 0 when it doesn't say
    disc_count: int = 0  # how many discs the set has, as the disc's header says; 0 when it doesn't say

    @property
    def has_rtc(self) -> bool:
        """The cart carries a real-time clock; a libretro frontend persists it as ``<stem>.rtc``."""
        return bool(self.features & lib.SIGIL_FEATURE_RTC)

    @classmethod
    def persisted(cls, platform: str, title_id: str, save_id: str, features: int, raw_serial: str = "",
                  n64_header: str = "", n64_md5: str = "", n64_md5_n64: str = "",
                  n64_goodname: str = "", n64_sha256: str = "", n64_gopher64_name: str = "",
                  xbox_signature_key: str = "", header_title: str = "", genesis_ram_type: int = 0,
                  genesis_ram_start: int = 0, genesis_ram_end: int = 0) -> SigilResult:
        """A result rebuilt from stored columns, or built for a platform that has no title id.

        ``raw_serial`` names pcsx_rearmed's per-disc cards, which follow the boot file as written.
        The ``n64_*`` fields name the standalone N64 emulators' saves. ``n64_goodname`` is the ROM's
        goodname as mupen64plus-core holds it: the GoodName from mupen64plus.ini, or for a ROM the
        database lacks the header name followed by " (unknown rom)". With it, restore names a
        mupen64plus save no file is there for yet. ``n64_sha256`` and ``n64_gopher64_name`` name
        Gopher64's saves. ``xbox_signature_key`` signs an Xbox game's saves when they move between
        emulators that sign differently. ``header_title`` tells apart Dreamcast, Saturn and Sega CD
        discs that share a product number. The ``genesis_ram_*`` fields give a Genesis cart's backup
        RAM, which Pizza Boy SC's saves need.
        """
        return cls(
            title_id=title_id,
            raw_serial=raw_serial,
            save_id=save_id,
            platform=platform,
            source="binary",
            usage="folder-exact",
            experimental=False,
            switch_content_type="unknown",
            title_version=0,
            features=features,
            n64_header=n64_header,
            n64_md5=n64_md5,
            n64_md5_n64=n64_md5_n64,
            n64_goodname=n64_goodname,
            n64_sha256=n64_sha256,
            n64_gopher64_name=n64_gopher64_name,
            xbox_signature_key=xbox_signature_key,
            header_title=header_title,
            genesis_ram_type=genesis_ram_type,
            genesis_ram_start=genesis_ram_start,
            genesis_ram_end=genesis_ram_end,
        )


@dataclass(frozen=True)
class SigilSaveMember:
    """One file of a save unit. `path` is relative to the save root; `entry` is its archive name.
    `area` says whose it is on an emulator that keeps saves per user profile."""

    path: str
    entry: str
    role: SaveRole
    present: bool
    area: SaveArea = "none"


@dataclass(frozen=True)
class SigilProfile:
    """A user profile the emulator lists. `id` is how its save folder is named."""

    id: str
    name: str


@dataclass(frozen=True)
class SigilLayoutOption:
    """A core option a layout reads. `values` is empty for a free-form value. `default` is the value
    an absent option counts as, "" when the layout's files need it set."""

    key: str
    values: tuple[str, ...]
    default: str


@dataclass(frozen=True)
class SigilLayout:
    """One layout row. `id` is what collect and restore take as `core`; `platform` is "" for a row
    that applies to any platform. `region_option` names the option that picks a shared file by the
    disc's region, or "". `profiles` is True when an account save needs a user profile;
    `needs_existing` when restore can name a new file only after one of the game's files already
    there, or the emulator's save index."""

    id: str
    platform: str
    options: tuple[SigilLayoutOption, ...]
    region_option: str
    profiles: bool
    needs_existing: bool


@dataclass(frozen=True)
class SigilSaveAlternate:
    """A file under the save root the layout would take with other option values: a save kept under
    another mode or by an older build of the core. Passing `options` takes it."""

    path: str
    shared: bool
    options: Mapping[str, str]


@dataclass(frozen=True)
class SigilSaveUnit:
    """Every file under a save root that belongs to one game, and the hashes RomM computes for it."""

    key: str
    shape: SaveShape
    members: tuple[SigilSaveMember, ...]
    expected: tuple[SigilSaveMember, ...]
    unkeyed: tuple[str, ...]
    artifact: str
    content_hash: str
    identity_hash: str
    alternates: tuple[SigilSaveAlternate, ...] = ()


@dataclass(frozen=True)
class SigilCardEntry:
    """One save on a memory card. `owner_id` is the product code it carries, or "" when it has none."""

    name: str
    owner_id: str
    blocks: int
    first_block: int


@dataclass(frozen=True)
class SigilCardListing:
    """The saves on a memory card and the space left on it."""

    format: CardFormat
    total_blocks: int
    free_blocks: int
    free_slots: int
    corrupt_count: int
    entries: tuple[SigilCardEntry, ...]
    corrupt_entries: tuple[SigilCardEntry, ...]   # left-out saves the card still names; blocks is 0


@dataclass(frozen=True)
class SigilCardRepairEntry:
    """One damaged item on a card. `name` is the save as corrupt_entries names it, "" for the card's
    own structures. `repaired` says whether SigilCardRepair.data holds the fix."""

    name: str
    owner_id: str
    first_block: int
    damage: CardDamage
    repaired: bool


@dataclass(frozen=True)
class SigilCardRepair:
    """What repair_card found. `data` is the whole card with every repair applied, in the form it
    was read, or None when nothing was repaired. `entries` lists everything damaged."""

    format: CardFormat
    data: bytes | None
    entries: tuple[SigilCardRepairEntry, ...]


@dataclass(frozen=True)
class SigilCompanion:
    """A game whose saves this game reads, as a sequel reads its prequel's. On a card platform
    collect carries its saves in the game's unit; on a volume platform the save-name table tells
    its saves on a shared volume from unclaimed ones."""

    game_ids: tuple[str, ...]


@dataclass(frozen=True)
class SigilOtherId:
    """An id on the game's own card that is neither the game's nor a companion's."""

    id: str
    saves: int


@dataclass(frozen=True)
class SigilSyncResult:
    """What collect or restore produced. Store `state` and pass it to the next call for this game.
    Restore describes the unit as received: its `content_hash` and `shape`, with `artifact` empty."""

    artifact: str
    shape: SaveShape
    data: bytes | None
    content_hash: str
    identity_hash: str
    changed: bool
    state: bytes
    unowned: tuple[str, ...]
    restore_again: bool
    other_ids: tuple[SigilOtherId, ...] = ()  # collect, card platforms: other ids on the game's own card
    profiles: tuple[SigilProfile, ...] = ()   # every profile the emulator lists
    profile: str = ""                         # the profile whose saves were taken or written
    alternates: tuple[SigilSaveAlternate, ...] = ()  # files other option values would take
    hardcore_marker: bool = False  # restore: the unit ended in Argosy's legacy hardcore marker, left out of the saves
    unowned_changed: int = 0  # collect: the first this many of `unowned` are new or rewritten since the last collect
    maker_profile: str = ""  # the profile the account saves' own records name as their maker (Xenia), or ""
    # collect: the unit's length in bytes, `data`'s or the file collect_to wrote; for a collect_to that
    # hashes only, its length with every file stored uncompressed; 0 when the game has no saves
    unit_size: int = 0


def _raise_error(code: int) -> None:
    message = ffi.string(lib.sigil_strerror(code)).decode("utf-8", "replace")
    raise _ERROR_CLASSES.get(code, SigilError)(code, message)


def version() -> str:
    """Version string of the underlying C library."""
    return ffi.string(lib.sigil_version()).decode("utf-8")


def platform_from_slug(slug: str) -> int:
    """Parse a platform slug; unknown slugs return PLATFORM_AUTO."""
    return lib.sigil_platform_from_slug(slug.encode("utf-8"))


def platform_to_slug(platform: int) -> str:
    """Canonical slug for a platform value; invalid values return "auto"."""
    return ffi.string(lib.sigil_platform_to_slug(platform)).decode("utf-8")


def load_header_key_from_prod_keys(path: str | os.PathLike[str]) -> bytes:
    """Read the 32-byte Switch header key from a prod.keys file."""
    out = ffi.new("uint8_t[32]")
    rc = lib.sigil_load_header_key_from_prod_keys(os.fsencode(path), out)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    return bytes(ffi.buffer(out))


def extract(
    path: str | os.PathLike[str],
    platform: str = "auto",
    *,
    prod_keys_path: str | os.PathLike[str] | None = None,
    prod_keys_text: str | bytes | None = None,
    header_key: bytes | None = None,
    filename_fallback: bool = True,
    allow_3ds_homebrew: bool = False,
) -> SigilResult:
    """Extract the title ID from a ROM file.

    `platform` is a slug ("ps2", "switch", ...); "auto" sniffs from the
    file extension. When the binary gives nothing, the file name is
    scanned unless `filename_fallback` is False; `source` reports which.
    An .m3u playlist of a disc platform gives its first disc's result.
    """
    keepalive: list[object] = []
    opts = _extract_options(keepalive, prod_keys_path, prod_keys_text, header_key, filename_fallback,
                            allow_3ds_homebrew)
    result = ffi.new("sigil_result *")
    result.struct_version = lib.SIGIL_RESULT_V7

    rc = lib.sigil_extract_from_path(
        os.fsencode(path), platform_from_slug(platform), opts, result
    )
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    return _result_of(result)


def extract_discs(
    path: str | os.PathLike[str],
    platform: str = "auto",
    *,
    prod_keys_path: str | os.PathLike[str] | None = None,
    prod_keys_text: str | bytes | None = None,
    header_key: bytes | None = None,
    filename_fallback: bool = True,
    allow_3ds_homebrew: bool = False,
) -> tuple[SigilResult, ...]:
    """One result per disc an .m3u playlist lists, in its order; one result for any other path.

    The first is what `extract` gives, and its error is raised. A later disc that can't be read
    gives a result with platform "auto" and every id empty. Pass every non-empty `title_id` in
    `game_ids`.
    """
    keepalive: list[object] = []
    opts = _extract_options(keepalive, prod_keys_path, prod_keys_text, header_key, filename_fallback,
                            allow_3ds_homebrew)
    out = ffi.new("sigil_result **")
    count = ffi.new("size_t *")
    rc = lib.sigil_extract_discs(os.fsencode(path), platform_from_slug(platform), opts, out, count)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    try:
        return tuple(_result_of(out[0] + i) for i in range(count[0]))
    finally:
        lib.sigil_discs_free(out[0])


def _extract_options(
    keepalive: list[object],
    prod_keys_path: str | os.PathLike[str] | None,
    prod_keys_text: str | bytes | None,
    header_key: bytes | None,
    filename_fallback: bool,
    allow_3ds_homebrew: bool,
):
    opts = ffi.new("sigil_options *")
    opts.struct_version = lib.SIGIL_OPTIONS_V1
    flags = 0
    if filename_fallback:
        flags |= lib.SIGIL_FLAG_FILENAME_FALLBACK
    if allow_3ds_homebrew:
        flags |= lib.SIGIL_FLAG_3DS_ALLOW_HOMEBREW
    opts.flags = flags

    if header_key is not None or prod_keys_path is not None or prod_keys_text is not None:
        support = ffi.new("sigil_support *")
        support.struct_version = lib.SIGIL_SUPPORT_V1
        keepalive.append(support)

        if header_key is not None:
            if len(header_key) != 32:
                raise ValueError(f"header_key must be 32 bytes, got {len(header_key)}")
            key_buf = ffi.new("uint8_t[32]", bytes(header_key))
            keepalive.append(key_buf)
            support.switch_header_key = key_buf
        if prod_keys_path is not None:
            keys_path = ffi.new("char[]", os.fsencode(prod_keys_path))
            keepalive.append(keys_path)
            support.switch_prod_keys_path = keys_path
        if prod_keys_text is not None:
            text = (
                prod_keys_text.encode("utf-8")
                if isinstance(prod_keys_text, str)
                else bytes(prod_keys_text)
            )
            text_buf = ffi.new("char[]", text)
            keepalive.append(text_buf)
            support.switch_prod_keys_text = text_buf
            support.switch_prod_keys_text_len = len(text)

        opts.support = support
    return opts


def result_from_id(platform: str, game_id: str) -> SigilResult:
    """The result for a game whose id is already known, such as a library's stored serial.

    `game_id` is the whole id in the form a file name carries it ("SLUS-20152", "ULUS10064", a
    16-hex title id), or for Saturn and Sega CD the `title_id` their disc gives, as written
    ("T-17701G", "G-6005-00"). `source` is "id". Raises SigilNotFoundError for an id the platform's
    pattern doesn't read in full, and SigilUnknownPlatformError for "auto".
    """
    result = ffi.new("sigil_result *")
    result.struct_version = lib.SIGIL_RESULT_V7
    rc = lib.sigil_result_from_id(platform_from_slug(platform), game_id.encode("utf-8"), result)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    return _result_of(result)


def _result_of(result) -> SigilResult:
    return SigilResult(
        title_id=ffi.string(result.title_id).decode("utf-8", "replace"),
        raw_serial=ffi.string(result.raw_serial).decode("utf-8", "replace"),
        save_id=ffi.string(result.save_id).decode("utf-8", "replace"),
        platform=platform_to_slug(result.platform),
        source=_SOURCE_NAMES.get(result.source, "binary"),
        usage=_USAGE_NAMES.get(result.usage, "folder-exact"),
        experimental=bool(result.experimental),
        switch_content_type=_SWITCH_CONTENT_NAMES.get(result.switch_content_type, "unknown"),
        title_version=int(result.title_version),
        features=int(result.features),
        n64_header=ffi.string(result.n64_header).decode("utf-8", "replace"),
        n64_md5=ffi.string(result.n64_md5).decode("utf-8", "replace"),
        n64_md5_n64=ffi.string(result.n64_md5_n64).decode("utf-8", "replace"),
        n64_sha256=ffi.string(result.n64_sha256).decode("utf-8", "replace"),
        n64_gopher64_name=ffi.string(result.n64_gopher64_name).decode("utf-8", "replace"),
        xbox_signature_key=ffi.string(result.xbox_signature_key).decode("utf-8", "replace"),
        header_title=ffi.string(result.header_title).decode("utf-8", "replace"),
        genesis_ram_type=int(result.genesis_ram_type),
        genesis_ram_start=int(result.genesis_ram_start),
        genesis_ram_end=int(result.genesis_ram_end),
        disc_number=int(result.disc_number),
        disc_count=int(result.disc_count),
    )


def content_stem(content_path: str) -> str:
    """The base name RetroArch names save files after; see docs/save-units.md, "Stem"."""
    out = ffi.new("char[]", lib.SIGIL_SAVE_ENTRY_MAX)
    lib.sigil_content_stem(_path_bytes(content_path), out, lib.SIGIL_SAVE_ENTRY_MAX)
    return _path_text(out)


def layout_subdirs(layout: str) -> list[str]:
    """Subfolders under the save root a layout writes into, so the caller knows what to list."""
    out = ffi.new("const char *[]", _SUBDIR_CAP)
    n = lib.sigil_save_layout_subdirs(layout.encode("utf-8"), out, _SUBDIR_CAP)
    return [ffi.string(out[i]).decode("utf-8") for i in range(n)]


def layouts(platform: str | None = None) -> tuple[SigilLayout, ...]:
    """The layout rows for `platform` (a slug, aliases accepted), or every row: the libretro default
    row first, then each row limited to that platform and each row that applies to any."""
    out = ffi.new("sigil_layout_info **")
    count = ffi.new("size_t *")
    rc = lib.sigil_layouts(platform.encode("utf-8") if platform else ffi.NULL, out, count)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    try:
        return tuple(_layout(out[0][i]) for i in range(count[0]))
    finally:
        lib.sigil_layouts_free(out[0])


def _layout(info) -> SigilLayout:
    options = tuple(
        SigilLayoutOption(key=_text(o.key), values=tuple(_text(o.values[j]) for j in range(o.value_count)),
                          default=_text(o.default_value))
        for o in (info.options[i] for i in range(info.option_count)))
    return SigilLayout(id=_text(info.id), platform=_text(info.platform), options=options,
                       region_option=_text(info.region_option), profiles=bool(info.profiles),
                       needs_existing=bool(info.needs_existing))


def save_base(layout: str, path: str | os.PathLike[str]) -> tuple[str, str]:
    """On a layout with profiles, the emulator's base folder for `path` and the profile folder
    `path` lies in ("" for none); collect and restore re-root there themselves. On other layouts,
    `path` itself and ""."""
    base = ffi.new("char[]", _PATH_CAP)
    profile = ffi.new("char[]", lib.SIGIL_PROFILE_ID_MAX)
    rc = lib.sigil_save_base(layout.encode("utf-8"), os.fsencode(path), base, _PATH_CAP, profile,
                             lib.SIGIL_PROFILE_ID_MAX)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    return os.fsdecode(ffi.string(base)), _text(profile)


def list_profiles(core: str, save_root: str | os.PathLike[str]) -> tuple[SigilProfile, ...]:
    """The profiles the emulator lists around `save_root`, for asking the user which one they play
    as when collect or restore raised SigilAmbiguousError. Raises SigilUnsupportedFormatError for a
    core whose saves aren't kept per profile."""
    root, _ = _rooted(core, save_root, None)
    req = ffi.new("sigil_save_request *")
    req.struct_version = lib.SIGIL_SAVE_REQUEST_V1
    layout = ffi.new("char[]", core.encode("utf-8"))
    req.layout = layout
    out = ffi.new("sigil_save_profile **")
    count = ffi.new("size_t *")
    with _save_folder(root, req):
        rc = lib.sigil_save_profiles(req, out, count)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    try:
        return tuple(SigilProfile(id=_text(out[0][i].id), name=_text(out[0][i].name)) for i in range(count[0]))
    finally:
        lib.sigil_save_profiles_free(out[0])


def _layout_top(layout: str) -> str | None:
    top = lib.sigil_save_layout_top(layout.encode("utf-8"))
    return ffi.string(top).decode("utf-8") if top != ffi.NULL else None


@contextmanager
def _save_folder(root: str | os.PathLike[str], req, sync: bool = False) -> Iterator[None]:
    """`root` opened as the save root of `req`, a sigil_save_request, or with `sync` a
    sigil_sync_request: sigil lists it when `req` holds no listing and fills the callbacks that
    read and write it. The listing and callbacks stay valid inside the block."""
    folder = ffi.new("sigil_save_folder **")
    opener = lib.sigil_sync_folder_open if sync else lib.sigil_save_folder_open
    rc = opener(os.fsencode(root), req, folder)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    try:
        yield
    finally:
        lib.sigil_save_folder_free(folder[0])


def list_save_root(root: str | os.PathLike[str], layout: str) -> list[str]:
    """Root-relative paths of the files directly in `root` plus those under the layout's subfolders.
    On a layout with profiles whose base sits below `root`, the subfolders under each such base.
    A symbolic link leading outside `root` is left out; sigil.h, "Save folders", has the rules."""
    req = ffi.new("sigil_save_request *")
    req.struct_version = lib.SIGIL_SAVE_REQUEST_V1
    layout_buf = ffi.new("char[]", layout.encode("utf-8"))
    req.layout = layout_buf
    with _save_folder(root, req):
        return [os.fsdecode(ffi.string(req.listing[i])) for i in range(req.listing_count)]


def _fill_save_request(req, keepalive: list[object], game: SigilResult, core: str, content_path: str,
                       listing: Iterable[str] | None, options: Mapping[str, str] | None, root: str | None = None,
                       profile: str | None = None) -> None:
    """Fills a sigil_save_request; every buffer it points at goes into `keepalive`. A `listing` of
    None leaves the listing to the save folder that opens `root`."""

    def c_str(value: str | bytes):
        buf = ffi.new("char[]", value if isinstance(value, bytes) else value.encode("utf-8"))
        keepalive.append(buf)
        return buf

    option_items = list((options or {}).items())

    result = ffi.new("sigil_result *")
    result.struct_version = lib.SIGIL_RESULT_V7
    result.title_id = game.title_id.encode("utf-8")
    result.raw_serial = game.raw_serial.encode("utf-8")
    result.save_id = game.save_id.encode("utf-8")
    result.platform = platform_from_slug(game.platform) if game.platform else lib.SIGIL_PLATFORM_AUTO
    result.features = game.features
    result.n64_header = game.n64_header.encode("utf-8")
    result.n64_md5 = game.n64_md5.encode("utf-8")
    result.n64_md5_n64 = game.n64_md5_n64.encode("utf-8")
    result.n64_sha256 = game.n64_sha256.encode("utf-8")
    result.n64_gopher64_name = game.n64_gopher64_name.encode("utf-8")
    result.xbox_signature_key = game.xbox_signature_key.encode("utf-8")
    result.header_title = game.header_title.encode("utf-8")
    result.genesis_ram_type = game.genesis_ram_type
    result.genesis_ram_start = game.genesis_ram_start
    result.genesis_ram_end = game.genesis_ram_end
    keepalive.append(result)

    req.struct_version = lib.SIGIL_SAVE_REQUEST_V1
    req.layout = c_str(core)
    req.platform = c_str(game.platform) if game.platform else ffi.NULL
    req.content_path = c_str(_path_bytes(content_path))
    req.result = result
    req.features = game.features
    if game.n64_goodname:
        req.n64_goodname = c_str(game.n64_goodname)

    option_array = ffi.new("sigil_save_option[]", max(len(option_items), 1))
    for i, (key, value) in enumerate(option_items):
        option_array[i].key = c_str(key)
        option_array[i].value = c_str(value)
    keepalive.append(option_array)
    req.options = option_array
    req.option_count = len(option_items)

    if listing is not None:
        paths = [c_str(_path_bytes(p)) for p in listing]
        listing_array = ffi.new("char *[]", paths if paths else [ffi.NULL])
        keepalive.append(listing_array)
        req.listing = listing_array
        req.listing_count = len(paths)
    req.open = ffi.NULL
    req.open_ctx = ffi.NULL
    if root is not None:
        root_buf = ffi.new("char[]", os.fsencode(root))
        keepalive.append(root_buf)
        req.root_path = root_buf
    if profile:
        req.profile = c_str(profile)


def _rooted(core: str, save_root: str | os.PathLike[str], profile: str | None) -> tuple[str, str | None]:
    """The folder to list and write under for `save_root`, and the profile: one given wins over
    the one `save_root` lies in."""
    base, implied = save_base(core, save_root)
    return base, profile or implied or None


def locate_saves(
    game: SigilResult,
    core: str,
    content_path: str,
    *,
    save_root: str | os.PathLike[str] | None = None,
    listing: Iterable[str] | None = None,
    options: Mapping[str, str] | None = None,
    profile: str | None = None,
) -> SigilSaveUnit:
    """The files under a save root that belong to `game` when `core` runs `content_path`.

    No save is read; on a layout with profiles the emulator's profile list is, when `save_root`
    is given. docs/quickstart-guides/python.md defines every input.
    """
    keepalive: list[object] = []
    root = None
    if save_root is not None:
        root, profile = _rooted(core, save_root, profile)
    elif listing is None:
        listing = []
    req = ffi.new("sigil_save_request *")
    _fill_save_request(req, keepalive, game, core, content_path, listing, options, root, profile)

    out = ffi.new("sigil_save_unit **")
    with _save_folder(root, req) if root is not None else nullcontext():
        if not _layout_top(core):
            req.open = ffi.NULL
        rc = lib.sigil_save_resolve(req, out)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    unit = out[0]
    try:
        return SigilSaveUnit(
            key=_path_text(unit.key),
            shape=_SHAPE_NAMES.get(unit.shape, "none"),
            members=tuple(_member(unit.members[i]) for i in range(unit.member_count)),
            expected=tuple(_member(unit.expected[i]) for i in range(unit.expected_count)),
            unkeyed=tuple(_path_text(unit.unkeyed[i]) for i in range(unit.unkeyed_count)),
            artifact=_path_text(unit.artifact),
            content_hash=_text(unit.content_hash),
            identity_hash=_text(unit.identity_hash),
            alternates=_alternates(unit),
        )
    finally:
        lib.sigil_save_unit_free(unit)


def hash_saves(saves: SigilSaveUnit, save_root: str | os.PathLike[str]) -> SigilSaveUnit:
    """`saves` with `content_hash` and `identity_hash` computed from the files under `save_root`."""
    if not saves.members:
        return saves
    shape_code = next(code for code, name in _SHAPE_NAMES.items() if name == saves.shape)
    role_codes = {name: code for code, name in _ROLE_NAMES.items()}

    members = ffi.new("sigil_save_member[]", len(saves.members))
    for i, m in enumerate(saves.members):
        members[i].path = _path_bytes(m.path)
        members[i].entry = _path_bytes(m.entry)
        members[i].role = role_codes[m.role]
        members[i].present = 1

    unit = ffi.new("sigil_save_unit *")
    unit.struct_version = lib.SIGIL_SAVE_UNIT_V1
    unit.key = _path_bytes(saves.key)
    unit.shape = shape_code
    unit.members = members
    unit.member_count = len(saves.members)

    req = ffi.new("sigil_save_request *")
    req.struct_version = lib.SIGIL_SAVE_REQUEST_V1
    no_listing = ffi.new("char *[]", [ffi.NULL])
    req.listing = no_listing
    with _save_folder(save_root, req):
        rc = lib.sigil_save_hash(unit, req.open, req.open_ctx)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    return replace(saves, content_hash=_text(unit.content_hash), identity_hash=_text(unit.identity_hash))


def unit_identity(platform: str, features: int, unit: bytes) -> str:
    """The identity_hash collect and restore give `unit` for a game on `platform` (gb or gbc) whose ROM has `features`."""
    out = ffi.new("char[33]")
    rc = lib.sigil_unit_identity(platform.encode("utf-8"), features, unit, len(unit), out)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    return _text(out)


def _sync(
    run: Callable[[object, object], int],
    game: SigilResult,
    core: str,
    content_path: str,
    save_root: str | os.PathLike[str],
    listing: Iterable[str] | None,
    options: Mapping[str, str] | None,
    game_ids: Iterable[str],
    state: bytes | None,
    overwrite_local: bool,
    claimed: Iterable[str],
    companions: Iterable[SigilCompanion],
    repair: bool,
    profile: str | None,
    writes_parts: bool = False,
    unit_name: str | None = None,
) -> SigilSyncResult:
    keepalive: list[object] = []
    root, profile = _rooted(core, save_root, profile)

    req = ffi.new("sigil_sync_request *")
    req.struct_version = lib.SIGIL_SYNC_REQUEST_V5
    _fill_save_request(req.save, keepalive, game, core, content_path, listing, options, root, profile)
    if unit_name:
        name_buf = ffi.new("char[]", unit_name.encode("utf-8", "surrogateescape"))
        keepalive.append(name_buf)
        req.unit_name = name_buf

    ids = [ffi.new("char[]", i.encode("utf-8")) for i in game_ids]
    keepalive.extend(ids)
    id_array = ffi.new("char *[]", ids if ids else [ffi.NULL])
    keepalive.append(id_array)
    req.game_ids = id_array
    req.game_id_count = len(ids)
    names = [ffi.new("char[]", n.encode("utf-8", "surrogateescape")) for n in claimed]
    keepalive.extend(names)
    name_array = ffi.new("char *[]", names if names else [ffi.NULL])
    keepalive.append(name_array)
    req.claimed = name_array
    req.claimed_count = len(names)
    companion_list = list(companions)
    if companion_list:
        array = ffi.new("sigil_sync_companion[]", len(companion_list))
        keepalive.append(array)
        for i, companion in enumerate(companion_list):
            cids = [ffi.new("char[]", g.encode("utf-8")) for g in companion.game_ids]
            keepalive.extend(cids)
            cid_array = ffi.new("char *[]", cids if cids else [ffi.NULL])
            keepalive.append(cid_array)
            array[i].game_ids = cid_array
            array[i].game_id_count = len(cids)
        req.companions = array
        req.companion_count = len(companion_list)
    req.overwrite_local = 1 if overwrite_local else 0
    req.repair = 1 if repair else 0
    if state:
        state_buf = ffi.new("uint8_t[]", state)
        keepalive.append(state_buf)
        req.state = state_buf
        req.state_len = len(state)

    out = ffi.new("sigil_sync_result **")
    with _save_folder(root, req, sync=True):
        if not writes_parts:
            req.write_at = ffi.NULL
        rc = run(req, out)
    if rc != lib.SIGIL_OK:
        message = ffi.string(lib.sigil_strerror(rc)).decode("utf-8", "replace")
        error = _ERROR_CLASSES.get(rc, SigilError)(rc, message)
        if out[0] != ffi.NULL:
            error.problem = _save_name(out[0].problem)
            error.profiles = _profiles(out[0])
            if out[0].state != ffi.NULL:
                error.state = bytes(ffi.buffer(out[0].state, out[0].state_len))
            if isinstance(error, SigilNoSpaceError):
                error.blocks_short = int(out[0].blocks_short)
            lib.sigil_sync_result_free(out[0])
        raise error
    r = out[0]
    try:
        return SigilSyncResult(
            artifact=_path_text(r.artifact),
            shape=_SHAPE_NAMES.get(r.shape, "none"),
            data=bytes(ffi.buffer(r.data, r.len)) if r.data != ffi.NULL else None,
            content_hash=_text(r.content_hash),
            identity_hash=_text(r.identity_hash),
            changed=bool(r.changed),
            state=bytes(ffi.buffer(r.state, r.state_len)) if r.state != ffi.NULL else b"",
            unowned=tuple(_save_name(r.unowned[i]) for i in range(r.unowned_count)),
            restore_again=bool(r.restore_again),
            other_ids=tuple(
                SigilOtherId(id=_text(o.id), saves=int(o.saves))
                for o in (r.other_ids[i] for i in range(r.other_id_count))
            ),
            profiles=_profiles(r),
            profile=_text(r.profile),
            alternates=_alternates(r),
            hardcore_marker=bool(r.hardcore_marker),
            unowned_changed=int(r.unowned_changed),
            maker_profile=_text(r.maker_profile),
            unit_size=int(r.unit_size),
        )
    finally:
        lib.sigil_sync_result_free(r)


def _profiles(r) -> tuple[SigilProfile, ...]:
    return tuple(
        SigilProfile(id=_text(p.id), name=_text(p.name)) for p in (r.profiles[i] for i in range(r.profile_count))
    )


def _alternates(r) -> tuple[SigilSaveAlternate, ...]:
    return tuple(
        SigilSaveAlternate(
            path=_path_text(a.path),
            shared=bool(a.shared),
            options={ffi.string(o.key).decode(): ffi.string(o.value).decode() for o in a.options[0 : a.option_count]},
        )
        for a in (r.alternates[i] for i in range(r.alternate_count))
    )


def collect(
    game: SigilResult,
    core: str,
    content_path: str,
    save_root: str | os.PathLike[str],
    *,
    listing: Iterable[str] | None = None,
    options: Mapping[str, str] | None = None,
    game_ids: Iterable[str] = (),
    state: bytes | None = None,
    claimed: Iterable[str] = (),
    companions: Iterable[SigilCompanion] = (),
    repair: bool = False,
    profile: str | None = None,
) -> SigilSyncResult:
    """`game`'s saves under `save_root` gathered into the unit that travels to RomM, each
    companion's saves on a card carried beside them.

    Store the returned `state` once the unit reached RomM. Raises SigilDamagedError,
    SigilAmbiguousError and SigilInvalidArgError naming an option as `restore` does.
    docs/quickstart-guides/python.md defines every input.
    """
    return _sync(lib.sigil_collect, game, core, content_path, save_root, listing, options, game_ids, state, False,
                 claimed, companions, repair, profile)


@ffi.def_extern(error=-1)
def _sigil_unit_file_write_at(ctx, offset, data, length):
    file = ffi.from_handle(ctx)
    file.seek(offset)
    file.write(ffi.buffer(data, length))
    return 0


def collect_to(
    into: str | os.PathLike[str] | None,
    game: SigilResult,
    core: str,
    content_path: str,
    save_root: str | os.PathLike[str],
    *,
    listing: Iterable[str] | None = None,
    options: Mapping[str, str] | None = None,
    game_ids: Iterable[str] = (),
    state: bytes | None = None,
    claimed: Iterable[str] = (),
    companions: Iterable[SigilCompanion] = (),
    repair: bool = False,
    profile: str | None = None,
) -> SigilSyncResult:
    """`collect`, with the unit written to the file `into` instead of returned.

    The file is created or emptied, and holds the unit, synced to storage, once this returns;
    when this raises, `into` is deleted. A None `into` reads and hashes the saves and writes
    nothing. The result's `data` is None either way, and `unit_size` is the unit's length. On a
    layout with profiles no save file and no unit is held whole in memory. Raises what `collect`
    raises, SigilIOError when `into` won't open or a write to it fails, and
    SigilUnsupportedFormatError for a unit that would reach 4 GiB or hold more than 65535 files.
    """
    args = (game, core, content_path, save_root, listing, options, game_ids, state, False, claimed, companions,
            repair, profile)
    if into is None:
        return _sync(lambda req, out: lib.sigil_collect_to(req, ffi.NULL, out), *args)
    try:
        file = open(into, "wb")
    except OSError:
        _raise_error(lib.SIGIL_ERR_IO)
    try:
        with file:
            handle = ffi.new_handle(file)
            sink = ffi.new("sigil_unit_sink *")
            sink.struct_version = lib.SIGIL_UNIT_SINK_V1
            sink.write_at = lib._sigil_unit_file_write_at
            sink.ctx = handle
            result = _sync(lambda req, out: lib.sigil_collect_to(req, sink, out), *args)
            file.flush()
            os.fsync(file.fileno())
    except BaseException:
        with suppress(FileNotFoundError):
            os.unlink(into)
        raise
    return result


def restore(
    unit: bytes,
    game: SigilResult,
    core: str,
    content_path: str,
    save_root: str | os.PathLike[str],
    *,
    listing: Iterable[str] | None = None,
    options: Mapping[str, str] | None = None,
    game_ids: Iterable[str] = (),
    state: bytes | None = None,
    overwrite_local: bool = False,
    claimed: Iterable[str] = (),
    companions: Iterable[SigilCompanion] = (),
    repair: bool = False,
    profile: str | None = None,
    writes_parts: bool = False,
    unit_name: str | None = None,
) -> SigilSyncResult:
    """Puts `unit` back under `save_root` and reads it back. On a card platform a save in the unit
    carrying another game's id is carried: written only where no save of that id is there, and
    left out of the conflict check, whatever `companions` lists.

    Files are written whole, each to a temporary file beside it and read back; only once every
    file is written are they renamed over their files, so a restore that fails changes none of
    them. A rename that fails is SigilIOError naming the file in `problem`, with `state` to store:
    the next collect then sets `restore_again`. With `writes_parts`,
    a file every game's saves sit in (an Xbox drive image) gets only the parts that change,
    written in place; see docs/sync.md, "Writing and removing", for what a restore stopped part
    way leaves.

    `unit_name` is the file name the unit was stored under, as RomM reports it (its `file_name`).
    The name is a hint: it places a save (a lone N64 pak, a Saturn, Sega CD or Dreamcast volume
    off the main device) or picks N64 SRAM's and flash's byte order, and never decides what kind
    of save the unit holds. Without it, a lone pak goes to pak 1 and a raw volume to the main
    device.

    Each of these writes nothing: SigilConflictError when the saves there changed since the last
    sync and `overwrite_local` is False; SigilUncollectedError when a shared Saturn, Sega CD or
    Dreamcast volume changed since the last collect or restore saw it; SigilNoSpaceError when the saves
    don't fit; SigilRegionError for a carried save from another region; SigilNoTargetError when the
    unit holds a volume or member with no file to go in; SigilAmbiguousError when more than one
    file could be the emulator's card, more than one profile could take the saves, or the options
    make one file two of the game's volumes; SigilDamagedError when a file the saves go in is damaged and `repair` is False, isn't a card
    sigil can read at all, or holds a corrupt save of the game or a companion (`repair` changes
    neither of the last two); SigilExistsError when Dolphin's GCI folder has no free name for a
    new save, or a save on a shared volume that isn't the game's has a unit save's name (pass it in
    `claimed` once the user says it is the game's). The last seven name the volume, save, member or files in `problem`. SigilInvalidArgError
    with `problem` set names an option the emulator has no default for that `options` lacks.
    """
    unit_buf = ffi.new("uint8_t[]", unit)
    return _sync(lambda req, out: lib.sigil_restore(req, unit_buf, len(unit), out), game, core, content_path,
                 save_root, listing, options, game_ids, state, overwrite_local, claimed, companions, repair, profile,
                 writes_parts, unit_name)


def restore_from(
    unit_file: str | os.PathLike[str],
    game: SigilResult,
    core: str,
    content_path: str,
    save_root: str | os.PathLike[str],
    *,
    listing: Iterable[str] | None = None,
    options: Mapping[str, str] | None = None,
    game_ids: Iterable[str] = (),
    state: bytes | None = None,
    overwrite_local: bool = False,
    claimed: Iterable[str] = (),
    companions: Iterable[SigilCompanion] = (),
    repair: bool = False,
    profile: str | None = None,
    writes_parts: bool = False,
    unit_name: str | None = None,
) -> SigilSyncResult:
    """`restore`, with the unit read from the file `unit_file` instead of memory.

    On a layout with profiles each member is read from the file in pieces, so no member and no
    unit is held whole; other units are read whole, as `restore` reads them. Raises what `restore` raises, and SigilIOError when `unit_file` won't
    open or read.
    """
    io = lib.sigil_io_open_file(os.fsencode(unit_file))
    if io == ffi.NULL:
        _raise_error(lib.SIGIL_ERR_IO)
    try:
        return _sync(lambda req, out: lib.sigil_restore_from(req, io, out), game, core, content_path, save_root,
                     listing, options, game_ids, state, overwrite_local, claimed, companions, repair, profile,
                     writes_parts, unit_name)
    finally:
        lib.sigil_io_close(io)


def _card_entries(entries, count: int) -> tuple[SigilCardEntry, ...]:
    return tuple(
        SigilCardEntry(
            name=_save_name(e.name),
            owner_id=_text(e.owner_id),
            blocks=int(e.blocks),
            first_block=int(e.first_block),
        )
        for e in (entries[i] for i in range(count))
    )


def list_card(path: str | os.PathLike[str]) -> SigilCardListing:
    """The saves on the memory card at `path`. The card format is detected from its content."""
    io = lib.sigil_io_open_file(os.fsencode(path))
    if io == ffi.NULL:
        _raise_error(lib.SIGIL_ERR_IO)
    out = ffi.new("sigil_card_listing **")
    try:
        rc = lib.sigil_card_list(io, out)
    finally:
        lib.sigil_io_close(io)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    listing = out[0]
    try:
        return SigilCardListing(
            format=_CARD_FORMAT_NAMES.get(listing.format, "unknown"),
            total_blocks=int(listing.total_blocks),
            free_blocks=int(listing.free_blocks),
            free_slots=int(listing.free_slots),
            corrupt_count=int(listing.corrupt_count),
            entries=_card_entries(listing.entries, listing.entry_count),
            corrupt_entries=_card_entries(listing.corrupt_entries, listing.corrupt_entry_count),
        )
    finally:
        lib.sigil_card_listing_free(listing)


def repair_card(path: str | os.PathLike[str]) -> SigilCardRepair:
    """Repairs what the memory card at `path` proves about itself and reports the rest as
    unrecoverable, for a card collect refused with SigilDamagedError. Writes nothing: write `data`
    back if you choose, keeping the original, then collect again."""
    io = lib.sigil_io_open_file(os.fsencode(path))
    if io == ffi.NULL:
        _raise_error(lib.SIGIL_ERR_IO)
    out = ffi.new("sigil_card_repair_report **")
    try:
        rc = lib.sigil_card_repair(io, out)
    finally:
        lib.sigil_io_close(io)
    if rc != lib.SIGIL_OK:
        _raise_error(rc)
    report = out[0]
    try:
        return SigilCardRepair(
            format=_CARD_FORMAT_NAMES.get(report.format, "unknown"),
            data=bytes(ffi.buffer(report.data, report.len)) if report.data != ffi.NULL else None,
            entries=tuple(
                SigilCardRepairEntry(
                    name=_save_name(e.name),
                    owner_id=_text(e.owner_id),
                    first_block=int(e.first_block),
                    damage=_CARD_DAMAGE_NAMES.get(e.damage, "chain"),
                    repaired=bool(e.repaired),
                )
                for e in (report.entries[i] for i in range(report.entry_count))
            ),
        )
    finally:
        lib.sigil_card_repair_report_free(report)


def _text(chars) -> str:
    return ffi.string(chars).decode("utf-8", "replace")


def _path_bytes(path: str) -> bytes:
    """A file system name as the OS spells it: a name os.scandir decoded with surrogates for bytes
    that aren't UTF-8 goes back to those bytes."""
    return os.fsencode(path)


def _path_text(chars) -> str:
    """A path sigil handed back, decoded as os.scandir decodes names, so it opens the same file."""
    return os.fsdecode(ffi.string(chars))


def _save_name(chars) -> str:
    """A name stored on a card or volume. Bytes that aren't UTF-8 decode as surrogates, so the
    name passed back in `claimed` is the same bytes."""
    return ffi.string(chars).decode("utf-8", "surrogateescape")


def _member(m) -> SigilSaveMember:
    return SigilSaveMember(
        path=_path_text(m.path),
        entry=_path_text(m.entry),
        role=_ROLE_NAMES.get(m.role, "sidecar"),
        present=bool(m.present),
        area=_AREA_NAMES.get(m.area, "none"),
    )
