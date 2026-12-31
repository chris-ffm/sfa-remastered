#pragma once
// Fonts of the game: *.FON (bitmap, 1 bit, from the "Gnw" library) and *.AAF (antialiased, 3 bit, Fallout 2 format "AAFF").
#include "formats/image.hpp"

#include <array>
#include <vector>

namespace sfa::formats {

struct FonGlyph { uint32_t width = 0, offset = 0; };

struct FonFont {
    int height = 0, spacing = 0;
    std::vector<FonGlyph> glyphs;       // 128
    std::vector<uint8_t> bits;          // rows of (width+7)/8 bytes each, MSB on the left
    bool pixel(int ch, int x, int y) const;   // true = set
    int width(int ch) const { return ch >= 0 && size_t(ch) < glyphs.size() ? int(glyphs[size_t(ch)].width) : 0; }
};

struct AafGlyph { uint16_t width = 0, height = 0; uint32_t offset = 0; };

struct AafFont {
    int max_height = 0, h_gap = 0, space_width = 0, v_gap = 0;
    std::array<AafGlyph, 256> glyphs{};
    std::vector<uint8_t> pixels;        // values 0..7 (0 = transparent)
    int width(int ch) const { return glyphs[size_t(ch) & 255].width; }
};

// FON: 20-byte header (count, height, spacing, 2 pointers), then count*8 bytes of glyph table (width, offset), then the bits.
FonFont read_fon(const std::vector<uint8_t>& file);
AafFont read_aaf(const std::vector<uint8_t>& file);

} // namespace sfa::formats
