#include "formats/mve.hpp"

#include <algorithm>
#include <cstring>

namespace sfa::formats {

namespace {
// Delta table of the Interplay DPCM (executable 0x5d1320.. -> file offset 0x1d1320), 16-bit arithmetic with overflow
const int16_t kDelta[256] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,47,51,56,61,66,72,79,86,94,102,112,122,133,145,158,173,189,206,225,245,267,292,318,348,379,414,452,493,538,587,640,699,763,832,908,991,1081,1180,1288,1405,1534,1673,1826,1993,2175,2373,2590,2826,3084,3365,3672,4008,4373,4772,5208,5683,6202,6767,7385,8059,8794,9597,10472,11428,12471,13609,14851,16206,17685,19298,21060,22981,25078,27367,29864,32589,-29973,-26728,-23186,-19322,-15105,-10503,-5481,-1,1,1,5481,10503,15105,19322,23186,26728,29973,-32589,-29864,-27367,-25078,-22981,-21060,-19298,-17685,-16206,-14851,-13609,-12471,-11428,-10472,-9597,-8794,-8059,-7385,-6767,-6202,-5683,-5208,-4772,-4373,-4008,-3672,-3365,-3084,-2826,-2590,-2373,-2175,-1993,-1826,-1673,-1534,-1405,-1288,-1180,-1081,-991,-908,-832,-763,-699,-640,-587,-538,-493,-452,-414,-379,-348,-318,-292,-267,-245,-225,-206,-189,-173,-158,-145,-133,-122,-112,-102,-94,-86,-79,-72,-66,-61,-56,-51,-47,-43,-42,-41,-40,-39,-38,-37,-36,-35,-34,-33,-32,-31,-30,-29,-28,-27,-26,-25,-24,-23,-22,-21,-20,-19,-18,-17,-16,-15,-14,-13,-12,-11,-10,-9,-8,-7,-6,-5,-4,-3,-2,-1};
uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
}

Mve read_mve(std::vector<uint8_t> file) {
    static const char kMagic[] = "Interplay MVE File\x1a";
    if (file.size() < 26 || std::memcmp(file.data(), kMagic, 19) != 0) throw FormatError("not an MVE file");
    Mve m;
    m.data = std::move(file);
    // the header values (width/height/timer) are in the first segments: run through once
    Mve::Player pl(m);   // reads only up to the first frame
    pl.next();
    m.width = pl.image().width; m.height = pl.image().height;
    return m;
}

Mra read_mra(const std::vector<uint8_t>& f) {
    if (f.size() < 16 || std::memcmp(f.data(), "MRA0", 4) != 0) throw FormatError("not an MRA file");
    auto be16 = [&](size_t p) { return unsigned(f[p] << 8 | f[p + 1]); };
    auto be32 = [&](size_t p) { return (uint32_t(f[p]) << 24) | (uint32_t(f[p + 1]) << 16) | (uint32_t(f[p + 2]) << 8) | f[p + 3]; };
    Mra m;
    m.width = int(be16(12)); m.height = int(be16(14));
    size_t pos = 16;
    while (pos + 4 <= f.size()) {
        const size_t len = be32(pos);
        size_t p = pos + 4;
        const size_t end = std::min(f.size(), p + len);
        pos = end;
        std::vector<uint8_t> a(size_t(m.width) * size_t(m.height), 0);
        for (int y = 0; y < m.height && p + 2 <= end; ++y) {
            int x = 0;
            while (x < m.width && p + 2 <= end) {
                const unsigned t = be16(p);
                p += 2;
                const int n = int(t & 0x3fff);
                if ((t & 0xc000) == 0x8000) x += n;
                else if ((t & 0xc000) == 0x4000) { for (int i = 0; i < n && x < m.width; ++i) a[size_t(y) * size_t(m.width) + size_t(x++)] = 255; }
                else {
                    for (int i = 0; i < n && p < end && x < m.width; ++i) a[size_t(y) * size_t(m.width) + size_t(x++)] = uint8_t(std::min(255, int(f[p++]) * 2));
                    if (n & 1) ++p;   // alpha bytes are padded to even length
                }
            }
        }
        m.frames.push_back(std::move(a));
    }
    return m;
}

Mve::Player::Player(const Mve& m) : m_(m) {}

bool Mve::Player::next() {
    audio_.clear();
    const auto& d = m_.data;
    bool shown = false;
    while (!shown) {
        if (pos_ + 4 > d.size()) return false;
        const uint16_t clen = u16(&d[pos_]);
        const uint16_t ctype = u16(&d[pos_ + 2]);
        size_t p = pos_ + 4;
        const size_t end = std::min(d.size(), p + clen);
        pos_ = end;
        (void)ctype;
        while (p + 4 <= end) {
            const uint16_t slen = u16(&d[p]);
            const uint8_t op = d[p + 2];
            const uint8_t* s = &d[p + 4];
            const size_t sn = std::min<size_t>(slen, end - (p + 4));
            p += 4 + slen;
            switch (op) {
            case 0x00: return false;                                   // end of the stream
            case 0x02:                                                 // timer: rate (µs) * divider
                if (sn >= 6) const_cast<Mve&>(m_).frame_ms = double(u32(s)) * double(u16(s + 4)) / 1000.0;
                break;
            case 0x05:                                                 // create video buffers (in 8x8 blocks)
                if (sn >= 4) {
                    w_ = u16(s) * 8; h_ = u16(s + 2) * 8;
                    for (auto& b : buf_) b.assign(size_t(w_) * size_t(h_), 0);
                    cur_ = 0;
                }
                break;
            case 0x03:                                                 // create sound buffer: u16 ?, u16 flags (1 stereo, 2 16 bit, 4 compressed), u16 rate
                if (sn >= 6) {
                    const unsigned fl = u16(s + 2);
                    a_channels_ = (fl & 1) ? 2 : 1; a_bits_ = (fl & 2) ? 16 : 8; a_compressed_ = (fl & 4) != 0;
                    a_rate_ = u16(s + 4);
                }
                break;
            case 0x08: sound(s, sn, false); break;                     // sound block
            case 0x09: sound(s, sn, true); break;                      // silence
            case 0x07:                                                 // show buffer: display the page, then swap
                if (audio_only_) { shown = true; break; }
                if (w_ > 0) {
                    shown_.width = w_; shown_.height = h_; shown_.has_palette = true;
                    shown_.pixels = buf_[cur_];
                    shown_.palette = pal_;
                    cur_ ^= 1;
                    ++n_;
                    shown = true;
                }
                break;
            case 0x0c:                                                 // palette (6-bit values)
                if (sn >= 4) {
                    const int start = u16(s), count = u16(s + 2);
                    for (int i = 0; i < count && size_t(4 + i * 3 + 2) < sn + 0 && start + i < 256; ++i) {
                        const uint8_t* c = s + 4 + i * 3;
                        auto up = [](uint8_t v) { return uint8_t((v << 2) | (v >> 4)); };
                        pal_[size_t(start + i)] = Rgb{up(c[0]), up(c[1]), up(c[2])};
                    }
                }
                break;
            case 0x0f: map_.assign(s, s + sn); break;                  // decision table (two nibbles per block)
            case 0x11: if (!audio_only_) video(s, sn); break;                            // video data
            default: break;                                            // sound, gradient etc.
            }
            if (op == 0x01) break;
        }
        if (shown) break;
    }
    return true;
}

// sound block: u16 sequence, u16 stream mask, u16 length (bytes uncompressed), then the data (bit 0 of the mask = main sound)
void Mve::Player::sound(const uint8_t* p, size_t n, bool silence) {
    if (n < 6 || !(u16(p + 2) & 1)) return;
    const size_t len = u16(p + 4);
    const uint8_t* in = p + 6;
    const size_t avail = n - 6;
    if (silence) { audio_.insert(audio_.end(), len / 2, 0); return; }
    const int ch = a_channels_;
    if (a_compressed_ && a_bits_ == 16) {
        if (avail < size_t(ch) * 2) return;
        size_t k = 0;
        for (int c = 0; c < ch; ++c) { pred_[c] = int16_t(in[k] | in[k + 1] << 8); k += 2; audio_.push_back(pred_[c]); }
        int c = 0;
        for (; k < avail; ++k) {
            pred_[c] = int16_t(uint16_t(pred_[c]) + uint16_t(kDelta[in[k]]));
            audio_.push_back(pred_[c]);
            if (ch == 2) c ^= 1;
        }
    } else if (a_bits_ == 16) {
        for (size_t k = 0; k + 1 < avail; k += 2) audio_.push_back(int16_t(in[k] | in[k + 1] << 8));
    } else {
        for (size_t k = 0; k < avail; ++k) audio_.push_back(int16_t((int(in[k]) - 128) << 8));
    }
}

void Mve::Player::video(const uint8_t* p, size_t n) {
    if (w_ <= 0 || n < 14) return;
    const uint8_t* in = p + 14;                       // 14-byte header
    const uint8_t* const in_end = p + n;
    std::vector<uint8_t>& cur = buf_[cur_];
    const std::vector<uint8_t>& prev = buf_[cur_ ^ 1];
    const int stride = w_;
    const int bw = w_ / 8, bh = h_ / 8;
    auto rd = [&]() -> uint8_t { return in < in_end ? *in++ : uint8_t(0); };
    auto rd16 = [&]() { const unsigned a = rd(); return a | (unsigned(rd()) << 8); };
    auto rd32 = [&]() { const uint32_t a = rd16(); return a | (uint32_t(rd16()) << 16); };
    auto rd64 = [&]() { const uint64_t a = rd32(); return a | (uint64_t(rd32()) << 32); };
    size_t mi = 0;
    int nibble_hi = 0;
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            if (mi >= map_.size()) return;
            const int op = nibble_hi ? (map_[mi] >> 4) : (map_[mi] & 15);   // lower nibble first, then the upper one
            if (nibble_hi) { ++mi; nibble_hi = 0; } else nibble_hi = 1;
            const int x0 = bx * 8, y0 = by * 8;
            uint8_t* dst = &cur[size_t(y0) * size_t(stride) + size_t(x0)];
            auto pix = [&](int x, int y) -> uint8_t& { return dst[y * stride + x]; };
            // copy 8x8 from buffer b with offset (dx,dy)
            auto copy_from = [&](const std::vector<uint8_t>& b, int dx, int dy) {
                const int sx = x0 + dx, sy = y0 + dy;
                if (sx < 0 || sy < 0 || sx + 8 > w_ || sy + 8 > h_) return;
                for (int y = 0; y < 8; ++y) std::memmove(&pix(0, y), &b[size_t(sy + y) * size_t(stride) + size_t(sx)], 8);
            };
            auto s8 = [](uint8_t v) { return v >= 128 ? int(v) - 256 : int(v); };
            switch (op) {
            case 0: copy_from(prev, 0, 0); break;                       // block from the previous frame
            case 1: break;                                              // unchanged (the page contains the frame before)
            case 2: {                                                   // motion within the current frame
                const int B = rd(); int x, y;
                if (B < 56) { x = 8 + B % 7; y = B / 7; } else { x = -14 + (B - 56) % 29; y = 8 + (B - 56) / 29; }
                copy_from(cur, x, y); break;
            }
            case 3: {                                                   // the same with reversed sign
                const int B = rd(); int x, y;
                if (B < 56) { x = 8 + B % 7; y = B / 7; } else { x = -14 + (B - 56) % 29; y = 8 + (B - 56) / 29; }
                copy_from(cur, -x, -y); break;
            }
            case 4: { const int B = rd(); copy_from(prev, -8 + (B & 15), -8 + (B >> 4)); break; }   // small motion in the previous frame
            case 5: { const int x = s8(rd()), y = s8(rd()); copy_from(prev, x, y); break; }          // motion (two bytes)
            case 6: ++unknown_; break;
            case 7: {                                                   // two colours
                uint8_t P[2] = {rd(), rd()};
                if (P[0] <= P[1]) {
                    for (int y = 0; y < 8; ++y) { unsigned f = rd(); for (int x = 0; x < 8; ++x, f >>= 1) pix(x, y) = P[f & 1]; }
                } else {
                    unsigned f = rd16();
                    for (int y = 0; y < 8; y += 2) for (int x = 0; x < 8; x += 2, f >>= 1) {
                        const uint8_t c = P[f & 1];
                        pix(x, y) = pix(x + 1, y) = pix(x, y + 1) = pix(x + 1, y + 1) = c;
                    }
                }
                break;
            }
            case 8: {                                                   // two colours per quarter or per half
                uint8_t P[4] = {rd(), rd(), 0, 0};
                if (P[0] <= P[1]) {
                    unsigned f = 0;
                    for (int y = 0; y < 16; ++y) {
                        if (!(y & 3)) { if (y) { P[0] = rd(); P[1] = rd(); } f = rd16(); }
                        const int qx = (y >= 8) ? 4 : 0, qy = y & 7;
                        for (int x = 0; x < 4; ++x, f >>= 1) pix(qx + x, qy) = P[f & 1];
                    }
                } else {
                    uint32_t f = rd32();
                    P[2] = rd(); P[3] = rd();
                    if (P[2] <= P[3]) {                                 // split vertically: left/right
                        for (int y = 0; y < 16; ++y) {
                            const int qx = (y >= 8) ? 4 : 0, qy = y & 7;
                            for (int x = 0; x < 4; ++x, f >>= 1) pix(qx + x, qy) = P[f & 1];
                            if (y == 7) { P[0] = P[2]; P[1] = P[3]; f = rd32(); }
                        }
                    } else {                                            // split horizontally: top/bottom
                        for (int y = 0; y < 8; ++y) {
                            if (y == 4) { P[0] = P[2]; P[1] = P[3]; f = rd32(); }
                            for (int x = 0; x < 8; ++x, f >>= 1) pix(x, y) = P[f & 1];
                        }
                    }
                }
                break;
            }
            case 9: {                                                   // four colours
                uint8_t P[4] = {rd(), rd(), rd(), rd()};
                if (P[0] <= P[1]) {
                    if (P[2] <= P[3]) {                                 // per pixel
                        for (int y = 0; y < 8; ++y) { unsigned f = rd16(); for (int x = 0; x < 8; ++x, f >>= 2) pix(x, y) = P[f & 3]; }
                    } else {                                            // per 2x2
                        uint32_t f = rd32();
                        for (int y = 0; y < 8; y += 2) for (int x = 0; x < 8; x += 2, f >>= 2) {
                            const uint8_t c = P[f & 3];
                            pix(x, y) = pix(x + 1, y) = pix(x, y + 1) = pix(x + 1, y + 1) = c;
                        }
                    }
                } else {
                    uint64_t f = rd64();
                    if (P[2] <= P[3]) {                                 // per 2x1
                        for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; x += 2, f >>= 2) pix(x, y) = pix(x + 1, y) = P[f & 3];
                    } else {                                            // per 1x2
                        for (int y = 0; y < 8; y += 2) for (int x = 0; x < 8; ++x, f >>= 2) pix(x, y) = pix(x, y + 1) = P[f & 3];
                    }
                }
                break;
            }
            case 10: {                                                  // four colours per quarter or per half
                uint8_t P[8] = {rd(), rd(), rd(), rd(), 0, 0, 0, 0};
                if (P[0] <= P[1]) {
                    uint32_t f = 0;
                    for (int y = 0; y < 16; ++y) {
                        if (!(y & 3)) { if (y) for (int k = 0; k < 4; ++k) P[k] = rd(); f = rd32(); }
                        const int qx = (y >= 8) ? 4 : 0, qy = y & 7;
                        for (int x = 0; x < 4; ++x, f >>= 2) pix(qx + x, qy) = P[f & 3];
                    }
                } else {
                    uint64_t f = rd64();
                    for (int k = 4; k < 8; ++k) P[k] = rd();
                    if (P[4] <= P[5]) {                                 // split vertically
                        for (int y = 0; y < 16; ++y) {
                            const int qx = (y >= 8) ? 4 : 0, qy = y & 7;
                            for (int x = 0; x < 4; ++x, f >>= 2) pix(qx + x, qy) = P[f & 3];
                            if (y == 7) { for (int k = 0; k < 4; ++k) P[k] = P[k + 4]; f = rd64(); }
                        }
                    } else {                                            // split horizontally
                        for (int y = 0; y < 8; ++y) {
                            if (y == 4) { for (int k = 0; k < 4; ++k) P[k] = P[k + 4]; f = rd64(); }
                            for (int x = 0; x < 8; ++x, f >>= 2) pix(x, y) = P[f & 3];
                        }
                    }
                }
                break;
            }
            case 11: for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) pix(x, y) = rd(); break;   // raw, 64 bytes
            case 12:                                                    // raw 2x2 (16 bytes)
                for (int y = 0; y < 8; y += 2) for (int x = 0; x < 8; x += 2) {
                    const uint8_t c = rd();
                    pix(x, y) = pix(x + 1, y) = pix(x, y + 1) = pix(x + 1, y + 1) = c;
                }
                break;
            case 13:                                                    // raw 4x4 (4 bytes)
                for (int y = 0; y < 8; y += 4) for (int x = 0; x < 8; x += 4) {
                    const uint8_t c = rd();
                    for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) pix(x + i, y + j) = c;
                }
                break;
            case 14: { const uint8_t c = rd(); for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) pix(x, y) = c; break; }   // one colour
            case 15: {                                                  // chequerboard of two colours
                const uint8_t a = rd(), b = rd();
                for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) pix(x, y) = ((x + y) & 1) ? b : a;
                break;
            }
            }
        }
}

} // namespace sfa::formats
