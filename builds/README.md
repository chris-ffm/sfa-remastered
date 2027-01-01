# Building release packages

## On your own machine

| System | Command | built on | Result under `releases/` |
|---|---|---|---|
| Windows x86_64 | `builds/windows/build.sh` | Linux or WSL | `…-windows-x64.zip` |
| Linux x86_64 | `builds/linux/build.sh` | Linux with Docker | `…-linux-x64.tar.gz` |
| macOS ARM + Intel | `builds/macos/build.sh` | macOS | `…-macos-universal.dmg` |

## On GitHub, for all three systems

The workflow [Packages](../.github/workflows/packages.yml) runs the same scripts on machines of GitHub.

- **Trying out a state:** Actions → *Packages* → *Run workflow*. After the run the packages are attached to its page as `package-windows`, `package-linux` and `package-macos`.
- **Release:** push a version tag, e.g. `git tag -a v0.9.0-beta.2 -m "SFA Remastered 0.9.0 beta 2" && git push origin v0.9.0-beta.2`. The workflow creates a **draft** release with the three packages and `SHA256SUMS`. Nobody else sees it until the maintainer publishes it under Releases. A tag with a hyphen becomes a pre-release.
- The debug information is attached to the run as `symbols-…`. GitHub deletes it after 90 days: download and keep it for every release.

## Notes

- `releases/` is not in Git. The packages and `SHA256SUMS` go into the GitHub releases; name the state with `git tag` first: it is part of the file name and of crash reports.
- The whole course of a release is in [CONTRIBUTING.md](../CONTRIBUTING.md#releases).
- Every package contains only the program, `README.txt`, `LICENSE` and `THIRD_PARTY_NOTICES.md` (Linux also the icon). `check_package.py` aborts if parts of the original data are inside.
- Do not attach `releases/symbols/` to a release, but keep it for every release. To resolve the call chain (`Trace:`) of a crash report:
  Linux `addr2line -f -C -e FILE.debug 0x<number>`, Windows `x86_64-w64-mingw32-addr2line` with 0x140000000 + number, macOS `atos -o FILE.dSYM/Contents/Resources/DWARF/* -l 0x100000000` with 0x100000000 + number.
- Run all tests before a package goes out: `sfa-tests` in the respective build folder (the Windows version on Linux with Wine).
