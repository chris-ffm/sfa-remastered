# weaponfx

Weapons for space games: phaser, disruptor, photon and plasma torpedo with muzzle flash, impact and explosion, plus the matching sounds. Everything is computed (shaders and a synthesiser); there are no picture or sound files. C++20, OpenGL 3.3 core, otherwise only the standard library. It knows neither the game nor SDL. The remastered view draws and sounds its weapons with it (`Remaster/game/effects.cpp`, `weapon_sounds.cpp`).

| File | Content |
|---|---|
| `weaponfx.hpp` | the whole interface |
| `weapons.wfx` | the weapons as text: look, measures, duration, colours, sound |
| `sfxsynth/sounds.sfx` | the sounds as text |
| `effects.frag`, `effects.vert` | the shaders |
| `renderer.cpp`, `weapons.cpp` | drawing, reading the text files |
| `sfxsynth/` | the synthesiser, usable on its own |
| `demo/main.cpp` | workbench and integration example (SDL3) |

**Workbench:** build it once with `cmake -S Remaster/weaponfx -B build && cmake --build build`, then run `build/weaponfx-demo`. Keys 1–9 fire, L toggles continuous fire. Whenever `weapons.wfx`, `sounds.sfx` or `effects.frag` is saved, it reloads and fires the last weapon again, without compiling. Errors appear in the terminal with their line, and the last good state keeps running. `--dir FOLDER` takes another folder.

**Into the game without rebuilding it:** put the changed files (`weapons.wfx`, `sounds.sfx`, `effects.frag`) into `saves/models/weaponfx/` and restart the game. What is missing there comes from the program; the files of the source folder are embedded when it is built. Other projects call `load_dir` for this.

**Integration:** the folder can be copied as it is (licence GPL-3.0, as here). `add_subdirectory(weaponfx)`, `target_link_libraries(mine PRIVATE weaponfx)`, then

```cpp
weaponfx::Renderer fx;
fx.init(loader, error);                                   // loader: SDL_GL_GetProcAddress, glfwGetProcAddress …
const auto& w = *weaponfx::find("disruptor-film");
auto pcm = weaponfx::sound(w, 44100);                     // mono, 16 bit; compute once and keep

fx.begin(seconds);                                        // per frame, points in the camera frame (x right, y up, −z forward)
fx.muzzle_flash(muzzle, weaponfx::light_color(0, 1, 0), age, random);
fx.bolt(w, tail, tip, weaponfx::light_color(0, 1, 0), age, random);
fx.draw(projection);                                      // after the ships: depth test on, depth writing off
```

**What your project does itself:** flight, hits, damage, reload time and playing the sounds. The module only gets what is visible in the current frame and therefore changes no game rules. `demo/main.cpp` shows the simplest version.

**Limits:** the renderer needs OpenGL 3.3. Games with their own closed graphics can only use the sounds (as WAV from `sfxsynth-wav`). The weapons glow properly only in an HDR picture with bloom, which is not part of the module.

## weapons.wfx

One field and its values per line, `#` starts a remark, indentation does not count. `weapon NAME` starts a weapon; a name already in use replaces that weapon completely.

| Field | Meaning |
|---|---|
| `look` | `beam` standing beam, `pulse` short pulses, `bolt` film bolt with a head, `star` star with a tail, `photon` film torpedo, `plasma` cloud of embers, `flare` point of light with long rays, `pod` body of embers in a red glow, `storm` flashes with a tail of fire, `arc` standing beam wreathed by lightning, `rings` standing thread with wandering rings |
| `half` | half the width in game units |
| `half_start`, `grow_seconds` | grows in flight from `half_start` to `half` |
| `hold`, `fade` | only `beam`, `arc`, `rings`: stays after the hit, fades out |
| `trail` | only `star`: greatest length of the tail |
| `spin` | only `flare` and `pod`: rotation of the rays around the core in space, degrees per second |
| `sound` | name of a sound from `sounds.sfx` (format: `sfxsynth/README.md`) |
| `red_outer`, `red_shell`, `red_core` | only `beam` and `photon`: colours of red weapons as linear light; the game gives other colours |
| `color_outer`, `color_shell`, `color_core` | the same three colours, but valid always, whatever colour the game reports |

A new `look` needs code in `effects.frag` and `renderer.cpp`, everything else does not.
