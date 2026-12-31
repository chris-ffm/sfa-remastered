#include "game/ai_avoid.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::game {

namespace {
double dot3(const Vec3& a, const Vec3& b) { return a[1] * b[1] + a[2] * b[2] + a[0] * b[0]; }
Vec3 sub3(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 scale3(const Vec3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
Vec3 div3(const Vec3& a, double k) { return {a[0] / k, a[1] / k, a[2] / k}; }   // 0x473770
Vec3 col2(const Mat3& m) { return {m[2], m[5], m[8]}; }                        // 0x470be0(…, 2)
// 0x478280: normalise in place, return the old length
double normalize3(Vec3& v) {
    const double q = v[0] * v[0] + v[2] * v[2] + v[1] * v[1];
    if (q == 0.0) return 0.0;
    const double l = std::sqrt(q);
    for (auto& c : v) c /= l;
    return l;
}
double acos_clamped(double x) {   // 0x47ab50
    if (x > 1.0) return 0.0;
    if (x < -1.0) return 3.141592653589793;
    return std::acos(x);
}
// 0x478ed0 through 0x479110: b − a·(a·b), normalised (replacement axis 0x478d10 as in ai_steer)
Vec3 perp_unit(const Vec3& a, const Vec3& b) {
    const double ab = dot3(a, b);
    Vec3 u{b[0] - a[0] * ab, b[1] - a[1] * ab, b[2] - a[2] * ab};
    if (normalize3(u) < 1e-12) {
        size_t i = 0;
        double m = std::fabs(a[0]);
        for (size_t k = 1; k < 3; ++k)
            if (std::fabs(a[k]) < m) { m = std::fabs(a[k]); i = k; }
        u = {-a[0] * a[i], -a[1] * a[i], -a[2] * a[i]};
        u[i] += 1.0;
        normalize3(u);
    }
    return u;
}
Vec3 cross3(const Vec3& e, const Vec3& f) {   // 0x473650: e × f
    return {e[1] * f[2] - f[1] * e[2], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - f[0] * e[1]};
}
Mat3 mat_tmul(const Mat3& a, const Mat3& b) {   // 0x4784b0: aᵀ · b
    Mat3 r{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j) r[i * 3 + j] = a[i] * b[j] + a[3 + i] * b[3 + j] + a[6 + i] * b[6 + j];
    return r;
}
// 0x47a1e0: rotate v around the axis (0x4788c0 normalises axis · angle itself)
Vec3 rotate_axis(const Vec3& v, Vec3 axis, double ang) {
    normalize3(axis);
    return mat_vec(rotation_from_vector(scale3(axis, ang)), v);
}
} // namespace

Vec3 rotation_log(const Mat3& m) {
    const double ang = acos_clamped((m[8] + m[4] + m[0] - 1.0) * 0.5);
    const double s = std::sin(ang) * 2.0;
    if (s == 0.0) return {0, 0, 0};
    const double k = ang / s;
    return {(m[7] - m[5]) * k, (m[2] - m[6]) * k, (m[3] - m[1]) * k};
}

void predict_path(PathPrediction& out, const FlightState& s, double vmax, bool disabled, bool no_lateral, double dt) {
    Vec3 p = s.pos, v = s.vel;
    Mat3 m = s.rot;
    const Mat3 r1 = rotation_from_vector({s.ang[0] * dt, s.ang[1] * dt, 0.0});   // 0x4a9f66
    const Mat3 r2 = rotation_from_vector({0.0, 0.0, s.ang[2] * dt});              // 0x4a9fb5
    double walked = 0;
    out.count = kPathSteps;
    for (int i = 0; i < out.count; ++i) {
        Vec3 vw;
        if (disabled) {   // 0x4aa02d: speed in the old frame, then rotate
            vw = mat_vec(m, v);
            m = mat_mul(m, r1);
        } else {
            m = mat_mul(m, r1);                                         // 0x4aa091
            for (size_t k = 0; k < 3; ++k) v[k] += s.accel[k] * dt;     // 0x4aa0ad/0x4aa0c4
            if (no_lateral) v[0] = v[1] = 0.0;                          // 0x4aa0dc
            else
                for (auto& c : v) c = std::clamp(c, -vmax, vmax);       // 0x4aa450
            vw = mat_vec(m, v);
        }
        const Vec3 step = scale3(vw, dt);
        for (size_t k = 0; k < 3; ++k) p[k] += step[k];
        walked += std::sqrt(step[2] * step[2] + step[1] * step[1] + step[0] * step[0]);   // 0x4aa1d7
        m = mat_mul(m, r2);                                             // 0x4aa204
        out.pos[size_t(i)] = p;
        out.fwd[size_t(i)] = col2(m);
        out.dist[size_t(i)] = walked;
    }
}

MotionEstimate estimate_motion(const Vec3& pos, const Mat3& rot, const Vec3& vel_node, const Vec3& h0, const Vec3& h1, const Mat3& r1,
                               int t0_ms, int t1_ms) {
    MotionEstimate e;
    const double t1 = double(t1_ms) * 0.001, t0 = double(t0_ms) * 0.001;   // [0x5a7a48]
    if (!(0.0 < t1)) {   // 0x4f0c6c: node velocity, remainder 0
        e.vel = vel_node;
        return e;
    }
    e.vel = div3(mat_tvec(rot, sub3(pos, h1)), t1);   // 0x470cd0, 0x478390, 0x473770
    if (!(0.0 < t0)) return e;                        // 0x4f0cb2: acceleration 0; rotation from the empty matrix = 0
    const Vec3 v0 = div3(mat_tvec(r1, sub3(h1, h0)), t0);
    e.acc = div3(sub3(e.vel, v0), t1);
    e.ang = div3(rotation_log(mat_tmul(r1, rot)), t1);
    return e;
}

int path_steps(int n, double dt) {
    double x = 1.0 / dt;
    if (double(n) <= x) x = double(n);   // 0x4c54e1
    if (!(16.0 < x)) x = 16.0;           // [0x5a6f30]
    return int(std::ceil(x));            // 0x598af0 = ceil (x87 control word [0x5d6eb0] = 0x1b3f, rounding up), 0x596b58
}

ClosestApproach closest_approach(const PathPrediction& own, const PathPrediction& other, int n) {
    ClosestApproach c;
    Vec3 d = sub3(own.pos[0], other.pos[0]);
    c.dmin = normalize3(d);
    c.dir = d;
    c.own = own.pos[0];
    c.other = other.pos[0];
    c.own_fwd = own.fwd[0];
    c.step = 1;
    c.dist = own.dist[0];
    for (int i = 0; i < n && i < kPathSteps; ++i) {
        Vec3 di = sub3(own.pos[size_t(i)], other.pos[size_t(i)]);
        const double l = normalize3(di);
        if (l < c.dmin) {
            c.dmin = l;
            c.dir = di;
            c.own = own.pos[size_t(i)];
            c.other = other.pos[size_t(i)];
            c.own_fwd = own.fwd[size_t(i)];
            c.step = i + 1;
            c.dist = own.dist[size_t(i)];
        }
    }
    return c;
}

ClosestApproach closest_approach_linear(const PathPrediction& own, const Vec3& q, const Vec3& v, double dt, int n) {
    ClosestApproach c;
    Vec3 d = sub3(own.pos[0], q);   // 0x4c00f1
    c.dmin = normalize3(d);
    c.dir = d;
    c.own = own.pos[0];
    c.other = q;
    c.own_fwd = own.fwd[0];
    c.step = 1;
    c.dist = own.dist[0];
    Vec3 qi = q;
    const Vec3 dv = scale3(v, dt);   // 0x4c0320: 0x471560(v, dt)
    for (int i = 0; i < n && i < kPathSteps; ++i) {
        for (size_t k = 0; k < 3; ++k) qi[k] = dv[k] + qi[k];   // 0x4c0343
        Vec3 di = sub3(own.pos[size_t(i)], qi);
        const double l = normalize3(di);
        if (l < c.dmin) {   // 0x4c042c
            c.dmin = l;
            c.dir = di;
            c.own = own.pos[size_t(i)];
            c.other = qi;
            c.own_fwd = own.fwd[size_t(i)];
            c.step = i + 1;
            c.dist = own.dist[size_t(i)];
        }
    }
    return c;
}

void deflect(Vec3& pos, Vec3& dir, const Vec3& fwd, double r, const ClosestApproach& c) {
    double k = r * 2.0;   // [0x5a6e30]
    if (!(k > c.dmin)) return;
    const Vec3 u = perp_unit(c.own_fwd, c.dir);
    const double side = dot3(u, c.dir) * c.dmin;   // 0x4bc081: lateral distance
    if (!(side < r)) return;
    const double along = std::fabs(dot3(c.own_fwd, c.dir) * c.dmin);
    if (!(along + side < k)) return;
    if (r < along) k -= side;
    else k = r;
    const double shift = k - side;
    const Vec3 w = perp_unit(fwd, c.dir);                    // 0x4bc143
    const Vec3 dp = scale3(w, shift / double(c.step));       // 0x4bc186
    for (size_t i = 0; i < 3; ++i) pos[i] += dp[i];          // 0x4bc1a0
    Vec3 axis = cross3(c.own_fwd, c.dir);                    // 0x4bc1bc
    normalize3(axis);
    dir = rotate_axis(dir, axis, std::atan2(shift, c.dist)); // 0x4bc1f7 fpatan, 0x47a1e0
}

double segment_distance(const Vec3& a, const Vec3& b, const Vec3& u, double len, const Vec3& p) {
    const Vec3 w = sub3(p, a);
    const double t = dot3(u, w);
    if (!(t > 0.0)) return std::sqrt(w[0] * w[0] + (w[1] * w[1] + w[2] * w[2]));   // 0x47cc9c
    if (!(len > t)) {                                                                 // 0x47ccec: behind the end
        const Vec3 e = sub3(p, b);
        return std::sqrt(e[2] * e[2] + (e[0] * e[0] + e[1] * e[1]));
    }
    const Vec3 c = cross3(w, u);   // 0x47cd49
    return std::sqrt(c[0] * c[0] + (c[1] * c[1] + c[2] * c[2]));
}

ClosestApproach closest_approach_beam(const PathPrediction& own, const Vec3& q, const Vec3& v, double dt, int n) {
    Vec3 u = v;
    const double len = normalize3(u);   // 0x4bccc0
    ClosestApproach c;
    Vec3 d = sub3(own.pos[0], q);
    c.dmin = normalize3(d);
    c.dir = d;
    c.own = own.pos[0];
    c.other = q;
    c.own_fwd = own.fwd[0];
    c.step = 1;
    c.dist = own.dist[0];
    const Vec3 dv = scale3(v, dt);   // 0x4bcfe4
    Vec3 qi = q;
    for (int i = 0; i < n && i < kPathSteps; ++i) {
        for (size_t k = 0; k < 3; ++k) qi[k] = dv[k] + qi[k];   // 0x4bd09f
        const Vec3 qe{qi[0] + dv[0], qi[1] + dv[1], qi[2] + dv[2]};   // 0x4bd102
        const double l = segment_distance(qi, qe, u, len, own.pos[size_t(i)]);
        if (l < c.dmin) {   // 0x4bd159
            c.dmin = l;
            c.own = own.pos[size_t(i)];
            c.other = qi;
            c.own_fwd = own.fwd[size_t(i)];
            c.step = i + 1;
            c.dist = own.dist[size_t(i)];
        }
    }
    return c;
}

BeamSide beam_side(const Vec3& a, const Vec3& b, double k, const Vec3& own, const Vec3& own_fwd) {
    Vec3 s = sub3(b, a);
    const double l = normalize3(s);
    const Vec3 w = sub3(own, a);
    Vec3 wn = w;
    normalize3(wn);
    const Vec3 n = l == 0.0 ? perp_unit(own_fwd, wn) : perp_unit(s, wn);   // 0x4bc5d0
    const double side = w[1] * n[1] + w[2] * n[2] + w[0] * n[0];          // 0x4bc6d9
    BeamSide r;
    if (side < k) {
        r.n = n;
        r.shift = k - side;
    }
    return r;
}

void deflect_beam(Vec3& pos, Vec3& dir, const BeamSide& side, const Vec3& own_fwd, double dist, int step) {
    const double c = own_fwd[0] * side.n[0] + (own_fwd[1] * side.n[1] + own_fwd[2] * side.n[2]);   // 0x4bc934
    const double s = std::sqrt(1.0 - c * c);
    const double along = c * side.shift;
    const double st = double(step);
    const Vec3 dir0 = dir;
    const Vec3 p1 = scale3(dir0, along / st);   // 0x4bc992
    for (size_t i = 0; i < 3; ++i) pos[i] = p1[i] + pos[i];
    const double lateral = s * side.shift;
    const Vec3 w = perp_unit(dir0, side.n);      // 0x4bca1f
    const Vec3 p2 = scale3(w, lateral / st);
    for (size_t i = 0; i < 3; ++i) pos[i] = pos[i] + p2[i];   // 0x4714e0
    Vec3 axis = cross3(own_fwd, side.n);         // 0x4bcaea
    normalize3(axis);
    dir = rotate_axis(dir0, axis, std::atan2(lateral, along + dist));   // 0x4bcad5 fpatan, 0x47a1e0
}

void avoid_beam(Vec3& pos, Vec3& dir, const PathPrediction& own, const Vec3& q, const Vec3& v, double dt, double r, int n) {
    const double k = r * 1.8;   // 0x4bccce [0x5a6ed8]
    const ClosestApproach c = closest_approach_beam(own, q, v, dt, n);
    if (!(c.dmin < k)) return;  // 0x4bd365
    const Vec3 dv = scale3(v, dt);
    const Vec3 b{c.other[0] + dv[0], c.other[1] + dv[1], c.other[2] + dv[2]};   // 0x4bd495
    const BeamSide side = beam_side(c.other, b, k, c.own, c.own_fwd);
    deflect_beam(pos, dir, side, c.own_fwd, c.dist, c.step);
}

namespace {
// Common core of 0x4bd900 (rot = nullptr) and 0x4be6e0 (rotation vector +0x4c); both are called the same way in 0x4c171f.
void avoid_torpedo_path(Vec3& pos, Vec3& dir, const PathPrediction& own, const TorpedoState& t, const Vec3* rot, double dt, double r, int n) {
    const double k = r * 1.8;   // 0x4bd9fd, 0x4be7f6
    Vec3 q = t.pos, v = t.vel;
    double speed = t.speed;
    Vec3 d = sub3(own.pos[0], q);
    double dmin = normalize3(d);
    Vec3 other = q, own_p = own.pos[0], own_f = own.fwd[0];
    int step = 1;
    double dist = own.dist[0];
    const Mat3 m_rot = rot ? rotation_from_vector(*rot) : Mat3{};   // 0x4be7a8: 0x478780 = 0x4788c0 with the vector by value
    Vec3 d_rot = t.dir;                                             // +0x58
    for (int i = 0; i < n && i < kPathSteps; ++i) {
        const Vec3 prev = q;
        double ns = speed;                       // 0x4bdd85
        if (t.vmax > speed) {
            ns = t.acc + speed;
            if (ns > t.vmax) ns = t.vmax;
        }
        if (rot) {
            d_rot = mat_vec(m_rot, d_rot);             // 0x4bebbf: direction = M · direction
            const Vec3 dv = scale3(d_rot, ns);         // 0x4becd5: velocity += direction · speed (that is how the original does it, not the difference)
            for (size_t c = 0; c < 3; ++c) v[c] = dv[c] + v[c];
        } else {
            const Vec3 dv = scale3(t.dir, ns - speed);   // 0x4bdde7
            for (size_t c = 0; c < 3; ++c) v[c] = dv[c] + v[c];
        }
        const Vec3 dq = scale3(v, dt);               // 0x4bde7a
        for (size_t c = 0; c < 3; ++c) q[c] = dq[c] + q[c];
        speed = ns;
        Vec3 s = sub3(q, prev);                      // 0x47d1b0
        const double len = normalize3(s);
        const double l = segment_distance(prev, q, s, len, own.pos[size_t(i)]);
        if (l < dmin) {                              // 0x4bdf1d
            dmin = l;
            other = q;
            own_p = own.pos[size_t(i)];
            own_f = own.fwd[size_t(i)];
            step = i + 1;
            dist = own.dist[size_t(i)];
        }
    }
    if (!(dmin < k)) return;   // 0x4be132
    const Vec3 b{other[0] + v[0], other[1] + v[1], other[2] + v[2]};   // 0x4be262: A + velocity
    const BeamSide side = beam_side(other, b, k, own_p, own_f);
    deflect_beam(pos, dir, side, own_f, dist, step);
}
} // namespace

void avoid_torpedo(Vec3& pos, Vec3& dir, const PathPrediction& own, const TorpedoState& t, double dt, double r, int n) {
    avoid_torpedo_path(pos, dir, own, t, nullptr, dt, r, n);
}

void avoid_guided_torpedo(Vec3& pos, Vec3& dir, const PathPrediction& own, const TorpedoState& t, const Vec3& rot, double dt, double r, int n) {
    avoid_torpedo_path(pos, dir, own, t, &rot, dt, r, n);
}

double point_segment(const Vec3& a, const Vec3& b, const Vec3& u, double len, const Vec3& p, Vec3& out) {
    const Vec3 w = sub3(p, a);
    const double t = u[2] * w[2] + u[1] * w[1] + u[0] * w[0];   // 0x47cec8
    if (!(t > 0.0)) {                                            // 0x47cef0
        out = a;
        return std::sqrt(w[2] * w[2] + w[1] * w[1] + w[0] * w[0]);
    }
    if (!(len > t)) {                                            // 0x47cfb0
        out = b;
        const Vec3 e = sub3(p, b);
        return std::sqrt(e[0] * e[0] + e[2] * e[2] + e[1] * e[1]);
    }
    out = {u[0] * t + a[0], u[1] * t + a[1], u[2] * t + a[2]};   // 0x4736f0, 0x4735d0
    const Vec3 e = sub3(p, out);
    return std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
}

double segment_segment(const Vec3& p0, const Vec3& p1, const Vec3& q0, const Vec3& q1, Vec3& out1, Vec3& out2) {
    Vec3 u = sub3(p1, p0);
    const double l1 = normalize3(u);
    Vec3 v = sub3(q1, q0);
    const double l2 = normalize3(v);
    if (l1 == 0.0) {   // 0x47eaf4: bit comparison ±0
        out1 = p0;
        if (l2 == 0.0) {
            out2 = q0;
            const Vec3 d = sub3(out2, out1);
            return std::sqrt(d[1] * d[1] + d[2] * d[2] + d[0] * d[0]);   // 0x47f8b0
        }
        return point_segment(q0, q1, v, l2, p0, out2);   // 0x47eb96
    }
    if (l2 == 0.0) {   // 0x47ebd5
        out2 = q0;
        return point_segment(p0, p1, u, l1, q0, out1);
    }
    if (std::fabs(dot3(u, v)) < 0.999999) {   // 0x47ec4e
        const Vec3 w = sub3(q0, p0);
        const double a = dot3(w, u);
        const double c = dot3(u, v);
        const Vec3 r = sub3(w, scale3(u, a));
        const Vec3 pp = sub3(v, scale3(u, c));
        const Vec3 np{-pp[0], -pp[1], -pp[2]};   // 0x47e0f0
        const double s = dot3(np, r) / (pp[2] * pp[2] + pp[1] * pp[1] + pp[0] * pp[0]);   // 0x47ee7e
        const double t = c * s + a;
        if (!(0.0 > s) && !(l2 < s) && !(0.0 > t) && !(l1 < t)) {   // 0x47ee9f–0x47eed9
            out1 = {u[0] * t + p0[0], u[1] * t + p0[1], u[2] * t + p0[2]};
            out2 = {v[0] * s + q0[0], v[1] * s + q0[1], v[2] * s + q0[2]};
            const Vec3 d = sub3(out2, out1);
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);   // 0x47f049
        }
    }
    // 0x47f0fb: four end points against the respective other segment
    Vec3 t1, t2, t3, t4;
    const double d1 = point_segment(q0, q1, v, l2, p0, t1);
    const double d2 = point_segment(q0, q1, v, l2, p1, t2);
    const double d3 = point_segment(p0, p1, u, l1, q0, t3);
    const double d4 = point_segment(p0, p1, u, l1, q1, t4);
    if (!(d2 < d1) && !(d3 < d1) && !(d4 < d1)) { out1 = p0; out2 = t1; return d1; }   // 0x47f29b
    if (!(d2 > d1) && !(d2 > d3) && !(d4 < d2)) { out1 = p1; out2 = t2; return d2; }   // 0x47f45f
    if (!(d3 > d1) && !(d3 > d2) && !(d4 < d3)) { out1 = q0; out2 = t3; return d3; }   // 0x47f5be
    out1 = q1; out2 = t4;                                                              // 0x47f71d
    return d4;
}

bool warp_avoid_candidate(const Vec3& d, double lim, const Vec3& rel) {
    if (std::fabs(d[0]) > lim || std::fabs(d[1]) > lim || std::fabs(d[2]) > lim) return false;   // 0x4c2d79–0x4c2dac
    Vec3 n = d;
    const double len = normalize3(n);                // 0x4c2db7
    const double closing = dot3(rel, n);             // 0x4c2ecf
    if (!(0.0 < closing)) return false;              // 0x4c2ef2
    return !(len / closing > 1.75);                  // 0x4c2efe [0x5a6f00]
}

void avoid_ship_warp(Vec3& pos, Vec3& dir, const PathPrediction& own, const PathPrediction& other, const Vec3& own_node, const Vec3& other_node,
                     bool own_first, double r_own, double r_other, double dt) {
    const double rs = r_other + r_own;
    const double big = std::min(rs * 2.0, rs + 2000.0);   // 0x4c197a–0x4c19a5
    Vec3 d0 = sub3(own.pos[0], other.pos[0]);
    double dmin = normalize3(d0);
    Vec3 a = other.pos[0], b = other.pos[1], pt = own.pos[0], fwd = own.fwd[0];
    int step = 1;
    double dist = own.dist[0];
    const int n = path_steps(other.count, dt);
    const int k0 = own_first ? 0 : 1;
    Vec3 own_prev = own_first ? own_node : own.pos[0];
    Vec3 oth_prev = other_node;
    for (int j = 0; k0 + 2 * j + 1 < n && k0 + j < kPathSteps; ++j) {
        const Vec3& own_end = own.pos[size_t(k0 + j)];
        const Vec3& oth_end = other.pos[size_t(j)];
        Vec3 o1, o2;
        const double d = segment_segment(own_prev, own_end, oth_prev, oth_end, o1, o2);
        if (d < dmin) {
            dmin = d;
            a = oth_prev; b = oth_end; pt = o1;
            fwd = own.fwd[size_t(j)];
            step = j + 1;
            dist = own.dist[size_t(j)];
        }
        own_prev = own_end;
        oth_prev = oth_end;
    }
    if (!(dmin < big)) return;
    const BeamSide side = beam_side(a, b, big, pt, fwd);   // 0x4bc3c0
    deflect_beam(pos, dir, side, fwd, dist, step);         // 0x4bc840, desired position and forward vector back (0x4c25ad)
}

} // namespace sfa::game
