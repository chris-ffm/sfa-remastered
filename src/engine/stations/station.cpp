// Common frame of the bridge stations (original: region dispatcher 0x50ada0 calls the pointer doXxx of the system; frame 0x53d880…0x53db80).
// A station is an overlay with its own loop through 0x53d670 → 0x550cc0: the frame body 0x444ea0 and with it the flight keep
// running, only the held keys (0x4341f0, main loop 0x444e30) rest. ESC or the strip at the bottom leaves it.
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/textlayout.hpp"
#include "game/shipmodel.hpp"
#include "render/scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <set>

namespace sfa::engine {

bool Engine::start_station(Station s) {
    if (s == Station::None || player_ < 0 || size_t(player_) >= ships_.size()) return false;
    if (station_ != Station::None || nav_ || menu_) return false;
    const ShipInst& me = ships_[size_t(player_)];
    if (me.combat.alive == false || (me.def.id.empty() && me.model.points.empty())) return false;
    // the region dispatcher 0x50ada0 blocks with ship+0x1cc & 0x8800000 (warp running, set by 0x53f790); region_event checks that
    station_ = s;
    leave_outside_view();   // 0x53d713, 0x53d8a3, 0x53d9a3, 0x53dbb3, library/log 0x40ad39
    flc_widgets_reset();   // the FLC widgets of every station are created anew on setup (0x4121d0)
    // helm setup 0x413570: store the palette (0x54fec0 at 0x413597), recompute the colour system from the palette of weapons.gfx (0x4135e9 → 0x406990,
    // 0x4135f2 → 0x54f430) with a mask that protects the entries 0 and 255 (0x4135cd–0x4135e5). Back on leaving (0x54ff40 at 0x413f66).
    if (s == Station::Helm) station_palette_push("weapons", {0, 255});
    // engineering, power view 0x40c410: store 0x40c4e4, palette of engalloc (0x40c524 → 0x54f430), mask 0 and 0xfc–0xff (0x40c500–0x40c519)
    if (s == Station::Engineering) station_palette_push("engalloc", {0, 0xfc, 0xfd, 0xfe, 0xff});
    // same pattern, mask 0 and 0xfc–0xff: communication 0x403476 + 0x403230 (commstat), science 0x5077f7–0x507840 (science),
    // library 0x43da0b–0x43da63 (library). Without it the text colours through COLOR.PAL are off (comm title (0,218,222) instead of (49,188,242))
    if (s == Station::Comm) station_palette_push("commstat", {0, 0xfc, 0xfd, 0xfe, 0xff});
    if (s == Station::Science) station_palette_push("science", {0, 0xfc, 0xfd, 0xfe, 0xff});
    if (s == Station::Library) station_palette_push("library", {0, 0xfc, 0xfd, 0xfe, 0xff});
    switch (s) {
    case Station::Comm: comm_ui_ = CommUi{}; comm_ui_.t0 = now_; comm_ui_.list = comm_list(); break;
    case Station::Engineering: eng_ui_ = EngUi{}; eng_ui_.t0 = now_; eng_ui_.sl.vertical = false; break;
    case Station::Helm: helm_ui_ = HelmUi{}; helm_ui_.map = me.combat.target < 0; local_map_reset(helm_ui_.lm); helm_tick(); break;
    case Station::Science: sci_ui_ = SciUi{}; local_map_reset(sci_ui_.map); break;
    case Station::Library: lib_ui_ = LibUi{}; lib_ui_.t0 = now_; lib_load_index(); break;
    case Station::History: hist_scroll_ = 0; hist_down_ = 0; hist_bar_ = {}; break;   // list to the start (0x50e090(0) at 0x40b48f), oldest line at the top
    default: break;
    }
    // every station setup sets its pointer (0x4500c0, frame 0): engineering "startrek.mdf" (0x40c5af, damage control 0x40e790), comm 0x40375a,
    // helm 0x413bc5, science 0x5084b8 and library 0x43dae0 "default.mdf"; the log 0x40acf0 sets none. Without it the
    // region pointer of the bridge stayed (in engineering the green ENG.PCX instead of the delta, picture comparison 2026-12-10)
    leave_hover_ = false;   // the region is created anew: only the next movement reports an entry
    if (s == Station::Engineering) set_pointer("startrek.mdf", 0);
    else if (s != Station::History) set_pointer("default.mdf", 0);
    mouse_seen_ = true;
    return true;
}

// colour system of a station view: 0x54fec0 stores palette and tables, 0x406990 returns the palette of the background just loaded
// (buffer 0x5d8b38), 0x54f430 recomputes the colour system from it; protected entries (mask edx) keep colour and table row.
void Engine::station_palette_push(const char* background, std::initializer_list<int> keep_idx) {
    if (pal_stack_.size() >= 16) return;
    pal_stack_.push_back({pal_, pal_tables_, pal_valid_});
    std::array<bool, 256> keep{};
    for (int i : keep_idx) keep[size_t(i)] = true;
    const formats::Indexed bg = formats::read_pcx(load_asset("gfx", background, ".pcx"));
    formats::GamePalette base; base.palette = pal_; base.tables = pal_tables_;
    formats::GamePalette g = formats::derive_palette_tables(bg.palette, &base, &keep);
    pal_ = g.palette; pal_tables_ = std::move(g.tables); pal_valid_ = g.valid; ++pal_gen_;
    station_pal_ = true;
}

// 0x54ff40: stored palette back
void Engine::station_palette_pop() {
    if (station_pal_ && film_pal_ && !pal_stack_.empty()) { pal_stack_.pop_back(); station_pal_ = false; return; }   // the station ends under a film (warp, death of the ship): the end of the film then fetches the palette of the bridge
    if (station_pal_ && !pal_stack_.empty()) { pal_ = pal_stack_.back().pal; pal_tables_ = std::move(pal_stack_.back().tables); pal_valid_ = pal_stack_.back().valid; pal_stack_.pop_back(); ++pal_gen_; }
    station_pal_ = false;
}

void Engine::end_station() {
    station_ = Station::None;
    station_palette_pop();
    screen_setup_pointer();   // end of station → 0x525690 → 0x50a7c0 (engineering 0x53dc4c, comm 0x53da33, helm 0x53db33, science 0x53d7b6, log 0x40b2a1)
}

void Engine::close_view() {
    if (station_ != Station::None) end_station();
    if (nav_) { nav_.reset(); station_palette_pop(); nav_button_down_ = -1; nav_slider_drag_ = false; nav_map_drag_ = false; }
}

// frames that call 0x5241e0 on the player ship and keep the ship tick running: stations and navigation (0x53d6f0…0x53db80),
// film message (0x4091e7, [0x5ba424] = 1). Menu 0x44bf7e, help 0x46dce7 and log 0x40ad39 stop the time.
bool Engine::player_view_open() const {
    return station_ != Station::None || nav_ || (dialog_.active && dialog_media_);
}

void Engine::station_draw(formats::Rgba& img) const {
    switch (station_) {
    case Station::Comm: comm_draw(img); break;
    case Station::Engineering: eng_draw(img); break;
    case Station::History: hist_draw(img); break;
    case Station::Library: lib_draw(img); break;
    case Station::Science: sci_draw(img); break;
    case Station::Helm: helm_draw(img); break;
    default: break;
    }
}

void Engine::station_mouse(int x, int y, bool down, int button) {
    mx_ = x; my_ = y; mouse_seen_ = true;
    switch (station_) {
    case Station::Comm: comm_mouse(x, y, down, button); break;
    case Station::Engineering: eng_mouse(x, y, down, button); break;
    case Station::History: hist_mouse(x, y, down, button); break;
    case Station::Library: lib_mouse(x, y, down, button); break;
    case Station::Science: sci_mouse(x, y, down, button); break;
    case Station::Helm: helm_mouse(x, y, down, button); break;
    default: if (!down) end_station(); break;
    }
}

// exit region "leaveStation" (0x5ba224), created in every station setup as quadrilateral (5,460)–(635,480) with callback 0x53df70
// (comm 0x4034df, engineering 0x40c591/0x40e772, helm 0x413708, library 0x43dac7, navigation 0x4544d9, science 0x50820b; the log does not have it).
// Entry (2): default.mdf frame 12, arrow down (0x53df98); exit (3): default.mdf frame 0 (0x53dfaf). The stations evaluate the click (1).
void Engine::leave_region_move(int x, int y) {
    const bool in = ((station_ != Station::None && station_ != Station::History) || nav_) && x >= 5 && x < 635 && y >= 460 && y < 480;
    if (in == leave_hover_) return;
    leave_hover_ = in;
    set_pointer("default.mdf", in ? 12 : 0);
}

void Engine::station_move(int x, int y) {
    mx_ = x; my_ = y; mouse_seen_ = true;
    leave_region_move(x, y);
    if (station_ == Station::Comm && comm_ui_.bar_hold) comm_mouse(x, y, true, 1);
}

void Engine::station_key(const InputEvent& e, bool down) {
    if (down && e.scancode == 41) { end_station(); return; }
    if (down && station_ == Station::Engineering) eng_key(e.scancode);
    if (down && station_ == Station::Library) lib_key(e.scancode);   // ESC (0x53d670: key 0x1b sets 0x5d0780 = 0x5d0778 = 1)
}

// press 0x50cf80: arrow → picture pressed (0x50d520/0x50d5e0) and step ±1, track → ± page, grip → grab offset (0x50d170).
// Held 0x50d020: the grip follows the mouse (0x50d1a0); otherwise at the earliest 500 ms after the press one step per poll while the zone stays the same,
// arrow outside → picture back (0x50d580/0x50d640). Release 0x50d140: arrow picture back. Values limited to 0 … maximum (0x50d7d0, +0x6c/+0x70 = −1);
// value change → top entry of the list (0x43e200 → 0x50e090), the selection stays. Poll at most every 33 ms (+0x84).
void Engine::scroll_bar_tick(ScrollBar& b, const ScrollBarRect& r, int& value, int rows, int max) {
    if (max < 1 || now_ - b.poll < 0x21) return;
    b.poll = now_;
    const int span = r.track_h - r.knob;
    const int t = value * span / max;   // 0x50d6d0
    const int x = mx_, y = my_;
    auto in = [&](int ry, int rh) { return x >= r.x && x < r.x + r.w && y >= ry && y < ry + rh; };
    const int zone = in(r.track_y, r.track_h) ? (y < r.track_y + t ? 3 : y < r.track_y + t + r.knob ? 5 : 4)
                   : in(r.up_y, r.arrow_h) ? 1 : in(r.down_y, r.arrow_h) ? 2 : 0;
    auto set = [&](int v) { value = std::clamp(v, 0, max); };
    if (!b.held) { b.down = false; b.pressed = 0; return; }
    if (!b.down) {
        b.down = true; b.zone = zone; b.press = now_;
        if (zone == 1 || zone == 2) { b.pressed = zone; set(value + (zone == 1 ? -1 : 1)); }
        else if (zone == 3 || zone == 4) set(value + (zone == 3 ? -rows : rows));
        else if (zone == 5) b.grab = y - r.track_y - t;
        return;
    }
    if (b.zone == 5) {
        if (r.track_y + t + b.grab == y) return;
        if (r.track_y + b.grab > y) set(0);
        else if (r.track_y + b.grab + span <= y) set(max);
        else set((y - b.grab - r.track_y) * max / span);   // 0x50d6a0
        return;
    }
    if (b.zone == 0 || now_ - b.press < 0x1f4) return;
    if (zone != b.zone) { if (b.zone <= 2) b.pressed = 0; return; }
    if (b.zone <= 2) b.pressed = b.zone;
    set(value + (b.zone == 1 ? -1 : b.zone == 2 ? 1 : b.zone == 3 ? -rows : rows));
}

// mouse wheel (port addition): per notch MainMenu::kWheelRows lines as in the menu lists, mission objectives entry by entry
void Engine::station_wheel(int notches) {
    if (station_ == Station::Library) lib_wheel(notches);
    if (station_ == Station::History) hist_wheel(notches);
    if (station_ == Station::Comm) comm_wheel(notches);
}

void Engine::station_tick() {
    if (station_ == Station::History) hist_tick();
    if (station_ == Station::Comm) comm_tick();
    if (station_ == Station::Helm) helm_tick();
    if (station_ == Station::Science) sci_tick();
    if (station_ == Station::Engineering) eng_tick();
    if (station_ == Station::Library) lib_tick();
}

void Engine::blit_rgba(formats::Rgba& img, const formats::Rgba* src, int sx, int sy, int w, int h, int dx, int dy) const {
    if (!src) return;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int px = dx + x, py = dy + y, ox = sx + x, oy = sy + y;
            if (px < 0 || py < 0 || px >= img.width || py >= img.height || ox < 0 || oy < 0 || ox >= src->width || oy >= src->height) continue;
            const uint8_t* sp = &src->data[(size_t(oy) * size_t(src->width) + size_t(ox)) * 4];
            if (!sp[3]) continue;
            uint8_t* dp = &img.data[(size_t(py) * size_t(img.width) + size_t(px)) * 4];
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
        }
}

void Engine::fill_rect(formats::Rgba& img, int x, int y, int w, int h, formats::Rgb c) const {
    for (int j = std::max(0, y); j < std::min(img.height, y + h); ++j)
        for (int i = std::max(0, x); i < std::min(img.width, x + w); ++i) {
            uint8_t* p = &img.data[(size_t(j) * size_t(img.width) + size_t(i)) * 4];
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        }
}

// text field as FUN_00544560: wrap at the field width; shrink = make the font smaller step by step down to 100 until the text fits into one line.
// opaque: call without flag 0x2000000 (0x5446d0 directly): every line is copied opaque (0x54e150 instead of 0x54e180, switch 0x54426d),
// so index 0 in text width (at most field width) × font height behind the text
int Engine::draw_wrapped(formats::Rgba& img, int font, int x, int y, int w, int align, const std::string& txt, formats::Rgb c, bool shrink, bool opaque, int gap) const {
    auto wrap = [&](int f) { return wrap_text(txt, w, [&](const std::string& t) { return text_width(f, t); }); };
    auto ls = wrap(font);
    if (shrink) {   // 0x5445bf–0x54464e: shrink; if it then fits into one line, lower by half the height difference
        const int h0 = font_height(font);
        while (ls.size() != 1 && font > 100) ls = wrap(--font);
        if (ls.size() == 1) y += (h0 - font_height(font)) / 2;
    }
    for (const auto& l : ls) {
        const int tw = text_width(font, l);
        if (opaque) fill_rect(img, x + align_offset(w, std::min(tw, w), align), y, std::min(tw, w), font_height(font), pal_[0]);
        draw_text(img, font, x + align_offset(w, tw, align), y, l, c);
        y += font_height(font) + gap;
    }
    return y;
}

// turning step 0x466eb0(a, b): angle = length of (a/640 · 2, b/480 · 2) (0x5a6390 = 2), axis (b', a', 0) normalised in the camera system;
// M = M · R(axis, angle) (0x57b600, 0x57b090)
void Engine::viewer_turn(render::Mat3& M, double a, double b) {
    a = a / 640 * 2; b = b / 480 * 2;
    const double len = std::sqrt(a * a + b * b);
    if (len == 0) return;
    const double ux = b / len, uy = a / len, c = std::cos(len), s = std::sin(len), t = 1 - c;
    const render::Mat3 R{t * ux * ux + c, t * ux * uy, s * uy,
                         t * ux * uy, t * uy * uy + c, -s * ux,
                         -s * uy, s * ux, c};
    render::Mat3 N{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) N[size_t(i * 3 + j)] = M[size_t(i * 3)] * R[size_t(j)] + M[size_t(i * 3 + 1)] * R[size_t(3 + j)] + M[size_t(i * 3 + 2)] * R[size_t(6 + j)];
    M = N;
}

// dragging in the viewer 0x467120, per frame after the tick turning step; held = left button (mask 5 from 0x553cd0: bits 1/4 only with MK_LBUTTON, 0x5539b1),
// window (x, y, w, h) = 0x60271c +0x50/+0x54/+0x58/+0x5c. Head 0x467533–0x4676d3:
// - press: pressed, not dragging, last mouse = mouse; in the window (limits included) rates 0 (0x466fa0(0, 0))
// click 0x46734a–0x46752f (only with pick): set click flag 0x602720 on a press (bit 1); otherwise, if not dragging, the button is up
// (mask 5 = 0) and the flag is set: flag 0, mouse relative to the window (0 ≤ rx < w, 0 ≤ ry < h, 0x4673ba–0x4673f1) → pick(rx, ry).
// pick = false (no hit or polygon in no resource of the list): 0x468050(0x60272c, 1), 0x60272c = 0, state 5 (0x46750f).
// - held and moved, not yet dragging: click discarded (0x602720 = 0), last mouse = mouse; in the window
//   (inclusive): deselect (0x468050(…, 1), 0x60272c = 0), state 5, dragging, rates 0. Released without dragging: no longer pressed
// - released while dragging: all flags 0
// state 5 (only in the tick): dragging and mouse strictly in the window → last mouse = mouse, rates 0, state 6; otherwise state 3 (0x467de2–0x467e5e).
// Before that in every frame selection 0x61a9d8 = −1 (0x467da5); in the tick a part animation 0x602724 first runs backwards to the start
// (0x440740(−1), apply frame 0x4404d0, state stays 5), only then the drag check takes hold.
// State 6 (every frame, 0x467e66): released → rates = momentum, fields 0, state 3; otherwise rates 0, delta = mouse − last mouse,
// after more than 50 ms (0x32) since 0x602698 momentum = delta, with delta ≠ 0 turning step 0x466eb0(dx, dy) and last mouse = mouse.
// The other states (camera flight to the part animation) are run by game::viewer_anim_step, in the same jump table 0x467fc4.
bool Engine::viewer_drag(ViewerDrag& d, int x, int y, int w, int h, bool held, bool tick, render::Mat3& rot, int& rate_x, int& rate_y,
                         const std::function<bool(int, int)>& pick, const std::vector<game::ViewerClip*>* clips, double radius,
                         double* dist) const {
    const int mx = mx_, my = my_;
    const bool in = mx >= x && my >= y && mx <= x + w && my <= y + h;
    bool start = false;
    if (pick) {
        if (!d.click && held) d.click = true;
        else if (!d.dragging && !held && d.click) {
            d.click = false;
            const int rx = mx - x, ry = my - y;
            if (rx >= 0 && rx < w && ry >= 0 && ry < h && !pick(rx, ry)) { if (d.anim.res >= 0) d.anim.recolor = d.anim.res; d.anim.res = -1; d.state = 5; }   // 0x46751a
        }
    }
    if (!d.pressed && held) {
        d.pressed = true; d.dragging = false; d.lx = mx; d.ly = my;
        if (in) rate_x = rate_y = 0;
    } else if (d.pressed && !d.dragging) {
        if (!held) d.pressed = false;
        else if (mx != d.lx || my != d.ly) {
            d.lx = mx; d.ly = my;
            d.click = false;
            if (in) { start = true; if (d.anim.res >= 0) d.anim.recolor = d.anim.res; d.anim.res = -1; d.state = 5; d.dragging = true; rate_x = rate_y = 0; }   // 0x467685
        }
    } else if (d.dragging && !held) d.dragging = d.pressed = d.click = false;
    if (d.state == 5) d.anim.sel = -1;
    if (d.state == 5 && tick && game::viewer_anim_rewind(d.anim, rot)) return start;
    if (d.state == 5 && tick) {
        if (d.dragging) {
            d.lx = mx; d.ly = my;
            if (mx >= x && mx < x + w && my >= y && my < y + h) { rate_x = rate_y = 0; d.state = 6; } else d.state = 3;
        } else d.state = 3;
    } else if (d.state == 6) {
        if (!d.dragging) { rate_x = d.mom_x; rate_y = d.mom_y; d.mom_x = d.mom_y = 0; d.state = 3; }
        else {
            rate_x = rate_y = 0;
            const int dx = mx - d.lx, dy = my - d.ly;
            if (now_ - d.mom_t > 0x32) { d.mom_t = now_; d.mom_x = dx; d.mom_y = dy; }
            if (dx || dy) { viewer_turn(rot, dx, dy); d.anim.own_pos = false; d.lx = mx; d.ly = my; }
        }
    } else if (d.state != 5) {
        double rel = dist ? *dist : 1.75, abs = radius * rel;
        d.state = game::viewer_anim_step(d.anim, d.state, clips, tick, rot, abs, rate_x, rate_y);
        if (dist && abs != radius * rel) *dist = abs / radius;
    }
    return start;
}

// zone colours (callback 0x53d6a0 of science 0x5083ea/0x509deb/0x509ec3 and engineering 0x40c95b/0x40e91c; default 0x466bd0 = base colour):
// level per list entry 0 green (health +0x3c ≥ 0.75), 1 yellow (≥ 0.5, 0x5a8160), 2 red. Setup 0x466970 colours all (0x466a59) and sets
// the time 0x602708 (0x466ba0). In the tick 0x467120 all anew if more than 3000 ms (0xbb8) have passed and the state before the step
// is 3, 6 or 7 (0x4671b1–0x4671e4, time = now). 0x468050 only colours the approached resource 0x60272c (anim.recolor: click without
// hit 0x46751a, start of dragging 0x467685, states 1/7/8). In between the colour stays. Port: if the length of the list changes without
// a setup, it is coloured anew as on setup (in the original the list is fixed from 0x466970 on).
void Engine::viewer_tint(ViewerDrag& d, int state, const ShipInst& sh, const std::vector<std::string>& list) const {
    auto level = [&](size_t i) -> int8_t {
        const auto res = res_view(sh, lower_name(list[i]));
        const double hl = res.destroyed ? 0.0 : res.health;
        return hl >= 0.75 ? 0 : hl >= 0.5 ? 1 : 2;
    };
    const bool all = d.tint.size() != list.size() || (d.tint_t + 3000 < now_ && (state == 3 || state == 6 || state == 7));
    if (all) {
        d.tint.resize(list.size());
        for (size_t i = 0; i < list.size(); ++i) d.tint[i] = level(i);
        d.tint_t = now_;
    }
    if (d.anim.recolor >= 0 && size_t(d.anim.recolor) < list.size()) d.tint[size_t(d.anim.recolor)] = level(size_t(d.anim.recolor));
    d.anim.recolor = -1;
}

// click into the model (0x467390–0x46752f): ray 0x582e10 from the window point, x = (rx − middle)/f, y = −(ry − middle)/f, z = 1 with
// f = (w/2)/tan 45°, turned with the camera matrix and normalised; origin camera position 0x6026fc = rot · (0, 0, −distance), distance = radius · dist
// as render_ship_preview; intersection 0x57d4d0 (mode 3, game::ray_hit_polys), distance ≤ 0 = no hit (0x467442) → false without message.
// In the list of the call the resource is searched whose hit zones (res+0x24, object +4, polygons +0x14/+0x18) contain the polygon
// hit (0x467453–0x4674ef); the approached resource 0x60272c (anim.res) is skipped. The origin is the active
// camera, so also the position of a part animation or of the flight (anim.own_pos).
// Not found: log 0x54d790 "No resource found for given poly" (0x5c91cc), false → state 5. Found: selection = list index,
// state 3 takes it over (0x4678b8): with a part animation (res+0x20) camera flight, without state 8 and selection −1 (0x467c71).
double Engine::viewer_radius(const ShipInst& sh) {
    double r = 1;
    for (const auto& p : sh.model.points) r = std::max(r, std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2]));
    return r;
}

bool Engine::viewer_pick(const ShipInst& sh, const std::vector<std::string>& list, double dist, int w, int h, const render::Mat3& m, int rx, int ry,
                         game::ViewerAnim& anim) {
    const double d = viewer_radius(sh) * dist, f = w / 2.0;
    const double cx = (rx - w / 2) / f, cy = -(ry - h / 2) / f;   // picture centre as integer like the view (0x466e26–0x466e3a)
    std::array<double, 3> dir{m[0] * cx + m[1] * cy + m[2], m[3] * cx + m[4] * cy + m[5], m[6] * cx + m[7] * cy + m[8]};
    const double n = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    const std::array<float, 3> o = anim.own_pos ? anim.pos : std::array<float, 3>{float(-d * m[2]), float(-d * m[5]), float(-d * m[8])};
    const game::RayHit hit = game::ray_hit_polys(sh.model, o,
                                                 {float(dir[0] / n), float(dir[1] / n), float(dir[2] / n)});
    if (hit.poly < 0 || hit.t <= 0) return false;
    const auto& base = sh.model.part_poly_base;
    if (!base.empty() && base[0] <= size_t(hit.poly)) {
        const size_t obj = size_t(std::upper_bound(base.begin(), base.end(), size_t(hit.poly)) - base.begin()) - 1;
        const int local = int(size_t(hit.poly) - base[obj]);
        for (size_t k = 0; k < list.size(); ++k) {
            if (int(k) == anim.res) continue;
            const int i = sh.power.find(list[k]);
            if (i < 0 || size_t(i) >= sh.res_areas.size()) continue;
            for (const auto& a : sh.res_areas[size_t(i)])
                if (a.object == int(obj) && std::find(a.polys.begin(), a.polys.end(), local) != a.polys.end()) {
                    anim.sel = int(k);
                    return true;
                }
        }
    }
    log_line("No resource found for given poly");
    return false;
}

// res+0x20 per list entry: own animation of every resource (0x518c9d), file scene_file_path(animation field); nullptr without field
// or file (log "couldn't load animation %s for read" 0x5c3ce4, once per resource)
std::vector<game::ViewerClip*> Engine::viewer_clips(const ShipInst& sh, const std::vector<std::string>& list) {
    std::vector<game::ViewerClip*> out;
    const std::string id = lower_name(sh.def.id);
    for (const auto& name : list) {
        game::ViewerClip* c = nullptr;
        for (const auto& rd : sh.def.resources) {
            if (lower_name(rd.name) != lower_name(name) || rd.animation.empty()) continue;
            const std::string key = id + "/" + lower_name(rd.name);
            auto it = viewer_clip_cache_.find(key);
            if (it == viewer_clip_cache_.end()) {
                // folder from the field itself (0x43ec90 → 0x440d90): the GRIS loads with ent_shld the file ships/ent/ent_shld.lws
                const std::string file = scene_file_path(rd.animation);
                auto b = read_rel(file);
                if (b.empty()) log_line("couldn't load animation " + file + " for read");
                it = viewer_clip_cache_.emplace(key, b.empty() ? game::ViewerClip{} : game::viewer_clip(formats::parse_lws(std::string(b.begin(), b.end())))).first;
            }
            if (!it->second.pos.empty()) c = &it->second;
            break;
        }
        out.push_back(c);
    }
    return out;
}

// 3D preview of a ship like viewer 0x466db0 → 0x466970: model at the origin, distance 1.75 · radius (0x5a636c), opening π/2 (0x5432f0),
// camera = rot · (0, 0, −distance) (0x57aed0); rot = Ry(−π/2) after the reset, then turned by the turning steps of the tick 0x467120
// tint (science 0x5083e0, engineering 0x40c9e0, damage view 0x40e9a1): list of the resources of the call. Then without texture in
// palette colour as 0x466970: all polygons base colour [0x62bab0] = (0, 31, 0) (0x466be0, polygon+0x2c), then per list entry in
// list order its hit zone polygons (res+0x24, 0x516680) in the colour of 0x53d6a0 (0x466ce0): health +0x3c ≥ 0.75 green,
// ≥ 0.5 yellow [0x6336b0] = (31, 31, 0), otherwise red [0x6332d0] = (31, 0, 0). Level per entry from viewer_tint (levels), otherwise current. Open: light model (0x582170/0x585460, table 0x61b6d0).
formats::Rgba Engine::render_ship_preview(const ShipInst& sh, int w, int h, const render::Mat3& rot, double dist, const std::vector<std::string>* tint,
                                          const std::array<float, 3>* pos, const std::vector<int8_t>* levels, const formats::Rgb* clear,
                                          std::vector<render::OutlineEdge>* edges) const {
    formats::Rgba img;
    img.width = w; img.height = h;
    img.data.assign(size_t(w) * size_t(h) * 4, 0);
    for (size_t i = 0; i < img.data.size(); i += 4) {
        if (clear) { img.data[i] = clear->r; img.data[i + 1] = clear->g; img.data[i + 2] = clear->b; }
        img.data[i + 3] = 255;
    }
    if (sh.model.points.empty()) return img;
    const double d = viewer_radius(sh) * dist;   // distance 0x60269c (radius [+0x30]: largest point distance); zoom 0x466fb0 changes it
    render::Camera cam;
    cam.width = w; cam.height = h; cam.fov_deg = 90;
    cam.rot = rot;
    cam.pos = pos ? std::array<double, 3>{(*pos)[0], (*pos)[1], (*pos)[2]} : std::array<double, 3>{-d * rot[2], -d * rot[5], -d * rot[8]};
    const std::string id = lower_name(sh.def.id);
    render::SceneModel mdl;
    mdl.mesh = &sh.model;
    mdl.tex = [this, id](const std::string& name) -> const formats::Indexed* {
        const std::string key = id + "/" + lower_name(name);
        auto it = const_cast<Engine*>(this)->textures_.find(key);
        if (it != textures_.end()) return &it->second;
        const std::string p = find("ships/" + id + "/texture/" + name);
        if (p.empty()) return nullptr;
        try { return &const_cast<Engine*>(this)->textures_.emplace(key, formats::read_pcx(formats::read_file(p))).first->second; } catch (...) { return nullptr; }
    };
    // With a colour (engineering 0x40c9e0/0x40e9a1, science 0x5083e0) 0x466be0 sets +0x3c = 1 per polygon: draw kind 1 = edges only
    // (0x584b30 → lines 0x587f60). Runtime evidence: the engineering station in the original under Wine shows the model as an edge picture
    mdl.outline = tint != nullptr;
    mdl.edges = edges;
    mdl.poly_order = game::area_poly_order(sh.model);   // 0x586620: same node order as 0x52ea30
    if (tint) {
        auto rgb = [&](int r5, int g5, int b5) { const formats::Rgb c = hud_rgb(r5, g5, b5); return std::array<uint8_t, 3>{c.r, c.g, c.b}; };
        mdl.poly_color.assign(sh.model.polys.size(), rgb(0, 31, 0));
        for (size_t k = 0; k < tint->size(); ++k) {
            const std::string& name = (*tint)[k];
            const int i = sh.power.find(name);
            if (i < 0 || size_t(i) >= sh.res_areas.size()) continue;
            const auto res = res_view(sh, lower_name(name));
            const double hl = res.health;
            const int lv = levels && k < levels->size() ? (*levels)[k] : hl >= 0.75 ? 0 : hl >= 0.5 ? 1 : 2;   // without levels: current health
            const auto c = res.destroyed || lv == 2 ? rgb(31, 0, 0) : lv == 1 ? rgb(31, 31, 0) : rgb(0, 31, 0);
            for (const auto& a : sh.res_areas[size_t(i)]) {
                if (a.object < 0 || size_t(a.object) >= sh.model.part_poly_base.size()) continue;
                const size_t base = sh.model.part_poly_base[size_t(a.object)];
                const size_t end = size_t(a.object) + 1 < sh.model.part_poly_base.size() ? sh.model.part_poly_base[size_t(a.object) + 1] : sh.model.polys.size();
                for (int p : a.polys)
                    if (p >= 0 && base + size_t(p) < end) mdl.poly_color[base + size_t(p)] = c;
            }
        }
    }
    // viewer light 0x466970: directional light 0.75 (0x5825e0), position = −camera position (0x466b6c, 0x5827a0), so direction to the camera;
    // 0x468020 switches all lights on before drawing (also the space light) and sets the saved ambient (0x466b04 = space value 0.5).
    render::SceneLight light = space_light(opts_.flags, pal_tables_, pal_, pal_valid_);
    if (mdl.outline) {
        // Edge viewer (engineering, science): ambient 0.1 (value of 0x467ff0) and only its own light 0.75. Runtime evidence (gdb while
        // drawing): [0x615548] = 0.1, only the viewer light (0x5825b9) on, space light off
        light.set.ambient = 0.1f;
        light.set.lights.clear();
    }
    const double cl = std::sqrt(cam.pos[0] * cam.pos[0] + cam.pos[1] * cam.pos[1] + cam.pos[2] * cam.pos[2]);
    if (cl > 0) {
        render::Light own;
        own.strength = 0.75f;
        own.dir = {float(cam.pos[0] / cl), float(cam.pos[1] / cl), float(cam.pos[2] / cl)};
        light.set.lights.push_back(own);
    }
    render::render_scene(img, cam, {mdl}, &light);
    return img;
}

void Engine::draw_ship_outline(formats::Rgba& img, int x, int y, const ShipInst& sh, int w, int h, const render::Mat3& rot, double dist, const std::vector<std::string>& tint,
                               const std::array<float, 3>* pos, const std::vector<int8_t>* levels, const formats::Rgb* clear) const {
    const bool wire = external_images_.count(TextRun::kWire) > 0;
    auto edges = std::make_shared<std::vector<render::OutlineEdge>>();
    formats::Rgba pv = render_ship_preview(sh, w, h, rot, dist, &tint, pos, levels, clear, wire ? edges.get() : nullptr);
    blit_rgba(img, &pv, 0, 0, w, h, x, y);
    if (!wire) return;
    if (!note_image(img, TextRun::kWire, nullptr, x, y, w, h, {x, y, w, h})) {   // no alternative rendering here: as pixels after all
        pv = render_ship_preview(sh, w, h, rot, dist, &tint, pos, levels, clear);
        blit_rgba(img, &pv, 0, 0, w, h, x, y);
        return;
    }
    // common edges of two polygons only once (in the original the one drawn first wins at equal depth)
    std::set<std::array<long, 4>> seen;
    std::erase_if(*edges, [&](const render::OutlineEdge& e) {
        std::array<long, 2> a{std::lround(e.x0 * 64), std::lround(e.y0 * 64)}, b{std::lround(e.x1 * 64), std::lround(e.y1 * 64)};
        if (b < a) std::swap(a, b);
        return !seen.insert({a[0], a[1], b[0], b[1]}).second;
    });
    std::stable_sort(edges->begin(), edges->end(), [](const auto& a, const auto& b) { return a.z > b.z; });
    text_[img.width != 640].runs.back().edges = std::move(edges);
}

}  // namespace sfa::engine
