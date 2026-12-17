#!/bin/bash
# SPDX-FileCopyrightText: 2026 Hill Rush contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Cross-compiles the Windows build in a container and writes
# dist/HillRush-<version>-windows-x64.zip (a single self-contained HillRush.exe).
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
version=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$root/CMakeLists.txt" | head -1)
image=hillrush-win-build:1
stage="$root/build-windows"
dist="$root/dist"
name="HillRush-$version-windows-x64"

rm -rf "$stage"
mkdir -p "$stage/out/$name" "$dist"
umask 022

docker build -q -t "$image" "$root/packaging/windows" >/dev/null
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$root":/src:ro -v "$stage/out":/out "$image" bash -c "
        set -e
        cmake -S /src -B /tmp/build -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchain-mingw-w64.cmake \
            -DCMAKE_BUILD_TYPE=Release
        cmake --build /tmp/build -j\$(nproc)
        x86_64-w64-mingw32-strip -o /out/$name/HillRush.exe /tmp/build/bin/HillRush.exe
        cp /tmp/build/bin/hillrush_tests.exe /out/
        echo '== DLLs the exe needs:'
        x86_64-w64-mingw32-objdump -p /out/$name/HillRush.exe | grep 'DLL Name' | sort
    "

# Licences: COPYING, LICENSES/, the third-party manifest and the MinGW-w64 runtime's
# notices (the exe links it statically); the build stops if any is missing.
out="$stage/out/$name"
"$root/scripts/make-licence-manifest.sh" | sed 's/$/\r/' > "$out/THIRD-PARTY-LICENSES.txt"
sed 's/$/\r/' "$root/COPYING" > "$out/COPYING"
mkdir -p "$out/LICENSES"
for f in "$root"/LICENSES/*.txt; do sed 's/$/\r/' "$f" > "$out/LICENSES/$(basename "$f")"; done
docker run --rm --network none "$image" cat /usr/share/doc/mingw-w64-x86-64-dev/copyright |
    sed 's/$/\r/' > "$out/mingw-w64-runtime-copyright.txt"
for f in COPYING LICENSES/GPL-3.0-or-later.txt THIRD-PARTY-LICENSES.txt mingw-w64-runtime-copyright.txt; do
    [ -s "$out/$f" ] || { echo "error: the Windows package lacks $f; every package must ship the licences" >&2; exit 1; }
done
sed 's/$/\r/' "$root/packaging/windows/README-windows.txt" > "$out/README.txt"

rm -f "$dist/$name.zip"
(cd "$stage/out" && python3 -c "
import sys, zipfile, os
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:
    for top, _, files in sorted(os.walk(sys.argv[2])):
        for f in sorted(files):
            z.write(os.path.join(top, f), arcname=os.path.join(top, f))
" "$dist/$name.zip" "$name")
echo "== done"
ls -la "$dist/$name.zip" "$stage/out/$name"
