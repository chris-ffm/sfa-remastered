#include "game/ai_steer.hpp"
#include "game/combat.hpp"
#include "game/warp_plan.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <numbers>

namespace sfa::game {

namespace {
double dot3(const Vec3& a, const Vec3& b) { return a[1] * b[1] + a[2] * b[2] + a[0] * b[0]; }
// 0x478280: normalises, returns the old length (0 stays 0)
double normalize3(Vec3& v) {
    const double q = v[0] * v[0] + v[2] * v[2] + v[1] * v[1];
    if (q == 0.0) return 0.0;
    const double l = std::sqrt(q);
    for (auto& c : v) c /= l;
    return l;
}
} // namespace

// 0x47ab50: acos with limits (> 1 → 0, < −1 → π)
double acos_clamped(double x) {
    if (x > 1.0) return 0.0;
    if (x < -1.0) return 3.141592653589793;
    return std::acos(x);
}

// 0x478ed0: u = b − a·(a·b), normalised; too short (< 1e-12, [0x5a66f0]) → 0x478d10
Vec3 perp_unit(const Vec3& a, const Vec3& b) {
    const double ab = dot3(a, b);
    Vec3 u{b[0] - a[0] * ab, b[1] - a[1] * ab, b[2] - a[2] * ab};
    if (normalize3(u) < 1e-12) u = any_perp_unit(a);
    return u;
}

Vec3 any_perp_unit(const Vec3& a) {
    size_t i = 0;
    double m = std::fabs(a[0]);
    for (size_t k = 1; k < 3; ++k)
        if (std::fabs(a[k]) < m) { m = std::fabs(a[k]); i = k; }
    Vec3 u{-a[0] * a[i], -a[1] * a[i], -a[2] * a[i]};
    u[i] += 1.0;
    normalize3(u);
    return u;
}

bool profile_position(double& out, double x0, double t, double u, double vmax, double acc) {
    if (acc == 0.0) {   // 0x47b610: final speed · t + x0
        out = u * t + x0;
        return out < 0.0;
    }
    const double s_brake = (vmax * vmax - u * u) / acc * -0.5;   // [0x5a6700] = −0.5: position from which braking starts (≤ 0)
    const double t_brake = (u - vmax) / acc;                      // profile time there (arrival at 0)
    if (!(0.0 < vmax)) {
        out = x0;
        return x0 < 0.0;
    }
    double tau;
    if (s_brake <= x0) {
        if (0.0 <= x0) tau = u == 0.0 ? 0.0 : x0 / u;
        else tau = -((std::sqrt(acc * x0 * -2.0 + u * u) - u) / acc);   // [0x5a6728] = −2
    } else {
        tau = t_brake - (s_brake - x0) / vmax;
    }
    tau += t;
    if (t_brake <= tau) out = (0.0 <= tau ? u : acc * tau * -0.5 + u) * tau;
    else out = (tau - t_brake) * vmax + s_brake;
    return out < 0.0;
}

bool profile_position_accel(double& out, double x0, double t, double u, double vmax, double acc) {
    if (!(0.0 < vmax)) { out = x0; return x0 < 0.0; }       // 0x47b790
    if (acc == 0.0) { out = u * t + x0; return out < 0.0; }   // 0x47b7d6
    const double usq = u * u;
    const double s_full = (vmax * vmax - usq) / acc * 0.5;    // 0x47b7fc: distance up to vmax
    const double t_full = (vmax - u) / acc;                   // time up to vmax
    double tau;
    if (x0 < 0.0) {                                           // 0x47b83d
        if (u == 0.0) { out = x0; return true; }              // 0x47b856
        tau = x0 / u;
    } else if (x0 < s_full) {
        tau = (std::sqrt(x0 * acc * 2.0 + usq) - u) / acc;   // 0x47b881
    } else {
        tau = (x0 - s_full) / vmax + t_full;                  // 0x47b89b
    }
    tau += t;                                                 // 0x47b8aa
    if (tau < 0.0) out = u * tau;
    else if (tau < t_full) out = (tau * acc * 0.5 + u) * tau;
    else out = (tau - t_full) * vmax + s_full;
    return out < 0.0;
}


Vec3 rotate_toward(const Vec3& a, const Vec3& b, double ang) {
    const Vec3 u = perp_unit(a, b);
    // 0x479fe0: a·cos + u·sin
    const double s = std::sin(ang), c = std::cos(ang);
    return {a[0] * c + u[0] * s, a[1] * c + u[1] * s, a[2] * c + u[2] * s};
}

GotoStep goto_step(const FlightState& st, const Vec3& target, double dt, double vmax, double acc, Vec3& last_dir) {
    GotoStep r;
    Vec3 dir{target[0] - st.pos[0], target[1] - st.pos[1], target[2] - st.pos[2]};
    const double dist = normalize3(dir);   // 0x478280 on (target − position)
    double x = 0.0;
    profile_position(x, -dist, dt, 0.0, vmax, acc);
    const double step = x + dist;          // 0x4da038: new position − (−distance)
    if (std::fabs(dist) > 10.0) {          // [0x5a7480] = 10
        r.dir = dir;
        last_dir = dir;                    // 0x4da108: rule+0x2c
    } else {                               // 0x4da120: stored direction, if it is zero, column 2 of node+0x68 (0x4da27b: 0x470be0(…, 2))
        if (last_dir[0] == 0.0 && last_dir[1] == 0.0 && last_dir[2] == 0.0) last_dir = {st.rot[2], st.rot[5], st.rot[8]};
        r.dir = last_dir;
    }
    for (size_t i = 0; i < 3; ++i) r.pos[i] = st.pos[i] + dir[i] * step;   // 0x4da36f–0x4da397: always normalised with (target − position)
    r.done = step < 0.01 && st.vel[0] == 0.0 && st.vel[1] == 0.0 && st.vel[2] == 0.0;   // [0x5a7510] = 0,01; node+0xb0 = 0
    return r;
}

namespace {
Vec3 col3(const Mat3& m, size_t i) { return {m[i], m[3 + i], m[6 + i]}; }   // 0x470be0
}

Vec3 slerp_toward(const Vec3& a, const Vec3& b, double t) {
    const double c = dot3(a, b);
    if (c >= 1.0) return a;                                           // [0x5a66e8] = 1
    return rotate_toward(a, b, acos_clamped(c) * t);                  // 0x47ab50, 0x478ed0: u·sin(θt) + a·cos(θt)
}

FollowStep fly_to_point_behind(const Vec3& p_own, const Vec3& p_t, const Vec3& v_t, const Mat3& m_t, double d, double r_own, double v1,
                               double v2, double dt, double vmax, double acc, bool object_variant) {
    const auto add_scaled = [](const Vec3& p, const Vec3& v, double k) { return Vec3{p[0] + v[0] * k, p[1] + v[1] * k, p[2] + v[2] * k}; };
    const double r = std::sqrt(r_own * r_own + d * d);                // 0x4ae55f
    Vec3 dh{p_t[0] - p_own[0], p_t[1] - p_own[1], p_t[2] - p_own[2]}; // 0x470cd0: target − own position
    normalize3(dh);
    const Vec3 nd{-dh[0], -dh[1], -dh[2]};                            // 0x47e0f0
    Vec3 goal = add_scaled(p_t, nd, r);                               // 0x4ae646: point on the own side
    const Vec3 w = mat_vec(m_t, v_t);                                 // 0x4715e0: velocity of the target in world axes
    Vec3 back{-w[0], -w[1], -w[2]};                                   // 0x4ae75c
    const double speed = normalize3(back);
    if (speed > v1) {                                                 // 0x4ae810
        const Vec3 side = perp_unit(back, nd);                        // 0x479110: own side perpendicular to the velocity
        Vec3 k{back[0] * d + side[0] * r_own, back[1] * d + side[1] * r_own, back[2] * d + side[2] * r_own};   // 0x471560, 0x4735d0
        normalize3(k);
        const Vec3 behind = add_scaled(p_t, k, r);
        if (dot3(k, nd) == 1.0 || !(speed < v2)) goal = behind;       // [0x5a6e58] = 1; speed ≥ v2
        else goal = add_scaled(p_t, slerp_toward(nd, k, (speed - v1) / (v2 - v1)), r);   // 0x479d80
        Vec3 g{goal[0] - p_t[0], goal[1] - p_t[1], goal[2] - p_t[2]};
        if (dot3(dh, g) > 0.0) {                                      // [0x5a6e40] = 0: point beyond the target → sideways next to it
            normalize3(g);
            Vec3 axis2;
            if (object_variant) {                                     // 0x4b04c9–0x4b05bb
                const double c = dot3(dh, g);
                axis2 = {g[0] - dh[0] * c, g[1] - dh[1] * c, g[2] - dh[2] * c};   // 0x4736f0, 0x470cd0
                normalize3(axis2);                                     // 0x478280
            } else axis2 = perp_unit(dh, g);                           // 0x479110
            goal = add_scaled(p_t, axis2, r);
        }
    }
    Vec3 to{goal[0] - p_own[0], goal[1] - p_own[1], goal[2] - p_own[2]};   // 0x4af040
    const double dist = normalize3(to);
    double x = 0.0;
    profile_position(x, -dist, dt, 0.0, vmax, acc);                   // 0x4af109
    const double step = x + dist;
    FollowStep out;
    out.pos = add_scaled(p_own, to, step);                            // 0x4af1ba
    if (!(dist > r * 0.1)) out.dir = dh;                              // [0x5a6e98] = 0.1: close to the wish point look at the target
    else if (dist < r * 0.2) out.dir = slerp_toward(dh, to, (step - r * 0.1) / (r * 0.2 - r * 0.1));   // [0x5a6ea0]; 0x4af337 takes the step, not the distance
    else out.dir = to;
    return out;
}

FollowStep slow_to_stop(const Vec3& pos, const Vec3& vel, const Mat3& rot, double a, double dt) {
    Vec3 v = mat_vec(rot, vel);                                       // 0x4b91f8: 0x4715e0(node+0x68, node+0xb0)
    const double sp = std::sqrt(v[0] * v[0] + v[2] * v[2] + v[1] * v[1]);
    const double lim = dt * a;                                        // 0x4b9273
    if (lim > sp || sp == 0.0) v = {0, 0, 0};                         // 0x4b9295/0x4b92aa
    else {
        const double k = (sp - lim) / sp;
        for (auto& c : v) c *= k;
    }
    FollowStep out;
    for (size_t i = 0; i < 3; ++i) out.pos[i] = pos[i] + v[i] * dt;  // 0x471560, 0x4714e0
    out.dir = {rot[2], rot[5], rot[8]};                               // 0x4b934f: 0x470be0(…, 2)
    return out;
}

FollowStep coast_then_stop(const Vec3& pos, const Vec3& vel, const Mat3& rot, bool coasting, double dt) {
    Vec3 p, v;
    Mat3 m;
    for (size_t i = 0; i < 3; ++i) { p[i] = double(float(pos[i])); v[i] = double(float(vel[i])); }
    for (size_t i = 0; i < 9; ++i) m[i] = double(float(rot[i]));
    const Vec3 w = mat_vec(m, v);                                              // 0x4eb236
    const double k = coasting ? dt : std::exp(dt * -0.06666666666666667) * dt;   // 0x4eb333 / 0x4eb384–0x4eb3b9
    FollowStep out;
    for (size_t i = 0; i < 3; ++i) out.pos[i] = p[i] + w[i] * k;               // 0x471560, 0x4735d0
    out.dir = {m[2], m[5], m[8]};                                              // 0x4eb2e5: 0x470be0(…, 2)
    return out;
}

FollowStep fly_in_direction(const Vec3& pos, const Vec3& dir, double speed, double vmax, double dt) {
    if (vmax < speed) speed = vmax;                                            // 0x4ec11d–0x4ec133
    const double k = speed * dt;                                               // 0x4ec189
    FollowStep out;
    for (size_t i = 0; i < 3; ++i) out.pos[i] = double(float(pos[i])) + dir[i] * k;
    out.dir = dir;
    return out;
}

bool ship_stopped(const Vec3& p_last, const Vec3& p_prev, const Mat3& r_last, const Mat3& r_prev) {
    Vec3 dp, df;
    for (size_t i = 0; i < 3; ++i) {
        dp[i] = double(float(p_prev[i])) - double(float(p_last[i]));              // 0x4c4ff4: 0x470cd0
        df[i] = double(float(r_prev[3 * i + 2])) - double(float(r_last[3 * i + 2]));   // 0x4c502f: column 2 (0x470be0)
    }
    const double lp = std::sqrt(dp[0] * dp[0] + (dp[1] * dp[1] + dp[2] * dp[2]));   // 0x4c5096
    if (!(lp < 1e-5)) return false;                                               // 0x4c50b0: [0x5a6f28]
    const double lf = std::sqrt(df[0] * df[0] + (df[1] * df[1] + df[2] * df[2]));   // 0x4c50c1
    return lf < 1e-5;                                                             // 0x4c50db
}

double roll_rate(const Mat3& m0, const Mat3& m1, const Mat3* ref, double w_z, double dt, double wmax_z, double wacc_z) {
    const Vec3 f0 = col3(m0, 2), f1 = col3(m1, 2);
    const double f = dot3(f1, f0);                                    // 0x47f8d0
    Vec3 w{0, 0, 0}, v{0, 0, 0};
    if (f > 0.9995) {                                                 // [0x5a73d0]
        if (ref) w = perp_unit(f1, col3(*ref, 1));                    // 0x4c8ba7: up of the reference perpendicular to F1 (0x478ed0)
        else w = col3(m1, 1);                                         // 0x4c8fb9: own up after the step
    }
    if (f < 0.9999) {                                                 // [0x5a73d8]: bank angle in the turn
        Vec3 n{f0[1] * f1[2] - f0[2] * f1[1], f0[2] * f1[0] - f0[0] * f1[2], f0[0] * f1[1] - f0[1] * f1[0]};   // 0x473650
        if (dot3(n, col3(m1, 1)) < 0.0) n = {-n[0], -n[1], -n[2]};   // 0x4c8d06, 0x47e0f0
        const double s = normalize3(n);
        double b = std::atan2(s, f) / dt * 0.25;                      // fpatan, [0x5a73a8]
        const double bmax = 3.141592653589793 * 0.2;                  // [0x5a7358] · [0x5a73a0]
        if (bmax < b) b = bmax;
        Vec3 q = perp_unit(f1, f0);
        q = {-q[0], -q[1], -q[2]};
        v = rotate_toward(n, q, b);                                   // 0x479fe0
    }
    Vec3 t;
    double g;
    if (f < 0.9995) { t = v; g = 1.0; }                               // 0x4c8f42
    else if (f < 0.9999) {                                            // 0x4c9062: transition
        const double k = (f - 0.9999) * -2500.000000000275;          // [0x5a73e0]
        t = slerp_toward(w, v, k);                                    // 0x479d80
        g = k * 0.9 + 0.1;                                            // [0x5a73e8], [0x5a73f0]
    } else { t = w; g = 0.1; }                                        // 0x4c9134
    const double e = std::atan2(dot3(col3(m1, 0), t), dot3(col3(m1, 1), t)) * g;   // 0x4c9378
    const double ae = std::fabs(e);
    double x = 0.0;
    profile_position(x, -ae, dt, 0.0, wmax_z, wacc_z);                // 0x4c93bb
    double out = x + ae;
    if (0.0 < e) out = -out;
    double hi = w_z + wacc_z * dt;                                    // +0x2cc + +0x2f0·dt
    if (wmax_z < hi) hi = wmax_z;
    double lo = w_z - wacc_z * dt;
    if (-wmax_z > lo) lo = -wmax_z;
    if (out < lo) out = lo;
    else if (out > hi) out = hi;
    return out;
}

void steer_to(FlightState& s, const data::ShipDef& d, const Vec3& want_pos, const Vec3& want_dir0, double dt, double vmax, bool clamp,
              bool limit_turn, const Mat3* ref) {
    // RUpdateShipCoords 0x4ca510: limits as float like after 0x51b0b0
    Vec3 acc_up, acc_dn, wmax, wacc;
    for (size_t i = 0; i < 3; ++i) {
        acc_up[i] = double(float(d.max_acceleration[i] * kShpAccScale));          // +0x2f8…
        wmax[i] = double(float(d.max_angular_velocity[i] * kShpVelScale));        // +0x2d0…
        wacc[i] = double(float(d.max_angular_acceleration[i] * kShpAccScale));    // +0x2e8…
    }
    acc_dn = {-acc_up[0], -acc_up[1], acc_up[2] * -0.5};   // 0x4ca7ba–0x4ca7e5 ([0x5a73b8] = −0,5)
    Vec3 want_dir = want_dir0;
    if (limit_turn)   // mode bit 2 → 0x4c87c0: rotate forward (column 2 of node+0x68, 0x4ca931: 0x470be0(…, 2)) only by the profile step towards the desired direction
        want_dir = turn_step({s.rot[2], s.rot[5], s.rot[8]}, want_dir, dt, wmax[0], wacc[0]);

    // 0x4c7d60, rotation: desired direction into ship space (0x478390), angle to +z, axis (0,0,1) × d (0x473650, zero → (0,1,0))
    Vec3 dl{0, 0, 1};
    if (!(want_dir[0] == 0.0 && want_dir[1] == 0.0 && want_dir[2] == 0.0)) {   // 0x4c7b80
        dl = mat_tvec(s.rot, want_dir);
        normalize3(dl);
    }
    const double ang = acos_clamped(dl[2]);
    Vec3 axis{-dl[1], dl[0], 0.0};
    if (normalize3(axis) == 0.0) axis[1] = 1.0;   // 0x4c7eb5: length 0 ([0x5a7380]) → y = 1
    Vec3 w_out;
    for (size_t i = 0; i < 3; ++i) {   // 0x4c7f34–0x4c816a
        const double want = axis[i] * (ang / dt);
        double up = wacc[i] * dt + s.ang[i];
        if (wmax[i] <= up) up = wmax[i];
        double dn = s.ang[i] - wacc[i] * dt;
        if (dn <= -wmax[i]) dn = -wmax[i];
        w_out[i] = want <= up ? (dn <= want ? want : dn) : up;
    }
    w_out[2] = 0.0;   // 0x4c8183; 0x4c88f0 sets the roll value afterwards (below, with the rotation after the step)

    // 0x4c8170–0x4c83c0, speed: rotation after this step = M · R(ω·dt); v_des = (desired position − position)/dt in its ship space
    const Mat3 mpred = mat_mul(s.rot, rotation_from_vector({w_out[0] * dt, w_out[1] * dt, w_out[2] * dt}));
    const Vec3 dv{(want_pos[0] - s.pos[0]) / dt, (want_pos[1] - s.pos[1]) / dt, (want_pos[2] - s.pos[2]) / dt};
    const Vec3 vl = mat_tvec(mpred, dv);
    Vec3 v_out = vl;
    if (clamp)
        for (size_t i = 0; i < 3; ++i) {   // 0x4c83d0–0x4c85e4
            double up = acc_up[i] * dt + s.vel[i];
            if (vmax <= up) up = vmax;
            double dn = acc_dn[i] * dt + s.vel[i];
            if (dn <= -vmax) dn = -vmax;
            v_out[i] = vl[i] <= up ? (dn <= vl[i] ? vl[i] : dn) : up;
        }
    w_out[2] = roll_rate(s.rot, mpred, ref, s.ang[2], dt, wmax[2], wacc[2]);   // 0x4caa40: roll controller
    // 0x4caa54–0x4caa8d: as float to +0x2dc… and +0x2b8…
    for (size_t i = 0; i < 3; ++i) {
        s.target_vel[i] = float(v_out[i]);
        s.target_ang[i] = float(w_out[i]);
    }
}

bool profile_position_run(double& out, double x0, double t, double len, double v1, double vmax, double u, double dec, double acc) {
    if (!(0.0 < vmax)) { out = x0; return x0 < 0.0; }                                   // 0x47bbd0
    if (!(0.0 < acc)) { out = v1 * t * x0; return out < 0.0; }                          // 0x47bc16
    if (!(0.0 < dec)) return profile_position_accel(out, x0, t, v1, vmax, acc);         // 0x47bc7e
    const double v1q = v1 * v1, vmq = vmax * vmax, uq = u * u;                           // [esp+4], [esp+0x24], [esp+0xc]
    const double sa = (vmq - v1q) / acc * 0.5, sb = (vmq - uq) / dec * 0.5;              // 0x47bcb0–0x47bcde
    const double su = (uq - v1q) / acc * 0.5, sd = (v1q - uq) / dec * 0.5;              // 0x47bcf1 / 0x47bd09 (only one each is needed)
    double s_acc, s_brk, ta, t1, ttot, vp;   // end of the approach, start of braking (distance), times, peak
    if (sb + sa < len) {                                                                 // 0x47bd1f
        s_acc = sa, s_brk = len - sb, vp = vmax;
        ta = (vmax - v1) / acc;
        t1 = (s_brk - sa) / vmax + ta;
        ttot = (vmax - u) / dec + t1;                                                    // 0x47bd36–0x47bd82
    } else {
        if (u > v1 && !(len > su)) {                                                     // 0x47bf2c, 0x47bf3b
            profile_position_accel(out, x0, t, v1, u, acc);                              // 0x47bf7e
            return out < 0.0;
        }
        if (!(u > v1) && !(sd < len)) {                                                  // 0x47bf88, 0x47bf97
            profile_position(out, x0 - len, t, u, v1, dec);                              // 0x47bfde
            out += len;
            return out < 0.0;
        }
        const double s = acc + dec, pr = acc * dec;                                     // 0x47bfea–0x47c036
        ttot = (std::sqrt(s * (len * pr * 2.0 + u * acc * u + v1 * dec * v1)) - (acc * u + dec * v1)) / pr;
        ta = (ttot * dec - v1 + u) / s;                                                  // 0x47c03c–0x47c052
        vp = acc * ta + v1;
        s_acc = (acc * ta * 0.5 + v1) * ta;                                              // 0x47c05a–0x47c076
        s_brk = s_acc, t1 = ta;
    }
    double tau;
    if (x0 < 0.0) {                                                                      // 0x47bd7e / 0x47c07a
        if (!(0.0 < v1)) { out = x0; return false; }                                     // 0x47bd9e / 0x47c098
        tau = x0 / v1;
    } else if (x0 < s_acc) tau = (std::sqrt(acc * x0 * 2.0 + v1q) - v1) / acc;           // 0x47bdd0 / 0x47c0ca
    else if (x0 < s_brk) tau = (x0 - s_acc) / vmax + ta;                                 // 0x47be00 (only with a cruise section)
    else if (x0 < len) tau = (vp - std::sqrt(vp * vp + (x0 - s_brk) * dec * -2.0)) / dec + t1;   // 0x47be21 / 0x47c0f7, [0x5a6728]
    else {
        if (!(0.0 < u)) { out = x0; return true; }                                       // 0x47be54 / 0x47c132
        tau = (x0 - len) / u + ttot;                                                     // 0x47be6d / 0x47c14b
    }
    const double tp = tau + t;                                                           // 0x47be81 / 0x47c15f
    if (tp < 0.0) out = tp * v1;
    else if (tp < ta) out = (acc * tp * 0.5 + v1) * tp;
    else if (tp < t1) out = (tp - ta) * vmax + s_acc;                                    // 0x47bee4 (only with a cruise section)
    else if (tp < ttot) {
        const double d = tp - t1;
        out = (dec * d * -0.5 + vp) * d + s_brk;                                         // 0x47bf04 / 0x47c1bc, [0x5a6700]
    } else out = (tp - ttot) * u + len;                                                  // 0x47bf23 / 0x47c1d8
    return out < 0.0;                                                                    // 0x47c1e6
}

bool profile_position_slow_zone(double& out, double x0, double t, double len, double v1, double vmax, double dec, double acc) {
    if (!(0.0 < vmax)) { out = x0; return x0 < 0.0; }                                   // 0x47b930
    if (dec == 0.0) { out = vmax * t + x0; return out < 0.0; }                           // 0x47b967 (bit test without sign)
    if (!(0.0 < acc)) return profile_position(out, x0, t, v1, vmax, dec);                // 0x47b9de
    const double q1 = v1 * v1, dq = vmax * vmax - q1;
    const double xb = dq / dec * -0.5;                                                   // 0x47ba08 (fdivr, physically verified) → [esp+0x1c]
    const double se = dq / acc * 0.5 + len;                                              // 0x47ba14 → [esp+0x2c]
    const double tl = len / v1;                                                          // 0x47ba30 → [esp+0xc]
    const double tb = (v1 - vmax) / dec;                                                 // 0x47ba3c → [esp+0x14]
    const double te = (vmax - v1) / acc + tl;                                            // 0x47ba48 → [esp+0x24]
    double tau;
    if (x0 < xb) tau = tb - (xb - x0) / vmax;                                            // 0x47ba6d
    else if (x0 < 0.0) tau = -((std::sqrt(dec * x0 * -2.0 + q1) - v1) / dec);           // 0x47ba8f
    else if (x0 < len) tau = x0 / v1;                                                    // 0x47babe
    else if (x0 < se) tau = (std::sqrt((x0 - len) * acc * 2.0 + q1) - v1) / acc + tl;    // 0x47badb
    else tau = (x0 - se) / vmax + te;                                                    // 0x47bafd
    const double tp = tau + t;                                                           // 0x47bb0d
    if (tp < tb) out = (tp - tb) * vmax + xb;                                            // 0x47bb24
    else if (tp < 0.0) out = (tp * dec * -0.5 + v1) * tp;                                // 0x47bb47
    else if (tp < tl) out = tp * v1;                                                     // 0x47bb6a
    else if (tp < te) { const double d = tp - tl; out = (acc * d * 0.5 + v1) * d + len; }   // 0x47bb7f
    else out = (tp - te) * vmax + se;                                                    // 0x47bb9b
    return out < 0.0;
}

bool profile_position_two_speed(double& out, double x0, double t, double len, double v1, double v2, double vmax, double acc) {
    if (!(0.0 < v1)) { out = x0; return x0 < 0.0; }                                     // 0x47c580
    // 0x47c5b9: v2 == 0 only triggers an assertion message (0x5979a0), no other path
    if (!(0.0 < acc)) { out = v1 * t + x0; return out < 0.0; }                           // 0x47c5e4
    const double q1 = v1 * v1, q2 = v2 * v2;
    const double sa = (q2 - q1) / acc * 0.5;                                             // 0x47c60b
    if (sa > len) return profile_position_accel(out, x0, t, v1, vmax, acc);              // 0x47c676
    const double ta = (v2 - v1) / acc;                                                   // 0x47c69a
    const double t1 = (len - sa) / v2 + ta;                                              // 0x47c6a4
    const double t2 = (vmax - v2) / acc + t1;                                            // 0x47c6b4
    const double s2 = (vmax * vmax - q2) / acc * 0.5 + len;                              // 0x47c6c2
    double tau;
    if (x0 < 0.0) tau = x0 / v1;                                                         // 0x47c6e7
    else if (x0 < sa) tau = (std::sqrt(acc * x0 * 2.0 + q1) - v1) / acc;                 // 0x47c6fa
    else if (x0 < len) tau = (x0 - sa) / v2 + ta;                                        // 0x47c71b
    else if (x0 < s2) tau = (std::sqrt((x0 - len) * acc * 2.0 + q2) - v2) / acc + t1;    // 0x47c736
    else tau = (x0 - s2) / vmax + t2;                                                    // 0x47c752
    const double tp = t + tau;                                                           // 0x47c762
    if (tp < 0.0) out = tp * v1;                                                         // 0x47c77b
    else if (tp < ta) out = (tp * acc * 0.5 + v1) * tp;                                  // 0x47c792
    else if (tp < t1) out = (tp - ta) * v2 + sa;                                         // 0x47c7b5
    else if (tp < t2) { const double d = tp - t1; out = (acc * d * 0.5 + v2) * d + len; }   // 0x47c7d8
    else out = (tp - t2) * vmax + s2;                                                    // 0x47c7ee
    return out < 0.0;
}

bool profile_position2(double& out, double x0, double t, double x1, double u, double v1, double vmax, double acc) {
    if (!(0.0 < vmax)) { out = x0; return x0 < 0.0; }                 // 0x47c210
    if (acc == 0.0) { out = t * vmax + x0; return out < 0.0; }         // 0x47c249
    if (v1 == 0.0) {                                                   // 0x47c281: stop at x1, then like 0x47b610
        const double xs = x0 - x1;
        double r = 0.0;
        profile_position(r, xs, t, v1, vmax, acc);
        out = (r - xs) + x0;
        return out < 0.0;
    }
    const double v1sq = v1 * v1, usq = u * u;
    const double t_s1 = -((v1 - u) / acc);                             // profile time from which v1 is braked to u (arrival 0)
    const double s1 = (v1sq - usq) / acc * -0.5;                       // [0x5a6700] = −0.5: position for it
    if (s1 < x1) return profile_position(out, x0, t, u, vmax, acc);   // 0x47c300ff: braking distance ends before x1 → single stage
    const double t_x1 = t_s1 - (s1 - x1) / v1;                         // profile time at x1
    const double t_b = t_x1 - (vmax - v1) / acc;                       // from here brake from vmax to v1
    const double s_b = (vmax * vmax - v1sq) / acc * -0.5 + x1;
    double tau;
    if (s_b <= x0) {
        if (x1 <= x0) {
            if (s1 <= x0) {
                if (0.0 < x0) {
                    if (u == 0.0) { out = x0; return true; }
                    tau = x0 / u;
                } else tau = -((std::sqrt(-x0 * acc * 2.0 + usq) - u) / acc);   // [0x5a66d8] = 2
            } else tau = t_s1 - (s1 - x0) / v1;
        } else tau = t_x1 - (std::sqrt((x1 - x0) * acc * 2.0 + v1sq) - v1) / acc;
    } else tau = t_b - (s_b - x0) / vmax;
    tau = t + tau;
    double r;
    if (t_b <= tau) {
        if (t_x1 <= tau) {
            if (t_s1 <= tau) r = 0.0 < tau ? u * tau : -((acc * -tau * 0.5 + u) * -tau);   // [0x5a66d0] = 0,5
            else r = (tau - t_s1) * v1 + s1;
        } else r = x1 - (acc * (t_x1 - tau) * 0.5 + v1) * (t_x1 - tau);
    } else r = (tau - t_b) * vmax + s_b;
    out = r;
    return !(0.0 <= r);
}

Vec3 rotate_about(const Vec3& v, const Vec3& axis, double ang) {
    Vec3 a = axis;
    normalize3(a);   // 0x47a1e0: axis normalised (0x478280), times angle, rotation 0x4788c0, applied with 0x4715e0
    return mat_vec(rotation_from_vector({a[0] * ang, a[1] * ang, a[2] * ang}), v);
}

namespace {
Vec3 cross3(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }   // 0x473650
}

bool camera_follow_step(const Vec3& pc, const Vec3& pt, const Mat3& mt, double dt, double r, double cone, double vmax, double acc,
                        float wmax_x, float wmax_y, CamFollowStep& out) {
    Vec3 d{pc[0] - pt[0], pc[1] - pt[1], pc[2] - pt[2]};
    const double dist = normalize3(d);                                  // 0x4e1641
    const Vec3 b{-mt[2], -mt[5], -mt[8]};                               // 0x4e1666/0x47e0f0: −column 2 of the target
    const Vec3 u = perp_unit(b, d);                                     // 0x479110
    const Vec3 w = cross3(u, b);                                        // 0x4e16f1
    const double c = std::cos(cone), s = std::sin(cone);
    const Vec3 k{b[0] * c + u[0] * s, b[1] * c + u[1] * s, b[2] * c + u[2] * s};
    const Vec3 g{pt[0] + k[0] * r, pt[1] + k[1] * r, pt[2] + k[2] * r};
    Vec3 want;
    if (dot3(d, b) > c || dot3(d, k) * dist >= r) {                     // 0x4e1879/0x4e189e → 0x4e30b0: straight to G
        Vec3 dg{g[0] - pc[0], g[1] - pc[1], g[2] - pc[2]};
        const double l = normalize3(dg);
        double x = 0.0;
        profile_position(x, -l, dt, 0.0, vmax, acc);
        want = {g[0] + dg[0] * x, g[1] + dg[1] * x, g[2] + dg[2] * x};
    } else if (r > dist) {                                              // 0x4e1f02: inside the sphere
        const double h = r * 0.5;                                       // 0x4e1719: r · 0,5 ([0x5a7370])
        const double acc_full = acc * 2.0;                              // +0x300 (acc = +0x300 · 0,5, 0x4e1448)
        const auto arc_speed = [&](double rr) {                         // 0x4c3130: min(vmax, sin(+0x2d0)·rr·2, sin(+0x2d4)·rr·2)
            double v = vmax;
            if (const double a1 = std::sin(double(wmax_x)) * rr * 2.0; a1 < v) v = a1;
            if (const double a2 = std::sin(double(wmax_y)) * rr * 2.0; a2 < v) v = a2;
            return v;
        };
        const Vec3 xc{pt[0] + k[0] * h, pt[1] + k[1] * h, pt[2] + k[2] * h};       // 0x4e1f16/0x4e1f2f: P_t + K·r/2
        Vec3 n{pc[0] - xc[0], pc[1] - xc[1], pc[2] - xc[2]};                       // 0x4e1fc0
        if (!(normalize3(n) < h)) {                                     // 0x4e2043/0x4e206f: outside the semicircle
            const double phi = std::acos(dist / r);                     // 0x4e2086 (acos 0x59837c)
            const Vec3 gd = rotate_about(d, w, phi);                    // 0x4e20d1
            const Vec3 q{pt[0] + gd[0] * h, pt[1] + gd[1] * h, pt[2] + gd[2] * h};  // 0x4e216a/0x4e2183
            const double th = acos_clamped(dot3(gd, b));                // 0x4e223c
            double x = 0.0;                                             // 0x4e22dd: profile 0x47bbd0
            profile_position_run(x, -phi * r, dt, (th - cone) * r, arc_speed(h), arc_speed(r), 0.0, acc, acc_full);
            if (x < 0.0) {                                              // 0x4e22e2: circle around Q with r/2
                const Vec3 rr = rotate_about(gd, w, x / h);
                want = {q[0] + rr[0] * h, q[1] + rr[1] * h, q[2] + rr[2] * h};
            } else {                                                    // 0x4e2475: circle around the target with r
                const Vec3 rr = rotate_about(gd, w, x / r);
                want = {pt[0] + rr[0] * r, pt[1] + rr[1] * r, pt[2] + rr[2] * r};
            }
        } else {                                                        // 0x4e2620: circle through camera and G
            const Vec3 tg = rotate_about(k, w, -1.5707963267948966);    // 0x4e27e8: −π/2 ([0x603260])
            const Vec3 m{(g[0] + pt[0]) * 0.5, (g[1] + pt[1]) * 0.5, (g[2] + pt[2]) * 0.5};   // 0x4e2879/0x4e2892
            const Vec3 pm{pc[0] - m[0], pc[1] - m[1], pc[2] - m[2]};
            const double a = dot3(pm, k), bt = dot3(pm, tg);            // 0x4e2922/0x4e2964
            const double e = (h * h - (bt * bt + a * a)) / (bt * 2.0);  // 0x4e2999–0x4e29d4 ([0x5a7378] = 2)
            const Vec3 sc{m[0] - tg[0] * e, m[1] - tg[1] * e, m[2] - tg[2] * e};     // 0x4e29ea/0x4e2a03
            const double rad = std::sqrt(e * e + h * h);                // 0x4e2aaa
            Vec3 cn{pc[0] - sc[0], pc[1] - sc[1], pc[2] - sc[2]};
            normalize3(cn);                                             // 0x4e2b2c
            Vec3 gn{g[0] - sc[0], g[1] - sc[1], g[2] - sc[2]};
            normalize3(gn);                                             // 0x4e2bcb
            const double arc = acos_clamped(dot3(cn, gn)) * rad;        // 0x4e2c12
            double x = 0.0;
            profile_position(x, -arc, dt, 0.0, arc_speed(rad), acc);   // 0x4e2c69
            const double sx = x + arc;
            if (sx < arc) {                                             // 0x4e2c77: on the circle around S
                const Vec3 rr = rotate_about(cn, w, sx / rad);
                want = {sc[0] + rr[0] * rad, sc[1] + rr[1] * rad, sc[2] + rr[2] * rad};
            } else {                                                    // 0x4e2e08: behind G continue tangentially
                const Vec3 rr = rotate_about(gn, w, 1.5707963267948966);
                want = {g[0] + rr[0] * x, g[1] + rr[1] * x, g[2] + rr[2] * x};
            }
        }
    } else {                                                            // 0x4e18c0: tangent, then arc
        const Vec3 tn = rotate_about(d, w, acos_clamped(r / dist));
        const Vec3 tp{pt[0] + tn[0] * r, pt[1] + tn[1] * r, pt[2] + tn[2] * r};
        Vec3 line{tp[0] - pc[0], tp[1] - pc[1], tp[2] - pc[2]};
        const double ll = normalize3(line);
        const double arc = (acos_clamped(dot3(tn, b)) - cone) * r;
        const double total = -(arc + ll);
        // 0x4c3130: arc speed min(vmax, sin(+0x2d0)·r·2, sin(+0x2d4)·r·2), [0x5a6e30] = 2
        double v1 = vmax;
        if (const double a1 = std::sin(double(wmax_x)) * r * 2.0; a1 < v1) v1 = a1;
        if (const double a2 = std::sin(double(wmax_y)) * r * 2.0; a2 < v1) v1 = a2;
        double x = 0.0;
        profile_position2(x, total, dt, -arc, 0.0, v1, vmax, acc);
        const double step = x - total;
        if (step <= ll) want = {pc[0] + line[0] * step, pc[1] + line[1] * step, pc[2] + line[2] * step};
        else {                                                          // 0x4e1d05: on the arc, x/r before K
            const Vec3 dir = rotate_about(k, w, x / r);
            want = {pt[0] + dir[0] * r, pt[1] + dir[1] * r, pt[2] + dir[2] * r};
        }
    }
    Vec3 look{pt[0] - want[0], pt[1] - want[1], pt[2] - want[2]};       // 0x4e3198: desired direction towards the target
    normalize3(look);
    out.pos = want;
    out.dir = look;
    return true;
}

void place_camera(FlightState& cam, const FlightState* ref, const Vec3& pos, const Vec3& dir, double dt) {
    for (size_t i = 0; i < 3; ++i) cam.pos[i] = double(float(pos[i]));   // 0x4ca1e0
    cam.target_vel = {}; cam.target_ang = {}; cam.ang = {0, 0, 0};        // +0x2dc, +0x2b8, +0x2c4 = 0
    Vec3 dl{0, 0, 1};
    if (!(dir[0] == 0.0 && dir[1] == 0.0 && dir[2] == 0.0)) {             // 0x4c7b80
        dl = mat_tvec(cam.rot, dir);
        normalize3(dl);
    }
    const double ang = acos_clamped(dl[2]);
    Vec3 axis{-dl[1], dl[0], 0.0};                                        // (0,0,1) × dl
    if (normalize3(axis) == 0.0) axis = {0, 1, 0};
    const double wl = ang / dt;                                           // ω = axis·angle/dt, rotation vector ω·dt
    Mat3 m = mat_mul(cam.rot, rotation_from_vector({axis[0] * wl * dt, axis[1] * wl * dt, axis[2] * wl * dt}));
    if (ref) {                                                            // 0x4c9a9c: roll around the line of sight, up as with the reference
        const Vec3 f{m[2], m[5], m[8]}, up{ref->rot[1], ref->rot[4], ref->rot[7]};
        const double fu = dot3(f, up);
        Vec3 u2{up[0] - f[0] * fu, up[1] - f[1] * fu, up[2] - f[2] * fu};
        if (normalize3(u2) != 0.0) {
            const double phi = std::atan2(m[0] * u2[0] + m[3] * u2[1] + m[6] * u2[2], m[1] * u2[0] + m[4] * u2[1] + m[7] * u2[2]);
            m = mat_mul(m, rotation_from_vector({0, 0, -phi}));
        }
    }
    for (size_t i = 0; i < 9; ++i) cam.rot[i] = double(float(m[i]));      // node+0x68 as float
}

Vec3 camera_mode_offset(int mode, float radius) {
    static constexpr float kOff[5][3] = {{-1.0f, 0.5f, -1.0f}, {-1.0f, -0.5f, 1.0f}, {1.0f, -0.5f, -1.0f}, {1.0f, 0.5f, 1.0f}, {0.0f, 0.25f, -1.0f}};
    if (mode < 1 || mode > 5) return {0, 0, 0};
    const float* v = kOff[mode - 1];
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    const float k = radius * 5.0f;
    return {double(v[0] / len * k), double(v[1] / len * k), double(v[2] / len * k)};
}

CamFollowStep camera_follow2_target(const Vec3& pt, const Mat3& mt, const Vec3& off) {
    const Vec3 w = mat_vec(mt, off);
    CamFollowStep st;
    for (size_t i = 0; i < 3; ++i) { st.pos[i] = pt[i] + w[i]; st.dir[i] = pt[i] - st.pos[i]; }
    return st;
}

namespace {
double odd_clamp(double x, double lo, double hi) {   // 0x4e3c54 / 0x4e3f3e
    if (lo < hi) return x < lo ? lo : (x > hi ? hi : x);
    return x < hi ? hi : (x > lo ? lo : x);
}
}

CamFollowStep camera_follow2_track(const Vec3& pc, const Vec3& h1, const Vec3& h0, double t_prev, const Mat3& mc, const Vec3& pt,
                                   const Mat3& mt, const Vec3& vt, const Vec3& off, double dt, double vmax_t, double acc_t,
                                   const Vec3& w_t, double wacc_t) {
    // 0x4e43a0: limits from the values of the target
    const double vmax = std::max(vmax_t * 1.2, 800.0);                           // 0x4e4488–0x4e449f
    const double acc = acc_t * 1.2;                                              // 0x4e44ad
    const double om = std::max(std::max(w_t[0], w_t[1]), w_t[2]) * 1.1;          // 0x4e50c0, [0x5a7578]
    const Vec3 ow = mat_vec(mt, off);
    const Vec3 s{pt[0] + ow[0], pt[1] + ow[1], pt[2] + ow[2]};
    const Vec3 w = mat_vec(mt, vt);                                              // 0x4715e0
    const Vec3 q{pc[0] + w[0] * dt, pc[1] + w[1] * dt, pc[2] + w[2] * dt};       // 0x4e4ae7/0x4e4afd
    Vec3 dl{s[0] - q[0], s[1] - q[1], s[2] - q[2]};
    const double len = normalize3(dl);                                           // 0x4e4bfd
    const double vm = std::max(vmax - dot3(dl, w), 1.0);                         // 0x4e4c05–0x4e4c3b
    double x = 0.0;
    profile_position(x, -len, dt, 0.0, vm, acc);                                 // 0x4e4c78
    const double sx = x + len;
    const Vec3 pn{q[0] + dl[0] * sx, q[1] + dl[1] * sx, q[2] + dl[2] * sx};      // 0x4e4c9a/0x4e4cb0
    Vec3 dir{pt[0] - pn[0], pt[1] - pn[1], pt[2] - pn[2]};
    normalize3(dir);
    if (dir[0] == 0.0 && dir[1] == 0.0 && dir[2] == 0.0) dir = {mc[2], mc[5], mc[8]};   // 0x4e4dfd

    // 0x4e3640
    Vec3 v{pc[0] - h1[0], pc[1] - h1[1], pc[2] - h1[2]};
    const double l1 = normalize3(v);                                             // [ebp-0x88]
    Vec3 w_old{0, 0, 0};                                                         // [ebp-0xf8]
    if (l1 != 0.0) {
        Vec3 u0{h1[0] - h0[0], h1[1] - h0[1], h1[2] - h0[2]};
        if (normalize3(u0) != 0.0) {                                             // 0x4e37e8: [0x5a7380] = 0
            Vec3 ax = cross3(u0, v);                                             // 0x4e3817
            if (!(ax[0] == 0.0 && ax[1] == 0.0 && ax[2] == 0.0)) {               // 0x4c7b80
                normalize3(ax);
                const double k = acos_clamped(dot3(u0, v)) / t_prev;             // 0x47f8d0, 0x47ab50, 0x4e387b
                w_old = {ax[0] * k, ax[1] * k, ax[2] * k};                       // 0x47e9d0
            }
        }
    }
    const double wmax = om * 1.5;                                                // [0x5a74b0]
    Vec3 d2{pn[0] - pc[0], pn[1] - pc[1], pn[2] - pc[2]};
    const double l2 = normalize3(d2);
    Vec3 w_new{0, 0, 0};                                                         // [ebp-0x80]
    if (l1 != 0.0 && l2 != 0.0) {
        const Vec3 f = turn_step(v, d2, dt, wmax, wacc_t);                       // 0x4e39d3
        Vec3 ax = cross3(v, f);                                                  // 0x4e3a43
        if (!(ax[0] == 0.0 && ax[1] == 0.0 && ax[2] == 0.0)) {
            normalize3(ax);
            const double k = acos_clamped(dot3(v, f)) / dt;
            w_new = {ax[0] * k, ax[1] * k, ax[2] * k};
        }
    }
    const double dw = dt * wacc_t;                                               // [ebp-0x118]
    Vec3 om_c{};
    for (size_t i = 0; i < 3; ++i)                                               // 0x4e3b87–0x4e3ccf
        om_c[i] = odd_clamp(w_new[i], std::max(-wmax, w_old[i] - dw), std::min(wmax, w_old[i] + dw));
    Vec3 fw;
    if (l1 == 0.0) fw = d2;                                                      // 0x4e3cd5 → 0x4e3d95
    else if (!(om_c[0] == 0.0 && om_c[1] == 0.0 && om_c[2] == 0.0)) {           // 0x4e3f76
        Vec3 c = om_c;
        fw = rotate_about(v, om_c, normalize3(c) * dt);                          // 0x478280 · dt, 0x47a1e0
    } else fw = v;                                                               // 0x4e3d39
    const Vec3 dp{pn[0] - pc[0], pn[1] - pc[1], pn[2] - pc[2]};
    const double vs = dot3(dp, fw) / dt;                                         // [ebp-0x58]
    const Vec3 vp{(pc[0] - h1[0]) / t_prev, (pc[1] - h1[1]) / t_prev, (pc[2] - h1[2]) / t_prev};   // 0x473770
    const double vpl = std::sqrt(vp[2] * vp[2] + vp[1] * vp[1] + vp[0] * vp[0]);
    const double a = acc * dt;                                                   // [ebp-0xc8]
    const double u = odd_clamp(vs, std::max(-vmax, vpl - a), std::min(vmax, vpl + a));
    CamFollowStep st;
    st.pos = {pc[0] + fw[0] * u * dt, pc[1] + fw[1] * u * dt, pc[2] + fw[2] * u * dt};   // 0x4736f0, 0x4735d0
    st.dir = dir;                                                                // +0x40 = +0x38
    return st;
}

PointBehind point_behind_x(const Vec3& p_own, const Vec3& p_t, const Mat3& m_t, double d1, double d2) {
    const double len = std::sqrt(d2 * d2 + d1 * d1);
    Vec3 u{p_t[0] - double(float(p_own[0])), p_t[1] - double(float(p_own[1])), p_t[2] - double(float(p_own[2]))};
    normalize3(u);
    const Vec3 fwd{m_t[2], m_t[5], m_t[8]};
    const Vec3 b{-fwd[0], -fwd[1], -fwd[2]};
    const double c = (b[1] * u[1] + b[2] * u[2]) + b[0] * u[0];
    Vec3 w;
    if (std::fabs(c) == 1.0) w = any_perp_unit(b);   // 0x4b1e7a, without a second normalisation
    else {
        w = {-(u[0] - b[0] * c), -(u[1] - b[1] * c), -(u[2] - b[2] * c)};   // 0x4736f0, 0x470cd0, 0x47e0f0
        normalize3(w);
    }
    Vec3 d{b[0] * d1 + w[0] * d2, b[1] * d1 + w[1] * d2, b[2] * d1 + w[2] * d2};
    normalize3(d);
    return {{p_t[0] + d[0] * len, p_t[1] + d[1] * len, p_t[2] + d[2] * len}, fwd};
}

PointBehind turn_to_ship(const Vec3& p_own, const Vec3& p_t, const Mat3& m_t) {
    const Vec3 po{double(float(p_own[0])), double(float(p_own[1])), double(float(p_own[2]))};
    Vec3 d{double(float(p_t[0])) - po[0], double(float(p_t[1])) - po[1], double(float(p_t[2])) - po[2]};
    normalize3(d);
    if (d[0] == 0.0 && d[1] == 0.0 && d[2] == 0.0) d = {double(float(m_t[2])), double(float(m_t[5])), double(float(m_t[8]))};
    return {po, d};
}

bool profile_position_arc(double& out, double x0, double t, double len, double u, double vmax, double a1, double a2) {
    if (!(0.0 < vmax)) { out = x0; return x0 < 0.0; }                 // 0x47b930
    if (a1 == 0.0) { out = vmax * t + x0; return out < 0.0; }         // 0x47b967
    if (!(0.0 < a2)) return profile_position(out, x0, t, u, vmax, a1);   // 0x47b99f → 0x47b610
    const double usq = u * u, dv2 = vmax * vmax - usq;
    const double sb = dv2 / a1 * -0.5;                                // 0x47ba0c: braking distance (negative), [0x5a6700] = −0.5
    const double sa = dv2 / a2 * 0.5;                                 // 0x47ba18: start-up distance
    const double tl = len / u;                                        // 0x47ba34: time on the arc
    const double mb = (u - vmax) / a1;                                // 0x47ba3c: −braking time
    const double la = len + sa;
    const double tla = (vmax - u) / a2 + tl;                          // 0x47ba56
    double tau;
    if (x0 < sb) tau = mb - (sb - x0) / vmax;                         // 0x47ba6d
    else if (x0 < 0.0) tau = -((std::sqrt(a1 * x0 * -2.0 + usq) - u) / a1);   // 0x47ba8f, [0x5a6728] = −2
    else if (x0 < len) tau = x0 / u;                                  // 0x47babe
    else if (x0 < la) tau = (std::sqrt((x0 - len) * a2 * 2.0 + usq) - u) / a2 + tl;   // 0x47badb, [0x5a66d8] = 2
    else tau = (x0 - la) / vmax + tla;                                // 0x47bafd
    tau += t;                                                         // 0x47bb0d
    if (tau < mb) out = (tau - mb) * vmax + sb;                       // 0x47bb24
    else if (tau < 0.0) out = (tau * a1 * -0.5 + u) * tau;            // 0x47bb47
    else if (tau < tl) out = tau * u;                                 // 0x47bb6a
    else if (tau < tla) { const double r = tau - tl; out = (a2 * r * 0.5 + u) * r + len; }   // 0x47bb7f
    else out = (tau - tla) * vmax + la;                               // 0x47bb9b
    return out < 0.0;
}

EvasiveVeerStep evasive_veer_step(EvasiveVeerState& st, const Vec3& p_own, const Vec3& p_t, const Mat3& m_t, double d, double theta, double v,
                                  double dist, double dt, double vmax, double acc, bool cloak) {
    auto add = [](const Vec3& a, const Vec3& b, double k) { return Vec3{a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k}; };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    EvasiveVeerStep r;
    Vec3 dh = sub(p_t, p_own);
    const double dd = normalize3(dh);                                 // 0x4cda9f: D and Δ̂
    if (st.first) {                                                   // 0x4cdae2: rule +0x2c
        st.first = false;
        st.e = dh;                                                    // rule +0x30
        st.u = {-m_t[2], -m_t[5], -m_t[8]};                           // 0x4cdb49/0x47e0f0: −column 2 of the target rotation
    }
    const Vec3 e = st.e;
    const Vec3 u = perp_unit(e, st.u);                                // 0x4cdc23 (0x478ed0), back to rule +0x48
    st.u = u;
    const Vec3 w = cross3(e, u);                                      // 0x4cdc55
    const double len = d * theta;                                     // 0x4cdcaa
    const double c = std::cos(theta), s = std::sin(theta);
    const double p = -dot3(dh, u) * dd;                               // 0x4cdcde
    const double q = dist - dot3(dh, e) * dd;                         // 0x4cdd0e
    Vec3 ctr = add(add(p_t, e, -dist), u, d);                         // 0x4cdd28–0x4cdd77: centre of the turning circle
    Vec3 ch = sub(ctr, p_own);
    const double m = normalize3(ch);
    const Vec3 rend{e[0] * s - u[0] * c, e[1] * s - u[1] * c, e[2] * s - u[2] * c};   // [ebp-0x240]
    const Vec3 eout{e[0] * c + u[0] * s, e[1] * c + u[1] * s, e[2] * c + u[2] * s};   // exit direction
    const double h = (1.0 - c) * d;                                   // [0x5a73c8] = 1
    const bool past_end = dot3(sub(p_own, ctr), rend) >= d;
    auto arc_point = [&](double ang) {
        const double sn = std::sin(ang), cs = std::cos(ang);
        r.pos = {ctr[0] + d * (e[0] * sn - u[0] * cs), ctr[1] + d * (e[1] * sn - u[1] * cs), ctr[2] + d * (e[2] * sn - u[2] * cs)};
        r.dir = {e[0] * cs + u[0] * sn, e[1] * cs + u[1] * sn, e[2] * cs + u[2] * sn};
    };
    double x = 0.0;
    if (h <= p || st.straight || past_end) {                          // 0x4cef91: straight on
        st.straight = true;
        const double x0 = (p - h) / s;
        if (past_end) x = x0 + dt * vmax;                             // 0x4cf01b
        else profile_position_accel(x, x0, dt, v, vmax, acc);         // 0x4cf072
        r.pos = add(p_own, eout, x - x0);
        r.dir = eout;
    } else if ((p >= 0.0 && q <= 0.0) || d >= m) {                    // 0x4cea5d: arc directly
        const double phi0 = acos_clamped((d - p) / d);
        const double y0 = d * std::sin(phi0);
        profile_position_arc(x, d * phi0, dt, len, v, vmax, acc * 0.5, acc);   // 0x4ceae0, [0x5a7370] = 0,5
        double ea, eu;
        if (x < len) {
            const double psi = x / d;
            ea = d * std::sin(psi) - y0;
            eu = (1.0 - std::cos(psi)) * d - p;
            r.dir = {e[0] * std::cos(psi) + u[0] * std::sin(psi), e[1] * std::cos(psi) + u[1] * std::sin(psi),
                     e[2] * std::cos(psi) + u[2] * std::sin(psi)};
        } else {                                                      // 0x4ced48
            const double ex = x - len;
            ea = d * s + ex * c - y0;
            eu = ex * s + h - p;
            r.dir = eout;
        }
        r.pos = add(add(p_own, e, ea), u, eu);
    } else {                                                          // 0x4cdf6b: tangent, then arc
        const Vec3 rt = rotate_about({-ch[0], -ch[1], -ch[2]}, w, acos_clamped(d / m));
        Vec3 line = sub(add(ctr, rt, d), p_own);
        const double l = normalize3(line);
        const double b = (theta - acos_clamped(-dot3(rt, u))) * d;
        const double x0 = -(l + b);
        profile_position_accel(x, x0, dt, v, vmax, acc);              // 0x4ce3e3
        if (x < -b) { r.pos = add(p_own, line, x - x0); r.dir = line; }
        else if (x < 0.0) arc_point(x / d + theta);                   // 0x4ce557
        else { r.pos = add(add(ctr, rend, d), eout, x); r.dir = eout; }   // 0x4ce791
    }
    r.side = u;                                                       // B2
    r.status = dd > (cloak ? 6000.0 : 4000.0) ? 1 : 3;                // 0x4cf26c: [0x5a7438]/[0x5a7430]
    return r;
}

int cant_get_away_step(CantGetAwayState& st, const Vec3& p_own, const Vec3& fwd, const Vec3& p_t, double dt, double vmax, double speed) {
    Vec3 delta{p_t[0] - p_own[0], p_t[1] - p_own[1], p_t[2] - p_own[2]};   // 0x4b9fef
    st.dist[st.index] = normalize3(delta);                            // 0x478280
    st.dt[st.index] = dt;                                             // 0x4ba040
    if (++st.index >= 10) st.index = 0;
    if (vmax != speed) return 3;                                      // 0x4ba075
    double lo = st.dist[0], hi = st.dist[0], sum = 0.0;
    for (int i = 1; i < 10; ++i) {                                    // 0x4ba0ae
        if (st.dist[i] < lo) lo = st.dist[i];
        if (st.dist[i] > hi) hi = st.dist[i];
        sum += st.dt[i];
    }
    if (!(sum > 0.0)) return 3;
    if (!(vmax * 0.1 > (hi - lo) / sum)) return 3;                    // 0x4ba15c
    return dot3(fwd, delta) < -0.5 ? 2 : 3;                           // 0x4ba17d
}

int within_range_step(const Vec3& p_own, const Vec3& p_t, double r) {
    const Vec3 d{p_t[0] - p_own[0], p_t[1] - p_own[1], p_t[2] - p_own[2]};
    return r * r > d[0] * d[0] + d[1] * d[1] + d[2] * d[2] ? 1 : 3;   // fcompp, test ah,0x41
}

bool sideways_to(const Vec3& fwd, const Vec3& p_own, const Vec3& p_t) {
    Vec3 d{p_t[0] - p_own[0], p_t[1] - p_own[1], p_t[2] - p_own[2]};
    normalize3(d);
    return std::fabs(dot3(fwd, d)) < 0.3;   // 0x4709e7–0x470a0e: f1·y + f2·z + f0·x
}

double turn_profile_time(double theta, double w, double a1, double a2) {
    if (!(0 < w) || !(0 < a1) || !(0 < a2)) return 1e30;   // 0x47e5b3, [0x5a6738]
    const double s2 = w * w / a2 * 0.5, s1 = w * w / a1 * 0.5;
    if (s1 + s2 < theta) return (theta - s1 - s2) / w + w / a2 + w / a1;   // 0x47e54f
    return std::sqrt((a2 + a1) * theta * (a2 * a1) * 2.0) / (a2 * a1);     // 0x47e585, [0x5a66d8] = 2
}

double arc_firepower(const std::vector<ArcBank>& phasers, const std::vector<ArcBank>& tubes, int primary_damage, int secondary_damage,
                     int torpedo_stock, int mask) {
    auto facing = [mask](const ArcBank& b) { return mask == 4 ? b.fore : mask == 8 ? !b.fore : true; };   // 0x4f05b0/06b0, 0x4f0360/0460
    double p = 0, t = 0;
    for (const ArcBank& b : phasers)
        if (facing(b) && b.rest >= 0) p += std::max(0.0, double(10 - b.rest));   // 0x4c339b–0x4c33c5
    int counted = 0;
    for (const ArcBank& b : tubes) {
        if (!facing(b) || b.rest < 0) continue;
        t += std::max(0.0, double(10 - b.rest));
        if (torpedo_stock <= ++counted) break;   // 0x4c347d–0x4c3487
    }
    return double(primary_damage) * p * 0.1 + double(secondary_damage) * t * 0.1;   // 0x4c33d5, 0x4c3499
}

TractorFight1Step tractor_fight1_step(TractorFight1State& st, const Vec3& p_own, const Mat3& m_own, const Vec3& p_t, const Mat3& m_t,
                                      double dt, double vmax, double front, double rear, int damage_sum, double w_sum, double acc_sum) {
    const Vec3 f{m_own[2], m_own[5], m_own[8]};
    Vec3 d{p_own[0] - p_t[0], p_own[1] - p_t[1], p_own[2] - p_t[2]};   // 0x470cd0
    normalize3(d);
    bool fresh = false;
    if (st.counter >= st.limit) {   // 0x4c3b78
        st.counter = 0;
        fresh = true;
        const double e = double(damage_sum) * 0.25;
        if (!(e < front) && !(e < rear)) st.mode = 3;
        else st.mode = rear > front ? 2 : 1;
    } else {
        ++st.counter;
    }
    Vec3 want;
    if (st.mode == 1) want = {-d[0], -d[1], -d[2]};   // 0x47e0f0
    else if (st.mode == 2) want = d;
    else want = perp_unit({m_t[2], m_t[5], m_t[8]}, d);   // 0x479110
    const double theta = acos_clamped(dot3(f, want));
    if (fresh) {
        // 0x596b58 ftol: outside the int range (e.g. 1e30 without rotation values) the FPU returns 0x80000000; then every step is re-evaluated
        const double tt = std::max(2.0, turn_profile_time(theta, w_sum * 0.35, acc_sum, acc_sum));
        st.limit = (tt < 2147483648.0 ? int(tt) : INT32_MIN) + 10;
    }
    TractorFight1Step out;
    out.dir = std::cos(theta) > 0.0 ? rotate_toward(f, want, theta) : want;   // 0x4c3eac: F·0 < cos θ
    out.pos = {p_own[0] + out.dir[0] * (dt * vmax), p_own[1] + out.dir[1] * (dt * vmax), p_own[2] + out.dir[2] * (dt * vmax)};
    return out;
}

double evasive_dive_wait(bool has_cloak, uint32_t cloak_flags, float alpha, float min_recloak, float time_uncloaked, double dt) {
    int n = 0;                                                            // 0x471e30
    if (has_cloak && !(cloak_flags & 0x10)) n = std::max(0, int((0.95 - double(alpha)) * 80.0));   // 0x5a64f0, 0x5a64f8, _ftol
    double w = double(n) * dt;
    if ((cloak_flags & 6) && double(min_recloak) > double(time_uncloaked)) w += double(min_recloak) - double(time_uncloaked);   // 0x471eb6
    return w;
}

EvasiveDiveStep evasive_dive_step(const Vec3& p_own, const Vec3& p_t, const Vec3& v_t, double r, double u, double dt, double vmax,
                                  double acc, double wait, bool first) {
    EvasiveDiveStep out;
    Vec3 delta{p_t[0] - p_own[0], p_t[1] - p_own[1], p_t[2] - p_own[2]};
    const double d = std::sqrt(delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2]);
    if (d > 0) for (auto& c : delta) c /= d;   // 0x478280 normalises in doing so
    bool done = first && r + 1000.0 > d;
    if (wait > 0 && r < d) {
        double g = v_t[0] * delta[0] + v_t[1] * delta[1] + v_t[2] * delta[2] + (d - r) / (wait + 0.4);
        if (g <= 0) { done = true; g = 0; }
        if (g < vmax) vmax = g;
    }
    const double x0 = r - d;
    double x = 0;
    profile_position(x, x0, dt, u, vmax, acc);
    const double s = x - x0;
    for (int i = 0; i < 3; ++i) out.pos[size_t(i)] = p_own[size_t(i)] + delta[size_t(i)] * s;
    out.dir = delta;
    out.status = (x < 0 && r <= d && !done) ? 3 : 1;
    return out;
}

int find_enemy_target(const Vec3& own_pos, const Mat3& own_rot, const std::vector<Vec3>& cands, double r_far, double r_near, Ran2& rng) {
    const auto f32 = [](const Vec3& v) { return Vec3{double(float(v[0])), double(float(v[1])), double(float(v[2]))}; };
    const Vec3 me = f32(own_pos);
    const Vec3 fwd{double(float(own_rot[2])), double(float(own_rot[5])), double(float(own_rot[8]))};
    const Vec3* near = nullptr;
    for (const Vec3& c0 : cands) {
        const Vec3 c = f32(c0);
        if (std::fabs(me[0] - c[0]) < r_near && std::fabs(me[1] - c[1]) < r_near && std::fabs(me[2] - c[2]) < r_near) { near = &c0; break; }
    }
    if (!near) return -1;
    const Vec3 c1 = f32(*near);
    int best = -1;
    double best_score = 0;
    for (size_t k = 0; k < cands.size(); ++k) {
        Vec3 d{c1[0] - me[0], c1[1] - me[1], c1[2] - me[2]};   // 0x4fdf28: always the position from pass 1
        if (!(std::fabs(d[0]) < r_far || std::fabs(d[1]) < r_far || std::fabs(d[2]) < r_far)) continue;
        double len = (d[1] * d[1] + d[2] * d[2]) + d[0] * d[0];   // 0x478280: length 0 → d stays, result 0 ([0x5a66e0])
        if (len != 0.0) {
            len = std::sqrt(len);
            for (double& x : d) x /= len;
        }
        double score = ((d[1] * fwd[1] + d[2] * fwd[2]) + d[0] * fwd[0] + 4.0) * (r_near / len);   // [0x5a7ac0] = 4
        score *= rng.next(0) + 5.0;                                                                  // [0x5a7ac8] = 5
        if (best < 0 || best_score < score) { best = int(k); best_score = score; }
    }
    return best;
}

Vec3 turn_step(const Vec3& fwd, const Vec3& want, double dt, double wmax, double wacc) {
    const double ang = acos_clamped(dot3(want, fwd));
    double x = 0.0;
    profile_position(x, -ang, dt, 0.0, wmax, wacc);
    return rotate_toward(fwd, want, x + ang);
}

void spin_at_step(FlightState& s, const data::ShipDef& d, const Vec3& p_t, double dt) {
    Vec3 dh{p_t[0] - s.pos[0], p_t[1] - s.pos[1], p_t[2] - s.pos[2]};   // 0x4ecc0a
    normalize3(dh);                                                         // 0x4ecc38
    const double w_y = 3.141592653589793 * 0.16666666666666666;             // 0x4ecc3f
    s.target_vel = {0.0f, 0.0f, 0.0f};                                      // 0x4ecc54
    const double ax = double(float(d.max_angular_acceleration[0] * kShpAccScale));   // +0x2e8
    const double ay = double(float(d.max_angular_acceleration[1] * kShpAccScale));   // +0x2ec
    const double w = ay > ax ? ax : ay;                                     // 0x4ecc7e: the smaller of the two
    auto col = [&](size_t c) { return Vec3{s.rot[c], s.rot[3 + c], s.rot[6 + c]}; };   // 0x470be0
    const Vec3 a = col(0), c = col(2);
    const double da = dot3(dh, a), dc = dot3(dh, c);
    Vec3 p{a[0] * da + c[0] * dc, a[1] * da + c[1] * dc, a[2] * da + c[2] * dc};   // 0x4ecf61–0x4ecfd4
    normalize3(p);                                                          // 0x4ed013
    const Vec3 f = turn_step(dh, p, dt, w, w);                              // 0x4ed04b
    double th = acos_clamped(dot3(dh, f));                                  // 0x4ed07a
    if (th > 0.01) {                                                        // 0x4ed07f
        th /= dt;
        Vec3 axis = cross3(p, dh);                                          // 0x4ed0c3
        normalize3(axis);
        s.target_ang[0] = float(dot3(axis, a) * th);                        // 0x4ed15c
        s.target_ang[2] = float(dot3(axis, c) * th);                        // 0x4ed180
    } else {
        s.target_ang[0] = 0.0f;
        s.target_ang[2] = 0.0f;
    }
    s.target_ang[1] = float(w_y);                                           // 0x4ed1b9
}

namespace {
Vec3 sub3(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }   // 0x470cd0
Vec3 scale3(const Vec3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }               // 0x4736f0
// 0x47ab90: asin with limits
double asin_clamped(double x) {
    if (x > 1.0) return 1.5707963267948966;
    if (x < -1.0) return -1.5707963267948966;
    return std::asin(x);
}
} // namespace

SphereSweep sphere_sweep(const Vec3& p_a, const Vec3& v_a, double r_a, const Vec3& p_b, const Vec3& v_b, double r_b) {
    SphereSweep c;
    Vec3 w = sub3(v_a, v_b);
    const double wl = normalize3(w);
    const Vec3 d = sub3(p_b, p_a);
    Vec3 dh = d;
    const double dl = normalize3(dh);
    const double r = r_a + r_b;
    if (dl <= r) { c.hit = true; c.set = true; return c; }
    if (wl == 0.0) return c;
    c.set = true;
    const double k = dot3(dh, w);
    if (k <= 0.0) { c.gap = dl - r; return c; }
    if (acos_clamped(k) <= asin_clamped(r / dl)) {
        c.hit = true;
        c.time = (dl * k - std::sqrt(r * r - dl * dl * (1.0 - k * k))) / wl;
        return c;
    }
    c.gap = dot3(d, perp_unit(w, dh)) - r;
    c.time = dot3(d, w) / wl;
    return c;
}

Vec3 evade_direction(const Vec3& p_a, const Vec3& v_a, double r_a, const Vec3& p_b, const Vec3& v_b, double r_b, double dt, double wmax,
                     double wacc, const Vec3& fwd, const Vec3& dhat, bool* unset) {
    const double g = ramp_y(1.0, 0.0, 10.0, 1.0, std::sqrt(dot3(v_a, v_a)));   // 0x4ec4e7
    if (!(0.0 < g)) return dhat;
    const SphereSweep ca = sphere_sweep(p_a, v_a, r_a, p_b, v_b, r_b);   // 0x4ec592, return value unused
    if (!ca.set) {
        if (unset) *unset = true;
        return dhat;
    }
    const double r = r_b + r_a;
    const double h1 = ramp_y(r, 1.0, 2.5 * r, 0.0, ca.gap);   // 0x5a75a8 = 2,5
    if (h1 <= 0.0) return dhat;
    const double h2 = ramp_y(1.5, 1.0, 2.25, 0.0, ca.time);   // 0x4ec60a
    if (h2 <= 0.0) return dhat;
    const double w = h2 * h1 * g;                              // 0x4ec710–0x4ec71e
    Vec3 vb = v_b;
    normalize3(vb);                                            // 0x4ec779
    Vec3 dd = sub3(p_b, p_a);
    normalize3(dd);                                            // 0x4ec7bb
    const Vec3 n = perp_unit(vb, dd);                          // 0x479110
    const Vec3 f = turn_step(fwd, scale3(n, -1.0), dt, wmax, wacc);   // 0x4ec833–0x4ec898
    return slerp_toward(dhat, f, w);                           // 0x4ec8c6
}

StopAndFaceStep stop_and_face_step(const Vec3& p_e, const Vec3& v_e, double r_e, const Vec3& p_t, const Vec3& v_t, double r_t, const Vec3& fwd,
                                   double d, double dt, double vmax, double acc, double wmax, double wacc) {
    StopAndFaceStep st;
    Vec3 dh = sub3(p_t, p_e);
    const double dl = normalize3(dh);                          // 0x4eaaed (normalised along with it)
    st.dir = evade_direction(p_e, v_e, r_e, p_t, v_t, r_t, dt, wmax, wacc, fwd, dh, &st.unset);   // 0x4eab4e
    st.pos = p_e;
    if (d > dl) {                                              // 0x4eab59
        const double x0 = -(d - dl);
        double x = 0.0;
        profile_position(x, x0, dt, 0.0, vmax, acc);           // 0x4eaba8
        st.pos = sub3(p_e, scale3(st.dir, x - x0));            // 0x4eabca, 0x4eabe0
    }
    return st;
}

void min_lead(const Vec3& p_e, Vec3& soll, const Vec3& dir, double dt, double w) {
    const double p = dot3(sub3(soll, p_e), dir);                // 0x4eca05–0x4eca33
    const double lead = w * dt;                                 // 0x4eca3b
    if (!(lead > p)) return;                                    // 0x4eca4c
    const Vec3 add = scale3(dir, lead - p);                     // 0x4eca63
    for (int k = 0; k < 3; ++k) soll[size_t(k)] += add[size_t(k)];
}

StickToTargetStep stick_to_target_step(const Vec3& p_e, const Vec3& v_e, double r_e, const Vec3& p_t, const Vec3& v_t, double r_t,
                                       const Vec3& fwd, double r, double dt, double vmax, double acc, double wmax, double wacc,
                                       int difficulty) {
    StickToTargetStep st;
    Vec3 dh = sub3(p_t, p_e);
    const double dl = normalize3(dh);                                   // 0x4d3656, 0x4d3683
    st.dir = evade_direction(p_e, v_e, r_e, p_t, v_t, r_t, dt, wmax, wacc, fwd, dh, &st.unset);   // 0x4d36e4
    const double vm = vmax - dot3(v_t, st.dir);                         // 0x4d37ce–0x4d37ee
    const double vmx = 10.0 < vm ? vm : 10.0;                           // 0x5a7480 = 10 (0x4d37f0–0x4d3801)
    Vec3 base = p_e;                                                    // 0x4d381f, 0x4d3838: P_e + V_t·dt
    for (int k = 0; k < 3; ++k) base[size_t(k)] += v_t[size_t(k)] * dt;
    double x = 0.0, s = 0.0;
    if (r > dl) {                                                       // 0x4d38cf: too close
        const double x0 = dl - r;                                       // 0x4d38d5
        profile_position(x, x0, dt, 0.0, vmx, acc);                     // 0x4d3910
        s = x0 - x;                                                     // 0x4d3915
    } else {
        const double x0 = r - dl;                                       // 0x4d39df
        profile_position(x, x0, dt, 0.0, vmx, acc);                     // 0x4d3a18
        s = x - x0;                                                     // 0x4d3a1d
    }
    st.pos = base;
    const Vec3 add = scale3(st.dir, s);                                 // 0x4d3935/0x4d3a3d, 0x4d394e/0x4d3a56
    for (int k = 0; k < 3; ++k) st.pos[size_t(k)] += add[size_t(k)];
    const double vt = std::sqrt(dot3(v_t, v_t));                        // 0x4d3ac4–0x4d3adc
    min_lead(p_e, st.pos, st.dir, dt, ramp_y(100.0, 0.8, 300.0, 0.3, vt) * vt);   // 0x4d3b0b, 0x4d3b32
    st.done = difficulty < 1 && r * 0.65 > dl;                          // 0x4d3b83–0x4d3ba5, 0x5a7478 = 0,65
    return st;
}

namespace {
constexpr double kPi = 3.141592653589793;   // 0x5a7358
}

TurnAwayStep turn_away_step(const Vec3& p_e, const Mat3& m_e, const Vec3& v_e_local, const Vec3& w_e, const Vec3& p_t, const Vec3& v_t,
                            double dt, const Vec3& ang_acc, const Vec3& lin_acc) {
    const Mat3 m1 = mat_mul(m_e, rotation_from_vector(scale3(w_e, dt)));   // 0x4d41fe–0x4d4287: M1 = M_e · R(ω·dt)
    Vec3 dh = sub3(p_t, p_e);                                               // 0x4d4315: towards the target
    normalize3(dh);                                                         // 0x4d4343
    const Vec3 w = perp_unit(dh, col3(m1, 2));                             // 0x4d43f0
    const Vec3 a = cross3(dh, w);                                           // 0x4d440b: rotation axis
    const double tmax = (ang_acc[0] + ang_acc[1]) * dt * dt * 0.5;          // 0x4d4482–0x4d44b7 (+0x2e8 + +0x2ec, 0x5a7370)
    const double step = tmax * 0.125;                                       // 0x5a74e0
    const double upper = step * 0.1 + tmax;                                 // 0x4d456f, 0x5a73f0
    Vec3 v = v_e_local;
    double best = -tmax;                                                    // 0x4d4552
    if (!(upper < best))                                                    // 0x4d458f
        for (double t = best;;) {                                           // 0x4d4595: largest angle at which w·(M(θ)·v) ≥ 0
            const Mat3 m = mat_mul(rotation_from_vector(scale3(a, t)), m1);  // 0x4d464a, 0x4d465b
            if (dot3(w, mat_vec(m, v)) < 0.0) break;                        // 0x4d4760–0x4d4795
            best = t;
            t += step;                                                      // 0x4d47a9
            if (t > upper || step <= 0.0) break;                            // 0x4d47c6; port: step 0 would run forever in the original
        }
    const Mat3 ms = mat_mul(rotation_from_vector(scale3(a, best)), m1);     // 0x4d4872, 0x4d4880
    const Vec3 c0 = col3(ms, 0), c1 = col3(ms, 1);
    v[0] = dot3(w, c0) > 0.0 ? v[0] + lin_acc[0] * dt : v[0] - lin_acc[0] * dt;   // 0x4d4b94–0x4d4c27 (+0x2f8)
    v[1] = dot3(w, c1) > 0.0 ? v[1] + lin_acc[1] * dt : v[1] - lin_acc[1] * dt;   // 0x4d4c2d–0x4d4c76 (+0x2fc)
    const double c = lin_acc[2] * dt;                                       // 0x4d4c79 (+0x300)
    double lo = c * -0.5 + v[2];                                            // 0x5a73b8 = −0,5
    const double hi = c + v[2];
    const double dz = (hi - lo) * (1.0 / 11.0);                             // 0x5a74e8 = 1/11
    Vec3 vw;
    if (dz <= 0.0 || hi <= lo) vw = mat_vec(ms, v);                         // 0x4d4cb9/0x4d4ccd → 0x4d4e58
    else {
        lo += dz * -0.5;                                                    // 0x4d4cdf
        for (double z = hi;;) {                                             // 0x4d4d05: speed z from above until it no longer approaches the target
            v[2] = z;
            vw = mat_vec(ms, v);                                            // 0x4d4d2a
            if (!(dot3(sub3(vw, v_t), dh) > 0.0)) break;                    // 0x4d4dbf–0x4d4e0f
            z -= dz;                                                        // 0x4d4e15
            if (z < lo) break;                                              // 0x4d4e2c
        }
    }
    TurnAwayStep st;
    st.dir = col3(ms, 2);                                                   // 0x4d4ee7
    st.pos = p_e;
    for (int k = 0; k < 3; ++k) st.pos[size_t(k)] += vw[size_t(k)] * dt;  // 0x4d4f5f, 0x4d4f75
    return st;
}

EvasiveEscapeStep evasive_escape_step(EvasiveEscapeState& s, int a, int b, double c, const Vec3& p_e, const Mat3& m_e, const Vec3& v_e_local,
                                      const Vec3& w_e, const Vec3& p_t, const Mat3& m_t, const Vec3& v_t, double dt, double vmax,
                                      const Vec3& ang_acc, const Vec3& lin_acc, Ran2& rng) {
    Vec3 dh = sub3(p_e, p_t);                                               // away from the target
    const double dist = normalize3(dh);                                     // 0x4d5647
    const int old = s.count;
    s.count = old + 1;
    if (!(s.interval > old)) {                                              // new escape vector
        s.interval = int(rng.next(0) * double(b - a)) + a;                  // 0x4d578b, ftol 0x596b58
        s.count = 0;
        const Vec3 f_t = col3(m_t, 2);
        const Vec3 e{-f_t[0], -f_t[1], -f_t[2]};
        const Vec3 w1 = perp_unit(dh, e);                                   // 0x4d5850
        const Vec3 w2 = cross3(dh, w1);                                     // 0x4d5862
        const double k = std::tan(kPi * 0.25);                              // 0x4d58ed fptan (0x5a7358 · 0x5a73a8)
        const double ka = rng.next(0) * k;                                  // 0x4d5902
        const double kb = (rng.next(0) * 2.0 - 1.0) * k;                    // 0x4d5912
        const Vec3 p1 = scale3(w1, ka), p2 = scale3(w2, kb);
        for (int i = 0; i < 3; ++i) s.esc[size_t(i)] = p1[size_t(i)] + p2[size_t(i)];   // 0x4d5975 → rule+0x2c
    }
    EvasiveEscapeStep st;
    if (dot3(col3(m_e, 2), dh) > std::cos(kPi * 0.6)) {                     // 0x4d5a0f–0x4d5a49 (0x5a74f0)
        const double l = std::sqrt(dot3(s.esc, s.esc));
        const Vec3 u = scale3(perp_unit(dh, s.esc), l);                     // 0x4d5a59–0x4d5aa9
        st.dir = {dh[0] + u[0], dh[1] + u[1], dh[2] + u[2]};                // 0x4d5aac
        normalize3(st.dir);                                                 // 0x4d5b1d
        st.pos = p_e;
        const Vec3 add = scale3(st.dir, vmax * dt);
        for (int k = 0; k < 3; ++k) st.pos[size_t(k)] += add[size_t(k)];
    } else {
        const TurnAwayStep t = turn_away_step(p_e, m_e, v_e_local, w_e, p_t, v_t, dt, ang_acc, lin_acc);   // 0x4d5ca7
        st.pos = t.pos; st.dir = t.dir;
    }
    st.status = dist > c ? 1 : 3;
    return st;
}

// RDiveToSide, step 0x4d6130 (rule 0x4d6f00, side vector rule+0x2c, initially 0)
DiveToSideStep dive_to_side_step(Vec3& side, double r, const Vec3& p_e, const Vec3& p_t, const Mat3& m_t, double dt, double vmax) {
    Vec3 dh = sub3(p_t, p_e);                                              // 0x4d63a5
    const double dist = normalize3(dh);                                    // 0x4d63d2
    Vec3 b;
    if (side[0] == 0.0 && side[1] == 0.0 && side[2] == 0.0) {              // 0x4d654c–0x4d657f (sign bit masked)
        const Vec3 u = perp_unit(dh, col3(m_t, 2));                        // 0x4d659a (0x479110)
        b = {-u[0], -u[1], -u[2]};                                         // 0x4d65ae (0x47e0f0)
    } else {
        b = perp_unit(dh, side);                                           // 0x4d6651
    }
    side = b;                                                              // 0x4d66d3 → rule+0x2c
    const Vec3 c = cross3(dh, b);                                          // 0x4d66e8
    const double step = vmax * dt;                                         // 0x4d67e6 (0x4c31b0 · kDt)
    DiveToSideStep st;
    double rest = 0.0;
    if (!(dist > r)) {                                                     // 0x4d67fa: test ah,0x41
        st.dir = b;
    } else {
        const Vec3 e = rotate_about(b, c, asin_clamped(r / dist));         // 0x4d6890–0x4d68dd (0x47ab90, 0x47a1e0)
        const Vec3 er = scale3(e, r);                                      // 0x4d6971
        const Vec3 aim{p_t[0] + er[0], p_t[1] + er[1], p_t[2] + er[2]};    // 0x4d6992
        st.dir = sub3(aim, p_e);                                           // 0x4d6a33
        rest = normalize3(st.dir);                                         // 0x4d6aaa
    }
    const Vec3 add = scale3(st.dir, step);                                 // 0x4d6ac8
    st.pos = {p_e[0] + add[0], p_e[1] + add[1], p_e[2] + add[2]};          // 0x4d6ae4
    st.status = rest < step ? 1 : 3;                                       // 0x4d6bbf: test ah,0x1
    return st;
}

DiveToHitStep dive_to_hit_step(DiveToHitState& st, uint32_t now, Ran2& rng, const Vec3& p_e, const Mat3& m_e, const Vec3& impulse,
                               const Vec3& p_t, float r_e, float r_t, double dt, double vmax) {
    Vec3 dh = sub3(p_t, p_e);                                              // 0x4ed975
    const double dist = normalize3(dh);                                    // 0x4ed9a2
    const auto turn_away = [&] {                                           // 0x4ede40
        st.t0 = now;
        const double k = (rng.next(0) * 3.0 + 2.5) * 1000.0;               // [0x5a7968] = 3, [0x5a7970] = 2,5, [0x5a7948] = 1000
        st.phase = 1;
        st.until = st.t0 + uint32_t(int(k));                               // ftol 0x596b58
    };
    DiveToHitStep out;
    if (st.phase == 0) {                                                   // 0x4ed9b5
        if (dist < 1000.0) {                                               // 0x4eda13
            const Vec3 f = col3(m_e, 2);
            const bool bumped = impulse[0] != 0.0 || impulse[1] != 0.0 || impulse[2] != 0.0;   // 0x4eda51–0x4eda7c (sign bit masked)
            if (dot3(f, dh) < 0.0 || bumped) turn_away();                  // 0x4eda44
        }
        if (dist < 100.0) turn_away();                                     // 0x4eda8b: quirk, rolls the end anew
        out.dir = dh;
    } else {
        const double r = (double(r_t) + double(r_e) + 3000.0) + rng.next(0) * 2000.0;   // 0x4edb22–0x4edb45 ([0x5a7958], [0x5a7960])
        if (r < dist || st.until < now) st.phase = 0;                      // 0x4edb47, 0x4edb57 (unsigned)
        out.dir = {-dh[0], -dh[1], -dh[2]};                                // 0x4edb73
    }
    const Vec3 add = scale3(out.dir, dt * vmax);                           // 0x4edbf8
    out.pos = {p_e[0] + add[0], p_e[1] + add[1], p_e[2] + add[2]};         // 0x4edc11
    return out;
}

namespace {
Vec3 add3(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }   // 0x4735d0
constexpr double kHalfPi = 3.141592653589793 * 0.5;   // [0x603240] = [0x5a6e20] · [0x5a6e28] (0x4a9b10)
} // namespace

OrbitStep orbit_step(const Vec3& p_e, const Vec3& w, const Vec3& p_t, double d, double arc_v, double dt, double vmax, double acc) {
    Vec3 h = sub3(p_e, p_t);                                               // 0x4b25d0
    const double dist = normalize3(h);                                     // 0x4b25fd
    if (dist == 0.0) h = {0, 0, 1};                                        // 0x4b2602: [0x5a6e40] = 0
    const Vec3 u = perp_unit(h, w);                                        // 0x4b267b (0x478ed0)
    const Vec3 c = cross3(h, u);                                           // 0x4b2693
    OrbitStep st;
    if (!(dist < d) && !std::isnan(dist - d)) {                          // 0x4b26be: test ah,0x1
        const Vec3 k = rotate_toward(h, u, acos_clamped(d / dist));        // 0x4b26de, 0x4b270b
        const Vec3 g = add3(p_t, scale3(k, d));                            // 0x4b274c, 0x4b275b
        Vec3 dl = sub3(g, p_e);                                            // 0x4b279b
        const double len = normalize3(dl);                                 // 0x4b27c9
        double s = 0.0;
        profile_position(s, -len, dt, arc_v, vmax, acc);                   // 0x4b2801
        if (!(0.0 < s) && !std::isnan(s)) {                                // 0x4b2806: fldz/fcomp, test ah,0x1
            st.pos = add3(p_e, scale3(dl, s - -len));                      // 0x4b2839, 0x4b2848
            st.dir = dl;                                                   // 0x4b2875
        } else {
            const Vec3 e = rotate_about(k, c, s / d);                      // 0x4b2999
            st.pos = add3(p_t, scale3(e, d));                              // 0x4b2a0c, 0x4b2a24
            st.dir = rotate_about(e, c, kHalfPi);                          // 0x4b2ace
        }
        return st;
    }
    const double a = acos_clamped(dist / d);                               // 0x4b2cf9
    const Vec3 m = rotate_about(h, c, a);                                  // 0x4b2d41
    const double step = dt * arc_v;                                        // 0x4b2da9
    const double half = d * 0.5;                                           // 0x4b2db5: [0x5a6e28]
    const Vec3 q0 = add3(p_t, scale3(m, half));                            // 0x4b2dd7, 0x4b2df0
    Vec3 q = sub3(p_e, q0);                                                // 0x4b2e8e
    normalize3(q);                                                         // 0x4b2f0e
    const double arc = a * half * 2.0;                                     // 0x4b2f15–0x4b2f1e: [0x5a6e30]
    if (!(arc < step) && !std::isnan(arc - step)) {                        // 0x4b2f24: test ah,0x1
        const Vec3 n = rotate_about(q, c, step / half);                    // 0x4b2f71
        st.pos = add3(q0, scale3(n, half));                                // 0x4b2ff9, 0x4b3011
        st.dir = rotate_about(n, c, kHalfPi);                              // 0x4b30c1
    } else {
        const Vec3 e = rotate_about(m, c, (step - arc) / d);               // 0x4b31cf–0x4b320b
        st.pos = add3(p_t, scale3(e, d));                                  // 0x4b327e, 0x4b3296
        st.dir = rotate_about(e, c, kHalfPi);                              // 0x4b3340
    }
    return st;
}

OrbitStep fly_to_orbit_step(Vec3& axis, const Vec3& p_e, const Vec3& p_t, double d, double arc_v, double dt, double vmax, double acc) {
    const OrbitStep st = orbit_step(p_e, axis, p_t, d, arc_v, dt, vmax, acc);   // 0x4b38f9
    axis = st.dir;                                                            // output 2 = desired direction (0x4b3949)
    return st;
}

OrbitStep flee_enemies_step(const Vec3& p_e, const Vec3& fwd, const std::vector<Vec3>& enemies, double dt, double vmax) {
    Vec3 sum{0, 0, 0};
    bool found = false;
    double l_min = 0;
    for (const Vec3& q : enemies) {
        Vec3 d = sub3(p_e, q);
        const double l = normalize3(d);
        if (!(l > 0.0)) continue;   // 0x4d72bf: fcom 0,0, ah & 0x41
        for (size_t k = 0; k < 3; ++k) sum[k] = d[k] / l + sum[k];   // 0x473770, 0x4d7302–0x4d7335
        if (!found || l < l_min) { found = true; l_min = l; }      // 0x4d7346–0x4d7370
    }
    OrbitStep st;
    if (!found) { st.pos = p_e; st.dir = fwd; return st; }   // 0x4d753c
    normalize3(sum);
    const double f = l_min < 25000.0 ? 1.0 : l_min < 30000.0 ? (30000.0 - l_min) * 0.0002 : 0.0;
    st.dir = sum;
    st.pos = add3(p_e, scale3(sum, dt * f * vmax));   // 0x4d7464–0x4d74a0
    return st;
}

OrbitStep flee_object_step(const Vec3& p_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o, double r_o, double d, double dt, double vmax,
                           double acc) {
    const Vec3 q = add3(p_o, scale3(mat_vec(m_o, v_o), dt));   // 0x4b11cf–0x4b1251
    Vec3 dir = sub3(p_e, q);                                   // 0x4b130e
    const double l = normalize3(dir);                          // 0x4b1336
    if (l == 0.0) dir = {1, 0, 0};                             // 0x4b133b
    const double r = r_o + d;                                  // 0x4b1262
    OrbitStep st;
    st.dir = dir;
    st.pos = p_e;                                              // 0x4b14fb
    if (r > l) {                                               // 0x4b13e0: ah & 0x41 = 0
        double x = 0;
        profile_position(x, -r, dt, 0.0, vmax, acc);           // 0x4b1435
        st.pos = add3(p_e, scale3(dir, x + r));                // 0x4b143a–0x4b146b
    }
    return st;
}

ObjectStep dive_at_object_step(const Vec3& p_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o, double dist, double v, double dt,
                               double vmax, double acc) {
    const Vec3 sv = mat_vec(m_o, v_o);                         // M_o · v_o (object velocity in world axes)
    Vec3 dh = sub3(p_o, p_e);                                  // 0x470cd0
    const double l = normalize3(dh);                           // 0x478280
    double x = 0;
    if (v >= vmax) x = dt * vmax;                              // list A[3] ≥ vmax
    else {
        const double x0 = dist - l;
        double out = 0;
        profile_position(out, x0, dt, v, vmax, acc);           // 0x47b610
        x = out - x0;
    }
    ObjectStep r;
    r.pos = add3(add3(p_e, scale3(dh, x)), scale3(sv, dt));
    r.dir = dh;
    r.status = l <= dist ? 1 : 3;
    return r;
}

ObjectStep veer_away_from_object_step(VeerObjectState& st, const Vec3& p_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o, double r_o,
                                      double d, double theta, double v, double dist, double dt, double vmax, double acc) {
    auto add = [](const Vec3& a, const Vec3& b, double k) { return Vec3{a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k}; };
    const Vec3 sv = mat_vec(m_o, v_o);
    Vec3 dh = sub3(p_o, p_e);
    const double dd = normalize3(dh);                          // L, Δ̂
    if (st.first) {                                            // +0x2c
        st.first = false;
        st.e = dh;                                             // +0x30
        st.u = {-m_o[2], -m_o[5], -m_o[8]};                    // −column 2 of M_o (0x47e0f0)
    }
    const Vec3 e = st.e;
    const Vec3 u = perp_unit(e, st.u);                         // 0x478ed0, back to +0x48; no cross product as for the ship
    st.u = u;
    const double len = theta * d;
    const double c = std::cos(theta), s = std::sin(theta);
    const double q = dot3(dh, e) * dd - dist;                  // sign reversed compared with 0x4cdd0e (ship)
    const double p = -dot3(dh, u) * dd;
    const Vec3 ctr = add(add(p_o, e, -dist), u, d);            // centre of the turning circle
    Vec3 ch = sub3(p_e, ctr);
    const double m = normalize3(ch);
    const Vec3 rend{e[0] * s - u[0] * c, e[1] * s - u[1] * c, e[2] * s - u[2] * c};
    const Vec3 eout{e[0] * c + u[0] * s, e[1] * c + u[1] * s, e[2] * c + u[2] * s};
    const double h = (1.0 - c) * d;
    const bool past_end = dot3(sub3(p_e, ctr), rend) >= d;
    ObjectStep r;
    double x = 0.0;
    if (h <= p || past_end) {                                  // straight ahead: without flag +0x9c, without the special case x0 + dt·vmax
        const double x0 = (p - h) / s;
        profile_position_accel(x, x0, dt, v, vmax, acc);       // 0x47b790
        r.pos = add(p_e, eout, x - x0);
        r.dir = eout;
    } else if ((p >= 0.0 && q <= 0.0) || m <= d) {             // arc directly
        const double phi0 = acos_clamped((d - p) / d);
        const double y0 = d * std::sin(phi0);
        profile_position_arc(x, d * phi0, dt, len, v, vmax, acc * 0.5, acc);   // 0x47b930
        double ea, eu;
        if (x < len) {
            const double psi = x / d;
            ea = d * std::sin(psi) - y0;
            eu = (1.0 - std::cos(psi)) * d - p;
            r.dir = {e[0] * std::cos(psi) + u[0] * std::sin(psi), e[1] * std::cos(psi) + u[1] * std::sin(psi),
                     e[2] * std::cos(psi) + u[2] * std::sin(psi)};
        } else {
            const double ex = x - len;
            ea = c * ex + s * d - y0;
            eu = ex * s + h - p;
            r.dir = eout;
        }
        r.pos = add(add(p_e, e, ea), u, eu);
    } else {                                                   // tangent, then arc
        const double ang = acos_clamped(dot3(e, ch)) + acos_clamped(d / m) - std::numbers::pi * 0.5;   // [0x6031e8] = π · 0,5
        // quirk of the original: tangent point without the factor d (unit circle around ctr), taken over
        const Vec3 tp = add(add(ctr, e, std::sin(ang)), u, -std::cos(ang));
        Vec3 line = sub3(tp, p_e);
        const double l = normalize3(line);
        const double b = (theta - ang) * d;
        const double x0 = -(l + b);
        profile_position_accel(x, x0, dt, v, vmax, acc);       // 0x47b790
        if (x < -b) { r.pos = add(p_e, line, x - x0); r.dir = line; }
        else if (x < 0.0) {
            const double psi = x / d + theta, sn = std::sin(psi), cs = std::cos(psi);
            r.pos = {ctr[0] + d * (e[0] * sn - u[0] * cs), ctr[1] + d * (e[1] * sn - u[1] * cs), ctr[2] + d * (e[2] * sn - u[2] * cs)};
            r.dir = {e[0] * cs + u[0] * sn, e[1] * cs + u[1] * sn, e[2] * cs + u[2] * sn};
        } else { r.pos = add(add(ctr, rend, d), eout, x); r.dir = eout; }
    }
    r.pos = add(r.pos, sv, dt);                                // object speed one tick
    r.side = u;                                                // B[2]
    const double lim = std::max(double(2.5f * float(r_o) + 5000.0f), r_o * 3.75);   // [0x5a6830], [0x5a6834], [0x5a6838]
    r.status = lim < dd ? 1 : 3;
    return r;
}

OrbitStep buzz_around_ship_step(BuzzAroundState& st, bool fresh, uint32_t now, Ran2& rng, const Vec3& p_e, const Vec3& p_t, double d,
                                double arc_v, double dt, double vmax, double acc) {
    Vec3 rel = sub3(p_e, p_t);                                             // 0x4b4678
    normalize3(rel);                                                       // 0x4b46a6
    if (fresh) {                                                           // 0x4b46b0: Status 4
        const Vec3 w = any_perp_unit(rel);                                 // 0x4b46cc (0x479070 → 0x478d10)
        st.dir_new = w;                                                    // 0x4b475a → +0x2c
        st.dir_old = w;                                                    // 0x4b478e → +0x44
        st.t_prev = st.t_next = 0;                                         // 0x4b479f
    }
    const uint32_t t_prev = st.t_prev;                                     // 0x4b47b0
    uint32_t t_next = st.t_next;
    if (!(t_next > now)) {                                                 // 0x4b47ca: ja (unsigned)
        t_next = now + uint32_t(int(rng.next(0) * 2.0 + 1000.0));          // 0x4b47d5–0x4b47f1: [0x5a6e30], [0x5a6e88], ftol
        st.t_prev = now;                                                   // 0x4b47ff
        st.t_next = t_next;                                                // 0x4b4814
        st.dir_old = st.dir_new;                                           // 0x4b4819, 0x4b48a4
        Vec3 v = st.dir_new;
        for (auto& x : v) x = (0.5 - rng.next(0)) + x;                     // 0x4b48b4–0x4b48e8: fsubr [0x5a6e28], x, y, z
        if (v[0] == 0.0 && v[1] == 0.0 && v[2] == 0.0) v = {1, 0, 0};      // 0x4b48eb–0x4b493b (sign bit masked)
        normalize3(v);                                                     // 0x4b494b
        st.dir_new = v;                                                    // 0x4b4972
    }
    double t = 1.0;                                                        // 0x4b4ba5
    if (t_next != 0 && t_next > now && t_next > t_prev)                    // 0x4b4b15–0x4b4b34
        t = double((now - t_next) / (t_prev - t_next));                    // 0x4b4b3f–0x4b4b57: div, fild
    const Vec3 di = slerp_toward(st.dir_old, st.dir_new, t);               // 0x4b4bed (0x479d80)
    const Vec3 u = perp_unit(rel, di);                                     // 0x4b4c67 (0x479110)
    const Vec3 w = cross3(u, rel);                                         // 0x4b4cf3
    return orbit_step(p_e, w, p_t, d, arc_v, dt, vmax, acc);               // 0x4b4e20
}

OrbitStep buzz_around_point_step(BuzzAroundState& st, bool fresh, Ran2& rng, const Vec3& p_e, const Vec3& p, double d, double arc_v,
                                 double dt, double vmax, double acc) {
    Vec3 rel = sub3(p_e, p);                                               // 0x4b561c
    normalize3(rel);                                                       // 0x4b564a
    if (fresh) {                                                           // 0x4b5654: Status 4
        const Vec3 w = any_perp_unit(rel);                                 // 0x4b566d
        st.dir_new = w;                                                    // 0x4b56fb → +0x2c
        st.dir_old = w;                                                    // 0x4b572f → +0x44
        st.t_prev = st.t_next = 0;                                         // 0x4b5740
    }
    uint32_t n = st.t_prev;                                                // 0x4b5751
    uint32_t len = st.t_next;                                              // 0x4b5757
    if (len > n) {                                                         // 0x4b5760: ja (unsigned)
        ++n;                                                               // 0x4b594e
    } else {
        len = uint32_t(int(rng.next(0) * 40.0 + 40.0));                    // 0x4b5768–0x4b5779: [0x5a6ea8], ftol
        st.t_next = len;                                                   // 0x4b5796
        n = 0;                                                             // 0x4b579b
        st.dir_old = st.dir_new;                                           // 0x4b57a2, 0x4b582d
        Vec3 v = st.dir_new;
        for (auto& x : v) x = (0.5 - rng.next(0)) + x;                     // 0x4b583d–0x4b5871
        if (v[0] == 0.0 && v[1] == 0.0 && v[2] == 0.0) v = {1, 0, 0};      // 0x4b5874–0x4b58c4
        normalize3(v);                                                     // 0x4b58d4
        st.dir_new = v;                                                    // 0x4b58fb
    }
    st.t_prev = n;                                                         // 0x4b5957
    const double t = len == 0 ? 1.0 : (double(n) + 1.0) / double(len);    // 0x4b5aec–0x4b5b25 (fild qword, fdivp DE F9)
    const Vec3 di = slerp_toward(st.dir_old, st.dir_new, t);               // 0x4b5b5f
    const Vec3 u = perp_unit(rel, di);                                     // 0x4b5bd6
    const Vec3 w = cross3(u, rel);                                         // 0x4b5c65
    return orbit_step(p_e, w, p, d, arc_v, dt, vmax, acc);                 // 0x4b5da1 (velocity 0, not read)
}

OrbitStep cruise_step(const Vec3& p_e, const Vec3& fwd, double vmax, double dt) {
    const double k = vmax * dt;                                            // 0x4ea330
    return {{p_e[0] + fwd[0] * k, p_e[1] + fwd[1] * k, p_e[2] + fwd[2] * k}, fwd};
}

int closest_body(const Vec3& p_e, const std::vector<Vec3>& bodies, double r) {
    const double r2 = r * r;                                               // 0x4e9dd9
    int best = -1;
    double best_d2 = 0.0;                                                  // [ebp-0x34] = 0
    for (size_t i = 0; i < bodies.size(); ++i) {
        const double x = bodies[i][0] - p_e[0], y = bodies[i][1] - p_e[1], z = bodies[i][2] - p_e[2];
        const double d2 = x * x + (z * z + y * y);                         // 0x4e9ea0
        // 0x4e9ebb: without a hit d² ≤ r² (test ah,0x41), otherwise or afterwards best > d²
        const bool take = (best < 0 && !(d2 > r2)) || best_d2 > d2;
        if (take) { best = int(i); best_d2 = d2; }
    }
    return best;
}

HideGeometry hide_geometry(const Vec3& p_e, const Vec3& p_t, const Vec3& p_b, float body_r, float own_3b0) {
    HideGeometry g;
    Vec3 u = sub3(p_b, p_t), w = sub3(p_e, p_t), v = sub3(p_e, p_b);
    const double lbt = normalize3(u), let = normalize3(w), leb = normalize3(v);   // 0x4e5601, 0x4e5651, 0x4e56a1
    const double r = double(body_r), s2 = double(own_3b0) * 2.0;
    g.u = u, g.v = v, g.w = w, g.lbt = lbt, g.leb = leb, g.let = let;
    g.rb = r * 1.5 + s2 + 200.0;                                           // 0x4e5736–0x4e574d
    g.d = std::max(200.0, r * 0.05) + s2 + r;                              // 0x4e575f–0x4e5795
    g.hide = {p_b[0] + u[0] * g.d, p_b[1] + u[1] * g.d, p_b[2] + u[2] * g.d};   // 0x4e5838, 0x4e584a
    g.p = perp_unit(u, v);                                                 // 0x4e56c9
    g.x = cross3(u, g.p);                                                  // 0x4e5708
    auto set = [&](int st) { g.state = st; return g; };
    if (!(dot3(v, u) * leb < g.d)) return set(1);                          // 0x4e5886
    const double h = g.d * 0.5;
    const Vec3 m{p_b[0] + u[0] * h, p_b[1] + u[1] * h, p_b[2] + u[2] * h};   // 0x4e58d8, 0x4e58eb
    Vec3 em = sub3(p_e, m);
    if (normalize3(em) <= h) return set(2);                                // 0x4e5970: test ah,0x41
    if (!(g.d < leb)) return set(3);                                       // 0x4e5989
    if (g.rb + lbt <= g.d || g.d + lbt <= g.rb) return set(4);             // 0x4e59a5, 0x4e59bf
    const double a = asin_clamped((g.d - g.rb) / lbt);                     // 0x4e59d9–0x4e59ee
    const Vec3 c1 = rotate_about(u, g.x, a);                               // 0x4e5a2b → [ebp-0x398]
    g.c1 = c1;
    g.c2 = rotate_about(g.p, g.x, a);                                      // 0x4e5a7f
    if (!(dot3(c1, w) * let < 0.0) || !(dot3(g.c2, w) * let < g.rb)) return set(4);   // 0x4e5aaa–0x4e5aeb
    const double e = g.rb * 0.5;
    const Vec3 q{p_t[0] + g.c2[0] * e, p_t[1] + g.c2[1] * e, p_t[2] + g.c2[2] * e};   // 0x4e5b4e, 0x4e5b64
    Vec3 eq = sub3(p_e, q);
    if (normalize3(eq) <= e) return set(5);                                // 0x4e5be0
    return set(g.rb < let ? 7 : 6);                                        // 0x4e5bf9
}

namespace {
double clamp01(double x) { return std::max(0.0, std::min(1.0, x)); }   // 0x4e5eca–0x4e5eee
double vlen(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
double hide_fade(double d, double l) {   // 0x4e5cf9 / 0x4e5d61
    const double a = d * 1.5, b = d * 3.0;
    if (!(a < l)) return 1.0;
    if (b < l) return 0.0;
    return (l - b) / (a - b);
}
} // namespace

double hide_weight(const HideGeometry& g, const Vec3& v_t, const Vec3& v_e) {
    Vec3 nt = v_t, ne = v_e;
    const double vt = normalize3(nt);                                      // 0x4e5df6
    normalize3(ne);                                                        // 0x4e5e1e
    const Vec3 ct = cross3(nt, {-g.u[0], -g.u[1], -g.u[2]});               // 0x4e5e34, 0x4e5e72
    const Vec3 ce = cross3(ne, g.v);                                       // 0x4e5f0e
    const double k1 = clamp01(vlen(ct) * 2.0), k2 = clamp01(vlen(ce) * 2.0);
    const double c = dot3(ce, ct);                                         // 0x4e5ff0
    const double k3 = c > 0.0 ? std::min(1.0, c * 2.0) : 0.0;
    const double t = dot3(g.w, nt);                                        // 0x4e6060
    const double k4 = t > 0.0 ? std::min(1.0, t * 4.0) : 0.0;
    return k4 * k3 * k2 * k1 * hide_fade(g.d, g.leb) * hide_fade(g.d, g.lbt) * vt;   // 0x4e60d2–0x4e60fc
}

std::optional<OrbitStep> hide_step(const HideInputs& in) {
    const HideGeometry g = hide_geometry(in.p_e, in.p_t, in.p_b, in.body_r, in.own_3b0);
    if (g.state < 1 || g.state > 7) return std::nullopt;
    const double wgt = hide_weight(g, in.v_t, in.v_e);
    const double acc = double(in.own_300) * 0.5;                           // [ebp-0xdc] from 0x4e540b
    OrbitStep st;
    Vec3 d{};
    // straight to the hiding point: case 1 (0x4e6116) and case 2 with b < 1e-10 (0x4e66fe, same code)
    auto straight = [&] {
        d = sub3(g.hide, in.p_e);                                          // 0x4e612b / 0x4e6713
        const double len = normalize3(d);                                  // 0x4e61ab / 0x4e6793
        double x = 0;
        profile_position(x, -len, in.dt, wgt, in.vmax, acc);               // 0x4e61f6 / 0x4e67de
        st = {{g.hide[0] + d[0] * x, g.hide[1] + d[1] * x, g.hide[2] + d[2] * x}, d};   // 0x4e6270 / 0x4e6858, 0x4e686e
    };
    if (g.state == 1) straight();
    else if (g.state == 7) {
        // Case 7 (0x4e8ac2): E lies outside rb around T. Straight to the tangent point K = T + k·rb, arc around T with rb up to the common
        // tangent (normal c2), straight along c1, arc around B with D.
        const double gam = acos_clamped(g.rb / g.let);                     // 0x4e8b9a
        const Vec3 k = rotate_about(g.w, g.x, -gam);                       // 0x4e8bd4 → [ebp-0xa4]
        const Vec3 kp{in.p_t[0] + k[0] * g.rb, in.p_t[1] + k[1] * g.rb, in.p_t[2] + k[2] * g.rb};   // 0x4e8cc2, 0x4e8cde → [ebp-0x1e8]
        Vec3 l = sub3(kp, in.p_e);                                         // 0x4e8d7f → [ebp-0x154]
        const double le = normalize3(l);                                   // 0x4e8e0b → [ebp-0xc4]
        const double arc2 = acos_clamped(dot3(k, g.c2)) * g.rb;            // 0x4e8c7b, 0x4e8e16 → [ebp-0x12c]
        // 0x4e8e25: here Lbt · cos a (in case 6 Lbt / cos a)
        const double line = std::cos(asin_clamped((g.d - g.rb) / g.lbt)) * g.lbt;   // 0x4e8c98 → [ebp-0xac]
        const double x0 = -le;                                             // 0x4e8e41 → [ebp-0x2c]
        const double v1 = in.arc_speed ? in.arc_speed(g.rb) : 0.0;         // 0x4e8e55
        double x = 0;
        profile_position_slow_zone(x, x0, in.dt, arc2, v1, in.vmax, acc, double(in.own_300));   // 0x4e8eb4
        const double sx = x - x0;                                          // 0x4e8eb9 → [ebp-0x14]
        const double s12 = le + arc2, s123 = s12 + line;                   // 0x4e8ff4, 0x4e924f
        auto on_circle = [&](const Vec3& c, const Vec3& r, double rad) {
            st.pos = {c[0] + r[0] * rad, c[1] + r[1] * rad, c[2] + r[2] * rad};
            d = rotate_about(r, g.x, -std::numbers::pi * 0.5);
        };
        if (sx < le) {                                                     // 0x4e8ed6–0x4e8fc7
            st.pos = {in.p_e[0] + l[0] * sx, in.p_e[1] + l[1] * sx, in.p_e[2] + l[2] * sx};
            d = l;
        } else if (sx < s12) on_circle(in.p_t, rotate_about(k, g.x, -(x / g.rb)), g.rb);   // 0x4e9055, 0x4e91ad
        else if (sx < s123) {                                              // 0x4e926c–0x4e93ca: direction = rotate_about(u, X, a) = c1
            const double e = sx - s12;
            for (size_t i = 0; i < 3; ++i) st.pos[i] = in.p_t[i] + g.c2[i] * g.rb + g.c1[i] * e;
            d = g.c1;
        } else on_circle(in.p_b, rotate_about(g.c2, g.x, -((sx - s123) / g.d)), g.d);   // 0x4e9480, 0x4e95d2
        st.dir = d;
    }
    else if (g.state == 6) {
        // Case 6 (0x4e7e6b): E lies inside rb around T. Circle through T and E around Q = T + k·rb/2, then arc around T with radius rb up to the
        // common tangent (normal c2), straight along c1 and finally arc around B with radius D up to H.
        const double h = g.rb * 0.5;
        const double gam = acos_clamped(g.let / g.rb);                     // 0x4e7f03 → [ebp-0xdc]
        const Vec3 k = rotate_about(g.w, g.x, -gam);                       // 0x4e7f43 → [ebp-0xa4]
        const Vec3 q{in.p_t[0] + k[0] * h, in.p_t[1] + k[1] * h, in.p_t[2] + k[2] * h};   // 0x4e7feb, 0x4e8004 → [ebp-0x154]
        const double arc1 = g.rb * gam;                                    // 0x4e8111
        const double arc2 = acos_clamped(dot3(k, g.c2)) * g.rb;            // 0x4e80b4, 0x4e8123 → [ebp-0xc4]
        // 0x4e80d4: a = asin((D − rb)/Lbt); straight = Lbt / cos a (as in the original, fdivr; the tangent itself would be Lbt · cos a).
        // 0x4e810a computes acos(c2·u) and discards the result.
        const double line = g.lbt / std::cos(asin_clamped((g.d - g.rb) / g.lbt));   // 0x4e8135 → [ebp-0x12c]
        const double x0 = -arc1;                                           // 0x4e814e → [ebp-0x2c]
        const double v1 = in.arc_speed ? in.arc_speed(h) : 0.0;            // 0x4e8162
        const double v2 = in.arc_speed ? in.arc_speed(g.rb) : 0.0;         // 0x4e817e
        double x = 0;
        profile_position_two_speed(x, x0, in.dt, arc2, v1, v2, in.vmax, double(in.own_300));   // 0x4e81dd: [ebp-0x220], [ebp-0x208]
        const double sx = x - x0;                                          // 0x4e81e8 → [ebp-0x14]
        auto on_circle = [&](const Vec3& c, const Vec3& r, double rad) {
            st.pos = {c[0] + r[0] * rad, c[1] + r[1] * rad, c[2] + r[2] * rad};
            d = rotate_about(r, g.x, -std::numbers::pi * 0.5);
        };
        const double s12 = arc1 + arc2, s123 = s12 + line;                 // 0x4e843d, 0x4e8698
        if (!(sx > arc1)) on_circle(q, rotate_about(k, g.x, -(x / h)), h);              // 0x4e8243, 0x4e839b
        else if (!(s12 < sx)) on_circle(in.p_t, rotate_about(k, g.x, -(x / g.rb)), g.rb);   // 0x4e849e, 0x4e85f6
        else if (sx < s123) {                                              // 0x4e86b8–0x4e87f1
            const double e = sx - s12;
            for (size_t i = 0; i < 3; ++i) st.pos[i] = in.p_t[i] + g.c2[i] * g.rb + g.c1[i] * e;
            d = g.c1;
        } else on_circle(in.p_b, rotate_about(g.c2, g.x, -((sx - s123) / g.d)), g.d);   // 0x4e8875, 0x4e89c7
        st.dir = d;
    }
    else if (g.state == 4 || g.state == 5) {
        // Cases 4 and 5 (0x4e7687, same branch): straight from E to the tangent point K = B + k·D, then arc around B with radius D up to H.
        const double gam = acos_clamped(g.d / g.leb);                      // 0x4e775c
        const Vec3 k = rotate_about(g.v, g.x, -gam);                       // 0x4e7796 → [ebp-0xbc]
        const Vec3 kp{in.p_b[0] + k[0] * g.d, in.p_b[1] + k[1] * g.d, in.p_b[2] + k[2] * g.d};   // 0x4e7826, 0x4e783f → [ebp-0x124]
        const double arc = acos_clamped(dot3(k, g.u)) * g.d;               // 0x4e78ef, 0x4e79a6 → [ebp-0xc4]
        Vec3 l = sub3(kp, in.p_e);                                         // 0x4e790f → [ebp-0x218]
        const double ll = normalize3(l);                                   // 0x4e799b → [ebp-0x15c]
        const double vb = in.arc_speed ? in.arc_speed(g.d) : 0.0;          // 0x4e79bd → [ebp-0x14]
        const double x0 = -(arc + ll);                                     // 0x4e79c5 → [ebp-0x2c]
        double x = 0;
        if (vb > wgt) profile_position2(x, x0, in.dt, -arc, wgt, vb, in.vmax, acc);   // 0x4e7a42
        else profile_position(x, x0, in.dt, wgt, in.vmax, acc);            // 0x4e7a73
        const double sx = x - x0;                                          // 0x4e7a78 → [ebp-0x14]
        if (!(sx > ll)) {
            st.pos = {in.p_e[0] + l[0] * sx, in.p_e[1] + l[1] * sx, in.p_e[2] + l[2] * sx};   // 0x4e7aab, 0x4e7ac1
            d = l;                                                         // 0x4e7b32
        } else {
            const Vec3 r = rotate_about(g.u, g.x, -(x / g.d));             // 0x4e7bf4 → [ebp-0x10c]
            st.pos = {in.p_b[0] + r[0] * g.d, in.p_b[1] + r[1] * g.d, in.p_b[2] + r[2] * g.d};   // 0x4e7c7c, 0x4e7c94
            d = rotate_about(r, g.x, -std::numbers::pi * 0.5);             // 0x4e7d46
        }
        st.dir = d;
    } else if (g.state == 3) {
        // Case 3 (0x4e6ebf): E lies closer than D to the body. Circle around Q = B + g·D/2 with g = v rotated about X by −φ, φ = acos(Leb/D)
        // (Thales: through B and E); then arc around T with radius D.
        const double h = g.d * 0.5;                                        // [ebp-0xc4]
        const double phi = acos_clamped(g.leb / g.d);                      // 0x4e6fa3
        const Vec3 gv = rotate_about(g.v, g.x, -phi);                      // 0x4e6fe3 → [ebp-0x124]
        const Vec3 q{in.p_b[0] + gv[0] * h, in.p_b[1] + gv[1] * h, in.p_b[2] + gv[2] * h};   // 0x4e7082, 0x4e709e → [ebp-0xa4]
        const double len = acos_clamped(dot3(gv, g.u)) * g.d;              // 0x4e7160, 0x4e71a5 → [ebp-0x15c]
        const double v1 = in.arc_speed ? in.arc_speed(h) : 0.0;            // 0x4e717c → [ebp-0x220]
        const double vm = in.arc_speed ? in.arc_speed(g.d) : 0.0;          // 0x4e7192 → [ebp-0x14]
        const double x0 = -(g.d * phi);                                    // 0x4e7127, 0x4e719d → [ebp-0x2c]
        double x = 0;
        if (vm > wgt) profile_position_run(x, x0, in.dt, len, v1, vm, wgt, acc, double(in.own_300));   // 0x4e722b
        else x = in.dt * wgt + x0;                                         // 0x4e7232
        Vec3 r;
        if (x < 0.0) {
            r = rotate_about(gv, g.x, -(x / h));                           // 0x4e729e
            st.pos = {q[0] + r[0] * h, q[1] + r[1] * h, q[2] + r[2] * h};  // 0x4e732c, 0x4e7347
        } else {
            // As in the original: centre [ebp-0x2a8] = T, not B (0x4e74b2); the arc around B with radius D would end in H.
            r = rotate_about(gv, g.x, -(x / g.d));                         // 0x4e7420
            st.pos = {in.p_t[0] + r[0] * g.d, in.p_t[1] + r[1] * g.d, in.p_t[2] + r[2] * g.d};   // 0x4e74a8, 0x4e74c3
        }
        d = rotate_about(r, g.x, -std::numbers::pi * 0.5);                 // 0x4e7572
        st.dir = d;
    } else {
        // Case 2: E lies in the sphere around M = B + u·D/2 with radius D/2. E − M = a·u + b·p ([ebp-0x15c], [ebp-0x2c]).
        const double h = g.d * 0.5;
        const Vec3 m{in.p_b[0] + g.u[0] * h, in.p_b[1] + g.u[1] * h, in.p_b[2] + g.u[2] * h};
        Vec3 n = sub3(in.p_e, m);
        const double rho = normalize3(n);                                  // [ebp-0x320], [ebp-0x144] from 0x4e593f
        const double a = dot3(n, g.u) * rho, b = dot3(n, g.p) * rho;       // 0x4e6684, 0x4e66ba
        if (b < 1e-10) straight();                                         // [0x5a7590]
        else {
            // Circle through B, E and H in the plane (u, p): q = (h² − a² − b²)/(2b), centre C = M − p·q, radius R = √(q² + h²) (0x4e6914–0x4e6964)
            const double q = (h * h - (a * a + b * b)) / (b * 2.0);
            const double rr = std::sqrt(q * q + h * h);
            const Vec3 c{m[0] - g.p[0] * q, m[1] - g.p[1] * q, m[2] - g.p[2] * q};   // 0x4e696e, 0x4e6987
            Vec3 re = sub3(in.p_e, c), rh = sub3(g.hide, c);
            normalize3(re);                                                // 0x4e6a9f
            normalize3(rh);                                                // 0x4e6b3e
            const double arc = -(acos_clamped(dot3(re, rh)) * rr);         // 0x4e6b75, arc length E → H negative
            const double vmax = in.arc_speed ? in.arc_speed(rr) : 0.0;     // 0x4c3130(own, R)
            double x = 0;
            if (vmax > wgt) profile_position(x, arc, in.dt, wgt, vmax, acc);   // 0x4e6beb
            else x = in.dt * wgt + arc;                                    // 0x4e6bf2
            const Vec3 r = rotate_about(rh, g.x, -(x / rr));               // 0x4e6c4b
            st.pos = {c[0] + r[0] * rr, c[1] + r[1] * rr, c[2] + r[2] * rr};   // 0x4e6cd3, 0x4e6ceb
            d = rotate_about(r, g.x, -std::numbers::pi * 0.5);             // 0x4e6d9d, [0x603260] = π/2
            st.dir = d;
        }
    }
    const double m = std::max(vlen(sub3(st.pos, g.hide)) * 0.005, vlen(sub3(st.pos, in.p_e)) * 0.2);   // 0x4e62f7–0x4e6378
    if (m < 0.5) st.dir = in.fwd;                                          // 0x4e6390, 0x4e63b2
    else if (m < 1.0) st.dir = slerp_toward(in.fwd, d, (m - 0.5) * 2.0);  // 0x4e970a, 0x4e98a5
    return st;
}

bool find_root_newton(const std::function<void(double x, double& f, double& df)>& fn, double target, double x1, double x2,
                      double xacc, double& out) {
    double fl = 0, fh = 0, df = 0, f = 0;
    fn(x1, fl, df);
    fl -= target;
    fn(x2, fh, df);
    fh -= target;
    if ((fl < 0 && fh < 0) || (fl > 0 && fh > 0)) return false;   // 0x47a896: warning 0x5ca324
    double xl = x1, xh = x2;                                        // 0x47a8ae: choice of side through fl ≤ fh
    if (fl > fh) { xl = x2; xh = x1; }
    double rts = (xl + xh) * 0.5;                                    // [0x5a66d0]
    double dxold = std::fabs(x2 - x1), dx = dxold;
    fn(rts, f, df);
    f -= target;
    for (int j = 0; j < 40; ++j) {                                   // 0x47aae5: 0x28 steps
        if (((rts - xh) * df - f) * ((rts - xl) * df - f) >= 0.0 || std::fabs(f * 2.0) > std::fabs(dxold * df)) {
            dxold = dx;                                              // 0x47aa28: bisection
            dx = (xh - xl) * 0.5;
            rts = dx + xl;
            if (rts == xl) { out = rts; return true; }
        } else {
            dxold = dx;                                              // Newton
            dx = f / df;
            const double temp = rts;
            rts -= dx;
            if (rts == temp) { out = rts; return true; }
        }
        if (std::fabs(dx) < xacc) { out = rts; return true; }
        fn(rts, f, df);
        f -= target;
        if (f > 0) xh = rts; else xl = rts;                          // 0x47aa95: f ≤ 0 → lower limit
    }
    out = rts;                                                       // 0x47aaee: without a warning
    return true;
}

Vec3 SpiralCurve::point(double s, double kk) const {   // formula like 0x4b6e83
    const double g = kk * s, c = std::cos(g), n = std::sin(g);
    const double u = sa * c, v = sb * n;
    return {s * u, s * v, std::sqrt(1.0 - (sa * sa * c * c + sb * sb * n * n)) * s};
}

void SpiralCurve::dist2(double s, double& f, double& df) const {   // 0x4b63c0
    const double g = k * s, c = std::cos(g), n = std::sin(g);
    const double u = sa * c, v = sb * n;
    const double w = std::sqrt(1.0 - (u * u + v * v));
    const double dx = u * s - p0[0], dy = v * s - p0[1], dz = w * s - p0[2];
    f = dz * dz + dy * dy + dx * dx;
    const double tz = ((sa * sa - sb * sb) / w * c * k * s * n + w) * dz;
    const double ty = (c * k * sb * s + v) * dy;
    const double tx = (u - k * sa * s * n) * dx;
    df = (tz + ty + tx) * 2.0;   // [0x5a6e30]
}

FlySpiralStep fly_spiral_step(Vec3& axis_state, const Vec3& axis_param, const Vec3& p_own, const Vec3& p_t, double dt, double vmax,
                              double a, double b, double r) {
    Vec3 ax = axis_state;
    if (ax[0] == 0.0 && ax[1] == 0.0 && ax[2] == 0.0) ax = axis_param;   // 0x4b7600, 0x4ae200(2)
    const double sa = std::sin(a), sb = std::sin(b);                     // 0x4b678b
    const double k = 3.141592653589793 / r * 2.0;                        // [0x5a6e20] / r · [0x5a6e30]; the context computes 2π/r
    Vec3 d{p_t[0] - p_own[0], p_t[1] - p_own[1], p_t[2] - p_own[2]};     // 0x470cd0
    const double len = normalize3(d);
    if (len == 0.0) d[2] = 1.0;                                          // 0x4b6771
    SpiralCurve cur;
    cur.sa = sa; cur.sb = sb; cur.k = 6.283185307179586 / r;             // context +0x28 = [0x5a6eb8] / r
    cur.p0 = cur.point(len, k);                                             // 0x4b67a7–0x4b682c
    const Vec3 u = perp_unit(d, ax);                                     // 0x478ed0(ecx = D̂, edx = axis)
    const double x = cur.p0[0], y = cur.p0[1], z = cur.p0[2];
    const double phi = std::atan2(std::sqrt(x * x + y * y), z);          // 0x4b692b
    const double cp = std::cos(phi), sp = std::sin(phi);
    const Vec3 e1{u[0] * sp + d[0] * -cp, u[1] * sp + d[1] * -cp, u[2] * sp + d[2] * -cp};
    const Vec3 e2{d[0] * sp + u[0] * cp, d[1] * sp + u[1] * cp, d[2] * sp + u[2] * cp};
    const Vec3 e3 = cross3(e2, e1);                                      // 0x473650(edx = E2, Argument E1)
    const double th = std::atan2(y, x);                                  // 0x4b6b25
    const double ct = std::cos(th), st = std::sin(th);
    const Vec3 f1{e2[0] * -ct - e3[0] * st, e2[1] * -ct - e3[1] * st, e2[2] * -ct - e3[2] * st};
    const Vec3 f2{e2[0] * -st + e3[0] * ct, e2[1] * -st + e3[1] * ct, e2[2] * -st + e3[2] * ct};
    double s = len;
    const double h = dt * vmax;
    if (h > 0.0) {                                                       // 0x4b6d7d
        const double h2 = h * h;
        const double step = r * 0.125;                                   // [0x5a6ec0]
        double hi = len, f = 0, df = 0;
        do {
            hi = step + hi;
            cur.dist2(hi, f, df);
        } while (f < h2);
        auto fn = [&cur](double t, double& fv, double& dv) { cur.dist2(t, fv, dv); };
        // Port: if the search fails (same sign, not reachable after bracketing), s stays = L; in the original
        // [ebp-0x2c] then stays undefined.
        find_root_newton(fn, h2, len, hi, h2 * 1e-10, s);               // 0x47a810, [0x5a6ec8]
    }
    const Vec3 q3 = cur.point(s, k);                                        // 0x4b6e83–0x4b6ed9
    FlySpiralStep o;
    for (size_t c = 0; c < 3; ++c) o.pos[c] = p_t[c] + f1[c] * q3[0] + f2[c] * q3[1] + e1[c] * q3[2];   // 0x4b6f74 ff.
    o.dir = {o.pos[0] - p_own[0], o.pos[1] - p_own[1], o.pos[2] - p_own[2]};
    normalize3(o.dir);                                                   // 0x4b712b
    Vec3 nv{-q3[0], -q3[1], 0.0};                                        // 0x4b71be
    normalize3(nv);
    for (size_t c = 0; c < 3; ++c) axis_state[c] = f1[c] * nv[0] + f2[c] * nv[1];   // 0x4b72fe → rule+0x2c
    return o;
}

void ClosingRing::push(double v, double t) {   // 0x471fd0
    if (kSize > count) {
        ++count;
    } else if (!(kSize > ++head)) {
        head = 0;
    }
    const int k = (head + count - 1) % kSize;
    val[size_t(k)] = v;
    dt[size_t(k)] = t;
}

bool ClosingRing::eta(double& out) const {   // 0x472040
    double sum = 0;
    int last = 0;
    for (int j = 1; j < count; ++j) {
        last = (head + j) % kSize;
        sum += dt[size_t(last)];
    }
    if (count > 1) last = (head + count - 1) % kSize;
    if (sum != 0.0) {
        const double rate = (val[size_t(head)] - val[size_t(last)]) / sum;
        if (rate > 0.0) { out = val[size_t(last)] / rate; return true; }   // 0x4720ab: ≤ 0 or NaN → 1e30
    }
    out = 1e30;   // 0x4720d4: 0x46293e59'39a08cea
    return false;
}

PrepareFlybyStep prepare_flyby_step(ClosingRing& ring, const Vec3& p_param, const Vec3& p_own, const Vec3& p_t, double dt, double vmax,
                                    double acc, const std::function<double(double)>& arc_speed) {
    auto sc = [](const Vec3& a, double k) { return Vec3{a[0] * k, a[1] * k, a[2] * k}; };
    auto add = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    const double al = 3.141592653589793 * 0.1;                            // [0x5a6e20] · [0x5a6e98]
    const double c = std::cos(al), s = std::sin(al);
    Vec3 ph = p_param;
    normalize3(ph);                                                       // 0x4b788d
    Vec3 dh{p_own[0] - p_t[0], p_own[1] - p_t[1], p_own[2] - p_t[2]};     // 0x470cd0(E, T)
    const double len = normalize3(dh);
    const Vec3 u = perp_unit(ph, dh);                                     // 0x478ed0(ecx = P̂, edx = D̂)
    Vec3 w = cross3(u, ph);                                               // 0x473650(edx = U, Argument P̂)
    normalize3(w);
    const double ud = dot3(u, dh) * len, pd = dot3(ph, dh) * len;        // 0x47f8d0
    const Vec3 cv = add(sc(ph, c), sc(u, s));                             // 0x4b7b4e–0x4b7b81
    const double beta = acos_clamped(dot3(dh, ph));                       // 0x4b7bea
    const double acc2 = acc * 0.5;                                        // [0x5a6e28]
    PrepareFlybyStep o;
    double rest = 0;
    if (al < beta) {                                                      // 0x4b7c21
        const double r = s / (1.0 + s) * len;
        const double g = (beta - al) * len;
        const double a = (3.141592653589793 * 0.5 + al) * r;
        double x = 0;
        profile_position_arc(x, -g, dt, a, arc_speed(r), vmax, acc2, acc);   // 0x4b7ce2: length A, speed 0x4c3130(R)
        const double sg = x + g;
        rest = g + a;                                                     // 0x4b7cf3 → [ebp-0x178]
        if (g > sg) {                                                     // 0x4b7d17
            const Vec3 rv = rotate_about(dh, w, sg / len);                // 0x4b7d6a
            o.pos = add(p_t, sc(rv, len));
            o.dir = cross3(w, rv);                                        // 0x4b7e9c
        } else if (sg - g < a) {                                          // 0x4b7f4d
            const Vec3 rv = rotate_about(cv, w, (sg - g) / r);            // 0x4b7faf
            o.pos = add(add(p_t, sc(cv, len - r)), sc(rv, r));
            o.dir = cross3(w, rv);                                        // 0x4b8129
        } else {
            o.pos = add(p_t, sc(ph, (len - r) * c - (sg - rest)));       // 0x4b81f5
            o.dir = sc(ph, -1.0);                                         // 0x47e0f0
            o.status = 1;                                                 // [ebp-0x18c] = 1
        }
    } else {
        const double rho = (s * ud + c * pd - std::sqrt(((s * s - c * c) * ud + s * pd * c * 2.0) * ud)) / (c * c);   // 0x4b83d1
        const Vec3 k = add(p_t, sc(cv, rho));                             // 0x4b8454–0x4b846d
        Vec3 h{p_own[0] - k[0], p_own[1] - k[1], p_own[2] - k[2]};        // 0x4b850b
        const double l = normalize3(h);
        const double gl = l * acos_clamped(dot3(sc(h, -1.0), u));         // 0x4b85a2, 0x4b85cf
        double x = 0;
        profile_position_arc(x, 0.0, dt, gl, arc_speed(l), vmax, acc2, acc);   // 0x4b8652: length ℓγ, speed 0x4c3130(ℓ)
        rest = gl;                                                        // 0x4b8672 → [ebp-0x178]
        if (gl > x) {                                                     // 0x4b867b
            const Vec3 rv = rotate_about(h, w, x / l);                    // 0x4b86ce
            o.pos = add(k, sc(rv, l));
            o.dir = cross3(w, rv);                                        // 0x4b8842
        } else {
            o.pos = add(p_t, sc(ph, c * rho - (x - gl)));                 // 0x4b8908
            o.dir = sc(ph, -1.0);                                         // 0x4b89cb
            o.status = 1;
        }
    }
    ring.push(rest, dt);                                                  // 0x4b8abc
    ring.eta(o.eta);                                                      // 0x4b8aca → output 2 (0x4a8020)
    return o;
}

FlyToAttackSiteStep fly_to_attack_site_step(ClosingRing& ring, const Vec3& p_param, const Mat3& m_t, const Vec3& p_own, const Vec3& p_t,
                                            double far, double r, double dt, double vmax, double acc,
                                            const std::function<double(double)>& arc_speed) {
    auto sc = [](const Vec3& a, double k) { return Vec3{a[0] * k, a[1] * k, a[2] * k}; };
    auto add = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const double pi = 3.141592653589793, half_pi = pi * 0.5;              // [0x5a7358], [0x603260]
    Vec3 ph = p_param;
    normalize3(ph);                                                       // 0x478280 on [ebp-0x268]
    Vec3 dh = sub(p_own, p_t);                                            // 0x470cd0(E, T)
    normalize3(dh);                                                       // 0x4cfce2
    const Vec3 q = mat_vec(m_t, ph);                                      // 0x4cfcfc
    const Vec3 u = perp_unit(q, dh);                                      // 0x4cfd37(ecx = Q̂, edx = D̂)
    const Vec3 w = cross3(u, q);                                          // 0x4cfd4f, not normalised
    const Vec3 s = add(add(p_t, sc(q, far)), sc(u, r));                   // 0x4cfdeb, 0x4cfdf8
    const double vr = arc_speed(r);                                       // 0x4cfe48
    Vec3 hh = sub(p_own, s);                                              // 0x4cfe67
    const double d = normalize3(hh);                                      // 0x4cfe95
    const double a1 = acc * 0.5;                                          // [0x5a7370]
    FlyToAttackSiteStep o;
    double rest = 0, x = 0, len = 0;
    Vec3 rv{};                                                            // arc vector at the start of the large arc (r1 or r3)
    bool done = false;                                                    // branch has already set position and direction
    if (!(r > d)) {                                                       // 0x4cfec3: test ah,0x41
        rv = rotate_about(hh, w, acos_clamped(r / d));                    // 0x4cfefc, 0x4cff2c
        const Vec3 k = add(s, sc(rv, r));                                 // 0x4cff82
        Vec3 c = sub(k, p_own);                                           // 0x4cffcd
        const double g = normalize3(c);                                   // 0x4d0053
        const double th = std::atan2(dot3(q, rv), dot3(u, rv));           // 0x4d00c0
        len = (half_pi * 3.0 - th) * r;                                   // 0x4d00cf → [ebp-0x2c]
        rest = (pi - th) * r + g;                                         // 0x4d00dd → [ebp-0xf8]
        profile_position_arc(x, -g, dt, len, vr, vmax, a1, acc);         // 0x4d014b
        if (!(0.0 < x)) {                                                 // 0x4d0150: fldz; fcomp x
            o.pos = add(p_own, sc(c, x + g));                             // 0x4d019c
            o.dir = c;
            done = true;
        }
    } else {
        const double psi = acos_clamped(d / r);                           // 0x4d0715
        rv = rotate_about(hh, w, psi);                                    // 0x4d075a
        const double h = r * 0.5;                                         // [0x5a7370]
        const Vec3 k2 = add(s, sc(rv, h));
        const double arc2 = h * psi * 2.0;                                // 0x4d08c4 → [ebp-0x178] (overwrites vmax)
        len = (half_pi * 3.0 - std::atan2(dot3(q, rv), dot3(u, rv))) * r;   // 0x4d0932–0x4d0939
        // 0x4d0950: the original calls arc_speed(h) here and discards the result (fstp st0).
        const double v = len - r * half_pi + arc2;                        // 0x4d095a–0x4d0963
        rest = 0.0 < v ? v : 0.0;                                         // 0x4d096f–0x4d097c (comparison with [0x5a7380] = 0)
        x = dt * vr - arc2;                                               // 0x4d0982–0x4d0996, without a profile
        if (x < 0.0) {                                                    // 0x4d09af
            const Vec3 r4 = rotate_about(rv, w, x / h);                   // 0x4d09f1
            o.pos = add(k2, sc(r4, h));                                   // 0x4d0a9a
            o.dir = cross3(w, r4);                                        // 0x4d0b23
            done = true;
        }
    }
    if (!done) {
        if (x < len) {                                                    // 0x4d02b1 or 0x4d0beb
            const Vec3 r2 = rotate_about(rv, w, x / r);                   // 0x4d02f3 or 0x4d0c2d
            o.pos = add(s, sc(r2, r));
            o.dir = cross3(w, r2);                                        // 0x4d041f or 0x4d0d59
        } else {
            o.pos = add(sub(s, sc(q, r)), sc(u, x - len));                // 0x4d04dc ff. or 0x4d0e16 ff.
            o.dir = u;
        }
    }
    const Vec3 pv = sub(o.pos, s);                                        // 0x4d0fca
    const double ae = std::atan2(dot3(q, hh), dot3(u, hh));               // 0x4d10db → [ebp-0x2c]
    const double ap = std::atan2(dot3(q, pv), dot3(u, pv));               // 0x4d10fc → [ebp-0x14]
    ring.push(rest, dt);                                                  // 0x4d117a
    ring.eta(o.eta);                                                      // 0x4d1188 → output 2 (0x4a8020)
    o.status = ap < ae ? 1 : 3;                                           // 0x4d11ad: jne 0x4d126e → 1
    return o;
}

StickToAttackSiteStep stick_to_attack_site_step(const Vec3& p_param, const Mat3& m_t, const Vec3& p_own, const Vec3& p_t, double far, double r,
                                                double dt, double vmax, double acc, bool has_cloak,
                                                const std::function<double(double)>& arc_speed) {
    auto sc = [](const Vec3& a, double k) { return Vec3{a[0] * k, a[1] * k, a[2] * k}; };
    auto add = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const double pi = 3.141592653589793;                                  // [0x5a7358]
    Vec3 ph = p_param;
    normalize3(ph);                                                       // 0x4d173f
    Vec3 dh = sub(p_own, p_t);                                            // 0x4d193c(E, T)
    normalize3(dh);                                                       // 0x4d196a
    const Vec3 q = mat_vec(m_t, ph);                                      // 0x4d1987
    const Vec3 u = perp_unit(q, dh);                                      // 0x4d19c2(ecx = Q̂, edx = D̂)
    const Vec3 w = cross3(u, q);                                          // 0x4d19dd
    const Vec3 s = add(add(p_t, sc(q, far)), sc(u, r));                   // 0x4d1a3a–0x4d1a89
    const double vr = arc_speed(r);                                       // 0x4d1ad6 → [ebp-0x168]
    Vec3 hh = sub(p_own, s);                                              // 0x4d1af8
    const double d = normalize3(hh);                                      // 0x4d1b26
    const double a1 = acc * 0.5;                                          // 0x4d17ae: +0x300 · [0x5a7370]
    StickToAttackSiteStep o;
    Vec3 rv{};                                                            // [ebp-0x94]: arc vector at the start of the circular arc
    double x = 0, len = 0;                                                // [ebp-0x4c], [ebp-0x100]
    bool done = false;
    if (!(r > d)) {                                                       // 0x4d1b88: test ah,0x41
        rv = rotate_about(hh, w, acos_clamped(r / d));                    // 0x4d1bc4, 0x4d1bf4
        const Vec3 k = add(s, sc(rv, r));                                 // 0x4d1c4d
        Vec3 c = sub(k, p_own);                                           // 0x4d1c94
        const double g = normalize3(c);                                   // 0x4d1cc2
        len = (pi - std::atan2(dot3(q, rv), dot3(u, rv))) * r;            // 0x4d1d1d–0x4d1d28
        const double rest = len + g;                                      // 0x4d1d2e
        if (rest <= 3500.0 && has_cloak) o.uncloak = true;                // 0x4d1d30–0x4d1d53: [0x5a7460], +0x368, 0x472270
        profile_position2(x, -rest, dt, -len, 0.75, vr, vmax, a1);        // 0x4d1dc0 (0x3fe80000 = 0,75)
        if (!(-len < x)) {                                                // 0x4d1dc5: fld −L; fcomp x; test ah,1
            o.pos = add(p_own, sc(c, x + rest));                          // 0x4d1dd6–0x4d1e09
            o.dir = c;                                                    // 0x4d1e77
            done = true;
        }
    } else {
        if (has_cloak) o.uncloak = true;                                  // 0x4d230c–0x4d231c
        const double psi = acos_clamped(d / r);                           // 0x4d2370
        rv = rotate_about(hh, w, psi);                                    // 0x4d23b2
        const double h = r * 0.5;                                         // 0x4d2426: [0x5a7370]
        const Vec3 k2 = add(s, sc(rv, h));                                // 0x4d244b, 0x4d2467
        len = (pi - std::atan2(dot3(q, rv), dot3(u, rv))) * r;            // 0x4d255c–0x4d256f
        profile_position(x, -(len + h * psi * 2.0), dt, 0.0, vr, a1);     // 0x4d25a2 (2hψ through [0x5a7378])
        if (!(-len <= x)) {                                               // 0x4d25b4: test ah,0x41
            const Vec3 r4 = rotate_about(rv, w, (len + x) / h);           // 0x4d2602
            o.pos = add(k2, sc(r4, h));                                   // 0x4d26a5
            o.dir = cross3(w, r4);                                        // 0x4d272b
            done = true;
        }
    }
    if (!done) {
        if (!(0.0 <= x)) {                                                // 0x4d1efb or 0x4d27d6: fldz; fcomp x; test ah,0x41
            const Vec3 r2 = rotate_about(rv, w, (len + x) / r);           // 0x4d1f4d or 0x4d2828
            o.pos = add(s, sc(r2, r));                                    // 0x4d1ff0 or 0x4d28cb
            o.dir = cross3(w, r2);                                        // 0x4d2076 or 0x4d2951
        } else {
            o.pos = sub(sub(s, sc(u, r)), sc(q, x));                      // 0x4d2132–0x4d217c or 0x4d2a0d–0x4d2a57
            o.dir = sc(q, -1.0);                                          // 0x47e0f0
        }
    }
    const Vec3 pv = sub(o.pos, s);                                        // 0x4d2bab
    const double ae = std::atan2(dot3(q, hh), dot3(u, hh));               // 0x4d2c78 → [ebp-0x14]
    const double ap = std::atan2(dot3(q, pv), dot3(u, pv));               // 0x4d2cd3 → [ebp-0x34]
    o.status = ap < ae ? 1 : 3;                                           // 0x4d2d36: jne 0x4d2deb → 1
    return o;
}

// 0x4ab2e0: table name → short code in the order of the original (stricmp 0x598a60)
const char* follow_pattern_location(const std::string& action) {
    static constexpr const char* kLoc[] = {"tl", "t", "tr", "l", "r", "bl", "b", "br", "tlf", "tf", "trf", "lf", "rf", "blf", "bf", "brf",
                                           "tla", "ta", "tra", "la", "ra", "bla", "ba", "bra"};
    if (action.size() < 3 || action.compare(0, 2, "fp") != 0) return nullptr;
    for (const char* l : kLoc)
        if (action.compare(2, std::string::npos, l) == 0) return l;
    return nullptr;
}

// 0x481040: offset (x, y, z) in [ebp-0x2c/-0x24/-0x1c]; k = 0.7 ([0x5a67b0], −0.7 [0x5a67a8]), rear −2 ([0x5a67b8])
Vec3 follow_pattern_offset(const std::string& loc, double d) {
    struct Row { const char* loc; double x, y, z; };
    static constexpr Row kRows[] = {
        {"tl", -1, 1, 0}, {"t", 0, 1, 0}, {"tr", 1, 1, 0}, {"l", -1, 0, 0}, {"r", 1, 0, 0}, {"bl", -1, -1, 0}, {"b", 0, -1, 0}, {"br", 1, -1, 0},
        {"tlf", -0.7, 0.7, 2}, {"tf", 0, 1, 2}, {"trf", 0.7, 0.7, 2}, {"lf", -1, 0, 2}, {"rf", 1, 0, 2},
        {"blf", -0.7, -0.7, 2}, {"bf", 0, -1, 2}, {"brf", 0.7, -0.7, 2},
        {"tla", -1, 1, -2}, {"ta", 0, 1, -2}, {"tra", 1, 1, -2}, {"la", -1, 0, -2}, {"ra", 1, 0, -2},
        {"bla", -1, -1, -2}, {"ba", 0, -1, -2}, {"bra", 1, -1, -2}};
    for (const Row& r : kRows)
        if (loc == r.loc) return {r.x * d, r.y * d, r.z * d};
    return {0, 0, 0};
}

FollowPatternStep follow_pattern_step(const Vec3& p_e, double r_e, const Vec3& p_t, const Mat3& m_t, const Vec3& offset, double dt, double vmax,
                                      double acc, const std::function<double(double)>& arc_speed) {
    const Vec3 p = add3(p_t, mat_vec(m_t, offset));               // 0x4d7ba6, 0x4d7bb8
    Vec3 e = sub3(p, p_t);                                        // 0x4d7bfb
    const double l1 = normalize3(e);                              // 0x4d7c29
    Vec3 f = sub3(p_e, p);                                        // 0x4d7c44
    const double dist = normalize3(f);                            // 0x4d7c72
    Vec3 g = sub3(p_t, p_e);                                      // 0x4d7c90
    const double d_t = normalize3(g);                             // 0x4d7cbe
    const Vec3 mid = scale3(add3(p_t, p), 0.5);                   // 0x4d7ceb, 0x4d7cf8 (0x3fe00000)
    const double r = l1 * 0.5;                                    // [0x5a7370]
    const double a1 = acc * 0.5;                                  // 0x4d7d66
    const Vec3 dm = sub3(p_e, mid);                               // 0x4d7d9b
    FollowPatternStep st;
    if (dot3(e, f) >= 0.0 || r * r >= dot3(dm, dm)) {             // 0x4d7d82 (test ah,0x1), 0x4d7dda (sete)
        const Vec3 b = scale3(f, -1.0);                           // 0x4d968d (0x47e0f0)
        double x = 0.0;
        profile_position(x, -dist, dt, 0.0, vmax, a1);            // 0x4d96fc
        st.pos = add3(p_e, scale3(b, x - -dist));                 // 0x4d9721, 0x4d9733
        st.dir = b;                                               // 0x4d9786
    } else {
        const Vec3 h = scale3(g, -1.0);                           // 0x4d7ec8 or 0x4d8871
        const Vec3 u = perp_unit(h, scale3(f, -1.0));             // 0x4d7f86 or 0x4d898e
        const Vec3 c = cross3(h, u);                              // 0x4d7fc1 or 0x4d8a20
        if (d_t > l1) {                                           // 0x4d7dee: test ah,0x41
            const Vec3 d = rotate_toward(h, u, acos_clamped(l1 / d_t));   // 0x4d7ffe, 0x4d8036
            const Vec3 gp = add3(p_t, scale3(d, l1));             // 0x4d80c6, 0x4d80df
            Vec3 gl = sub3(gp, p_e);                              // 0x4d8177
            const double len = normalize3(gl);                    // 0x4d81f7
            const double v1 = arc_speed(l1);                      // 0x4d820d
            const double arc = acos_clamped(dot3(e, d)) * l1;     // 0x4d8246, 0x4d824b
            const double x1 = -arc, x0 = -(arc + len);            // 0x4d8254, 0x4d8265
            double x = 0.0;
            profile_position2(x, x0, dt, x1, 0.0, v1, vmax, a1);  // 0x4d82c2
            if (x > x1) {                                         // 0x4d82d8: test ah,0x41, je
                const double ang = !(x < 0.0) ? arc / l1 : (x - x1) / l1;   // 0x4d84c5
                const Vec3 n = rotate_about(d, c, ang);           // 0x4d851e
                st.pos = add3(p_t, scale3(n, l1));                // 0x4d85a9, 0x4d85c4
                st.dir = rotate_about(n, c, kHalfPi);             // 0x4d8680 ([0x603260])
            } else {
                st.pos = add3(p_e, scale3(gl, x - x0));           // 0x4d82fe, 0x4d8314
                st.dir = gl;                                      // 0x4d8394
            }
        } else {
            const double al = acos_clamped(d_t / l1);             // 0x4d8aa9
            const double phi = acos_clamped(dot3(h, e));          // 0x4d8ae1
            const Vec3 k = rotate_about(h, c, al);                // 0x4d8ba9
            const Vec3 q = add3(p_t, scale3(k, r));               // 0x4d8c43, 0x4d8c59
            const double len = (phi - al) * l1;                   // 0x4d8ced–0x4d8cf9
            const double v_r = arc_speed(r);                      // 0x4d8d13
            const double v_l = arc_speed(l1);                     // 0x4d8d2c
            const double x0 = -(al * 2.0 * r);                    // 0x4d8d31–0x4d8d42 ([0x5a7378] = 2)
            double x = 0.0;
            profile_position_run(x, x0, dt, len, v_r, v_l, 0.0, a1, acc);   // 0x4d8da3
            if (x < 0.0) {                                        // 0x4d8df5: fldz/fcomp, test ah,0x41
                Vec3 m = sub3(p_e, q);                            // 0x4d8e59
                normalize3(m);                                    // 0x4d8eca
                const Vec3 n = rotate_about(m, c, (x - x0) / r);  // 0x4d8e29–0x4d8e56, 0x4d8f08
                st.pos = add3(q, scale3(n, r));                   // 0x4d8f9e, 0x4d8fb7
                st.dir = rotate_about(n, c, kHalfPi);             // 0x4d9076
            } else if (x < len) {                                 // 0x4d915f
                const Vec3 n = rotate_about(k, c, x / l1);        // 0x4d9165, 0x4d91a7
                st.pos = add3(p_t, scale3(n, l1));                // 0x4d9232, 0x4d924d
                st.dir = rotate_about(n, c, kHalfPi);             // 0x4d9309
            } else {
                st.dir = rotate_about(e, c, kHalfPi);             // 0x4d93f0
                st.pos = add3(p, scale3(st.dir, x - len));        // 0x4d9485, 0x4d94a0
            }
        }
    }
    const double k1 = r_e * 0.05, k2 = r_e * 0.2;                 // 0x4d97c8–0x4d97f0 ([0x5a73b0], [0x5a73a0])
    const Vec3 fwd = col3(m_t, 2);                                // 0x4d9840
    if (k1 > dist) st.dir = fwd;                                  // 0x4d98c8
    else if (k2 > dist) st.dir = slerp_toward(fwd, st.dir, (dist - k1) / (k2 - k1));   // 0x4d9a6c, 0x4d9ac2
    return st;                                                    // 0x4d9a3c: 3
}

ObjectStep hit_object_at_time_step(HitAtTimeState& st, const Vec3& p_e, const Mat3& m_e, const Vec3& p_o, const Mat3& m_o, const Vec3& v_o,
                                   double r_o, double t, double dt, double vmax) {
    const Vec3 w = mat_vec(m_o, v_o);                          // 0x4715e0
    Vec3 dh = sub3(p_o, p_e);                                  // 0x470cd0
    const double l = normalize3(dh);                           // 0x478280
    const double rest = t - st.elapsed;                        // 0x4eba51
    st.elapsed += dt;                                          // 0x4eba59
    double speed = vmax;
    if (rest > 0.0001) {                                       // [0x5a7550]
        double s = r_o < l ? (l - r_o) / rest : 0.0;           // 0x4eba75–0x4eba98
        s += w[0] * dh[0] + w[1] * dh[1] + w[2] * dh[2];       // 0x4eba9b–0x4ebabc
        if (s <= vmax) speed = s;                              // 0x4ebabf
    }
    ObjectStep r;
    r.pos = add3(p_e, scale3(dh, speed * dt));                 // 0x471560, 0x4735d0
    r.dir = l > 0.001 ? dh : Vec3{m_e[2], m_e[5], m_e[8]};     // [0x5a7568], 0x470be0(…, 2)
    r.status = 3;                                              // 0x4ebd7c
    return r;
}

} // namespace sfa::game
