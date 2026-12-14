# SPDX-License-Identifier: MPL-2.0
# An application that links the system zlib and embeds sigil with
# add_subdirectory. Each arrangement fails differently when sigil's zlib keeps
# a name the system zlib also defines: a shared libsigil hands the
# application its own zlib in place of the system's, and a static libsigil
# beside a static libz.a (-DZLIB_USE_STATIC_LIBS=ON) fails to link.
cmake_minimum_required(VERSION 3.16)
project(sigil_embed C)

find_package(ZLIB REQUIRED)

set(SIGIL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SIGIL_BUILD_CLI   OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. sigil)

add_executable(embed_consumer main.c)
target_link_libraries(embed_consumer PRIVATE sigil ZLIB::ZLIB)

enable_testing()
add_test(NAME embed_consumer COMMAND embed_consumer)
