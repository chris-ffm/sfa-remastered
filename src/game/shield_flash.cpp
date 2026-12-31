#include "game/shield_flash.hpp"

namespace sfa::game {

namespace {

// Calculations in x87 with 53 bit precision (Windows default), result stored as float → double, then float.
constexpr double kSeedScale = -1.5259254723787308e-05;   // 0x5a7d04
constexpr double kFadeScale = -3.0518509447574615e-05;   // 0x5a7cfc
constexpr double kBoostScale = 3.814813680946827e-06;    // 0x5a7d08

int rand15(uint32_t& rng) {   // 0x454090
    rng = rng * 0x41C64E6Du + 0x3039u;
    return int((rng & 0x7fff0000u) >> 16);
}

struct Ctx {
    ShieldFlashHull& h;
    ShieldFlashHull::Flash& f;
    uint32_t& rng;

    // 0x50eed0: switch a point on (only if still off)
    void seed_point(int v, float a) {
        if (f.point_on[size_t(v)]) return;
        float& x = h.intensity[size_t(v)];
        x = float(double(rand15(rng)) * kSeedScale + double(a));
        if (!(x > 0.f)) { x = 0.f; return; }   // 0x50ef18: bit pattern ≤ 0
        ++f.point_on[size_t(v)];
        for (int16_t n : h.point_polys[size_t(v)]) {
            if (++f.poly_count[size_t(n)] != 1) continue;
            ++f.active;
            ++h.poly_refs[size_t(n)];
            h.poly_hidden[size_t(n)] = false;   // 0x582c50
        }
    }
    // 0x50ee60
    void seed_poly(int poly, float a) {
        for (uint16_t v : h.poly_points[size_t(poly)]) seed_point(v, a);
    }
    // 0x50f010: brighten the lit points, at most 1.5
    void boost_poly(int poly) {   // 0x50efa0
        if (!f.poly_count[size_t(poly)]) return;
        for (uint16_t v : h.poly_points[size_t(poly)]) {
            if (!f.point_on[v]) continue;
            float& x = h.intensity[v];
            x = float(double(rand15(rng)) * kBoostScale + double(x));
            if (x > 1.5f) x = 1.5f;   // 0x50f052
        }
    }
    // 0x50ec80: switch a point off
    void clear_point(int v) {
        if (!f.point_on[size_t(v)]) return;
        --f.point_on[size_t(v)];
        h.intensity[size_t(v)] = 0.f;
        for (int16_t n : h.point_polys[size_t(v)]) {
            if (--f.poly_count[size_t(n)] != 0) continue;
            --f.active;
            if (--h.poly_refs[size_t(n)] == 0) h.poly_hidden[size_t(n)] = true;   // 0x582c40
        }
    }
    // 0x50eba0 → 0x50ec20: dim the lit points, ≤ 0 → off
    void fade_poly(int poly, float k) {
        if (!f.poly_count[size_t(poly)]) return;
        for (uint16_t v : h.poly_points[size_t(poly)]) {
            if (!f.point_on[v]) continue;
            float& x = h.intensity[v];
            x = float(double(rand15(rng)) * double(k) * kFadeScale + double(x));
            if (!(x > 0.f)) clear_point(v);
        }
    }
    // 0x50ed20: spreading; level 0 switches on, otherwise brighter (level 1) or darker, then neighbours one level deeper
    void spread(int poly, int level, int spread_steps, float a, float b) {
        if (level == 0) { seed_poly(poly, a); return; }
        if (level < 2) boost_poly(poly);
        else fade_poly(poly, b);
        for (uint16_t v : h.poly_points[size_t(poly)]) {
            const float av = h.intensity[v];   // 0x50edca: read once per point
            for (size_t i = 0; i < h.point_polys[v].size(); ++i) spread(h.point_polys[v][i], level - 1, spread_steps, av, b);
        }
    }
    // 0x50eaa0: fading out with depth; first the neighbours (without the polygon itself), then the polygon
    void fade_deep(int depth, int poly, float k) {
        if (depth <= 0) return;
        for (uint16_t v : h.poly_points[size_t(poly)])
            for (size_t i = 0; i < h.point_polys[v].size(); ++i)
                if (h.point_polys[v][i] != poly) fade_deep(depth - 1, h.point_polys[v][i], k);
        fade_poly(poly, k);
    }
};

int be16(const std::vector<uint8_t>& b, size_t& p) {   // 0x44d4b0 → 0x54a970
    if (p + 2 > b.size()) throw 0;
    const int v = int16_t(uint16_t(b[p] << 8 | b[p + 1]));
    p += 2;
    return v;
}
int be32(const std::vector<uint8_t>& b, size_t& p) {   // 0x44d4d0 → 0x54aa50
    if (p + 4 > b.size()) throw 0;
    const int v = int(uint32_t(b[p]) << 24 | uint32_t(b[p + 1]) << 16 | uint32_t(b[p + 2]) << 8 | b[p + 3]);
    p += 4;
    return v;
}

} // namespace

std::optional<ShieldFlashHull> parse_shield_hull(const std::vector<uint8_t>& sld, const formats::Lwo& shield) {
    ShieldFlashHull h;
    try {
        size_t p = 0;
        const int points = be16(sld, p);
        if (points != int(shield.points.size())) return std::nullopt;   // 0x50f337
        h.point_polys.resize(size_t(points));
        for (auto& l : h.point_polys) {
            const int n = be32(sld, p);
            for (int i = 0; i < n; ++i) {
                const int poly = be16(sld, p);
                if (poly < 0 || size_t(poly) >= shield.polys.size()) return std::nullopt;   // port: index outside the hull
                l.push_back(int16_t(poly));
            }
        }
    } catch (int) { return std::nullopt; }
    for (const auto& pl : shield.polys) h.poly_points.push_back(pl.verts);
    h.intensity.assign(shield.points.size(), 0.f);
    h.poly_refs.assign(shield.polys.size(), 0);      // 0x50f3a5
    h.poly_hidden.assign(shield.polys.size(), true);  // 0x50f3b2
    return h;
}

void shield_flash_add(ShieldFlashHull& h, int poly) {
    ShieldFlashHull::Flash f;
    f.poly = poly;
    f.point_on.assign(h.intensity.size(), 0);   // 0x50f0e6 (point count +0x36), zeroed
    f.poly_count.assign(h.poly_refs.size(), 0);  // 0x50f11c (polygon count +0x34), zeroed
    h.flashes.push_front(std::move(f));
}

void shield_flash_step(ShieldFlashHull& h, int frame_ms, uint32_t& rng) {
    for (auto it = h.flashes.begin(); it != h.flashes.end();) {
        auto& f = *it;
        f.elapsed += frame_ms;   // 0x50e941: [0x5fa1a8]
        if (f.elapsed >= f.next) {
            f.next += f.interval;
            Ctx c{h, f, rng};
            if (f.step < f.spread) c.spread(f.poly, f.step, f.spread, 0.75f, 0.75f);   // 0x50e98b
            else c.fade_deep(f.spread, f.poly, float(0.25 / double(f.spread)));      // 0x50e9a1 / 0x50e9af
            ++f.step;
            if (f.active == 0) { it = h.flashes.erase(it); continue; }               // 0x50e9c4
        }
        if (f.slow_at != 0 && f.elapsed >= f.slow_at) { f.interval = f.interval * 4 / 3; f.slow_at = 0; }   // 0x50ea68
        ++it;
    }
}

} // namespace sfa::game
