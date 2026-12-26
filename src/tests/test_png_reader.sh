#!/bin/sh
# Exercise the Windows wrapper against the installed libpng, with compiler intrinsic shims.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
mkdir -p "$root/out/tmp"
work=$(mktemp -d "$root/out/tmp/png-reader.XXXXXX")
trap 'rm -rf "$work"' EXIT
cp "$root/src/JPEGView/PNGWrapper.cpp" "$work/"
cat > "$work/stdafx.h" <<'CPP'
#include <cstddef>
#include <cstdint>
#include <cstring>
#define _byteswap_ushort __builtin_bswap16
#define _byteswap_ulong __builtin_bswap32
CPP
"${CXX:-c++}" -std=c++17 -g -fsanitize=address -fno-omit-frame-pointer \
    $(pkg-config --cflags libpng) -I"$root/src/JPEGView" "$work/PNGWrapper.cpp" \
    "$root/src/tests/test_png_reader.cpp" $(pkg-config --libs libpng) -o "$work/test"
ASAN_OPTIONS=detect_leaks=1 "$work/test"
