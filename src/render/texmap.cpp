// Texture coordinates of the LightWave surfaces as in the original (0x590660 with 0x590f00/0x590fa0)
#include "render/texmap.hpp"

#include <cmath>
#include <cstring>

namespace sfa::render {
namespace {
constexpr float kPi = 3.14159274f;   // [0x5a8978] (float π as double)

// 0x590f00: angle around the axis; a = c = 0 → 0, c = 0 → a > 0 ? −π/2 : +π/2, c > 0 → −atan(a/c), c < 0 → π − atan(a/c)
float heading(float a, float c) {
    if (a == 0.f && c == 0.f) return 0.f;
    if (c == 0.f) return a > 0.f ? -kPi / 2 : kPi / 2;
    const float t = std::atan(a / c);
    return c > 0.f ? -t : kPi - t;
}

uint32_t bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
}

int texture_mapping(const formats::Surface& s) {
    if (s.ctex.rfind("Planar Image Map", 0) == 0) return 0x10;
    if (s.ctex.rfind("Cylindrical Image Map", 0) == 0) return 0x20;
    if (s.ctex.rfind("Spherical Image Map", 0) == 0) return 0x40;
    return 0;
}

bool polygon_uv(const formats::Surface& s, const formats::Lwo& m, const formats::LwoPoly& pl, std::vector<std::array<float, 2>>& uv) {
    const int map = texture_mapping(s);
    if (!map) return false;
    const int ax = s.tflags & 7;   // 1 = X, 2 = Y, otherwise Z
    const float sx = s.tsize[0], sy = s.tsize[1], sz = s.tsize[2];
    uv.assign(pl.verts.size(), {0.f, 0.f});
    for (size_t i = 0; i < pl.verts.size(); ++i) {
        const auto& pts = m.uv_points.size() == m.points.size() ? m.uv_points : m.points;
        if (pl.verts[i] >= pts.size()) return false;
        const auto& p = pts[pl.verts[i]];
        const float x = p[0] - s.tcenter[0], y = p[1] - s.tcenter[1], z = p[2] - s.tcenter[2];   // 0x5909f1–0x590a18
        float u = 0, v = 0;
        if (map == 0x10) {   // 0x590a26–0x590a72
            const float du = ax == 1 ? sz : sx, dv = ax == 2 ? sz : sy;
            if (du == 0.f || dv == 0.f) return false;
            u = (ax == 1 ? z / sz : x / sx) + 0.5f;
            v = -(ax == 2 ? z / sz : y / sy) + 0.5f;
        } else {
            // axes: X (z, x, −y), Y (−x, y, z), Z (−x, z, −y); b = coordinate along the axis (0x590a7f–0x590b9b)
            const float a = ax == 1 ? z : -x, b = ax == 1 ? x : ax == 2 ? y : z, c = ax == 1 ? -y : ax == 2 ? z : -y;
            if (map == 0x20) {   // 0x590b18–0x590b44: u = 1 − angle/2π, v = 0.5 − b/size
                const float sb = ax == 1 ? sx : ax == 2 ? sy : sz;
                if (sb == 0.f) return false;
                u = heading(a, c) * -0.159154937f + 1.f;
                v = -(b / sb) + 0.5f;
            } else {             // 0x590fa0: sphere; heading as above (a = c = 0: π), latitude atan(b / √(a² + c²)) (r = 0: ±π/2 by the sign of b)
                const float hd = a == 0.f && c == 0.f ? kPi : heading(a, c);
                const float r = std::sqrt(c * c + a * a);
                const float pt = r == 0.f ? (bits(b) <= 0x80000000u ? kPi / 2 : -kPi / 2) : std::atan(b / r);
                u = hd * -0.159154937f + 1.f;
                v = pt * -0.318309873f + 0.5f;
            }
        }
        uv[i] = {u, v};
    }
    if (map & 0x60) {   // seam (0x590c9b–0x590d40)
        const size_t n = uv.size();
        for (size_t i = 0; i < n; ++i) {
            float& ui = uv[i][0];
            float& uj = uv[i + 1 == n ? 0 : i + 1][0];
            if (ui < 1.25f || uj >= 0.5f) { if (uj >= 1.25f && ui < 0.5f) uj -= 1.f; }
            else ui -= 1.f;
        }
    }
    return true;
}

} // namespace sfa::render
