#include "weapon_sounds.hpp"

#include "ship_weapons.hpp"
#include "formats/image.hpp"
#include "sfxsynth.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <stdexcept>

namespace sfa::remaster {
namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

double loudness(const formats::Pcm& p) {   // Effektivwert
    double sum = 0;
    for (int16_t s : p.samples) sum += double(s) * s;
    return p.samples.empty() ? 0 : std::sqrt(sum / double(p.samples.size()));
}

} // namespace

formats::Pcm synth_weapon(const std::string& weapon) {
    formats::Pcm p;
    if (const auto* s = sfxsynth::find(weapon)) p.samples = sfxsynth::render(*s, p.rate);
    return p;
}

formats::Pcm read_wav(const std::vector<uint8_t>& f) {
    auto u16 = [&](size_t i) { return uint32_t(f[i]) | uint32_t(f[i + 1]) << 8; };
    auto u32 = [&](size_t i) { return u16(i) | u16(i + 2) << 16; };
    auto tag = [&](size_t i, const char* t) { return std::equal(t, t + 4, f.begin() + std::ptrdiff_t(i)); };
    if (f.size() < 12 || !tag(0, "RIFF") || !tag(8, "WAVE")) throw std::runtime_error("not a WAV file");
    size_t channels = 0, bits = 0, data = 0, size = 0;
    uint32_t rate = 0;
    for (size_t i = 12; i + 8 <= f.size();) {
        const size_t n = std::min(size_t(u32(i + 4)), f.size() - i - 8);
        if (tag(i, "fmt ") && n >= 16) {
            if (u16(i + 8) != 1) throw std::runtime_error("WAV not uncompressed");
            channels = u16(i + 10); rate = u32(i + 12); bits = u16(i + 22);
        } else if (tag(i, "data")) { data = i + 8; size = n; }
        i += 8 + n + (n & 1);
    }
    if (!data || channels < 1 || channels > 2 || (bits != 8 && bits != 16) || rate < 4000 || rate > 192000) throw std::runtime_error("unknown WAV format");
    const size_t bytes = bits / 8, frames = size / (bytes * channels);
    if (!frames || frames > size_t(rate) * 20) throw std::runtime_error("WAV empty or too long");
    auto at = [&](size_t frame, size_t ch) {
        const size_t i = data + (frame * channels + ch) * bytes;
        return bits == 8 ? (double(f[i]) - 128) * 256 : double(int16_t(uint16_t(u16(i))));
    };
    formats::Pcm p;
    p.channels = int(channels);
    const size_t n = std::max<size_t>(1, size_t(double(frames) * p.rate / rate));
    for (size_t i = 0; i < n; ++i) {
        const double pos = double(i) * rate / p.rate, k = pos - std::floor(pos);
        const size_t a = std::min(size_t(pos), frames - 1), b = std::min(a + 1, frames - 1);
        for (size_t c = 0; c < channels; ++c) p.samples.push_back(int16_t(std::lround(at(a, c) * (1 - k) + at(b, c) * k)));
    }
    return p;
}

std::string weapon_of_file(const std::string& name) {
    const std::string n = lower(name);
    if (n.size() < 4 || n.substr(n.size() - 4) != ".wav") return {};
    for (const char* w : {"plasma", "disruptor", "photon", "phaser"})
        if (n.find(w) != std::string::npos) return w;
    return {};
}

void WeaponSounds::open(const std::string& dir) {
    sounds_.clear();
    imported_.clear();
    for (const char* w : {"phaser", "disruptor", "photon", "plasma", "photon-st1", "photon-st3"}) {
        if (auto own = synth_weapon(w); !own.samples.empty()) sounds_[w] = std::make_shared<const formats::Pcm>(std::move(own));
        const std::string path = dir + "/" + w + ".wav";
        std::error_code ec;
        if (std::filesystem::is_regular_file(std::filesystem::path(std::u8string(path.begin(), path.end())), ec))
            try { sounds_[w] = std::make_shared<const formats::Pcm>(read_wav(formats::read_file(path))); imported_.insert(w); } catch (const std::exception&) {}   // unreadable: computed sound
    }
}

void WeaponSounds::replace(engine::Engine::SoundPlay& s, const engine::Engine& game) const {
    if (sounds_.empty() || s.ship < 0 || size_t(s.ship) >= game.ships().size() || !s.pcm) return;
    const auto& def = game.ships()[size_t(s.ship)].def;
    auto red = [](const std::string& color) { const auto c = data::shp_color5(color, {30, 24, 6}); return c[0] > 2 * c[1] && c[0] > 2 * c[2]; };
    std::string weapon;
    if (s.name == "phaser") weapon = lower(def.primary_name).find("disrupt") != std::string::npos ? "disruptor" : ship_phaser(def.id) ? ship_phaser(def.id) : red(def.phaser_color) ? "phaser" : "";
    if (s.name == "photon") weapon = lower(def.secondary_name).find("plasma") != std::string::npos ? "plasma" : ship_torpedo(def.id) ? ship_torpedo(def.id) : red(def.photon_color) ? "photon" : "";
    if (weapon == "disruptor" && def.id != "BOP" && !imported_.contains(weapon)) return;   // the computed sound belongs to the Bird of Prey
    if (const char* cd = cd_sound(weapon)) {   // sounds of the CD as loud as they are there; if the file is missing, the original sound remains
        const auto [it, fresh] = cd_.try_emplace(cd);
        if (const std::string path = fresh ? game.sound_path(cd) : ""; !path.empty())
            try { it->second = std::make_shared<const formats::Pcm>(formats::read_sfad(formats::read_file(path))); } catch (const std::exception&) {}
        if (it->second) { s.pcm = it->second; s.name = weapon + "-remaster"; }
        return;
    }
    const auto it = sounds_.find(weapon);
    if (it == sounds_.end()) return;
    // as loud as the original sound, but without overdriving
    const double own = loudness(*it->second);
    int top = 1;
    for (int16_t v : it->second->samples) top = std::max(top, std::abs(int(v)));
    if (own > 0) s.volume *= float(std::min(32000.0 / top, loudness(*s.pcm) / own));
    s.pcm = it->second;
    s.name = weapon + "-remaster";
}

} // namespace sfa::remaster
