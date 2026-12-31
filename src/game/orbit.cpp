#include "game/orbit.hpp"

#include <cmath>
#include <cstring>
#include <numbers>

namespace sfa::game {

namespace {

bool segment_core(double& out, double t0, double th0, double w0, double t1, double th1, double w1, double t) {   // 0x47c8e0
    const double dt = t1 - t0;
    const double lin = dt * w0;                 // [esp+0x10]
    const double acc = w1 * dt - lin;           // [esp+0x0]
    const double tt = t - t0;                   // [esp+0x18]
    const double s = tt / dt;                   // [esp+0x8]
    if (acc * 0.5 + th0 + lin == th1) { out = (acc * s * 0.5 + lin) * s + th0; return true; }   // 0x47c93e
    const double dth = th1 - th0;               // [esp+0x30]
    const double d = dth - lin;                 // [esp+0x20]
    if (acc != 0.0 && d != 0.0) {
        const double k = acc / d;
        if (s == 0.0) { out = th0; return true; }                                               // 0x47c9b5
        out = std::pow(s, k) / k * acc + s * lin + th0;                                         // 0x47c9c4 … 0x47ca09
        return true;
    }
    out = t1 == t0 ? th0 : tt * dth / dt + th0;                                                 // 0x47ca13
    return false;
}

} // namespace

bool orbit_segment_angle(double& out, double t0, double th0, double w0, double t1, double th1, double w1, double t) {
    if (!(t0 < t1)) return false;                                                               // 0x47ca5d
    if (th0 < th1 && 0.0 < w0 && 0.0 < w1) { segment_core(out, t0, th0, w0, t1, th1, w1, t); return true; }
    if (th0 > th1 && 0.0 > w0 && 0.0 > w1) {                                                    // 0x47cae2: mirrored
        segment_core(out, t0, -th0, -w0, t1, -th1, -w1, t);
        out = -out;
        return true;
    }
    return false;
}

double orbit_angle(double a, double b, double period, double time) {
    constexpr double pi = std::numbers::pi, two_pi = pi * 2.0;   // 0x5a67e0, 0x6031e0 (0x483230)
    const double half = period * 0.5;                            // [ebp-0x4c]
    const double a2 = a * a;                                     // [ebp-0xc0]
    const double c = std::sqrt(a2 - b * b);                      // [ebp-0x14]
    const double t1 = (c / (pi * a) * 0.5 + 0.25) * period;      // [ebp-0x54]
    const double t3 = period - t1;                               // [ebp-0xd8]
    const double tm = std::fmod(time, period);                   // [ebp-0x2c]
    const double k = pi / period * b * a * 2.0;                  // [ebp-0xa8]
    if (b == a) return two_pi / period * tm;                     // 0x484071
    const double phi = std::atan2(b, c);                         // fpatan
    const double far = (a + c) * (a + c), near = (a - c) * (a - c);
    double th = 0.0;   // [ebp-0x44]: stays unset if 0x47ca50 returns nothing (not reached with the system data)
    if (tm < t1) orbit_segment_angle(th, 0.0, 0.0, k / far, t1, phi, k / a2, tm);
    else if (tm < half) orbit_segment_angle(th, t1, phi, k / a2, half, pi, k / near, tm);
    else if (tm < t3) orbit_segment_angle(th, half, pi, k / near, t3, two_pi - phi, k / a2, tm);
    else orbit_segment_angle(th, t3, two_pi - phi, k / a2, period, two_pi, k / far, tm);
    return th;
}

std::array<float, 3> orbit_position(const std::array<float, 3>& center, float a, float b, float angle_x, float angle_z, float sign_field,
                                    float period, double time) {
    uint32_t bits;
    std::memcpy(&bits, &sign_field, 4);
    const float sg = bits > 0x80000000u ? -1.0f : 1.0f;          // 0x535ccc
    float n[3] = {0.0f, 0.0f, sg}, u[3] = {1.0f, 0.0f, 0.0f};
    {   // 0x57b430: y' = y·cos + z·sin, z' = z·cos − y·sin
        const float s = float(std::sin(double(angle_x))), co = float(std::cos(double(angle_x)));
        const float y = n[1], z = n[2];
        n[1] = y * co + z * s; n[2] = z * co - y * s;
    }
    {   // 0x57b4a0: x' = x·cos + y·sin, y' = y·cos − x·sin
        const float s = float(std::sin(double(angle_z))), co = float(std::cos(double(angle_z)));
        const float x = u[0], y = u[1];
        u[0] = x * co + y * s; u[1] = y * co - x * s;
    }
    const double N[3] = {n[0], n[1], n[2]}, U[3] = {u[0], u[1], u[2]};
    const double dot = U[2] * N[2] + U[1] * N[1] + U[0] * N[0];          // 0x478f1b
    double w[3] = {U[0] - N[0] * dot, U[1] - N[1] * dot, U[2] - N[2] * dot};
    const double len2 = w[1] * w[1] + w[2] * w[2] + w[0] * w[0];         // 0x478280
    if (len2 != 0.0) { const double l = std::sqrt(len2); w[0] /= l; w[1] /= l; w[2] /= l; }
    // |W| < 1e-12 (U ∥ N): replacement axis 0x478d10 not implemented; not reachable with the system data (N.x = 0, U.z = 0).

    const double da = a, db = b;
    const double th = orbit_angle(da, db, double(period), time);
    const double c = std::sqrt(da * da - db * db);
    const double r = (da * da - c * c) / (da - c * std::cos(th));       // 0x4843a4 … 0x4843d7
    const double x = r * std::cos(th), y = r * std::sin(th);
    return {float(center[0] + N[0] * x + w[0] * y), float(center[1] + N[1] * x + w[1] * y), float(center[2] + N[2] * x + w[2] * y)};
}

uint32_t stardate(uint32_t clock_ms) {
    return (clock_ms * 20u) / 1000u - 86400000u;   // 0x5312e5 shl 2, lea ·5, div 1000; − [0x603d5c] (0x533508); + [0x603d48] = 0
}

std::array<double, 9> body_spin(double time) {
    const double w = std::fmod(time, 10000.0) / 10000.0 * (2 * std::numbers::pi);   // 0x483a54–0x483a62
    const double c = std::cos(w), s = std::sin(w);
    return {c, 0, s, 0, 1, 0, -s, 0, c};
}

void place_bodies(std::vector<data::Body>& bodies, uint32_t time) {
    for (const data::BodyKind k : {data::BodyKind::Planet, data::BodyKind::Belt, data::BodyKind::Moon})   // 0x535c92: only kind 4 (sun) excepted
        for (auto& b : bodies) {
            if (b.kind != k) continue;
            std::array<float, 3> center{0, 0, 0};   // without a parent: 0x57b230 (zero vector)
            if (b.parent >= 0 && size_t(b.parent) < bodies.size()) center = bodies[size_t(b.parent)].pos;
            b.pos = orbit_position(center, b.semi_major, b.semi_minor, b.angle_a, b.angle_b, b.focal_distance, b.period_ms, time);
        }
}

float system_map_size(const std::vector<data::Body>& bodies) {
    static constexpr float kRadius[16] = {20000, 20000, 15000, 10000, 10000, 9000, 5000, 2000,
                                          2000, 3000, 8000, 9000, 10000, 15000, 20000, 0};
    float m = 0;
    for (const auto& b : bodies) {
        const float v = float(std::sqrt(double(b.semi_major) * b.semi_major - double(b.semi_minor) * b.semi_minor)
                              + double(kRadius[(b.packed & 0xf00) >> 8]) + b.semi_major);
        if (v > m) m = v;   // 0x5371b2: taken over if larger
    }
    return m == 0 ? 4194304.0f : m + 50000.0f;
}

std::array<float, 3> map_body_position(const std::vector<data::Body>& bodies, size_t i, double time) {
    const auto& b = bodies[i];
    if (b.semi_major == 0 && b.semi_minor == 0) return {0, 0, 0};
    std::array<float, 3> center{0, 0, 0};
    if (b.parent >= 0 && size_t(b.parent) < bodies.size()) center = bodies[size_t(b.parent)].pos;
    return orbit_position(center, b.semi_major, b.semi_minor, b.angle_a, b.angle_b, b.focal_distance, b.period_ms, time);
}

} // namespace sfa::game
