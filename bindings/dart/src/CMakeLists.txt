# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.16)
project(argosy_sigil_library C)

# The plugin ships sigil as the shared library the Dart code opens, built from
# the repository this plugin sits in (bindings/dart). An app that vendors the
# plugin elsewhere passes -DSIGIL_ROOT=<path to the sigil checkout>.
if(NOT DEFINED SIGIL_ROOT)
    get_filename_component(SIGIL_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../.. ABSOLUTE)
endif()

set(SIGIL_BUILD_CLI    OFF CACHE BOOL "" FORCE)
set(SIGIL_BUILD_TESTS  OFF CACHE BOOL "" FORCE)
set(SIGIL_BUILD_SHARED ON  CACHE BOOL "" FORCE)
# Flutter bundles the file the target builds, and Dart opens it as libsigil.so,
# so the library carries no version suffix.
set(CMAKE_PLATFORM_NO_VERSIONED_SONAME ON)
add_subdirectory(${SIGIL_ROOT} sigil-build)

if(ANDROID)
    # Android 15 devices may use 16 KiB pages.
    target_link_options(sigil PRIVATE "-Wl,-z,max-page-size=16384")
endif()
