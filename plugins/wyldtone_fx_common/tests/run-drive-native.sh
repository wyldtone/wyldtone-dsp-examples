#!/bin/sh
# Native regression for the two v0.2 drive effects, without SDK/Docker.
set -eu
common=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
plugins=$(dirname "$common")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cxx=${CXX:-c++}
for name in WarmDrive ModernDistortion; do
    "$cxx" -std=c++17 -O2 -Wall -Wextra -DWYLDFX_NATIVE_TEST \
        -I "$plugins/0xFXAmpCollection/tests/include" \
        "$plugins/$name/plugin.cpp" "$common/FxShell.cpp" \
        "$common/tests/drive_v02_test.cpp" -o "$tmp/$name-test"
    "$tmp/$name-test"
done
