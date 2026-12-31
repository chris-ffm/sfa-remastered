#pragma once
// Flight dynamics of a ship after the movement step 0x4c67c0 and the write back 0x4c7bc0.
#include "data/shipdef.hpp"

#include <array>
#include <functional>

namespace sfa::game {

using Vec3 = std::array<double, 3>;
using Mat3 = std::array<double, 9>;   // columns: right, up, forward (node+0x68, position = rot · local)

// 0x51b0b0 (after loading the .SHP, 0x518269): velocities · 20 (0x5a7d50), accelerations · 400 (0x5a7de4); the physics
// computes with dt in seconds (0x4a9b60). This is equivalent to .SHP values per tick at 20 ticks/s (measured under Wine 2026-11-18:
// thrust level 9 → 540 units/s with MaxVelocity 30).
constexpr double kTicksPerSecond = 20.0;
constexpr double kShpVelScale = 20.0;    // 0x5a7d50
constexpr double kShpAccScale = 400.0;   // 0x5a7de4

struct FlightState {
    Vec3 pos{0, 0, 0};                         // node+0xbc
    Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};       // node+0x68
    Vec3 vel{0, 0, 0};                         // node+0xb0: velocity in ship space, units/s
    Vec3 accel{0, 0, 0};                       // node+0xc8: (v' − v)/dt
    Vec3 ang{0, 0, 0};                         // ship+0x2c4…: angular velocity (x pitch, y yaw, z roll), rad/s, right-handed
    std::array<float, 3> target_vel{};         // ship+0x2dc…: desired velocity in ship space
    std::array<float, 3> target_ang{};         // ship+0x2b8…: desired angular velocity
    std::array<float, 3> last_dv{};            // ship+0x308…: Δv of the last push, added to v and the desired value in the next step
    std::array<float, 3> impulse{};            // ship+0x314…: push vector, reduced every step (0x4c66c0)
};

struct FlightFlags {
    bool controlled = true;   // 0x4c4570: player ship, AI bit +0x40c & 2 or controller +0x178; otherwise v counts as the desired value
    bool disabled = false;    // ship+0x1cc & 0x400: no control, rotation stays, speed · e^(−0.02·dt)
    bool immovable = false;   // controller +0x12c & 0x100000: position stays, v = 0
    bool towed = false;       // ship+0x4bc: towed (the tractor beam takes over the position), no energy limit
    std::function<Vec3(const Vec3&)> tow;   // 0x4df940 (0x4c77a7): position after the step → position of the towed ship
    bool free_vel = false;    // controller +0x12c & 0x20000 (RWarpOut 0x4db440): v = (0, 0, desired z) without a limit and without impulse energy
};

struct PowerNet;
// 0x4372b0 → 0x51e3e0 (keys 5, 6, 11–14, per poll): desired ω[axis] += ±(+0x2e8… = MaxAngularAcceleration · 400), then limited
// 0x51e430 all three axes to ±(+0x2d0… = MaxAngularVelocity · 20)
void rotation_key_step(FlightState& s, const data::ShipDef& def, int axis, bool negative);
void clamp_target_ang(FlightState& s, const data::ShipDef& def);   // 0x51e430
// 0x4345c0 (from 0x4341f0 if no turn step ran and the deadline has passed): per axis desired ω < 0 → + step (without cutting at 0, the
// next poll clears the overshoot), > 0 → − step, or 0 if smaller than the step (+0x2e8…). Axis 0 only with pitch
// (without a joystick, [0x5c3e74] == 0).
void decay_target_ang(FlightState& s, const data::ShipDef& def, bool pitch);
// 0x4c67c0 + 0x4c7bc0, one step with dt seconds (desired values are already in s).
void movement_step(FlightState& s, const data::ShipDef& def, double dt, PowerNet* power, const FlightFlags& flags);
Mat3 mat_mul(const Mat3& a, const Mat3& b);     // 0x478620: a · b
Vec3 mat_vec(const Mat3& m, const Vec3& v);     // 0x4715e0: ship space → world
Vec3 mat_tvec(const Mat3& m, const Vec3& v);    // 0x478390: transposed, world → ship space
// 0x4788c0: rotation matrix for the rotation vector r (axis r/|r|, angle |r|, right-handed); r = 0 → identity
Mat3 rotation_from_vector(const Vec3& r);
Vec3 rotation_log(const Mat3& m);               // 0x478a90: rotation matrix → rotation vector (axis · angle)
double speed(const FlightState& s);                 // |v| per tick (for .SHP comparisons)
// 0x51e550(ship, dx, dy, dz): per axis desired velocity +0x2dc… += d, but only for d > 0 and desired < limit or d < 0 and
// desired > −limit (limit = top speed 0x52ae80, no cutting after adding; ±0 changes nothing)
void add_target_velocity(FlightState& s, const std::array<float, 3>& d, double limit);
Vec3 world_velocity_tick(const FlightState& s);     // rot · v per tick (world space)
// 0x420690 (shipgetrelativepos): position of a point in ship space as flags from the comparisons of the original:
// z ≥ 0: z < x → 8, otherwise y ≤ z → 1, otherwise 16; z < 0: z > x → 4, otherwise y < z → 32, otherwise 2 (the meaning of the flags is in the scripts)
int relative_position_flags(const Vec3& local);

// 0x4c66c0, per axis and frame in the movement step 0x4c67c0 while the push vector (+0x314…+0x31c) is not zero: imp = component
// (float), target = desired velocity of this axis (+0x2dc…, float), out = velocity just computed (ship space).
// step = imp, at most max(0.02·imp, 0.2), or for imp < 0 at least min(0.02·imp, −0.2). If imp and out have the same sign
// (out = 0 counts) and |out| ≥ max(|step|, 0.25), imp, target and out are reduced by the step; otherwise imp = out = 0.
void impulse_axis_step(float& imp, float& target, double& out);

// Torpedo flight 0x4876f0, one tick: speed' = min(speed + acceleration, top speed) (+0x64, +0x6c, +0x68);
// velocity += initial direction (+0x58) · (speed' − speed). Then the caller moves the position by the velocity.
void torpedo_speed_step(Vec3& vel, const Vec3& dir, double& speed, double vmax, double acc);

} // namespace sfa::game
