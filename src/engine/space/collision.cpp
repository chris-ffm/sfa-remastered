// Ship against ship (0x445460 → 0x52b7a0)
#include "engine/engine.hpp"
#include "game/damage.hpp"
#include "game/shipmodel.hpp"

#include <cmath>
#include <cstdio>

namespace sfa::engine {

namespace {
using F3 = std::array<float, 3>;
// world → ship space (rotationᵀ · (p − position)), in float like the ray tests
F3 to_local(const ShipInst& s, const F3& p) {
    const auto& r = s.flight.rot;
    const double dx = double(p[0]) - s.flight.pos[0], dy = double(p[1]) - s.flight.pos[1], dz = double(p[2]) - s.flight.pos[2];
    return {float(dx * r[0] + dy * r[3] + dz * r[6]), float(dx * r[1] + dy * r[4] + dz * r[7]), float(dx * r[2] + dy * r[5] + dz * r[8])};
}
F3 dir_local(const ShipInst& s, const F3& d) {
    const auto& r = s.flight.rot;
    return {float(d[0] * r[0] + d[1] * r[3] + d[2] * r[6]), float(d[0] * r[1] + d[1] * r[4] + d[2] * r[7]), float(d[0] * r[2] + d[1] * r[5] + d[2] * r[8])};
}
F3 fpos(const ShipInst& s) { return {float(s.flight.pos[0]), float(s.flight.pos[1]), float(s.flight.pos[2])}; }
} // namespace

// 0x445460: all pairs of the ship list without flags 0x6400000 (0x400000 hidden, 0x2000000 finished dying – flag 1 "dying"
// is NOT excluded, nor in 0x52b7fe 0x48000000 (warp jump, library preview): a dying ship can still be rammed away), in the same sector
// (0x445560); if there is a player ship, it must be in the sector of the first ship.
void Engine::step_ship_collisions() {
    const auto skip = [](const ShipInst& s) {
        return s.deleted || s.hidden || (!s.combat.alive && !s.combat.dying) || s.body_radius > 0;
    };
    for (size_t a = 0; a < ships_.size(); ++a) {
        if (skip(ships_[a])) continue;
        for (size_t b = a + 1; b < ships_.size(); ++b) {
            if (skip(ships_[b]) || ships_[a].system != ships_[b].system) continue;
            if (player_ >= 0 && ships_[size_t(player_)].system != ships_[a].system) continue;
            ship_collision(int(a), int(b));
        }
    }
}

// 0x46ef40: ray o + d · t (ship space of the victim, 0 ≤ t ≤ len, 0x46ee90) against the shield hull if "Shields" is switched on
// (flag 2; phaser 0x46f20a, collision 0x52b933) and model_only does not apply, otherwise against the model. If the ray hits a
// switched-off segment, it counts against the model (−2 if that is not hit either). Damage = ftol(damage · eff) (0x46efe6).
// collision: effectiveness 1.0, efficiency 1, weapon kind 3, mode 0; phaser (0x46f350): beam values, weapon kind 2.
Engine::CollisionHit Engine::ship_ray_hit(int victim, int attacker, const F3& o, const F3& d, float len, bool model_only, int damage, double eff,
                                          uint8_t bonus, game::WeaponKind kind, game::HitMode mode) {
    CollisionHit res;
    auto& v = ships_[size_t(victim)];
    const auto ray = [&](const formats::Lwo& m) {   // 0x46ee90 → 0x57d4d0 (0x103): rejected for t < 0 (0x46eeea) or len < t (0x46eefc)
        const game::RayHit h = game::ray_hit_polys(m, o, d);
        return (h.poly >= 0 && !(float(h.t) < 0.f) && !(len < float(h.t))) ? h : game::RayHit{};
    };
    const int shields = v.power.find("Shields");
    const bool on_shield = !model_only && !v.shield_model.polys.empty() && shields >= 0 && v.power.res[size_t(shields)].online;
    game::RayHit h = ray(on_shield ? v.shield_model : v.model);
    if (h.poly < 0) return res;
    bool hull = !on_shield;
    int seg = shields;                                         // without a segment table: "Shields" itself (+0x358)
    if (on_shield && !v.shield_seg.empty()) {
        seg = v.shield_seg[size_t(h.poly)];
        if (seg >= 0 && !v.power.res[size_t(seg)].online) {   // switched-off segment → ray against the model
            h = ray(v.model);
            if (h.poly < 0) { res.result = -2; return res; }
            hull = true;
        }
    }
    res.t = float(h.t);
    if (hull)   // 0x46f17c–0x46f1ab: phaser and collision, before the damage 0x51b8b0 (size 0.25, kind 2, light 1)
        add_hit_light(victim, {o[0] + d[0] * res.t, o[1] + d[1] * res.t, o[2] + d[2] * res.t}, 0.25f, game::kExplosionPhaser, 0, v.system,
                      game::model_poly_part(v.model, h.poly));
    if (!hull && v.shield_flash) {   // 0x46f019: shield node hit, before the segment; sound 0x50f1a4 (sound kind 2) at the ship centre
        game::shield_flash_add(*v.shield_flash, h.poly);
        play_explosion_sound(2, {float(v.flight.pos[0]), float(v.flight.pos[1]), float(v.flight.pos[2])}, v.system);
    }
    if (!hull && seg < 0) { res.result = 2; return res; }   // 0x46f046: no segment → no damage
    if (kind == game::WeaponKind::Phaser && spared(victim, attacker)) { res.result = hull ? 1 : 2; return res; }
    const int dmg = game::shot_damage(damage, eff);          // 0x46efe6: ftol(damage · effectiveness)
    const auto zone_of = [&](int poly) -> std::optional<data::DamageAreas::Zone> {
        const int z = poly >= 0 ? v.zones.zone_of_model_poly(v.model.part_poly_base, size_t(poly)) : 0;
        if (z > 0 && size_t(z) <= v.zones.zones.size()) return v.zones.zones[size_t(z - 1)];
        return std::nullopt;
    };
    std::optional<data::DamageAreas::Zone> zone;
    if (hull) zone = zone_of(h.poly);
    else {   // zone through the ray against the model without maximum distance (0x57d4d0, mode 0x103, t > 0)
        const game::RayHit mh = game::ray_hit_polys(v.model, o, d);
        if (mh.poly >= 0 && float(mh.t) > 0.f) zone = zone_of(mh.poly);
    }
    // hidden ship (+0x1cc 0x400000): 0x51b740 reports and omits the zone hit; on the hull path (0x51b8b0) the
    // whole hit including the observer is thereby dropped, on the shield path (0x51b920) only the zone part.
    if (v.hidden && (hull || zone)) {
        log_line("Hidden ship " + v.name + " took damage from " + ships_[size_t(attacker)].name);
        if (hull) { res.result = 1; return res; }
        zone.reset();
    }
    // hull: observer before the zone hit (0x51b8b0); shield: after the segment (0x510220).
    const game::NetHit net = net_hit_mode(victim);
    if (hull && net == game::NetHit::Skip) { res.result = 1; return res; }   // 0x51b8b0 → 0x464c70 = 0: whole hull hit including the observer
    if (hull) notify_damage(victim, dmg, kind, attacker);
    auto& vv = ships_[size_t(victim)];
    game::DamageOutcome out;
    out.off = [this, &vv](int rr) { power_disengage(vv, rr); };
    out.net = net;
    out.net_attacker = attacker;
    game::hit_shielded(vv.power, armor_of(vv), hull ? -1 : seg, dmg, eff, bonus, mode, kind, zone ? &*zone : nullptr,
                       vv.combat.disabled, out);
    if (!hull) notify_damage(victim, dmg, kind, attacker);
    const OutcomeFlags f = apply_outcome(victim, out);
    if (f.destroyed) destroy_ship(victim);   // 0x526020
    hit_events(victim, attacker, damage, f, mode == game::HitMode::Disable);
    res.result = hull ? 1 : 2;
    return res;
}

// 0x52b7a0: contact (sphere 0x52c430, hull 0x52bd00 in both directions), bump 0x473810, damage for B, then A, log, sound.
bool Engine::ship_collision(int ai, int bi) {
    {
        const ShipInst& a = ships_[size_t(ai)];
        const ShipInst& b = ships_[size_t(bi)];
        if (a.model.points.empty() || b.model.points.empty()) return false;   // ship+0x3e8
        if (a.camera || b.camera) return false;                               // 0x52b7c7/0x52b7d4: [0x61a9f8] external camera
        if (a.probe_owner == bi || b.probe_owner == ai) return false;         // 0x52b7dc/0x52b7ea: ship+0x100 (probe ↔ owner)
        // 0x52b7f8–0x52b814: +0x1cc & 0x48000000. 0x8000000 = warp jump running (warp_jumping); 0x40000000 is only set by the library preview
        // (0x43e5b1), whose ship is never in the flight list
        if (warp_jumping(ai) || warp_jumping(bi)) return false;
        if (!game::spheres_touch(a.flight.pos, b.flight.pos, a.radius, b.radius)) return false;
        if (!game::box_edges_hit(a.box, a.flight.rot, a.flight.pos, b.box, b.flight.rot, b.flight.pos) &&
            !game::box_edges_hit(b.box, b.flight.rot, b.flight.pos, a.box, a.flight.rot, a.flight.pos))
            return false;
    }
    const auto body = [&](const ShipInst& s) {
        game::ImpulseBody x;
        x.pos = s.flight.pos; x.vel_local = s.flight.vel; x.rot = s.flight.rot; x.radius = float(s.radius); x.immovable = s.immovable;
        return x;
    };
    const game::ImpulseResult imp = game::collision_impulse(body(ships_[size_t(ai)]), body(ships_[size_t(bi)]));
    for (int k = 0; k < 2; ++k) {   // +0x308 = Δv, +0x314 += Δv (0x4725a0)
        auto& fl = ships_[size_t(k == 0 ? ai : bi)].flight;
        const auto& dv = k == 0 ? imp.da : imp.db;
        for (size_t i = 0; i < 3; ++i) { fl.last_dv[i] = float(dv[i]); fl.impulse[i] = float(double(fl.impulse[i]) + dv[i]); }
    }
    // direction A → B normalised (0x57ae10), distance as float
    const F3 pa = fpos(ships_[size_t(ai)]), pb = fpos(ships_[size_t(bi)]);
    F3 dir{pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]};
    const float dist = float(std::sqrt(double(dir[0]) * dir[0] + double(dir[1]) * dir[1] + double(dir[2]) * dir[2]));
    if (dist != 0.f) for (auto& c : dir) c /= dist;
    bool shield_hit = false;
    const auto hit = [&](int victim, int other, double mag, const F3& from) {
        const int dmg = int(mag * 0.25);   // ftol   // 0x5a7d30
        const ShipInst& v = ships_[size_t(victim)];
        const CollisionHit h = ship_ray_hit(victim, other, to_local(v, fpos(ships_[size_t(other)])), dir_local(v, dir), dist, false, dmg, 1.0, 1,
                                            game::WeaponKind::Collision, game::HitMode::Normal);
        if (h.result < 0) return;
        const float t = h.t > 0.1f ? h.t - 0.1f : h.t;   // 0x3dcccccd / 0x5a7d60
        const game::Vec3 p{double(from[0] + dir[0] * t), double(from[1] + dir[1] * t), double(from[2] + dir[2] * t)};
        area_damage_ship(victim, p, ships_[size_t(other)].radius, dmg, 1, 1.0, other, -1, game::WeaponKind::Collision, game::HitMode::Normal);
        if (h.result == 2) shield_hit = true;
    };
    hit(bi, ai, imp.mag_b, pa);
    for (auto& c : dir) c = -c;   // 0x57aeb0
    hit(ai, bi, imp.mag_a, pb);
    const auto& a = ships_[size_t(ai)];
    const auto& b = ships_[size_t(bi)];
    char line[256];
    std::snprintf(line, sizeof line, "%s %s<%.2f,%.2f,%.2f> collided with %s %s<%.2f %.2f %.2f>", a.name.c_str(), a.hidden ? "(HIDDEN) " : "",
                  double(pa[0]), double(pa[1]), double(pa[2]), b.name.c_str(), b.hidden ? "(HIDDEN) " : "", double(pb[0]), double(pb[1]), double(pb[2]));
    log_line(line);
    // 0x5280e0 on the sound handle (+0x1b4) of the player ship, otherwise of A; arguments 5, 8, 1 not read
    play_sound(shield_hit ? "shldclld" : "collide");
    return true;
}

} // namespace sfa::engine
