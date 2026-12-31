# Game data (local only)

This folder holds the original game data on your own machine. In the repository it stays empty: Git ignores everything here except this file. The data is copyrighted, so **never commit it**, also not with `git add -f`.

You only need this folder to work on the code. To play, download a package from the releases; its launcher asks for your copy of the game.

## Accepted sources

| Source | Form | What happens |
|---|---|---|
| **CD edition** (reference) | one image per CD: ISO, or BIN with raw sectors of 2352 bytes. A folder with the content of a CD (e.g. a mounted one) works too | everything is copied |
| **GOG version** | folder of the installed or unpacked game, **not** the installer itself | scripts, pictures and music are copied; films and voices are read from that folder, so keep it |
| **Expansion** *Chekov's Lost Missions* (optional) | image of its CD, as above | adds its seven missions |

- Sources are recognised by their content. File names do not matter; a `.cue` file is not needed.
- CD 1 is the minimum. CDs 2 to 5 add films and voices.
- ZIP, RAR, 7z, MDF/MDS, NRG and CHD are not read. Unpack or convert them first.
- Unpacking the GOG installer without Windows: [docs/launcher.md](../docs/launcher.md).

Good places for the sources are `gamefiles/isos/` and `gamefiles/gog/`. They are ignored by Git as well.

## Importing

Build the project, start `build/release/sfa-game` in the root of the repository and choose the images or the folder in the launcher. **Do not unpack the data by hand:** the launcher unpacks the archives of the game and checks that everything is there.

## Resulting layout

Game and tests only read this layout, no matter which source it came from:

```
gamefiles/
├── README.md            the only file in Git
├── cd1-data/            unpacked data.dat: SCRIPTS, SHIPS, GFX, STRINGS, …      about 90 MB
├── cd1-music/MUSIC/     unpacked MUSIC.DAT                                      about 40 MB
├── cd-movies/           movies/ and sounds/ of all CDs, one folder per mission  about 3.3 GB
├── cd6-data/            expansion, optional                                     about 40 MB
├── linked-media.txt     GOG only: path of the game folder
├── isos/                your CD images, optional
└── gog/                 your unpacked GOG version, optional
```

- Keep names and upper or lower case as the import writes them.
- `import-unfinished.txt` or `import-N.txt` mean that an import was interrupted. Repeat it; it continues where it stopped.
- If you already have these folders elsewhere, symbolic links work too.

## Data and tests

The tests were written with the **complete German five-CD edition**. Only with it do all of them pass.

| Data | Result of `sfa-tests` |
|---|---|
| none | tests that need data are skipped, the others pass |
| complete German CD edition | all pass |
| only `cd1-data`, without music, films and voices | about 50 fail, because scenes end at other times |
| English texts (GOG) | about a dozen more fail, among others because they expect German texts |

With other data than the German edition, run the tests before and after your change and compare: no further test may fail. State in the pull request which data you used.
