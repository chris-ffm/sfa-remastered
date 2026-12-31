#include "setup/source.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <set>

namespace sfa::setup {

namespace fs = std::filesystem;

namespace {
constexpr size_t kSector = 2048;

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

class IsoImage : public Source {
public:
    explicit IsoImage(const std::string& path) : in_(to_path(path), std::ios::binary) {
        if (!in_) throw SourceError("not readable");
        struct Layout { size_t size, skip; };
        for (const Layout l : {Layout{2048, 0}, Layout{2352, 16}, Layout{2352, 24}}) {   // ISO; BIN with mode 1 or mode 2
            stride_ = l.size; skip_ = l.skip;
            std::array<uint8_t, kSector> d{};
            if (sector(16, d.data()) && std::equal(d.begin() + 1, d.begin() + 6, "CD001")) { scan(); return; }
        }
        throw SourceError("not a CD image");
    }
    void read(const SourceFile& f, const Sink& sink) const override {
        std::array<uint8_t, kSector> d{};
        uint64_t left = f.size;
        for (uint64_t s = f.where; left; ++s) {
            if (!sector(s, d.data())) throw SourceError("image incomplete");
            const size_t n = size_t(std::min<uint64_t>(left, kSector));
            sink(d.data(), n);
            left -= n;
        }
    }

private:
    bool sector(uint64_t n, uint8_t* out) const {
        const uint64_t at = n * stride_ + skip_;
        if (at != at_) { in_.clear(); in_.seekg(std::streamoff(at)); }
        in_.read(reinterpret_cast<char*>(out), kSector);
        const bool ok = in_.gcount() == std::streamsize(kSector);
        at_ = ok && stride_ == kSector ? at + kSector : UINT64_MAX;
        return ok;
    }
    void scan() {
        std::array<uint8_t, kSector> d{};
        uint32_t root = 0, size = 0;
        bool joliet = false;
        for (uint32_t s = 16; s < 32 && sector(s, d.data()) && d[0] != 255; ++s) {
            const bool wide = d[0] == 2 && d[88] == '%' && d[89] == '/';
            if (d[0] != 1 && !wide) continue;
            root = le32(&d[156 + 2]); size = le32(&d[156 + 10]);
            joliet = wide;
        }
        std::set<uint32_t> seen;
        directory(root, size, "", joliet, seen);
    }
    void directory(uint32_t at, uint32_t size, const std::string& prefix, bool joliet, std::set<uint32_t>& seen) {
        if (!seen.insert(at).second || seen.size() > 5000 || size > (16u << 20)) return;   // damaged directory
        std::vector<uint8_t> d((size + kSector - 1) / kSector * kSector);
        for (size_t i = 0; i < d.size() / kSector; ++i)
            if (!sector(at + i, &d[i * kSector])) throw SourceError("image incomplete");
        for (size_t p = 0; p < d.size();) {
            const size_t n = d[p];
            if (n < 34 || p + n > d.size()) { p = (p / kSector + 1) * kSector; continue; }   // entries never cross a sector boundary
            const size_t len = std::min<size_t>(d[p + 32], n - 33);
            std::string name;
            for (size_t i = joliet ? 1 : 0; i < len; i += joliet ? 2 : 1) name += char(d[p + 33 + i]);
            const uint32_t where = le32(&d[p + 2]), bytes = le32(&d[p + 10]);
            const bool dir = d[p + 25] & 2;
            p += n;
            if (name.size() == 1 && static_cast<unsigned char>(name[0]) < 2) continue;   // "." and ".."
            name = lower(name.substr(0, name.find(';')));
            if (dir) directory(where, bytes, prefix + name + "/", joliet, seen);
            else files_.push_back({prefix + name, bytes, where, {}});
        }
    }
    mutable std::ifstream in_;
    mutable uint64_t at_ = UINT64_MAX;
    size_t stride_ = kSector, skip_ = 0;
};

class Folder : public Source {
public:
    explicit Folder(const std::string& path) {
        std::error_code ec;
        const fs::path root = to_path(path);
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (it.depth() > 8) it.disable_recursion_pending();
            std::error_code file_ec;
            if (!it->is_regular_file(file_ec) || file_ec) continue;
            const std::string rel = lower(to_utf8(fs::relative(it->path(), root, file_ec)));
            const std::string known = known_part(rel);
            if (!known.empty()) files_.push_back({known, uint64_t(it->file_size(file_ec)), 0, to_utf8(it->path())});
        }
        if (ec) throw SourceError("folder not readable");
        for (const SourceFile& f : files_) {
            if (f.path != "setup/data.dat") continue;
            const std::string dir = to_utf8(to_path(f.real).parent_path());
            auto beside = [&](const char* name) {   // case differs between systems and installers
                return std::any_of(files_.begin(), files_.end(), [&](const SourceFile& m) { return m.real.size() > dir.size() + 8 && lower(m.real.substr(dir.size(), 8)) == name && m.real.rfind(dir, 0) == 0; });
            };
            if (beside("/movies/") && beside("/sounds/")) installation_ = to_utf8(fs::absolute(to_path(dir), ec).lexically_normal());
        }
    }
    void read(const SourceFile& f, const Sink& sink) const override {
        std::ifstream in(to_path(f.real), std::ios::binary);
        std::vector<uint8_t> d(1u << 16);
        uint64_t left = f.size;
        while (left) {
            in.read(reinterpret_cast<char*>(d.data()), std::streamsize(std::min<uint64_t>(left, d.size())));
            if (in.gcount() <= 0) throw SourceError("file not readable");
            sink(d.data(), size_t(in.gcount()));
            left -= uint64_t(in.gcount());
        }
    }

private:
    static std::string known_part(const std::string& rel) {   // the folders above differ between sources
        const std::string s = "/" + rel;
        const std::string name = s.substr(s.rfind('/') + 1);
        if (name == "data.dat" || name == "music.dat" || name == "setup.dat") return "setup/" + name;
        for (const char* dir : {"/movies/", "/sounds/"})
            if (const size_t p = s.find(dir); p != std::string::npos) return s.substr(p + 1);
        return {};
    }
};
} // namespace

const SourceFile* Source::find(const std::string& path) const {
    for (const SourceFile& f : files_) if (f.path == path) return &f;
    return nullptr;
}

std::vector<uint8_t> Source::read_all(const SourceFile& f) const {
    std::vector<uint8_t> out;
    out.reserve(size_t(std::min<uint64_t>(f.size, 256u << 20)));
    read(f, [&](const uint8_t* p, size_t n) { out.insert(out.end(), p, p + n); });
    return out;
}

std::unique_ptr<Source> open_source(const std::string& path) {
    std::error_code ec;
    if (fs::is_directory(to_path(path), ec)) return std::make_unique<Folder>(path);
    return std::make_unique<IsoImage>(path);
}

} // namespace sfa::setup
