#include "game/damage.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <cstdlib>

namespace sfa::game {

namespace {

void add_repair(DamageOutcome& out, int r) {
    if (std::find(out.repair.begin(), out.repair.end(), r) == out.repair.end()) out.repair.push_back(r);
}

void set_health(PowerNet& n, int r, float h) {
    res_change_health(n, r, double(h) - double(n.res[size_t(r)].health));   // 0x511da0: set and reconcile
    n.res[size_t(r)].health = h;                                           // exactly the float value of the original
}

} // namespace

void apply_damage_profile(PowerNet& n, const data::ShipDef& def) {
    for (const auto& [name, v] : def.damage_modifier) {   // name:value → resource +0x78 ("*System" belongs to the systems)
        if (!name.empty() && name[0] == '*') { if (const int y = n.find_system(name.substr(1)); y >= 0) n.systems[size_t(y)].damage_mod = float(v); continue; }
        if (const int r = n.find(name); r >= 0) n.res[size_t(r)].damage_mod = float(v);
    }
    auto flag = [&](const std::vector<std::string>& names, uint32_t f) {
        for (const auto& nm : names) if (const int r = n.find(nm); r >= 0) n.res[size_t(r)].dflags |= f;
    };
    flag(def.immune_normal, kResImmuneNormal);
    flag(def.immune_disable, kResImmuneDisable);
    flag(def.immune_phaser, kResImmunePhaser);
    flag(def.immune_photon, kResImmunePhoton);
    flag(def.disable, kResDisable);
    flag(def.disable_with_ship, kResDisableWithShip);
    flag(def.blow_up, kResBlowup);
    for (const auto& d : def.resources)   // callback by name (table 0x5cd9d0, damResSensors 0x5cda0c)
        if (const int r = n.find(d.name); r >= 0) {
            if (d.damage == "damResSensors") n.res[size_t(r)].dam_sensors = true;
            if (d.damage == "damResShields") n.res[size_t(r)].dam_shields = true;
        }
    if (!def.death_condition.empty()) {   // 0x51a770: "(a, b)" – the line replaces all earlier ones; "*name" = system
        std::string s = def.death_condition;
        const size_t a = s.find('('), b = s.find(')', a == std::string::npos ? 0 : a);
        if (a != std::string::npos && b != std::string::npos) {
            s = s.substr(a + 1, b - a - 1);
            size_t p = 0;
            while (p <= s.size()) {
                size_t q = s.find(',', p);
                if (q == std::string::npos) q = s.size();
                std::string nm = s.substr(p, q - p);
                nm.erase(0, nm.find_first_not_of(" \t"));
                nm.erase(nm.find_last_not_of(" \t") + 1);
                if (!nm.empty() && nm[0] == '*') { if (const int y = n.find_system(nm.substr(1)); y >= 0) n.systems[size_t(y)].flags |= kResDeath; }
                else if (!nm.empty()) { if (const int r = n.find(nm); r >= 0) n.res[size_t(r)].dflags |= kResDeath; }
                p = q + 1;
            }
        }
    }
}

void destroy_resource(PowerNet& n, int r, bool ship_disabled_already, DamageOutcome& out) {
    auto& x = n.res[size_t(r)];
    if (x.online) {                                            // 0x511b4d: 0x510e60, then flag 8 (0x511b52)
        if (out.off) out.off(r); else res_deactivate(n, r);
        x.held = true;
    }
    if (x.destroyed) return;                                   // 0x511b5b: flag 1 already missing → done
    x.destroyed = true;                                        // clear flag 1 (0x511b67)
    out.msgs.push_back({r, 3});                                // M_DEFAULT_DAMAGED
    if (x.dflags & kResDisable) {
        bool other = false;                                    // another disable resource still intact?
        for (size_t i = 0; i < n.res.size() && !other; ++i)
            other = int(i) != r && (n.res[i].dflags & kResDisable) && !n.res[i].destroyed;
        if (!other) { if (!ship_disabled_already && !out.ship_disabled) disable_ship(n, out); }
        else out.repair_rate_factor *= double(0.9f);           // 0x5a7d58
    }
    x.alloc = 0;
    res_change_health(n, r, 0.0);
}

Restore restore_resource(PowerNet& n, int r) {
    auto& x = n.res[size_t(r)];
    if (!x.destroyed || x.detached) return Restore::AlreadyIntact;   // 0x511a78: flag 1 or 0x400 (the port does not keep 0x8000)
    x.destroyed = false;                                       // 0x511a88: Flag 1
    x.alloc = x.need;                                          // 0x511a93: +0x30 = +0x34
    res_change_health(n, r, 0.0);                              // 0x511a98: 0x511da0(0)
    if (!(x.dflags & kResDisable)) return Restore::Restored;   // 0x511aa0
    for (size_t i = 0; i < n.res.size(); ++i)                  // 0x511ac1: other 0x82000 resource without flag 1?
        if (int(i) != r && (n.res[i].dflags & (kResDisable | kResDisableWithShip)) && n.res[i].destroyed) return Restore::RateUp;
    return Restore::Undisable;
}

void disable_ship(PowerNet& n, DamageOutcome& out) {
    out.ship_disabled = true;
    out.repair_rate_disabled = true;
    std::vector<int> list;
    for (size_t i = 0; i < n.res.size(); ++i) {
        if (!(n.res[i].dflags & (kResDisable | kResDisableWithShip))) continue;
        list.push_back(int(i));
        for (int ch : n.res[i].children) list.push_back(ch);
    }
    for (int r : list) {
        set_health(n, r, 0.f);
        destroy_resource(n, r, true, out);
        add_repair(out, r);
    }
}

void hit_resource(PowerNet& n, float armor, int r, int damage, HitMode mode, bool ship_disabled_already, DamageOutcome& out) {
    auto& x = n.res[size_t(r)];
    if (mode == HitMode::Disable && (x.dflags & kResImmuneDisable)) return;   // 0x51dc40
    if (mode == HitMode::Normal && (x.dflags & kResImmuneNormal)) return;
    if (x.dam_shields && out.net != NetHit::None) {   // damResShields 0x51df07–0x51df20 → 0x464d50
        if (damage == 0 || out.net == NetHit::Skip) return;
        out.net_res_hits.push_back({r, damage, mode});
    }
    ResourceHit h = resource_hit(x.health, armor, x.damage_mod, damage);
    if (n.limping && h.destroyed) {   // failure at 0.01 (0x3c23d70b): stop just above it
        h.destroyed = false;
        h.health = std::min(x.health, 0.02f);
    }
    if (h.health == x.health && !h.destroyed) return;          // loss 0
    const bool was_online = x.online;                          // 0x51dfd7: flag 2 before 0x51d720
    set_health(n, r, h.health);
    if (h.destroyed) {
        destroy_resource(n, r, ship_disabled_already || out.ship_disabled, out);
        if (mode == HitMode::Normal && (x.dflags & kResBlowup)) out.blowups.push_back(r);
    } else if (h.message) out.msgs.push_back({r, h.message});
    if ((x.dflags & kResDeath) && x.health == 0.f) {
        // 0x526020 in normal mode; in disabling mode 0x52b060 (ship+0x1d0 bit 2 is not rebuilt)
        if (mode == HitMode::Normal) out.ship_destroyed = true;
        else if (!ship_disabled_already && !out.ship_disabled) disable_ship(n, out);
    } else if (x.health < 1.f) add_repair(out, r);
    if (x.dam_sensors && was_online && !x.online && out.sensors_lost < 0) out.sensors_lost = int(out.blowups.size());   // 0x51dfe4–0x51dff5
}

void hit_system(PowerNet& n, float armor, int sys, int damage, HitMode mode, bool ship_disabled_already, DamageOutcome& out) {
    auto& y = n.systems[size_t(sys)];
    if (damage == 0) return;
    const int before = y.damage;
    y.damage = system_hit(y.damage, y.hit_points, armor, y.damage_mod, damage);
    if (n.limping && y.damage >= y.hit_points) y.damage = std::max(before, y.hit_points - 1);
    if (before < y.hit_points && y.damage >= y.hit_points) y.flags |= 0x400;
    if (y.damage != 0 && std::find(out.system_repair.begin(), out.system_repair.end(), sys) == out.system_repair.end())
        out.system_repair.push_back(sys);
    if ((y.flags & kResDeath) && y.hit_points <= y.damage) {   // ship+0x1d0 bit 2 is not rebuilt
        if (mode == HitMode::Normal) out.ship_destroyed = true;
        else if (!ship_disabled_already && !out.ship_disabled) disable_ship(n, out);
    }
}

void hit_zone(PowerNet& n, float armor, const data::DamageAreas::Zone& zone, int damage, HitMode mode, WeaponKind weapon,
              bool ship_disabled_already, DamageOutcome& out, AreaOnce* once) {
    if (out.net != NetHit::None) {   // 0x51b8b0/0x51b920 → 0x464c70: damage 0 or another player's ship → no zone hit
        if (damage == 0 || out.net == NetHit::Skip) return;
        out.net_zone_hits.push_back({&zone, damage, mode, weapon});
    }
    if (once) { once->res.resize(n.res.size(), 0); once->sys.resize(n.systems.size(), 0); }
    for (const auto& nm : zone.resources) {
        const int r = n.find(nm);
        if (r < 0) continue;
        if (once && once->res[size_t(r)]) continue;           // Flag 0x80
        const uint32_t f = n.res[size_t(r)].dflags;
        if (mode == HitMode::Disable && (f & kResImmuneDisable)) continue;
        if (mode == HitMode::Normal && (f & kResImmuneNormal)) continue;
        if (weapon == WeaponKind::Phaser && (f & kResImmunePhaser)) continue;
        if (weapon == WeaponKind::Photon && (f & kResImmunePhoton)) continue;
        if (once) once->res[size_t(r)] = 1;                   // 0x100 → 0x80
        hit_resource(n, armor, r, damage, mode, ship_disabled_already, out);
    }
    for (const auto& nm : zone.systems) {   // +0x30 = DamageFunc; all functions of the data (dam*) call 0x51ce40
        const int y = n.find_system(nm);
        if (y < 0 || (once && once->sys[size_t(y)])) continue;
        if (once) once->sys[size_t(y)] = 1;
        hit_system(n, armor, y, damage, mode, ship_disabled_already, out);
    }
}

std::vector<size_t> area_poly_order(const formats::Lwo& m) {
    std::vector<size_t> order;
    const size_t n = m.part_poly_base.size();
    if (n == 0 || m.part_parent.size() != n) {
        for (size_t i = 0; i < m.polys.size(); ++i) order.push_back(i);
        return order;
    }
    // child chains: root = index n; attaching at the front (0x57e590) → the object linked last comes first
    std::vector<std::vector<size_t>> kids(n + 1);
    for (size_t i = 0; i < n; ++i) {
        const int p = m.part_parent[i];
        auto& k = kids[p >= 0 && size_t(p) < n ? size_t(p) : n];
        k.insert(k.begin(), i);
    }
    auto polys_of = [&](size_t o) {
        const size_t a = m.part_poly_base[o], b = o + 1 < n ? m.part_poly_base[o + 1] : m.polys.size();
        for (size_t i = a; i < b; ++i) order.push_back(i);
    };
    // 0x52ea30: node, then siblings, then children; siblings = rest of the chain
    struct Rec {
        const std::vector<std::vector<size_t>>& kids; size_t n; const std::function<void(size_t)>& polys;
        void chain(const std::vector<size_t>& c, size_t at) const {
            if (at >= c.size()) return;
            polys(c[at]);
            chain(c, at + 1);
            chain(kids[c[at]], 0);
        }
    };
    const std::function<void(size_t)> pf = polys_of;
    Rec{kids, n, pf}.chain(kids[n], 0);
    return order;
}

void hit_area_hull(PowerNet& n, float armor, const formats::Lwo& model, const data::DamageAreas& zones, const std::array<double, 3>& p,
                   double radius, int damage, HitMode mode, WeaponKind weapon, bool ship_disabled_already, DamageOutcome& out) {
    AreaOnce once;
    const float r2 = float(radius) * float(radius);
    const float px = float(p[0]), py = float(p[1]), pz = float(p[2]);
    for (const size_t i : area_poly_order(model)) {
        const auto& pl = model.polys[i];
        if (pl.verts.empty()) continue;
        const auto nrm = poly_normal(model, i);
        const auto& v0 = model.points[pl.verts[0]];
        if (!((px - v0[0]) * nrm[0] + (py - v0[1]) * nrm[1] + (pz - v0[2]) * nrm[2] > 0.f)) continue;
        float c[3] = {0, 0, 0};                               // polygon centre (0x57c240)
        for (auto vi : pl.verts) for (int k = 0; k < 3; ++k) c[k] += model.points[vi][size_t(k)];
        for (auto& x : c) x /= float(pl.verts.size());
        const float d2 = (c[0] - px) * (c[0] - px) + (c[1] - py) * (c[1] - py) + (c[2] - pz) * (c[2] - pz);
        if (!(d2 < r2)) continue;
        const int dmg = int(double(damage) * (1.0 - double(d2) / double(r2)));   // ftol, truncated
        const int z = zones.zone_of_model_poly(model.part_poly_base, i);
        if (z > 0 && size_t(z) <= zones.zones.size())
            hit_zone(n, armor, zones.zones[size_t(z - 1)], dmg, mode, weapon, ship_disabled_already, out, &once);
    }
}

int hit_area_shield(PowerNet& n, float armor, const formats::Lwo& model, const data::DamageAreas& zones, int segment, float t,
                     const std::array<double, 3>& p, double radius, int damage, double weapon_eff, int eff_bonus, HitMode mode,
                     WeaponKind weapon, bool ship_disabled_already, DamageOutcome& out) {
    const int d2 = damage - int(double(damage) / double(float(radius)) * double(t));   // FILD / FDIV float / FMUL float, ftol
    const int seg_eff = int(power_efficiency(n, segment) * 100.0);                      // 0x510930 · 0x5a7f34 (100.0f), before the damage
    hit_resource(n, armor, segment, d2, mode, ship_disabled_already, out);
    if (eff_bonus < 0) return -2;
    const int k = (int(double(float(weapon_eff)) * 100.0) - seg_eff) / 10 + eff_bonus + 2;   // IDIV, truncates towards zero
    if (k <= 0) return -1;
    const int pierce = int(double(d2) * double(k + 1) * double(k) * 0.0125);              // 0x5a7f38 (double)
    hit_area_hull(n, armor, model, zones, p, radius, pierce, mode, weapon, ship_disabled_already, out);
    return pierce;
}

void torpedo_shield_hit(PowerNet& n, float armor, int segment, int damage, double weapon_eff, uint8_t eff_bonus, HitMode mode, bool hull_ray,
                        const data::DamageAreas::Zone* hull_zone, const std::function<void(int)>& before_zone, bool ship_disabled_already,
                        DamageOutcome& out) {
    const int seg_eff = int(power_efficiency(n, segment) * 100.0);
    const int k = (int(double(float(weapon_eff)) * 100.0) - seg_eff) / 10 + 2 + int(eff_bonus);
    if (k > 0) {
        int pierce = int(double(k + 1) * double(damage) * double(k) * 0.0125);   // FILD sequence, 0x5a7f38
        if (damage < pierce) pierce = damage;
        const int parent = n.res[size_t(segment)].parent;
        if (parent >= 0) hit_resource(n, armor, parent, pierce, mode, ship_disabled_already, out);
        if (hull_ray) {
            if (before_zone) before_zone(pierce);
            if (hull_zone) hit_zone(n, armor, *hull_zone, pierce, mode, WeaponKind::Photon, ship_disabled_already, out);
        }
    }
    hit_resource(n, armor, segment, damage, mode, ship_disabled_already, out);
}

void hit_shielded(PowerNet& n, float armor, int segment, int damage, double weapon_eff, uint8_t eff_bonus, HitMode mode, WeaponKind weapon,
                  const data::DamageAreas::Zone* hull_zone, bool ship_disabled_already, DamageOutcome& out) {
    if (segment < 0) {   // without a shield: full damage to the hull (0x51b8b0)
        if (hull_zone) hit_zone(n, armor, *hull_zone, damage, mode, weapon, ship_disabled_already, out);
        return;
    }
    const int pierce = shield_pierce(damage, weapon_eff, power_efficiency(n, segment), eff_bonus);
    const int parent = n.res[size_t(segment)].parent;
    if (parent >= 0) hit_resource(n, armor, parent, pierce, mode, ship_disabled_already, out);
    if (hull_zone && pierce > 0) hit_zone(n, armor, *hull_zone, pierce, mode, weapon, ship_disabled_already, out);
    hit_resource(n, armor, segment, damage, mode, ship_disabled_already, out);
}

} // namespace sfa::game
