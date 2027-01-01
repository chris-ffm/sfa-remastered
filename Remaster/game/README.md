# The remastered view

A second way of drawing the game, built into `sfa-game` as the library `sfa_remaster` (`-DSFA_REMASTER=ON`, the default). With `OFF` the game is the plain port.

**Shift+F9** (or `--remaster`) switches between both views while the game is running, **Shift+F10** (or `--fullscreen`) switches full screen in both. It needs OpenGL 3.3; without it the game stays in the original view.

**Unchanged:** gameplay, menus, stations, dialogs, films, flight times and damage. The bridge stays the original picture in 4:3, with the new 3D scene in its main viewer. There are two exceptions: the space station has its true size (your shots do nothing to a friendly one unless it is your target; switching to the original with Shift+F9 gives it its old size at once), and the option "side banks" (off by default) changes which phaser banks of your own ship fire.

## What it changes

- **Space:** rounded original models, smoothed textures, glowing windows and engines, planets and suns as spheres, a starry sky, volumetric nebulae with the visual range of the original, new weapons, shield hits, explosions and wreckage. Everything is computed from the original data; the repository contains no foreign models.
- **16:9** in the full screen HUD (F3) and the external view (F2): the same picture height as the original, with more at the sides.
- **Text, consoles and symbols** as vectors at window resolution, with one shared light behind the desks. The colours of stations and menus come from a palette of the film era (`palette23.hpp`); cockpit and bridge keep the original colours.
- **Pictures that remain pixels** (films, bridge, painted desks) pass a filter on the graphics card that smooths dithering and block edges and scales along the contours.
- **Flight through the main viewer** when you change between bridge and full screen, and a title at the start of every mission.

## Chase view and zoom

In the full screen HUD **Shift+F3** switches between the view from the ship and the camera behind it; on the bridge it leads straight into the chase view. So does the mouse: in the HUD a click at the upper edge leads to the chase view and one at the lower edge to the bridge, in the chase view it is the other way round. The captain's log opens at the upper edge of the bridge view. While you hold **Y** (Z on English keyboards), the camera flies to the target until it fills the picture; when you let go, it flies back.

Console (Shift+F12): `chase` shows all values, `chase NAME VALUE` sets and saves one, `chase reset` restores the defaults.

| Name | Meaning |
|---|---|
| `size`, `low` | size of the ship, position in the picture |
| `tilt` | tilt of the camera |
| `turn`, `bank` | how far the ship turns and leans ahead in a curve |
| `zoom` | size of the target in the zoom |

`ring off|fade|stay` sets the rings around the target when a weapon has locked: none, fading after the lock (default) or staying. A ring means that the next shot is aimed: a loaded bank covers the target, or in targeting mode the ship points at it. A dodging target far away can still be missed, as in the original.

## Ship models from Bridge Commander mods

You can import mods for *Star Trek: Bridge Commander* yourself: import the ZIP or the unpacked folder in the launcher under "Ship models" and assign the model to a ship in the game under SETTINGS → MODELS. The files are stored in `saves/models`. Please respect the terms of their authors. Files of the original Bridge Commander are recognised by checksum and rejected.

## Measuring performance

Console `bench [seconds]` (default 10) measures as soon as the console is closed. Frame rate, frame intervals and the time per section on processor and graphics card are then in the console and the log. On macOS the graphics card delivers no times; there `bench 20 gpu` waits for it after every section, so the processor column contains its work. Picture changes wait for the screen (vsync); screens with 120 Hz and more get about 60 pictures per second.

**Shift+F2** plays a camera move around the own ship, modelled on famous shots of the films and series; on the bridge the view changes to the full screen HUD first. Two of them need a place: near a starbase, and behind a planet with the sun beside its edge. These zones appear on the radar as dashed gold circles, except on red alert; inside one the edge of the radar turns gold and Shift+F2 plays its move first, then the general ones in turn. Any key or click, yellow or red alert, a hit or a dialog ends it. During warp a short move plays by itself (`shot warp off` switches that off); the warp takes as long as before. Console: `shot NAME` plays one, `shot NAME SECOND` holds it, `shot` lists names and zones. Picture only, the game does not notice.

**Shift+F4** switches between the imported and the original ship models during flight, like the option in the menu. A line at the bottom right names the choice, or says that no models have been added yet.

Console `god` makes the own ship invulnerable, `god` again ends it (not in network games). `tp SYSTEM` moves the ship to another system, for example `tp alphaher`, which has a zone of the sunrise.

SETTINGS, COMMANDS lists all keys of the remaster and all console commands in the chosen language, only to read. The table is `help_lines()` in `src/engine/language.cpp`; a new console command belongs there too (a test checks it).

Console `fps` shows the frame rate at the bottom right of the window, `fps` again hides it. It also works with the original picture.

## Code

| File | Task |
|---|---|
| `display` | the only interface for `apps/game`: open, draw, switch, mouse, screenshot |
| `space_renderer` | 3D scene from `Engine::external_scene()`: models, light, shields, galaxies, dust |
| `warp_streaks` | light of the warp jump: stars passing by, streaks behind departing ships instead of the three afterimages |
| warp flash (`kFlashFs` in `space_renderer`) | burst of fine blue and white rays around a white core instead of the picture WARPnn.PCX, outwards on departure, inwards on arrival |
| `star_sky`, `body_spheres`, `planet_surface`, `asteroid`, `deep_sky` | sky, nebulae, celestial bodies |
| `effects`, `weapon_sounds` | translate the shots of the game for [weaponfx](../weaponfx/README.md) |
| `wreckage` | missing parts and break-up of ships |
| `scene_target` | picture in linear light (RGBA16F, 4× antialiasing), bloom, tone curve |
| `text_renderer`, `vector_graphics`, `symbol_renderer`, `wire_renderer`, `plan_renderer`, `globe_renderer`, `console_view` | texts, consoles, symbols, wire frames, ship plans, grid spheres of planets and suns |
| `passage`, `chase_camera`, `camera_shots`, `mission_title` | transitions, camera, titles |
| `hud_glitch` | flickering displays in the nebula |
| `foreign_model`, `model_library`, `nif`, `tga`, `zip` | import of models |
| `screen2d`, `texture_enhance`, `gl` | original picture and filter, textures, OpenGL loader |

With `set_external_scene(true, 854)` the engine draws everything except the 3D scene and leaves transparent pixels there. Random numbers and game state go on exactly the same (`tests/test_external_scene.cpp`). With `set_external_text` it leaves out the texts too and records text, position and colour instead. Code in the engine that draws over text has to set alpha. Without these modes the picture is unchanged.

`Remaster/symbols/symbols.py --inc Remaster/game/symbols.inc` regenerates the outlines of the symbols.

Checking without a window (use an empty `--saves` folder, otherwise your own settings apply):

```sh
sfa-game --headless 12000 picture.png --remaster --size 1920x1080 --saves /tmp/empty --script m01x.int
```

## Origin of fonts and emblems

- **Texts:** SFA Michroma Bold, a modified version of Michroma (OFL 1.1), built by `Remaster/tools/build_sfa_michroma.py`.
- **Main menu title and loading picture:** Final Frontier by Allen R. Walden, Software Friends, Inc., © 1993. Note in the file: "UNPROTECTED - Please distribute freely" (`Remaster/fonts/final-frontier/NOTICE.txt`).
- **Mission titles:** Montalban by Neale Davidson, [Pixel Sagas](https://www.pixelsagas.com), OFL 1.1 (`Remaster/fonts/montalban/`).
- **Emblem in menus, stations and loading picture** (`federation_seal`): after ["Starfleet Headquarters emblem, 2285.svg"](https://memory-alpha.fandom.com/wiki/Starfleet_Headquarters?file=Starfleet_Headquarters_emblem%2C_2285.svg) by Yaroze86, Memory Alpha, [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). Changed: outer ring and ground removed, constructed anew as own geometry, colours, hoop and embossing adapted. `federation_seal.svg` is under the same licence.
- **Academy badge** (`academy_patch`): after the Starfleet Academy logo by Yaroze86, Memory Alpha, [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). Changed: frame constructed anew, lettering set in SFA Michroma, colours and depth adapted, the arrow replaced by the Starfleet sign of the mouse pointer. `academy_patch.json` and `academy_patch.svg` are under the same licence.
- **Emblem of the Gorn** (`gorn_*`): after ["Gorn Hegemony emblem.svg"](https://memory-alpha.fandom.com/wiki/Gorn_Hegemony) by Yaroze86, Memory Alpha, [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/). Changed: split into parts, coloured, stars and hoop added. `Remaster/symbols/gorn.json` is under the same licence.
- **Emblem of the Klingons** (`klingon_*`): the emblem of *Star Trek VI* in place of the triangle of the game, after ["Klingon Empire logo.svg"](https://memory-alpha.fandom.com/wiki/Klingon_insignia) by Yaroze86, Memory Alpha, [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). Changed: colours and shading. `Remaster/symbols/klingon.json` is under the same licence.
- **Emblem of the Romulans** (`romulan_*`): drawn anew after the picture of the game (`Remaster/symbols/emblems.py`), in the colours of the flag of 2293 (*Star Trek VI*).

According to their pages these licences cover **only the redrawings**. The designs themselves presumably belong to the rights holder of the series.
