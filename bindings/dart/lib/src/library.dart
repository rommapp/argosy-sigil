// SPDX-License-Identifier: MPL-2.0
import 'dart:convert';
import 'dart:ffi';
import 'dart:io';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'bindings.g.dart';

/// The library the plugin builds, or the one `SIGIL_LIBRARY` names: a
/// libsigil built with `-DSIGIL_BUILD_SHARED=ON`, for running outside a
/// Flutter app, as the binding's tests do.
DynamicLibrary _open() {
  final override = Platform.environment['SIGIL_LIBRARY'];
  if (override != null && override.isNotEmpty) return DynamicLibrary.open(override);
  if (Platform.isMacOS || Platform.isIOS) {
    try {
      return DynamicLibrary.open('argosy_sigil.framework/argosy_sigil');
    } on ArgumentError {
      return DynamicLibrary.process();
    }
  }
  if (Platform.isAndroid || Platform.isLinux) return DynamicLibrary.open('libsigil.so');
  if (Platform.isWindows) return DynamicLibrary.open('sigil.dll');
  throw UnsupportedError('sigil has no library for ${Platform.operatingSystem}');
}

final SigilBindings sigil = SigilBindings(_open());

Uint8List _pointerBytes(Pointer<Char> chars, int? cap) {
  if (chars == nullptr) return Uint8List(0);
  final bytes = chars.cast<Uint8>();
  var length = 0;
  while ((cap == null || length < cap) && bytes[length] != 0) {
    length++;
  }
  return bytes.asTypedList(length);
}

List<int> _arrayBytes(Array<Char> chars, int cap) => [for (var i = 0; i < cap && chars[i] != 0; i++) chars[i] & 0xFF];

/// A NUL-terminated UTF-8 string sigil returned or filled in. Bytes that
/// aren't UTF-8 decode as U+FFFD.
String readString(Pointer<Char> chars, [int? cap]) => utf8.decode(_pointerBytes(chars, cap), allowMalformed: true);

/// A `char[n]` member of a sigil struct.
String readChars(Array<Char> chars, int cap) => utf8.decode(_arrayBytes(chars, cap), allowMalformed: true);

/// A save name stored on a card or volume, `char[n]` in a sigil struct.
String readNameChars(Array<Char> chars, int cap) => decodeName(_arrayBytes(chars, cap));

/// A save name stored on a card or volume, at most [cap] bytes at [chars].
String readName(Pointer<Char> chars, int cap) => decodeName(_pointerBytes(chars, cap));

/// A name stored on a card or volume, which may hold bytes that aren't UTF-8
/// (a Japanese game's Shift JIS). Each such byte decodes to the lone
/// surrogate U+DC80 to U+DCFF, as Python's surrogateescape does, so
/// [encodeName] gives back the same bytes when the name is passed in
/// `claimed`.
String decodeName(List<int> bytes) {
  final out = StringBuffer();
  var i = 0;
  while (i < bytes.length) {
    final n = _sequenceLength(bytes, i);
    if (n == 0) {
      out.writeCharCode(0xDC00 + bytes[i]);
      i++;
    } else {
      out.write(utf8.decode(bytes.sublist(i, i + n)));
      i += n;
    }
  }
  return out.toString();
}

/// The bytes [decodeName] read [name] from.
Uint8List encodeName(String name) {
  final out = BytesBuilder(copy: false);
  for (final rune in name.runes) {
    if (rune >= 0xDC80 && rune <= 0xDCFF) {
      out.addByte(rune - 0xDC00);
    } else {
      out.add(utf8.encode(String.fromCharCode(rune)));
    }
  }
  return out.takeBytes();
}

/// The length of the well-formed UTF-8 sequence at [i], or 0 when the byte
/// there doesn't start one (RFC 3629, section 4).
int _sequenceLength(List<int> bytes, int i) {
  final lead = bytes[i];
  if (lead < 0x80) return 1;
  final int n;
  if (lead >= 0xC2 && lead <= 0xDF) {
    n = 2;
  } else if (lead >= 0xE0 && lead <= 0xEF) {
    n = 3;
  } else if (lead >= 0xF0 && lead <= 0xF4) {
    n = 4;
  } else {
    return 0;
  }
  if (i + n > bytes.length) return 0;
  for (var k = 1; k < n; k++) {
    if (bytes[i + k] & 0xC0 != 0x80) return 0;
  }
  final second = bytes[i + 1];
  if ((lead == 0xE0 && second < 0xA0) ||
      (lead == 0xED && second > 0x9F) ||
      (lead == 0xF0 && second < 0x90) ||
      (lead == 0xF4 && second > 0x8F)) {
    return 0;
  }
  return n;
}

/// Copies [value] into a `char[cap]` member, cut to fit with its NUL.
void writeChars(Array<Char> chars, int cap, String value) {
  final bytes = utf8.encode(value);
  final n = bytes.length < cap - 1 ? bytes.length : cap - 1;
  for (var i = 0; i < n; i++) {
    chars[i] = bytes[i];
  }
  chars[n] = 0;
}

extension ArenaStrings on Arena {
  Pointer<Char> string(String value) => value.toNativeUtf8(allocator: this).cast();

  Pointer<Char> stringOrNull(String? value) => value == null ? nullptr : string(value);

  /// An array of [values] as C strings, with room for one entry when empty.
  Pointer<Pointer<Char>> strings(List<String> values) {
    final array = call<Pointer<Char>>(values.isEmpty ? 1 : values.length);
    for (var i = 0; i < values.length; i++) {
      array[i] = string(values[i]);
    }
    return array;
  }

  /// An array of save names as C strings, each the bytes [decodeName] read
  /// it from.
  Pointer<Pointer<Char>> names(List<String> values) {
    final array = call<Pointer<Char>>(values.isEmpty ? 1 : values.length);
    for (var i = 0; i < values.length; i++) {
      final name = encodeName(values[i]);
      final buffer = call<Uint8>(name.length + 1);
      buffer.asTypedList(name.length).setAll(0, name);
      array[i] = buffer.cast();
    }
    return array;
  }

  /// [data] copied to C memory, with one byte to spare so an empty list
  /// still points somewhere.
  Pointer<Uint8> bytes(Uint8List data) {
    final buffer = call<Uint8>(data.length + 1);
    buffer.asTypedList(data.length).setAll(0, data);
    return buffer;
  }
}

/// The [length] bytes at [data], copied out of C memory, or null when
/// [data] is NULL.
Uint8List? copyBytes(Pointer<Uint8> data, int length) =>
    data == nullptr ? null : Uint8List.fromList(data.asTypedList(length));
