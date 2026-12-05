// SPDX-License-Identifier: MPL-2.0
import 'dart:ffi';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'bindings.g.dart';
import 'library.dart';

const subdirListDepth = 12;
const _baseSearchDepth = 5;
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

/// Root-relative paths of the files directly in [root] plus those under the
/// layout's subfolders, twelve levels deep. On a layout with profiles whose
/// base sits below [root], the subfolders under each such base.
List<String> listSaveRoot(String root, String core) {
  final out = <String>[];
  final directory = Directory(root);
  if (directory.existsSync()) {
    for (final entry in directory.listSync(followLinks: false)) {
      if (_kind(entry) == FileSystemEntityType.file) out.add(_name(entry));
    }
  }
  var bases = [''];
  final top = layoutTop(core);
  if (top != null && !Directory('$root/$top').existsSync()) {
    final found = _basesBelow(root, top);
    if (found.isNotEmpty) bases = found;
  }
  for (final base in bases) {
    for (final subdir in layoutSubdirs(core)) {
      final relative = base.isEmpty ? subdir : '$base/$subdir';
      _listRecursive('$root/$relative', relative, subdirListDepth, out);
    }
  }
  return out;
}

void _listRecursive(String directory, String relative, int depth, List<String> out) {
  if (depth == 0 || !Directory(directory).existsSync()) return;
  for (final entry in Directory(directory).listSync(followLinks: false)) {
    final path = '$relative/${_name(entry)}';
    switch (_kind(entry)) {
      case FileSystemEntityType.file:
        out.add(path);
      case FileSystemEntityType.directory:
        _listRecursive(entry.path, path, depth - 1, out);
      default:
        break;
    }
  }
}

/// Root-relative folders under [root] that hold the layout's top folder.
/// Links aren't followed.
List<String> _basesBelow(String root, String top) {
  final found = <String>[];
  void walk(String directory, String relative, int depth) {
    if (depth == 0) return;
    final List<FileSystemEntity> entries;
    try {
      entries = Directory(directory).listSync(followLinks: false);
    } on FileSystemException {
      return;
    }
    for (final entry in entries.whereType<Directory>()) {
      final name = _name(entry);
      if (name == top) {
        if (relative.isNotEmpty) found.add(relative);
      } else {
        walk(entry.path, relative.isEmpty ? name : '$relative/$name', depth - 1);
      }
    }
  }

  walk(root, '', _baseSearchDepth);
  return found;
}

/// A folder or a regular file, following a link to what it points at, as
/// the other bindings' listings do. A link that points nowhere is neither.
FileSystemEntityType _kind(FileSystemEntity entry) =>
    entry is Link ? FileSystemEntity.typeSync(entry.path) : FileSystemEntity.typeSync(entry.path, followLinks: false);

String _name(FileSystemEntity entry) {
  final path = entry.path;
  final cut = Platform.isWindows ? path.lastIndexOf(RegExp(r'[/\\]')) : path.lastIndexOf('/');
  return path.substring(cut + 1);
}

final _random = Random.secure();

/// Writes [data] as the file at [path], whole: the bytes go to a temporary
/// file beside it, which is renamed over the file, so a write that fails
/// leaves the file as it was. The file keeps its permissions.
void replaceFile(String path, Uint8List data) {
  final file = File(path);
  file.parent.createSync(recursive: true);
  final temp = _createTemp(file.parent.path);
  try {
    final out = temp.openSync(mode: FileMode.writeOnly);
    try {
      out.writeFromSync(data);
      out.flushSync();
    } finally {
      out.closeSync();
    }
    _keepPermissions(path, temp.path);
    temp.renameSync(path);
  } catch (_) {
    try {
      temp.deleteSync();
    } on FileSystemException {
      // The temporary file is already gone.
    }
    rethrow;
  }
}

File _createTemp(String directory) {
  for (var attempt = 0;; attempt++) {
    final name = List.generate(8, (_) => _random.nextInt(256).toRadixString(16).padLeft(2, '0')).join();
    final temp = File('$directory/.sigil-$name.tmp');
    try {
      temp.createSync(exclusive: true);
      return temp;
    } on FileSystemException {
      if (attempt == 63 || !temp.existsSync()) rethrow;
    }
  }
}

final int Function(Pointer<Char>, int)? _chmod = Platform.isWindows
    ? null
    : DynamicLibrary.process()
        .lookupFunction<Int Function(Pointer<Char>, UnsignedInt), int Function(Pointer<Char>, int)>('chmod');

void _keepPermissions(String path, String temp) {
  final chmod = _chmod;
  if (chmod == null) return;
  final stat = FileStat.statSync(path);
  if (stat.type == FileSystemEntityType.notFound) return;
  final rc = using((arena) => chmod(arena.string(temp), stat.mode & 0xFFF));
  if (rc != 0) throw FileSystemException('chmod failed', temp);
}

/// The open, write, part-write and remove callbacks sigil calls for one
/// save root. They run on the isolate that made them, inside the sigil call,
/// and are closed once it returns.
class SaveRootIo {
  SaveRootIo(this.root);

  final String root;

  late final NativeCallable<sigil_save_open_fnFunction> open =
      NativeCallable<sigil_save_open_fnFunction>.isolateLocal(_open);
  late final NativeCallable<sigil_save_write_fnFunction> write =
      NativeCallable<sigil_save_write_fnFunction>.isolateLocal(_write, exceptionalReturn: -1);
  late final NativeCallable<sigil_save_write_at_fnFunction> writeAt =
      NativeCallable<sigil_save_write_at_fnFunction>.isolateLocal(_writeAt, exceptionalReturn: -1);
  late final NativeCallable<sigil_save_remove_fnFunction> remove =
      NativeCallable<sigil_save_remove_fnFunction>.isolateLocal(_remove, exceptionalReturn: -1);

  void close() {
    open.close();
    write.close();
    writeAt.close();
    remove.close();
  }

  String _path(Pointer<Char> relative) => '$root/${readString(relative)}';

  Pointer<sigil_io> _open(Pointer<Void> _, Pointer<Char> relative) =>
      using((arena) => sigil.sigil_io_open_file(arena.string(_path(relative))));

  int _write(Pointer<Void> _, Pointer<Char> relative, Pointer<Uint8> data, int length) {
    try {
      replaceFile(_path(relative), data.asTypedList(length));
      return 0;
    } on FileSystemException {
      return -1;
    }
  }

  /// Writes part of a file that is there, stored before it returns: an Xbox
  /// drive image gets only what changed.
  int _writeAt(Pointer<Void> _, Pointer<Char> relative, int offset, Pointer<Uint8> data, int length) {
    final file = File(_path(relative));
    if (FileSystemEntity.typeSync(file.path) != FileSystemEntityType.file) return -1;
    try {
      final out = file.openSync(mode: FileMode.append);
      try {
        out.setPositionSync(offset);
        out.writeFromSync(data.asTypedList(length));
        out.flushSync();
      } finally {
        out.closeSync();
      }
      return 0;
    } on FileSystemException {
      return -1;
    }
  }

  int _remove(Pointer<Void> _, Pointer<Char> relative) {
    final name = readString(relative);
    try {
      if (name.endsWith('/')) {
        Directory('$root/$name').deleteSync();
      } else {
        File('$root/$name').deleteSync();
      }
      return 0;
    } on FileSystemException {
      return -1;
    }
  }
}
