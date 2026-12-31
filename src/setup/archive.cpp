#include "setup/archive.hpp"

#include "setup/source.hpp"

#include <algorithm>

namespace sfa::setup {

namespace {
struct Reader {
    const std::vector<uint8_t>& d;
    size_t p = 0;
    void need(size_t n) const { if (n > d.size() || p > d.size() - n) throw SourceError("archive damaged"); }
    uint32_t u32() { need(4); p += 4; return uint32_t(d[p - 4]) << 24 | uint32_t(d[p - 3]) << 16 | uint32_t(d[p - 2]) << 8 | d[p - 1]; }
    std::string text() { need(1); const size_t n = d[p++]; need(n); p += n; return {d.begin() + std::ptrdiff_t(p - n), d.begin() + std::ptrdiff_t(p)}; }
};

// LZSS (Okumura): ring 4096 filled with spaces, starting at 4078, flag byte from the lowest bit, 1 = character
void unpack(const uint8_t* src, size_t n, size_t size, std::vector<uint8_t>& out) {
    std::vector<uint8_t> ring(4096, ' ');
    size_t r = 4078, i = 0;
    const size_t end = out.size() + size;
    auto put = [&](uint8_t c) { if (out.size() < end) out.push_back(c); ring[r] = c; r = (r + 1) & 4095; };
    while (out.size() < end && i < n) {
        const unsigned flags = src[i++];
        for (int bit = 0; bit < 8 && out.size() < end && i < n; ++bit) {
            if (flags >> bit & 1) { put(src[i++]); continue; }
            if (i + 1 >= n) return;
            const size_t at = size_t(src[i]) | size_t(src[i + 1] & 0xf0) << 4, len = size_t(src[i + 1] & 15) + 3;
            i += 2;
            for (size_t k = 0; k < len; ++k) put(ring[(at + k) & 4095]);
        }
    }
}
} // namespace

std::vector<ArchiveEntry> archive_entries(const std::vector<uint8_t>& archive) {
    Reader r{archive};
    const uint32_t dirs = r.u32();
    r.u32(); r.u32(); r.u32();
    if (dirs > 10000) throw SourceError("archive damaged");
    std::vector<std::string> names;
    for (uint32_t i = 0; i < dirs; ++i) names.push_back(r.text());
    std::vector<ArchiveEntry> out;
    for (std::string dir : names) {
        std::replace(dir.begin(), dir.end(), '\\', '/');
        const uint32_t count = r.u32();
        r.u32(); r.u32(); r.u32();
        for (uint32_t i = 0; i < count; ++i) {
            ArchiveEntry e;
            e.path = (dir == "." ? std::string() : dir + "/") + r.text();
            e.flags = r.u32(); e.offset = r.u32(); e.size = r.u32(); e.packed = r.u32();
            out.push_back(std::move(e));
        }
    }
    return out;
}

std::vector<uint8_t> archive_read(const std::vector<uint8_t>& d, const ArchiveEntry& e) {
    const size_t stored = e.flags & 0x20 ? e.size : e.packed;   // 0x20: not packed
    if (e.offset > d.size() || stored > d.size() - e.offset) throw SourceError("archive damaged");
    const uint8_t* p = d.data() + e.offset;
    if (e.flags & 0x20) return {p, p + stored};
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 2 <= stored && out.size() < e.size;) {
        const size_t head = size_t(p[i]) << 8 | p[i + 1], n = std::min(head & 0x7fff, stored - i - 2);
        i += 2;
        const size_t left = e.size - out.size();
        if (head & 0x8000) out.insert(out.end(), p + i, p + i + std::min(n, left));   // not packed block
        else unpack(p + i, n, std::min<size_t>(16384, left), out);
        i += n;
    }
    if (out.size() != e.size) throw SourceError("archive damaged");
    return out;
}

} // namespace sfa::setup
