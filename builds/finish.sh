#!/bin/sh
# Common end of the build scripts: finish.sh PACKAGE [FOLDER-WITH-PACKAGE-CONTENT]
# checks for original data and rewrites the checksums.
set -e
cd "$(dirname "$0")/.."
python3 builds/check_package.py "${2:-$1}"
cd releases
rm -f SHA256SUMS
for f in SFA-Remastered-*; do
  if command -v sha256sum >/dev/null 2>&1; then sha256sum "$f"; else shasum -a 256 "$f"; fi
done > SHA256SUMS.tmp
mv SHA256SUMS.tmp SHA256SUMS
echo "Done: releases/$(basename "$1")"
