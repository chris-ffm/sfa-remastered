// Library / archive (original: second mode of the science station, Libstat.c 0x43d9e0 + Library.c).
// 333 topics from LIBRARY/INDEXG.DBI and NNN.DBG (text, type none/movie/ship/image, cross references), main list, cross reference list, scroll bar, picture field.
// Ship topics: class through "Name:" of the .SHP (0x510870, table 0x603c98 from ships/*/*.shp, 0x5273a0), rotatable viewer as comm.
// Not implemented (evidence in station-library.md §5): type search 0x50e4e0 (500 ms), debouncing of the arrow keys, double click 0x43e220. Scroll bar as the widget 0x50c050 (lib_tick).
#include "engine/engine.hpp"
#include "engine/textlayout.hpp"
#include "formats/image.hpp"

#include <algorithm>
#include <cstring>
#include <strings.h>

namespace sfa::engine {

namespace {
using R = MenuRect;
bool inside(const R& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
constexpr R kList{496, 130, 116, 127}, kCross{496, 270, 128, 100}, kPicture{16, 111, 230, 180}, kText{262, 115, 218, 252}, kBack{111, 334, 140, 43};
constexpr int kSpacing = 3, kBarX = 616;   // line spacing of the lists +0x48 (0x50da10, 0x43e780)

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    return s.substr(i);
}
std::string unquote(std::string s) {   // 0x43c870
    s = trim(s);
    if (!s.empty() && s[0] == '"') { s.erase(0, 1); const auto q = s.find('"'); if (q != std::string::npos) s.erase(q); }
    return s;
}
bool starts(const std::string& l, const char* key) { return strncasecmp(l.c_str(), key, std::strlen(key)) == 0; }
}  // namespace

void Engine::lib_load_index() {
    auto& u = lib_ui_;
    const std::string p = find(std::string("library/index") + language_letter(language_) + ".dbi");   // "%s/index%c.dbi" (0x43c6c5)
    if (p.empty()) return;
    const auto bytes = formats::read_file(p);
    std::string txt(bytes.begin(), bytes.end());
    for (size_t pos = 0; pos < txt.size();) {
        size_t e = txt.find('\n', pos);
        if (e == std::string::npos) e = txt.size();
        std::string line = txt.substr(pos, e - pos);
        pos = e + 1;
        const auto c = line.find(':');
        if (c == std::string::npos) continue;
        u.index.emplace_back(unquote(line.substr(0, c)), trim(line.substr(c + 1)));
    }
    std::sort(u.index.begin(), u.index.end(), [](const auto& a, const auto& b) { return strcasecmp(a.first.c_str(), b.first.c_str()) < 0; });
}

// load a topic (0x43ce80): Topic/Type/Data/Crossref/Text; text up to the first empty line, lines joined with a space
// source 0 (main list, 0x43e190): same index as last time and the last display not from the cross reference list → nothing (0x43e23b–0x43e272);
// after that selection = index, cross reference list anew (0x43e780) and to the start (0x50e090). Source 1 (cross reference, 0x43e1d0): same index → nothing;
// otherwise only show the topic, main list and cross reference list stay, the reference is selected (0x43e6c9–0x43e74b)
void Engine::lib_open(const std::string& name_ref, int cross_index) {
    const std::string name = name_ref;   // callers often pass on a cross reference from the list that is rebuilt right away
    auto& u = lib_ui_;
    int found = -1;
    for (size_t i = 0; i < u.index.size(); ++i) if (strcasecmp(u.index[i].first.c_str(), name.c_str()) == 0) { found = int(i); break; }
    if (cross_index >= 0 ? cross_index == u.cross_sel : (found == u.sel && !u.last_cross && u.opened)) return;
    u.topic = LibTopic{};
    u.opened = true;
    u.ship.reset();   // 0x43e230: close the old preview ship (0x4680e0, 0x512ec0)
    if (cross_index >= 0) { u.cross_sel = cross_index; u.last_cross = true; }
    else { u.sel = found; u.cross_sel = -1; u.last_cross = false; u.cross_scroll = 0; u.cross_names.clear(); }
    if (found < 0) return;
    const std::string p = find("library/" + u.index[size_t(found)].second);
    if (p.empty()) return;
    const auto bytes = formats::read_file(p);
    std::string txt(bytes.begin(), bytes.end());
    std::vector<std::string> lines;
    for (size_t pos = 0; pos < txt.size();) {
        size_t e = txt.find('\n', pos);
        if (e == std::string::npos) e = txt.size();
        lines.push_back(txt.substr(pos, e - pos));
        pos = e + 1;
    }
    LibTopic& t = u.topic;
    t.name = u.index[size_t(found)].first;
    size_t i = 0;
    for (; i < lines.size(); ++i) {
        const std::string l = lines[i];
        if (starts(l, "topic:")) {}
        else if (starts(l, "type:")) t.type = trim(l.substr(5));
        else if (starts(l, "data")) t.data = trim(l.substr(l.find(':') == std::string::npos ? 4 : l.find(':') + 1));
        else if (starts(l, "crossref:")) {
            std::string r = trim(l.substr(9));
            while (!r.empty()) {   // 0x43d1e5: "…" with commas inside, otherwise up to the comma
                std::string item;
                size_t next;
                if (r[0] == '"') { const auto q = r.find('"', 1); item = r.substr(1, q == std::string::npos ? std::string::npos : q - 1); next = r.find(',', q == std::string::npos ? r.size() : q); }
                else { next = r.find(','); item = r.substr(0, next); }
                t.cross.push_back(trim(item));
                if (next == std::string::npos) break;
                r = trim(r.substr(next + 1));
            }
        } else if (starts(l, "text:")) {
            t.text = trim(l.substr(5));
            for (++i; i < lines.size(); ++i) {
                const std::string n = trim(lines[i]);
                if (n.empty()) break;
                if (!t.text.empty() && lines[i][0] != ' ') t.text += ' ';
                t.text += n;
            }
            t.ok = true;
            if (cross_index < 0) u.cross_names = t.cross;
            // type "ship" (0x43e47d): class 0x510870(data) by stricmp in the name table, ship 0x515010(class, 0, 0, 0),
            // viewer 0x466db0(ship, 16, 111, 230, 180) with basis 0x466970 and turn values 0x466fa0(24, 6)
            if (strcasecmp(t.type.c_str(), "ship") == 0) {
                const int h = load_ship(t.data, false);
                if (h < 0) log_line("Error - Could not find that ship. (" + t.data + ")");
                else { u.ship = std::make_unique<ShipInst>(std::move(ships_[size_t(h)])); ships_.pop_back(); u.view_rot = kViewerRot; u.view_tick = now_; }
            }
            break;
        }
    }
}

void Engine::lib_draw(formats::Rgba& img) const {
    const LibUi& u = lib_ui_;
    auto* self = const_cast<Engine*>(this);
    if (const formats::Rgba* bg = self->gfx_rgba("library", false)) blit_rgba(img, bg, 0, 0, 640, 480, 0, 0); else fill_rect(img, 0, 0, 640, 480, {0, 0, 0});
    note_image(img, "library.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative rendering: frame above the console
    if (!font_loaded_) return;
    auto& sdb = self->strings("sfa_");
    const formats::Rgb white = hud_rgb(31, 31, 31), red = hud_rgb(31, 0, 0), blue = hud_rgb(5, 12, 26), black{0, 0, 0};
    draw_wrapped(img, 104, 45, 303, 174, 2, sdb.get(53), blue);
    for (const auto& a : {std::pair<const char*, R>{"libicon1.flc", {18, 301, 19, 22}}, {"libicon2.flc", {225, 301, 19, 22}}, {"libanim1.flc", {10, 331, 98, 47}}})
        blit_widget(img, a.first, a.second.w, a.second.h, a.second.x, a.second.y);
    // GoToScience 0x43de4d–0x43dec5: cell (0,0) from libbtns, white area transparent (like LIBRARY in scibtns); label SDB 663,
    // font 0x66 black (0x43de36/0x43de41), offset 0x546210(48,12,48,12)
    blit_part(img, "libbtns.gfx#back", self->gfx_fit("libbtns", 0, 0, true), 0, 0, kBack.w, kBack.h, kBack.x, kBack.y);
    const size_t first = text_[0].runs.size();
    draw_button_text(img, 102, kBack.x + 48, kBack.y, kBack.w - 48, kBack.h, sdb.get(663), black, true, 12);
    center_text(first, {kBack.x + 47, kBack.y + 19, kBack.w - 47, 23});   // bar beside the drawing field

    // list widget 0x50dea0: before it callback +0x34 = 0x50c130 → 0x5466d0(area, RGB 0,0,0) through the colour system (table black);
    // per line 0x543300(x, y+off, w, h−off) + 0x5446d0 without flag 0x2000000 = text opaque with index 0 in text width × font height,
    // cropped to the field width (picture evidence);
    // next line font height + spacing +0x48 = 3 lower as long as the font height fits into the rest
    const int fh = font_height(8), pitch = fh + kSpacing;
    auto list = [&](const R& r, const std::vector<std::string>& names, int top, int sel, formats::Rgb clear) {
        fill_rect(img, r.x, r.y, r.w, r.h, clear);
        for (int i = top, off = 0; i < int(names.size()) && fh <= r.h - off; ++i, off += pitch) {
            fill_rect(img, r.x, r.y + off, std::min(text_width(8, names[size_t(i)]), r.w), fh, pal_[0]);
            if (note_text(img, 8, r.x, r.y + off, names[size_t(i)], i == sel ? red : white, r.w)) continue;
            formats::Rgba row;
            row.width = r.w; row.height = fh; row.data.assign(size_t(r.w) * size_t(fh) * 4, 0);
            draw_text(row, 8, 0, 0, names[size_t(i)], i == sel ? red : white);
            blit_rgba(img, &row, 0, 0, r.w, fh, r.x, r.y + off);
        }
    };
    const int rows = (kList.h - fh) / pitch + 1;   // 0x50e3d0
    std::vector<std::string> names;
    for (const auto& e : u.index) names.push_back(e.first);
    list(kList, names, u.scroll, u.sel, hud_rgb(0, 0, 0));
    // scroll bar 0x50c050: track (616,140,9,105) through the colour system black; pictures from commbtns.gfx (22×31): arrow up (616,128) cell (1,12),
    // arrow down (616,248) cell (12,12), pressed (1,1)/(12,1); thumb (0,22) 9×9 (0x50c330/0x50c3d0/0x50c470).
    // thumb position 0x50d6d0: (track height − thumb height) · value / maximum, truncated (_ftol 0x596b58)
    const int span = std::max(1, int(u.index.size()) - rows);
    const formats::Rgba* cb = self->gfx_fit("commbtns", 0, 0, false);   // button pictures converted (0x53dfd0)
    fill_rect(img, kBarX, 140, 9, 105, hud_rgb(0, 0, 0));
    blit_part(img, "commbtns.gfx#thumb", cb, 0, 22, 9, 9, kBarX, 140 + (105 - 9) * std::min(u.scroll, span) / span);
    blit_part(img, u.bar.pressed == 1 ? "commbtns.gfx#up+" : "commbtns.gfx#up", cb, 1, u.bar.pressed == 1 ? 1 : 12, 9, 9, kBarX, 128);
    blit_part(img, u.bar.pressed == 2 ? "commbtns.gfx#down+" : "commbtns.gfx#down", cb, 12, u.bar.pressed == 2 ? 1 : 12, 9, 9, kBarX, 248);

    // before the first topic the areas of the setup are there: drawn before the recomputation of the colour system, so pure black (picture evidence)
    const formats::Rgb setup_black = u.opened ? hud_rgb(0, 0, 0) : pal_[0];
    fill_rect(img, 495, 114, 125, 10, setup_black);
    fill_rect(img, kText.x, kText.y, kText.w, kText.h, setup_black);
    fill_rect(img, kPicture.x, kPicture.y, kPicture.w, kPicture.h, setup_black);
    list(kCross, {}, 0, -1, setup_black);
    if (!u.topic.ok) { draw_wrapped(img, 8, kText.x, kText.y, kText.w, 0, sdb.get(54), white, false, true); blit_named(img, "liblogo.gfx", self->gfx_rgba("liblogo", false), 0, 0, kPicture.w, kPicture.h, kPicture.x, kPicture.y); return; }
    const LibTopic& t = u.topic;
    // loading 0x43e230: picture field and text field black through 0x5466d0 (0x43e2d6/0x43e2f5); header 0x43eaa0: area (495,114,125,10) black,
    // selected name in font 8, colour 0x6336cf (white), alignment 2 (centred)
    fill_rect(img, kPicture.x, kPicture.y, kPicture.w, kPicture.h, hud_rgb(0, 0, 0));
    fill_rect(img, kText.x, kText.y, kText.w, kText.h, hud_rgb(0, 0, 0));
    fill_rect(img, 495, 114, 125, 10, hud_rgb(0, 0, 0));
    draw_wrapped(img, 8, 495, 114, 125, 2, t.name, white, false, true);   // opaque (0x5446d0)
    draw_wrapped(img, 8, kText.x, kText.y, kText.w, 0, t.text, white, false, true, 1);   // 0x544560(…, line spacing 1), §7.4
    const formats::Rgba* pic = nullptr;
    std::string name;
    if (strcasecmp(t.type.c_str(), "image") == 0) { std::string d = t.data; const auto dot = d.rfind('.'); if (dot != std::string::npos) d.erase(dot); pic = self->gfx_fit(d, 0, 0, false); name = lower_name(d) + ".gfx"; }   // 0x544ba0 after the recomputation: converted (picture evidence)
    else if (strcasecmp(t.type.c_str(), "movie") == 0) { pic = anim_frame(t.data, now_); }
    if (strcasecmp(t.type.c_str(), "ship") == 0) {   // without a ship the picture field stays black ("Could not find that ship")
        if (u.ship && !note_ship_preview(img, *u.ship, u.view_rot, kPicture.x, kPicture.y, kPicture.w, kPicture.h)) { const formats::Rgba pv = render_ship_preview(*u.ship, kPicture.w, kPicture.h, u.view_rot); blit_rgba(img, &pv, 0, 0, kPicture.w, kPicture.h, kPicture.x, kPicture.y); }
    } else if (int n = 0; pic && std::sscanf(name.c_str(), "lib%2dplt.gfx", &n) == 1 && name.size() == 12 && note_planet_preview(img, t.name, 0, n, kPicture.x, kPicture.y, kPicture.w, kPicture.h)) {
    } else {
        const bool logo = !pic;
        if (logo) pic = self->gfx_fit("liblogo", 0, 0, false);
        blit_named(img, logo ? "liblogo.gfx" : name, pic, 0, 0, kPicture.w, kPicture.h, kPicture.x, kPicture.y);
    }
    list(kCross, u.cross_names, 0, u.cross_sel, hud_rgb(0, 0, 0));   // same widget (0x43e780: font 8, spacing 3, colours as the main list)
}

void Engine::lib_mouse(int x, int y, bool down, int button) {
    auto& u = lib_ui_;
    if (button == 1) u.bar.held = down;   // the scroll bar polls the button every frame (lib_tick)
    if (button == 2 || down) return;
    const int fh = font_height(8), pitch = fh + kSpacing, rows = (kList.h - fh) / pitch + 1;
    if (y >= 460 && x >= 5 && x < 635) { end_station(); return; }
    if (button_hit("libbtns", x, y, kBack.x, kBack.y, kBack.w, kBack.h, 0, 0, kBack.w, kBack.h)) { end_station(); start_station(Station::Science); return; }   // SCIENCE: back to the scan view (0x43e9d0)
    if (inside(kList, x, y)) { const int r = (y - kList.y) / pitch, i = u.scroll + r; if (r < rows && i < int(u.index.size())) lib_open(u.index[size_t(i)].first); return; }
    if (inside(kCross, x, y)) { const int i = (y - kCross.y) / pitch; if (i <= (kCross.h - fh) / pitch && size_t(i) < u.cross_names.size()) lib_open(u.cross_names[size_t(i)], i); return; }   // cross reference (0x43e930)
}

// scroll bar 0x50ca90 (every frame from the loop): at most every 33 ms, only with maximum ≥ 1 (+0x64 = count − V, page +0x68 = V, 0x50c920).
// Zones 0x50d420: arrow up 1 (616,128,9,9), arrow down 2 (616,248,9,9); in the track (616,140,9,105) above the thumb 3, below it 4, thumb (9 px) 5.
void Engine::lib_tick() {
    auto& u = lib_ui_;
    // Station loop 0x43df61–0x43dfd9: with a preview ship 0x467120 per pass; there more than 32 ms since the last step → 0x466eb0(24, 6)
    if (u.ship && now_ - u.view_tick > 0x20) { viewer_turn(u.view_rot, 24, 6); u.view_tick = now_; }
    const int fh = font_height(8), rows = (kList.h - fh) / (fh + kSpacing) + 1;
    scroll_bar_tick(u.bar, {kBarX, 9, 128, 248, 9, 140, 105, 9}, u.scroll, rows, int(u.index.size()) - rows);
}

void Engine::lib_wheel(int notches) {   // main list including scroll bar; the cross reference list does not scroll (always shows from 0)
    auto& u = lib_ui_;
    if (!(inside(kList, mx_, my_) || (mx_ >= kBarX && mx_ < kBarX + 9 && my_ >= 128 && my_ < 257))) return;
    const int fh = font_height(8), rows = (kList.h - fh) / (fh + kSpacing) + 1;
    u.scroll = std::clamp(u.scroll - notches * MainMenu::kWheelRows, 0, std::max(0, int(u.index.size()) - rows));
}

void Engine::lib_key(int sc) {
    auto& u = lib_ui_;
    if (u.index.empty() || (sc != 82 && sc != 81)) return;   // arrow up/down: move the selection (0x50db10)
    const int fh = font_height(8), rows = (kList.h - fh) / (fh + kSpacing) + 1;
    const int n = std::clamp(u.sel + (sc == 81 ? 1 : -1), 0, int(u.index.size()) - 1);
    lib_open(u.index[size_t(n)].first);
    if (n < u.scroll) u.scroll = n;
    if (n >= u.scroll + rows) u.scroll = n - rows + 1;
}

}  // namespace sfa::engine
