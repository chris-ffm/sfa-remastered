#pragma once
// AI flight controller: rule RGoTo (step 0x4d9eb0) and rule RUpdateShipCoords (step 0x4ca510 with 0x4c7d60).
// Both compute with dt in seconds (0x4a9b60) and values as after 0x51b0b0 (· 20 or · 400).
#include "game/flight.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sfa::game {

// 0x47b610: position on a driving profile with the target at 0. x0 = position relative to the target (negative before it), t = time step, u = final speed,
// vmax = cruise speed, acc = braking deceleration. The profile drives at vmax and brakes with acc so that it arrives at 0 with u; the position
// determines the profile time, t is added, the result is the new position (returns: new position < 0). acc = 0: x0 + u·t.
bool profile_position(double& out, double x0, double t, double u, double vmax, double acc);

// 0x47b790: counterpart of 0x47b610, start-up profile from 0. x0 = distance covered, t = time step, u = initial speed, vmax = top speed,
// acc = acceleration. S = (vmax² − u²)/acc · 0.5 ([0x5a66d0]) is the distance up to vmax, T = (vmax − u)/acc the time to get there. Profile time τ from
// x0: x0 < 0 → x0/u (u = 0: position stays, true); x0 < S → (√(x0·acc·2 + u²) − u)/acc ([0x5a66d8] = 2); otherwise (x0 − S)/vmax + T.
// τ' = t + τ; τ' < 0 → u·τ', τ' < T → (τ'·acc·0.5 + u)·τ', otherwise (τ' − T)·vmax + S. vmax ≤ 0 → x0; acc = 0 → u·t + x0.
// Returns: result < 0.
bool profile_position_accel(double& out, double x0, double t, double u, double vmax, double acc);

// 0x479fe0 with 0x478ed0/0x478d10: rotates the unit vector a by the angle ang towards b (a·cos + u·sin, u = part of b perpendicular
// to a, normalised; if it is shorter than 1e-12, a perpendicular of a through the axis with the smallest |a_i|).
Vec3 rotate_toward(const Vec3& a, const Vec3& b, double ang);

struct GotoStep {
    Vec3 pos{0, 0, 0};   // desired position (output 0 of the rule)
    Vec3 dir{0, 0, 1};   // desired direction (output 1)
    bool done = false;   // 0x4da460–0x4da4b2: step < 0.01 and velocity 0 → ship+0x40c = 0 (AI off)
};
// RGoTo 0x4d9eb0: direction to the target, distance; new distance by 0x47b610 (x0 = −distance, final speed 0, vmax, deceleration
// = ship+0x300 · 0.5); desired position = position + direction · step. From 10 units (0x5a7480) before the target on, the direction
// stored last (rule+0x2c, last_dir; initially 0, then column 2 of node+0x68) stays.
GotoStep goto_step(const FlightState& s, const Vec3& target, double dt, double vmax, double acc, Vec3& last_dir);

// RUpdateShipCoords 0x4ca510 → 0x4c7d60 (mode bit 2: 0x4c87c0 first): sets s.target_ang (+0x2b8) and s.target_vel (+0x2dc) so
// that the ship reaches the desired direction and the desired position in the next step, limited per axis by acceleration and
// maximum values. clamp = controller bit 0x20000 not set (0x4ca999). ref = rotation of the reference (Follow: target, GoTo: none) for the roll controller.
void steer_to(FlightState& s, const data::ShipDef& d, const Vec3& want_pos, const Vec3& want_dir, double dt, double vmax, bool clamp,
              bool limit_turn, const Mat3* ref = nullptr);

// Roll controller 0x4c88f0 (from 0x4ca510 after 0x4c7d60): desired ω.z from the rotation before (m0) and after the step (m1). Desired up: in nearly
// straight flight the own up axis or that of the reference (ref = node+0x68), in turns a bank angle (turn rate · 0.25, at most 0.2·π);
// roll error through the driving profile 0x47b610 (wmax_z, wacc_z), limited to w_z ± wacc_z·dt and ±wmax_z.
double roll_rate(const Mat3& m0, const Mat3& m1, const Mat3* ref, double w_z, double dt, double wmax_z, double wacc_z);

// 0x479d80: rotate a towards b by the share t of the angle between a and b (a·b ≥ 1 → a).
Vec3 slerp_toward(const Vec3& a, const Vec3& b, double t);

// RFlyToPointBehind, step 0x4ae2a0 (part of the FollowPlan 0x49d500): desired position and direction for following. Wish point on the sphere
// with radius r = √(D² + R²) around the target: slow target (speed ≤ v1) on the own side, fast one (≥ v2) behind the target (backward axis
// of the velocity · D + side share · R), blended in between; if it lay beyond the target, sideways next to it. Approach with the profile 0x47b610
// (vmax, acc), direction towards the target up to 0.1·r, towards the wish point from 0.2·r on, blended in between. v_t = velocity of the target in ship space.
struct FollowStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 1}; };
// object_variant: RFlyToPointBehindObject, step 0x4afa10 (FollowObjectPlan). Same calculation; only the side axis "beyond the target"
// is written out (0x4b04c9–0x4b05bb): g − dh·(dh·g), normalised (0x478280), replacement axis 0x478d10 only for |dh·g| = 0 (never reached there
// because dh·g > 0) instead of for length < 1e-12 as in 0x479110.
FollowStep fly_to_point_behind(const Vec3& p_own, const Vec3& p_t, const Vec3& v_t, const Mat3& m_t, double d, double r_own, double v1,
                               double v2, double dt, double vmax, double acc, bool object_variant = false);

// RSlowToStop, step 0x4b8f40 (plan "Stop" 0x49c710): shorten the velocity in world axes (rot · vel) by a·dt (|v| < a·dt or |v| = 0 → 0);
// desired position = position + v′·dt, desired direction = column 2 of rot. a = MaxAcceleration z · 0.5 (node during setup).
FollowStep slow_to_stop(const Vec3& pos, const Vec3& vel, const Mat3& rot, double a, double dt);
// SucceedWhenStopped 0x4c4d60: standstill when the two most recent positions (+0x1f8/+0x1ec) and the forward axes
// (column 2) of the two most recent rotations (+0x24c/+0x228) each differ by less than 1e-5 ([0x5a6f28]).
// The history is float in the original; the values are therefore rounded to float before the comparison.
// CoastThenStop 0x4eb000: desired position = position + w·k with w = M·v (velocity in world axes, 0x4715e0); k = dt while coasting,
// afterwards k = e^(−dt/15)·dt ([0x5a75a0] = −1/15, x87 2^(x·log2 e)). desired direction = column 2 of M. position, v, M as float (node+0xbc/+0xb0/+0x68).
FollowStep coast_then_stop(const Vec3& pos, const Vec3& vel, const Mat3& rot, bool coasting, double dt);
// RFlyInDirection 0x4ebfe0 (plan "FlyInDirectionPlan" 0x48c290, command 0x480af0): speed = min(speed, vmax 0x4c31b0) (0x4ec11d);
// desired position = position (node+0xbc, float) + dir · (speed · dt) (0x471560, 0x4735d0), desired direction = dir. Status always 3.
FollowStep fly_in_direction(const Vec3& pos, const Vec3& dir, double speed, double vmax, double dt);
bool ship_stopped(const Vec3& p_last, const Vec3& p_prev, const Mat3& r_last, const Mat3& r_prev);

// 0x47bbd0: driving profile over the segment [0, len]. Before 0 (x0 < 0) it drives evenly at v1, from 0 on it accelerates with acc to vmax and
// brakes with dec so that it arrives at len with u; then on with u. Sa = (vmax² − v1²)/acc·0.5, Sb = (vmax² − u²)/dec·0.5.
// Sa + Sb < len: cruise section; times Ta = (vmax − v1)/acc, T1 = Ta + (len − Sb − Sa)/vmax, Ttot = T1 + (vmax − u)/dec.
// Otherwise peak vp² from √((acc + dec)·(2·len·acc·dec + acc·u² + dec·v1²)), Ttot = ((acc + dec)·vp − acc·u − dec·v1)/(acc·dec),
// Ta = (Ttot·dec − v1 + u)/(acc + dec), Sa = (v1 + acc·Ta/2)·Ta; two special cases first: u > v1 and len ≤ (u² − v1²)/acc/2 → 0x47b790
// (v1 → u with acc); u ≤ v1 and (v1² − u²)/dec/2 ≥ len → 0x47b610(x0 − len, t, u, v1, dec) + len.
// Profile time from x0, then t, from that the new position; returns: result < 0. Edge cases: vmax ≤ 0 → x0; acc ≤ 0 → v1·t·x0 (as in the
// original, fmul instead of fadd); dec ≤ 0 → 0x47b790(x0, t, v1, vmax, acc); v1 ≤ 0 with x0 < 0 → x0 and false; u ≤ 0 with x0 ≥ len → x0 and true.
bool profile_position_run(double& out, double x0, double t, double len, double v1, double vmax, double u, double dec, double acc);

// 0x47c210: driving profile with an intermediate point. Like 0x47b610 (target at 0, position x0 negative before it, step t), but from position x1 (≤ 0) on
// the top speed v1 applies instead of vmax; speed u at the target. Braking with acc to v1 before x1 and to u before the target.
bool profile_position2(double& out, double x0, double t, double x1, double u, double v1, double vmax, double acc);

// 0x47b930: driving profile with a slow section. Approach at vmax, from xb = −(vmax² − v1²)/dec/2 on brake to v1 (reached at 0), at v1 up to
// len, then with acc to vmax. Returns: result < 0. Edge cases: vmax ≤ 0 → x0; dec = 0 → vmax·t + x0; acc ≤ 0 →
// 0x47b610(x0, t, v1, vmax, dec).
bool profile_position_slow_zone(double& out, double x0, double t, double len, double v1, double vmax, double dec, double acc);

// 0x47c580: driving profile over two speeds. Up to 0 (x0 < 0) uniform at v1, then with acc to v2, at v2 up to len, then with acc to
// vmax; no braking. Returns: result < 0. Edge cases: v1 ≤ 0 → x0; acc ≤ 0 → v1·t + x0; (v2² − v1²)/acc/2 > len →
// 0x47b790(x0, t, v1, vmax, acc).
bool profile_position_two_speed(double& out, double x0, double t, double len, double v1, double v2, double vmax, double acc);

// 0x47ab50: acos with limits (> 1 → 0, < −1 → π)
double acos_clamped(double x);

// 0x478ed0 (through 0x479110): u = b − a·(a·b), normalised; too short (< 1e-12) → replacement axis 0x478d10
Vec3 perp_unit(const Vec3& a, const Vec3& b);
// 0x478d10: perpendicular to a through the axis i with the smallest |a_i| (the first on a tie): e_i − a·a_i, normalised (0x478280)
Vec3 any_perp_unit(const Vec3& a);

// 0x47a1e0: rotate v about the axis (normalised) by the angle ang: mat_vec(rotation_from_vector(axis·ang), v)
Vec3 rotate_about(const Vec3& v, const Vec3& axis, double ang);

// RCameraFollow 0x4e1370: desired position and direction of a camera that follows the target (position pt, rotation mt). The camera aims for the point
// G = pt + K·r on the cone with opening cone around the backward axis B = −column2(mt), on the side of the camera. If the camera is inside the cone
// or far enough before K, it drives straight to G (0x4e30b0, profile 0x47b610), otherwise on the tangent to the sphere with radius r and then
// on the arc (profile 0x47c210, arc speed 0x4c3130). desired direction = towards the target. vmax = 0x4c31b0, acc = +0x300 · 0.5, wmax = +0x2d0/+0x2d4.
// Closer than r (0x4e1f02): centre X = pt + K·r/2. |P−X| ≥ r/2: φ = acos(dist/r), g = rotation(d̂, W, φ), Q = pt + g·r/2,
// x = 0x47bbd0(−φr, dt, (acos(g·B) − cone)·r, arc speed(r/2), arc speed(r), 0, acc, 2·acc); x < 0: circle around Q (x/(r/2)), otherwise around pt (x/r).
// |P−X| < r/2 (0x4e2620): T = rotation(K, W, −π/2), M = (G + pt)/2, a = (P−M)·K, b = (P−M)·T, e = (r²/4 − a² − b²)/(2b), S = M − T·e,
// R = √(e² + r²/4), arc = acos(ĉ·ĝ)·R (ĉ, ĝ from S to P, G), x = 0x47b610(−arc, dt, 0, arc speed(R), acc); before G on the circle around S,
// then from G on rotation(ĝ, W, π/2) by x. Always returns true.
struct CamFollowStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 1}; };
bool camera_follow_step(const Vec3& pc, const Vec3& pt, const Mat3& mt, double dt, double r, double cone, double vmax, double acc,
                        float wmax_x, float wmax_y, CamFollowStep& out);

// 0x4c95e0: set the camera directly (without physics). Position = pos (as float), desired v and ω = 0; rotation such that the forward axis (column 2)
// points along dir; with a reference (ref ≠ nullptr) additionally rolled about the line of sight until the up axis (column 1) matches that of the reference.
void place_camera(FlightState& cam, const FlightState* ref, const Vec3& pos, const Vec3& dir, double dt);

// Action 160 (0x52d1b0): offset of the external camera in ship space per mode 1–5 (jump table 0x52d2ec, 0x57b1c0 = (x, y, z), float):
// (−1, 0.5, −1), (−1, −0.5, 1), (1, −0.5, −1), (1, 0.5, 1), (0, 0.25, −1); normalised (0x57ae10), times ship radius (0x512ff0 =
// root node +0x30, the same value as ship+0x3b0; without a model [0x5a7d4c] = 0) · 5 ([0x5a7f00], 0x57b210). Mode 0 (cockpit) → 0.
Vec3 camera_mode_offset(int mode, float radius);
// RCameraFollow2 0x4e43a0 (plan CameraFollowPlan2 0x494d90, command 0x482c10 "ordered to CameraFollow2"): position = p_t + M_t·v (0x4715e0,
// 0x4735d0), direction = p_t − position (0x470cd0). The first three steps set it like this (counter plan+0x2c < 3); then 0x4e3640 takes over.
// Output through RUpdateShipCoordsX 0x4ca200 with the followed ship as reference (0x494d90 → 0x4ca3e0).
CamFollowStep camera_follow2_target(const Vec3& pt, const Mat3& mt, const Vec3& off);
// RCameraFollow2 from the fourth step on (0x4e49f2) with tracking 0x4e3640. Camera: position pc (node+0xbc), history h1 = +0x1ec, h0 = +0x1e0,
// frame time t_prev = +0x274 · 0.001 ([0x5a7568]), rotation mc (node+0x68). Target: position pt, rotation mt, velocity vt (ship space, 0x4af770),
// values of the target vmax_t (0x4c31b0), acc_t (+0x300), w_t (+0x2d0/+0x2d4/+0x2d8), wacc_t (+0x2e8).
// 0x4e43a0: vmax = max(vmax_t · 1,2, 800) ([0x5a7528], [0x5a7570]), acc = acc_t · 1,2, ω = max3(w_t) · 1,1 (0x4e50c0, [0x5a7578]).
// S = pt + mt·off, W = mt·vt, Q = pc + W·dt, Δ̂ = (S − Q)^, L = |S − Q|, vm = max(vmax − Δ̂·W, 1) ([0x5a73c8]),
// x = 0x47b610(−L, dt, 0, vm, acc), Pn = Q + Δ̂·(x + L), direction = (pt − Pn)^, zero → column 2 of mc (0x470be0).
// 0x4e3640: V̂ = (pc − h1)^ (L1), ω_old = ((h1 − h0)^ × V̂)^ · acos((h1 − h0)^·V̂)/t_prev (0 for L1 = 0, |h1 − h0| = 0 or a zero axis),
// wmax = ω · 1.5 ([0x5a74b0]), D̂ = (Pn − pc)^ (L2). L1, L2 ≠ 0: F = turn_step(V̂, D̂, dt, wmax, wacc_t), ω_new = (V̂ × F)^ · acos(V̂·F)/dt
// (zero axis → 0); otherwise ω_new = 0. Per axis ω = clamp(ω_new, max(ω_old − dt·wacc, −wmax), min(ω_old + dt·wacc, wmax)).
// Direction of motion F' = D̂ for L1 = 0, otherwise V̂ rotated about ω by |ω|·dt (0x47a1e0; ω = 0 → V̂). v = (Pn − pc)·F'/dt, v_old = |pc − h1|/t_prev,
// u = clamp(v, max(v_old − acc·dt, −vmax), min(v_old + acc·dt, vmax)). Output position = pc + F'·u·dt, direction as above.
// clamp(x, lo, hi) as in the original (0x4e3c54, 0x4e3f3e): lo < hi → x < lo: lo, x > hi: hi; otherwise (lo ≥ hi) → x < hi: hi, x > lo: lo; otherwise x.
CamFollowStep camera_follow2_track(const Vec3& pc, const Vec3& h1, const Vec3& h0, double t_prev, const Mat3& mc, const Vec3& pt,
                                   const Mat3& mt, const Vec3& vt, const Vec3& off, double dt, double vmax_t, double acc_t,
                                   const Vec3& w_t, double wacc_t);

// RFlyToPointBehindX 0x4b23b0, step 0x4b1820 (inputs own, target, d1, d2; outputs B0 = position, B1 = direction; always reports 3).
// Target through 0x4aaa70 (position p_t 0x4a2620, rotation m_t 0x4af800), own position node+0xbc (float). L = √(d2² + d1²) (0x4b1ae3),
// u = normalised(p_t − p_own) (0x470cd0, 0x478280), B = −column 2 of m_t (0x470be0, 0x47e0f0), c = B·u (sum (y + z) + x).
// |c| = 1.0 ([0x5a6e58]) → W = 0x478d10(B); otherwise W = normalised(B·c − u). D = normalised(B·d1 + W·d2) (0x471560, 0x4735d0, 0x478280),
// position = p_t + D·L (0x4736f0, 0x4735d0), direction = column 2 of m_t.
struct PointBehind { Vec3 pos, dir; };
PointBehind point_behind_x(const Vec3& p_own, const Vec3& p_t, const Mat3& m_t, double d1, double d2);
// RTurnToShip 0x4babb0, step 0x4ba840 (always reports 3): position = own node position (+0xbc, float), direction = normalised(p_target − p_own)
// (0x470cd0, 0x478280); if it is (±0, ±0, ±0) (0x4ba9a2), column 2 of the target rotation (node+0x68 float, 0x470be0).
PointBehind turn_to_ship(const Vec3& p_own, const Vec3& p_t, const Mat3& m_t);

// 0x47b930: arc profile (position x0 on the path, step t). Before 0 it brakes from vmax with a1 to u, drives at u from 0 to len, then
// accelerates with a2 to vmax. vmax ≤ 0 → x0; a1 = 0 → x0 + vmax·t; a2 ≤ 0 → 0x47b610(x0, t, u, vmax, a1). Returns: result < 0.
bool profile_position_arc(double& out, double x0, double t, double len, double u, double vmax, double a1, double a2);

// REvasiveDive, step 0x4ccdd0 (rule 0x4cd520): approach to the holding distance R with final speed u. D = |P_t − P_own|, Δ̂ towards the target.
// Done flag (new every step): first step (first, status 4) and R + 1000 > D (0x4cd113–0x4cd130). Only if the cloak waiting time
// w (0x471e70) > 0 and R < D: g = V_t·Δ̂ + (D − R)/(w + 0.4) (0x4cd163–0x4cd198); g ≤ 0 → flag, g = 0; g < vmax → vmax = g.
// x = driving profile 0x47b610(R − D, dt, u, vmax, acc); desired position = P_own + Δ̂·(x − (R − D)), desired direction Δ̂ (0x4cd251–0x4cd375).
// Result 3 as long as x < 0, R ≤ D and no flag; otherwise 1 (0x4cd37a–0x4cd3eb).
struct EvasiveDiveStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; int status = 3; };
EvasiveDiveStep evasive_dive_step(const Vec3& p_own, const Vec3& p_t, const Vec3& v_t, double r, double u, double dt, double vmax,
                                  double acc, double wait, bool first);
// Waiting time wait for it, 0x471e70: n = 0x471e30 (without "Cloak" ship+0x368 or fully visible, flag 0x10, → 0; otherwise
// trunc((0.95 − opacity node+0xf8) · 80), negative → 0); w = n · dt; with cloak flag 6 and MinRecloak +0x428 > time decloaked +0x430
// additionally + (MinRecloak − time decloaked).
double evasive_dive_wait(bool has_cloak, uint32_t cloak_flags, float alpha, float min_recloak, float time_uncloaked, double dt);

struct Ran2;   // game/combat.hpp
// FindEnemyTarget, step 0x4fdb30 (rule 0x4fe1a0, inputs ship, r_far, r_near; WaitClose/WaitMid/WaitAfar through 0x4a0fd0).
// cands = positions (node+0xbc, float) of the eligible ships in list order (without itself, flags 0x4400004, "external
// camera", another sector 0x4c31e0, without an enemy entry 0x4aa790). Pass 1: the first ship with |own − c| < r_near per axis
// (0x470cd0, 0x4fdd38–0x4fdd6c) – none → −1. Pass 2 over the same ships: d = c₁ − own with the position c₁ of the hit from
// pass 1 (ebp−0xb8 is not reloaded, 0x4fdf0f), one axis |d| < r_far → d normalised (0x478280, |d| = 0 → length 0),
// value = (random 0x47abe0 + 5) · (d·f + 4) · r_near/|d| with f = column 2 of the rotation (0x470be0(…, 2)); the largest wins (strictly
// larger, the first is always taken). Result index into cands.
int find_enemy_target(const Vec3& own_pos, const Mat3& own_rot, const std::vector<Vec3>& cands, double r_far, double r_near, Ran2& rng);

// REvasiveVeer, step 0x4cd800 (rule 0x4cf5d0): turning away on an arc with radius d and angle theta which begins at the point P_t − Ê·dist
// (Ê = direction to the target at the first step, rule +0x30) and leads away to the side U (U = backward axis of the target perpendicular to Ê,
// rule +0x48). Three ways (0x4cde92): tangent to the circle with start-up profile 0x47b790, arc directly with arc profile 0x47b930, straight on in
// the exit direction (sets rule +0x9c). acc = +0x300, vmax = 0x4c31b0, v = arc speed, cloak = cloaking device +0x368.
// Result 1 (done) as soon as the distance to the target at the start of the step is > 4000 (with cloaking > 6000), otherwise 3.
struct EvasiveVeerState { bool first = true; Vec3 e{0, 0, 0}; Vec3 u{0, 0, 0}; bool straight = false; };
struct EvasiveVeerStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; Vec3 side{0, 0, 0}; int status = 3; };
EvasiveVeerStep evasive_veer_step(EvasiveVeerState& st, const Vec3& p_own, const Vec3& p_t, const Mat3& m_t, double d, double theta, double v,
                                  double dist, double dt, double vmax, double acc, bool cloak);

// RCantGetAwayFrom, step 0x4b9d80 (constructor 0x4ba250: ring buffer with 10 entries, all 0). Every step distance
// D = |P_t − P_own| and dt go into the ring (0x4ba033). If vmax (0x4c31b0) differs from the node speed +0xb8 → 3. Otherwise over the entries 1–9:
// span max − min of the distances (entry 0 as the initial value) and sum S of the times; S ≤ 0 or (max − min)/S ≥ vmax·0.1 ([0x5a6e98]) → 3.
// If the own forward axis points away from the target (fwd·Δ̂ < −0.5, [0x5a6ed0]) → 2 (escape failed), otherwise 3.
struct CantGetAwayState { double dist[10]{}; double dt[10]{}; int index = 0; };
int cant_get_away_step(CantGetAwayState& st, const Vec3& p_own, const Vec3& fwd, const Vec3& p_t, double dt, double vmax, double speed);

// RWithinRange, step 0x4b9a60: Δ = P_t − P_own (0x470cd0); |Δ|² < r² → 1, otherwise 3 (0x4b9bb6–0x4b9c0a).
int within_range_step(const Vec3& p_own, const Vec3& p_t, double r);

// 0x470800(own, target): view f = column 2 of the orientation own+0x68 (0x470be0(2)), Δ = P_target − P_own (both +0xfc → +0xbc, 0x470cd0),
// normalised (0x478280, length 0 stays a zero vector). True if |f·Δ̂| < 0.3 (0x5a64e8): target abeam, but also exactly behind (fabs).
// A target at the same spot counts as abeam (dot product 0).
bool sideways_to(const Vec3& fwd, const Vec3& p_own, const Vec3& p_t);

// 0x47e4e0(θ, w, a1, a2): duration of a turn by θ with top speed w, start-up a1, braking a2 (all > 0, otherwise 1e30 `0x5a6738`).
// s1 = w²/(2·a1), s2 = w²/(2·a2) ([0x5a66d0] = 0.5); s1 + s2 < θ → (θ − s1 − s2)/w + w/a1 + w/a2, otherwise √(2·θ·a1·a2·(a1 + a2))/(a1·a2).
double turn_profile_time(double theta, double w, double a1, double a2);

// Bank for 0x4c3320: fore = direction forward (0x4f05b0/0x4f0360), rest = remaining lock time from 0x4fd970/0x4fda50 (−1 = not available).
struct ArcBank {
    bool fore = true;
    int rest = -1;
};
// 0x4c3320(ship, mask): fire power of the banks in one direction (mask 4 = front, 8 = rear, otherwise all).
// Phasers: Σ max(0, 10 − rest) over available banks ([0x5a6e40] = 0) · PrimaryDamage (+0x134) · 0.1 ([0x5a6e98]);
// torpedoes likewise with SecondaryDamage (+0x168). Quirk: the tube loop stops as soon as the number of counted tubes reaches the stock
// (+0x182), only after counting; with a stock of 0 the first available tube still counts.
double arc_firepower(const std::vector<ArcBank>& phasers, const std::vector<ArcBank>& tubes, int primary_damage, int secondary_damage,
                     int torpedo_stock, int mask);

// RTractorFight1 0x4c42b0, step 0x4c34c0. Rule state +0x2c kind, +0x30 limit, +0x34 counter (constructor 0, 0x4c435d).
struct TractorFight1State {
    int mode = 0, limit = 0, counter = 0;
};
struct TractorFight1Step {
    Vec3 pos{0, 0, 0}, dir{0, 0, 0};
};
// Counter ≥ limit → evaluate anew (counter 0): E = (PrimaryDamage + SecondaryDamage) · 0.25 ([0x5a6f08]); E ≥ front and E ≥ rear → kind 3,
// otherwise rear > front → 2, otherwise 1. Otherwise counter + 1. D̂ = normalised(P_own − P_target) (0x470cd0, 0x478280); desired: kind 1 −D̂ (towards the target),
// kind 2 D̂ (away), otherwise perp_unit(column 2 of M_target, D̂) (0x479110). θ = acos(F·desired) (F = column 2 of M_own). On re-evaluation
// limit = trunc(max(2, turn_profile_time(θ, w·0.35, a, a))) + 10 ([0x5a6f10], [0x5a6e30]; w = +0x2d0 + +0x2d4, a = +0x2e8 + +0x2ec).
// quirk: the comparison direction [ebp-0x70] is zero on every call (0x4c3561), so cos θ > 0 → dir = rotate_toward(F, desired, θ)
// (0x479fe0), otherwise dir = desired. pos = P_own + dir · dt · vmax (0x471560, 0x4735d0). Result always 3 (1 without a target, in the engine).
TractorFight1Step tractor_fight1_step(TractorFight1State& st, const Vec3& p_own, const Mat3& m_own, const Vec3& p_t, const Mat3& m_t,
                                      double dt, double vmax, double front, double rear, int damage_sum, double w_sum, double acc_sum);

// 0x4c87c0: rotate the forward axis fwd one profile step (0x47b610 with −angle, final speed 0, wmax, wacc) towards the desired direction want.
Vec3 turn_step(const Vec3& fwd, const Vec3& want, double dt, double wmax, double wacc);

// RSpinAt 0x4ed340 (factory; arguments own, target), step 0x4ecae0: desired v (+0x2dc…) = 0; desired ω.y (+0x2bc) = π/6 ([0x5a7358] ·
// [0x5a75b8]). Δ̂ = (P_target − P_own) normalised (0x470cd0, 0x478280), A/B/C = columns 0/1/2 of the own rotation (0x470be0),
// P̂ = Δ̂ without the B part, normalised (0x4736f0, 0x4735d0). F = turn_step(Δ̂, P̂, dt, w, w) with w = min(+0x2e8, +0x2ec) for both limits,
// θ = acos(Δ̂·F) (0x47ab50). θ > 0.01 ([0x5a7510]): axis = P̂ × Δ̂ normalised (0x473650), +0x2b8 = (axis·A)·θ/dt,
// +0x2c0 = (axis·C)·θ/dt; otherwise both 0. Writes only desired v/desired ω, result always 3.
void spin_at_step(FlightState& s, const data::ShipDef& d, const Vec3& p_t, double dt);

// 0x47f8f0: collision check of two spheres (position, velocity, radius). ŵ = (V_a − V_b) normalised, Δ = P_b − P_a, D = |Δ|, R = r_a + r_b.
// D ≤ R → gap 0, time 0, hit. |V_a − V_b| = 0 → no hit, gap/time **not set** (set = false). c = Δ̂·ŵ ≤ 0 →
// gap D − R, time 0. acos(c) ≤ asin(R/D) → gap 0, time = (D·c − √(R² − D²(1 − c²)))/|w|, hit. Otherwise gap = smallest
// distance − R, time = Δ·ŵ/|w|.
struct SphereSweep { bool hit = false; bool set = false; double gap = 0.0; double time = 0.0; };
SphereSweep sphere_sweep(const Vec3& p_a, const Vec3& v_a, double r_a, const Vec3& p_b, const Vec3& v_b, double r_b);

// 0x4ec480: evasion direction. û = Δ̂, rotated towards F with a weight: w = g·h1·h2 with g = ramp(1 → 0; 10 → 1; |V_a|),
// h1 = ramp(R → 1; 2.5·R → 0; gap), h2 = ramp(1.5 → 1; 2.25 → 0; time) from 0x47f8f0; any stage ≤ 0 → û = Δ̂.
// n = perp_unit(V̂_b, (P_b − P_a)^), F = turn_step(fwd, −n, dt, wmax, wacc), û = slerp_toward(Δ̂, F, w).
// unset = true: 0x47f8f0 did not write gap/time (equal velocities); the original then reads leftovers on the stack.
// Reachable only with |V_a| > 1 and V_a = V_b exactly; in M01 (gdb 2026-11-30, 400 calls from 0x4d36e4) the mine always stood still,
// so the watcher 0x4ec560 aborted before. Port: û = Δ̂ (assumption K60).
Vec3 evade_direction(const Vec3& p_a, const Vec3& v_a, double r_a, const Vec3& p_b, const Vec3& v_b, double r_b, double dt, double wmax,
                     double wacc, const Vec3& fwd, const Vec3& dhat, bool* unset = nullptr);

// RStopAndFace, step 0x4ea600: Δ = P_t − P_e, D = |Δ|, û = evade_direction(…). d > D (too close) → profile 0x47b610(D − d, dt, 0, vmax, a),
// s = x − (D − d), desired = P_e − û·s (back off); otherwise desired = P_e. Direction û, result always 3.
struct StopAndFaceStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; bool unset = false; };
StopAndFaceStep stop_and_face_step(const Vec3& p_e, const Vec3& v_e, double r_e, const Vec3& p_t, const Vec3& v_t, double r_t, const Vec3& fwd,
                                   double d, double dt, double vmax, double acc, double wmax, double wacc);

// 0x4ec9e0(P_e, desired, û, dt, w): p = (desired − P_e)·û; if dt·w > p, desired is pushed forward by û·(dt·w − p).
void min_lead(const Vec3& p_e, Vec3& soll, const Vec3& dir, double dt, double w);

// RStickToTargetShip, step 0x4d3200 (A0 own, A1 target, A2 holding distance R; the step does not read A3–A5):
// û = evade_direction(…), vmax' = max(10, vmax − V_t·û); base = P_e + V_t·dt; R > D → x0 = D − R, s = x0 − x, otherwise x0 = R − D,
// s = x − x0 (x = profile 0x47b610(x0, dt, 0, vmax', a)); desired = base + û·s, then min_lead with ramp(100; 0.8; 300; 0.3; |V_t|)·|V_t|.
// Result 1 only with stage < 1 and D < 0.65·R, otherwise 3.
struct StickToTargetStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; bool done = false; bool unset = false; };
StickToTargetStep stick_to_target_step(const Vec3& p_e, const Vec3& v_e, double r_e, const Vec3& p_t, const Vec3& v_t, double r_t,
                                       const Vec3& fwd, double r, double dt, double vmax, double acc, double wmax, double wacc,
                                       int difficulty);

// 0x4d3fa0 (helper step of REvasiveEscape, ecx = own, edx = target): turn away from the target for one tick and adjust the velocity.
// M1 = M_e · R(ω·dt) (ω = +0x2c4…, 0x478620 with edx = left), d̂ = normalised(P_t − P_e), w = perp_unit(d̂, column 2 of M1),
// axis A = d̂ × w. θ runs from −θmax in steps of θmax/8 to θmax + step/10 (θmax = 0.5·(+0x2e8 + +0x2ec)·dt²) and stays at the
// last θ with w·(R(A·θ)·M1·v) ≥ 0; M* = R(A·θ*)·M1. Velocity x/y ± +0x2f8/+0x2fc·dt depending on the sign of w·column 0/1 of M*;
// velocity z runs in 12 stages from v_z + +0x300·dt down to v_z − 0.5·+0x300·dt until (M*·v − V_t)·d̂ ≤ 0.
// dir = column 2 of M*, pos = P_e + M*·v·dt. v_e_local = node+0xb0, v_t = V_t in world coordinates, ang_acc = +0x2e8…, lin_acc = +0x2f8….
struct TurnAwayStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; };
TurnAwayStep turn_away_step(const Vec3& p_e, const Mat3& m_e, const Vec3& v_e_local, const Vec3& w_e, const Vec3& p_t, const Vec3& v_t,
                            double dt, const Vec3& ang_acc, const Vec3& lin_acc);

// REvasiveEscape, step 0x4d52d0 (rule 0x4d5f80, fields +0x2c escape vector, +0x44 counter, +0x48 interval, all 0).
// d̂ = normalised(P_e − P_t). Counter +1; when it reaches the interval: interval = ftol(ran2·(b − a)) + a, counter 0 and a new escape vector
// esc = ran2·k·w1 + (ran2·2 − 1)·k·w2 with k = tan(π/4), w1 = perp_unit(d̂, −F_t), w2 = d̂ × w1. If the own nose points away from the target
// (F_e·d̂ > cos 0.6π): dir = normalised(d̂ + perp_unit(d̂, esc)·|esc|), pos = P_e + dir·vmax·dt; otherwise 0x4d3fa0. Result |P_e − P_t| > c → 1, otherwise 3.
struct EvasiveEscapeState { Vec3 esc{0, 0, 0}; int count = 0; int interval = 0; };
struct EvasiveEscapeStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; int status = 3; };
EvasiveEscapeStep evasive_escape_step(EvasiveEscapeState& s, int a, int b, double c, const Vec3& p_e, const Mat3& m_e, const Vec3& v_e_local,
                                      const Vec3& w_e, const Vec3& p_t, const Mat3& m_t, const Vec3& v_t, double dt, double vmax,
                                      const Vec3& ang_acc, const Vec3& lin_acc, Ran2& rng);

// RDiveToSide, step 0x4d6130 (rule 0x4d6f00; field +0x2c side vector, +0x2c…+0x50 to 0, +0x54 = 15, +0x58 = 35; only +0x2c is
// read). d̂ = normalised(P_t − P_e), D = |P_t − P_e|. Side b = −perp_unit(d̂, column 2 of M_t) while +0x2c is zero, otherwise
// perp_unit(d̂, +0x2c); b → +0x2c. D ≤ r: dir = b, rest 0. Otherwise E = b rotated about the axis d̂ × b by asin(r/D), dir = normalised
// (P_t + E·r − P_e), rest = the length before. pos = P_e + dir·vmax·dt. rest < vmax·dt → 1, otherwise 3.
struct DiveToSideStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; int status = 3; };
DiveToSideStep dive_to_side_step(Vec3& side, double r, const Vec3& p_e, const Vec3& p_t, const Mat3& m_t, double dt, double vmax);

// RDiveToHit, step 0x4ed4e0 (rule 0x4ede80; +0x2c phase, +0x30 start, +0x34 end, 0 in the constructor). d̂ = normalised(P_t − P_e),
// D = |P_t − P_e| (0x470cd0, 0x478280). Phase 0 (approach): D < 1000 ([0x5a7948]) and (F_e · d̂ < 0 ([0x5a7940], F_e = column 2 of M_e)
// or impact store +0x314 ≠ 0) → turn away 0x4ede40; after that, independently, D < 100 ([0x5a7950]) → 0x4ede40 again; dir = d̂.
// Phase 1 (departure, phase at the start of the tick): (R_t + R_e + 3000) + ran2·2000 < D or end < clock → phase 0; dir = −d̂ (0x47e0f0).
// 0x4ede40: start = clock, end = start + ftol((ran2·3 + 2.5)·1000), phase 1. pos = P_e + dir·dt·vmax (0x471560, 0x4735d0). Always 3.
// The original reads the own and the other velocity (node+0xb0 or 0x4af770) but does not use them.
struct DiveToHitState { int phase = 0; uint32_t t0 = 0, until = 0; };
struct DiveToHitStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; int status = 3; };
DiveToHitStep dive_to_hit_step(DiveToHitState& st, uint32_t now, Ran2& rng, const Vec3& p_e, const Mat3& m_e, const Vec3& impulse,
                               const Vec3& p_t, float r_e, float r_t, double dt, double vmax);

// 0x4b2520: circling the target on the sphere with radius d in the plane that h = normalised(P_e − P_t) (D = 0 → (0,0,1)) and u =
// span perp_unit(h, w); axis c = h × u. D ≥ d: tangent point G = P_t + rotate_toward(h, u, acos(d/D))·d, profile 0x47b610
// (x0 = −|G − P_e|, final speed arc_v, vmax, acc) gives s; s ≤ 0 → straight to G (pos = P_e + Δ̂·(s + L), dir = Δ̂), otherwise s on
// along the circle. D < d: Thales circle with radius d/2 around Q = P_t + rotate_about(h, c, a)·d/2 (a = acos(D/d)), step dt·arc_v; if
// the arc 2a·d/2 is not enough, the rest on the circle d. Desired direction on the circle = radius vector rotated about c by π/2 ([0x603240], 0x4a9b10).
struct OrbitStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; };
OrbitStep orbit_step(const Vec3& p_e, const Vec3& w, const Vec3& p_t, double d, double arc_v, double dt, double vmax, double acc);

// RFlyToOrbit, step 0x4b35b0 (rule 0x4b3b20 "RFlyToOrbit" 0x5cc1a8; inputs own, target, d, arc_v, axis w; outputs position, direction,
// axis). Calls orbit_step(P_e, w, P_t, d, arc_v, dt, vmax, acc) (0x4b38f9) and writes the third output back into the axis: 0x4b2520
// stores the desired direction there in all branches (0x4b28dc, 0x4b2b3e, 0x4b3131, 0x4b33b0), so the circle plane follows the last
// desired direction. Result always 3 (0x4b39c5).
OrbitStep fly_to_orbit_step(Vec3& axis, const Vec3& p_e, const Vec3& p_t, double d, double arc_v, double dt, double vmax, double acc);
// RFleeEnemies 0x4d77b0 ("RFleeEnemies" 0x5cc940), step 0x4d70c0 (input own, outputs position, direction). Per enemy q:
// d = P_e − q (0x470cd0), L = |d| (0x478280); L ≤ 0 → skip (0x4d72bf); S += d̂ / L (0x473770, i.e. d / L², the weight grows with
// closeness quadratically); remember the smallest L. No enemy: position = P_e, direction = fwd (column 2 of node+0x68, 0x4d753c). Otherwise direction = Ŝ,
// f = 1 below 25000 ([0x5a74f8]), (30000 − L_min) · 0.0002 below 30000 ([0x5a7500], [0x5a7508]), otherwise 0; position = P_e + Ŝ · (dt · f · vmax).
// Result always 3 (0x4d7711).
OrbitStep flee_enemies_step(const Vec3& p_e, const Vec3& fwd, const std::vector<Vec3>& enemies, double dt, double vmax);

// RFleeObject 0x4b16b0, step 0x4b0f30 (FleeObjectPlan): object position advanced one tick, q = P_o + (M_o · v_o) · dt
// (node+0xbc, +0x68, +0xb0 as float; 0x4715e0, 0x471560, 0x4714e0). Direction Δ = P_e − q (0x470cd0), normalised (0x478280); length 0
// ([0x5a6e40]) → Δ = (1, 0, 0). R = object radius (node+0x30) + D. Only if R > L: profile 0x47b610(x0 = −R, dt, 0, vmax, acc), position =
// P_e + Δ · (out + R) (0x4736f0, 0x4735d0); quirk: x0 is −R, not L − R. Otherwise position = P_e. Direction always Δ. The own
// M_e · v_e is computed (0x4b1144) but not used. Result always 3 (0x4b15f4).
OrbitStep flee_object_step(const Vec3& p_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o, double r_o, double d, double dt, double vmax,
                           double acc);

// RDiveAtObject, step 0x484640 (AttackObjectPlan 0x4a5570; list A = ship, object, dist, v). Δ = P_o − P_e (node +0xbc, float),
// L = |Δ| (0x478280). v ≥ vmax: x = dt · vmax; otherwise x0 = dist − L, profile 0x47b610(x0, dt, v, vmax, acc), x = out − x0. position =
// P_e + Δ̂ · x + (M_o · v_o) · dt (object position advanced one tick), direction Δ̂. Result 1 if L ≤ dist, otherwise 3.
// acc = +0x300 · 0,5.
struct ObjectStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; Vec3 side{0, 0, 0}; int status = 3; };
ObjectStep dive_at_object_step(const Vec3& p_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o, double dist, double v, double dt,
                               double vmax, double acc);
// RVeerAwayFromObject, step 0x484ee0 (constructor 0x486a90: +0x2c = 1, +0x30…+0x5c = 0). Like evasive_veer_step, with these
// differences: q = (Δ̂ · e) · L − dist (reversed sign); straight on without a flag and without the special case x0 + dt · vmax; tangent
// through ang = acos(e · (P_e − ctr)^) + acos(d/m) − π/2 and T = ctr + e · sin ang − u · cos ang, without the factor d (quirk of the original);
// at the end pos += (M_o · v_o) · dt. acc = +0x300 raw (arc: acc · 0.5 and acc). Result 1 if
// max(2.5f · r_o + 5000f, r_o · 3.75) < L, otherwise 3 (r_o = node +0x30).
struct VeerObjectState { bool first = true; Vec3 e{0, 0, 0}; Vec3 u{0, 0, 0}; };
ObjectStep veer_away_from_object_step(VeerObjectState& st, const Vec3& p_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o, double r_o,
                                      double d, double theta, double v, double dist, double dt, double vmax, double acc);

// RBuzzAroundShip, step 0x4b42f0 (rule 0x4b5130: +0x2c = (1,0,0), +0x44 = (0,1,0), +0x5c/+0x60 = 0). r̂ = normalised(P_e − P_t).
// Fresh (status 4): +0x2c = +0x44 = any_perp_unit(r̂), times 0. If +0x60 ≤ clock: +0x5c = clock, +0x60 = clock + ftol(ran2·2 + 1000),
// +0x44 = old +0x2c, +0x2c = normalised(+0x2c + (0.5 − ran2) per axis; zero → (1,0,0)). Share t = (clock − T1)/(T0 − T1) as
// unsigned integer division (0x4b4b4b), only if T1 ≠ 0, T1 > clock, T1 > T0 (T0 = +0x5c before the renewal), otherwise 1.
// direction = slerp_toward(+0x44, +0x2c, t), w = perp_unit(r̂, direction) × r̂, then orbit_step. Status always 3.
struct BuzzAroundState { Vec3 dir_new{1, 0, 0}; Vec3 dir_old{0, 1, 0}; uint32_t t_prev = 0, t_next = 0; };
OrbitStep buzz_around_ship_step(BuzzAroundState& st, bool fresh, uint32_t now, Ran2& rng, const Vec3& p_e, const Vec3& p_t, double d,
                                double arc_v, double dt, double vmax, double acc);

// RBuzzAroundPoint, step 0x4b5310 (rule 0x4b61e0, same fields as RBuzzAroundShip). Like 0x4b42f0, but around the fixed point P and
// with a step counter instead of the clock: +0x5c = counter n, +0x60 = length T. If T > n (unsigned): n + 1. Otherwise T = ftol(ran2·40 + 40)
// ([0x5a6ea8] = 40), n = 0, directions renewed as in 0x4b42f0. Share t = (n + 1)/T ([0x5a6e58] = 1; T = 0 → 1), can reach
// (T + 1)/T at the end. Status always 3. BuzzAroundState.t_prev = n, t_next = T.
OrbitStep buzz_around_point_step(BuzzAroundState& st, bool fresh, Ran2& rng, const Vec3& p_e, const Vec3& p, double d, double arc_v,
                                 double dt, double vmax, double acc);

// RCruise step 0x4ea180: forward axis f = column 2 of the own rotation (node+0x68, 0x470be0(…, 2)); point = own + f · (vmax · dt)
// (0x4ea330: 0x4c31b0 · 0x4a9b60, 0x471560, 0x4735d0), direction = f. Status always 3 (0x4ea40c).
OrbitStep cruise_step(const Vec3& p_e, const Vec3& fwd, double vmax, double dt);

// 0x4e9d50 (from RFindClosestNearbyPlanet 0x4e9f80): object list [0x602764] in order, kind 1/3/4; d² = x² + (z² + y²) of body − own
// (0x470cd0). First hit if d² ≤ r², after that only a strictly smaller d². Result −1 = none. The step reports 1 on a find, otherwise 2
// (0x4e9ff6: cmp 1, adc −1 with 2).
int closest_body(const Vec3& p_e, const std::vector<Vec3>& bodies, double r);

// RHideFromShipBehindObject step 0x4e52a0, choice of case up to 0x4e5c5c. E = own (+0xbc), T = target (track, 0x4a2620), B = body (+0xbc).
// u = (B − T)^, w = (E − T)^, v = (E − B)^ with lengths Lbt, Let, Leb (0x470cd0, 0x478280). r = body+0x30, s = own+0x3b0 (float).
// Rb = r·1.5 + s·2 + 200 (0x4e5736), D = max(200, r·0.05) + s·2 + r (0x4e575f), hiding point H = B + u·D (0x4e5838).
// Case: 1 = (v·u)·Leb ≥ D (already behind the body); 2 = |E − (B + u·D/2)| ≤ D/2; 3 = D ≥ Leb; 4 = Rb + Lbt ≤ D or D + Lbt ≤ Rb
// or the tangent test fails; otherwise a = asin((D − Rb)/Lbt) (0x47ab90), P = perp_unit(u, v) (0x479110), X = u × P (0x473650),
// c1 = u or c2 = P rotated about X by a (0x47a1e0); (c1·w)·Let ≥ 0 or (c2·w)·Let ≥ Rb → 4; 5 = |E − (T + c2·Rb/2)| ≤ Rb/2;
// 6 = Rb ≥ Let; otherwise 7. hide_step controls the cases (jump table 0x4e9b8c).
struct HideGeometry {
    int state = 0;
    double d = 0, rb = 0;   // [ebp-0x44], [ebp-0x15c]
    Vec3 hide{};            // H [ebp-0x380]
    Vec3 c1{}, c2{};        // [ebp-0x398], [ebp-0x248], computed only for cases 5–7
    Vec3 u{}, v{}, w{};     // [ebp-0x200], [ebp-0x368], [ebp-0x308]
    Vec3 p{}, x{};          // perp_unit(u, v) [ebp-0x350], u × p [ebp-0x1d0]
    double lbt = 0, leb = 0, let = 0;   // [ebp-0xac], [ebp-0x12c], [ebp-0x114]
};
HideGeometry hide_geometry(const Vec3& p_e, const Vec3& p_t, const Vec3& p_b, float body_r, float own_3b0);

// Weight W ([ebp-0xe4] from 0x4e5cdb) = k4·k3·k2·k1·f(Leb)·f(Lbt)·|Vt|. f(L) = 1 if 1.5·D ≥ L, 0 if 3·D < L, otherwise (L − 3D)/(1.5D − 3D).
// Vt = target velocity in world orientation (0x4af800 · 0x4af770, [ebp-0x410]), Ve = own velocity (own+0x68 · +0xb0, [ebp-0x3f8]), both normalised.
// ct = V̂t × (−u) (0x47e0f0, 0x473650), ce = V̂e × v; k1 = |ct|·2, k2 = |ce|·2, each to [0, 1] ([0x5a73c8], [0x5a7380]);
// k3 = ce·ct > 0 ? min(1, ·2) : 0; k4 = w·V̂t > 0 ? min(1, ·4) : 0 ([0x5a73f8]).
double hide_weight(const HideGeometry& g, const Vec3& v_t, const Vec3& v_e);

// Step 0x4e52a0, all seven cases. Case 1 (0x4e6116): d̂ = (H − E)^, x = profile_position(−|H − E|, dt, W, vmax,
// own+0x300 · 0.5) (0x47b610), point P = H + d̂·x. Ending from 0x4e62f7: m = max(0.005·|P − H|, 0.2·|P − E|) ([0x5a7598], [0x5a73a0]);
// m < 0.5 → direction = forward axis (column 2), m ≥ 1 → d̂, otherwise slerp_toward(column 2, d̂, (m − 0.5)·2) (0x479d80). Status always 3.
struct HideInputs {
    Vec3 p_e{}, p_t{}, p_b{}, v_t{}, v_e{}, fwd{};
    float body_r = 0, own_3b0 = 0, own_300 = 0;
    double dt = 0, vmax = 0;
    std::function<double(double)> arc_speed;   // 0x4c3130(own, R), cases 2–7
};
// Case 2 (0x4e65c4): E − M = a·u + b·p with M = B + u·D/2. b < 1e-10 → like case 1. Otherwise circle through B, E, H: q = (D²/4 − a² − b²)/(2b),
// C = M − p·q, R = √(q² + D²/4); arc s = −acos(r̂E·r̂H)·R; x = profile_position(s, dt, W, arc_speed(R), own+0x300 · 0.5) if
// arc_speed(R) > W, otherwise s + dt·W; r = rotate_about(r̂H, X, −x/R), P = C + r·R, d̂ = rotate_about(r, X, −π/2); then the same ending.
// Case 3 (0x4e6ebf): φ = acos(Leb/D), g = rotate_about(v, X, −φ), Q = B + g·D/2; x = 0x47bbd0(−D·φ, dt, D·acos(g·u), arc_speed(D/2),
// arc_speed(D), W, own+0x300 · 0.5, own+0x300) if arc_speed(D) > W, otherwise dt·W − D·φ. x < 0: r = rotate_about(g, X, −2x/D),
// P = Q + r·D/2; otherwise r = rotate_about(g, X, −x/D), P = T + r·D (as in the original, T instead of B). d̂ = rotate_about(r, X, −π/2), ending.
// Cases 4/5 (0x4e7687): k = rotate_about(v, X, −acos(D/Leb)), K = B + k·D, L̂ = (K − E)^, L = |K − E|, arc b = acos(k·u)·D;
// x0 = −(b + L); x = 0x47c210(x0, dt, −b, W, arc_speed(D), vmax, own+0x300 · 0.5) if arc_speed(D) > W, otherwise 0x47b610(x0, dt, W,
// vmax, …). s = x − x0 ≤ L → P = E + L̂·s, d̂ = L̂; otherwise r = rotate_about(u, X, −x/D), P = B + r·D, d̂ = rotate_about(r, X, −π/2).
// Case 6 (0x4e7e6b): γ = acos(Let/rb), k = rotate_about(w, X, −γ), Q = T + k·rb/2; x = 0x47c580(−rb·γ, dt, rb·acos(k·c2),
// arc_speed(rb/2), arc_speed(rb), vmax, own+0x300), s = x + rb·γ. s ≤ rb·γ: circle around Q (angle −2x/rb); up to + rb·acos(k·c2): circle around T
// with rb (angle −x/rb); then straight P = T + c2·rb + c1·(s − …) over Lbt / cos(asin((D − rb)/Lbt)), d̂ = c1; then circle around B with D from c2 on.
// Case 7 (0x4e8ac2): k = rotate_about(w, X, −acos(rb/Let)), K = T + k·rb, L̂ = (K − E)^, Le = |K − E|; x = 0x47b930(−Le, dt,
// rb·acos(k·c2), arc_speed(rb), vmax, own+0x300 · 0.5, own+0x300), s = x + Le. s < Le: P = E + L̂·s; then circle around T with rb
// (angle −x/rb); then straight over Lbt · cos(asin((D − rb)/Lbt)) along c1; then circle around B with D from c2 on.
std::optional<OrbitStep> hide_step(const HideInputs& in);

// 0x47a810 FindRootViaNewtonRaphson (Numerical Recipes rtsafe, 40 steps): searches x with fn(x) = target between x1 and x2,
// fn returns value and derivative. Same sign at both ends → warning (0x5ca324), result false, out stays.
// Deviations from the textbook, verbatim: choice of side through fl ≤ fh instead of fl < 0, bisection already for product ≥ 0, f ≤ 0 → lower limit;
// without convergence after 40 steps still true with the last value.
bool find_root_newton(const std::function<void(double x, double& f, double& df)>& fn, double target, double x1, double x2,
                      double xacc, double& out);

// Spiral path of RFlySpiralFrom in the local frame (0x4b63c0, context 0x30 bytes): point(s) = s·(sa·cos ks, sb·sin ks,
// √(1 − sa²cos² ks − sb²sin² ks)) with sa = sin a, sb = sin b, k = 2π/r. fn(s) = |point(s) − p0|², derivative exact.
struct SpiralCurve {
    Vec3 p0{};
    double sa = 0, sb = 0, k = 0;
    Vec3 point(double s, double kk) const;   // Step: kk = π/r · 2 ([ebp-0x264]), not the context value
    void dist2(double s, double& f, double& df) const;
};
struct FlySpiralStep { Vec3 pos, dir; };
// RFlySpiralFrom 0x4b7640, step 0x4b64c0. axis_state = rule+0x2c (initially 0; entirely 0 → axis_param, 0x4b7600/0x4ae200).
// D = P_t − P_e, L = |D|, D̂ (L = 0 → D̂ = (0,0,1)). U = perp_unit(D̂, axis) (0x478ed0). Current point (x,y,z) = point(L),
// φ = atan2(√(x² + y²), z), θ = atan2(y, x). E1 = U sin φ − D̂ cos φ, E2 = D̂ sin φ + U cos φ, E3 = E2 × E1 (0x473650),
// F1 = −E2 cos θ − E3 sin θ, F2 = −E2 sin θ + E3 cos θ; this puts P_t + x·F1 + y·F2 + z·E1 exactly at P_e.
// h = dt·vmax > 0: s_hi = L + n·r·0.125 until fn(s_hi) ≥ h², then s = find_root_newton(fn, h², L, s_hi, h²·1e-10); otherwise s = L.
// Q = P_t + F1·X + F2·Y + E1·Z with (X,Y,Z) = point(s); pos = Q, dir = normalised(Q − P_e).
// New axis = F1·N.x + F2·N.y with N = normalised(−X, −Y, 0) → axis_state. Result always 3 (in the engine).
FlySpiralStep fly_spiral_step(Vec3& axis_state, const Vec3& axis_param, const Vec3& p_own, const Vec3& p_t, double dt, double vmax,
                              double a, double b, double r);

// Ring buffer 0x471ef0 (rule+0x2c of RPrepareFlybyApproachC, size N = [0x5c9a80] = 5): per entry remaining distance and dt.
// push 0x471fd0: while count < N count + 1, otherwise head + 1 (≥ N → 0); entry (head + count − 1) mod N ← (value, dt).
// eta 0x472040: S = sum of the dt of the entries 1 … count − 1 (from head), last = (head + count − 1) mod N (count ≤ 1 → index 0);
// S = 0 or rate = (value[head] − value[last]) / S ≤ 0 (also NaN) → out = 1e30, false; otherwise out = value[last] / rate, true.
struct ClosingRing {
    static constexpr int kSize = 5;
    std::array<double, kSize> val{}, dt{};
    int head = 0, count = 0;
    void push(double v, double t);
    bool eta(double& out) const;
};

// RPrepareFlybyApproachC 0x4b8d80, step 0x4b77f0: approach to the attack direction P (normalised) of the target over circular arcs in the
// plane of D = P_e − P_t and P, finally straight along −P̂ towards the target. α = π · 0.1 ([0x5a6e98]), c = cos α, s = sin α.
// U = perp_unit(P̂, D̂) (0x478ed0), W = U × P̂ (0x473650), C = U·s + P̂·c, β = acos(D̂·P̂) (0x47ab50), acc = +0x300 (float).
// α < β: R = s/(1 + s)·L, G = (β − α)·L, A = (π/2 + α)·R; x = 0x47b930(−G, dt, A, arc_speed(R), vmax, acc/2, acc), σ = x + G.
//   σ < G: r = rotation(D̂, W, σ/L), Q = P_t + r·L. σ − G < A: r = rotation(C, W, (σ − G)/R), Q = P_t + C·(L − R) + r·R. Otherwise
//   Q = P_t + P̂·((L − R)·c − (σ − G − A)), direction −P̂, result 1. Arcs: direction W × r. Remaining distance for the ring = G + A.
// α ≥ β: u = (U·D̂)·L, p = (P̂·D̂)·L, ρ = (s·u + c·p − √(u·((s² − c²)·u + 2·s·p·c))) / c², K = P_t + C·ρ, H = P_e − K, ℓ = |H|,
//   γ = acos(−Ĥ·U); x = 0x47b930(0, dt, ℓ·γ, arc_speed(ℓ), vmax, acc/2, acc). x < ℓγ: r = rotation(Ĥ, W, x/ℓ),
//   Q = K + r·ℓ, direction W × r; otherwise Q = P_t + P̂·(c·ρ − (x − ℓγ)), direction −P̂, result 1. Remaining distance = ℓγ.
// Then ring.push(remaining distance, dt), output 2 ← eta (0x4a8020). The original reads velocity and rotation of the target but does not use them.
struct PrepareFlybyStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; double eta = 0; int status = 3; };
PrepareFlybyStep prepare_flyby_step(ClosingRing& ring, const Vec3& p_param, const Vec3& p_own, const Vec3& p_t, double dt, double vmax,
                                    double acc, const std::function<double(double)>& arc_speed);

// RFlyToAttackSite 0x4d14e0, step 0x4cfa30 (ring 0x471ef0 at rule+0x2c): approach to the attack point over a circle with radius r
// in the plane of P and D. Q̂ = M_t·P̂ (0x4715e0, P in target space), D̂ = normalised(E − T), U = perp_unit(Q̂, D̂) (0x478ed0), W = U × Q̂
// (0x473650), centre S = T + Q̂·far + U·r, vr = arc_speed(r) (0x4c3130), H = E − S, d = |H|, acc = +0x300 (float), a1 = acc · 0.5.
// r ≤ d (0x4cfec6): r1 = rotation(Ĥ, W, acos(r/d)), K = S + r1·r, ĉ = normalised(K − E), g = |K − E|, θ = atan2(Q̂·r1, U·r1),
//   L = (3π/2 − θ)·r, rest = (π − θ)·r + g, x = 0x47b930(−g, dt, L, vr, vmax, a1, acc). x ≤ 0: Q = E + ĉ·(x + g), direction ĉ;
//   x < L: r2 = rotation(r1, W, x/r), Q = S + r2·r, direction W × r2; otherwise Q = S − Q̂·r + U·(x − L), direction U.
// d < r (0x4d06c9): ψ = acos(d/r), r3 = rotation(Ĥ, W, ψ), h = r · 0.5, K2 = S + r3·h, L = (3π/2 − atan2(Q̂·r3, U·r3))·r,
//   rest = max(0, L − r·π/2 + 2hψ), x = dt·vr − 2hψ (no profile). x < 0: r4 = rotation(r3, W, x/h), Q = K2 + r4·h, direction W × r4;
//   x < L: as above with r3; otherwise straight as above.
// Then ring.push(rest, dt), output 2 ← eta. Result 1 if atan2(Q̂·(Q − S), U·(Q − S)) < atan2(Q̂·H, U·H) (0x4d11ad), otherwise 3.
using FlyToAttackSiteStep = PrepareFlybyStep;
FlyToAttackSiteStep fly_to_attack_site_step(ClosingRing& ring, const Vec3& p_param, const Mat3& m_t, const Vec3& p_own, const Vec3& p_t,
                                            double far, double r, double dt, double vmax, double acc,
                                            const std::function<double(double)>& arc_speed);

// RStickToAttackSite 0x4d3060, step 0x4d16b0 (no ring, outputs 0 = position, 1 = direction): like 0x4cfa30 a circle with radius r around
// S = T + Q̂·far + U·r (Q̂ = M_t·P̂, D̂ = normiert(E − T), U = perp_unit(Q̂, D̂), W = U × Q̂), vr = arc_speed(r), a1 = acc · 0,5 (+0x300).
// The arc however ends at θ = π (at the attack point S − U·r = T + Q̂·far), then straight on with direction −Q̂ (0x47e0f0) towards the target.
// H = E − S, d = |H|. r ≤ d (0x4d1b8b): r1 = rotation(Ĥ, W, acos(r/d)), K = S + r1·r, ĉ = normalised(K − E), g = |K − E|,
//   L = (π − atan2(Q̂·r1, U·r1))·r, rest = L + g; rest ≤ 3500 ([0x5a7460]) and cloaking device (+0x368) → decloak wish 0x472270.
//   x = 0x47c210(−rest, dt, −L, 0.75, vr, vmax, a1). x ≤ −L: Q = E + ĉ·(x + rest), direction ĉ; x < 0: r2 = rotation(r1, W, (L + x)/r),
//   Q = S + r2·r, direction W × r2; otherwise Q = S − U·r − Q̂·x, direction −Q̂.
// d < r (0x4d230c): with a cloaking device always a decloak wish. ψ = acos(d/r), r3 = rotation(Ĥ, W, ψ), h = r · 0.5, K2 = S + r3·h,
//   L = (π − atan2(Q̂·r3, U·r3))·r, x = 0x47b610(−(L + 2hψ), dt, 0, vr, a1). x < −L: r4 = rotation(r3, W, (L + x)/h), Q = K2 + r4·h,
//   direction W × r4; otherwise as above with r3.
// Result 1 if atan2(Q̂·(Q − S), U·(Q − S)) < atan2(Q̂·H, U·H) (0x4d2d36), otherwise 3. The original computes the target velocity
// (0x4af770, rotated with 0x4715e0) and does not use it.
struct StickToAttackSiteStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; int status = 3; bool uncloak = false; };
StickToAttackSiteStep stick_to_attack_site_step(const Vec3& p_param, const Mat3& m_t, const Vec3& p_own, const Vec3& p_t, double far, double r,
                                                double dt, double vmax, double acc, bool has_cloak,
                                                const std::function<double(double)>& arc_speed);

// Formation commands (sub-dispatcher 0x4ab2e0): command name fptl … fpbra → short code tl … bra, otherwise nullptr (name in lower case).
const char* follow_pattern_location(const std::string& action);
// Offset from the lead ship (0x481040): short code × D, D = (radius own + radius target) · 2. Unknown code → (0, 0, 0) (0x48158f).
Vec3 follow_pattern_offset(const std::string& loc, double d);

// RFollowPattern 0x4d9d40 ("RFollowPattern"), step 0x4d7920 (inputs own, target, offset; outputs position, direction). Formation point
// P = T + M_t·offset (0x4d7ba6), ê = (P − T)/L1, h = normalised(E − T) (−[0x2b0], 0x47e0f0), b = normalised(P − E), u = perp_unit(h, b),
// c = h × u, r = L1/2 around Mid = (P + T)/2, a1 = acc·0.5 (acc = own+0x300).
// Straight to P (0x4d9681) if ê·(E − P) ≥ 0 (0x47f8d0) or r² ≥ |E − Mid|² (0x47ea00): profile 0x47b610(−|E − P|, dt, 0, vmax, a1),
//   position = E + b·(x + |E − P|), direction b.
// |T − E| > L1 (0x4d7df4): d = rotate_toward(h, u, acos(L1/|T − E|)), tangent point G = T + d·L1, ĝ = normalised(G − E), arc B =
//     acos(ê·d)·L1, x = 0x47c210(−(B + |G − E|), dt, −B, 0, arc_speed(L1), vmax, a1). x ≤ −B: straight on (position E + ĝ·(x + B + |G − E|),
//   direction ĝ); otherwise angle B/L1 (x ≥ 0) or (x + B)/L1, e = rotate_about(d, c, angle), position T + e·L1, direction rotate_about(e, c, π/2).
// Otherwise (0x4d8860, Thales circle): α = acos(|T − E|/L1), φ = acos(h·ê), k = rotate_about(h, c, α), Q = T + k·r, x = 0x47bbd0(−2αr, dt,
//     (φ − α)·L1, arc_speed(r), arc_speed(L1), 0, a1, acc). x < 0: n = rotate_about(normalised(E − Q), c, (x + 2αr)/r), position Q + n·r;
//   x < (φ − α)·L1: n = rotate_about(k, c, x/L1), position T + n·L1; otherwise direction rotate_about(ê, c, π/2), position P + direction·(x − (φ − α)·L1).
//   On the circles direction = rotate_about(n, c, π/2).
// Then (0x4d97c2) with R = own+0x3b0 and F = column 2 of M_t: |E − P| < 0.05·R → direction F; < 0.2·R → slerp_toward(F, direction,
// (|E − P| − 0.05R)/(0.15R)) (0x479d80). Result always 3 (0x4d9a3c).
struct FollowPatternStep { Vec3 pos{0, 0, 0}; Vec3 dir{0, 0, 0}; int status = 3; };
FollowPatternStep follow_pattern_step(const Vec3& p_e, double r_e, const Vec3& p_t, const Mat3& m_t, const Vec3& offset, double dt, double vmax,
                                      double acc, const std::function<double(double)>& arc_speed);

// HitObjectAtSpecifiedTime 0x4ebe60 (name 0x5ccbac, constructor: rule+0x2c = 0.0 as double), step 0x4eb6e0 (HitObjectAtSpecifiedTimePlan
// 0x498380). Inputs own, object, time T; P = node+0xbc, v = node+0xb0, M = node+0x68 (float). W_o = M_o · v_o (0x4715e0). D = P_o − P_e
// (0x470cd0), L = |D|, D̂ (0x478280). rest = T − elapsed, then elapsed += dt (rule+0x2c). rest ≤ 0.0001 ([0x5a7550]) → speed = vmax;
// otherwise s = (L − r_o)/rest only for r_o < L (r_o = object node+0x30, float), otherwise 0; s += W_o · D̂; speed = min(s, vmax) (0x4ebabf).
// position = P_e + D̂ · (speed · dt) (0x471560, 0x4735d0); direction = D̂ if L > 0.001 ([0x5a7568]), otherwise forward (column 2 of M_e,
// 0x470be0). The own M_e · v_e is computed but not used. Result always 3 (0x4ebd7c).
struct HitAtTimeState { double elapsed = 0; };
ObjectStep hit_object_at_time_step(HitAtTimeState& st, const Vec3& p_e, const Mat3& m_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o,
                                   double r_o, double t, double dt, double vmax);

} // namespace sfa::game
