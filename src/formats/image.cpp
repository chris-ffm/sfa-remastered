#include "formats/image.hpp"

#include <cstdlib>
#include <algorithm>
#include <climits>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <zlib.h>

namespace sfa::formats {

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw FormatError("cannot open " + path);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

void write_file(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream out(path, std::ios::binary);
    if (!out) throw FormatError("cannot open " + path + " for writing");
    out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
}

Indexed read_pcx(const std::vector<uint8_t>& f) {
    if (f.size() < 128 || f[0] != 0x0A) throw FormatError("not a PCX");
    auto u16 = [&](size_t o) { return int(f[o] | f[o + 1] << 8); };
    const int bpp = f[3], planes = f[65];
    const int w = u16(8) - u16(4) + 1, h = u16(10) - u16(6) + 1;
    const int bpl = u16(66);   // bytes per line and plane
    if (bpp != 8 || planes != 1) throw FormatError("only 8 bits, 1 plane supported");
    if (w <= 0 || h <= 0 || bpl < w) throw FormatError("PCX: invalid size");
    Indexed img;
    img.width = w; img.height = h;
    img.pixels.assign(size_t(w) * size_t(h), 0);
    size_t p = 128;
    std::vector<uint8_t> line(static_cast<size_t>(bpl), uint8_t(0));
    for (int y = 0; y < h; ++y) {
        size_t x = 0;
        while (x < size_t(bpl)) {
            if (p >= f.size()) throw FormatError("PCX: end of data");
            uint8_t b = f[p++];
            int run = 1;
            if ((b & 0xC0) == 0xC0) { run = b & 0x3F; if (p >= f.size()) throw FormatError("PCX: end of data"); b = f[p++]; }
            for (int k = 0; k < run && x < size_t(bpl); ++k) line[x++] = b;
        }
        std::memcpy(&img.pixels[size_t(y) * size_t(w)], line.data(), size_t(w));
    }
    if (f.size() >= p + 769 && f[f.size() - 769] == 0x0C) {
        const uint8_t* q = &f[f.size() - 768];
        for (int i = 0; i < 256; ++i) img.palette[size_t(i)] = {q[i * 3], q[i * 3 + 1], q[i * 3 + 2]};
        img.has_palette = true;
    }
    return img;
}

GamePalette read_pal(const std::vector<uint8_t>& f) {
    if (f.size() < 768) throw FormatError("PAL too short");
    GamePalette g;
    for (int i = 0; i < 256; ++i)
        g.palette[size_t(i)] = {uint8_t(f[size_t(i) * 3] << 2 | f[size_t(i) * 3] >> 4),
                                uint8_t(f[size_t(i) * 3 + 1] << 2 | f[size_t(i) * 3 + 1] >> 4),
                                uint8_t(f[size_t(i) * 3 + 2] << 2 | f[size_t(i) * 3 + 2] >> 4)};
    g.tables.assign(f.begin() + 768, f.end());
    for (size_t i = 0; i < 256; ++i) g.valid[i] = f[i * 3] <= 0x3f && f[i * 3 + 1] <= 0x3f && f[i * 3 + 2] <= 0x3f;
    return g;
}

GamePalette derive_palette_tables(const Palette& rgb8, const GamePalette* base, const std::array<bool, 256>* keep) {
    GamePalette g;
    const bool has_base = base && base->tables.size() == 32768 + 4 + 3 * 65536;
    auto kept = [&](int i) { return keep && (*keep)[size_t(i)]; };
    for (size_t i = 0; i < 256; ++i) {   // 0x54f7c5: value >> 2 into palette 0x5d0d98; displayed like the other 6-bit palettes
        if (kept(int(i))) { if (base) g.palette[i] = base->palette[i]; continue; }   // 0x54f4d6: entry skipped (invalid), palette unchanged
        g.valid[i] = 1;                                                                   // 0x54f7fa
        auto six = [](uint8_t v) { const int c = v >> 2; return uint8_t(c << 2 | c >> 4); };
        g.palette[i] = {six(rgb8[i].r), six(rgb8[i].g), six(rgb8[i].b)};
    }
    g.tables.assign(32768 + 4 + 3 * 65536, 0);
    if (has_base)
        std::copy(base->tables.begin() + 32768 + 4 + 65536, base->tables.end(), g.tables.begin() + 32768 + 4 + 65536);
    // Table 0: inverse colour map after Spencer Thomas (0x54f430/0x54fa40/0x54fcd0), cells 8 wide (32 levels), cell centre = 8·cell + 4.
    // Quirk of the original: the initial distance within the own cell is weighted (r²/9 + g²/36 + b², 0x54f597–0x54f5d3), the increments
    // are not; so each colour gets a fixed surcharge. Computed equivalently here as an exhaustive search, a tie keeps the smaller index
    // (strict comparison 0x54fdc3). Checked against the runtime state of the original: 32768 of 32768 entries equal (main.gfx palette).
    std::vector<int32_t> best(32768, INT32_MAX);
    for (int i = 0; i < 256; ++i) {
        if (kept(i)) continue;
        const int r = rgb8[size_t(i)].r, gr = rgb8[size_t(i)].g, b = rgb8[size_t(i)].b;
        const int rd = r - ((r >> 3) * 8 + 4), gd = gr - ((gr >> 3) * 8 + 4), bd = b - ((b >> 3) * 8 + 4);
        const int extra = rd * rd / 9 + gd * gd / 36 + bd * bd - (rd * rd + gd * gd + bd * bd);
        for (int k = 0; k < 32768; ++k) {
            const int dr = ((k >> 10) & 31) * 8 + 4 - r, dg = ((k >> 5) & 31) * 8 + 4 - gr, db = (k & 31) * 8 + 4 - b;
            const int d = dr * dr + dg * dg + db * db + extra;
            if (d < best[size_t(k)]) { best[size_t(k)] = d; g.tables[size_t(k)] = uint8_t(i); }
        }
    }
    g.tables[32768] = 'C'; g.tables[32769] = 'W'; g.tables[32770] = 'E'; g.tables[32771] = 'N';
    // Table 1 (0x54f834–0x54f962), colour as 5 bits (6-bit value >> 1): level s < 128 towards black, 128 + s towards white
    uint8_t* t1 = g.tables.data() + 32768 + 4;
    for (int i = 0; i < 256; ++i) {
        if (kept(i)) {   // 0x54f838: row rebuilt only for entries with flag 0x6436d0; protected ones keep the old content
            if (has_base) std::copy_n(base->tables.begin() + 32768 + 4 + i * 256, 256, t1 + i * 256);
            continue;
        }
        const int R = rgb8[size_t(i)].r >> 3, G = rgb8[size_t(i)].g >> 3, B = rgb8[size_t(i)].b >> 3;
        for (int s = 0; s < 128; ++s) {
            t1[i * 256 + s] = g.tables[size_t((R * s >> 7) << 10 | (G * s >> 7) << 5 | (B * s >> 7))];
            t1[i * 256 + 128 + s] = g.tables[size_t((R + ((31 - R) * s >> 7)) << 10 | (G + ((31 - G) * s >> 7)) << 5 | (B + ((31 - B) * s >> 7)))];
        }
    }
    return g;
}

std::array<uint8_t, 256> palette_remap(const Palette& own, const std::vector<uint8_t>& tables) {
    std::array<uint8_t, 256> map{};
    if (tables.size() < 32768) { for (int i = 0; i < 256; ++i) map[size_t(i)] = uint8_t(i); return map; }
    for (int i = 1; i < 256; ++i) {
        const Rgb c = own[size_t(i)];
        map[size_t(i)] = tables[size_t((c.r >> 3) << 10 | (c.g >> 3) << 5 | (c.b >> 3))];
    }
    return map;
}

Indexed scale_indexed(const Indexed& img, int w, int h) {
    if (w == img.width && h == img.height) return img;   // 0x5476d6–0x5476f8: width and height equal → block copy
    Indexed o = img;
    o.width = std::max(0, w); o.height = std::max(0, h);
    o.pixels.assign(size_t(o.width) * size_t(o.height), 0);
    if (img.width <= 0 || img.height <= 0 || o.width == 0 || o.height == 0) return o;
    const int64_t sx = (int64_t(img.width) << 16) / o.width, sy = (int64_t(img.height) << 16) / o.height;   // 0x547703–0x547717 (idiv)
    for (int y = 0; y < o.height; ++y) {
        const int ry = int((sy * y) >> 16);   // integer rows + carry from the fraction (0x547797–0x5477ad, 0x54781d–0x547850)
        for (int x = 0; x < o.width; ++x) {
            const int rx = int((sx * x) >> 16);   // 0x54776d–0x54778d
            if (rx < img.width && ry < img.height) o.pixels[size_t(y) * size_t(o.width) + size_t(x)] = img.pixels[size_t(ry) * size_t(img.width) + size_t(rx)];
        }
    }
    return o;
}

Rgba to_rgba(const Indexed& img, const Palette* pal, int transparent) {
    Rgba o;
    o.width = img.width; o.height = img.height;
    o.data.resize(size_t(o.width) * size_t(o.height) * 4);
    const Palette& P = pal ? *pal : img.palette;
    for (size_t i = 0; i < img.pixels.size(); ++i) {
        const Rgb c = P[img.pixels[i]];
        o.data[i * 4] = c.r; o.data[i * 4 + 1] = c.g; o.data[i * 4 + 2] = c.b;
        o.data[i * 4 + 3] = (int(img.pixels[i]) == transparent) ? 0 : 255;
    }
    return o;
}

namespace {
uint32_t crc32(const uint8_t* d, size_t n, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; }
        init = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ d[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}
void be32(std::vector<uint8_t>& v, uint32_t x) { for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s)); }
void chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    be32(out, uint32_t(data.size()));
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    out.insert(out.end(), body.begin(), body.end());
    be32(out, crc32(body.data(), body.size()));
}
}

std::vector<uint8_t> write_png(const Rgba& img) {
    std::vector<uint8_t> raw;
    const size_t stride = size_t(img.width) * 4;
    for (int y = 0; y < img.height; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), img.data.begin() + long(size_t(y) * stride), img.data.begin() + long(size_t(y + 1) * stride));
    }
    std::vector<uint8_t> z(size_t(compressBound(uLong(raw.size()))));
    uLongf compressed_size = uLongf(z.size());
    const int result = compress2(z.data(), &compressed_size, raw.data(), uLong(raw.size()), Z_BEST_COMPRESSION);
    if (result != Z_OK) throw FormatError("PNG: zlib compression failed");
    z.resize(size_t(compressed_size));
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    be32(ihdr, uint32_t(img.width)); be32(ihdr, uint32_t(img.height));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

Rgba read_png(const std::vector<uint8_t>& d) {
    auto u32 = [&](size_t p) { return uint32_t(d[p]) << 24 | uint32_t(d[p + 1]) << 16 | uint32_t(d[p + 2]) << 8 | d[p + 3]; };
    if (d.size() < 33 || u32(0) != 0x89504e47 || d[24] != 8 || (d[25] != 2 && d[25] != 6) || d[28]) throw FormatError("PNG: only 8-bit RGB/RGBA without interlacing");
    Rgba img{int(u32(16)), int(u32(20)), {}};
    if (img.width < 1 || img.height < 1 || img.width > 16384 || img.height > 16384) throw FormatError("PNG: invalid size");
    std::vector<uint8_t> z;
    for (size_t p = 8; p + 12 <= d.size();) {
        const size_t n = u32(p);
        if (n > d.size() - p - 12) throw FormatError("PNG: chunk too long");
        if (u32(p + 4) == 0x49444154) z.insert(z.end(), d.begin() + long(p + 8), d.begin() + long(p + 8 + n));   // IDAT
        p += n + 12;
    }
    const size_t bpp = d[25] == 6 ? 4 : 3, stride = size_t(img.width) * bpp;
    std::vector<uint8_t> raw((stride + 1) * size_t(img.height)), above(stride);
    uLongf size = uLongf(raw.size());
    if (uncompress(raw.data(), &size, z.data(), uLong(z.size())) != Z_OK || size != raw.size()) throw FormatError("PNG: image data damaged");
    img.data.reserve(size_t(img.width) * size_t(img.height) * 4);
    for (size_t y = 0; y < size_t(img.height); ++y) {
        uint8_t* row = &raw[y * (stride + 1) + 1];
        for (size_t x = 0; x < stride; ++x) {
            const int a = x >= bpp ? row[x - bpp] : 0, b = above[x], c = x >= bpp ? above[x - bpp] : 0;
            const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
            const int predict[5] = {0, a, b, (a + b) / 2, pa <= pb && pa <= pc ? a : pb <= pc ? b : c};
            row[x] = uint8_t(row[x] + predict[std::min<int>(row[-1], 4)]);
        }
        above.assign(row, row + stride);
        for (size_t x = 0; x < stride; x += bpp) img.data.insert(img.data.end(), {row[x], row[x + 1], row[x + 2], bpp == 4 ? row[x + 3] : uint8_t(255)});
    }
    return img;
}

} // namespace sfa::formats
