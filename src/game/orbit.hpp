#pragma once
// Orbits of the celestial bodies (system setup 0x535c30 → 0x484510 → 0x483e90).
// Orbit fields of the record: +0x18 semi-major axis a, +0x1c semi-minor axis b, +0x20 tilt angle about x,
// +0x24 rotation angle about z, +0x28 focal distance c = √(a² − b²) (only the sign is read: direction of revolution), +0x14 period in ticks.

#include <array>
#include <cstdint>

#include "data/starsystem.hpp"

namespace sfa::game {

// 0x47ca50 → 0x47c8e0: angle between two support points (t0, θ0, ω0) and (t1, θ1, ω1) at time t. Only for t0 < t1 and
// (θ0 < θ1, ω0 > 0, ω1 > 0) or (θ0 > θ1, ω0 < 0, ω1 < 0, then computed with negated angles/rates and negated); otherwise false,
// out stays. Calculation (s = (t − t0)/Δt, Δt = t1 − t0): if uniform acceleration fits (θ0 + ω0Δt + ½(ω1 − ω0)Δt == θ1),
// then θ0 + (½(ω1 − ω0)Δt·s + ω0Δt)·s; otherwise with D = Δθ − ω0Δt, k = (ω1 − ω0)Δt / D: θ0 + ω0Δt·s + D·s^k (s = 0 → θ0);
// if ω1 = ω0 or D = 0: linear θ0 + (t − t0)·Δθ/Δt.
bool orbit_segment_angle(double& out, double t0, double th0, double w0, double t1, double th1, double w1, double t);

// 0x483e90 angle: tm = fmod(time, T) (0x598a2a). Circle (a == b, 0x48406b): 2π/T · tm. Otherwise four sections with K = 2πab/T,
// c = √(a² − b²), φ = atan2(b, c), t1 = T·(¼ + c/(2πa)): [0, t1) 0 → φ, [t1, T/2) φ → π, [T/2, T − t1) π → 2π − φ, [T − t1, T) 2π − φ → 2π;
// rates K/(a + c)² at 0 and 2π, K/a² at φ and 2π − φ, K/(a − c)² at π (law of areas). Returned without the offset [+0x1c] (= 0 from 0x535d61).
double orbit_angle(double a, double b, double period, double time);

// Position on the orbit (0x535c30 axes, 0x483e90 position), result as float like +8..+10. N = (0, 0, ±1) rotated about x by angle_x
// (0x57b430), ± = −1 for a bit pattern of +0x28 > 0x80000000; U = (1, 0, 0) rotated about z by angle_z (0x57b4a0); W = U without the N part,
// normalised (0x479110 → 0x478ed0). r = b²/(a − c·cos θ) (θ = 0 is the farthest point a + c); position = centre + N·r cos θ + W·r sin θ.
// centre = position of the parent record, without a parent 0 (0x57b230). time = time from 0x5312e0 (ticks of 50 ms).
std::array<float, 3> orbit_position(const std::array<float, 3>& center, float a, float b, float angle_x, float angle_z, float sign_field,
                                    float period, double time);

// 0x5312e0 stardate: (clock · 20 mod 2³²) / 1000 − [0x603d5c] + [0x603d48], all u32. [0x603d5c] = 86400000 from the game initialisation
// 0x533508; 0x531310 sets base and offset anew, but is only called in the network game (0x460b10, 0x46177b, 0x46188f, 0x46331c) and by
// setstardate (0x418cd4, used in no script). So in the single player game the offset is 0. clock = timeGetTime (ms).
uint32_t stardate(uint32_t clock_ms);

// 0x535c30 when loading the system: every record except the sun (kind 4) gets the orbit position at time `time`, centre = position of the
// parent record; the records are reordered beforehand (planets before moons), hence here planets first, then moons.
// Belts (kind 6, parent = last sun) likewise: BELT 0x536036 reads the same 6 orbit values as PLAN, 0x535c92 leaves out only kind 4.
void place_bodies(std::vector<data::Body>& bodies, uint32_t time);

// Own rotation of a body with a reference body (orbit controller "ObjectOrbitObject", 0x482880: +0xa8 = 10000, because the call 0x5350ef/0x5350f5
// passes 0 → default 0x482b08; 0x483650 on every change of 0x5312e0): w = fmod(time, 10000) / 10000 · 2π ([0x6031e0], 0x48323c),
// R = 0x4799f0(cos, 0, sin, 0, 1, 0, −sin, 0, cos) · 0x479620(axis +0x78 = (0, 1, 0), 1) = identity (axis 1 of R is already (0, 1, 0),
// 0x479769) → node +0x68 (0x483b34). Row by row like the original memory.
std::array<double, 9> body_spin(double time);

// 0x537150 extent of the system view: maximum over all records of a + √(a² − b²) + radius of the size class ((+0x2c & 0xf00) >> 8,
// table 0x6068cc + 36·k, set at 0x5336df–0x5340e2; class 15 never set = 0). Distance for 0x539640 (0x5395c5–0x5395ef):
// extent 0 → 4194304, otherwise extent + 50000.
float system_map_size(const std::vector<data::Body>& bodies);

// Position of a record in the system view (0x53b951–0x53ba92): without an orbit (a = b = 0) the origin, otherwise the orbit position at time
// `time` around the stored position of the parent record (+0x34; −1 = origin).
std::array<float, 3> map_body_position(const std::vector<data::Body>& bodies, size_t i, double time);

} // namespace sfa::game
