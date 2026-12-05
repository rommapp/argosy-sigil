# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.16)

set(PROJECT_NAME "argosy_sigil")
project(${PROJECT_NAME} LANGUAGES C)

add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../src" "${CMAKE_CURRENT_BINARY_DIR}/shared")

set(argosy_sigil_bundled_libraries
  $<TARGET_FILE:sigil>
  PARENT_SCOPE
)
