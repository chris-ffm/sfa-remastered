// Sounds, speech and music changes
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"

namespace sfa::engine {

Engine::SoundPlay Engine::music_next() {
    SoundPlay sp;
    if (!music_enabled()) return sp;
    const std::string f = music_.next_file();
    if (f.empty()) return sp;
    const std::string path = find("music/" + lower(f.substr(0, 3)) + "/" + lower(f) + ".acm");   // original: <group><section>.mus
    if (path.empty()) return sp;
    try {
        sp.pcm = std::make_shared<formats::Pcm>(formats::read_sfad(formats::read_file(path)));
    } catch (const std::exception& ex) {   // unreadable file: leave out the piece instead of aborting
        log_line("music not readable: " + path + " (" + ex.what() + ")");
        return sp;
    }
    sp.name = f;   // volume: music_gain() in the mixer
    return sp;
}

bool Engine::play_sound(const std::string& name, float volume) {
    if (name.empty() || !(opts_.flags & 0x1000)) return false;   // page AUDIO: AUDIO ON (flag 0x1000, screen value at 0x46bec0)
    volume *= float(opts_.sound_volume) / 32767.f;               // SOUND VOLUME ([0x5c940c], applied at 0x451910)
    const std::string key = lower(name);
    auto it = sound_cache_.find(key);
    if (it == sound_cache_.end()) {
        std::shared_ptr<const formats::Pcm> pcm;
        const std::string path = sound_path(key);
        std::string err;
        if (!path.empty()) try { pcm = std::make_shared<const formats::Pcm>(formats::read_sfad(formats::read_file(path))); } catch (const std::exception& ex) { err = ex.what(); } catch (...) {}
        if (!pcm) log_line(path.empty() ? "sound not found: " + key : "sound not readable: " + path + (err.empty() ? "" : " (" + err + ")"));   // once per name (cache)
        it = sound_cache_.emplace(key, pcm).first;
    }
    if (!it->second) return false;
    sound_queue_.push_back({it->second, volume, key});
    if (sound_queue_.size() > 64) sound_queue_.erase(sound_queue_.begin());   // do not grow without a consumer (headless)
    return true;
}

std::string Engine::sound_path(const std::string& key) const {
    // the sounds of the player's ship are called "name.sfx" (0x50f6e0); the path resolver maps them to sounds/stereo/name.scm (0x441fa4, suffix 0x442063)
    if (key.size() > 4 && key.ends_with(".sfx")) return find("sounds/stereo/" + key.substr(0, key.size() - 4) + ".scm");
    // speech of the missions (log, mmqmessage): the mission start copies sounds\mNN\*.acm of the running mission ([0x5c52b0], 0x44ce94 → 0x444140);
    // only this set can be found, also for borrowed names like m27co005 in M19. Without a number (direct start, port only) NN comes from the name.
    char num[16];
    std::snprintf(num, sizeof num, "sounds/m%02d/", space_mission_num_);
    std::string mdir = space_mission_num_ >= 0 ? std::string(num) : std::string();
    if (space_mission_num_ < 0 && key.size() >= 3 && key[0] == 'm' && std::isdigit(static_cast<unsigned char>(key[1])) && std::isdigit(static_cast<unsigned char>(key[2]))) mdir = "sounds/" + key.substr(0, 3) + "/";
    for (const std::string& dir : {std::string("sounds/"), std::string("sounds/grs/"), std::string("sounds/dlg/"), std::string("sounds/drs/"), mdir}) {
        if (dir.empty()) continue;
        const std::string path = find(dir + key + ".acm");
        if (!path.empty()) return path;
    }
    return {};
}

// 0x53ecd0 occupies the speech channel (priority [0x5d07fc]) until the end. SPEECH off (bit 4, 0x53ed5e): no sound (handle 0, 0x53ef83), instead
// a timer of file size · 1000 / 44100 ms (0x401670, 0x53efa3–0x53efbe), without a file 2000 ms (0x53f024).
void Engine::cut_sound(const std::string& channel) {
    const std::string prefix = channel + ":";
    sound_queue_.erase(std::remove_if(sound_queue_.begin(), sound_queue_.end(), [&](const SoundPlay& p) { return p.name.rfind(prefix, 0) == 0; }), sound_queue_.end());
    sound_cuts_.push_back(channel);
    if (sound_cuts_.size() > 256) sound_cuts_.erase(sound_cuts_.begin());   // do not grow without a consumer (headless)
    ++sound_cut_count_[channel];
}

bool Engine::play_voice(const std::string& name) {
    cut_speech();
    if (!play_sound(name)) return false;
    sound_queue_.back().name = "voice:" + sound_queue_.back().name;
    return true;
}

void Engine::cut_speech() {
    cut_sound("voice");          // what was already queued in the same frame is included
    ++speech_gen_;               // 0x530230 → end callback status 1 (0x530ecc → 0x53f060 → 0x53ec90): channel free, callback of the sound
    speech_end_ = now_;
    speech_timer_ = false;
    speech_prio_ = 0x7fffffff;
    msg_busy_until_ = std::min(msg_busy_until_, now_);   // 0x4093f3/0x407a10: [0x5ba478] = 0 → queue free
    for (auto& m : media_pending_) m.at = std::min(m.at, now_);   // 0x53ec90 calls the sound callback (0x4093e0) with status 1: now
}

bool Engine::play_speech(const std::string& name, uint32_t& busy_ms, int prio) {
    auto hold = [&](uint32_t ms) { ++speech_gen_; speech_prio_ = prio; speech_end_ = ev_due(ms); };   // 0x53ed44: [0x5d07fc] = priority
    if (speech_on()) {
        const bool snd = play_voice(name);
        busy_ms = snd ? sound_ms(name) : 0;
        hold(busy_ms);
        speech_timer_ = false;
        return snd;
    }
    const std::string path = name.empty() ? std::string() : sound_path(lower(name));
    std::error_code ec;
    const auto size = path.empty() ? 0 : std::filesystem::file_size(path, ec);
    busy_ms = (path.empty() || ec) ? 2000u : uint32_t(uint64_t(size) * 1000u / 44100u);
    hold(busy_ms);
    speech_timer_ = true;   // 0x53eff4/0x53f029: event list
    return !path.empty();
}

uint32_t Engine::sound_ms(const std::string& name) const {
    const auto it = sound_cache_.find(lower(name));
    if (it == sound_cache_.end() || !it->second || it->second->rate <= 0 || it->second->channels <= 0) return 0;
    return uint32_t(uint64_t(it->second->samples.size()) * 1000u / uint64_t(it->second->rate * it->second->channels));
}

// 0x411590: slot r = rand() % count (C runtime 0x596f40, not the script random); occupied → cyclically the next free one, none free → r.
// An occupied handle is rewound (0x52fe40), otherwise loaded (0x44e160, callback 0x411780). Then 0x46fd40: listener = player node
// (0x510840 +0xfc); sector not displayed (0x5370c0) → silent; d² ≤ 15000² → V' = min(V, ftol((1 − d²/15000²) · V)), V = sound volume
// [0x5c940c] (0x46ba30), V' = 0 → stop (0x530190); stereo position from the direction in listener space (0x57af30, normalised): ftol(|z| · 32768),
// negated for x > 0, as a word → DirectSound ((word · 20000) / 65535 − 10000, 0x530b50).
bool Engine::play_spatial_sound(const std::string& name, const std::array<float, 3>& p, const std::string& system, const std::string& ch) {
    if (player_ < 0 || system != view_system_) return false;
    const auto& fl = ships_[size_t(player_)].flight;
    const std::array<float, 3> d{float(p[0] - fl.pos[0]), float(p[1] - fl.pos[1]), float(p[2] - fl.pos[2])};
    const double d2e = double(d[1]) * d[1] + double(d[2]) * d[2] + double(d[0]) * d[0];   // x87, comparison before storing as float
    const int v = opts_.sound_volume;
    int vol = 0;
    if (d2e <= 225000000.0) {   // [0x5a6468]
        const double f = double(float(d2e)) * double(-4.444444368090217e-09f) + 1.0;   // [0x5a646c], [0x5a6470]
        vol = std::max(std::min(v, int(f * double(v))), 0);                            // ftol 0x596b58
    }
    if (vol == 0) return false;
    std::array<float, 3> l{};   // 0x57af30: transpose of the listener rotation
    for (size_t i = 0; i < 3; ++i) l[i] = float(fl.rot[i] * double(d[0]) + fl.rot[3 + i] * double(d[1]) + fl.rot[6 + i] * double(d[2]));
    const double ll = std::sqrt(double(l[0]) * l[0] + double(l[1]) * l[1] + double(l[2]) * l[2]);
    if (ll > 0) for (auto& c : l) c = float(c / ll);
    uint16_t w = uint16_t(int(std::fabs(double(l[2])) * 32768.0));   // [0x5a6478]
    if (l[0] > 0) w = uint16_t(-w);
    if (!play_sound(name, float(vol) / float(v))) return false;   // play_sound factors V/32767 into it (0x530ac0)
    sound_queue_.back().name = ch + ":" + sound_queue_.back().name;
    sound_queue_.back().pan = int(w) * 20000 / 65535 - 10000;
    return true;
}

void Engine::play_explosion_sound(int tone, const std::array<float, 3>& p, const std::string& system) {
    static constexpr const char* kNames[7][2] = {{"lshull1", "lshull2"}, {"phhull1", "phhull2"}, {"lsshld1", "lsshld2"}, {"phshld1", "phshld2"},
                                                 {"explo5", "explo5"},   {"explo31", "explo32"}, {"explo21", "explo22"}};   // 0x5babc0
    if (tone < 0 || tone > 6) return;
    auto& slots = explosion_sound_slots_[size_t(tone)];
    for (auto& sl : slots)
        if (sl.playing && now_ >= sl.end_ms) sl = {};   // 0x411780: handle released at the end
    int r = crt_rand() % 2;   // count per kind of sound [0x5eed40]: always 2 (0x411790)
    if (slots[size_t(r)].loaded && !slots[size_t(1 - r)].loaded) r = 1 - r;
    ExplosionSoundSlot& sl = slots[size_t(r)];
    const std::string ch = "explo" + std::to_string(tone * 2 + r);
    cut_sound(ch);   // 0x52fe40 rewinds; 0x46fd40 stops or plays from the start
    sl.loaded = true;
    sl.playing = false;
    if (!play_spatial_sound(kNames[tone][r], p, system, ch)) return;
    sl.playing = true;
    sl.end_ms = now_ + sound_ms(kNames[tone][r]);
}

} // namespace sfa::engine
