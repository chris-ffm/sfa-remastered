#include "texture_enhance.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace sfa::remaster {

// Scale2x (pixel art upscaling): only moves existing pixels along edges, invents no colours. Twice = 4×.
formats::Rgba scale2x(const formats::Rgba& s) {
    const int W = s.width, H = s.height;
    formats::Rgba o{W * 2, H * 2, std::vector<uint8_t>(size_t(W) * size_t(H) * 16)};
    auto px = [&](int x, int y) {
        x = std::clamp(x, 0, W - 1); y = std::clamp(y, 0, H - 1);
        uint32_t v; std::memcpy(&v, &s.data[(size_t(y) * size_t(W) + size_t(x)) * 4], 4); return v;
    };
    auto put = [&](int x, int y, uint32_t v) { std::memcpy(&o.data[(size_t(y) * size_t(o.width) + size_t(x)) * 4], &v, 4); };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const uint32_t B = px(x, y - 1), D = px(x - 1, y), E = px(x, y), F = px(x + 1, y), Hh = px(x, y + 1);
            uint32_t e0 = E, e1 = E, e2 = E, e3 = E;
            if (B != Hh && D != F) { e0 = D == B ? D : E; e1 = B == F ? F : E; e2 = D == Hh ? D : E; e3 = Hh == F ? F : E; }
            put(2 * x, 2 * y, e0); put(2 * x + 1, 2 * y, e1); put(2 * x, 2 * y + 1, e2); put(2 * x + 1, 2 * y + 1, e3);
        }
    return o;
}

// slight blur (binomial 1-4-6-4-1, wrapping like the texture): takes the stair steps from Scale2x, the edges stay sharper
// than with plain bilinear upscaling
formats::Rgba soften(const formats::Rgba& s) {
    const int W = s.width, H = s.height;
    const int k[5] = {1, 4, 6, 4, 1};
    formats::Rgba a = s, b = s;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int c = 0; c < 4; ++c) {
                int sum = 0;
                for (int i = -2; i <= 2; ++i) sum += k[i + 2] * s.data[(size_t(y) * size_t(W) + size_t((x + i + W) % W)) * 4 + size_t(c)];
                a.data[(size_t(y) * size_t(W) + size_t(x)) * 4 + size_t(c)] = uint8_t((sum + 8) / 16);
            }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int c = 0; c < 4; ++c) {
                int sum = 0;
                for (int i = -2; i <= 2; ++i) sum += k[i + 2] * a.data[(size_t((y + i + H) % H) * size_t(W) + size_t(x)) * 4 + size_t(c)];
                b.data[(size_t(y) * size_t(W) + size_t(x)) * 4 + size_t(c)] = uint8_t((sum + 8) / 16);
            }
    return b;
}

std::vector<uint8_t> glow_mask(const formats::Rgba& img) {
    const int W = img.width, H = img.height;
    auto lum = [&](int x, int y) {
        const uint8_t* p = &img.data[(size_t(y) * size_t(W) + size_t(x)) * 4];
        return (0.3f * p[0] + 0.59f * p[1] + 0.11f * p[2]) / 255.f;
    };
    std::vector<uint8_t> seen(size_t(W) * size_t(H));
    std::vector<int> mask(size_t(W) * size_t(H)), comp_of(size_t(W) * size_t(H), -1);
    struct Cand { std::vector<int> px; int lx, ly, hx, hy; bool ok; };
    std::vector<Cand> cands;
    for (int y0 = 0; y0 < H; ++y0)
        for (int x0 = 0; x0 < W; ++x0) {
            if (seen[size_t(y0 * W + x0)] || lum(x0, y0) >= 0.16f) continue;
            std::vector<int> comp{y0 * W + x0}, todo{y0 * W + x0};   // connected dark spot (four neighbourhood)
            seen[size_t(y0 * W + x0)] = 1;
            int lx = x0, hx = x0, ly = y0, hy = y0;
            while (!todo.empty()) {
                const int i = todo.back(); todo.pop_back();
                const int x = i % W, y = i / W;
                lx = std::min(lx, x); hx = std::max(hx, x); ly = std::min(ly, y); hy = std::max(hy, y);
                for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H || seen[size_t(ny * W + nx)] || lum(nx, ny) >= 0.16f) continue;
                    seen[size_t(ny * W + nx)] = 1;
                    comp.push_back(ny * W + nx); todo.push_back(ny * W + nx);
                }
            }
            const int bw = hx - lx + 1, bh = hy - ly + 1;
            bool ok = std::min(bw, bh) <= 5 && std::max(bw, bh) <= 24 && float(comp.size()) >= 0.7f * float(bw * bh);
            float ring = 0; int n = 0;   // the surrounding two points around the spot must be bright (hull)
            for (int y = std::max(0, ly - 2); y <= std::min(H - 1, hy + 2); ++y)
                for (int x = std::max(0, lx - 2); x <= std::min(W - 1, hx + 2); ++x)
                    if (x < lx || x > hx || y < ly || y > hy) { ring += lum(x, y); ++n; }
            ok = ok && n > 0 && ring / float(n) >= 0.5f;
            for (int i : comp) comp_of[size_t(i)] = int(cands.size());
            cands.push_back({std::move(comp), lx, ly, hx, hy, ok});
        }
    // dots and strokes next to lettering ("U.S.S.", "NCC-1701") are not windows: no rejected dark spot within three points
    for (const auto& c : cands) {
        bool ok = c.ok;
        for (int y = std::max(0, c.ly - 3); ok && y <= std::min(H - 1, c.hy + 3); ++y)
            for (int x = std::max(0, c.lx - 3); ok && x <= std::min(W - 1, c.hx + 3); ++x)
                if (const int k = comp_of[size_t(y * W + x)]; k >= 0 && !cands[size_t(k)].ok) ok = false;
        // not every light is on: a good quarter stays dark, the rest has different brightness
        const uint32_t h = (uint32_t(c.lx) * 73856093u ^ uint32_t(c.ly) * 19349663u) * 2654435761u >> 24;
        if (ok) for (int i : c.px) mask[size_t(i)] = h < 70 ? 0 : 90 + int(h - 70) * 165 / 185;
    }
    std::vector<uint8_t> r(mask.size());
    for (size_t i = 0; i < mask.size(); ++i) r[i] = uint8_t(mask[i]);
    // blue grids (warp nacelles): strongly blue points glimmer in their colour, but only as a detail of a texture (not ships painted blue)
    std::vector<size_t> blue;
    for (size_t i = 0; i < r.size(); ++i) {
        const uint8_t* p = &img.data[i * 4];
        if (p[2] >= 70 && p[2] > p[0] * 9 / 5 && p[2] > p[1] * 5 / 4) blue.push_back(i);
    }
    if (blue.size() * 3 < r.size()) for (size_t i : blue) r[i] = 110;
    return r;
}

} // namespace sfa::remaster
