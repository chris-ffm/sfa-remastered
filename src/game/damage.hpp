#pragma once
// Hits after the original: resources of the hit zone, shield path, destroying, disabling.
// The health of the resources is in the power net (PowerNet::Res::health); here it is changed and the net is reconciled.
#include "data/damage_areas.hpp"
#include "data/shipdef.hpp"
#include "formats/lwo.hpp"
#include "game/power.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

// resource flags (+0x40) for the damage
constexpr uint32_t kResBlowup = 0x40;           // Blowup: (0x518780)
constexpr uint32_t kResDeath = 0x200;           // DeathCondition: (0x51a770, only the last line counts)
constexpr uint32_t kResBlowupPending = 0x4000;   // blowup noted (0x5295a9, ship+0x1cc & 0x1000 in area damage), ship tick 0x51f67e
constexpr uint32_t kResDisable = 0x2000;        // Disable:
constexpr uint32_t kResDisableWithShip = 0x80000;   // DisableWithShip:
constexpr uint32_t kResImmuneNormal = 0x100000, kResImmuneDisable = 0x200000, kResImmunePhaser = 0x400000, kResImmunePhoton = 0x800000;

enum class HitMode { Normal = 0, Disable = 1, Collision = 4 };   // disabling mode of the weapon (shot +0x7c bit 4); 4 = planet proximity/crash (0x52c64d, 0x52c8c7):
                                                                 // no immunity (0x51dc40), no blowup, DeathCondition disables (0x51db1d)
enum class WeaponKind { Other = 0, Photon = 1, Phaser = 2, Collision = 3 };   // weapon type in 0x51b740

// network game (0x464c70 zone, 0x464d50 damResShields): damage to player ships is computed only by the machine of that ship, which reports it.
enum class NetHit { None, Report, Skip };   // no network/no player ship · own ship (apply, record) · another player's ship (discard)

struct DamageOutcome {
    struct Msg { int res; int kind; };   // resource event for the player ship (3 damaged/destroyed, 10–13 damage levels)
    std::vector<Msg> msgs;
    std::vector<int> repair;             // trigger repair (0x51db80), in order, without duplicates
    std::vector<int> system_repair;      // trigger system repair (0x51cef0), without duplicates
    std::vector<int> blowups;            // blowup resources that go up (0x529560)
    bool ship_destroyed = false;         // 0x526020
    bool ship_disabled = false;          // 0x52b060 was triggered
    double repair_rate_factor = 1.0;     // 0x511b40: ×0.9 per destroyed disable resource as long as another one is intact
    bool repair_rate_disabled = false;   // 0x52b060: repair rate = 0.1
    int sensors_lost = -1;               // damResSensors 0x51dfd0: online → offline; value = number of blowups before (0x51dff5 → 0x51e000)
    std::function<void(int)> off;        // switching off on destruction (0x511b4d = 0x510e60 with act… and message 7); empty: only the net
    NetHit net = NetHit::None;
    int net_attacker = -1;                   // shooter (ship index) for message 0x1b
    struct NetZoneHit { const data::DamageAreas::Zone* zone; int damage; HitMode mode; WeaponKind weapon; };
    std::vector<NetZoneHit> net_zone_hits;   // NetHit::Report: zone hit for message 0x1b
    struct NetResHit { int res; int damage; HitMode mode; };
    std::vector<NetResHit> net_res_hits;     // NetHit::Report: damResShields hit for message 0x22
};

// Attach the damage properties of the .SHP to the resources of the net (DamageModifier, Immune*, Disable*, Blowup, DeathCondition).
// build_power_net calls this.
void apply_damage_profile(PowerNet& n, const data::ShipDef& def);

// 0x511b40: destroy a resource (switch off, flag 8, message 3 if it was intact, disable rule, allocation 0)
void destroy_resource(PowerNet& n, int r, bool ship_disabled_already, DamageOutcome& out);
// 0x511a70: restore a destroyed resource (flag 1, allocation +0x30 = demand +0x34, reconcile 0x511da0(0)).
enum class Restore { AlreadyIntact, Restored, Undisable, RateUp };
// Undisable: disable resource and no other 0x82000 resource destroyed any more → 0x52b020; RateUp: otherwise rate × 1.25 (≤ normal value)
Restore restore_resource(PowerNet& n, int r);
// 0x52b060: disable a ship: all Disable/DisableWithShip resources (with subresources) to 0 and destroyed, repair rate 0.1
void disable_ship(PowerNet& n, DamageOutcome& out);
// 0x51d720 (callback +0x68): damage to a resource; armor = ArmorRating (ship+0x104)
void hit_resource(PowerNet& n, float armor, int r, int damage, HitMode mode, bool ship_disabled_already, DamageOutcome& out);
// damNav/damHelm/damScience/damComm/damEng → 0x51ce40: damage to a system
void hit_system(PowerNet& n, float armor, int sys, int damage, HitMode mode, bool ship_disabled_already, DamageOutcome& out);
// flag 0x100/0x80 during an area damage (0x52e840): every resource and every system only once
struct AreaOnce { std::vector<char> res, sys; };
// 0x51b740: every resource of the zone gets the full damage (immunity per mode and weapon type), then every system of the zone.
// With `once`: skip those already hit, otherwise remember them as hit (before the damage, also at 0 points).
void hit_zone(PowerNet& n, float armor, const data::DamageAreas::Zone& zone, int damage, HitMode mode, WeaponKind weapon,
              bool ship_disabled_already, DamageOutcome& out, AreaOnce* once = nullptr);

// Order of the polygons in the node tree (0x52ea30): per node first its polygons, then the siblings (+0x14), then the children (+0x10);
// 0x512e00 attaches the scene objects in index order with 0x57e590 at the front of their parent node (byte 0xff = root), so the child chain is
// reversed. Without scene data (part_parent empty): order of the model.
std::vector<size_t> area_poly_order(const formats::Lwo& model);
// Area damage to the hull (0x52e840 → 0x52ea30): point p in ship space, for every polygon (order area_poly_order) in front of which
// the point lies (normal · (p − first corner) > 0) and whose centre is closer than `radius` (d² < r²):
// zone hit (0x51b920) with ftol(damage · (1 − d²/r²)); every resource/every system only once per call.
void hit_area_hull(PowerNet& n, float armor, const formats::Lwo& model, const data::DamageAreas& zones, const std::array<double, 3>& p,
                   double radius, int damage, HitMode mode, WeaponKind weapon, bool ship_disabled_already, DamageOutcome& out);
// Shield path of the area damage (0x52e682…0x52e78d), if the ray from the point to the ship centre hits the shield hull at distance t < radius
// and the segment is online: damage' = damage − ftol(damage / radius · t) to the segment (callback +0x68),
// k = (ftol(effectiveness · 100) − ftol(segment effectiveness · 100)) / 10 + Efficiency + 2 (segment effectiveness before the damage);
// k ≤ 0 → end, otherwise penetration ftol(damage' · (k + 1) · k · 0.0125) as area damage to the hull (without an upper limit).
// Returns: penetration that went to 0x52e840 (≥ 0); −1 = k ≤ 0 (end); −2 = Efficiency unknown (eff_bonus < 0, torpedo +0xae),
// then only the segment damage.
int hit_area_shield(PowerNet& n, float armor, const formats::Lwo& model, const data::DamageAreas& zones, int segment, float t,
                     const std::array<double, 3>& p, double radius, int damage, double weapon_eff, int eff_bonus, HitMode mode,
                     WeaponKind weapon, bool ship_disabled_already, DamageOutcome& out);
// A torpedo hits the shield hull (0x52d9a0, 0x52da6e…0x52dbf2): k = (ftol(effectiveness · 100) − ftol(segment · 100)) / 10 + 2 + Efficiency
// of the shooter (ship+0x16a); k > 0: penetration = min(damage, ftol((k + 1) · damage · k · 0.0125)) to the parent resource of the segment,
// and – if the ray from the torpedo position hits the ship model with t > 0 (hull_ray) – zone hit 0x51b8b0: first
// before_zone(penetration) (hit observer in 0x51b740), then the zone (hull_zone, if the polygon has one).
// After that the segment with the full damage.
void torpedo_shield_hit(PowerNet& n, float armor, int segment, int damage, double weapon_eff, uint8_t eff_bonus, HitMode mode, bool hull_ray,
                        const data::DamageAreas::Zone* hull_zone, const std::function<void(int)>& before_zone, bool ship_disabled_already,
                        DamageOutcome& out);
using formats::poly_normal;   // 0x57bad0, see formats/lwo.hpp

// Shield path of the hit (phaser 0x46ef40, photon 0x52d9a0/0x52e530), damage already combined with the weapon effectiveness (shot_damage):
// segment of the hit side; penetration = shield_pierce(damage, weapon, effectiveness of the segment, Efficiency).
// Penetration to the parent resource of the segment, to the zone if the ray hits the model (hull_zone ≠ nullptr),
// then the segment with the full damage. Without a segment (segment < 0) the full damage goes to the zone.
void hit_shielded(PowerNet& n, float armor, int segment, int damage, double weapon_eff, uint8_t eff_bonus, HitMode mode, WeaponKind weapon,
                  const data::DamageAreas::Zone* hull_zone, bool ship_disabled_already, DamageOutcome& out);

} // namespace sfa::game
