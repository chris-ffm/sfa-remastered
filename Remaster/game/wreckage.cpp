#include "wreckage.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sfa::remaster {
namespace {

Point sub(const Point& a, const Point& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float dot(const Point& a, const Point& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point at(const Point& a, const Point& d, float t) { return {a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t}; }

Point on_triangle(const Point& p, const Point& a, const Point& b, const Point& c) {   // closest point after Ericson, "Real-Time Collision Detection" 5.1.5
    const Point ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Point bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return at(a, ab, d1 == d3 ? 0 : d1 / (d1 - d3));
    const Point cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return at(a, ac, d2 == d6 ? 0 : d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4, e = d4 - d3, f = d5 - d6;
    if (va <= 0 && e >= 0 && f >= 0) return at(b, sub(c, b), e + f > 0 ? e / (e + f) : 0);
    const float sum = va + vb + vc;
    if (!(sum > 0)) return a;   // degenerate triangle
    return at(at(a, ab, vb / sum), ac, vc / sum);
}

float triangle_distance2(const Point& p, const Point& a, const Point& b, const Point& c) { const Point d = sub(p, on_triangle(p, a, b, c)); return dot(d, d); }

// polygons of a model with a bounding sphere, so that distant ones drop out at once
class Surface {
public:
    explicit Surface(const formats::Lwo& m) : m_(m) {
        for (const auto& pl : m.polys) {
            if (pl.verts.size() < 3) continue;
            Ball b{&pl, {}, 0};
            for (uint16_t v : pl.verts) for (size_t k = 0; k < 3; ++k) b.c[k] += m.points[v][k] / float(pl.verts.size());
            for (uint16_t v : pl.verts) { const Point d = sub(m.points[v], b.c); b.r = std::max(b.r, std::sqrt(dot(d, d))); }
            balls_.push_back(b);
        }
    }
    float distance(const Point& p) const {
        float best = 1e18f;
        for (const auto& b : balls_) {
            const Point d = sub(p, b.c);
            const float reach = best + b.r;
            if (dot(d, d) >= reach * reach) continue;
            const auto& v = b.poly->verts;
            for (size_t k = 1; k + 1 < v.size(); ++k) best = std::min(best, std::sqrt(triangle_distance2(p, m_.points[v[0]], m_.points[v[k]], m_.points[v[k + 1]])));
        }
        return best;
    }

private:
    struct Ball { const formats::LwoPoly* poly; Point c; float r; };
    const formats::Lwo& m_;
    std::vector<Ball> balls_;
};

float hash(uint32_t n) {   // 0–1
    n = (n ^ 61u) ^ (n >> 16); n *= 9u; n ^= n >> 4; n *= 0x27d4eb2du; n ^= n >> 15;
    return float(n & 0xffffffu) / 16777216.f;
}

} // namespace

std::vector<float> remaining(const std::vector<Point>& points, const formats::Lwo& whole, const formats::Lwo& now) {
    std::vector<float> r(points.size(), 1.f);
    if (whole.points.empty() || now.polys.size() < whole.polys.size()) return r;
    formats::Lwo lost;
    lost.points = whole.points;
    for (size_t i = 0; i < whole.polys.size(); ++i)
        if (whole.polys[i].verts.size() >= 3 && now.polys[i].verts.empty()) lost.polys.push_back(whole.polys[i]);
    if (lost.polys.empty()) return r;
    Point lo = whole.points[0], hi = lo;
    for (const auto& p : whole.points) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
    const float length = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-6f});
    const Surface gone(lost), left(now);
    // where the replacement piece sits in the place of the old part, both are equally near: the hull stays (addition)
    for (size_t i = 0; i < points.size(); ++i) r[i] = std::clamp((gone.distance(points[i]) - left.distance(points[i])) / length + 0.01f, -1.f, 1.f);
    return r;
}

Point nearest(const Point& p, const std::vector<float>& verts, size_t stride, int rest) {
    Point best = p;
    float far = std::numeric_limits<float>::max();
    for (size_t i = 0; i + 3 * stride <= verts.size(); i += 3 * stride) {
        const float *a = &verts[i], *b = a + stride, *c = b + stride;
        if (rest >= 0 && (a[rest] < 0 || b[rest] < 0 || c[rest] < 0)) continue;
        const Point q = on_triangle(p, {a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {c[0], c[1], c[2]}), d = sub(p, q);
        if (dot(d, d) < far) { far = dot(d, d); best = q; }
    }
    return best;
}

std::vector<Chunk> break_up(const std::vector<Point>& vertices, const std::array<float, 9>& to_world, float radius, const Point& velocity, uint32_t seed, int count) {
    std::vector<Chunk> out;
    if (vertices.empty()) return out;
    auto world = [&](const Point& p) {
        Point w{};
        for (size_t r = 0; r < 3; ++r) w[r] = to_world[r] * p[0] + to_world[3 + r] * p[1] + to_world[6 + r] * p[2];
        return w;
    };
    uint32_t n = seed * 7919u + 1u;
    auto rnd = [&] { return hash(n++); };
    Point mid{};
    for (const auto& p : vertices) for (size_t k = 0; k < 3; ++k) mid[k] += p[k] / float(vertices.size());
    // cores: each the best of a few random vertices, rated by the distance to the previous ones (with a little chance, so that the pieces become unequal)
    for (int i = 0; i < std::min(count, kMaxChunks); ++i) {
        Point best = vertices[0];
        float far = -1;
        for (int t = 0; t < 24; ++t) {
            const Point& p = vertices[std::min(vertices.size() - 1, size_t(rnd() * float(vertices.size())))];
            float d = std::numeric_limits<float>::max();
            for (const auto& c : out) { const Point e = sub(p, c.core); d = std::min(d, dot(e, e)); }
            d *= 0.3f + rnd();
            if (d > far) { far = d; best = p; }
        }
        if (!out.empty() && far <= 0) break;   // fewer different vertices than pieces
        Chunk c;
        c.core = best;
        Point away = world(sub(best, mid));
        const float l = std::sqrt(dot(away, away));
        for (size_t k = 0; k < 3; ++k) away[k] = (l > 1e-6f ? away[k] / l : 0.f) + (rnd() - 0.5f) * 0.9f;
        const float speed = radius * (0.10f + 0.22f * rnd());
        for (size_t k = 0; k < 3; ++k) c.drift[k] = velocity[k] + away[k] * speed;
        c.axis = {rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f};
        const float al = std::sqrt(dot(c.axis, c.axis));
        c.axis = al > 1e-3f ? Point{c.axis[0] / al, c.axis[1] / al, c.axis[2] / al} : Point{0, 1, 0};
        c.spin = 0.25f + 1.1f * rnd();
        c.seconds = 5.f + 4.f * rnd();
        out.push_back(c);
    }
    return out;
}

} // namespace sfa::remaster
