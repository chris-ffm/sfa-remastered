# Contributing

Bug reports, fixes and improvements are welcome. For larger changes please open an issue first.

## Three rules that have no exceptions

1. **No game data in Git.** The original data is copyrighted. It belongs into your local [`gamefiles/`](gamefiles/README.md) folder, whose content Git ignores. This also covers screenshots, sounds, texts and saved games taken from the original.
2. **No foreign models, sounds, pictures or fonts** without a licence that is compatible with the GPL-3.0. Every accepted component is listed in `packaging/third_party.tsv`; `python3 tools/make_notices.py` generates `THIRD_PARTY_NOTICES.md` from it.
3. **The original is the truth.** The view "Play Original" stays pixel-identical. Do not guess values: name the evidence, or mark the value as an assumption in the code.

If game data was committed by mistake, remove it from the history of your branch before you open the pull request. A second commit that deletes it is not enough.

## Setting up

1. Clone the repository and build it: [README.md](README.md#building).
2. Fill `gamefiles/` with your own copy of the game: [gamefiles/README.md](gamefiles/README.md).
3. Run the tests in the root of the repository: `build/release/sfa-tests`. A text as argument runs only the tests whose name contains it, e.g. `build/release/sfa-tests "Warp"`.

You can build without game data too. The tests that need it are then skipped, the others have to pass. With an edition other than the German CDs some tests fail; see [Data and tests](gamefiles/README.md#data-and-tests).

## Where things are

| Folder | Content |
|---|---|
| `src/` | the port, in layers: `formats` → `data`/`script` → `game` → `render` → `engine`; `setup` imports the game data |
| `apps/` | programs: the game with its SDL window, the launcher, small tools |
| `Remaster/` | remastered view, kept apart from the port ([description](Remaster/game/README.md)) |
| `tests/` | tests with a small framework of their own (`test.hpp`) |
| `gamefiles/` | your game data, local only |
| `builds/`, `packaging/` | release packages ([instructions](builds/README.md)), icon, licences |
| `docs/` | [player's manual](docs/manual.md), [launcher](docs/launcher.md), [file formats](docs/file-formats.md) |

The structure of the engine and the detailed rules for the code are in [CLAUDE.md](CLAUDE.md). They apply to people and AI assistants alike.

## Pull requests

- One topic per branch and pull request, based on `main`.
- New functions get tests. Your change makes no further test fail and causes no new compiler warnings.
- The game also builds with `-DSFA_REMASTER=OFF`.
- Names, comments and documents are in British English. New texts shown in the game go through `port_text` in five languages.
- Describe what changes for the player and how you checked it. State whether you ran the tests with game data.
- Contributions are published under the GPL-3.0. If an AI helped, name it in the commit with `Co-Authored-By`.

## Releases

Players download finished packages from the releases page; nobody has to build the program to play it. `main` always has to build. A release is made by the maintainer:

1. Run all tests with complete game data. GitHub cannot do that, because it has no game data.
2. Update `packaging/RELEASE_NOTES.md`; it becomes the text of the release.
3. Set and push the tag, e.g. `v0.9.0-beta.2`. The version in the program and the file names come from it.
4. GitHub builds the packages for the three systems and attaches them to a draft release: [builds/README.md](builds/README.md). `check_package.py` looks for original data only where `gamefiles/` is filled, so run it on the unpacked packages before publishing.
5. Try out the packages and publish the draft.
