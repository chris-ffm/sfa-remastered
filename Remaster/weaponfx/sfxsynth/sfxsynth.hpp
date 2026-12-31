#pragma once
// sfxsynth: small synthesiser for noises (shots, hissing, rumbling). Independent: C++20 standard library only, knows neither game nor SDL.
//
// A sound is a description (Sound) of layers. Every layer filters noise into several pitches, optionally repeats it at a fixed
// distance (rattling with overtones spaced 1000 / echo_ms Hz) and has its own envelope. The sum is faded in and out, optionally
// distorted and driven to level. The same description, sample rate and seed give the same sound. Times in seconds.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace sfxsynth {

struct Band { double hz, width, gain; };   // centre, width relative to the centre (0.2 narrow, 1 wide), strength

struct Layer {
    double gain = 1;
    bool independent = false;                              // own noise per pitch (denser) instead of a common one
    double echo_ms = 0, echo_feedback = 0, echo_mix = 0;   // rattling: distance, reverberation (0 to below 1), share (0 to 1)
    double decay = 0;                                      // decay e^(−decay · t)
    double punch = 0, punch_decay = 0;                     // emphasis at the start: 1 + punch · e^(−punch_decay · t)
    double in_from = 0, in_to = 0, out_from = 0, out_to = 0;   // fades in or out within these time spans (0, 0 = not at all)
    double glide = 0;                                      // pitches drift from in_from by this many octaves per second (negative: falling)
    std::vector<Band> bands;
};

struct Sound {
    double seconds = 1;
    double attack = 0.004, release = 0.02;   // short fade in and out against clicks
    double drive = 0;                        // distortion: 0 = none, 2 = slight, 5 = strong
    double level = 28000;                    // largest amplitude, at most 32767
    uint32_t seed = 0x2545f491;
    std::vector<Layer> layers;
};

std::vector<int16_t> render(const Sound& sound, int rate);   // mono, 16 bits; empty for an invalid length or rate

// sound collection, at first the shipped sounds.sfx. load reads further sounds from text in the same format; it replaces equal names. On an
// error everything stays as it was, and err names line and reason. After load old pointers from find are invalid.
using Bank = std::map<std::string, Sound, std::less<>>;
const Bank& sounds();
const Sound* find(std::string_view name);   // nullptr for an unknown name
bool load(std::string_view text, std::string& err);

} // namespace sfxsynth
