#include "zip.hpp"

#include "formats/image.hpp"

#include <zlib.h>

namespace sfa::remaster {

using formats::FormatError;

namespace {
constexpr uint32_t kMaxSize = 64u << 20;   // per file; the largest textures of the mods are 16 MB

uint32_t get(const std::vector<uint8_t>& d, size_t p, int n) {
    if (p > d.size() || size_t(n) > d.size() - p) throw FormatError("ZIP: file ends in the middle of an entry");
    uint32_t v = 0;
    for (int i = n; i-- > 0;) v = v << 8 | d[p + size_t(i)];
    return v;
}
} // namespace

std::vector<ZipEntry> read_zip_directory(const std::vector<uint8_t>& zip) {
    if (zip.size() < 22) throw FormatError("ZIP: too short");
    size_t end = zip.size() - 22;
    const size_t stop = end > 65535 ? end - 65535 : 0;   // before it at most the comment
    while (get(zip, end, 4) != 0x06054b50) if (end-- == stop) throw FormatError("ZIP: not a ZIP archive");
    const uint32_t count = get(zip, end + 10, 2);
    size_t p = get(zip, end + 16, 4);
    std::vector<ZipEntry> out;
    for (uint32_t i = 0; i < count; ++i) {
        if (get(zip, p, 4) != 0x02014b50) throw FormatError("ZIP: directory damaged");
        ZipEntry e;
        e.flags = uint16_t(get(zip, p + 8, 2)); e.method = uint16_t(get(zip, p + 10, 2));
        e.crc = get(zip, p + 16, 4); e.packed = get(zip, p + 20, 4); e.size = get(zip, p + 24, 4); e.offset = get(zip, p + 42, 4);
        const size_t name = get(zip, p + 28, 2), skip = get(zip, p + 30, 2) + get(zip, p + 32, 2);
        if (p + 46 + name > zip.size()) throw FormatError("ZIP: directory damaged");
        e.name.assign(reinterpret_cast<const char*>(&zip[p + 45]) + 1, name);
        p += 46 + name + skip;
        if (!e.name.empty() && e.name.back() != '/' && e.name.back() != '\\') out.push_back(std::move(e));
    }
    return out;
}

std::vector<uint8_t> read_zip_entry(const std::vector<uint8_t>& zip, const ZipEntry& e) {
    if (e.flags & 1) throw FormatError("ZIP: encrypted");
    if (e.size > kMaxSize) throw FormatError("ZIP: entry too large");
    if (get(zip, e.offset, 4) != 0x04034b50) throw FormatError("ZIP: entry damaged");
    const size_t from = size_t(e.offset) + 30 + get(zip, size_t(e.offset) + 26, 2) + get(zip, size_t(e.offset) + 28, 2);
    if (from > zip.size() || e.packed > zip.size() - from) throw FormatError("ZIP: entry truncated");
    std::vector<uint8_t> out(e.size);
    if (e.size == 0) return out;
    const uint8_t* src = zip.data() + from;
    if (e.method == 0 && e.packed == e.size) out.assign(src, src + e.size);
    else if (e.method == 8) {
        z_stream z{};
        z.next_in = const_cast<Bytef*>(src); z.avail_in = e.packed;
        z.next_out = out.data(); z.avail_out = e.size;
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) throw FormatError("ZIP: zlib");
        const int r = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (r != Z_STREAM_END || z.avail_out != 0) throw FormatError("ZIP: entry damaged");
    } else throw FormatError("ZIP: compression method not supported");
    if (crc32(0, out.data(), e.size) != e.crc) throw FormatError("ZIP: wrong checksum");
    return out;
}

} // namespace sfa::remaster
