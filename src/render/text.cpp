#include "render/text.hpp"

namespace sfa::render {

using namespace formats;

int draw_fon(Indexed& dst, const FonFont& font, int x, int y, const std::string& text, uint8_t color) {
    int cx = x;
    for (unsigned char ch : text) {
        const int w = font.width(ch);
        for (int gy = 0; gy < font.height; ++gy)
            for (int gx = 0; gx < w; ++gx)
                if (font.pixel(ch, gx, gy)) {
                    int px = cx + gx, py = y + gy;
                    if (px >= 0 && px < dst.width && py >= 0 && py < dst.height) dst.pixels[size_t(py) * size_t(dst.width) + size_t(px)] = color;
                }
        cx += w + font.spacing;
    }
    return cx - x;
}

int text_width_aaf(const AafFont& font, const std::string& text) {
    int w = 0;
    for (unsigned char ch : text) w += (ch == ' ' ? font.space_width : font.width(ch)) + font.h_gap;
    return w;
}

int draw_aaf(Indexed& dst, const AafFont& font, const GamePalette& pal, int x, int y, const std::string& text, Rgb color) {
    int cx = x;
    for (unsigned char ch : text) {
        if (ch == ' ') { cx += font.space_width + font.h_gap; continue; }
        const AafGlyph& g = font.glyphs[ch];
        const int top = y + font.max_height - g.height;
        for (int gy = 0; gy < g.height; ++gy)
            for (int gx = 0; gx < g.width; ++gx) {
                size_t o = g.offset + size_t(gy) * g.width + size_t(gx);
                if (o >= font.pixels.size()) continue;
                int v = font.pixels[o];
                if (v == 0) continue;
                int px = cx + gx, py = top + gy;
                if (px < 0 || px >= dst.width || py < 0 || py >= dst.height) continue;
                uint8_t& d = dst.pixels[size_t(py) * size_t(dst.width) + size_t(px)];
                if (v > 7) continue;
                const Rgb bg = pal.palette[d];   // blending like 0x54f080 in 5 bits: (colour·v + target·(7 − v)) / 7
                auto mix = [&](int a, int b) { return ((b >> 3) * v + (a >> 3) * (7 - v)) / 7; };
                const int r = mix(bg.r, color.r), gg = mix(bg.g, color.g), b = mix(bg.b, color.b);
                const size_t key = size_t(r << 10 | gg << 5 | b);
                d = pal.tables.size() >= 32768 ? pal.tables[key] : d;
            }
        cx += g.width + font.h_gap;
    }
    return cx - x;
}

int draw_aaf_rgba(Rgba& dst, const AafFont& font, int x, int y, const std::string& text, Rgb color) {
    int cx = x;
    for (unsigned char ch : text) {
        if (ch == ' ') { cx += font.space_width + font.h_gap; continue; }
        const AafGlyph& g = font.glyphs[ch];
        const int top = y + font.max_height - g.height;
        for (int gy = 0; gy < g.height; ++gy)
            for (int gx = 0; gx < g.width; ++gx) {
                size_t o = g.offset + size_t(gy) * g.width + size_t(gx);
                if (o >= font.pixels.size()) continue;
                int v = font.pixels[o];
                if (v == 0) continue;
                int px = cx + gx, py = top + gy;
                if (px < 0 || px >= dst.width || py < 0 || py >= dst.height) continue;
                uint8_t* d = &dst.data[(size_t(py) * size_t(dst.width) + size_t(px)) * 4];
                d[0] = uint8_t((d[0] * (8 - v) + color.r * v) / 8);
                d[1] = uint8_t((d[1] * (8 - v) + color.g * v) / 8);
                d[2] = uint8_t((d[2] * (8 - v) + color.b * v) / 8);
            }
        cx += g.width + font.h_gap;
    }
    return cx - x;
}

int draw_aaf_mix(Rgba& dst, const AafFont& font, int x, int y, const std::string& text, Rgb c5,
                 const std::function<Rgb(int, int, int)>& map, bool use_dst) {
    std::array<Rgb, 8> fixed{};   // target black: one fixed colour per level
    if (!use_dst) for (int v = 1; v < 8; ++v) fixed[size_t(v)] = map(c5.r * v / 7, c5.g * v / 7, c5.b * v / 7);
    int cx = x;
    for (unsigned char ch : text) {
        if (ch == ' ') { cx += font.space_width + font.h_gap; continue; }
        const AafGlyph& g = font.glyphs[ch];
        const int top = y + font.max_height - g.height;
        for (int gy = 0; gy < g.height; ++gy)
            for (int gx = 0; gx < g.width; ++gx) {
                const size_t o = g.offset + size_t(gy) * g.width + size_t(gx);
                if (o >= font.pixels.size()) continue;
                const int v = font.pixels[o];
                if (v <= 0 || v > 7) continue;
                const int px = cx + gx, py = top + gy;
                if (px < 0 || px >= dst.width || py < 0 || py >= dst.height) continue;
                uint8_t* d = &dst.data[(size_t(py) * size_t(dst.width) + size_t(px)) * 4];
                Rgb out = fixed[size_t(v)];
                if (use_dst)
                    out = map((c5.r * v + (d[0] >> 3) * (7 - v)) / 7, (c5.g * v + (d[1] >> 3) * (7 - v)) / 7, (c5.b * v + (d[2] >> 3) * (7 - v)) / 7);
                d[0] = out.r; d[1] = out.g; d[2] = out.b;
            }
        cx += g.width + font.h_gap;
    }
    return cx - x;
}

} // namespace sfa::render
