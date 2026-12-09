#!/bin/bash
# Package Paper Cut Recomp as a self-contained macOS arm64 .dmg.
set -euo pipefail
cd "$(dirname "$0")/../.."

VERSION=${1:-v0.1.0}
APP="build/Paper Cut.app"
OUT="build/dist/PaperCut-${VERSION}-macOS-arm64.dmg"

if [ ! -x build/papercut ]; then
    make -j"$(sysctl -n hw.ncpu)" papercut
fi
[ -d build/pcgen ] || { echo "ERROR: build/pcgen missing (run PyInstaller tools/pcgen.spec)" >&2; exit 1; }
[ -d build/zig ] || ZIG_TARGET=aarch64-macos bash tools/fetch_zig.sh

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources/gamelib-src" \
    "$APP/Contents/Resources/vulkan/icd.d"

cp build/papercut "$APP/Contents/MacOS/papercut"
cp -R build/pcgen "$APP/Contents/Resources/pcgen"
cp -R build/zig "$APP/Contents/Resources/zig"
cp runtime/cpu.h runtime/simd.h runtime/simd_fp.h runtime/simd_softfma.h runtime/gamelib.h tools/gamelib_entry.c \
    "$APP/Contents/Resources/gamelib-src/"
cp README.md LICENSE "$APP/Contents/Resources/"

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleExecutable</key><string>papercut</string>
    <key>CFBundleIdentifier</key><string>org.papercut.recomp</string>
    <key>CFBundleName</key><string>Paper Cut</string>
    <key>CFBundleDisplayName</key><string>Paper Cut</string>
    <key>CFBundleVersion</key><string>${VERSION}</string>
    <key>CFBundleShortVersionString</key><string>${VERSION}</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
EOF

BREW_PREFIX=$(brew --prefix)
bundle_dylib() {
    local target="$1"
    otool -L "$target" | awk 'NR>1 {print $1}' | while read -r dep; do
        case "$dep" in
            "$BREW_PREFIX"/*|/opt/homebrew/*|/usr/local/*)
                local base
                base=$(basename "$dep")
                if [ ! -f "$APP/Contents/Frameworks/$base" ]; then
                    cp -L "$dep" "$APP/Contents/Frameworks/$base"
                    chmod 644 "$APP/Contents/Frameworks/$base"
                    install_name_tool -id "@executable_path/../Frameworks/$base" "$APP/Contents/Frameworks/$base" || true
                    bundle_dylib "$APP/Contents/Frameworks/$base"
                fi
                install_name_tool -change "$dep" "@executable_path/../Frameworks/$base" "$target" || true
                ;;
        esac
    done
}

bundle_dylib "$APP/Contents/MacOS/papercut"
if [ -f "$BREW_PREFIX/lib/libMoltenVK.dylib" ] && [ ! -f "$APP/Contents/Frameworks/libMoltenVK.dylib" ]; then
    cp -L "$BREW_PREFIX/lib/libMoltenVK.dylib" "$APP/Contents/Frameworks/libMoltenVK.dylib"
fi
cat > "$APP/Contents/Resources/vulkan/icd.d/MoltenVK_icd.json" <<'EOF'
{
    "file_format_version": "1.0.0",
    "ICD": {
        "library_path": "../../../Frameworks/libMoltenVK.dylib",
        "api_version": "1.2.0"
    }
}
EOF

codesign --force --deep --sign - "$APP"

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
ditto "$APP" "$STAGE/Paper Cut.app"
ln -s /Applications "$STAGE/Applications"
mkdir -p build/dist
rm -f "$OUT"
hdiutil create -volname "Paper Cut $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDZO -imagekey zlib-level=9 -ov "$OUT" >/dev/null
ls -lh "$OUT"
