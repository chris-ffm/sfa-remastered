#include "tga.hpp"

#include <array>

namespace sfa::remaster {

formats::Rgba read_tga(const std::vector<uint8_t>& f) {
    using formats::FormatError;
    if (f.size() < 18) throw FormatError("TGA: too short");
    const int id_len = f[0], cmap_type = f[1], type = f[2];
    const int cmap_first = f[3] | f[4] << 8, cmap_len = f[5] | f[6] << 8, cmap_bits = f[7];
    const int w = f[12] | f[13] << 8, h = f[14] | f[15] << 8, bits = f[16], desc = f[17];
    const int base = type & 7;
    if ((base != 1 && base != 2 && base != 3) || (type & ~8 & ~7) || w <= 0 || h <= 0) throw FormatError("TGA: picture type not supported");
    size_t p = 18 + size_t(id_len);

    // colour from 1–4 bytes: 15/16 bits = 5:5:5 (+1 bit alpha), 24 = BGR, 32 = BGRA
    auto color = [](const uint8_t* s, int nbits) -> std::array<uint8_t, 4> {
        switch (nbits) {
        case 8: return {s[0], s[0], s[0], 255};
        case 15:
        case 16: {
            const int v = s[0] | s[1] << 8;
            auto x = [](int c) { return uint8_t((c << 3) | (c >> 2)); };
            return {x((v >> 10) & 31), x((v >> 5) & 31), x(v & 31), uint8_t(nbits == 16 && !(v & 0x8000) ? 0 : 255)};
        }
        case 24: return {s[2], s[1], s[0], 255};
        case 32: return {s[2], s[1], s[0], s[3]};
        default: throw FormatError("TGA: colour depth not supported");
        }
    };

    std::vector<std::array<uint8_t, 4>> cmap;
    if (cmap_type == 1) {
        const size_t eb = size_t(cmap_bits + 7) / 8;
        if (p + eb * size_t(cmap_len) > f.size()) throw FormatError("TGA: palette truncated");
        for (int i = 0; i < cmap_len; ++i) cmap.push_back(color(&f[p + eb * size_t(i)], cmap_bits));
        p += eb * size_t(cmap_len);
    }
    if (base == 1 && (cmap.empty() || bits != 8)) throw FormatError("TGA: palette picture without palette");

    const size_t bpp = size_t(bits + 7) / 8, n = size_t(w) * size_t(h);
    auto pixel = [&](const uint8_t* s) -> std::array<uint8_t, 4> {
        if (base == 1) {
            const int i = s[0] - cmap_first;
            return i >= 0 && i < int(cmap.size()) ? cmap[size_t(i)] : std::array<uint8_t, 4>{0, 0, 0, 255};
        }
        return color(s, bits == 16 && base == 2 && (desc & 15) == 0 ? 15 : bits);
    };
    std::vector<std::array<uint8_t, 4>> px;
    px.reserve(n);
    if (type & 8) {   // RLE: header byte, bit 7 = repetition, bits 0–6 = count − 1
        while (px.size() < n) {
            if (p >= f.size()) throw FormatError("TGA: RLE data truncated");
            const int hdr = f[p++], cnt = (hdr & 127) + 1;
            if (hdr & 128) {
                if (p + bpp > f.size()) throw FormatError("TGA: RLE data truncated");
                const auto c = pixel(&f[p]);
                p += bpp;
                for (int i = 0; i < cnt && px.size() < n; ++i) px.push_back(c);
            } else {
                for (int i = 0; i < cnt && px.size() < n; ++i, p += bpp) {
                    if (p + bpp > f.size()) throw FormatError("TGA: RLE data truncated");
                    px.push_back(pixel(&f[p]));
                }
            }
        }
    } else {
        if (p + bpp * n > f.size()) throw FormatError("TGA: picture data cut off");
        for (size_t i = 0; i < n; ++i, p += bpp) px.push_back(pixel(&f[p]));
    }
    // if no alpha channel is declared (bits 0–3 of the descriptor = 0), still take the stored value for 32 bits:
    // BC textures store the glow mask there.
    formats::Rgba img{w, h, {}};
    img.data.resize(n * 4);
    const bool top_first = desc & 0x20, right_first = desc & 0x10;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int sx = right_first ? w - 1 - x : x, sy = top_first ? y : h - 1 - y;
            const auto& c = px[size_t(sy) * size_t(w) + size_t(sx)];
            for (size_t k = 0; k < 4; ++k) img.data[(size_t(y) * size_t(w) + size_t(x)) * 4 + k] = c[k];
        }
    return img;
}

} // namespace sfa::remaster
