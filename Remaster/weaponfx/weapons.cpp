// Weapon table: reads weapons.wfx (embedded or from a folder)
#include "weaponfx.hpp"

#include "fields.hpp"
#include "sfxsynth.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <utility>

namespace weaponfx {
namespace {

constexpr unsigned char kWeapons[] = {
#include "weapons_wfx.inc"
};
constexpr unsigned char kFragment[] = {
#include "effects_frag.inc"
};

bool parse(std::string_view text, std::vector<Weapon>& list, std::string& err) {
    static const std::map<std::string, Look, std::less<>> kLooks = {{"beam", Look::Beam}, {"pulse", Look::Pulse}, {"bolt", Look::Bolt}, {"star", Look::Star}, {"photon", Look::Photon}, {"plasma", Look::Plasma},
        {"flare", Look::Flare}, {"pod", Look::Pod}, {"storm", Look::Storm}, {"arc", Look::Arc}, {"rings", Look::Rings}};
    static const std::map<std::string, float Weapon::*, std::less<>> kNumbers = {{"half", &Weapon::half}, {"half_start", &Weapon::half_start}, {"grow_seconds", &Weapon::grow_seconds},
        {"hold", &Weapon::hold}, {"fade", &Weapon::fade}, {"trail", &Weapon::trail}, {"spin", &Weapon::spin}};
    static const std::map<std::string, size_t, std::less<>> kRed = {{"red_outer", 0}, {"red_shell", 1}, {"red_core", 2}, {"color_outer", 0}, {"color_shell", 1}, {"color_core", 2}};
    Weapon* w = nullptr;
    return sfxsynth::read_fields(text, err, [&](const sfxsynth::Fields& f) {
        if (f.key == "weapon") {
            const auto it = std::find_if(list.begin(), list.end(), [&](const Weapon& x) { return x.name == f.word(); });
            w = it == list.end() ? &list.emplace_back() : &*it;
            *w = Weapon();
            w->name = f.word();
            return;
        }
        if (!w) throw std::runtime_error("first \"weapon NAME\", then " + f.key);
        if (f.key == "look") {
            const auto it = kLooks.find(f.word());
            if (it == kLooks.end()) throw std::runtime_error("look knows beam, pulse, bolt, star, photon, plasma, flare, pod, storm, arc, rings, not " + f.word());
            w->look = it->second;
        } else if (f.key == "sound") w->sound = f.word();
        else if (const auto n = kNumbers.find(f.key); n != kNumbers.end()) w->*(n->second) = float(f.number());
        else if (const auto c = kRed.find(f.key); c != kRed.end()) { const auto v = f.numbers(3); w->red[c->second] = {float(v[0]), float(v[1]), float(v[2])}; w->own_colors |= f.key.starts_with("color"); }
        else throw std::runtime_error("unknown field " + f.key);
    });
}

std::vector<Weapon>& table() {
    static std::vector<Weapon> t = [] { std::vector<Weapon> x; std::string err; parse({reinterpret_cast<const char*>(kWeapons), sizeof kWeapons}, x, err); return x; }();
    return t;
}
std::string& fragment() {
    static std::string s(reinterpret_cast<const char*>(kFragment), sizeof kFragment);
    return s;
}

} // namespace

const std::string& fragment_source() { return fragment(); }
const std::vector<Weapon>& weapons() { return table(); }

const Weapon* find(std::string_view name) {
    const auto it = std::find_if(table().begin(), table().end(), [&](const Weapon& w) { return w.name == name; });
    return it == table().end() ? nullptr : &*it;
}

std::vector<int16_t> sound(const Weapon& weapon, int rate) {
    const sfxsynth::Sound* s = sfxsynth::find(weapon.sound);
    return s ? sfxsynth::render(*s, rate) : std::vector<int16_t>();
}

bool load_dir(const std::string& dir, std::string& err) {
    err.clear();
    auto file = [&](const char* name, auto use) {
        std::ifstream in(std::filesystem::path(std::u8string(dir.begin(), dir.end())) / name, std::ios::binary);
        if (!in) return;
        std::string why;
        if (!use(std::string(std::istreambuf_iterator<char>(in), {}), why)) err += (err.empty() ? "" : "; ") + std::string(name) + ", " + why;
    };
    file("sounds.sfx", [](const std::string& text, std::string& why) { return sfxsynth::load(text, why); });
    file("weapons.wfx", [](const std::string& text, std::string& why) {
        std::vector<Weapon> t = table();
        if (!parse(text, t, why)) return false;
        table() = std::move(t);
        return true;
    });
    file("effects.frag", [](const std::string& text, std::string&) { fragment() = text; return true; });
    return err.empty();
}

} // namespace weaponfx
