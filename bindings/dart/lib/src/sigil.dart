// SPDX-License-Identifier: MPL-2.0
import 'dart:ffi';
import 'dart:io';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'bindings.g.dart';
import 'files.dart';
import 'library.dart';
import 'types.dart';

const _pathCap = 4096;

/// The version of the sigil C library.
String version() => readString(sigil.sigil_version());

/// The platform a slug names (aliases accepted), as the C enum value, or 0
/// (auto) for a slug sigil doesn't know.
int platformFromSlug(String slug) => using((arena) => sigil.sigil_platform_from_slug(arena.string(slug)));

/// The canonical slug of a platform value; "auto" for one sigil doesn't know.
String platformToSlug(int platform) => readString(sigil.sigil_platform_to_slug(platform));

SigilException _error(int code,
    {String problem = '', List<SigilProfile> profiles = const [], int blocksShort = 0, Uint8List? state}) {
  final message = readString(sigil.sigil_strerror(code));
  return switch (code) {
    SIGIL_ERR_INVALID_ARG => SigilInvalidArgException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_IO => SigilIoException(code, message, problem: problem, profiles: profiles, state: state),
    SIGIL_ERR_UNKNOWN_PLATFORM => SigilUnknownPlatformException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_UNSUPPORTED_FORMAT =>
      SigilUnsupportedFormatException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_NOT_FOUND => SigilNotFoundException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_NEEDS_KEY => SigilNeedsKeyException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_CRYPTO => SigilCryptoException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_OOM => SigilOomException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_CONFLICT => SigilConflictException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_EXISTS => SigilExistsException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_NO_SPACE =>
      SigilNoSpaceException(code, message, problem: problem, profiles: profiles, blocksShort: blocksShort),
    SIGIL_ERR_UNCOLLECTED => SigilUncollectedException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_DAMAGED => SigilDamagedException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_REGION => SigilRegionException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_NO_TARGET => SigilNoTargetException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_AMBIGUOUS => SigilAmbiguousException(code, message, problem: problem, profiles: profiles),
    SIGIL_ERR_KEYS_INCOMPATIBLE => SigilKeysIncompatibleException(code, message, problem: problem, profiles: profiles),
    _ => SigilException(code, message, problem: problem, profiles: profiles),
  };
}

void _check(int rc) {
  if (rc != SIGIL_OK) throw _error(rc);
}

/// Reads the 32-byte Switch header key from a prod.keys file.
Uint8List loadHeaderKeyFromProdKeys(String path) => using((arena) {
      final out = arena<Uint8>(32);
      _check(sigil.sigil_load_header_key_from_prod_keys(arena.string(path), out));
      return Uint8List.fromList(out.asTypedList(32));
    });

/// Extracts the title id from a ROM file. [platform] is a slug ("ps2",
/// "switch", ...); "auto" sniffs the file extension, and a bare .iso or
/// .zip needs one. When the binary gives nothing, the file name is scanned
/// unless [filenameFallback] is false; [SigilResult.source] reports which.
/// [headerKey] wins over [prodKeysText], which wins over [prodKeysPath].
/// An .m3u playlist of a disc platform gives its first disc's result.
/// docs/quickstart-guides/dart.md defines every input.
SigilResult extract(
  String path, {
  String platform = 'auto',
  String? prodKeysPath,
  String? prodKeysText,
  Uint8List? headerKey,
  bool filenameFallback = true,
  bool allow3dsHomebrew = false,
}) =>
    using((arena) {
      final options =
          _extractOptions(arena, prodKeysPath, prodKeysText, headerKey, filenameFallback, allow3dsHomebrew);
      final result = arena<sigil_result>();
      result.ref.struct_version = SIGIL_RESULT_V7;
      _check(sigil.sigil_extract_from_path(arena.string(path), platformFromSlug(platform), options, result));
      return _resultOf(result.ref);
    });

/// One result per disc an .m3u playlist lists, in its order, and one result
/// for any other path. The first is what [extract] gives, and its exception
/// is thrown. A later disc that can't be read gives a result with platform
/// "auto" and every id empty. Pass every non-empty [SigilResult.titleId] in
/// `gameIds`.
List<SigilResult> extractDiscs(
  String path, {
  String platform = 'auto',
  String? prodKeysPath,
  String? prodKeysText,
  Uint8List? headerKey,
  bool filenameFallback = true,
  bool allow3dsHomebrew = false,
}) =>
    using((arena) {
      final options =
          _extractOptions(arena, prodKeysPath, prodKeysText, headerKey, filenameFallback, allow3dsHomebrew);
      final out = arena<Pointer<sigil_result>>();
      final count = arena<Size>();
      _check(sigil.sigil_extract_discs(arena.string(path), platformFromSlug(platform), options, out, count));
      try {
        return [
          for (var i = 0; i < count.value; i++) _resultOf(out.value[i]),
        ];
      } finally {
        sigil.sigil_discs_free(out.value);
      }
    });

Pointer<sigil_options> _extractOptions(Arena arena, String? prodKeysPath, String? prodKeysText,
    Uint8List? headerKey, bool filenameFallback, bool allow3dsHomebrew) {
  final options = arena<sigil_options>();
  options.ref.struct_version = SIGIL_OPTIONS_V1;
  options.ref.flags = (filenameFallback ? SIGIL_FLAG_FILENAME_FALLBACK : 0) |
      (allow3dsHomebrew ? SIGIL_FLAG_3DS_ALLOW_HOMEBREW : 0);
  if (headerKey != null || prodKeysPath != null || prodKeysText != null) {
    final support = arena<sigil_support>();
    support.ref.struct_version = SIGIL_SUPPORT_V1;
    if (headerKey != null) {
      if (headerKey.length != 32) {
        throw ArgumentError.value(headerKey.length, 'headerKey', 'must be 32 bytes');
      }
      support.ref.switch_header_key = arena.bytes(headerKey);
    }
    if (prodKeysPath != null) support.ref.switch_prod_keys_path = arena.string(prodKeysPath);
    if (prodKeysText != null) {
      final text = prodKeysText.toNativeUtf8(allocator: arena);
      support.ref.switch_prod_keys_text = text.cast();
      support.ref.switch_prod_keys_text_len = text.length;
    }
    options.ref.support = support;
  }
  return options;
}

/// The result for a game whose id is already known, such as a library's
/// stored serial. [gameId] is the whole id in the form a file name carries it
/// ("SLUS-20152", "ULUS10064", a 16-hex title id), or for Saturn and Sega CD
/// the [SigilResult.titleId] their disc gives, as written ("T-17701G",
/// "G-6005-00"); [SigilResult.source] is
/// [SigilSource.id]. Throws [SigilNotFoundException] for an id the platform's
/// pattern doesn't read in full, [SigilUnknownPlatformException] for "auto".
SigilResult resultFromId(String platform, String gameId) => using((arena) {
      final result = arena<sigil_result>();
      result.ref.struct_version = SIGIL_RESULT_V7;
      _check(sigil.sigil_result_from_id(platformFromSlug(platform), arena.string(gameId), result));
      return _resultOf(result.ref);
    });

SigilResult _resultOf(sigil_result r) => SigilResult(
        titleId: readChars(r.title_id, 32),
        rawSerial: readChars(r.raw_serial, 32),
        saveId: readChars(r.save_id, 32),
        platformSlug: platformToSlug(r.platform),
        source: SigilSource.fromCode(r.source),
        usage: SigilUsage.fromCode(r.usage),
        experimental: r.experimental != 0,
        switchContentType: SigilSwitchContentType.fromCode(r.switch_content_type),
        titleVersion: r.title_version,
        features: r.features,
        n64Header: readChars(r.n64_header, 24),
        n64Md5: readChars(r.n64_md5, 33),
        n64Md5N64: readChars(r.n64_md5_n64, 33),
        n64Sha256: readChars(r.n64_sha256, 65),
        n64Gopher64Name: readChars(r.n64_gopher64_name, 24),
        xboxSignatureKey: readChars(r.xbox_signature_key, 33),
        headerTitle: readChars(r.header_title, 129),
        genesisRamType: r.genesis_ram_type,
        genesisRamStart: r.genesis_ram_start,
        genesisRamEnd: r.genesis_ram_end,
        discNumber: r.disc_number,
        discCount: r.disc_count,
      );

/// The base name RetroArch names save files after; docs/save-units.md,
/// "Stem".
String contentStem(String contentPath) => using((arena) {
      final out = arena<Char>(SIGIL_SAVE_ENTRY_MAX);
      sigil.sigil_content_stem(arena.string(contentPath), out, SIGIL_SAVE_ENTRY_MAX);
      return readString(out, SIGIL_SAVE_ENTRY_MAX);
    });

/// The layout rows for [platform] (a slug, aliases accepted), or every row
/// when it is null: the libretro default row first, then each row limited to
/// that platform and each row that applies to any.
List<SigilLayout> layouts([String? platform]) => using((arena) {
      final out = arena<Pointer<sigil_layout_info>>();
      final count = arena<Size>();
      _check(sigil.sigil_layouts(arena.stringOrNull(platform), out, count));
      try {
        return [
          for (var i = 0; i < count.value; i++) _layout(out.value[i]),
        ];
      } finally {
        sigil.sigil_layouts_free(out.value);
      }
    });

SigilLayout _layout(sigil_layout_info info) => SigilLayout(
      id: readChars(info.id, 64),
      platform: readChars(info.platform, 16),
      options: [
        for (var i = 0; i < info.option_count; i++)
          SigilLayoutOption(
            key: readChars(info.options[i].key, 64),
            values: [for (var j = 0; j < info.options[i].value_count; j++) readChars(info.options[i].values[j], 32)],
            defaultValue: readChars(info.options[i].default_value, 32),
          ),
      ],
      regionOption: readChars(info.region_option, 64),
      profiles: info.profiles != 0,
      needsExisting: info.needs_existing != 0,
    );

/// On a layout with profiles, the emulator's base folder for [path] and the
/// profile folder [path] lies in ("" for none); collect and restore re-root
/// there themselves. On other layouts, [path] itself and "".
(String base, String profile) saveBase(String core, String path) => using((arena) {
      final base = arena<Char>(_pathCap);
      final profile = arena<Char>(SIGIL_PROFILE_ID_MAX);
      _check(
          sigil.sigil_save_base(arena.string(core), arena.string(path), base, _pathCap, profile, SIGIL_PROFILE_ID_MAX));
      return (readString(base, _pathCap), readString(profile, SIGIL_PROFILE_ID_MAX));
    });

/// The folder to list and write under for [saveRoot], and the profile: one
/// given wins over the one [saveRoot] lies in.
(String, String?) _rooted(String core, String saveRoot, String? profile) {
  final (base, implied) = saveBase(core, saveRoot);
  return (base, profile ?? (implied.isEmpty ? null : implied));
}

/// The profiles the emulator lists around [saveRoot], for asking the user
/// which one they play as when collect or restore threw
/// [SigilAmbiguousException]. Throws [SigilUnsupportedFormatException] for a
/// core whose saves aren't kept per profile.
List<SigilProfile> listProfiles(String core, String saveRoot) {
  final (root, _) = _rooted(core, saveRoot, null);
  return using((arena) {
    final request = arena<sigil_save_request>();
    request.ref
      ..struct_version = SIGIL_SAVE_REQUEST_V1
      ..layout = arena.string(core);
    final folder = _SaveFolder.open(root, request);
    try {
      final out = arena<Pointer<sigil_save_profile>>();
      final count = arena<Size>();
      _check(sigil.sigil_save_profiles(request, out, count));
      try {
        return _profiles(out.value, count.value);
      } finally {
        sigil.sigil_save_profiles_free(out.value);
      }
    } finally {
      folder.close();
    }
  });
}

/// A folder opened as a save root by sigil_save_folder_open or
/// sigil_sync_folder_open: they list it into a request that holds no listing
/// and fill the callbacks that read and write it. The listing and callbacks
/// stay valid until [close].
class _SaveFolder {
  _SaveFolder._(this._folder);

  final Pointer<sigil_save_folder> _folder;

  static _SaveFolder open(String root, Pointer<sigil_save_request> request) => using((arena) {
        final out = arena<Pointer<sigil_save_folder>>();
        _check(sigil.sigil_save_folder_open(arena.string(root), request, out));
        return _SaveFolder._(out.value);
      });

  static _SaveFolder openSync(String root, Pointer<sigil_sync_request> request) => using((arena) {
        final out = arena<Pointer<sigil_save_folder>>();
        _check(sigil.sigil_sync_folder_open(arena.string(root), request, out));
        return _SaveFolder._(out.value);
      });

  void close() => sigil.sigil_save_folder_free(_folder);
}

/// Root-relative paths of the files directly in [root] plus those under the
/// layout's subfolders, twelve levels deep. On a layout with profiles whose
/// base sits below [root], the subfolders under each such base. A symbolic
/// link leading outside [root] is left out; sigil.h, "Save folders", has the
/// rules.
List<String> listSaveRoot(String root, String core) => using((arena) {
      final request = arena<sigil_save_request>();
      request.ref
        ..struct_version = SIGIL_SAVE_REQUEST_V1
        ..layout = arena.string(core);
      final folder = _SaveFolder.open(root, request);
      try {
        return [for (var i = 0; i < request.ref.listing_count; i++) readString(request.ref.listing[i])];
      } finally {
        folder.close();
      }
    });

List<SigilProfile> _profiles(Pointer<sigil_save_profile> profiles, int count) => [
      for (var i = 0; i < count; i++)
        SigilProfile(
          id: readChars(profiles[i].id, SIGIL_PROFILE_ID_MAX),
          name: readChars(profiles[i].name, SIGIL_PROFILE_NAME_MAX),
        ),
    ];

List<SigilSaveAlternate> _alternates(Pointer<sigil_save_alternate> alternates, int count) => [
      for (var i = 0; i < count; i++)
        SigilSaveAlternate(
          path: readChars(alternates[i].path, SIGIL_SAVE_PATH_MAX),
          shared: alternates[i].shared != 0,
          options: {
            for (var j = 0; j < alternates[i].option_count; j++)
              readString(alternates[i].options[j].key): readString(alternates[i].options[j].value),
          },
        ),
    ];

List<SigilSaveMember> _members(Pointer<sigil_save_member> members, int count) => [
      for (var i = 0; i < count; i++)
        SigilSaveMember(
          path: readChars(members[i].path, SIGIL_SAVE_PATH_MAX),
          entry: readChars(members[i].entry, SIGIL_SAVE_ENTRY_MAX),
          role: SigilSaveRole.fromCode(members[i].role),
          present: members[i].present != 0,
          area: SigilSaveArea.fromCode(members[i].area),
        ),
    ];

/// `count` strings of `width` bytes each, laid out as C's `char (*)[width]`,
/// which ffigen types as a pointer to pointers.
List<String> _fixedStrings(
  Pointer<Pointer<Char>> array,
  int count,
  int width, [
  String Function(Pointer<Char>, int) read = readString,
]) {
  final base = array.cast<Char>();
  return [for (var i = 0; i < count; i++) read(base + i * width, width)];
}

/// Fills [request] for [game] running under [core]; every buffer it points
/// at belongs to [arena]. A null [listing] leaves the listing to the save
/// folder that opens [root].
void _fillSaveRequest(
  Arena arena,
  sigil_save_request request,
  SigilResult game,
  String core,
  String contentPath,
  List<String>? listing,
  Map<String, String>? options,
  String? root,
  String? profile,
) {
  final result = arena<sigil_result>();
  result.ref
    ..struct_version = SIGIL_RESULT_V7
    ..platform = game.platformSlug.isEmpty ? sigil_platform.SIGIL_PLATFORM_AUTO : platformFromSlug(game.platformSlug)
    ..features = game.features;
  writeChars(result.ref.title_id, 32, game.titleId);
  writeChars(result.ref.raw_serial, 32, game.rawSerial);
  writeChars(result.ref.save_id, 32, game.saveId);
  writeChars(result.ref.n64_header, 24, game.n64Header);
  writeChars(result.ref.n64_md5, 33, game.n64Md5);
  writeChars(result.ref.n64_md5_n64, 33, game.n64Md5N64);
  writeChars(result.ref.n64_sha256, 65, game.n64Sha256);
  writeChars(result.ref.n64_gopher64_name, 24, game.n64Gopher64Name);
  writeChars(result.ref.xbox_signature_key, 33, game.xboxSignatureKey);
  writeChars(result.ref.header_title, 129, game.headerTitle);
  result.ref
    ..genesis_ram_type = game.genesisRamType
    ..genesis_ram_start = game.genesisRamStart
    ..genesis_ram_end = game.genesisRamEnd;

  final entries = (options ?? const {}).entries.toList();
  final optionArray = arena<sigil_save_option>(entries.isEmpty ? 1 : entries.length);
  for (var i = 0; i < entries.length; i++) {
    optionArray[i]
      ..key = arena.string(entries[i].key)
      ..value = arena.string(entries[i].value);
  }

  request
    ..struct_version = SIGIL_SAVE_REQUEST_V1
    ..layout = arena.string(core)
    ..platform = game.platformSlug.isEmpty ? nullptr : arena.string(game.platformSlug)
    ..content_path = arena.string(contentPath)
    ..result = result
    ..features = game.features
    ..options = optionArray
    ..option_count = entries.length
    ..root_path = arena.stringOrNull(root)
    ..profile = arena.stringOrNull(profile)
    ..n64_goodname = game.n64Goodname.isEmpty ? nullptr : arena.string(game.n64Goodname);
  if (listing != null) {
    request
      ..listing = arena.strings(listing)
      ..listing_count = listing.length;
  }
}

/// The files under a save root that belong to [game] when [core] runs
/// [contentPath]. No save is read; on a layout with profiles the emulator's
/// profile list is, when [saveRoot] is given, and the hashes are filled.
/// [listing] (root-relative paths) replaces listing [saveRoot].
/// docs/quickstart-guides/dart.md defines every input.
SigilSaveUnit locateSaves(
  SigilResult game,
  String core,
  String contentPath, {
  String? saveRoot,
  List<String>? listing,
  Map<String, String>? options,
  String? profile,
}) {
  String? root;
  if (saveRoot != null) (root, profile) = _rooted(core, saveRoot, profile);
  final files = listing ?? (root == null ? const <String>[] : null);
  return using((arena) {
    final request = arena<sigil_save_request>();
    _fillSaveRequest(arena, request.ref, game, core, contentPath, files, options, root, profile);
    final folder = root != null ? _SaveFolder.open(root, request) : null;
    try {
      if (layoutTop(core) == null) request.ref.open = nullptr;
      final out = arena<Pointer<sigil_save_unit>>();
      _check(sigil.sigil_save_resolve(request, out));
      final unit = out.value.ref;
      try {
        return SigilSaveUnit(
          key: readChars(unit.key, SIGIL_SAVE_ENTRY_MAX),
          shape: SigilSaveShape.fromCode(unit.shape),
          members: _members(unit.members, unit.member_count),
          expected: _members(unit.expected, unit.expected_count),
          unkeyed: _fixedStrings(unit.unkeyed, unit.unkeyed_count, SIGIL_SAVE_PATH_MAX),
          artifact: readChars(unit.artifact, SIGIL_SAVE_ENTRY_MAX),
          contentHash: readChars(unit.content_hash, 33),
          identityHash: readChars(unit.identity_hash, 33),
          alternates: _alternates(unit.alternates, unit.alternate_count),
        );
      } finally {
        sigil.sigil_save_unit_free(out.value);
      }
    } finally {
      folder?.close();
    }
  });
}

/// [saves] with [SigilSaveUnit.contentHash] and [SigilSaveUnit.identityHash]
/// computed from the files under [saveRoot]. Throws [SigilIoException] when a
/// member can't be opened.
SigilSaveUnit hashSaves(SigilSaveUnit saves, String saveRoot) {
  if (saves.members.isEmpty) return saves;
  return using((arena) {
    final members = arena<sigil_save_member>(saves.members.length);
    for (var i = 0; i < saves.members.length; i++) {
      writeChars(members[i].path, SIGIL_SAVE_PATH_MAX, saves.members[i].path);
      writeChars(members[i].entry, SIGIL_SAVE_ENTRY_MAX, saves.members[i].entry);
      members[i]
        ..role = saves.members[i].role.code
        ..present = 1;
    }
    final unit = arena<sigil_save_unit>();
    unit.ref
      ..struct_version = SIGIL_SAVE_UNIT_V1
      ..shape = saves.shape.code
      ..members = members
      ..member_count = saves.members.length;
    writeChars(unit.ref.key, SIGIL_SAVE_ENTRY_MAX, saves.key);
    final request = arena<sigil_save_request>();
    request.ref
      ..struct_version = SIGIL_SAVE_REQUEST_V1
      ..listing = arena.strings(const []);
    final folder = _SaveFolder.open(saveRoot, request);
    try {
      _check(sigil.sigil_save_hash(unit, request.ref.open, request.ref.open_ctx));
    } finally {
      folder.close();
    }
    return saves.withHashes(readChars(unit.ref.content_hash, 33), readChars(unit.ref.identity_hash, 33));
  });
}

/// The identity hash collect and restore give [unit], a unit as RomM stores
/// it, for a game on [platform] (gb or gbc) whose ROM has the `feature*`
/// bits [features].
String unitIdentity(String platform, int features, Uint8List unit) => using((arena) {
      final out = arena<Char>(33);
      _check(sigil.sigil_unit_identity(arena.string(platform), features, arena.bytes(unit), unit.length, out));
      return readString(out, 33);
    });

/// Runs one collect or restore on a filled request.
typedef _SyncCall = int Function(
    Arena arena, Pointer<sigil_sync_request> request, Pointer<Pointer<sigil_sync_result>> out);

SigilSyncResult _sync(
  _SyncCall call,
  SigilResult game,
  String core,
  String contentPath,
  String saveRoot, {
  required List<String>? listing,
  required Map<String, String>? options,
  required List<String> gameIds,
  required Uint8List? state,
  required bool overwriteLocal,
  required List<String> claimed,
  required List<SigilCompanion> companions,
  required bool repair,
  required String? profile,
  required bool writesParts,
  String? unitName,
}) {
  final (root, picked) = _rooted(core, saveRoot, profile);
  return using((arena) {
    final request = arena<sigil_sync_request>();
    final r = request.ref;
    r.struct_version = SIGIL_SYNC_REQUEST_V5;
    _fillSaveRequest(arena, r.save, game, core, contentPath, listing, options, root, picked);
    final folder = _SaveFolder.openSync(root, request);
    try {
      if (unitName != null && unitName.isNotEmpty) r.unit_name = arena.string(unitName);
      r
        ..game_ids = arena.strings(gameIds)
        ..game_id_count = gameIds.length
        ..claimed = arena.names(claimed)
        ..claimed_count = claimed.length
        ..overwrite_local = overwriteLocal ? 1 : 0
        ..repair = repair ? 1 : 0;
      if (companions.isNotEmpty) {
        final array = arena<sigil_sync_companion>(companions.length);
        for (var i = 0; i < companions.length; i++) {
          array[i]
            ..game_ids = arena.strings(companions[i].gameIds)
            ..game_id_count = companions[i].gameIds.length;
        }
        r
          ..companions = array
          ..companion_count = companions.length;
      }
      if (state != null && state.isNotEmpty) {
        r
          ..state = arena.bytes(state)
          ..state_len = state.length;
      }
      if (!writesParts) r.write_at = nullptr;

      final out = arena<Pointer<sigil_sync_result>>();
      final rc = call(arena, request, out);
      final result = out.value;
      try {
        if (rc != SIGIL_OK) {
          if (result == nullptr) throw _error(rc);
          throw _error(
            rc,
            problem: readNameChars(result.ref.problem, SIGIL_SAVE_PATH_MAX),
            profiles: _profiles(result.ref.profiles, result.ref.profile_count),
            blocksShort: result.ref.blocks_short,
            state: copyBytes(result.ref.state, result.ref.state_len),
          );
        }
        final s = result.ref;
        return SigilSyncResult(
          artifact: readChars(s.artifact, SIGIL_SAVE_ENTRY_MAX),
          shape: SigilSaveShape.fromCode(s.shape),
          data: copyBytes(s.data, s.len),
          contentHash: readChars(s.content_hash, 33),
          identityHash: readChars(s.identity_hash, 33),
          changed: s.changed != 0,
          state: copyBytes(s.state, s.state_len) ?? Uint8List(0),
          unowned: _fixedStrings(s.unowned, s.unowned_count, SIGIL_CARD_NAME_MAX, readName),
          unownedChanged: s.unowned_changed,
          restoreAgain: s.restore_again != 0,
          otherIds: [
            for (var i = 0; i < s.other_id_count; i++)
              SigilOtherId(id: readChars(s.other_ids[i].id, SIGIL_CARD_OWNER_MAX), saves: s.other_ids[i].saves),
          ],
          profiles: _profiles(s.profiles, s.profile_count),
          profile: readChars(s.profile, SIGIL_PROFILE_ID_MAX),
          alternates: _alternates(s.alternates, s.alternate_count),
          hardcoreMarker: s.hardcore_marker != 0,
          makerProfile: readChars(s.maker_profile, SIGIL_PROFILE_ID_MAX),
          unitSize: s.unit_size,
        );
      } finally {
        if (result != nullptr) sigil.sigil_sync_result_free(result);
      }
    } finally {
      folder.close();
    }
  });
}

/// [game]'s saves under [saveRoot] gathered into the unit that travels to
/// RomM, each companion's saves on a card carried beside them. Store the
/// returned state once the unit reached RomM. Throws [SigilDamagedException],
/// [SigilAmbiguousException], [SigilIoException] and
/// [SigilInvalidArgException] naming an option as [restore] does.
/// docs/quickstart-guides/dart.md defines every input.
///
/// The call blocks the isolate it runs on; run it in a background isolate
/// (`Isolate.run`) from a Flutter UI.
SigilSyncResult collect(
  SigilResult game,
  String core,
  String contentPath,
  String saveRoot, {
  List<String>? listing,
  Map<String, String>? options,
  List<String> gameIds = const [],
  Uint8List? state,
  List<String> claimed = const [],
  List<SigilCompanion> companions = const [],
  bool repair = false,
  String? profile,
}) =>
    _sync((arena, request, out) => sigil.sigil_collect(request, out), game, core, contentPath, saveRoot,
        listing: listing,
        options: options,
        gameIds: gameIds,
        state: state,
        overwriteLocal: false,
        claimed: claimed,
        companions: companions,
        repair: repair,
        profile: profile,
        writesParts: false);

/// The file a running [collectTo] writes the unit to. sigil calls the sink
/// on the calling thread, inside the collect, so one isolate has at most one.
RandomAccessFile? _unitFile;

int _unitFileWriteAt(Pointer<Void> ctx, int offset, Pointer<Void> data, int len) {
  try {
    _unitFile!
      ..setPositionSync(offset)
      ..writeFromSync(data.cast<Uint8>().asTypedList(len));
    return 0;
  } on FileSystemException {
    return -1;
  }
}

final _unitFileSink =
    Pointer.fromFunction<Int Function(Pointer<Void>, Uint64, Pointer<Void>, Size)>(_unitFileWriteAt, -1);

/// [collect], with the unit written to the file [into] instead of returned:
/// the file is created or emptied, and holds the unit, synced to storage,
/// once this returns; when this throws, [into] is deleted. A null [into]
/// reads and hashes the saves and writes nothing. The result's data is null
/// either way, and its unitSize is the unit's length. On a layout with
/// profiles no save file and no unit is held whole in memory. Throws what
/// [collect] throws, [SigilIoException] when [into] won't open or a write to
/// it fails, and [SigilUnsupportedFormatException] for a unit that would
/// reach 4 GiB or hold more than 65535 files.
///
/// The call blocks the isolate it runs on; run it in a background isolate
/// (`Isolate.run`) from a Flutter UI.
SigilSyncResult collectTo(
  String? into,
  SigilResult game,
  String core,
  String contentPath,
  String saveRoot, {
  List<String>? listing,
  Map<String, String>? options,
  List<String> gameIds = const [],
  Uint8List? state,
  List<String> claimed = const [],
  List<SigilCompanion> companions = const [],
  bool repair = false,
  String? profile,
}) {
  SigilSyncResult run(_SyncCall call) => _sync(call, game, core, contentPath, saveRoot,
      listing: listing,
      options: options,
      gameIds: gameIds,
      state: state,
      overwriteLocal: false,
      claimed: claimed,
      companions: companions,
      repair: repair,
      profile: profile,
      writesParts: false);

  if (into == null) return run((arena, request, out) => sigil.sigil_collect_to(request, nullptr, out));
  final RandomAccessFile file;
  try {
    file = File(into).openSync(mode: FileMode.writeOnly);
  } on FileSystemException {
    throw _error(SIGIL_ERR_IO);
  }
  void discard() {
    try {
      file.closeSync();
    } on FileSystemException {
      // The file was closed before the failure.
    }
    final written = File(into);
    if (written.existsSync()) written.deleteSync();
  }

  try {
    final result = run((arena, request, out) {
      final sink = arena<sigil_unit_sink>();
      sink.ref
        ..struct_version = SIGIL_UNIT_SINK_V1
        ..write_at = _unitFileSink
        ..ctx = nullptr;
      _unitFile = file;
      try {
        return sigil.sigil_collect_to(request, sink, out);
      } finally {
        _unitFile = null;
      }
    });
    file
      ..flushSync()
      ..closeSync();
    return result;
  } on FileSystemException {
    discard();
    throw _error(SIGIL_ERR_IO);
  } catch (_) {
    discard();
    rethrow;
  }
}

/// Puts [unit] back under [saveRoot] and reads it back. On a card platform a
/// save in the unit carrying another game's id is carried: written only where
/// no save of that id is there, and left out of the conflict check, whatever
/// [companions] lists. Files are written whole, each to a temporary file
/// beside it and read back; only once every file is written are they renamed
/// over their files, so a restore that fails changes none of them. A rename
/// that fails is [SigilIoException] naming the file, with a state to store:
/// the next collect then sets restoreAgain. With [writesParts], a file every
/// game's saves sit in (an
/// Xbox drive image) gets only the parts that change, written in place;
/// docs/sync.md, "Writing and removing", says what a restore stopped part
/// way leaves.
///
/// Each of these writes nothing: [SigilConflictException] when the saves
/// there changed since the last sync and [overwriteLocal] is false;
/// [SigilUncollectedException] when a shared Saturn, Sega CD or Dreamcast
/// volume changed since the last collect or restore saw it (one with no
/// record in [state] is taken as it stands);
/// [SigilNoSpaceException] when
/// the saves don't fit; [SigilRegionException] for a carried save from
/// another region; [SigilNoTargetException] when the unit holds a volume or
/// member with no file to go in; [SigilAmbiguousException] when more than
/// one file could be the emulator's card, more than one profile could take
/// the saves, or the options make one file two of the game's volumes;
/// [SigilDamagedException] when a file the saves go in is damaged and
/// [repair] is false, isn't a card sigil can read at all, or holds a
/// corrupt save of the game or a companion ([repair] changes
/// neither of the last two); [SigilExistsException] when Dolphin's GCI
/// folder has no free name for a new save, or a save on a shared volume
/// that isn't the game's has a unit save's name (pass it in [claimed] once
/// the user says it is the game's). The last seven name the volume,
/// save, member or files in `problem`. [SigilInvalidArgException] with `problem`
/// set names an option the emulator has no default for that [options]
/// lacks.
///
/// [unitName] is the file name the unit was stored under, as RomM reports it
/// (its file_name). The name is a hint: it places a save (a lone N64 pak, a
/// Saturn, Sega CD or Dreamcast volume off the main device) or picks N64
/// SRAM's and flash's byte order, and never decides what kind of save the
/// unit holds. Without it, a lone pak goes to pak 1 and a raw volume to the
/// main device.
///
/// The call blocks the isolate it runs on; run it in a background isolate
/// (`Isolate.run`) from a Flutter UI.
SigilSyncResult restore(
  Uint8List unit,
  SigilResult game,
  String core,
  String contentPath,
  String saveRoot, {
  List<String>? listing,
  Map<String, String>? options,
  List<String> gameIds = const [],
  Uint8List? state,
  bool overwriteLocal = false,
  List<String> claimed = const [],
  List<SigilCompanion> companions = const [],
  bool repair = false,
  String? profile,
  bool writesParts = false,
  String? unitName,
}) =>
    _sync((arena, request, out) => sigil.sigil_restore(request, arena.bytes(unit), unit.length, out), game, core,
        contentPath, saveRoot,
        listing: listing,
        options: options,
        gameIds: gameIds,
        state: state,
        overwriteLocal: overwriteLocal,
        claimed: claimed,
        companions: companions,
        repair: repair,
        profile: profile,
        writesParts: writesParts,
        unitName: unitName);

/// [restore], with the unit read from the file [unitFile] instead of memory.
/// On a layout with profiles each member is read from the file in pieces, so
/// no member and no unit is held whole; other units are read whole, as
/// [restore] reads them. Throws what [restore] throws, and
/// [SigilIoException] when [unitFile] won't open or read.
///
/// The call blocks the isolate it runs on; run it in a background isolate
/// (`Isolate.run`) from a Flutter UI.
SigilSyncResult restoreFrom(
  String unitFile,
  SigilResult game,
  String core,
  String contentPath,
  String saveRoot, {
  List<String>? listing,
  Map<String, String>? options,
  List<String> gameIds = const [],
  Uint8List? state,
  bool overwriteLocal = false,
  List<String> claimed = const [],
  List<SigilCompanion> companions = const [],
  bool repair = false,
  String? profile,
  bool writesParts = false,
  String? unitName,
}) {
  final io = using((arena) => sigil.sigil_io_open_file(arena.string(unitFile)));
  if (io == nullptr) throw _error(SIGIL_ERR_IO);
  try {
    return _sync((arena, request, out) => sigil.sigil_restore_from(request, io, out), game, core, contentPath,
        saveRoot,
        listing: listing,
        options: options,
        gameIds: gameIds,
        state: state,
        overwriteLocal: overwriteLocal,
        claimed: claimed,
        companions: companions,
        repair: repair,
        profile: profile,
        writesParts: writesParts,
        unitName: unitName);
  } finally {
    sigil.sigil_io_close(io);
  }
}

/// Runs [call] on the card file at [path], opened as a stream.
void _onCard(Arena arena, String path, int Function(Pointer<sigil_io> io) call) {
  final io = sigil.sigil_io_open_file(arena.string(path));
  if (io == nullptr) throw _error(SIGIL_ERR_IO);
  final int rc;
  try {
    rc = call(io);
  } finally {
    sigil.sigil_io_close(io);
  }
  _check(rc);
}

List<SigilCardEntry> _cardEntries(Pointer<sigil_card_entry> entries, int count) => [
      for (var i = 0; i < count; i++)
        SigilCardEntry(
          name: readNameChars(entries[i].name, SIGIL_CARD_NAME_MAX),
          ownerId: readChars(entries[i].owner_id, SIGIL_CARD_OWNER_MAX),
          blocks: entries[i].blocks,
          firstBlock: entries[i].first_block,
        ),
    ];

/// The saves on the memory card at [path]. The card format is detected from
/// its content; [SigilUnsupportedFormatException] when the file is not a
/// card sigil reads.
SigilCardListing listCard(String path) => using((arena) {
      final out = arena<Pointer<sigil_card_listing>>();
      _onCard(arena, path, (io) => sigil.sigil_card_list(io, out));
      final listing = out.value.ref;
      try {
        return SigilCardListing(
          format: SigilCardFormat.fromCode(listing.format),
          totalBlocks: listing.total_blocks,
          freeBlocks: listing.free_blocks,
          freeSlots: listing.free_slots,
          corruptCount: listing.corrupt_count,
          entries: _cardEntries(listing.entries, listing.entry_count),
          corruptEntries: _cardEntries(listing.corrupt_entries, listing.corrupt_entry_count),
        );
      } finally {
        sigil.sigil_card_listing_free(out.value);
      }
    });

/// Repairs what the memory card at [path] proves about itself and reports
/// the rest as unrecoverable, for a card collect refused with
/// [SigilDamagedException]. Writes nothing: write [SigilCardRepair.data]
/// back if you choose, keeping the original, then collect again.
SigilCardRepair repairCard(String path) => using((arena) {
      final out = arena<Pointer<sigil_card_repair_report>>();
      _onCard(arena, path, (io) => sigil.sigil_card_repair(io, out));
      final report = out.value.ref;
      try {
        return SigilCardRepair(
          format: SigilCardFormat.fromCode(report.format),
          data: copyBytes(report.data, report.len),
          entries: [
            for (var i = 0; i < report.entry_count; i++)
              SigilCardRepairEntry(
                name: readNameChars(report.entries[i].name, SIGIL_CARD_NAME_MAX),
                ownerId: readChars(report.entries[i].owner_id, SIGIL_CARD_OWNER_MAX),
                firstBlock: report.entries[i].first_block,
                damage: SigilCardDamage.fromCode(report.entries[i].damage),
                repaired: report.entries[i].repaired != 0,
              ),
          ],
        );
      } finally {
        sigil.sigil_card_repair_report_free(out.value);
      }
    });
