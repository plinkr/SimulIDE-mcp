#!/bin/bash
# Builds the QEMU fork used by the stm32 and espressif plugins and stages the
# binaries into the plugin resources.
#
# Usage: build_qemu.sh <linux|win>     (win: MSYS2 UCRT64 shell)
#
# The commit is pinned: its shared memory layout (qemuArena_t) must match
# src/microsim/cores/qemu/qemudevice.h.

set -euo pipefail

QEMU_COMMIT=2565115b71a3cab29bac80dd8fc3c51506dca149
TARGET="${1:?usage: $0 <linux|win>}"

cd "$(dirname "$0")/../.."

rm -rf qemu_qt
git init -q qemu_qt
git -C qemu_qt fetch -q --depth 1 https://github.com/Arcachofo/qemu_qt "$QEMU_COMMIT"
git -C qemu_qt checkout -q FETCH_HEAD
for patch in "$PWD"/scripts/ci/qemu_*.patch; do git -C qemu_qt apply "$patch"; done

arena() { sed -n '/^typedef struct qemuArena/,/^} *qemuArena_t/p' "$1" | sed 's://.*::' | tr -s ' \n\r' ' '; }
if [ "$(arena qemu_qt/src/system/simuliface.h)" != "$(arena src/microsim/cores/qemu/qemudevice.h)" ]; then
    echo "ERROR: qemuArena_t differs between SimulIDE and qemu_qt $QEMU_COMMIT" >&2
    exit 1
fi

case "$TARGET" in
    linux)
        # Few systems have libslirp installed and Ubuntu has no static version,
        # so build one. Same version as the headers in libslirp-dev (22.04).
        git clone -q --depth 1 --branch v4.6.1 \
            https://gitlab.freedesktop.org/slirp/libslirp.git qemu_qt/libslirp
        meson setup qemu_qt/libslirp/build qemu_qt/libslirp \
            --buildtype release --default-library static
        ninja -C qemu_qt/libslirp/build
        sed -i "s|-lslirp|$PWD/qemu_qt/libslirp/build/libslirp.a|" qemu_qt/app-*/app-*.pro
        mkdir qemu_qt/build && cd qemu_qt/build
        qmake ../qemu_simulide_qt.pro
        ;;
    win)
        # The project looks for pkg-config inside an MXE tree
        sed -i 's/^\( *PKGCONFIG = \).*/\1pkg-config --static/' qemu_qt/qemu_host.pri
        # Qt's qmake defines UNICODE, but QEMU passes char strings to the Windows API
        sed -i 's/^win32 {/&\n    DEFINES -= UNICODE _UNICODE\n    DEFINES += GLIB_STATIC_COMPILATION GMODULE_STATIC_COMPILATION/' \
            qemu_qt/qemu_host.pri
        # GLib needs iconv after it in the link order, and pkg-config puts it before
        sed -i 's/-lpathcch -ldxguid/& -l:libiconv.a/' qemu_qt/qemu_host.pri
        mkdir qemu_qt/build_w && cd qemu_qt/build_w
        qmake-qt5.exe ../qemu_simulide_qt.pro "QMAKE_CC=ccache gcc" "QMAKE_LFLAGS+=-static"
        ;;
    *) echo "usage: $0 <linux|win>" >&2; exit 2 ;;
esac

make -j"$(nproc)"
cd ../..
scripts/stage-qemu.sh --target "$TARGET"

for f in plugins/{stm32,espressif}/resources/bin/"$TARGET"/qemu-system-*; do
    echo "--- $f"
    ldd "$f"
done
