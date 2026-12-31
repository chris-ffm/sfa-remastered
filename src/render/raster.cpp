#include "render/raster.hpp"
#include "render/texmap.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace sfa::render {

using formats::Indexed;
using formats::Lwo;
using formats::Rgba;
using formats::Surface;

namespace {
struct V3 { float x, y, z; };
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 mul(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 norm(V3 a) { float l = std::sqrt(dot(a, a)); return l > 0 ? mul(a, 1 / l) : a; }

}

Rgba render_lwo(const Lwo& m, const View& v, const TextureLookup& tex) {
    Rgba img;
    img.width = v.width; img.height = v.height;
    img.data.assign(size_t(v.width) * size_t(v.height) * 4, 0);
    for (size_t i = 0; i < img.data.size(); i += 4) { img.data[i] = 12; img.data[i + 1] = 12; img.data[i + 2] = 24; img.data[i + 3] = 255; }
    if (m.points.empty()) return img;
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto& p : m.points) { lo = {std::min(lo.x, p[0]), std::min(lo.y, p[1]), std::min(lo.z, p[2])}; hi = {std::max(hi.x, p[0]), std::max(hi.y, p[1]), std::max(hi.z, p[2])}; }
    V3 c{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2};
    float r = 0;
    for (auto& p : m.points) r = std::max(r, std::sqrt(dot(sub({p[0], p[1], p[2]}, c), sub({p[0], p[1], p[2]}, c))));
    if (r <= 0) r = 1;
    const float cy = std::cos(v.yaw), sy = std::sin(v.yaw), cp = std::cos(v.pitch), sp = std::sin(v.pitch);
    const float scale = v.fov_fill * float(std::min(v.width, v.height)) / (2 * r);
    std::vector<V3> obj(m.points.size()), pts(m.points.size()), cam(m.points.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        obj[i] = {m.points[i][0], m.points[i][1], m.points[i][2]};
        V3 q = sub(obj[i], c);
        q.y = -q.y;   // LightWave: y up
        float x = q.x * cy + q.z * sy, z = -q.x * sy + q.z * cy;
        float y = q.y * cp - z * sp; z = q.y * sp + z * cp;
        cam[i] = {x, y, z};
        pts[i] = {float(v.width) / 2 + x * scale, float(v.height) / 2 + y * scale, z};
    }
    // surfaces per polygon
    auto surf_of = [&](const formats::LwoPoly& pl) -> const Surface* {
        if (pl.surface < 0 || size_t(pl.surface) >= m.surface_names.size()) return nullptr;
        const std::string& nm = m.surface_names[size_t(pl.surface)];
        size_t k = size_t(pl.surface) < m.surfaces.size() && m.surfaces[size_t(pl.surface)].name == nm ? size_t(pl.surface) : 0;
        for (; k < m.surfaces.size(); ++k) if (m.surfaces[k].name == nm) return &m.surfaces[k];
        return nullptr;
    };
    // face normals (camera space) and smoothed corner normals
    struct PolyN { V3 face; std::vector<V3> corner; };
    std::vector<PolyN> pn(m.polys.size());
    std::vector<std::vector<size_t>> vert_polys(m.points.size());
    for (size_t i = 0; i < m.polys.size(); ++i) {
        const auto& pl = m.polys[i];
        if (pl.verts.size() >= 3 && pl.verts[0] < cam.size() && pl.verts[1] < cam.size() && pl.verts[2] < cam.size())
            pn[i].face = norm(cross(sub(cam[pl.verts[1]], cam[pl.verts[0]]), sub(cam[pl.verts[2]], cam[pl.verts[0]])));
        for (uint16_t vi : pl.verts) if (vi < vert_polys.size()) vert_polys[vi].push_back(i);
    }
    for (size_t i = 0; i < m.polys.size(); ++i) {
        const auto& pl = m.polys[i];
        const Surface* s = surf_of(pl);
        const bool smooth = s && (s->flags & 4) && s->smooth > 0;
        const float cosmax = smooth ? std::cos(s->smooth) : 1.f;
        for (uint16_t vi : pl.verts) {
            V3 n = pn[i].face;
            if (smooth && vi < vert_polys.size())
                for (size_t j : vert_polys[vi]) if (j != i && dot(pn[j].face, pn[i].face) >= cosmax) n = add(n, pn[j].face);
            pn[i].corner.push_back(norm(n));
        }
    }
    std::vector<float> zbuf(size_t(v.width) * size_t(v.height), std::numeric_limits<float>::max());
    const V3 light = norm({-0.4f, -0.6f, -0.7f});
    auto shade = [&](V3 n) { return std::max(0.2f, std::fabs(dot(n, light))); };
    std::vector<std::array<float, 2>> uv;
    for (size_t pi = 0; pi < m.polys.size(); ++pi) {
        const auto& pl = m.polys[pi];
        if (pl.verts.size() < 3) continue;
        const Surface* s = surf_of(pl);
        std::array<uint8_t, 3> col = s ? s->color : std::array<uint8_t, 3>{190, 190, 190};
        const Indexed* timg = nullptr;
        if (s && tex && s->ctex.size() && !s->texture_base().empty()) timg = tex(s->texture_base());
        if (timg && !polygon_uv(*s, m, pl, uv)) timg = nullptr;   // u/v per corner like the original (0x590660)
        for (size_t k = 1; k + 1 < pl.verts.size(); ++k) {
            const size_t ci[3] = {0, k, k + 1};
            uint16_t id[3] = {pl.verts[0], pl.verts[k], pl.verts[k + 1]};
            if (id[0] >= pts.size() || id[1] >= pts.size() || id[2] >= pts.size()) continue;
            V3 a = pts[id[0]], b = pts[id[1]], d = pts[id[2]];
            float l[3] = {shade(pn[pi].corner[ci[0]]), shade(pn[pi].corner[ci[1]]), shade(pn[pi].corner[ci[2]])};
            int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, d.x})))), x1 = std::min(v.width - 1, int(std::ceil(std::max({a.x, b.x, d.x}))));
            int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, d.y})))), y1 = std::min(v.height - 1, int(std::ceil(std::max({a.y, b.y, d.y}))));
            float den = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
            if (std::fabs(den) < 1e-9f) continue;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    float l1 = ((b.y - d.y) * (px - d.x) + (d.x - b.x) * (py - d.y)) / den;
                    float l2 = ((d.y - a.y) * (px - d.x) + (a.x - d.x) * (py - d.y)) / den;
                    float l3 = 1 - l1 - l2;
                    if (l1 < 0 || l2 < 0 || l3 < 0) continue;
                    float z = l1 * a.z + l2 * b.z + l3 * d.z;
                    size_t idx = size_t(y) * size_t(v.width) + size_t(x);
                    if (z >= zbuf[idx]) continue;
                    zbuf[idx] = z;
                    float lam = l1 * l[0] + l2 * l[1] + l3 * l[2];
                    float cr = col[0], cg = col[1], cb = col[2];
                    if (timg) {
                        const float u = uv[0][0] * l1 + uv[k][0] * l2 + uv[k + 1][0] * l3, w = uv[0][1] * l1 + uv[k][1] * l2 + uv[k + 1][1] * l3;
                        int tx = int(std::floor(u * float(timg->width))) % timg->width, ty = int(std::floor(w * float(timg->height))) % timg->height;
                        if (tx < 0) tx += timg->width;
                        if (ty < 0) ty += timg->height;
                        const auto& pc = timg->palette[timg->pixels[size_t(ty) * size_t(timg->width) + size_t(tx)]];
                        cr = pc.r; cg = pc.g; cb = pc.b;
                    }
                    if (s && s->luminosity > 0) lam = std::min(1.5f, lam + float(s->luminosity) / 256.f);
                    img.data[idx * 4] = uint8_t(std::min(255.f, cr * lam));
                    img.data[idx * 4 + 1] = uint8_t(std::min(255.f, cg * lam));
                    img.data[idx * 4 + 2] = uint8_t(std::min(255.f, cb * lam));
                }
        }
    }
    return img;
}

} // namespace sfa::render
