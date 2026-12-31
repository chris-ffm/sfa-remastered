#include "data/shipdef.hpp"
#include "game/combat.hpp"
#include "game/damage.hpp"
#include "test.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace sfa;
using namespace sfa::game;

// Expected values by hand after the original (0x51d720, 0x511b40, 0x52b060, 0x51b740, 0x46ef40).
namespace {
const char* kShip =
    "Generator: Main Power:10000:40:damageGenerator\n"
    "Resource: Hull Body:a:u:d:r:5000:0:on\n"
    "Resource: Disabler:a:u:d:r:5000:0:on\n"
    "Resource: Phasers:a:u:d:r:5000:0:on\n"
    "Resource: Phaser 1(Phasers):a:u:d:r:5000:500:on\n"
    "Resource: Shields:a:u:d:r:5000:0:on\n"
    "Resource: ShieldFore(Shields):a:u:d:r:0:500:on\n"
    "Primary: 800:Phaser 1\nPrimary: 800:ShieldFore\n"
    "DamageModifier: Hull Body: .25\n"
    "Disable: Disabler\nDisableWithShip: Phasers\n"
    "DeathCondition:(Disabler)\nDeathCondition:(Hull Body)\n"
    "ImmuneNormal: Disabler\nImmunePhaser: Phasers\n";
PowerNet ship() { return build_power_net(data::parse_shipdef(kShip, "T")); }
float hp(const PowerNet& n, const char* r) { return n.res[size_t(n.find(r))].health; }
}

TEST("Damage: ArmorRating (0x518730) and nameless DamageModifier (0x518810) both multiply, only the last DeathCondition counts (0x51a770)") {
    const auto d = data::parse_shipdef("ArmorRating: 2\nDamageModifier: 3.33\nDamageModifier: Hull Body: .25\n", "T");
    CHECK(std::fabs(d.armor_rating - 6.66) < 1e-9 && d.damage_modifier.count("Hull Body") == 1 && d.damage_modifier.size() == 1);
    // reverse order as in BOP.SHP / GRIS.SHP / REL.SHP: DamageModifier first, ArmorRating after → product, no overwriting
    const auto bop_synth = data::parse_shipdef("DamageModifier: 3\nArmorRating: 0.9\n", "BOP");
    CHECK(std::fabs(bop_synth.armor_rating - 2.7) < 1e-9);
    if (std::filesystem::exists("gamefiles/cd1-data/SHIPS/BOP.SHP")) {
        auto load = [](const char* path, const char* id) {
            std::ifstream f(path);
            std::ostringstream ss;
            ss << f.rdbuf();
            return data::parse_shipdef(ss.str(), id);
        };
        CHECK(std::fabs(load("gamefiles/cd1-data/SHIPS/BOP.SHP", "BOP").armor_rating - 2.7) < 1e-6);
        CHECK(std::fabs(load("gamefiles/cd1-data/SHIPS/GRIS.SHP", "GRIS").armor_rating - 2.25) < 1e-6);
        CHECK(std::fabs(load("gamefiles/cd1-data/SHIPS/REL.SHP", "REL").armor_rating - 2.0) < 1e-6);
        CHECK(std::fabs(load("gamefiles/cd1-data/SHIPS/ENT.SHP", "ENT").armor_rating - 1.0) < 1e-6);
    }
    const PowerNet n = ship();
    CHECK((n.res[size_t(n.find("Hull Body"))].dflags & kResDeath) && !(n.res[size_t(n.find("Disabler"))].dflags & kResDeath));
    CHECK(n.res[size_t(n.find("Hull Body"))].damage_mod == 0.25f);
}

TEST("Damage: a zone hits every resource with full damage, immunity per mode and weapon, report levels (0x51b740, 0x51d720)") {
    PowerNet n = ship();
    DamageOutcome o;
    hit_zone(n, 1.f, {{"hull body", "disabler", "phasers"}, {}}, 40, HitMode::Normal, WeaponKind::Phaser, false, o);
    CHECK(std::fabs(hp(n, "Hull Body") - 0.9f) < 1e-6);   // 1 · 0,25 · 40 · 0,01
    CHECK(hp(n, "Disabler") == 1.f);                        // ImmuneNormal
    CHECK(hp(n, "Phasers") == 1.f);                         // ImmunePhaser
    CHECK(o.msgs.size() == 1 && o.msgs[0].kind == 10);      // INITIAL_DAMAGE
    CHECK(o.repair.size() == 1 && o.repair[0] == n.find("Hull Body"));
    hit_zone(n, 1.f, {{"phasers"}, {}}, 40, HitMode::Normal, WeaponKind::Photon, false, o);
    CHECK(std::fabs(hp(n, "Phasers") - 0.6f) < 1e-6);
    CHECK(!o.ship_destroyed);
}

TEST("Damage: DeathCondition at 0 destroys the ship, in disable mode disabled; disable resource disables (0x511b40, 0x52b060)") {
    PowerNet n = ship();
    DamageOutcome o;
    hit_zone(n, 1.f, {{"hull body"}, {}}, 400, HitMode::Normal, WeaponKind::Photon, false, o);   // 400 · 0,25 · 0,01 = 1
    CHECK(hp(n, "Hull Body") == 0.f && n.res[size_t(n.find("Hull Body"))].destroyed);
    CHECK(o.ship_destroyed && !o.ship_disabled);
    CHECK(o.msgs.size() == 1 && o.msgs[0].kind == 3);       // M_DEFAULT_DAMAGED
    PowerNet m = ship();
    DamageOutcome p;
    hit_zone(m, 1.f, {{"disabler"}, {}}, 100, HitMode::Disable, WeaponKind::Phaser, false, p);
    CHECK(p.ship_disabled && p.repair_rate_disabled && !p.ship_destroyed);
    CHECK(hp(m, "Phasers") == 0.f && hp(m, "Phaser 1") == 0.f && !m.res[size_t(m.find("Phaser 1"))].online);   // DisableWithShip including the subresource
    CHECK(hp(m, "Hull Body") == 1.f);
}

TEST("Damage: shield way – penetration to shields and hull, segment full damage; offline segment lets all through (0x46ef40)") {
    PowerNet n = ship();
    DamageOutcome o;
    const data::DamageAreas::Zone zone{{"hull body"}, {}};
    const int seg = n.find("ShieldFore");
    // segment online, effectiveness 1: k = (100 − 100)/10 + 0 + 2 = 2 → ftol(3 · 100 · 2 · 0.0125) = 7
    hit_shielded(n, 1.f, seg, 100, 1.0, 0, HitMode::Normal, WeaponKind::Phaser, &zone, false, o);
    CHECK(std::fabs(hp(n, "Shields") - 0.93f) < 1e-6);
    CHECK(std::fabs(hp(n, "Hull Body") - (1.f - 0.0175f)) < 1e-6);
    CHECK(hp(n, "ShieldFore") == 0.f);                      // 100 · 0,01 = 1
    PowerNet m = ship();
    DamageOutcome p;
    res_deactivate(m, m.find("ShieldFore"));                // efficiency 0: k = 12 → penetration = full damage
    hit_shielded(m, 1.f, m.find("ShieldFore"), 100, 1.0, 0, HitMode::Normal, WeaponKind::Phaser, &zone, false, p);
    CHECK(std::fabs(hp(m, "Hull Body") - 0.75f) < 1e-6);
    CHECK(hp(m, "Shields") == 0.f);
}

TEST("Reloading: recharge of the weapon after PrimaryName/SecondaryName, last line counts, without line 0, factor divides (0x5187b0, 0x51bd25)") {
    const auto d = data::parse_shipdef("PrimaryName: Disruptors\nSecondaryName: Plasma\nRecharge: Disruptors: 1750\nRecharge: Disruptors: 2000\n"
                                       "Recharge: Phasers: 500\n", "T");
    CHECK(weapon_reload_ms(d, false) == 2000.0);
    CHECK(weapon_reload_ms(d, true) == 0.0);
    CHECK(weapon_reload_ms(d, false, 2.0) == 1000.0);
    CHECK(weapon_reload_ms(d, false, 0.0) == -1.0);
}

TEST("Damage: systems of the zone – points rounded up, capped at the hit points, *Name modifier, *DeathCondition (0x51ce40, 0x519230)") {
    auto d = data::parse_shipdef(std::string(kShip) + "System: Navigation:100:doNav:damNav:repairNav:5000:(Shields)\n"
                                 "System: Helm:20:doHelm:damHelm:repairHelm:5000:(Phasers)\n"
                                 "DamageModifier: *Helm: .5\nDeathCondition:(*Helm)\n", "T");
    PowerNet n = build_power_net(d);
    CHECK(n.systems.size() == 2 && n.systems[0].hit_points == 100 && n.systems[0].damage_mod == 1.f && n.systems[1].damage_mod == 0.5f);
    CHECK(!(n.res[size_t(n.find("Hull Body"))].dflags & kResDeath));   // last DeathCondition line counts
    DamageOutcome o;
    hit_zone(n, 1.5f, {{}, {"navigation", "helm"}}, 7, HitMode::Normal, WeaponKind::Phaser, false, o);
    CHECK(n.systems[0].damage == 11);                       // ftol(7 · 1,5 · 1 + 0,9999999) = 11
    CHECK(n.systems[1].damage == 6);                        // ftol(7 · 1,5 · 0,5 + 0,9999999) = 6
    CHECK(o.system_repair.size() == 2 && !o.ship_destroyed);
    hit_zone(n, 1.5f, {{}, {"helm"}}, 100, HitMode::Normal, WeaponKind::Phaser, false, o);
    CHECK(n.systems[1].damage == 20 && (n.systems[1].flags & 0x400) && o.ship_destroyed);
}

TEST("System repair (0x51d030): one point per period repair time/rate, start advances, done at 0; rate 0 does not repair") {
    PowerNet::Sys y;
    y.damage = 3; y.flags = 0x400;
    double start = 1000;
    CHECK(!system_repair_tick(5999, 5000, 1.0, start, y) && y.damage == 3);
    CHECK(!system_repair_tick(11000, 5000, 1.0, start, y) && y.damage == 1 && start == 11000);   // 2 periods
    CHECK(!system_repair_tick(20000, 5000, 0.0, start, y) && y.damage == 1);
    CHECK(system_repair_tick(13500, 5000, 2.0, start, y) && y.damage == 0 && !(y.flags & 0x400));
    const auto d = data::parse_shipdef("System: Navigation:100:doNav:damNav:repairNav:200:(Shields)\nSystem: X:50:a:b:fixIt:5000:()\n", "T");
    const PowerNet n = build_power_net(d);
    CHECK(n.systems[0].repairable && n.systems[0].repair_ms == 500 && !n.systems[1].repairable);
}

TEST("Damage: destroying switches off through the switch off way of the caller (0x511b4d = 0x510e60), without it only the grid") {
    PowerNet n = ship();
    DamageOutcome o;
    std::vector<int> off;
    o.off = [&](int r) { off.push_back(r); };                 // e.g. act… refuses: stays online
    const int r = n.find("Phaser 1");
    destroy_resource(n, r, false, o);
    CHECK(off.size() == 1 && off[0] == r && n.res[size_t(r)].online && n.res[size_t(r)].destroyed);
    CHECK(o.msgs.size() == 1 && o.msgs[0].kind == 3);
    PowerNet m = ship();
    DamageOutcome p;
    destroy_resource(m, r, false, p);
    CHECK(!m.res[size_t(r)].online);
}

TEST("Damage: destroying sets flag 8 only while running (0x511b52), destroying a second time returns at once (0x511b5b)") {
    PowerNet n = ship();
    const int r = n.find("Phaser 1"), d = n.find("Disabler");
    n.res[size_t(d)].online = false;
    DamageOutcome o;
    destroy_resource(n, r, false, o);
    destroy_resource(n, d, false, o);
    CHECK(n.res[size_t(r)].held && !n.res[size_t(d)].held);
    CHECK(o.ship_disabled);
    DamageOutcome p;
    destroy_resource(n, d, false, p);
    CHECK(p.msgs.empty() && !p.ship_disabled && p.repair_rate_factor == 1.0);
}

TEST("Restoring (0x511a70): flag 1, allocation = demand; a disable resource ends the disabling only if no other 0x82000 resource is destroyed") {
    PowerNet n = ship();
    DamageOutcome o;
    disable_ship(n, o);
    const int d = n.find("Disabler"), ph = n.find("Phasers");
    CHECK(n.res[size_t(d)].destroyed && n.res[size_t(ph)].destroyed);
    CHECK(restore_resource(n, d) == Restore::RateUp);          // Phasers (DisableWithShip) still destroyed
    CHECK(!n.res[size_t(d)].destroyed && n.res[size_t(d)].alloc == n.res[size_t(d)].need);
    CHECK(restore_resource(n, d) == Restore::AlreadyIntact);
    CHECK(restore_resource(n, ph) == Restore::Restored);       // without flag 0x2000 no disable check
    PowerNet m = ship();
    DamageOutcome p;
    disable_ship(m, p);
    CHECK(restore_resource(m, ph) == Restore::Restored);
    CHECK(restore_resource(m, d) == Restore::Undisable);       // 0x52b020
}

TEST("damResSensors 0x51dfd0: failure online → offline reports the loss of target after the blowups before, otherwise not") {
    const auto def = data::parse_shipdef(
        "Generator: Main Power:10000:40:damageGenerator\n"
        "Resource: Sensors:a:u:damResSensors:r:5000:0:on\n"
        "Resource: Scanner:a:u:damResource:r:5000:0:on\n"
        "Connection: *:100:Sensors\nConnection: *:100:Scanner\n", "T");
    PowerNet n = build_power_net(def);
    const int s = n.find("Sensors"), c = n.find("Scanner");
    CHECK(s >= 0 && c >= 0);
    if (s < 0 || c < 0) return;
    CHECK(n.res[size_t(s)].dam_sensors && !n.res[size_t(c)].dam_sensors);
    CHECK(n.res[size_t(s)].online && n.res[size_t(c)].online);
    DamageOutcome o;
    hit_resource(n, 1.f, s, 10, HitMode::Normal, false, o);          // damaged, stays online
    CHECK(n.res[size_t(s)].online && o.sensors_lost == -1);
    hit_resource(n, 1.f, c, 1000, HitMode::Normal, false, o);        // cross check: other callback
    CHECK(!n.res[size_t(c)].online && o.sensors_lost == -1);
    hit_resource(n, 1.f, s, 1000, HitMode::Normal, false, o);        // destroyed → offline
    CHECK(!n.res[size_t(s)].online && o.sensors_lost == int(o.blowups.size()));
    DamageOutcome o2;
    hit_resource(n, 1.f, s, 1000, HitMode::Normal, false, o2);       // was already offline: no second call
    CHECK(o2.sensors_lost == -1);
}

TEST("Damage in the network game: zone and damResShields discarded at the foreign player ship, noted at the own one, damage 0 dropped (0x464c70, 0x464d50)") {
    const auto def = data::parse_shipdef(std::string(kShip) + "Resource: Deflector:a:u:damResShields:r:5000:0:on\n", "T");
    const data::DamageAreas::Zone zone{{"hull body"}, {}};
    PowerNet n = build_power_net(def);
    DamageOutcome skip;
    skip.net = NetHit::Skip;
    hit_zone(n, 1.f, zone, 40, HitMode::Normal, WeaponKind::Phaser, false, skip);
    hit_resource(n, 1.f, n.find("Deflector"), 40, HitMode::Normal, false, skip);
    hit_resource(n, 1.f, n.find("Disabler"), 40, HitMode::Disable, false, skip);   // without damResShields: as always
    CHECK(hp(n, "Hull Body") == 1.f && hp(n, "Deflector") == 1.f && hp(n, "Disabler") < 1.f);
    CHECK(skip.net_zone_hits.empty() && skip.net_res_hits.empty());
    DamageOutcome rep;
    rep.net = NetHit::Report;
    hit_zone(n, 1.f, zone, 40, HitMode::Normal, WeaponKind::Phaser, false, rep);
    hit_zone(n, 1.f, zone, 0, HitMode::Normal, WeaponKind::Phaser, false, rep);   // 0x464c70: damage 0 → no zone hit
    hit_resource(n, 1.f, n.find("Deflector"), 40, HitMode::Normal, false, rep);
    CHECK(std::fabs(hp(n, "Hull Body") - 0.9f) < 1e-6 && hp(n, "Deflector") < 1.f);
    CHECK(rep.net_zone_hits.size() == 1 && rep.net_zone_hits[0].zone == &zone && rep.net_zone_hits[0].damage == 40 &&
          rep.net_zone_hits[0].weapon == WeaponKind::Phaser);
    CHECK(rep.net_res_hits.size() == 1 && rep.net_res_hits[0].res == n.find("Deflector") && rep.net_res_hits[0].damage == 40);
}
