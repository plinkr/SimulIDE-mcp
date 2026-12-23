#!/bin/bash
# Collects the MSYS2 (UCRT64) Windows build into a portable folder.
#
# Input:  build_XX/executables/*/simulide.exe, plugins/*/build_w/bin/*.dll
# Output: out/SimulIDE/ (exe, SimulIDE and Qt plugins, and every DLL they need)
#
# scripts/deploy/package_win.sh does the same for MXE builds.

set -euo pipefail
cd "$(dirname "$0")/../.."

PKG=out/SimulIDE
rm -rf out
PLUGINS="$PKG/data/plugins"   # Loaded at startup, see ComponentList::createList
mkdir -p "$PLUGINS"

cp build_XX/executables/*/simulide.exe "$PKG/"
cp -r COPYING copyright.txt THIRD_PARTY_NOTICES.md LICENSES "$PKG/"
strip "$PKG/simulide.exe"
cp plugins/*/build_w/bin/*.dll "$PLUGINS/"
strip --strip-unneeded "$PLUGINS"/*.dll

# ANGLE is a separate MSYS2 package and only matters for OpenGL widgets
windeployqt-qt5.exe --release --no-translations --no-angle --no-opengl-sw "$PKG/simulide.exe"

# windeployqt misses non-Qt libraries (ICU, zlib, libstdc++...). ldd lists the
# whole dependency tree, so one pass over every file is enough.
mapfile -t files < <(find "$PKG" -iname '*.exe' -o -iname '*.dll')
for f in "${files[@]}"; do
    ldd "$f"
done | awk '$3 ~ /^\/ucrt64\// { print $3 }' | sort -u | while read -r dll; do
    [ -e "$PKG/$(basename "$dll")" ] || cp "$dll" "$PKG/"
done

# Everything must now resolve inside the package or in Windows itself
bad=0
while read -r f; do
    if PATH="$PWD/$PKG:/usr/bin:$(cygpath -S)" ldd "$f" | grep -E 'not found|/ucrt64/'; then
        echo "ERROR: unresolved dependencies in $f" >&2
        bad=1
    fi
done < <(find "$PKG" -iname '*.exe' -o -iname '*.dll')
[ "$bad" = 0 ]

echo "Packaged $(find "$PKG" -iname '*.dll' | wc -l) DLLs, $(du -sh "$PKG" | cut -f1)"
ls -l "$PLUGINS"
