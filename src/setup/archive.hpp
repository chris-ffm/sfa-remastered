#pragma once
// Interplay containers data.dat and MUSIC.DAT (Python version: tools/sfa_dat.py)
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::setup {

struct ArchiveEntry { std::string path; uint32_t flags = 0, offset = 0, size = 0, packed = 0; };

std::vector<ArchiveEntry> archive_entries(const std::vector<uint8_t>& archive);                       // SourceError if the directory is unusable
std::vector<uint8_t> archive_read(const std::vector<uint8_t>& archive, const ArchiveEntry& entry);    // SourceError if the size does not match

} // namespace sfa::setup
