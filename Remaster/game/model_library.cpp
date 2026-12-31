#include "model_library.hpp"

#include "formats/image.hpp"
#include "foreign_model.hpp"
#include "nif.hpp"
#include "tga.hpp"
#include "weapon_sounds.hpp"
#include "zip.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>

namespace sfa::remaster {

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kStock[] = {
#include "stock_files.inc"
};

// name parts per ship (lower case letters and digits only); the first name is the best
struct Hint { const char* ship; std::array<const char*, 5> words; };
constexpr Hint kHints[] = {
    {"ent", {"enterprise", "constitution", "connie"}}, {"rel", {"miranda", "reliant"}}, {"exc", {"excelcior", "excelsior", "enterpriseb"}},
    {"gris", {"grissom", "oberth"}}, {"fsta", {"starbase", "spacedock"}}, {"fshu", {"galileo", "gal05", "shuttle", "type3"}},
    {"klid", {"d7", "ktinga", "amar"}}, {"bop", {"birdofprey", "brel", "bop"}}, {"rom1", {"romulan", "tosbop", "rombop"}},
};

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string plain(const std::string& s) {
    std::string r;
    for (char c : s) if (std::isalnum(static_cast<unsigned char>(c))) r += char(std::tolower(static_cast<unsigned char>(c)));
    return r;
}
std::string safe(const std::string& s) {   // name for storage: harmless characters only
    std::string r;
    for (char c : s) r += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ' ' || c == '(' || c == ')' ? c : '_';
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return r.empty() ? "model" : r;
}
bool ends_with(const std::string& s, const char* e) { const std::string t = e; return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0; }
std::string dir_of(const std::string& p) { const size_t i = p.rfind('/'); return i == std::string::npos ? "" : p.substr(0, i); }
std::string base_of(const std::string& p) { return p.substr(p.rfind('/') + 1); }
std::string stem_of(const std::string& p) { const std::string b = base_of(p); return b.substr(0, b.rfind('.')); }
bool stock(uint32_t crc) { return std::binary_search(std::begin(kStock), std::end(kStock), crc); }

// files of the archive or folder, paths with "/"
struct Source {
    struct File { std::string path; size_t size; std::function<std::vector<uint8_t>()> read; };
    std::vector<File> files;
    std::vector<uint8_t> zip;
};
fs::path utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
bool open_source(const std::string& path, Source& s) {
    std::error_code ec;
    const fs::path root = utf8(path);
    auto add = [&](std::string name, size_t size, std::function<std::vector<uint8_t>()> read) {
        std::replace(name.begin(), name.end(), '\\', '/');
        if (base_of(name).rfind("._", 0) == 0 || name.find("__MACOSX/") != std::string::npos) return;   // side files of macOS
        s.files.push_back({std::move(name), size, std::move(read)});
    };
    if (fs::is_directory(root, ec)) {
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end && !ec && s.files.size() < 20000; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string full = it->path().string();
            add(fs::relative(it->path(), root, ec).generic_string(), size_t(it->file_size(ec)), [full] { return formats::read_file(full); });
        }
        return true;
    }
    try {
        s.zip = formats::read_file(root.string());
        for (const ZipEntry& e : read_zip_directory(s.zip)) add(e.name, e.size, [&s, e] { return read_zip_entry(s.zip, e); });
    } catch (const std::exception&) { return false; }
    return true;
}

bool has_mask(const formats::Rgba& img) {   // alpha channel with dark and glowing places
    uint8_t lo = 255, hi = 0;
    for (size_t i = 3; i < img.data.size(); i += 4) { lo = std::min(lo, img.data[i]); hi = std::max(hi, img.data[i]); }
    return hi > lo && hi >= 32;
}

bool same_layout(const formats::Rgba& a, const formats::Rgba& b) {   // the same texture apart from details (labelling)
    if (a.width != b.width || a.height != b.height) return false;
    size_t same = 0, count = 0;
    for (size_t i = 0; i + 2 < a.data.size(); i += 4 * 7) {
        int d = 0;
        for (size_t k = 0; k < 3; ++k) d = std::max(d, std::abs(int(a.data[i + k]) - int(b.data[i + k])));
        same += d <= 8; ++count;
    }
    return same < count && same * 10 >= count * 9;
}

} // namespace

int ImportReport::taken() const { return int(std::count_if(items.begin(), items.end(), [](const Item& i) { return i.error == ModelError::None; })); }

int model_match(const std::string& ship, const ModelLibrary::Model& m) {
    auto score = [&](const std::string& text) {
        const Hint* best = nullptr;
        int points = 0;
        const bool romulan = text.find("romulan") != std::string::npos || text.find("tosbop") != std::string::npos || text.find("rombop") != std::string::npos;
        const bool enterprise_b = ends_with(text, "enterpriseb");
        for (const Hint& h : kHints) {
            if (romulan != (std::string(h.ship) == "rom1")) continue;   // "Romulan Bird of Prey" is not a Klingon one
            if (enterprise_b && std::string(h.ship) == "ent") continue;   // Excelsior class
            for (size_t i = 0; i < h.words.size() && h.words[i]; ++i)
                if (text.find(h.words[i]) != std::string::npos) {
                    const int p = 2 * (10 - int(i)) + (text == h.words[i] ? 1 : 0);   // the better word counts more than the exact name
                    if (p > points) { points = p; best = &h; }
                }
        }
        return best && ship == best->ship ? points : best ? -1 : 0;   // −1: belongs to another ship
    };
    const int own = score(plain(m.name));
    if (own) return own > 0 ? 100 + own : 0;
    return std::max(0, score(plain(m.pack)));
}

void ModelLibrary::open(const std::string& dir) {
    dir_ = dir;
    assign_.clear();
    std::ifstream in(fs::path(dir_) / "assign.cfg");
    for (std::string line; std::getline(in, line);)
        if (const size_t t = line.find(" = "); t != std::string::npos) assign_[line.substr(0, t)] = line.substr(t + 3);
    scan();
}

void ModelLibrary::scan() {
    models_.clear();
    ++revision_;
    std::error_code ec;
    if (!fs::is_directory(dir_, ec)) return;
    for (const auto& e : fs::recursive_directory_iterator(dir_, fs::directory_options::skip_permission_denied, ec)) {
        if (!e.is_regular_file(ec) || lower(e.path().extension().string()) != ".nif") continue;
        const std::string rel = fs::relative(e.path(), dir_, ec).generic_string();
        const std::string name = e.path().stem().string(), pack = rel.substr(0, rel.find('/'));
        models_.push_back({rel, name, pack});
        for (const ForeignSkin& s : read_skins(e.path().string())) models_.push_back({rel + "|" + s.name, name + " (" + s.name + ")", pack, s.name});
    }
    std::sort(models_.begin(), models_.end(), [](const Model& a, const Model& b) { return std::pair(lower(a.name), a.file) < std::pair(lower(b.name), b.file); });
}

void ModelLibrary::save() const {
    std::error_code ec;
    fs::create_directories(dir_, ec);
    std::ofstream out(fs::path(dir_) / "assign.cfg", std::ios::trunc);
    for (const auto& [ship, file] : assign_) out << ship << " = " << file << "\n";
}

const ModelLibrary::Model* ModelLibrary::assigned(const std::string& ship) const {
    const auto it = assign_.find(ship);
    if (it == assign_.end()) return nullptr;
    const auto m = std::find_if(models_.begin(), models_.end(), [&](const Model& x) { return x.file == it->second; });
    return m == models_.end() ? nullptr : &*m;
}

void ModelLibrary::assign(const std::string& ship, const std::string& file) {
    if (file.empty()) assign_.erase(ship); else assign_[ship] = file;
    ++revision_;
    save();
}

std::map<std::string, std::string> ModelLibrary::files() const {
    std::map<std::string, std::string> out;
    for (const auto& [ship, file] : assign_) if (assigned(ship)) out[ship] = path(file);
    return out;
}

std::vector<const ModelLibrary::Model*> ModelLibrary::models_for(const std::string& ship) const {
    std::vector<const Model*> out;
    const Model* now = assigned(ship);
    for (const Model& m : models_) if (m.skin.empty() || &m == now || model_match(ship, m) > 0) out.push_back(&m);
    std::stable_sort(out.begin(), out.end(), [&](const Model* a, const Model* b) { return model_match(ship, *a) > model_match(ship, *b); });
    return out;
}

ImportReport ModelLibrary::import(const std::string& path) {
    ImportReport rep;
    Source src;
    if (!open_source(path, src)) { rep.error = ModelError::NotArchive; return rep; }
    std::map<std::string, size_t> by_path;                 // lower case path → file
    std::map<std::string, std::vector<size_t>> by_name;    // the same by file name
    for (size_t i = 0; i < src.files.size(); ++i) { const std::string p = lower(src.files[i].path); by_path[p] = i; by_name[base_of(p)].push_back(i); }
    // textures lie next to the model, in sub folders by quality (High/Medium/Low) or in a common folder: the nearest, then the largest
    auto find = [&](const std::string& dir, const std::string& name) -> const Source::File* {
        if (const auto it = by_path.find(dir.empty() ? name : dir + "/" + name); it != by_path.end()) return &src.files[it->second];
        const auto it = by_name.find(name);
        if (it == by_name.end()) return nullptr;
        const Source::File* best = nullptr;
        bool best_below = false;
        for (size_t i : it->second) {
            const auto& f = src.files[i];
            const bool below = lower(f.path).rfind(dir + "/", 0) == 0;
            if (!best || std::pair(below, f.size) > std::pair(best_below, best->size)) { best = &f; best_below = below; }
        }
        return best;
    };
    // weapon file of the model: scripts/ships/<ship>.py names the *.nif and the name under Hardpoints/
    auto hardpoints = [&](const std::string& nif_name) -> const Source::File* {
        for (const auto& f : src.files) {
            const std::string p = lower(f.path);
            if (!ends_with(p, ".py") || base_of(dir_of(p)) != "ships" || f.size > 200000) continue;
            const auto bytes = f.read();
            const std::string text = lower({bytes.begin(), bytes.end()}), key = "\"hardpointfile\"";
            if (text.find("/" + nif_name + "\"") == std::string::npos) continue;
            const size_t k = text.find(key), a = k == std::string::npos ? k : text.find('"', k + key.size()), b = a == std::string::npos ? a : text.find('"', a + 1);
            if (b == std::string::npos) continue;
            if (const auto it = by_path.find(dir_of(p) + "/hardpoints/" + text.substr(a + 1, b - a - 1) + ".py"); it != by_path.end()) return &src.files[it->second];
        }
        return nullptr;
    };
    const fs::path given = utf8(path);
    std::error_code ec;
    const std::string pack = safe(fs::is_directory(given, ec) ? given.filename().string() : given.stem().string());
    struct Checked { uint32_t crc = 0; bool ok = false, mask = false; };
    std::map<const Source::File*, Checked> checked;        // packages share textures between the models
    std::map<std::pair<const Source::File*, const Source::File*>, bool> similar;   // texture and possible labelling
    std::set<std::string> written;
    std::vector<std::string> fresh;
    for (const auto& f : src.files) {
        const std::string low = lower(f.path);
        if (!ends_with(low, ".nif")) continue;
        std::string stem = low.substr(0, low.size() - 4);
        if (ends_with(stem, "_vox")) continue;             // hit grid of BC, not a model
        const bool reduced = (ends_with(stem, "med") && by_path.count(stem.substr(0, stem.size() - 3) + ".nif")) ||
                             (ends_with(stem, "low") && by_path.count(stem.substr(0, stem.size() - 3) + ".nif"));
        if (reduced) continue;                             // coarser level of detail
        ImportReport::Item item{stem_of(f.path), ModelError::None, {}};
        auto fail = [&](ModelError e, const std::string& detail = {}) { item.error = e; item.detail = detail; };
        std::map<std::string, const Source::File*> textures;   // target name → file
        std::vector<uint8_t> data;
        game::MountSet mounts;                                 // phaser points from the weapon file of the mod
        try {
            data = f.read();
            const NifModel nif = read_nif(data);
            if (nif.shapes.empty()) fail(ModelError::Unreadable, "no faces");
            mounts.lo = {1e30, 1e30, 1e30}; mounts.hi = {-1e30, -1e30, -1e30};
            for (const NifShape& s : nif.shapes)
                for (const auto& p : s.points)
                    for (size_t k = 0; k < 3; ++k) { const double c = double(p[k == 0 ? 0 : 3 - k]); mounts.lo[k] = std::min(mounts.lo[k], c); mounts.hi[k] = std::max(mounts.hi[k], c); }
            int stock_textures = 0;
            bool glow = false;
            for (const NifShape& s : nif.shapes) {
                const std::string name = lower(s.texture);
                if (name.empty() || textures.count(name)) continue;
                const Source::File* t = name.find_first_of("/\\") == std::string::npos ? find(dir_of(low), name) : nullptr;
                if (!t) { if (item.error == ModelError::None) fail(ModelError::MissingTexture, s.texture); continue; }
                textures[name] = t;
                const auto [it, first] = checked.emplace(t, Checked{});
                if (first) {
                    const auto bytes = t->read();
                    it->second.crc = uint32_t(crc32(0, bytes.data(), uInt(bytes.size())));
                    it->second.mask = has_mask(read_tga(bytes));
                    it->second.ok = true;
                }
                if (!it->second.ok) { fail(ModelError::Unreadable, s.texture); continue; }
                stock_textures += stock(it->second.crc);
                glow = glow || (name.find("_glow") != std::string::npos && it->second.mask);
            }
            if (stock(uint32_t(crc32(0, data.data(), uInt(data.size())))) || (stock_textures && size_t(stock_textures) * 2 >= textures.size())) fail(ModelError::Stock);
            else if (item.error == ModelError::None && !glow) fail(ModelError::NoGlow);
        } catch (const std::exception& e) { fail(ModelError::Unreadable, e.what()); }
        if (item.error == ModelError::None) {
            const std::string rel = pack + "/" + safe(base_of(dir_of(f.path)));
            auto put = [&](const std::string& name, const std::vector<uint8_t>& bytes) {
                if (!written.insert(rel + "/" + name).second) return;
                fs::create_directories(fs::path(dir_) / rel);
                formats::write_file((fs::path(dir_) / rel / name).string(), bytes);
            };
            try {
                for (const auto& [name, t] : textures) {
                    put(name, t->read());
                    std::string shine = name.substr(0, name.rfind('.'));
                    if (const size_t g = shine.find("_glow"); g != std::string::npos) shine.erase(g, 5);
                    for (const char* end : {"_specular.tga", "_spec.tga"})   // both spellings occur
                        if (const Source::File* sp = find(dir_of(low), shine + end)) { put(shine + "_specular.tga", sp->read()); break; }
                }
                const std::string name = safe(item.model) + ".nif";
                put(name, data);
                std::string skins;
                for (const auto& [tex, t] : textures) {
                    if (tex.find("_glow") == std::string::npos) continue;
                    for (const auto& other : src.files) {
                        const std::string p = lower(other.path), b = base_of(p);
                        if (dir_of(p) != dir_of(lower(t->path)) || !ends_with(p, "_glow.tga") || textures.count(b) || other.size < 100000) continue;
                        const auto [it, first] = similar.emplace(std::pair(t, &other), false);
                        if (first) try { it->second = same_layout(read_tga(t->read()), read_tga(other.read())); } catch (const std::exception&) {}
                        if (!it->second) continue;
                        const std::string own = stem_of(other.path);
                        skins += safe(own.substr(0, own.size() - 5)) + " = " + tex + "|" + b + "\n";
                        put(b, other.read());
                    }
                }
                if (const Source::File* hp = hardpoints(base_of(low))) {
                    const auto text = hp->read();
                    mounts.mounts = parse_hardpoints({text.begin(), text.end()});
                    if (const std::string m = write_mounts(mounts); !mounts.mounts.empty()) put(safe(item.model) + ".mounts", {m.begin(), m.end()});
                }
                if (!skins.empty()) put(safe(item.model) + ".skins", {skins.begin(), skins.end()});
                fresh.push_back(rel + "/" + name);
            } catch (const std::exception& e) { fail(ModelError::Unreadable, e.what()); }
        }
        rep.items.push_back(std::move(item));
    }
    if (rep.items.empty()) {   // pure weapon package: per weapon the largest readable sound; other weapons keep theirs
        std::map<std::string, std::pair<size_t, std::vector<uint8_t>>> best;
        for (const auto& f : src.files) {
            const std::string weapon = weapon_of_file(base_of(f.path));
            if (weapon.empty() || f.size > 8000000 || (best.count(weapon) && best[weapon].first >= f.size)) continue;
            try { auto bytes = f.read(); read_wav(bytes); best[weapon] = {f.size, std::move(bytes)}; } catch (const std::exception&) {}
        }
        if (best.empty()) { rep.error = ModelError::NoModel; return rep; }
        try {
            fs::create_directories(utf8(sound_dir()));
            for (const auto& [weapon, s] : best) { formats::write_file(sound_dir() + "/" + weapon + ".wav", s.second); rep.sounds.push_back(weapon); }
            for (const auto& f : src.files)
                if (ends_with(lower(f.path), ".txt") && f.size < 200000) formats::write_file(sound_dir() + "/" + pack + " " + safe(stem_of(f.path)) + ".txt", f.read());
        } catch (const std::exception&) { rep.error = ModelError::Unreadable; }
        return rep;
    }
    if (!rep.taken()) return rep;
    for (const auto& f : src.files)   // readme files: names of the authors stay with the model
        if (ends_with(lower(f.path), ".txt") && f.size < 200000)
            try { formats::write_file((fs::path(dir_) / pack / (safe(stem_of(f.path)) + ".txt")).string(), f.read()); } catch (const std::exception&) {}
    scan();
    for (const Hint& h : kHints) {   // ships not yet assigned get the best new suggestion
        if (assigned(h.ship)) continue;
        const Model* best = nullptr;
        for (const Model& m : models_)
            if (std::find(fresh.begin(), fresh.end(), m.file.substr(0, m.file.rfind('|'))) != fresh.end() && model_match(h.ship, m) > (best ? model_match(h.ship, *best) : 0)) best = &m;
        if (!best) continue;
        rep.assigned.emplace_back(h.ship, best->name);
        assign_[h.ship] = best->file;
    }
    save();
    return rep;
}

} // namespace sfa::remaster
