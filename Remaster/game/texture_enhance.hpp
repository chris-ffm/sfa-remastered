#pragma once
// Upgrading textures: Scale2x (invents no colours) and slight blur.
#include "formats/image.hpp"

#include <cstdint>
#include <vector>

namespace sfa::remaster {

formats::Rgba scale2x(const formats::Rgba& s);
formats::Rgba soften(const formats::Rgba& s);
// glow strength per pixel (0 = dark). In the Federation textures windows are small, compact, almost black spots on a bright hull;
// lettering is not compact, joints are long, dark areas too large. Plus the blue grids of the warp nacelles.
std::vector<uint8_t> glow_mask(const formats::Rgba& img);

} // namespace sfa::remaster
