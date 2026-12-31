#include "game/flight.hpp"

#include "game/power.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::game {

namespace {
Vec3 col(const Mat3& m, int c) { return {m[size_t(c)], m[size_t(3 + c)], m[size_t(6 + c)]}; }
void set_col(Mat3& m, int c, Vec3 v) { m[size_t(c)] = v[0]; m[size_t(3 + c)] = v[1]; m[size_t(6 + c)] = v[2]; }
double dot(Vec3 a, Vec3 b) { return a[1] * b[1] + a[2] * b[2] + a[0] * b[0]; }
// 0x478280: normalises in place, returns the old length (0 stays 0)
double normalize(Vec3& v) {
    const double q = v[1] * v[1] + v[2] * v[2] + v[0] * v[0];
    if (q == 0.0) return 0.0;
    const double l = std::sqrt(q);
    for (auto& c : v) c /= l;
    return l;
}
// 0x4791c0: Gram-Schmidt over the columns 0, 1, 2
void orthonormalize(Mat3& m) {
    Vec3 c0 = col(m, 0), c1 = col(m, 1), c2 = col(m, 2);
    normalize(c0);
    const double d01 = dot(c0, c1);
    for (size_t k = 0; k < 3; ++k) c1[k] -= c0[k] * d01;
    normalize(c1);
    const double d02 = dot(c0, c2), d12 = dot(c1, c2);
    for (size_t k = 0; k < 3; ++k) c2[k] -= c0[k] * d02 + c1[k] * d12;
    normalize(c2);
    set_col(m, 0, c0); set_col(m, 1, c1); set_col(m, 2, c2);
}
double f32(double v) { return double(float(v)); }
} // namespace

Mat3 mat_mul(const Mat3& a, const Mat3& b) {   // 0x478620: a · b
    Mat3 r{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j) r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    return r;
}
Vec3 mat_vec(const Mat3& m, const Vec3& v) {   // 0x4715e0
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
Vec3 mat_tvec(const Mat3& m, const Vec3& v) {  // 0x478390
    return {m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]};
}

Mat3 rotation_from_vector(const Vec3& r0) {
    Vec3 r = r0;
    const double a = normalize(r);
    const double s = std::sin(a), c = std::cos(a), t = 1.0 - c, x = r[0], y = r[1], z = r[2];
    return {t * x * x + c, t * x * y - s * z, t * x * z + s * y,
            t * x * y + s * z, t * y * y + c, t * y * z - s * x,
            t * x * z - s * y, t * y * z + s * x, t * z * z + c};
}

double speed(const FlightState& s) { return std::sqrt(dot(s.vel, s.vel)) / kTicksPerSecond; }

void add_target_velocity(FlightState& s, const std::array<float, 3>& d, double limit) {
    for (size_t k = 0; k < 3; ++k) {
        float& t = s.target_vel[k];
        if ((d[k] > 0.f && double(t) < limit) || (d[k] < 0.f && -limit < double(t))) t += d[k];
    }
}

int relative_position_flags(const Vec3& l) {
    const double x = l[0], y = l[1], z = l[2];
    if (z >= 0) return z < x ? 8 : (y <= z ? 1 : 16);   // 0x4207f5…
    if (z <= x) return y < z ? 32 : 2;                   // 0x4207d8…
    return 4;
}

Vec3 world_velocity_tick(const FlightState& s) {
    const Vec3 w = mat_vec(s.rot, s.vel);
    return {w[0] / kTicksPerSecond, w[1] / kTicksPerSecond, w[2] / kTicksPerSecond};
}

void movement_step(FlightState& s, const data::ShipDef& d, double dt, PowerNet* power, const FlightFlags& fl) {
    // inputs (0x4c6856…0x4c6b2b); .SHP values as after 0x51b0b0, as float
    Vec3 T;
    if (fl.controlled && !fl.disabled) T = {double(s.target_vel[0]), double(s.target_vel[1]), double(s.target_vel[2])};
    else T = s.vel;
    const Vec3 wt{double(s.target_ang[0]), double(s.target_ang[1]), double(s.target_ang[2])};
    const Mat3 m = s.rot;
    Vec3 p{double(s.last_dv[0]), double(s.last_dv[1]), double(s.last_dv[2])};
    const bool has_p = !(p[0] == 0.0 && p[1] == 0.0 && p[2] == 0.0);   // 0x4c7b80
    const Vec3 wc = s.ang;
    Vec3 wmax, aang;
    for (size_t i = 0; i < 3; ++i) {
        wmax[i] = f32(d.max_angular_velocity[i] * kShpVelScale);
        aang[i] = f32(d.max_angular_acceleration[i] * kShpAccScale);
    }
    const double span = 3.141592653589793 * 0.05;   // 0x5a7358 · 0x5a73b0

    // angular velocity per axis (0x4c6b5e…0x4c6def)
    Vec3 w = wc;
    if (!fl.disabled)
        for (size_t i = 0; i < 3; ++i) {
            double hi = wmax[i];
            if (wc[i] > wmax[i]) { const double c = wc[i] - span; hi = wmax[i] < c ? c : wmax[i]; }
            double lo = -wmax[i];
            if (-wmax[i] > wc[i]) { const double c = wc[i] + span; lo = -wmax[i] > c ? c : -wmax[i]; }
            double up = aang[i] * dt + wc[i];
            if (!(hi > up)) up = hi;
            double dn = wc[i] - aang[i] * dt;
            if (!(lo < dn)) dn = lo;
            w[i] = wt[i] > up ? up : (wt[i] < dn ? dn : wt[i]);
        }

    // rotation (0x4c6df8…0x4c6f75): first pitch/yaw, then roll, each in ship space; then Gram-Schmidt
    const Mat3 mmid = mat_mul(m, rotation_from_vector({w[0] * dt, w[1] * dt, 0.0}));
    Mat3 mnew = mat_mul(mmid, rotation_from_vector({0.0, 0.0, w[2] * dt}));
    orthonormalize(mnew);

    Vec3 out{0, 0, 0}, pos = s.pos, v = s.vel;
    if (!fl.immovable) {   // 0x4c6f86: immovable → position stays, v = 0, acceleration 0
        if (has_p) {       // 0x4c7118: last push onto v, desired and +0x2dc, then +0x308 = 0
            for (size_t i = 0; i < 3; ++i) {
                v[i] += p[i];
                T[i] += p[i];
                s.target_vel[i] = float(double(s.target_vel[i]) + p[i]);
                s.last_dv[i] = 0.f;
            }
        }
        Vec3 a1, a2;
        for (size_t i = 0; i < 3; ++i) { a1[i] = f32(d.max_acceleration[i] * kShpAccScale); a2[i] = -a1[i]; }
        a2[2] = a1[2] * -0.5;   // 0x4c721c: braking along the axis only with half the acceleration (0x5a73b8)
        const bool imp_zero = s.impulse[0] == 0.f && s.impulse[1] == 0.f && s.impulse[2] == 0.f;   // TEST 0x7fffffff
        if (fl.free_vel) {   // 0x4c7277: v = (0, 0, desired z), continue at 0x4c7666 (without the energy limit)
            out = {0.0, 0.0, T[2]};
        } else if (fl.disabled) {   // 0x4c72c7: world velocity stays, damped with e^(−0.02·dt) (0x5a73c0)
            const double f = std::exp(dt * -0.02);
            out = mat_tvec(mnew, mat_vec(m, v));
            for (auto& c : out) c *= f;
        } else {
            for (size_t i = 0; i < 3; ++i) {   // 0x4c740d…0x4c75c8
                const double up = a1[i] * dt + v[i], dn = a2[i] * dt + v[i];
                out[i] = T[i] > up ? up : (T[i] < dn ? dn : T[i]);
            }
            if (!fl.towed && imp_zero && power) {   // 0x4c75d1…0x4c7663: impulse energy for |v| (0x52af40, values per tick)
                const int impulse = power->find("Impulse");
                const double l = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
                if (impulse >= 0) {
                    const double got = impulse_set_speed(*power, impulse, d.max_velocity, l / kTicksPerSecond) * kTicksPerSecond;
                    if (got < l) for (auto& c : out) c = c / l * got;
                }
            }
        }
        if (!imp_zero)   // 0x4c766d…0x4c76b9
            for (size_t i = 0; i < 3; ++i) impulse_axis_step(s.impulse[i], s.target_vel[i], out[i]);
        const Vec3 step = mat_vec(mmid, {out[0] * dt, out[1] * dt, out[2] * dt});   // 0x4c76be: with the rotation before the roll
        for (size_t i = 0; i < 3; ++i) pos[i] += step[i];
        if (fl.towed && fl.tow) {   // 0x4c773e–0x4c784a: position' from 0x4df940, v' = M_centreᵀ · (position' − position) / dt
            pos = fl.tow(pos);
            out = mat_tvec(mmid, {(pos[0] - s.pos[0]) / dt, (pos[1] - s.pos[1]) / dt, (pos[2] - s.pos[2]) / dt});
        }
        for (size_t i = 0; i < 3; ++i) s.accel[i] = f32((out[i] - v[i]) / dt);   // 0x4c795f
    } else {
        s.accel = {0, 0, 0};
    }
    // 0x4c7bc0: write back as float
    for (size_t i = 0; i < 3; ++i) { s.pos[i] = f32(pos[i]); s.vel[i] = f32(out[i]); s.ang[i] = f32(w[i]); }
    for (size_t i = 0; i < 9; ++i) s.rot[i] = f32(mnew[i]);
}

void rotation_key_step(FlightState& s, const data::ShipDef& d, int axis, bool negative) {
    const float a = float(d.max_angular_acceleration[size_t(axis)] * kShpAccScale);   // +0x2e8 + axis · 4 (0x51b116)
    s.target_ang[size_t(axis)] = s.target_ang[size_t(axis)] + (negative ? -a : a);   // 0x437302
    clamp_target_ang(s, d);
}

void clamp_target_ang(FlightState& s, const data::ShipDef& d) {
    for (size_t i = 0; i < 3; ++i) {   // 0x51e430: −w ≤ desired ≤ w
        const float w = float(d.max_angular_velocity[i] * kShpVelScale);
        if (s.target_ang[i] < -w) s.target_ang[i] = -w;
        else if (s.target_ang[i] > w) s.target_ang[i] = w;
    }
}

void decay_target_ang(FlightState& s, const data::ShipDef& d, bool pitch) {
    for (size_t i = pitch ? 0 : 1; i < 3; ++i) {   // 0x4345d2: axis 0 only with argument ≠ 0
        float& v = s.target_ang[i];
        const float a = float(d.max_angular_acceleration[i] * kShpAccScale);
        if (v < 0) v = v <= a ? v + a : 0.f;   // 0x4345e7/0x43465c/0x4346d1 (v ≤ a always holds for a > 0)
        else if (v > 0) v = v < a ? 0.f : v - a;   // 0x43461e/0x434693/0x43470e
    }
}

void impulse_axis_step(float& imp, float& target, double& out) {
    if (imp == 0.f) return;   // TEST 0x7fffffff: ±0
    const double i = double(imp), s = i * 0.02;   // 0x5a7390
    double step;
    if (i > 0) { const double m = std::max(s, 0.2); step = i > m ? m : i; }      // 0x5a73a0
    else { const double m = std::min(s, -0.2); step = i < m ? m : i; }           // 0x5a7398
    const bool same = i > 0 ? !(out < 0) : !(out > 0);
    if (same && !(std::fabs(out) < std::max(std::fabs(step), 0.25))) {          // 0x5a73a8
        imp = float(i - step);
        target = float(double(target) - step);
        out -= step;
    } else {
        imp = 0.f;
        out = 0.0;
    }
}

void torpedo_speed_step(Vec3& vel, const Vec3& dir, double& speed, double vmax, double acc) {
    const double ns = std::min(speed + acc, vmax);
    for (size_t k = 0; k < 3; ++k) vel[k] += dir[k] * (ns - speed);
    speed = ns;
}

} // namespace sfa::game
