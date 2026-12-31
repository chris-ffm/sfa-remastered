# sfxsynth

A small synthesiser for noises such as shots, hissing and rumbling. C++20, standard library only; it knows neither the game nor SDL. In the game it computes the sounds of `weaponfx`.

- `sfxsynth.hpp`, `sfxsynth.cpp`: the synthesiser
- `sounds.sfx`: the supplied sounds as text, embedded when built (`sounds.cpp` reads them, `fields.hpp` splits the lines)
- `wav_tool.cpp`: the program `sfxsynth-wav`, writes a sound as WAV, on request from your own sound file

**Building it alone** (the folder can be copied into a repository of its own as it is, licence GPL-3.0 as here):
`cmake -S Remaster/weaponfx/sfxsynth -B build && cmake --build build && build/sfxsynth-wav phaser phaser.wav 44100 mine.sfx`

**Use:** `add_subdirectory(sfxsynth)`, `target_link_libraries(mine PRIVATE sfxsynth)`, then

```cpp
#include "sfxsynth.hpp"
std::vector<int16_t> pcm = sfxsynth::render(*sfxsynth::find("phaser"), 44100);   // mono, 16 bit
```

## sounds.sfx

One field and its values per line, `#` starts a remark, indentation does not count. Times are in seconds.

- `sound NAME` starts a sound: `seconds` length, `attack`/`release` fade in and out, `drive` distortion (0 none, 2 light, 5 strong), `level` highest amplitude (up to 32767), `seed` start value of the noise.
- `layer` starts a layer in it: `gain` volume, `independent 1` separate noise per band (denser), `echo_ms`/`echo_feedback`/`echo_mix` rattle, `decay` decay, `punch`/`punch_decay` emphasis at the start, `in_from`/`in_to` and `out_from`/`out_to` fade in and out of the layer, `glide` movement of the pitches in octaves per second (negative: falling).
- `band HZ WIDTH STRENGTH`: one band of the layer, width relative to the centre (0.2 narrow, 1 wide).

How to make a new sound after a template:

1. Measure the template: the strength per pitch gives `band`; length and volume curve give `seconds`, `decay`, `punch`, `out_from`/`out_to`.
2. If overtones lie at a fixed distance (e.g. 128 Hz), `echo_ms` = 1000 / distance; `echo_mix` and `echo_feedback` decide how strongly it rattles.
3. It gets sharper with more rattle, stronger high bands, `punch` and some `drive`.

At the same sample rate a sound is always identical. With another rate or `seed` the noise differs, but the timbre stays.
