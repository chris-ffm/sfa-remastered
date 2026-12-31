#include "formats/image.hpp"
#include "render/tiles.hpp"
#include "test.hpp"

using namespace sfa;

namespace {
int count(const std::vector<uint8_t>& m, uint8_t v) {
    int n = 0;
    for (uint8_t b : m) n += b == v;
    return n;
}
}

TEST("Tiles 0x579200: 554 × 192 → 35 × 12, rectangle /16, x0/y0 ≥ 0, x1/y1 limited to the last tile") {
    render::TileUpdate t;
    t.reset(554, 192);
    CHECK(t.cols == 35 && t.rows == 12);
    t.mark_scene(15, 15, 16, 16);                   // tiles 0–1 × 0–1
    CHECK(count(t.scene, 2) == 4 && t.scene[0] == 2 && t.scene[1] == 2 && t.scene[35] == 2 && t.scene[36] == 2);
    t.reset(554, 192);
    t.mark_scene(-40, -40, 2000, 2000);             // everything
    CHECK(count(t.scene, 2) == 35 * 12);
    t.reset(554, 192);
    t.mark_scene(-40, 0, -20, 0);                   // x1/16 = −1 < x0 = 0: nothing
    CHECK(count(t.scene, 0) == 35 * 12);
    t.mark_scene(-15, -15, -1, -1);                 // −1/16 = 0 (division towards 0): tile 0
    CHECK(count(t.scene, 2) == 1 && t.scene[0] == 2);
}

TEST("Tiles 0x579120: overlay only where the scene tile is ≤ 1") {
    render::TileUpdate t;
    t.reset(64, 32);
    t.mark_scene(0, 0, 0, 0);
    t.scene[1] = 1;
    t.mark_overlay(0, 0, 63, 0);
    CHECK(t.overlay[0] == 0 && t.overlay[1] == 2 && t.overlay[2] == 2 && t.overlay[3] == 2);
    CHECK(count(t.overlay, 2) == 3);
}

TEST("Tiles 0x579c90: a tile > 0 is cleared and counts down, so after two passes no more") {
    render::TileUpdate t;
    t.reset(40, 20);                                // 3 × 2, last column 8 px, last row 4 px wide
    formats::Rgba img;
    img.width = 40; img.height = 20;
    auto fill = [&] { img.data.assign(size_t(40 * 20 * 4), 200); };
    auto px = [&](int x, int y) { return img.data[(size_t(y) * 40 + size_t(x)) * 4]; };
    fill();
    t.mark_scene(32, 16, 39, 19);                   // tile (2, 1)
    t.mark_overlay(0, 0, 0, 0);                     // tile (0, 0)
    t.clear_pass(img);
    CHECK(px(32, 16) == 0 && px(39, 19) == 0 && px(0, 0) == 0 && px(15, 15) == 0);
    CHECK(px(16, 0) == 200 && px(31, 19) == 200 && px(16, 15) == 200);
    CHECK(img.data[3] == 200);                      // opacity stays
    CHECK(t.scene[5] == 1 && t.overlay[0] == 1);
    fill();
    t.clear_pass(img);                              // second buffer: cleared once more
    CHECK(px(32, 16) == 0 && px(0, 0) == 0 && t.scene[5] == 0 && t.overlay[0] == 0);
    fill();
    t.clear_pass(img);
    CHECK(px(32, 16) == 200 && px(0, 0) == 200);
}
