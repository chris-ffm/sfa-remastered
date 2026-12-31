#!/bin/sh
# Builds SFA Remastered for Linux (x86_64) in a container with an older glibc.
#   builds/linux/build.sh          requirements: docker, python3, git
#   builds/linux/build.sh --host   without container; the package then runs only on systems at least as new
# Result: releases/SFA-Remastered-<Version>-linux-x64.tar.gz, debug info for crash reports under releases/symbols/
set -e
cd "$(dirname "$0")/../.."
OUT=build/linux
VER=$(git describe --tags --always --dirty)
NAME="SFA-Remastered-$VER-linux-x64"

# link SDL3 and zlib in: the package then needs glibc only
BUILD="cmake -S . -B $OUT -DCMAKE_BUILD_TYPE=Release -DCMAKE_DISABLE_FIND_PACKAGE_SDL3=ON -DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON \
  -DCMAKE_EXE_LINKER_FLAGS='-static-libstdc++ -static-libgcc' && cmake --build $OUT --target sfa-game -j $(nproc)"
if [ "$1" = --host ]; then
  OUT=build/linux-host
  sh -c "$(echo "$BUILD" | sed "s#build/linux#$OUT#g")"
else
  docker build -t sfa-build-linux builds/linux
  docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:$PWD" -w "$PWD" sfa-build-linux sh -c "$BUILD"
fi

STAGE="$OUT/package/sfa-remastered"
rm -rf "$OUT/package"
mkdir -p "$STAGE" releases/symbols
objcopy --only-keep-debug "$OUT/sfa-game" "releases/symbols/$NAME.debug"
strip -o "$STAGE/sfa-remastered" "$OUT/sfa-game"
cp LICENSE THIRD_PARTY_NOTICES.md packaging/README.txt "$STAGE/"
cp packaging/icon/sfa-256.png "$STAGE/sfa-remastered.png"
tar -C "$OUT/package" --owner=0 --group=0 -czf "releases/$NAME.tar.gz" sfa-remastered
sh builds/finish.sh "releases/$NAME.tar.gz" "$OUT/package"
