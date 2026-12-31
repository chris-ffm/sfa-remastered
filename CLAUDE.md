# Instructions for Claude (SFA Remastered)

Claude Code reads this file at start. If `docs/privat.md` exists, read it too: it holds the notes for the maintainer's own machines and takes precedence.

## The project

A cross-platform port of the Interplay game *Star Trek: Starfleet Academy* (1997), written from scratch in **C++20 with SDL3**. The original executable serves only as a reference. The game itself is a script VM (`SCRIPTS/*.INT`); the engine (`src/engine`) provides ships, flight, combat, dialogs and bridge stations. The official name is always **SFA Remastered**.

Overview, building and switches: `README.md`. Workflow, pull requests and releases: `CONTRIBUTING.md`. Launcher: `docs/launcher.md`. File formats: `docs/file-formats.md`. Remastered view: `Remaster/game/README.md`. Packages: `builds/README.md`.

## Original data

It is **not** in the repository: Git ignores everything in `gamefiles/` except its README. Tests and game expect the unpacked `data.dat` of CD 1 in `gamefiles/cd1-data`, relative to the root of the repository; the game accepts another place with `--root FOLDER`. The launcher or `tools/sfa_dat.py` creates it. Without data the tests that need it are skipped.

## Building and testing

```sh
cmake --preset release && cmake --build --preset release && build/release/sfa-tests
```

A guard in `tests/test_main.cpp` aborts `sfa-tests` if a single test runs longer than 120 s (`SFA_TEST_TIMEOUT=SECONDS` changes that).

Checking without a window: `sfa-game --headless 12000 picture.png --saves /tmp/empty --script m01x.int --key 1000 44 --click 1500 320 338` (milliseconds, PNG, `--key MS SDL_SCANCODE`, `--click MS X Y`; also `--hold`, `--call`, `--cmd`). `--control` reads commands from stdin. `SFA_LIVE=1` prints the log as it is written. Always use an empty `--saves` folder, otherwise your own settings and saved games are in use.

**Console** (Shift+F12): `help`, `ships`, `pos`, `tp`, `target`, `warp`, `call`, `score`, `triggers`, `keys`, `bind`, `bench`, `chase` and more.

**Log:** the path is printed at start; `--log FILE` changes it. Every start begins with `---- Start`, a crash with `!!!! crash:` followed by load address and call chain.

**Debug window** (`--debug`): one tab per ship with flight, combat, power grid and AI; yellow values come from assumptions of the port. The mission tab shows objectives, callbacks and pending calls live, plus a static analysis of the script (`src/script/analysis.cpp`). F4 pauses, Shift+F4 advances one flight tick (50 ms).

## Structure of `src/engine`

The class `Engine` (`engine.hpp`) is spread over files by topic. Internal helpers: `engine_internal.hpp`, `script_ops.hpp`.

| Folder | Files |
|---|---|
| `src/engine/` | `engine.cpp` start, tick, frame · `crash.cpp` · `assets.cpp` pictures, palettes, string tables · `audio.cpp` · `log.cpp` · `console.cpp` · `settings.cpp` · `controls.cpp` keys, mouse, actions · `mouse.cpp` pointer, regions · `keymap.cpp`, `savegame.cpp`, `music.cpp`, `textlayout.cpp` |
| `script_ops/` | `script_ops.cpp` dispatcher; groups `ops_game`, `ops_screen`, `ops_audio`, `ops_dialog`, `ops_util`, `ops_ships`, `ops_space` |
| `story/` | `dialog.cpp`, `dialog_window.cpp`, `movie.cpp`, `credits.cpp` |
| `space/` | `world.cpp` systems, ships, warp · `scene.cpp` 3D picture, cockpit · `combat.cpp` weapons, damage · `ai_plan.cpp` AI · `ship_resources.cpp` systems, repair, alert · `hud.cpp` |
| `stations/` | `station.cpp` frame, one `station_*.cpp` per station, `nav_overlay.cpp` and `navigation.cpp` |
| `menu/` | `mainmenu.cpp` logic, `menu_overlay.cpp` display and input |

A new script command goes into the matching `ops_*.cpp`.

## Rules for the code

- **Layers**, dependencies only in this direction: `formats` → `data`/`script` → `game` → `render` → `engine` → `apps`. SDL only in `apps/` and the remaster. `src/setup` depends on nothing. `script` and `game` know neither window nor sound.
- **The original is the truth:** do not guess. Mark a value that is not proven from the original as an assumption in the code.
- **The original picture stays pixel-identical.** Prove changes to drawing code with a picture comparison.
- Logic is deterministic: `step` functions with a fixed time, script timers run on the engine clock.
- Read files of the original only through the readers in `src/formats` and `src/data`.
- Fix new warnings, do not suppress them (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`).
- New functions get tests (`tests/test_*.cpp`, framework `tests/test.hpp`).
- **Language:** names, comments, log messages and published documents in British English. Texts shown in the game are multilingual: game texts come from the string tables of the chosen language, the port's own texts only from `port_text` (`src/engine/language.hpp`, five languages). The launcher is English only.
- **Never commit original data.** Nothing from `gamefiles/` or build folders goes into Git, also not with `git add -f`, and nothing large.
- **Keep the remaster apart from the port:** its code lives only under `Remaster/`, and only `apps/game/screen.*` calls it. The game must build and run with `-DSFA_REMASTER=OFF`. The remaster must not change game state or random numbers; the exceptions are listed in `Remaster/game/README.md`.
- **No foreign models, sounds or pictures** without the proven permission of their authors. Players import Bridge Commander mods themselves.
- `Remaster/weaponfx` knows neither the game nor SDL (except in `demo/`). Try out weapons in its workbench, not by rebuilding the game.
- Commits that Claude worked on carry a `Co-Authored-By` line, but no session links.
