# SPDX-License-Identifier: MPL-2.0
# The extension links the static libraries build_sigil.py names, so build them first
# (make lib, or the cmake commands in README.md). cffi compiles against Python's
# limited API, so one wheel per platform serves every Python from 3.10 on.
import shutil
from pathlib import Path

from setuptools import setup

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

# license-files only reaches files inside this folder, so the repository's
# license texts are copied in beside pyproject.toml.
for name in ("LICENSE", "THIRD_PARTY_LICENSES"):
    shutil.copyfile(ROOT / name, HERE / name)

setup(
    cffi_modules=["build_sigil.py:ffibuilder"],
    options={"bdist_wheel": {"py_limited_api": "cp310"}},
)
