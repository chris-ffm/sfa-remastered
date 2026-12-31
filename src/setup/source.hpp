#pragma once
// Source of the original data: CD image (ISO 9660, also Joliet and raw sectors of 2352 bytes) or folder (inserted CD, GOG installation).
// Both deliver files with a path from the known part on: "movies/m01/x.mve", "sounds/…", "setup/data.dat".
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::setup {

inline std::filesystem::path to_path(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }
inline std::string to_utf8(const std::filesystem::path& p) { const auto s = p.generic_u8string(); return {s.begin(), s.end()}; }

struct SourceError : std::runtime_error { using std::runtime_error::runtime_error; };

struct SourceFile {
    std::string path;      // lower case, "/"
    uint64_t size = 0;
    uint64_t where = 0;    // image: first sector
    std::string real;      // folder: path on disk
};

class Source {
public:
    using Sink = std::function<void(const uint8_t*, size_t)>;
    virtual ~Source() = default;
    const std::vector<SourceFile>& files() const { return files_; }
    const SourceFile* find(const std::string& path) const;
    virtual void read(const SourceFile& f, const Sink& sink) const = 0;   // piece by piece; SourceError if the source is too short
    std::vector<uint8_t> read_all(const SourceFile& f) const;
    // Folder of an installed game (GOG): data.dat lies directly beside "movies" and "sounds", on a CD it is in "setup". Otherwise empty
    const std::string& installation() const { return installation_; }

protected:
    std::vector<SourceFile> files_;
    std::string installation_;
};

std::unique_ptr<Source> open_source(const std::string& path);   // SourceError if it is neither image nor folder

} // namespace sfa::setup
