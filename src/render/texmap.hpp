// Texture coordinates of the LightWave surfaces as in the original (load function 0x590660, per vertex)
#pragma once
#include "formats/lwo.hpp"

#include <array>
#include <vector>

namespace sfa::render {

// mapping kind from CTEX (0x590154–0x5902ad: bits in surface +0x5c): planar 0x10, cylinder 0x20, sphere 0x40, otherwise 0
int texture_mapping(const formats::Surface& s);

// u/v (0..1 per image width/height, v downwards) per vertex of a face; false without a mapping or for size 0.
// Cylinder/sphere: seam like 0x590c9b–0x590d40 (consecutive corners above 1.25 and below 0.5: reduce the large one by 1).
bool polygon_uv(const formats::Surface& s, const formats::Lwo& m, const formats::LwoPoly& pl, std::vector<std::array<float, 2>>& uv);

} // namespace sfa::render
