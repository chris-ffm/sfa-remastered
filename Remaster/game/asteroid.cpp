#include "asteroid.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <random>

namespace sfa::remaster {
namespace {

using P3 = std::array<float, 3>;
constexpr size_t kMaxTriangles = 24000, kMaxPiece = 3000;   // whole rocks, fragments (many at once); a picture shall not stutter while building up

P3 operator+(const P3& a, const P3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
P3 operator-(const P3& a, const P3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
P3 operator*(const P3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(const P3& a, const P3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
P3 unit(const P3& a) { const float l = std::sqrt(dot(a, a)); return l > 0 ? a * (1 / l) : P3{0, 1, 0}; }

float hash(int x, int y, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffffu) / 16777215.f;
}
float noise(const P3& p) {
    const std::array<float, 3> fl{std::floor(p[0]), std::floor(p[1]), std::floor(p[2])};
    std::array<float, 3> f{};
    for (size_t k = 0; k < 3; ++k) { f[k] = p[k] - fl[k]; f[k] = f[k] * f[k] * (3 - 2 * f[k]); }
    float s = 0;
    for (int c = 0; c < 8; ++c) {
        const int dx = c & 1, dy = c >> 1 & 1, dz = c >> 2;
        s += hash(int(fl[0]) + dx, int(fl[1]) + dy, int(fl[2]) + dz) * (dx ? f[0] : 1 - f[0]) * (dy ? f[1] : 1 - f[1]) * (dz ? f[2] : 1 - f[2]);
    }
    return s;
}
float fbm(P3 p, int octaves) {   // mean 0.5
    float s = 0, a = 0.5f, n = 0;
    for (int i = 0; i < octaves; ++i) { s += a * noise(p); n += a; p = P3{p[1], p[2], p[0]} * 2.03f + P3{3.1f, 1.7f, 5.3f}; a *= 0.5f; }
    return s / n;
}

using Tri = std::array<uint32_t, 3>;

// one level of Loop subdivision; round = 0 leaves the shape, 1 rounds fully. Open borders stay straight.
void subdivide(std::vector<P3>& pts, std::vector<Tri>& tris, float round) {
    struct Edge { uint32_t mid = 0; int count = 0; P3 opposite{}; };
    std::map<std::pair<uint32_t, uint32_t>, Edge> edges;
    auto key = [](uint32_t a, uint32_t b) { return a < b ? std::pair{a, b} : std::pair{b, a}; };
    std::vector<P3> ring(pts.size(), P3{0, 0, 0});
    std::vector<int> valence(pts.size(), 0);
    std::vector<uint8_t> border(pts.size(), 0);
    for (const Tri& t : tris)
        for (size_t k = 0; k < 3; ++k) {
            Edge& e = edges[key(t[k], t[(k + 1) % 3])];
            ++e.count;
            e.opposite = e.opposite + pts[t[(k + 2) % 3]];
        }
    std::vector<P3> out = pts;
    for (auto& [k, e] : edges) {
        const P3 mid = (pts[k.first] + pts[k.second]) * 0.5f;
        const P3 soft = e.count == 2 ? (pts[k.first] + pts[k.second]) * 0.375f + e.opposite * 0.125f : mid;
        e.mid = uint32_t(out.size());
        out.push_back(mid * (1 - round) + soft * round);
        ring[k.first] = ring[k.first] + pts[k.second];
        ring[k.second] = ring[k.second] + pts[k.first];
        ++valence[k.first]; ++valence[k.second];
        if (e.count != 2) border[k.first] = border[k.second] = 1;
    }
    for (size_t i = 0; i < pts.size(); ++i) {
        if (border[i] || valence[i] < 3) continue;
        const float n = float(valence[i]), beta = valence[i] == 3 ? 3.f / 16 : 3 / (8 * n);
        out[i] = pts[i] * (1 - round * n * beta) + ring[i] * (round * beta);
    }
    std::vector<Tri> fine;
    fine.reserve(tris.size() * 4);
    for (const Tri& t : tris) {
        const uint32_t a = edges[key(t[0], t[1])].mid, b = edges[key(t[1], t[2])].mid, c = edges[key(t[2], t[0])].mid;
        fine.push_back({t[0], a, c}); fine.push_back({t[1], b, a}); fine.push_back({t[2], c, b}); fine.push_back({a, b, c});
    }
    pts = std::move(out);
    tris = std::move(fine);
}

// all triangles the same way round, normals outwards: the original faces are not wound consistently
void orient(const std::vector<P3>& pts, std::vector<Tri>& tris) {
    std::map<std::pair<uint32_t, uint32_t>, std::vector<size_t>> at;   // edge → triangles
    auto key = [](uint32_t a, uint32_t b) { return a < b ? std::pair{a, b} : std::pair{b, a}; };
    for (size_t i = 0; i < tris.size(); ++i) for (size_t k = 0; k < 3; ++k) at[key(tris[i][k], tris[i][(k + 1) % 3])].push_back(i);
    auto runs = [&](size_t i, uint32_t a, uint32_t b) { for (size_t k = 0; k < 3; ++k) if (tris[i][k] == a && tris[i][(k + 1) % 3] == b) return true; return false; };
    std::vector<uint8_t> done(tris.size(), 0);
    for (size_t start = 0; start < tris.size(); ++start) {
        if (done[start]) continue;
        std::vector<size_t> part{start};
        done[start] = 1;
        for (size_t q = 0; q < part.size(); ++q) {
            const Tri t = tris[part[q]];
            for (size_t k = 0; k < 3; ++k)
                for (size_t o : at[key(t[k], t[(k + 1) % 3])]) {
                    if (done[o]) continue;
                    if (runs(o, t[k], t[(k + 1) % 3])) std::swap(tris[o][1], tris[o][2]);
                    done[o] = 1;
                    part.push_back(o);
                }
        }
        P3 mid{0, 0, 0};
        for (size_t i : part) for (uint32_t v : tris[i]) mid = mid + pts[v] * (1 / float(3 * part.size()));
        float volume = 0;
        for (size_t i : part) {
            const P3 a = pts[tris[i][0]] - mid, b = pts[tris[i][1]] - mid, c = pts[tris[i][2]] - mid;
            volume += dot(a, P3{b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]});
        }
        if (volume < 0) for (size_t i : part) std::swap(tris[i][1], tris[i][2]);
    }
}

std::vector<P3> normals(const std::vector<P3>& pts, const std::vector<Tri>& tris) {
    std::vector<P3> n(pts.size(), P3{0, 0, 0});
    for (const Tri& t : tris) {
        const P3 u = pts[t[1]] - pts[t[0]], v = pts[t[2]] - pts[t[0]], f{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        for (uint32_t i : t) n[i] = n[i] + f;
    }
    for (auto& x : n) x = unit(x);
    return n;
}

} // namespace

bool rock_surface(const formats::Surface& s) {
    std::string n;
    for (char c : s.name) if (c != ' ' && c != '\0') n += char(std::tolower(static_cast<unsigned char>(c)));
    if (n == "pl2") return true;
    const size_t d = n.rfind("ast", 0) == 0 ? 3 : n.rfind("as", 0) == 0 ? 2 : 0;
    return d && n.size() > d && std::all_of(n.begin() + long(d), n.end(), [](unsigned char c) { return std::isdigit(c); });
}

bool rock_only(const formats::Lwo& m) {
    if (m.polys.empty() || m.surfaces.empty()) return false;
    std::vector<uint8_t> rock(m.surface_names.size(), 0);
    for (size_t i = 0; i < rock.size(); ++i)
        for (const auto& s : m.surfaces) if (s.name == m.surface_names[i]) { rock[i] = rock_surface(s); break; }
    return std::all_of(m.polys.begin(), m.polys.end(), [&](const auto& p) { return p.surface >= 0 && size_t(p.surface) < rock.size() && rock[size_t(p.surface)]; });
}

RockMesh rock_mesh(const formats::Lwo& m, size_t most) {
    // merge points at the same position, split polygons into triangles
    std::map<P3, uint32_t> at;
    std::vector<P3> pts;
    std::vector<Tri> tris;
    uint32_t seed = 2166136261u;
    for (const auto& pl : m.polys) {
        std::vector<uint32_t> v;
        for (uint16_t i : pl.verts) {
            const auto [it, fresh] = at.try_emplace(m.points[i], uint32_t(pts.size()));
            if (fresh) {
                pts.push_back(m.points[i]);
                for (float x : m.points[i]) seed = (seed ^ uint32_t(int(std::lround(x * 16)))) * 16777619u;
            }
            if (v.empty() || (v.back() != it->second && v.front() != it->second)) v.push_back(it->second);
        }
        for (size_t k = 1; k + 1 < v.size(); ++k) tris.push_back({v[0], v[k], v[k + 1]});
    }
    RockMesh r;
    r.mesh.surface_names = m.surface_names;
    r.mesh.surfaces = m.surfaces;
    if (tris.empty()) return r;
    auto box = [&] {
        std::array<P3, 2> b{pts[0], pts[0]};
        for (const auto& p : pts) for (size_t k = 0; k < 3; ++k) { b[0][k] = std::min(b[0][k], p[k]); b[1][k] = std::max(b[1][k], p[k]); }
        return b;
    };
    orient(pts, tris);
    const auto was = box();
    const P3 span = was[1] - was[0], mid = (was[0] + was[1]) * 0.5f;
    const float size = std::max(0.5f * std::cbrt(std::max(span[0], 1e-3f) * std::max(span[1], 1e-3f) * std::max(span[2], 1e-3f)), 1e-3f);   // mean radius
    if (!most) most = size < 20 ? kMaxPiece : kMaxTriangles;
    // break the edges: first only a little, then round fully, so that the fracture faces of the original stay recognisable
    for (int level = 0; tris.size() * 4 <= most; ++level) subdivide(pts, tris, level == 0 ? 0.35f : level == 1 ? 0.75f : 1.f);
    const auto now = box();   // rounding shrinks: back to the hull of the original
    for (auto& p : pts)
        for (size_t k = 0; k < 3; ++k) if (now[1][k] > now[0][k]) p[k] = was[0][k] + (p[k] - now[0][k]) * (was[1][k] - was[0][k]) / (now[1][k] - now[0][k]);

    std::minstd_rand rng(seed);
    auto rnd = [&] { return float(rng() % 10000u) / 9999.f; };
    const P3 shift{50 * rnd(), 50 * rnd(), 50 * rnd()};
    r.height.assign(pts.size(), 0.5f);
    auto n = normals(pts, tris);
    for (size_t i = 0; i < pts.size(); ++i) {   // bumps and hollows
        const P3 q = (pts[i] - mid) * (1 / size) + shift;
        const float lump = fbm(q * 1.3f, 3) - 0.5f, ridge = std::abs(fbm(q * 2.4f + P3{9, 9, 9}, 4) - 0.5f);
        pts[i] = pts[i] + n[i] * (size * (0.42f * lump - 0.30f * ridge + 0.03f));
    }
    struct Crater { P3 at; float radius, depth, wobble; };
    std::vector<Crater> craters;
    const int count = 26 + int(26 * rnd());
    for (int k = 0; k < count; ++k) {
        const float x = rnd();
        craters.push_back({pts[size_t(rnd() * float(pts.size() - 1))], size * (0.07f + 0.42f * x * x * x * x), 0.16f + 0.14f * rnd(), 20 * rnd()});
    }
    std::sort(craters.begin(), craters.end(), [](const Crater& a, const Crater& b) { return a.radius > b.radius; });   // small onto large
    for (const Crater& c : craters) {
        n = normals(pts, tris);
        for (size_t i = 0; i < pts.size(); ++i) {
            const P3 to = pts[i] - c.at;
            float d = std::sqrt(dot(to, to)) / c.radius;
            if (d > 1.9f) continue;
            d *= 1 + 0.28f * (noise(to * (1.6f / c.radius) + P3{c.wobble, c.wobble, c.wobble}) - 0.5f);
            const float bowl = d < 1 ? -(1 - d * d) : 0, rim = 0.30f * std::exp(-14 * (d - 1.05f) * (d - 1.05f)), h = bowl + rim;
            pts[i] = pts[i] + n[i] * (h * c.depth * 1.7f * c.radius);
            r.height[i] = std::clamp(r.height[i] * (d < 1 ? 0.45f + 0.55f * d : 1.f) + 0.45f * rim + 0.22f * bowl, 0.f, 1.f);
        }
    }
    for (size_t i = 0; i < pts.size(); ++i) {   // rough fracture
        const P3 q = (pts[i] - mid) * (1 / size) + shift;
        pts[i] = pts[i] + n[i] * (size * 0.050f * (fbm(q * 7.f, 4) - 0.5f));
    }
    r.mesh.points = std::move(pts);
    r.mesh.polys.reserve(tris.size());
    const int surface = m.polys[0].surface;
    for (const Tri& t : tris) r.mesh.polys.push_back({{uint16_t(t[0]), uint16_t(t[1]), uint16_t(t[2])}, surface});
    return r;
}

} // namespace sfa::remaster
