#pragma once
// Collisions after the original: sphere test and proximity to celestial bodies (player ship, 0x52c550).
#include <array>
#include <cstdint>

namespace sfa::game {

// 0x52c430: do two spheres touch? First |d| > ra + rb per axis → no, then |d|² > (ra + rb)² → no (all float).
bool spheres_touch(const std::array<double, 3>& a, const std::array<double, 3>& b, double ra, double rb);

// 0x57ea80: does the segment s + d·[0, len] (d normalised) touch the sphere (c, r)? All float as in the original:
// b = d·(c − s), b² − |c − s|² + r² < 0 → no; otherwise f1 = b − r, f4 = b + r and yes if
// (f1 > 0 and len > f4) or (f1 < 0 and f4 > 0) or (f1 < len < f4). "> 0"/"< 0" through the bits (±0 does not count).
bool segment_touches_sphere(const std::array<float, 3>& s, const std::array<float, 3>& d, float len, const std::array<float, 3>& c, float r);

// Axis-parallel bounding box of the main body in the space of the root object: obj+0xe0 min, obj+0xec max (0x57bea0, start ±1e6, all points
// of all parts like the radius 0x57c430). In the port: game::model_box.
struct Box {
    std::array<float, 3> min{}, max{};
};

// 0x52c3b0: position code of a point relative to the box. x < min → 4, otherwise x > max → 8; y < min → 1, otherwise y > max → 2;
// z < min → 0x20, otherwise z > max → 0x10.
int box_outcode(const Box& b, const std::array<float, 3>& p);

// 0x52c030: edge p–q against the box, 1:1 with the quirks of the original:
// - both codes 0 or (c1 & c2) == 0 → hit (no intersection calculation);
// - only if both points lie on the same outer side are planes intersected (line, without t range), with c = c1 or,
//   if c1 = 0, c2. Bit 8 → plane max.x, bit 4 → min.x, bit 1 → max.y (!), bit 2 → min.y (!); then z planes, controlled
//   likewise by bit 1 (max.z) and bit 2 (min.z), which check x and as the second value the z of the previous y intersection against the
//   y limits (stack cell +0x14). Bits 0x10/0x20 are never read.
bool edge_hits_box(const Box& b, const std::array<float, 3>& p, const std::array<float, 3>& q);

// 0x52bd00: box a (position ra/pa, ra = columns right/up/forward as in FlightState::rot) against box b. Only the two corners
// min/max of a are brought into b (0x57aed0 rotation, 0x57ae70 + pa, − pb, 0x57af30 transposed), from them 12 edges
// of an axis-parallel cuboid in b; one edge hits (0x52c030) → yes.
bool box_edges_hit(const Box& a, const std::array<double, 9>& ra, const std::array<double, 3>& pa, const Box& b,
                   const std::array<double, 9>& rb, const std::array<double, 3>& pb);

// Collision of two ships (0x473810, core 0x4725a0). Inputs as in the original: position +0xbc and velocity +0xb0 (ship space) of the
// model node, rotation +0x68 (columns right/up/forward as in FlightState::rot), radius +0x3b0 (float), immovable = controller flag
// 0x100000 (0x482750 → +0x12c). Output: Δv per ship in ship space (double, the original puts it as float to +0x308 and adds
// it to +0x314) and |Δv|.
struct ImpulseBody {
    std::array<double, 3> pos{}, vel_local{};
    std::array<double, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
    float radius = 0.f;
    bool immovable = false;
};
struct ImpulseResult {
    std::array<double, 3> da{}, db{};   // Δv A, Δv B (ship space)
    double mag_a = 0, mag_b = 0;
};
// - A immovable → Δv_B = −2 · v_B (0x474180), Δv_A = 0; otherwise B immovable → Δv_A = −2 · v_A.
// - Otherwise in the centre of mass system (masses r³): n = (p_B − p_A) normalised, u = v − V normalised (0x478280 normalises in place).
//   u_A · n ≤ 0 or |d| = 0 → no collision. θ = min(acos(u_A · n), π/2) (0x47ab50), axis n × (u_A − (u_A·n)n) (0x479110, 0x473650),
//   rotation by −2θ (0x47a1e0/0x4788c0, right-handed) – this mirrors the directions at the plane perpendicular to n.
//   Energy E' = E · (1 − θ/π); v_A' = V + R·û_B · k·|u_A|, v_B' = V + R·û_A · k·|u_B|, k = √(E'/E).
//   Δv = Rotᵀ · (v' − v) (0x478390).
ImpulseResult collision_impulse(const ImpulseBody& a, const ImpulseBody& b);

// Proximity to a celestial body, one state per ship (ship+0x2b0 stage, +0x2b4 body, +0x1c4 next heat damage).
struct BodyProximity {
    int stage = 0;               // 0 clear, 1 "Getting too close to planet", 2 "Too close to planet"
    int body = -1;               // body to which the stage belongs
    uint32_t next_heat_ms = 0;   // +0x1c4
};
struct ProximityStep {
    int warn = 0;                // 1/2: this stage has just been entered (message +0x458 or +0x45c)
    bool heat = false;           // heat damage due: "Hull Body" 2 points, mode 4 (0x52c8c7)
    bool left = false;           // zone left (rumble sound off, 0x530230)
};
// 0x52c66a…0x52c8da for planets and suns after the crash test: in25/in2 = sphere test with 2.5·r or 2·r (r = body radius,
// plus the ship radius). Heat damage every 100 ms as long as the body is the remembered one and the ship is within 2.5·r.
ProximityStep proximity_step(BodyProximity& s, int body, bool in25, bool in2, uint32_t now_ms);

} // namespace sfa::game
