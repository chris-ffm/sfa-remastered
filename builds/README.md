# Building release packages

| System | Command | built on | Result under `releases/` |
|---|---|---|---|
| Windows x86_64 | `builds/windows/build.sh` | Linux or WSL | `…-windows-x64.zip` |
| Linux x86_64 | `builds/linux/build.sh` | Linux with Docker | `…-linux-x64.tar.gz` |
| macOS ARM + Intel | `builds/macos/build.sh` | macOS | `…-macos-universal.dmg` |

- **macOS without a Mac:** on GitHub under Actions → *macOS package* → *Run workflow*, choose the tag of the release. The DMG and the debug information are then attached to the run as `macos-package` and `macos-symbols`. Its `SHA256SUMS` covers only the DMG; add that line to the one of the other packages.
- `releases/` is not in Git. The packages and `SHA256SUMS` go into the GitHub releases; name the state with `git tag` first: it is part of the file name and of crash reports.
- The whole course of a release is in [CONTRIBUTING.md](../CONTRIBUTING.md#releases).
- Every package contains only the program, `README.txt`, `LICENSE` and `THIRD_PARTY_NOTICES.md` (Linux also the icon). `check_package.py` aborts if parts of the original data are inside.
- Do not publish `releases/symbols/`, but keep it for every release. To resolve the call chain (`Trace:`) of a crash report:
  Linux `addr2line -f -C -e FILE.debug 0x<number>`, Windows `x86_64-w64-mingw32-addr2line` with 0x140000000 + number, macOS `atos -o FILE.dSYM/Contents/Resources/DWARF/* -l 0x100000000` with 0x100000000 + number.
- Run all tests before a package goes out: `sfa-tests` in the respective build folder (the Windows version on Linux with Wine).
