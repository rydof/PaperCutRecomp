#!/bin/bash
# Package Paper Cut Recomp as a self-contained Windows x64 zip (run in MSYS2 UCRT64 shell).
set -euo pipefail
cd "$(dirname "$0")/../.."

VERSION=${1:-v0.1.0}
STAGE="build/dist/PaperCut-${VERSION}-windows-x64"
OUT="build/dist/PaperCut-${VERSION}-windows-x64.zip"

if [ ! -f build/papercut.exe ]; then
    mingw32-make -j"$(nproc)" papercut
fi
[ -d build/pcgen ] || { echo "ERROR: build/pcgen missing (run PyInstaller tools/pcgen.spec)" >&2; exit 1; }
[ -d build/zig ] || ZIG_TARGET=x86_64-windows bash tools/fetch_zig.sh

rm -rf "$STAGE"
mkdir -p "$STAGE/gamelib-src"
cp build/papercut.exe "$STAGE/papercut.exe"
cp -R build/pcgen "$STAGE/pcgen"
cp -R build/zig "$STAGE/zig"
cp runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/simd_softfma.h runtime/gamelib.h tools/gamelib_entry.c \
    "$STAGE/gamelib-src/"
cp README.md LICENSE "$STAGE/"

# Copy non-system MSYS2 UCRT64 DLLs (exclude Windows system32 DLLs and vulkan-1.dll)
ldd build/papercut.exe | awk '/\/ucrt64\/bin\// {print $3}' | while read -r dll; do
    base=$(basename "$dll")
    case "${base,,}" in
        vulkan-1.dll) continue ;;
    esac
    cp -f "$dll" "$STAGE/"
done

rm -f "$OUT"
(cd build/dist && zip -qr "$(basename "$OUT")" "$(basename "$STAGE")")
ls -lh "$OUT"
