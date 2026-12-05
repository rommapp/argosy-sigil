// SPDX-License-Identifier: MPL-2.0

/// Identifies games from their ROMs and moves their saves for RomM clients,
/// through the sigil C library. docs/quickstart-guides/dart.md walks the
/// three steps: identify the game, locate its saves, hash or sync them.
library;

export 'src/files.dart' show layoutSubdirs, listSaveRoot;
export 'src/sigil.dart';
export 'src/types.dart';
