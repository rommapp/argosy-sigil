# Dart binding for argosy-sigil

A Flutter FFI plugin over sigil's C library for Android, Linux, macOS and
Windows: identify a game from its ROM, find the saves an emulator keeps for
it, and collect and restore them as the unit RomM stores.

## Adding it to an app

The plugin builds sigil from the repository it sits in, so vendor sigil as
a git submodule and depend on the plugin by path. pub's git dependencies
don't fetch sigil's own submodules (libchdr, tiny-AES-c).

```sh
git submodule add https://github.com/rommapp/argosy-sigil.git third_party/argosy-sigil
git submodule update --init --recursive
```

```yaml
dependencies:
  argosy_sigil:
    path: third_party/argosy-sigil/bindings/dart
```

Android, Linux and Windows build sigil with CMake inside Flutter's own
build. macOS builds it from a CocoaPods script phase, which needs `cmake`
on the `PATH` or from Homebrew.

## Usage

[docs/quickstart-guides/dart.md](../../docs/quickstart-guides/dart.md):
identify, locate, hash, sync, with what each call requires and returns.
Every call blocks the isolate it runs on; run `collect` and `restore` in a
background isolate (`Isolate.run`) from a Flutter UI.

## Development

[docs/building.md](../../docs/building.md#bindings) covers the tests, the
example app, and regenerating `lib/src/bindings.g.dart` with ffigen after
`include/sigil.h` changes.
