// SPDX-License-Identifier: MPL-2.0
import 'dart:io';
import 'dart:isolate';
import 'dart:typed_data';

import 'package:argosy_sigil/argosy_sigil.dart';

/// Collects a Game Boy save, restores it into another folder and collects it
/// back, in a background isolate as an app would. Prints one line, and
/// writes it to the file SIGIL_EXAMPLE_OUT names as well (a Windows app has
/// no console to print to; a sandboxed macOS app can't write outside its
/// container), then exits: 0 when the round trip kept the save.
Future<void> main() async {
  final line = await Isolate.run(roundTrip);
  // print reaches Android's log as well; Dart's stdout there goes nowhere.
  // ignore: avoid_print
  print(line);
  final out = Platform.environment['SIGIL_EXAMPLE_OUT'];
  try {
    if (out != null) File(out).writeAsStringSync('$line\n');
  } finally {
    exit(line.startsWith('ok') ? 0 : 1);
  }
}

String roundTrip() {
  final temp = Directory.systemTemp.createTempSync('sigil-example-');
  try {
    final source = Directory('${temp.path}/source')..createSync();
    final target = Directory('${temp.path}/target')..createSync();
    File('${source.path}/Tetris.srm').writeAsBytesSync(Uint8List.fromList(List.generate(8192, (i) => i & 0xFF)));
    final game = SigilResult.persisted(platformSlug: 'gb', titleId: '', saveId: '', features: 0);
    final collected = collect(game, 'gambatte', 'Tetris.gb', source.path);
    final restored = restore(collected.data!, game, 'gambatte', 'Tetris.gb', target.path);
    final back = collect(game, 'gambatte', 'Tetris.gb', target.path, state: restored.state);
    final kept = back.identityHash == collected.identityHash && !back.changed;
    return '${kept ? 'ok' : 'failed'}: sigil ${version()}, ${layouts('gb').length} gb layouts, '
        'identity ${back.identityHash}';
  } on SigilException catch (e) {
    return 'failed: $e';
  } finally {
    temp.deleteSync(recursive: true);
  }
}
