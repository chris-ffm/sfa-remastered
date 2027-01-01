# SFA Remastered

A free, cross-platform rebuild of *Star Trek: Starfleet Academy* (Interplay, 1997) in C++20 and SDL3, with the original look and an optional remastered view. By chris-ffm.

## Legal notice

SFA Remastered is an independent, non-commercial fan project. It is not affiliated with or endorsed by Interplay, Paramount, CBS or any other rights holder. Star Trek and Starfleet Academy are trademarks of their owners.

**Neither this repository nor the packages contain game data.** You need your own copy of the original game. The program was written from scratch; the behaviour of the original was worked out by studying the 1997 executable.

## Status

Beta. It is developed and tested with the German five-CD edition.

- Story mode and all missions are implemented and tested on Linux, mostly by automated runs.
- The Windows package has been tested under Wine only, not on a real Windows machine yet.
- On macOS it runs on an Apple Silicon Mac. The Intel half of the package has not been tested yet.
- The files of the GOG version (English) import completely; on macOS and Linux its installer has to be unpacked first (`docs/launcher.md`).
- Network games (TCP/IP instead of IPX and modem) are still in progress.

**Play:** download a finished package, see [Setting up](#setting-up). **Develop:** see [Building](#building) and [CONTRIBUTING.md](CONTRIBUTING.md).

## Setting up

1. Download the package for your system from the [releases](https://github.com/chris-ffm/sfa-remastered/releases). You do not have to build anything.
2. Start it without arguments. The launcher opens.
3. On the tab ISO, **Choose CD images …** takes the ISO images of the five CDs, several at once or dragged into the window. If you own the expansion *Chekov's Lost Missions*, choose its CD image (ISO or BIN) as well; its seven missions then appear in the mission list. The data is copied once (about 3.2 GB); after that the images are no longer needed. On the tab GOG, **Choose GOG folder …** takes a GOG installation. Its films and voices are read from there and not copied, so keep it.
4. **Play Original** or **Play Remaster**.

CD 1 is enough to start; without the others their films and voice recordings are missing. More: [docs/launcher.md](docs/launcher.md).

## Building

You need a C++20 compiler, CMake 3.24 or later, Git, and Ninja for the presets. SDL3, RmlUi, FreeType and Dear ImGui are downloaded and built if necessary.

```sh
cmake --preset release
cmake --build --preset release
build/release/sfa-game
```

- **Linux:** building SDL3 needs the usual X11, Wayland and sound development packages; `builds/linux/Dockerfile` lists them.
- **macOS:** `xcode-select --install` and `brew install cmake ninja`. App bundle and DMG: [packaging/macos/README.md](packaging/macos/README.md).
- **Windows:** cross-compiled with MinGW on Linux or in WSL: `builds/windows/build.sh`.
- **Release packages** for all three systems: [builds/README.md](builds/README.md).

| Option | Default | Meaning |
|---|---|---|
| `SFA_REMASTER` | ON | remastered view |
| `SFA_LAUNCHER` | ON | launcher window |
| `SFA_FETCH_SDL` | ON | download SDL3 if it is not installed |
| `SFA_MACOS_BUNDLE` | OFF | build an `.app` bundle on macOS |

### Game data for development

Put your own game data into [`gamefiles/`](gamefiles/README.md): start `build/release/sfa-game` in the root of the repository, and the launcher imports your CD images or GOG installation there. The accepted forms and the resulting folders are described in [gamefiles/README.md](gamefiles/README.md). Git ignores the content of this folder. **Never commit game data;** pull requests that contain any are rejected.

Tests: `build/release/sfa-tests`, started in the root of the repository. Tests that need original data are skipped if `gamefiles/cd1-data` is missing.

## Playing

The keys are those of the original and can be changed in the game under SETTINGS → KEYBOARD. The most important ones:

| Key | Action |
|---|---|
| Num 8 / 2, 4 / 6, 1 / 3 | pitch, turn, roll |
| Num 9 / 7, Num 5 | faster / slower, stop |
| 1 … 0 | speed levels, 10 % to 100 % of maximum speed |
| Alt, Ctrl | phasers, photon torpedoes |
| Num 0 / Num , | next / previous enemy target |
| A, then G / Y / R | alert level |
| Shift+W | warp |
| T, F, H | tractor beam, disable mode, hail |
| F2, F3 | external view, bridge ↔ full screen HUD |
| Esc | menu |

All stations, ships and the first missions are explained in the [player's manual](docs/manual.md).

Added by the port:

| Key | Action |
|---|---|
| Shift+F9 | original ↔ remastered view |
| Shift+F10 | full screen |
| Shift+F2 | camera move around the own ship (remastered view; from the bridge it changes to the full screen HUD first) |
| Shift+F4 | imported ↔ original ship models (remastered view) |
| Shift+F3, Y (Z on English keyboards) | chase view (remastered view, also from the bridge), zoom to the target while held (remastered full screen HUD only) |
| left / right mouse button | phasers / torpedoes in the full screen HUD |
| Ctrl+F5, Ctrl+F9 | save and restore the state of the running mission |
| Shift+F12 | console (`help` lists the commands) |

Useful switches: `--remaster`, `--fullscreen`, `--size WxH`, `--root FOLDER` (game data), `--saves FOLDER`, `--log FILE`, `--debug` (debug window with ships, power grid, AI and mission scripts; F4 pauses, Shift+F4 advances one step). Every argument except `--launcher` skips the launcher.

The remastered view is described in [Remaster/game/README.md](Remaster/game/README.md). Bridge, menus, stations, films and gameplay stay those of the original.

## Tools

| Program | Purpose |
|---|---|
| `sfa-vm FILE.INT [ticks]` | runs a mission script without a window and traces it |
| `sfa-img`, `sfa-flc`, `sfa-mve`, `sfa-acm`, `sfa-text`, `sfa-lwo` | view or convert pictures, animations, films, sounds, fonts and models |
| `sfa-storywalk`, `sfa-campaignwalk` | walk through the academy days and the campaign without a window |
| `tools/sfa_dat.py` | unpacks `data.dat` and `MUSIC.DAT` |

The formats are described in [docs/file-formats.md](docs/file-formats.md).

## Reporting bugs

After a crash the launcher offers a prepared mail with the crash report. Nothing is sent automatically. Other bugs: please open an issue and attach the log file; its path is printed at start.

How to contribute code: [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence and thanks

The code is licensed under the [GPL-3.0](LICENSE). Third party components: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Thanks to Interplay for the original game, and to the authors of SDL, RmlUi, FreeType, Dear ImGui and the fonts.

This project is developed with the help of Claude, an AI model by Anthropic. Commits it worked on name it as co-author.
