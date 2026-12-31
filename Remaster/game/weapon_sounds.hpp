#pragma once
// Weapon sounds of the remaster, computed at start (no sound files). A weapon package of the player (package without models, *.wav) replaces them;
// storage: <model folder>/weapon-sounds/<weapon>.wav with readme. Phaser and photon apply only to red weapons (Federation), plasma to
// every weapon of this kind, the computed disruptor only to the Bird of Prey (from a package to all); Gorn and Venturi have their own sounds of the CD, unused in the original;
// all others keep the original sound. Only the playback changes, not the state of the game.
#include "engine/engine.hpp"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace sfa::remaster {

// PCM WAV (8/16 bits, mono/stereo) converted to 22050 Hz as the mixer expects it; throws for other content
formats::Pcm read_wav(const std::vector<uint8_t>& file);
// computed sound (sfxsynth) for phaser, disruptor, photon or plasma, otherwise empty
formats::Pcm synth_weapon(const std::string& weapon);
// weapon for a file name: phaser, disruptor, photon, plasma or empty
std::string weapon_of_file(const std::string& name);

class WeaponSounds {
public:
    void open(const std::string& dir);
    void replace(engine::Engine::SoundPlay& sound, const engine::Engine& game) const;
    size_t imported() const { return imported_.size(); }

private:
    std::map<std::string, std::shared_ptr<const formats::Pcm>> sounds_;
    mutable std::map<std::string, std::shared_ptr<const formats::Pcm>> cd_;   // loaded at the first shot, empty = not there
    std::set<std::string> imported_;
};

} // namespace sfa::remaster
