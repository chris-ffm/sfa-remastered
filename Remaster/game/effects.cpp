#include "effects.hpp"

#include "ship_weapons.hpp"
#include "gl.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace sfa::remaster {
namespace {

using weaponfx::Vec3;

const weaponfx::Weapon& weapon(const char* name) { return *weaponfx::find(name); }   // only names that are shipped
Vec3 light8(const std::array<uint8_t, 3>& c) { return weaponfx::light_color(float(c[0]) / 255.f, float(c[1]) / 255.f, float(c[2]) / 255.f); }
bool disruptor(const engine::Engine& game, int owner) {
    if (owner < 0 || size_t(owner) >= game.ships().size()) return false;
    std::string name = game.ships()[size_t(owner)].def.primary_name;
    for (auto& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return name.find("disrupt") != std::string::npos;
}

bool film_bolt(const engine::Engine& game, int owner) { return game.ships()[size_t(owner)].def.id == "BOP"; }   // film bolts only for the Bird of Prey

} // namespace

float shot_strength(const weaponfx::Weapon& w, double since, double turned, bool hit, bool target_shown) {
    if (hit) return target_shown ? weaponfx::beam_strength(w, since) : 0.f;
    return weaponfx::beam_strength(w, since) * float(std::clamp((30.0 - turned) / 4.0, 0.0, 1.0));
}

bool Effects::init(std::string& err) {
    if (renderer_.init([](const char* name) { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name)); }, err)) return true;
    err = "effects: " + err;
    return false;
}

void Effects::collect(const engine::Engine& game, const engine::Engine::RemasterView& v, const std::string& system, bool own_seen, const game::Mat3& lean, const std::function<Vec(const game::Vec3&)>& to_cam) {
    renderer_.begin(double(v.now_ms % 3600000u) / 1000.0);
    const auto& ships = game.ships();
    for (const auto& t : v.torpedoes) {
        if (t.owner < 0 || size_t(t.owner) >= ships.size() || ships[size_t(t.owner)].system != system) continue;
        const Vec3 p = to_cam(t.pos), next = to_cam({t.pos[0] + t.vel[0], t.pos[1] + t.vel[1], t.pos[2] + t.vel[2]});
        const Vec3 light = weaponfx::light_color(float(t.color5[0]) / 31.f, float(t.color5[1]) / 31.f, float(t.color5[2]) / 31.f);
        const char* own = ship_torpedo(ships[size_t(t.owner)].def.id);
        renderer_.torpedo(weapon(t.plasma ? "plasma" : own ? own : weaponfx::is_red(light) ? "photon-film" : "photon"), p, {next[0] - p[0], next[1] - p[1], next[2] - p[2]}, light,
                          float((double(v.now_ms) - t.born_ms) / 1000.0), weaponfx::seed_of(uint64_t(t.born_ms) + uint64_t(t.owner) * 77u));
    }
    for (const auto& b : v.beams) {
        if (b.system != system || !disruptor(game, b.owner)) continue;   // phasers: standing beam from v.shots
        renderer_.bolt(weapon(film_bolt(game, b.owner) ? "disruptor-film" : "disruptor"), to_cam(b.start), to_cam({b.start[0] + b.dir[0] * b.len, b.start[1] + b.dir[1] * b.len, b.start[2] + b.dir[2] * b.len}), light8(b.color),
                       float(b.age / 1000), float(b.bank % 7) * 0.13f + float(b.owner % 11) * 0.07f, b.hit);
    }
    // phasers as in the film: the beam shoots to the target at the speed of the game, then stands between exit point and hit,
    // follows both ships and fades out (shot_strength). Display only:
    // the hit counts as in the original on arrival.
    for (const auto& s : v.shots) {
        if (s.system != system || s.owner < 0 || size_t(s.owner) >= ships.size()) continue;
        const double now = double(v.now_ms), age = (now - s.born_ms) / 1000, since = (now - (s.hit_ms >= 0 ? s.hit_ms : s.born_ms)) / 1000;
        const bool inside = s.owner == game.player() && !v.chase_view && v.warp_cam < 0 && v.logbook_cam < 0 && !own_seen;
        if (age < 0) continue;
        if (disruptor(game, s.owner)) {   // bolts come from v.beams, here only the muzzle flash of the Bird of Prey
            if (!inside && film_bolt(game, s.owner)) renderer_.muzzle_flash(to_cam(s.from), light8(s.color), float(age), weaponfx::seed_of(s.id));
            continue;
        }
        const game::Vec3 d{s.tip[0] - s.from[0], s.tip[1] - s.from[1], s.tip[2] - s.from[2]};
        const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 1e-3) continue;
        const double turned = std::acos(std::clamp((d[0] * s.along[0] + d[1] * s.along[1] + d[2] * s.along[2]) / len, -1.0, 1.0)) * 57.29578;
        const char* own = ship_phaser(ships[size_t(s.owner)].def.id);
        const weaponfx::Weapon& w = weapon(own ? own : "phaser");
        bool shown = false;
        if (s.hit_ship >= 0 && size_t(s.hit_ship) < ships.size()) {
            const auto& t = ships[size_t(s.hit_ship)];
            shown = t.system == system && !t.deleted && !t.hidden && (t.combat.alive || t.combat.dying) && t.cloak_alpha > 0.05f && !v.at_warp.count(s.hit_ship);
        }
        const float on = shot_strength(w, since, turned, s.hit_ship >= 0, shown);
        if (on <= 0) continue;
        // on the pre-turned model of the chase view
        auto leaned = [&](const game::Vec3& p) {
            const auto& fl = ships[size_t(game.player())].flight;
            game::Vec3 local{}, out{};
            for (size_t i = 0; i < 3; ++i) for (size_t k = 0; k < 3; ++k) local[i] += fl.rot[k * 3 + i] * (p[k] - fl.pos[k]);
            const game::Vec3 turned_out = game::mat_vec(fl.rot, game::mat_vec(lean, local));
            for (size_t i = 0; i < 3; ++i) out[i] = fl.pos[i] + turned_out[i];
            return out;
        };
        const game::Vec3 exit = own_seen && s.owner == game.player() ? leaned(s.from) : s.from;
        const game::Vec3 tip = own_seen && s.hit_ship >= 0 && s.hit_ship == game.player() ? leaned(s.tip) : s.tip;
        // from the cockpit (the own ship is not in the picture) the beam would come out of nowhere in front of the camera: points in front of the viewer
        // move below the picture edge, those behind (weapon pylons) stay where they are
        Vec3 from = to_cam(exit);
        if (inside && from[2] < 0) from[1] = std::min(from[1] - 20.f, 0.8f * from[2]);
        renderer_.beam(w, from, to_cam(tip), light8(s.color), {.strength = on, .age = float(age), .seed = weaponfx::seed_of(s.id), .hit = s.hit_ms >= 0, .muzzle = !inside});
    }
    for (const auto& x : v.blasts)   // the list only contains explosions of the shown sector
        renderer_.explosion(to_cam(x.pos), x.radius, x.age, weaponfx::seed_of(x.id), x.type == game::kExplosionPhaser);
}

} // namespace sfa::remaster
