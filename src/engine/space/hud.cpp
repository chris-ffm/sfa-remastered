// Cockpit displays (radar, speed, phasers, photons, alert, damage diagrams) according to the SDF files.
// The drawing rules come from the exe: widget painter FUN_005200b0 (dispatch by type bit), radar FUN_00521670,
// damage diagram FUN_00521e40.
#include "engine/engine.hpp"
#include "formats/flc.hpp"
#include "formats/mve.hpp"

#include "game/flight.hpp"
#include "render/text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace sfa::engine {

using Color = formats::Rgb;

// drawing surface: a rectangle of the picture (display), all coordinates relative to it, the clip is respected.
struct HudPane {
    formats::Rgba& img;
    int x0, y0, w, h;
    std::vector<uint8_t> below = {};   // picture under a transparent display (keep_below), otherwise empty
    void put(int x, int y, Color c) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const int px = x0 + x, py = y0 + y;
        if (px < 0 || py < 0 || px >= img.width || py >= img.height) return;
        uint8_t* d = &img.data[(size_t(py) * size_t(img.width) + size_t(px)) * 4];
        d[0] = c.r; d[1] = c.g; d[2] = c.b; d[3] = 255;
    }
    void hline(int xa, int xb, int y, Color c) { for (int x = std::min(xa, xb); x <= std::max(xa, xb); ++x) put(x, y, c); }
    void vline(int x, int ya, int yb, Color c) { for (int y = std::min(ya, yb); y <= std::max(ya, yb); ++y) put(x, y, c); }
    void rect(int xa, int ya, int xb, int yb, Color c) { hline(xa, xb, ya, c); hline(xa, xb, yb, c); vline(xa, ya, yb, c); vline(xb, ya, yb, c); }
    void fill(int xa, int ya, int xb, int yb, Color c) { for (int y = ya; y <= yb; ++y) hline(xa, xb, y, c); }
    void keep_below() {
        below.assign(size_t(w) * size_t(h) * 4, 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (x0 + x >= 0 && y0 + y >= 0 && x0 + x < img.width && y0 + y < img.height)
                    std::copy_n(&img.data[(size_t(y0 + y) * size_t(img.width) + size_t(x0 + x)) * 4], 4, &below[(size_t(y) * size_t(w) + size_t(x)) * 4]);
    }
    // rectangle to index 0 (0x54e2e0): black, in a transparent display the picture underneath
    void erase(int xa, int ya, int bw, int bh) {
        for (int y = std::max(0, ya); y < std::min(h, ya + bh); ++y)
            for (int x = std::max(0, xa); x < std::min(w, xa + bw); ++x) {
                const uint8_t* b = below.empty() ? nullptr : &below[(size_t(y) * size_t(w) + size_t(x)) * 4];
                put(x, y, b ? Color{b[0], b[1], b[2]} : Color{0, 0, 0});
            }
    }
    // graphic with colour key (alpha 0 = transparent); sx/sw cut a strip out of the source (for the speed display)
    void blit(const formats::Rgba& src, int dx, int dy, int sx = 0, int sw = -1) {
        if (sw < 0) sw = src.width;
        for (int y = 0; y < src.height; ++y)
            for (int x = 0; x < sw; ++x) {
                const uint8_t* sp = &src.data[(size_t(y) * size_t(src.width) + size_t(sx + x)) * 4];
                if (!sp[3]) continue;
                put(dx + x, dy + y, {sp[0], sp[1], sp[2]});
            }
    }
};




const Engine::CrewClip* Engine::crew_clip(const std::string& name) const {
    const std::string key = lower_(name);
    auto it = crew_clips_.find(key);
    if (it == crew_clips_.end()) {
        CrewClip c;
        const std::string mve = find("movies/" + key + ".mve"), mra = find("movies/" + key + ".mra");
        if (!mve.empty() && !mra.empty()) {
            try {
                formats::Mve m = formats::read_mve(formats::read_file(mve));
                formats::Mra a = formats::read_mra(formats::read_file(mra));
                c.frame_ms = m.frame_ms;
                formats::Mve::Player pl(m);
                size_t k = 0;
                while (pl.next() && k < a.frames.size()) {
                    formats::Rgba f = formats::to_rgba(pl.image(), nullptr, -1);
                    if (f.width == a.width && f.height == a.height)
                        for (size_t i = 0; i < a.frames[k].size(); ++i) f.data[i * 4 + 3] = a.frames[k][i];
                    c.frames.push_back(std::move(f));
                    ++k;
                }
            } catch (...) { c.frames.clear(); }
        }
        it = crew_clips_.emplace(key, std::move(c)).first;
    }
    return it->second.frames.empty() ? nullptr : &it->second;
}

void Engine::draw_crew(formats::Rgba& img, const data::ScreenDef& sd, bool replay) const {
    struct Group { int x = 0, y = 0; std::vector<std::string> clips; };
    std::map<std::string, Group> groups;
    std::vector<std::string> order;
    for (const auto& line : sd.other) {
        const bool add = line.compare(0, 13, "addbridgeanim") == 0;
        if (!add && line.compare(0, 11, "bridgeanim ") != 0) continue;
        const std::string rest = line.substr(add ? 14 : 11);
        std::vector<std::string> f;
        for (size_t a = 0, b; a <= rest.size(); a = b + 1) { b = rest.find(',', a); if (b == std::string::npos) b = rest.size(); f.push_back(rest.substr(a, b - a)); }
        if (f.empty()) continue;
        Group& g = groups[f[0]];
        if (!add && f.size() >= 4) { g.x = std::atoi(f[1].c_str()); g.y = std::atoi(f[2].c_str()); g.clips.push_back(f[3]); order.push_back(f[0]); }
        else if (add && f.size() >= 2) g.clips.push_back(f[1]);
    }
    for (const auto& name : order) {
        const Group& g = groups[name];
        if (g.clips.empty()) continue;
        CrewState& st = crew_state_[screen_ + "/" + name];
        const CrewClip* c = st.clip >= 0 ? crew_clip(g.clips[size_t(st.clip)]) : nullptr;
        // end of clip (or first start): choose a random clip of the group
        if (!c || double(now_) - st.start_ms >= c->frame_ms * double(c->frames.size())) {
            crew_rng_ = crew_rng_ * 1103515245u + 12345u;
            st.clip = int((crew_rng_ >> 16) % g.clips.size());
            st.start_ms = double(now_);
            c = crew_clip(g.clips[size_t(st.clip)]);
        }
        if (!c || replay) continue;
        const size_t k = std::min(c->frames.size() - 1, size_t((double(now_) - st.start_ms) / c->frame_ms));
        const formats::Rgba& f = c->frames[k];
        for (int y = 0; y < f.height; ++y)
            for (int x = 0; x < f.width; ++x) {
                const int px = g.x + x, py = g.y + y;
                if (px < 0 || py < 0 || px >= img.width || py >= img.height) continue;
                const uint8_t* sp = &f.data[(size_t(y) * size_t(f.width) + size_t(x)) * 4];
                if (sp[3] == 0) continue;
                uint8_t* dp = &img.data[(size_t(py) * size_t(img.width) + size_t(px)) * 4];
                for (int ch = 0; ch < 3; ++ch) dp[ch] = uint8_t((int(sp[ch]) * sp[3] + int(dp[ch]) * (255 - sp[3])) / 255);
            }
    }
}

const formats::Rgba* Engine::anim_frame(const std::string& name, uint32_t t_ms, bool opaque) const {
    const std::string key = lower_(name) + (opaque ? "#o" : "");
    auto it = anim_cache_.find(key);
    if (it == anim_cache_.end()) {
        std::pair<int, std::vector<formats::Rgba>> a{70, {}};
        std::string n = lower_(name);
        if (const auto dot = n.rfind('.'); dot != std::string::npos) n = n.substr(0, dot);
        const std::string path = find("anims/" + n + ".flc");
        if (!path.empty()) {
            try {
                formats::Flc f = formats::read_flc(formats::read_file(path));
                a.first = std::max(1, f.speed_ms);
                formats::Flc::Player pl(f);
                auto& idx = anim_indexed_[key];
                while (pl.next()) { a.second.push_back(formats::to_rgba(pl.image(), nullptr, opaque ? -1 : 0)); idx.push_back(pl.image()); }
            } catch (...) { a.second.clear(); }
        }
        it = anim_cache_.emplace(key, std::move(a)).first;
    }
    if (it->second.second.empty()) return nullptr;
    return &it->second.second[size_t(t_ms / uint32_t(it->second.first)) % it->second.second.size()];
}
double Engine::anim_phase(const std::string& name, uint32_t t_ms) const {
    const auto it = anim_cache_.find(lower_(name));
    if (it == anim_cache_.end() || it->second.second.empty()) return 0;
    const uint32_t span = uint32_t(it->second.first) * uint32_t(it->second.second.size());
    return double(t_ms % span) / span;
}

const formats::Rgba* Engine::flc_widget(const std::string& name, bool opaque, bool once) const {
    anim_frame(name, 0, opaque);   // load
    const std::string key = lower_(name) + (opaque ? "#o" : "");
    const auto it = anim_cache_.find(key);
    if (it == anim_cache_.end() || it->second.second.empty()) return nullptr;
    const int64_t delay = it->second.first, now = int64_t(now_);
    const auto [c, fresh] = flc_clocks_.try_emplace(key);
    FlcClock& k = c->second;
    if (fresh) k.last = now - delay - 1;   // 0x41238f–0x41239c
    if (k.last + delay <= now) {           // 0x412522–0x412540
        const int n = int(std::min<int64_t>((now - k.last) / delay, 4));
        k.last = now;
        const int count = int(it->second.second.size());
        k.frame = once ? std::min(k.frame + n, count - 1) : (k.frame + n) % count;
    }
    const size_t f = size_t(std::max(0, k.frame));
    // The widget writes the indices of the FLC raw into the picture buffer; they are seen with the palette of the screen (picture evidence
    // main menu: background of biglogo.flc in the FLC palette (7, 7, 7), with the palette of main.gfx (0, 4, 0); in the stations the
    // station palette coincides with that of the FLC, there the picture stays the same)
    const auto ix = anim_indexed_.find(key);
    if (pal_tables_.size() < 32768 || ix == anim_indexed_.end() || f >= ix->second.size()) return &it->second.second[f];
    if (flc_remap_gen_ != pal_gen_) { flc_remapped_.clear(); flc_remap_gen_ = pal_gen_; }
    const std::string rk = key + "#" + std::to_string(f);
    auto r = flc_remapped_.find(rk);
    if (r == flc_remapped_.end()) r = flc_remapped_.emplace(rk, formats::to_rgba(ix->second[f], &pal_, opaque ? -1 : 0)).first;
    return &r->second;
}

int Engine::hud_index(int r5, int g5, int b5) const {
    const size_t k = size_t((r5 & 31) << 10 | (g5 & 31) << 5 | (b5 & 31));
    return pal_tables_.size() > k ? pal_tables_[k] : 0;
}
formats::Rgb Engine::hud_rgb(int r5, int g5, int b5) const { return pal_color(hud_index(r5, g5, b5)); }

// mixing table 0x54f080: render::mix_pixel
int Engine::shade_index(int index, int level) const {
    // table 1 (0x6336d0) follows in the .PAL behind table 0 and the id "CWEN" (4 bytes, loader 0x54eae0–0x54eb02)
    const size_t k = 32768 + 4 + size_t(index & 255) * 256 + size_t(level & 255);
    return pal_tables_.size() > k ? pal_tables_[k] : index;
}

const Engine::HudFont* Engine::hud_font(int id) const {
    auto it = hud_fonts_.find(id);
    if (it != hud_fonts_.end()) return it->second.ok ? &it->second : nullptr;
    HudFont f;
    f.aaf = id >= 100;
    const auto b = read_rel("font" + std::to_string(f.aaf ? id - 100 : id) + (f.aaf ? ".aaf" : ".fon"));
    if (!b.empty()) { try { if (f.aaf) f.a = formats::read_aaf(b); else f.fon = formats::read_fon(b); f.ok = true; } catch (...) {} }
    auto& slot = hud_fonts_[id];
    slot = std::move(f);
    return slot.ok ? &slot : nullptr;
}
int Engine::font_height(int id) const {
    const HudFont* f = hud_font(id);
    // AAF: height = character height + line spacing (header word 2 + word 5). Derived: button text formula 0x546210 (y = 3 + (H − (height + 1)) / 2,
    // height through the font pointer [0x5d1128]) only gives the position of the original with this (Wine, 2026-11-15: font 103 in the 26 px button, text 2 px higher than with 15).
    // The body of the height function itself was not read.
    return !f ? 0 : f->aaf ? f->a.max_height + f->a.v_gap : f->fon.height;
}
int Engine::text_width(int id, const std::string& s) const {
    const HudFont* f = hud_font(id);
    if (!f) return 0;
    if (f->aaf) return render::text_width_aaf(f->a, s);
    int w = 0;
    for (unsigned char ch : s) w += f->fon.width(ch) + f->fon.spacing;
    return w;
}
int Engine::text_gap(int id) const {   // character spacing per character ([0x5d1138] in the word wrap 0x544340)
    const HudFont* f = hud_font(id);
    return !f ? 0 : f->aaf ? f->a.h_gap : f->fon.spacing;
}
// alternative font rendering: only on the surfaces that frame() delivers (640 × 480 or widescreen)
bool Engine::note_text(formats::Rgba& img, int id, int x, int y, const std::string& s, formats::Rgb c, int clip) const {
    if (external_chars_.none() || img.height != 480 || (img.width != 640 && img.width != external_wide_)) return false;
    for (unsigned char ch : s) if (!external_chars_[ch]) return false;
    TextLayer& layer = text_[img.width != 640];
    if (layer.width != img.width) return false;
    layer.add(img, {id, x, y, text_width(id, s), s, c, 0, {}, {}, {}, 0}, font_height(id), clip);
    return true;
}
bool Engine::note_image(formats::Rgba& img, const std::string& name, const formats::Rgba* pixels, int x, int y, int w, int h, TextRun::Clip clip, formats::Rgb c, double phase) const {
    if (external_chars_.none() || img.height != 480 || (img.width != 640 && img.width != external_wide_)) return false;
    const std::string key = lower_(name);
    TextLayer& layer = text_[img.width != 640];
    if (!external_images_.count(key) || layer.width != img.width) return false;
    layer.add_image(img, {0, x, y, w, {}, c, h, {}, key, clip, now_, phase}, pixels);
    return true;
}
bool Engine::note_globe(formats::Rgba& img, const ShipInst& object, const data::Body& b, formats::Rgb c, double radius, double cx, double cy, TextRun::Clip clip) const {
    const int r = int(std::ceil(radius)) + 1;
    if (!note_image(img, TextRun::kGlobe, nullptr, int(cx) - r, int(cy) - r, 2 * r, 2 * r, clip, c, radius)) return false;
    const bool sun = b.kind == data::BodyKind::Sun;
    text_[img.width != 640].runs.back().globe = {body_key(object.system, b), sun ? b.texture() + 1 : b.texture() - 7, sun};
    return true;
}
void Engine::blit_named(formats::Rgba& img, const std::string& name, const formats::Rgba* pic, int sx, int sy, int w, int h, int dx, int dy, double phase) const {
    if (!pic) return;
    const int cw = std::min(w, pic->width - sx), ch = std::min(h, pic->height - sy);
    if (!note_image(img, name, pic, dx - sx, dy - sy, pic->width, pic->height, {dx, dy, cw, ch}, {}, phase)) blit_rgba(img, pic, sx, sy, w, h, dx, dy);
}
void Engine::blit_widget(formats::Rgba& img, const std::string& name, int w, int h, int x, int y, bool opaque) const {
    const formats::Rgba* f = flc_widget(name, opaque);
    if (!f) return;
    const std::string key = lower_(name) + (opaque ? "#o" : "");
    const auto& anim = anim_cache_.at(key);
    const FlcClock& k = flc_clocks_.at(key);   // between the frames of the film the phase keeps running
    const double part = std::clamp(double(int64_t(now_) - k.last) / anim.first, 0.0, 1.0);
    blit_named(img, name, f, 0, 0, w, h, x, y, (std::max(0, k.frame) + part) / double(anim.second.size()));
}
void Engine::blit_part(formats::Rgba& img, const std::string& name, const formats::Rgba* pic, int sx, int sy, int w, int h, int dx, int dy, double phase) const {
    if (!note_image(img, name, nullptr, dx, dy, w, h, {dx, dy, w, h}, {}, phase)) blit_rgba(img, pic, sx, sy, w, h, dx, dy);
}
void Engine::draw_text(formats::Rgba& img, int id, int x, int y, const std::string& s, formats::Rgb c, bool onto) const {
    const HudFont* f = hud_font(id);
    if (!f || note_text(img, id, x, y, s, f->aaf && pal_tables_.size() >= 32768 ? hud_rgb(c.r >> 3, c.g >> 3, c.b >> 3) : c)) return;   // colour as draw_aaf_mix at full coverage
    if (f->aaf) {
        // mixing table of the original (0x54f080, setup per colour index; application 0x413240): colour C and destination D as 5 bit values (palette >> 1),
        // level v = 1..7: channel = (C·v + D·(7 − v)) / 7 as integer, index through table 0. The text buffer is filled with index 0 beforehand (0x546594)
        // and copied with 0 as transparent (0x567ac5), so D = black; table 0 never returns index 0, all edge pixels are opaque.
        if (pal_tables_.size() >= 32768) {
            const formats::Rgb c5{uint8_t(c.r >> 3), uint8_t(c.g >> 3), uint8_t(c.b >> 3)};   // = palette value (6 bit) >> 1, since 8 bit = 6 bit << 2 | 6 bit >> 4
            render::draw_aaf_mix(img, f->a, x, y, s, c5, [this](int r, int g, int b) { return hud_rgb(r, g, b); }, onto);
        } else {
            render::draw_aaf_rgba(img, f->a, x, y, s, c);
        }
        return;
    }
    int cx = x;
    for (unsigned char ch : s) {   // FUN_005508d0: set bits in the colour, advance = width + spacing
        const int w = f->fon.width(ch);
        for (int gy = 0; gy < f->fon.height; ++gy)
            for (int gx = 0; gx < w; ++gx)
                if (f->fon.pixel(ch, gx, gy)) {
                    const int px = cx + gx, py = y + gy;
                    if (px < 0 || py < 0 || px >= img.width || py >= img.height) continue;
                    uint8_t* d = &img.data[(size_t(py) * size_t(img.width) + size_t(px)) * 4];
                    d[0] = c.r; d[1] = c.g; d[2] = c.b; d[3] = 255;
                }
        cx += w + f->fon.spacing;
    }
}


// button label (FUN_00546210, call with 3, 0, 3, 0): make the font smaller while text width + 1 does not fit the width (lower limit 100,
// flag 0x60b8cc), then x = (width - (text width + 1)) / 2, y = 3 + (height - (font height + 1)) / 2 (division rounded towards zero: CDQ; SUB; SAR)
void Engine::draw_button_text(formats::Rgba& img, int font, int x, int y, int w, int h, const std::string& s, formats::Rgb c, bool onto, int dy) const {
    while (font > 100 && text_width(font, s) + 1 > w) --font;
    const int tw = text_width(font, s) + 1, th = font_height(font) + 1;
    auto half = [](int v) { return v / 2; };
    draw_text(img, font, x + half(w - tw), y + dy + half(h - th), s, c, onto);
}

void Engine::draw_label(formats::Rgba& img, int font, const MenuRect& r, const std::string& s, formats::Rgb c, int dy) const {
    const size_t first = text_[0].runs.size();
    draw_button_text(img, font, r.x, r.y, r.w, r.h, s, c, true, dy);
    center_text(first, r);
}
void Engine::center_text(size_t first, const MenuRect& r) const {
    for (size_t i = first; i < text_[0].runs.size(); ++i)
        if (text_[0].runs[i].image.empty()) text_[0].runs[i].clip = {r.x, r.y, r.w, r.h};
}

// section value after 0x521e40 (loader 0x51ad40): `radarSection:file:names[:on]`, names separated by commas, per name first a
// resource (0x512630: roots ship+0x328 and their children, kind 2 → health +0x3c), otherwise a system (0x5125e0, kind 1 → 1 − damage
// +0x20 / hit points +0x24). The counter +0x20 rises before the search (0x51ae99): an unknown name counts as 0. Mean = sum / counter.
// Not rebuilt: colouring [0x62baf1] (0x522065) with +0x22 = 0 without a system and without a switched-on resource; +0x22 = 0 only with a third
// field ≠ "on" (0x51ae3d, text 0x5caf3c), which occurs in no SHP file.
double Engine::section_health(const ShipInst& s, const std::string& names) const {
    float sum = 0.f;   // sum and mean as float ([esp+0x1c])
    int count = 0;
    size_t a = 0;
    while (true) {
        const size_t b = names.find(',', a);
        const std::string n = names.substr(a, b == std::string::npos ? std::string::npos : b - a);
        ++count;
        if (const int r = s.power.find(n); r >= 0) {
            const auto& res = s.power.res[size_t(r)];
            if (!res.destroyed) sum += res.health;
        } else if (const int y = s.power.find_system(n); y >= 0) {
            const auto& sy = s.power.systems[size_t(y)];
            if (sy.hit_points != 0) sum = float(double(sum) - double(sy.damage) / double(sy.hit_points) + 1.0);   // 0x521f39: fild/fild/fdivp, + 1,0 (0x5a7d18)
        }
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return count ? double(sum / float(count)) : 1.0;
}

const formats::Indexed* Engine::mask_image(const std::string& rel_no_ext) const {
    const std::string key = Engine::lower_(rel_no_ext);
    auto it = rad_cache_.find(key);
    if (it != rad_cache_.end()) return it->second.pixels.empty() ? nullptr : &it->second;
    auto& slot = rad_cache_[key];
    const std::string p = find(key + ".pcx");
    if (p.empty()) return nullptr;
    try { slot = formats::read_pcx(formats::read_file(p)); return &slot; } catch (...) { return nullptr; }
}

// path of a .rad file (0x440d90, branch 0x442da9): "ships/" + name up to the first '_' (strchr 0x596d70; without '_' up to the first '.')
// + "/damage/" + name without extension + ".pcx". The folder comes from the file name, not from the ship: MEL2 (Ezili) names mel.rad → ships/mel/.
const formats::Indexed* Engine::rad_image(const std::string& file) const {
    std::string n = Engine::lower_(file);
    if (const auto dot = n.rfind('.'); dot != std::string::npos) n.resize(dot);
    auto cut = file.find('_');
    if (cut == std::string::npos) cut = file.find('.');
    return mask_image("ships/" + Engine::lower_(file.substr(0, cut)) + "/damage/" + n);
}

// mask (FUN_00579410): every non-empty pixel becomes table1[colour][value/2] in the palette. Empty is only the raw PCX index 0: 0x517fc9 loads
// the file through 0x4068c0 → 0x46e720 without conversion, 0x5799b0 turns every byte 0 into a skipped run (0x579a3f), everything else covers.
// Shield masks (loader 0x51b4e0 with kind 2, 0x51b532–0x51b551) first set every byte below 0x10 to 0: their background (e.g. index 11 in
// GRIS_FOR.PCX) becomes transparent. Sections (kind 1) stay raw. Call with empty_below = 0x10 for shields, otherwise 1.
static void paint_mask(HudPane& pane, const formats::Indexed& m, const std::function<formats::Rgb(int)>& col_of_level, int empty_below = 1) {
    const int ox = (pane.w - int(m.width)) / 2, oy = (pane.h - int(m.height)) / 2;
    for (int y = 0; y < int(m.height); ++y)
        for (int x = 0; x < int(m.width); ++x) {
            const uint8_t v = m.pixels[size_t(y) * size_t(m.width) + size_t(x)];
            if (v >= empty_below) pane.put(ox + x, oy + y, col_of_level(v >> 1));
        }
}

Engine::ShieldRise& Engine::shields_raised(int key, bool up, bool replay) const {
    constexpr uint32_t full = TextRun::Plan::kRise;
    const auto [it, fresh] = shield_rise_.try_emplace(key);
    ShieldRise& r = it->second;
    const uint32_t gone = now_ - r.seen;
    if (fresh || gone > 500) {   // the display was off: no late setup
        r.raised = up && !replay ? full : 0;
        r.lit = up && !replay ? 1.f : 0.f;
    } else {
        r.raised = up ? std::min(r.raised + gone, full) : r.raised - std::min(gone, r.raised);
        r.lit = std::clamp(r.lit + (up ? float(gone) / float(full) : -float(gone) / float(TextRun::Plan::kFall)), 0.f, 1.f);
    }
    r.seen = now_;
    return r;
}

void Engine::draw_damage_diagram(HudPane& pane, const ShipInst& s, int mask, bool is_target, double distance) const {
    const std::string id = Engine::lower_(s.def.id);
    auto img = [&](const std::string& file) { return rad_image(file); };
    const int green = hud_index(0, 31, 0);
    const formats::Rgb txt = pal_color(green);
    auto colour_for = [&](int idx) { return [this, idx](int level) { return pal_color(shade_index(idx, level)); }; };
    int self = -1;
    for (size_t i = 0; i < ships_.size() && self < 0; ++i) if (&ships_[i] == &s) self = int(i);
    const ShipInst* pl = player_ >= 0 && size_t(player_) < ships_.size() ? &ships_[size_t(player_)] : nullptr;
    const bool obj = s.def.id.empty();
    const int q = (is_target && !obj && pl) ? target_quality_for(*pl, s) : 0;
    if (is_target && obj) {
        // FUN_00522360 / 0x534de0 / 0x468e45: object target mask (celestial bodies RDR%02dSUN/PLT.PCX, asteroids GFX/RDR01AST.PCX) in green through table 1
        if (const data::Body* b = const_cast<Engine*>(this)->object_body(s)) {
            const int tex = b->texture();
            if (note_globe(pane.img, s, *b, txt, 53, pane.x0 + pane.w / 2.0, pane.y0 + pane.h / 2.0, {pane.x0, pane.y0, pane.w, pane.h})) return;
            char buf[24];
            std::snprintf(buf, sizeof buf, tex < 8 ? "gfx/rdr%02dsun" : "gfx/rdr%02dplt", tex < 8 ? tex + 1 : tex - 7);
            if (const auto* g = mask_image(buf)) paint_mask(pane, *g, colour_for(green));
        } else if (Engine::lower_(s.def.object_type) == "asteroid") {
            const int side = std::min(pane.w, pane.h), x = pane.x0 + (pane.w - side) / 2, y = pane.y0 + (pane.h - side) / 2;
            if (!s.model.polys.empty() && note_image(pane.img, TextRun::kRock, nullptr, x, y, side, side, {pane.x0, pane.y0, pane.w, pane.h}, txt)) {
                auto plan = std::make_shared<TextRun::Plan>();
                plan->ship = &s;
                text_[pane.img.width != 640].runs.back().plan = std::move(plan);
            } else if (const auto* g = mask_image("gfx/rdr01ast")) paint_mask(pane, *g, colour_for(green));
        }
    } else if (is_target && q > 7) {
        // 0x5203bc: quality > 7 → no damage diagram but SDB 0x63 ("Out of scanning range") centred in green (0x51ff20)
        const std::string& msg = const_cast<Engine*>(this)->strings("sfa_").get(99);
        if (!msg.empty()) draw_text(pane.img, 8, pane.x0 + (pane.w - text_width(8, msg)) / 2, pane.y0 + (pane.h - font_height(8)) / 2, msg, txt);
    } else {
        std::shared_ptr<TextRun::Plan> plan;   // alternative rendering: collect colours and strengths instead of drawing masks
        if (!s.def.radar_base.empty()) if (const auto* g = img(s.def.radar_base)) {
            if (!s.model.polys.empty() && note_image(pane.img, TextRun::kPlan, nullptr, pane.x0, pane.y0, pane.w, pane.h, {pane.x0, pane.y0, pane.w, pane.h})) {
                plan = std::make_shared<TextRun::Plan>(TextRun::Plan{&s, g, txt});
                text_[pane.img.width != 640].runs.back().plan = plan;
            } else paint_mask(pane, *g, colour_for(green));
        }
        // 0x521fc6: at most one blink step per call, at the earliest 50 ms after the last (time compared unsigned); only with sections
        if (!s.def.radar_sections.empty() && now_ - blink_last_ >= 50) {
            if (blink_dir_ == 1) { blink_level_ += 0x1999; if (blink_level_ >= 0x10000) { blink_level_ = 0x10000; blink_dir_ = -1; } }
            else if (blink_dir_ == -1) { blink_level_ -= 0x1999; if (blink_level_ <= 0x1999) { blink_level_ = 0x1999; blink_dir_ = 1; } }
            blink_last_ = now_;
        }
        // a section blinks ([esp+0x18], 0x521eea/0x521f4d) if the player is not the ship itself, has it as target and its sub target
        // (+0x440) is a system of the section (kind 2) or a resource of the section or one of its parent resources (+0x50, kind 1)
        const bool aimed_at = pl && pl != &s && pl->combat.target == self && pl->subtarget.owner == self;
        auto blinks = [&](const std::string& names) {
            if (!aimed_at) return false;
            const auto& st = pl->subtarget;
            for (size_t a = 0;;) {
                const size_t b = names.find(',', a);
                const std::string n = names.substr(a, b == std::string::npos ? std::string::npos : b - a);
                if (int r = s.power.find(n); r >= 0) {
                    if (st.type == 1) for (; r >= 0; r = s.power.res[size_t(r)].parent) if (r == st.idx) return true;
                } else if (const int y = s.power.find_system(n); y >= 0) {
                    if (st.type == 2 && y == st.idx) return true;
                }
                if (b == std::string::npos) return false;
                a = b + 1;
            }
        };
        for (const auto& [file, res] : s.def.radar_sections) {
            const auto* g = img(file);
            if (plan) plan->sections.push_back({g, txt});
            if (!g) continue;
            const double h = section_health(s, res);
            // 0x522053: disabled ship (ship+0x1cc & 0x400) → every section red [0x6332d0], before all other rules
            int idx = s.combat.disabled ? hud_index(31, 0, 0)
                    : h >= 0.75 ? hud_index(0, 31, 0) : float(h) >= 0.4f ? hud_index(31, 31, 0) : hud_index(31, 0, 0);   // 0x522087: ≥ 0.75 (0x5a7dac) [0x62bab0], ≥ 0x3ecccccd [0x6336b0], otherwise [0x6332d0]
            // 0x5220b6: only the health colours blink (the disable branch jumps past at 0x522063): byte[0x6336d0 + colour·256 + level >> 9]
            if (!s.combat.disabled && blinks(res)) idx = shade_index(idx, blink_level_ >> 9);
            if (plan) plan->sections.back().color = pal_color(idx);
            else paint_mask(pane, *g, colour_for(idx));
        }
        // shields: all 6 masks (+0x20..+0x34 in 0x51b280/0x522115–0x5222f9): <ship>_<suffix>.pcx, fallback gfx/<suffix>.pcx
        // (0x51b380: "%s_%s.rad", otherwise "%s.gfx" → e.g. gfx/top.pcx, gfx/bot.pcx). Level = shield strength*128; only with a shield hull
        // (0x522115: ship+0x278 = 0 → no shields). Base colour 0x522148–0x522156 = byte +0x2c of the first polygon of the shield hull; the
        // loader sets it from the surface (0x59082b: polygon+0x2c = surface+0x48), the surface from COLR (0x5900e7–0x59014b):
        // index = table0[(R>>3)<<10 | (G>>3)<<5 | B>>3]. So every ship has its own shield colour from SHIELD.LWB.
        if (const auto& sm = s.shield_model; !sm.polys.empty() && sm.polys[0].surface >= 0 && size_t(sm.polys[0].surface) < sm.surfaces.size()) {
            const auto& c = sm.surfaces[size_t(sm.polys[0].surface)].color;
            const int team = hud_index(c[0] >> 3, c[1] >> 3, c[2] >> 3);
            const bool shields_destroyed = res_view(s, "shields").destroyed;
            if (plan) plan->shield_color = pal_color(team);
            struct Side { const char* suffix; int idx; const char* res; };
            for (const Side sd : {Side{"for", 1, "ShieldFore"}, Side{"aft", 3, "ShieldAft"}, Side{"str", 2, "ShieldStarboard"},
                                  Side{"prt", 4, "ShieldPort"}, Side{"top", 0, "ShieldTop"}, Side{"bot", 5, "ShieldBottom"}}) {
                // no skipping at strength 0: 0x52213f–0x522172 colours then as well (table1[base colour][0])
                // 0x522139: shield resource not on the grid (+0x40 & 2, e.g. alert level green) → colour 0, the mask drops out
                const int r = s.power.find(sd.res);
                if (plan) plan->shields[size_t(sd.idx)].mask = img(id + "_" + sd.suffix);
                if (r < 0) continue;   // 0x522134: without a shield resource no shield arc
                const bool destroyed = shields_destroyed || s.power.res[size_t(r)].destroyed;
                if (destroyed || !s.power.res[size_t(r)].online) continue;
                const auto* g = img(id + "_" + sd.suffix);
                if (!g) g = mask_image(std::string("gfx/") + sd.suffix);
                if (!g) continue;
                const int lvl = std::clamp(int(s.combat.shield[size_t(sd.idx)] * 128.0), 0, 255);
                // 0x522159–0x522172: colour byte = table1[base colour][ftol(strength · 65536) >> 9] ([0x5a7e68] = 65536.0); drawn like every mask
                // through 0x579410, so per pixel table1[colour byte][value/2]: the brightness levels of the mask file give the gradient
                if (lvl == 0) continue;
                if (plan) { plan->shields[size_t(sd.idx)].level = float(std::min(lvl, 128)) / 128.f; continue; }
                const int colour = shade_index(team, lvl);
                paint_mask(pane, *g, [this, colour](int level) { return pal_color(shade_index(colour, level)); }, 0x10);
            }
        }
        if (plan) {
            const bool up = std::any_of(plan->shields.begin(), plan->shields.end(), [](const auto& sh) { return sh.level > 0; });
            ShieldRise& r = shields_raised(self, up);
            plan->raised = r.raised;
            plan->lit = r.lit;
            if (up) for (size_t i = 0; i < 6; ++i) r.level[i] = plan->shields[i].level;
            else if (r.lit > 0) for (size_t i = 0; i < 6; ++i) plan->shields[i].level = r.level[i];   // lowering runs out with the last strengths
        }
    }
    if (is_target) {
        draw_target_texts(pane, s, mask, distance);
    } else if ((mask & 7) != 0 && s.power.find("cloak") >= 0) {
        // player diagram (0x5211a9–0x521244): cloak status from SFA_GE.SDB (544 cloaked dark red, 543 decloaked blue)
        const bool cloaked_now = (s.cloak & 4) != 0;
        const std::string cst = const_cast<Engine*>(this)->strings("sfa_").get(cloaked_now ? 544 : 543);
        const formats::Rgb ccol = cloaked_now ? hud_rgb(25, 0, 0) : hud_rgb(0, 0, 25);
        draw_text(pane.img, 8, pane.x0 + (pane.w - text_width(8, cst)) / 2, pane.y0 + pane.h - font_height(8) - 3, cst, ccol);
    }
}

// text lines after the mask (0x521192–0x5213c5, font 8), for radar and target damage: 1 distance at (12,2), 2 name bottom centred (ship with
// quality ≤ 7, otherwise always), 4 subtarget top right. 0x51ff20 clears the rectangle of each text to index 0 before it (0x54e2e0).
void Engine::draw_target_texts(HudPane& pane, const ShipInst& s, int mask, double distance) const {
    const formats::Rgb txt = pal_color(hud_index(0, 31, 0));
    const ShipInst* pl = player_ >= 0 && size_t(player_) < ships_.size() ? &ships_[size_t(player_)] : nullptr;
    int self = -1;
    for (size_t i = 0; i < ships_.size() && self < 0; ++i) if (&ships_[i] == &s) self = int(i);
    const bool obj = s.def.id.empty();
    const int q = !obj && pl ? target_quality_for(*pl, s) : 0;
    const auto text = [&](int x, int y, const std::string& t) {
        pane.erase(x, y, text_width(8, t), font_height(8));
        draw_text(pane.img, 8, pane.x0 + x, pane.y0 + y, t, txt);
    };
    if (mask & 1) {
        char b[24];
        if (distance * distance < 1.0e10) std::snprintf(b, sizeof b, "%d  ", int(distance)); else std::snprintf(b, sizeof b, "%dk ", int(distance / 1000.0));
        text(pane.img.width == 640 ? 12 : 0, 2, b);   // widescreen: at the inner margin (kHudMargin)
    }
    if (!obj && q > 7) return;
    if (mask & 2) {
        const std::string lbl = (obj || !pl) ? s.name : ship_label(*pl, s);
        text((pane.w - text_width(8, lbl)) / 2, pane.h - font_height(8) - 4, lbl);
    }
    if ((mask & 4) && pl && pl->subtarget.type != 0 && pl->subtarget.owner == self && pl->subtarget.idx >= 0) {
        const auto& st = pl->subtarget;
        std::string raw;
        if (st.type == 1 && size_t(st.idx) < s.power.res.size()) raw = s.power.res[size_t(st.idx)].name;
        else if (st.type == 2 && size_t(st.idx) < s.power.systems.size()) raw = s.power.systems[size_t(st.idx)].name;
        else if (st.type == 3 && size_t(st.idx) < s.subtargets.size()) raw = s.subtargets[size_t(st.idx)].name;
        else raw = "Invalid subtarget";
        const std::string sub = const_cast<Engine*>(this)->resource_display_name(raw);
        text(pane.w - text_width(8, sub) - 12, 2, sub);
    }
}

std::optional<double> Engine::sensor_glitch_strength(const ShipInst& sh) const {
    const int sr = sh.power.find("sensors");
    if (sr < 0) return std::nullopt;
    const auto& r = sh.power.res[size_t(sr)];
    if (!space_switch_ && !r.online) return std::nullopt;   // 0x520245/0x520306: switched-off sensors in normal space do not flicker
    return game::power_efficiency(sh.power, sr) * (space_switch_ ? 0.6000000238418579 : 1.0);
}

int Engine::target_quality_for(const ShipInst& viewer, const ShipInst& target) const {
    const int sr = viewer.power.find("sensors");
    double eff = 0.0;
    if (sr >= 0 && !viewer.power.res[size_t(sr)].destroyed && viewer.power.res[size_t(sr)].online) {
        const double e = game::power_efficiency(viewer.power, sr);
        if (e > 0.0) eff = space_switch_ ? e * 0.5 : e;
    }
    const game::Vec3 me{viewer.flight.pos[0], viewer.flight.pos[1], viewer.flight.pos[2]};
    const game::Vec3 him{target.flight.pos[0], target.flight.pos[1], target.flight.pos[2]};
    return game::target_quality(sr >= 0, eff, game::range_stage(game::surface_gap_sq(me, him, viewer.radius, target.body_radius > 0 ? target.body_radius : target.radius)));
}

void Engine::apply_radar_noise(formats::Rgba& buf, double strength) const {
    if (buf.width <= 0 || buf.height <= 0) return;
    auto next_rand = [&]() -> int {
        hud_rng_ = hud_rng_ * 1103515245u + 12345u;
        return int((hud_rng_ >> 16) & 0x7fffu);
    };
    if (radar_noise_.until_ms < 0) {
        const int thr = int((1.0 - 1.3333333730697632 * strength) * 32767.0);
        if (thr <= 0 || next_rand() >= thr) return;
        radar_noise_.until_ms = int32_t(now_ + uint32_t(next_rand() % 1000));
        static constexpr int kKinds[3] = {1, 2, 4};
        radar_noise_.kind = kKinds[next_rand() % 3];
    } else if (radar_noise_.until_ms != 0 && int32_t(now_) >= radar_noise_.until_ms) {
        radar_noise_.until_ms = -1;
        return;
    }
    const bool strong = strength <= 0.33;
    const int cmask = strong ? 7 : 3, smask = strong ? 15 : 7, shalf = strong ? 5 : 3;
    int shifts[8];
    for (int& v : shifts) v = shalf - (next_rand() & smask);
    const int w = buf.width, h = buf.height;
    if (radar_noise_.kind == 1) {
        std::fill(buf.data.begin(), buf.data.end(), uint8_t(0));
    } else if (radar_noise_.kind == 2) {
        for (size_t i = 0; i + 3 < buf.data.size(); i += 4) {
            if (!buf.data[i + 3]) continue;
            const int lvl = next_rand() & cmask;
            const double f = double(cmask + 1 - lvl) / double(cmask + 1);
            for (int c = 0; c < 3; ++c) buf.data[i + size_t(c)] = uint8_t(buf.data[i + size_t(c)] * f);
        }
    } else if (radar_noise_.kind == 4) {
        int dx = shifts[next_rand() & 7];
        std::vector<uint8_t> row(size_t(w) * 4);
        for (int y = 0; y < h; ++y) {
            while (dx <= -w) dx += w;
            while (dx >= w) dx -= w;
            uint8_t* dst = &buf.data[size_t(y) * size_t(w) * 4];
            if (dx > 0) {
                const size_t n = size_t(w - dx) * 4, pad = size_t(dx) * 4;
                std::copy_n(dst, n, row.begin());
                std::fill_n(dst, pad, uint8_t(0));
                std::copy_n(row.begin(), n, dst + pad);
            } else if (dx < 0) {
                const int s = -dx;
                const size_t n = size_t(w - s) * 4, off = size_t(s) * 4;
                std::copy_n(dst + off, n, row.begin());
                std::copy_n(row.begin(), n, dst);
                std::fill_n(dst + n, off, uint8_t(0));
            }
            dx += shifts[next_rand() & 7];
        }
    }
}

// all displays of the screen in the order of the SDF lines; after them the frame graphics of the displays.
void Engine::draw_widgets(formats::Rgba& img, const data::ScreenDef& sd, const ShipInst& sh, int pi, bool replay) const {
    const auto& fl = sh.flight;
    const auto& cs = sh.combat;
    const Color green = hud_rgb(0, 31, 0), frame = hud_rgb(0, 19, 0), tick = hud_rgb(15, 15, 0), ruler = hud_rgb(20, 20, 0);
    std::map<std::string, const data::Interface*> itf;
    for (const auto& i : sd.interfaces) itf[i.name] = &i;
    // If radar, player and target damage share a display (SIM.SDF), it shows one of them in turn (action 120, bit order 0x522700)
    auto is_mode = [](const std::string& t) { return t == "radar" || t == "targetdamage" || t == "playerdamage" || t == "billboard"; };
    std::map<std::string, std::vector<std::string>> modes;
    for (const std::string want : {"radar", "targetdamage", "playerdamage", "billboard"})
        for (const auto& w : sd.widgets) if (Engine::lower_(w.type) == want) modes[w.iface].push_back(want);
    std::set<std::string> has_submenu;
    for (const auto& w : sd.widgets) if (Engine::lower_(w.type) == "submenu") has_submenu.insert(w.iface);
    const int tubes = std::max(1, int(cs.photon_banks.size()));
    const int banks = std::max(1, int(cs.phaser_banks.size()));
    auto charge_of = [&](double ready_ms, const char* key, int dflt) {   // charge state 0..1 from ready time and recharge of the .SHP
        int rc = dflt;
        for (const auto& r : sh.def.recharge) if (Engine::lower_(r.first) == key) rc = r.second;
        return 1.0 - std::min(1.0, std::max(0.0, ready_ms - double(now_)) / std::max(1, rc));
    };
    // charge state per bank (banks from the hull model, each charges on its own)
    auto bank_charge = [&](const std::vector<game::Bank>& v, size_t k, const char* key, int dflt) { return k < v.size() ? (v[k].destroyed ? 0.0 : charge_of(v[k].ready_ms, key, dflt)) : 1.0; };
    auto phaser_charge = [&](size_t k) { return bank_charge(cs.phaser_banks, k, "phasers", 2000); };
    auto photon_charge = [&](size_t k) { return bank_charge(cs.photon_banks, k, "photons", 4000); };
    // target of the player if it is displayed, and its distance
    const auto shown_target = [&](double& dist) -> const ShipInst* {
        if (cs.target < 0 || size_t(cs.target) >= ships_.size()) return nullptr;
        const ShipInst& tgs = ships_[size_t(cs.target)];
        if (tgs.system != sh.system || tgs.deleted || !(tgs.combat.alive || !tgs.object_dir.empty() || tgs.body_radius > 0)) return nullptr;
        // +0x438 +8: 0x5029e0 (0x510410) distance squared minus (radius + radius)², displayed as root (0x522400)
        dist = std::sqrt(double(game::surface_gap_sq(fl.pos, tgs.flight.pos, sh.radius, tgs.body_radius > 0 ? tgs.body_radius : tgs.radius)));
        return &tgs;
    };
    // 0x521418 → 0x44d7a0: if the display is not above the 3D window, its buffer is copied opaque (0x54e150), so index 0 is black;
    // otherwise with colour key (0x5779d0/0x54e180)
    const auto over_view = [&](const data::Rect& r) {
        const auto& v = sd.view3d;
        return sd.has_3d && r.x < v.x + v.w && r.y < v.y + v.h && v.x <= r.x + r.w && v.y <= r.y + r.h;
    };
    for (const auto& i : sd.interfaces)
        if (!over_view(i.rect) && std::any_of(sd.widgets.begin(), sd.widgets.end(), [&](const auto& w) { return w.iface == i.name; })) {
            HudPane p{img, i.rect.x, i.rect.y, i.rect.w, i.rect.h};
            p.fill(0, 0, p.w - 1, p.h - 1, {0, 0, 0});
        }
    const auto own_text = [&](PortText text) { return KeyBindings::to_font_bytes(port_text(text, language_)); };   // texts of the alternative rendering in the game language
    // right column of the alternative rendering: radar, phasers, torpedoes, alert display with equal distances between the edges (kHudMargin)
    struct Column { int x = 0, w = 0, weapons = 0, weapons_h = 0, alert = 0, alert_h = 0; } column;
    if (const auto radar = itf.find("radarInterface"); radar != itf.end()) {
        constexpr int phasers = 77, torpedoes = 86;   // heights in weapon_display
        const data::Rect& r = radar->second->rect;
        const int alert_h = r.w * 844 / 1076, alert = 480 - kHudMargin - alert_h, gap = (alert - r.y - r.h - phasers - torpedoes) / 3;   // alert display undistorted (drawing in alert_panel)
        column = {r.x, r.w, r.y + r.h + gap, phasers + gap + torpedoes, alert, alert_h};
    }
    bool impulse_noted = false;   // speed display handed over as TextRun::Impulse: bar and frame (speedIndicator, border1) are omitted
    bool weapons_noted = false;   // weapon displays handed over as TextRun::Weapons: columns, supply count and their frames (FULLSCR.SDF numPhotInt, border2) are omitted
    for (const auto& w : sd.widgets) {
        auto it = itf.find(w.iface);
        if (it == itf.end()) continue;
        const data::Interface& i = *it->second;
        const std::string t = Engine::lower_(w.type);
        // on replay only radar interference, blink phase of the damage display and scrolling of the submenu count.
        if (replay && t != "radar" && t != "playerdamage" && t != "targetdamage" && t != "submenu") continue;
        if (is_mode(t)) {
            if (submenu_ && has_submenu.count(w.iface)) continue;   // 0x5225b0(interface, 8): an open submenu displaces radar/damage display
            const auto& m = modes[w.iface];
            if (m.size() > 1 && m[size_t(radar_display_) % m.size()] != t) continue;
        }
        // alternative full screen HUD: it lets its displays flicker in the nebula itself, radar and own ship then only fail through damaged sensors
        const auto glitch_of = [&](const ShipInst& s) {
            auto g = sensor_glitch_strength(s);
            if (g && space_switch_ && external_on_ && img.width != 640) *g /= 0.6000000238418579;
            return g;
        };
        HudPane p{img, i.rect.x, i.rect.y, i.rect.w, i.rect.h};
        if (t == "targetdamage" && over_view(i.rect)) p.keep_below();
        auto g = [&](size_t k) -> const formats::Rgba* { return k < w.gfx.size() ? gfx_rgba(w.gfx[k], true) : nullptr; };
        // graphic k of the line into the display, from column sx of the source sw columns wide; an alternative rendering only gets name and position
        auto paint = [&](size_t k, const formats::Rgba& pic, int dx, int dy, int sx = 0, int sw = -1) {
            const int cw = sw < 0 ? pic.width : sw, l = std::max(0, dx), top = std::max(0, dy);
            if (!note_image(img, w.gfx[k], &pic, p.x0 + dx - sx, p.y0 + dy, pic.width, pic.height,
                            {p.x0 + l, p.y0 + top, std::min(p.w, dx + cw) - l, std::min(p.h, dy + pic.height) - top})) p.blit(pic, dx, dy, sx, sw);
        };

        if (t == "radar") {
            const auto glitch = glitch_of(sh);
            const bool do_noise = glitch && *glitch <= 0.660000026;
            if (!do_noise) {
                radar_noise_ = {};
                if (replay) continue;
            }
            formats::Rgba radar_buf;
            HudPane rp_buf{radar_buf, 0, 0, p.w, p.h};
            if (do_noise) { radar_buf.width = p.w; radar_buf.height = p.h; radar_buf.data.assign(size_t(p.w) * size_t(p.h) * 4, 0); }
            HudPane& rp = do_noise ? rp_buf : p;
            const formats::Rgba* disc = g(radar_long_ ? 1 : 0);
            if (disc) { if (do_noise) rp.blit(*disc, 0, 0); else paint(radar_long_ ? 1 : 0, *disc, 0, 0); }
            const double range = radar_long_ ? 50000.0 : 10000.0;   // 0x461c4000 / 0x47435000
            const auto free_at = [&](int x, int y) { return !disc || x < 0 || y < 0 || x >= disc->width || y >= disc->height || disc->data[(size_t(y) * size_t(disc->width) + size_t(x)) * 4 + 3] == 0; };
            // blip table as in the original (FUN_0051fe50): place in ship coordinates, up to three colours and three radii (-1 = none).
            // Ships (FUN_00523c20): colour 1 = red/blue, radius 0 = ship+0x3b0 (rings for starbases/objects > 1000).
            // Celestial bodies (FUN_00468720): colours grey (25,25,25) (20,20,20) (15,15,15), radii 1.5 / 2 / 2.5 times the body radius.
            struct Blip { double x, y, z; int col[3]; double rad[3]; bool target; };
            std::vector<Blip> blips;
            const auto local = [&](double wx, double wy, double wz, double& lx, double& ly, double& lz) {
                const double rx = wx - fl.pos[0], ry = wy - fl.pos[1], rz = wz - fl.pos[2];
                lx = rx * fl.rot[0] + ry * fl.rot[3] + rz * fl.rot[6];
                ly = rx * fl.rot[1] + ry * fl.rot[4] + rz * fl.rot[7];
                lz = rx * fl.rot[2] + ry * fl.rot[5] + rz * fl.rot[8];
            };
            for (size_t k = 0; k < ships_.size(); ++k) {   // FUN_00523c20 / 0x523dc0 / 0x524180: blips of all visible ships with a model
                const ShipInst& o = ships_[k];
                if (int(k) == pi || o.camera || o.deleted || o.system != sh.system || !o.combat.alive || o.hidden || (o.cloak & 4) || o.unscannable) continue;   // 0x523c9b: & 0x10000004 (only fully cloaked bit 4)
                if (o.lods.empty() && o.model.points.empty()) continue;   // 0x524180: without detail levels (ship+0x400 == 0) → not visible
                const int tb = o.combat.tractored_by;
                if (tb >= 0 && size_t(tb) < ships_.size() && ships_[size_t(tb)].hidden) continue;   // 0x523c50: in the tractor beam of a hidden ship
                const auto& op = o.flight.pos;
                Blip b{};
                local(op[0], op[1], op[2], b.x, b.y, b.z);
                const int idx = o.friendly ? hud_index(0, 0, 31) : hud_index(31, 0, 0);   // flag 0x200000 (shipsetfriendly): blue, otherwise red
                b.col[0] = idx; b.col[1] = b.col[2] = 0;
                b.rad[0] = o.radius; b.rad[1] = b.rad[2] = -1;   // 0x523d1c: ship+0x3b0
                b.target = int(k) == cs.target;
                blips.push_back(b);
            }
            // FUN_00468720: object list [0x602764], newest first (0x468f60 inserts at the front): first loadobject objects, then the bodies of the system.
            // Without a blip: kind 0/5/8 (0x468773–0x46878a) and flags +0x4c & 0xc (0x4687be). Bright (level 0xc0) is the object target (0x468812, ebp == edi).
            const data::Body* target_body = cs.target >= 0 && size_t(cs.target) < ships_.size() ? const_cast<Engine*>(this)->object_body(ships_[size_t(cs.target)]) : nullptr;
            const auto object_blip = [&](const game::Vec3& pos, double r, bool target) {
                Blip b{};
                local(pos[0], pos[1], pos[2], b.x, b.y, b.z);
                b.col[0] = hud_index(25, 25, 25); b.col[1] = hud_index(20, 20, 20); b.col[2] = hud_index(15, 15, 15);
                b.rad[0] = r * 1.5; b.rad[1] = r * 2.0; b.rad[2] = r * 2.5;
                b.target = target;
                blips.push_back(b);
            };
            for (size_t k = ships_.size(); k-- > 0;) {
                const ShipInst& o = ships_[k];
                if (o.object_dir.empty() || o.deleted || o.system != sh.system) continue;
                const std::string& type = o.def.object_type;   // kind numbers 0x46a3ce–0x46a470: 1, 2, 3, 4
                if (type != "planet" && type != "asteroid" && type != "moon" && type != "sun") continue;
                object_blip({o.flight.pos[0], o.flight.pos[1], o.flight.pos[2]}, o.radius, int(k) == cs.target);
            }
            if (const data::StarSystem* sys = const_cast<Engine*>(this)->system(sh.system))
                for (size_t k = sys->bodies.size(); k-- > 0;) {
                    // SYS kinds: SUN 4, PLAN 1, MOON 3, BELT 6 (see inrangeof). No SYS file of the CDs has a BELT chunk,
                    // the branch is unreachable; [+0x6c]+0x100 is the remaining life time (0 → 0x468820, explosions.md).
                    const auto& body = sys->bodies[k];
                    if (body.kind == data::BodyKind::Belt) continue;
                    object_blip({double(body.pos[0]), double(body.pos[1]), double(body.pos[2])},
                                const_cast<Engine*>(this)->body_model_radius(body), &body == target_body);   // model radius as the display in the window
                }
            if (blips.size() > 32) blips.resize(32);   // "Too many blips (max 32)"
            const int dw = p.w, dh = p.h;
            // circle after FUN_00521be0 (midpoint method, plotter FUN_00521ca0): radius w/(2R)·r in pixels, vertically squashed by h/w
            const auto ring = [&](double radius_world, int cx, int cy, Color c) {
                const auto plot8 = [&](int dx, int dy) {
                    const int sdy = dy * dh / dw;   // idiv: rounding towards zero
                    const int xs[4] = {cx + dx, cx - dx, cx - dx, cx + dx};
                    const int ys[4] = {cy + sdy, cy + sdy, cy - sdy, cy - sdy};
                    for (int q = 0; q < 4; ++q) if (free_at(xs[q], ys[q])) rp.put(xs[q], ys[q], c);
                };
                int x = 0, y = int(dw / (range * 2.0) * radius_world), d = (1 - y) * 2;
                if (!do_noise && note_image(img, TextRun::kRing, nullptr, p.x0 + cx - y, p.y0 + cy - y * dh / dw, 2 * y + 1, 2 * (y * dh / dw) + 1, {p.x0, p.y0, dw, dh}, c)) return;
                plot8(0, y);
                while (y >= 0) {
                    if (d < 0) {
                        if ((y + d) * 2 - 1 <= 0) { const int inc = x * 2 + 3; ++x; d += inc; }
                        else { ++x; --y; d += (x - y) * 2 + 2; }
                    } else if (d == 0 || (d - x) * 2 - 1 <= 0) { ++x; --y; d += (x - y) * 2 + 2; }
                    else { const int dec = y * 2 - 2; --y; d = d - dec + 1; }
                    plot8(x, y);
                }
            };
            std::shared_ptr<std::vector<TextRun::Blip>> marks;   // the alternative rendering draws the points itself
            if (!do_noise && note_image(img, TextRun::kBlips, nullptr, p.x0, p.y0, p.w, p.h, {p.x0, p.y0, p.w, p.h})) {
                marks = std::make_shared<std::vector<TextRun::Blip>>();
                text_[img.width != 640].runs.back().blips = marks;
            }
            if (!do_noise)
                for (const RadarZone& z : radar_zones_) {
                    double x = 0, y = 0, h = 0;
                    local(z.pos[0], z.pos[1], z.pos[2], x, h, y);
                    if (std::max({std::abs(x), std::abs(y), std::abs(h)}) > range + z.radius) continue;
                    if (!note_image(img, TextRun::kZone, nullptr, p.x0, p.y0, dw, dh, {p.x0, p.y0, dw, dh})) break;
                    const double kx = dw / (range * 2.0), ky = dh / (range * 2.0), foot = dh / 2.0 - ky * y;
                    text_[img.width != 640].runs.back().zone = {float(dw / 2.0 + kx * x), float(foot - ky * h), float(kx * z.radius), float(ky * z.radius), float(foot), z.inside};
                }
            for (const Blip& b : blips) {
                const bool in_range = std::abs(b.x) <= range && std::abs(b.y) <= range && std::abs(b.z) <= range;
                if (!in_range && !(b.rad[0] > 1000.0)) continue;
                const int sx = rp.w / 2 + int(rp.w / (range * 2.0) * b.x);
                const int base = rp.h / 2 + int(-(rp.h / (range * 2.0)) * b.z);
                const int tip = base + int(-(rp.h / (range * 2.0)) * b.y);
                // colours (0x5217d9..0x521878): target level 0xc0, otherwise above the plane (y >= 0) full, below (y < 0) level 0x40
                const bool above = b.y >= 0.0;
                Color c[3];
                for (int q = 0; q < 3; ++q) c[q] = pal_color(b.target ? shade_index(b.col[q], 0xc0) : above ? b.col[q] : shade_index(b.col[q], 0x40));
                if (marks && sx >= 0 && sx < rp.w && base >= 0 && base < rp.h) {
                    const auto at = [&](double v) { return float(rp.h / 2.0 - rp.h / (range * 2.0) * v); };   // unrounded
                    marks->push_back({float(rp.w / 2.0 + rp.w / (range * 2.0) * b.x), at(b.z), std::clamp(at(b.z + b.y), 0.f, float(rp.h)), c[0], above});
                } else if (sx >= 0 && sx < rp.w && base >= 0 && base < rp.h) {
                    const int tip_c = std::clamp(tip, 0, rp.h - 1);
                    // 0x5218dd–0x521a51: from the foot point |tip − foot| lines, the line of the tip stays free; equal: only the foot point (always only on
                    // free ground, 0x521a40). Cross point to the right beside the last drawn line (0x521a31/0x52197f, 0x521a8b).
                    const int step = tip_c >= base ? 1 : -1, last = tip_c == base ? base : tip_c - step;
                    for (int y = base; y != last + step; y += step) if ((above && tip_c != base) || free_at(sx, y)) rp.put(sx, y, c[0]);
                    if (tip >= 0 && tip < rp.h && (above || free_at(sx + 1, last))) rp.put(sx + 1, last, c[0]);
                }
                // rings of large objects: radius > 1000 and |height| <= radius 1; intersection circle sqrt(r² − y²) around the pixel of the object (tip, unclipped)
                if (b.rad[0] > 1000.0 && std::abs(b.y) <= b.rad[0]) {
                    double prev = b.rad[0];
                    for (int q = 0; q < 3; ++q) {
                        const double r = b.rad[q];
                        if (q > 0 && r == prev) continue;   // same radius as the previous one: skip
                        if (r == -1.0) continue;             // no ring
                        prev = r;
                        ring(std::sqrt(std::max(0.0, r * r - b.y * b.y)), sx, tip, c[q]);
                    }
                }
            }
            if (do_noise) {
                apply_radar_noise(radar_buf, *glitch);
                // alternative rendering: the round radar pictures carry a green edge on the right and bottom (last column/line) that sticks out beyond the circle
                if (external_chars_.any() && p.w == p.h)
                    for (int y = 0; y < p.h; ++y)
                        for (int x = 0; x < p.w; ++x)
                            if (std::hypot(2 * x + 1 - p.w, 2 * y + 1 - p.h) > p.w) radar_buf.data[(size_t(y) * size_t(p.w) + size_t(x)) * 4 + 3] = 0;
                p.blit(radar_buf, 0, 0);
            }
            const auto facing = size_t(5 - std::clamp(radar_facing_, 0, 3));
            if (const formats::Rgba* mark = g(facing)) paint(facing, *mark, 0, 0);
            // 0x521192: texts of the target also in the radar (mask 7 in SIM.SDF, 0 in FULLSCR.SDF)
            double dist = 0;
            if (const ShipInst* tgs = shown_target(dist)) draw_target_texts(p, *tgs, w.mask, dist);
        } else if (t == "speed") {
            // 0x5204f0–0x5206bc: actual = ftol((w − 13) · |v| (+0x304, 0x4c7c65) / +0x2f4), sign − if v z (node+0xb8) < 0;
            // desired = ftol((w − 13) · +0x2e4 / +0x2f4). Graphic per sign (desired 0/2, actual 1/3, ≥ 0 forward), length = value + 13, limited to
            // 0…w (so negative values become shorter than 13); the right `length` columns of the graphic are drawn, first desired, then actual.
            const double vmax = double(float(sh.def.max_velocity * game::kShpVelScale));
            const double w13 = double(p.w - 13);
            const double vabs = double(float(std::sqrt(fl.vel[0] * fl.vel[0] + fl.vel[1] * fl.vel[1] + fl.vel[2] * fl.vel[2])));
            const int set = int(w13 * double(fl.target_vel[2]) / vmax);
            const int cur = int((fl.vel[2] < 0 ? -w13 : w13) * vabs / vmax);
            const bool full = sd.has_3d && !w.gfx.empty() && Engine::lower_(w.gfx[0]) == "sspeedf.gfx";   // full screen (FULLSCR.SDF)
            if (full || Engine::lower_(sd.view3d_border) == "simbdr.gfx") {                                // or the whole dark field on the double console (SIM.SDF), without scale
                const int bw = full ? 152 : 93, bh = full ? 36 : 23, bx = full ? (img.width - bw) / 2 : 274;
                const int by = !full ? 247 : external_view_ && external_view_->clear_low ? kHudMargin : 480 - kHudMargin - 35;
                if (note_image(img, TextRun::kImpulse, nullptr, bx, by, bw, bh, {bx, by, bw, bh})) {
                    const auto part = [&](double v) { return vmax > 0 ? float(std::clamp(v / vmax, -1.0, 1.0)) : 0.f; };
                    TextRun& run = text_[img.width != 640].runs.back();
                    run.impulse = {part(double(fl.target_vel[2])), part(fl.vel[2] < 0 ? -vabs : vabs)};
                    if (full) run.text = own_text(PortText::Impulse);
                    impulse_noted = true;
                    continue;
                }
            }
            auto strip = [&](int val, size_t fwd_idx, size_t rev_idx) {
                const size_t k = val < 0 ? rev_idx : fwd_idx;
                const formats::Rgba* gi = g(k);
                if (!gi) return;
                const int v = std::min(std::clamp(val + 13, 0, p.w), gi->width);
                paint(k, *gi, 0, 0, gi->width - v, v);
            };
            strip(set, 0, 2);
            strip(cur, 1, 3);
        } else if (t == "alert") {
            // 0x52049b–0x5204c6: flags ship+0x1cc 0x20000 red → graphic 0, 0x40000 yellow → 1, 0x80000 green → 2, none → −1 (not drawn);
            // red/yellow are FLC animations
            const size_t lvl = sh.alert_set ? size_t(std::clamp(sh.alert, 0, 2)) : size_t(-1);
            // alternative rendering: in full screen the display of the bridge in radar width under the torpedoes
            static constexpr const char* kBridge[3] = {"sralert.flc", "syalert.flc", "sgalert.gfx"};
            if (lvl < 3 && !w.gfx.empty() && Engine::lower_(w.gfx[0]) == "fralert.gfx" && column.w > 0 &&
                note_image(img, kBridge[lvl], nullptr, column.x, column.alert, column.w, column.alert_h, {column.x, column.alert, column.w, column.alert_h})) continue;
            if (lvl < w.gfx.size()) {
                const std::string& file = w.gfx[lvl];
                const bool is_flc = file.size() > 4 && Engine::lower_(file.substr(file.size() - 4)) == ".flc";
                if (const formats::Rgba* a = is_flc ? anim_frame(file, now_) : g(lvl)) paint(lvl, *a, 0, 0);
            }
        } else if (t == "fphaser" && column.w > 0 &&
                   note_image(img, TextRun::kWeapons, nullptr, column.x, column.weapons, column.w, column.weapons_h, {column.x, column.weapons, column.w, column.weapons_h})) {
            auto weapons = std::make_shared<TextRun::Weapons>();
            for (const bool want_fore : {true, false})   // sequence as below
                for (size_t b = 0; b < cs.phaser_banks.size(); ++b)
                    if (cs.phaser_banks[b].fore == want_fore) weapons->primary.push_back({weapon_bank_online(sh, false, int(b)), float(phaser_charge(b))});
            for (size_t k = 0; k < cs.photon_banks.size(); ++k)
                weapons->secondary.push_back({int(k) < cs.torpedoes && weapon_bank_online(sh, true, int(k)), float(photon_charge(k))});
            weapons->disable = cs.disable_mode;
            weapons->stock = cs.torpedoes;
            weapons->primary_name = own_text(Engine::lower_(sh.def.primary_name) == "disruptors" ? PortText::WeaponDisruptors : PortText::WeaponPhasers);
            weapons->secondary_name = own_text(Engine::lower_(sh.def.secondary_name) == "plasma" ? PortText::WeaponPlasma : PortText::WeaponPhotons);
            text_[img.width != 640].runs.back().weapons = std::move(weapons);
            weapons_noted = true;
        } else if ((t == "fphoton" || t == "fnumphoton") && weapons_noted) {   // is in TextRun::Weapons
        } else if (t == "phaser" || t == "fphaser") {
            // FUN_005200b0 type 0x40/0x80: frame, line at y=max(7,(h-2)/10), tick marks, one column per bank
            const bool bridge = t == "phaser";
            if (bridge && note_image(img, TextRun::kBanks, nullptr, p.x0, p.y0, p.w, p.h, {p.x0, p.y0, p.w, p.h})) {
                auto state = std::make_shared<TextRun::Weapons>();
                for (const bool want_fore : {true, false})
                    for (size_t b = 0; b < size_t(banks); ++b)
                        if ((b < cs.phaser_banks.size() && cs.phaser_banks[b].fore) == want_fore) state->primary.push_back({weapon_bank_online(sh, false, int(b)), float(phaser_charge(b))});
                state->disable = cs.disable_mode;
                text_[img.width != 640].runs.back().weapons = std::move(state);
                continue;
            }
            const int step = bridge ? (p.w - 2) / (banks + 1) : 5;
            int x = bridge ? 0 : std::max(0, p.w - banks * 5 - 6);
            const int ly = std::max(7, (p.h - 2) / 10);
            p.rect(x, 0, p.w - 1, p.h - 1, frame);
            p.hline(x + 1, p.w - 1, ly, frame);
            for (int y = ly * 2; p.h - 1 > y; y += ly) {
                p.put(x + 1, y, tick); p.put(p.w - 2, y, tick);
                if (bridge) { p.put(x + 2, y, tick); p.put(p.w - 3, y, tick); }
            }
            x += step;
            const int bar = cs.disable_mode ? hud_index(0, 0, 31) : hud_index(0, 31, 0);   // flag 0x137&8 (disable mode) -> blue
            for (const bool want_fore : {true, false}) {   // 0x520ee8–0x521190: first the forward banks (flag 4), then the rear ones
                for (int b = 0; b < banks; ++b) {
                    const bool is_fore = size_t(b) < cs.phaser_banks.size() && cs.phaser_banks[size_t(b)].fore;
                    if (is_fore != want_fore) continue;
                    if (weapon_bank_online(sh, false, b)) {   // 0x520f2c: column only with a bank resource on the grid (+0x40 & 2), the place stays free
                        const double charge = phaser_charge(size_t(b));
                        if (charge >= 1.0) {
                            p.vline(x, 2, ly - 3, pal_color(bar));
                            p.vline(x, ly + 3, p.h - 2, pal_color(shade_index(bar, 0x57)));
                        } else {
                            const int room = p.h - ly - 4;
                            const int hgt = std::min(room, int(room * charge));
                            const int dim = shade_index(bar, 0x57);
                            const int lvl = int(charge * 65536.0) >> 9;
                            p.vline(x, p.h - hgt - 2 - 1 + 1, p.h - 2, pal_color(shade_index(dim, lvl)));
                        }
                    }
                    x += step;
                }
            }
        } else if (t == "photon") {
            // type 0x100: one tile per loaded tube, distance A=(w-2)/n, position (A - tile width)*0.5 + 2 + i*A
            const formats::Rgba* tile = g(0);
            if (!tile) continue;
            const double A = double(p.w - 2) / tubes;
            double pos = (A - tile->width) * 0.5 + 2.0;
            for (int k = 0; k < tubes; ++k, pos += A)
                if (k < cs.torpedoes && weapon_bank_online(sh, true, k) && photon_charge(size_t(k)) >= 1.0) paint(0, *tile, int(pos), 0);   // bay on the grid (+0x40 & 2)
        } else if (t == "fphoton") {
            // type 0x200: one column per tube (width tile+2) from right to left; tile at the top, below it lines at a distance of (h-tile height-2)/10
            const formats::Rgba* tile = g(0);
            if (!tile) continue;
            const int colw = tile->width + 2;
            const int gap = std::max(1, (p.h - tile->height - 2) / 10);
            int x = p.w - colw;
            for (int k = 0; k < tubes; ++k, x = x - colw + 1) {
                p.rect(x, 0, x + colw - 1, p.h - 1, frame);
                if (k >= cs.torpedoes || !weapon_bank_online(sh, true, k)) continue;   // frame always, content only on the grid (+0x40 & 2)
                const double pcharge = photon_charge(size_t(k));
                if (pcharge >= 1.0) {
                    paint(0, *tile, x + 1, 1);
                    for (int y = tile->height + 1; y < p.h - 1; y += gap) p.hline(x + 1, x + colw - 2, y, ruler);
                } else {
                    const double f = pcharge;
                    const int room = p.h - tile->height - 2;
                    const int hgt = int(room * f);
                    for (int y = p.h - 1 - (hgt - hgt % gap); y < p.h - 1; y += gap) p.hline(x + 1, x + colw - 2, y, ruler);
                }
            }
        } else if (t == "fnumphoton") {   // type 0x800: font 8, centred, y=2
            const std::string n = std::to_string(cs.torpedoes);
            draw_text(img, 8, p.x0 + (p.w - text_width(8, n)) / 2 + 1, p.y0 + 2, n, green);
        } else if (t == "numphoton") {    // type 0x1000: font 101 (AAF), centred, y=0
            const std::string n = std::to_string(cs.torpedoes);
            draw_text(img, 101, p.x0 + (p.w - text_width(101, n)) / 2, p.y0, n, green);
        } else if (t == "billboard") {
            // FUN_0045e580: font 8, lines below each other at a distance of the font height, colour from table 0x5c6fc0 (index 0 = invisible)
            static const uint8_t pal[12][3] = {{0,0,0},{31,0,0},{0,31,0},{0,0,31},{31,0,31},{20,20,20},{31,10,10},{31,31,11},{31,31,31},{10,10,10},{8,8,8},{15,15,15}};
            int y = 0;
            for (const auto& b : billboards_) {
                if (b.text.empty() || b.color <= 0 || b.color > 11) continue;
                std::string line = b.text;
                const int fw = text_width(8, line);
                const int avail = p.w - 0x20;   // text width: display width - 32, indent 16 pixels (FUN_0045e580)
                if (fw >= avail) {   // FUN_0045e6b0: too long lines end in "..."
                    const int first = font_height(8) > 0 ? text_width(8, line.substr(0, 1)) : 0;
                    int acc = 0; size_t cut = 0;
                    for (; cut < line.size(); ++cut) { acc += text_width(8, line.substr(cut, 1)); if (avail - 3 * first < acc) break; }
                    line = line.substr(0, cut) + "...";
                }
                draw_text(img, 8, p.x0 + 0x10, p.y0 + y, line, hud_rgb(pal[b.color][0], pal[b.color][1], pal[b.color][2]));
                y += font_height(8);
            }
        } else if (t == "playerdamage") {
            const auto gl = glitch_of(sh);
            if (!gl || *gl > 0.660000026) draw_damage_diagram(p, sh, w.mask, false, 0);
        } else if (t == "targetdamage") {
            const auto gl = sensor_glitch_strength(sh);
            double dist = 0;
            if (const ShipInst* tgs = !gl || *gl > 0.660000026 ? shown_target(dist) : nullptr) draw_damage_diagram(p, *tgs, w.mask, true, dist);
        } else if (t == "submenu" && submenu_) {
            // 0x438860: font 8, line height font height + 1, title centred at y 4; entries from the line below at y = line · height + 4,
            // "Key:" (0x5c3450 with the key name 0x437c50) at x 14, action name 15 pixels to the right of it; if the next line no longer fits,
            // second column at x = width/2. Colour per action from 0x5f83b0 (default 0x3e0 = green, 0x435570). Scrolling see below.
            const int lh = font_height(8) + 1;
            int row = 0;
            if (!submenu_->res.empty()) {
                // 0x438cb0 level 1: name through the name callback centred at y 4. Values (level, reference C, mark D, filling E), fraction:
                // menu 41 0x439c10/0x40da80: name, locked "%s (%s)" 0x5c3530 with SFA 0x1f2; C = 1e7, D = level = position · 1e7, E = 0, fraction 1.0.
                // menus 40/42 0x439270/0x50b9d0/0x50b900: "%s: %s" (0x5c348c) from 0x44f150(title) and SFA 0x1a3/0x1a4 by bit 2; level allocation, C maximum allocation,
                // D .SHP demand, E demand, fraction 0x50b900. Colour: fraction > 1 → (10,10,31), < 0.3 red, < 0.8 yellow, otherwise green; D > C → reference D
                // and red; level > reference → reference level; reference 0 → no bars. W = width − 28: frame C·W/vmax at (14, lh+4) 17 high level 42
                // (0x54dc30), filling E from lh+6 13 high level 84, level from lh+8 9 high level 126 (0x54e2e0), mark at 14 + D·W/vmax from lh+21
                // to lh+25 level 126 (0x54da30); keys from line 4
                auto* self = const_cast<Engine*>(this);
                std::string name;
                int64_t val = 0, cap = 0, mark = 0, fill = 0;
                double ratio = 1.0;
                if (submenu_->power) {
                    const int r = sh.power.find(submenu_->res);
                    if (r >= 0) {
                        const auto ps = game::power_slider(sh.power, r);
                        val = ps.alloc; cap = ps.amax; mark = ps.need_base; fill = ps.need;
                        ratio = game::power_system_value(sh.power, r);
                        name = self->resource_display_name(submenu_->title) + ": " + self->strings("sfa_").get(sh.power.res[size_t(r)].online ? 0x1a3 : 0x1a4);
                    }
                } else {
                    const DcValue d = dc_value(submenu_->res);
                    name = self->resource_display_name(submenu_->res);
                    if (d.listed && d.locked) name += " (" + self->strings("sfa_").get(0x1f2) + ")";
                    val = mark = d.val; cap = 10000000;
                }
                draw_text(img, 8, p.x0 + (p.w - text_width(8, name)) / 2, p.y0 + 4, name, green);
                int gi = ratio > 1.0 ? hud_index(10, 10, 31) : ratio < 0.3 ? hud_index(31, 0, 0) : ratio < 0.8 ? hud_index(31, 31, 0) : hud_index(0, 31, 0);
                int64_t vmax = cap;
                if (mark > cap) { vmax = mark; gi = hud_index(31, 0, 0); }
                if (val > vmax) vmax = val;
                if (vmax != 0) {
                    const int64_t bar = p.w - 28;
                    const int cw = int(cap * bar / vmax), fw = int(fill * bar / vmax), bw = int(val * bar / vmax), mx = int(mark * bar / vmax);
                    p.rect(14, lh + 4, 14 + cw, lh + 4 + 17, pal_color(shade_index(gi, 42)));
                    if (fw > 0) p.fill(14, lh + 6, 14 + fw - 1, lh + 6 + 13 - 1, pal_color(shade_index(gi, 84)));
                    if (bw > 0) p.fill(14, lh + 8, 14 + bw - 1, lh + 8 + 9 - 1, pal_color(shade_index(gi, 126)));
                    p.vline(14 + mx, lh + 0x15, lh + 0x19, pal_color(shade_index(gi, 126)));
                }
                row = 4;
            } else if (!submenu_->title.empty()) { draw_text(img, 8, p.x0 + (p.w - text_width(8, submenu_->title)) / 2, p.y0 + 4, submenu_->title, green); row = 1; }
            if (!submenu_->message.empty())   // 0x51ff20(x = y = −1): centred, x = (width − text width)/2, y = (height − font height)/2, colour [0x62bab0]
                draw_text(img, 8, p.x0 + (p.w - text_width(8, submenu_->message)) / 2, p.y0 + (p.h - font_height(8)) / 2, submenu_->message, green);
            const int first = row;
            auto label_of = [&](int act) -> std::string {
                if (act == 154 || act == 155) return {};   // without names (table 0x5f8a48); 0x4389a2 does not count them, they switch scrolling on
                const auto lb = submenu_->labels.find(act);
                return lb != submenu_->labels.end() ? lb->second : KeyBindings::to_font_bytes(bindings_.action_name(act));   // UTF-8 → font bytes like the key list in the menu
            };
            // 0x43894d: count the entries (total) and those that fit into a column; 0x9a/0x9b switch scrolling on
            bool scrolling = false;
            int total = 0, fits = 0;
            for (const auto& [code, act] : submenu_->keys) {
                if (act == 154 || act == 155) { scrolling = true; continue; }
                if (label_of(act).empty()) continue;
                ++total;
                if (p.h >= (first + total) * lh + 4) ++fits;
            }
            // 0x4389df: if everything fits, scroll 0 and off; otherwise scroll + fitting at most total (not below 0)
            int& scroll = submenu_->scroll;
            if (fits == total) { scroll = 0; scrolling = false; }
            else if (scroll + fits > total) scroll = std::max(total - fits, 0);
            int col = 0, xoff = 14, seen = 0;
            for (const auto& [code, act] : submenu_->keys) {
                const std::string label = label_of(act);
                if (label.empty()) continue;
                if (scrolling && seen < scroll) { ++seen; continue; }   // 0x438ad0: skip entries before the scroll position
                const int x = p.x0 + (p.w / 2) * col + xoff, y = p.y0 + row * lh + 4;
                const auto ac = action_color_.find(act);
                const auto col_rgb = ac == action_color_.end() ? green : hud_rgb((ac->second >> 10) & 31, (ac->second >> 5) & 31, ac->second & 31);
                draw_text(img, 8, x, y, std::string(1, char(code)) + ":", col_rgb);
                draw_text(img, 8, x + 15, y, label, col_rgb);
                ++row;
                if ((row + 1) * lh + 4 > p.h) {
                    if (scrolling) break;   // 0x438baf: no second column when scrolling (counter without this entry)
                    if (col == 1) break;
                    col = 1; xoff = 0; row = first;
                }
                ++seen;
            }
            if (scrolling) {
                // 0x438c04: arrows 0x18/0x19 in [0x62bab0], font 8: top at (width − w − 4, 8) if scroll ≠ 0,
                // bottom at (width − w − 4, height − font height − 8) as long as scroll + counter < total (0x438c4b)
                const std::string up(1, char(0x18)), down(1, char(0x19));
                if (scroll != 0) draw_text(img, 8, p.x0 + p.w - text_width(8, up) - 4, p.y0 + 8, up, green);
                if (scroll + seen < total) draw_text(img, 8, p.x0 + p.w - text_width(8, down) - 4, p.y0 + p.h - font_height(8) - 8, down, green);
            }
        }
    }
    if (replay) return;
    for (const auto& i : sd.interfaces)
        if (!i.gfx.empty() && i.name != "radarInterface" && !(weapons_noted && (i.name == "numPhotInt" || i.name == "border2")) &&
            !(impulse_noted && (i.name == "speedIndicator" || i.name == "border1"))) {
            if (const formats::Rgba* bd = gfx_rgba(i.gfx, true)) {
                if (note_image(img, i.gfx, bd, i.rect.x, i.rect.y, bd->width, bd->height, {i.rect.x, i.rect.y, std::min(i.rect.w, bd->width), std::min(i.rect.h, bd->height)})) continue;
                HudPane p{img, i.rect.x, i.rect.y, i.rect.w, i.rect.h};
                p.blit(*bd, 0, 0);
            }
        }
    if (sd.has_3d) {
        const int shields = sh.power.find("shields");
        size_t lost = 0;
        bool all_lost = false;
        if (shields >= 0) {
            const auto& sectors = sh.power.res[size_t(shields)].children;
            for (const int child : sectors)
                if (sh.power.res[size_t(child)].destroyed) ++lost;
            all_lost = lost > 0 && lost == sectors.size();
        }
        std::string warning;
        if (all_lost || res_view(sh, "shields").destroyed) warning = port_text(PortText::ShieldsDown, language_);
        else if (lost) warning = port_text(PortText::ShieldSectorDown, language_);
        if (res_view(sh, "warp").destroyed) {
            if (!warning.empty()) warning += "  /  ";
            warning += port_text(PortText::WarpDown, language_);
        }
        if (!warning.empty()) {
            const int w = text_width(102, warning);
            const int x = sd.view3d.x + (sd.view3d.w - w) / 2;
            const int y = sd.view3d.y + sd.view3d.h * 2 / 3;
            HudPane screen{img, 0, 0, img.width, img.height};
            screen.fill(x - 4, y - 2, x + w + 3, y + font_height(102) + 1, {0, 0, 0});
            draw_text(img, 102, x, y, warning, hud_rgb(31, 0, 0));
        }
    }
}

} // namespace sfa::engine
