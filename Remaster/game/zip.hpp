#pragma once
// ZIP reader for the import of mod archives: stored and deflated entries, checksum per file. The archives come from
// foreign sites: all lengths are checked, the size per entry is limited, paths are never used for writing.
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::remaster {

struct ZipEntry { std::string name; uint32_t crc = 0, packed = 0, size = 0, offset = 0; uint16_t method = 0, flags = 0; };

std::vector<ZipEntry> read_zip_directory(const std::vector<uint8_t>& zip);                   // Error → FormatError
std::vector<uint8_t> read_zip_entry(const std::vector<uint8_t>& zip, const ZipEntry& e);

} // namespace sfa::remaster
