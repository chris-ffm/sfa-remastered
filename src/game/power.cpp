// Power net: generators, lines, resources (Ship.c 0x5109d0–0x5125de, loading 0x518630/0x518ed0/0x518f90/0x517c45)
#include "game/power.hpp"
#include "game/damage.hpp"
#include "game/ship_systems.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <strings.h>

namespace sfa::game {

namespace {
int ftol(double v) { return int(v); }   // _ftol 0x596b58: truncation towards 0

// number of a generator that corresponds to a delivery (0x5125b0), or delivery for a draw
int gen_spare_delivery(const PowerNet::Gen& g) { return ftol(double(g.max - g.used) * double(g.eff)); }

// 0x511ea0: hang a line onto the resource; switch on and reconcile lines created as active at once
void attach(PowerNet& n, int r, int c, bool active) {
    n.res[size_t(r)].conns.push_back(c);
    n.conns[size_t(c)].res = r;
    if (active) {
        conn_activate(n, c);
        res_change_health(n, r, 0.0);
    }
}

int new_conn(PowerNet& n, int g, int max) {   // 0x512040
    PowerNet::Conn c;
    c.gen = g;
    c.max = max;
    n.conns.push_back(c);
    const int id = int(n.conns.size()) - 1;
    n.gens[size_t(g)].conns.push_back(id);
    return id;
}
} // namespace

int PowerNet::find(const std::string& name) const {
    for (size_t i = 0; i < res.size(); ++i)
        if (strcasecmp(res[i].name.c_str(), name.c_str()) == 0) return int(i);
    return -1;
}

int PowerNet::find_system(const std::string& name) const {
    for (size_t i = 0; i < systems.size(); ++i)
        if (strcasecmp(systems[i].name.c_str(), name.c_str()) == 0) return int(i);
    return -1;
}

int power_request(const PowerNet& n, int r) {
    const auto& x = n.res[size_t(r)];
    if (x.health == 0.f) return kPowerUnlimited;
    return ftol(double(x.need) / double(x.health));
}

int power_delivered(const PowerNet& n, int r) {
    int sum = 0;
    for (int c : n.res[size_t(r)].conns)
        if (n.conns[size_t(c)].active) sum += n.conns[size_t(c)].cur;
    return sum;
}

int power_obtainable(const PowerNet& n, int r) {
    const auto& x = n.res[size_t(r)];
    int cap = 0;                                   // 0x50b8c0: sum of the maximum values of all lines
    for (int c : x.conns) cap += n.conns[size_t(c)].max;
    int sum = 0;
    // free rest of the generator of the first active Primary line, then (overwriting) of the first active Secondary line
    for (int c : x.conns) {
        const auto& k = n.conns[size_t(c)];
        if (k.active && k.primary) { sum = gen_spare_delivery(n.gens[size_t(k.gen)]); break; }
    }
    for (int c : x.conns) {
        const auto& k = n.conns[size_t(c)];
        if (k.active && k.secondary) { sum = gen_spare_delivery(n.gens[size_t(k.gen)]); break; }
    }
    for (int c : x.conns) sum += n.conns[size_t(c)].cur;   // all lines, also inactive ones (0x50b89f)
    return std::min(cap, sum);
}

void conn_change(PowerNet& n, int c, int delta) {
    auto& k = n.conns[size_t(c)];
    if (k.cur + delta > k.max) delta = k.max - k.cur;
    auto& g = n.gens[size_t(k.gen)];
    int draw = g.eff == 0.f ? kPowerUnlimited : ftol(double(delta) / double(g.eff));   // 0x510b00
    if (g.used + draw > g.max) draw = g.max - g.used;
    k.cur += ftol(double(draw) * double(g.eff));
    if (k.cur < 0) { k.cur = 0; draw = 0; }
    k.draw += draw;
    g.used += draw;
}

int conn_activate(PowerNet& n, int c) {
    auto& k = n.conns[size_t(c)];
    if (k.active) return 5;
    if (k.res < 0) return 4;
    auto& g = n.gens[size_t(k.gen)];
    const int want = std::max(0, power_request(n, k.res) - power_delivered(n, k.res));
    const int avail = std::max(0, gen_spare_delivery(g));
    const int amount = std::min(want, avail);
    k.cur = amount;
    k.draw = g.eff == 0.f ? 0 : ftol(double(amount) / double(g.eff));   // division by 0 does not occur: amount is then 0
    g.used += k.draw;
    k.active = true;
    return 0;
}

int conn_deactivate(PowerNet& n, int c) {
    auto& k = n.conns[size_t(c)];
    if (!k.active) return 6;
    k.cur = 0;
    n.gens[size_t(k.gen)].used -= k.draw;
    k.draw = 0;
    k.active = false;
    return 0;
}

void res_change_health(PowerNet& n, int r, double delta) {
    auto& x = n.res[size_t(r)];
    x.health = float(double(x.health) + delta);
    if (x.health > 1.f) x.health = 1.f;
    if (x.health < 0.f) x.health = 0.f;
    if (x.online) {
        const int want = power_request(n, r);
        for (int c : x.conns)
            if (n.conns[size_t(c)].active) conn_change(n, c, want - power_delivered(n, r));
    } else {
        for (int c : x.conns)
            if (n.conns[size_t(c)].active && n.conns[size_t(c)].cur != 0) conn_change(n, c, -n.conns[size_t(c)].cur);
    }
}

bool res_activate(PowerNet& n, int r, const ActFn& act, const OnFn& on) {
    auto& x = n.res[size_t(r)];
    if (x.online) return true;
    if (x.parent >= 0 && !n.res[size_t(x.parent)].online) {   // 0x511026: first the parent resource (0x510fc0 with a callback)
        const int p = x.parent;
        if (on) on(p);
        else if (!(act && act(p, true))) res_activate(n, p, act);
        return n.res[size_t(r)].online;
    }
    x.online = true;
    if (x.need == 0) x.need = x.need_base;
    x.alloc = x.need;
    res_change_health(n, r, 0.0);
    // 0x511491: demand ≤ health · reachable power, otherwise off again
    if (double(x.need_base) <= double(power_obtainable(n, r)) * double(x.health)) {
        for (int ch : std::vector<int>(x.children))   // 0x5114be: 0x511a60 = 0x510fc0(child, 0), callback act…(1) at 0x511326
            if (on) on(ch);
            else if (n.res[size_t(ch)].online || !(act && act(ch, true))) res_activate(n, ch, act);
        n.res[size_t(r)].held = false;   // 0x5114d4 / 0x51186c: clear flag 8
        return true;
    }
    res_deactivate(n, r, act);
    return false;
}

bool near_death(const PowerNet& n) {
    constexpr uint32_t kDeath = 0x200;
    for (const auto& r : n.res) {
        if (r.parent >= 0) continue;   // the list ship+0x328 contains only the top resources, children hang on +0x4c
        if ((r.dflags & kDeath) && double(r.health) <= 0.1) return true;   // 0x4c4c92
        for (const int c : r.children)
            if ((n.res[size_t(c)].dflags & kDeath) && double(n.res[size_t(c)].health) <= 0.15) return true;   // 0x4c4cb9
    }
    for (const auto& y : n.systems)
        if ((y.flags & kDeath) && double(y.damage) >= double(y.hit_points) * 0.9) return true;   // 0x4c4d1a
    return false;
}

bool res_flag8_or_parent_online(const PowerNet& n, int r) {
    const auto f8 = [&](int i) { return n.res[size_t(i)].held; };
    if (f8(r)) return true;
    for (int p = n.res[size_t(r)].parent; p >= 0; p = n.res[size_t(p)].parent)
        if (n.res[size_t(p)].online || f8(p)) return true;
    return false;
}

Deact res_deactivate(PowerNet& n, int r, const ActFn& act) {
    for (int ch : std::vector<int>(n.res[size_t(r)].children)) res_deactivate(n, ch, act);
    if (!n.res[size_t(r)].online) return Deact::WasOffline;   // 0x510ea4
    if (act && act(r, false)) return Deact::Vetoed;            // 0x510eb1 → 0x510f96
    n.res[size_t(r)].online = false;
    res_change_health(n, r, 0.0);
    return Deact::Off;
}

void gen_change_eff(PowerNet& n, int g, double delta) {
    auto& G = n.gens[size_t(g)];
    G.eff = float(double(G.eff) + delta);
    if (G.eff < 0.f) G.eff = 0.f;
    int used = 0;
    for (int c : G.conns) {
        auto& k = n.conns[size_t(c)];
        if (!k.active) continue;
        int draw = G.eff == 0.f ? kPowerUnlimited : ftol(double(k.cur) / double(G.eff));   // 0x5125b0
        if (draw + used > G.max) draw = G.max - used;
        const int cur = ftol(double(draw) * double(G.eff));
        k.cur = cur > 0 ? cur : 0;
        used += draw;
        k.draw = draw;
    }
    G.used = used;
    for (int c : std::vector<int>(G.conns)) {
        const auto& k = n.conns[size_t(c)];
        if (k.active && k.res >= 0) res_change_health(n, k.res, 0.0);
    }
}

void gen_damage(PowerNet& n, int g, int amount) {
    gen_change_eff(n, g, double(float(double(-amount) * double(n.gens[size_t(g)].damage_mod) * 0.01)));
}

bool emergency_on(PowerNet& n) {
    bool any = false;
    for (size_t r = 0; r < n.res.size(); ++r) {
        if (!n.res[r].repairing) continue;
        for (int c : n.res[r].conns)
            if (n.conns[size_t(c)].secondary) { conn_activate(n, c); any = true; }
    }
    return any;
}

bool emergency_off(PowerNet& n) {
    bool any = false;
    for (const auto& x : n.res)
        for (int c : x.conns)
            if (n.conns[size_t(c)].secondary && conn_deactivate(n, c) == 0) any = true;
    return any;
}

bool emergency_active(const PowerNet& n) {
    for (const auto& x : n.res)
        for (int c : x.conns)
            if (n.conns[size_t(c)].secondary && n.conns[size_t(c)].active) return true;
    return false;
}

double power_efficiency(const PowerNet& n, int r) {
    const auto& x = n.res[size_t(r)];
    return resource_efficiency(double(x.health), double(x.need_base), double(power_delivered(n, r)), x.online);
}

double power_system_value(const PowerNet& n, int r) {
    const auto& x = n.res[size_t(r)];
    if (x.children.empty()) return power_efficiency(n, r);
    float sum = 0.f;   // sum as float as in the original (FSTP after every step)
    for (int ch : x.children) sum = float(double(sum) + power_efficiency(n, ch));
    return double(sum) / double(x.children.size());
}

int power_alloc_max(const PowerNet& n, int r) {
    int sum = 0;
    for (int c : n.res[size_t(r)].conns)
        if (n.conns[size_t(c)].active) sum += n.conns[size_t(c)].max;
    return sum;
}

void power_change_need(PowerNet& n, int r, int d) {
    const int max = power_alloc_max(n, r);
    auto& x = n.res[size_t(r)];
    const int v = x.need + d;
    x.need = max < v ? max : (v > 0 ? v : 0);
    if (x.online) x.alloc = x.need;
    res_change_health(n, r, 0.0);
    if (x.need == 0) {
        if (x.need_base != 0) res_deactivate(n, r);
    } else if (!x.online && double(x.need_base) <= double(power_obtainable(n, r)) * double(x.health)) {
        res_activate(n, r);
    }
}

PowerSlider power_slider(const PowerNet& n, int r) {
    const auto& x = n.res[size_t(r)];
    if (x.children.empty())   // 0x50bb16
        return {x.alloc, x.online ? x.need : 0, x.online ? x.need_base : 0, power_alloc_max(n, r), power_obtainable(n, r)};
    int on = 0, sa = 0, sn = 0, sb = 0, sm = 0, so = 0;
    for (int c : x.children) {
        const auto& y = n.res[size_t(c)];
        if (y.online) { ++on; sa += y.alloc; sn += y.need; sb += y.need_base; }
        so += power_obtainable(n, c);
        sm += power_alloc_max(n, c);
    }
    const int k = int(x.children.size());
    if (on == 0) return {0, 0, 0, sm / k, so / k};   // 0x50baf6
    return {sa / on, sn / on, sb / on, sm / k, so / k};
}

void power_set_alloc(PowerNet& n, int r, int target) {
    const auto& x = n.res[size_t(r)];
    if (x.children.empty()) { power_change_need(n, r, target - x.alloc); return; }
    for (int ch : x.children)
        if (n.res[size_t(ch)].online) power_change_need(n, ch, target - n.res[size_t(ch)].alloc);
}

namespace {
constexpr int kImpulseFull = 2000;                     // 0x5a7dec / 0x7d0
constexpr float kImpulseScale = 0.0005f;               // 0x5a7f0c
}

int impulse_cap(const PowerNet& n, int impulse) {
    int cur = 0, reserve = 0;
    for (int c : n.res[size_t(impulse)].conns) {
        const auto& k = n.conns[size_t(c)];
        if (!k.active) continue;
        cur += k.cur;
        reserve += k.max - k.cur;
    }
    const int spare = n.gens.empty() ? 0 : gen_spare_delivery(n.gens[0]);
    return cur + std::min(reserve, spare);
}

double impulse_max_speed(const PowerNet& n, int impulse, double max_v) {
    if (impulse < 0) return float(max_v);
    const auto& x = n.res[size_t(impulse)];
    if (!x.online || x.health == 0.f) return 0.0;
    int p = x.health == 1.f ? kImpulseFull : ftol(double(float(kImpulseFull)) / double(x.health));
    p = std::min(p, impulse_cap(n, impulse));
    const int e = ftol(double(p) * double(x.health));
    if (e >= kImpulseFull) return float(max_v);
    return double(e) * double(float(max_v)) * double(kImpulseScale);
}

double impulse_set_speed(PowerNet& n, int impulse, double max_v, double v) {
    if (impulse < 0) return float(max_v);
    auto& x = n.res[size_t(impulse)];
    if (!x.online || x.health == 0.f) return 0.0;
    const float mv = float(max_v);
    float fv = float(v);
    if (mv < fv) fv = mv;
    int p = ftol(double(fv) * double(float(kImpulseFull)) / (double(x.health) * double(mv)));
    p = std::min(p, impulse_cap(n, impulse));
    x.need = p;
    x.alloc = p;
    res_change_health(n, impulse, 0.0);
    return double(p) * double(x.health) * double(mv) * double(kImpulseScale);
}

int impulse_need(const PowerNet& n, int impulse, double max_v, double v) {
    if (impulse < 0) return 0;
    const auto& x = n.res[size_t(impulse)];
    if (x.health == 0.f) return 0;   // 0x4e0e25: test 0x7fffffff (also −0)
    const float mv = float(max_v);   // +0x2f4
    if (double(mv) < v) v = double(mv);
    const int p = ftol(v * 2000.0 / (double(x.health) * double(mv)));
    return std::min(p, impulse_cap(n, impulse));
}

double warp_factor(const PowerNet& n, int warp) {
    if (warp < 0) return 0.0;
    float p = float(double(impulse_cap(n, warp)) * double(n.res[size_t(warp)].health));
    if (p < 2500.f) p = 0.f;
    else p = float((double(p) - 2500.0) * double(0.002f) + 1.0);   // 0x5a81a8 = 2500, 0x5a81ac = 0,002f, 0x5a81a0 = 1
    const float cap = 9.9f;                                        // 0x411e6666
    return double(p > cap ? cap : p);
}

float warp_set_desired(const PowerNet& n, int warp, double f) {
    float ff = float(f);
    const float a = float(warp_factor(n, warp));
    if (a < ff) ff = a;
    int p = 2500;                                                   // 0x9c4
    if (ff > 1.f) p = ftol((double(ff) - double(1.f)) * double(500.f)) + 2500;   // 0x5a81a0 = 1, 0x5a81b4 = 500
    const float h = warp < 0 ? 0.f : n.res[size_t(warp)].health;
    return float(double(float(double(p) - 2500.0)) * double(h) * double(0.002f) + 1.0);
}

double warp_effective(const PowerNet& n, int warp, float& desired) {
    const float a = float(warp_factor(n, warp));
    if (warp < 0) return 0.0;
    if (!(desired <= a)) return double(a);
    if (desired > 9.9f) desired = 9.9f;                             // 0x411e6666 (comparison as an integer, wish ≥ 0)
    return double(desired);
}

int warp_need(const PowerNet& n, int warp, float desired) {
    const float f = desired >= 1.f ? desired : 0.f;
    return ftol(double(float(double(f) * double(500.f) + double(2500.f))) / double(n.res[size_t(warp)].health));
}

WarpJump warp_engage(PowerNet& n, int warp, float& desired) {
    WarpJump j;
    if (warp < 0) return j;
    auto& r = n.res[size_t(warp)];
    if (!r.online) return j;                                        // M_DEFAULT_NOTON
    const float a = float(warp_factor(n, warp));                    // 0x540840
    if (a < desired) desired = a;
    j.old_alloc = r.alloc;
    j.old_need = r.need;
    r.alloc = r.need = warp_need(n, warp, desired);
    res_change_health(n, warp, 0.0);                                // 0x511da0(0)
    j.factor = warp_effective(n, warp, desired);
    if (j.factor == 0.0) {                                          // M_DEFAULT_NOPOWER; message 4, 0x51c1c0 and warp off (0x510e60) are done by the caller
        j.result = -1;
        return j;
    }
    j.result = 1;
    return j;
}

void warp_restore(PowerNet& n, int warp, const WarpJump& j) {
    auto& r = n.res[size_t(warp)];
    r.alloc = j.old_alloc;
    r.need = j.old_need;
    res_change_health(n, warp, 0.0);
}

int shot_damage(int weapon_damage, double weapon_eff) {
    return ftol(double(weapon_damage) * double(float(weapon_eff)));
}

int shield_pierce(int damage, double weapon_eff, double shield_eff, uint8_t weapon_eff_bonus) {
    const int w = ftol(double(float(weapon_eff)) * 100.0);    // 0x5a6450 = 100 (photons 0x5a7f34 = 100)
    const int sh = ftol(double(float(shield_eff)) * 100.0);
    const int k = (w - sh) / 10 + int(weapon_eff_bonus) + 2;
    if (k <= 0) return 0;
    const int p = ftol(double(k + 1) * double(damage) * double(k) * double(0.0125f));
    return p > damage ? damage : p;
}

int torpedo_life_ms(int secondary_damage, double dissipation_rate) {
    const int r = ftol(dissipation_rate * 10000.0);                         // 0x5a7dc8 (double)
    return ftol(double(secondary_damage) / (double(r) * double(0.0001f)) * 1000.0);   // 0x5a7dc0 = 0.0001f, 0x5a7da4 = 1000
}

int torpedo_damage(int start_damage, uint32_t life_ms, uint32_t elapsed_ms) {
    if (life_ms <= elapsed_ms) return -1;                                   // explosion; the damage stays the last one set
    return uint16_t(uint32_t(uint16_t(start_damage)) * (life_ms - elapsed_ms + 1) / life_ms);
}

PowerNet build_power_net(const data::ShipDef& def) {
    PowerNet n;
    for (size_t i = 0; i < def.generators.size() && i < 2; ++i) {   // a third generator: error message 0x5ce608, discarded
        PowerNet::Gen g;
        g.name = def.generators[i].name;
        g.max = def.generators[i].max_power;
        n.gens.push_back(g);
    }
    for (const auto& rd : def.resources) {
        PowerNet::Res x;
        x.name = rd.name;
        x.alloc = x.need = x.need_base = rd.power;   // 0x518d5a → 0x512339 → 0x511a70: flag 1 sets +0x30 = +0x34 also with "off"
        n.res.push_back(x);
    }
    for (size_t i = 0; i < def.resources.size(); ++i) {
        if (def.resources[i].parent.empty()) continue;
        const int p = n.find(def.resources[i].parent);
        if (p < 0) continue;
        n.res[i].parent = p;
        n.res[size_t(p)].children.push_back(int(i));
    }
    if (!n.gens.empty()) {
        for (const auto& cd : def.primary) {        // 0x518ed0: flags 3 or 0x83, main generator
            const int r = n.find(cd.resource);
            if (r < 0) continue;                     // message 0x5ce7b4
            const int c = new_conn(n, 0, cd.max_power);
            n.conns[size_t(c)].primary = true;
            n.conns[size_t(c)].permanent = cd.permanent;
            attach(n, r, c, true);
        }
        for (const auto& cd : def.secondary) {      // 0x518f90: flags 4 or 0x84, emergency generator (otherwise main generator)
            const int r = n.find(cd.resource);
            if (r < 0) continue;
            const int c = new_conn(n, n.gens.size() > 1 ? 1 : 0, cd.max_power);
            n.conns[size_t(c)].secondary = true;
            n.conns[size_t(c)].permanent = cd.permanent;
            attach(n, r, c, false);
        }
    }
    for (auto& x : n.res) {   // 0x5122c6: default of the activation time by name (stricmp "impulse", "warp")
        if (strcasecmp(x.name.c_str(), "impulse") == 0) x.activate_ms = 0;
        else if (strcasecmp(x.name.c_str(), "warp") == 0) x.activate_ms = 3000;
    }
    for (const auto& [name, ms] : def.activate_time)   // ActivateTime: Name:ms (0x51ac60)
        if (const int r = n.find(name); r >= 0) n.res[size_t(r)].activate_ms = ms;
    // RedAlert/YellowAlert/GreenAlert: flag on the resource and its direct subresources (0x51abd0)
    auto mark = [&](const std::vector<std::string>& names, uint32_t bit) {
        for (const auto& nm : names) {
            const int r = n.find(nm);
            if (r < 0) continue;   // message 0x5cebbc …
            n.res[size_t(r)].alert |= bit;
            for (int ch : n.res[size_t(r)].children) n.res[size_t(ch)].alert |= bit;
        }
    };
    mark(def.red_alert, 0x10000);
    mark(def.yellow_alert, 0x20000);
    mark(def.green_alert, 0x40000);
    for (const auto& sy : def.systems) {
        PowerNet::Sys y;
        y.name = sy.name;
        y.hit_points = sy.value;
        y.repair_ms = std::max(sy.repair_ms, 500);
        for (const char* f : {"default", "repairNav", "repairHelm", "repairScience", "repairComm", "repairEng"})   // 0x519370, table 0x5cd7e8
            if (strcasecmp(sy.repair_func.c_str(), f) == 0) y.repairable = true;
        n.systems.push_back(y);
    }
    apply_damage_profile(n, def);
    for (size_t i = 0; i < def.resources.size(); ++i)   // 0x517c45: switch on resources with "on" (flag 0x800)
        if (def.resources[i].on) res_activate(n, int(i));
    return n;
}

uint32_t alert_list_mask(uint32_t ship_alert) {
    switch (ship_alert) {
    case kAlertRed: return 0x10000;
    case kAlertYellow: return 0x20000;
    case kAlertGreen: return 0x40000;
    default: return 0;
    }
}

int alert_lock(const PowerNet& n, int r, uint32_t ship_alert) {
    const uint32_t f = n.res[size_t(r)].alert;
    switch (ship_alert & 0xe0000) {
    case kAlertRed: return !(f & 0x10000) && (f & 0x60000) ? 14 : 0;
    case kAlertYellow: return !(f & 0x20000) && (f & 0x50000) ? 15 : 0;
    case kAlertGreen: return !(f & 0x40000) && (f & 0x30000) ? 16 : 0;
    default: return 0;
    }
}

std::vector<std::pair<int, bool>> alert_plan(const PowerNet& n, uint32_t ship_alert) {
    std::vector<std::pair<int, bool>> out;
    const uint32_t mask = alert_list_mask(ship_alert);
    for (size_t i = 0; i < n.res.size(); ++i) {
        const uint32_t f = n.res[i].alert;
        if (f & mask) out.push_back({int(i), true});
        else if (f & 0x70000) out.push_back({int(i), false});
    }
    return out;
}

double travel_time(double d, double v0, double vmax, double a) {
    if (d < 0.0 || a == 0.0) return d / v0;                                 // 0x5a66e0 = 0
    const double t1 = (vmax - v0) / a;                                      // time up to vmax
    const double d1 = (t1 * a * 0.5 + v0) * t1;                             // 0x5a66d0 = 0,5
    if (d1 < d) return (d - d1) / vmax + t1;
    return (std::sqrt(a * d * 2.0 + v0 * v0) - v0) / a;                     // 0x5a66d8 = 2
}

int torpedo_flight_life_ms(double velocity, double acceleration) {
    const double v = double(float(velocity)), a = double(float(acceleration));   // ship+0x16c/+0x170 are float
    return ftol(travel_time(6000.0, v * 0.25, v, a) * 1000.0);              // 0x40b77000 = 6000, 0x5a7d30 = 0,25, 0x5a7d40 = 1000
}

int torpedo_life_for(const data::ShipDef& def) {
    auto get = [&](const char* k, double dflt) {
        auto it = def.other.find(k);
        return it == def.other.end() ? dflt : std::atof(it->second.c_str());
    };
    // end of loading (0x518269 → 0x51b0b0): +0x16c · 20, +0x170 · 400, then 0x510480 → ship+0x17c. This also overwrites the
    // lifetime from SecondaryDissipationRate (0x5180e9, earlier in the same loader, without a jump back in between).
    return torpedo_flight_life_ms(get("secondaryvelocity", kSecondaryVelocityDefault) * 20.0,
                                  get("secondaryacceleration", kSecondaryAccelerationDefault) * 400.0);
}

ResourceHit resource_hit(float health, float armor, float modifier, int damage) {
    ResourceHit r;
    r.health = health;
    const float loss = armor * modifier * float(damage);
    if (loss == 0.f) return r;
    r.health = float(std::clamp(double(health) + double(-loss) * 0.01, 0.0, 1.0));   // 0x511da0 clamps to 0..1
    if (r.health <= 0.01f) {                                                // < 0x3c23d70b
        r.health = 0.f;
        r.destroyed = true;
        return r;
    }
    if (r.health <= 0.25f) r.message = health > 0.25f ? 13 : 0;            // cascade like 0x51d76c…: the first matching level decides
    else if (r.health <= 0.5f) r.message = health > 0.5f ? 12 : 0;
    else if (r.health <= 0.75f) r.message = health > 0.75f ? 11 : 0;
    else if (r.health < 1.f) r.message = health == 1.f ? 10 : 0;
    return r;
}

int system_hit(int system_damage, int hit_points, float armor, float modifier, int damage) {
    if (damage == 0) return system_damage;
    const int pts = ftol(double(damage) * double(armor * modifier) + 0.9999999);
    if (pts != 0 && system_damage < hit_points) system_damage = std::min(system_damage + pts, hit_points);
    return system_damage;
}

bool system_repair_tick(double now_ms, int repair_ms, double rate, double& start_ms, PowerNet::Sys& sys) {
    const float r = float(rate);
    if (r == 0.f) return false;
    const float period = float(repair_ms) / r;
    const float elapsed = float(now_ms - double(float(start_ms)));
    if (period > elapsed) return false;
    const int k = ftol(double(elapsed / period));
    start_ms = double(float(float(k) * period + float(start_ms)));
    if (sys.damage == 0) return true;
    sys.damage -= k;
    if (sys.damage > 0) return false;
    sys.damage = 0;
    sys.flags &= ~0x400u;
    return true;
}

// 0x51b070(array, count, prio): per resource +0xa0 = prio, its children (+0x4c/+0x54) recursively with prio + 100
static void set_msg_prio(const PowerNet& n, std::vector<int>& p, int r, int prio) {
    p[size_t(r)] = prio;
    for (const int c : n.res[size_t(r)].children) set_msg_prio(n, p, c, prio + 100);
}

std::vector<int> res_msg_prios(const PowerNet& n, const std::string& primary, const std::string& secondary) {
    std::vector<int> p(n.res.size(), 0);
    for (int r = 0; r < int(n.res.size()); ++r) set_msg_prio(n, p, r, 50);   // 0x518183: ship+0x328, count +0x32c
    auto one = [&](const std::string& name, int prio) { if (const int r = n.find(name); r >= 0) set_msg_prio(n, p, r, prio); };
    one("Hull", 3);           // 0x51819f: +0x35c
    one("Life Support", 3);   // 0x5181bb: +0x354
    one("Shields", 3);        // 0x5181d7: +0x358
    if (const int s = n.find("Shields"); s >= 0)
        for (const int c : n.res[size_t(s)].children) set_msg_prio(n, p, c, 4);   // 0x5181f2: children of +0x358
    one("Impulse", 5);        // 0x51820e: +0x344
    one("Warp", 5);           // 0x51822a: +0x348
    one(primary, 5);          // 0x518246: +0x33c (Name ship+0x118)
    one(secondary, 5);        // 0x518262: +0x340 (Name ship+0x14c)
    return p;
}

int res_msg_kind_prio(int kind) {
    if (kind < 0 || kind >= 17) return 100;   // 0x510de1
    switch (kind) {                          // 0x526c14–0x526c6d
    case 0: return 0x10000;
    case 2: return 25;
    case 3: return 5;
    case 5: return 0;
    case 10: return 20;
    case 11: return 15;
    case 12: return 10;
    case 13: return 1;
    default: return 90;
    }
}

} // namespace sfa::game
