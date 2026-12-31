#include "ship_lights.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace sfa::remaster {

Drive drive_of(const std::array<float, 3>& c) {
    if (c[0] > 1.8f * c[1] && c[0] > 2.f * c[2]) return Drive::Impulse;
    if (c[2] > 1.3f * c[0] && c[2] >= 0.95f * c[1]) return Drive::Warp;
    return Drive::None;
}

float drive_glow(float m, bool drawn) { return drawn ? 1.7f / std::max(m, 0.02f) : 2.2f / std::sqrt(std::max(m, 0.02f)); }

std::vector<Emitter> find_emitters(const std::vector<float>& verts, size_t stride, const std::vector<GlowPart>& parts, size_t limit) {
    if (verts.size() < stride * 3) return {};
    std::array<float, 3> lo{verts[0], verts[1], verts[2]}, hi = lo;
    for (size_t i = 0; i + stride <= verts.size(); i += stride)
        for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], verts[i + k]); hi[k] = std::max(hi[k], verts[i + k]); }
    const float cell = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-6f}) / 10.f;
    struct Sum { Emitter e; float weight = 0, best = 0; };
    std::map<std::array<int, 5>, Sum> cells;   // drive, main direction, cell
    auto lin = [](float v) { return std::pow(v, 2.2f); };
    for (const auto& part : parts) {
        if (!part.image && part.lumi <= 0) continue;
        for (size_t v = part.first; v + 3 <= part.first + part.count && (v + 3) * stride <= verts.size(); v += 3) {
            const float *a = &verts[v * stride], *b = a + stride, *c = b + stride;
            const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], wx = c[0] - a[0], wy = c[1] - a[1], wz = c[2] - a[2];
            const std::array<float, 3> n{uy * wz - uz * wy, uz * wx - ux * wz, ux * wy - uy * wx};
            const float area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) / 2;
            if (area <= 0) continue;
            int grid = 1;   // samples per edge: about every fourth pixel
            if (part.image) {
                const float W = float(part.image->width), H = float(part.image->height);
                const float edge = std::max({std::abs(b[6] - a[6]) * W, std::abs(c[6] - a[6]) * W, std::abs(b[7] - a[7]) * H, std::abs(c[7] - a[7]) * H});
                grid = std::clamp(int(edge / 4), 1, 16);
            }
            const float share = area / float(grid * (grid + 1) / 2);
            for (int i = 0; i < grid; ++i)
                for (int j = 0; i + j < grid; ++j) {
                    const float s = (float(i) + 1.f / 3) / float(grid), t = (float(j) + 1.f / 3) / float(grid);
                    std::array<float, 3> col = part.color;
                    float glow = 0;
                    if (part.image) {
                        const float u = a[6] + s * (b[6] - a[6]) + t * (c[6] - a[6]), w = a[7] + s * (b[7] - a[7]) + t * (c[7] - a[7]);
                        const int x = std::min(int((u - std::floor(u)) * float(part.image->width)), part.image->width - 1);
                        const int y = std::min(int((w - std::floor(w)) * float(part.image->height)), part.image->height - 1);
                        const uint8_t* px = &part.image->data[(size_t(y) * size_t(part.image->width) + size_t(x)) * 4];
                        for (size_t k = 0; k < 3; ++k) col[k] = float(px[k]) / 255.f;
                        glow = float(px[3]) / 255.f;
                    }
                    for (float& x : col) x = lin(x);
                    glow = glow * drive_glow(std::max({col[0], col[1], col[2]}), part.drawn) + part.lumi;
                    const Drive d = drive_of(col);
                    const float power = std::max({col[0], col[1], col[2]}) * glow * share;
                    if (d == Drive::None || power <= 0) continue;
                    std::array<float, 3> p{};
                    std::array<int, 5> key{int(d), 0, 0, 0, 0};
                    size_t axis = 0;
                    for (size_t k = 0; k < 3; ++k) {
                        p[k] = a[k] + s * (b[k] - a[k]) + t * (c[k] - a[k]);
                        key[2 + k] = int(std::floor((p[k] - lo[k]) / cell));
                        if (std::abs(a[3 + k]) > std::abs(a[3 + axis])) axis = k;
                    }
                    key[1] = int(axis) * 2 + (a[3 + axis] < 0 ? 1 : 0);
                    Sum& sum = cells[key];
                    sum.e.drive = d;
                    sum.e.area += share;
                    sum.weight += power;
                    for (size_t k = 0; k < 3; ++k) { sum.e.pos[k] += p[k] * power; sum.e.normal[k] += a[3 + k] * power; sum.e.flux[k] += col[k] * glow * share; }
                    if (power > sum.best) { sum.best = power; sum.e.vertex = v; }
                }
        }
    }
    std::vector<std::pair<float, Emitter>> found;
    for (auto& [key, s] : cells) {
        for (float& x : s.e.pos) x /= s.weight;
        const auto& n = s.e.normal;
        const float l = std::max(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1e-9f);
        for (float& x : s.e.normal) x /= l;
        found.emplace_back(-s.weight, s.e);
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    std::vector<Emitter> out;
    for (const auto& [w, e] : found) if (out.size() < limit && w < 0.01f * found[0].first) out.push_back(e);
    return out;
}

Levels ease(const Levels& now, const ShipPower& p, float seconds) {
    Levels to{0.6f + 1.0f * std::clamp(p.throttle, 0.f, 1.f), p.warp ? 2.4f : 0.8f, 1};
    if (p.disabled) to = {0.12f, 0.12f, 0.6f};
    const float k = 1 - std::exp(-std::max(seconds, 0.f) / 0.35f);
    return {now.impulse + (to.impulse - now.impulse) * k, now.warp + (to.warp - now.warp) * k, now.windows + (to.windows - now.windows) * k};
}

Levels flicker(const Levels& l, const ShipPower& p, uint32_t now_ms, uint32_t seed) {
    auto noise = [&](uint32_t salt, uint32_t step_ms) {   // 0 … 1, changes every step_ms
        uint32_t h = (now_ms / step_ms * 2654435761u) ^ (seed * 40503u + salt * 73856093u);
        h = (h ^ (h >> 15)) * 2246822519u;
        return float((h ^ (h >> 13)) & 0xffffu) / 65535.f;
    };
    auto damaged = [&](float level, float health, uint32_t salt) {
        if (health <= 0) return 0.f;
        if (health >= 0.5f && !p.dying) return level;
        const float bad = p.dying ? 0.85f : 1 - health / 0.5f;   // how often the light drops out
        return noise(salt, 700) < 0.25f + bad && noise(salt + 7, 60) < 0.25f + 0.5f * bad ? level * 0.15f : level;
    };
    return {damaged(l.impulse, p.impulse_health, 1), damaged(l.warp, p.warp_health, 2), p.dying && noise(3, 80) < 0.5f ? 0.1f : l.windows};
}

} // namespace sfa::remaster
