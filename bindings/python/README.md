# sigil Python binding

cffi-based (API mode) Python binding for the sigil C library. The extension
statically links libsigil and its bundled decompression/crypto libs, so the
resulting module has no runtime dependency on the C build tree.

## Install a release wheel

Each GitHub release carries one wheel per platform, built against
Python's stable ABI, so it installs on every CPython from 3.10 on: Linux
x86_64 and aarch64 for glibc (manylinux) and musl (musllinux, Alpine),
macOS arm64 and Windows x86_64.

```sh
pip install https://github.com/rommapp/argosy-sigil/releases/download/v2.1.1/argosy_sigil-2.1.1-cp310-abi3-musllinux_1_2_x86_64.whl
```

The release's asset list names each wheel.

## Build

Requires Python >= 3.10, cffi, CMake, and a C compiler.

```sh
cd bindings/python
python3 -m venv .venv && . .venv/bin/activate
pip install cffi setuptools pytest
make build        # cmake the static libs into ../../build-python, then compile the extension in-place
make test         # build + pytest
```

Once `make lib` has built the static libraries, `pip install .` or
`python -m build --wheel` builds the extension into a wheel. The release
wheels come from `cibuildwheel` with the settings in `pyproject.toml`.

On Windows, without `make`, build sigil with MSVC and point
`build_sigil.py` at the configuration's folder
([docs/building.md](../../docs/building.md#windows)):

```bat
cd bindings\python
python -m venv .venv && .venv\Scripts\activate
pip install cffi setuptools pytest
cmake -B ..\..\build-python -S ..\.. -DSIGIL_BUILD_CLI=OFF -DSIGIL_BUILD_TESTS=OFF
cmake --build ..\..\build-python --config Release --target sigil
set SIGIL_LIB_DIR=..\..\build-python\Release
python build_sigil.py
python -m pytest test_sigil.py test_content_hash.py
```

## Usage

[docs/quickstart-guides/python.md](../../docs/quickstart-guides/python.md): identify, locate, hash, sync,
with what each call requires and returns.
