// Script commands sound: music, sounds, halting films
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"

namespace sfa::engine {

bool Engine::ops_audio(Script& s, const OpInfo& /*o*/, const std::string& n) {
    if (n == "musicsetsong") { music_.set_song(popi(s)); return true; }    // 0x815c
    if (n == "musictransong") { music_.trans_song(popi(s)); return true; }  // 0x815d
    if (n == "shipsetcombatmusicdelay") { combat_music_delay_ = popi(s); return true; }   // 0x817d: only stored
    // operation and display commands without a state of their own in the port
    if (n == "moviestop") { if (movie_) { movie_->done = true; cut_film_sound(); } return true; }   // 0x425c70 → 0x450d10: if a film is running it is halted (flag 2); the message ends as after the end of the film
    if (n == "sound_a") return true;                                          // 0x427a90 → 0x553730: refresh a screen area (like sound_b), the port draws every frame
    if (n == "soundplay") {   // (name, flags) 0x4243e0: occupies one of the 32 free slots (full or sound missing: −1), returns the slot number; flags 1, 0x1000, 0x2000 control repetition/volume (not evaluated)
        s.pop(); s.push(Cell::integer(uint32_t(sound_slot_play(pops(s)))));
        return true;
    }
    if (n == "sounddelete") { sound_slot_delete(popi(s)); return true; }   // 0x429400 → 0x424370

    // everything else: fetch the arguments, log, return 0
    return false;
}

int Engine::sound_slot_play(std::string nm) {
    // the name goes unchanged to 0x52fa90; ".efx" exists as SOUNDS/NAME.ACM (weaback.efx), ".sfx" as sounds/stereo/NAME.scm (sound_path)
    if (nm.size() > 4 && lower(nm.substr(nm.size() - 4)) == ".efx") nm.resize(nm.size() - 4);
    for (size_t k = 0; k < sound_slots_.size(); ++k) {
        if (!sound_slots_[k].empty()) continue;
        if (!play_sound(nm)) return -1;
        sound_slots_[k] = nm;
        sound_queue_.back().name = "slot" + std::to_string(k) + ":" + sound_queue_.back().name;   // channel of the slot (cut_sound)
        return int(k);
    }
    return -1;
}

// 0x424370: if the sound plays (0x530850) it is halted (0x530190), then released (0x530230), slot = 0
void Engine::sound_slot_delete(int h) {
    if (h < 0 || size_t(h) >= sound_slots_.size() || sound_slots_[size_t(h)].empty()) return;
    sound_slots_[size_t(h)].clear();
    cut_sound("slot" + std::to_string(h));
}

} // namespace sfa::engine
