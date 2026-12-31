#include "game/net_track.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::game {

namespace {
float f32(double v) { return float(v); }
Vec3 lerp(const Vec3& a, const Vec3& b, double w, double f) { return {w * a[0] + f * b[0], w * a[1] + f * b[1], w * a[2] + f * b[2]}; }   // 0x4736f0 + 0x4735d0
double len2(const Vec3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }   // 0x47ea00
} // namespace

int net_blend_steps(int frame_ms) { return std::max(frame_ms / 20000, 3); }

void net_track_set(NetTrack& n, const Vec3& pos, const Vec3& vel, const Vec3& rotvec, const Vec3& ang, int blend) {
    n.pos = pos;
    n.vel = vel;
    n.acc = {0, 0, 0};
    n.rot = rotation_from_vector(rotvec);
    n.ang = ang;
    n.ang_acc = {0, 0, 0};
    n.blend = blend;
}

void net_track_predict(NetTrack& n, const Vec3& max_ang, double dt) {
    for (size_t i = 0; i < 3; ++i) {
        n.ang[i] += n.acc[i] * dt;                                 // 0x4ad489: +0x90 += +0x30 · dt
        n.ang[i] = std::clamp(n.ang[i], -std::abs(max_ang[i]), std::abs(max_ang[i]));   // 0x4aa450
    }
    n.rot = mat_mul(mat_mul(n.rot, rotation_from_vector({n.ang[0] * dt, n.ang[1] * dt, 0.0})),   // 0x4ad4dd–0x4ad5ee
                    rotation_from_vector({0.0, 0.0, n.ang[2] * dt}));
    for (size_t i = 0; i < 3; ++i) n.vel[i] += n.acc[i] * dt;   // 0x4ad633
    const Vec3 d = mat_vec(n.rot, {n.vel[0] * dt, n.vel[1] * dt, n.vel[2] * dt});   // 0x4ad65a–0x4ad683
    for (size_t i = 0; i < 3; ++i) n.pos[i] += d[i];
}

Vec3 net_rotvec_mix(const Vec3& r_net, double f, const Vec3& r) {
    Vec3 alt = r;
    const double l = std::sqrt(len2(alt));   // 0x478280: normalise, return the length
    if (l != 0.0) for (auto& c : alt) c /= l;
    const double k = l - 3.141592653589793 * 2.0;   // [0x6031c0] = π · 2 (0x478260)
    for (auto& c : alt) c *= k;               // 0x47e9d0
    const double d1 = len2({r[0] - r_net[0], r[1] - r_net[1], r[2] - r_net[2]});
    const double d2 = len2({alt[0] - r_net[0], alt[1] - r_net[1], alt[2] - r_net[2]});
    return lerp(d2 <= d1 ? alt : r, r_net, 1.0 - f, f);   // 0x47e70d: d2 ≤ d1 → replacement
}

void net_track_blend(NetTrack& n, FlightState& s) {
    double f = 1.0;
    if (n.blend > 1) { f = 1.0 / double(n.blend); --n.blend; }   // 0x4ad9c3
    const double w = 1.0 - f;
    const Vec3 pos = lerp(s.pos, n.pos, w, f);
    const Vec3 vel = lerp(s.vel, n.vel, w, f);
    const Vec3 acc{w * s.accel[0], w * s.accel[1], w * s.accel[2]};   // 0x4adb7a: without the network part
    const Mat3 rot = rotation_from_vector(net_rotvec_mix(rotation_log(n.rot), f, rotation_log(s.rot)));
    const Vec3 ang = lerp(s.ang, n.ang, w, f);
    for (size_t i = 0; i < 3; ++i) { s.pos[i] = f32(pos[i]); s.vel[i] = f32(vel[i]); s.accel[i] = f32(acc[i]); s.ang[i] = f32(ang[i]); }   // 0x4c7bc0
    for (size_t i = 0; i < 9; ++i) s.rot[i] = f32(rot[i]);
}

} // namespace sfa::game
