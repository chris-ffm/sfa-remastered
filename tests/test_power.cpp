#include "data/shipdef.hpp"
#include "game/power.hpp"
#include "game/ship_systems.hpp"
#include "test.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace sfa;
using namespace sfa::game;
namespace fs = std::filesystem;

namespace {
PowerNet net(const std::string& shp) { return build_power_net(data::parse_shipdef(shp, "T")); }
int conn_of(const PowerNet& n, const std::string& res, size_t k = 0) { return n.res[size_t(n.find(res))].conns[k]; }
}

// All expected values below are computed by hand after the disassembly (function addresses in game/power.hpp).

TEST("Power: a resource draws its demand, when damaged demand/health up to the line limit (0x510a50, 0x511da0)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: A:actA:useA:damA:repA:5000:600:on\n"
                     "Primary: 800:A\n");
    const int a = n.find("A");
    CHECK(n.res[size_t(a)].online);
    CHECK(power_delivered(n, a) == 600 && n.gens[0].used == 600);
    CHECK(power_efficiency(n, a) == 1.0);
    res_change_health(n, a, -0.5);                 // demand 600 / 0.5 = 1200, line at most 800
    CHECK(power_request(n, a) == 1200);
    CHECK(power_delivered(n, a) == 800 && n.gens[0].used == 800);
    CHECK(power_efficiency(n, a) > 0.66 && power_efficiency(n, a) < 0.67);   // 0,5 / 600 · 800 = 0,667
    res_change_health(n, a, -0.5);                 // health 0: request 100000000, line stays at 800
    CHECK(power_request(n, a) == kPowerUnlimited && power_delivered(n, a) == 800);
    res_change_health(n, a, 2.0);                  // limited to 1.0, returns 200
    CHECK(n.res[size_t(a)].health == 1.f && power_delivered(n, a) == 600 && n.gens[0].used == 600);
}

TEST("Power: generator not enough: the later resource goes off again on switching on (0x511491, 0x50b7e0)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: A:a:u:d:r:5000:600:on\n"
                     "Resource: B:a:u:d:r:5000:600:on\n"
                     "Primary: 800:A\n"
                     "Primary: 800:B\n");
    const int a = n.find("A"), b = n.find("B");
    CHECK(n.res[size_t(a)].online && power_delivered(n, a) == 600);
    // B gets 400, reachable is 400 (free 0 + delivered 400) < demand 600 → off, power back
    CHECK(!n.res[size_t(b)].online && power_delivered(n, b) == 0);
    CHECK(n.gens[0].used == 600);
    CHECK(power_obtainable(n, b) == 400);          // free 400, nothing delivered, maximum 800
    res_deactivate(n, a);
    CHECK(n.gens[0].used == 0 && power_delivered(n, a) == 0);
    CHECK(res_activate(n, b) && power_delivered(n, b) == 600);
}

TEST("Power: generator damage lowers the effectiveness, deliveries in line order (0x51d6f0, 0x5124b0)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: A:a:u:d:r:5000:300:on\n"
                     "Resource: B:a:u:d:r:5000:300:on\n"
                     "Primary: 800:A\n"
                     "Primary: 800:B\n");
    const int a = n.find("A"), b = n.find("B");
    CHECK(n.gens[0].used == 600);
    gen_damage(n, 0, 50);                          // effectiveness 1 − 50 · 1 · 0.01 = 0.5
    CHECK(n.gens[0].eff == 0.5f);
    // A: draw 300/0.5 = 600, delivers 300; B: draw at most 1000 − 600 = 400, delivers 200; the balancing gets nothing more
    CHECK(power_delivered(n, a) == 300 && power_delivered(n, b) == 200);
    CHECK(n.gens[0].used == 1000);
    gen_damage(n, 0, 80);                          // lower limit 0
    CHECK(n.gens[0].eff == 0.f && power_delivered(n, a) == 0 && power_delivered(n, b) == 0);
}

TEST("Power: switching the line, limits of line and generator (0x511f30, 0x511ff0, 0x510a80)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: A:a:u:d:r:5000:500:on\n"
                     "Primary: 300:A\n"
                     "Primary: 900:A\n");
    const int a = n.find("A"), c0 = conn_of(n, "A", 0), c1 = conn_of(n, "A", 1);
    CHECK(n.conns[size_t(c0)].cur == 300 && n.conns[size_t(c1)].cur == 200);   // first line full, rest through the second
    CHECK(conn_activate(n, c0) == 5);
    CHECK(conn_deactivate(n, c0) == 0 && conn_deactivate(n, c0) == 6);
    CHECK(power_delivered(n, a) == 200 && n.gens[0].used == 200);               // switching off does not rebalance
    res_change_health(n, a, 0.0);
    CHECK(power_delivered(n, a) == 500 && n.conns[size_t(c1)].cur == 500);
}

TEST("Power: auxiliary power only for resources in repair, switching off gives everything back (0x4103a0, 0x410460)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Generator: Emergency Power:500:40:damageGenerator\n"
                     "Resource: A:a:u:d:r:5000:600:on\n"
                     "Resource: B:a:u:d:r:5000:200:on\n"
                     "Primary: 400:A\n"
                     "Primary: 400:B\n"
                     "Secondary: 400:A\n"
                     "Secondary: 400:B\n");
    const int a = n.find("A"), b = n.find("B");
    // A: primary line at most 400; reachable = free in the main generator 600 + delivered 400, limited to Σ maxima
    // both lines 800 ≥ demand 600 → stays on, undersupplied (effectiveness 400/600)
    CHECK(n.res[size_t(a)].online && power_delivered(n, a) == 400 && power_obtainable(n, a) == 800);
    CHECK(power_efficiency(n, a) > 0.66 && power_efficiency(n, a) < 0.67);
    CHECK(n.res[size_t(b)].online && power_delivered(n, b) == 200);
    CHECK(!emergency_on(n));                       // nobody under repair
    CHECK(!emergency_active(n));                   // 0x410510
    n.res[size_t(b)].repairing = true;
    res_change_health(n, b, -0.5);                 // demand 400: primary line 400
    CHECK(power_delivered(n, b) == 400);
    CHECK(emergency_on(n));                        // secondary line of B on: nothing missing any more, delivers 0
    CHECK(n.conns[size_t(conn_of(n, "B", 1))].active && n.conns[size_t(conn_of(n, "B", 1))].cur == 0);
    CHECK(emergency_active(n));
    CHECK(emergency_off(n) && !n.conns[size_t(conn_of(n, "B", 1))].active && n.gens[1].used == 0);
    CHECK(!emergency_off(n) && !emergency_active(n));
}

TEST("Power: sub resources are switched on with the parent resource (0x5114be, 0x511026)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: S:a:u:d:r:500:0:on\n"
                     "Resource: S1(S):a:u:d::0:200:off\n"
                     "Primary: 300:S1\n");
    const int s = n.find("S"), s1 = n.find("S1");
    CHECK(n.res[size_t(s)].online && n.res[size_t(s1)].online);   // S has demand 0 → online, switches S1 on too
    CHECK(power_delivered(n, s1) == 200);
    res_deactivate(n, s);
    CHECK(!n.res[size_t(s1)].online && n.gens[0].used == 0);
    CHECK(res_activate(n, s1) && n.res[size_t(s)].online);         // S1 activates the parent resource first
}

TEST("Power: flag 8 (0x51d440) – own flag 8 or an ancestor online or with flag 8; switching on clears it (0x5114d4)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: S:a:u:d:r:500:0:on\n"
                     "Resource: S1(S):a:u:d::0:200:off\n"
                     "Primary: 300:S1\n");
    const int s = n.find("S"), s1 = n.find("S1");
    res_deactivate(n, s);
    CHECK(!res_flag8_or_parent_online(n, s) && !res_flag8_or_parent_online(n, s1));   // no parents, nothing online
    n.res[size_t(s)].held = true;
    CHECK(res_flag8_or_parent_online(n, s) && res_flag8_or_parent_online(n, s1));     // own flag 8 or that of the parents
    CHECK(res_activate(n, s) && !n.res[size_t(s)].held);                              // switched on successfully → flag 8 gone
    res_deactivate(n, s1);
    CHECK(res_flag8_or_parent_online(n, s1));                                         // parents online
}

TEST("Power: Enterprise after loading (only with game data)") {
    const fs::path p = "gamefiles/cd1-data/SHIPS/ENT/ENT.SHP";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    PowerNet n = build_power_net(data::parse_shipdef(ss.str(), "ENT"));
    CHECK(n.gens.size() == 2 && n.gens[0].max == 14500 && n.gens[1].max == 6000);
    // switched on: 6 shield segments · 500 + impulse 500 + sensors 500 + comm 250 + life support 500 + 2 photon tubes · 1000
    // + 4 phaser banks · 500 = 8750; warp and tractor beam are \"off\"
    CHECK(n.gens[0].used == 8750);
    CHECK(!n.res[size_t(n.find("Warp"))].online && power_delivered(n, n.find("Warp")) == 0);
    // 0x518d5a → 0x512339 → 0x511a70: \"off\" resources too start with flag 1 and allocation +0x30 = +0x34 (demand)
    CHECK(n.res[size_t(n.find("Warp"))].alloc == n.res[size_t(n.find("Warp"))].need_base);
    CHECK(!n.res[size_t(n.find("Tractor Beam"))].online && power_delivered(n, n.find("Tractor Beam")) == 0);
    CHECK(n.res[size_t(n.find("Tractor Beam"))].alloc == 1000);
    CHECK(n.res[size_t(n.find("ShieldFore"))].online && power_delivered(n, n.find("ShieldFore")) == 500);
    CHECK(power_efficiency(n, n.find("Phaser Bank 1")) == 1.0);
    CHECK(n.gens[1].used == 0);
}

TEST("Power: allocation above the demand, oversupply, 0 switches off, > 0 on again (0x50b980, 0x510b30, 0x510a10)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: A:a:u:d:r:5000:300:on\n"
                     "Primary: 800:A\n");
    const int a = n.find("A");
    CHECK(n.res[size_t(a)].alloc == 300 && power_alloc_max(n, a) == 800);
    power_set_alloc(n, a, 600);                    // demand 600, effectiveness demand of 300 · 600 delivered: e = 2
    CHECK(n.res[size_t(a)].need == 600 && power_delivered(n, a) == 600);
    CHECK(power_efficiency(n, a) > 1.1561 && power_efficiency(n, a) < 1.1562);   // (√(1600·2 − 1500) + 190) · 0,005
    power_set_alloc(n, a, 2000);                   // at most Σ maxima of the active lines
    CHECK(n.res[size_t(a)].need == 800 && power_delivered(n, a) == 800);
    power_set_alloc(n, a, 0);                      // 0: off (demand per .SHP ≠ 0)
    CHECK(!n.res[size_t(a)].online && power_delivered(n, a) == 0 && n.gens[0].used == 0);
    power_set_alloc(n, a, 300);                    // on again: 300 ≤ 1 · min(800, 1000 free)
    CHECK(n.res[size_t(a)].online && power_delivered(n, a) == 300);
}

TEST("Power: allocation and system value with sub resources (0x50b980, 0x50b900)") {
    PowerNet n = net("Generator: Main Power:2000:40:damageGenerator\n"
                     "Resource: S:a:u:d:r:500:0:on\n"
                     "Resource: S1(S):a:u:d::0:200:on\n"
                     "Resource: S2(S):a:u:d::0:200:on\n"
                     "Primary: 1000:S1\n"
                     "Primary: 1000:S2\n");
    const int s = n.find("S"), s1 = n.find("S1"), s2 = n.find("S2");
    power_set_alloc(n, s, 400);
    CHECK(n.res[size_t(s1)].need == 400 && n.res[size_t(s2)].need == 400 && n.gens[0].used == 800);
    power_set_alloc(n, s, 200);
    CHECK(power_system_value(n, s) == 1.0);
    res_change_health(n, s2, -0.5);                // S2: request 400, delivered 400 → e = 0.5/200 · 400 = 1
    CHECK(power_delivered(n, s2) == 400 && power_system_value(n, s) == 1.0);
    n.gens[0].max = 600;                           // generator short: redistribute through the effectiveness (Δ 0)
    gen_change_eff(n, 0, 0.0);
    // S1 keeps 200, S2 gets 400 → together 600; both fully effective
    CHECK(power_delivered(n, s1) == 200 && power_delivered(n, s2) == 400);
    res_deactivate(n, s1);
    CHECK(power_system_value(n, s) == 0.5);         // (0 + 1) / 2
}

TEST("Science: value of the percent line – system value 0x50b900, hull only through DeathCondition (0x505330), impulse health (0x5049e2)") {
    PowerNet n = net("Generator: Main Power:2000:40:damageGenerator\n"
                     "Resource: S:a:u:d:r:500:0:on\n"
                     "Resource: S1(S):a:u:d::0:200:on\n"
                     "Resource: S2(S):a:u:d::0:200:on\n"
                     "Primary: 1000:S1\n"
                     "Primary: 1000:S2\n");
    const int s = n.find("S"), s1 = n.find("S1"), s2 = n.find("S2");
    power_set_alloc(n, s, 200);
    res_deactivate(n, s1);
    CHECK(science_percent_value(n, s, "sensors") == 0.5);   // 0x50b900: (0 + 1) / 2
    CHECK(science_percent_value(n, s, "hull") == 0.5);      // without DeathCondition child: 0x50b900 of the resource
    n.res[size_t(s2)].dflags |= 0x200u;
    CHECK(science_percent_value(n, s, "hull") == 1.0);      // only S2 counts
    n.res[size_t(s1)].dflags |= 0x200u;
    CHECK(science_percent_value(n, s, "hull") == 0.5);
    n.res[size_t(s1)].health = 0.25f;
    n.res[size_t(s1)].need = 0;
    CHECK(science_percent_value(n, s1, "impulse") == 1.0);  // demand 0: 1
    n.res[size_t(s1)].need = 100;
    CHECK(science_percent_value(n, s1, "impulse") == 0.25); // otherwise health +0x3c
}

TEST("Power: impulse drive: speed costs power, damage lowers the maximum speed (0x52ae10, 0x52ae80, 0x52af40; only with game data)") {
    const fs::path p = "gamefiles/cd1-data/SHIPS/ENT/ENT.SHP";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const data::ShipDef d = data::parse_shipdef(ss.str(), "ENT");
    PowerNet n = build_power_net(d);
    const int imp = n.find("Impulse");
    CHECK(impulse_cap(n, imp) == 3000);                     // delivered 500 + min(reserve 2500, free 14500 − 8750)
    CHECK(impulse_max_speed(n, imp, d.max_velocity) == 30.0);   // 2000 ≤ 3000: full speed
    auto near = [](double a, double b) { return a > b - 1e-4 && a < b + 1e-4; };   // 0.0005 is float (0.000500000024)
    CHECK(near(impulse_set_speed(n, imp, d.max_velocity, 15.0), 15.0));   // demand 15 · 2000 / 30 = 1000
    CHECK(power_delivered(n, imp) == 1000 && n.res[size_t(imp)].alloc == 1000);
    CHECK(near(impulse_set_speed(n, imp, d.max_velocity, 99.0), 30.0));   // limited to maxVelocity, demand 2000
    CHECK(power_delivered(n, imp) == 2000);
    // 0x4e0e10: demand without allocation: 15 · 2000 / (1 · 30) = 1000; limited above maxVelocity → 2000
    CHECK(impulse_need(n, imp, d.max_velocity, 15.0) == 1000 && impulse_need(n, imp, d.max_velocity, 99.0) == 2000);
    CHECK(impulse_need(n, imp, d.max_velocity, 10.0) == 666);   // ftol(666.67) truncates
    CHECK(impulse_need(n, -1, d.max_velocity, 15.0) == 0);
    impulse_set_speed(n, imp, d.max_velocity, 15.0);
    res_change_health(n, imp, -0.5);                        // request 1000/0.5 = 2000
    // maximum speed: 2000/0.5 = 4000, limited to cap = 2000 + min(1000, 14500 − 10750) = 3000 → 3000 · 0.5 = 1500 → 1500 · 30 · 0.0005
    CHECK(impulse_max_speed(n, imp, d.max_velocity) > 22.49 && impulse_max_speed(n, imp, d.max_velocity) < 22.51);
    // 0x4e0e10 at health 0.5: 15 · 2000 / (0.5 · 30) = 2000; 30 → 4000, limited to impulse_cap 3000
    CHECK(impulse_need(n, imp, d.max_velocity, 15.0) == 2000 && impulse_cap(n, imp) == 3000 && impulse_need(n, imp, d.max_velocity, 30.0) == 3000);
    // warp: occupied 8750 − 500 + 2000 (impulse 1000 / 0.5) = 10250; limit = min(line 8000, free 4250) → 1 + 1750 · 0.002
    CHECK(near(warp_factor(n, n.find("Warp")), 4.5));
    impulse_set_speed(n, imp, d.max_velocity, 0.0);         // impulse gives everything up: free 14500 − 8250 = 6250 → 1 + 3750 · 0.002
    CHECK(near(warp_factor(n, n.find("Warp")), 8.5));
    // Warpablauf (0x53f6f0, 0x540510, 0x5407f0, 0x52b610)
    const int w = n.find("Warp");
    float desired = warp_set_desired(n, w, 5.0);
    CHECK(near(desired, 5.0));                              // P = 2500 + 2000 → 1 + 2000 · 1 · 0,002
    CHECK(near(warp_set_desired(n, w, 12.0), 8.5));         // limited to the reachable
    CHECK(near(warp_set_desired(n, w, 0.5), 1.0));
    CHECK(warp_need(n, w, 5.f) == 5000 && warp_need(n, w, 0.5f) == 2500);
    CHECK(warp_engage(n, w, desired).result == 0);          // warp is off (M_DEFAULT_NOTON)
    CHECK(res_activate(n, w));
    const int alloc0 = n.res[size_t(w)].alloc, need0 = n.res[size_t(w)].need;
    const auto j = warp_engage(n, w, desired);
    CHECK(j.result == 1 && near(j.factor, 5.0) && n.res[size_t(w)].alloc == 5000);
    warp_restore(n, w, j);
    CHECK(n.res[size_t(w)].alloc == alloc0 && n.res[size_t(w)].need == need0);
    float big = 9.95f;
    CHECK(near(warp_effective(n, w, big), warp_factor(n, w)));   // above the reachable
    res_deactivate(n, w);
    res_deactivate(n, imp);
    CHECK(impulse_max_speed(n, imp, d.max_velocity) == 0.0 && impulse_set_speed(n, imp, d.max_velocity, 10.0) == 0.0);
}

TEST("Power: shield penetration by effectiveness (0x46ef40, 0x52d9a0)") {
    CHECK(shot_damage(80, 1.0) == 80);
    CHECK(shot_damage(80, 0.5) == 40);
    CHECK(shield_pierce(100, 1.0, 1.0, 0) == 7);      // k = 2: 3 · 100 · 2 · 0,0125 = 7,5 → 7
    CHECK(shield_pierce(100, 1.0, 1.2, 0) == 0);      // k = −20/10 + 2 = 0
    CHECK(shield_pierce(100, 1.0, 0.5, 0) == 70);     // k = 50/10 + 2 = 7: 8 · 100 · 7 · 0,0125 = 70
    CHECK(shield_pierce(100, 1.0, 0.0, 0) == 100);    // k = 12: 156 · 1.25 > 100 → limited
    CHECK(shield_pierce(100, 1.0, 1.0, 2) == 25);     // k = 4: 5 · 4 · 1,25 = 25
    CHECK(shield_pierce(100, 1.0, 1.0, 255) == 100);  // \"-1\" as byte: unsigned, penetrates fully
    CHECK(shield_pierce(100, 0.95, 1.0, 0) == 7);     // 0.95f · 100 = 94.99… → 94; (94 − 100)/10 = 0 (towards 0) → k = 2
}

TEST("Plasma torpedo: lifetime and damage decay (0x518420, 0x5180ad, 0x52ed60)") {
    CHECK(torpedo_life_ms(160, 28.0) == 5714);       // ROM1/ROMH: 160 / 28 · 1000
    CHECK(torpedo_life_ms(60, 3.0) == 20000);        // GRNL
    CHECK(torpedo_damage(160, 5714, 0) == 160);      // 160 · 5715 / 5714 → 160
    CHECK(torpedo_damage(160, 5714, 2857) == 80);    // 160 · 2858 / 5714 = 80,03
    CHECK(torpedo_damage(160, 5714, 5713) == 0);     // 160 · 2 / 5714
    CHECK(torpedo_damage(160, 5714, 5714) == -1);    // lifetime over: explosion
}

TEST("Torpedo without decay rate: lifetime = flight time up to 6000 (0x510480, 0x47b570)") {
    auto near = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    CHECK(near(travel_time(100, 10, 50, 0), 10));                 // a = 0: d / v0
    CHECK(near(travel_time(30, 0, 100, 60), 1));                  // before vmax: sqrt(2ad)/a
    // setting 200/60: t1 = 150/60 = 2.5 s, d1 = 312.5; t = 5687.5/200 + 2.5 = 30.9375 s
    CHECK(torpedo_flight_life_ms(kSecondaryVelocityDefault, kSecondaryAccelerationDefault) == 30937);
    // 45/3 (ROM1 without rate): t1 = 11.25, d1 = 316.40625, t = 137.5520833 s
    CHECK(torpedo_flight_life_ms(45, 3) == 137552);
    // ship: values after 0x51b0b0 (Velocity · 20, Acceleration · 400): 4000/24000 → t1 = 3000/24000 = 0.125 s, d1 = 312.5,
    // t = 5687,5/4000 + 0,125 = 1,546875 s; 900/1200 (ROM1) → t1 = 0,5625, d1 = 316,40625, t = 6,8775 s
    sfa::data::ShipDef d;
    d.secondary_damage = 160;
    CHECK(torpedo_life_for(d) == 1546);
    d.other["secondaryvelocity"] = "45.000000";
    d.other["secondaryacceleration"] = "3.000000";
    CHECK(torpedo_life_for(d) == 6877);
    d.other["secondarydissipationrate"] = "28";   // overwritten by the last 0x510480 (0x51b111)
    CHECK(torpedo_life_for(d) == 6877);
}

TEST("Hit on resource and system (0x51d720, 0x51ce40)") {
    auto h = resource_hit(1.f, 1.f, 1.f, 10);                     // 1 − 0,1
    CHECK(std::fabs(h.health - 0.9f) < 1e-6 && !h.destroyed && h.message == 10);
    h = resource_hit(0.9f, 1.f, 1.f, 20);                         // 0.7: below 0.75
    CHECK(h.message == 11);
    h = resource_hit(0.7f, 1.f, 1.f, 10);                         // 0.6: no new level
    CHECK(h.message == 0);
    h = resource_hit(0.6f, 2.f, 1.f, 20);                         // ArmorRating 2: −0.4 → 0.2 (across two levels: only 13)
    CHECK(h.message == 13);
    h = resource_hit(0.2f, 1.f, 1.f, 20);                         // ≤ 0.01 → destroyed (0.2f − 0.19 would be just above)
    CHECK(h.destroyed && h.health == 0.f);
    h = resource_hit(0.5f, 1.f, 0.f, 50);                         // modifier 0: invulnerable
    CHECK(h.health == 0.5f && h.message == 0);
    CHECK(system_hit(0, 100, 1.f, 1.f, 10) == 10);
    CHECK(system_hit(0, 100, 0.5f, 1.f, 3) == 2);                 // 1.5 + 0.9999999 → 2 (round up)
    CHECK(system_hit(95, 100, 1.f, 1.f, 10) == 100);              // limited to hit points
    CHECK(system_hit(100, 100, 1.f, 1.f, 10) == 100);
    CHECK(system_hit(0, 100, 0.f, 1.f, 10) == 0);
}

TEST("Alert levels: list flags on resource and direct sub resources, lock, switching plan, activation times (0x51abd0, 0x510fc0, 0x52b4d0, 0x5122c6)") {
    PowerNet n = net("Generator: Main Power:10000:40:damageGenerator\n"
                     "Resource: Shields:a:u:d:r:5000:0:on\n"
                     "Resource: ShieldFore(Shields):a:u:d:r:5000:500:on\n"
                     "Resource: Phasers:a:u:d:r:5000:500:on\n"
                     "Resource: Impulse:a:u:d:r:5000:500:on\n"
                     "Resource: Warp:a:u:d:r:5000:500:off\n"
                     "Resource: Sensors:a:u:d:r:5000:500:on\n"
                     "Primary: 800:ShieldFore\nPrimary: 800:Phasers\nPrimary: 3000:Impulse\nPrimary: 3000:Warp\nPrimary: 800:Sensors\n"
                     "RedAlert: Shields\nRedAlert: Phasers\nYellowAlert: Shields\n"
                     "ActivateTime: Sensors:250\n");
    const int sh = n.find("Shields"), sf = n.find("ShieldFore"), ph = n.find("Phasers"), se = n.find("Sensors");
    CHECK(n.res[size_t(sh)].alert == 0x30000 && n.res[size_t(sf)].alert == 0x30000);   // child inherits the flags of the list line
    CHECK(n.res[size_t(ph)].alert == 0x10000 && n.res[size_t(se)].alert == 0);
    CHECK(n.res[size_t(n.find("Impulse"))].activate_ms == 0 && n.res[size_t(n.find("Warp"))].activate_ms == 3000);
    CHECK(n.res[size_t(sh)].activate_ms == 1000 && n.res[size_t(se)].activate_ms == 250);
    CHECK(alert_lock(n, ph, kAlertYellow) == 15);   // listed for red only: locked at yellow
    CHECK(alert_lock(n, ph, kAlertGreen) == 16);
    CHECK(alert_lock(n, ph, kAlertRed) == 0);
    CHECK(alert_lock(n, se, kAlertGreen) == 0);     // unlisted: never locked
    CHECK(alert_lock(n, ph, 0) == 0);               // no level chosen
    const auto green = alert_plan(n, kAlertGreen);  // everything listed off, in grid order
    CHECK(green.size() == 3 && green[0] == std::make_pair(sh, false) && green[1] == std::make_pair(sf, false) && green[2] == std::make_pair(ph, false));
    const auto yellow = alert_plan(n, kAlertYellow);
    CHECK(yellow.size() == 3 && yellow[0].second && yellow[1].second && !yellow[2].second);
    const auto red = alert_plan(n, kAlertRed);
    CHECK(red.size() == 3 && red[0].second && red[1].second && red[2].second);
}

TEST("Message priority per resource (0x518175 through 0x51b070) and per event kind (0x510dd0, table 0x526c14)") {
    PowerNet n = net("Generator: Main Power:1000:40:damageGenerator\n"
                     "Resource: Hull:a:u:d:r:5000:0:on\n"
                     "Resource: Life Support:a:u:d:r:5000:0:on\n"
                     "Resource: Shields:a:u:d:r:5000:0:on\n"
                     "Resource: ShieldFore(Shields):a:u:d:r:5000:0:on\n"
                     "Resource: Impulse:a:u:d:r:5000:0:on\n"
                     "Resource: Warp:a:u:d:r:5000:0:on\n"
                     "Resource: Phasers:a:u:d:r:5000:0:on\n"
                     "Resource: Phaser Bank(Phasers):a:u:d:r:5000:0:on\n"
                     "Resource: Torpedoes:a:u:d:r:5000:0:on\n"
                     "Resource: Sensors:a:u:d:r:5000:0:on\n"
                     "Resource: Sensor Dish(Sensors):a:u:d:r:5000:0:on\n");
    const std::vector<int> p = res_msg_prios(n, "Phasers", "Torpedoes");
    auto at = [&](const char* r) { return p[size_t(n.find(r))]; };
    CHECK(at("Hull") == 3 && at("Life Support") == 3 && at("Shields") == 3);
    CHECK(at("ShieldFore") == 4);                     // 0x5181f2: children of Shields separately to 4 (not 103)
    CHECK(at("Impulse") == 5 && at("Warp") == 5);
    CHECK(at("Phasers") == 5 && at("Phaser Bank") == 105);   // weapon 5, its child recursively + 100
    CHECK(at("Torpedoes") == 5);
    CHECK(at("Sensors") == 50 && at("Sensor Dish") == 50);   // 0x518183: all 50; the child stands later in the array and overwrites its 150 with 50 again
    CHECK(res_msg_kind_prio(0) == 0x10000 && res_msg_kind_prio(1) == 90 && res_msg_kind_prio(2) == 25 && res_msg_kind_prio(3) == 5);
    CHECK(res_msg_kind_prio(5) == 0 && res_msg_kind_prio(10) == 20 && res_msg_kind_prio(11) == 15 && res_msg_kind_prio(12) == 10);
    CHECK(res_msg_kind_prio(13) == 1 && res_msg_kind_prio(16) == 90 && res_msg_kind_prio(17) == 100);
}

TEST("Power: close to death 0x4c4c60: DeathCondition resource ≤ 0.1, child ≤ 0.15, system damage ≥ 0.9 · hit points") {
    PowerNet n;
    n.res.resize(3);
    n.res[0].name = "Hull Body"; n.res[0].dflags = 0x200; n.res[0].children = {1};
    n.res[1].name = "Kind"; n.res[1].parent = 0; n.res[1].dflags = 0x200;
    n.res[2].name = "Ohne"; n.res[2].health = 0.f;               // without DeathCondition it does not count
    n.systems.resize(1);
    n.systems[0].hit_points = 10; n.systems[0].flags = 0x200;
    CHECK(!near_death(n));
    n.res[0].health = 0.11f; CHECK(!near_death(n));
    n.res[0].health = 0.1f;  CHECK(!near_death(n));              // float 0.1 > double 0.1 [0x5a6e98] (fld DWORD against QWORD)
    n.res[0].health = 0.09f; CHECK(near_death(n));
    n.res[0].health = 1.f;
    n.res[1].health = 0.16f; CHECK(!near_death(n));
    n.res[1].health = 0.15f; CHECK(!near_death(n));              // float 0,15 > double 0,15 [0x5a6f18]
    n.res[1].health = 0.14f; CHECK(near_death(n));
    n.res[1].health = 1.f;
    n.systems[0].damage = 8; CHECK(!near_death(n));
    n.systems[0].damage = 9; CHECK(near_death(n));               // 9 ≥ 10 · 0,9 ([0x5a6f20])
    n.systems[0].flags = 0;  CHECK(!near_death(n));
}
