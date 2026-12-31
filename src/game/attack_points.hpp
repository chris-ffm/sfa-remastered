#pragma once
// Attack points of a ship model (0x4fcac0): ships/<ID>/<ID>.atk, reader 0x4fcf90.
// Used by the target search of the torpedoes (0x4871c0, 0x4fe810, 0x4fade0).
#include "data/damage_areas.hpp"
#include "formats/lwo.hpp"
#include "game/damage.hpp"
#include "game/flight.hpp"
#include "game/power.hpp"

#include <array>
#include <functional>
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::game {

// Subtarget of an attack point (0x4fd436: 0x20 bytes, list point+0x28, chained through +0x1c, inserted at the front 0x4fa900).
// File: 7 × int16 per record in this order: +0, +4, +0xc, +0x10, +8, +0x14, +0x18 (0x4fd4aa…0x4fd548).
struct SubTarget {
    int kind = 0;          // +0: 1 = resource (ship+0x328[index], child +0x4c[child], 0x4f9340), 2 = system (ship+0x320[index], 0x4f9380)
    int index = -1;        // +4
    int weight_slot = 0;   // +0xc: index into the double table controller+0xdc → +4 (0x4fece2)
    int area = -1;         // +0x10
    int child = -1;        // +8
    int poly = 0;          // +0x14
    int shield_seg = -1;   // +0x18: shield segment ship+0x39c[…] (0x4fecfa), < 0 = none
};

struct AttackPoint {
    Vec3 p{};                          // +0/+8/+0x10: position in ship space (float in the file)
    std::array<int, 4> ref{-1, -1, -1, -1};   // +0x18…+0x24: top resource, child, hit zone entry, polygon
    std::vector<SubTarget> subs;              // +0x28 in list order = reversed file order (0x4fa900 inserts at the front)
    // Lengths of the four index lists +0x2c/+0x34/+0x3c/+0x44 (fields +0x30/+0x38/+0x40/+0x48, read by 0x4fabc0/0x4fac00).
    // The file reader 0x4fcf90 creates the lists but never sets the lengths (only 0 at 0x4fd0ae–0x4fd0d8); they are filled only
    // by the generator 0x4f97f0/0x4f9c90 (0x4f9b63, 0x4fa003), which runs when the file or the check 0x4fd7d0 fails (not implemented).
    std::array<int, 4> list_len{};
};

// 0x4fcf90: big-endian; int16 0x6e ([0x5ccc04]), int16 count; per point 3 × float, 4 × int16, four lists (int16 n + n × int16),
// int16 k + k × 7 int16 (subtargets, 0x4fa900). The list contents are skipped, their lengths stay 0 as in the original.
// Every point goes to the front of the list target+0x410 (0x4fc2c0): index i (0x4aa4e0) = i-th from the end of the file.
// Empty on a wrong signature or a file that is too short.
std::vector<AttackPoint> parse_attack_points(const std::vector<uint8_t>& file);

// 0x4f9740, system (kind 2): (hit points +0x24 − damage +0x20) / hit points, clamped to 0..1 (0x4f9794, 0x4f97b9).
double system_health(int hit_points, int damage);

// Weight table controller+0xdc (0x4f0900: 20 doubles, filled by 0x4f0970; both branches of the mode write the same values,
// 0x4f0950 only chooses the mode through 0x4f02d0). Index = SubTarget::weight_slot.
inline constexpr std::array<double, 20> kSubTargetWeights{0.0, 1.0, 2.0, 2.0, 0.3, 2.0, 2.1, 1.2, 0.5, 1.5,
                                                          3.0, 0.5, 1.0, 0.1, 0.1, 0.3, 0.2, 0.2, 1.0, 0.0};

// 0x4fecd0: value of a subtarget. slot_weight = controller+0xdc→+4[weight_slot]; seg_health = shield segment +0x3c (without a segment
// or negative: 0, 0x4fed1b); name_match = name of the subtarget (0x4f9710) equals controller+0xcc; exclusive = controller+0x12c bit 0x8000;
// health = 0x4f9740 (resource +0x3c or system_health; 0 without a target).
// w = (1 + slot_weight) · (seg_health · −0.5 + 1); same name: w · 10, exclusive → 1000; other name and exclusive → 0.
// 0 < health < 1: w · ((|health − 0.5| · −2 + 1) · 0.2 + 1) (0x4fedd3, constants 0x5a79f0/0x5a7a90/0x5a7a40).
double sub_target_score(double slot_weight, double seg_health, bool name_match, bool exclusive, double health);

// 0x4ff9a0: subtarget with the largest value in list order; replaced only by a strictly larger value (0x4ff9fc),
// the first entry always counts. −1 = empty list.
int best_sub_target(const std::vector<double>& scores);

// Hit zone entries of a resource (res+0x24, 28 bytes, count +0x28), filled in setupDamageAreas through 0x516680 (0x515fdc):
// per .dmg group in file order, per polygon with a zone ≠ 0, per resource of the zone (name, 0x512630) one entry per object
// in the order of first appearance with the list of its polygons.
struct AreaEntry { int object = 0; std::vector<int> polys; Vec3 mark{}; };   // mark = +0x8…+0x10, in ship space (set_area_marks)
std::vector<std::vector<AreaEntry>> resource_area_entries(const data::DamageAreas& dmg, const PowerNet& net);
// The same for systems (system+0x48, count +0x4c), filled through 0x516790 (0x51601c, per polygon after the resources) from the
// system list of the zone (zone list +0x0, count +0x8); index = PowerNet::systems.
std::vector<std::vector<AreaEntry>> system_area_entries(const data::DamageAreas& dmg, const PowerNet& net);

// Blowup 0x529560 (0x5295cf–0x5295ef): if a hit zone entry of the resource (res+0x24, object +4) lies on the first child
// of the scene root node (ship+0x3e8 → R+0 → +0x10), the blowup destroys the ship (0x526020). Derived: the scene inserts
// the objects at the front in LoadObject order (0x440030/0x512e2b → 0x57e590 writes parent+0x10), other callers of 0x57e590
// attach the root node itself to ship+0xfc (0x52b918, 0x52e773) → first child = last scene object without a ParentObject.
// Mark point +0x8 of every entry (setupDamageAreas 0x516090–0x51623b for systems, 0x5162bf–0x516459 for top resources,
// 0x5164ca–0x5165fa for their children): one sum per list, set to 0 once (0x57b230); per entry the corners
// (node points +0x1c, 0x57ae70) of all its polygons are added, then sum / number of corners (float) back into the sum and to +0x8.
// So the next entry starts with the mean of the previous one (quirk of the original). Computed in object space, then with the
// orientation of the part (Lwo::part_xform, point_scale) into ship space. Called during setup, before a detachment empties entries.
void set_area_marks(std::vector<std::vector<AreaEntry>>& lists, const formats::Lwo& model);
bool blowup_hits_main_body(const std::vector<AreaEntry>& entries, const formats::Lwo& model);
// Ship tick 0x51f637–0x51f705: delete the noted blowups (res+0x40 & 0x4000) and return them in the order of ship+0x328, per resource
// first itself, then its children +0x4c (each then goes through 0x529560).
std::vector<int> take_pending_blowups(PowerNet& n);
// Blowup 0x529560 without the main body, part detaching (0x529601–0x529f2a). 0x4645e0 always returns 1 without a network game (0x463cd0).
// Per hit zone entry of resource r (res+0x24, order) with an object: empty the entry (+4, +0x14, +0x18 = 0, 0x529a60–0x529a86),
// then 0x529fd0(object): for the object, then every following sibling (+0x14), each with its subtree (+0x10 first): every resource
// (ship+0x328, each first itself, then its children +0x4c) with an entry on this object goes through 0x511c90 (flag 0x400 → nothing;
// intact → 0x511b40 destroy; flag 0x400, health 0, 0x511da0(0), message 5), then 0x52a0f0: empty all entries on the object.
// Empty entries have object = −1. Returns: the objects that 0x57e6f0 (0x529aaa → 0x57e540) detaches from the ship tree, each with its subtree.
std::vector<int> blowup_detach(int r, PowerNet& net, std::vector<std::vector<AreaEntry>>& areas, const formats::Lwo& model,
                               bool ship_disabled_already, DamageOutcome& out, std::vector<int>* walked = nullptr);   // walked: every object for which 0x52a0f0 ran
// Derived from 0x57e540: ray test (0x57d500) and area test (0x52ea30) walk the node tree; a detached object with its
// subtree hits nothing any more and is no longer on the ship. The port empties the polygons for this (indices stay valid).
void remove_model_subtree(formats::Lwo& model, int obj);
// Blowup 0x529adb–0x529ee8: debris flights 0x52a340 per detached subtree. The list from 0x57e6f0 (depth −1, 0x57e820) contains the
// root and all descendants; per node its pieces of debris fly (pieces(o) ≥ 0) or, for −1, it flies itself (one flight).
// Call before remove_model_subtree. Subtrees detached earlier (all polygons emptied) do not count; a part without polygons
// (file missing) counts as still attached here.
// 0x52a340 draws 5 numbers from the common random generator 0x454090 per flight (0x52a43e, 0x52a495, 0x52a4b8, 0x52a4dd, 0x52a550).
inline constexpr int kDebrisRandomDraws = 5;
int debris_flights(const formats::Lwo& model, int obj, const std::function<int(int)>& pieces);
// The same nodes in order (root, then descendants in pre-order), without subtrees already detached.
std::vector<int> debris_nodes(const formats::Lwo& model, int obj);

// 0x4871c0 / 0x4fe810: point with the smallest squared distance to rel (position in ship space of the target, 0x478390);
// the first wins on a tie. −1 = no points.
int nearest_attack_point(const std::vector<AttackPoint>& pts, const Vec3& rel);

// 0x4fada0 → 0x4fb130: position of the point in ship space = mean of the corners (0x57c240 after scaling 0x57ce10) of polygon
// ref[3] in the object of entry ref[2] of resource ref[0] (child ref[1] if ≥ 0). false = no entry; then the
// ship position applies (0x4fae3e). The assembled model stands for the node chain 0x4f1380 (rest pose of the scene).
bool attack_point_local(const AttackPoint& a, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& areas,
                        const formats::Lwo& model, Vec3& out);

// 0x4f96c0 → 0x4f92c0 → 0x4fb130: position of a subtarget in ship space. Entry: area < 0 → none; kind 1 = resource
// ship+0x328[index] (top, child +0x4c[child] for child ≥ 0, 0x4f9340) → res+0x24[area]; kind 2 = system ship+0x320[index]
// (index < count +0x324, 0x4f9380) → system+0x48[area]; otherwise none. Point = mean of the corners of polygon poly (+0x14) in the
// object of the entry, like attack_point_local. false = no entry (0x4f20e0 then does not fire).
bool sub_target_local(const SubTarget& t, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& res_areas,
                      const std::vector<std::vector<AreaEntry>>& sys_areas, const formats::Lwo& model, Vec3& out);

// 0x4f9340: resource of a subtarget of kind 1 (ship+0x328[index], for child ≥ 0 its child +0x4c[child]); −1 = none/other kind
int sub_target_resource(const SubTarget& t, const PowerNet& net);

// Check of a read point (0x4fd7d0 per point → 0x4fa910) and its subtargets (0x4f94c0). If a point fails,
// 0x4fc2e0 discards the file and generates anew (0x4fa760). shield_segments = ship+0x3a0 (number of surfaces of the shield hull, set only
// for more than one, 0x51556a). Object of the entry missing = pointer +4 null; polygon count = object+0x34. The checks of the list lengths
// against phaser/torpedo count (ship+0x12c/+0x130) are omitted because the reader leaves the lengths 0.
// log receives "Bad system SubIndex (%d)!" (0x5ccd0c).
bool sub_target_valid(const SubTarget& t, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& res_areas,
                      const std::vector<std::vector<AreaEntry>>& sys_areas, const formats::Lwo& model, int shield_segments,
                      std::vector<std::string>* log = nullptr);
bool attack_point_valid(const AttackPoint& a, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& res_areas,
                        const std::vector<std::vector<AreaEntry>>& sys_areas, const formats::Lwo& model, int shield_segments,
                        std::vector<std::string>* log = nullptr);

// Guidance of homing torpedoes 0x487a20, one call per frame (0x4879c0 → plan step 0x476a90 → RGuidePhoton 0x488120),
// in original units (per second, dt in s). w = desired direction (normalised). Fields: pos +0x34, vel +0x40, rot +0x4c (axis · angle
// of the last step), dir +0x58, speed +0x64, maximum +0x68, acceleration +0x6c, turn limit av +0x70, turn acceleration aa +0x74.
// d = +0x88 (flight direction, in the port = normalised velocity); axis = d × w normalised; angle = acos(d · w) (0x47ab50), at most av;
// changed against |rot| by at most aa · dt; rot = axis · angle; dir rotated about the axis (0x47a1e0);
// speed = min(speed + acceleration · dt, maximum); vel = dir · speed; pos += vel · dt.
struct GuidedTorpedo { Vec3 pos{}, vel{}, rot{}, dir{}; double speed = 0, vmax = 0, acc = 0, av = 0, aa = 0; };
void torpedo_guide_step(GuidedTorpedo& t, const Vec3& w, double dt);

} // namespace sfa::game
