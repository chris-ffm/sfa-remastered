#pragma once
// Leaving warp (WarpOutPlan 0x4a36f0): free flight check and time decision of the node TurnToClear.

#include <cstdint>
#include <functional>
#include <vector>

#include "game/flight.hpp"
#include "data/starsystem.hpp"

namespace sfa::game {

// 0x4da7f0: is the sphere (q, r) ahead of the ray a + t·b (t > 0)? v = q − a (0x470cd0), d = b·v; d ≤ 0 ([0x5a7380] = 0) → no.
// R = min(r·2 ([0x5a7378]), r + 1000 ([0x5a7420])); hit if R² > |v|² − d².
bool ray_blocked(const Vec3& a, const Vec3& b, const Vec3& q, double r);

// 0x4dada0 (step TurnToClear): duration = ftol(seconds · 1000) (0x596b58), expired = elapsed > duration (unsigned).
// Expired and (clear or disabled, +0x1cd & 4) or elapsed > 10·duration → warp (callback warpThem). Otherwise not clear → turn
// (0x4da980), clear → wait. At the first step (state 4) "not expired" applies (start time +0x2c is set).
enum class TurnStep { Wait, Turn, Warp };
TurnStep turn_to_clear_step(uint32_t elapsed_ms, uint32_t duration_ms, bool clear, bool disabled);

// 0x47e170: direction on the sphere around the frame m (columns as node+0x68). v = C·cos θ + A·sin θ (0x4736f0, 0x4735d0) with A = column 0,
// C = column 2 (0x470be0), then v rotated about the axis C by φ (0x47a1e0).
Vec3 sphere_direction(const Mat3& m, double theta, double phi);

// 0x4da980: search a clear direction. If dir is clear (clear, 0x4daba0), true. Otherwise θ = 0, s, 2s, … while θ < π (s = π · 0.0625,
// [0x5a7358], [0x5a7518]); per θ φ = 0, s/sin θ, … while φ < 2π ([0x603258]); the first clear direction sphere_direction(frame, θ, φ)
// goes into dir, returns true. Nothing clear: dir stays, false. frame = rotation node+0x68, turned after 0x479cc0 with column 2 to the input
// direction; the only caller (0x4db073) passes column 2 itself, so the frame stays the rotation (derived).
bool find_clear_direction(const Mat3& frame, Vec3& dir, const std::function<bool(const Vec3&)>& clear);

// Movement in the TurnToClear step (0x4db07e–0x4db1a9): speed = velocity z (node+0xb8) if > 200.0, otherwise 200.0; desired position
// = position + direction · (speed · dt) (output 0), desired direction = direction (output 1), on to RUpdateShipCoords mode 2.
Vec3 turn_to_clear_target(const Vec3& pos, const Vec3& dir, double speed_z, double dt);

// RWarpOut step 0x4db440: x0 = |position − start position| (0x470cd0, 0x47f8b0: (y² + z²) + x²); new distance after 0x47b790 with t = dt,
// u = velocity z at the first step (plan +0x44), vmax = 500000.0 (input 2), acc = 4000.0 (input 1); desired position = position + forward
// (column 2 of node+0x68) · (distance − x0) (0x4736f0, 0x4735d0). Output 0 desired position, output 1 forward.
inline constexpr double kWarpOutAcc = 4000.0, kWarpOutVmax = 500000.0;
Vec3 warp_out_target(const Vec3& pos, const Vec3& start, const Vec3& fwd, double u, double dt);

// Record order of the system reader 0x535dc0 (index = user data ud[+4], which 0x53fbc0 compares with the planet argument).
// kinds: kind +0x30 per chunk in file order (SUN 4 0x53642a, PLAN 1 0x536313, MOON 3 0x5361f3, BELT 6 0x5360d7).
// Pass 1 (0x535f1a): swap every sun with the record at the next free top position. Pass 2 (0x535fb0): from there, while
// position < n − 1: if it is not a planet, swap in the next planet behind it (none left → end, 0x5364cf). Swap by
// rep movs, parent indices +0x34 are carried along (0x536510). Returns: file index per record position.
std::vector<int> system_record_order(const std::vector<int>& kinds);
// The same for the bodies of a system (kind from BodyKind: SUN 4, PLAN 1, MOON 3, otherwise BELT 6): file index per record position
std::vector<int> body_record_order(const std::vector<data::Body>& bodies);

// Body for an id (0x4683a0 through the object list, the same in getplanet 0x41fa90 and 0x53fbc0): id = 0 → first object of kind 4
// (sun), otherwise the object of kind 1 (planet) with ud[+4] = id, that is the record index after system_record_order. Otherwise nullptr.
const data::Body* body_by_id(const std::vector<data::Body>& bodies, int id);

// 0x537450, target sector not shown (0x53754c): position (+8..+0x10) of record idx of the freshly loaded record list (0x535c30, order
// after system_record_order; the bodies must already be at their orbit positions). 0 ≤ idx < count (0x53757f–0x537589), otherwise false.
bool record_position(const std::vector<data::Body>& bodies, int idx, std::array<float, 3>& out);

// Arrival after warp (0x53fbc0): distance in front of the body = 5 · table 0x6068b0[subtype].+0x1c, subtype = (code word +0x2c & 0xf00) >> 8.
// Table set statically in 0x5336df … 0x5340e2 (entries 0–14); other subtypes: −1 (not assigned).
double warp_arrival_distance(uint32_t code);

// Arrival position +0x490 from the planet data (0x53fbc0 → 0x5372d0/0x537450, loaded system): id = ship +0x488;
// id < 0 → id of the sun (0x537d90; its user data is zeroed, 0x5353f6, so 0). id = 0 → sun object (kind 4),
// otherwise the planet object (kind 1) with ud[+4] = id, which is its record index after the reordering (counter 0x535790, 0x5351f2).
// position = body position (node +0xbc), z += −5 · table 0x6068b0[(ud[0] = record +0x2c & 0xf00) >> 8].+0x1c (0x53fce3, 0x5a81f0 = −5).
// No matching body → false (0x53fd10: error text 0x5d08b4, position 0).
bool warp_arrival_position(const std::vector<data::Body>& bodies, int id, std::array<float, 3>& out);

// The same for a target sector that is not shown (0x5372d0 → 0x5373b7, 0x537450 → 0x53754c): record list freshly loaded (0x535c30, bodies
// already at their orbit positions), record idx = id (id < 0 → 0, id of the sun), without a check of the kind; table from the code word of the record
// (0x5373f6). idx outside 0 ≤ idx < count → false (0x53740e, 0x5375ad).
bool warp_arrival_position_records(const std::vector<data::Body>& bodies, int id, std::array<float, 3>& out);

// 0x47c830 GetYOnRamp: x ≤ x1 → y1, x ≥ x2 → y2, linear in between. (x1 ≥ x2 is reported by the original with text 0x5ca3a8; no caller here.)
double ramp_y(double x1, double y1, double x2, double y2, double x);

// Warp arrival: start position z = end position z − 400000 ([0x5a81f4], float, 0x53fdf4); bit pattern ≥ 0xca800000 (so z ≤ −4194304)
// → 0xca7ffffc = −4194303 (0x53fe0d).
float warp_in_start_z(float z);

// RWarpIn2 0x4dcbb0 (WarpInPlan 0x483090: acc = 20000, vmax = 600000).
inline constexpr double kWarpInAcc = 20000.0, kWarpInVmax = 600000.0;

// 0x4dc4d0 (objects) / 0x4dc860 (ships): n = T − q (0x470cd0); every axis |n_i| ≤ R, then normalise (0x478280), dist = length;
// dist = 0 → n = P − T normalised (dist stays 0). Hit if dist ≤ R; then T += n · (R + 10 − dist) ([0x5a7480] = 10).
// R objects = node+0x30 · 2.5 + r_own · 2 (float), R ships = (r_other + r_own) · 2 (float).
bool warp_in_push_target(Vec3& target, const Vec3& pos, const Vec3& q, double r);

// State of the node RWarpIn2: anchor node+0x50, "arrived" +0x44, counter +0x4c, holding direction +0x2c, callback made +0x48.
struct WarpInState {
    bool started = false;
    Vec3 anchor{0, 0, 0};
    bool arrived = false;
    int counter = 0;
    Vec3 hold_dir{0, 0, 0};
    bool done = false;
};
struct WarpInStep {
    Vec3 want{0, 0, 0};   // output 0 (desired position)
    Vec3 dir{0, 0, 0};    // output 1 (desired direction)
    bool callback = false; // callback (0x540010) in this step
};

// 0x57af30: Mᵀ·v (world vector into the frame M), 0x57aed0: M·v (back into the world); calculation x87, stored as float.
std::array<float, 3> frame_offset(const Mat3& m, const std::array<float, 3>& v);
std::array<float, 3> frame_apply(const Mat3& m, const std::array<float, 3>& v);

// 0x57b4f0: rotates M about its own axis i so that the target point in the frame lies in the plane of the axes j and k, axis j towards the target.
// l = Mᵀ·(target − p) (0x57af30, float), k = table 0x5d3f28[i·3 + j] = (0,2,1, 2,0,0, 1,0,0), w = atan2(l[k], l[j]) (fpatan, float).
// R = rotation about x by −w (0x57b2a0), about y by w (0x57b310), about z by −w (0x57b380); M = M·R (0x57b090), float.
// i = j or l[j] and l[k] both ±0: M stays.
void turn_axis_toward(Mat3& m, const Vec3& pos, const Vec3& target, int i, int j);

// 0x57d400(node, target, a, b, c, d): −1 = step off. 0x57b4f0 with (target, axis b → a), (target, axis c → a), then (node position with
// component d + 10 ([0x5a8348]), axis a → d). 0x53fee0 calls (2, 1, 0, 1): forward to the target (yaw, pitch), roll with up = world y.
void point_axes(Mat3& m, const Vec3& pos, const Vec3& target, int a, int b, int c, int d);

// Obstacle in the approach tube (0x4dbcc0): sphere around center with radius r.
struct WarpSphere {
    Vec3 center{0, 0, 0};
    double r = 0.0;
};

// 0x4dbcc0: nearest sphere in the tube ahead of the ship. Frame = ship rotation, column 2 turned onto D (0x479cc0), so that locally
// z = D·(q − P) and x² + y² = |q − P|² − z². Hit if 0 < z ≤ L, x² + y² ≤ R² and z smaller than the best so far (strictly).
// Bodies: R = node+0x30 · 2.5 + r_own · 2 (sun/planet/moon/asteroid, no belt). Then the avoid object of the controller
// (+0x9c, AvoidShip 0x4aa640; sphere around its position with radius +0xc0, default 10000 from 0x4ac5e4), only with avoid and r > 0, same
// tube test without the z comparison: without a previous hit it counts alone (0x4dc07d); otherwise overlapping (r_b + r_a > |a − b|) →
// enclosing sphere R = (|a − b| + r_b + r_a) · 0.5 around b + (a − b)/|a − b| · (R − r_b) (0x4dc1a4); separate and r_b > r_a → the
// avoid object (0x4dc362).
bool warp_in_obstacle(const std::vector<WarpSphere>& bodies, const Vec3& pos, const Vec3& d, double len, WarpSphere& out,
                      const WarpSphere* avoid = nullptr);

// Arc way RWarpIn2 0x4dd05a…0x4ded71 around the obstacle (C, r) for the distance s = profile(x0 = −total length) − x0.
// A = P − C (a, Â), B = T − C (b, B̂), W = (−Â) × (D ⟂ −Â) (0x479110, 0x473650), E = rotation(B̂, W, acos(r/b)) (0x47a1e0).
// Replacement way 0x4deb13 (desired = P + D·s without a ramp, direction D) if r ≥ b, E·Â·a ≥ r, (E ⟂ B̂)·Â·a > 0 or |P − (C + E·r/2)|² ≤ (r/2)².
// a ≤ r (0x4dd47a): Q = rotation(Â, W, −acos(a/r)); small circle around C + Q·r/2 up to C + Q·r, arc on r up to E, straight to T.
// a > r (0x4ddef7): straight to the tangent point C + Q₁·r (Q₁ = rotation(Â, W, −acos(r/a))), arc on r up to C + E·r, straight to T.
// Direction on the arcs = rotation(V, W, −π/2) ([0x603260] = π · 0.5). out = profile output (for the status block).
void warp_in_arc(const Vec3& pos, const Vec3& target, const Vec3& d, double len, const WarpSphere& obs, double dt, Vec3& want, Vec3& dir,
                 double& out);

// One step of RWarpIn2 on the way without an obstacle (0x4ded76) and the status block 0x4df155. target is already shifted around
// objects/ships. First step (state 4): anchor = P, arrived = 0. D = T − P normalised, L = length; L > 3000 → anchor = P.
// x0 = −L, out = braking profile 0x47b610(x0, dt, 0, 600000, 20000), s = out − x0; c = ramp_y(0.6, 0.1, 1, 1, F·D) (F = column 2),
// s *= ramp_y(2000, c, 5000, 1, s); desired = P + D · s, direction = D. Status block: arrived → callback once counter > 3 (+0x48 = 1),
// counter++, desired = P, direction = holding direction; otherwise out ≥ −0.001 ([0x5a7548]) or (anchor − T)·(desired − T) < 0 → holding direction = F,
// arrived = 1.
// target0 = target before the shift (for the anchor check), target = shifted target.
// bodies: spheres for the obstacle search 0x4dbcc0 (hit → arc way instead of the straight way); avoid: avoid object of the controller.
WarpInStep warp_in_step(WarpInState& st, const Vec3& pos, const Mat3& rot, const Vec3& target0, const Vec3& target, double dt,
                        const std::vector<WarpSphere>& bodies = {}, const WarpSphere* avoid = nullptr);

} // namespace sfa::game
