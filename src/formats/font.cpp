#include "formats/font.hpp"

#include <cstring>

namespace sfa::formats {

namespace {
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
}

bool FonFont::pixel(int ch, int x, int y) const {
    if (ch < 0 || size_t(ch) >= glyphs.size()) return false;
    const FonGlyph& g = glyphs[size_t(ch)];
    if (x < 0 || x >= int(g.width) || y < 0 || y >= height) return false;
    size_t o = g.offset + size_t(y) * ((g.width + 7) / 8) + size_t(x / 8);
    return o < bits.size() && (bits[o] >> (7 - x % 8) & 1);
}

FonFont read_fon(const std::vector<uint8_t>& f) {
    if (f.size() < 20) throw FormatError("FON too short");
    FonFont o;
    const uint32_t n = le32(&f[0]);
    o.height = int(le32(&f[4]));
    o.spacing = int(le32(&f[8]));
    if (n == 0 || n > 1024 || size_t(20 + n * 8) > f.size()) throw FormatError("FON: invalid header");
    for (uint32_t k = 0; k < n; ++k) o.glyphs.push_back({le32(&f[20 + k * 8]), le32(&f[24 + k * 8])});
    o.bits.assign(f.begin() + long(20 + n * 8), f.end());
    return o;
}

AafFont read_aaf(const std::vector<uint8_t>& f) {
    if (f.size() < 12 + 256 * 8 || std::memcmp(f.data(), "AAFF", 4)) throw FormatError("not an AAF");
    AafFont o;
    o.max_height = be16(&f[4]); o.h_gap = be16(&f[6]); o.space_width = be16(&f[8]); o.v_gap = be16(&f[10]);
    for (size_t k = 0; k < 256; ++k) {
        const uint8_t* p = &f[12 + k * 8];
        o.glyphs[k] = {be16(p), be16(p + 2), be32(p + 4)};
    }
    o.pixels.assign(f.begin() + 12 + 256 * 8, f.end());
    return o;
}

} // namespace sfa::formats
