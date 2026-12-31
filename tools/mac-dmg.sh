#!/bin/sh
# Creates a finished macOS .app bundle ("SFA Remastered.app") and a .dmg image.
#
# Usage (on macOS):
#   tools/mac-dmg.sh                          build (static SDL3), sign and create the .dmg
#   tools/mac-dmg.sh --with-assets            also pack gamefiles/cd1-data (+ cd1-music) into the bundle (private build)
#   tools/mac-dmg.sh --icon path/image.png    create the app icon (.icns) from a square PNG (1024x1024 recommended)
#   tools/mac-dmg.sh --universal              build a universal binary (arm64 + x86_64)
#   tools/mac-dmg.sh --system-sdl             use the Homebrew SDL3 and embed libSDL3.0.dylib into the bundle
#   tools/mac-dmg.sh --no-build --build-dir D only pack the bundle already built in D (used by the CMake target macos-dmg)
#
# Environment variables (optional):
#   SFA_MACOS_MIN       minimum macOS version (default: 13.0)
#   SFA_CODESIGN_ID     Developer ID certificate for a real signature (empty = ad hoc signature "-")
#   SFA_NOTARY_PROFILE  keychain profile for `xcrun notarytool` (only together with SFA_CODESIGN_ID)
#   SFA_NO_CREATE_DMG   set = always use the built-in `hdiutil` instead of `create-dmg`
set -e
cd "$(dirname "$0")/.."

if [ "$(uname -s)" != "Darwin" ]; then
  echo "This script runs on macOS only." >&2
  exit 2
fi

BUILD_DIR="build/macos-app"
DO_BUILD=1
WITH_ASSETS=
UNIVERSAL=
SYSTEM_SDL=
ICON_PNG=
MIN_VER="${SFA_MACOS_MIN:-13.0}"

while [ $# -gt 0 ]; do
  case "$1" in
    --with-assets) WITH_ASSETS=1; shift ;;
    --universal) UNIVERSAL=1; shift ;;
    --system-sdl) SYSTEM_SDL=1; shift ;;
    --no-build) DO_BUILD=; shift ;;
    --build-dir) BUILD_DIR="$2"; shift 2 ;;
    --icon) ICON_PNG="$2"; shift 2 ;;
    -h|--help)
      sed -n '2,18p' "$0"
      exit 0
      ;;
    *) echo "Unknown option: $1" >&2; exit 2 ;;
  esac
done

# 1. Build (optional)
if [ -n "$DO_BUILD" ]; then
  echo "== Configuring ($BUILD_DIR) =="
  GEN_ARGS=
  if command -v ninja >/dev/null 2>&1; then
    GEN_ARGS="-G Ninja"
  fi
  SDL_ARG="-DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON"
  [ -n "$SYSTEM_SDL" ] && SDL_ARG="-DCMAKE_DISABLE_FIND_PACKAGE_SDL3=OFF"
  ARCH_ARG=
  [ -n "$UNIVERSAL" ] && ARCH_ARG="-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"

  # shellcheck disable=SC2086
  cmake -S . -B "$BUILD_DIR" $GEN_ARGS \
    -DCMAKE_BUILD_TYPE=Release \
    -DSFA_MACOS_BUNDLE=ON \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$MIN_VER" \
    "$SDL_ARG" \
    -DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON \
    $ARCH_ARG

  echo "== Building (SFA Remastered.app) =="
  cmake --build "$BUILD_DIR" --target sfa-game -j "$(sysctl -n hw.ncpu)"
fi

SRC_APP="$BUILD_DIR/SFA Remastered.app"
if [ ! -d "$SRC_APP" ]; then
  echo "Bundle not found: $SRC_APP" >&2
  echo "Note: build with the CMake preset 'macos-app' (SFA_MACOS_BUNDLE=ON) or directly through tools/mac-dmg.sh." >&2
  exit 1
fi

STAGE="$BUILD_DIR/dmg-stage"
APP="$STAGE/SFA Remastered.app"
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp -R "$SRC_APP" "$APP"

EXE="$APP/Contents/MacOS/SFA Remastered"
RES="$APP/Contents/Resources"
mkdir -p "$RES"

# 2. Create or copy the app icon (.icns)
if [ -n "$ICON_PNG" ]; then
  if [ ! -f "$ICON_PNG" ]; then
    echo "Icon PNG not found: $ICON_PNG" >&2
    exit 1
  fi
  echo "== Creating sfa.icns from $ICON_PNG =="
  ICONSET="$BUILD_DIR/AppIcon.iconset"
  rm -rf "$ICONSET"
  mkdir -p "$ICONSET"
  for s in 16 32 128 256 512; do
    sips -z "$s" "$s" "$ICON_PNG" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    s2=$((s * 2))
    sips -z "$s2" "$s2" "$ICON_PNG" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET" -o "$RES/sfa.icns"
  rm -rf "$ICONSET"
else
  cp packaging/icon/sfa.icns "$RES/sfa.icns"
fi

# 3. Embed dynamic third party libraries (e.g. Homebrew SDL3) into the bundle
LIBS=$(otool -L "$EXE" | awk 'NR>1 {print $1}' | grep -E '^(/opt/homebrew/|/usr/local/)' || true)
if [ -n "$LIBS" ]; then
  echo "== Embedding dynamic libraries =="
  FW="$APP/Contents/Frameworks"
  mkdir -p "$FW"
  for lib in $LIBS; do
    base=$(basename "$lib")
    cp -L "$lib" "$FW/$base"
    chmod 644 "$FW/$base"
    install_name_tool -id "@executable_path/../Frameworks/$base" "$FW/$base"
    install_name_tool -change "$lib" "@executable_path/../Frameworks/$base" "$EXE"
  done
fi

# 4. Embed the original data for a private complete build (optional)
if [ -n "$WITH_ASSETS" ]; then
  if [ ! -d "gamefiles/cd1-data" ]; then
    echo "Game data missing: gamefiles/cd1-data" >&2
    exit 1
  fi
  echo "== Copying game data into the bundle (cd1-data) =="
  cp -R "gamefiles/cd1-data" "$RES/cd1-data"
  if [ -d "gamefiles/cd1-music" ]; then
    echo "== Copying music data into the bundle (cd1-music) =="
    cp -R "gamefiles/cd1-music" "$RES/cd1-music"
  fi
fi

# Debug entries contain folder names of the build machine; the unstripped program stays in the build folder (dsymutil)
strip -S "$EXE"

# 5. Sign (Developer ID, or ad hoc for Apple Silicon)
if [ -n "$SFA_CODESIGN_ID" ]; then
  echo "== Signing with Developer ID: $SFA_CODESIGN_ID =="
  codesign --force --deep --options runtime --timestamp --sign "$SFA_CODESIGN_ID" "$APP"
else
  echo "== Ad hoc signature =="
  codesign --force --deep --sign - "$APP"
fi
codesign --verify --deep --strict "$APP"

# 6. Prepare the DMG content
ln -s /Applications "$STAGE/Applications"
if [ -z "$WITH_ASSETS" ]; then
  cp LICENSE THIRD_PARTY_NOTICES.md packaging/README.txt "$STAGE/"
fi

VER=$(git describe --tags --always --dirty 2>/dev/null || echo "dev")
ARCH=$(lipo -archs "$EXE" 2>/dev/null | tr ' ' '-' || uname -m)
DMG="$BUILD_DIR/SFA-Remastered-${VER}-macos-${ARCH}.dmg"
rm -f "$DMG"

echo "== Creating DMG: $DMG =="
if [ -z "$SFA_NO_CREATE_DMG" ] && command -v create-dmg >/dev/null 2>&1; then
  # create-dmg creates the Applications link itself
  rm -f "$STAGE/Applications"
  create-dmg \
    --volname "SFA Remastered" \
    --window-pos 200 120 \
    --window-size 600 400 \
    --icon-size 100 \
    --icon "SFA Remastered.app" 160 190 \
    --hide-extension "SFA Remastered.app" \
    --app-drop-link 440 190 \
    "$DMG" "$STAGE"
else
  hdiutil create \
    -volname "SFA Remastered" \
    -srcfolder "$STAGE" \
    -ov -format UDZO \
    "$DMG"
fi

# 7. Notarise (optional)
if [ -n "$SFA_CODESIGN_ID" ] && [ -n "$SFA_NOTARY_PROFILE" ]; then
  echo "== Notarising $DMG =="
  xcrun notarytool submit "$DMG" --keychain-profile "$SFA_NOTARY_PROFILE" --wait
  xcrun stapler staple "$DMG"
fi

echo
echo "Done:"
echo "  App: $APP"
echo "  DMG: $DMG"
lipo -info "$EXE"
