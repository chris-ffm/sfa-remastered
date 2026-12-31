// Setting up game data (src/setup): archive, CD image, folder, error cases; with original data against the existing store
#include "setup/archive.hpp"
#include "setup/game_data.hpp"
#include "setup/source.hpp"
#include "test.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>

using namespace sfa::setup;
namespace fs = std::filesystem;

namespace {
using Bytes = std::vector<uint8_t>;

struct Dir {
    fs::path path;
    explicit Dir(const char* name) : path(fs::temp_directory_path() / name) { fs::remove_all(path); fs::create_directories(path); }
    ~Dir() { std::error_code ec; fs::remove_all(path, ec); }
    std::string operator/(const std::string& s) const { return (path / s).string(); }
};
void put(const std::string& file, const Bytes& d) {
    fs::create_directories(fs::path(file).parent_path());
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size()));
}
Bytes get(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
Bytes text(const std::string& s) { return {s.begin(), s.end()}; }

// archive with unpacked files
Bytes archive(const std::vector<std::pair<std::string, std::string>>& files, const std::string& dir = "SCRIPTS") {
    Bytes d;
    auto u32 = [&](size_t v) { for (int s = 24; s >= 0; s -= 8) d.push_back(uint8_t(v >> s)); };
    auto str = [&](const std::string& s) { d.push_back(uint8_t(s.size())); d.insert(d.end(), s.begin(), s.end()); };
    size_t head = 16 + 1 + dir.size() + 16;
    for (const auto& f : files) head += 1 + f.first.size() + 16;
    u32(1); u32(files.size()); u32(0); u32(0);
    str(dir);
    u32(files.size()); u32(0); u32(16); u32(0);
    size_t at = head;
    for (const auto& f : files) { str(f.first); u32(0x20); u32(at); u32(f.second.size()); u32(0); at += f.second.size(); }
    for (const auto& f : files) d.insert(d.end(), f.second.begin(), f.second.end());
    return d;
}

// image with a file DIR/NAME;1, optionally as raw sectors
Bytes iso(const std::string& dir, const std::string& name, const std::string& content, size_t stride = 2048, size_t skip = 0) {
    std::vector<Bytes> s(21, Bytes(2048, 0));
    auto le = [](uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> 8 * i); };
    auto record = [&](Bytes& sec, size_t& p, const std::string& n, uint32_t where, uint32_t size, bool is_dir) {
        const size_t len = (33 + n.size() + 1) / 2 * 2;
        sec[p] = uint8_t(len); le(&sec[p + 2], where); le(&sec[p + 10], size); sec[p + 25] = is_dir ? 2 : 0; sec[p + 32] = uint8_t(n.size());
        std::memcpy(&sec[p + 33], n.data(), n.size());
        p += len;
    };
    s[16][0] = 1; std::memcpy(&s[16][1], "CD001", 5);
    size_t p = 156;
    record(s[16], p, std::string(1, '\0'), 18, 2048, true);
    s[17][0] = 255; std::memcpy(&s[17][1], "CD001", 5);
    p = 0; record(s[18], p, std::string(1, '\0'), 18, 2048, true); record(s[18], p, std::string(1, '\1'), 18, 2048, true); record(s[18], p, dir, 19, 2048, true);
    p = 0; record(s[19], p, name + ";1", 20, uint32_t(content.size()), false);
    std::memcpy(s[20].data(), content.data(), content.size());
    Bytes out;
    for (const Bytes& sec : s) { Bytes raw(stride, 0); std::copy(sec.begin(), sec.end(), raw.begin() + std::ptrdiff_t(skip)); out.insert(out.end(), raw.begin(), raw.end()); }
    return out;
}
} // namespace

TEST("Setup: packed archive, unpacked block, damaged") {
    const Bytes a = archive({{"A.INT", "hallo"}, {"B.INT", "welt"}});
    const auto e = archive_entries(a);
    CHECK(e.size() == 2 && e[1].path == "SCRIPTS/B.INT" && archive_read(a, e[1]) == text("welt"));
    // LZSS: three characters, then a reference to ring position 4078, length 6: \"abcabcabc\"
    const Bytes packed{0, 6, 0x07, 'a', 'b', 'c', 0xee, 0xf3};
    CHECK(archive_read(packed, {"x", 0x40, 0, 9, 8}) == text("abcabcabc"));
    CHECK(archive_read({0x80, 2, 'o', 'k'}, {"x", 0x40, 0, 2, 4}) == text("ok"));
    CHECK_THROWS(archive_read(packed, {"x", 0x40, 0, 50, 8}), SourceError);
    CHECK_THROWS(archive_read(packed, {"x", 0x40, 90, 9, 8}), SourceError);
    CHECK_THROWS(archive_entries(Bytes(a.begin(), a.begin() + 40)), SourceError);
}

TEST("Setup: CD image as ISO and as raw sectors, truncated, foreign file") {
    const Dir d("sfa_setup_iso");
    for (const auto& [stride, skip] : {std::pair<size_t, size_t>{2048, 0}, {2352, 16}, {2352, 24}}) {
        put(d / "a.iso", iso("MOVIES", "X.MVE", "film", stride, skip));
        const auto s = open_source(d / "a.iso");
        CHECK(s->files().size() == 1 && s->files()[0].path == "movies/x.mve" && s->read_all(s->files()[0]) == text("film"));
    }
    Bytes cut = iso("MOVIES", "X.MVE", "film");
    cut.resize(20 * 2048 + 5);
    put(d / "b.iso", cut);
    const auto s = open_source(d / "b.iso");
    CHECK_THROWS(s->read_all(s->files()[0]), SourceError);
    put(d / "c.iso", text("not an image"));
    CHECK_THROWS(open_source(d / "c.iso"), SourceError);
}

TEST("Setup: take over a folder, case does not matter, repetition, foreign and malicious sources") {
    const Dir d("sfa_setup_folder");
    const std::string base = d / "base", src = d / "Spiel";
    put(src + "/CD/Setup/DATA.DAT", archive({{"MAIN.INT", "skript"}}));
    put(src + "/CD/MOVIES/M01/A.MVE", text("neu"));
    put(base + "/cd-movies/Movies/M01/a.mve", text("alt!"));
    ImportProgress p;
    const auto r = import_data({src}, base, p);
    CHECK(r.error == ImportError::None && r.disc[0] && !r.disc[1] && p.done == p.total);
    CHECK(get(base + "/cd1-data/SCRIPTS/MAIN.INT") == text("skript"));
    CHECK(get(base + "/cd-movies/Movies/M01/a.mve") == text("neu"));
    CHECK(std::distance(fs::directory_iterator(base + "/cd-movies"), {}) == 1);   // no second folder \"movies\"
    CHECK(!data_state(base).core && !data_state(base).disc[0]);   // incomplete data do not count as set up
    CHECK(!fs::exists(base + "/cd-movies/import-1.txt"));
    put(d / "fremd/bild.png", text("x"));
    ImportProgress q;
    CHECK(import_data({d / "fremd"}, base, q).error == ImportError::NotTheGame);
    CHECK(import_data({d / "missing.iso"}, base, q).error == ImportError::Unreadable);
    const std::string evil = d / "evil";
    put(evil + "/data.dat", archive({{"BOESE.TXT", "x"}}, "..\\.."));
    put(evil + "/movies/m01/a.mve", text("neu"));
    CHECK(import_data({evil}, base, q).error == ImportError::Unreadable && !fs::exists(d / "BOESE.TXT"));
    ImportProgress c;
    c.cancel = true;
    CHECK(import_data({src}, base, c).error == ImportError::Cancelled && fs::exists(base + "/cd-movies/import-1.txt"));
}

TEST("Setup: installed game (GOG): films and voices stay in its folder, a CD imported later comes first, deleting does not touch it") {
    const Dir d("sfa_setup_installed");
    const std::string base = d / "base", game = d / "GOG Games/Star Trek\xc3\xa4";
    put(game + "/data.dat", archive({{"MAIN.INT", "skript"}}));
    put(game + "/Movies/M01/A.MVE", text("english"));
    put(game + "/Movies/m05/b.mve", text("english"));
    put(game + "/sounds/M01/a.acm", text("voice"));
    put(base + "/cd-movies/movies/m01/a.mve", text("deutsch!"));
    put(base + "/cd-movies/movies/m03/a.mve", text("expansion"));
    ImportProgress p;
    const auto r = import_data({d / "GOG Games"}, base, p);
    CHECK(r.error == ImportError::None && r.linked && r.disc[0] && r.disc[1] && p.done == p.total);
    CHECK(get(base + "/cd1-data/SCRIPTS/MAIN.INT") == text("skript"));
    CHECK(get(linked_media(base) + "/sounds/M01/a.acm") == text("voice"));
    CHECK(!fs::exists(base + "/cd-movies/movies/m01/a.mve") && !fs::exists(base + "/cd-movies/movies/m05") && fs::exists(base + "/cd-movies/movies/m03/a.mve"));
    put(d / "cd2/movies/m05/b.mve", text("deutsch!"));
    CHECK(!import_data({d / "cd2"}, base, p).linked && get(base + "/cd-movies/movies/m05/b.mve") == text("deutsch!") && !linked_media(base).empty());
    for (const char* k : {"Movies/g06", "Movies/g07", "Movies/g08", "Movies/g09", "Movies/g10", "Movies/g11", "Movies/m06", "Movies/m07", "Movies/m09", "sounds/m05", "sounds/m06", "sounds/m07", "sounds/m09"})
        put(game + "/" + k + "/a", text("x"));
    CHECK(data_state(base).disc[1]);
    CHECK(remove_data(base).empty() && linked_media(base).empty() && !has_data(base) && fs::exists(game + "/data.dat") && get(game + "/sounds/M01/a.acm") == text("voice"));
    put(d / "copy/setup/data.dat", archive({{"MAIN.INT", "skript"}}));   // a CD in the drive: its files are copied
    put(d / "copy/movies/m01/a.mve", text("x"));
    put(d / "copy/sounds/m01/a.acm", text("x"));
    CHECK(!import_data({d / "copy"}, base, p).linked && fs::exists(base + "/cd-movies/movies/m01/a.mve"));
}

TEST("Setup: expansion as CD 6: nested archive, only what its missions need, films of CD 1 stay") {
    const Dir d("sfa_setup_expansion");
    const std::string base = d / "base", src = d / "cd6";
    Bytes data = archive({{"M03X.INT", "neu"}, {"MAINMENU.INT", "menu"}, {"M01X.INT", "fremd"}, {"M03X.NDF", "netz"}});
    put(src + "/setup/SETUP.DAT", archive({{"DATA.DAT", std::string(data.begin(), data.end())}}, "."));
    for (const char* m : {"m03", "m04", "m10", "m11", "m24", "m25", "m27"})
        for (const char* k : {"/movies/", "/sounds/"}) put(src + k + m + "/a.bin", text("x"));
    put(src + "/movies/g00/intro.mve", text("english"));
    put(base + "/cd-movies/movies/g00/intro.mve", text("deutsch!"));
    ImportProgress p;
    const auto r = import_data({src}, base, p);
    CHECK(r.error == ImportError::None && r.disc[kExpansion] && !r.disc[0] && p.done == p.total);
    CHECK(get(base + "/cd6-data/SCRIPTS/M03X.INT") == text("neu") && get(base + "/cd6-data/SCRIPTS/MAINMENU.INT") == text("menu"));
    CHECK(!fs::exists(base + "/cd6-data/SCRIPTS/M01X.INT") && !fs::exists(base + "/cd6-data/SCRIPTS/M03X.NDF"));
    CHECK(get(base + "/cd-movies/movies/g00/intro.mve") == text("deutsch!"));
    CHECK(data_state(base).disc[kExpansion] && !data_state(base).disc[0]);
    fs::remove(src + "/setup/SETUP.DAT");
    CHECK(import_data({src}, base, p).error == ImportError::NotTheGame);
}

TEST("Setup: delete the imported data, everything else stays") {
    const Dir d("sfa_setup_remove");
    const std::string base = d / "base";
    CHECK(!has_data(base) && remove_data(base).empty());
    for (const char* f : {"/cd1-data/a", "/cd1-music/a", "/cd-movies/movies/a", "/cd6-data/a", "/saves/a", "/bc-models/a", "/own.iso"}) put(base + f, text("x"));
    CHECK(has_data(base) && remove_data(base).empty() && !has_data(base));
    CHECK(std::distance(fs::directory_iterator(base), {}) == 3 && get(base + "/saves/a") == text("x"));
}

TEST("Setup: settings file keeps foreign lines; store per system") {
    const Dir d("sfa_setup_cfg");
    const std::string f = d / "options.cfg";
    put(f, text("; comment\r\nmusicvolume = 5\r\n\r\nname = a b\r\n"));
    CHECK(read_setting(f, "musicvolume") == "5" && read_setting(f, "name") == "a b" && read_setting(f, "fehlt").empty());
    CHECK(write_setting(f, "musicvolume", "9") && write_setting(f, "language", "2"));
    CHECK(get(f) == text("; comment\r\nmusicvolume = 9\r\n\r\nname = a b\r\nlanguage = 2\r\n"));
    auto dir = [](auto... a) { return fs::path(user_dir(a...)); };   // comparison as path: Windows writes \"\\\"
    CHECK(dir("/h", nullptr, nullptr, 'l') == "/h/.local/share/sfa-remastered" && dir("/h", "/x", nullptr, 'l') == "/x/sfa-remastered");
    CHECK(dir("/h", nullptr, nullptr, 'm') == "/h/Library/Application Support/SFA Remastered");
    CHECK(dir(nullptr, nullptr, "/app", 'w') == "/app/SFA Remastered");
    fs::create_directories(d / "Library/Application Support/StarfleetAcademyPort");   // the previous store stays valid
    CHECK(dir(d.path.string().c_str(), nullptr, nullptr, 'm') == d.path / "Library/Application Support/StarfleetAcademyPort");
}

TEST("Setup: data.dat and MUSIC.DAT of CD 1 match the existing store (only with image)") {
    if (!fs::exists("gamefiles/isos/sfa-cd1.iso") || !fs::exists("gamefiles/cd1-music")) SKIP("not an image");
    const auto s = open_source("gamefiles/isos/sfa-cd1.iso");
    size_t same = 0, all = 0;
    for (const auto& [name, dir] : {std::pair<const char*, const char*>{"setup/data.dat", "gamefiles/cd1-data/"}, {"setup/music.dat", "gamefiles/cd1-music/"}}) {
        const auto* f = s->find(name);
        CHECK(f != nullptr);
        const Bytes a = s->read_all(*f);
        for (const auto& e : archive_entries(a)) { ++all; same += archive_read(a, e) == get(dir + e.path); }
    }
    CHECK(all > 1000 && same == all);
    const DataState st = data_state("gamefiles");
    CHECK(st.core && st.languages == std::vector<std::string>{"ge"});
    for (int i = 0; i < kExpansion; ++i) CHECK(st.disc[size_t(i)]);
}
