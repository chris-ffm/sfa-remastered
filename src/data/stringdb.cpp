#include "data/stringdb.hpp"

#include <cstring>

namespace sfa::data {

const std::string& StringDb::get(size_t i) const {
    static const std::string empty;
    return i < strings.size() ? strings[i] : empty;
}

StringDb parse_sdb(const std::vector<uint8_t>& f) {
    auto u32 = [&](size_t o) { if (o + 4 > f.size()) throw std::runtime_error("SDB: end of data"); return uint32_t(f[o]) << 24 | uint32_t(f[o + 1]) << 16 | uint32_t(f[o + 2]) << 8 | f[o + 3]; };
    if (f.size() < 12 || std::memcmp(f.data(), "SDBA", 4)) throw std::runtime_error("not an SDB file");
    const uint32_t n = u32(8);
    StringDb db;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t off = u32(12 + size_t(i) * 4);
        const uint32_t len = u32(off);
        if (off + 4 + len > f.size()) throw std::runtime_error("SDB: entry extends beyond the file");
        std::string s(reinterpret_cast<const char*>(&f[off + 4]), len);
        s.resize(strnlen(s.c_str(), s.size()));
        db.strings.push_back(std::move(s));
    }
    return db;
}

} // namespace sfa::data
