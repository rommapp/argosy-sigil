# Changelog

What changes for an application that calls sigil, release by release.
Versions follow [semver](https://semver.org): a major version may change
the C API, a binding's API or a unit's shape; a minor version adds to
them; a patch fixes behaviour without changing any of them. Every binding
releases in lockstep with the C library, and units collected by an older
version keep restoring ([sync.md](docs/sync.md)).

## 2.0.0

[Migrating to 2.0](docs/migrating-to-v2.md) walks through the changes
for each client, from the calls it makes today.

### Breaking

<!-- One entry per change a 1.x caller must act on: the call or field, what it does now, what to do. -->

- Go: the module is `github.com/rommapp/argosy-sigil/bindings/go/v2`.
  Change the import path, and point a `replace` directive at a checkout
  of the release tag ([Go quickstart](docs/quickstart-guides/go.md#0-add-the-module)).

### Changed

<!-- Behaviour a caller sees differently without changing its calls. -->

- Kotlin: the JNI library links with 16 KiB page alignment, so it loads
  on Android 15 devices that use 16 KiB pages.
- Collect and restore for a game that gained an id (a Saturn or Sega CD
  disc's product number, a `title_id` RomM now sends) take the state
  sigil kept under the content's stem: saves claimed before stay the
  game's, and its first restore is no false `SIGIL_ERR_CONFLICT`
  ([sync.md](docs/sync.md#state)).

### Added

<!-- New calls, fields, options, platforms and emulators. -->

- Prebuilt packages on each GitHub release, beside the C archives:
  - Python wheels for CPython 3.10 and later on Linux x86_64 and aarch64
    (glibc and musl), macOS arm64 and Windows x86_64;
  - a Kotlin AAR built for arm64-v8a, armeabi-v7a, x86_64 and x86;
  - `sigil-<tag>-source.tar.gz`, the source with the submodules that
    GitHub's generated archives leave out.
- Every release package carries `THIRD_PARTY_LICENSES`, the licenses of
  the libraries linked into sigil, beside `LICENSE`.
- Python: `pip install .` in `bindings/python` builds the extension into
  the package once sigil's static libraries are built.

### Migration

See [Migrating to 2.0](docs/migrating-to-v2.md).
