// Science station (original: doScience 0x53d6f0 → scan view 0x5077d0).
// Map of the surroundings, target picture, data field by recognition level (0x502c40), resource list of the target, SCAN/LAUNCH, LIBRARY.
// Map: 3D close range map (local_map.cpp, 0x538630), map pads turn the camera, SHORT/LONG size 10000/50000,
// SYST. system view (mask bit 4, 0x539390).
// Model pads 0x53de00: turn rates 0x466fa0, zoom 0x466fb0, tick 0x467120 (sci_tick).
// Celestial body as target: target picture 0x509fc0, typewriter 0x508dc0, data block (0x5037d0) with addition 0x505d00.
// Probe view 0x509450: the observer [0x6033f8] (map, level, distance) is the player ship or the chosen probe.
// Target picture untextured in palette colour (mode 1, 0x466db0) with the light of the 3D scene.
// SYST.: a click into the map only chooses the labelled body (0x53c300 → [0x607004]; a hit reports kind 4 (0x53c414), 0x508c20 without effect).
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "game/orbit.hpp"
#include "game/ship_systems.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sfa::engine {

namespace {
using R = MenuRect;
bool inside(const R& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
[[maybe_unused]] constexpr R kMap{19, 120, 221, 154}, kModel{252, 151, 216, 142};
constexpr R kScan{509, 124, 118, 17}, kNext{568, 141, 59, 17}, kPrev{509, 141, 59, 17};
constexpr R kLaunch{509, 176, 118, 17}, kNextProbe{568, 193, 59, 17}, kPrevProbe{509, 193, 59, 17}, kLib{506, 358, 124, 41};
constexpr R list_row(size_t i) { return {i % 2 ? 248 : 116, 300 + 15 * int(i / 2), 128, 15}; }
constexpr R kRange[3] = {{72, 278, 56, 15}, {128, 278, 56, 15}, {184, 278, 56, 15}};   // SYST./SHORT/LONG (0x509699–0x509783)
// control crosses from guide.gfx (0x50793f–0x50819d): map at x 54…, model offset by 325; picture normal = first cell
// area Down 41 wide, picture 40 wide, stretched to the area (0x5476c0, as the helm)
struct Pad { R r; int sx, sy, sw, sh; };
constexpr Pad kPads[6] = {{{63, 307, 41, 20}, 8, 5, 41, 20}, {{62, 346, 41, 20}, 8, 59, 40, 20}, {{54, 316, 20, 41}, 56, 5, 20, 41},
                          {{93, 316, 20, 41}, 56, 48, 20, 41}, {{70, 323, 27, 14}, 104, 5, 27, 14}, {{70, 336, 27, 13}, 104, 48, 27, 13}};
constexpr int kShipPadDx = 325;
// list 0x53e060: top resources (+0x50 = 0) without flag 0x20 ("Hide:", 0x518775)
bool listed(const data::ShipDef& d, const data::Resource& r) {
    if (!r.parent.empty()) return false;
    for (const auto& h : d.hide) if (lower(h) == lower(r.name)) return false;
    return true;
}
}  // namespace

// recognition level (0x502c40): distance² − (r1 + r2)², sensors of the observer
int Engine::sci_level(const ShipInst& v, const ShipInst& t) const {
    double d2 = 0;
    for (size_t k = 0; k < 3; ++k) { const double d = v.flight.pos[k] - t.flight.pos[k]; d2 += d * d; }
    const double rr = v.body_radius + t.body_radius;
    bool has = false;
    for (const auto& r : v.def.resources) if (lower_name(r.name) == "sensors") has = true;
    const ResView s = res_view(v, "sensors");
    return game::detection_level(has, s.on && !s.destroyed, s.on ? s.health : 0, d2 - rr * rr);
}

// lines 0x6032e8 (mass), 0x603310 (diameter), 0x603360/0x603388/0x603338 (type, composition, atmosphere) from 0x503ad0;
// data block 0x5039c0 and typewriter 0x508dc0 read the same buffers (assignment 0x5043f6–0x50441f)
static std::array<std::string, 5> body_text(const data::StringDb& sdb, int kind, uint32_t packed) {
    const game::BodyScan sc = game::body_scan(kind, packed);
    std::array<std::string, 5> t;
    char b[96];
    std::snprintf(b, sizeof b, "%s: %d%s", sdb.get(76).c_str(), sc.mass, sc.unit.c_str()); t[0] = b;
    std::snprintf(b, sizeof b, "%s: %dk", sdb.get(77).c_str(), sc.diameter); t[1] = b;
    const game::BodyLine* l[3] = {&sc.type, &sc.second, &sc.third};
    for (size_t i = 0; i < 3; ++i) t[i + 2] = sdb.get(size_t(l[i]->label)) + ": " + (l[i]->value_sdb >= 0 ? sdb.get(size_t(l[i]->value_sdb)) : l[i]->text);
    return t;
}

static int body_kind(const data::Body& b) { return b.kind == data::BodyKind::Sun ? 4 : b.kind == data::BodyKind::Moon ? 3 : 1; }

// system view: distance from the records of the system (0x537150, 0x5395c5); set_size only resets the camera for a changed
// distance (0x539689), therefore equivalent at every tick (change of system)
void Engine::sci_system_size() {
    SciUi& u = sci_ui_;
    const data::StarSystem* sys = system(ships_[size_t(sci_observer())].system);   // 0x537150 with quadrant 0x606f68 of the map owner (0x538778)
    const double size = game::system_map_size(sys ? sys->bodies : std::vector<data::Body>{});
    if (size != u.map.size) local_map_set_size(u.map, size);
}

// tick of the scan loop: map, then viewer 0x467120 (only with view 0x20, 0x508b57): at the earliest after 33 ms (0x46717b) with turn rates ≠ 0
// one step 0x466eb0. New target → 0x509d50 → 0x4668e0 → basis 0x466970: position, distance and turn rates back (0x466ba6/0x466bb6).
// Observer [0x6033f8], setters only 0x50786f/0x50950e. Deleted probe: 0x5228a0 releases it through 0x5133c0, the original then reads
// released memory (undefined); the port falls back to the player ship to protect against a crash
int Engine::sci_observer() const {
    const int o = sci_ui_.observer;
    return o >= 0 && size_t(o) < ships_.size() && !ships_[size_t(o)].deleted ? o : player_;
}

// NextProbe (0x68) / PrevProbe (0x69), 0x509450: probe list (Probe resource +0xb0) cyclic, 0x52b260 forward (without choice the first, after
// the last the first again), 0x52b2f0 backward (without choice the last, before the first the last); not in the list → none (0x5cf4e0).
// Empty: SDB 49. When the first chosen probe comes again, the player ship applies (0x5094e4). After that the map anew around the observer
// (0x53d010, 0x538630: camera back, size from the mask 0x6033e8 stays), message SDB 51 (ship) or 52 (probe).
void Engine::sci_probe_cycle(bool next) {
    SciUi& u = sci_ui_;
    auto say = [&](int idx) { u.msg = idx; u.msg_until = now_ + 2000; };
    std::vector<int> list;   // deleted probes are no longer in the list (0x526dd1)
    for (int p : ships_[size_t(player_)].probes) if (!ships_[size_t(p)].deleted) list.push_back(p);
    int cur = u.probe;
    if (cur == player_) { u.probe_first = -1; cur = -1; }   // 0x50945d
    const int res = game::probe_step(list, cur, next);
    u.probe = res;
    if (res < 0) { say(49); return; }
    if (u.probe_first < 0) u.probe_first = res;
    else if (u.probe_first == res) u.probe = player_;
    u.observer = u.probe;
    local_map_reset(u.map);
    if (u.map.system) sci_system_size();
    say(u.observer == player_ ? 51 : 52);
}

void Engine::sci_tick() {
    SciUi& u = sci_ui_;
    local_map_hold(u.map);
    if (u.map.system) sci_system_size();
    u.map.view.tick(now_);
    if (u.pad >= 0 && now_ >= u.repeat) model_pad(u, u.pad);   // held: event 0 again after > 250 ms (0x5539d1)
    const int tg = ships_[size_t(player_)].combat.target;
    if (tg != u.shown) { u.shown = tg; u.sel.clear(); u.drag.anim.sel = -1;   // 0x509ef5–0x509f01: new target [0x6033ec], selection [0x603400] = −1
        u.view_rot = kViewerRot; u.dist = 1.75; u.rate_x = u.rate_y = 0; u.view_tick = now_; u.drag.pressed = u.drag.dragging = false; u.drag.state = 3; u.drag.anim = {}; u.drag.tint.clear(); game::typewriter_start(u.tw, now_); }
    // typewriter 0x508dc0 (from 0x508a50, only planet/moon 0x80/0x100); target a ship: view 0x20, no call
    const bool ship_target = tg >= 0 && size_t(tg) < ships_.size() && ships_[size_t(tg)].combat.alive;
    if (const data::Body* body = !ship_target && tg >= 0 && size_t(tg) < ships_.size() ? object_body(ships_[size_t(tg)]) : nullptr; body && body_kind(*body) != 4) {
        const auto t = body_text(strings("sfa_"), body_kind(*body), body->packed);
        const size_t len[5] = {t[0].size(), t[1].size(), t[2].size(), t[3].size(), t[4].size()};
        game::typewriter_step(u.tw, now_, len);
    }
    const bool tick = now_ - u.view_tick >= 0x21;
    if (tick) {
        if (u.rate_x || u.rate_y) { viewer_turn(u.view_rot, u.rate_x, u.rate_y); u.drag.anim.own_pos = false; }
        u.view_tick = now_;
    }
    // dragging turns the model; state 5/6 releases the selection (0x508ad3: release button [0x6033c8][0x61a9d4], 0x61a9d4 = 0x603400 = −1)
    // click into the target picture (viewer_pick): list as the colouring (list 0x603414/count 0x60342c, 0x508b72); not found → state 5, the
    // selection is released (0x467da5, 0x508ad3); hit: return 0x61a9d8 → selection (0x508ae5–0x508b40), plus the camera flight
    std::function<bool(int, int)> pick;
    std::vector<std::string> list;
    const ShipInst& vs = ship_target ? ships_[size_t(tg)] : ships_[size_t(player_)];
    const int ob = sci_observer();
    const bool body_shown = !ship_target && tg >= 0 && size_t(tg) < ships_.size() && object_body(ships_[size_t(tg)]);
    if (!body_shown && (&vs == &ships_[size_t(ob)] ? 0 : sci_level(ships_[size_t(ob)], vs)) < 9 && !vs.model.points.empty())
    {
        for (const auto& rd : vs.def.resources) if (listed(vs.def, rd)) list.push_back(rd.name);
        pick = [&](int rx, int ry) { return viewer_pick(vs, list, u.dist, kModel.w, kModel.h, u.view_rot, rx, ry, u.drag.anim); };
    }
    const auto clips = viewer_clips(vs, list);
    const int vstate = u.drag.state;
    viewer_drag(u.drag, kModel.x, kModel.y, kModel.w, kModel.h, u.held, tick, u.view_rot, u.rate_x, u.rate_y, pick, &clips, viewer_radius(vs), &u.dist);
    viewer_tint(u.drag, vstate, vs, list);
    if (const int s = u.drag.anim.sel; s >= 0 && size_t(s) < list.size()) u.sel = lower_name(list[size_t(s)]);
    if (u.drag.state == 5 || u.drag.state == 6) u.sel.clear();
}

// 0x466fb0: distance · (1 − z); discarded if it thereby grows above 4 · radius (0x46700b) or drops below 0.5 · radius (0x467033)
static double viewer_zoom(double dist, double z) {
    const double n = dist * (1 - z);
    if ((n > dist && n > 4) || (n < dist && n < 0.5)) return dist;
    return n;
}

// event 0 of a model pad (table 0x53df38): Up (0, −s), Down (0, s), Left (−s, 0), Right (s, 0), then s + 5 up to 100;
// ZoomIn/Out 0x466fb0(±z), z + 0.05 up to 0.5
template <class Ui> void Engine::model_pad(Ui& u, int i) {
    u.pad = i;
    u.repeat = now_ + kWidgetRepeatMs;
    if (i < 4) {
        u.rate_x = i == 2 ? -u.step : i == 3 ? u.step : 0;
        u.rate_y = i == 0 ? -u.step : i == 1 ? u.step : 0;
        u.step = std::min(u.step + 5, 100);
    } else {
        // 0x466fb0 acts on the active camera (+0xbc): with its own position (part animation, flight) its length, distance then = |pos|
        auto& an = u.drag.anim;
        if (an.own_pos) {
            const int tg = ships_[size_t(player_)].combat.target;
            const bool st = tg >= 0 && size_t(tg) < ships_.size() && ships_[size_t(tg)].combat.alive;
            const double r = viewer_radius(ships_[size_t(st ? tg : player_)]);
            const double len = std::sqrt(double(an.pos[0]) * an.pos[0] + double(an.pos[1]) * an.pos[1] + double(an.pos[2]) * an.pos[2]) / r;
            const double d = viewer_zoom(len, i == 4 ? u.zoom : -u.zoom);
            if (len > 0) for (auto& c : an.pos) c = float(c * d / len);
            u.dist = d;
        } else u.dist = viewer_zoom(u.dist, i == 4 ? u.zoom : -u.zoom);
        u.zoom = std::min(u.zoom + 0.05, 0.5);
    }
}

template void Engine::model_pad(SciUi&, int);
template void Engine::model_pad(HelmUi&, int);   // helm kind 1: callback 0x416250 → 0x53de00

// message 0x50a3e0: clear data field (514,219) 110×112 (0x50a500), text font 8 at (514,221) 110×100 centred. Colour from the caller
// (0x509170): red (1,0,0) for SDB 44–50, green (0,1,0) for the switching 51/52 (0x509542–0x50957c)
void Engine::sci_message(formats::Rgba& img) const {
    const int m = sci_ui_.msg;
    fill_rect(img, 514, 219, 110, 112, hud_rgb(0, 0, 0));
    draw_wrapped(img, 8, 514, 221, 110, 2, const_cast<Engine*>(this)->strings("sfa_").get(size_t(m)), m == 51 || m == 52 ? hud_rgb(0, 31, 0) : hud_rgb(31, 0, 0));
}

// latched range button: 0 SYST. (mask bit 4), 1 SHORT (bit 0x10), 2 LONG (bit 8)
int Engine::sci_range() const {
    const SciUi& u = sci_ui_;
    return u.map.system ? 0 : u.map.size == 50000 ? 2 : 1;
}

void Engine::sci_draw(formats::Rgba& img) const {
    const SciUi& u = sci_ui_;
    auto* self = const_cast<Engine*>(this);
    const ShipInst& me = ships_[size_t(player_)];
    if (const formats::Rgba* bg = self->gfx_rgba("science", false)) blit_rgba(img, bg, 0, 0, 640, 480, 0, 0); else fill_rect(img, 0, 0, 640, 480, {0, 0, 0});
    note_image(img, "science.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative rendering: frame above the console
    if (!font_loaded_) return;
    auto& sdb = self->strings("sfa_");
    // colour (0.17647; 0.41176; 0.8549) · 31 truncated (0x509a65–0x509cc3)
    // black (fills 0x5466d0, button font) through table 0 as at the helm: in the colour system of science.gfx (0,4,0)
    const formats::Rgb blue = hud_rgb(5, 12, 26), black = hud_rgb(0, 0, 0), green = hud_rgb(0, 31, 0), red = hud_rgb(31, 0, 0), yellow = hud_rgb(31, 31, 11), white = hud_rgb(31, 31, 31);
    draw_wrapped(img, 104, 281, 122, 160, 2, sdb.get(31), blue, true);   // SDB 31, 160×24; shrinking 0x544560 (flag 0x60b8cc on)
    draw_wrapped(img, 102, 508, 111, 118, 2, sdb.get(37), blue, true);   // TARGET
    draw_wrapped(img, 102, 508, 163, 118, 2, sdb.get(38), blue, true);   // PROBE
    // SDB 42 bottom left (23,281) only if 0x55b560() != 2; German version: 2 → not drawn
    for (const auto& a : {std::pair<const char*, R>{"sciicon1.flc", {252, 120, 23, 22}}, {"sciicon2.flc", {445, 120, 23, 22}}, {"scianim1.flc", {16, 306, 31, 53}},
                          {"scianim2.flc", {444, 306, 31, 53}}, {"scianim3.flc", {508, 341, 122, 16}}, {"scianim4.flc", {446, 463, 135, 17}}})
        blit_widget(img, a.first, a.second.w, a.second.h, a.second.x, a.second.y);

    // buttons from scibtns.gfx converted through 0x53dfd0 (0x406960, as the helm), picture normal = second cell of 0x545e00;
    // label 0x546210 black
    const formats::Rgba* sb = self->gfx_fit("scibtns", 0, 0, false);
    auto btn = [&](const char* cell, const R& r, int sx, int sy, int idx, int font, int dx, int dy) {
        blit_part(img, cell, sb, sx, sy, r.w, r.h, r.x, r.y);
        const size_t first = text_[0].runs.size();
        draw_button_text(img, font, r.x + dx, r.y, r.w - dx, r.h, sdb.get(size_t(idx)), black, true, dy);
        center_text(first, r);
    };
    btn("scibtns.gfx#wide", kScan, 0, 48, 42, 102, 0, 2); btn("scibtns.gfx#half", kNext, 0, 84, 32, 102, 0, 2); btn("scibtns.gfx#half", kPrev, 0, 84, 33, 102, 0, 2);
    btn("scibtns.gfx#wide", kLaunch, 0, 48, 34, 102, 0, 2); btn("scibtns.gfx#half", kNextProbe, 0, 84, 35, 102, 0, 2); btn("scibtns.gfx#half", kPrevProbe, 0, 84, 36, 102, 0, 2);
    {   // LIBRARY (0,139) / (0,180), offset (13,−6); white area transparent, below it the numbers of the background (original picture, derived)
        blit_part(img, "scibtns.gfx#archive", self->gfx_fit("scibtns", 0, 0, true), 0, 139, kLib.w, kLib.h, kLib.x, kLib.y);
        const size_t first = text_[0].runs.size();
        draw_button_text(img, 102, kLib.x + 13, kLib.y, kLib.w - 13, kLib.h, sdb.get(53), black, true, -6);
        center_text(first, {kLib.x + 28, kLib.y + 1, kLib.w - 28, 19});   // bar beside the drawing field
    }
    // SYST./SHORT/LONG normal (0,106), latched (0,122): latching buttons (flag 5), entry SHORT (0x5084fe → 0x55ab70), the callbacks
    // 0x509590/0x5095e0/0x509630 release the previous one; another click on the latched one leaves it (picture evidence)
    const int range = sci_range();
    for (int k = 0; k < 3; ++k) btn(k == range ? "scibtns.gfx#range+" : "scibtns.gfx#range", kRange[k], 0, k == range ? 122 : 106, 39 + k, 101, 1, 3);   // offset (1,3,1,3)
    for (const Pad& p : kPads)
        if (const formats::Rgba* gd = self->gfx_fit("guide", p.r.w, p.r.h, true, p.sx, p.sy, p.sw, p.sh))
            for (int dx : {0, kShipPadDx}) blit_part(img, "guide.gfx#" + std::to_string(&p - kPads), gd, 0, 0, p.r.w, p.r.h, p.r.x + dx, p.r.y);

    // close range map 0x538630 (callback 0x53c4c0); the target is selected, without a target the own ship (0x5087f0, derived)
    // observer [0x6033f8]: player ship or chosen probe (0x509450); map, level and distance start from it (0x508455, 0x50a2e3–0x50a36a)
    const int ob = sci_observer();
    const ShipInst& obs = ships_[size_t(ob)];
    const int tg = me.combat.target;
    draw_local_map(img, u.map, ob, tg >= 0 ? tg : player_, u.map.system ? const_cast<Engine*>(this)->system(obs.system) : nullptr);

    // without a target the display observes the own ship (0x5087f0/0x508a20): level 0, everything visible
    const bool has_target = tg >= 0 && size_t(tg) < ships_.size() && ships_[size_t(tg)].combat.alive;
    // celestial body as target (kind 2, display 0x509d50 → 0x509f30, data 0x5037d0); body kind body+0x54: planet 1, moon 3, sun 4
    if (const data::Body* body = !has_target && tg >= 0 && size_t(tg) < ships_.size() ? self->object_body(ships_[size_t(tg)]) : nullptr) {
        const ShipInst& bo = ships_[size_t(tg)];
        const int kind = body_kind(*body);
        // target picture 0x509fc0 at (252,151) 216×142 (0x509f59–0x509f76): planet/moon sci%02dplt.gfx with class − 7, sun sci%02dsun.gfx with class + 1.
        // Open: 0x509d50 additionally calls 0x4668e0 (3D view of the body).
        char fn[16];
        std::snprintf(fn, sizeof fn, kind == 4 ? "sci%02dsun" : "sci%02dplt", kind == 4 ? body->texture() + 1 : body->texture() - 7);
        fill_rect(img, kModel.x, kModel.y, kModel.w, kModel.h, black);
        if (note_globe(img, bo, *body, hud_rgb(0, 31, 0), 66, kModel.x + 138, kModel.y + 71, {kModel.x, kModel.y, kModel.w, kModel.h})) {}   // sphere right of the name as in the pictures
        else if (const formats::Rgba* pic = self->gfx_fit(fn, 0, 0, false)) blit_rgba(img, pic, 0, 0, kModel.w, kModel.h, kModel.x, kModel.y);
        // 0x509f30: body name (body+0, cf. 0x502ad0) in font 0x65 white at (256,155) 208×134, left; below it the typewriter
        // 0x508dc0: line i at y = 12·(i + 1) + 219, 208×16, left (0x508f57–0x508f7b). The original only draws the new prefix onto the
        // standing picture; the port redraws every frame, so finished lines are visible completely and the running one up to the counter (derived).
        draw_wrapped(img, 101, 256, 155, 208, 0, body->name, white);
        if (kind != 4) {
            const auto bt = body_text(sdb, kind, body->packed);
            for (int i = 0; i < 5; ++i)
                if (const size_t n = game::typewriter_shown(u.tw, i, bt[size_t(i)].size()))
                    draw_wrapped(img, 101, 256, 12 * (i + 1) + 219, 208, 0, bt[size_t(i)].substr(0, n), white);
        }
        fill_rect(img, 116, 300, 260, 90, black);   // 0x50a520: celestial bodies have no list, the area stays cleared
        // data field 0x5037d0: clear (514,219,110×112), name 0x502ad0 (kind 0x80: sensors missing SDB 69, off SDB 70, otherwise body name)
        fill_rect(img, 514, 219, 110, 112, black);
        const int level = sci_level(obs, bo);
        draw_wrapped(img, 8, 514, 219, 110, 2, level == 11 ? sdb.get(69) : level == 10 ? sdb.get(70) : bo.name, white);
        int row = 0;
        auto line = [&](const std::string& s, formats::Rgb c, int align = 0) { draw_wrapped(img, 8, 514, 231 + 10 * row++, 110, align, s, c); };
        char b[96];
        if (level > 9) { line(sdb.get(109), red, 2); line(sdb.get(110), red, 2); }   // 0x503875: level > 9 (not ≥ 9 as for ships)
        else {
            double d2 = 0;
            for (size_t k = 0; k < 3; ++k) { const double d = obs.flight.pos[k] - bo.flight.pos[k]; d2 += d * d; }
            const double q = std::max(0.0, d2 - (obs.body_radius + bo.body_radius) * (obs.body_radius + bo.body_radius));   // 0x5029e0
            if (q < 1e10) std::snprintf(b, sizeof b, "%s: %d", sdb.get(73).c_str(), int(std::sqrt(q))); else std::snprintf(b, sizeof b, "%s: %dk", sdb.get(73).c_str(), int(std::sqrt(q) * 0.001));
            line(b, white);
            // data block 0x5039c0/0x503ad0: mass, diameter, type, composition/spectral class, atmosphere/temperature (game::body_scan)
            for (const std::string& t : body_text(sdb, kind, body->packed)) line(t, white);
            if (level <= 5)   // 0x505d00: tech level, friendly with, life forms
                for (const game::BodyLine& l : game::body_civ(kind, body->packed))
                    line(sdb.get(size_t(l.label)) + ": " + (l.value_sdb >= 0 ? sdb.get(size_t(l.value_sdb)) : std::string()), white);
        }
        if (u.msg >= 0 && now_ < u.msg_until) sci_message(img);
        return;
    }
    const ShipInst& sh = has_target ? ships_[size_t(tg)] : me;
    const bool self_view = &sh == &obs;
    const int level = self_view ? 0 : sci_level(obs, sh);
    // target picture: model (level < 9) otherwise logo
    fill_rect(img, kModel.x, kModel.y, kModel.w, kModel.h, black);
    if (level < 9 && !sh.model.points.empty()) {
        std::vector<std::string> tint;   // list [0x60342c] (0x5087f0 → 0x53e060)
        for (const auto& r : sh.def.resources) if (listed(sh.def, r)) tint.push_back(r.name);
        draw_ship_outline(img, kModel.x, kModel.y, sh, kModel.w, kModel.h, u.view_rot, u.dist, tint, u.drag.anim.own_pos ? &u.drag.anim.pos : nullptr, &u.drag.tint,
                                                     &black);   // background table black as at the helm (picture evidence)
    } else blit_named(img, "scilogo.gfx", self->gfx_rgba("scilogo", false), 0, 0, kModel.w, kModel.h, kModel.x, kModel.y);

    // data field 0x502e10: font 8, clear (514,219,110×112), lines y 231 + 10·i, 110×10
    fill_rect(img, 514, 219, 110, 112, black);
    int row = 0;
    auto line = [&](const std::string& s, formats::Rgb c, int align = 0) { draw_wrapped(img, 8, 514, 231 + 10 * row++, 110, align, s, c); };
    auto rline = [&](int a, int b) { line(sdb.get(size_t(a)), red, 2); line(sdb.get(size_t(b)), red, 2); };
    // name (0x502ad0): without sensors SDB 69, sensors off SDB 70, identified → ship name, level ≤ 8 → class (ship+0x20), otherwise SDB 71
    const std::string name = self_view || sh.identified ? sh.name : level == 11 ? sdb.get(69) : level == 10 ? sdb.get(70) : level <= 8 ? sh.def.klass : sdb.get(71);
    draw_wrapped(img, 8, 514, 219, 110, 2, name, white);
    char b[64];
    if (level >= 9) rline(109, 110);
    else {
        if (!self_view) {
            double d2 = 0;
            for (size_t k = 0; k < 3; ++k) { const double d = obs.flight.pos[k] - sh.flight.pos[k]; d2 += d * d; }
            const double q = std::max(0.0, d2 - (obs.body_radius + sh.body_radius) * (obs.body_radius + sh.body_radius));
            if (q < 1e10) std::snprintf(b, sizeof b, "%s: %d", sdb.get(73).c_str(), int(std::sqrt(q))); else std::snprintf(b, sizeof b, "%s: %dk", sdb.get(73).c_str(), int(std::sqrt(q) * 0.001));
            line(b, white);
        }
        if (level <= 7) {
            const auto& v = sh.flight.vel;
            std::snprintf(b, sizeof b, "%s: %d/s", sdb.get(74).c_str(), int(std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])));   // |geom+0xb0| (0x57add0)
            line(b, white);
            std::snprintf(b, sizeof b, "%s: %s", sdb.get(75).c_str(), game::science_course(sh.flight.rot).c_str());
            line(b, white);
        } else rline(107, 108);
        if (level <= 6) {
            std::snprintf(b, sizeof b, "%s: %du", sdb.get(76).c_str(), game::science_mass(sh.radius)); line(b, white);
            std::snprintf(b, sizeof b, "%s: %d", sdb.get(77).c_str(), game::science_diameter(sh.radius)); line(b, white);
        } else rline(99, 102);
        if (level > 4) rline(99, 101);
        else if (!u.sel.empty()) {
            // colour of the selected resource (0x503100–0x503184): off red, not online blue, < 0.5 red, < 0.75 yellow (1; 1; 0.355), otherwise green
            // flag 1 = not destroyed (0x511b40 clears, 0x511a70 sets), not the switch: lowered shields of the
            // starbase are blue "Lowered" (picture evidence)
            ResView v = res_view(sh, u.sel);
            v.on = !v.destroyed;
            const formats::Rgb c = !v.on ? red : !v.online ? hud_rgb(0, 0, 31) : v.health < 0.5 ? red : v.health < 0.75 ? yellow : green;
            std::string nm = u.sel; for (const auto& r : sh.def.resources) if (lower_name(r.name) == u.sel) nm = r.name;
            const std::string ln = lower_name(nm);
            if (ln != "impulse") line(self->resource_display_name(nm) + ":", c);   // "%s:" except for impulse (0x503189–0x5031dc)
            if (level <= 1) {
                // lines by handler (game::science_detail, 0x503204–0x5033f3)
                const uint32_t f = (v.on ? 1u : 0u) | (v.online ? 2u : 0u);
                const int pr = sh.power.find(nm);
                const bool repairing = pr >= 0 && sh.power.res[size_t(pr)].repairing;   // Flag 4
                // the handlers (e.g. Shields 0x505170) set no colour: the lines inherit that of the name line (picture evidence "Lowered" blue)
                formats::Rgb dc = c;
                if (ln == "impulse") {
                    // 0x5049b0: own name line "%s:" (0x5c3450); colour as above, but health +0x3c or 1 with demand +0x34 = 0 (0x5049e2–0x504a3a)
                    const double h = pr >= 0 && sh.power.res[size_t(pr)].need == 0 ? 1.0 : v.health;
                    dc = !(f & 1) ? red : !(f & 2) ? hud_rgb(0, 0, 31) : h < 0.5 ? red : h < 0.75 ? yellow : green;
                    line(self->resource_display_name(nm) + ":", dc);
                }
                // value 0x50b900 (mean of the subresources over 0x510930), impulse health, hull mean over DeathCondition (game::science_percent_value)
                const double pv = pr >= 0 ? game::science_percent_value(sh.power, pr, ln) : v.health;
                for (const auto& l : game::science_detail(ln, f, repairing)) {
                    if (l.percent) std::snprintf(b, sizeof b, " %s: %d%%", sdb.get(size_t(l.sdb)).c_str(), int(float(pv) * 100.0f));
                    else std::snprintf(b, sizeof b, " %s", sdb.get(size_t(l.sdb)).c_str());
                    line(b, dc);
                }
            } else rline(99, 100);
        }
    }
    // 0x50a520 (from 0x50a170): clear the list area (116,300) 260×90 before every setup
    fill_rect(img, 116, 300, 260, 90, black);
    // resource list (only level < 5, lines 128×15, font 0x65, names through 0x44f150; 0x50a5b1, pictures normal (0,0), selected (0,15))
    if (level < 5) {
        size_t i = 0;
        for (const auto& rd : sh.def.resources) {
            if (!listed(sh.def, rd) || i >= 14) continue;
            const R r = list_row(i++);
            const bool chosen = lower_name(rd.name) == u.sel;
            blit_part(img, chosen ? "scibtns.gfx#row+" : "scibtns.gfx#row", sb, 0, chosen ? 15 : 0, r.w, r.h, r.x, r.y);
            // label through 0x53e160 as at the helm: offset (0,2,0,2), smoothed onto the button picture
            draw_label(img, 101, r, self->resource_display_name(rd.name), black, 2);
        }
    } else draw_wrapped(img, 8, 116, 305, 260, 2, sdb.get(43), red);
    // message field (514,221,110×100)
    if (u.msg >= 0 && now_ < u.msg_until) sci_message(img);
}

void Engine::sci_mouse(int x, int y, bool down, int button) {
    SciUi& u = sci_ui_;
    if (button == 1) u.held = down;   // the viewer polls the button every frame (sci_tick → viewer_drag)
    if (button == 2) return;
    // control cross of the map: held turns (0x539130), release stops
    if (!down && u.map.pad >= 0) { local_map_pad(u.map, 0, false); return; }
    // control cross of the model (0x53de00): event 1 (release) through table 0x53df5c {0,0,0,0,1,1}: turn rates 0 and step 2 or zoom 0.05
    if (!down && u.pad >= 0) { if (u.pad < 4) { u.rate_x = u.rate_y = 0; u.step = 2; } else u.zoom = 0.05; u.pad = -1; return; }
    const bool was_drag = u.map.drag;
    const bool picked = local_map_mouse(u.map, x, y, down);
    if (down) {
        auto on = [&](const Pad& p, int dx) { return button_hit("guide", x, y, p.r.x + dx, p.r.y, p.r.w, p.r.h, p.sx, p.sy, p.sw, p.sh); };
        for (int i = 0; i < 6; ++i) if (on(kPads[i], 0)) { local_map_pad(u.map, i, true); return; }
        for (int i = 0; i < 6; ++i) {
            if (!on(kPads[i], kShipPadDx)) continue;
            model_pad(u, i);
            return;
        }
        return;
    }
    ShipInst& me = ships_[size_t(player_)];
    // 0x50a3e0: all callers 2000 ms; [0x603430] = now + 2000 − 1000, the second tick 0x508fd0 then draws the data field anew
    auto say = [&](int idx) { u.msg = idx; u.msg_until = now_ + 2000; };
    if (was_drag && !picked) return;   // the press started in the map
    if (y >= 460 && x >= 5 && x < 635) { end_station(); return; }
    if (inside(kNext, x, y) || inside(kPrev, x, y)) {
        station_cycle_target(inside(kNext, x, y) ? 1 : -1);
        u.sel.clear();
        if (me.combat.target < 0) say(44);   // no targets within sensor range
        return;
    }
    if (inside(kScan, x, y)) {
        if (me.combat.target < 0) { say(45); return; }
        say(46);
        scan_target();
        return;
    }
    if (inside(kLaunch, x, y)) {
        bool has_probe = false;
        for (const auto& r : me.def.resources) if (lower_name(r.name) == "probe") has_probe = true;
        if (!has_probe) say(48);
        else if (me.combat.target < 0) say(47);
        else { say(50); launch_probe(); }
        return;
    }
    if (inside(kNextProbe, x, y) || inside(kPrevProbe, x, y)) { sci_probe_cycle(inside(kNextProbe, x, y)); return; }
    if (button_hit("scibtns", x, y, kLib.x, kLib.y, kLib.w, kLib.h, 0, 139, kLib.w, kLib.h)) { end_station(); start_station(Station::Library); return; }
    if (picked) {   // choice in the map (0x53c850): ship → target, own ship → no target (0x508c20)
        if (u.map.system) {     // system view 0x53c300: body hit → [0x607004] (label), otherwise nothing
            const int rec = pick_local_map(u.map, sci_observer(), x, y, system(ships_[size_t(sci_observer())].system));
            if (rec >= 0) u.map.body = rec;
            return;
        }
        const int best = pick_local_map(u.map, sci_observer(), x, y);   // 0x508c29: pixel test from the observer
        if (best == player_) set_target(me, -1); else if (best >= 0) set_target(me, best);
        if (best >= 0) u.sel.clear();
        return;
    }
    // SHORT/LONG: mask 0x6033e8 bit 0x10 → size 10000, bit 0x8 → 50000 (0x53c7ec); SYST.: bit 4, bits 0x808/0x810 off
    if (inside(kRange[0], x, y)) { u.map.system = true; sci_system_size(); return; }
    if (inside(kRange[1], x, y)) { u.map.system = false; local_map_set_size(u.map, 10000); return; }
    if (inside(kRange[2], x, y)) { u.map.system = false; local_map_set_size(u.map, 50000); return; }
    const int tg = me.combat.target;
    size_t i = 0;
    const ShipInst& sh = tg >= 0 ? ships_[size_t(tg)] : me;   // without a target: own ship (0x5087f0)
    for (const auto& rd : sh.def.resources) {
        if (!listed(sh.def, rd) || i >= 14) continue;
        if (inside(list_row(i), x, y)) { u.sel = lower_name(rd.name); u.drag.anim.sel = int(i); return; }
        ++i;
    }
}

}  // namespace sfa::engine
