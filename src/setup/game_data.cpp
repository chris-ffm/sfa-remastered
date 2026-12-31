#include "setup/game_data.hpp"

#include "setup/archive.hpp"
#include "setup/source.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>

namespace sfa::setup {

namespace fs = std::filesystem;

namespace {
// Folders of each CD that exist on no other one: a source is recognised by them (not by its name) and the data folder is checked with them
const std::array<std::vector<std::string>, kDiscs> kDiscDirs{{
    {"movies/g00", "movies/g01", "movies/g02", "movies/g03", "movies/g04", "movies/g05", "movies/grs", "movies/m01", "movies/m02", "movies/m12", "movies/m13", "sounds/m01", "sounds/m02", "sounds/m12", "sounds/m13"},
    {"movies/g06", "movies/g07", "movies/g08", "movies/g09", "movies/g10", "movies/g11", "movies/m05", "movies/m06", "movies/m07", "movies/m09", "sounds/m05", "sounds/m06", "sounds/m07", "sounds/m09"},
    {"movies/g12", "movies/g13", "movies/g14", "movies/g15", "movies/g16", "movies/g17", "movies/g18", "movies/m08", "movies/m14", "movies/m15", "movies/m16", "movies/m17", "sounds/m08", "sounds/m14", "sounds/m15", "sounds/m16", "sounds/m17"},
    {"movies/g19", "movies/g20", "movies/g21", "movies/g22", "movies/g23", "movies/g24", "movies/g30", "movies/m18", "movies/m19", "movies/m20", "movies/m21", "movies/m22", "movies/m23", "sounds/m18", "sounds/m19", "sounds/m20", "sounds/m21", "sounds/m22", "sounds/m23"},
    {"movies/g25", "movies/g26", "movies/g27", "movies/g28", "movies/g29", "movies/g31", "movies/g32", "movies/m26", "movies/m28", "movies/m29", "sounds/m26", "sounds/m28", "sounds/m29"},
    {"movies/m03", "movies/m04", "movies/m10", "movies/m11", "movies/m24", "movies/m25", "movies/m27", "sounds/m03", "sounds/m04", "sounds/m10", "sounds/m11", "sounds/m24", "sounds/m25", "sounds/m27"},
}};
constexpr const char* kPending = "import-unfinished.txt";
constexpr const char* kLink = "linked-media.txt";
constexpr const char* kDataDirs[] = {"cd1-data", "cd1-music", "cd-movies", "cd6-data", kLink};

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

struct Failure { ImportError error; std::string detail; };

// Existing files of a folder, case ignored: lower-case path → real path
std::map<std::string, fs::path> index_of(const fs::path& root) {
    std::map<std::string, fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) out[lower(to_utf8(it->path().lexically_relative(root)))] = it->path();
    return out;
}

fs::path folder_in(const fs::path& root, const std::string& name) {   // case ignored
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) if (lower(to_utf8(it->path().filename())) == name) return it->path();
    return root / name;
}

bool safe(const std::string& path) {   // paths from foreign files stay inside the data folder
    if (path.empty() || path[0] == '/' || path.find_first_of(":\\") != std::string::npos || path.find('\0') != std::string::npos) return false;
    for (const auto& part : fs::path(path)) if (part == "..") return false;
    return true;
}

class Writer {
public:
    Writer(fs::path root) : root_(std::move(root)), present_(index_of(root_)) {}
    bool present(const std::string& path, uint64_t size) const {
        const auto it = present_.find(lower(path));
        std::error_code ec;
        return it != present_.end() && fs::is_regular_file(it->second, ec) && fs::file_size(it->second, ec) == size && !ec;
    }
    void remove(const std::string& path) const {
        std::error_code ec;
        if (const auto it = present_.find(lower(path)); it != present_.end()) fs::remove(it->second, ec);
    }
    template <class Fill> void write(const std::string& path, Fill&& fill) {
        if (!safe(path)) throw Failure{ImportError::Unreadable, path};
        const auto it = present_.find(lower(path));
        const fs::path to = it != present_.end() ? it->second : root_ / to_path(path), part = fs::path(to).concat(".part");
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        try {
            std::ofstream out(part, std::ios::binary);
            fill([&](const uint8_t* p, size_t n) { if (!out.write(reinterpret_cast<const char*>(p), std::streamsize(n))) throw Failure{ImportError::WriteFailed, to_utf8(to)}; });
            out.close();
            if (!out) throw Failure{ImportError::WriteFailed, to_utf8(to)};
        } catch (...) { fs::remove(part, ec); throw; }
        fs::rename(part, to, ec);
        if (ec) throw Failure{ImportError::WriteFailed, to_utf8(to)};
    }

private:
    fs::path root_;
    std::map<std::string, fs::path> present_;
};

bool belongs(const std::string& path, int disc) {
    return std::any_of(kDiscDirs[size_t(disc)].begin(), kDiscDirs[size_t(disc)].end(), [&](const std::string& d) { return path.rfind(d + "/", 0) == 0; });
}

struct Job { std::string path; std::unique_ptr<Source> source; std::array<bool, kDiscs> disc{}; };

bool is_media(const std::string& path) { return path.rfind("movies/", 0) == 0 || path.rfind("sounds/", 0) == 0; }
bool stays(const Job& job, const SourceFile& f) { return is_media(f.path) && !job.source->installation().empty(); }   // is read from the installed game
// The expansion also carries the film folder g00 of CD 1, in English: files of a CD that the source is not stay out
bool wanted(const Job& job, const std::string& path) {
    if (path == "setup/setup.dat") return job.disc[kExpansion];
    if (!is_media(path)) return path == "setup/data.dat" || path == "setup/music.dat";
    for (int d = 0; d < kDiscs; ++d) if (belongs(path, d)) return job.disc[size_t(d)];
    return true;
}

// The expansion holds the complete data of game version 1.20 in English. Taken over is what its seven missions need: their scripts and texts, the
// main menu and mission list that know them, and the ships, objects, planets and star systems of this version (Engine::index_expansion).
bool of_expansion(const std::string& path) {
    for (const char* dir : {"ships/", "objects/", "planets/", "systems/"}) if (path.rfind(dir, 0) == 0) return true;
    if (path == "scripts/mainmenu.int" || path == "scripts/missions.txt") return true;
    for (const char* m : {"m03", "m04", "m10", "m11", "m24", "m25", "m27"})
        if (path == std::string("scripts/") + m + "x.int" || path == std::string("strings/") + m + "en.sdb") return true;
    return false;
}

void import_one(const Job& job, const fs::path& base, ImportProgress& progress) {
    auto step = [&](uint64_t n) { if (progress.cancel) throw Failure{ImportError::Cancelled, {}}; progress.done += n; };
    {
        Writer movies(base / "cd-movies");
        for (const SourceFile& f : job.source->files()) {
            if (!is_media(f.path) || !wanted(job, f.path) || stays(job, f)) continue;
            if (movies.present(f.path, f.size)) { step(f.size); continue; }
            movies.write(f.path, [&](const Source::Sink& sink) { job.source->read(f, [&](const uint8_t* p, size_t n) { sink(p, n); step(n); }); });
        }
    }
    for (const auto& [name, dir] : {std::pair<const char*, const char*>{"setup/data.dat", "cd1-data"}, {"setup/music.dat", "cd1-music"}}) {
        const SourceFile* f = job.source->find(name);
        if (!f) continue;
        const std::vector<uint8_t> archive = job.source->read_all(*f);
        Writer out(base / dir);
        for (const ArchiveEntry& e : archive_entries(archive)) {
            step(0);
            if (!out.present(e.path, e.size)) out.write(e.path, [&](const Source::Sink& sink) { const auto d = archive_read(archive, e); sink(d.data(), d.size()); });
        }
        step(f->size);
    }
    if (job.disc[kExpansion]) {   // setup.dat contains data.dat
        const SourceFile& f = *job.source->find("setup/setup.dat");
        std::vector<uint8_t> archive = job.source->read_all(f);
        const auto files = archive_entries(archive);
        const auto inner = std::find_if(files.begin(), files.end(), [](const ArchiveEntry& e) { return lower(e.path) == "data.dat"; });
        if (inner == files.end()) throw Failure{ImportError::Unreadable, "data.dat"};
        archive = archive_read(archive, *inner);
        Writer out(base / "cd6-data");
        for (const ArchiveEntry& e : archive_entries(archive)) {
            step(0);
            if (of_expansion(lower(e.path)) && !out.present(e.path, e.size)) out.write(e.path, [&](const Source::Sink& sink) { const auto d = archive_read(archive, e); sink(d.data(), d.size()); });
        }
        step(f.size);
    }
}
} // namespace

std::string linked_media(const std::string& base) {
    std::ifstream in(to_path(base) / kLink, std::ios::binary);
    std::string dir;
    std::getline(in, dir);
    return dir;
}

DataState data_state(const std::string& base_dir) {
    const fs::path base = to_path(base_dir);
    DataState s;
    std::error_code ec;
    if (!fs::is_directory(base, ec) || fs::exists(base / "cd1-data" / kPending, ec)) return s;
    const auto data = index_of(base / "cd1-data"), music = index_of(base / "cd1-music"), expansion = index_of(base / "cd6-data");
    auto movies = index_of(base / "cd-movies");
    if (const std::string link = linked_media(base_dir); !link.empty())
        for (const char* dir : {"movies", "sounds"})
            for (fs::directory_iterator it(folder_in(to_path(link), dir), ec), end; !ec && it != end; it.increment(ec)) movies.try_emplace(std::string(dir) + "/" + lower(to_utf8(it->path().filename())), it->path());
    s.core = data.count("scripts/main.int") && data.count("ships/ent/ent.shp") && data.count("font3.aaf");
    for (const auto& [path, real] : data)
        if (path.rfind("strings/sfa_", 0) == 0 && path.size() == 18 && path.substr(14) == ".sdb") s.languages.push_back(path.substr(12, 2));
    for (size_t d = 0; d < kDiscs; ++d) {
        s.disc[d] = !movies.count("import-" + std::to_string(d + 1) + ".txt") &&
                    std::all_of(kDiscDirs[d].begin(), kDiscDirs[d].end(), [&](const std::string& dir) { return movies.count(dir) != 0; });
    }
    s.disc[0] = s.disc[0] && s.core && music.count("music/bkg.txt");
    s.disc[kExpansion] = s.disc[kExpansion] && expansion.count("scripts/mainmenu.int") && !expansion.count(kPending);
    return s;
}

ImportResult import_data(const std::vector<std::string>& paths, const std::string& base_dir, ImportProgress& progress) {
    ImportResult result;
    const fs::path base = to_path(base_dir);
    std::error_code ec;
    try {
        std::vector<Job> jobs;
        uint64_t total = 0, need = 0;
        for (const std::string& path : paths) {   // check everything first, then write
            result.file = to_utf8(to_path(path).filename());
            Job job{path, open_source(path), {}};
            const bool data = job.source->find("setup/data.dat") != nullptr, setup = job.source->find("setup/setup.dat") != nullptr;
            bool any = false;
            for (const SourceFile& f : job.source->files())
                for (int d = 0; d < kDiscs; ++d) if (belongs(f.path, d) && (d == 0 ? data : d == kExpansion ? setup : true)) job.disc[size_t(d)] = any = true;
            for (const SourceFile& f : job.source->files()) if (wanted(job, f.path) && !stays(job, f)) total += f.size;
            if (!any) throw Failure{ImportError::NotTheGame, {}};
            jobs.push_back(std::move(job));
        }
        result.file.clear();
        fs::create_directories(base / "cd-movies", ec);
        fs::create_directories(base / "cd1-data", ec);
        if (ec) throw Failure{ImportError::WriteFailed, to_utf8(base)};
        {
            const Writer movies(base / "cd-movies");
            for (const Job& job : jobs)
                for (const SourceFile& f : job.source->files())
                    if (!wanted(job, f.path) || stays(job, f)) continue;
                    else if (!is_media(f.path)) need += f.size * 2;   // roughly twice as large when unpacked
                    else if (!movies.present(f.path, f.size)) need += f.size;
        }
        const auto space = fs::space(base, ec);
        if (!ec && space.available < need + (64u << 20)) throw Failure{ImportError::NoSpace, std::to_string((need + (64u << 20) - space.available) / 1000000 + 1)};
        progress.total = total;
        for (const Job& job : jobs) {
            result.file = to_utf8(to_path(job.path).filename());
            std::vector<fs::path> marks;   // as long as they exist the CD does not count as set up
            for (size_t d = 0; d < kDiscs; ++d) if (job.disc[d]) marks.push_back(base / "cd-movies" / ("import-" + std::to_string(d + 1) + ".txt"));
            if (job.disc[0]) marks.push_back(base / "cd1-data" / kPending);
            if (job.disc[kExpansion]) {
                fs::create_directories(base / "cd6-data", ec);
                marks.push_back(base / "cd6-data" / kPending);
            }
            for (const fs::path& m : marks) if (!(std::ofstream(m) << "import running or cancelled\n")) throw Failure{ImportError::WriteFailed, to_utf8(m)};
            import_one(job, base, progress);
            if (const std::string& from = job.source->installation(); !from.empty()) {
                std::ofstream link(base / kLink, std::ios::binary);
                if (!(link << from << "\n").flush()) throw Failure{ImportError::WriteFailed, to_utf8(base / kLink)};
                result.linked = true;
                const Writer movies(base / "cd-movies");
                for (const SourceFile& f : job.source->files()) if (stays(job, f)) movies.remove(f.path);   // older copies would hide those of the installed game
            }
            for (const fs::path& m : marks) fs::remove(m, ec);
            for (size_t d = 0; d < kDiscs; ++d) result.disc[d] = result.disc[d] || job.disc[d];
        }
        result.file.clear();
    } catch (const Failure& f) { result.error = f.error; result.detail = f.detail; }
    catch (const std::exception& e) { result.error = ImportError::Unreadable; result.detail = e.what(); }
    return result;
}

bool has_data(const std::string& base) {
    std::error_code ec;
    return std::any_of(std::begin(kDataDirs), std::end(kDataDirs), [&](const char* d) { return fs::exists(to_path(base) / d, ec); });
}

std::string remove_data(const std::string& base) {
    std::string failed;
    for (const char* d : kDataDirs) {
        const fs::path dir = to_path(base) / d;
        std::error_code ec;
        fs::remove_all(dir, ec);
        if (ec) failed = to_utf8(dir);
    }
    return failed;
}

std::string user_dir(const char* home, const char* xdg_data, const char* appdata, char system) {
    auto set = [](const char* s) { return s && *s; };
    if (system == 'w') return set(appdata) ? to_utf8(to_path(appdata) / "SFA Remastered") : std::string("SFA Remastered");
    if (system == 'm' && set(home)) {
        const fs::path support = to_path(home) / "Library/Application Support";
        std::error_code ec;
        if (fs::is_directory(support / "StarfleetAcademyPort", ec)) return to_utf8(support / "StarfleetAcademyPort");   // folder used up to 0.9.0
        return to_utf8(support / "SFA Remastered");
    }
    if (set(xdg_data)) return to_utf8(to_path(xdg_data) / "sfa-remastered");
    return set(home) ? to_utf8(to_path(home) / ".local/share/sfa-remastered") : std::string("sfa-remastered");
}

std::string user_dir() {
#if defined(_WIN32)
    const wchar_t* w = _wgetenv(L"APPDATA");
    const std::string appdata = w ? to_utf8(fs::path(w)) : std::string();
    return user_dir(nullptr, nullptr, appdata.c_str(), 'w');
#elif defined(__APPLE__)
    return user_dir(std::getenv("HOME"), nullptr, nullptr, 'm');
#else
    return user_dir(std::getenv("HOME"), std::getenv("XDG_DATA_HOME"), nullptr, 'l');
#endif
}

namespace {
bool key_of(const std::string& line, std::string& key, std::string& value) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos || line[0] == ';') return false;
    auto trim = [](std::string s) {
        const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    key = lower(trim(line.substr(0, eq)));
    value = trim(line.substr(eq + 1));
    return true;
}
std::vector<std::string> lines_of(const std::string& file) {
    std::vector<std::string> out;
    std::ifstream in(to_path(file), std::ios::binary);
    for (std::string l; std::getline(in, l);) { if (!l.empty() && l.back() == '\r') l.pop_back(); out.push_back(l); }
    return out;
}
} // namespace

std::string read_setting(const std::string& file, const std::string& key) {
    std::string k, v, found;
    for (const std::string& l : lines_of(file)) if (key_of(l, k, v) && k == key) found = v;   // the last one counts, as when the game reads the file
    return found;
}

bool write_setting(const std::string& file, const std::string& key, const std::string& value) {
    std::vector<std::string> lines = lines_of(file);
    std::string k, v;
    bool done = false;
    for (std::string& l : lines) if (key_of(l, k, v) && k == key) { l = key + " = " + value; done = true; }
    if (!done) lines.push_back(key + " = " + value);
    std::error_code ec;
    fs::create_directories(to_path(file).parent_path(), ec);
    std::ofstream out(to_path(file), std::ios::binary);
    for (const std::string& l : lines) out << l << "\r\n";
    return bool(out.flush());
}

} // namespace sfa::setup
