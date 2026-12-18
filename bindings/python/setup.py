# SPDX-License-Identifier: MPL-2.0
# The extension links the static libraries build_sigil.py names, so build them first
# (make lib, or the cmake commands in README.md). cffi compiles against Python's
# limited API, so one wheel per platform serves every Python from 3.10 on.
from setuptools import setup

setup(
    cffi_modules=["build_sigil.py:ffibuilder"],
    options={"bdist_wheel": {"py_limited_api": "cp310"}},
)
