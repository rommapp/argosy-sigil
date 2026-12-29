// SPDX-License-Identifier: MPL-2.0
//
// Runs against a libsigil built with -DSIGIL_BUILD_SHARED=ON, named by
// SIGIL_LIBRARY: SIGIL_LIBRARY=<build>/libsigil.dylib flutter test
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:archive/archive.dart';
import 'package:argosy_sigil/argosy_sigil.dart';
import 'package:argosy_sigil/src/library.dart' show decodeName, encodeName;
import 'package:crypto/crypto.dart';
import 'package:flutter_test/flutter_test.dart';

const samples = '../../tests/fixtures/saves';

Directory tempDir() {
  final dir = Directory.systemTemp.createTempSync('sigil-dart-');
  addTearDown(() => dir.deleteSync(recursive: true));
  return dir;
}

void writeFiles(String root, Map<String, List<int>> files) {
  files.forEach((name, data) {
    final file = File('$root/$name');
    file.parent.createSync(recursive: true);
    file.writeAsBytesSync(data);
  });
}

/// The reason to skip a test needing [path] under the save samples, or
/// false when it is there.
Object missing(String path, [String? also]) {
  for (final p in [path, if (also != null) also]) {
    if (FileSystemEntity.typeSync('$samples/$p') == FileSystemEntityType.notFound) return 'sample $p missing';
  }
  return false;
}

Uint8List sample(String path) => File('$samples/$path').readAsBytesSync();

String md5hex(List<int> data) => md5.convert(data).toString();

/// RomM's content_hash of a zip: the md5 of each entry's `name:md5`, sorted.
String rommZipHash(Map<String, List<int>> entries) {
  final names = entries.keys.toList()..sort();
  return md5hex(utf8.encode(names.map((n) => '$n:${md5hex(entries[n]!)}').join('\n')));
}

/// A raw PS1 card holding [saves], each a name and its blocks, laid out in
/// order.
Uint8List ps1Card(List<(String, int)> saves) {
  final card = Uint8List(128 * 1024);
  card.setAll(0, ascii.encode('MC'));
  for (var frame = 1; frame < 16; frame++) {
    card[frame * 128] = 0xA0;
    card[frame * 128 + 8] = 0xFF;
    card[frame * 128 + 9] = 0xFF;
  }
  var block = 1;
  for (final (name, blocks) in saves) {
    for (var i = 0; i < blocks; i++) {
      final f = (block + i) * 128;
      var state = 0x52;
      var link = block + i;
      if (i == 0) {
        state = 0x51;
        card.setAll(f + 10, ascii.encode(name));
      } else if (i == blocks - 1) {
        state = 0x53;
      }
      if (i == blocks - 1) link = 0xFFFF;
      card[f] = state;
      card[f + 8] = link & 0xFF;
      card[f + 9] = link >> 8;
    }
    block += blocks;
  }
  return card;
}

/// Chrono Cross's 2-block save with its first block linking to a free one.
Uint8List brokenCrossCard() {
  final card = ps1Card([('BASLUSP01041CROSS', 2)]);
  card[128 + 8] = 4;
  card[128 + 9] = 0;
  return card;
}

final chronoCross = SigilResult.persisted(
  platformSlug: 'psx',
  titleId: 'SLUS-01041',
  saveId: 'SLUS-01041',
  features: 0,
);
final gb = SigilResult.persisted(platformSlug: 'gb', titleId: '', saveId: '', features: 0);
final gbRtc = SigilResult.persisted(platformSlug: 'gbc', titleId: '', saveId: '', features: featureRtc);

SigilSaveUnit locateAndHash(SigilResult game, String core, String content, String root) =>
    hashSaves(locateSaves(game, core, content, saveRoot: root), root);

Matcher throwsSigil<T extends SigilException>([bool Function(T e)? check]) =>
    throwsA(isA<T>().having((e) => check == null || check(e), 'details', isTrue));

void main() {
  test('the library reports its version', () {
    expect(version(), isNotEmpty);
  });

  test('platform slugs round trip', () {
    for (final slug in [
      'psp', 'psx', 'ps2', 'psvita', 'switch', '3ds', 'wii', 'wiiu', 'gamecube', 'ps3', //
      'xbox360', 'dreamcast', 'xbox', 'gb', 'gbc', 'snes', 'gba', 'saturn', 'segacd', 'genesis', 'ps4',
    ]) {
      final platform = platformFromSlug(slug);
      expect(platform, isNot(0), reason: slug);
      expect(platformToSlug(platform), slug);
    }
    expect(platformFromSlug('plystation'), 0);
  });

  test('a card name with bytes that are not UTF-8 decodes and encodes back', () {
    final bytes = [0x48, 0xB1, 0x5F, 0xE3, 0x81, 0x82, 0xED, 0xA0, 0x80];
    final name = decodeName(bytes);
    expect(name.startsWith('H\uDCB1_あ'), isTrue);
    expect(encodeName(name), bytes);
  });

  test('the save root listing follows links inside the root only', () {
    if (Platform.isWindows) return;
    final root = tempDir().path, outside = tempDir().path;
    final real = '$root/real';
    writeFiles(real, {'mslug.fs': utf8.encode('fs'), 'game.srm': utf8.encode('srm')});
    writeFiles(outside, {'kof98.fs': utf8.encode('fs')});
    Link('$root/fbneo').createSync(real);
    Link('$root/linked.srm').createSync('$real/game.srm');
    Link('$root/gone.srm').createSync('$real/missing.srm');
    Link('$root/outside.srm').createSync('$outside/kof98.fs');
    Link('$real/more').createSync(outside);
    expect(
      listSaveRoot(root, 'fbneo')..sort(),
      ['fbneo/game.srm', 'fbneo/mslug.fs', 'linked.srm'],
    );
  });

  test('listCard reports the saves, their owners and the space left', () {
    final path = '${tempDir().path}/card.mcr';
    File(path).writeAsBytesSync(ps1Card([('BASLUSP01041CROSS', 2), ('OPTIONS0000', 1)]));
    final listing = listCard(path);
    expect(listing.format, SigilCardFormat.ps1Raw);
    expect([listing.totalBlocks, listing.freeSlots, listing.corruptCount], [15, 12, 0]);
    expect(listing.entries.map((e) => (e.name, e.ownerId, e.blocks, e.firstBlock)), [
      ('BASLUSP01041CROSS', 'SLUS-01041', 2, 1),
      ('OPTIONS0000', '', 1, 3),
    ]);
  });

  test('listCard refuses a file that is not a card', () {
    final path = '${tempDir().path}/save.mcs';
    File(path).writeAsBytesSync([...ascii.encode('Q\x00\x00\x00'), ...Uint8List(8316)]);
    expect(() => listCard(path), throwsSigil<SigilUnsupportedFormatException>());
  });

  test('collect gathers only the game\'s saves', () {
    final root = tempDir().path;
    writeFiles(root, {
      'Chrono Cross.srm': ps1Card([('BASLUSP01041CROSS', 2), ('BASCUS-94426SLOTS', 1)]),
    });
    final result = collect(chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', root);
    expect(result.artifact, 'Chrono Cross.srm');
    expect(result.shape, SigilSaveShape.single);
    expect(result.changed, isTrue);
    expect(result.state, isNotEmpty);
    final unit = '${tempDir().path}/unit.srm';
    File(unit).writeAsBytesSync(result.data!);
    expect(listCard(unit).entries.map((e) => e.name), ['BASLUSP01041CROSS']);
  });

  test('listCard names a corrupt save', () {
    final path = '${tempDir().path}/card.mcr';
    File(path).writeAsBytesSync(brokenCrossCard());
    final listing = listCard(path);
    expect(listing.entries, isEmpty);
    expect(listing.corruptCount, 1);
    expect(listing.corruptEntries.map((e) => (e.name, e.ownerId)), [('BASLUSP01041CROSS', 'SLUS-01041')]);
  });

  test('repairCard reports a PS1 save as unrecoverable', () {
    final path = '${tempDir().path}/card.mcr';
    File(path).writeAsBytesSync(brokenCrossCard());
    final repair = repairCard(path);
    expect(repair.format, SigilCardFormat.ps1Raw);
    expect(repair.data, isNull);
    expect(repair.entries.map((e) => (e.name, e.ownerId, e.firstBlock, e.damage, e.repaired)), [
      ('BASLUSP01041CROSS', 'SLUS-01041', 1, SigilCardDamage.chain, false),
    ]);
  });

  const mvc2Vmu = 'dc/files/mvc2-unwritten-fat-vmu/T1212N.A1.bin';
  test('repairCard rebuilds an unwritten VMU chain, and collect then reads it', () {
    final root = tempDir().path;
    final card = '$root/T1212N.A1.bin';
    File(card).writeAsBytesSync(sample(mvc2Vmu));
    final mvc2 = SigilResult.persisted(platformSlug: 'dc', titleId: 'T1212N', saveId: 'T1212N', features: 0);
    const options = {'reicast_per_content_vmus': 'VMU A1'};
    const content = 'Marvel vs. Capcom 2 (USA).gdi';
    expect(() => collect(mvc2, 'flycast', content, root, options: options), throwsSigil<SigilDamagedException>());
    final repair = repairCard(card);
    expect(repair.data, hasLength(131072));
    expect(repair.entries.map((e) => (e.name, e.firstBlock, e.damage, e.repaired)), [
      ('MVLVSCP2_SYS', 199, SigilCardDamage.chainUnwritten, true),
    ]);
    File(card).writeAsBytesSync(repair.data!);
    expect(collect(mvc2, 'flycast', content, root, options: options).data, isNotNull);
  }, skip: missing(mvc2Vmu));

  test('a broken save of the game is damaged, naming the card', () {
    final root = tempDir().path;
    writeFiles(root, {'Chrono Cross.srm': brokenCrossCard()});
    expect(
      () => collect(chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', root, repair: true),
      throwsSigil<SigilDamagedException>((e) => e.problem == 'Chrono Cross.srm'),
    );
  });

  const gcRaw = 'ngc/files/card-raw-usa/memcard-image.raw';
  test('two Dolphin card sizes are ambiguous, naming both', () {
    final root = tempDir().path;
    final raw = sample(gcRaw);
    writeFiles(root, {'User/GC/MemoryCardA.USA.raw': raw, 'User/GC/MemoryCardA.USA.59.raw': raw});
    final fzero = SigilResult.persisted(platformSlug: 'gamecube', titleId: '47465A45', saveId: 'GFZE', features: 0);
    expect(
      () => collect(fzero, 'dolphin', 'F-Zero GX (USA).rvz', root, options: {'SlotA': '1'}),
      throwsSigil<SigilAmbiguousException>(
        (e) =>
            (e.problem.split('\n')..sort()).join(',') == 'User/GC/MemoryCardA.USA.59.raw,User/GC/MemoryCardA.USA.raw',
      ),
    );
  }, skip: missing(gcRaw));

  test('a VMU the settings keep no file for is no target', () {
    final a1 = Directory('$samples/dc/files/gundam-0079-flycast').listSync().firstWhere((f) => f.path.endsWith('.bin'));
    final source = tempDir().path, target = tempDir().path;
    writeFiles(source, {
      'T13301N.A1.bin': File(a1.path).readAsBytesSync(),
      'T13301N.B1.bin': sample('dc/files/vmoooo-vmu/vmoooo.bin'),
    });
    final gundam = SigilResult.persisted(platformSlug: 'dc', titleId: 'T13301N', saveId: 'T13301N', features: 0);
    final unit = collect(gundam, 'flycast', 'Gundam.gdi', source, options: {'reicast_per_content_vmus': 'All VMUs'});
    expect(
      () =>
          restore(unit.data!, gundam, 'flycast', 'Gundam.gdi', target, options: {'reicast_per_content_vmus': 'VMU A1'}),
      throwsSigil<SigilNoTargetException>((e) => e.problem == 'vmu_B1.bin'),
    );
    expect(Directory(target).listSync(), isEmpty);
  }, skip: missing('dc/files/gundam-0079-flycast', 'dc/files/vmoooo-vmu/vmoooo.bin'));

  test('restore writes the unit and refuses over unsynced changes', () {
    final source = tempDir().path, target = tempDir().path;
    writeFiles(source, {
      'Chrono Cross.srm': ps1Card([('BASLUSP01041CROSS', 2)])
    });
    final unit = collect(chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source);
    final restored = restore(unit.data!, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target);
    expect(restored.identityHash, unit.identityHash);
    writeFiles(target, {
      'Chrono Cross.srm': ps1Card([('BASLUSP01041OTHER', 1)])
    });
    expect(
      () => restore(unit.data!, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target),
      throwsSigil<SigilConflictException>(),
    );
    final forced = restore(unit.data!, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target, overwriteLocal: true);
    expect(forced.identityHash, unit.identityHash);
    expect(forced.hardcoreMarker, isFalse);
  });

  test('a unit streams through a file from collectTo to restoreFrom', () {
    final source = tempDir().path, target = tempDir().path, work = tempDir().path;
    writeFiles(source, {
      'Chrono Cross.srm': ps1Card([('BASLUSP01041CROSS', 2)])
    });
    final inMemory = collect(chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source);
    final unitFile = '$work/unit.srm';
    File(unitFile).writeAsStringSync('left over from before');

    final streamed = collectTo(unitFile, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source);
    final hashed = collectTo(null, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source);

    expect(streamed.data, isNull);
    expect(hashed.data, isNull);
    expect(File(unitFile).readAsBytesSync(), inMemory.data);
    expect([streamed.unitSize, inMemory.unitSize, hashed.unitSize], everyElement(inMemory.data!.length));
    expect([streamed.contentHash, hashed.contentHash], everyElement(inMemory.contentHash));
    final restored = restoreFrom(unitFile, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target);
    expect(restored.identityHash, inMemory.identityHash);
    expect(listCard('$target/Chrono Cross.srm').entries.map((e) => e.name), ['BASLUSP01041CROSS']);

    expect(() => collectTo('$work/missing/unit.srm', chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source),
        throwsSigil<SigilIoException>());
    expect(() => restoreFrom('$work/missing.srm', chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target),
        throwsSigil<SigilIoException>());
  });

  test('a collectTo that fails deletes its file', () {
    final source = tempDir().path, work = tempDir().path;
    final card = '$source/Chrono Cross.srm';
    File(card).writeAsBytesSync(ps1Card([('BASLUSP01041CROSS', 2)]));
    expect(Process.runSync('chmod', ['000', card]).exitCode, 0);
    addTearDown(() => Process.runSync('chmod', ['644', card]));
    final unitFile = '$work/unit.srm';
    expect(() => collectTo(unitFile, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source),
        throwsSigil<SigilIoException>());
    expect(File(unitFile).existsSync(), isFalse);
  }, skip: Platform.isWindows ? 'POSIX permissions' : false);

  test('a restore that can\'t write one folder changes neither', () {
    final game = resultFromId('psp', 'ULUS10064');
    final source = tempDir().path, target = tempDir().path;
    for (final (root, text) in [(source, 'new'), (target, 'old')]) {
      writeFiles(root, {
        'PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN': utf8.encode(text),
        'PSP/SAVEDATA/ULUS10064SETTINGS/DATA.BIN': utf8.encode(text),
      });
    }
    final unit = collect(game, 'ppsspp', 'game.iso', source);
    final local = collect(game, 'ppsspp', 'game.iso', target);
    final locked = '$target/PSP/SAVEDATA/ULUS10064SETTINGS';
    expect(Process.runSync('chmod', ['555', locked]).exitCode, 0);
    SigilIoException? failed;
    try {
      restore(unit.data!, game, 'ppsspp', 'game.iso', target, state: local.state);
    } on SigilIoException catch (e) {
      failed = e;
    } finally {
      Process.runSync('chmod', ['755', locked]);
    }
    expect(failed?.problem, 'PSP/SAVEDATA/ULUS10064SETTINGS/DATA.BIN');
    expect(failed?.state, isNotEmpty);
    expect(File('$target/PSP/SAVEDATA/ULUS10064DATA00/DATA.BIN').readAsStringSync(), 'old');
    final restored = restore(unit.data!, game, 'ppsspp', 'game.iso', target, state: failed!.state);
    expect(restored.identityHash, unit.identityHash);
  }, skip: Platform.isWindows ? 'POSIX permissions' : false);

  test('restore replaces a file whole and keeps its permissions', () {
    final source = tempDir().path, target = tempDir().path;
    writeFiles(source, {
      'Chrono Cross.srm': ps1Card([('BASLUSP01041CROSS', 2)])
    });
    final unit = collect(chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source);
    final card = '$target/Chrono Cross.srm';
    File(card).writeAsBytesSync(ps1Card([('BASLUSP01041OTHER', 1)]));
    if (!Platform.isWindows) expect(Process.runSync('chmod', ['640', card]).exitCode, 0);
    restore(unit.data!, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target, overwriteLocal: true);
    expect(listCard(card).entries.map((e) => e.name), ['BASLUSP01041CROSS']);
    if (!Platform.isWindows) expect(File(card).statSync().mode & 0x1FF, 0x1A0);
    expect(Directory(target).listSync().map((e) => e.uri.pathSegments.last), ['Chrono Cross.srm']);
  });

  test('restore leaves out and reports Argosy\'s hardcore marker', () {
    final source = tempDir().path, plain = tempDir().path, target = tempDir().path;
    writeFiles(source, {
      'Chrono Cross.srm': ps1Card([('BASLUSP01041CROSS', 2)])
    });
    final unit = collect(chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', source);
    final json = utf8.encode('{"h":true,"v":1}');
    final length = ByteData(4)..setUint32(0, json.length, Endian.little);
    final marked = Uint8List.fromList([
      ...unit.data!,
      ...json,
      ...length.buffer.asUint8List(),
      ...ascii.encode('ARGOSY\x01\x00'),
    ]);
    restore(unit.data!, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', plain);
    final restored = restore(marked, chronoCross, 'pcsx_rearmed', 'Chrono Cross.cue', target);
    expect(restored.hardcoreMarker, isTrue);
    expect(File('$target/Chrono Cross.srm').readAsBytesSync(), File('$plain/Chrono Cross.srm').readAsBytesSync());
  });

  const segacdVolume = 'segacd/files/multi-titles-brm/Multiple titles.brm';
  final lunar = SigilResult.persisted(platformSlug: 'segacd', titleId: '', saveId: '', features: 0);
  test('a Sega CD shared volume names its unclaimed saves', () {
    final root = tempDir().path;
    writeFiles(root, {'scd_U.brm': sample(segacdVolume)});
    final held = collect(lunar, 'genesis_plus_gx', 'Lunar (USA).cue', root);
    expect(held.data, isNull);
    expect(held.unowned, contains('SFCD_DAT_09'));
    expect(held.unownedChanged, 0);
    final claimed = collect(lunar, 'genesis_plus_gx', 'Lunar (USA).cue', root, claimed: ['SFCD_DAT_09']);
    expect(claimed.data, isNotNull);
    expect(claimed.artifact, 'backup.ram');
    expect(claimed.unowned, hasLength(held.unowned.length - 1));
    expect(
      () => restore(claimed.data!, lunar, 'genesis_plus_gx', 'Lunar (USA).cue', root),
      throwsSigil<SigilExistsException>((e) => e.problem == 'SFCD_DAT_09'),
    );
  }, skip: missing(segacdVolume));

  test('unownedChanged counts the saves new since the last collect', () {
    final source = tempDir().path, target = tempDir().path;
    writeFiles(source, {'scd_U.brm': sample(segacdVolume)});
    final claimed = collect(lunar, 'genesis_plus_gx', 'Lunar (USA).cue', source, claimed: ['SFCD_DAT_09']);
    final alone = restore(claimed.data!, lunar, 'genesis_plus_gx', 'Lunar (USA).cue', target);
    final seen = collect(lunar, 'genesis_plus_gx', 'Lunar (USA).cue', target, state: alone.state);
    expect(seen.unowned, isEmpty);
    writeFiles(target, {'scd_U.brm': sample(segacdVolume)});
    final later = collect(lunar, 'genesis_plus_gx', 'Lunar (USA).cue', target, state: seen.state);
    expect(later.unowned, isNotEmpty);
    expect(later.unownedChanged, later.unowned.length);
  }, skip: missing(segacdVolume));

  const hyperDuel = 'saturn/files/hyper-duel-bkr/Hyper Duel (Japan).bkr';
  final saturn = SigilResult.persisted(platformSlug: 'saturn', titleId: '', saveId: '', features: 0);
  test('a save name with raw bytes can be claimed', () {
    final volume = sample(hyperDuel);
    final at = latin1.decode(volume).indexOf('HYPERDUEL_0');
    expect(at, isNonNegative);
    volume[at + 9] = 0xB1;
    final root = tempDir().path;
    writeFiles(root, {'mednafen_saturn_libretro_shared.bkr': volume});
    const shared = {'beetle_saturn_save_method': 'mednafen', 'beetle_saturn_shared_int': 'enabled'};
    final held = collect(saturn, 'mednafen_saturn', 'Hyper Duel (Japan).cue', root, options: shared);
    expect(held.unowned, hasLength(1));
    final claimed =
        collect(saturn, 'mednafen_saturn', 'Hyper Duel (Japan).cue', root, options: shared, claimed: held.unowned);
    expect(claimed.data, isNotNull);
    expect(claimed.unowned, isEmpty);
  }, skip: missing(hyperDuel));

  test('a save under another mode is reported with the options that take it', () {
    final root = tempDir().path;
    writeFiles(root, {'Hyper Duel (Japan).bkr': sample(hyperDuel)});
    void isTheBkr(List<SigilSaveAlternate> alternates) {
      expect(alternates.map((a) => (a.path, a.shared)), [('Hyper Duel (Japan).bkr', false)]);
      expect(alternates.single.options, {'beetle_saturn_save_method': 'mednafen'});
    }

    final modern = collect(saturn, 'mednafen_saturn', 'Hyper Duel (Japan).cue', root);
    expect(modern.data, isNull);
    isTheBkr(modern.alternates);
    isTheBkr(locateSaves(saturn, 'mednafen_saturn', 'Hyper Duel (Japan).cue', saveRoot: root).alternates);
    final legacy =
        collect(saturn, 'mednafen_saturn', 'Hyper Duel (Japan).cue', root, options: modern.alternates[0].options);
    expect(legacy.data, isNotNull);
    expect(legacy.alternates, isEmpty);
  }, skip: missing(hyperDuel));

  const gciSet = 'ngc/files/fzero-gx-dolphin-gci-set';
  test('a GameCube folder restore removes the saves the unit lacks', () {
    final root = tempDir().path;
    final cardA = '$root/User/GC/USA/Card A';
    void copyIn(String name) => writeFiles(cardA, {name: sample('$gciSet/$name')});
    final names = Directory('$samples/$gciSet')
        .listSync()
        .map((f) => f.uri.pathSegments.last)
        .where((n) => n.endsWith('.gci'))
        .toList();
    names.where((n) => n != '8P-GFZE-fzc.dat.gci').forEach(copyIn);
    final fzero = SigilResult.persisted(platformSlug: 'gamecube', titleId: '47465A45', saveId: 'GFZE', features: 0);
    final smaller = collect(fzero, 'dolphin', 'F-Zero GX (USA).rvz', root);
    expect(smaller.shape, SigilSaveShape.multi);
    copyIn('8P-GFZE-fzc.dat.gci');
    restore(smaller.data!, fzero, 'dolphin', 'F-Zero GX (USA).rvz', root, overwriteLocal: true);
    expect(Directory(cardA).listSync().where((f) => f.path.endsWith('.gci')), hasLength(4));
  }, skip: missing(gciSet));

  const aceFolder = 'ps2/files/ace-combat-04-aethersx2/BASLUS-20152AC04';
  void copyAceFolder(String dst) {
    for (final f in Directory('$samples/$aceFolder').listSync().whereType<File>()) {
      writeFiles(dst, {f.uri.pathSegments.last: f.readAsBytesSync()});
    }
  }

  final ace = SigilResult.persisted(platformSlug: 'ps2', titleId: 'SLUS-20152', saveId: 'SLUS-20152', features: 0);
  test('a PCSX2 folder restore removes a dropped folder and its directory', () {
    final source = tempDir().path;
    copyAceFolder('$source/memcards/Mcd001.ps2/BASLUS-20152AC04');
    final unit = collect(ace, 'pcsx2_standalone', 'Ace Combat 04 (USA).iso', source);
    expect(unit.data, isNotNull);
    final target = tempDir().path;
    final card = '$target/memcards/Mcd001.ps2';
    final dropped = '$card/BASLUS-20152XX';
    copyAceFolder(dropped);
    writeFiles(card, {'_pcsx2_superblock': []});
    restore(unit.data!, ace, 'pcsx2_standalone', 'Ace Combat 04 (USA).iso', target, overwriteLocal: true, repair: true);
    expect(Directory(dropped).existsSync(), isFalse);
  }, skip: missing(aceFolder));

  test('a PCSX2 folder card syncs through the default listing', () {
    final source = tempDir().path;
    copyAceFolder('$source/memcards/Mcd001.ps2/BASLUS-20152AC04');
    final unit = collect(ace, 'pcsx2_standalone', 'Ace Combat 04 (USA).iso', source);
    expect(unit.artifact, 'Ace Combat 04 (USA).ps2');
    final target = tempDir().path;
    final card = '$target/memcards/Mcd001.ps2';
    writeFiles(card, {'_pcsx2_superblock': []});
    final restored = restore(unit.data!, ace, 'pcsx2_standalone', 'Ace Combat 04 (USA).iso', target);
    expect(File('$card/_pcsx2_superblock').lengthSync(), 0x2000);
    expect(File('$card/BASLUS-20152AC04/_pcsx2_index').existsSync(), isTrue);
    final back = collect(ace, 'pcsx2_standalone', 'Ace Combat 04 (USA).iso', target, state: restored.state);
    expect(back.identityHash, unit.identityHash);
    expect(back.changed, isFalse);
    writeFiles(card, {'BASLUS-20152AC04/_pcsx2_meta/icon.sys': Uint8List(512)});
    expect(
      listSaveRoot(target, 'pcsx2_standalone'),
      contains('memcards/Mcd001.ps2/BASLUS-20152AC04/_pcsx2_meta/icon.sys'),
    );
  }, skip: missing(aceFolder));

  test('companion saves travel in the game\'s unit', () {
    final sequel = SigilResult.persisted(platformSlug: 'psx', titleId: 'SLUS-01334', saveId: 'SLUS-01334', features: 0);
    final src = tempDir().path, target = tempDir().path, full = tempDir().path;
    writeFiles(src, {
      'Sequel.srm': ps1Card([('BASLUS-00453LEGENDS', 1), ('BASLUS-01334LEGENDS2', 1)]),
    });
    final second = collect(sequel, 'pcsx_rearmed', 'Sequel.cue', src);
    expect(second.otherIds.map((o) => (o.id, o.saves)), [('SLUS-00453', 1)]);
    final carrying = collect(sequel, 'pcsx_rearmed', 'Sequel.cue', src, companions: const [
      SigilCompanion(gameIds: ['SLUS-00453'])
    ]);
    expect(carrying.identityHash, second.identityHash);
    expect(carrying.otherIds, isEmpty);
    final restored = restore(carrying.data!, sequel, 'pcsx_rearmed', 'Sequel.cue', target);
    expect((restored.artifact, restored.contentHash), ('', carrying.contentHash));
    expect(listCard('$target/Sequel.srm').entries, hasLength(2));
    final back = collect(sequel, 'pcsx_rearmed', 'Sequel.cue', target, state: restored.state);
    expect(back.identityHash, second.identityHash);
    expect(back.changed, isFalse);

    writeFiles(full, {
      'Sequel.srm': ps1Card([('BASLUS-99999OTHER', 15)])
    });
    expect(
      () => restore(second.data!, sequel, 'pcsx_rearmed', 'Sequel.cue', full, overwriteLocal: true),
      throwsSigil<SigilNoSpaceException>((e) => e.problem == 'BASLUS-01334LEGENDS2' && e.blocksShort == 1),
    );
  });

  test('unitIdentity leaves out a known game\'s scratch', () {
    final ram = Uint8List.fromList([for (var i = 0; i < 0x8000; i++) (i * 31 + i ~/ 97) & 0xFF]);
    var sum = 0;
    for (final b in ram.sublist(0x2598, 0x3523)) {
      sum = (sum + b) & 0xFF;
    }
    ram[0x3523] = ~sum & 0xFF;
    final saved = unitIdentity('gb', featureGbScratchGen1, ram);
    ram[0x0100] ^= 0x5A;
    expect(unitIdentity('gb', featureGbScratchGen1, ram), saved);
    expect(unitIdentity('gb', 0, ram), md5hex(ram));
    expect(() => unitIdentity('nes', 0, utf8.encode('save')), throwsSigil<SigilUnsupportedFormatException>());
  });

  test('contentStem uses the archive member', () {
    expect(contentStem('roms/Game (USA).zip#Game (USA).gbc'), 'Game (USA)');
    expect(contentStem('roms/Game (USA).gbc'), 'Game (USA)');
  });

  test('layoutSubdirs names the core\'s folders', () {
    expect(layoutSubdirs('fbneo'), ['fbneo']);
    expect(layoutSubdirs('gambatte'), isEmpty);
  });

  test('layouts report their options and region', () {
    final rows = layouts('segacd');
    expect(rows.first.id, 'libretro');
    expect(rows.every((r) => r.platform == 'segacd' || r.platform.isEmpty), isTrue);
    final gpgx = rows.firstWhere((r) => r.id == 'genesis_plus_gx');
    expect(gpgx.regionOption, 'genesis_plus_gx_region_detect');
    final region = gpgx.options.firstWhere((o) => o.key == gpgx.regionOption);
    expect(region.defaultValue, 'auto');
    expect(region.values, contains('pal'));
    final ryujinx = layouts().firstWhere((r) => r.id == 'ryujinx');
    expect((ryujinx.platform, ryujinx.profiles, ryujinx.needsExisting), ('switch', true, true));
  });

  test('a persisted result carries what locate needs', () {
    final stored = SigilResult.persisted(platformSlug: 'psp', titleId: 'ULUS10064', saveId: 'ULUS10064', features: 0);
    expect((stored.platformSlug, stored.titleId, stored.hasRtc), ('psp', 'ULUS10064', false));
    expect(gbRtc.hasRtc, isTrue);
  });

  test('rawSerial names pcsx_rearmed\'s serial cards', () {
    final mgs = SigilResult.persisted(
      platformSlug: 'psx',
      titleId: 'SLUS-00594',
      saveId: 'SLUS-00594',
      features: 0,
      rawSerial: 'slus_005.94',
    );
    final located = locateSaves(mgs, 'pcsx_rearmed', 'Metal Gear Solid (USA) (Disc 1).cue',
        listing: ['slus-00594_1.mcd', 'SLUS-00594_1.mcd'], options: {'pcsx_rearmed_memcard1': 'serial'});
    expect(located.members.map((m) => m.path), ['slus-00594_1.mcd']);
  });

  test('extract reads the N64 fields standalone emulators name saves by', () {
    final rom = Uint8List(0x1000)
      ..setAll(0, [0x80, 0x37, 0x12, 0x40])
      ..setAll(0x20, ascii.encode('1080 SNOWBOARDING   '))
      ..setAll(0x3B, ascii.encode('NTEA'));
    final path = '${tempDir().path}/1080.z64';
    File(path).writeAsBytesSync(rom);
    final n64Order = Uint8List(rom.length);
    for (var i = 0; i < rom.length; i += 4) {
      n64Order.setAll(i, rom.sublist(i, i + 4).reversed);
    }
    final r = extract(path);
    expect(r.titleId, 'NTEA');
    expect(r.platformSlug, 'n64');
    expect(r.source, SigilSource.binary);
    expect(r.n64Header, '1080 SNOWBOARDING');
    expect(r.n64Md5, md5hex(rom).toUpperCase());
    expect(r.n64Md5N64, md5hex(n64Order).toUpperCase());
    expect(r.n64Sha256, sha256.convert(rom).toString().toUpperCase());
    expect(r.n64Gopher64Name, '1080 SNOWBOARDING');
  });

  test('extract refuses a file nothing identifies', () {
    final path = '${tempDir().path}/nothing.iso';
    File(path).writeAsBytesSync(Uint8List(4096));
    expect(() => extract(path, platform: 'psp', filenameFallback: false), throwsA(isA<SigilException>()));
    expect(() => extract(path, headerKey: Uint8List(31)), throwsArgumentError);
  });

  test('a known id gives the result its file name would', () {
    final path = '${tempDir().path}/Ace Combat 04 [SLUS-20152].iso';
    File(path).writeAsBytesSync(Uint8List(4096));
    final named = extract(path, platform: 'ps2');
    final known = resultFromId('ps2', 'slus-20152');
    expect(known.source, SigilSource.id);
    expect([known.titleId, known.rawSerial, known.saveId, known.usage, known.platformSlug],
        [named.titleId, named.rawSerial, named.saveId, named.usage, named.platformSlug]);
    expect(() => resultFromId('ps3', 'SLUS-20152'), throwsA(isA<SigilNotFoundException>()));
    expect(() => resultFromId('auto', 'SLUS-20152'), throwsA(isA<SigilUnknownPlatformException>()));
  });

  test('a known Saturn or Sega CD id is taken as written', () {
    expect(resultFromId('saturn', 'T-17701G').saveId, 'T-17701G');
    expect(() => resultFromId('segacd', 'GM G-6005-00'), throwsA(isA<SigilNotFoundException>()));
  });

  test('a playlist gives its first disc and every disc', () {
    final dir = tempDir().path;
    File('$dir/Game (Disc 1) [SLUS-20152].iso').writeAsBytesSync(Uint8List(4096));
    File('$dir/Game (Disc 2) [SLUS-20153].iso').writeAsBytesSync(Uint8List(4096));
    final playlist = File('$dir/Game.m3u')
      ..writeAsStringSync('Game (Disc 1) [SLUS-20152].iso\nGame (Disc 2) [SLUS-20153].iso\nGame (Disc 3).iso\n');
    expect(extract(playlist.path, platform: 'ps2').titleId, 'SLUS-20152');
    final discs = extractDiscs(playlist.path, platform: 'ps2');
    expect([for (final d in discs) d.titleId], ['SLUS-20152', 'SLUS-20153', '']);
    expect([for (final d in discs) d.platformSlug], ['ps2', 'ps2', 'auto']);
    playlist.writeAsStringSync('Game (Disc 3).iso\n');
    expect(() => extractDiscs(playlist.path, platform: 'ps2'), throwsA(isA<SigilIoException>()));
  });

  test('a stored N64 result finds the standalone saves', () {
    final game = SigilResult.persisted(
      platformSlug: 'n64',
      titleId: 'NTEA',
      saveId: 'NTEA',
      features: 0,
      n64Header: '1080 SNOWBOARDING',
      n64Md5: 'FA27089C425DBAB99F19245C5C997613',
      n64Md5N64: '10C93DD78B695CD32B6938534ED0EDD5',
    );
    final listing = [
      '1080 Snowboarding (JU) [!]-FA27089C.eep',
      'Other-12345678.eep',
      'Save/1080 SNOWBOARDING-10C93DD78B695CD32B6938534ED0EDD5/1080 SNOWBOARDING.eep',
    ];
    expect(locateSaves(game, 'mupen64plus_standalone', '1080.z64', listing: listing).members.map((m) => m.path),
        [listing[0]]);
    expect(locateSaves(game, 'project64', '1080.z64', listing: listing).members.map((m) => m.path), [listing[2]]);
  });

  test('a Genesis result carries the header RAM to Pizza Boy', () {
    final rom = Uint8List(0x400);
    rom.setAll(0x100, ascii.encode('SEGA GENESIS    '));
    rom.setAll(0x1B0, [0x52, 0x41, 0xF8, 0x20, 0x00, 0x20, 0x00, 0x01, 0x00, 0x20, 0x3F, 0xFF]);
    final dir = tempDir().path;
    File('$dir/Game.md').writeAsBytesSync(rom);
    final r = extract('$dir/Game.md');
    expect([r.platformSlug, r.genesisRamType, r.genesisRamStart, r.genesisRamEnd], ['genesis', 0xF820, 0x200001, 0x203FFF]);
    final game = SigilResult.persisted(
        platformSlug: 'genesis',
        titleId: '',
        saveId: '',
        features: 0,
        genesisRamType: 0xF820,
        genesisRamStart: 0x200001,
        genesisRamEnd: 0x203FFF);
    final saves = Directory('$dir/saves')..createSync();
    File('${saves.path}/Game.sav').writeAsBytesSync(List.filled(0x2000, 0x42));
    final unit = collect(game, 'pizzaboysc_standalone', 'Game.md', saves.path);
    expect(unit.data, [for (var i = 0; i < 0x2000; i++) ...[0xFF, 0x42]]);
  });

  test('extract reads the Dreamcast header title beside a shared product number', () {
    final disc = Uint8List(0x8000);
    disc.setAll(0, ascii.encode('SEGA SEGAKATANA SEGA ENTERPRISES'));
    disc.setAll(0x20, ascii.encode('6E63 GD-ROM2/2  '));
    disc.setAll(0x40, ascii.encode('T7005D  50'));
    disc.setAll(0x80, ascii.encode('STREET FIGHTER ALPHA3'.padRight(128)));
    final path = '${tempDir().path}/game.cdi';
    File(path).writeAsBytesSync(disc);
    final r = extract(path);
    expect(r.titleId, 'T7005D  50');
    expect(r.headerTitle, 'STREET FIGHTER ALPHA3');
    expect([r.discNumber, r.discCount], [2, 2]);
  });

  test('a stored N64 result finds and names Gopher64 saves', () {
    const sha = 'E9E4D1B6C2F0A31A1D9F0B54A08C2B0E6F7D4C3B2A1908F7E6D5C4B3A2918070';
    final game = SigilResult.persisted(
      platformSlug: 'n64',
      titleId: 'NTEA',
      saveId: 'NTEA',
      features: 0,
      n64Sha256: sha,
      n64Gopher64Name: '1080 SNOWBOARDING',
    );
    final listing = ['saves/Renamed-$sha.eep', 'saves/Other-${'0' * 64}.eep'];
    final unit = locateSaves(game, 'gopher64', '1080.z64', listing: listing);
    expect(unit.members.map((m) => m.path), [listing[0]]);
    expect(unit.expected.map((m) => m.path), [
      'saves/1080 SNOWBOARDING-$sha.sra',
      'saves/1080 SNOWBOARDING-$sha.fla',
      'saves/1080 SNOWBOARDING-$sha.mpk',
    ]);
  });

  test('a goodname names the first mupen64plus save', () {
    final game = SigilResult.persisted(
      platformSlug: 'n64',
      titleId: 'NTEA',
      saveId: 'NTEA',
      features: 0,
      n64Md5: 'FA27089C425DBAB99F19245C5C997613',
      n64Goodname: '1080 Snowboarding (JU) [!]',
    );
    final unit = locateSaves(game, 'mupen64plus_standalone', '1080.z64', listing: const []);
    expect(unit.expected.map((m) => m.path).first, '1080 Snowboarding (JU) [!]-FA27089C.eep');
    expect(unit.expected.length, 4);
  });

  test('the stored name picks a 32 KiB N64 SRAM unit\'s byte order', () {
    final game = SigilResult.persisted(platformSlug: 'n64', titleId: 'NTEA', saveId: 'NTEA', features: 0);
    final sram = Uint8List.fromList(List.generate(0x8000, (i) => (i * 5 + 1) & 0xFF));
    final root = tempDir().path;
    restore(sram, game, 'mupen64plus_next', '1080.z64', root,
        overwriteLocal: true, unitName: '1080 [2026-12-16_10-00-00-123].sra');
    final srm = File('$root/1080.srm').readAsBytesSync();
    expect(srm.sublist(0x20800, 0x28800), sram);

    final unnamed = tempDir().path;
    restore(sram, game, 'mupen64plus_next', '1080.z64', unnamed, overwriteLocal: true);
    final swapped = [
      for (var i = 0; i < sram.length; i += 4) ...[sram[i + 3], sram[i + 2], sram[i + 1], sram[i]]
    ];
    expect(File('$unnamed/1080.srm').readAsBytesSync().sublist(0x20800, 0x28800), swapped);
  });

  test('locate reads no files, and hashSaves fills the hashes', () {
    final root = tempDir().path;
    final srm = [
      for (var i = 0; i < 64; i++) ...[1, 2, 3]
    ];
    writeFiles(root, {'game.srm': srm});
    final located = locateSaves(gb, 'gambatte', 'game.gbc', saveRoot: root);
    expect((located.shape, located.key, located.artifact), (SigilSaveShape.single, 'game', 'game.srm'));
    expect(located.expected, isEmpty);
    expect((located.contentHash, located.identityHash), ('', ''));
    final hashed = hashSaves(located, root);
    expect(hashed.contentHash, md5hex(srm));
    expect(hashed.identityHash, hashed.contentHash);
  });

  test('an RTC cart bundles the clock and keeps the identity over the save', () {
    final root = tempDir().path;
    final srm = Uint8List(32768)..fillRange(0, 32768, 0x73);
    final rtc = Uint8List(48)..fillRange(0, 48, 7);
    writeFiles(root, {'game.srm': srm, 'game.rtc': rtc});
    final unit = locateAndHash(gbRtc, 'gambatte', 'game.gbc', root);
    expect((unit.shape, unit.artifact), (SigilSaveShape.multi, 'game.srm.zip'));
    expect({for (final m in unit.members) m.entry: m.role},
        {'game.srm': SigilSaveRole.primary, 'game.rtc': SigilSaveRole.rtc});
    expect(unit.contentHash, rommZipHash({'game.srm': srm, 'game.rtc': rtc}));
    expect(unit.identityHash, md5hex(srm));
  });

  test('a clock tick changes the content hash but not the identity', () {
    final root = tempDir().path;
    writeFiles(
        root, {'game.srm': Uint8List(512)..fillRange(0, 512, 0x73), 'game.rtc': Uint8List(48)..fillRange(0, 48, 1)});
    final before = locateAndHash(gbRtc, 'gambatte', 'game.gbc', root);
    writeFiles(root, {'game.rtc': Uint8List(48)..fillRange(0, 48, 2)});
    final after = locateAndHash(gbRtc, 'gambatte', 'game.gbc', root);
    expect(after.contentHash, isNot(before.contentHash));
    expect(after.identityHash, before.identityHash);
  });

  test('a missing clock file is expected only when the cart has a clock', () {
    expect(locateSaves(gb, 'gambatte', 'game.gbc', listing: ['game.srm']).expected, isEmpty);
    expect(locateSaves(gbRtc, 'gambatte', 'game.gbc', listing: ['game.srm']).expected.map((m) => m.path), ['game.rtc']);
  });

  test('hashing a missing member is an IO error', () {
    final located = locateSaves(gb, 'gambatte', 'game.gbc', listing: ['game.srm']);
    expect(() => hashSaves(located, tempDir().path), throwsSigil<SigilIoException>());
  });

  test('a layout lists and hashes its file in a subfolder', () {
    final root = tempDir().path;
    writeFiles(root, {
      'same_cdi/nvram/Hotel Mario/cdimono1/mk48t08': utf8.encode('nvram'),
    });
    final cdi = SigilResult.persisted(platformSlug: 'cdi', titleId: '', saveId: '', features: 0);
    final unit = locateAndHash(cdi, 'same_cdi', 'Hotel Mario.chd', root);
    expect(unit.shape, SigilSaveShape.single);
    expect(unit.members.map((m) => m.path).toList(), ['same_cdi/nvram/Hotel Mario/cdimono1/mk48t08']);
    expect(unit.contentHash, md5hex(utf8.encode('nvram')));
  });

  test('an option gates a sidecar and the shared files', () {
    const listing = ['game.srm', 'game.brm', 'scd_U.brm'];
    final segacd = SigilResult.persisted(platformSlug: 'segacd', titleId: '', saveId: '', features: 0);
    final byDefault = locateSaves(segacd, 'genesis_plus_gx', 'game.chd', listing: listing);
    final perGame = locateSaves(segacd, 'genesis_plus_gx', 'game.chd',
        listing: listing, options: {'genesis_plus_gx_system_bram': 'per game'});
    expect(byDefault.members, isEmpty);
    expect(byDefault.unkeyed, ['scd_U.brm']);
    expect(perGame.members.map((m) => m.path), ['game.brm']);
    expect(perGame.unkeyed, isEmpty);
  });

  const edenUser = '125D2DBAEBDEB11000296E1E1ECBF401';
  const citronUser = '735DA01FA7EAE565C8FAA61E710195E5';
  const avatorsDir = 'nand/system/save/8000000000000010/su/avators';
  const switchSaves = 'nand/user/save/0000000000000000';
  const switchSamples = 'switch/files';
  final botw = SigilResult.persisted(
      platformSlug: 'switch', titleId: '01007EF00011E000', saveId: '01007EF00011E000', features: 0);

  /// Lays out an emulator folder: the sample's profile list, and Breath of
  /// the Wild under [botwUser] when it isn't "".
  void emulator(String base, String profiles, String botwUser) {
    writeFiles(base, {'$avatorsDir/profiles.dat': sample('$switchSamples/$profiles/profiles.dat')});
    if (botwUser.isEmpty) return;
    final source = Directory('$samples/$switchSamples/botw-eden');
    for (final f in source.listSync(recursive: true).whereType<File>()) {
      final relative = f.path.substring(source.path.length + 1);
      writeFiles(base, {'$switchSaves/$botwUser/$relative': f.readAsBytesSync()});
    }
  }

  test('a root at any depth collects the same save without the profile', () {
    final top = tempDir().path;
    final files = '$top/Android/data/dev.eden.eden_emulator/files';
    emulator(files, 'eden-profile', edenUser);
    final results = [
      for (final root in [files, top, '$files/$switchSaves/$edenUser']) collect(botw, 'eden', 'botw.nsp', root),
    ];
    for (final r in results) {
      expect((r.profile, r.identityHash), (edenUser, results[0].identityHash));
    }
    expect(results[0].profiles.map((p) => (p.id, p.name)), [(edenUser, 'Eden')]);
    expect(results[0].artifact, '01007EF00011E000.zip');
    expect(saveBase('eden', '$files/$switchSaves/$edenUser'), (files, edenUser));
    final located = locateSaves(botw, 'eden', 'botw.nsp', saveRoot: top);
    expect((located.shape, located.contentHash), (SigilSaveShape.folder, results[0].contentHash));
    for (final m in located.members) {
      expect(m.area, SigilSaveArea.account);
      expect(m.entry, startsWith('01007EF00011E000/'));
    }
  }, skip: missing('$switchSamples/eden-profile'));

  test('restore puts the save under the target\'s profile', () {
    final eden = tempDir().path, citron = tempDir().path;
    emulator(eden, 'eden-profile', edenUser);
    emulator(citron, 'citron-profile', '');
    final unit = collect(botw, 'eden', 'botw.nsp', eden);
    final written = restore(unit.data!, botw, 'citron', 'botw.nsp', citron);
    expect(written.profile, citronUser);
    expect(
      File('$citron/$switchSaves/$citronUser/01007EF00011E000/option.sav').readAsBytesSync(),
      File('$eden/$switchSaves/$edenUser/01007EF00011E000/option.sav').readAsBytesSync(),
    );
  }, skip: missing('$switchSamples/citron-profile'));

  test('two profiles and none picked is ambiguous, listing them', () {
    final root = tempDir().path;
    emulator(root, 'eden-profile', edenUser);
    final list = File('$root/$avatorsDir/profiles.dat');
    final data = list.readAsBytesSync();
    final citron = sample('$switchSamples/citron-profile/profiles.dat');
    data.setRange(0x10 + 0xC8, 0x10 + 2 * 0xC8, citron.sublist(0x10, 0x10 + 0xC8));
    list.writeAsBytesSync(data);
    expect(
      () => collect(botw, 'eden', 'botw.nsp', root),
      throwsSigil<SigilAmbiguousException>(
        (e) => e.problem == '$edenUser Eden\n$citronUser citron' && e.profiles.length == 2,
      ),
    );
    final picked = collect(botw, 'eden', 'botw.nsp', root, profile: edenUser.toLowerCase());
    expect(picked.profile, edenUser);
    final inside = collect(botw, 'eden', 'botw.nsp', '$root/$switchSaves/$edenUser');
    expect((inside.profile, inside.identityHash), (edenUser, picked.identityHash));
    expect(listProfiles('eden', root).map((p) => (p.id, p.name)), [(edenUser, 'Eden'), (citronUser, 'citron')]);
    expect(() => listProfiles('pcsx_rearmed', root), throwsSigil<SigilUnsupportedFormatException>());
  }, skip: missing('$switchSamples/citron-profile'));

  test('Xenia reports the profile a header names', () {
    const xuid = 'E030000043414231';
    // Forza Horizon 2's header as Xenia Canary writes one for a save it makes:
    // the container header padded to 0xA000, the maker's XUID as profile_id at
    // 0x371 (xcontent/xcontent_package.cc InitializePackageHeader at 27d11a2).
    final header = ByteData(0xA000);
    final bytes = header.buffer.asUint8List()..setAll(0, ascii.encode('CON '));
    header
      ..setUint32(0x340, 0x971A)
      ..setUint32(0x344, 1)
      ..setUint32(0x348, 2)
      ..setUint32(0x360, 0x4D530AA4)
      ..setUint64(0x371, 0xE030000043414231);
    bytes.setAll(0x971A, ascii.encode('ForzaProfile'));
    final root = tempDir().path;
    writeFiles(root, {
      'content/$xuid/FFFE07D1/00010000/$xuid/Account': Uint8List(404)..fillRange(0, 404, 0xA5),
      'content/$xuid/4D530AA4/00000001/ForzaProfile/PlayerDatabase': utf8.encode('progress'),
      'content/$xuid/4D530AA4/Headers/00000001/ForzaProfile.header': bytes,
    });
    final forza = SigilResult.persisted(platformSlug: 'xbox360', titleId: '4D530AA4', saveId: '4D530AA4', features: 0);
    expect(collect(forza, 'xenia_canary', 'Forza Horizon 2.iso', root).makerProfile, xuid);
  });

  final halo = SigilResult.persisted(platformSlug: 'xbox', titleId: 'MS-004', saveId: '4D530004', features: 0);
  // xemu has no drive until its hdd_path setting names one.
  const xemuDrive = {'hdd_path': '/home/me/.local/share/xemu/xemu/xbox_hdd.qcow2'};
  const xemuBlank = 'xbox/files/xemu-blank/xbox_hdd.qcow2';

  /// Halo's save folders zipped as they sit on a drive's E:.
  Uint8List haloUnit() {
    final archive = Archive();
    final files = {
      'UDATA/4d530004/TitleMeta.xbx': utf8.encode('TitleName=Halo\r\n'),
      'UDATA/4d530004/0A1B2C3D4E5F/SaveMeta.xbx': utf8.encode('Name=Checkpoint\r\n'),
      'UDATA/4d530004/0A1B2C3D4E5F/blam.sav': [
        for (var i = 0; i < 10000; i++) ...[1, 2, 3, 4]
      ],
    };
    for (final name in files.keys.toList()..sort()) {
      archive.add(ArchiveFile.bytes(name, files[name]!)..compression = CompressionType.none);
    }
    return ZipEncoder().encodeBytes(archive);
  }

  // xbased signs a game's saves with a title key of zeros, so its unit is signed
  // again with the key a retail console makes from the disc's, which the client
  // stores with the result.
  test('a stored Xbox result signs xbased\'s saves', () {
    Uint8List signed(List<int> key, List<int> data) =>
        Uint8List.fromList([...data, ...Hmac(sha1, key).convert(data).bytes]);
    final data = List.generate(64, (i) => i);
    final root = tempDir().path;
    final save = File('$root/Partition1/UDATA/4d530004/0A1B2C3D4E5F/check=2Edat')
      ..createSync(recursive: true)
      ..writeAsBytesSync(signed(List.filled(16, 0), data));
    expect(
      () => collect(halo, 'xbased', 'Halo (USA).iso', root),
      throwsSigil<SigilNeedsKeyException>((e) => e.problem == 'xbox_signature_key'),
    );
    final game = SigilResult.persisted(
      platformSlug: 'xbox',
      titleId: 'MS-004',
      saveId: '4D530004',
      features: 0,
      xboxSignatureKey: '101112131415161718191A1B1C1D1E1F',
    );
    const titleKey = [0x5D, 0x95, 0x94, 0x51, 0x18, 0xEC, 0x31, 0x68, 0x25, 0x75, 0x91, 0xA4, 0x96, 0x50, 0x99, 0xB7];
    const name = 'UDATA/4d530004/0A1B2C3D4E5F/check.dat';
    final unit = ZipDecoder().decodeBytes(collect(game, 'xbased', 'Halo (USA).iso', root).data!);
    expect(unit.findFile(name)!.content, signed(titleKey, data));

    // A file no signature accounts for is named, and copied as it is once the user says so.
    save.writeAsBytesSync(data);
    expect(
      () => collect(game, 'xbased', 'Halo (USA).iso', root),
      throwsSigil<SigilCryptoException>((e) => e.problem == name),
    );
    expect(collect(game, 'xbased', 'Halo (USA).iso', root, claimed: [name]).data, isNotNull);
  });

  test('an Xbox restore without a drive image names the one it needs', () {
    final root = tempDir().path;
    expect(
      () => restore(haloUnit(), halo, 'xemu', 'Halo (USA).iso', root, options: xemuDrive),
      throwsSigil<SigilNoTargetException>((e) => e.problem == 'xbox_hdd.qcow2'),
    );
    expect(
      () => restore(haloUnit(), halo, 'xemu', 'Halo (USA).iso', root),
      throwsSigil<SigilInvalidArgException>((e) => e.problem == 'hdd_path'),
    );
  });

  test('an Xbox drive too large to hold in memory is written in parts', () {
    final root = tempDir().path;
    final drive = '$root/xbox_hdd.qcow2';
    const size = 5 * 512 * 1024 * 1024;
    File(drive).writeAsBytesSync(sample(xemuBlank));
    File(drive).openSync(mode: FileMode.append)
      ..truncateSync(size)
      ..closeSync();
    expect(
      () => restore(haloUnit(), halo, 'xemu', 'Halo (USA).iso', root, options: xemuDrive),
      throwsSigil<SigilOomException>(),
    );
    final restored = restore(haloUnit(), halo, 'xemu', 'Halo (USA).iso', root, options: xemuDrive, writesParts: true);
    final back = collect(halo, 'xemu', 'Halo (USA).iso', root, options: xemuDrive);
    expect(back.identityHash, restored.identityHash);
    expect(back.data, isNotNull);
    final length = File(drive).lengthSync();
    expect(length > size && length <= size + 4 * 1024 * 1024, isTrue, reason: 'the drive is $length bytes');
  }, skip: Platform.isWindows ? 'needs sparse files' : missing(xemuBlank));

  test('an Xbox drive is written whole unless parts are asked for', () {
    final drives = <Uint8List>[];
    for (final writesParts in [false, true]) {
      final root = tempDir().path;
      final drive = '$root/xbox_hdd.qcow2';
      File(drive).writeAsBytesSync(sample(xemuBlank));
      // A second name for the same file: written in place, it sees the
      // restore; replaced by a new file, it keeps the old bytes.
      expect(Process.runSync('ln', [drive, '$root/same']).exitCode, 0);
      restore(haloUnit(), halo, 'xemu', 'Halo (USA).iso', root, options: xemuDrive, writesParts: writesParts);
      final now = File(drive).readAsBytesSync();
      expect(_sameBytes(File('$root/same').readAsBytesSync(), now), writesParts, reason: 'writesParts $writesParts');
      drives.add(now);
    }
    expect(_sameBytes(drives[0], drives[1]), isTrue, reason: 'whole and in parts left different drives');
  }, skip: Platform.isWindows ? 'needs hard links' : missing(xemuBlank));

  final romDir = Platform.environment['SIGIL_ROM_DIR'] ?? '';
  test('extract identifies the real ROMs', () {
    const cases = [
      ('psp', 'psp', ['.chd', '.iso'], true),
      ('psx', 'psx', ['.chd', '.bin', '.iso'], true),
      ('ps2', 'ps2', ['.chd', '.iso'], true),
      ('psvita', 'psvita', ['.zip'], false),
      ('3ds', '3ds', ['.3ds', '.cci'], true),
      ('wii', 'wii', ['.rvz', '.iso'], true),
      ('gamecube', 'ngc', ['.rvz', '.iso'], true),
      ('wiiu', 'wiiu', ['.wua'], true),
    ];
    final failures = <String>[];
    for (final (platform, subdir, extensions, binary) in cases) {
      final dir = Directory('$romDir/$subdir');
      if (!dir.existsSync()) continue;
      final roms = sorted(dir)
          .where((f) => extensions.any((e) => f.path.toLowerCase().endsWith(e)))
          .where((f) => !f.uri.pathSegments.last.startsWith('.'))
          .take(5);
      for (final rom in roms) {
        try {
          final r = extract(rom.path, platform: platform);
          if (r.titleId.isEmpty) failures.add('${rom.path}: empty titleId');
          if (binary && r.source != SigilSource.binary) failures.add('${rom.path}: source ${r.source.name}');
        } on SigilException catch (e) {
          failures.add('${rom.path}: $e');
        }
      }
    }
    expect(failures, isEmpty);
  }, skip: romDir.isEmpty ? 'SIGIL_ROM_DIR not set' : false);

  final prodKeys = Platform.environment['SIGIL_PROD_KEYS'] ?? '';
  test('extract reads Switch cartridges with keys', () {
    final xcis = sorted(Directory('$romDir/switch')).where((f) => f.path.toLowerCase().endsWith('.xci')).take(5);
    final key = loadHeaderKeyFromProdKeys(prodKeys);
    expect(key, hasLength(32));
    for (final xci in xcis) {
      for (final r in [
        extract(xci.path, platform: 'switch', prodKeysPath: prodKeys),
        extract(xci.path, platform: 'switch', prodKeysText: File(prodKeys).readAsStringSync()),
      ]) {
        expect(r.titleId, matches(RegExp(r'^01[0-9A-F]{14}$')), reason: xci.path);
        expect(r.source, SigilSource.binary, reason: xci.path);
      }
    }
  }, skip: romDir.isEmpty || prodKeys.isEmpty ? 'SIGIL_ROM_DIR or SIGIL_PROD_KEYS not set' : false);
}

/// The files in [dir] by name, so a capped sample takes the files the other
/// bindings' tests take.
List<File> sorted(Directory dir) => dir.listSync().whereType<File>().toList()..sort((a, b) => a.path.compareTo(b.path));

bool _sameBytes(List<int> a, List<int> b) {
  if (a.length != b.length) return false;
  for (var i = 0; i < a.length; i++) {
    if (a[i] != b[i]) return false;
  }
  return true;
}
