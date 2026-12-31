#pragma once
// Power net of a ship (Ship.c): generators → lines → resources. Pure calculation layer without engine state.
// All functions follow the disassembly (addresses per function).
// Integers as in the original: powers are int, effectiveness of a generator and health of a resource float;
// conversions truncate (_ftol 0x596b58).
#include "data/shipdef.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

struct PowerNet {
    bool limping = false;           // port addition (console "movie"): hits damage resources and systems, but never as far as failing (hit_resource, hit_system)
    struct Gen {                    // generator (constructor 0x512350)
        std::string name;
        int max = 0;                // +0x28 maximum power
        int used = 0;               // +0x2c consumed power (sum of the draws)
        float eff = 1.f;            // +0x30 effectiveness, start 1.0; damage lowers it (0x5124b0), lower limit 0
        float damage_mod = 1.f;     // +0x38 damage factor (always 1.0)
        std::vector<int> conns;     // +0x20 lines in the order they were created (index = +0x14 of the line)
    };
    struct Conn {                   // line (0x512040)
        int gen = -1, res = -1;     // +0x4 generator, +0x0 resource
        int cur = 0;                // +0x8 delivered power
        int max = 0;                // +0xc maximum power of the line (number after Primary:/Secondary:)
        int draw = 0;               // draw from the generator (generator +0x24[index]) = cur / eff
        bool active = false;        // Flag 0x1
        bool primary = false;       // Flag 0x2 (Primary:)
        bool secondary = false;     // flag 0x4 (Secondary:, emergency power)
        bool permanent = false;     // flag 0x80 ("*" before the number); effect not found
    };
    struct Res {                    // power part of a resource (0x512100)
        std::string name;
        int parent = -1;            // +0x50
        std::vector<int> children;  // +0x4c/+0x54
        int need = 0;               // +0x34 current demand
        int need_base = 0;          // +0x38 demand according to the .SHP
        int alloc = 0;              // +0x30 set allocation (copy of +0x34 while online; start 0)
        float health = 1.f;         // +0x3c 0..1
        bool online = false;        // Flag 0x2
        bool repairing = false;     // flag 0x4 (repair event running; gets emergency power)
        uint32_t alert = 0;         // Flags 0x10000 RedAlert, 0x20000 YellowAlert, 0x40000 GreenAlert (0x51aba0/0x51ac00/0x51ac30 → 0x51abd0)
        int activate_ms = 1000;     // +0x98 activation time: "impulse" 0, "warp" 3000, otherwise 1000 (0x5122c6); ActivateTime: overrides (0x51ac60)
        float damage_mod = 1.f;     // +0x78 DamageModifier (default 1)
        uint32_t dflags = 0;        // damage flags +0x40 (game/damage.hpp: Blowup, DeathCondition, Disable, Immune…)
        bool destroyed = false;     // flag 1 cleared (0x511b40), set again by 0x511a70
        bool detached = false;      // flag 0x400: detached with the model part (0x511c90); 0x511a70 does not restore it (0x511a78), repair skipped (0x51d1d4)
        bool held = false;          // flag 8 "switch on again": room colour switch (0x52d0b5), destroyed while running (0x511b52),
                                    // repair without success (0x51d353); cleared on switching on (0x5114d4, 0x51186c, 0x51d295)
        std::vector<int> conns;     // +0x2c lines in the order they were created
        bool dam_sensors = false;   // damage callback +0x68 = damResSensors 0x51dfd0 (table 0x5cda0c)
        bool dam_shields = false;   // damage callback +0x68 = damResShields 0x51df00 (network check 0x464d50)
    };
    std::vector<Gen> gens;          // [0] = main generator (ship+0x330), [1] = emergency generator (ship+0x334)
    std::vector<Conn> conns;
    std::vector<Res> res;           // order of the .SHP (ship+0x328)
    struct Sys {                    // system (ship+0x320, object 0x519230): `System: name:hit points:…`
        std::string name;
        int damage = 0;             // +0x20
        int hit_points = 0;         // +0x24 = second field
        float damage_mod = 1.f;     // +0x44 (default 1.0; `DamageModifier: *Name: value`)
        uint32_t flags = 0;         // +0x28: 0x200 DeathCondition, 0x400 fully damaged
        int repair_ms = 1000;       // +0x38 = sixth field, at least 500 (0x5191fc/0x51920e)
        bool repairable = false;    // +0x34 ≠ 0: repair function "default" or repairNav/Helm/Science/Comm/Eng (0x519370)
        bool repairing = false;     // +0x28 flag 1 (repair registered, 0x51cef0)
        double repair_start = 0;    // +0x3c start time of the running period
    };
    std::vector<Sys> systems;

    int find(const std::string& name) const;          // resource by name (ignoring case), −1 = none
    int find_system(const std::string& name) const;   // system by name, −1 = none
};

// flag word +0x40 of a resource, split into fields in the port: 1 intact, 2 online, 4 repair, 8 held,
// 0x20 subresource, 0x400 detached with the model part (set only by 0x511cc0), 0x70000 alert lists
constexpr uint32_t kResStateBits = 0x1 | 0x2 | 0x4 | 0x8 | 0x20 | 0x400 | 0x800 | 0x70000;
inline uint32_t resource_flags(const PowerNet::Res& r) {
    return (r.destroyed ? 0u : 0x1u) | (r.online ? 0x2u : 0u) | (r.repairing ? 0x4u : 0u) | (r.held ? 0x8u : 0u) | (r.parent >= 0 ? 0x20u : 0u) |
           (r.detached ? 0x400u : 0u) | r.alert | (r.dflags & ~kResStateBits);
}

constexpr int kPowerUnlimited = 100000000;   // 0x5f5e100: returned for health/effectiveness 0

// Build as when loading the .SHP: generators (first = main, second = emergency generator), resources, Primary lines
// (active, at the main generator), Secondary lines (inactive, at the emergency generator or without one at the main generator), then
// the resources with "on" are switched on (0x517c45 → 0x510fc0, here at once, see res_activate).
PowerNet build_power_net(const data::ShipDef& def);

int power_request(const PowerNet& n, int r);      // 0x510a50: demand / health (health 0: kPowerUnlimited)
int power_delivered(const PowerNet& n, int r);    // 0x5109d0: sum of the active lines
int power_obtainable(const PowerNet& n, int r);   // 0x50b7e0: reachable power (delivered + free rest of a generator, ≤ Σ maximum values)

void conn_change(PowerNet& n, int c, int delta);  // 0x510a80: change the delivery by delta (line and generator limit)
int conn_activate(PowerNet& n, int c);            // 0x511f30: switch on; 5 = was active, 4 = without a resource, 0 = ok
int conn_deactivate(PowerNet& n, int c);          // 0x511ff0: switch off; 6 = was not active, 0 = ok

// 0x511da0: change the health by delta (clamped to 0..1) and reconcile the lines of the resource anew:
// online → every active line gets in turn what is missing up to the demand; offline → all active lines to 0.
void res_change_health(PowerNet& n, int r, double delta);
// Direct way of activation (0x511464): online, reconcile; if health · reachable power is not enough for the demand,
// off again (0x510e60), otherwise activate the subresources. If the parent resource is not online, it is activated
// instead (0x511026). Returns: online afterwards. Alert level locks and activation time are in the engine.
// Callback act… (res+0x6c) of a resource: true = refuses (return ≠ 0). The functions call it like 0x510fc0/0x510e60:
// on activation for the subresources and the parent resource activated first (0x511a60, 0x511026), not for r itself
// (the caller does that before the activation time, 0x511326); on switching off also for r (0x510eb1).
// With on (engine): subresources and parent resource go through on = 0x511a60 (full way 0x510fc0 with alert lock, act…,
// activation time), act then only serves the switching off in case of failure.
using ActFn = std::function<bool(int r, bool on)>;
using OnFn = std::function<void(int r)>;
bool res_activate(PowerNet& n, int r, const ActFn& act = {}, const OnFn& on = {});
enum class Deact { WasOffline, Vetoed, Off };
// 0x510e60: first the subresources (0x510e88), then only if online: callback act…(0) ≠ 0 → stays on (0x510ec0), otherwise offline
// and give up the power
Deact res_deactivate(PowerNet& n, int r, const ActFn& act = {});
// 0x51d440: flag 8 on the resource or, going up the parents, an ancestor with flag 8 or online (flag 2); otherwise false.
// Flag 8 is one bit for `destroyed` and `held` in the original.
bool res_flag8_or_parent_online(const PowerNet& n, int r);
// 0x4c4c60 "close to death": top resource (ship+0x328) with DeathCondition (+0x40 & 0x200) and health ≤ 0.1 ([0x5a6e98]),
// otherwise its direct children (+0x4c/+0x54) with DeathCondition and health ≤ 0.15 ([0x5a6f18]); then systems (+0x320) with
// +0x28 & 0x200 and damage ≥ hit points · 0.9 ([0x5a6f20], loaded as integer, 0x4c4d06–0x4c4d21).
bool near_death(const PowerNet& n);

// ---- Alert levels ----------------------------------------------------------------------------------------------------------
// ship flags ship+0x1cc: 0x20000 red, 0x40000 yellow, 0x80000 green; list mask of the resource per level 0x10000/0x20000/0x40000.
constexpr uint32_t kAlertRed = 0x20000, kAlertYellow = 0x40000, kAlertGreen = 0x80000;
uint32_t alert_list_mask(uint32_t ship_alert);   // 0x52b3c0: red → 0x10000, yellow → 0x20000, green → 0x40000, otherwise 0
// Lock in 0x510fc0 (0x511049/0x511134/0x511227): if the resource is not listed for the current level but for another one,
// it stays off. Returns: message 14 (M_DEFAULT_CANTUSERED), 15 (yellow) or 16 (M_DEFAULT_CANTUSEGREEN), 0 = allowed.
int alert_lock(const PowerNet& n, int r, uint32_t ship_alert);
// 0x52b4d0: per resource in net order: listed for the new level → switch on (true, 0x511a60 → 0x510fc0),
// otherwise listed somewhere (0x70000) → switch off (false, 0x510e60); unlisted ones stay as they are.
std::vector<std::pair<int, bool>> alert_plan(const PowerNet& n, uint32_t ship_alert);

void gen_change_eff(PowerNet& n, int g, double delta);   // 0x5124b0: change the effectiveness, redistribute the deliveries in turn
void gen_damage(PowerNet& n, int g, int amount);         // 0x51d6f0 damageGenerator: effectiveness −= amount · damage factor · 0.01

// Emergency power (Engineering button 0x40fe77, key action 0x43a510): switch on the Secondary lines of the resources under repair
// (0x4103a0) or switch all off (0x410460, also when the repair list becomes empty, 0x51b9d9). Returns: something was switched.
bool emergency_on(PowerNet& n);
bool emergency_off(PowerNet& n);
bool emergency_active(const PowerNet& n);    // 0x410510: a Secondary line (flag 4) is active (flag 1)

double power_efficiency(const PowerNet& n, int r);   // 0x510930 with the values of the net
// system value (0x50b900): mean effectiveness of the subresources, without subresources the own one (shields, displays)
double power_system_value(const PowerNet& n, int r);

// ---- Allocation (helm slider 0x415bc0 for primary/secondary weapon, key actions 40/42/55–60 through 0x439190) --------------
int power_alloc_max(const PowerNet& n, int r);              // 0x510a10: Σ maximum values of the active lines
// 0x510b30: change the demand +0x34 by d (0 … alloc_max), reconcile; off at 0 (if the .SHP demand ≠ 0),
// on again for > 0 and offline if demand ≤ health · reachable power.
void power_change_need(PowerNet& n, int r, int d);
// 0x50b9d0: values of the allocation slider (helm slider, value level of menu 42). With subresources: allocation (+0x30), demand
// (+0x34) and .SHP demand (+0x38) averaged over the switched on ones (none → 0), reachable (0x50b7e0) and maximum allocation (0x510a10)
// over all (integer division). Without subresources the own values, demand and .SHP demand only if it is switched on.
struct PowerSlider { int alloc = 0, need = 0, need_base = 0, amax = 0, obt = 0; };
PowerSlider power_slider(const PowerNet& n, int r);
// 0x50b980: set the allocation to target; with subresources for every switched on subresource
void power_set_alloc(PowerNet& n, int r, int target);

// ---- Impulse drive (ship+0x344 = resource "Impulse", max_v = maxVelocity ship+0x2f4) -------------------------------------
// Full speed needs 2000 energy units at full health (constants 0x5a7dec = 2000, 0x5a7f0c = 0.0005).
// impulse < 0 (ship without impulse): top speed = max_v without energy.
int impulse_cap(const PowerNet& n, int impulse);                        // 0x52ae10: Σ delivered + min(Σ line reserve, free main generator)
double impulse_max_speed(const PowerNet& n, int impulse, double max_v);   // 0x52ae80: reachable top speed; off/broken: 0
// 0x52af40: request speed v: demand = v · 2000 / (health · max_v) (v ≤ max_v, ≤ impulse_cap) becomes the allocation of the impulse,
// reconcile; returns: the speed reachable with that (the caller 0x4c7405 cuts the velocity to it).
double impulse_set_speed(PowerNet& n, int impulse, double max_v, double v);
// 0x4e0e10 (tractor beam check, target that is not steered): demand for speed v without allocation: without impulse or with health 0 → 0;
// v = min(v, max_v); ftol(v · 2000 / (health · max_v)) (0x5a7540, fdivp DE F9), at most impulse_cap. Unlike 0x52af40 without
// an online check.
int impulse_need(const PowerNet& n, int impulse, double max_v, double v);

// ---- Warp (ship+0x348 = resource "Warp") ------------------------------------------------------------------------------
// 0x53f670: P = impulse_cap(Warp) · health; P < 2500 → 0, otherwise 1 + (P − 2500) · 0.002, at most 9.9 (0x411e6666).
// Depends on the free rest of the main generator. warp < 0: 0.
double warp_factor(const PowerNet& n, int warp);
// Desired warp factor = Warp resource +0xb0 (float).
// 0x53f6f0 set: f = min(f, warp_factor); P = f > 1 ? 2500 + ftol((f − 1) · 500) : 2500; wish = (P − 2500) · health · 0.002 + 1.
float warp_set_desired(const PowerNet& n, int warp, double f);
// 0x52b610 effective factor: wish above the reachable one → the reachable one; otherwise the wish (limited to 9.9 and written back).
double warp_effective(const PowerNet& n, int warp, float& desired);
// 0x5407f0 demand for the jump: ftol(((wish ≥ 1 ? wish : 0) · 500 + 2500) / health).
int warp_need(const PowerNet& n, int warp, float desired);
// 0x540510 doWarp (without the ship flags 0x82000081 and the jump itself, callback +0x70 of the warp resource):
// not online → 0 (message M_DEFAULT_NOTON). Otherwise wish = min(wish, warp_factor) (0x540840), allocation and demand =
// warp_need, reconcile; effective factor 0 → −1 (M_DEFAULT_NOPOWER; message 4, callback 0x51c1c0 and warp off 0x510e60
// are done by the caller, Engine::do_warp); otherwise 1 = jump.
// After the jump (callback returns 0) warp_restore restores allocation and demand and reconciles.
struct WarpJump { int result = 0; int old_alloc = 0, old_need = 0; double factor = 0; };
WarpJump warp_engage(PowerNet& n, int warp, float& desired);
void warp_restore(PowerNet& n, int warp, const WarpJump& j);

// ---- Shield penetration (phaser 0x46ef40, photons 0x52d9a0/0x52e530) -----------------------------------------------------
// damage = ftol(PrimaryDamage or SecondaryDamage (ship+0x134/+0x168) · effectiveness of the weapon when fired (shot +0x88/+0xb0)).
// k = (ftol(weapon · 100) − ftol(shield segment · 100)) / 10 + Primary/SecondaryEfficiency + 2 (integer, IDIV truncates towards 0).
// k ≤ 0: nothing gets through, otherwise min(ftol((k+1) · damage · k · 0.0125), damage) (0x5a6454 = 0.0125f).
// weapon_eff is the byte ship+0x136/+0x16a: the code reads it unsigned (−1 → 255).
int shot_damage(int weapon_damage, double weapon_eff);
int shield_pierce(int damage, double weapon_eff, double shield_eff, uint8_t weapon_eff_bonus);

// ---- Plasma torpedoes / SecondaryDissipationRate ---------------------------------------------------------------------------
// SecondaryType (ship+0x15c, 6 characters, 0x5184e0) only chooses the torpedo kind in the table 0x603d00 = image sequence "%s%02d.gfx"
// (0x52d720; default "photon" 0x5cb158). The effect depends on SecondaryDissipationRate (ROM1, ROMH: 28; GRNL: 3):
// 0x518420: ship+0x17c = ftol(rate · 10000), flags 0x16b |= 6; after loading (0x5180ad) lifetime in ms
// = ftol(SecondaryDamage / (ship+0x17c · 0.0001f) · 1000). Torpedo +0x9c = lifetime, +0xa4 bit 2 = dissipating.
int torpedo_life_ms(int secondary_damage, double dissipation_rate);
// 0x52ed60 per frame: elapsed += dt; while lifetime > elapsed and dissipating:
// damage = start damage · (lifetime − elapsed + 1) / lifetime (unsigned, 16 bit); otherwise −1: explosion (0x52ebd0)
// with the damage set last.
int torpedo_damage(int start_damage, uint32_t life_ms, uint32_t elapsed_ms);

// 0x47b570: time for the distance d with initial speed v0, acceleration a up to at most vmax
// (a = 0 or d < 0: d / v0; otherwise uniformly accelerated, uniform from vmax on).
double travel_time(double d, double v0, double vmax, double a);
// Without SecondaryDissipationRate (0x510480, anew on every SecondaryVelocity/-Acceleration, 0x518400/0x518480):
// lifetime = ftol(travel_time(6000, 0.25 · v, v, a) · 1000) ms. Defaults without a key (0x527920):
// SecondaryVelocity 200, SecondaryAcceleration 60. At the end the torpedo explodes (0x52ed60 → 0x52ebd0, radius 100).
constexpr double kSecondaryVelocityDefault = 200.0, kSecondaryAccelerationDefault = 60.0;
int torpedo_flight_life_ms(double velocity, double acceleration);
// Lifetime for a ship: torpedo_flight_life_ms with the values after 0x51b0b0 (Velocity · 20, Acceleration · 400), always –
// also with SecondaryDissipationRate, whose lifetime the last call of 0x510480 overwrites.
int torpedo_life_for(const data::ShipDef& def);

// ---- Hits on resources and systems -------------------------------------------------------
// DamageModifier (0x518810): without a name × ArmorRating (ship+0x104); "*System:x" → system +0x44; otherwise resource +0x78.
// Resource (0x51d720): loss = float(ArmorRating · modifier · damage); 0 → nothing. health −= loss · 0.01 (0x5a7e10),
// clamped to 0..1; ≤ 0.01 → 0 and destroyed (0x511b40). Report level (player ship only, 0x510840) when falling below:
// ≤ 0.25 → 13 M_DEFAULT_CRITICAL, ≤ 0.5 → 12 BELOW_50, ≤ 0.75 → 11 BELOW_75, < 1 from exactly 1 → 10 INITIAL_DAMAGE.
struct ResourceHit {
    float health = 1.f;
    bool destroyed = false;   // health set to 0, 0x511b40 follows
    int message = 0;          // 0 = none, otherwise 10..13 as above
};
ResourceHit resource_hit(float health, float armor, float modifier, int damage);
// System (damNav/damHelm/damScience/damComm/damEng 0x51cf90…0x51d010 → 0x51ce40): points = ftol(damage · ArmorRating · +0x44
// + 0.9999999) (0x5a7df0); damage +0x20 rises only while it is below the hit points +0x24, and is limited to them
// (then flag 0x400). Returns: new damage.
int system_hit(int system_damage, int hit_points, float armor, float modifier, int damage);
// 0x51d030 (all repair… functions jump there): period = repair time / rate (ship+0x110); per full period since
// start one point less damage, start advances by the used periods. true = done (damage 0, flag 0x400 cleared).
bool system_repair_tick(double now_ms, int repair_ms, double rate, double& start_ms, PowerNet::Sys& sys);

// Report priority per resource (res+0xa0, smaller = more urgent), set in the ship setup 0x518175 through 0x51b070 (children recursively +100):
// all in the order of the .SHP 50, then Hull, Life Support, Shields 3, the subresources of Shields 4, Impulse, Warp, primary, secondary weapon 5.
std::vector<int> res_msg_prios(const PowerNet& n, const std::string& primary, const std::string& secondary);
// priority per event kind (0x510dd0, table 0x603588 from 0x526c14): kind 0 0x10000, 2 25, 3 5, 5 0, 10 20, 11 15, 12 10, 13 1, otherwise 90; from 17 on 100
int res_msg_kind_prio(int kind);

} // namespace sfa::game
