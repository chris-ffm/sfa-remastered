#pragma once
// AI evasion (RUpdateShipCoords mode bit 1, 0x4c0870): building blocks of the ship branch.

#include <array>

#include "game/flight.hpp"

namespace sfa::game {

// Path prediction 0x4a9c20 (after every movement step, controller +0x138/+0x13c/+0x140, count +0x144 = 32 from 0x4ac78b)
constexpr int kPathSteps = 32;
struct PathPrediction {
    int count = kPathSteps;               // +0x144 = 32 already in the setup 0x4ac78b, points 0x470b00 = 0
    std::array<Vec3, kPathSteps> pos{};    // +0x138: position after step i
    std::array<Vec3, kPathSteps> fwd{};    // +0x13c: forward axis (column 2) after step i
    std::array<double, kPathSteps> dist{}; // +0x140: distance covered up to step i
};
// vmax = ship+0x2f4; disabled = ship+0x1cc & 0x400 (speed stays, no acceleration); no_lateral = controller +0x12c & 0x20000 (x/y = 0, no limit)
void predict_path(PathPrediction& out, const FlightState& s, double vmax, bool disabled, bool no_lateral, double dt);

// 0x4f0bb0: speed, acceleration and rotation in ship space from the history (0x51f760).
// pos/rot = node now, h1/r1 = position/rotation one update back (+0x1ec/+0x228), h0 = two back (+0x1e0),
// t1_ms/t0_ms = frame times +0x274/+0x270; vel_node = node+0xb0 (only without times).
struct MotionEstimate {
    Vec3 vel{0, 0, 0}, acc{0, 0, 0}, ang{0, 0, 0};
};
MotionEstimate estimate_motion(const Vec3& pos, const Mat3& rot, const Vec3& vel_node, const Vec3& h0, const Vec3& h1, const Mat3& r1,
                               int t0_ms, int t1_ms);

// 0x4c54d0: number of prediction steps = ceil(max(min(n, 1/dt), 16))
int path_steps(int n, double dt);

// 0x4bf630: smallest distance of two predictions over the first n steps
struct ClosestApproach {
    double dmin = 0;
    Vec3 dir{0, 0, 0};       // (own − other) normalised
    Vec3 own{0, 0, 0}, other{0, 0, 0};
    Vec3 own_fwd{0, 0, 0};
    int step = 1;            // Index + 1
    double dist = 0;         // own path up to there
};
ClosestApproach closest_approach(const PathPrediction& own, const PathPrediction& other, int n);

// 0x4bffb0: like 0x4bf630, but against a body that keeps moving in a straight line (position q, velocity v in world axes): step 0 against q,
// step i (0…n−1) against q + v·dt·(i+1). own_fwd/dist from the own prediction.
ClosestApproach closest_approach_linear(const PathPrediction& own, const Vec3& q, const Vec3& v, double dt, int n);

// 0x4bbdf0: shift the desired position sideways and turn the desired direction away. R = (r_own + r_other) · 1.8 (0x4bfca0), fwd = column 2 now.
void deflect(Vec3& pos, Vec3& dir, const Vec3& fwd, double r, const ClosestApproach& c);

// Evading a phaser beam (0x4bcc40). The beam is the segment A…A+v·dt, which advances by v·dt each step
// (step i: A = q + v·dt·(i+1)); distance point–segment 0x47cb80 with direction v/|v| and – as in the original – the length |v|.
double segment_distance(const Vec3& a, const Vec3& b, const Vec3& u, double len, const Vec3& p);   // 0x47cb80
ClosestApproach closest_approach_beam(const PathPrediction& own, const Vec3& q, const Vec3& v, double dt, int n);
// 0x4bc3c0: side n = (own − A) ⟂ beam direction (for length 0: ⟂ own forward axis), distance s = (own − A)·n;
// only for s < k: offset k − s, otherwise n = 0, offset 0.
struct BeamSide {
    Vec3 n{0, 0, 0};
    double shift = 0;
};
BeamSide beam_side(const Vec3& a, const Vec3& b, double k, const Vec3& own, const Vec3& own_fwd);
// 0x4bc840: desired position += dir·(c·e/step) + (n ⟂ dir)·(√(1−c²)·e/step), c = forward·n; desired direction rotated around forward × n
// by atan2(√(1−c²)·e, c·e + distance).
void deflect_beam(Vec3& pos, Vec3& dir, const BeamSide& side, const Vec3& own_fwd, double dist, int step);
// 0x4bcc40 as a whole: k = R·1.8; deflect only if the smallest distance < k
void avoid_beam(Vec3& pos, Vec3& dir, const PathPrediction& own, const Vec3& q, const Vec3& v, double dt, double r, int n);

// Evading a torpedo without a target (0x4bd900), values in original units (per second): position q (+0x34), velocity v (+0x40),
// initial direction d (+0x58), speed (+0x64), top speed (+0x68), acceleration (+0x6c). Prediction per step: speed' = speed ≥ vmax ?
// speed : min(speed + acceleration, vmax) (without dt), v += d·(speed' − speed), q += v·dt; distance of the segment q_old…q (0x47d1b0).
// Then as for the beam (0x4bc3c0, 0x4bc840), but with B = A + v_end (velocity after the last step).
struct TorpedoState {
    Vec3 pos{0, 0, 0}, vel{0, 0, 0}, dir{0, 0, 0};
    double speed = 0, vmax = 0, acc = 0;
};
void avoid_torpedo(Vec3& pos, Vec3& dir, const PathPrediction& own, const TorpedoState& t, double dt, double r, int n);
// Evading a homing torpedo that targets this ship (0x4be6e0): like 0x4bd900, but per step direction = M · direction
// (M = rotation matrix of the rotation vector rot = +0x4c, 0x478780) and velocity += direction · speed' (as in the original, without subtracting the old speed).
void avoid_guided_torpedo(Vec3& pos, Vec3& dir, const PathPrediction& own, const TorpedoState& t, const Vec3& rot, double dt, double r, int n);

// Evading ships leaving warp (RWarpOut 0x4db440, RWarpIn2 0x4df3f8 → 0x4c2890 → 0x4c1950).
// 0x47ce30: distance point p – segment a…b (direction u normalised, length len); out = closest point of the segment. t = u·(p − a);
// t ≤ 0 → a, len ≤ t → b, otherwise a + u·t.
double point_segment(const Vec3& a, const Vec3& b, const Vec3& u, double len, const Vec3& p, Vec3& out);
// 0x47ea20: distance of two segments p0…p1 and q0…q1. Length 0 (bit comparison): point against segment. Not nearly parallel
// (|u·v| < 0.999999, [0x5a6768]): line solution s = −(p·r)/|p|², t = a + c·s, valid only inside (0 ≤ s ≤ |q|, 0 ≤ t ≤ |p|), out1 on p, out2 on q.
// Otherwise four end points (0x47f0fb): the first smallest value wins; with q0/q1 as the end point – as in the original – out1 holds the end point
// and out2 the point of the own segment.
double segment_segment(const Vec3& p0, const Vec3& p1, const Vec3& q0, const Vec3& q1, Vec3& out1, Vec3& out2);
// 0x4c2890 per ship: d = position of the other − own, lim = own speed z (0x4f0bb0, ship axes) · 40.0 ([0x5a6ea8]); |d| per axis > lim → no.
// rel = velocity own − other (world axes, 0x4715e0); approach = rel · d/|d|; only if approach > 0 and |d|/approach ≤ 1.75 ([0x5a6f00]).
bool warp_avoid_candidate(const Vec3& d, double lim, const Vec3& rel);
// 0x4c1950 (ECX own, EDX other, dt, &desired, &forward): R = min((r_f + r_e)·2, (r_f + r_e) + 2000) ([0x5a6e30], [0x5a6ef8]).
// Start: dmin = |own[0] − other[0]|, segment A…B = other[0]…other[1], point = own[0], step 1. own_first = 0x4f3940 (own before other in
// the processing order): k0 = 0 and own segment from the node position, otherwise k0 = 1 from own[0]; other segment from the node position. Loop j while
// k0 + 2j + 1 < N (N = 0x4c54d0(other.count, dt), as in the original): segments own_prev…own[k0+j] and other_prev…other[j] (0x47ea20);
// smaller → A…B = other_prev…other[j], point = out1, axis/distance = own.fwd[j]/dist[j], step j + 1. dmin < R → 0x4bc3c0, 0x4bc840.
void avoid_ship_warp(Vec3& pos, Vec3& dir, const PathPrediction& own, const PathPrediction& other, const Vec3& own_node, const Vec3& other_node,
                     bool own_first, double r_own, double r_other, double dt);

} // namespace sfa::game
