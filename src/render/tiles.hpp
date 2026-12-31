#pragma once
// Tile update of the 3D surface as in the original (view [0x660548]): the image stays from frame to
// frame, only 16×16 tiles with a counter > 0 are cleared. Two counter maps: scene (+0x90, marked by 0x579200 from the 3D primitives,
// cleared with image and depth) and overlay (+0x98, marked by 0x579120 from the 2D parts above the surface, clears only the image).
// Marking sets 2, the pass 0x579c90 clears and counts down: with two frame buffers (gdb: swapped every frame) every tile is cleared in both.
#include "formats/image.hpp"

#include <cstdint>
#include <vector>

namespace sfa::render {

struct TileUpdate {
    int width = 0, height = 0;   // view +0x58/+0x5c
    int cols = 0, rows = 0;      // +0xa0/+0xa4
    std::vector<uint8_t> scene, overlay;

    void reset(int w, int h);
    // 0x579200: tiles (x0/16 … x1/16, y0/16 … y1/16) to 2; x0, y0 clamped to ≥ 0 before, x1, y1 to the last tile afterwards (division towards 0)
    void mark_scene(int x0, int y0, int x1, int y1);
    // 0x579120: the same rectangle in the overlay, but only where the scene tile is ≤ 1
    void mark_overlay(int x0, int y0, int x1, int y1);
    // 0x579c90: first the overlay (0x579cb0), then the scene (0x579e20); every tile > 0 is cleared with fill (view +0x6c) and counts down by one
    void clear_pass(formats::Rgba& img, formats::Rgb fill = {0, 0, 0});
};

} // namespace sfa::render
