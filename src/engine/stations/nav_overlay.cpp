// Navigation station as an overlay (original: region "Navigation" → doNav 0x53d880 → loop 0x4541f0, module 0x454070–0x4571d0).
// The logic is in navigation.cpp; here layout (read from the calls of the original), drawing, input and the return to warp.
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/textlayout.hpp"
#include "game/orbit.hpp"
#include "game/shipmodel.hpp"
#include "render/scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace sfa::engine {

namespace {
struct Rect { int x, y, w, h; };
constexpr Rect kExecute{86, 25, 105, 52};     // 0x5c5fac, SDB 0x11c ENGAGE (call 0x545850 at 0x454659, dimensions evaluated with 640x480)
constexpr Rect kCourse{196, 25, 98, 52};      // 0x5c5fa0, SDB 0x11b COURSE
constexpr Rect kWarpLabel{322, 25, 61, 34};   // 0x5c58f0, SDB 0x11d WARP: label above the slider, without callback
constexpr int kHoldRepeatMs = 0xfa + 1;       // more than 250 ms passed (0x5539d1: cmp 0xfa, jbe)
constexpr Rect kTitle{120, 324, 146, 100};    // title SDB 0x11f NAVIGATION: field (120, 324, 146 × 100), alignment 2 (0x4545a5–0x4545b8 → 0x5383e0)
constexpr Rect kPosBtn[6] = {{38, 369, 41, 20}, {37, 408, 41, 20}, {29, 378, 20, 41}, {68, 378, 20, 41}, {45, 385, 27, 14}, {45, 398, 27, 13}};   // 0x455a00
constexpr Rect kRotBtn[6] = {{306, 369, 41, 20}, {305, 408, 41, 20}, {297, 378, 20, 41}, {336, 378, 20, 41}, {313, 385, 27, 14}, {313, 398, 27, 13}};
constexpr int kGuideCell[6][4] = {{8, 5, 8, 32}, {8, 59, 8, 83}, {56, 5, 80, 5}, {56, 48, 80, 48}, {104, 5, 104, 21}, {104, 48, 104, 64}};   // guide.gfx: normal, pressed
constexpr Rect kMap{0x22, 0x4e, 0x13e, 0xf2};  // map field: call 0x538630 at 0x4549e4 (x 34, y 78, 318 x 242)
constexpr Rect kSlider{kSliderX, kSliderY, kSliderW, kSliderH};
constexpr Rect kStandPanel{500, 105, 86, 141};   // text "Current Location" (call 0x4549a8, field 500/105, 86 wide)
constexpr Rect kCoursePanel{500, 289, 86, 141};  // course display (0x455370: 0x1f4, 0x121, 0x56 x 0x8d)
constexpr Rect kSelBox{107, 369, 174, 56};       // selection field at the bottom (0x455760: 0x6b, 0x171, 0xae x 0x38)

bool in(const Rect& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
} // namespace

void Engine::start_navigation() {
    if (player_ < 0 || size_t(player_) >= ships_.size() || nav_) return;
    ShipInst& me = ships_[size_t(player_)];
    std::vector<NavSystem> list;
    auto add = [&](const std::string& id) {
        for (const auto& e : list) if (e.id == id) return;
        if (const data::StarSystem* sy = system(id)) list.push_back({id, sy->name.empty() ? id : sy->name, sy->qss});
    };
    add(me.system);
    for (const auto& f : warp_targets()) add(f);
    if (!me.warp_name.empty() && system(me.warp_name)) add(lower_name(me.warp_name));
    // all "*.sys" are known (list 0x606b30, name search 0x534a10), not only the warp destinations of the mission
    for (const auto& [rel, real] : files_)
        if (rel.rfind("systems/", 0) == 0 && rel.size() > 12 && rel.compare(rel.size() - 4, 4, ".sys") == 0) add(rel.substr(8, rel.size() - 12));
    NavPos pos{};
    for (const auto& e : list) if (e.id == me.system) pos = e.pos;
    const int warp_res = me.power.find("Warp");
    nav_ = std::make_unique<NavStation>(std::move(list), pos, me.system, game::warp_factor(me.power, warp_res));   // maximum 0x53f670 (without warp 0)
    leave_outside_view();   // 0x53daa3
    leave_hover_ = false;
    set_pointer("default.mdf", 0);   // setup 0x4541f0: pointer 0x5ba1d4 "default.mdf", frame 0 (0x4548b6 → 0x4500c0)
    nav_->set_warp(game::warp_effective(me.power, warp_res, me.warp_desired));   // 0x4548c2: effective factor 0x52b610 → [0x6010f4]
    // With a warp destination of the ship (ship+0x460) the setup sets the course to it (0x4549e9 → 0x4558a0) and cancels the selection (0x454a09 → 0x455820(0))
    // Without a warp destination the selection field shows the own system (0x454a3e → 0x455820(1)).
    if (me.warp_name.empty()) nav_->show_ship_system();
    else
        for (size_t i = 0; i < nav_->systems().size(); ++i)
            if (nav_->systems()[i].id == lower_name(me.warp_name) || nav_->systems()[i].name == me.warp_name) {
                nav_->set_course(int(i), me.warp_planet); nav_->select(-1);   // with the body of the destination (+0x24, 0x4549f3)
                // 0x454a0e–0x454a20: quadrant of the destination (+0xc) against that of the ship (ship+0x288); unequal → galaxy view (mask 0x7001)
                const NavPos& t = nav_->systems()[i].pos;
                if (t[3] != pos[3] || t[4] != pos[4] || t[5] != pos[5]) nav_->set_map_mask(0x7001);
                break;
            }
    // map widget: galaxy table (0x5345e0), view from (1, 1, −1) (0x454a52 → 0x538c90), size 8 in modes 1 and 2 (0x53cc70, 0x53c8f0)
    nav_->set_galaxy(read_rel("systems/quadrant.dat"));
    // list of known systems 0x606b30 (0x5341xx): all "*.sys", hash from QSS (0x5330a0), value of the SUN record (+0x28, otherwise −1)
    if (nav_known_.empty())
        for (const auto& [rel, real] : files_) {
            if (rel.rfind("systems/", 0) != 0 || rel.size() < 12 || rel.compare(rel.size() - 4, 4, ".sys") != 0) continue;
            const data::StarSystem* sy = system(rel.substr(8, rel.size() - 12));
            if (!sy) continue;
            int32_t sun = -1;
            for (const auto& b : sy->bodies) if (b.kind == data::BodyKind::Sun) { sun = int32_t(b.packed); break; }
            const auto& q = sy->qss;
            nav_known_.push_back({nav_hash({int(q[0]), int(q[1]), int(q[2])}, {int(q[3]), int(q[4]), int(q[5])}, {int(q[6]), int(q[7]), int(q[8])}), sun});
        }
    nav_sector_q_ = {-1, -1, -1};
    nav_->map().look_from(1, 1, -1);
    nav_->map().set_size(8.0);
    nav_map_drag_ = false;
    nav_button_down_ = -1; nav_slider_drag_ = false;
    // colour system from the palette of nav.gfx (loaded 0x454238, 0x406990/0x54f430 at 0x454470/0x454479), mask protects 0 and 255 (0x45443e–0x454461)
    station_palette_push("nav", {0, 255});
    log_line("Navigation: " + std::to_string(nav_->systems().size()) + " systems");
}

void Engine::finish_navigation() {
    const bool go = nav_->warp_requested();
    const NavSystem* t = go ? &nav_->systems()[size_t(nav_->course())] : nullptr;
    const std::string target = t ? nav_warp_name(*t) : std::string();
    const int body = nav_->course_body();
    warp_factor_ = nav_->warp();
    nav_.reset();
    station_palette_pop();
    nav_button_down_ = -1; nav_slider_drag_ = false;
    screen_setup_pointer();   // end of navigation 0x53d933 → 0x525690 → 0x50a7c0
    if (!go) return;
    // callback 0x454f90: set the warp factor (0x53f6f0), start the warp (0x53f780); the destination is in the warp system of the ship (course 0x4558a0)
    ShipInst& me = ships_[size_t(player_)];
    me.warp_name = target;
    me.warp_planet = body;   // 0x4558a0 → 0x5408f0 with body [0x6011a4]: record from the system view, otherwise −1
    me.warp_desired = game::warp_set_desired(me.power, me.power.find("Warp"), warp_factor_);
    log_line("navigation: course " + target + ", warp " + std::to_string(warp_factor_).substr(0, 3));
    player_warp();
}

// warp destination as name; cells without a .SYS file and ambiguous names through the id
std::string Engine::nav_warp_name(const NavSystem& s) const { return !s.name.empty() && resolve_system(s.name) == s.id ? s.name : s.id; }

// buttons with flag 0x20 (0x545850) carry their normal picture as hit mask (0x545f65 → 0x559e30 → button +0x4c); pixels with index 0
// do not count to the button (0x55a20e–0x55a25a, 0x55a50c–0x55a556)
bool Engine::button_hit(const std::string& gfx, int x, int y, int bx, int by, int w, int h, int sx, int sy, int sw, int sh) const {
    if (x < bx || y < by || x >= bx + w || y >= by + h) return false;
    const formats::Rgba* m = gfx_fit(gfx, w, h, true, sx, sy, sw, sh);
    return !m || m->data[(size_t(y - by) * size_t(m->width) + size_t(x - bx)) * 4 + 3] != 0;
}

void Engine::nav_press(int b) {
    if (b == 0) { play_sound("beeper1"); nav_->execute(); }
    else if (b == 1) {
        play_sound("beeper1");
        if (!nav_->set_course()) { play_sound("beepre1"); return; }
        // 0x4558a0 writes the course straight into the ship (0x4559e8 → 0x5408f0): it stays as warp destination when leaving without ENGAGE
        ShipInst& me = ships_[size_t(player_)];
        me.warp_name = nav_warp_name(nav_->systems()[size_t(nav_->course())]);
        me.warp_planet = nav_->course_body();
    }
    else if (b >= 10 && b < 16) nav_->press_position(b - 10);
    else if (b >= 20 && b < 26) nav_->press_rotation(b - 20);
    if (nav_->done()) finish_navigation();
}

void Engine::nav_mouse(int x, int y, bool down) {
    if (nav_map_drag_ && down) {
        // 0x539640 state 1: mouse travel since the last frame turns the map (0x538bb0)
        nav_->map().rotate(x - nav_drag_x_, y - nav_drag_y_);
        nav_drag_x_ = x; nav_drag_y_ = y;
        return;
    }
    if (!down) {
        // 0x539640: release in the map field less than 0x7d ms after the press → in choice mode callback 2 (take the cell),
        // otherwise choice mode 0x607124 on (result 3); longer press: callback 0, which the callbacks ignore
        // system view (0x539a5b–0x539a9e the same): callback 0x53c300 instead of 0x53cf00/0x53cb60, hits body nodes only (kind 0x80);
        // hit → record [0x607004], pick kind 4, otherwise nothing
        if (nav_map_drag_ && in(kMap, x, y) && now_ - nav_press_ms_ < 0x7d) {
            if (nav_->map_mode() == 4) {
                const data::StarSystem* sy = nullptr;
                const LocalMap lm = nav_system_map(sy);
                if (!nav_->picking()) nav_->set_picking(true);
                else if (const int rec = pick_local_map(lm, player_, x, y, sy); rec >= 0) nav_->pick_body(rec);
            } else if (nav_->picking()) { nav_->commit_pick(); play_sound("beeper2"); }
            else { nav_->set_picking(true); nav_->hover_at(x, y, shift_held()); }
        }
        nav_map_drag_ = false;
        if (nav_button_down_ >= 20) nav_->release_rotation();
        nav_button_down_ = -1; nav_slider_drag_ = false;
        return;
    }
    if (nav_slider_drag_ || in({kSliderX - 6, kSliderY - 4, kSliderW + 12, kSliderH + 8}, x, y)) {
        nav_slider_drag_ = true;
        // 0x4565c8–0x456651: slider value as wish into the warp system (0x53f6f0), the effective factor is displayed (0x52b610 → [0x6010f4])
        nav_->set_warp_from_slider(y - kSliderY);
        ShipInst& me = ships_[size_t(player_)];
        const int warp_res = me.power.find("Warp");
        me.warp_desired = game::warp_set_desired(me.power, warp_res, nav_->warp());
        nav_->set_warp(game::warp_effective(me.power, warp_res, me.warp_desired));
        return;
    }
    int hit = -1;
    if (button_hit("navb", x, y, kExecute.x, kExecute.y, kExecute.w, kExecute.h, 0, 0, kExecute.w, kExecute.h)) hit = 0;
    else if (button_hit("navb", x, y, kCourse.x, kCourse.y, kCourse.w, kCourse.h, 106, 0, kCourse.w, kCourse.h)) hit = 1;
    for (int i = 0; i < 6 && hit < 0; ++i) {
        auto on = [&](const Rect& r) { return button_hit("guide", x, y, r.x, r.y, r.w, r.h, kGuideCell[i][0], kGuideCell[i][1], r.w, r.h); };
        if (on(kPosBtn[i])) hit = 10 + i;
        else if (on(kRotBtn[i])) hit = 20 + i;
    }
    if (hit >= 0) {
        nav_button_down_ = hit;
        // holding: after more than 250 ms (0xfa) the mouse layer reports a press again and restarts the clock
        // (0x5539b6–0x5539ff), the button tick then calls event 0 again (0x55a57d → 0x55a64a/0x55a833)
        nav_repeat_ms_ = now_ + kHoldRepeatMs;
        nav_press(hit);
        return;
    }
    if (!in(kMap, x, y)) nav_->set_picking(false);   // 0x539640: a press outside ends the choice mode (result 4)
    else {
        // 0x539640 state 0 → 1: a press in the map field starts turning (0x606fa0) and remembers the time (0x5520a0 → 0x60709c)
        nav_map_drag_ = true; nav_drag_x_ = x; nav_drag_y_ = y;
        nav_press_ms_ = now_;
    }
}

void Engine::nav_tick() {
    // size for 0x539640: galaxy/sector 8 (push 0x41000000), system view distance 0x537150 over the records of the system of the
    // map cell (0x5395c5–0x5395ef); the camera only jumps back on a changed size (0x539689)
    if (nav_->map_mode() == 4) {
        const data::StarSystem* sy = nav_cell_system();
        nav_->set_map_size(game::system_map_size(sy ? sy->bodies : std::vector<data::Body>{}));
    } else nav_->set_map_size(8.0);
    nav_->map().tick(now_);
    // 0x53a2e0: in choice mode the target cell follows the pointer as long as it is in the map field
    if (nav_->picking() && nav_->map_mode() != 4 && in(kMap, mx_, my_)) nav_->hover_at(mx_, my_, shift_held());   // 0x53c300: movement (1) without effect
    if (nav_button_down_ >= 10 && now_ >= nav_repeat_ms_) {
        nav_repeat_ms_ = now_ + kHoldRepeatMs;
        nav_press(nav_button_down_);
    }
}

// galaxy and sector view of the map widget (mode 1 callback 0x53cc70, mode 2 0x53c8f0 → loop 0x539640)
void Engine::draw_nav_galaxy(formats::Rgba& img) const {
    const MapView& mv = nav_->map();
    auto put = [&](int x, int y, formats::Rgb c) {
        if (!in(kMap, x, y)) return;
        uint8_t* p = &img.data[(size_t(y) * 640 + size_t(x)) * 4];
        p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
    };
    // field black (picture field of the widget)
    for (int y = kMap.y; y < kMap.y + kMap.h; ++y) for (int x = kMap.x; x < kMap.x + kMap.w; ++x) put(x, y, {0, 0, 0});
    // alternative rendering: lines and points as edges instead of pixels, points from back to front; the depth buffers for the models keep running
    const bool wire = external_images_.count(TextRun::kDots) && external_chars_.any() && text_[0].width == img.width;
    std::vector<render::OutlineEdge> edges;
    const auto flush = [&](const char* kind) {
        if (edges.empty()) return;
        if (kind == TextRun::kDots) std::stable_sort(edges.begin(), edges.end(), [](const auto& p, const auto& q) { return p.z > q.z; });
        const TextRun::Clip clip{kMap.x, kMap.y, kMap.w, kMap.h};
        if (note_image(img, kind, nullptr, 0, 0, 640, 480, clip, {}, nav_->map_mode() == 2 ? 1.4 : 2)) text_[0].runs.back().edges = std::make_shared<std::vector<render::OutlineEdge>>(std::move(edges));
        edges.clear();
    };
    const auto dot = [&](double x, double y, double z, formats::Rgb c) {
        const auto ex = float(x), ey = float(y);
        edges.push_back({ex, ey, ex, ey, float(z), {c.r, c.g, c.b}, {c.r, c.g, c.b}});
    };
    // the map draws in the software path (gdb 2026-12-13: no Direct3D scene at the grid 0x53b140, [0x5d3e70] = 0, 0x5784a0 never reached):
    // lines 0x58a160, points 0x586aa0 and sprites 0x57f680 check per pixel unsigned z < buffer and write z. The depth is
    // render::depth_int (0x582e90 through __ftol): for camera z below 128 it wraps around, hence the seemingly mixed covering in the picture
    std::vector<uint32_t> zi(size_t(kMap.w) * size_t(kMap.h), 0xffffffffu);
    auto ztest = [&](int x, int y, uint32_t z) {
        if (!in(kMap, x, y)) return false;
        uint32_t& d = zi[size_t(y - kMap.y) * size_t(kMap.w) + size_t(x - kMap.x)];
        if (z >= d) return false;
        d = z;
        return true;
    };
    // depth of the lines and points (camera z) for the models afterwards
    std::vector<float> point_z(size_t(kMap.w) * size_t(kMap.h), std::numeric_limits<float>::max());
    auto mark = [&](int x, int y, double z) { if (in(kMap, x, y)) { float& d = point_z[size_t(y - kMap.y) * size_t(kMap.w) + size_t(x - kMap.x)]; d = std::min(d, float(z)); } };
    auto line = [&](double ax, double ay, double az, double bx, double by, double bz, formats::Rgb c) {
        double x0, y0, x1, y1, z0, z1;
        if (!mv.project(ax, ay, az, x0, y0, &z0) || !mv.project(bx, by, bz, x1, y1, &z1)) return;
        if (wire) edges.push_back({float(x0 + .5), float(y0 + .5), float(x1 + .5), float(y1 + .5), 0, {c.r, c.g, c.b}, {c.r, c.g, c.b}});
        if (y1 < y0) { std::swap(x0, x1); std::swap(y0, y1); std::swap(z0, z1); }   // 0x587f60: start = end with the smaller y
        // 0x58a160: end points 16.16 >> 16 (truncated), Bresenham, step of the minor axis for error ≥ 0, start 2·|dMinor| − |dMajor|
        // integer picture coordinates lie slightly above in the original (float → 16.16): small epsilon before truncating
        constexpr double kEps = 1e-6;
        int px = int(std::floor(x0 + kEps)), py = int(std::floor(y0 + kEps));
        const int ex = int(std::floor(x1 + kEps)), ey = int(std::floor(y1 + kEps));
        const int dx = std::abs(ex - px), dy = std::abs(ey - py), sx = ex < px ? -1 : 1, sy = ey < py ? -1 : 1;
        const bool xmajor = dy < dx;
        // depth along the major axis as 0x594e20/0x594490 (16.16, integer)
        const auto fx = [](double v) { return int32_t(std::trunc((v + kEps) * 65536.0)); };
        int32_t zv = 0, zs = 0;
        render::edge_interp(xmajor ? fx(x0) : fx(y0), xmajor ? fx(x1) : fx(y1), xmajor ? px : py, int32_t(render::depth_int(z0)),
                            int32_t(render::depth_int(z1)), zv, zs);
        if ((xmajor ? sx : sy) < 0) zs = -zs;
        uint32_t z = uint32_t(zv);
        const int steps = std::max(dx, dy);
        int step = 0;
        auto plot = [&] {
            if (ztest(px, py, z)) {
                if (!wire) put(px, py, c);
                const double t = steps ? double(step) / steps : 0.0;   // camera z for the models: 1/z linear in the picture
                mark(px, py, 1.0 / ((1 - t) / z0 + t / z1));
            }
            ++step;
            z += uint32_t(zs);
        };
        if (xmajor) {
            for (int e = 2 * dy - dx;; e += 2 * dy, px += sx) {
                plot();
                if (px == ex) break;
                if (e >= 0) { e -= 2 * dx; py += sy; }
            }
        } else {
            for (int e = 2 * dx - dy;; e += 2 * dx, py += sy) {
                plot();
                if (py == ey) break;
                if (e >= 0) { e -= 2 * dy; px += sx; }
            }
        }
    };
    // grid 0x53b140 (mask 0x7000, half edge = size 8): per axis the wall on the side turned away from the camera
    // (0x5d06dc/e0/e4), 17 lines per direction at a distance of 8 · 0.125 · 2 (0x5a812c), colour byte 0x62b7d0 = RGB555 (0, 8, 0)
    const formats::Rgb grid = hud_rgb(0, 8, 0);
    const auto& cam = mv.position();
    constexpr double h = 8.0;
    for (int ax = 0; ax < 3; ++ax) {
        const double wall = ax < 2 ? (cam[size_t(ax)] >= -h ? -h : h) : (cam[2] <= h ? h : -h);   // 0x53b140
        const int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
        for (int i = 0; i <= 16; ++i) {
            const double v = -h + i;
            double p[3], q[3];
            p[ax] = q[ax] = wall; p[a1] = q[a1] = v; p[a2] = -h; q[a2] = h;
            line(p[0], p[1], p[2], q[0], q[1], q[2], grid);
            p[a2] = q[a2] = v; p[a1] = -h; q[a1] = h;
            line(p[0], p[1], p[2], q[0], q[1], q[2], grid);
        }
    }
    flush(TextRun::kWire);
    if (nav_->map_mode() == 2) {
        // sector view 0x53c8f0: table anew (0x533290) for the quadrant of the map cursor 0x606f68
        if (nav_sector_q_ != nav_->sector_quadrant()) {
            nav_sector_q_ = nav_->sector_quadrant();
            nav_sector_ = nav_sector_table(nav_sector_q_, nav_known_,
                [](int c, const void* e) { return uint8_t(static_cast<const Engine*>(e)->hud_index((c >> 10) & 31, (c >> 5) & 31, c & 31)); }, this);
        }
        // points 0x53caa0: cell ≥ 0 at (x − 8 + 0.5, …), colour 0x533400 from the triples 0x6064b0 + 12 · star type (0x5335a0ff) through
        // table 0, then row 0xc0 of table 1 (0x633790). Single point 0x586aa0 with depth fog (0x586e85): t = 0x5869e0 =
        // clamp((z − S) / (far − S), 0, 1), S = near + (far − near) · [+0x2c] (0.3), level = ((0.15 [+0x30] − t) · t + 1) · 128;
        // near/far from 0x539640 → 0x5829d0: near 1 (distance > size · √3), far = distance + size · √3 (0x5a810c)
        static constexpr int kStar[8][3] = {{3, 3, 22}, {22, 22, 31}, {29, 29, 29}, {31, 15, 4}, {28, 0, 0}, {31, 28, 23}, {31, 25, 6}, {24, 24, 24}};
        const double fern = mv.distance() + 8.0 * 1.7320507764816284, nah = 1.0, start = nah + (fern - nah) * 0.3;
        for (int z = 0; z < 16; ++z)
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x) {
                    const int32_t v = nav_sector_[size_t(x + y * 16 + z * 256)];
                    if (v < 0) continue;
                    double sx, sy, d;
                    if (!mv.project(x - 7.5, y - 7.5, z - 7.5, sx, sy, &d)) continue;
                    const int* rgb = kStar[(v & 0xff) & 7];
                    const double t = std::clamp((d - start) / (fern - start), 0.0, 1.0);
                    const int level = int(((0.15 - t) * t + 1.0) * 65536.0) >> 9;
                    const int px = int(std::lround(sx)), py = int(std::lround(sy));   // rounded: 25/25 free stars pixel identical
                    if (!ztest(px, py, render::depth_int(d))) continue;   // 0x586aa0: z < buffer, then write
                    const formats::Rgb c = pal_color(shade_index(shade_index(hud_index(rgb[0], rgb[1], rgb[2]), 0xc0), level));
                    if (wire) dot(sx + .5, sy + .5, d, c); else put(px, py, c);
                    mark(px, py, d);
                }
    } else {
    // points 0x53ce20: quadrant with owner > 0 at (x − 8 + 0.5, …) (0x5a8134), colour 0x533390 from the triples 0x606530 + 12 · v
    // (set in 0x5345e0), point 2 x 2 pixels as in the picture of the original
    static constexpr int kOwner[9][3] = {{0, 0, 0}, {0, 0, 31}, {31, 0, 0}, {0, 31, 0}, {23, 11, 8}, {0, 31, 31}, {31, 31, 31}, {31, 31, 0}, {20, 20, 20}};
    for (int z = 0; z < 16; ++z)
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const int v = nav_->galaxy(x, y, z);
                if (v <= 0 || v > 8) continue;
                double sx, sy, pz;
                if (!mv.project(x - 7.5, y - 7.5, z - 7.5, sx, sy, &pz)) continue;
                // sprite 0x606fd8: 2 x 2 with value 8 (0x5d06d8, 0x57ed40), mixing table 0x54f080 row 8 = T1[colour, 127] (0x57f680)
                const formats::Rgb c = pal_color(shade_index(hud_index(kOwner[v][0], kOwner[v][1], kOwner[v][2]), 127));
                if (wire) dot(sx, sy, pz, c);
                const int ix = int(sx) - 1, iy = int(sy) - 1;
                // 0x57f680 (software path): per pixel depth of the sprite (0x57eec0: 0x582e90 of the middle) < buffer, then write
                const uint32_t sz = render::depth_int(pz);
                for (int k = 0; k < 4; ++k) {
                    const int qx = ix + (k & 1), qy = iy + (k >> 1);
                    if (!ztest(qx, qy, sz)) continue;
                    if (!wire) put(qx, qy, c);
                    mark(qx, qy, pz);
                }
            }
    }
    // covering of the models: lines and points enter camera z into point_z, the models (afterwards through 0x57a870) check against it; at equal
    // depth the line wins (grid in front of the wall squares). The helper and course lines run through the same integer buffer as the grid
    flush(TextRun::kDots);
    draw_nav_markers(img, line, point_z, zi, [&] { flush(TextRun::kWire); });
}

// system of the map cell (0x535c30): known (0x534a10) from the .SYS file, otherwise created (0x536540)
const data::StarSystem* Engine::nav_cell_system() const {
    const NavStation& n = *nav_;
    if (const int ci = n.cursor_system(); ci >= 0) return const_cast<Engine*>(this)->system(n.systems()[size_t(ci)].id);
    const int32_t h = nav_hash({0, 0, 0}, n.sector_quadrant(), n.sector_cursor());
    if (h != nav_generated_hash_) { nav_generated_ = nav_generated_system(h); nav_generated_hash_ = h; }
    return &nav_generated_;
}

// system view 0x539390: scene of the system of the map cell (0x5371f0), own ship only if it is in the cell
// (ship+0x27c/0x288/0x294 against 0x607050/0x606f68/0x607040, 0x539405). Course line 0x539dc0 only with a course ([0x607108]) to a body
// ([0x607094] ≠ −1): A = course cell, B = ship cell (nav_system_cell_offset) + ship position 0x607088 · (d · 2^−22) (0x5a8120, 0x57b210);
// A + body position (node +0x28) if the course cell is the map cell (0x539f84–0x539fa8)
Engine::LocalMap Engine::nav_system_map(const data::StarSystem*& sys) const {
    const NavStation& n = *nav_;
    sys = nav_cell_system();
    auto nib = [](const NavPos& p, int o) { return std::array<int, 3>{int(p[size_t(o)] & 15), int(p[size_t(o + 1)] & 15), int(p[size_t(o + 2)] & 15)}; };
    const NavPos& sp = n.ship_pos();
    const auto& q = n.sector_quadrant();
    const auto& c = n.sector_cursor();
    bool here = true;
    for (size_t k = 0; k < 3; ++k) here = here && sp[k] == 0 && int(sp[3 + k]) == q[k] && int(sp[6 + k]) == c[k];
    LocalMap lm{n.map(), n.map_size()};
    lm.system = true;
    lm.own_ship = here;
    lm.body = n.picked_body();
    if (n.has_course() && n.course_body() >= 0) {
        const float d = float(n.map_size());
        const NavPos& cp = n.systems()[size_t(n.course())].pos;
        const auto cq = nib(cp, 3), cs = nib(cp, 6);
        lm.course = true;
        lm.course_a = nav_system_cell_offset(cq, cs, q, c, d);
        lm.course_b = nav_system_cell_offset(nib(sp, 3), nib(sp, 6), q, c, d);
        const float scale = float(double(d) * 0x1p-22);
        const auto& pos = ships_[size_t(player_)].flight.pos;
        for (size_t k = 0; k < 3; ++k) lm.course_b[k] = float(double(lm.course_b[k]) + double(float(double(pos[k]) * scale)));
        if (sys && cq == q && cs == c) lm.course_body = n.course_body();
    }
    return lm;
}

void Engine::draw_nav(formats::Rgba& img) const {
    const NavStation& n = *nav_;
    auto blit = [&](const formats::Rgba* src, int sx, int sy, int w, int h, int dx, int dy) {
        if (!src) return;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int px = dx + x, py = dy + y, ox = sx + x, oy = sy + y;
                if (px < 0 || py < 0 || px >= 640 || py >= 480 || ox >= src->width || oy >= src->height) continue;
                const uint8_t* sp = &src->data[(size_t(oy) * size_t(src->width) + size_t(ox)) * 4];
                if (!sp[3]) continue;
                uint8_t* dp = &img.data[(size_t(py) * 640 + size_t(px)) * 4];
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
            }
    };
    if (const formats::Rgba* bg = gfx_rgba("nav", false)) blit(bg, 0, 0, 640, 480, 0, 0);
    else for (size_t i = 0; i < img.data.size(); i += 4) { img.data[i] = img.data[i + 1] = img.data[i + 2] = 0; img.data[i + 3] = 255; }
    const bool vector = note_image(img, "nav.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative rendering: frame above the console
    // animation nav_icon.flc in the field (497,48,87,47) (0x454572 clip, 0x45457e playback 0x50aff0)
    blit_widget(img, "nav_icon.flc", 87, 47, 497, 48);

    const formats::Rgba* sheet = gfx_fit("navb", 0, 0, true);   // converted (0x53dfd0)
    const bool hot_exec = nav_button_down_ == 0, hot_course = nav_button_down_ == 1;
    // button pictures from navb.gfx (0x53dfd0, x in edx, y on the stack): engage (0,0)/(0,52) 0x45466f/0x45467d, course (106,0)/(106,52)
    // 0x45471e/0x45472f, warp (0,104) in both states 0x4547cb/0x4547d9
    blit_part(img, hot_exec ? "navb.gfx#execute+" : "navb.gfx#execute", sheet, 0, hot_exec ? 52 : 0, 105, 52, kExecute.x, kExecute.y);
    blit_part(img, hot_course ? "navb.gfx#course+" : "navb.gfx#course", sheet, 106, hot_course ? 52 : 0, 98, 52, kCourse.x, kCourse.y);
    blit_part(img, "navb.gfx@warp", sheet, 0, 104, 61, 34, kWarpLabel.x, kWarpLabel.y);

    const int shipi = n.ship_index();
    if (n.map_mode() == 1 || n.map_mode() == 2) draw_nav_galaxy(img);
    else {
        const data::StarSystem* sy = nullptr;
        const LocalMap lm = nav_system_map(sy);
        draw_local_map(img, lm, player_, -1, sy);
    }

    // button fields 0x455a00: pictures from guide.gfx (loaded 0x4544f1), per field cell normal / pressed from 0x53dfd0 (0x455aa6–0x456261),
    // left and right the same cells
    if (const formats::Rgba* gd = gfx_fit("guide", 0, 0, true)) {   // converted (0x53dfd0)
        for (int i = 0; i < 6; ++i)
            for (int g = 0; g < 2; ++g) {
                const Rect& r = g ? kRotBtn[i] : kPosBtn[i];
                const bool hot = nav_button_down_ == (g ? 20 : 10) + i;
                blit_part(img, "guide.gfx#" + std::to_string(i) + (hot ? "+" : ""), gd, kGuideCell[i][hot ? 2 : 0], kGuideCell[i][hot ? 3 : 1], r.w, r.h, r.x, r.y);
            }
    }

    // slider 0x456300 → 0x4563f0: NAVSLIDE.PCX (35 × 29) converted (0x53dfd0), transparent (0x54e180), in two parts;
    // upper edge y = 83 + 265 + dy − ftol(265 · value · 1/9.9) (0x6010d8, 0x5a62d8), x = middle 374 − 17.
    // Red (lines 0–13, dy −13) at the maximum 0x53f670, green (lines 14–28, dy −8) at the effective factor [0x6010f4]
    if (const formats::Rgba* sl = gfx_fit("navslide", 0, 0, true)) {
        auto top = [](double v, int dy) { return kSliderY + kSliderH + dy - int(double(kSliderH) * double(float(v)) * double(float(1 / 9.9))); };
        blit_part(img, "navslide.gfx@max", sl, 0, 0, 35, 14, kSlider.x + kSlider.w / 2 - 17, top(n.max_warp(), -13));
        blit_part(img, "navslide.gfx#set", sl, 0, 14, 35, 15, kSlider.x + kSlider.w / 2 - 17, top(n.warp(), -8));
    }

    if (!font_loaded_) return;
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    // title SDB 287: font 103 (0x45458c), colour 0x5424f0(0.07, 0.52, 0.93) → ·31 truncated (2,16,28) (0x4545a0), field (120,324,146,100)
    // centred through 0x5447a0 (0x4545c9 → 0x5446d0: wrap at the width, no shrinking)
    draw_wrapped(img, 103, kTitle.x, kTitle.y, kTitle.w, 2, sdb.get(0x11f), hud_rgb(2, 16, 28), false);
    // button labels 0x546210 in black (0x5424f0(0,0,0) at 0x4545db): course SDB 283 font 100 (0x4547ef), engage SDB 284 and
    // warp SDB 285 font 101 (0x45481a); offset dx 0, dy −14 (warp −4) (0x4547f4–0x45485c)
    const formats::Rgb black = vector ? formats::Rgb{0, 0, 0} : hud_rgb(0, 0, 0);
    const auto label = [&](const Rect& r, int font, int idx, int dy) {
        const size_t first = text_[0].runs.size();
        draw_button_text(img, font, r.x, r.y, r.w, r.h, sdb.get(size_t(idx)), black, true, dy);
        center_text(first, {r.x, r.y, r.w, 21});   // alternative rendering: centred in the bar of the button
    };
    label(kCourse, 100, 0x11b, -14);
    label(kExecute, 101, 0x11c, -14);
    label(kWarpLabel, 101, 0x11d, -4);
    if (vector)   // painted in the original
        for (const auto& [text, x] : {std::pair{PortText::NavPosition, 35}, {PortText::NavRotation, 267}}) {
            const std::string t = KeyBindings::to_font_bytes(port_text(text, language_));
            const size_t first = text_[0].runs.size();
            draw_text(img, 101, x + (84 - text_width(101, t)) / 2, 323, t, black);
            center_text(first, {x, 323, 84, 18});
        }
    char buf[64];

    // system field 0x455170 (font 8): fill the field black, lines at a distance of font height + 1 in green byte 0x62ba10 = (0,26,0);
    // line 0 title centred (0x455330), then name (0x534a60) and "<sector>:<grid>" (format 0x5c60c8, per axis & 0xf, 0x455820)
    // centred (mode 1) or left (mode 2, 0x544840). After that 0x455490: mode 1 from line 4 area black, line 5 SDB 293,
    // line 6 "%.2f %s" with SDB 294, line 8 "%s %.1f" warp; mode 2 black from line 3, line 3 "%s: %.2f %s" (293/295), line 4 "%s %.1f "
    const formats::Rgb green = hud_rgb(0, 26, 0);
    const int fh = font_height(8) + 1;
    auto put_line = [&](const Rect& r, int row, bool centre, const std::string& t) {
        const int x = centre ? r.x + (r.w - text_width(8, t)) / 2 : r.x;
        draw_text(img, 8, x, r.y + row * fh, t, green);
    };
    auto cell_name = [&](const NavSystem& sy) { return sy.name.empty() ? const_cast<Engine*>(this)->system_display_name(sy.id) : sy.name; };   // 0x534a60
    auto sys_panel = [&](const Rect& r, const std::string& title, const NavSystem& sy, int mode) {
        fill_rect(img, r.x, r.y, r.w, r.h, black);
        put_line(r, 0, true, title);
        put_line(r, 1, mode == 1, cell_name(sy));
        const auto& q = sy.pos;
        std::snprintf(buf, sizeof buf, "<%d,%d,%d>:<%d,%d,%d>", int(q[3] & 15), int(q[4] & 15), int(q[5] & 15), int(q[6] & 15), int(q[7] & 15), int(q[8] & 15));
        put_line(r, 2, mode == 1, buf);
        const int skip = mode == 1 ? 4 : 3;
        fill_rect(img, r.x, r.y + skip * fh, r.w, r.h - skip * fh, black);
        const double d = nav_distance_parsec(n.ship_pos(), sy.pos);
        if (mode == 1) {
            put_line(r, 5, true, sdb.get(0x125));
            std::snprintf(buf, sizeof buf, "%.2f %s", d, sdb.get(0x126).c_str());
            put_line(r, 6, true, buf);
            std::snprintf(buf, sizeof buf, "%s %.1f", sdb.get(0x11e).c_str(), n.warp());
            put_line(r, 8, true, buf);
        } else {
            std::snprintf(buf, sizeof buf, "%s: %.2f %s", sdb.get(0x125).c_str(), d, sdb.get(0x127).c_str());
            put_line(r, 3, false, buf);
            std::snprintf(buf, sizeof buf, "%s %.1f ", sdb.get(0x11e).c_str(), n.warp());
            put_line(r, 4, false, buf);
        }
    };
    // location (0x4549b1): SDB 290, mode 1; only the upper part (lines 0–2) belongs to the location
    if (shipi >= 0) {
        const NavSystem& here_sys = n.systems()[size_t(shipi)];
        fill_rect(img, kStandPanel.x, kStandPanel.y, kStandPanel.w, kStandPanel.h, black);
        put_line(kStandPanel, 0, true, sdb.get(0x122));
        put_line(kStandPanel, 1, true, cell_name(here_sys));
        const auto& q = here_sys.pos;
        std::snprintf(buf, sizeof buf, "<%d,%d,%d>:<%d,%d,%d>", int(q[3] & 15), int(q[4] & 15), int(q[5] & 15), int(q[6] & 15), int(q[7] & 15), int(q[8] & 15));
        put_line(kStandPanel, 2, true, buf);
    }
    // course 0x455370: with a course SDB 289 mode 1, otherwise SDB 291 in font 8, colour byte 0x62b9f0 = (0,25,0), centred at y 289 (0x544920)
    if (n.has_course()) sys_panel(kCoursePanel, sdb.get(0x121), n.systems()[size_t(n.course())], 1);
    else {
        const std::string t = sdb.get(0x123);
        draw_text(img, 8, kCoursePanel.x + (kCoursePanel.w - text_width(8, t)) / 2, kCoursePanel.y, t, hud_rgb(0, 25, 0));
    }
    // selection field 0x455760: with a selection SDB 288 mode 2, otherwise field black
    if (n.panel() >= 0) sys_panel(kSelBox, sdb.get(0x120), n.systems()[size_t(n.panel())], 2);
    else fill_rect(img, kSelBox.x, kSelBox.y, kSelBox.w, kSelBox.h, black);
}

// marker model objects/<name>/<name>_def.lws (loader 0x53b060 through 0x468a60); the markers are without a LOD subfolder
const formats::Lwo& Engine::nav_model(const std::string& name) const {
    auto it = nav_models_.find(name);
    if (it != nav_models_.end()) return it->second;
    auto read = [this](const std::string& f) {
        std::string g = f;
        const size_t k = g.find("/HIGH/");
        if (k != std::string::npos) g.erase(k, 5);
        return read_rel(g);
    };
    return nav_models_.emplace(name, game::build_scene_model("objects/" + name, name + "_def", read, "high")).first->second;
}

// 0x53a2e0 (size s = 8, both callers 0x53cc..: push 0x41000000): cell c is at (c − 7.5) · s · 0.125 (0x5a8128, 0x5a812c);
// models are only loaded on the first call (flag 0x60711c etc.)
void Engine::draw_nav_markers(formats::Rgba& img, const NavLine& line, std::vector<float>& depth, std::vector<uint32_t>& zi, const std::function<void()>& lines_done) const {
    const NavStation& n = *nav_;
    const MapView& mv = n.map();
    const int mode = n.map_mode();
    using V = std::array<double, 3>;
    auto cell = [](const std::array<int, 3>& c) { return V{c[0] - 7.5, c[1] - 7.5, c[2] - 7.5}; };
    auto nib = [](const NavPos& p, int o) { return std::array<int, 3>{int(p[size_t(o)] & 15), int(p[size_t(o + 1)] & 15), int(p[size_t(o + 2)] & 15)}; };
    const auto ship_q = nib(n.ship_pos(), 3), ship_s = nib(n.ship_pos(), 6);
    const bool course = n.has_course();
    const NavPos cpos = course ? n.systems()[size_t(n.course())].pos : NavPos{};
    const auto course_q = nib(cpos, 3), course_s = nib(cpos, 6);
    const auto& quad = n.sector_quadrant();
    const auto& cur = mode == 1 ? quad : n.sector_cursor();   // [0x606f9c]: mode 1 → 0x606f68, otherwise 0x607040
    // 0x538de0: cell under the cursor occupied (sector table 0x607070 or galaxy table 0x607038 ≠ −1) → models sb1/cb1 and
    // line colour byte 0x6332d0 = RGB555 (31, 0, 0), otherwise sb0/cb0 and byte 0x62d6d0 = (8, 0, 0)
    const bool occupied = mode == 1 ? n.galaxy(cur[0], cur[1], cur[2]) != 0xff
                                    : nav_sector_[size_t(cur[0] + cur[1] * 16 + cur[2] * 256)] >= 0;
    const std::string sb = occupied ? "sb1" : "sb0";
    const std::string cb = occupied ? "cb1" : "cb0";   // 0x60706c: drag marker, also after the cursor
    // wall squares, helper lines and their colour follow the target cell 0x607100/0x6070fc/0x607104 (without choice mode = cursor)
    const auto& hov = n.hover();
    const bool hov_occupied = mode == 1 ? n.galaxy(hov[0], hov[1], hov[2]) != 0xff
                                        : nav_sector_[size_t(hov[0] + hov[1] * 16 + hov[2] * 256)] >= 0;
    const V c = cell(hov);

    // course line byte 0x62b6ef = (0, 0, 31) from the course destination to the ship, only if different (0x53ad40ff)
    if (course) {
        V a = cell(mode == 1 ? course_q : course_s), b = cell(mode == 1 ? ship_q : ship_s);
        bool draw = true;
        if (mode == 2) {
            // quadrant distance · s · 2 (0x5a8118), then 0x53a060 (nav_clip_segment) against the cube ±s
            std::array<float, 3> fa{}, fb{};
            for (size_t k = 0; k < 3; ++k) {
                fa[k] = float(a[k] + (course_q[k] - quad[k]) * 16.0);
                fb[k] = float(b[k] + (ship_q[k] - quad[k]) * 16.0);
            }
            draw = nav_clip_segment(fa, fb, 8.0f);
            for (size_t k = 0; k < 3; ++k) { a[k] = fa[k]; b[k] = fb[k]; }
        }
        if (draw && a != b) line(a[0], a[1], a[2], b[0], b[1], b[2], hud_rgb(0, 0, 31));
    }
    // wall squares npx/npy/npz on the grid wall (flags 0x5d06dc/e0/e4 from 0x53b6bc ff., like the grid) and lines from the cursor
    const auto& cam = mv.position();
    auto wall = [&](int ax) { return cam[size_t(ax)] > 0 ? -8.0 : 8.0; };
    const V wp[3] = {{wall(0), c[1], c[2]}, {c[0], wall(1), c[2]}, {c[0], c[1], wall(2)}};
    const formats::Rgb lc = hov_occupied ? hud_rgb(31, 0, 0) : hud_rgb(8, 0, 0);
    for (const V& w : wp) line(c[0], c[1], c[2], w[0], w[1], w[2], lc);
    lines_done();

    // models (order 0x53af60ff.; the drag marker cb0/cb1 on the target cell only in choice mode 0x607124)
    std::vector<render::SceneModel> ms;
    auto add = [&](const std::string& name, const V& p) {
        render::SceneModel m;
        m.mesh = &nav_model(name);
        m.pos = p;
        // Code: s · 0.0625 = 0.5 (0x53b060 → 0x57ce10 onto the mesh from 0x46a0a0). Visible in the original (gdb picture, square npx
        // exactly 1 edge, rings ±1) however is scale 1; why the scaling does not take hold is open
        m.scale = 1.0;
        // object value +0x50 = 1 through 0x468a60 for npx/npy/npz (0x53a30b–0x53a370) and xbox (0x53a426–0x53a431): passed on to 0x586270,
        // bit 0 = without light like the beams (gdb 2026-12-13: npx surface light = LUMI 0.996, switch 1)
        m.unlit = name == "xbox" || name == "npx" || name == "npy" || name == "npz";
        m.software = true;   // software path like grid and points (gdb 2026-12-13, [0x5d3e70] = 0)
        ms.push_back(m);
    };
    if (mode == 1) {
        add("xbox", cell(ship_q));
        if (course) add(sb, cell(course_q));
        if (!(course && quad == course_q)) add(sb, cell(cur));
    } else {
        if (ship_q == quad) add("xbox", cell(ship_s));
        if (course && course_q == quad) add(sb, cell(course_s));
        if (!(course && cur == course_s)) add(sb, cell(cur));
    }
    if (n.picking()) add(cb, c);
    add("npx", wp[0]); add("npy", wp[1]); add("npz", wp[2]);
    // the models draw into the finished map picture (transparent surfaces TRAN 0.5 of npx/npy/npz and box.lwo mix with grid and points)
    formats::Rgba tmp;
    tmp.width = kMap.w; tmp.height = kMap.h;
    tmp.data.resize(size_t(tmp.width) * size_t(tmp.height) * 4);
    for (int y = 0; y < tmp.height; ++y)
        std::memcpy(&tmp.data[size_t(y) * size_t(tmp.width) * 4], &img.data[(size_t(y + kMap.y) * 640 + size_t(kMap.x)) * 4], size_t(tmp.width) * 4);
    render::Camera rc;
    rc.pos = mv.position(); rc.rot = mv.matrix(); rc.fov_deg = 60; rc.width = kMap.w; rc.height = kMap.h;
    // light of the map (0x539758–0x53979e): all lights off and ambient 0.2 (0x539d60), only the map light 0.75 (created 0x538978) on,
    // position −camera position (0x57aeb0 → 0x5827a0) as with the viewer (station.cpp), so direction to the camera
    render::SceneLight light = space_light(opts_.flags, pal_tables_, pal_, pal_valid_);
    light.set.ambient = 0.2f;
    light.set.lights.clear();
    const auto& cp = mv.position();
    const double cl = std::sqrt(cp[0] * cp[0] + cp[1] * cp[1] + cp[2] * cp[2]);
    if (cl > 0) {
        render::Light own;
        own.strength = 0.75f;
        own.dir = {float(cp[0] / cl), float(cp[1] / cl), float(cp[2] / cl)};
        light.set.lights.push_back(own);
    }
    render::render_scene(tmp, rc, ms, &light, nullptr, {}, &depth, {}, &zi);
    for (int y = 0; y < tmp.height; ++y)
        std::memcpy(&img.data[(size_t(y + kMap.y) * 640 + size_t(kMap.x)) * 4], &tmp.data[size_t(y) * size_t(tmp.width) * 4], size_t(tmp.width) * 4);
}

} // namespace sfa::engine
