#include "formats/acm.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace sfa::formats {

namespace {

struct Tables {
    std::array<uint8_t, 32> t3{};      // 3x3x3: Index x + 3y + 9z -> x | y<<2 | z<<4   (0x613d88)
    std::array<uint16_t, 128> t5{};    // 5x5x5: index x + 5y + 25z -> x | y<<3 | z<<6  (0x613da8)
    std::array<uint8_t, 128> t11{};    // 11x11: Index x + 11y -> x | y<<4              (0x613d00)
    Tables() {
        for (int c = 0; c < 3; ++c) for (int b = 0; b < 3; ++b) for (int a = 0; a < 3; ++a) t3[size_t(c + 3 * b + 9 * a)] = uint8_t(c + 4 * b + 16 * a);
        for (int x = 0; x < 5; ++x) for (int y = 0; y < 5; ++y) for (int z = 0; z < 5; ++z) t5[size_t(x + 5 * y + 25 * z)] = uint16_t(x + 8 * y + 64 * z);
        for (int x = 0; x < 11; ++x) for (int y = 0; y < 11; ++y) t11[size_t(x + 11 * y)] = uint8_t((y << 4) + x);
    }
};
const Tables& tables() { static const Tables t; return t; }

class Decoder {
public:
    Decoder(const uint8_t* d, size_t n) : d_(d), n_(n) {}
    bool open(Pcm& out);
    void run(Pcm& out);

private:
    const uint8_t* d_;
    size_t n_, pos_ = 0;
    uint32_t acc_ = 0;
    int avail_ = 0;
    int level_ = 0, sub_ = 0, rows_ = 0, block_len_ = 0, chunk_rows_ = 0, chunk_stride_ = 0;
    long remaining_ = 0;
    std::vector<int> block_, wrap_;
    std::vector<int16_t> amp_;     // 0x10000 entries, centre at 0x8000

    uint32_t get(int n) {
        while (avail_ < n) { acc_ |= uint32_t(pos_ < n_ ? d_[pos_] : 0) << avail_; ++pos_; avail_ += 8; }
        const uint32_t v = acc_ & ((1u << n) - 1u);
        acc_ >>= n; avail_ -= n;
        return v;
    }
    uint32_t peek(int n) {
        while (avail_ < n) { acc_ |= uint32_t(pos_ < n_ ? d_[pos_] : 0) << avail_; ++pos_; avail_ += 8; }
        return acc_;
    }
    void drop(int n) { acc_ >>= n; avail_ -= n; }
    int amp(int i) const { return amp_[size_t(0x8000 + i)]; }
    int& at(int col, int r) { return block_[size_t(col + r * sub_)]; }

    bool fill(int ind, int col);
    bool unpack();
    void synth();
    static void sub4(int16_t* w, int* b, int half, int rows);
    static void sub8(int* w, int* b, int cols, int rows);
};

// FUN_0056a940
void Decoder::sub4(int16_t* w, int* b, int p3, int p4) {
    if (p4 == 2) {
        for (int j = 0; j < p3; ++j, w += 2, ++b) {
            const int x = b[0]; const int s1 = w[1];
            b[0] = int(w[0]) + s1 * 2 + x;
            const int y = b[p3];
            b[p3] = (x * 2 - s1) - y;
            w[0] = int16_t(x); w[1] = int16_t(y);
        }
    } else if (p4 == 4) {
        for (int j = 0; j < p3; ++j, w += 2, ++b) {
            const int x = b[0]; const int s1 = w[1];
            b[0] = int(w[0]) + s1 * 2 + x;
            const int y = b[p3];
            b[p3] = (x * 2 - y) - s1;
            const int z = b[p3 * 2];
            b[p3 * 2] = x + y * 2 + z;
            const int v = b[p3 * 3];
            b[p3 * 3] = (z * 2 - y) - v;
            w[0] = int16_t(z); w[1] = int16_t(v);
        }
    } else {
        for (int j = 0; j < p3; ++j, w += 2, ++b) {
            int local = p4 >> 2;
            int x, y;
            int* q;
            if (((p4 >> 1) & 1) == 0) { x = w[0]; y = w[1]; q = b; }
            else {
                x = b[0]; const int s1 = w[1];
                q = b + p3;
                b[0] = int(w[0]) + s1 * 2 + x;
                y = *q;
                *q = (x * 2 - s1) - y;
                q += p3;
            }
            while (local) {
                --local;
                int t = *q; *q = t + y * 2 + x; q += p3;
                int u = *q; *q = (t * 2 - u) - y; q += p3;
                x = *q; *q = t + u * 2 + x; q += p3;
                y = *q; *q = (x * 2 - u) - y; q += p3;
            }
            w[0] = int16_t(x); w[1] = int16_t(y);
        }
    }
}

// FUN_0056ab60
void Decoder::sub8(int* w, int* b, int p3, int p4) {
    if (p4 == 4) {
        for (int j = 0; j < p3; ++j, w += 2, ++b) {
            const int s1 = w[1];
            const int x = b[0];
            b[0] = s1 * 2 + w[0] + x;
            const int y = b[p3];
            b[p3] = (x * 2 - y) - s1;
            const int z = b[p3 * 2];
            b[p3 * 2] = x + y * 2 + z;
            const int v = b[p3 * 3];
            b[p3 * 3] = (z * 2 - y) - v;
            w[0] = z; w[1] = v;
        }
    } else {
        for (int j = 0; j < p3; ++j, w += 2, ++b) {
            int x = w[0], y = w[1];
            int* q = b;
            for (int local = p4 >> 2; local; --local) {
                int t = *q; *q = t + y * 2 + x; q += p3;
                int u = *q; *q = (t * 2 - u) - y; q += p3;
                x = *q; *q = t + u * 2 + x; q += p3;
                y = *q; *q = (x * 2 - u) - y; q += p3;
            }
            w[0] = x; w[1] = y;
        }
    }
}

// FUN_0056a890
void Decoder::synth() {
    if (level_ == 0) return;
    int* b = block_.data();
    for (int left = rows_; left > 0; left -= chunk_rows_) {
        int* w = wrap_.data();
        const int half = sub_ >> 1;
        const int n = std::min(left, chunk_rows_);
        int rowsn = n * 2;
        sub4(reinterpret_cast<int16_t*>(w), b, half, rowsn);
        w += half;                                     // half*4 Byte
        for (int k = 0; k < rowsn; ++k) b[k * half] += 1;
        int r = n * 4;
        for (int s = sub_ >> 2; s; s >>= 1) {
            sub8(w, b, s, r);
            w += s * 2;                                // s*8 Byte
            r *= 2;
        }
        b += chunk_stride_;
    }
}

bool Decoder::fill(int ind, int col) {
    const Tables& T = tables();
    int r = 0;
    const int rows = rows_;
    switch (ind) {
    case 0: for (; r < rows; ++r) at(col, r) = 0; return true;                                        // zero_fill
    case 1: case 2: case 25: case 28: case 30: case 31: return false;                                  // invalid
    case 17:                                                                                           // k1_3bits
        while (r < rows) {
            const uint32_t v = peek(3);
            if ((v & 1) == 0) {
                drop(1); at(col, r++) = 0;
                if (r >= rows) return true;
                at(col, r++) = 0;
            } else if ((v & 2) == 0) { drop(2); at(col, r++) = 0; }
            else { drop(3); at(col, r++) = (v & 4) == 0 ? amp(-1) : amp(1); }
        }
        return true;
    case 18:                                                                                           // k1_2bits
        for (; r < rows; ++r) {
            const uint32_t v = peek(2);
            if ((v & 1) == 0) { drop(1); at(col, r) = 0; }
            else { drop(2); at(col, r) = (v & 2) == 0 ? amp(-1) : amp(1); }
        }
        return true;
    case 19:                                                                                           // t1_5bits
        while (r < rows) {
            const uint8_t b = T.t3[get(5)];
            at(col, r++) = amp((b & 3) - 1);
            if (r >= rows) return true;
            at(col, r++) = amp(((b >> 2) & 3) - 1);
            if (r >= rows) return true;
            at(col, r++) = amp((b >> 4) - 1);
        }
        return true;
    case 20:                                                                                           // k2_4bits
        while (r < rows) {
            const uint32_t v = peek(4);
            if ((v & 1) == 0) {
                drop(1); at(col, r++) = 0;
                if (r >= rows) return true;
                at(col, r++) = 0;
            } else if ((v & 2) == 0) { drop(2); at(col, r++) = 0; }
            else {
                drop(4);
                int a;
                if ((v & 8) == 0) a = (v & 4) == 0 ? -2 : -1; else a = (v & 4) == 0 ? 1 : 2;
                at(col, r++) = amp(a);
            }
        }
        return true;
    case 21:                                                                                           // k2_3bits
        while (r < rows) {
            const uint32_t v = peek(3);
            if ((v & 1) == 0) { drop(1); at(col, r++) = 0; }
            else {
                drop(3);
                int a;
                if ((v & 4) == 0) a = (v & 2) == 0 ? -2 : -1; else a = (v & 2) == 0 ? 1 : 2;
                at(col, r++) = amp(a);
            }
        }
        return true;
    case 22:                                                                                           // t2_7bits
        while (r < rows) {
            const uint16_t w = T.t5[get(7)];
            at(col, r++) = amp((w & 7) - 2);
            if (r >= rows) return true;
            at(col, r++) = amp(((w >> 3) & 7) - 2);
            if (r >= rows) return true;
            at(col, r++) = amp((w >> 6) - 2);
        }
        return true;
    case 23:                                                                                           // k3_5bits
        while (r < rows) {
            const uint32_t v = peek(5);
            if ((v & 1) == 0) {
                drop(1); at(col, r++) = 0;
                if (r >= rows) return true;
                at(col, r++) = 0;
            } else if ((v & 2) == 0) { drop(2); at(col, r++) = 0; }
            else if ((v & 4) == 0) { drop(4); at(col, r++) = (v & 8) == 0 ? amp(-1) : amp(1); }
            else { drop(5); int b = int((v & 0x18) >> 3); if (b > 1) b += 3; at(col, r++) = amp(b - 3); }
        }
        return true;
    case 24:                                                                                           // k3_4bits
        while (r < rows) {
            const uint32_t v = peek(4);
            if ((v & 1) == 0) { drop(1); at(col, r++) = 0; }
            else if ((v & 2) == 0) { drop(3); at(col, r++) = (v & 4) == 0 ? amp(-1) : amp(1); }
            else { drop(4); int b = int((v & 0xc) >> 2); if (b > 1) b += 3; at(col, r++) = amp(b - 3); }
        }
        return true;
    case 26:                                                                                           // k4_5bits
        while (r < rows) {
            const uint32_t v = peek(5);
            if ((v & 1) == 0) {
                drop(1); at(col, r++) = 0;
                if (r >= rows) return true;
                at(col, r++) = 0;
            } else if ((v & 2) == 0) { drop(2); at(col, r++) = 0; }
            else { drop(5); int b = int((v & 0x1c) >> 2); if (b > 3) b += 1; at(col, r++) = amp(b - 4); }
        }
        return true;
    case 27:                                                                                           // k4_4bits
        while (r < rows) {
            const uint32_t v = peek(4);
            if ((v & 1) == 0) { drop(1); at(col, r++) = 0; }
            else { drop(4); int b = int((v & 0xe) >> 1); if (b > 3) b += 1; at(col, r++) = amp(b - 4); }
        }
        return true;
    case 29:                                                                                           // t3_7bits
        while (r < rows) {
            const uint8_t b = T.t11[get(7)];
            at(col, r++) = amp((b & 15) - 5);
            if (r >= rows) return true;
            at(col, r++) = amp((b >> 4) - 5);
        }
        return true;
    default:                                                                                           // linear_fill: ind = bit width (3..16)
        for (; r < rows; ++r) at(col, r) = amp(int(get(ind)) - (1 << (ind - 1)));
        return true;
    }
}

// FUN_0056a680
bool Decoder::unpack() {
    const int pwr = int(get(4));
    const int16_t val = int16_t(get(16));
    const int count = 1 << pwr;
    int16_t v = 0;
    for (int i = 0; i < count && 0x8000 + i < 0x10000; ++i) { amp_[size_t(0x8000 + i)] = v; v = int16_t(v + val); }
    v = int16_t(-val);
    for (int i = 1; i <= count && 0x8000 - i >= 0; ++i) { amp_[size_t(0x8000 - i)] = v; v = int16_t(v - val); }
    for (int col = 0; col < sub_; ++col) {
        const int ind = int(get(5));
        if (!fill(ind, col)) return false;
    }
    return true;
}

bool Decoder::open(Pcm& out) {
    if (n_ < 14 || d_[0] != 0x97 || d_[1] != 0x28 || d_[2] != 0x03 || d_[3] != 0x01) return false;
    remaining_ = long(uint32_t(d_[4] | d_[5] << 8 | d_[6] << 16 | uint32_t(d_[7]) << 24));
    out.channels = d_[8] | d_[9] << 8;
    out.rate = d_[10] | d_[11] << 8;
    const unsigned lr = unsigned(d_[12] | d_[13] << 8);
    level_ = int(lr & 15);
    rows_ = int(lr >> 4);
    pos_ = 14;
    sub_ = 1 << level_;
    block_len_ = rows_ * sub_;
    const int wrap_len = level_ == 0 ? 0 : (sub_ * 3) / 2 - 2;
    chunk_rows_ = std::max(1, 0x800 / sub_ - 2);
    chunk_stride_ = sub_ * chunk_rows_;
    if (block_len_ <= 0 || out.channels <= 0) return false;
    wrap_.assign(size_t(std::max(wrap_len, 1)) + 8, 0);
    block_.assign(size_t(block_len_) + 8, 0);
    amp_.assign(0x10000, 0);
    return true;
}

void Decoder::run(Pcm& out) {
    out.samples.reserve(size_t(std::max(0L, remaining_)));
    while (remaining_ > 0) {
        if (pos_ > n_ + 8) break;
        if (!unpack()) break;
        synth();
        const long take = std::min<long>(remaining_, block_len_);
        for (long i = 0; i < take; ++i) out.samples.push_back(int16_t(block_[size_t(i)] >> level_));
        remaining_ -= block_len_;
    }
}

} // namespace

Pcm decode_acm_stream(const uint8_t* data, size_t size) {
    Pcm out;
    Decoder dec(data, size);
    if (!dec.open(out)) throw FormatError("not ACM data");
    dec.run(out);
    return out;
}

Pcm read_sfad(const std::vector<uint8_t>& f) {
    if (f.size() < 8 || std::memcmp(f.data(), "SFAD", 4) != 0) throw FormatError("not an SFAD file");
    const size_t skip = (size_t(f[4]) << 24) | (size_t(f[5]) << 16) | (size_t(f[6]) << 8) | f[7];
    if (8 + skip >= f.size()) throw FormatError("SFAD file too short");
    return decode_acm_stream(f.data() + 8 + skip, f.size() - 8 - skip);
}

} // namespace sfa::formats
