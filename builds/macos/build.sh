#!/bin/sh
# Builds SFA Remastered for macOS: one DMG for Apple Silicon and Intel. Runs on a Mac only.
# Requirements: xcode-select --install, brew install cmake. Signing and further switches: tools/mac-dmg.sh --help
# Result: releases/SFA-Remastered-<Version>-macos-universal.dmg, debug info for crash reports under releases/symbols/
set -e
cd "$(dirname "$0")/../.."

[ "$(uname -s)" = Darwin ] || { echo "This script runs on macOS only." >&2; exit 2; }
xcode-select -p >/dev/null 2>&1 || { echo "Compiler missing. Install it with: xcode-select --install" >&2; exit 2; }
command -v cmake >/dev/null 2>&1 || { echo "CMake missing. Install it with: brew install cmake" >&2; exit 2; }
git rev-parse HEAD >/dev/null 2>&1 || { echo "Run this in a Git clone: the version comes from git describe." >&2; exit 2; }

OUT=build/macos-universal
VER=$(git describe --tags --always --dirty)
NAME="SFA-Remastered-$VER-macos-universal"

rm -f "$OUT"/*.dmg
sh tools/mac-dmg.sh --universal --build-dir "$OUT"
mkdir -p releases/symbols
rm -rf "releases/symbols/$NAME.dSYM"
dsymutil "$OUT/SFA Remastered.app/Contents/MacOS/SFA Remastered" -o "releases/symbols/$NAME.dSYM"
cp "$OUT"/SFA-Remastered-*.dmg "releases/$NAME.dmg"
sh builds/finish.sh "releases/$NAME.dmg" "$OUT/dmg-stage"
