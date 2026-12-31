#include "engine/savegame.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace sfa::engine {

using script::Cell;

std::string format_save_index(const SlotNames& names) {
    std::string o;
    for (int i = 0; i < kSaveSlots; ++i) o += std::to_string(i) + ":" + names[size_t(i)] + "\n";   // fprintf(file, "%d:%s\n") in 0x449190
    return o;
}

SlotNames parse_save_index(const std::string& text) {
    SlotNames n;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r')) line.pop_back();
        const size_t colon = line.find(':');
        if (colon == std::string::npos || colon == 0) continue;
        int idx = 0;
        bool ok = true;
        for (size_t i = 0; i < colon; ++i) { if (line[i] < '0' || line[i] > '9') { ok = false; break; } idx = idx * 10 + (line[i] - '0'); if (idx >= kSaveSlots) { ok = false; break; } }
        if (ok) n[size_t(idx)] = line.substr(colon + 1);
    }
    return n;
}

namespace {
void put32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i))); }
void put16(std::vector<uint8_t>& o, uint16_t v) { o.push_back(uint8_t(v)); o.push_back(uint8_t(v >> 8)); }
void putstr(std::vector<uint8_t>& o, const std::string& s) { put16(o, uint16_t(s.size())); o.insert(o.end(), s.begin(), s.end()); }

struct Reader {
    const std::vector<uint8_t>& b;
    size_t p = 0;
    bool ok = true;
    uint32_t u32() { if (p + 4 > b.size()) { ok = false; return 0; } uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(b[p + size_t(i)]) << (8 * i); p += 4; return v; }
    uint16_t u16() { if (p + 2 > b.size()) { ok = false; return 0; } uint16_t v = uint16_t(b[p] | (b[p + 1] << 8)); p += 2; return v; }
    std::string str() { const uint16_t n = u16(); if (!ok || p + n > b.size()) { ok = false; return {}; } std::string s(b.begin() + long(p), b.begin() + long(p + n)); p += n; return s; }
};
constexpr uint32_t kMagic = 0x58414653;   // "SFAX"
constexpr uint32_t kVersion = 2;   // 2: owner per variable (1 without, still read)
} // namespace

std::vector<uint8_t> serialize_exports(const ExportSet& e) {
    std::vector<uint8_t> o;
    put32(o, kMagic);
    put32(o, kVersion);
    put32(o, uint32_t(e.vars.size()));
    for (const auto& [name, c] : e.vars) {
        putstr(o, name);
        const auto ow = e.owners.find(name);
        putstr(o, ow == e.owners.end() ? std::string() : ow->second);
        put16(o, c.t);
        put32(o, c.v);
        if (c.t == script::T_DSTR) { const auto it = e.strings.find(name); putstr(o, it == e.strings.end() ? std::string() : it->second); }
    }
    return o;
}

bool deserialize_exports(const std::vector<uint8_t>& bytes, ExportSet& out) {
    Reader r{bytes};
    if (r.u32() != kMagic) return false;
    const uint32_t ver = r.u32();
    if (ver != 1 && ver != kVersion) return false;
    const uint32_t n = r.u32();
    ExportSet tmp;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        const std::string name = r.str();
        if (ver >= 2) { std::string ow = r.str(); if (!ow.empty()) tmp.owners[name] = std::move(ow); }
        Cell c;
        c.t = r.u16();
        c.v = r.u32();
        if (!r.ok) break;
        if (c.t == script::T_DSTR) tmp.strings[name] = r.str();
        tmp.vars[name] = c;
    }
    if (!r.ok || r.p != bytes.size()) return false;
    out = std::move(tmp);
    return true;
}

std::string SaveStore::slot_path(int slot) const {
    char buf[32];
    std::snprintf(buf, sizeof buf, "saveg%02d.sav", slot);
    return (std::filesystem::path(dir_) / buf).string();
}

SlotNames SaveStore::load_index() const {
    std::ifstream f((std::filesystem::path(dir_) / "savegame.sav").string(), std::ios::binary);
    if (!f) return {};
    return parse_save_index(std::string(std::istreambuf_iterator<char>(f), {}));
}

bool SaveStore::save_index(const SlotNames& names) const {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    std::ofstream f((std::filesystem::path(dir_) / "savegame.sav").string(), std::ios::binary | std::ios::trunc);
    if (!f) return false;   // original: "Couldn't open savegame for write"
    const std::string t = format_save_index(names);
    f.write(t.data(), std::streamsize(t.size()));
    return bool(f);
}

bool SaveStore::write_slot(int slot, const ExportSet& e) const {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    std::ofstream f(slot_path(slot), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const auto b = serialize_exports(e);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    return bool(f);
}

bool SaveStore::read_slot(int slot, ExportSet& e) const {
    std::ifstream f(slot_path(slot), std::ios::binary);
    if (!f) return false;
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    return deserialize_exports(b, e);
}

} // namespace sfa::engine
