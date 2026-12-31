#include "render/tiles.hpp"

#include <algorithm>

namespace sfa::render {

void TileUpdate::reset(int w, int h) {
    width = w; height = h;
    cols = (w + 15) / 16; rows = (h + 15) / 16;
    scene.assign(size_t(cols) * size_t(rows), 0);
    overlay.assign(size_t(cols) * size_t(rows), 0);
}

namespace {
struct TileRect { int c0, r0, c1, r1; };
// common start of 0x579120/0x579200 (cdq/and 0xf/sar 4 = division towards 0)
TileRect tile_rect(const TileUpdate& t, int x0, int y0, int x1, int y1) {
    TileRect r{std::max(x0, 0) / 16, std::max(y0, 0) / 16, x1 / 16, y1 / 16};
    if (r.c1 >= t.cols) r.c1 = t.cols - 1;
    if (r.r1 >= t.rows) r.r1 = t.rows - 1;
    return r;
}
}

void TileUpdate::mark_scene(int x0, int y0, int x1, int y1) {
    const TileRect r = tile_rect(*this, x0, y0, x1, y1);
    for (int y = r.r0; y <= r.r1; ++y)
        for (int x = r.c0; x <= r.c1; ++x) scene[size_t(y * cols + x)] = 2;
}

void TileUpdate::mark_overlay(int x0, int y0, int x1, int y1) {
    const TileRect r = tile_rect(*this, x0, y0, x1, y1);
    for (int y = r.r0; y <= r.r1; ++y)
        for (int x = r.c0; x <= r.c1; ++x)
            if (scene[size_t(y * cols + x)] <= 1) overlay[size_t(y * cols + x)] = 2;
}

void TileUpdate::clear_pass(formats::Rgba& img, formats::Rgb fill) {
    // In 0x579da0/0x579f10 contiguous runs are cleared as one rectangle, clamped to the surface on the right/bottom; equivalent per tile
    for (std::vector<uint8_t>* map : {&overlay, &scene})
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                uint8_t& n = (*map)[size_t(r * cols + c)];
                if (n == 0) continue;
                --n;
                for (int y = r * 16; y < std::min(r * 16 + 16, std::min(height, img.height)); ++y)
                    for (int x = c * 16; x < std::min(c * 16 + 16, std::min(width, img.width)); ++x) {
                        uint8_t* d = &img.data[(size_t(y) * size_t(img.width) + size_t(x)) * 4];
                        d[0] = fill.r; d[1] = fill.g; d[2] = fill.b;
                    }
            }
}

} // namespace sfa::render
