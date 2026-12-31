#pragma once
// Surface light of the original rasteriser 0x582170: brightness and light colour (blend tables T1/T2).
#include <array>
#include <cstdint>
#include <vector>

namespace sfa::render {

using LightVec = std::array<float, 3>;

// Entry of the light list [0x615540] (created by 0x582510), in object coordinates (0x5826c0).
struct Light {
    bool on = true;           // +0x40 Bit 0
    bool point = false;       // +0x40 Bit 2
    LightVec dir{0, 0, 1};    // directional light: +0x24 (points towards the light, = −position normalised)
    LightVec pos{0, 0, 0};    // point light: +0x18
    int range = 0x100;        // +0x38, square +0x3c (0x582880)
    float strength = 0;       // +0x34, [0, 1]
    uint8_t color = 0;        // +0x30 colour byte (palette index, 0 = no colour; 0x582620)
};

struct LightSet {
    float ambient = 0;        // [0x615548]
    bool specular = false;    // gloss at [0x5d40b8]
    std::vector<Light> lights;   // colour blending in array order = list order [0x615540] (0x582510 inserts new lights at the front); the space light has no colour byte
    const uint8_t* t1 = nullptr; // table T1 (0x6336d0, 256 × 256) and T2 (0x61b6d0, blend table); no light colour without both
    const uint8_t* t2 = nullptr;
};

// Brightness L for point p with normal n, eye eye, diffuse factor k and gloss factor g (0x582170), clamped to [0; 1.99998].
// color (if set and T1/T2 present): light colour [0x660544]; ambient C = T1[[0x615544]·256 + (ambient·65536 >> 9)] ([0x615544]
// stays 0: setter 0x5826b0 has no callers), per light with colour byte ≠ 0: c = T1[colour byte·256 + (clamp(i)·65536 >> 9)], C = T2[C·256 + c].
float surface_light(const LightSet& ls, const LightVec& p, const LightVec& n, const LightVec& eye, float k, float g, uint8_t* color = nullptr);

} // namespace sfa::render
