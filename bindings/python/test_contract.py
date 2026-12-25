# SPDX-License-Identifier: MPL-2.0
"""Cross-language contract tests.

The C `sigil_usage` enum, the Python and CLI string maps, the Kotlin `Usage`
enum, the Dart `SigilUsage` enum, and the JNI constructor descriptor are
hand-maintained copies of the same facts. Nothing at compile time keeps them
in step: a JNI descriptor
that disagrees with the Kotlin constructor only fails at first extraction on a
device, and a usage value missing from a string map only shows up at runtime.

These tests parse the sources directly (no compiled extension, no Android
toolchain) so a drift between any two copies fails in plain CI.
"""

import re
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "include" / "sigil.h"
CLI = ROOT / "cli" / "sigil.c"
PY_INIT = ROOT / "bindings" / "python" / "sigil" / "__init__.py"
KOTLIN = ROOT / "bindings" / "android" / "src" / "main" / "kotlin" / "com" / "nendo" / "sigil" / "Sigil.kt"
JNI = ROOT / "bindings" / "android" / "src" / "main" / "cpp" / "sigil_jni.c"
DART_SRC = ROOT / "bindings" / "dart" / "lib" / "src"
DART_GENERATED = DART_SRC / "bindings.g.dart"
LANGUAGES = ("kotlin", "python", "go", "dart")

sys.path.insert(0, str(ROOT / "scripts"))
import check_version  # noqa: E402
import set_version  # noqa: E402
import third_party_licenses  # noqa: E402


def _dart_source() -> str:
    """The Dart binding's hand-written sources; bindings.g.dart is ffigen's."""
    return "\n".join(p.read_text() for p in sorted(DART_SRC.glob("*.dart")) if p != DART_GENERATED)

# Kotlin/JVM primitive and reference types to their field descriptors.
_JVM_DESCRIPTORS = {
    "String": "Ljava/lang/String;",
    "List": "Ljava/util/List;",
    "ByteArray": "[B",
    "Int": "I",
    "Long": "J",
    "Boolean": "Z",
    "Float": "F",
    "Double": "D",
}

# Kotlin classes the JNI constructs, keyed by the global jclass that holds them.
_JNI_CLASSES = {
    "SigilResult": "g_result_class",
    "SigilSaveMember": "g_member_class",
    "SigilSaveUnit": "g_unit_class",
    "SigilCardEntry": "g_card_entry_class",
    "SigilCardListing": "g_card_listing_class",
    "SigilCardRepairEntry": "g_repair_entry_class",
    "SigilCardRepair": "g_repair_class",
    "SigilSyncResult": "g_sync_result_class",
    "SigilOtherId": "g_other_id_class",
    "SigilSaveAlternate": "g_alternate_class",
    "SigilException": "g_exception_class",
    "NativeReadable": "g_native_readable_class",
}

# One row per operation the C API offers, with the name each binding gives it.
# A binding that lacks a row is not a binding of that operation.
_API_SURFACE = {
    "version": ("fun version(", "def version(", "func Version(", "String version("),
    "platform slug": ("fun platformSlug(", "def platform_from_slug(", "func PlatformFromSlug(", "int platformFromSlug("),
    "extract": ("fun extract(", "def extract(", "func Extract(", "SigilResult extract("),
    "extract discs": ("fun extractDiscs(", "def extract_discs(", "func ExtractDiscs(", "List<SigilResult> extractDiscs("),
    "result from id": ("fun resultFromId(", "def result_from_id(", "func ResultFromID(", "SigilResult resultFromId("),
    "header key from prod.keys": (
        "fun loadHeaderKeyFromProdKeys(",
        "def load_header_key_from_prod_keys(",
        "func LoadHeaderKeyFromProdKeys(",
        "Uint8List loadHeaderKeyFromProdKeys(",
    ),
    "persisted result": ("fun persisted(", "def persisted(", "func PersistedResult(", "factory SigilResult.persisted("),
    "locate saves": ("fun locateSaves(", "def locate_saves(", "func LocateSaves(", "SigilSaveUnit locateSaves("),
    "hash saves": ("fun hashSaves(", "def hash_saves(", "func HashSaves(", "SigilSaveUnit hashSaves("),
    "unit identity": ("fun unitIdentity(", "def unit_identity(", "func UnitIdentity(", "String unitIdentity("),
    "layout subdirs": ("fun layoutSubdirs(", "def layout_subdirs(", "func LayoutSubdirs(", "List<String> layoutSubdirs("),
    "layouts": ("fun layouts(", "def layouts(", "func Layouts(", "List<SigilLayout> layouts("),
    "content stem": ("fun contentStem(", "def content_stem(", "func ContentStem(", "String contentStem("),
    "list save root": ("fun listSaveRoot(", "def list_save_root(", "func ListSaveRoot(", "List<String> listSaveRoot("),
    "list card": ("fun listCard(", "def list_card(", "func ListCard(", "SigilCardListing listCard("),
    "repair card": ("fun repairCard(", "def repair_card(", "func RepairCard(", "SigilCardRepair repairCard("),
    "collect": ("fun collect(", "def collect(", "func Collect(", "SigilSyncResult collect("),
    "restore": ("fun restore(", "def restore(", "func Restore(", "SigilSyncResult restore("),
    "collect to a file": ("fun collectTo(", "def collect_to(", "func CollectTo(", "SigilSyncResult collectTo("),
    "restore from a file": ("fun restoreFrom(", "def restore_from(", "func RestoreFrom(", "SigilSyncResult restoreFrom("),
}

_EXTRACT_OPTIONS = {
    "filename fallback": ("filenameFallback", "filename_fallback", "DisableFilenameFallback", "bool filenameFallback"),
    "3ds homebrew": ("allow3dsHomebrew", "allow_3ds_homebrew", "Allow3DSHomebrew", "bool allow3dsHomebrew"),
    "switch header key": ("headerKey", "header_key", "SwitchHeaderKey", "Uint8List? headerKey"),
    "switch prod.keys path": ("prodKeysPath", "prod_keys_path", "SwitchProdKeysPath", "String? prodKeysPath"),
    "switch prod.keys text": ("prodKeysText", "prod_keys_text", "SwitchProdKeysBlob", "String? prodKeysText"),
}

_RESULT_FIELDS = {
    "title id": ("titleId", "title_id", "TitleID", "final String titleId;"),
    "raw serial": ("rawSerial", "raw_serial", "RawSerial", "final String rawSerial;"),
    "save id": ("saveId", "save_id", "SaveID", "final String saveId;"),
    "platform slug": ("platformSlug", "platform", "PlatformSlug", "final String platformSlug;"),
    "source": ("source", "source", "Source", "final SigilSource source;"),
    "usage": ("usage", "usage", "Usage", "final SigilUsage usage;"),
    "experimental": ("experimental", "experimental", "Experimental", "final bool experimental;"),
    "switch content type": (
        "switchContentType",
        "switch_content_type",
        "SwitchContentType",
        "final SigilSwitchContentType switchContentType;",
    ),
    "title version": ("titleVersion", "title_version", "TitleVersion", "final int titleVersion;"),
    "features": ("features", "features", "Features", "final int features;"),
    "n64 header": ("n64Header", "n64_header", "N64Header", "final String n64Header;"),
    "n64 md5": ("n64Md5", "n64_md5", "N64MD5", "final String n64Md5;"),
    "n64 md5 in n64 order": ("n64Md5N64", "n64_md5_n64", "N64MD5N64", "final String n64Md5N64;"),
    "n64 sha256": ("n64Sha256", "n64_sha256", "N64SHA256", "final String n64Sha256;"),
    "n64 gopher64 name": ("n64Gopher64Name", "n64_gopher64_name", "N64Gopher64Name", "final String n64Gopher64Name;"),
    "n64 goodname": ("n64Goodname", "n64_goodname", "N64GoodName", "final String n64Goodname;"),
    "xbox signature key": (
        "xboxSignatureKey",
        "xbox_signature_key",
        "XboxSignatureKey",
        "final String xboxSignatureKey;",
    ),
    "header title": ("headerTitle", "header_title", "HeaderTitle", "final String headerTitle;"),
    "genesis ram type": ("genesisRamType", "genesis_ram_type", "GenesisRAMType", "final int genesisRamType;"),
    "genesis ram start": ("genesisRamStart", "genesis_ram_start", "GenesisRAMStart", "final int genesisRamStart;"),
    "genesis ram end": ("genesisRamEnd", "genesis_ram_end", "GenesisRAMEnd", "final int genesisRamEnd;"),
    "disc number": ("discNumber", "disc_number", "DiscNumber", "final int discNumber;"),
    "disc count": ("discCount", "disc_count", "DiscCount", "final int discCount;"),
}

_UNIT_FIELDS = {
    "key": ("key", "key", "Key", "final String key;"),
    "shape": ("shape", "shape", "Shape", "final SigilSaveShape shape;"),
    "members": ("members", "members", "Members", "final List<SigilSaveMember> members;"),
    "expected": ("expected", "expected", "Expected", "final List<SigilSaveMember> expected;"),
    "unkeyed": ("unkeyed", "unkeyed", "Unkeyed", "final List<String> unkeyed;"),
    "artifact": ("artifact", "artifact", "Artifact", "final String artifact;"),
    "content hash": ("contentHash", "content_hash", "ContentHash", "final String contentHash;"),
    "identity hash": ("identityHash", "identity_hash", "IdentityHash", "final String identityHash;"),
    "alternates": ("alternates", "alternates", "Alternates", "final List<SigilSaveAlternate> alternates;"),
    "alternate options": (
        "val options: Map",
        "options: Mapping",
        "Options map[string]string",
        "final Map<String, String> options;",
    ),
}

_SYNC_FIELDS = {
    "claimed": ("claimed", "claimed", "Claimed", "List<String> claimed ="),
    "overwrite local": ("overwriteLocal", "overwrite_local", "OverwriteLocal", "bool overwriteLocal ="),
    "unowned": ("unowned", "unowned", "Unowned", "final List<String> unowned;"),
    "restore again": ("restoreAgain", "restore_again", "RestoreAgain", "final bool restoreAgain;"),
    "hardcore marker": ("hardcoreMarker", "hardcore_marker", "HardcoreMarker", "final bool hardcoreMarker;"),
    "unowned changed": ("unownedChanged", "unowned_changed", "UnownedChanged", "final int unownedChanged;"),
    "maker profile": ("makerProfile", "maker_profile", "MakerProfile", "final String makerProfile;"),
    "unit size": ("unitSize", "unit_size", "UnitSize", "final int unitSize;"),
    "state":("state", "state", "State", "final Uint8List state;"),
    "conflict": ("CONFLICT = -9", "SigilConflictError", "ErrConflict ", "class SigilConflictException"),
    "companions": ("companions", "companions", "Companions", "List<SigilCompanion> companions ="),
    "companion game ids": ("gameIds", "game_ids", "GameIDs", "final List<String> gameIds;"),
    "other ids": ("otherIds", "other_ids", "OtherIDs", "final List<SigilOtherId> otherIds;"),
    "other id save count": ("val saves: Int", "saves: int", "Saves int", "final int saves;"),
    "problem": ("problem", "problem", "Problem:", "final String problem;"),
    "state of a failed restore": (
        "val state: ByteArray? = null,",
        "state: bytes | None = None",
        "State       []byte",
        "final Uint8List? state;",
    ),
    "blocks short": ("blocksShort", "blocks_short", "BlocksShort", "final int blocksShort;"),
    "repair": ("repair", "repair", "Repair", "bool repair ="),
    "ask for part writes": (
        "writesParts: Boolean\n",
        "writes_parts: bool = False",
        "WritesParts bool",
        "bool writesParts = false",
    ),
    "unit name": (
        "unitName: String?\n    ): SigilSyncResult {",
        "unit_name: str | None = None",
        "UnitName string",
        "String? unitName,\n})",
    ),
}

GO = ROOT / "bindings" / "go" / "sigil.go"
SAVE_FOLDER = ROOT / "src" / "save_folder.c"
KEEP_RULES = ROOT / "bindings" / "android" / "consumer-rules.pro"


def _canonical_string(enum_name: str) -> str:
    """FOLDER_EXACT -> folder-exact: the string form the maps must emit."""
    return enum_name.lower().replace("_", "-")


def _pascal_to_upper_snake(name: str) -> str:
    """FolderSplit -> FOLDER_SPLIT, to compare Kotlin names against C names."""
    return re.sub(r"(?<!^)(?=[A-Z])", "_", name).upper()


def _c_usage_enum() -> list[tuple[str, int]]:
    block = re.search(
        r"typedef enum\s*\{(.*?)\}\s*sigil_usage;", HEADER.read_text(), re.DOTALL
    )
    assert block, "sigil_usage enum not found in sigil.h"
    pairs = re.findall(r"SIGIL_USAGE_(\w+)\s*=\s*(\d+)", block.group(1))
    assert pairs, "no SIGIL_USAGE_* members parsed"
    return [(name, int(value)) for name, value in pairs]


def _kotlin_usage_entries() -> list[tuple[str, int]]:
    # Enum entries run from the opening brace to the ';' before the companion.
    block = re.search(
        r"enum class Usage\(val code: Int\)\s*\{(.*?);", KOTLIN.read_text(), re.DOTALL
    )
    assert block, "Kotlin Usage enum not found"
    entries = re.findall(r"(\w+)\((\d+)\)", block.group(1))
    return [(_pascal_to_upper_snake(n), int(v)) for n, v in entries]


def _kotlin_ctor_types(class_name: str) -> list[str]:
    block = re.search(
        rf"\bclass {class_name}\((.*?)\)", KOTLIN.read_text(), re.DOTALL
    )
    assert block, f"Kotlin {class_name} constructor not found"
    types = re.findall(r"(?:^|,)\s*(?:private\s+)?(?:val\s+)?\w+:\s*(\w+)", block.group(1))
    assert types, f"no {class_name} constructor params parsed"
    return types


def test_package_versions_spell_one_release():
    found = check_version.read_versions(ROOT)
    release = check_version.Release.from_tag(f"v{found['dart']}")
    assert check_version.mismatches(found, release) == []


def test_set_version_spells_a_tag_in_every_package(tmp_path):
    for package in check_version.PACKAGES:
        copy = tmp_path / package.path
        copy.parent.mkdir(parents=True, exist_ok=True)
        copy.write_bytes((ROOT / package.path).read_bytes())

    candidate = check_version.Release.from_tag("v2.0.0-rc.1")
    assert set_version.set_versions(candidate, tmp_path) == []
    assert check_version.mismatches(check_version.read_versions(tmp_path), candidate) == []

    committed = check_version.Release.from_tag(f"v{check_version.read_versions(ROOT)['dart']}")
    assert set_version.set_versions(committed, tmp_path) == []
    for package in check_version.PACKAGES:
        assert (tmp_path / package.path).read_bytes() == (ROOT / package.path).read_bytes()


def test_third_party_licenses_is_current():
    committed = third_party_licenses.OUTPUT.read_text(encoding="utf-8")
    assert committed == third_party_licenses.render(), "run scripts/third_party_licenses.py"


def test_python_usage_map_covers_c_enum():
    c_names = {name for name, _ in _c_usage_enum()}
    py_map = dict(
        re.findall(r'lib\.SIGIL_USAGE_(\w+):\s*"([^"]+)"', PY_INIT.read_text())
    )
    assert set(py_map) == c_names, (
        "_USAGE_NAMES is out of sync with sigil_usage: "
        f"missing {c_names - set(py_map)}, extra {set(py_map) - c_names}"
    )
    for name, string in py_map.items():
        assert string == _canonical_string(name), f"{name} maps to {string!r}"


def test_cli_usage_switch_covers_c_enum():
    c_names = {name for name, _ in _c_usage_enum()}
    cli_map = dict(
        re.findall(r'case SIGIL_USAGE_(\w+):\s*return\s*"([^"]+)";', CLI.read_text())
    )
    assert c_names <= set(cli_map), (
        f"usage_to_str is missing cases: {c_names - set(cli_map)}"
    )
    for name, string in cli_map.items():
        assert string == _canonical_string(name), f"{name} returns {string!r}"


def test_kotlin_usage_enum_matches_c_enum():
    kotlin = _kotlin_usage_entries()
    c_enum = _c_usage_enum()
    assert kotlin == c_enum, (
        f"Kotlin Usage enum {kotlin} disagrees with sigil_usage {c_enum}"
    )


def _c_source_enum() -> list[tuple[str, int]]:
    block = re.search(r"typedef enum\s*\{(.*?)\}\s*sigil_source;", HEADER.read_text(), re.DOTALL)
    assert block, "sigil_source not found in sigil.h"
    return [(name, int(value)) for name, value in re.findall(r"SIGIL_SOURCE_(\w+)\s*=\s*(\d+)", block.group(1))]


def test_every_binding_names_every_source():
    """A source added in C and missed in a binding reads back as another one: an id the caller
    supplied would pass as one read off the disc."""
    c_enum = _c_source_enum()
    c_names = {name for name, _ in c_enum}
    py_map = dict(re.findall(r'lib\.SIGIL_SOURCE_(\w+):\s*"([^"]+)"', PY_INIT.read_text()))
    cli_map = dict(re.findall(r'case SIGIL_SOURCE_(\w+):\s*return\s*"([^"]+)";', CLI.read_text()))
    go_names = set(re.findall(r"Source\w+\s+Source = C\.SIGIL_SOURCE_(\w+)", (ROOT / "bindings/go/sigil.go").read_text()))
    kotlin = re.search(r"enum class Source\(val code: Int\)\s*\{(.*?);", KOTLIN.read_text(), re.DOTALL)
    assert kotlin, "Kotlin Source enum not found"
    kotlin_entries = [(_pascal_to_upper_snake(n), int(v)) for n, v in re.findall(r"(\w+)\((\d+)\)", kotlin.group(1))]
    assert set(py_map) == c_names, f"_SOURCE_NAMES covers {sorted(py_map)}"
    assert set(cli_map) == c_names, f"source_to_str covers {sorted(cli_map)}"
    assert go_names == c_names, f"Go Source constants cover {sorted(go_names)}"
    assert kotlin_entries == c_enum, f"Kotlin Source enum {kotlin_entries} disagrees with sigil_source {c_enum}"
    for name in c_names:
        assert py_map[name] == cli_map[name] == name.lower(), f"{name} is {py_map[name]!r} / {cli_map[name]!r}"


def _kotlin_ctor_descriptor(class_name: str) -> str:
    tokens = []
    for t in _kotlin_ctor_types(class_name):
        assert t in _JVM_DESCRIPTORS, f"unmapped Kotlin type {t!r}"
        tokens.append(_JVM_DESCRIPTORS[t])
    return "(" + "".join(tokens) + ")V"


def _jni_ctor_descriptor(global_class: str) -> str:
    match = re.search(
        rf'(?:GetMethodID|find_method)\(env,\s*{global_class},\s*"<init>",\s*"([^"]+)"',
        JNI.read_text(),
        re.DOTALL,
    )
    assert match, f"<init> lookup for {global_class} not found in sigil_jni.c"
    return match.group(1)


def _jni_ctor_args(global_class: str) -> list[str]:
    match = re.search(
        rf"NewObject\(env,\s*{global_class},\s*\w+,\s*(.*?)\);", JNI.read_text(), re.DOTALL
    )
    assert match, f"NewObject for {global_class} not found in sigil_jni.c"
    return [a.strip() for a in match.group(1).split(",")]


def test_jni_descriptors_match_kotlin_constructors():
    """The bug in cde2301: the JNI descriptor kept a String param the Kotlin
    constructor had dropped, so GetMethodID missed the constructor and every
    extraction crashed. This locks each pair together."""
    for class_name, global_class in _JNI_CLASSES.items():
        assert _jni_ctor_descriptor(global_class) == _kotlin_ctor_descriptor(class_name), (
            f"{class_name} descriptor drifted"
        )


def test_jni_string_args_match_descriptors():
    jstring_locals = set(re.findall(r"\bjstring\s+(\w+)\s*=", JNI.read_text()))
    for class_name, global_class in _JNI_CLASSES.items():
        string_params = _jni_ctor_descriptor(global_class).count("Ljava/lang/String;")
        string_args = [a for a in _jni_ctor_args(global_class) if a in jstring_locals]
        assert len(string_args) == string_params, (
            f"{class_name}: {len(string_args)} jstring args feed a "
            f"{string_params}-String constructor"
        )


def _c_card_formats() -> list[str]:
    block = re.search(
        r"typedef enum\s*\{(.*?)\}\s*sigil_card_format;", HEADER.read_text(), re.DOTALL
    )
    assert block, "sigil_card_format enum not found in sigil.h"
    names = re.findall(r"SIGIL_CARD_FORMAT_(\w+)", block.group(1))
    assert names and names[0] == "UNKNOWN", "sigil_card_format must start at UNKNOWN = 0"
    return names


_JNI_PARAM_TYPES = {
    "String": "jstring",
    "Int": "jint",
    "Long": "jlong",
    "Boolean": "jboolean",
    "ByteArray": "jbyteArray",
    "IntArray": "jintArray",
    "SigilFileAccess": "jobject",
}


def _kotlin_native_params(body: str) -> list[str]:
    types = []
    for param in _split_top_level(body):
        kind = param.split(":", 1)[1].strip().rstrip("?")
        types.append("jobjectArray" if kind.startswith("Array<") else _JNI_PARAM_TYPES[kind])
    return types


def _split_top_level(text: str) -> list[str]:
    parts, depth, current = [], 0, ""
    for ch in text:
        depth += ch == "<"
        depth -= ch == ">"
        if ch == "," and depth == 0:
            parts.append(current)
            current = ""
        else:
            current += ch
    if current.strip():
        parts.append(current)
    return [p.strip() for p in parts if p.strip()]


def test_jni_strings_cross_as_standard_utf8():
    """GetStringUTFChars and NewStringUTF use modified UTF-8: a character outside the BMP reaches
    sigil as surrogate bytes no file system name holds, and four-byte UTF-8 from sigil aborts
    NewStringUTF under CheckJNI. Strings go through jni_utf8 and jni_string instead."""
    jni = JNI.read_text()
    for call in ("GetStringUTFChars", "ReleaseStringUTFChars", "NewStringUTF"):
        assert call not in jni, f"sigil_jni.c calls {call}"


def test_the_library_opens_files_by_utf8_path():
    """sigil takes UTF-8 paths. Windows' fopen and its ...A calls read a path in the ANSI code
    page, so a game named in Japanese wouldn't open; sigil_fopen and the ...W calls take it."""
    ansi = re.compile(r"\b(fopen|FindFirstFileA|FindNextFileA|GetFileAttributesA|CreateFileA|chd_open)\s*\(")
    for source in sorted((ROOT / "src").glob("*.c")) + [ROOT / "cli" / "sigil.c"]:
        text = re.sub(r"/\*.*?\*/", "", source.read_text(), flags=re.S)
        if source.name == "io_file.c":
            text = text.replace("return fopen(path, mode);", "")
        assert not ansi.search(text), f"{source.relative_to(ROOT)} opens a file by ANSI path"


def test_jni_natives_take_the_kotlin_parameters():
    """Kotlin binds `external fun` by name alone, so a parameter one side has
    and the other lacks reads the wrong argument at run time rather than
    failing to link."""
    kotlin = KOTLIN.read_text()
    jni = JNI.read_text()
    natives = re.findall(r"external fun (native\w+)\(([^)]*)\)", kotlin)
    assert natives, "no Kotlin natives parsed"
    for name, body in natives:
        m = re.search(rf"Java_com_nendo_sigil_Sigil_{name}\(JNIEnv \*env, jclass clazz,?([^)]*)\)", jni)
        assert m, f"{name} has no JNI function"
        jni_types = [p.split()[0] for p in _split_top_level(m.group(1))]
        assert jni_types == _kotlin_native_params(body), f"{name}: JNI {jni_types} vs Kotlin {_kotlin_native_params(body)}"


def test_card_format_names_match_across_bindings():
    """Each binding names a card format by its position in the C enum; a
    format added in C and missed in a binding reads back as unknown."""
    formats = _c_card_formats()
    py_map = dict(re.findall(r'lib\.SIGIL_CARD_FORMAT_(\w+):\s*"([^"]+)"', PY_INIT.read_text()))
    assert set(py_map) == set(formats), f"_CARD_FORMAT_NAMES differs from sigil_card_format: {py_map}"
    for name, string in py_map.items():
        assert string == _canonical_string(name), f"{name} maps to {string!r}"

    go_names = re.findall(r"C\.SIGIL_CARD_FORMAT_(\w+)", GO.read_text())
    assert set(go_names) == set(formats), "Go CardFormat constants differ from sigil_card_format"

    kotlin = re.search(r"enum class Format\(val code: Int\)\s*\{(.*?);", KOTLIN.read_text(), re.DOTALL)
    assert kotlin, "Kotlin SigilCardListing.Format enum not found"
    entries = [(_pascal_to_upper_snake(n), int(v)) for n, v in re.findall(r"(\w+)\((\d+)\)", kotlin.group(1))]
    assert entries == list(zip(formats, range(len(formats)))), (
        f"Kotlin Format {entries} disagrees with sigil_card_format {formats}"
    )


def test_card_damage_names_match_across_bindings():
    """A damage added in C and missed in a binding reads back as the generic `chain`."""
    block = re.search(r"typedef enum\s*\{([^}]*)\}\s*sigil_card_damage;", HEADER.read_text())
    assert block, "sigil_card_damage enum not found in sigil.h"
    damages = re.findall(r"SIGIL_CARD_DAMAGE_(\w+)", block.group(1))
    assert damages and damages[0] == "CHAIN" and "= 1" in block.group(1).split(",")[0], "sigil_card_damage starts at CHAIN = 1"

    py_map = dict(re.findall(r'lib\.SIGIL_CARD_DAMAGE_(\w+):\s*"([^"]+)"', PY_INIT.read_text()))
    assert set(py_map) == set(damages), f"_CARD_DAMAGE_NAMES differs from sigil_card_damage: {py_map}"
    for name, string in py_map.items():
        assert string == _canonical_string(name), f"{name} maps to {string!r}"

    go = GO.read_text()
    assert set(re.findall(r"C\.SIGIL_CARD_DAMAGE_(\w+)", go)) == set(damages), "Go CardDamage constants differ"
    go_strings = dict(re.findall(r'case CardDamage(\w+):\s*return "([^"]+)"', go))
    assert set(go_strings.values()) | {"chain"} == {_canonical_string(d) for d in damages}, f"Go CardDamage strings {go_strings}"

    kotlin = re.search(r"enum class Damage\(val code: Int\)\s*\{(.*?);", KOTLIN.read_text(), re.DOTALL)
    assert kotlin, "Kotlin SigilCardRepairEntry.Damage enum not found"
    entries = [(_pascal_to_upper_snake(n), int(v)) for n, v in re.findall(r"(\w+)\((\d+)\)", kotlin.group(1))]
    assert entries == list(zip(damages, range(1, len(damages) + 1))), (
        f"Kotlin Damage {entries} disagrees with sigil_card_damage {damages}"
    )


def _c_features() -> dict[str, int]:
    bits = re.findall(r"#define SIGIL_FEATURE_(\w+)\s+\(1u << (\d+)\)", HEADER.read_text())
    assert bits, "no SIGIL_FEATURE_* bits in sigil.h"
    return {name: 1 << int(shift) for name, shift in bits}


def test_feature_bits_match_across_bindings():
    """Kotlin writes each SIGIL_FEATURE_* value out and the CLI names each
    bit; Python and Go take the values from the C macros, which cffi knows
    only when build_sigil.py declares them. A bit added in C and missed in a
    binding can't be tested for there, and a Kotlin value that drifts tests
    for another bit."""
    features = _c_features()
    py = dict(re.findall(r"^FEATURE_(\w+): int = lib\.SIGIL_FEATURE_(\w+)$", PY_INIT.read_text(), re.M))
    assert py == {name: name for name in features}, f"Python FEATURE_* {py} disagrees with sigil.h {sorted(features)}"
    cdef = set(re.findall(r"#define SIGIL_FEATURE_(\w+) \.\.\.", (ROOT / "bindings" / "python" / "build_sigil.py").read_text()))
    assert cdef == set(features), f"build_sigil.py declares {sorted(cdef)}, sigil.h {sorted(features)}"

    go = {c: g for g, c in re.findall(r"\bFeature(\w+)\s+uint32 = C\.SIGIL_FEATURE_(\w+)", GO.read_text())}
    assert set(go) == set(features), f"Go Feature* constants {go} disagree with sigil.h {sorted(features)}"
    for c_name, go_name in go.items():
        assert go_name.lower() == c_name.replace("_", "").lower(), f"Go Feature{go_name} holds SIGIL_FEATURE_{c_name}"

    kotlin = {name: int(value) for name, value in re.findall(r"const val FEATURE_(\w+) = (\d+)", KOTLIN.read_text())}
    assert kotlin == features, f"Kotlin FEATURE_* {kotlin} disagrees with sigil.h {features}"

    cli = dict(re.findall(r'\{ SIGIL_FEATURE_(\w+), "([^"]+)" \}', CLI.read_text()))
    assert set(cli) == set(features), f"cli features_to_str names {sorted(cli)}, sigil.h {sorted(features)}"
    for name, string in cli.items():
        assert string == _canonical_string(name), f"cli names SIGIL_FEATURE_{name} {string!r}"


def test_every_error_code_has_an_error_in_each_binding():
    """A code with no mapping reaches Python as the bare base class and Go as
    a formatted number, so a caller can't match on it."""
    codes = re.findall(r"#define SIGIL_ERR_(\w+)\s+(-\d+)", HEADER.read_text())
    assert codes, "no SIGIL_ERR_* codes in sigil.h"
    py = PY_INIT.read_text()
    go = GO.read_text()
    kotlin = KOTLIN.read_text()
    py_map = dict(re.findall(r"lib\.SIGIL_ERR_(\w+):\s*Sigil(\w+)Error", py))
    go_map = dict(re.findall(r"case C\.SIGIL_ERR_(\w+):\s*return Err(\w+)", go))
    cli_map = dict(re.findall(r'case SIGIL_ERR_(\w+):\s*return "(\w+)";', CLI.read_text()))
    for code, value in codes:
        assert cli_map.get(code) == code.lower(), f"the CLI names SIGIL_ERR_{code} {cli_map.get(code)!r}"
        assert f"lib.SIGIL_ERR_{code}:" in py, f"_ERROR_CLASSES lacks SIGIL_ERR_{code}"
        assert f"case C.SIGIL_ERR_{code}:" in go, f"errFromCode lacks SIGIL_ERR_{code}"
        # Each code maps to the error named for it, so a caller matching one
        # error never catches another code.
        want = code.replace("_", "").lower()
        assert py_map.get(code, "").lower() == want, f"SIGIL_ERR_{code} maps to Sigil{py_map.get(code)}Error"
        assert go_map.get(code, "").lower() == want, f"SIGIL_ERR_{code} maps to Err{go_map.get(code)}"
        assert f"const val {code} = {value}" in kotlin, f"SigilException lacks {code} = {value}"


def _jni_exception_thrown_on_failure() -> bool:
    return "throw_sigil(env, rc)" in JNI.read_text()


def _binding_sources() -> dict[str, str]:
    return {
        "kotlin": KOTLIN.read_text(),
        "python": PY_INIT.read_text(),
        "go": GO.read_text(),
        "dart": _dart_source(),
    }


def _assert_each_binding_has(table: dict[str, tuple[str, ...]], what: str) -> None:
    sources = _binding_sources()
    for operation, names in table.items():
        assert len(names) == len(LANGUAGES), f"{what} {operation!r} names {len(names)} bindings"
        for language, name in zip(LANGUAGES, names):
            assert name in sources[language], f"{language} binding lacks {what} {operation!r} ({name})"


def test_every_binding_exposes_every_operation():
    _assert_each_binding_has(_API_SURFACE, "operation")


def test_every_binding_takes_every_extract_option():
    _assert_each_binding_has(_EXTRACT_OPTIONS, "extract option")


def test_every_binding_returns_every_result_field():
    _assert_each_binding_has(_RESULT_FIELDS, "result field")


def test_every_binding_returns_every_save_unit_field():
    _assert_each_binding_has(_UNIT_FIELDS, "save unit field")


def test_every_binding_carries_every_sync_field():
    _assert_each_binding_has(_SYNC_FIELDS, "sync field")


def test_every_listing_lists_the_save_root_to_the_same_depth():
    """A Switch save sits under nand/user/save/0000000000000000/<profile>/<title>/ and keeps its
    own folders below that, Hades three deep; a listing that goes less deep loses them. The C save
    folder lists for Python, Go, Dart and Kotlin's PosixFileAccess; Kotlin walks any other
    SigilFileAccess itself."""
    sources = {
        "kotlin": (r"SUBDIR_LIST_DEPTH\s*=\s*(\d+)", KOTLIN.read_text()),
        "c": (r"#define LIST_DEPTH\s+(\d+)", SAVE_FOLDER.read_text()),
    }
    for language, (pattern, text) in sources.items():
        match = re.search(pattern, text)
        assert match, f"{language} listing depth not found"
        assert int(match.group(1)) == 12, f"{language} lists {match.group(1)} levels deep"


def test_bindings_reach_a_real_folder_through_the_c_save_folder():
    """Python, Go and Dart list, read and write a save root through sigil_save_folder_open and
    sigil_sync_folder_open, so the rules for temporary files, links and paths leaving the root live
    in src/save_folder.c alone. Kotlin keeps its walker for a SigilFileAccess, since Android's
    DocumentsContract isn't a path API, and hands PosixFileAccess to the C save folder. The
    collect-to call writes the unit to a file the caller names, outside the save root, so its
    body is left out of the check."""
    opens = ("sigil_sync_folder_open", "sigil_save_folder_open")
    walkers = {
        "python": ("os.scandir(", "os.replace(", "os.rmdir(", "os.fsync("),
        "go": ("os.ReadDir(", "os.Rename(", "rename(", "fsync("),
        "dart": ("listSync(", "renameSync(", "deleteSync(", "createSync("),
    }
    unit_file_writers = {
        "python": r"\ndef collect_to\(.*?(?=\n(?:def |@|class ))",
        "go": r"\nfunc CollectTo\(.*?(?=\n(?:func |//|type ))",
        "dart": r"\nSigilSyncResult collectTo\(.*?(?=\n(?:///|[A-Za-z]))",
    }
    sources = _binding_sources()
    for language, pattern in unit_file_writers.items():
        sources[language], found = re.subn(pattern, "\n", sources[language], count=1, flags=re.DOTALL)
        assert found == 1, f"{language} binding's collect-to call not found"
    for language, markers in walkers.items():
        for call in opens:
            assert call in sources[language], f"{language} binding doesn't call {call}"
        for marker in markers:
            assert marker not in sources[language], f"{language} binding walks or writes files itself ({marker})"
    jni = JNI.read_text()
    for call in opens:
        assert call in jni, f"sigil_jni.c doesn't call {call} for PosixFileAccess"
    assert "if (fileAccess === PosixFileAccess) return nativeListSaveRoot(" in sources["kotlin"]


def _keep_rule_patterns() -> list[re.Pattern[str]]:
    patterns = []
    for name in re.findall(r"^-keep\s+class\s+([\w.$*]+)", KEEP_RULES.read_text(), re.MULTILINE):
        regex = re.escape(name).replace(r"\*\*", r"[\w.$]+").replace(r"\*", r"[\w$]+")
        patterns.append(re.compile(rf"^{regex}$"))
    return patterns


def _jni_looked_up_classes() -> set[str]:
    names = re.findall(r'(?:FindClass|global_class)\(env,\s*"(com/nendo/sigil/[\w$/]+)"', JNI.read_text())
    return {n.replace("/", ".") for n in names}


def _kotlin_binding_classes() -> set[str]:
    text = KOTLIN.read_text()
    names = set(re.findall(r"^(?:data |enum )?class (\w+)", text, re.MULTILINE))
    names |= set(re.findall(r"^object (\w+)", text, re.MULTILINE))
    return {f"com.nendo.sigil.{n}" for n in names}


def test_keep_rules_cover_every_class_the_jni_looks_up():
    """v2.15.0 shipped without a keep rule for SigilSaveMember; R8 renamed it,
    FindClass failed, and the app crash-looped on every start (#429)."""
    patterns = _keep_rule_patterns()
    assert patterns, "no -keep class rules in consumer-rules.pro"
    for name in sorted(_jni_looked_up_classes() | _kotlin_binding_classes()):
        assert any(p.match(name) for p in patterns), f"consumer-rules.pro does not keep {name}"


def test_jni_never_stacks_a_lookup_on_a_pending_exception():
    """The second FindClass after a failed one is what turns a missing class into
    a SIGABRT; every lookup goes through the clearing helpers."""
    text = JNI.read_text()
    raw = re.findall(r"\(\*env\)->FindClass\(env,\s*\"([^\"]+)\"", text)
    assert all(n in ("java/lang/IllegalStateException", "java/lang/String") for n in raw), (
        f"direct FindClass on {raw}; use global_class/find_class"
    )
    assert "ExceptionClear" in text


def test_every_binding_reports_the_c_error_code():
    sources = _binding_sources()
    assert re.search(r"class SigilException\(\s*val code: Int", sources["kotlin"])
    assert _jni_exception_thrown_on_failure()
    assert "self.code = code" in sources["python"]
    assert "func errFromCode(rc C.int) error" in sources["go"]
    assert re.search(r"class SigilException implements Exception \{\s*SigilException\(this\.code,", sources["dart"])


def _lower_camel(c_name: str) -> str:
    """FOLDER_EXACT -> folderExact, GBA_FLASH1M -> gbaFlash1m: a C name as the Dart binding spells it."""
    first, *rest = c_name.lower().split("_")
    return first + "".join(part.capitalize() for part in rest)


def _dart_enum(name: str, prefix: str) -> dict[str, str]:
    """The Dart enum's values, by the C constant each takes its code from."""
    block = re.search(rf"enum {name} \{{(.*?)\n\}}", _dart_source(), re.DOTALL)
    assert block, f"Dart enum {name} not found"
    pairs = re.findall(rf"(\w+)\(\w+\.{prefix}_(\w+)\)", block.group(1))
    assert pairs, f"no {prefix}_* values in Dart {name}"
    return {c_name: dart_name for dart_name, c_name in pairs}


def _c_enum_names_in(source: Path, enum: str, prefix: str) -> list[str]:
    block = re.search(rf"typedef enum\s*\{{(.*?)\}}\s*{enum};", source.read_text(), re.DOTALL)
    assert block, f"{enum} not found in {source.name}"
    return re.findall(rf"{prefix}_(\w+)", block.group(1))


def _c_enum_names(enum: str, prefix: str) -> list[str]:
    return _c_enum_names_in(HEADER, enum, prefix)


@pytest.mark.parametrize(
    "dart_enum, c_enum, prefix",
    [
        ("SigilSource", "sigil_source", "SIGIL_SOURCE"),
        ("SigilUsage", "sigil_usage", "SIGIL_USAGE"),
        ("SigilSaveShape", "sigil_save_shape", "SIGIL_SAVE_SHAPE"),
        ("SigilSaveRole", "sigil_save_role", "SIGIL_SAVE_ROLE"),
        ("SigilSaveArea", "sigil_save_area", "SIGIL_SAVE_AREA"),
        ("SigilCardFormat", "sigil_card_format", "SIGIL_CARD_FORMAT"),
        ("SigilCardDamage", "sigil_card_damage", "SIGIL_CARD_DAMAGE"),
    ],
)
def test_dart_enums_take_every_c_value(dart_enum, c_enum, prefix):
    """The Dart enums read each code from the C constant ffigen generated, so a value added in C and
    missed in Dart reads back as the enum's fallback."""
    dart = _dart_enum(dart_enum, prefix)
    assert sorted(dart) == sorted(_c_enum_names(c_enum, prefix)), f"{dart_enum} covers {sorted(dart)}"
    for c_name, dart_name in dart.items():
        assert dart_name == _lower_camel(c_name), f"{dart_enum}.{dart_name} takes {prefix}_{c_name}"


def test_every_binding_names_every_platform():
    """Kotlin and Dart pass platforms as slugs, which sigil.c's slug table names; Python and Go take
    the values from the C enum, which cffi knows only when build_sigil.py declares it. A platform
    added in C and missed in one of them can't be named there."""
    platforms = _c_enum_names("sigil_platform", "SIGIL_PLATFORM")
    slugs = set(re.findall(r"\{ SIGIL_PLATFORM_(\w+),\s*\"", (ROOT / "src" / "sigil.c").read_text()))
    assert slugs == set(platforms), f"sigil.c slugs cover {sorted(slugs)}, sigil.h {sorted(platforms)}"
    cdef = _c_enum_names_in(ROOT / "bindings" / "python" / "build_sigil.py", "sigil_platform", "SIGIL_PLATFORM")
    assert cdef == platforms, f"build_sigil.py declares {cdef}, sigil.h {platforms}"
    go = re.findall(r"\bPlatform\w+\s+Platform = C\.SIGIL_PLATFORM_(\w+)", GO.read_text())
    assert go == platforms, f"Go Platform* constants {go} disagree with sigil.h {platforms}"
    dart = re.findall(r"static const SIGIL_PLATFORM_(\w+) = \d+;", DART_GENERATED.read_text())
    assert dart == platforms, f"bindings.g.dart {dart} disagrees with sigil.h {platforms}; run ffigen in bindings/dart"


def test_dart_names_every_feature_bit():
    dart = {c: d for d, c in re.findall(r"const int feature(\w+) = SIGIL_FEATURE_(\w+);", _dart_source())}
    assert sorted(dart) == sorted(_c_features()), f"Dart feature* constants cover {sorted(dart)}"
    for c_name, dart_name in dart.items():
        assert dart_name[0].lower() + dart_name[1:] == _lower_camel(c_name), f"feature{dart_name} holds SIGIL_FEATURE_{c_name}"


def test_dart_maps_every_error_code_to_its_exception():
    codes = re.findall(r"#define SIGIL_ERR_(\w+)\s+-\d+", HEADER.read_text())
    dart = dict(re.findall(r"SIGIL_ERR_(\w+) =>\s*Sigil(\w+)Exception\(", _dart_source()))
    assert sorted(dart) == sorted(codes), f"Dart maps {sorted(dart)}"
    for code, name in dart.items():
        assert name.lower() == code.replace("_", "").lower(), f"SIGIL_ERR_{code} throws Sigil{name}Exception"


def _c_struct_fields(text: str, struct: str) -> list[str]:
    block = re.search(rf"typedef struct \{{((?:(?!typedef struct).)*?)\}} {struct};", text, re.DOTALL)
    assert block, f"{struct} not found"
    body = re.sub(r"/\*.*?\*/", "", block.group(1), flags=re.DOTALL)
    return [re.findall(r"(\w+)(?:\[[^\]]*\])?\s*$", decl.strip())[0] for decl in body.split(";") if decl.strip()]


def test_the_sync_request_has_the_header_fields_in_every_mirror():
    """build_sigil.py and bindings.g.dart restate sigil_sync_request; a field the header adds and a
    mirror lacks makes the binding's struct shorter than the one sigil reads, so sigil reads the
    missing callback (rename) from past its end."""
    header = _c_struct_fields(HEADER.read_text(), "sigil_sync_request")
    cdef = _c_struct_fields((ROOT / "bindings" / "python" / "build_sigil.py").read_text(), "sigil_sync_request")
    assert cdef == header, f"build_sigil.py declares {cdef}, sigil.h {header}"
    dart = re.search(r"final class sigil_sync_request extends ffi\.Struct \{(.*?)\n\}", DART_GENERATED.read_text(), re.DOTALL)
    assert dart, "sigil_sync_request not in bindings.g.dart"
    dart_fields = re.findall(r"external [\w.<>]+ (\w+);", dart.group(1))
    assert dart_fields == header, f"bindings.g.dart declares {dart_fields}, sigil.h {header}; run ffigen"


def test_dart_ffi_declarations_cover_the_header():
    """bindings.g.dart is ffigen's reading of sigil.h; a call added to the header without running
    ffigen again leaves Dart unable to make it."""
    generated = DART_GENERATED.read_text()
    calls = re.findall(r"SIGIL_API[^;]*?\b(sigil_\w+)\(", HEADER.read_text())
    assert calls, "no SIGIL_API calls parsed from sigil.h"
    for call in calls:
        assert f" {call}(" in generated, f"bindings.g.dart lacks {call}; run ffigen in bindings/dart"
