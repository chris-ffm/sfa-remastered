#include "formats/flc.hpp"

#include <cstring>

namespace sfa::formats {

namespace {
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
}

Flc read_flc(std::vector<uint8_t> file) {
    if (file.size() < 128) throw FormatError("FLC too short");
    uint16_t magic = le16(&file[4]);
    if (magic != 0xAF11 && magic != 0xAF12) throw FormatError("not an FLI/FLC");
    Flc f;
    f.data = std::move(file);
    f.frames = le16(&f.data[6]);
    f.width = le16(&f.data[8]);
    f.height = le16(&f.data[10]);
    uint32_t speed = le32(&f.data[16]);
    f.speed_ms = magic == 0xAF11 ? int(speed * 1000 / 70) : int(speed);   // FLI: 1/70 s, FLC: ms
    if (f.speed_ms <= 0) f.speed_ms = 70;
    f.first_frame = 128;
    return f;
}

Flc::Player::Player(const Flc& f) : f_(f) {
    img_.width = f.width; img_.height = f.height;
    img_.pixels.assign(size_t(f.width) * size_t(f.height), 0);
    img_.has_palette = true;
    pos_ = f.first_frame;
}

void Flc::Player::rewind() { pos_ = f_.first_frame; n_ = 0; }

bool Flc::Player::next() {
    const auto& d = f_.data;
    while (pos_ + 16 <= d.size() && n_ < f_.frames + 1) {
        uint32_t size = le32(&d[pos_]);
        uint16_t type = le16(&d[pos_ + 4]);
        if (size < 16 || pos_ + size > d.size()) return false;
        if (type == 0xF1FA) {   // frame
            uint16_t chunks = le16(&d[pos_ + 6]);
            size_t p = pos_ + 16;
            for (uint16_t c = 0; c < chunks && p + 6 <= pos_ + size; ++c) {
                uint32_t cs = le32(&d[p]);
                uint16_t ct = le16(&d[p + 4]);
                if (cs < 6 || p + cs > pos_ + size) break;
                chunk(&d[p + 6], cs - 6, ct);
                p += cs;
            }
            pos_ += size;
            ++n_;
            return true;
        }
        pos_ += size;   // skip prefix/unknown chunk
    }
    return false;
}

void Flc::Player::chunk(const uint8_t* p, size_t n, uint16_t type) {
    const int W = f_.width, H = f_.height;
    auto& px = img_.pixels;
    switch (type) {
    case 4: case 11: {   // COLOR_256 (8 Bit) / COLOR_64 (6 Bit)
        const bool six = type == 11;
        size_t i = 0;
        uint16_t packets = le16(p); i = 2;
        int idx = 0;
        for (uint16_t k = 0; k < packets && i + 2 <= n; ++k) {
            idx += p[i]; int cnt = p[i + 1]; i += 2;
            if (cnt == 0) cnt = 256;
            for (int c = 0; c < cnt && i + 3 <= n; ++c, ++idx, i += 3) {
                auto sc = [&](uint8_t v) { return six ? uint8_t(v << 2 | v >> 4) : v; };
                if (idx < 256) img_.palette[size_t(idx)] = {sc(p[i]), sc(p[i + 1]), sc(p[i + 2])};
            }
        }
        break;
    }
    case 7: {   // DELTA_FLC (word oriented)
        size_t i = 0;
        uint16_t lines = le16(p); i = 2;
        int y = 0;
        while (lines && i + 2 <= n) {
            int16_t w = int16_t(le16(p + i)); i += 2;
            if (w < 0) {
                if ((uint16_t(w) & 0xC000) == 0xC000) y += -w;   // skip lines
                else if ((uint16_t(w) & 0xC000) == 0x8000 && y < H) px[size_t(y) * size_t(W) + size_t(W - 1)] = uint8_t(w & 0xFF);   // last byte of the line
                continue;
            }
            int x = 0;
            for (int pk = 0; pk < w && i + 2 <= n; ++pk) {
                x += p[i]; int8_t cnt = int8_t(p[i + 1]); i += 2;
                if (cnt >= 0) {
                    for (int c = 0; c < cnt && i + 2 <= n; ++c, i += 2, x += 2)
                        for (int b = 0; b < 2; ++b) if (y < H && x + b < W) px[size_t(y) * size_t(W) + size_t(x + b)] = p[i + size_t(b)];
                } else {
                    int c = -cnt;
                    if (i + 2 > n) break;
                    uint8_t a = p[i], b2 = p[i + 1]; i += 2;
                    for (int k = 0; k < c; ++k) {
                        if (y < H && x < W) px[size_t(y) * size_t(W) + size_t(x)] = a;
                        if (y < H && x + 1 < W) px[size_t(y) * size_t(W) + size_t(x + 1)] = b2;
                        x += 2;
                    }
                }
            }
            ++y; --lines;
        }
        break;
    }
    case 12: {   // DELTA_FLI (byte oriented)
        size_t i = 0;
        int y = le16(p); int lines = le16(p + 2); i = 4;
        for (int l = 0; l < lines && i < n; ++l, ++y) {
            int pk = p[i++];
            int x = 0;
            for (int k = 0; k < pk && i + 2 <= n; ++k) {
                x += p[i++]; int8_t cnt = int8_t(p[i++]);
                if (cnt >= 0) {
                    for (int c = 0; c < cnt && i < n; ++c, ++x, ++i) if (y < H && x < W) px[size_t(y) * size_t(W) + size_t(x)] = p[i];
                } else {
                    int c = -cnt; if (i >= n) break; uint8_t v = p[i++];
                    for (int q = 0; q < c; ++q, ++x) if (y < H && x < W) px[size_t(y) * size_t(W) + size_t(x)] = v;
                }
            }
        }
        break;
    }
    case 13: std::fill(px.begin(), px.end(), uint8_t(0)); break;   // BLACK
    case 15: {   // BYTE_RUN
        size_t i = 0;
        for (int y = 0; y < H && i < n; ++y) {
            ++i;   // packet count (unused)
            int x = 0;
            while (x < W && i < n) {
                int8_t cnt = int8_t(p[i++]);
                if (cnt >= 0) { if (i >= n) break; uint8_t v = p[i++]; for (int q = 0; q < cnt && x < W; ++q, ++x) px[size_t(y) * size_t(W) + size_t(x)] = v; }
                else { for (int q = 0; q < -cnt && x < W && i < n; ++q, ++x, ++i) px[size_t(y) * size_t(W) + size_t(x)] = p[i]; }
            }
        }
        break;
    }
    case 16: std::memcpy(px.data(), p, std::min(n, px.size())); break;   // COPY
    default: break;   // ignore 18 (PSTAMP) among others
    }
}

} // namespace sfa::formats
