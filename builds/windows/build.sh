#!/bin/sh
# Builds SFA Remastered for Windows (x86_64) on Linux; on a Windows machine run it in WSL.
# Requirements (Debian/Ubuntu): apt install cmake python3 git g++-mingw-w64-x86-64-posix
# Result: releases/SFA-Remastered-<Version>-windows-x64.zip, debug info for crash reports under releases/symbols/
set -e
cd "$(dirname "$0")/../.."
OUT=build/windows
VER=$(git describe --tags --always --dirty)
NAME="SFA-Remastered-$VER-windows-x64"

cmake -S . -B "$OUT" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$PWD/builds/windows/mingw.cmake"
cmake --build "$OUT" --target sfa-game -j "$(nproc)"

STAGE="$OUT/package/SFA Remastered"
rm -rf "$OUT/package"
mkdir -p "$STAGE" releases/symbols
x86_64-w64-mingw32-objcopy --only-keep-debug "$OUT/sfa-game.exe" "releases/symbols/$NAME.debug"
x86_64-w64-mingw32-strip -o "$STAGE/sfa-remastered.exe" "$OUT/sfa-game.exe"
cp LICENSE THIRD_PARTY_NOTICES.md packaging/README.txt "$STAGE/"
rm -f "releases/$NAME.zip"
(cd "$OUT/package" && cmake -E tar cf "../../../releases/$NAME.zip" --format=zip "SFA Remastered")
sh builds/finish.sh "releases/$NAME.zip" "$OUT/package"
