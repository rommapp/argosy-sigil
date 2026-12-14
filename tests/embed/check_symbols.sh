#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Usage: check_symbols.sh <system libz.a> <sigil library>...
# Fails when a sigil library defines or calls a global symbol the system zlib
# defines, and lists the shared names.
set -eu

defined() {
    nm -g --defined-only "$1" | awk 'NF == 3 { print $3 }' | sort -u
}

undefined() {
    nm -u "$1" | awk 'NF >= 1 && !/:$/ { print $NF }' | sort -u
}

system_zlib=$1
shift
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT

defined "$system_zlib" > "$scratch/zlib"
status=0
for lib in "$@"; do
    defined "$lib" > "$scratch/defined"
    undefined "$lib" > "$scratch/undefined"
    both=$(comm -12 "$scratch/zlib" "$scratch/defined")
    calls=$(comm -12 "$scratch/zlib" "$scratch/undefined")
    if [ -n "$both" ]; then
        echo "$lib defines names the system zlib defines:"
        echo "$both"
        status=1
    fi
    if [ -n "$calls" ]; then
        echo "$lib calls names the system zlib defines:"
        echo "$calls"
        status=1
    fi
    if [ -z "$both$calls" ]; then
        echo "$lib: no name shared with $system_zlib"
    fi
done
exit $status
