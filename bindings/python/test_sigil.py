# SPDX-License-Identifier: MPL-2.0
"""Tests for the Python binding. Requires the compiled extension (make build)."""

import hashlib
import os
import struct
from pathlib import Path

import pytest

import sigil

# Taking write permission away makes a write fail only where permissions bind: not on Windows,
# and not for root.
_CAN_DENY_WRITES = os.name != "nt" and os.geteuid() != 0


def test_dolphin_lists_gamecube_and_wii_saves_from_one_root(tmp_path):
    """`dolphin` serves GameCube and Wii from the libretro save folder's User/: listing
    the root takes both, so neither platform's row hides the other's files."""
    gci = tmp_path / "User/GC/USA/Card A/01-GALE-gzle.gci"
    wii = tmp_path / "User/Wii/title/00010000/52534245/data/rs_save.dat"
    for path in (gci, wii):
        path.parent.mkdir(parents=True)
        path.write_bytes(b"x")
    listed = sigil.list_save_root(tmp_path, "dolphin")
    assert "User/GC/USA/Card A/01-GALE-gzle.gci" in listed
    assert "User/Wii/title/00010000/52534245/data/rs_save.dat" in listed


def test_version_is_the_cmake_version():
    cmake = (Path(__file__).resolve().parents[2] / "CMakeLists.txt").read_text()
    assert f"project(sigil VERSION {sigil.version()} " in cmake


def test_platform_slug_roundtrip():
    for slug in ("ps2", "psp", "ps4", "switch", "xbox360"):
        p = sigil.platform_from_slug(slug)
        assert p != sigil.PLATFORM_AUTO
        assert sigil.platform_to_slug(p) == slug


def test_unknown_slug_maps_to_auto():
    p = sigil.platform_from_slug("commodore64")
    assert p == sigil.PLATFORM_AUTO
    assert sigil.platform_to_slug(p) == "auto"


def test_nonexistent_path_raises_io_error(tmp_path):
    missing = tmp_path / "no-such-file.iso"
    with pytest.raises(sigil.SigilIOError) as excinfo:
        sigil.extract(missing, platform="ps2")
    assert excinfo.value.code < 0


def test_extract_reads_the_file_name_by_default(tmp_path):
    rom = tmp_path / "Mario Kart 8 [000500001010EC00].wua"
    rom.write_bytes(bytes(4096))
    result = sigil.extract(rom, platform="wiiu")
    assert result.source == "filename"
    assert result.title_id == "1010EC00"


def test_a_known_id_gives_the_result_its_file_name_would(tmp_path):
    rom = tmp_path / "Ace Combat 04 [SLUS-20152].iso"
    rom.write_bytes(bytes(4096))
    named = sigil.extract(rom, platform="ps2")
    known = sigil.result_from_id("ps2", "slus-20152")
    assert known.source == "id"
    assert (known.title_id, known.raw_serial, known.save_id, known.usage, known.platform) == (
        named.title_id, named.raw_serial, named.save_id, named.usage, named.platform)


def test_a_known_id_finds_the_games_saves():
    game = sigil.result_from_id("psp", "ULUS10335")
    unit = sigil.locate_saves(game, "ppsspp_standalone", "Patapon.iso",
                              listing=["PSP/SAVEDATA/ULUS10335DATA00/PARAM.SFO", "PSP/SAVEDATA/ULUS10064X/PARAM.SFO"])
    assert [m.path for m in unit.members] == ["PSP/SAVEDATA/ULUS10335DATA00/PARAM.SFO"]


def test_a_known_saturn_or_sega_cd_id_is_taken_as_written():
    assert sigil.result_from_id("saturn", "T-17701G").save_id == "T-17701G"
    assert sigil.result_from_id("segacd", "G-6005-00").title_id == "G-6005-00"
    with pytest.raises(sigil.SigilNotFoundError):
        sigil.result_from_id("segacd", "GM G-6005-00")


def test_a_playlist_gives_its_first_disc_and_every_disc(tmp_path):
    (tmp_path / "Game (Disc 1) [SLUS-20152].iso").write_bytes(bytes(4096))
    (tmp_path / "Game (Disc 2) [SLUS-20153].iso").write_bytes(bytes(4096))
    playlist = tmp_path / "Game.m3u"
    playlist.write_text("Game (Disc 1) [SLUS-20152].iso\nGame (Disc 2) [SLUS-20153].iso\nGame (Disc 3).iso\n")
    assert sigil.extract(playlist, platform="ps2").title_id == "SLUS-20152"
    discs = sigil.extract_discs(playlist, platform="ps2")
    assert [(d.title_id, d.platform) for d in discs] == [
        ("SLUS-20152", "ps2"), ("SLUS-20153", "ps2"), ("", "auto")]
    playlist.write_text("Game (Disc 3).iso\n")
    with pytest.raises(sigil.SigilIOError):
        sigil.extract_discs(playlist, platform="ps2")


def test_an_id_the_platform_cannot_read_is_refused():
    with pytest.raises(sigil.SigilNotFoundError):
        sigil.result_from_id("ps3", "SLUS-20152")
    with pytest.raises(sigil.SigilUnknownPlatformError):
        sigil.result_from_id("auto", "SLUS-20152")


def _n64_rom() -> bytes:
    rom = bytearray(0x1000)
    rom[0:4] = b"\x80\x37\x12\x40"
    rom[0x20:0x34] = b"1080 SNOWBOARDING   "
    rom[0x3B:0x3F] = b"NTEA"
    return bytes(rom)


def test_extract_reads_the_n64_fields_standalone_emulators_name_saves_by(tmp_path):
    rom = _n64_rom()
    path = tmp_path / "1080.z64"
    path.write_bytes(rom)
    n64_order = b"".join(rom[i:i + 4][::-1] for i in range(0, len(rom), 4))
    result = sigil.extract(path)
    assert result.title_id == "NTEA"
    assert result.n64_header == "1080 SNOWBOARDING"
    assert result.n64_md5 == hashlib.md5(rom).hexdigest().upper()
    assert result.n64_md5_n64 == hashlib.md5(n64_order).hexdigest().upper()
    assert result.n64_sha256 == hashlib.sha256(rom).hexdigest().upper()
    assert result.n64_gopher64_name == "1080 SNOWBOARDING"


def test_extract_reads_the_dreamcast_header_title_beside_a_shared_product_number(tmp_path):
    disc = bytearray(0x8000)
    disc[0:16] = b"SEGA SEGAKATANA "
    disc[0x10:0x20] = b"SEGA ENTERPRISES"
    disc[0x20:0x30] = b"6E63 GD-ROM2/2  "
    disc[0x40:0x4A] = b"T7005D  50"
    disc[0x80:0x100] = b"STREET FIGHTER ALPHA3".ljust(128)
    path = tmp_path / "game.cdi"
    path.write_bytes(bytes(disc))
    result = sigil.extract(path)
    assert result.title_id == "T7005D  50"
    assert result.header_title == "STREET FIGHTER ALPHA3"
    assert (result.disc_number, result.disc_count) == (2, 2)
    assert sigil.SigilResult.persisted("dreamcast", "T7005D  50", "T7005D  50", 0,
                                       header_title="PLASMA SWORD").header_title == "PLASMA SWORD"


def test_a_genesis_result_carries_the_header_ram_to_pizza_boy(tmp_path):
    rom = bytearray(0x400)
    rom[0x100:0x110] = b"SEGA GENESIS    "
    rom[0x1B0:0x1BC] = bytes.fromhex("5241F820002000010020 3FFF".replace(" ", ""))
    (tmp_path / "Game.md").write_bytes(bytes(rom))
    result = sigil.extract(tmp_path / "Game.md")
    assert (result.platform, result.genesis_ram_type, result.genesis_ram_start, result.genesis_ram_end) == (
        "genesis", 0xF820, 0x200001, 0x203FFF)
    game = sigil.SigilResult.persisted("genesis", "", "", 0, genesis_ram_type=0xF820, genesis_ram_start=0x200001,
                                       genesis_ram_end=0x203FFF)
    saves = tmp_path / "saves"
    saves.mkdir()
    (saves / "Game.sav").write_bytes(bytes([0x42]) * 0x2000)
    unit = sigil.collect(game, "pizzaboysc_standalone", "Game.md", saves)
    assert unit.data == bytes([0xFF, 0x42]) * 0x2000


def test_a_stored_n64_result_finds_the_standalone_saves(tmp_path):
    game = sigil.SigilResult.persisted("n64", "NTEA", "NTEA", 0, n64_header="1080 SNOWBOARDING",
                                       n64_md5="FA27089C425DBAB99F19245C5C997613",
                                       n64_md5_n64="10C93DD78B695CD32B6938534ED0EDD5")
    listing = ["1080 Snowboarding (JU) [!]-FA27089C.eep", "Other-12345678.eep",
               "Save/1080 SNOWBOARDING-10C93DD78B695CD32B6938534ED0EDD5/1080 SNOWBOARDING.eep"]
    mupen = sigil.locate_saves(game, "mupen64plus_standalone", "1080.z64", listing=listing)
    assert [m.path for m in mupen.members] == ["1080 Snowboarding (JU) [!]-FA27089C.eep"]
    pj64 = sigil.locate_saves(game, "project64", "1080.z64", listing=listing)
    assert [m.path for m in pj64.members] == [listing[2]]


def test_a_stored_n64_result_finds_and_names_gopher64_saves():
    sha = hashlib.sha256(_n64_rom()).hexdigest().upper()
    game = sigil.SigilResult.persisted("n64", "NTEA", "NTEA", 0, n64_sha256=sha,
                                       n64_gopher64_name="1080 SNOWBOARDING")
    listing = [f"saves/Renamed-{sha}.eep", "saves/Other-" + "0" * 64 + ".eep"]
    unit = sigil.locate_saves(game, "gopher64", "1080.z64", listing=listing)
    assert [m.path for m in unit.members] == [listing[0]]
    assert [m.path for m in unit.expected] == [
        f"saves/1080 SNOWBOARDING-{sha}.sra", f"saves/1080 SNOWBOARDING-{sha}.fla",
        f"saves/1080 SNOWBOARDING-{sha}.mpk",
    ]


def test_a_goodname_names_the_first_mupen64plus_save():
    game = sigil.SigilResult.persisted("n64", "NTEA", "NTEA", 0, n64_md5="FA27089C425DBAB99F19245C5C997613",
                                       n64_goodname="1080 Snowboarding (JU) [!]")
    unit = sigil.locate_saves(game, "mupen64plus_standalone", "1080.z64", listing=[])
    assert [m.path for m in unit.expected] == [
        "1080 Snowboarding (JU) [!]-FA27089C" + ext for ext in (".eep", ".sra", ".fla", ".mpk")]


def test_the_stored_name_picks_a_32_kib_n64_srams_byte_order(tmp_path):
    game = sigil.SigilResult.persisted("n64", "NTEA", "NTEA", 0)
    sram = bytes((i * 5 + 1) & 0xFF for i in range(0x8000))
    named = tmp_path / "named"
    named.mkdir()
    sigil.restore(sram, game, "mupen64plus_next", "1080.z64", named, overwrite_local=True,
                  unit_name="1080 [2026-12-16_10-00-00-123].sra")
    assert (named / "1080.srm").read_bytes()[0x20800:0x28800] == sram
    unnamed = tmp_path / "unnamed"
    unnamed.mkdir()
    sigil.restore(sram, game, "mupen64plus_next", "1080.z64", unnamed, overwrite_local=True)
    swapped = b"".join(sram[i:i + 4][::-1] for i in range(0, len(sram), 4))
    assert (unnamed / "1080.srm").read_bytes()[0x20800:0x28800] == swapped


def test_extract_ignores_the_file_name_when_fallback_is_off(tmp_path):
    rom = tmp_path / "Mario Kart 8 [000500001010EC00].wua"
    rom.write_bytes(bytes(4096))
    with pytest.raises(sigil.SigilError):
        sigil.extract(rom, platform="wiiu", filename_fallback=False)


def _ps1_card(saves):
    """A raw PS1 card: `saves` is a list of (directory name, block count), laid out in order."""
    card = bytearray(128 * 1024)
    card[0:2] = b"MC"
    for frame in range(1, 16):
        card[frame * 128] = 0xA0
        card[frame * 128 + 8 : frame * 128 + 10] = b"\xff\xff"
    block = 1
    for name, blocks in saves:
        for i in range(blocks):
            frame = (block + i) * 128
            state = 0x51 if i == 0 else (0x53 if i == blocks - 1 else 0x52)
            link = 0xFFFF if i == blocks - 1 else block + i  # next frame, zero-based
            card[frame : frame + 4] = struct.pack("<I", state)
            card[frame + 4 : frame + 8] = struct.pack("<I", blocks * 8192 if i == 0 else 0)
            card[frame + 8 : frame + 10] = struct.pack("<H", link)
            if i == 0:
                card[frame + 10 : frame + 10 + len(name)] = name.encode("ascii")
        block += blocks
    return bytes(card)


def test_list_card_reports_saves_owners_and_space(tmp_path):
    path = tmp_path / "card.mcr"
    path.write_bytes(_ps1_card([("BASLUSP01041CROSS", 2), ("OPTIONS0000", 1)]))
    listing = sigil.list_card(path)
    assert listing.format == "ps1-raw"
    assert listing.total_blocks == 15
    assert listing.free_slots == 12
    assert listing.corrupt_count == 0
    assert [(e.name, e.owner_id, e.blocks, e.first_block) for e in listing.entries] == [
        ("BASLUSP01041CROSS", "SLUS-01041", 2, 1),
        ("OPTIONS0000", "", 1, 3),
    ]


def _broken_cross_card():
    """Chrono Cross's 2-block save with its first block linking to a free one."""
    card = bytearray(_ps1_card([("BASLUSP01041CROSS", 2)]))
    card[128 + 8 : 128 + 10] = struct.pack("<H", 4)
    return bytes(card)


def test_list_card_names_a_corrupt_save(tmp_path):
    path = tmp_path / "card.mcr"
    path.write_bytes(_broken_cross_card())
    listing = sigil.list_card(path)
    assert listing.entries == ()
    assert listing.corrupt_count == 1
    assert [(e.name, e.owner_id, e.first_block) for e in listing.corrupt_entries] == [
        ("BASLUSP01041CROSS", "SLUS-01041", 1)
    ]


def test_list_card_rejects_a_file_that_is_not_a_card(tmp_path):
    path = tmp_path / "save.mcs"
    path.write_bytes(b"Q\0\0\0" + bytes(8316))
    with pytest.raises(sigil.SigilUnsupportedFormatError):
        sigil.list_card(path)


_CROSS = sigil.SigilResult.persisted("psx", "SLUS-01041", "SLUS-01041", 0)


def test_collect_gathers_only_the_games_saves(tmp_path):
    (tmp_path / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2), ("BASCUS-94426SLOTS", 1)]))
    result = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", tmp_path)
    assert result.artifact == "Chrono Cross.srm"
    assert result.shape == "single"
    assert result.changed
    assert result.data is not None
    unit = tmp_path / "unit.srm"
    unit.write_bytes(result.data)
    assert [e.name for e in sigil.list_card(unit).entries] == ["BASLUSP01041CROSS"]


def test_a_broken_save_of_the_game_is_damaged_naming_the_card(tmp_path):
    (tmp_path / "Chrono Cross.srm").write_bytes(_broken_cross_card())
    with pytest.raises(sigil.SigilDamagedError) as excinfo:
        sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", tmp_path, repair=True)
    assert excinfo.value.problem == "Chrono Cross.srm"


def test_repair_card_reports_a_ps1_save_unrecoverable(tmp_path):
    path = tmp_path / "card.mcr"
    path.write_bytes(_broken_cross_card())
    repair = sigil.repair_card(path)
    assert repair.format == "ps1-raw"
    assert repair.data is None
    assert [(e.name, e.owner_id, e.first_block, e.damage, e.repaired) for e in repair.entries] == [
        ("BASLUSP01041CROSS", "SLUS-01041", 1, "chain", False)
    ]


_MVC2_VMU = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/dc/files/mvc2-unwritten-fat-vmu/T1212N.A1.bin"


@pytest.mark.skipif(not _MVC2_VMU.exists(), reason="Dreamcast sample missing")
def test_repair_card_rebuilds_an_unwritten_vmu_chain_and_collect_then_reads_it(tmp_path):
    (tmp_path / "T1212N.A1.bin").write_bytes(_MVC2_VMU.read_bytes())
    mvc2 = sigil.SigilResult.persisted("dc", "T1212N", "T1212N", 0)
    options = {"reicast_per_content_vmus": "VMU A1"}
    with pytest.raises(sigil.SigilDamagedError):
        sigil.collect(mvc2, "flycast", "Marvel vs. Capcom 2 (USA).gdi", tmp_path, options=options)
    repair = sigil.repair_card(tmp_path / "T1212N.A1.bin")
    assert [(e.name, e.first_block, e.damage, e.repaired) for e in repair.entries] == [
        ("MVLVSCP2_SYS", 199, "chain-unwritten", True)
    ]
    assert repair.data is not None and len(repair.data) == 131072
    (tmp_path / "T1212N.A1.bin").write_bytes(repair.data)
    unit = sigil.collect(mvc2, "flycast", "Marvel vs. Capcom 2 (USA).gdi", tmp_path, options=options)
    assert unit.data is not None


_RAW_USA = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/ngc/files/card-raw-usa/memcard-image.raw"


@pytest.mark.skipif(not _RAW_USA.exists(), reason="GameCube card sample missing")
def test_two_dolphin_card_sizes_are_ambiguous_naming_both(tmp_path):
    gc = tmp_path / "User" / "GC"
    gc.mkdir(parents=True)
    for name in ("MemoryCardA.USA.raw", "MemoryCardA.USA.59.raw"):
        (gc / name).write_bytes(_RAW_USA.read_bytes())
    with pytest.raises(sigil.SigilAmbiguousError) as excinfo:
        sigil.collect(_FZERO, "dolphin", "F-Zero GX (USA).rvz", tmp_path, options={"SlotA": "1"})
    assert sorted(excinfo.value.problem.splitlines()) == [
        "User/GC/MemoryCardA.USA.59.raw",
        "User/GC/MemoryCardA.USA.raw",
    ]


_DC_DIR = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/dc/files"
_GUNDAM = sigil.SigilResult.persisted("dc", "T13301N", "T13301N", 0)


@pytest.mark.skipif(not (_DC_DIR / "gundam-0079-flycast").exists() or not (_DC_DIR / "vmoooo-vmu").exists(),
                    reason="Dreamcast samples missing")
def test_a_vmu_the_settings_keep_no_file_for_is_no_target(tmp_path):
    source, target = tmp_path / "source", tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "T13301N.A1.bin").write_bytes(next((_DC_DIR / "gundam-0079-flycast").glob("*.bin")).read_bytes())
    (source / "T13301N.B1.bin").write_bytes((_DC_DIR / "vmoooo-vmu" / "vmoooo.bin").read_bytes())
    all_vmus = {"reicast_per_content_vmus": "All VMUs"}
    unit = sigil.collect(_GUNDAM, "flycast", "Gundam.gdi", source, options=all_vmus)
    with pytest.raises(sigil.SigilNoTargetError) as excinfo:
        sigil.restore(unit.data, _GUNDAM, "flycast", "Gundam.gdi", target,
                      options={"reicast_per_content_vmus": "VMU A1"})
    assert excinfo.value.problem == "vmu_B1.bin"
    assert list(target.iterdir()) == []


def test_restore_writes_the_unit_and_refuses_over_unsynced_changes(tmp_path):
    source = tmp_path / "source"
    target = tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2)]))
    unit = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    assert unit.data is not None

    restored = sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target)
    assert restored.identity_hash == unit.identity_hash
    assert [e.name for e in sigil.list_card(target / "Chrono Cross.srm").entries] == ["BASLUSP01041CROSS"]

    (target / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041OTHER", 1)]))
    with pytest.raises(sigil.SigilConflictError):
        sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target)
    forced = sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target, overwrite_local=True)
    assert forced.identity_hash == unit.identity_hash
    assert not forced.hardcore_marker


@pytest.mark.skipif(not _CAN_DENY_WRITES, reason="write permission doesn't bind here")
def test_a_restore_that_cant_write_one_folder_changes_neither(tmp_path):
    game = sigil.result_from_id("psp", "ULUS10064")
    source, target = tmp_path / "source", tmp_path / "target"
    for root, text in ((source, b"new"), (target, b"old")):
        for folder in ("ULUS10064DATA00", "ULUS10064SETTINGS"):
            (root / "PSP/SAVEDATA" / folder).mkdir(parents=True)
            (root / "PSP/SAVEDATA" / folder / "DATA.BIN").write_bytes(text)
    unit = sigil.collect(game, "ppsspp", "game.iso", source)
    local = sigil.collect(game, "ppsspp", "game.iso", target)
    locked = target / "PSP/SAVEDATA/ULUS10064SETTINGS"
    locked.chmod(0o555)
    try:
        with pytest.raises(sigil.SigilIOError) as failed:
            sigil.restore(unit.data, game, "ppsspp", "game.iso", target, state=local.state)
    finally:
        locked.chmod(0o755)
    assert failed.value.problem == "PSP/SAVEDATA/ULUS10064SETTINGS/DATA.BIN"
    assert failed.value.state
    assert (target / "PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN").read_bytes() == b"old"
    assert not [p for p in target.rglob(".sigil-*")]
    restored = sigil.restore(unit.data, game, "ppsspp", "game.iso", target, state=failed.value.state)
    assert restored.identity_hash == unit.identity_hash


def test_a_unit_streams_through_a_file_from_collect_to_to_restore_from(tmp_path):
    source, target = tmp_path / "source", tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2)]))
    in_memory = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    unit_file = tmp_path / "unit.srm"
    unit_file.write_bytes(b"left over from before")

    streamed = sigil.collect_to(unit_file, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    hashed = sigil.collect_to(None, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)

    assert streamed.data is None and hashed.data is None
    assert unit_file.read_bytes() == in_memory.data
    assert streamed.unit_size == in_memory.unit_size == hashed.unit_size == len(in_memory.data)
    assert streamed.content_hash == hashed.content_hash == in_memory.content_hash
    restored = sigil.restore_from(unit_file, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target)
    assert restored.identity_hash == in_memory.identity_hash
    assert [e.name for e in sigil.list_card(target / "Chrono Cross.srm").entries] == ["BASLUSP01041CROSS"]

    with pytest.raises(sigil.SigilIOError):
        sigil.collect_to(tmp_path / "missing" / "unit.srm", _CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    with pytest.raises(sigil.SigilIOError):
        sigil.restore_from(tmp_path / "missing.srm", _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target)


@pytest.mark.skipif(not _CAN_DENY_WRITES, reason="POSIX permissions")
def test_a_collect_to_that_fails_deletes_its_file(tmp_path):
    source = tmp_path / "source"
    source.mkdir()
    card = source / "Chrono Cross.srm"
    card.write_bytes(_ps1_card([("BASLUSP01041CROSS", 2)]))
    card.chmod(0)
    unit_file = tmp_path / "unit.srm"
    try:
        with pytest.raises(sigil.SigilIOError):
            sigil.collect_to(unit_file, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    finally:
        card.chmod(0o644)
    assert not unit_file.exists()


@pytest.mark.skipif(not _CAN_DENY_WRITES, reason="POSIX permissions")
def test_a_write_that_fails_leaves_the_file_as_it_was(tmp_path):
    source, target = tmp_path / "source", tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2)]))
    unit = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    old = _ps1_card([("BASLUSP01041OTHER", 1)])
    (target / "Chrono Cross.srm").write_bytes(old)
    target.chmod(0o555)
    try:
        with pytest.raises(sigil.SigilIOError):
            sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target, overwrite_local=True)
    finally:
        target.chmod(0o755)
    assert (target / "Chrono Cross.srm").read_bytes() == old
    assert sorted(p.name for p in target.iterdir()) == ["Chrono Cross.srm"]


@pytest.mark.skipif(os.name == "nt", reason="POSIX permissions")
def test_restore_replaces_a_file_whole_and_keeps_its_permissions(tmp_path):
    source, target = tmp_path / "source", tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2)]))
    unit = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    card = target / "Chrono Cross.srm"
    card.write_bytes(_ps1_card([("BASLUSP01041OTHER", 1)]))
    card.chmod(0o640)
    sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target, overwrite_local=True)
    assert [e.name for e in sigil.list_card(card).entries] == ["BASLUSP01041CROSS"]
    assert card.stat().st_mode & 0o777 == 0o640
    assert sorted(p.name for p in target.iterdir()) == ["Chrono Cross.srm"]


def test_armsx1_shared_card_gives_and_takes_back_one_games_saves(tmp_path):
    source, target = tmp_path / "source", tmp_path / "target"
    for root in (source, target):
        (root / "psxlab" / "cards").mkdir(parents=True)
    (source / "psxlab/cards/card1.mcd").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2), ("BASCUS-94426SLOTS", 1)]))
    (target / "psxlab/cards/card1.mcd").write_bytes(_ps1_card([("BASCUS-94426SLOTS", 1)]))

    unit = sigil.collect(_CROSS, "armsx1", "Chrono Cross.cue", source)
    assert unit.data is not None
    sent = tmp_path / "unit.mcr"
    sent.write_bytes(unit.data)
    assert [e.name for e in sigil.list_card(sent).entries] == ["BASLUSP01041CROSS"]

    sigil.restore(unit.data, _CROSS, "armsx1", "Chrono Cross.cue", target)
    names = sorted(e.name for e in sigil.list_card(target / "psxlab/cards/card1.mcd").entries)
    assert names == ["BASCUS-94426SLOTS", "BASLUSP01041CROSS"]


def test_restore_leaves_out_and_reports_argosys_hardcore_marker(tmp_path):
    source, plain, target = tmp_path / "source", tmp_path / "plain", tmp_path / "target"
    for d in (source, plain, target):
        d.mkdir()
    (source / "Chrono Cross.srm").write_bytes(_ps1_card([("BASLUSP01041CROSS", 2)]))
    unit = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    assert unit.data is not None
    json = b'{"h":true,"v":1}'
    marked = unit.data + json + len(json).to_bytes(4, "little") + b"ARGOSY\x01\x00"
    sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", plain)
    restored = sigil.restore(marked, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", target)
    assert restored.hardcore_marker
    assert (target / "Chrono Cross.srm").read_bytes() == (plain / "Chrono Cross.srm").read_bytes()


_MC01 = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/ps2/files/mymc-mc01/mc01.ps2"
_REZ = sigil.SigilResult.persisted("ps2", "SCES-50501", "SCES-50501", 0)


@pytest.mark.skipif(not _MC01.exists(), reason="PS2 save samples missing")
def test_ps2_shared_card_round_trips_through_collect_and_restore(tmp_path):
    source = tmp_path / "source"
    target = tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "Mcd001.ps2").write_bytes(_MC01.read_bytes())
    unit = sigil.collect(_REZ, "pcsx2", "Rez.iso", source)
    assert unit.artifact == "Rez.ps2"
    assert unit.data is not None and len(unit.data) == 8650752
    card = tmp_path / "unit.ps2"
    card.write_bytes(unit.data)
    assert [e.name for e in sigil.list_card(card).entries] == ["BESCES-50501REZ"]

    restored = sigil.restore(unit.data, _REZ, "pcsx2", "Rez.iso", target)
    assert restored.identity_hash == unit.identity_hash
    assert [e.name for e in sigil.list_card(target / "Mcd001.ps2").entries] == ["BESCES-50501REZ"]


_MULTI_BRM = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/segacd/files/multi-titles-brm/Multiple titles.brm"
_LUNAR = sigil.SigilResult.persisted("segacd", "", "", 0)


@pytest.mark.skipif(not _MULTI_BRM.exists(), reason="Sega CD save samples missing")
def test_segacd_shared_volume_names_unclaimed_saves(tmp_path):
    (tmp_path / "scd_U.brm").write_bytes(_MULTI_BRM.read_bytes())
    held = sigil.collect(_LUNAR, "genesis_plus_gx", "Lunar (USA).cue", tmp_path)
    assert held.data is None
    assert "SFCD_DAT_09" in held.unowned

    claimed = sigil.collect(_LUNAR, "genesis_plus_gx", "Lunar (USA).cue", tmp_path, claimed=["SFCD_DAT_09"])
    assert claimed.artifact == "backup.ram"
    assert "SFCD_DAT_09" not in claimed.unowned
    assert claimed.data is not None
    unit = tmp_path / "unit.brm"
    unit.write_bytes(claimed.data)
    assert [e.name for e in sigil.list_card(unit).entries] == ["SFCD_DAT_09"]

    with pytest.raises(sigil.SigilExistsError) as refused:
        sigil.restore(claimed.data, _LUNAR, "genesis_plus_gx", "Lunar (USA).cue", tmp_path)
    assert refused.value.problem == "SFCD_DAT_09"
    assert held.unowned_changed == 0  # a volume no collect had seen


def _filled(card: bytes, fills: dict[int, int]) -> bytes:
    """`card` with each listed block's data set to one byte."""
    out = bytearray(card)
    for block, value in fills.items():
        out[block * 8192 : (block + 1) * 8192] = bytes([value]) * 8192
    return bytes(out)


def test_a_server_merges_a_unit_into_a_card_it_was_sent(tmp_path):
    """RomM's download for a client without sigil, on a card platform: the client sends its card,
    the server restores the unit into it with no state and returns the card. The game's save is
    replaced and the other game's stays, since PS1 saves carry their game's id."""
    source = tmp_path / "source"
    server = tmp_path / "server"
    source.mkdir()
    server.mkdir()
    (source / "Chrono Cross.srm").write_bytes(_filled(_ps1_card([("BASLUSP01041CROSS", 2)]), {1: 0x11, 2: 0x11}))
    unit = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", source)
    assert unit.data is not None

    sent = _filled(_ps1_card([("BASLUSP01041CROSS", 2), ("BASLUS-00067OTHER", 1)]), {1: 0x22, 2: 0x22, 3: 0x33})
    (server / "Chrono Cross.srm").write_bytes(sent)
    sigil.restore(unit.data, _CROSS, "pcsx_rearmed", "Chrono Cross.cue", server, overwrite_local=True)
    merged = server / "Chrono Cross.srm"
    entries = {e.name: e for e in sigil.list_card(merged).entries}
    assert set(entries) == {"BASLUSP01041CROSS", "BASLUS-00067OTHER"}
    back = sigil.collect(_CROSS, "pcsx_rearmed", "Chrono Cross.cue", server)
    assert back.identity_hash == unit.identity_hash
    card = merged.read_bytes()
    other = entries["BASLUS-00067OTHER"]
    assert card[other.first_block * 8192 : (other.first_block + 1) * 8192] == bytes([0x33]) * 8192


@pytest.mark.skipif(not _MULTI_BRM.exists(), reason="Sega CD save samples missing")
def test_a_server_merges_a_unit_into_a_shared_volume_it_was_sent(tmp_path):
    """RomM's download for a client without sigil: the client sends its shared volume, and the
    server's restore with no state refuses, naming the save the unit's save would collide with. The
    server restores again claiming it, and returns the volume. The game's save is replaced and every
    other save stays."""
    source = tmp_path / "source"
    server = tmp_path / "server"
    source.mkdir()
    server.mkdir()
    (source / "scd_U.brm").write_bytes(_MULTI_BRM.read_bytes())
    unit = sigil.collect(_LUNAR, "genesis_plus_gx", "Lunar (USA).cue", source, claimed=["SFCD_DAT_09"])
    assert unit.data is not None

    sent = _MULTI_BRM.read_bytes()
    (server / "scd_U.brm").write_bytes(sent)
    with pytest.raises(sigil.SigilExistsError) as refused:
        sigil.restore(unit.data, _LUNAR, "genesis_plus_gx", "Lunar (USA).cue", server, overwrite_local=True)
    assert refused.value.problem == "SFCD_DAT_09"
    sigil.restore(unit.data, _LUNAR, "genesis_plus_gx", "Lunar (USA).cue", server,
                  claimed=refused.value.problem.split("\n"), overwrite_local=True)
    merged = tmp_path / "merged.brm"
    merged.write_bytes((server / "scd_U.brm").read_bytes())
    original = tmp_path / "original.brm"
    original.write_bytes(sent)
    assert sorted(e.name for e in sigil.list_card(merged).entries) == \
        sorted(e.name for e in sigil.list_card(original).entries)


@pytest.mark.skipif(not _MULTI_BRM.exists(), reason="Sega CD save samples missing")
def test_unowned_changed_counts_saves_new_since_the_last_collect(tmp_path):
    source = tmp_path / "source"
    target = tmp_path / "target"
    source.mkdir()
    target.mkdir()
    (source / "scd_U.brm").write_bytes(_MULTI_BRM.read_bytes())
    claimed = sigil.collect(_LUNAR, "genesis_plus_gx", "Lunar (USA).cue", source, claimed=["SFCD_DAT_09"])
    assert claimed.data is not None
    alone = sigil.restore(claimed.data, _LUNAR, "genesis_plus_gx", "Lunar (USA).cue", target)
    seen = sigil.collect(_LUNAR, "genesis_plus_gx", "Lunar (USA).cue", target, state=alone.state)
    assert seen.unowned == ()
    (target / "scd_U.brm").write_bytes(_MULTI_BRM.read_bytes())
    later = sigil.collect(_LUNAR, "genesis_plus_gx", "Lunar (USA).cue", target, state=seen.state)
    assert len(later.unowned) > 0
    assert later.unowned_changed == len(later.unowned)


_HYPER_DUEL = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/saturn/files/hyper-duel-bkr/Hyper Duel (Japan).bkr"


@pytest.mark.skipif(not _HYPER_DUEL.exists(), reason="Saturn save samples missing")
def test_a_save_name_with_raw_bytes_can_be_claimed(tmp_path):
    volume = bytearray(_HYPER_DUEL.read_bytes())
    at = volume.find(b"HYPERDUEL_0")
    assert at > 0
    volume[at + 9] = 0xB1
    (tmp_path / "mednafen_saturn_libretro_shared.bkr").write_bytes(bytes(volume))
    game = sigil.SigilResult.persisted("saturn", "", "", 0)
    shared = {"beetle_saturn_save_method": "mednafen", "beetle_saturn_shared_int": "enabled"}

    held = sigil.collect(game, "mednafen_saturn", "Hyper Duel (Japan).cue", tmp_path, options=shared)
    assert len(held.unowned) == 1
    claimed = sigil.collect(game, "mednafen_saturn", "Hyper Duel (Japan).cue", tmp_path, options=shared,
                            claimed=held.unowned)
    assert claimed.data is not None
    assert claimed.unowned == ()
    unit = tmp_path / "unit.bkr"
    unit.write_bytes(claimed.data)
    assert tuple(e.name for e in sigil.list_card(unit).entries) == held.unowned


@pytest.mark.skipif(not _HYPER_DUEL.exists(), reason="Saturn save samples missing")
def test_a_save_under_another_mode_is_reported_with_the_options_that_take_it(tmp_path):
    (tmp_path / "Hyper Duel (Japan).bkr").write_bytes(_HYPER_DUEL.read_bytes())
    game = sigil.SigilResult.persisted("saturn", "", "", 0)

    modern = sigil.collect(game, "mednafen_saturn", "Hyper Duel (Japan).cue", tmp_path)
    assert modern.data is None
    assert modern.alternates == (
        sigil.SigilSaveAlternate("Hyper Duel (Japan).bkr", False, {"beetle_saturn_save_method": "mednafen"}),
    )
    located = sigil.locate_saves(game, "mednafen_saturn", "Hyper Duel (Japan).cue", save_root=tmp_path)
    assert located.alternates == modern.alternates

    legacy = sigil.collect(game, "mednafen_saturn", "Hyper Duel (Japan).cue", tmp_path,
                           options=dict(modern.alternates[0].options))
    assert legacy.data is not None
    assert legacy.alternates == ()


_FZERO_DIR = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/ngc/files/fzero-gx-dolphin-gci-set"
_FZERO = sigil.SigilResult.persisted("gamecube", "47465A45", "GFZE", 0)


@pytest.mark.skipif(not _FZERO_DIR.exists(), reason="GameCube save samples missing")
def test_gamecube_folder_restore_removes_saves_the_unit_lacks(tmp_path):
    card_a = tmp_path / "User" / "GC" / "USA" / "Card A"
    card_a.mkdir(parents=True)
    for gci in _FZERO_DIR.glob("*.gci"):
        if gci.name != "8P-GFZE-fzc.dat.gci":
            (card_a / gci.name).write_bytes(gci.read_bytes())
    smaller = sigil.collect(_FZERO, "dolphin", "F-Zero GX (USA).rvz", tmp_path)
    assert smaller.shape == "multi"

    (card_a / "8P-GFZE-fzc.dat.gci").write_bytes((_FZERO_DIR / "8P-GFZE-fzc.dat.gci").read_bytes())
    sigil.restore(smaller.data, _FZERO, "dolphin", "F-Zero GX (USA).rvz", tmp_path, overwrite_local=True)
    assert not (card_a / "8P-GFZE-fzc.dat.gci").exists()
    assert not (card_a / "8P-GFZE-f_zero.dat0.gci").exists()
    assert len(list(card_a.glob("*.gci"))) == 4


_ACE_DIR = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/ps2/files/ace-combat-04-aethersx2/BASLUS-20152AC04"
_ACE = sigil.SigilResult.persisted("ps2", "SLUS-20152", "SLUS-20152", 0)


@pytest.mark.skipif(not _ACE_DIR.exists(), reason="PS2 save samples missing")
def test_pcsx2_folder_card_syncs_through_the_default_listing(tmp_path):
    source = tmp_path / "source" / "memcards" / "Mcd001.ps2" / "BASLUS-20152AC04"
    source.mkdir(parents=True)
    for f in _ACE_DIR.iterdir():
        (source / f.name).write_bytes(f.read_bytes())
    unit = sigil.collect(_ACE, "pcsx2_standalone", "Ace Combat 04 (USA).iso", tmp_path / "source")
    assert unit.artifact == "Ace Combat 04 (USA).ps2"
    assert unit.data is not None

    card = tmp_path / "target" / "memcards" / "Mcd001.ps2"
    card.mkdir(parents=True)
    (card / "_pcsx2_superblock").write_bytes(b"")
    restored = sigil.restore(unit.data, _ACE, "pcsx2_standalone", "Ace Combat 04 (USA).iso", tmp_path / "target")
    assert (card / "_pcsx2_superblock").stat().st_size == 0x2000
    assert (card / "BASLUS-20152AC04" / "_pcsx2_index").exists()
    back = sigil.collect(_ACE, "pcsx2_standalone", "Ace Combat 04 (USA).iso", tmp_path / "target", state=restored.state)
    assert back.identity_hash == unit.identity_hash
    assert not back.changed

    meta = card / "BASLUS-20152AC04" / "_pcsx2_meta"
    meta.mkdir()
    (meta / "icon.sys").write_bytes(b"\0" * 512)
    listed = sigil.list_save_root(tmp_path / "target", "pcsx2_standalone")
    assert "memcards/Mcd001.ps2/BASLUS-20152AC04/_pcsx2_meta/icon.sys" in listed


@pytest.mark.skipif(not _ACE_DIR.exists(), reason="PS2 save samples missing")
def test_pcsx2_folder_restore_removes_a_dropped_folder_and_its_directory(tmp_path):
    source = tmp_path / "source" / "memcards" / "Mcd001.ps2" / "BASLUS-20152AC04"
    source.mkdir(parents=True)
    for f in _ACE_DIR.iterdir():
        (source / f.name).write_bytes(f.read_bytes())
    unit = sigil.collect(_ACE, "pcsx2_standalone", "Ace Combat 04 (USA).iso", tmp_path / "source")

    card = tmp_path / "target" / "memcards" / "Mcd001.ps2"
    dropped = card / "BASLUS-20152XX"
    dropped.mkdir(parents=True)
    for f in _ACE_DIR.iterdir():
        (dropped / f.name).write_bytes(f.read_bytes())
    (card / "_pcsx2_superblock").write_bytes(b"")
    sigil.restore(unit.data, _ACE, "pcsx2_standalone", "Ace Combat 04 (USA).iso", tmp_path / "target",
                  overwrite_local=True, repair=True)
    assert (card / "BASLUS-20152AC04" / "_pcsx2_index").exists()
    assert not dropped.exists()


def test_companion_saves_travel_in_the_games_unit(tmp_path):
    sequel = sigil.SigilResult.persisted("psx", "SLUS-01334", "SLUS-01334", 0)
    src = tmp_path / "src"
    src.mkdir()
    (src / "Sequel.srm").write_bytes(_ps1_card([("BASLUS-00453LEGENDS", 1), ("BASLUS-01334LEGENDS2", 1),
                                                 ("BASLUS-00067OTHER", 1)]))
    second = sigil.collect(sequel, "pcsx_rearmed", "Sequel.cue", src)
    assert {(o.id, o.saves) for o in second.other_ids} == {("SLUS-00453", 1), ("SLUS-00067", 1)}
    companion = sigil.SigilCompanion(game_ids=("SLUS-00453",))
    carrying = sigil.collect(sequel, "pcsx_rearmed", "Sequel.cue", src, companions=[companion])
    assert carrying.identity_hash == second.identity_hash
    assert [(o.id, o.saves) for o in carrying.other_ids] == [("SLUS-00067", 1)]

    target = tmp_path / "target"
    target.mkdir()
    restored = sigil.restore(carrying.data, sequel, "pcsx_rearmed", "Sequel.cue", target)
    assert restored.artifact == "" and restored.content_hash == carrying.content_hash
    names = sorted(e.name for e in sigil.list_card(target / "Sequel.srm").entries)
    assert names == ["BASLUS-00453LEGENDS", "BASLUS-01334LEGENDS2"]

    back = sigil.collect(sequel, "pcsx_rearmed", "Sequel.cue", target, state=restored.state)
    assert back.identity_hash == second.identity_hash
    assert not back.changed

    full = tmp_path / "full"
    full.mkdir()
    (full / "Sequel.srm").write_bytes(_ps1_card([("BASLUS-99999OTHER", 15)]))
    with pytest.raises(sigil.SigilNoSpaceError) as excinfo:
        sigil.restore(second.data, sequel, "pcsx_rearmed", "Sequel.cue", full, overwrite_local=True)
    assert excinfo.value.problem == "BASLUS-01334LEGENDS2"
    assert excinfo.value.blocks_short == 1


def _write_xex_fixture(path):
    # Minimal XEX2: one optional header (exec info) pointing at 0x100,
    # title ID bytes at 0x10C. Mirrors tests/unit_xex.c.
    buf = bytearray(1024)
    buf[0:4] = b"XEX2"
    buf[0x14:0x18] = struct.pack(">I", 1)
    buf[0x18:0x1C] = struct.pack(">I", 0x00040006)
    buf[0x1C:0x20] = struct.pack(">I", 0x100)
    buf[0x10C:0x110] = bytes([0x41, 0x4D, 0x07, 0xD1])
    path.write_bytes(bytes(buf))


def test_xex_extraction(tmp_path):
    xex = tmp_path / "default.xex"
    _write_xex_fixture(xex)

    result = sigil.extract(xex, platform="xbox360")
    assert result.title_id == "414D07D1"
    assert result.platform == "xbox360"
    assert result.source == "binary"
    assert result.experimental is True


def _romm_zip_hash(entries):
    lines = "\n".join(
        f"{name}:{hashlib.md5(data).hexdigest()}" for name, data in sorted(entries.items())
    )
    return hashlib.md5(lines.encode("utf-8")).hexdigest()


def test_content_stem_uses_the_archive_member():
    assert sigil.content_stem("roms/Game (USA).zip#Game (USA).gbc") == "Game (USA)"
    assert sigil.content_stem("roms/Game (USA).gbc") == "Game (USA)"


def _red_ram() -> bytearray:
    ram = bytearray((i * 31 + i // 97) & 0xFF for i in range(0x8000))
    ram[0x3523] = ~sum(ram[0x2598:0x3523]) & 0xFF
    return ram


def test_unit_identity_leaves_out_a_known_games_scratch():
    ram = _red_ram()
    saved = sigil.unit_identity("gb", sigil.FEATURE_GB_SCRATCH_GEN1, bytes(ram))
    ram[0x0100] ^= 0x5A

    assert sigil.unit_identity("gb", sigil.FEATURE_GB_SCRATCH_GEN1, bytes(ram)) == saved
    assert sigil.unit_identity("gb", 0, bytes(ram)) == hashlib.md5(ram).hexdigest()


def test_unit_identity_refuses_a_platform_it_has_no_rule_for():
    with pytest.raises(sigil.SigilUnsupportedFormatError):
        sigil.unit_identity("nes", 0, b"save")


def test_layout_subdirs_names_the_core_folders():
    assert sigil.layout_subdirs("fbneo") == ["fbneo"]
    assert sigil.layout_subdirs("gambatte") == []


def test_layouts_report_options_and_region():
    rows = sigil.layouts("segacd")
    assert rows[0].id == "libretro"
    assert all(r.platform in ("segacd", "") for r in rows)
    gpgx = next(r for r in rows if r.id == "genesis_plus_gx")
    assert gpgx.region_option == "genesis_plus_gx_region_detect"
    region = next(o for o in gpgx.options if o.key == gpgx.region_option)
    assert region.default == "auto" and "pal" in region.values
    ryujinx = next(r for r in sigil.layouts() if r.id == "ryujinx")
    assert ryujinx.platform == "switch" and ryujinx.profiles and ryujinx.needs_existing


GB = sigil.SigilResult.persisted("gb", "", "", 0)
GB_RTC = sigil.SigilResult.persisted("gbc", "", "", sigil.FEATURE_RTC)


@pytest.mark.skipif(os.name == "nt", reason="Windows file names are UTF-16, so none holds a byte outside UTF-8")
def test_names_that_are_not_utf8_pass_through_unchanged():
    # os.scandir hands a name holding byte 0xFF back with a surrogate in its place.
    odd = "G\udcff"
    located = sigil.locate_saves(GB, "gambatte", f"{odd}.gb", listing=["stray\udcfe.bin", f"{odd}.srm"])
    assert [m.path for m in located.members] == [f"{odd}.srm"]
    assert located.key == odd
    assert located.artifact == f"{odd}.srm"
    assert os.fsencode(located.members[0].path) == b"G\xff.srm"
    assert sigil.content_stem(f"roms/{odd}.gb") == odd


def test_persisted_result_carries_what_locate_needs():
    stored = sigil.SigilResult.persisted("psp", title_id="ULUS10064", save_id="ULUS10064", features=0)
    assert (stored.platform, stored.title_id, stored.save_id) == ("psp", "ULUS10064", "ULUS10064")
    assert stored.has_rtc is False
    assert GB_RTC.has_rtc is True


def test_raw_serial_names_pcsx_serial_cards():
    mgs = sigil.SigilResult.persisted("psx", "SLUS-00594", "SLUS-00594", 0, raw_serial="slus_005.94")
    located = sigil.locate_saves(mgs, "pcsx_rearmed", "Metal Gear Solid (USA) (Disc 1).cue",
                                 listing=["slus-00594_1.mcd", "SLUS-00594_1.mcd"],
                                 options={"pcsx_rearmed_memcard1": "serial"})
    assert [m.path for m in located.members] == ["slus-00594_1.mcd"]


def test_locate_reads_no_files_and_hash_fills_the_hashes(tmp_path):
    srm = b"\x01\x02\x03" * 64
    (tmp_path / "game.srm").write_bytes(srm)

    located = sigil.locate_saves(GB, "gambatte", "game.gbc", save_root=tmp_path)
    assert located.shape == "single"
    assert located.key == "game"
    assert located.artifact == "game.srm"
    assert [m.path for m in located.members] == ["game.srm"]
    assert located.expected == ()
    assert (located.content_hash, located.identity_hash) == ("", "")

    hashed = sigil.hash_saves(located, tmp_path)
    assert hashed.content_hash == hashlib.md5(srm).hexdigest()
    assert hashed.identity_hash == hashed.content_hash
    assert hashed.members == located.members


def test_rtc_cart_bundles_the_clock_and_keeps_identity_over_the_save(tmp_path):
    srm = b"s" * 32768
    rtc = b"\x07" * 48
    (tmp_path / "game.srm").write_bytes(srm)
    (tmp_path / "game.rtc").write_bytes(rtc)

    saves = sigil.hash_saves(sigil.locate_saves(GB_RTC, "gambatte", "game.gbc", save_root=tmp_path), tmp_path)

    assert saves.shape == "multi"
    assert saves.artifact == "game.srm.zip"
    assert {m.entry: m.role for m in saves.members} == {"game.srm": "primary", "game.rtc": "rtc"}
    assert saves.content_hash == _romm_zip_hash({"game.srm": srm, "game.rtc": rtc})
    assert saves.identity_hash == hashlib.md5(srm).hexdigest()


def test_a_clock_tick_changes_content_but_not_identity(tmp_path):
    srm = b"s" * 512
    (tmp_path / "game.srm").write_bytes(srm)
    (tmp_path / "game.rtc").write_bytes(b"\x01" * 48)
    before = sigil.hash_saves(sigil.locate_saves(GB_RTC, "gambatte", "game.gbc", save_root=tmp_path), tmp_path)

    (tmp_path / "game.rtc").write_bytes(b"\x02" * 48)
    after = sigil.hash_saves(sigil.locate_saves(GB_RTC, "gambatte", "game.gbc", save_root=tmp_path), tmp_path)

    assert before.content_hash != after.content_hash
    assert before.identity_hash == after.identity_hash


NDS = sigil.SigilResult.persisted("nds", "", "", 0)


def test_a_ds_save_crosses_between_melonds_and_desmumes_dsv(tmp_path):
    melon, desmume, back = tmp_path / "melon", tmp_path / "desmume", tmp_path / "back"
    for folder in (melon, desmume, back):
        folder.mkdir()
    save = bytes(range(256)) * 32
    (melon / "Game.sav").write_bytes(save)

    unit = sigil.collect(NDS, "melonds", "Game.nds", melon)
    assert (unit.data, unit.artifact, unit.shape) == (save, "Game.srm", "single")

    sigil.restore(unit.data, NDS, "desmume", "Game.nds", desmume)
    dsv = (desmume / "Game.dsv").read_bytes()
    assert dsv[:8192] == save and dsv.endswith(b"|-DESMUME SAVE-|") and len(dsv) == 8192 + 122
    assert struct.unpack("<6I", dsv[8192 + 82 : 8192 + 106]) == (8192, 8192, 2, 2, 8192, 0)

    again = sigil.collect(NDS, "desmume", "Game.nds", desmume)
    assert again.identity_hash == unit.identity_hash
    sigil.restore(again.data, NDS, "melonds", "Game.nds", back)
    assert (back / "Game.sav").read_bytes() == save


MEGA_DRIVE = sigil.SigilResult.persisted("genesis", "", "", 0)
GAME_GEAR = sigil.SigilResult.persisted("gamegear", "", "", 0)


def test_a_mega_drive_save_crosses_between_genesis_plus_gx_and_picodrive(tmp_path):
    gpgx, pico, back = tmp_path / "gpgx", tmp_path / "pico", tmp_path / "back"
    for folder in (gpgx, pico, back):
        folder.mkdir()
    window = bytearray(b"\xff" * 0x4000)
    window[1:0x400:2] = bytes(i % 255 + 1 for i in range(0x200))
    save = bytes(window).rstrip(b"\xff")
    (gpgx / "Game.srm").write_bytes(save)
    (pico / "Game.srm").write_bytes(b"\x00" * 0x4000)

    unit = sigil.collect(MEGA_DRIVE, "genesis_plus_gx", "Game.md", gpgx)
    assert (unit.data, unit.artifact, unit.shape) == (save, "Game.srm", "single")

    sigil.restore(unit.data, MEGA_DRIVE, "picodrive", "Game.md", pico, overwrite_local=True)
    assert (pico / "Game.srm").read_bytes() == bytes(window)

    again = sigil.collect(MEGA_DRIVE, "picodrive", "Game.md", pico)
    assert again.identity_hash == unit.identity_hash
    sigil.restore(again.data, MEGA_DRIVE, "genesis_plus_gx", "Game.md", back)
    assert (back / "Game.srm").read_bytes() == save


def test_a_game_gear_save_restores_for_picodrive_at_its_32_kib(tmp_path):
    save = b"\x00" * 0x2000 + b"\x01"
    unit = sigil.restore(save, GAME_GEAR, "picodrive", "Game.gg", tmp_path)
    assert (tmp_path / "Game.srm").read_bytes() == save + b"\xff" * (0x8000 - len(save))
    assert (unit.artifact, unit.shape) == ("", "single")


CDI = sigil.SigilResult.persisted("cdi", "", "", 0)
SAME_CDI_NVRAM = "same_cdi/nvram/Game/cdimono1/mk48t08"


def test_a_cdi_save_crosses_between_opencdi_and_same_cdi(tmp_path):
    opencdi, same, back = tmp_path / "opencdi", tmp_path / "same", tmp_path / "back"
    for folder in (opencdi, same, back):
        folder.mkdir()
    nvram = bytes(range(256)) * 32
    (opencdi / "Game.srm").write_bytes(nvram)

    unit = sigil.collect(CDI, "opencdi", "Game.chd", opencdi)
    assert (unit.data, unit.artifact, unit.shape) == (nvram, "Game.srm", "single")

    sigil.restore(unit.data, CDI, "same_cdi", "Game.chd", same)
    assert (same / SAME_CDI_NVRAM).read_bytes() == nvram

    again = sigil.collect(CDI, "same_cdi", "Game.chd", same)
    assert again.identity_hash == unit.identity_hash
    sigil.restore(again.data, CDI, "opencdi", "Game.chd", back)
    assert (back / "Game.srm").read_bytes() == nvram


def test_a_cdi_clock_tick_changes_content_but_not_identity(tmp_path):
    nvram = bytearray(range(256)) * 32
    (tmp_path / "Game.srm").write_bytes(nvram)
    before = sigil.collect(CDI, "opencdi", "Game.chd", tmp_path)
    nvram[0x1FF9] ^= 0x01
    (tmp_path / "Game.srm").write_bytes(nvram)
    after = sigil.collect(CDI, "opencdi", "Game.chd", tmp_path)

    assert before.content_hash != after.content_hash
    assert before.identity_hash == after.identity_hash


def test_missing_rtc_is_expected_only_when_the_cart_has_a_clock():
    plain = sigil.locate_saves(GB, "gambatte", "game.gbc", listing=["game.srm"])
    clocked = sigil.locate_saves(GB_RTC, "gambatte", "game.gbc", listing=["game.srm"])

    assert plain.expected == ()
    assert [m.path for m in clocked.expected] == ["game.rtc"]


def _gba_rom(*ids: bytes) -> bytes:
    rom = bytearray(0x40000)
    rom[0xA0:0xB2] = b"POKEMON EMERBPEE01"
    rom[0xB2] = 0x96
    rom[0xBD] = (-sum(rom[0xA0:0xBD]) - 0x19) & 0xFF
    at = 0x1000
    for library_id in ids:
        rom[at:at + len(library_id)] = library_id
        at += len(library_id) + 1
    return bytes(rom)


def test_extract_reads_a_gba_carts_save_chip_and_clock(tmp_path):
    rom = tmp_path / "Pokemon - Emerald Version (USA, Europe).gba"
    rom.write_bytes(_gba_rom(b"FLASH1M_V103", b"SIIRTC_V001"))

    result = sigil.extract(rom)

    assert result.platform == "gba"
    assert result.features == sigil.FEATURE_GBA_FLASH1M | sigil.FEATURE_RTC
    assert result.title_id == ""


def test_a_gba_clock_cart_expects_no_rtc_file():
    emerald = sigil.SigilResult.persisted("gba", "", "", sigil.FEATURE_GBA_FLASH1M | sigil.FEATURE_RTC)
    located = sigil.locate_saves(emerald, "mgba", "game.gba", listing=["game.srm"])

    assert [m.path for m in located.members] == ["game.srm"]
    assert located.expected == ()


def test_a_gba_eeprom_save_crosses_between_gpsp_vba_next_and_mgba(tmp_path):
    game = sigil.SigilResult.persisted("gba", "", "", sigil.FEATURE_GBA_EEPROM)
    gpsp, vba_next, mgba = tmp_path / "gpsp", tmp_path / "vba_next", tmp_path / "mgba"
    for folder in (gpsp, vba_next, mgba):
        folder.mkdir()
    eeprom = bytes(range(256)) * 2
    (gpsp / "Game.srm").write_bytes(eeprom + b"\xff" * (0x20000 - 512))

    unit = sigil.collect(game, "gpsp", "Game.gba", gpsp)
    assert (unit.data, unit.artifact, unit.shape) == (eeprom, "Game.srm", "single")

    sigil.restore(unit.data, game, "vba_next", "Game.gba", vba_next)
    file = (vba_next / "Game.srm").read_bytes()
    assert len(file) == 0x22000 and file[0x20000:0x20200] == eeprom
    assert file[:0x20000] == b"\xff" * 0x20000 and file[0x20200:] == b"\xff" * (0x2000 - 512)

    again = sigil.collect(game, "vba_next", "Game.gba", vba_next)
    assert again.identity_hash == unit.identity_hash
    sigil.restore(again.data, game, "mgba", "Game.gba", mgba)
    assert (mgba / "Game.srm").read_bytes() == eeprom


def test_hash_of_a_missing_member_is_an_io_error(tmp_path):
    located = sigil.locate_saves(GB, "gambatte", "game.gbc", listing=["game.srm"])
    with pytest.raises(sigil.SigilIOError):
        sigil.hash_saves(located, tmp_path)


def test_option_gated_sidecar_and_shared_files():
    listing = ["game.srm", "game.brm", "scd_U.brm"]
    segacd = sigil.SigilResult.persisted("segacd", "", "", 0)
    scd = sigil.SigilResult.persisted("scd", "", "", 0)

    default = sigil.locate_saves(segacd, "genesis_plus_gx", "game.chd", listing=listing)
    per_game = sigil.locate_saves(
        scd, "genesis_plus_gx", "game.chd", listing=listing,
        options={"genesis_plus_gx_system_bram": "per game"},
    )

    assert [m.path for m in default.members] == []
    assert default.unkeyed == ("scd_U.brm",)
    assert [m.path for m in per_game.members] == ["game.brm"]
    assert per_game.unkeyed == ()


def test_a_layout_lists_and_hashes_its_file_in_a_subfolder(tmp_path):
    folder = tmp_path / "same_cdi" / "nvram" / "Hotel Mario" / "cdimono1"
    folder.mkdir(parents=True)
    (folder / "mk48t08").write_bytes(b"nvram")
    cdi = sigil.SigilResult.persisted("cdi", "", "", 0)

    saves = sigil.hash_saves(sigil.locate_saves(cdi, "same_cdi", "Hotel Mario.chd", save_root=tmp_path), tmp_path)

    assert saves.shape == "single"
    assert [m.path for m in saves.members] == ["same_cdi/nvram/Hotel Mario/cdimono1/mk48t08"]
    assert saves.content_hash == hashlib.md5(b"nvram").hexdigest()


_SWITCH_DIR = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/switch/files"
_BOTW = sigil.SigilResult.persisted("switch", "01007EF00011E000", "01007EF00011E000", 0)
_EDEN_USER = "125D2DBAEBDEB11000296E1E1ECBF401"
_CITRON_USER = "735DA01FA7EAE565C8FAA61E710195E5"
_AVATORS = "nand/system/save/8000000000000010/su/avators"
_SAVES = "nand/user/save/0000000000000000"


def _emulator(base: Path, profiles: str, botw_user: str | None) -> None:
    """An emulator folder: the fixture's profile list, and Breath of the Wild under `botw_user`."""
    (base / _AVATORS).mkdir(parents=True)
    (base / _AVATORS / "profiles.dat").write_bytes((_SWITCH_DIR / profiles / "profiles.dat").read_bytes())
    if botw_user:
        source = _SWITCH_DIR / "botw-eden"
        for path in source.rglob("*"):
            if path.is_file():
                target = base / _SAVES / botw_user / path.relative_to(source)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(path.read_bytes())


@pytest.mark.skipif(not (_SWITCH_DIR / "eden-profile").exists(), reason="Switch profile samples missing")
def test_a_root_at_any_depth_collects_the_same_save_without_the_profile(tmp_path):
    files = tmp_path / "Android/data/dev.eden.eden_emulator/files"
    _emulator(files, "eden-profile", _EDEN_USER)

    at_base = sigil.collect(_BOTW, "eden", "botw.nsp", files)
    above = sigil.collect(_BOTW, "eden", "botw.nsp", tmp_path)
    inside = sigil.collect(_BOTW, "eden", "botw.nsp", files / _SAVES / _EDEN_USER)

    assert at_base.profile == above.profile == inside.profile == _EDEN_USER
    assert at_base.profiles == (sigil.SigilProfile(_EDEN_USER, "Eden"),)
    assert at_base.identity_hash == above.identity_hash == inside.identity_hash
    assert at_base.artifact == "01007EF00011E000.zip"
    assert sigil.save_base("eden", files / _SAVES / _EDEN_USER) == (str(files), _EDEN_USER)

    located = sigil.locate_saves(_BOTW, "eden", "botw.nsp", save_root=tmp_path)
    assert located.shape == "folder"
    assert {m.area for m in located.members} == {"account"}
    assert all(m.entry.startswith("01007EF00011E000/") for m in located.members)
    assert located.content_hash == at_base.content_hash


@pytest.mark.skipif(not (_SWITCH_DIR / "citron-profile").exists(), reason="Switch profile samples missing")
def test_restore_puts_the_save_under_the_targets_profile(tmp_path):
    eden, citron = tmp_path / "eden", tmp_path / "citron"
    _emulator(eden, "eden-profile", _EDEN_USER)
    _emulator(citron, "citron-profile", None)
    unit = sigil.collect(_BOTW, "eden", "botw.nsp", eden)

    written = sigil.restore(unit.data, _BOTW, "citron", "botw.nsp", citron)

    assert written.profile == _CITRON_USER
    option = Path(_SAVES) / "01007EF00011E000/option.sav"
    assert (citron / _SAVES / _CITRON_USER / "01007EF00011E000/option.sav").read_bytes() == (
        eden / _SAVES / _EDEN_USER / "01007EF00011E000/option.sav"
    ).read_bytes()
    assert not (citron / option).exists()


@pytest.mark.skipif(not (_SWITCH_DIR / "citron-profile").exists(), reason="Switch profile samples missing")
def test_two_profiles_and_none_picked_is_ambiguous_listing_them(tmp_path):
    _emulator(tmp_path, "eden-profile", _EDEN_USER)
    data = bytearray((tmp_path / _AVATORS / "profiles.dat").read_bytes())
    citron = (_SWITCH_DIR / "citron-profile/profiles.dat").read_bytes()
    data[0x10 + 0xC8 : 0x10 + 2 * 0xC8] = citron[0x10 : 0x10 + 0xC8]
    (tmp_path / _AVATORS / "profiles.dat").write_bytes(bytes(data))

    with pytest.raises(sigil.SigilAmbiguousError) as excinfo:
        sigil.collect(_BOTW, "eden", "botw.nsp", tmp_path)
    assert excinfo.value.problem.splitlines() == [f"{_EDEN_USER} Eden", f"{_CITRON_USER} citron"]
    assert [p.id for p in excinfo.value.profiles] == [_EDEN_USER, _CITRON_USER]

    picked = sigil.collect(_BOTW, "eden", "botw.nsp", tmp_path, profile=_EDEN_USER.lower())
    assert picked.profile == _EDEN_USER
    inside = sigil.collect(_BOTW, "eden", "botw.nsp", tmp_path / _SAVES / _EDEN_USER)
    assert inside.profile == _EDEN_USER
    assert inside.identity_hash == picked.identity_hash
    assert sigil.list_profiles("eden", tmp_path) == (
        sigil.SigilProfile(_EDEN_USER, "Eden"),
        sigil.SigilProfile(_CITRON_USER, "citron"),
    )
    with pytest.raises(sigil.SigilUnsupportedFormatError):
        sigil.list_profiles("pcsx_rearmed", tmp_path)


_FH2 = sigil.SigilResult.persisted("xbox360", "4D530AA4", "4D530AA4", 0)
_CABINET_XUID = "E030000043414231"
_CANARY_XUID = "E03000004B4F4E41"


def _edge_header() -> bytes:
    """Forza Horizon 2's header as Xenia Edge writes it: XCONTENT_AGGREGATE_DATA, 0x148 bytes
    (content_manager.cc WriteContentHeaderFile at 4ad875a)."""
    h = bytearray(0x148)
    h[0x000:0x004] = (1).to_bytes(4, "big")
    h[0x004:0x008] = (1).to_bytes(4, "big")
    h[0x008 : 0x008 + 16] = "MMagTech".encode("utf-16-be")
    h[0x108 : 0x108 + 12] = b"ForzaProfile"
    h[0x140:0x144] = bytes.fromhex("4D530AA4")
    return bytes(h)


def _canary_header(xuid: str) -> bytes:
    """Forza Horizon 2's header as Xenia Canary writes one for a save it makes: the container header
    padded to 0xA000, the maker's XUID as profile_id at 0x371 (xcontent/xcontent_package.cc
    InitializePackageHeader at 27d11a2)."""
    h = bytearray(0xA000)
    h[0x000:0x004] = b"CON "
    h[0x340:0x344] = (0x971A).to_bytes(4, "big")
    h[0x344:0x348] = (1).to_bytes(4, "big")
    h[0x348:0x34C] = (2).to_bytes(4, "big")
    h[0x360:0x364] = bytes.fromhex("4D530AA4")
    h[0x371:0x379] = bytes.fromhex(xuid)
    h[0x411 : 0x411 + 16] = "MMagTech".encode("utf-16-be")
    h[0x971A : 0x971A + 12] = b"ForzaProfile"
    return bytes(h)


def _xenia(base: Path, xuid: str, save: bytes | None) -> None:
    """A Xenia content folder with one profile, holding Forza Horizon 2's save when `save` is given."""
    profile = base / "content" / xuid / "FFFE07D1/00010000" / xuid
    profile.mkdir(parents=True)
    (profile / "Account").write_bytes(b"\xa5" * 404)
    if save is not None:
        (profile / "4D530AA4.gpd").write_bytes(b"achievements")
        folder = base / "content" / xuid / "4D530AA4/00000001/ForzaProfile"
        folder.mkdir(parents=True)
        (folder / "PlayerDatabase").write_bytes(save)
        headers = base / "content" / xuid / "4D530AA4/Headers/00000001"
        headers.mkdir(parents=True)
        (headers / "ForzaProfile.header").write_bytes(_edge_header())


def test_an_xbox_360_save_moves_between_xenias_under_each_ones_profile(tmp_path):
    edge, canary, fresh = tmp_path / "edge", tmp_path / "canary", tmp_path / "fresh"
    _xenia(edge, _CABINET_XUID, b"progress")
    _xenia(canary, _CANARY_XUID, None)
    fresh.mkdir()

    unit = sigil.collect(_FH2, "xenia_edge", "Forza Horizon 2.iso", edge)
    assert unit.profile == _CABINET_XUID
    assert unit.profiles == (sigil.SigilProfile(_CABINET_XUID, ""),)
    assert unit.artifact == "4D530AA4.zip"
    assert sigil.list_profiles("xenia_canary", canary) == (sigil.SigilProfile(_CANARY_XUID, ""),)

    written = sigil.restore(unit.data, _FH2, "xenia_canary", "Forza Horizon 2.iso", canary)
    assert written.profile == _CANARY_XUID
    save = Path("4D530AA4/00000001/ForzaProfile/PlayerDatabase")
    header = Path("4D530AA4/Headers/00000001/ForzaProfile.header")
    assert (canary / "content" / _CANARY_XUID / save).read_bytes() == b"progress"
    restored = (canary / "content" / _CANARY_XUID / header).read_bytes()
    assert len(restored) == 0xA000 and restored[:4] == b"CON "
    assert restored[0x411 : 0x411 + 18] == "MMagTech".encode("utf-16-be") + bytes(2)
    assert restored[0x971A : 0x971A + 13] == b"ForzaProfile\0"
    assert not (canary / "content" / _CABINET_XUID).exists()
    assert not (canary / "content" / _CANARY_XUID / "FFFE07D1/00010000" / _CANARY_XUID / "4D530AA4.gpd").exists()

    with pytest.raises(sigil.SigilNoTargetError):
        sigil.restore(unit.data, _FH2, "xenia_edge", "Forza Horizon 2.iso", fresh)
    with pytest.raises(sigil.SigilInvalidArgError):
        sigil.restore(unit.data, _FH2, "xenia_edge", "Forza Horizon 2.iso", fresh, profile=_CABINET_XUID.lower())
    assert not any(fresh.iterdir())
    sigil.restore(unit.data, _FH2, "xenia_edge", "Forza Horizon 2.iso", fresh, profile=_CABINET_XUID)
    assert (fresh / "content" / _CABINET_XUID / save).read_bytes() == b"progress"


def test_an_xbox_360_header_names_the_profile_its_save_was_made_under(tmp_path):
    canary, edge = tmp_path / "canary", tmp_path / "edge"
    _xenia(canary, _CABINET_XUID, b"progress")
    header = Path("4D530AA4/Headers/00000001/ForzaProfile.header")
    (canary / "content" / _CABINET_XUID / header).write_bytes(_canary_header(_CABINET_XUID))
    unit = sigil.collect(_FH2, "xenia_canary", "Forza Horizon 2.iso", canary)
    assert unit.maker_profile == _CABINET_XUID

    _xenia(edge, _CANARY_XUID, None)
    written = sigil.restore(unit.data, _FH2, "xenia_edge", "Forza Horizon 2.iso", edge)
    assert written.maker_profile == _CABINET_XUID
    assert (edge / "content" / _CANARY_XUID / header).read_bytes() == _canary_header(_CABINET_XUID)
    assert sigil.collect(_FH2, "xenia_edge", "Forza Horizon 2.iso", edge).maker_profile == _CABINET_XUID

    xendroid = tmp_path / "xendroid"
    _xenia(xendroid, _CANARY_XUID, None)
    sigil.restore(unit.data, _FH2, "xendroid", "Forza Horizon 2.iso", xendroid)
    restored = (xendroid / "content" / _CANARY_XUID / header).read_bytes()
    assert len(restored) == 0x148 and restored[0x138:0x140] == bytes(8)
    assert sigil.collect(_FH2, "xendroid", "Forza Horizon 2.iso", xendroid).maker_profile == ""


_XEMU_BLANK = Path(__file__).resolve().parents[2] / "tests/fixtures/saves/xbox/files/xemu-blank/xbox_hdd.qcow2"
_HALO = sigil.SigilResult.persisted(platform="xbox", title_id="MS-004", save_id="4D530004", features=0)
_XEMU_DRIVE = {"hdd_path": "/home/me/.local/share/xemu/xemu/xbox_hdd.qcow2"}
_HALO_SAVE = {
    "UDATA/4d530004/TitleMeta.xbx": b"TitleName=Halo\r\n",
    "UDATA/4d530004/0A1B2C3D4E5F/SaveMeta.xbx": b"Name=Checkpoint\r\n",
    "UDATA/4d530004/0A1B2C3D4E5F/blam.sav": bytes(range(256)) * 160,
    "TDATA/4d530004/settings.bin": b"\x01\x02\x03",
}


def _stored_zip(files: dict[str, bytes]) -> bytes:
    import io
    import zipfile

    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    return out.getvalue()


def test_an_xbox_restore_without_a_drive_image_names_the_one_it_needs(tmp_path):
    """Every game's saves share the emulator's drive image and sigil makes none, so a restore into
    an empty folder is refused naming the image: a server restoring for a client asks for it."""
    with pytest.raises(sigil.SigilNoTargetError) as refused:
        sigil.restore(_stored_zip(_HALO_SAVE), _HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE)
    assert refused.value.problem == "xbox_hdd.qcow2"
    assert list(tmp_path.iterdir()) == []
    # xemu has no drive until its hdd_path setting names one, so without it sigil names none and
    # says which setting it needs.
    with pytest.raises(sigil.SigilInvalidArgError) as refused:
        sigil.restore(_stored_zip(_HALO_SAVE), _HALO, "xemu", "Halo (USA).iso", tmp_path)
    assert refused.value.problem == "hdd_path"
    with pytest.raises(sigil.SigilNoTargetError) as refused:
        sigil.restore(_stored_zip(_HALO_SAVE), _HALO, "x1box", "Halo (USA).iso", tmp_path)
    assert refused.value.problem == "hdd.img"


def test_a_stored_xbox_result_signs_xbaseds_saves(tmp_path):
    """xbased signs a game's saves with a title key of zeros, so its unit is signed again with the
    key a retail console makes from the disc's, which the client stores with the result."""
    import hmac
    import io
    import zipfile

    data = bytes(range(64))
    save = tmp_path / "Partition1/UDATA/4d530004/0A1B2C3D4E5F/check=2Edat"
    save.parent.mkdir(parents=True)
    save.write_bytes(data + hmac.digest(bytes(16), data, "sha1"))
    with pytest.raises(sigil.SigilNeedsKeyError) as refused:
        sigil.collect(_HALO, "xbased", "Halo (USA).iso", tmp_path)
    assert refused.value.problem == "xbox_signature_key"
    game = sigil.SigilResult.persisted(platform="xbox", title_id="MS-004", save_id="4D530004", features=0,
                                       xbox_signature_key="101112131415161718191A1B1C1D1E1F")
    unit = sigil.collect(game, "xbased", "Halo (USA).iso", tmp_path)
    title_key = bytes.fromhex("5D95945118EC3168257591A4965099B7")
    with zipfile.ZipFile(io.BytesIO(unit.data)) as archive:
        assert archive.read("UDATA/4d530004/0A1B2C3D4E5F/check.dat") == data + hmac.digest(title_key, data, "sha1")

    # A file no signature accounts for is named, and copied as it is once the user says so.
    save.write_bytes(data)
    with pytest.raises(sigil.SigilCryptoError) as refused:
        sigil.collect(game, "xbased", "Halo (USA).iso", tmp_path)
    assert refused.value.problem == "UDATA/4d530004/0A1B2C3D4E5F/check.dat"
    unit = sigil.collect(game, "xbased", "Halo (USA).iso", tmp_path, claimed=[refused.value.problem])
    with zipfile.ZipFile(io.BytesIO(unit.data)) as archive:
        assert archive.read("UDATA/4d530004/0A1B2C3D4E5F/check.dat") == data


@pytest.mark.skipif(not _XEMU_BLANK.exists(), reason="Xbox drive samples missing")
def test_an_x1_box_export_restores_as_a_unit(tmp_path):
    """X1 BOX's save manager exports a game as a deflated zip of UDATA/ and TDATA/, each file with
    its time and a folder entry for an empty folder (XboxSaveManager.kt exportZip)."""
    import io
    import zipfile

    saves = {name: data for name, data in _HALO_SAVE.items() if name.startswith("UDATA/")}
    when = (2026, 11, 5, 21, 30, 10)
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as archive:
        for name, data in saves.items():
            entry = zipfile.ZipInfo(name, date_time=when)
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, data)
        archive.writestr(zipfile.ZipInfo("TDATA/4d530004/"), b"")
    (tmp_path / "hdd.img").write_bytes(_XEMU_BLANK.read_bytes())
    sigil.restore(out.getvalue(), _HALO, "x1box", "Halo (USA).iso", tmp_path)
    back = sigil.collect(_HALO, "x1box", "Halo (USA).iso", tmp_path)
    with zipfile.ZipFile(io.BytesIO(back.data)) as archive:
        assert {name: archive.read(name) for name in archive.namelist()} == saves
        assert all(entry.date_time == when for entry in archive.infolist())


@pytest.mark.skipif(not _XEMU_BLANK.exists() or not _CAN_DENY_WRITES, reason="needs the Xbox drive sample and POSIX permissions")
def test_an_xbox_restore_whose_write_fails_leaves_the_drive_as_it_was(tmp_path):
    # The drive holds every game's saves, and restore writes it back whole.
    blank = _XEMU_BLANK.read_bytes()
    (tmp_path / "xbox_hdd.qcow2").write_bytes(blank)
    tmp_path.chmod(0o555)
    try:
        with pytest.raises(sigil.SigilIOError):
            sigil.restore(_stored_zip(_HALO_SAVE), _HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE)
    finally:
        tmp_path.chmod(0o755)
    assert (tmp_path / "xbox_hdd.qcow2").read_bytes() == blank
    assert [p.name for p in tmp_path.iterdir()] == ["xbox_hdd.qcow2"]


@pytest.mark.skipif(not _XEMU_BLANK.exists(), reason="Xbox drive samples missing")
def test_xbox_saves_go_into_the_drive_image_and_come_back(tmp_path):
    blank = _XEMU_BLANK.read_bytes()
    (tmp_path / "xbox_hdd.qcow2").write_bytes(blank)
    assert sigil.collect(_HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE).data is None
    located = sigil.locate_saves(_HALO, "xemu", "Halo (USA).iso", save_root=tmp_path, options=_XEMU_DRIVE)
    assert located.members == () and located.unkeyed == ("xbox_hdd.qcow2",)

    restored = sigil.restore(_stored_zip(_HALO_SAVE), _HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE)
    assert [p.name for p in tmp_path.iterdir()] == ["xbox_hdd.qcow2"]
    assert (tmp_path / "xbox_hdd.qcow2").read_bytes() != blank
    back = sigil.collect(_HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE)
    assert back.identity_hash == restored.identity_hash == _romm_zip_hash(_HALO_SAVE)
    assert (back.shape, back.artifact) == ("folder", "4D530004.zip")

    import io
    import zipfile

    with zipfile.ZipFile(io.BytesIO(back.data)) as archive:
        assert {name: archive.read(name) for name in archive.namelist()} == _HALO_SAVE
    # Another game's saves aren't this one's, and the drive is left as it is.
    other = sigil.SigilResult.persisted(platform="xbox", title_id="EM-009", save_id="454D0009", features=0)
    assert sigil.collect(other, "xemu", "FlatOut (USA).iso", tmp_path, options=_XEMU_DRIVE).data is None


@pytest.mark.skipif(not _XEMU_BLANK.exists() or os.name == "nt", reason="needs the Xbox drive sample and sparse files")
def test_an_xbox_drive_too_large_to_hold_in_memory_is_written_in_parts(tmp_path):
    """Asked for parts, the binding writes a drive image back as the parts that changed. A sparse
    image over the 2 GiB sigil will hold in memory can only go back that way, and stays sparse."""
    drive = tmp_path / "xbox_hdd.qcow2"
    drive.write_bytes(_XEMU_BLANK.read_bytes())
    size = 5 * 512 * 1024 * 1024
    os.truncate(drive, size)

    unit = _stored_zip(_HALO_SAVE)
    with pytest.raises(sigil.SigilOOMError):
        sigil.restore(unit, _HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE)
    assert drive.stat().st_size == size
    restored = sigil.restore(unit, _HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE, writes_parts=True)
    back = sigil.collect(_HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE)
    assert back.identity_hash == restored.identity_hash == _romm_zip_hash(_HALO_SAVE)
    assert size < drive.stat().st_size < size + 4 * 1024 * 1024
    assert drive.stat().st_blocks * 512 < 64 * 1024 * 1024


@pytest.mark.skipif(not _XEMU_BLANK.exists() or os.name == "nt", reason="needs the Xbox drive sample")
def test_an_xbox_drive_is_written_whole_unless_parts_are_asked_for(tmp_path):
    # Whole, the drive is a new file renamed over the old one; in parts, the same file written in place.
    whole, parts = tmp_path / "whole", tmp_path / "parts"
    for root in (whole, parts):
        root.mkdir()
        (root / "xbox_hdd.qcow2").write_bytes(_XEMU_BLANK.read_bytes())
    was = {root: (root / "xbox_hdd.qcow2").stat().st_ino for root in (whole, parts)}
    unit = _stored_zip(_HALO_SAVE)
    sigil.restore(unit, _HALO, "xemu", "Halo (USA).iso", whole, options=_XEMU_DRIVE)
    sigil.restore(unit, _HALO, "xemu", "Halo (USA).iso", parts, options=_XEMU_DRIVE, writes_parts=True)
    assert (whole / "xbox_hdd.qcow2").stat().st_ino != was[whole]
    assert (parts / "xbox_hdd.qcow2").stat().st_ino == was[parts]
    assert (whole / "xbox_hdd.qcow2").read_bytes() == (parts / "xbox_hdd.qcow2").read_bytes()


@pytest.mark.skipif(not _XEMU_BLANK.exists() or not _CAN_DENY_WRITES, reason="needs the Xbox drive sample and POSIX permissions")
def test_an_xbox_part_write_that_fails_fails_the_restore(tmp_path):
    drive = tmp_path / "xbox_hdd.qcow2"
    drive.write_bytes(_XEMU_BLANK.read_bytes())
    drive.chmod(0o444)
    with pytest.raises(sigil.SigilIOError):
        sigil.restore(
            _stored_zip(_HALO_SAVE), _HALO, "xemu", "Halo (USA).iso", tmp_path, options=_XEMU_DRIVE, writes_parts=True
        )
    assert drive.read_bytes() == _XEMU_BLANK.read_bytes()
