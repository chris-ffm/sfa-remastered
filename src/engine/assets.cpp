// Files of the game: images, screen definitions, string tables, palettes, CD list
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"

namespace sfa::engine {

const formats::Rgba* Engine::gfx_rgba(const std::string& name, bool transparent) const {
    std::string key = lower(name) + (transparent ? "#t" : "#o");
    auto it = gfx_cache_.find(key);
    if (it != gfx_cache_.end()) return &it->second;
    std::string n = name;
    auto dot = n.rfind('.');
    if (dot != std::string::npos) n = n.substr(0, dot);
    std::string p = find("gfx/" + n + ".pcx");
    if (p.empty()) return nullptr;
    try {
        formats::Indexed img = formats::read_pcx(formats::read_file(p));
        auto& slot = const_cast<Engine*>(this)->gfx_cache_[key];
        slot = formats::to_rgba(img, nullptr, transparent ? 0 : -1);
        return &slot;
    } catch (...) { return nullptr; }
}

const formats::Rgba* Engine::gfx_remapped(const std::string& name, bool transparent, bool remap) const {
    if (pal_tables_.size() < 32768) return gfx_rgba(name, transparent);
    const std::string key = lower(name) + (transparent ? "#t" : "#o") + (remap ? "#m" : "#r") + std::to_string(pal_gen_);
    auto it = gfx_cache_.find(key);
    if (it != gfx_cache_.end()) return &it->second;
    std::string n = name;
    auto dot = n.rfind('.');
    if (dot != std::string::npos) n = n.substr(0, dot);
    std::string p = find("gfx/" + n + ".pcx");
    if (p.empty()) return nullptr;
    try {
        formats::Indexed img = formats::read_pcx(formats::read_file(p));
        formats::Indexed out = img;
        if (remap) {
            const auto map = formats::palette_remap(img.palette, pal_tables_);
            for (auto& px : out.pixels) px = map[px];
        }
        auto& slot = const_cast<Engine*>(this)->gfx_cache_[key];
        slot = formats::to_rgba(out, &pal_, transparent ? 0 : -1);
        return &slot;
    } catch (...) { return nullptr; }
}

const formats::Rgba* Engine::gfx_fit(const std::string& name, int w, int h, bool transparent, int sx, int sy, int sw, int sh) const {
    std::string key = lower(name) + (transparent ? "#t" : "#o") + "#f" + std::to_string(w) + "x" + std::to_string(h) + "#" + std::to_string(pal_gen_);
    if (sw > 0 && sh > 0) key += "#" + std::to_string(sx) + "," + std::to_string(sy) + "," + std::to_string(sw) + "," + std::to_string(sh);
    auto it = gfx_cache_.find(key);
    if (it != gfx_cache_.end()) return &it->second;
    std::string n = name;
    if (const auto dot = n.rfind('.'); dot != std::string::npos) n = n.substr(0, dot);
    const std::string p = find("gfx/" + n + ".pcx");
    if (p.empty()) return nullptr;
    try {
        formats::Indexed img = formats::read_pcx(formats::read_file(p));
        const auto map = formats::palette_remap(img.palette, pal_tables_);   // 0x406960 → 0x406810
        for (auto& px : img.pixels) px = map[px];
        if (sw > 0 && sh > 0) {   // clip 0x53dfd0
            formats::Indexed part = img;
            part.width = sw; part.height = sh;
            part.pixels.assign(size_t(sw) * size_t(sh), 0);
            for (int y = 0; y < sh; ++y)
                for (int x = 0; x < sw; ++x)
                    if (sx + x < img.width && sy + y < img.height)
                        part.pixels[size_t(y) * size_t(sw) + size_t(x)] = img.pixels[size_t(sy + y) * size_t(img.width) + size_t(sx + x)];
            img = std::move(part);
        }
        if (w <= 0 || h <= 0) { w = img.width; h = img.height; }   // own size
        auto& slot = const_cast<Engine*>(this)->gfx_cache_[key];
        slot = formats::to_rgba(formats::scale_indexed(img, w, h), pal_tables_.size() >= 32768 ? &pal_ : nullptr, transparent ? 0 : -1);
        return &slot;
    } catch (...) { return nullptr; }
}

const data::ScreenDef* Engine::screen_def(const std::string& file) const {
    std::string key = lower(file);
    auto it = screens_.find(key);
    if (it != screens_.end()) return &it->second;
    std::string p = find("screens/" + key);
    if (p.empty()) return nullptr;
    auto b = formats::read_file(p);
    return &const_cast<Engine*>(this)->screens_.emplace(key, data::parse_screendef(std::string(b.begin(), b.end()))).first->second;
}

const data::StringDb& Engine::strings(const std::string& file) {
    std::string key = lower(file);
    auto it = sdb_.find(key);
    if (it != sdb_.end()) return it->second;
    data::StringDb db;
    auto b = read_rel("strings/" + key + language_sdb_suffix(language_) + ".sdb");   // "%s%s.SDB" with the language suffix (0x538370)
    if (b.empty()) b = read_rel("strings/" + key + "en.sdb");   // port: the expansion exists in English only
    if (!b.empty()) db = data::parse_sdb(b);
    return sdb_.emplace(key, std::move(db)).first->second;
}

void Engine::load_palette_table(const std::string& name) {
    const std::vector<uint8_t> raw = load_asset("palettes", name, ".pal");
    formats::GamePalette g = formats::read_pal(raw);
    // loader 0x54e9c0: entries with a value above 0x3f become black (0x54ea61–0x54ea8d, bl = 0), e.g. entries 0 and 255 of COLOR.PAL (ff ff ff)
    for (size_t i = 0; i < 256 && i * 3 + 2 < raw.size(); ++i)
        if (raw[i * 3] > 0x3f || raw[i * 3 + 1] > 0x3f || raw[i * 3 + 2] > 0x3f) g.palette[i] = {0, 0, 0};
    pal_ = g.palette;
    pal_tables_ = std::move(g.tables);
    pal_valid_ = g.valid;
    ++pal_gen_;
}

// display (mapped = true: colours transferred into the current palette through table 0) or displayraw (the image's own palette)
void Engine::show_gfx(const std::string& name, bool mapped, const Window& w) {
    if (w.w >= 640 && w.h >= 480) fb_picture_ = lower(name);
    formats::Indexed img = formats::read_pcx(load_asset("gfx", name, ".pcx"));
    if (mapped && img.has_palette && pal_tables_.size() >= 32768) {
        for (auto& px : img.pixels) {
            const auto c = img.palette[px];
            px = pal_tables_[size_t((c.r >> 3) << 10 | (c.g >> 3) << 5 | (c.b >> 3))];
        }
    }
    for (int y = 0; y < img.height && y < w.h; ++y)
        for (int x = 0; x < img.width && x < w.w; ++x) {
            int dx = w.x + x, dy = w.y + y;
            if (dx >= 0 && dx < 640 && dy >= 0 && dy < 480) fb_[size_t(dy) * 640 + size_t(dx)] = img.pixels[size_t(y) * size_t(img.width) + size_t(x)];
        }
}

// status bar (Widget.c 0x5420c0): first the whole background image, then the bar image up to the fill level (columns 0 … width·fraction)
void Engine::draw_status_bar(double fraction) {
    const auto& b = status_bar_;
    const int cut = int(std::clamp(fraction, 0.0, 1.0) * b.back.width);
    for (int row = 0; row < b.back.height; ++row)
        for (int col = 0; col < b.back.width; ++col) {
            const int dx = b.x + col, dy = b.y + row;
            if (dx < 0 || dx >= 640 || dy < 0 || dy >= 480) continue;
            const auto& src = col < cut ? b.bar : b.back;
            fb_[size_t(dy) * 640 + size_t(dx)] = src.pixels[size_t(row) * size_t(src.width) + size_t(col)];
        }
}

// CDLIST.LST (0x4444e0): lines "name,name,…" or "<cd>:name,…"; names are case-insensitive
bool Engine::cd_list_has(const std::string& name) {
    const auto raw = read_rel("cdlist.lst");
    const std::string list = lower(std::string(raw.begin(), raw.end())), want = lower(name);
    for (size_t pos = 0; pos < list.size();) {
        size_t nl = list.find_first_of("\r\n", pos);
        if (nl == std::string::npos) nl = list.size();
        const std::string line = list.substr(pos, nl - pos);
        const size_t colon = line.find(':');
        for (size_t b = colon == std::string::npos ? 0 : colon + 1; b <= line.size();) {
            size_t e = line.find(',', b);
            if (e == std::string::npos) e = line.size();
            if (line.substr(b, e - b) == want) return true;
            b = e + 1;
        }
        pos = nl + 1;
    }
    return false;
}

} // namespace sfa::engine
