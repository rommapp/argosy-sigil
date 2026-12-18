# SPDX-License-Identifier: MPL-2.0
"""Every content_hash sigil reports equals the hash RomM computes from the bytes it stores.

RomM refuses an upload whose bytes don't hash to the hash the client sent ("does not hash to the
manifest's value"), so each sync path is checked against RomM's own function, run on the artifact
sigil emits (collect), the unit it was handed (restore), or the archive a client builds from the
members it located (hash_saves). Requires the compiled extension (make build)."""

import hashlib
import io
import zipfile
from collections.abc import Callable
from pathlib import Path

import pytest

import sigil
from test_sigil import (
    _HALO,
    _HALO_SAVE,
    _XEMU_BLANK,
    _XEMU_DRIVE,
    _CABINET_XUID,
    _CANARY_XUID,
    _FH2,
    _ps1_card,
    _stored_zip,
    _xenia,
    GB,
    GB_RTC,
)

# RomM's content hash, as backend/handler/filesystem/assets_handler.py
# (compute_content_hash, zip_archive_hash, open_zip_archive, hash_zip_contents)
# and base_handler.py (_compute_file_hash) compute it at rommapp/romm d9ebfed.
# Without the decompressed-size budgets, which no unit here comes near.


def _starts_at_first_byte(zf: zipfile.ZipFile) -> bool:
    infos = zf.infolist()
    if not infos:
        return zf.start_dir == 0
    return min(info.header_offset for info in infos) == 0


def _zip_archive_hash(path: Path) -> str | None:
    if not zipfile.is_zipfile(path):
        return None
    with zipfile.ZipFile(path) as zf:
        if not _starts_at_first_byte(zf):
            return None
        names = [name for name in sorted(zf.namelist()) if not name.endswith("/")]
        hashes = [(name, hashlib.md5(zf.read(name), usedforsecurity=False).hexdigest()) for name in names]
    combined = "\n".join(f"{name}:{digest}" for name, digest in hashes)
    return hashlib.md5(combined.encode(), usedforsecurity=False).hexdigest()


def romm_content_hash(path: Path) -> str | None:
    try:
        if zipfile.is_zipfile(path) and (zip_hash := _zip_archive_hash(path)) is not None:
            return zip_hash
        with open(path, "rb") as f:
            return hashlib.file_digest(f, lambda: hashlib.md5(usedforsecurity=False)).hexdigest()
    except Exception:
        return None


def _romm_hash_of(data: bytes, tmp_path: Path) -> str | None:
    stored = tmp_path / "romm-stored-save"
    stored.write_bytes(data)
    return romm_content_hash(stored)


def _client_zip(saves: sigil.SigilSaveUnit, root: Path) -> bytes:
    """The archive a client uploads for a located unit: each member's file under its entry name."""
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for m in saves.members:
            archive.writestr(m.entry, (root / m.path).read_bytes())
    return out.getvalue()


_HARDCORE = b'{"h":true,"v":1}'


def _marked(unit: bytes) -> bytes:
    return unit + _HARDCORE + len(_HARDCORE).to_bytes(4, "little") + b"ARGOSY\x01\x00"


def _folder(tmp_path: Path, name: str) -> Path:
    path = tmp_path / name
    path.mkdir()
    return path


# A raw save whose tail holds an end-of-central-directory signature, so Python's
# zipfile.is_zipfile, which RomM asks first, takes it for an archive.
_EOCD_TAIL = (bytes(range(256)) * 128)[:-100] + b"PK\x05\x06" + bytes(96)


# ---- cartridges --------------------------------------------------------------------------------

GBA_FLASH = sigil.SigilResult.persisted("gba", "", "", sigil.FEATURE_GBA_FLASH1M)
GBA_FLASH_RTC = sigil.SigilResult.persisted("gba", "", "", sigil.FEATURE_GBA_FLASH1M | sigil.FEATURE_RTC)
NDS = sigil.SigilResult.persisted("nds", "", "", 0)
MEGA_DRIVE = sigil.SigilResult.persisted("genesis", "", "", 0)
N64 = sigil.SigilResult.persisted("n64", "NTEA", "NTEA", 0, n64_header="1080 SNOWBOARDING")
CDI = sigil.SigilResult.persisted("cdi", "", "", 0)

_GB_RAM = bytes((i * 7) & 0xFF for i in range(0x8000))
_GB_CLOCK = bytes(range(48))
_GBA_FLASH = bytes((i * 13) & 0xFF for i in range(0x20000))
_GBA_CLOCK = bytes(range(1, 17))
_NDS_SAVE = bytes(range(256)) * 32
_MD_SAVE = bytes(i % 255 + 1 for i in range(0x400))
_N64_EEPROM = bytes((i * 3) & 0xFF for i in range(0x200))
_CDI_NVRAM = bytes((i * 11) & 0xFF for i in range(0x2000))


_N64_SRAM = bytes((i * 5 + 1) & 0xFF for i in range(0x8000))


def _n64_blob(eeprom: bool = True, sram: bool = True) -> bytes:
    """A libretro .srm holding EEPROM and SRAM, or one of them: the unit of one is that file raw."""
    blob = bytearray(b"\xff" * 0x48800)
    if eeprom:
        blob[: len(_N64_EEPROM)] = _N64_EEPROM
    if sram:
        blob[0x20800 : 0x20800 + len(_N64_SRAM)] = _N64_SRAM
    return bytes(blob)


def _collected(game, core, content, files: dict[str, bytes], options=None):
    def run(tmp_path: Path):
        root = _folder(tmp_path, "root")
        for name, data in files.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(data)
        result = sigil.collect(game, core, content, root, options=options)
        assert result.data is not None
        return result.data, result.content_hash

    return run


def _restored(game, core, content, unit: bytes | Callable[[Path], bytes], options=None, local=None, unit_name=None):
    def run(tmp_path: Path):
        data = unit(tmp_path) if callable(unit) else unit
        root = _folder(tmp_path, "target")
        if local:
            local(root)
        result = sigil.restore(data, game, core, content, root, options=options, overwrite_local=True,
                               unit_name=unit_name)
        return data, result.content_hash

    return run


def _collected_unit(game, core, content, files, options=None):
    """The unit collect makes from `files`, for a restore to receive."""
    collect = _collected(game, core, content, files, options)

    def unit(tmp_path: Path) -> bytes:
        return collect(_folder(tmp_path, "source"))[0]

    return unit


_GB_CLOCK_ZIP = _stored_zip({"save.sram": _GB_RAM, "clock.rtc": _GB_CLOCK})
_GBA_CLOCK_ZIP = _stored_zip({"save.sram": _GBA_FLASH, "clock.rtc": _GBA_CLOCK})
_MD_ZIP = _stored_zip({"save.sram": _MD_SAVE})
_N64_ZIP = _collected_unit(N64, "mupen64plus_next", "1080.z64", {"1080.srm": _n64_blob()})

CART_CASES = {
    "gb collect raw": _collected(GB, "gambatte", "Game.gb", {"Game.srm": _GB_RAM}),
    "gb collect raw, EOCD in its tail": _collected(GB, "gambatte", "Game.gb", {"Game.srm": _EOCD_TAIL}),
    "gb collect clock zip": _collected(GB_RTC, "gambatte", "Game.gbc", {"Game.srm": _GB_RAM, "Game.rtc": _GB_CLOCK}),
    "gb restore raw": _restored(GB, "gambatte", "Game.gb", _GB_RAM),
    "gb restore raw, EOCD in its tail": _restored(GB, "gambatte", "Game.gb", _EOCD_TAIL),
    "gb restore clock zip": _restored(GB_RTC, "gambatte", "Game.gbc", _GB_CLOCK_ZIP),
    "gb restore clock zip, hardcore marker": _restored(GB_RTC, "gambatte", "Game.gbc", _marked(_GB_CLOCK_ZIP)),
    "gb restore raw, hardcore marker": _restored(GB, "gambatte", "Game.gb", _marked(_GB_RAM)),
    "gba collect raw": _collected(GBA_FLASH, "mgba", "Game.gba", {"Game.srm": _GBA_FLASH}),
    "gba collect clock zip": _collected(GBA_FLASH_RTC, "mgba", "Game.gba", {"Game.srm": _GBA_FLASH + _GBA_CLOCK}),
    "gba restore raw": _restored(GBA_FLASH, "mgba", "Game.gba", _GBA_FLASH),
    "gba restore clock zip": _restored(GBA_FLASH_RTC, "mgba", "Game.gba", _GBA_CLOCK_ZIP),
    "nds collect raw": _collected(NDS, "melonds", "Game.nds", {"Game.sav": _NDS_SAVE}),
    "nds restore raw": _restored(NDS, "melonds", "Game.nds", _NDS_SAVE),
    "nds restore raw, hardcore marker": _restored(NDS, "melonds", "Game.nds", _marked(_NDS_SAVE)),
    "genesis collect raw": _collected(MEGA_DRIVE, "genesis_plus_gx", "Game.md", {"Game.srm": _MD_SAVE}),
    "genesis restore raw": _restored(MEGA_DRIVE, "genesis_plus_gx", "Game.md", _MD_SAVE),
    "genesis restore zip": _restored(MEGA_DRIVE, "genesis_plus_gx", "Game.md", _MD_ZIP),
    "n64 collect neutral zip": _collected(N64, "mupen64plus_next", "1080.z64", {"1080.srm": _n64_blob()}),
    "n64 restore neutral zip": _restored(N64, "mupen64plus_next", "1080.z64", _N64_ZIP),
    "n64 restore raw eeprom": _restored(N64, "mupen64plus_next", "1080.z64", _N64_EEPROM),
    "n64 collect raw eeprom": _collected(N64, "mupen64plus_next", "1080.z64", {"1080.srm": _n64_blob(sram=False)}),
    "n64 collect raw sram": _collected(N64, "mupen64plus_next", "1080.z64", {"1080.srm": _n64_blob(eeprom=False)}),
    "n64 restore raw sram, named": _restored(N64, "mupen64plus_next", "1080.z64", _N64_SRAM,
                                             unit_name="1080 [2026-12-16_10-00-00-123].sra"),
    "cdi collect raw": _collected(CDI, "opencdi", "Game.cue", {"Game.srm": _CDI_NVRAM}),
    "cdi restore raw, hardcore marker": _restored(CDI, "opencdi", "Game.cue", _marked(_CDI_NVRAM)),
    "cdi restore folder zip": _restored(CDI, "same_cdi", "Game.cue",
                                        _stored_zip({"Game/cdimono1/mk48t08": _CDI_NVRAM})),
}


# ---- cards ---------------------------------------------------------------------------------------

_CROSS = sigil.SigilResult.persisted("psx", "SLUS-01041", "SLUS-01041", 0)
_CROSS_CARD = _ps1_card([("BASLUSP01041CROSS", 2)])
_MELEE = sigil.SigilResult.persisted("gamecube", "47414C45", "GALE", 0)
_GCI_FOLDER = "User/GC/USA/Card A/"


def _gci(filename: bytes, fill: int) -> bytes:
    """A one-block .gci of Melee's: its 64-byte directory entry, then the block."""
    entry = bytearray(b"\xff" * 64)
    entry[0x00:0x04] = b"GALE"
    entry[0x04:0x06] = b"01"
    entry[0x08:0x28] = filename.ljust(32, b"\0")
    entry[0x36:0x38] = (5).to_bytes(2, "big")
    entry[0x38:0x3A] = (1).to_bytes(2, "big")
    return bytes(entry) + bytes([fill]) * 0x2000


def _companion_collect(tmp_path: Path):
    prequel = sigil.SigilResult.persisted("psx", "SLUS-00453", "SLUS-00453", 0)
    root = _folder(tmp_path, "root")
    (root / "Sequel.srm").write_bytes(_ps1_card([("BASLUS-01334LEGENDS2", 1), ("BASLUS-00453LEGENDS", 1)]))
    sequel = sigil.SigilResult.persisted("psx", "SLUS-01334", "SLUS-01334", 0)
    result = sigil.collect(sequel, "pcsx_rearmed", "Sequel.cue", root,
                           companions=[sigil.SigilCompanion(game_ids=(prequel.title_id,))])
    assert result.data is not None
    return result.data, result.content_hash


_GCI_ONE = {_GCI_FOLDER + "01-GALE-SuperSmashBros0110290334.gci": _gci(b"SuperSmashBros0110290334", 0x11)}
_GCI_TWO = {**_GCI_ONE, _GCI_FOLDER + "01-GALE-SuperSmashBros0110290335.gci": _gci(b"SuperSmashBros0110290335", 0x22)}

CARD_CASES = {
    "psx collect card": _collected(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", {"Chrono Cross.srm": _CROSS_CARD}),
    "psx collect companion card": _companion_collect,
    "psx restore card": _restored(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", _CROSS_CARD),
    "psx restore card, hardcore marker": _restored(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", _marked(_CROSS_CARD)),
    "gamecube collect one gci": _collected(_MELEE, "dolphin", "Melee.rvz", _GCI_ONE),
    "gamecube collect gci zip": _collected(_MELEE, "dolphin", "Melee.rvz", _GCI_TWO),
    "gamecube restore one gci": _restored(_MELEE, "dolphin", "Melee.rvz",
                                          _collected_unit(_MELEE, "dolphin", "Melee.rvz", _GCI_ONE)),
    "gamecube restore gci zip": _restored(_MELEE, "dolphin", "Melee.rvz",
                                          _collected_unit(_MELEE, "dolphin", "Melee.rvz", _GCI_TWO)),
}


# ---- volumes -----------------------------------------------------------------------------------

_GUNDAM = sigil.SigilResult.persisted("dc", "T13301N", "T13301N", 0)
_VMU_A1 = {"reicast_per_content_vmus": "VMU A1"}
_VMU_ALL = {"reicast_per_content_vmus": "All VMUs"}


def _vmu(name: bytes, fill: int) -> bytes:
    """A 128 KiB VMU laid out as sigil_dreamcast_format writes a blank one, holding one data
    file of one block at the top of the user area."""
    image = bytearray(128 * 1024)

    def block(n: int) -> int:
        return n * 512

    def le16(at: int, value: int) -> None:
        image[at : at + 2] = value.to_bytes(2, "little")

    root = block(255)
    image[root : root + 16] = b"\x55" * 16
    image[root + 0x10 : root + 0x15] = bytes([0x01, 0xFF, 0xFF, 0xFF, 0xFF])
    image[root + 0x30 : root + 0x38] = bytes([0x19, 0x98, 0x11, 0x27, 0x00, 0x00, 0x58, 0x04])
    for field, value in ((0x40, 255), (0x44, 255), (0x46, 254), (0x48, 1), (0x4A, 253), (0x4C, 13), (0x50, 200),
                         (0x52, 0x1F), (0x56, 0x80)):
        le16(root + field, value)
    fat = block(254)
    for b in range(241):
        le16(fat + 2 * b, 0xFFFC)
    le16(fat + 2 * 241, 0xFFFA)
    for b in range(242, 254):
        le16(fat + 2 * b, b - 1)
    le16(fat + 2 * 254, 0xFFFA)
    le16(fat + 2 * 255, 0xFFFA)

    le16(fat + 2 * 199, 0xFFFA)
    entry = block(253)
    image[entry] = 0x33
    le16(entry + 0x02, 199)
    image[entry + 0x04 : entry + 0x10] = name.ljust(12, b"\0")
    le16(entry + 0x18, 1)
    image[block(199) : block(200)] = bytes([fill]) * 512
    return bytes(image)


_A1 = {"T13301N.A1.bin": _vmu(b"GUNDAM_SYS", 0x31)}
_B1 = {"T13301N.B1.bin": _vmu(b"GUNDAM_DAT", 0x42)}
_A1_B1 = {**_A1, **_B1}

VOLUME_CASES = {
    "dreamcast collect one vmu": _collected(_GUNDAM, "flycast", "Gundam.gdi", _A1, _VMU_A1),
    "dreamcast collect lone b1 vmu": _collected(_GUNDAM, "flycast", "Gundam.gdi", _B1, _VMU_ALL),
    "dreamcast restore lone b1 vmu, named": _restored(_GUNDAM, "flycast", "Gundam.gdi",
                                                      _collected_unit(_GUNDAM, "flycast", "Gundam.gdi", _B1, _VMU_ALL),
                                                      _VMU_ALL, unit_name="vmu_B1 [2026-12-16_10-00-00-123].bin"),
    "dreamcast collect vmu zip": _collected(_GUNDAM, "flycast", "Gundam.gdi", _A1_B1, _VMU_ALL),
    "dreamcast restore one vmu": _restored(_GUNDAM, "flycast", "Gundam.gdi",
                                           _collected_unit(_GUNDAM, "flycast", "Gundam.gdi", _A1, _VMU_A1), _VMU_A1),
    "dreamcast restore vmu zip": _restored(_GUNDAM, "flycast", "Gundam.gdi",
                                           _collected_unit(_GUNDAM, "flycast", "Gundam.gdi", _A1_B1, _VMU_ALL),
                                           _VMU_ALL),
}


# ---- profiles and folders ------------------------------------------------------------------------


def _xenia_collect(tmp_path: Path):
    root = tmp_path / "edge"
    _xenia(root, _CABINET_XUID, b"progress")
    result = sigil.collect(_FH2, "xenia_edge", "Forza Horizon 2.iso", root)
    return result.data, result.content_hash


def _xenia_unit(tmp_path: Path) -> bytes:
    return _xenia_collect(_folder(tmp_path, "source"))[0]


PROFILE_CASES = {
    "xbox360 collect profile folder": _xenia_collect,
    "xbox360 restore profile folder": _restored(_FH2, "xenia_canary", "Forza Horizon 2.iso", _xenia_unit,
                                                local=lambda root: _xenia(root, _CANARY_XUID, None)),
    "xbox360 restore profile folder, hardcore marker": _restored(
        _FH2, "xenia_canary", "Forza Horizon 2.iso", lambda tmp_path: _marked(_xenia_unit(tmp_path)),
        local=lambda root: _xenia(root, _CANARY_XUID, None)),
}


def _x1box_export() -> bytes:
    """X1 BOX's export: deflated, with a folder entry for an empty folder (XboxSaveManager.kt exportZip)."""
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data in _HALO_SAVE.items():
            if name.startswith("UDATA/"):
                archive.writestr(name, data)
        archive.writestr(zipfile.ZipInfo("TDATA/4d530004/"), b"")
    return out.getvalue()


def _xemu_drive(root: Path) -> None:
    (root / "xbox_hdd.qcow2").write_bytes(_XEMU_BLANK.read_bytes())


def _xemu_collect(tmp_path: Path):
    root = _folder(tmp_path, "root")
    _xemu_drive(root)
    sigil.restore(_stored_zip(_HALO_SAVE), _HALO, "xemu", "Halo (USA).iso", root, options=_XEMU_DRIVE)
    result = sigil.collect(_HALO, "xemu", "Halo (USA).iso", root, options=_XEMU_DRIVE)
    return result.data, result.content_hash


_needs_drive = pytest.mark.skipif(not _XEMU_BLANK.exists(), reason="Xbox drive samples missing")

XBOX_CASES = {
    "xbox collect drive": _xemu_collect,
    "xbox restore drive": _restored(_HALO, "xemu", "Halo (USA).iso", _stored_zip(_HALO_SAVE), _XEMU_DRIVE,
                                    local=_xemu_drive),
    "xbox restore drive, folder entry": _restored(_HALO, "x1box", "Halo (USA).iso", _x1box_export(),
                                                  local=lambda root: (root / "hdd.img").write_bytes(
                                                      _XEMU_BLANK.read_bytes())),
}


# ---- located units -------------------------------------------------------------------------------


def _hashed(game, core, content, files: dict[str, bytes]):
    def run(tmp_path: Path):
        root = _folder(tmp_path, "root")
        for name, data in files.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(data)
        saves = sigil.hash_saves(sigil.locate_saves(game, core, content, save_root=root), root)
        artifact = (root / saves.members[0].path).read_bytes() if saves.shape == "single" else _client_zip(saves, root)
        return artifact, saves.content_hash

    return run


def _hashed_xenia(tmp_path: Path):
    root = tmp_path / "edge"
    _xenia(root, _CABINET_XUID, b"progress")
    saves = sigil.hash_saves(sigil.locate_saves(_FH2, "xenia_edge", "Forza Horizon 2.iso", save_root=root), root)
    assert saves.shape == "folder"
    return _client_zip(saves, root), saves.content_hash


LOCATED_CASES = {
    "located single": _hashed(GB, "gambatte", "Game.gb", {"Game.srm": _GB_RAM}),
    "located single, EOCD in its tail": _hashed(GB, "gambatte", "Game.gb", {"Game.srm": _EOCD_TAIL}),
    "located multi": _hashed(GB_RTC, "gambatte", "Game.gbc", {"Game.srm": _GB_RAM, "Game.rtc": _GB_CLOCK}),
    "located folder": _hashed_xenia,
}


_ARCHIVE_WORDS = ("zip", "folder", "multi", "drive")


def _params(cases: dict, marks=()):
    return [pytest.param(run, id=name, marks=marks) for name, run in cases.items()]


def test_a_lone_vmu_off_a1_travels_raw_and_restores_to_its_port_by_name(tmp_path):
    """A unit of one VMU is that VMU raw, named for its port; restore puts it on that port given the name
    RomM stored it under, and on A1, as any raw volume, without it."""
    source = _folder(tmp_path, "source")
    (source / "T13301N.B1.bin").write_bytes(_B1["T13301N.B1.bin"])
    unit = sigil.collect(_GUNDAM, "flycast", "Gundam.gdi", source, options=_VMU_ALL)
    assert unit.shape == "single" and unit.artifact == "vmu_B1.bin" and unit.data is not None
    named = _folder(tmp_path, "named")
    restored = sigil.restore(unit.data, _GUNDAM, "flycast", "Gundam.gdi", named, options=_VMU_ALL,
                             unit_name="vmu_B1 [2026-12-16_10-00-00-123].bin")
    assert restored.artifact == "" and restored.shape == "single" and restored.content_hash == unit.content_hash
    assert (named / "T13301N.B1.bin").exists() and not (named / "T13301N.A1.bin").exists()
    unnamed = _folder(tmp_path, "unnamed")
    sigil.restore(unit.data, _GUNDAM, "flycast", "Gundam.gdi", unnamed, options=_VMU_ALL)
    assert (unnamed / "T13301N.A1.bin").exists() and not (unnamed / "T13301N.B1.bin").exists()


@pytest.mark.parametrize(
    "case",
    _params(CART_CASES) + _params(CARD_CASES) + _params(VOLUME_CASES) + _params(PROFILE_CASES)
    + _params(XBOX_CASES, [_needs_drive]) + _params(LOCATED_CASES),
)
def test_content_hash_is_romms_hash_of_the_artifact(case, tmp_path, request):
    artifact, reported = case(tmp_path)
    archive = any(word in request.node.callspec.id for word in _ARCHIVE_WORDS)
    assert artifact.startswith(b"PK\x03\x04") == archive
    assert reported
    assert _romm_hash_of(artifact, tmp_path) == reported
