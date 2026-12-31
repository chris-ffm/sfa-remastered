#pragma once
// Shield flashes: shield hull ship+0x278 (constructor 0x50f1b0), one entry per shield hit (0x50f0a0), tick per frame (0x50e910).
// A hit makes the points of the hit polygon light up, spreads over the neighbour table of the .sld and fades out
// at random. While an entry lives, the list +8 is not empty; this keeps a cloaked target visible for the AI (0x4716fd).

#include "formats/lwo.hpp"

#include <cstdint>
#include <list>
#include <optional>
#include <vector>

namespace sfa::game {

struct ShieldFlashHull {
    // +0: per point the polygons that use it (first table of the .sld, 0x50f491…). The second table (+4, 0x50f50a…) is read by
    // no flash code; it is not taken over.
    std::vector<std::vector<int16_t>> point_polys;
    std::vector<std::vector<uint16_t>> poly_points;   // node +0x18: points per polygon (+0, count +0x40)
    std::vector<float> intensity;                     // node +0x24: brightness per point
    std::vector<uint8_t> poly_refs;                   // +0x10: flashes per polygon over all entries
    std::vector<bool> poly_hidden;                    // polygon flag +0x20 bit 0x40 (0x582c40 sets, 0x582c50 clears); set initially (0x50f3b2)
    struct Flash {                                    // 0x30 Byte (0x50f0bf)
        int poly = 0;                 // +0  hit polygon
        int step = 0;                 // +4  steps
        int active = 0;               // +8  polygons with lit points
        int spread = 2;               // +0xc spreading steps (0x50f15a, fixed 2)
        std::vector<uint8_t> point_on;     // +0x10 per point
        std::vector<uint8_t> poly_count;   // +0x14 per polygon
        int elapsed = 0;              // +0x20 ms
        int next = 100;               // +0x24 next step (0x50f16f)
        int slow_at = 200;            // +0x28 = 2 · +0x24 (0x50f189); then distance · 4/3 and 0
        int interval = 100;           // +0x2c step distance (0x50f176)
    };
    std::list<Flash> flashes;         // +8: newest at the front (0x50f14d)
};

// 0x50f1b0 from 0x50f2c7: <hull>.sld (big-endian: point count int16, then per point count int32 and polygons int16, twice).
// nullopt if the point count does not fit the hull (0x50f339, "Error, number of points in obj not same") or the file is too short.
std::optional<ShieldFlashHull> parse_shield_hull(const std::vector<uint8_t>& sld, const formats::Lwo& shield);

void shield_flash_add(ShieldFlashHull& h, int poly);                      // 0x50f0a0 (without the sound 0x411590)
void shield_flash_step(ShieldFlashHull& h, int frame_ms, uint32_t& rng);  // 0x50e910; rng = counter [0x5c5f2c] of 0x454090

} // namespace sfa::game
