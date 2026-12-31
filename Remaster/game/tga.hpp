#pragma once
// Remaster: TGA reader (Truevision Targa) for the textures of the Bridge Commander models.
// Types 1/2/3 (palette, true colour, grey) and their RLE variants 9/10/11; 8/15/16/24/32 bits. Result RGBA8, first row at the top.
#include "formats/image.hpp"

namespace sfa::remaster {

formats::Rgba read_tga(const std::vector<uint8_t>& file);

} // namespace sfa::remaster
