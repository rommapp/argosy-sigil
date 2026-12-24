# Building and testing

## Building

```sh
cmake -B build -S .
cmake --build build
```

Every platform and container reader is always compiled. There is no
build-time toggle for what sigil can read, deliberately: sigil is
embedded by larger applications, and a consumer expects a format to work
rather than to find out at integration time that a flag dropped it.

The options that remain choose what gets produced, not what sigil
understands:

| Option | Effect |
|---|---|
| `-DSIGIL_BUILD_SHARED=ON` | Build a shared library (`libsigil.so`, `libsigil.dylib`, `sigil.dll`) instead of a static one |
| `-DSIGIL_BUILD_CLI=OFF` | Skip the `sigil(1)` reference CLI ([cli.md](cli.md)) |
| `-DSIGIL_BUILD_TESTS=OFF` | Skip tests |

### Windows

sigil builds with MSVC and with MinGW-w64. Which one depends on what links
it:

| Consumer | Build sigil with | Why |
|---|---|---|
| C or C++ built with MSVC | MSVC | `.lib` archives link only into MSVC builds |
| Python | MSVC | CPython on Windows compiles extensions with MSVC |
| Go | MinGW-w64 | cgo links with gcc, which can't read MSVC's `.lib` archives |

With MSVC, from a Developer Command Prompt or any shell where CMake finds
Visual Studio:

```sh
cmake -B build -S .
cmake --build build --config Release
ctest --test-dir build -C Release
```

The Visual Studio generator puts the libraries in `build\Release\`
(`sigil.lib`, `sigil_chdr.lib`, ...; `sigil.dll` with its import library
`sigil.lib` in a shared build). Link a shared build with `SIGIL_SHARED`
defined, which CMake's `target_link_libraries(... sigil)` does for you.

With MinGW-w64, from an MSYS2 UCRT64 shell (`pacman -S
mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake
mingw-w64-ucrt-x86_64-ninja`):

```sh
cmake -B build -S . -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

Every path sigil takes is UTF-8, on Windows too: sigil opens files through
the wide-character calls, so a ROM named in Japanese opens. Pass paths
from `wchar_t` APIs through `WideCharToMultiByte(CP_UTF8, ...)`, not the
ANSI code page. The Python, Go and Dart bindings already pass UTF-8. Relative
save paths (`listing`, `write`, `remove`) use `/`; Windows accepts it.

CI builds and tests both: MSVC with the Python binding, and MinGW-w64
with the Go binding. The library reaches POSIX names through
`src/sigil_compat.h`, which CMake force-includes into every source on
MSVC; tests reach files and folders through `tests/test_fs.h`. To catch
a header or call Windows lacks before CI does, cross-build with
MinGW-w64 (`brew install mingw-w64` on macOS) using a toolchain file that
sets `CMAKE_SYSTEM_NAME` to `Windows` and the compilers to
`x86_64-w64-mingw32-gcc` and `x86_64-w64-mingw32-g++`:

```sh
cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=mingw.cmake
cmake --build build-win
```

MinGW ships some POSIX names MSVC lacks (`strcasecmp`, `dirent.h`), so a
clean cross-build doesn't prove the MSVC build; CI does.

## Embedding

A CMake project can build sigil as part of its own tree:

```cmake
set(SIGIL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SIGIL_BUILD_CLI   OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/sigil)
target_link_libraries(app PRIVATE sigil)
```

Linking `sigil` brings `include/sigil.h` onto the include path and, for a
static build, the vendored archives sigil needs. `SIGIL_BUILD_SHARED` picks
a shared or static library as it does in a standalone build. When sigil is
a subdirectory, `SIGIL_BUILD_TESTS` and `SIGIL_BUILD_CLI` default to off and
sigil leaves `CMAKE_BUILD_TYPE` to the parent project, so setting them is
only needed to turn the tests or the CLI on.

sigil always builds its own zlib, even when the application links the
system's. That copy is compiled with zlib's `Z_PREFIX`, which renames its
symbols (`z_inflate`, `z_crc32`), so none collides with the system zlib's
`inflate` or `crc32`, whether sigil and zlib are linked statically or as
shared libraries. Code that includes the system `zlib.h` keeps calling
the system zlib. `tests/embed/` is a project of this shape: it links the
system zlib beside sigil and checks that the application's zlib calls reach
the system zlib. CI builds it with sigil static, shared, and beside a
static `libz.a`, and `tests/embed/check_symbols.sh` lists any name a sigil
library shares with the system zlib.

## Release packages

Pushing a `v*` tag runs `.github/workflows/release.yml`, which drafts a
GitHub release holding:

- one C archive each for Linux x86_64, Linux arm64, macOS arm64 (11.0
  and later) and Windows x86_64 (MSVC), with the `sigil` CLI,
  `include/sigil.h`, `shared/` and `static/`;
- Python wheels for Linux x86_64 and aarch64 (manylinux and musllinux),
  macOS arm64 and Windows x86_64, one abi3 wheel each for CPython 3.10
  and later, built by `cibuildwheel` from `[tool.cibuildwheel]` in
  `bindings/python/pyproject.toml`;
- `sigil-<tag>-android.aar`, the Kotlin binding built for arm64-v8a,
  armeabi-v7a, x86_64 and x86;
- `sigil-<tag>-source.tar.gz`, the source with its submodules. The
  "Source code" archives GitHub generates for every release lack the
  submodules (libchdr and tiny-AES-c), so they don't build; use this
  tarball or `git clone --recurse-submodules`.

The draft stays unpublished until a maintainer publishes it. A C archive
or wheel whose build fails, or never gets a runner (GitHub's free macOS
arm64 runners can run out), is left out of the draft instead of holding it
back; the job summary lists what the draft holds, so check it before
publishing. The source tarball and the AAR must build for a draft to be
made. A tag with a pre-release
suffix drafts a pre-release. The same job pushes
`bindings/go/<tag>` at the tagged commit, the tag Go reads the nested
module's versions from.

Running the workflow by hand (`gh workflow run release.yml --ref <branch>`)
builds and tests every package from that branch, named after the commit,
and drafts no release.

Every package carries `LICENSE` and `THIRD_PARTY_LICENSES`: the C
archives and the AAR at their root, the wheels in their `.dist-info`.
`THIRD_PARTY_LICENSES` holds the license of each third-party source
linked into libsigil, read from the license file that source ships with.
`scripts/third_party_licenses.py` writes it; after updating a submodule
or adding to `licenses/`, run it and commit the result. The contract
tests and the release's first job fail when it is out of date.

### Versions

A tag is `vMAJOR.MINOR.PATCH`, optionally followed by `-alpha.N`,
`-beta.N` or `-rc.N`. Each package spells it its own way:

| Tag | `CMakeLists.txt` | `pyproject.toml` | `pubspec.yaml` | `bindings/android/build.gradle.kts` |
|---|---|---|---|---|
| `v2.0.0` | `2.0.0` | `2.0.0` | `2.0.0` | `2.0.0` |
| `v2.0.0-rc.1` | `2.0.0` | `2.0.0rc1` | `2.0.0-rc.1` | `2.0.0-rc.1` |

CMake's `project()` takes numbers only, so a pre-release carries the
version it leads to: `sigil_version()` and the CLI report `2.0.0` for
`v2.0.0-rc.1`. The Dart plugin's podspec and Android build read their
version from `pubspec.yaml`. `bindings/python/uv.lock` records the
Python spelling too. `python3 scripts/set_version.py <tag>` writes the
tag's spelling into all of these at once, and
`python3 scripts/check_version.py <tag>` confirms them; the release's
first job runs the check with `--cli` against the CLI it builds and stops
the release on any mismatch. Without a tag the check confirms that the
packages agree with `pubspec.yaml`, as the contract tests do.

Integrator-facing changes go in [CHANGELOG.md](../CHANGELOG.md) before
the tag. A pre-release and the release that follows it go out in this
order:

1. `python3 scripts/set_version.py v2.0.0-rc.1`, then
   `python3 scripts/check_version.py v2.0.0-rc.1`.
2. Commit the version change and tag that commit `v2.0.0-rc.1`. Pushing
   the tag drafts the pre-release.
3. `python3 scripts/set_version.py v2.0.0` and commit, so the branch
   carries the release's own spelling again.
4. Tag the commit that ships as `v2.0.0` once it passes
   `python3 scripts/check_version.py v2.0.0`.

The shared library has its dependencies built in. The static library
doesn't: link every archive in `static/`, sigil first.

```sh
cc app.c -Iinclude -Lstatic -lsigil -lsigil_chdr -lsigil_lzma -lsigil_zlib -lsigil_zstd -lsigil_aes
```

On MSVC, pass `sigil.lib` and the `sigil_*.lib` files beside it. To link
the shared build, define `SIGIL_SHARED`. The Go binding links with gcc,
so on Windows it needs sigil built with MinGW-w64 from source; the MSVC
archives don't work there.

## Bindings

All the bindings expose the same operations, options and fields.
`bindings/python/test_contract.py` (`make contract`, no toolchain
needed) holds the table of names and fails when a binding drops one, and
keeps the C enums, the JNI descriptors and the Kotlin constructors in
step. A new binding under `bindings/<lang>/` joins that table and gets
its own page under `docs/quickstart-guides/`. `make contract` also runs
`bindings/python/test_docs.py`: every layout row in `src/save_layout.c`
has a page under `docs/platforms/` that documents it, every platform page
states its status, and every relative link and anchor in the README and
`docs/` resolves.

The Kotlin binding's JVM tests (`bindings/android/src/test`) run on this
machine against the JNI library built for the host JDK. Build it with
`-DSIGIL_BUILD_JNI_HOST=ON`, which puts `libsigil-jni` in
`build/bindings/`. Then run `gradle -p tests/kotlin :sigil:testDebugUnitTest`
(Gradle 8.9 or later, with `ANDROID_HOME` set), passing
`-PsigilHostJniDir=<that folder>` when the build folder isn't `build/`. CI
runs the same on Linux.

The Dart binding (`bindings/dart`) is a Flutter FFI plugin. Its tests run
on this machine against a shared libsigil: build one with
`-DSIGIL_BUILD_SHARED=ON`, then run `flutter test` in `bindings/dart` with
`SIGIL_LIBRARY` naming `libsigil.so`, `libsigil.dylib` or `sigil.dll`.
`lib/src/bindings.g.dart` is ffigen's reading of `include/sigil.h`; after
changing the header, run `dart run ffigen --config ffigen.yaml` there
(it needs libclang). `bindings/dart/example` builds the plugin into an app
and runs one collect and restore through it: `flutter create
--platforms=<platform> .` there adds the app's runner, then `flutter run`
or `flutter build`. CI builds and runs it on Linux, macOS and Windows,
and builds it for Android.

### Dart prebuilt libraries

The Flutter plugin compiles sigil from source in the app's own build
(CMake on Linux, Windows and Android, the podspec's script phase on
macOS), so an app needs no step beyond depending on the plugin. Moving
the plugin to prebuilt libraries takes four changes:

1. Release assets the plugin can fetch: a shared `libsigil.so` per
   Android ABI, linked for 16 KiB pages, and a universal macOS
   `libsigil.dylib`, beside the Linux and Windows shared libraries the
   C archives hold. Each is built without a versioned SONAME, since Dart
   opens `libsigil.so` by that name.
2. A build hook (`hook/build.dart`, with `package:hooks` and
   `package:code_assets`) that picks the asset for the target OS and
   architecture, downloads it, checks it against a SHA-256 table in the
   plugin, and reports it as a code asset.
3. ffigen regenerated in `@Native` form against that asset's id, so the
   Dart code no longer opens the library with `DynamicLibrary.open`.
4. The `android/`, `linux/`, `macos/` and `windows/` builds removed from
   the plugin, and the Flutter and Dart SDK minimums in `pubspec.yaml`
   raised to the first release with stable build hooks.

## Testing

```sh
# Synthetic unit tests (fast, no ROMs needed)
cmake --build build && ctest --test-dir build

# Real-ROM integration tests. Point them at a directory with platform
# subdirs (psp/, psx/, ps2/, switch/, 3ds/, wii/, wiiu/, ngc/, psvita/,
# dc/, xbox/, xbox360/).
SIGIL_ROM_DIR=/path/to/roms ctest --test-dir build -R integration

# Switch tests additionally need a prod.keys file
SIGIL_ROM_DIR=/path/to/roms \
SIGIL_PROD_KEYS=/path/to/prod.keys \
ctest --test-dir build -R integration_switch

# Cap samples per platform (default 25). Useful when iterating on a
# library with hundreds of CHDs per platform.
SIGIL_SAMPLE_LIMIT=10 SIGIL_ROM_DIR=/path/to/roms \
ctest --test-dir build -R integration
```

Integration tests skip cleanly with exit code 77 when env vars are
unset, so the public CI without ROMs can still run unit tests.

The same `ctest` run builds and tests the Go and Python bindings against
this build's static libraries when `go` is on the path and
`bindings/python/.venv` (or the Python named by `-DSIGIL_BINDING_PYTHON`)
has cffi and pytest. Shared and sanitized builds leave them out.

Save tests read real save files from `tests/fixtures/saves/`. The files
aren't committed, only their manifests, so a test skips when its
platform's samples are absent. A test that asks for a sample it can't find
fails; one whose samples come from more than one place skips each check
without its own samples instead, and skips when none ran. [tests/fixtures/saves/README.md](../tests/fixtures/saves/README.md)
explains how to add samples.

## Fuzzing

```sh
# Fuzz the card parsers. The default engine mutates the given samples
# under the address and undefined-behaviour sanitizers and works with any
# clang; pass -DSIGIL_FUZZ_ENGINE=libfuzzer with a clang that ships libFuzzer.
cmake -S . -B build-fuzz -DSIGIL_BUILD_FUZZERS=ON -DSIGIL_BUILD_TESTS=OFF \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build-fuzz --target fuzz_card
./build-fuzz/fuzz_card 1000000 1 tests/fixtures/saves/psx/files/*/*

# Fuzz sync. fuzz_sync restores PS1 units and collects them with a companion; fuzz_sync_volumes
# runs each input through Sega CD and Saturn (per-game and shared volumes),
# flycast, and Dolphin's GCI folder and raw card. Both abort when a unit that restored
# doesn't collect back to the same saves, unchanged.
cmake --build build-fuzz --target fuzz_sync fuzz_sync_volumes
./build-fuzz/fuzz_sync 100000 1 tests/fixtures/saves/psx/files/*/*
./build-fuzz/fuzz_sync_volumes 20000 1 tests/fixtures/saves/saturn/files/*/* \
  tests/fixtures/saves/segacd/files/*/* tests/fixtures/saves/dc/files/*/*.bin \
  tests/fixtures/saves/ngc/files/*/*.gci

# fuzz_sync_profiles takes a unit's members as "name<TAB>data" lines and
# restores them into an Eden and a Cemu folder; it aborts on a write outside
# the game's folders, or a restore that doesn't collect back unchanged.
cmake --build build-fuzz --target fuzz_sync_profiles
./build-fuzz/fuzz_sync_profiles 300000 1 fuzz/seeds/sync_profiles*.txt
```

The fuzzers stay out of `ctest`: they need the fuzz build, and a useful
run takes minutes.
