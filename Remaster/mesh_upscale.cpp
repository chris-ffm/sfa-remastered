#include "mesh_upscale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace sfa::remaster {

namespace {

struct V3 { float x = 0, y = 0, z = 0; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) { const float l = len(a); return l > 0 ? a * (1.0f / l) : a; }

uint64_t edge_key(int a, int b) { return uint64_t(uint32_t(std::min(a, b))) << 32 | uint32_t(std::max(a, b)); }

} // namespace

UpscaledMesh upscale_mesh(const formats::Lwo& m, const UpscaleOptions& opt) {
    const int n = std::max(1, opt.segments);
    const size_t np = m.polys.size();

    // component per polygon (points are only welded within one component, parts stay separate)
    std::vector<int> part(np, 0);
    for (size_t k = 0; k < m.part_poly_base.size(); ++k)
        for (size_t p = m.part_poly_base[k]; p < (k + 1 < m.part_poly_base.size() ? m.part_poly_base[k + 1] : np); ++p) part[p] = int(k);

    // welding: same position (to 1e-5 of the model size) in the same component = one point
    float ext = 0;
    for (const auto& p : m.points) ext = std::max({ext, std::fabs(p[0]), std::fabs(p[1]), std::fabs(p[2])});
    const double q = std::max(1e-6, double(ext) * 1e-5);
    std::map<std::tuple<int, long long, long long, long long>, int> weld;
    std::vector<V3> pos;
    std::vector<std::vector<int>> pv(np);                  // welded vertices per polygon
    for (size_t p = 0; p < np; ++p)
        for (auto vi : m.polys[p].verts) {
            const auto& c = m.points[vi];
            const auto key = std::make_tuple(part[p], std::llround(c[0] / q), std::llround(c[1] / q), std::llround(c[2] / q));
            auto [it, fresh] = weld.try_emplace(key, int(pos.size()));
            if (fresh) pos.push_back({c[0], c[1], c[2]});
            if (pv[p].empty() || pv[p].back() != it->second) pv[p].push_back(it->second);
        }
    for (auto& v : pv) if (v.size() > 1 && v.front() == v.back()) v.pop_back();

    // face normal (Newell) and smoothing angle per polygon
    std::vector<V3> fn(np);
    std::vector<float> cos_smooth(np, 2.0f);              // > 1 = no smoothing
    for (size_t p = 0; p < np; ++p) {
        V3 s;
        const auto& v = pv[p];
        for (size_t i = 0; i < v.size(); ++i) {
            const V3 a = pos[size_t(v[i])], b = pos[size_t(v[(i + 1) % v.size()])];
            s = s + V3{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
        }
        fn[p] = norm(s);
        const int sf = m.polys[p].surface;
        if (sf >= 0 && size_t(sf) < m.surfaces.size()) {
            const auto& su = m.surfaces[size_t(sf)];
            if ((su.flags & 4) && su.smooth > 0) cos_smooth[p] = std::cos(su.smooth);
        }
    }
    auto smooth_pair = [&](size_t a, size_t b) { return dot(fn[a], fn[b]) >= std::max(cos_smooth[a], cos_smooth[b]) - 1e-6f; };

    // vertex normal per (point, polygon): sum of the neighbouring faces within the smoothing angle (as LightWave)
    std::vector<std::vector<size_t>> vpolys(pos.size());
    for (size_t p = 0; p < np; ++p) if (pv[p].size() >= 3) for (int v : pv[p]) vpolys[size_t(v)].push_back(p);
    // weight = interior angle of the polygon at the point: otherwise many narrow faces (nacelle tips) tilt the normal strongly towards themselves
    auto corner_angle = [&](int v, size_t p) {
        const auto& vv = pv[p];
        const size_t i = size_t(std::find(vv.begin(), vv.end(), v) - vv.begin());
        if (i >= vv.size()) return 0.0f;
        const V3 a = norm(pos[size_t(vv[(i + vv.size() - 1) % vv.size()])] - pos[size_t(v)]), b = norm(pos[size_t(vv[(i + 1) % vv.size()])] - pos[size_t(v)]);
        return std::acos(std::clamp(dot(a, b), -1.0f, 1.0f));
    };
    auto corner_normal = [&](int v, size_t p) {
        V3 s = fn[p] * corner_angle(v, p);
        for (size_t o : vpolys[size_t(v)]) if (o != p && smooth_pair(p, o)) s = s + fn[o] * corner_angle(v, o);
        return norm(s);
    };
    // control point of a soft edge: projection onto the tangent plane of the normal, offset at most max_bulge · edge length
    auto smooth_ctrl = [&](V3 A, V3 B, V3 nA, float max_off = 1.0f) {
        const V3 d = B - A;
        const float l = len(d), lim = l * std::min(opt.max_bulge, max_off);
        const float off = std::clamp(dot(d, nA), -lim, lim);
        return (A * 2 + B - nA * off) * (1.0f / 3);
    };

    // edges of the original polygons with their polygons; soft = exactly two polygons within the smoothing angle
    struct Edge { int a, b; std::vector<size_t> polys; bool smooth = false; V3 c1, c2; };   // c1 near a, c2 near b (a < b)
    std::unordered_map<uint64_t, Edge> edges;
    for (size_t p = 0; p < np; ++p) {
        const auto& v = pv[p];
        if (v.size() < 3) continue;
        for (size_t i = 0; i < v.size(); ++i) {
            const int a = v[i], b = v[(i + 1) % v.size()];
            auto& e = edges[edge_key(a, b)];
            e.a = std::min(a, b); e.b = std::max(a, b);
            e.polys.push_back(p);
        }
    }
    // flat regions: flood fill over common edges with the plane of the start polygon (no drift over many polygons)
    UpscaledMesh out;
    struct Plane { V3 n, p; };
    std::vector<Plane> planes;
    std::vector<int> region(np, -1);                       // protected region per polygon, −1 = none
    if (opt.flat_deg > 0) {
        const float cos_flat = std::cos(opt.flat_deg * 3.14159265f / 180.0f), tol = float(q) * 50;
        auto in_plane = [&](size_t p, const Plane& pl) {
            if (dot(fn[p], pl.n) < cos_flat) return false;
            for (int v : pv[p]) if (std::fabs(dot(pos[size_t(v)] - pl.p, pl.n)) > tol) return false;
            return true;
        };
        std::vector<char> seen(np, 0);
        std::vector<std::vector<size_t>> nbp(np);           // neighbouring polygons over edges
        for (const auto& [k, e] : edges)
            for (size_t i = 0; i < e.polys.size(); ++i)
                for (size_t j = 0; j < e.polys.size(); ++j) if (i != j) nbp[e.polys[i]].push_back(e.polys[j]);
        for (size_t s0 = 0; s0 < np; ++s0) {
            if (seen[s0] || pv[s0].size() < 3) continue;
            const Plane pl{fn[s0], pos[size_t(pv[s0][0])]};
            seen[s0] = 1;
            if (!in_plane(s0, pl)) continue;               // itself not flat (bent n-gon)
            std::vector<size_t> reg{s0};
            for (size_t i = 0; i < reg.size(); ++i)
                for (size_t o : nbp[reg[i]])
                    if (!seen[o] && pv[o].size() >= 3 && part[o] == part[s0] && in_plane(o, pl)) { seen[o] = 1; reg.push_back(o); }
            if (reg.size() < 2 && pv[s0].size() < 5) continue;   // single triangles/quads: facet, no protection
            for (size_t r : reg) region[r] = int(planes.size());
            planes.push_back(pl);
            out.stats.flat_polys += int(reg.size());
        }
        out.stats.flat_regions = int(planes.size());
    }
    // force the control point into the plane(s) of the adjoining protected regions (A = end point, c = control point near A)
    auto protect = [&](const std::vector<size_t>& polys, V3 A, V3 B, V3 c) {
        std::vector<int> regs;
        for (size_t p : polys) if (region[p] >= 0 && std::find(regs.begin(), regs.end(), region[p]) == regs.end()) regs.push_back(region[p]);
        if (regs.empty()) return c;
        if (regs.size() >= 2) return A + (B - A) * (1.0f / 3);            // edge of two planes: straight
        const V3 pn = planes[size_t(regs[0])].n, off = c - A;
        return A + (off - pn * dot(off, pn));
    };

    std::vector<std::vector<int>> crease_nb(pos.size());   // neighbours over hard edges
    for (auto& [k, e] : edges) {
        e.smooth = e.polys.size() == 2 && smooth_pair(e.polys[0], e.polys[1]);
        if (!e.smooth) { crease_nb[size_t(e.a)].push_back(e.b); crease_nb[size_t(e.b)].push_back(e.a); }
    }
    // tangent of a hard edge chain at the point: only with exactly two hard edges and a slight bend, otherwise corner
    const float cos_corner = std::cos(opt.corner_deg * 3.14159265f / 180.0f);
    // bend at the point of a chain: axis of rotation (cross product) with length = bend angle; false if the point does not have exactly two hard edges
    auto turn = [&](int v, V3& axis) {
        const auto& nb = crease_nb[size_t(v)];
        if (nb.size() != 2) return false;
        const V3 d0 = norm(pos[size_t(v)] - pos[size_t(nb[0])]), d1 = norm(pos[size_t(nb[1])] - pos[size_t(v)]);
        const float ang = std::acos(std::clamp(dot(d0, d1), -1.0f, 1.0f));
        const V3 c{d0.y * d1.z - d0.z * d1.y, d0.z * d1.x - d0.x * d1.z, d0.x * d1.y - d0.y * d1.x};
        axis = norm(c) * ang;
        return true;
    };
    // circle substitute: neighbouring edges of similar length and at least one neighbouring point bends similarly in the same direction
    auto arc_like = [&](int v) {
        if (opt.length_ratio <= 0) return true;
        const auto& nb = crease_nb[size_t(v)];
        const float l0 = len(pos[size_t(v)] - pos[size_t(nb[0])]), l1 = len(pos[size_t(nb[1])] - pos[size_t(v)]);
        if (std::max(l0, l1) > opt.length_ratio * std::min(l0, l1)) return false;
        V3 tv, tn;
        turn(v, tv);
        const float av = len(tv);
        if (av < 1.0f * 3.14159265f / 180.0f) return true;   // practically straight: rounding changes nothing
        for (int o : nb) {
            if (!turn(o, tn)) continue;
            const float an = len(tn);
            // same sense of rotation (axes aligned; the chain may be numbered in either direction) and similar angle
            if (std::fabs(dot(norm(tv), norm(tn))) > 0.7f && std::fabs(an - av) <= 0.5f * av) return true;
        }
        return false;
    };
    for (size_t v = 0; v < pos.size(); ++v)
        if (crease_nb[v].size() == 2) {
            V3 t;
            if (turn(int(v), t) && len(t) <= std::acos(cos_corner) && arc_like(int(v))) ++out.stats.crease_round; else ++out.stats.crease_corner;
        }
    auto crease_tangent = [&](int v, V3& t) {
        const auto& nb = crease_nb[size_t(v)];
        if (nb.size() != 2) return false;
        const V3 e0 = pos[size_t(v)] - pos[size_t(nb[0])], e1 = pos[size_t(nb[1])] - pos[size_t(v)];
        const V3 d0 = norm(e0), d1 = norm(e1);
        if (dot(d0, d1) < cos_corner || !arc_like(v)) return false;
        // direction weighted by length: the longer neighbouring edge stays almost straight, the shorter one takes up the bend
        t = norm(d0 * len(e0) + d1 * len(e1));
        return true;
    };
    // highest offset (fraction of the length) of a soft edge v→w at v along the normal nv: a smooth curve through the edge and
    // the neighbouring edge that continues the line most straight has at the point the length weighted mean slope of both against
    // the tangent plane (as with hard edge chains: the longer edge stays almost straight, the shorter one takes up the bend).
    // If every neighbouring edge bends by more than corner_deg, v is a corner for this line and the edge stays straight there. So long straight lines (nacelles) stay straight, rings around a hull still become round.
    std::vector<std::vector<int>> edge_nb(pos.size());     // neighbours over original edges (before adding the diagonals)
    for (const auto& [k, e] : edges) { edge_nb[size_t(e.a)].push_back(e.b); edge_nb[size_t(e.b)].push_back(e.a); }
    auto max_offset = [&](int v, int w, V3 nv) {
        if (!opt.tilt_from_lines) return 1.0f;
        const V3 d = pos[size_t(w)] - pos[size_t(v)], dir = norm(d);
        float best = cos_corner, lb = 0;
        V3 back{};
        for (int o : edge_nb[size_t(v)]) {
            if (o == w) continue;
            const V3 b = pos[size_t(v)] - pos[size_t(o)];   // neighbouring edge towards v (continuation = same direction as dir)
            if (dot(norm(b), dir) >= best) { best = dot(norm(b), dir); back = norm(b); lb = len(b); }
        }
        if (lb <= 0) return 0.0f;
        return std::fabs(dot(dir, nv) - dot(back, nv)) * lb / (len(d) + lb);
    };
    for (auto& [k, e] : edges) {
        const V3 A = pos[size_t(e.a)], B = pos[size_t(e.b)], d = B - A;
        if (e.smooth) {
            const V3 na = norm(corner_normal(e.a, e.polys[0]) + corner_normal(e.a, e.polys[1]));
            const V3 nb = norm(corner_normal(e.b, e.polys[0]) + corner_normal(e.b, e.polys[1]));
            e.c1 = protect(e.polys, A, B, smooth_ctrl(A, B, na, max_offset(e.a, e.b, na)));
            e.c2 = protect(e.polys, B, A, smooth_ctrl(B, A, nb, max_offset(e.b, e.a, nb)));
        } else {
            const float l = len(d);
            V3 ta = norm(d), tb = norm(d), t;
            if (crease_tangent(e.a, t)) ta = dot(t, d) < 0 ? t * -1.0f : t;
            if (crease_tangent(e.b, t)) tb = dot(t, d) < 0 ? t * -1.0f : t;
            // limit the offset across the edge to max_bulge · length as with soft edges
            const V3 dn = norm(d);
            auto limit = [&](V3 tan) {
                V3 perp = tan - dn * dot(tan, dn);
                const float pl = len(perp) * l / 3, lim = opt.max_bulge * l;
                if (pl > lim) perp = perp * (lim / pl);
                return dn * (dot(tan, dn) * l / 3) + perp * (l / 3);
            };
            e.c1 = protect(e.polys, A, B, A + limit(ta));
            e.c2 = protect(e.polys, B, A, B - limit(tb));
        }
    }

    auto& om = out.mesh;
    om.surfaces = m.surfaces;
    om.surface_names = m.surface_names;
    om.part_parent = m.part_parent;
    for (const auto& p : pos) om.points.push_back({p.x, p.y, p.z});   // vertices of the original keep their number

    // points on edges once per edge (index k = 1..n-1 from a to b with a < b), so that neighbouring triangles share the same points
    std::unordered_map<uint64_t, std::vector<uint16_t>> edge_pts;
    for (const auto& p : pos) out.flat_points.push_back({p.x, p.y, p.z});
    auto add_point = [&](V3 p, V3 flat) {
        out.flat_points.push_back({flat.x, flat.y, flat.z});
        if (om.points.size() >= 65535) throw std::runtime_error("upscale_mesh: more than 65535 points (16 bit indices), choose fewer sub pieces");
        om.points.push_back({p.x, p.y, p.z});
        return uint16_t(om.points.size() - 1);
    };
    auto bez = [](V3 p0, V3 p1, V3 p2, V3 p3, float t) {
        const float s = 1 - t;
        return p0 * (s * s * s) + p1 * (3 * s * s * t) + p2 * (3 * s * t * t) + p3 * (t * t * t);
    };
    auto edge_point = [&](int a, int b, int k) -> uint16_t {   // k-th point from a to b (0..n)
        if (k == 0) return uint16_t(a);
        if (k == n) return uint16_t(b);
        auto& e = edges.at(edge_key(a, b));
        auto& v = edge_pts[edge_key(a, b)];
        if (v.empty())
            for (int i = 1; i < n; ++i) v.push_back(add_point(bez(pos[size_t(e.a)], e.c1, e.c2, pos[size_t(e.b)], float(i) / float(n)),
                                                    pos[size_t(e.a)] + (pos[size_t(e.b)] - pos[size_t(e.a)]) * (float(i) / float(n))));
        return v[size_t(a == e.a ? k - 1 : n - k - 1)];
    };
    // directed control points from a to b
    auto ctrl = [&](int a, int b, V3& near_a, V3& near_b) {
        const auto& e = edges.at(edge_key(a, b));
        if (a == e.a) { near_a = e.c1; near_b = e.c2; } else { near_a = e.c2; near_b = e.c1; }
    };

    // inner diagonals of the fan decomposition lie within one polygon: they get control points from the vertex normals of this polygon
    for (size_t p = 0; p < np; ++p) {
        const auto& v = pv[p];
        if (v.size() < 3) continue;
        for (size_t i = 2; i + 1 < v.size(); ++i) {
            const uint64_t key = edge_key(v[0], v[i]);
            if (edges.count(key)) continue;   // already a real edge (very rare), do not overwrite
            Edge e; e.a = std::min(v[0], v[i]); e.b = std::max(v[0], v[i]); e.smooth = true; e.polys = {p};
            const V3 A = pos[size_t(e.a)], B = pos[size_t(e.b)], na = corner_normal(e.a, p), nb = corner_normal(e.b, p);
            // offset at most as large (absolute) as for the border edges of the polygon at the same point: the inside does not bulge beyond the border
            const float ld = len(B - A);
            auto rim = [&](int c, V3 nc) {
                if (!opt.tilt_from_lines) return 1.0f;
                const size_t j = size_t(std::find(v.begin(), v.end(), c) - v.begin());
                float off = 0;
                for (int o : {v[(j + 1) % v.size()], v[(j + v.size() - 1) % v.size()]})
                    off = std::max(off, std::min(opt.max_bulge, max_offset(c, o, nc)) * len(pos[size_t(o)] - pos[size_t(c)]));
                return off / ld;
            };
            e.c1 = protect(e.polys, A, B, smooth_ctrl(A, B, na, rim(e.a, na)));
            e.c2 = protect(e.polys, B, A, smooth_ctrl(B, A, nb, rim(e.b, nb)));
            edges.emplace(key, e);
        }
    }

    size_t cur_part = 0;
    for (size_t p = 0; p < np; ++p) {
        while (cur_part < m.part_poly_base.size() && m.part_poly_base[cur_part] <= p) { om.part_poly_base.push_back(om.polys.size()); ++cur_part; }
        const auto& v = pv[p];
        if (v.size() < 3) continue;
        for (size_t f = 1; f + 1 < v.size(); ++f) {
            const int i0 = v[0], i1 = v[f], i2 = v[f + 1];
            const V3 P0 = pos[size_t(i0)], P1 = pos[size_t(i1)], P2 = pos[size_t(i2)];
            V3 b01, b10, b12, b21, b20, b02;   // bXY = control point near X on edge X–Y
            ctrl(i0, i1, b01, b10); ctrl(i1, i2, b12, b21); ctrl(i2, i0, b20, b02);
            const V3 E = (b01 + b10 + b12 + b21 + b20 + b02) * (1.0f / 6), Vc = (P0 + P1 + P2) * (1.0f / 3);
            const V3 b111 = E + (E - Vc) * 0.5f;
            // grid: row r (0..n) away from P0, column c (0..n-r); weights w0 = 1 − u − w, u to P1, w to P2
            std::vector<std::vector<uint16_t>> g(size_t(n) + 1);
            for (int r = 0; r <= n; ++r)
                for (int c = 0; c <= n - r; ++c) {
                    const int k1 = r, k2 = c;   // shares in n-ths: u = k1/n (P1), w = k2/n (P2)
                    uint16_t id;
                    if (k2 == 0) id = edge_point(i0, i1, k1);
                    else if (k1 == 0) id = edge_point(i0, i2, k2);
                    else if (k1 + k2 == n) id = edge_point(i1, i2, k2);
                    else {
                        const float u = float(k1) / float(n), w = float(k2) / float(n), s = 1 - u - w;
                        const V3 P = P0 * (s * s * s) + P1 * (u * u * u) + P2 * (w * w * w) + b01 * (3 * s * s * u) + b10 * (3 * s * u * u) +
                                     b12 * (3 * u * u * w) + b21 * (3 * u * w * w) + b20 * (3 * w * w * s) + b02 * (3 * w * s * s) + b111 * (6 * s * u * w);
                        id = add_point(P, P0 * s + P1 * u + P2 * w);
                    }
                    g[size_t(r)].push_back(id);
                }
            auto tri = [&](uint16_t a, uint16_t b, uint16_t c) {
                formats::LwoPoly t; t.verts = {a, b, c}; t.surface = m.polys[p].surface;
                om.polys.push_back(std::move(t)); out.source_poly.push_back(int(p));
            };
            for (int r = 0; r < n; ++r)
                for (int c = 0; c < n - r; ++c) {
                    tri(g[size_t(r)][size_t(c)], g[size_t(r) + 1][size_t(c)], g[size_t(r)][size_t(c) + 1]);
                    if (c + 1 < n - r) tri(g[size_t(r) + 1][size_t(c)], g[size_t(r) + 1][size_t(c) + 1], g[size_t(r)][size_t(c) + 1]);
                }
        }
    }
    while (cur_part < m.part_poly_base.size()) { om.part_poly_base.push_back(om.polys.size()); ++cur_part; }
    for (size_t p = 0; p < np; ++p)
        if (region[p] >= 0)
            for (int v : pv[p]) out.stats.flat_orig_dev = std::max(out.stats.flat_orig_dev, std::fabs(dot(pos[size_t(v)] - planes[size_t(region[p])].p, planes[size_t(region[p])].n)));
    // check: distance of all points of the triangles of protected regions from the region plane
    for (size_t t = 0; t < om.polys.size(); ++t) {
        const int r = region[size_t(out.source_poly[t])];
        if (r < 0) continue;
        for (auto vi : om.polys[t].verts) {
            const auto& c = om.points[vi];
            out.stats.flat_max_dev = std::max(out.stats.flat_max_dev, std::fabs(dot(V3{c[0], c[1], c[2]} - planes[size_t(r)].p, planes[size_t(r)].n)));
        }
    }
    return out;
}

} // namespace sfa::remaster
