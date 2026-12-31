#pragma once

// Network controller of another player's ship (controller +0x178, object 0x4acf10): last reported state
// from message 0x0c, advanced every tick and blended with the own movement step of the ship (0x4ad3d0).

#include "game/flight.hpp"

namespace sfa::game {

struct NetTrack {
    Vec3 pos{0, 0, 0};                        // +0x00
    Vec3 vel{0, 0, 0};                        // +0x18 ship space
    Vec3 acc{0, 0, 0};                        // +0x30 (always 0 from the receiver)
    Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};      // +0x48
    Vec3 ang{0, 0, 0};                        // +0x90
    Vec3 ang_acc{0, 0, 0};                    // +0xa8 (always 0, never read)
    int blend = 1;                            // +0xc0 blend steps, set to [0x5cbea4] on a report
};

// 0x460699–0x4606bf: blend steps = frame time / 20000, at least 3
int net_blend_steps(int frame_ms);
// 0x4ad180: take over the reported state (position, speed, rotation vector → matrix 0x4788c0, angular velocity)
void net_track_set(NetTrack& n, const Vec3& pos, const Vec3& vel, const Vec3& rotvec, const Vec3& ang, int blend);
// 0x4ad3d0, first part: ω += a·dt, limited to ±max_ang (0x4aa450, ship+0x2d0), rotation as in the movement step,
// v += a·dt, position += rotation · v·dt
void net_track_predict(NetTrack& n, const Vec3& max_ang, double dt);
// 0x47e640: mix rotation vectors, f·r_net + (1 − f)·r; r is first replaced by r̂·(|r| − 2π) if that is closer to r_net
Vec3 net_rotvec_mix(const Vec3& r_net, double f, const Vec3& r);
// 0x4ad3d0, second part (s = result of the movement step): f = 1/blend and blend − 1 while blend > 1, otherwise f = 1;
// position, speed, ω = (1 − f)·step + f·net, acceleration = (1 − f)·step, rotation from net_rotvec_mix; back as float (0x4c7bc0)
void net_track_blend(NetTrack& n, FlightState& s);

} // namespace sfa::game
