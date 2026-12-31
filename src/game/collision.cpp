#include "game/collision.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace sfa::game {

bool spheres_touch(const std::array<double, 3>& a, const std::array<double, 3>& b, double ra, double rb) {
    const float r = float(ra) + float(rb);
    float d[3];
    for (int i = 0; i < 3; ++i) {
        d[i] = float(b[std::size_t(i)]) - float(a[std::size_t(i)]);
        if (r < (d[i] >= 0.f ? d[i] : -d[i])) return false;
    }
    return !(r * r < d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
}

bool segment_touches_sphere(const std::array<float, 3>& s, const std::array<float, 3>& d, float len, const std::array<float, 3>& c, float r) {
    const float v0 = c[0] - s[0], v1 = c[1] - s[1], v2 = c[2] - s[2];
    const float b = float(double(d[1]) * v1 + double(d[2]) * v2 + double(d[0]) * v0);       // FSTP [ESP]
    const double disc = double(b) * b - (double(v1) * v1 + double(v2) * v2 + double(v0) * v0) + double(r) * r;
    if (disc < 0.0) return false;
    const float f1 = float(double(b) - r), f4 = float(double(b) + r);
    auto bits = [](float x) { uint32_t u; std::memcpy(&u, &x, 4); return u; };
    if (int32_t(bits(f1)) > 0 && len > f4) return true;                       // 0x57eb26…0x57eb37
    if (bits(f1) > 0x80000000u && int32_t(bits(f4)) > 0) return true;       // 0x57eb39…0x57eb4a
    return len > f1 && len < f4;                                             // 0x57eb4c…0x57eb68
}

ProximityStep proximity_step(BodyProximity& s, int body, bool in25, bool in2, uint32_t now_ms) {
    ProximityStep out;
    if (s.stage == 0) {                                   // 0x52c79a
        if (in25) { s.body = body; s.stage = 1; out.warn = 1; }
        else if (in2) { s.body = body; s.stage = 2; out.warn = 2; }
    } else if (in2) {                                     // 0x52c6f0: only from stage 1 on to stage 2
        if (s.stage == 1) { s.body = body; s.stage = 2; out.warn = 2; }
    } else if (!in25 && s.body == body) {                 // 0x52c758: zone left
        s.stage = 0; s.body = -1; out.left = true;
    }
    if (s.body == body && (in25 || in2) && s.next_heat_ms < now_ms) {   // 0x52c869…0x52c8d4
        out.heat = true;
        s.next_heat_ms = now_ms + 100;
    }
    return out;
}

namespace {
// x87 comparisons from 0x52c030: "min ≤ v" as not (min > v), "max ≥ v" directly; NaN falls through at the second comparison.
bool within(float lo, float v, float hi) { return !(lo > v) && hi >= v; }
} // namespace

int box_outcode(const Box& b, const std::array<float, 3>& p) {
    int c = 0;
    if (b.min[0] > p[0]) c = 4;
    else if (b.max[0] < p[0]) c = 8;
    if (b.min[1] > p[1]) c |= 1;
    else if (b.max[1] < p[1]) c |= 2;
    if (b.min[2] > p[2]) c |= 0x20;
    else if (b.max[2] < p[2]) c |= 0x10;
    return c;
}

bool edge_hits_box(const Box& b, const std::array<float, 3>& p, const std::array<float, 3>& q) {
    const int c1 = box_outcode(b, p), c2 = box_outcode(b, q);
    if (c1 == 0 && c2 == 0) return true;   // 0x52c069
    if ((c1 & c2) == 0) return true;       // 0x52c080
    const int c = c1 != 0 ? c1 : c2;       // 0x52c093
    const double dx = double(q[0]) - p[0], dy = double(q[1]) - p[1], dz = double(q[2]) - p[2];
    float s0 = 0.f, s1 = 0.f;              // stack cells [ESP+0x10], [ESP+0x14]
    const auto x_plane = [&](float plane) {   // 0x52c0a2 / 0x52c12e
        const double t = (double(plane) - p[0]) / dx;
        s0 = float(dy * t + p[1]);
        s1 = float(dz * t + p[2]);
        return within(b.min[1], s0, b.max[1]) && within(b.min[2], s1, b.max[2]);
    };
    const auto y_plane = [&](float plane) {   // 0x52c1bc / 0x52c247
        const double t = (double(plane) - p[1]) / dy;
        s0 = float(dx * t + p[0]);
        s1 = float(dz * t + p[2]);
        return within(b.min[0], s0, b.max[0]) && within(b.min[2], s1, b.max[2]);
    };
    const auto z_plane = [&](float plane) {   // 0x52c2cd / 0x52c337: x unrounded against min.x (FCOM before FSTP), s1 stays
        const double t = (double(plane) - p[2]) / dz;
        const double x = dx * t + p[0];
        if (!(x >= double(b.min[0]))) return false;
        s0 = float(x);
        return b.max[0] >= s0 && within(b.min[1], s1, b.max[1]);
    };
    if ((c & 8) && x_plane(b.max[0])) return true;
    if ((c & 4) && x_plane(b.min[0])) return true;
    if ((c & 1) && y_plane(b.max[1])) return true;
    if ((c & 2) && y_plane(b.min[1])) return true;
    if ((c & 1) && z_plane(b.max[2])) return true;
    if ((c & 2) && z_plane(b.min[2])) return true;
    return false;
}

bool box_edges_hit(const Box& a, const std::array<double, 9>& ra, const std::array<double, 3>& pa, const Box& b,
                   const std::array<double, 9>& rb, const std::array<double, 3>& pb) {
    const auto to_b = [&](const std::array<float, 3>& v) {
        float w[3], d[3];
        for (int i = 0; i < 3; ++i) {   // 0x57aed0, then 0x57ae70 (+ pa) and − pb, each stored as float
            const auto r = std::size_t(i) * 3;
            w[i] = float(ra[r] * double(v[0]) + ra[r + 1] * double(v[1]) + ra[r + 2] * double(v[2]));
            w[i] = float(double(w[i]) + double(float(pa[std::size_t(i)])));
            d[i] = float(double(w[i]) - double(float(pb[std::size_t(i)])));
        }
        std::array<float, 3> o{};
        for (int i = 0; i < 3; ++i)     // 0x57af30: transposed
            o[std::size_t(i)] = float(rb[std::size_t(i)] * double(d[0]) + rb[std::size_t(i) + 3] * double(d[1]) + rb[std::size_t(i) + 6] * double(d[2]));
        return o;
    };
    const std::array<float, 3> lo = to_b(a.min), hi = to_b(a.max);   // [ESP+0x1c] (x0,y0,z0), [ESP+0x10] (x1,y1,z1)
    const auto corner = [&](int m) { return std::array<float, 3>{(m & 4) ? hi[0] : lo[0], (m & 2) ? hi[1] : lo[1], (m & 1) ? hi[2] : lo[2]}; };
    // 0x52bd00: edge order as in the original (bit 4 = x1, bit 2 = y1, bit 1 = z1)
    static constexpr int kEdges[12][2] = {{0, 4}, {0, 2}, {0, 1}, {6, 4}, {6, 2}, {6, 7}, {5, 4}, {5, 1}, {5, 7}, {3, 7}, {3, 1}, {3, 2}};
    for (const auto& e : kEdges)
        if (edge_hits_box(b, corner(e[0]), corner(e[1]))) return true;
    return false;
}

namespace {
using V3 = std::array<double, 3>;
V3 sub3(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 add3(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 mul3(const V3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot3(const V3& a, const V3& b) { return a[1] * b[1] + a[2] * b[2] + a[0] * b[0]; }
// 0x478280: length; if it is not 0, it is normalised in place
double normalize(V3& v) {
    const double q = v[1] * v[1] + v[2] * v[2] + v[0] * v[0];
    if (q == 0.0) return 0.0;
    const double l = std::sqrt(q);
    for (auto& c : v) c /= l;
    return l;
}
V3 mat_mul(const std::array<double, 9>& m, const V3& v) {   // 0x4715e0
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
V3 mat_tmul(const std::array<double, 9>& m, const V3& v) {  // 0x478390
    return {m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]};
}
// 0x47a1e0: rotate v about the normalised axis by the angle ang (0x4788c0 gets axis · angle and normalises itself)
V3 rotate_axis(const V3& v, V3 axis, double ang) {
    normalize(axis);
    V3 r = mul3(axis, ang);
    const double a = normalize(r);
    const double s = std::sin(a), c = std::cos(a), t = 1.0 - c, x = r[0], y = r[1], z = r[2];
    const std::array<double, 9> m{t * x * x + c, t * x * y - s * z, t * x * z + s * y,
                                  t * x * y + s * z, t * y * y + c, t * y * z - s * x,
                                  t * x * z - s * y, t * y * z + s * x, t * z * z + c};
    return mat_mul(m, v);
}
constexpr double kPi = 3.141592653589793;   // 0x5a65b8
} // namespace

ImpulseResult collision_impulse(const ImpulseBody& a, const ImpulseBody& b) {
    ImpulseResult r;
    if (a.immovable) { r.db = mul3(b.vel_local, -2.0); }        // 0x473d04
    else if (b.immovable) { r.da = mul3(a.vel_local, -2.0); }   // 0x473d7d
    else {
        const double ra = double(a.radius), rb = double(b.radius);
        const double ma = ra * ra * ra, mb = rb * rb * rb, m = ma + mb;
        const V3 va = mat_mul(a.rot, a.vel_local), vb = mat_mul(b.rot, b.vel_local);
        const V3 vcm = mul3(add3(mul3(vb, mb), mul3(va, ma)), 1.0 / m);   // 0x4726bb…0x4726fc
        V3 n = sub3(b.pos, a.pos);
        if (normalize(n) != 0.0) {                                         // 0x4727c8
            V3 ua = sub3(va, vcm), ub = sub3(vb, vcm);
            const double la = normalize(ua), lb = normalize(ub);
            if (dot3(ua, n) > 0.0) {                                       // 0x472a75
                V3 w = sub3(ua, mul3(n, dot3(ua, n)));                     // 0x478ed0
                if (normalize(w) < 1e-12) w = {0, 0, 0};                   // 0x478fbd → 0x478d10 not read; θ ≈ 0, the axis has no effect
                const V3 axis{n[1] * w[2] - n[2] * w[1], n[2] * w[0] - n[0] * w[2], n[0] * w[1] - n[1] * w[0]};   // 0x473650
                const double c = dot3(ua, n);
                double th = c > 1.0 ? 0.0 : std::acos(c);                  // 0x47ab50
                th = std::min(th, kPi * 0.5);
                const V3 ra2 = rotate_axis(ub, axis, th * -2.0), rb2 = rotate_axis(ua, axis, th * -2.0);
                const double e = (ma * la * la + mb * lb * lb) * 0.5;
                const double e2 = e - th / (kPi * 0.5) * 0.5 * e;
                if (0.0 < e) {
                    const double k = std::sqrt(e2 / e);
                    const V3 na = add3(mul3(ra2, k * la), vcm), nb = add3(mul3(rb2, k * lb), vcm);
                    r.da = mat_tmul(a.rot, sub3(na, va));
                    r.db = mat_tmul(b.rot, sub3(nb, vb));
                }
            }
        }
    }
    r.mag_a = std::sqrt(r.da[0] * r.da[0] + r.da[2] * r.da[2] + r.da[1] * r.da[1]);
    r.mag_b = std::sqrt(r.db[0] * r.db[0] + r.db[2] * r.db[2] + r.db[1] * r.db[1]);
    return r;
}

} // namespace sfa::game
