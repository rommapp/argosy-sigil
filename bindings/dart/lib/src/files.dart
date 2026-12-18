// SPDX-License-Identifier: MPL-2.0
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import 'library.dart';

const _subdirCap = 16;

/// Subfolders under the save root a layout writes into, so the caller knows
/// what to list.
List<String> layoutSubdirs(String core) => using((arena) {
      final out = arena<Pointer<Char>>(_subdirCap);
      final n = sigil.sigil_save_layout_subdirs(arena.string(core), out, _subdirCap);
      return [for (var i = 0; i < n; i++) readString(out[i])];
    });

/// The top folder of the emulator's base on a folder layout, or null.
String? layoutTop(String core) => using((arena) {
      final top = sigil.sigil_save_layout_top(arena.string(core));
      return top == nullptr ? null : readString(top);
    });
