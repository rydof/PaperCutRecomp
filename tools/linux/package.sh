#!/bin/bash
# Package Paper Cut Recomp as a self-contained Linux x86_64 AppImage.
# Expects build/papercut, build/pcgen/pcgen/, and build/zig/ to be ready (or builds/fetches them).
set -euo pipefail
cd "$(dirname "$0")/../.."

VERSION=${1:-v0.1.0}
ARCH=x86_64
APPDIR=build/linux/AppDir
OUT="build/dist/PaperCut-${VERSION}-${ARCH}.AppImage"

if [ ! -x build/papercut ]; then
    make -j"$(nproc)" papercut
fi
if nm build/papercut 2>/dev/null | grep -q ' f_70'; then
    echo "ERROR: build/papercut has game code linked in" >&2
    exit 1
fi
[ -d build/pcgen ] || { echo "ERROR: build/pcgen missing (run PyInstaller tools/pcgen.spec)" >&2; exit 1; }
[ -d build/zig ] || ZIG_TARGET=x86_64-linux bash tools/fetch_zig.sh

python3 tools/make_icon.py build/papercut.png

rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin/gamelib-src" "$APPDIR/usr/lib"

cp build/papercut "$APPDIR/usr/bin/papercut"
strip --strip-debug "$APPDIR/usr/bin/papercut" || true
cp -R build/pcgen "$APPDIR/usr/bin/pcgen"
cp -R build/zig "$APPDIR/usr/bin/zig"
cp runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/simd_softfma.h runtime/gamelib.h tools/gamelib_entry.c \
    "$APPDIR/usr/bin/gamelib-src/"
cp README.md LICENSE "$APPDIR/usr/bin/"

cp tools/linux/AppRun "$APPDIR/AppRun" && chmod +x "$APPDIR/AppRun"
cp tools/linux/papercut.desktop "$APPDIR/papercut.desktop"
cp build/papercut.png "$APPDIR/papercut.png"
ln -sf papercut.png "$APPDIR/.DirIcon"

# Bundle non-system shared libraries (e.g. libSDL3.so*, libshaderc_shared.so*)
SYSTEM_LIBS='^(libc|libm|libdl|libpthread|librt|libresolv|libstdc\+\+|libgcc_s|libz|libvulkan|libGL|libEGL|libdrm|libgbm|libX|libxcb|libwayland|libxkbcommon|libdbus|libudev|libasound|libpulse|libpipewire|libglib|libgobject|libgio|libexpat|libffi|libpcre|libbsd|libmd|libcap|libsystemd|libgcrypt|libgpg-error|liblzma|libzstd|liblz4)\.so|^ld-linux'
needed() { readelf -d "$1" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'; }

todo=("$APPDIR/usr/bin/papercut")
while [ ${#todo[@]} -gt 0 ]; do
    f=${todo[0]}; todo=("${todo[@]:1}")
    for n in $(needed "$f"); do
        [ -e "$APPDIR/usr/lib/$n" ] && continue
        if [[ $n =~ $SYSTEM_LIBS ]]; then continue; fi
        src=$(ldd "$f" 2>/dev/null | awk -v lib="$n" '$1 == lib && $3 ~ /^\// {print $3; exit}')
        if [ -n "$src" ] && [ -e "$src" ]; then
            cp -L "$src" "$APPDIR/usr/lib/$n"
            patchelf --set-rpath '$ORIGIN' "$APPDIR/usr/lib/$n" || true
            todo+=("$APPDIR/usr/lib/$n")
        fi
    done
done
patchelf --set-rpath '$ORIGIN/../lib' "$APPDIR/usr/bin/papercut"

mkdir -p build/linux/src build/dist
fetch() {
    [ -f "build/linux/src/$3" ] || { curl -fsSL -o "build/linux/src/$3.part" "$1" && mv "build/linux/src/$3.part" "build/linux/src/$3"; }
    echo "$2  build/linux/src/$3" | sha256sum -c --quiet
}
fetch https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage \
      ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 appimagetool-x86_64.AppImage
fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
      2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d runtime-x86_64
chmod +x build/linux/src/appimagetool-x86_64.AppImage

rm -f "$OUT"
APPIMAGE_EXTRACT_AND_RUN=1 ARCH=$ARCH build/linux/src/appimagetool-x86_64.AppImage --no-appstream \
    --runtime-file build/linux/src/runtime-x86_64 "$APPDIR" "$OUT"
chmod +x "$OUT"
ls -lh "$OUT"
