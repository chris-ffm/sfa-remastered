#pragma once
// Text output into indexed images (palette display of the original).
#include "formats/font.hpp"
#include "formats/image.hpp"

#include <array>
#include <functional>
#include <string>

namespace sfa::render {

// FON: set bits in colour `color` (palette index). Returns the width of the text.
int draw_fon(formats::Indexed& dst, const formats::FonFont& font, int x, int y, const std::string& text, uint8_t color);

// AAF: antialiasing by blending (level 1..7 of 8) background and text colour in RGB, back into the palette through
// table 0 of the .PAL file (RGB555 -> index). Glyphs are aligned to the bottom.
int draw_aaf(formats::Indexed& dst, const formats::AafFont& font, const formats::GamePalette& pal, int x, int y, const std::string& text, formats::Rgb color);

// Directly into an RGBA image (for surfaces that do not go through the palette).
int draw_aaf_rgba(formats::Rgba& dst, const formats::AafFont& font, int x, int y, const std::string& text, formats::Rgb color);
// Edge smoothing as in the original (blend table 0x54f080, applied in 0x413240): colour c5 and target D as 5-bit values, level v = 1..7:
// channel = (c5·v + D·(7 − v)) / 7 in integers, resulting colour through map (table 0 → palette). use_dst = false: D = 0 (text buffer filled with index 0),
// true: D = existing target pixel >> 3 (text directly into the button image).
int draw_aaf_mix(formats::Rgba& dst, const formats::AafFont& font, int x, int y, const std::string& text, formats::Rgb c5,
                 const std::function<formats::Rgb(int, int, int)>& map, bool use_dst);

int text_width_aaf(const formats::AafFont& font, const std::string& text);

} // namespace sfa::render
