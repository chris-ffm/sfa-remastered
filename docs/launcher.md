# Launcher

A window of its own before the game (`apps/launcher`), neutral in design, English only. It uses RmlUi 6.3 (MIT) with FreeType and OpenGL 3.3; both libraries are linked in. Without OpenGL 3.3 the game starts without the launcher. Build without RmlUi: `-DSFA_LAUNCHER=OFF`.

## Start

- `sfa-game` without arguments or with `--launcher` opens the launcher. Every other argument starts the game directly.
- Appearance: `launcher.rml` (structure) and `launcher.rcss` (style). Both are embedded into the program when it is built, as are the font (Inter), the sky (`stars.png`) and the icon.

## Game data (`src/setup`, without SDL)

- Sources: CD image (ISO 9660, Joliet, raw sectors of 2352 bytes) or folder. They are recognised by content, not by file name. Overview of the accepted forms and the resulting folders: [gamefiles/README.md](../gamefiles/README.md).
- Target: `cd1-data` (`data.dat`, unpacked), `cd1-music` (`MUSIC.DAT`, unpacked) and `cd-movies` (`movies/` and `sounds/` of all CDs), 3.2 GB together. The expansion adds `cd6-data`.
- **Two tabs:** ISO shows the six CDs and takes their images, GOG shows the folder of the installed game. The launcher opens with the one that is in use.
- **Installed game (GOG):** its films and voices already lie unpacked in the installation folder and are not copied. The launcher only unpacks `data.dat` and `music.dat` (about 130 MB) and remembers the folder in `linked-media.txt`. If the folder is moved or uninstalled, the films are missing until it is chosen again. Files in `cd-movies` come first, so CDs imported later replace the linked films. The port never writes into the folder of the installed game.
- Existing files of the same size stay. During the import there are marks `import-N.txt` and `import-unfinished.txt`; as long as they exist, the CD counts as "Missing". A new attempt continues where the last one stopped.
- "Open folder" shows the data folder in the file manager. "Delete data …" deletes `cd1-data`, `cd1-music`, `cd-movies`, `cd6-data` and `linked-media.txt` after a question; saved games, settings, imported ship models, the CD images and the GOG folder stay.
- CD 1 is enough to start. Without the others their films and voice recordings are missing.
- CD 6 is the expansion *Chekov's Lost Missions* and optional. It holds the complete data of game version 1.20 in English (`setup.dat`, with `data.dat` inside). Taken over are its seven missions with texts, films and voices, the main menu script and mission list that know them, and the ships, objects, planets and star systems of that version. The engine uses the latter only while one of the seven missions runs, because they partly replace those of the base game (`Engine::index_expansion`). The missions and their titles are in English in every language. The new network missions N15 and N20 are left out.
- Tested: the five CD images of the German edition, all 9496 files identical to a separate extraction. The game files of the GOG version (2.0.0.4, English, five CDs without the expansion) unpacked from its installer: complete import, mission 1 started with them. According to its installation script the installer puts exactly these files into the chosen folder. **Not tested:** an installation made on Windows.
- Without Windows: the large file of the installer (`setup_starfleet_academy_…-1.bin`) is a RAR archive. `tar -xf FILE -C FOLDER` on macOS or `bsdtar -xf FILE -C FOLDER` on Linux unpacks it into an existing folder; then choose that folder in the launcher and keep it.

## Folders

Started in the root of the repository: `gamefiles/` and `saves/`. Otherwise:

| System | Folder |
|---|---|
| Linux | `~/.local/share/sfa-remastered` |
| macOS | `~/Library/Application Support/SFA Remastered` (an existing `StarfleetAcademyPort` stays in use) |
| Windows | `%APPDATA%\SFA Remastered` |

Saved games are in `saves` below it.

## Settings

| Line | Stored in |
|---|---|
| Language | `options.cfg`: `remaster_language`, and `language` if the string table of that language exists |
| Display, Window size | `launcher.cfg`: `display`, `size` |
| Imported ship models | `options.cfg`: `remaster_bcmodels` |
| Volume | `options.cfg`: `musicvolume` and `efxvolume`, keeping their ratio |
| Skip intro | `launcher.cfg`: `skipintro`; starts `mainmenu.int` instead of `main.int`, the same course afterwards |
| Debug window | `launcher.cfg`: `debug`; like `--debug` |

The start button chooses between original and remaster; in the game Shift+F9 switches.

## Ship models

"Ship models" lists the Bridge Commander mods that were tried with the importer, with links to their pages (`apps/launcher/ship_models.tsv`). "Import ZIP …" and "Import folder …" take over ZIP files and unpacked folders, also dragged into the window; RAR files have to be unpacked first. The files are stored in `saves/models`. The assignment to the ships is in the game: SETTINGS → MODELS.

## Crash report

- The crash handler (`src/engine/crash.cpp`) writes the crash and the call chain into the log. The next time the launcher opens, it looks for the last crash (`src/engine/crash_report.cpp`) and offers "Send report", "Open report folder" and "Dismiss". Crashes that are done are remembered in `sfa.log.seen` next to the log.
- "Send report" opens the mail program with a prepared mail. The player has to send it. **Nothing is sent automatically.**
- The mail holds version, system, graphics card, mission, reason of the crash, call chain and the last log lines, newest first. It is cut at 1900 characters of address, because Windows breaks off beyond that. The full report is `crash-report.txt` next to the log. Home folder, user name in paths and IP addresses are replaced first.
- `Trace:` lists addresses counted from the load address. How to resolve them: [builds/README.md](../builds/README.md).
