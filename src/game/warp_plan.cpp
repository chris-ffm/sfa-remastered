#include "game/warp_plan.hpp"

#include <cstring>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "game/ai_steer.hpp"

namespace sfa::game {

bool ray_blocked(const Vec3& a, const Vec3& b, const Vec3& q, double r) {
    const Vec3 v{q[0] - a[0], q[1] - a[1], q[2] - a[2]};
    const double d = b[1] * v[1] + b[2] * v[2] + b[0] * v[0];   // 0x4da89e: order of the original
    if (!(d > 0.0)) return false;
    const double big = std::min(r * 2.0, r + 1000.0);           // 0x4da8e6–0x4da904
    const double perp = v[2] * v[2] + v[1] * v[1] + v[0] * v[0] - d * d;
    return big * big > perp;                                    // 0x4da92d fcompp, sete
}

TurnStep turn_to_clear_step(uint32_t elapsed_ms, uint32_t duration_ms, bool clear, bool disabled) {
    const bool expired = duration_ms < elapsed_ms;   // 0x4db007 cmp/adc
    if (expired && (clear || disabled || duration_ms * 10u < elapsed_ms)) return TurnStep::Warp;
    return clear ? TurnStep::Wait : TurnStep::Turn;   // 0x4db05d
}

Vec3 sphere_direction(const Mat3& m, double theta, double phi) {
    const Vec3 a{m[0], m[3], m[6]}, c{m[2], m[5], m[8]};
    const double ct = std::cos(theta), st = std::sin(theta);
    const Vec3 v{c[0] * ct + a[0] * st, c[1] * ct + a[1] * st, c[2] * ct + a[2] * st};
    return rotate_about(v, c, phi);
}

bool find_clear_direction(const Mat3& frame, Vec3& dir, const std::function<bool(const Vec3&)>& clear) {
    if (clear(dir)) return true;
    constexpr double pi = std::numbers::pi, two_pi = pi * 2.0;
    const double s = pi * 0.0625;
    double theta = 0.0;
    do {   // do-while like 0x4daa98 … 0x4dab06: the condition is at the end
        const double step = s / std::sin(theta);   // θ = 0: infinite, so only φ = 0
        double phi = 0.0;
        do {
            const Vec3 d = sphere_direction(frame, theta, phi);
            if (clear(d)) { dir = d; return true; }
            phi += step;
        } while (phi < two_pi);
        theta += s;
    } while (theta < pi);
    return false;
}

Vec3 turn_to_clear_target(const Vec3& pos, const Vec3& dir, double speed_z, double dt) {
    const double k = (speed_z > 200.0 ? speed_z : 200.0) * dt;   // 0x4db0e3: speed · dt, then direction · k (0x471560)
    return {dir[0] * k + pos[0], dir[1] * k + pos[1], dir[2] * k + pos[2]};
}

Vec3 warp_out_target(const Vec3& pos, const Vec3& start, const Vec3& fwd, double u, double dt) {
    const Vec3 d{pos[0] - start[0], pos[1] - start[1], pos[2] - start[2]};
    const double x0 = std::sqrt(d[1] * d[1] + d[2] * d[2] + d[0] * d[0]);   // 0x47f8b0
    double x = 0.0;
    profile_position_accel(x, x0, dt, u, kWarpOutVmax, kWarpOutAcc);
    const double k = x - x0;
    return {fwd[0] * k + pos[0], fwd[1] * k + pos[1], fwd[2] * k + pos[2]};
}

std::vector<int> system_record_order(const std::vector<int>& kinds) {
    const int n = int(kinds.size());
    std::vector<int> idx(kinds.size()), kind = kinds;
    for (int i = 0; i < n; ++i) idx[size_t(i)] = i;
    auto swap_rec = [&](int a, int b) { std::swap(idx[size_t(a)], idx[size_t(b)]); std::swap(kind[size_t(a)], kind[size_t(b)]); };
    int e = 0;
    for (int i = 0; i < n; ++i) {                       // 0x535f1a: suns to the front
        if (kind[size_t(i)] != 4) continue;
        if (i != e) swap_rec(i, e);
        ++e;
    }
    for (; e < n - 1; ++e) {                            // 0x535fb0: after that the planets
        if (kind[size_t(e)] == 1) continue;
        int j = e + 1;
        while (j < n && kind[size_t(j)] != 1) ++j;
        if (j >= n) break;
        swap_rec(e, j);
    }
    return idx;
}

double warp_arrival_distance(uint32_t code) {
    // 0x6068b0 + k·0x24 + 0x1c (Float): 0x5336df, 0x5337e0, 0x5338c8, 0x5339a1, 0x533a8e, 0x533ba8, 0x533c55 (eax = 0x459c4000),
    // 0x533ccb/0x533d68 (ebx = 0x44fa0000 from 0x533ca5), 0x533e13 (eax = 0x453b8000), 0x533eb3, 0x533f63, 0x533fe5, 0x534069, 0x5340e2
    static constexpr double kTable[15] = {20000, 20000, 15000, 10000, 10000, 9000, 5000, 2000, 2000, 3000, 8000, 9000, 10000, 15000, 20000};
    const uint32_t sub = (code & 0xf00u) >> 8;
    return sub < 15 ? 5.0 * kTable[sub] : -1.0;
}

static std::vector<int> record_kinds(const std::vector<data::Body>& bodies) {
    std::vector<int> kinds;
    for (const auto& b : bodies)
        kinds.push_back(b.kind == data::BodyKind::Sun ? 4 : b.kind == data::BodyKind::Planet ? 1 : b.kind == data::BodyKind::Moon ? 3 : 6);
    return kinds;
}

std::vector<int> body_record_order(const std::vector<data::Body>& bodies) { return system_record_order(record_kinds(bodies)); }

bool record_position(const std::vector<data::Body>& bodies, int idx, std::array<float, 3>& out) {
    const std::vector<int> order = system_record_order(record_kinds(bodies));
    if (idx < 0 || size_t(idx) >= order.size()) return false;
    out = bodies[size_t(order[size_t(idx)])].pos;
    return true;
}

const data::Body* body_by_id(const std::vector<data::Body>& bodies, int id) {
    if (id == 0) {
        for (const auto& b : bodies) if (b.kind == data::BodyKind::Sun) return &b;   // first object of kind 4 (0x4683a0)
        return nullptr;
    }
    const std::vector<int> order = system_record_order(record_kinds(bodies));
    if (id > 0 && size_t(id) < order.size() && bodies[size_t(order[size_t(id)])].kind == data::BodyKind::Planet) return &bodies[size_t(order[size_t(id)])];
    return nullptr;
}

bool warp_arrival_position(const std::vector<data::Body>& bodies, int id, std::array<float, 3>& out) {
    const data::Body* hit = body_by_id(bodies, id < 0 ? 0 : id);
    if (!hit) return false;
    out = hit->pos;
    out[2] = float(double(out[2]) - warp_arrival_distance(hit->packed));
    return true;
}

bool warp_arrival_position_records(const std::vector<data::Body>& bodies, int id, std::array<float, 3>& out) {
    const std::vector<int> order = system_record_order(record_kinds(bodies));
    const int idx = id < 0 ? 0 : id;
    if (size_t(idx) >= order.size()) return false;
    const data::Body& b = bodies[size_t(order[size_t(idx)])];
    out = b.pos;
    out[2] = float(double(out[2]) - warp_arrival_distance(b.packed));
    return true;
}

double ramp_y(double x1, double y1, double x2, double y2, double x) {
    if (x <= x1) return y1;
    if (x >= x2) return y2;
    return y1 + (y2 - y1) * (x - x1) / (x2 - x1);
}

float warp_in_start_z(float z) {
    const float r = z - 400000.0f;
    uint32_t bits;
    std::memcpy(&bits, &r, 4);
    if (bits >= 0xca800000u) { const uint32_t c = 0xca7ffffcu; float f; std::memcpy(&f, &c, 4); return f; }
    return r;
}

bool warp_in_push_target(Vec3& t, const Vec3& pos, const Vec3& q, double r) {
    Vec3 n{t[0] - q[0], t[1] - q[1], t[2] - q[2]};
    if (!(std::abs(n[0]) <= r) || !(std::abs(n[1]) <= r) || !(std::abs(n[2]) <= r)) return false;
    double dist = std::sqrt(n[1] * n[1] + n[2] * n[2] + n[0] * n[0]);
    if (dist == 0.0) {   // 0x4dc6d9: P − T
        n = {pos[0] - t[0], pos[1] - t[1], pos[2] - t[2]};
        const double l = std::sqrt(n[1] * n[1] + n[2] * n[2] + n[0] * n[0]);
        if (l != 0.0) n = {n[0] / l, n[1] / l, n[2] / l};
    } else {
        n = {n[0] / dist, n[1] / dist, n[2] / dist};
    }
    if (!(dist <= r)) return false;
    const double k = r + 10.0 - dist;
    t = {t[0] + n[0] * k, t[1] + n[1] * k, t[2] + n[2] * k};
    return true;
}

namespace {
double dot(const Vec3& a, const Vec3& b) { return a[1] * b[1] + a[2] * b[2] + a[0] * b[0]; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }   // 0x470cd0
Vec3 add_mul(const Vec3& p, const Vec3& v, double k) { return {p[0] + v[0] * k, p[1] + v[1] * k, p[2] + v[2] * k}; }   // 0x4736f0, 0x4735d0
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }   // 0x473650
// 0x478280: normalises, returns the length; length 0 stays undivided
double unit(Vec3& v) {
    const double l = std::sqrt(v[1] * v[1] + v[2] * v[2] + v[0] * v[0]);
    if (l != 0.0) v = {v[0] / l, v[1] / l, v[2] / l};
    return l;
}
} // namespace

std::array<float, 3> frame_offset(const Mat3& m, const std::array<float, 3>& v) {
    return {float(m[6] * v[2] + m[3] * v[1] + m[0] * v[0]), float(m[1] * v[0] + m[7] * v[2] + m[4] * v[1]),
            float(m[5] * v[1] + m[8] * v[2] + m[2] * v[0])};
}

std::array<float, 3> frame_apply(const Mat3& m, const std::array<float, 3>& v) {
    return {float(m[2] * v[2] + m[1] * v[1] + m[0] * v[0]), float(m[3] * v[0] + m[5] * v[2] + m[4] * v[1]),
            float(m[8] * v[2] + m[6] * v[0] + m[7] * v[1])};
}

void turn_axis_toward(Mat3& m, const Vec3& pos, const Vec3& target, int i, int j) {
    if (i == j) return;
    static constexpr int kAxis[9] = {0, 2, 1, 2, 0, 0, 1, 0, 0};   // 0x5d3f28
    const std::array<float, 3> v{float(float(target[0]) - float(pos[0])), float(float(target[1]) - float(pos[1])),
                                 float(float(target[2]) - float(pos[2]))};
    const std::array<float, 3> l = frame_offset(m, v);              // 0x57af30
    const float y = l[size_t(j)], x = l[size_t(kAxis[i * 3 + j])];
    if (x == 0.0f && y == 0.0f) return;                              // 0x57b55b: both bit patterns & 0x7fffffff = 0
    const float w = float(std::atan2(double(x), double(y)));          // 0x57b583 fpatan, stored as float
    const float ang = i == 1 ? w : -w;                                // fchs for x and z
    const double sn = std::sin(double(ang)), cs = float(std::cos(double(ang)));
    const double sf = float(sn), nf = float(-sn);
    Mat3 r;
    if (i == 0) r = {1, 0, 0, 0, cs, nf, 0, sf, cs};                  // 0x57b2a0
    else if (i == 1) r = {cs, 0, sf, 0, 1, 0, nf, 0, cs};             // 0x57b310
    else r = {cs, nf, 0, sf, cs, 0, 0, 0, 1};                         // 0x57b380
    Mat3 o;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b)
            o[size_t(a * 3 + b)] = float(m[size_t(a * 3)] * r[size_t(b)] + m[size_t(a * 3 + 2)] * r[size_t(6 + b)] + m[size_t(a * 3 + 1)] * r[size_t(3 + b)]);   // 0x57b090
    m = o;
}

void point_axes(Mat3& m, const Vec3& pos, const Vec3& target, int a, int b, int c, int d) {
    if (b != -1) turn_axis_toward(m, pos, target, b, a);
    if (c != -1) turn_axis_toward(m, pos, target, c, a);
    if (d != -1) {
        Vec3 up{double(float(pos[0])), double(float(pos[1])), double(float(pos[2]))};
        up[size_t(d)] = double(float(up[size_t(d)]) + 10.0f);         // [0x5a8348] = 10,0
        turn_axis_toward(m, pos, up, a, d);
    }
}

bool warp_in_obstacle(const std::vector<WarpSphere>& bodies, const Vec3& pos, const Vec3& d, double len, WarpSphere& out,
                      const WarpSphere* avoid) {
    bool found = false;
    double best = 0.0;
    for (const WarpSphere& b : bodies) {
        const Vec3 rel = sub(b.center, pos);                     // 0x470cd0
        const double z = dot(d, rel);                            // 0x478390 in the frame 0x479cc0: column 2 = D
        const double xy = dot(rel, rel) - z * z;
        if (!(z > 0.0) || z > len || xy > b.r * b.r) continue;
        if (found && !(z < best)) continue;
        found = true;
        best = z;
        out = b;
    }
    // 0x4dbf30: avoid object controller+0x9c (AvoidShip 0x4aa640) with radius +0xc0, only for object ≠ 0 and 0 < radius; same tube test.
    if (avoid && avoid->r > 0.0) {
        const Vec3 rel = sub(avoid->center, pos);
        const double z = dot(d, rel);
        const double xy = dot(rel, rel) - z * z;
        if (z > 0.0 && !(len < z) && !(avoid->r * avoid->r < xy)) {
            if (!found) {   // 0x4dc07d
                out = *avoid;
                found = true;
            } else {        // 0x4dc1a4
                Vec3 v = sub(avoid->center, out.center);
                const double dist = unit(v);                     // 0x478280
                if (!(out.r + avoid->r <= dist)) {               // overlapping: enclosing sphere
                    const double r = (dist + out.r + avoid->r) * 0.5;   // [0x5a7370] = 0,5
                    const double k = r - out.r;                  // 0x4736f0, 0x4735d0
                    out.center = {out.center[0] + v[0] * k, out.center[1] + v[1] * k, out.center[2] + v[2] * k};
                    out.r = r;
                } else if (!(out.r <= avoid->r)) out = *avoid;   // 0x4dc362: separate → the smaller sphere
            }
        }
    }
    return found;
}

void warp_in_arc(const Vec3& pos, const Vec3& target, const Vec3& d, double len, const WarpSphere& obs, double dt, Vec3& want, Vec3& dir,
                 double& out) {
    const Vec3& c = obs.center;
    const double r = obs.r;
    Vec3 ah = sub(pos, c);
    const double a = unit(ah);                                  // [ebp-0x230], [ebp-0x130]
    Vec3 bh = sub(target, c);
    const double b = unit(bh);                                  // [ebp-0x2d8], [ebp-0xe8]
    const Vec3 n{-ah[0], -ah[1], -ah[2]};                       // 0x47e0f0
    const Vec3 w = cross(n, perp_unit(n, d));                   // 0x479110, 0x473650 → [ebp-0x248]
    constexpr double half_pi = std::numbers::pi * 0.5;          // [0x603260] = [0x5a7358] · [0x5a7370]
    const auto profile = [&](double total) {                    // 0x47b610 as on the straight way
        const double x0 = -total;
        out = 0.0;
        profile_position(out, x0, dt, 0.0, kWarpInVmax, kWarpInAcc);
        return out - x0;
    };
    bool ok = r < b;                                            // 0x4dd232
    Vec3 e{0, 0, 0};
    if (ok) {
        e = rotate_about(bh, w, acos_clamped(r / b));           // 0x4dd28b → [ebp-0x278]
        ok = dot(e, ah) * a < r;                                // 0x4dd2e8
    }
    if (ok) ok = !(dot(perp_unit(e, bh), ah) * a > 0.0);         // 0x4dd31a, 0x4dd377 ([0x5a7380] = 0)
    const double h = r * 0.5;                                   // [0x5a7370]
    if (ok) {
        const Vec3 g = add_mul(c, e, h);
        const Vec3 pg = sub(pos, g);
        ok = h * h < dot(pg, pg);                               // 0x4dd439 fcompp
    }
    if (!ok) {   // 0x4deb13: replacement way without a ramp
        const double s = profile(len);
        want = add_mul(pos, d, s);
        dir = d;
        return;
    }
    if (a <= r) {   // 0x4dd47a: ship inside the obstacle radius
        const double al = acos_clamped(a / r);
        const Vec3 q = rotate_about(ah, w, -al);                // [ebp-0xf8]
        const Vec3 m = add_mul(c, q, h);                        // [ebp-0xc0]
        const double s1 = al * r;
        const double s2 = acos_clamped(dot(q, e)) * r;
        const Vec3 x = add_mul(c, e, r);                        // [ebp-0x290]
        Vec3 y = sub(target, x);
        const double l = unit(y);                               // [ebp-0xa8]
        const double s = profile(l + s2 + s1);
        if (s < s1) {
            const Vec3 v = rotate_about(q, w, (s1 - s) / h);
            want = add_mul(m, v, h);
            dir = rotate_about(v, w, -half_pi);
        } else if (s2 + s1 > s) {
            const Vec3 v = rotate_about(q, w, (s1 - s) / r);
            want = add_mul(c, v, r);
            dir = rotate_about(v, w, -half_pi);
        } else {
            want = add_mul(x, y, s - (s2 + s1));
            dir = y;
        }
        return;
    }
    // 0x4ddef7: ship outside
    const Vec3 q1 = rotate_about(ah, w, -acos_clamped(r / a));  // [ebp-0xa8]
    const Vec3 q2 = rotate_about(bh, w, acos_clamped(r / b));   // [ebp-0xc0]
    const Vec3 x1 = add_mul(c, q1, r), x2 = add_mul(c, q2, r);  // [ebp-0x200], [ebp-0x1b8]
    const double sa = acos_clamped(dot(q2, q1)) * r;            // [ebp-0x130]
    Vec3 u1 = sub(x1, pos);
    const double l1 = unit(u1);                                 // [ebp-0x128], [ebp-0x2c]
    Vec3 u2 = sub(target, x2);
    const double l2 = unit(u2);                                 // [ebp-0x158]
    const double s = profile(l2 + sa + l1);
    if (s < l1) {
        want = add_mul(pos, u1, s);
        dir = u1;
    } else if (sa + l1 > s) {
        const Vec3 v = rotate_about(q1, w, -((s - l1) / r));
        want = add_mul(c, v, r);
        dir = rotate_about(v, w, -half_pi);
    } else {
        want = add_mul(x2, u2, s - (sa + l1));
        dir = u2;
    }
}

WarpInStep warp_in_step(WarpInState& st, const Vec3& pos, const Mat3& rot, const Vec3& target0, const Vec3& target, double dt,
                        const std::vector<WarpSphere>& bodies, const WarpSphere* avoid) {
    const bool first = !st.started;
    if (first) { st.started = true; st.anchor = pos; }
    {   // anchor check with the unshifted target (before the loops 0x4dc4d0/0x4dc860)
        const Vec3 d0{target0[0] - pos[0], target0[1] - pos[1], target0[2] - pos[2]};
        if (std::sqrt(d0[1] * d0[1] + d0[2] * d0[2] + d0[0] * d0[0]) > 3000.0) st.anchor = pos;   // [0x5a7530]
    }
    Vec3 d{target[0] - pos[0], target[1] - pos[1], target[2] - pos[2]};
    const double len = std::sqrt(d[1] * d[1] + d[2] * d[2] + d[0] * d[0]);
    if (len != 0.0) d = {d[0] / len, d[1] / len, d[2] / len};   // 0x478280: length 0 stays undivided
    const Vec3 f{rot[2], rot[5], rot[8]};
    double out = 0.0;
    WarpInStep r;
    WarpSphere hit;
    if (warp_in_obstacle(bodies, pos, d, len, hit, avoid)) {   // 0x4dd04d → arc way 0x4dd05a
        warp_in_arc(pos, target, d, len, hit, dt, r.want, r.dir, out);
    } else {   // 0x4ded76
        const double x0 = -len;
        profile_position(out, x0, dt, 0.0, kWarpInVmax, kWarpInAcc);
        double s = out - x0;
        const double c = ramp_y(0.6, 0.1, 1.0, 1.0, f[0] * d[0] + f[1] * d[1] + f[2] * d[2]);
        s *= ramp_y(2000.0, c, 5000.0, 1.0, s);
        r.want = {pos[0] + d[0] * s, pos[1] + d[1] * s, pos[2] + d[2] * s};
        r.dir = d;
    }
    if (first) {
        st.arrived = false;
    } else if (st.arrived) {
        if (st.counter > 3) { r.callback = true; st.done = true; }
        ++st.counter;
        r.want = pos;
        r.dir = st.hold_dir;
    } else {
        const Vec3 a{st.anchor[0] - target[0], st.anchor[1] - target[1], st.anchor[2] - target[2]};
        const Vec3 w{r.want[0] - target[0], r.want[1] - target[1], r.want[2] - target[2]};
        if (out >= -0.001 || a[0] * w[0] + a[1] * w[1] + a[2] * w[2] < 0.0) { st.hold_dir = f; st.arrived = true; }
    }
    return r;
}

} // namespace sfa::game

