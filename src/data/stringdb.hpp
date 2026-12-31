#pragma once
// String database (*.SDB, "SDBA"): big-endian, version, count, offsets, per entry u32 length + characters (Latin-1).
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::data {

struct StringDb {
    std::vector<std::string> strings;
    const std::string& get(size_t i) const;   // out of range: empty string
};

StringDb parse_sdb(const std::vector<uint8_t>& file);

} // namespace sfa::data
