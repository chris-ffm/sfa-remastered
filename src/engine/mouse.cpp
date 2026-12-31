// Mouse: pointer shapes (POINTERS/*.MDF) and screen regions (SDF lines "region").
// Sequence as in the original: regions report events to FUN_0050ac60 – 1 click (left button released), 2 enter, 3 leave.
// Enter sets the pointer of the region (mdf file, frame number = number of the region), leave goes back to default.mdf frame 0 (0x5ba1d4),
// click selects the screen of the ship with the same name; without a matching screen the original calls a callback (stations, still open).
#include "engine.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace sfa::engine {

namespace {
std::string low(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool inside_polygon(const std::vector<std::pair<int, int>>& poly, int x, int y) {
    if (poly.size() < 3) return false;
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const auto [xi, yi] = poly[i];
        const auto [xj, yj] = poly[j];
        if (((yi > y) != (yj > y)) && x < (xj - xi) * (y - yi) / double(yj - yi == 0 ? 1 : yj - yi) + xi) in = !in;
    }
    return in;
}
}  // namespace

std::string Engine::active_screen() const {
    if (!screen_.empty()) return low(screen_);
    if (player_ >= 0 && size_t(player_) < ships_.size() && !ships_[size_t(player_)].def.select_screen.empty())   // SelectScreen of the .SHP (0x517361 → 0x519d80):
        return (opts_.flags & 0x80) ? std::string("fullview") : low(ships_[size_t(player_)].def.select_screen);   // flag 0x80 ("fullscreen" in options.cfg) chooses "Fullview" instead (0x519d86–0x519d9b)
    return "mainview";
}

const data::ScreenDef* Engine::active_screen_def() const {
    if (player_ < 0 || size_t(player_) >= ships_.size()) return nullptr;
    const std::string want = active_screen();
    for (const auto& sc : ships_[size_t(player_)].def.screens)
        if (low(sc.first) == want) return screen_def(sc.second);
    return screen_def(want == "fullview" ? "fullscr.sdf" : "sim.sdf");
}

void Engine::select_screen(const std::string& name) {
    if (player_ < 0 || size_t(player_) >= ships_.size()) return;
    for (const auto& sc : ships_[size_t(player_)].def.screens)
        if (low(sc.first) == low(name)) {
            screen_ = sc.first;
            screen_setup_pointer();   // change through the region: 0x50ad22 → 0x525690 → 0x50a7c0
            log_line("view: " + sc.first);
            return;
        }
    log_line("unknown screen: " + name);
}

// pointer file: first line "anim <count> <speed>" with one line "<file>.mou <x> <y>" per frame, otherwise a single line "<file>.mou <x> <y>".
// The frames are <file>.PCX in POINTERS/ (colour 0 is transparent, the file brings its own palette).
const Engine::PointerSet* Engine::pointer_set(const std::string& mdf) const {
    const std::string key = low(mdf);
    auto it = pointer_cache_.find(key);
    if (it != pointer_cache_.end()) return it->second.frames.empty() ? nullptr : &it->second;
    PointerSet set;
    const std::string path = find("pointers/" + key);
    if (!path.empty()) {
        const auto raw = formats::read_file(path);
        std::istringstream in(std::string(raw.begin(), raw.end()));
        std::string line;
        std::vector<std::string> lines;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) lines.push_back(line);
        }
        size_t first = 0;
        if (!lines.empty() && low(lines[0]).rfind("anim", 0) == 0) { set.animated = true; first = 1; }
        for (size_t i = first; i < lines.size(); ++i) {
            std::istringstream ls(lines[i]);
            std::string file;
            PointerFrame f;
            if (!(ls >> file >> f.hx >> f.hy)) continue;
            auto dot = file.rfind('.');
            if (dot != std::string::npos) file = file.substr(0, dot);
            const std::string img = find("pointers/" + low(file) + ".pcx");
            if (img.empty()) continue;
            try { f.src = formats::read_pcx(formats::read_file(img)); f.img = formats::to_rgba(f.src, nullptr, 0); } catch (...) { continue; }
            set.frames.push_back(std::move(f));
        }
    }
    auto& slot = pointer_cache_[key];
    slot = std::move(set);
    return slot.frames.empty() ? nullptr : &slot;
}

// The original converts single frames into the active palette on every set: copy the image, then 0x406810 (per colour RGB555 → table 0x62b6d0)
// in 0x4500c0 (0x45014f–0x45018e) and 0x44ff00 (0x450010–0x450062). Animated pointers are converted by 0x450370 (0x4504e1–0x450540: copy every
// frame, 0x406810 with the current tables); every setter of an animated pointer calls it right afterwards (station setups 0x413bca,
// 0x40c5b4, …, exit region 0x53dfa7/0x53dfbb, screen setup 0x50ac29, end of dialog 0x407b1f, menu 0x44bf50). Proof (picture comparison
// 2026-12-10): in Helm default.mdf has exactly the colours of the conversion into the colour system of weapons.gfx. Port: converted when set.
void Engine::set_pointer(const std::string& mdf, int frame) {
    pointer_mdf_ = low(mdf);
    pointer_frame_ = frame;
    pointer_img_ = {};
    const PointerSet* set = pointer_set(pointer_mdf_);
    if (!set) return;
    const PointerFrame& f = set->frames[set->animated ? size_t(std::clamp(frame, 0, int(set->frames.size()) - 1)) : 0];
    pointer_hx_ = f.hx; pointer_hy_ = f.hy;
    if (pal_tables_.size() < 32768 || f.src.width <= 0) { pointer_img_ = f.img; return; }
    formats::Indexed m = f.src;
    const auto map = formats::palette_remap(m.palette, pal_tables_);
    for (auto& px : m.pixels) px = map[px];
    pointer_img_ = formats::to_rgba(m, &pal_, 0);
}

// screen setup 0x50a7c0 (from 0x525690: showview, end of every station, change of screen): the regions are created anew, after that it checks
// the mouse position at once (0x553c30 → 0x542640 → 0x5427a0, regions hit get event 2 = enter). If the mouse is in no
// region, it sets default.mdf frame 0 (0x50abd5–0x50abdc); without regions the pointer stays (0x50aba5).
void Engine::screen_setup_pointer() {
    radar_facing_ = 3;   // 0x50a7c0 → 0x50aa80 → 0x46fce0 → 0x52d310: every attaching of the view looks forward
    region_inside_.clear();
    region_screen_.clear();
    const data::ScreenDef* sd = active_screen_def();
    if (!sd || sd->regions.empty()) return;
    // the regions apply from here on, even if the port does not show the space view yet (showview at the start of a mission)
    region_screen_ = active_screen();
    region_inside_.assign(sd->regions.size(), 0);
    bool hit = false;
    for (size_t i = 0; i < sd->regions.size(); ++i)
        if (inside_polygon(sd->regions[i].pts, mx_, my_)) { region_inside_[i] = 1; region_event(i, 2); hit = true; }
    if (!hit) set_pointer("default.mdf", 0);
}

// mouseshape (0x427ab0 → 0x44ff00): single frame with the hotspot from the script. The suffix table 0x440d90 builds the path:
// ".mou" → pointers/<name>.pcx, only "default.mou" becomes startrek.pcx (0x443035–0x4430e2; there is no file default.pcx).
// Run time proof 2026-12-10: after mousedefault (16, 2) the pointer table 0x5fa5f0 holds an entry 16/2, 32 px wide, image like startrek.pcx.
// Without an image the original reports "Error loading mouse shape." (0x427ba0) and the pointer stays.
bool Engine::set_pointer_shape(const std::string& file, int hx, int hy) {
    std::string base = low(file);
    if (const auto dot = base.rfind('.'); dot != std::string::npos) base = base.substr(0, dot);
    if (low(file) == "default.mou") base = "startrek";
    const std::string key = low(file) + "@" + std::to_string(hx) + "," + std::to_string(hy);
    auto& slot = pointer_cache_[key];
    if (slot.frames.empty()) {
        const std::string img = find("pointers/" + base + ".pcx");
        PointerFrame f;
        f.hx = hx; f.hy = hy;
        if (!img.empty()) try { f.src = formats::read_pcx(formats::read_file(img)); f.img = formats::to_rgba(f.src, nullptr, 0); } catch (...) { f.img = {}; }
        if (f.img.width > 0) slot.frames.push_back(std::move(f));
    }
    if (slot.frames.empty()) { log_line("Error loading mouse shape."); return false; }
    set_pointer(key, 0);
    return true;
}

// no pointer during a film (original under Wine 2026-11-17: opening films/dialog tree and OPENING/film message without a pointer, in the menu with one):
// the film frames do not go through the picture composition 0x5555f0, which removes the pointer (0x553580) and draws it again (0x553c00); gdb: no call per film frame,
// mouse movements end up in 0x553790 (through 0x550d7a) and draw nothing.
void Engine::draw_pointer(formats::Rgba& img, int at_x) const {
    if (!mouse_seen_) return;
    if (movie_ && !movie_->done && movie_->img.width > 0) return;
    if (pointer_mdf_.empty()) return;
    // before the first set (start value default.mdf) the image with its own palette
    const PointerSet* set = pointer_img_.width > 0 ? nullptr : pointer_set(pointer_mdf_);
    if (pointer_img_.width == 0 && !set) return;
    if (external_chars_.any()) {   // alternative display: only name and position; "startrek.mou@16,2" (mouseshape) and "startrek.mdf" are the same image
        std::string name = pointer_mdf_.substr(0, pointer_mdf_.find('.'));
        if (pointer_mdf_.rfind("default.mou", 0) == 0) name = "startrek";
        int frame = pointer_frame_;
        if (!dialog_.active && !menu_ && !nav_ && !help_page_ && station_ == Station::None)
            if (const ExtraRegion* r = extra_region_at(mx_, my_)) { name = r->pointer; frame = r->frame; }
        if (external_images_.count("pointers/" + name)) {
            if (!external_pointer_.visible) external_pointer_ = {true, img.width != 640, name, frame, at_x, my_};
            return;
        }
    }
    const formats::Rgba& pi = set ? set->frames[0].img : pointer_img_;
    const int hx = set ? set->frames[0].hx : pointer_hx_, hy = set ? set->frames[0].hy : pointer_hy_;
    for (int y = 0; y < pi.height; ++y)
        for (int x = 0; x < pi.width; ++x) {
            const int px = at_x - hx + x, py = my_ - hy + y;
            if (px < 0 || py < 0 || px >= img.width || py >= img.height) continue;
            const uint8_t* sp = &pi.data[(size_t(y) * size_t(pi.width) + size_t(x)) * 4];
            if (!sp[3]) continue;
            uint8_t* dp = &img.data[(size_t(py) * size_t(img.width) + size_t(px)) * 4];
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
        }
}

// FUN_004340a0: callback from setexitmissioncallback; without a callback the original only draws a message
void Engine::call_exit_mission() {
    if (exit_cb_script_ && exit_cb_proc_ > 0) exit_cb_script_->invoke(uint32_t(exit_cb_proc_));
    else log_line("ExitMission: no callback set");
}

void Engine::region_event(size_t index, int event) {
    const data::ScreenDef* sd = active_screen_def();
    if (!sd || index >= sd->regions.size()) return;
    const auto& r = sd->regions[index];
    if (warp_running()) return;   // 0x50ada0: player ship +0x1cc & 0x8800000 (warp running) → return before the event check
    if (event == 1) {
        // event names of the regions (FUN_0050ada0): ExitGame quits the game, ExitMission calls the callback from setexitmissioncallback
        if (low(r.target) == "exitgame") { quit_ = true; return; }
        if (low(r.target) == "exitmission") { call_exit_mission(); return; }
        if (low(r.target) == "navigation") { start_navigation(); return; }
        if (low(r.target) == "communications") { start_station(Station::Comm); return; }
        if (low(r.target) == "library") { start_station(Station::Library); return; }
        if (low(r.target) == "science") { start_station(Station::Science); return; }
        if (low(r.target) == "helm") { start_station(Station::Helm); return; }
        if (low(r.target) == "history") { start_station(Station::History); return; }
        if (low(r.target) == "engineering") { start_station(Station::Engineering); return; }
        if (player_ >= 0 && size_t(player_) < ships_.size())
            for (const auto& sc : ships_[size_t(player_)].def.screens)
                if (low(sc.first) == low(r.target)) { select_screen(sc.first); return; }
        log_line("Region " + r.name + " -> " + r.target + " (Station not implemented yet)");   // callback PTR_005cd514 in the original
    } else if (event == 2) {
        if (!r.mdf.empty()) set_pointer(r.mdf, r.sound);
    } else if (event == 3) {
        if (!r.mdf.empty()) set_pointer("default.mdf", 0);
    }
}

const Engine::ExtraRegion* Engine::extra_region_at(int x, int y) const {
    if (extra_regions_.empty() || !space_view_ || chase_view_ || warp_running()) return nullptr;
    const data::ScreenDef* sd = active_screen_def();
    const bool hud = active_screen() == "fullview", bridge = sd && low(sd->view3d_border) == "simbdr.gfx";
    for (const ExtraRegion& r : extra_regions_)
        if ((r.hud ? hud : bridge) && inside_polygon(r.pts, x, y)) return &r;
    return nullptr;
}

void Engine::screen_mouse_move(int x, int y) {
    const data::ScreenDef* sd = active_screen_def();
    if (!sd || !space_view_ || chase_view_) return;
    const std::string screen = active_screen();
    if (region_screen_ != screen || region_inside_.size() != sd->regions.size()) {
        region_screen_ = screen;
        region_inside_.assign(sd->regions.size(), 0);
    }
    std::vector<char> now(sd->regions.size(), 0);
    for (size_t i = 0; i < sd->regions.size(); ++i) now[i] = inside_polygon(sd->regions[i].pts, x, y) && !extra_region_at(x, y) ? 1 : 0;
    for (size_t i = 0; i < now.size(); ++i)   // leaves first, then enters (the pointer of the new region should win)
        if (!now[i] && region_inside_[i]) { region_inside_[i] = 0; region_event(i, 3); }
    for (size_t i = 0; i < now.size(); ++i)
        if (now[i] && !region_inside_[i]) { region_inside_[i] = 1; region_event(i, 2); }
}

bool Engine::mouse_fire_view() const {
    return space_view_ && !chase_view_ && player_ >= 0 && logbook_.cam < 0 && !dialog_.active && !menu_ && active_screen() == "fullview";
}

// mouse over a region that changes the screen; the area "blank" in the middle of the full screen HUD has no target
bool Engine::over_screen_edge() const {
    const data::ScreenDef* sd = active_screen_def();
    if (!sd) return false;
    return std::any_of(sd->regions.begin(), sd->regions.end(), [&](const auto& r) { return low(r.name) != "blank" && inside_polygon(r.pts, mx_, my_); });
}

bool Engine::pointer_idle() const {
    if (!space_view_ || console_ || menu_ || menu_in_flight_ || nav_ || help_page_ || station_ != Station::None || dialog_.active || credits_on_ || submenu_) return false;
    const auto w = warp_seqs_.find(player_);
    if (chase_view_ || logbook_.cam >= 0 || player_is_camera() || (w != warp_seqs_.end() && w->second.cam >= 0)) return true;
    return active_screen() == "fullview" && !over_screen_edge();
}

void Engine::screen_mouse_button(bool down) {
    if (down || !space_view_ || chase_view_) return;
    if (const ExtraRegion* r = extra_region_at(mx_, my_)) {
        extra_click_ = r->id;
        if (!r->target.empty()) select_screen(r->target);
        return;
    }
    const data::ScreenDef* sd = active_screen_def();
    if (!sd || region_screen_ != active_screen() || region_inside_.size() != sd->regions.size()) return;
    const std::vector<char> inside = region_inside_;   // select_screen empties the list during the loop
    const std::string screen = region_screen_;
    for (size_t i = 0; i < inside.size(); ++i)
        if (inside[i]) {
            region_event(i, 1);
            if (active_screen() != screen) break;   // screen changed
        }
}

}  // namespace sfa::engine
