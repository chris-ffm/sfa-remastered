// Communication station (original: doComm 0x53d980 → interface 0x403120, module Comm.c 0x403120–0x405700).
// On the left the hail list with preview and HAIL, on the right the mission objectives window with scroll bar. The conversation itself is run by the script
// (setusehandler(ship, "comm", procedure)); the station only calls its handler with the chosen target.
#include "engine/handle.hpp"
#include "engine/engine.hpp"
#include "engine/textlayout.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::engine {

namespace {
using R = MenuRect;
constexpr R kList{111, 249, 138, 132};     // 0x404174, lines 12 px
constexpr R kPreview{107, 70, 147, 161};   // 0x403bb0
constexpr R kHail{144, 392, 109, 27};      // button Hail (0x4035e4), HAILBTN.PCX: line 0 without, line 28 with a selection
constexpr R kGoals{271, 248, 246, 137};    // mission objectives window (field structure 0x5d8af0)
constexpr int kBarX = 523, kBarY = 257, kBarW = 9, kBarH = 118;   // scroll bar: track ([7],[8],[9],[10])
constexpr int kExitY = 460;                // exit strip (5,460)–(635,480)
bool inside(const R& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
}  // namespace

// hail list: valid handles (addhail appends at the back and leaves what exists alone, 0x529280)
std::vector<int> Engine::comm_list() const {
    std::vector<int> out;
    if (player_ < 0 || size_t(player_) >= ships_.size()) return out;
    for (int h : ships_[size_t(player_)].hails) if (h >= 0 && size_t(h) < ships_.size() && !ships_[size_t(h)].deleted) out.push_back(h);
    return out;
}

// line text (0x404140): external camera = "Starbase" (SDB 0x3d), ships with a name (identified, 0x1cc bit 0x100000) otherwise ship+0x20 =
// Class from the .SHP (setter 0x51b010: strncpy 31 characters, key "Class" 0x5ce590 in 0x5170e8), objects with their name
std::string Engine::comm_label(int h) const {
    const ShipInst& s = ships_[size_t(h)];
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    if (lower_name(s.name) == "external camera") return sdb.get(0x3d);
    if (!s.camera && s.def.id.empty()) return s.name;   // kind 2 (addhail 0x41a200: not a ship → object 0x431480): name, also with a model
    if (s.identified) return s.name;
    return s.def.klass;
}

// mission objectives window (0x405240): from raw index [6] the visible entries; if one no longer fits (lines · line height + y > 137,
// 0x40534d), drawing ends and the bar goes on, likewise for [6] ≠ 0 if count − [6] = number of those drawn (0x405393).
// In the original [6] counts raw indices (also invisible entries), comm_ui_.scroll visible ones; converted here.
// thumb (0x4055a0): only with count > drawn; [6] = 0 at the top, count − [6] = drawn at the bottom (track top + 118 − 9), otherwise
// top + (118 − 9) · [6] / steps, steps = first start n from which everything fits (0x405080 from n = 0 upwards, 0x40568b).
Engine::CommGoals Engine::comm_goals() const {
    CommGoals g;
    if (player_ < 0 || size_t(player_) >= ships_.size()) return g;
    const auto& obj = ships_[size_t(player_)].objectives;
    const int lh = font_height(8);
    auto entry_h = [&](const ShipInst::Objective& o) {
        return int(wrap_text(o.text, kGoals.w, [&](const std::string& t) { return text_width(8, t); }).size()) * lh;
    };
    auto overflow = [&](size_t n) {   // 0x405080
        int y = 0;
        for (size_t i = n; i < obj.size(); ++i) {
            if (!obj[i].visible) continue;
            const int h = entry_h(obj[i]);
            if (h + y > kGoals.h) return true;
            y += h + 5;
        }
        return false;
    };
    for (size_t i = 0, vis = 0; i < obj.size() && int(vis) < comm_ui_.scroll; ++i)
        if (obj[i].visible && int(++vis) == comm_ui_.scroll) g.start = i + 1;
    bool over = false;
    for (size_t i = g.start, y = 0; i < obj.size(); ++i) {
        if (!obj[i].visible) continue;
        const int h = entry_h(obj[i]);
        if (h + int(y) > kGoals.h) { over = true; break; }
        y += size_t(h + 5);
        ++g.drawn;
    }
    g.bar = over || (g.start != 0 && obj.size() - g.start == size_t(g.drawn));
    if (g.bar && obj.size() > size_t(g.drawn)) {
        if (g.start == 0) g.thumb_y = kBarY;
        else if (obj.size() - g.start == size_t(g.drawn)) g.thumb_y = kBarY + kBarH - 9;
        else {
            int steps = 0;
            while (overflow(size_t(steps))) ++steps;
            g.thumb_y = steps ? kBarY + (kBarH - 9) * int(g.start) / steps : kBarY;
        }
    }
    return g;
}

void Engine::comm_draw(formats::Rgba& img) const {
    const CommUi& u = comm_ui_;
    if (const formats::Rgba* bg = const_cast<Engine*>(this)->gfx_rgba("commstat", false)) blit_rgba(img, bg, 0, 0, 640, 480, 0, 0);
    else fill_rect(img, 0, 0, 640, 480, {0, 0, 0});
    note_image(img, "commstat.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative rendering: frame above the console
    if (!font_loaded_) return;
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    const formats::Rgb label = hud_rgb(5, 22, 29), grey = hud_rgb(15, 15, 15), green = hud_rgb(0, 23, 0), red = hud_rgb(31, 0, 0),
                     black = hud_rgb(0, 0, 0);   // fills 0x5466d0 through table 0 (picture evidence: (0,4,0))
    draw_wrapped(img, 104, 148, 31, 380, 2, sdb.get(0x38), label);     // COMMUNICATION
    draw_wrapped(img, 104, 266, 396, 268, 2, sdb.get(0x39), label);    // TARGETS
    draw_wrapped(img, 104, 273, 207, 252, 2, sdb.get(0x43), label);    // CHAT RECIPIENTS (net game; label as in the original)
    draw_wrapped(img, 102, 120, 432, 250, 0, sdb.get(0x44), label);    // SUBSPACE SIGNAL
    fill_rect(img, 265, 64, 274, 172, black);
    blit_widget(img, "commstat.flc", 274, 170, 265, 64);
    blit_widget(img, "comicon1.flc", 29, 28, 109, 27);
    blit_widget(img, "comicon2.flc", 29, 28, 109, 392);

    // list (0x404140): messages with a missing/disturbed/switched-off Comm resource
    fill_rect(img, kList.x, kList.y, kList.w, kList.h, black);
    const ShipInst& me = ships_[size_t(player_)];
    const ResView cv = res_view(me, "comm");
    bool has_comm = false;
    for (const auto& r : me.def.resources) if (lower_name(r.name) == "comm") has_comm = true;
    const std::vector<int> list = comm_list();
    if (!has_comm) draw_text(img, 8, kList.x, kList.y, sdb.get(0x40), grey);
    else if (cv.destroyed) draw_text(img, 8, kList.x, kList.y, sdb.get(0x41), grey);   // res+0x40 bit 1 missing
    else if (!cv.online) draw_text(img, 8, kList.x, kList.y, sdb.get(0x42), grey);   // bit 2 missing
    else
        for (size_t i = 0; i < list.size() && i < 12; ++i)   // kind 1 ship, kind 2 object; every other kind SDB 0x3e (not created in the port)
            draw_text(img, 8, kList.x, kList.y + 12 * int(i), comm_label(list[i]), int(i) == u.sel ? red : green);

    // preview (0x403b20): ship = 3D view, external camera/object = placeholder
    fill_rect(img, kPreview.x, kPreview.y, kPreview.w, kPreview.h, black);
    if (u.sel >= 0 && size_t(u.sel) < list.size()) {
        const ShipInst& t = ships_[size_t(list[size_t(u.sel)])];
        if (lower_name(t.name) == "external camera") {
            blit_named(img, "commlogo.gfx", const_cast<Engine*>(this)->gfx_fit("commlogo", 0, 0, false), 0, 0, kPreview.w, kPreview.h, kPreview.x, kPreview.y);
            draw_wrapped(img, 8, 107, 201, 147, 2, sdb.get(0x3f), grey);
        } else if (!t.camera && t.def.id.empty()) {   // kind 2 (object): picture after 0x403e80 instead of the 3D view
            const data::Body* body = const_cast<Engine*>(this)->object_body(t);
            char fn[16] = "commlogo";   // sun (kind 4)
            if (!body) std::snprintf(fn, sizeof fn, "asteroid");   // loadobject = kind 2; the file is missing on the CD, 0x544ba0 returns 0: the field stays black
            else if (body->kind != data::BodyKind::Sun) std::snprintf(fn, sizeof fn, "complt%02d", (body->texture() & 0xff) - 7);   // planet, moon
            if (body && body->kind != data::BodyKind::Sun && note_planet_preview(img, body_key(t.system, *body), (body->texture() & 0xff) - 7, 0, kPreview.x, kPreview.y, kPreview.w, kPreview.h)) {}
            else if (const formats::Rgba* pic = gfx_fit(fn, 0, 0, false)) blit_named(img, std::string(fn) + ".gfx", pic, 0, 0, kPreview.w, kPreview.h, kPreview.x, kPreview.y);
        } else if (!t.model.points.empty()) {
            if (!note_ship_preview(img, t, u.view_rot, kPreview.x, kPreview.y, kPreview.w, kPreview.h)) {
                const formats::Rgba pv = render_ship_preview(t, kPreview.w, kPreview.h, u.view_rot, 1.75, nullptr, nullptr, nullptr, &black);
                blit_rgba(img, &pv, 0, 0, kPreview.w, kPreview.h, kPreview.x, kPreview.y);
            }
        } else {
            blit_named(img, "commlogo.gfx", const_cast<Engine*>(this)->gfx_fit("commlogo", 0, 0, false), 0, 0, kPreview.w, kPreview.h, kPreview.x, kPreview.y);
        }
    } else if (u.sel < 0) {
        // On setup the logo is raw in the field (original: black (0,0,0) instead of (0,4,0)); the loading place in the setup is
        // not read (open). After "deselect" (0x403b96) it is drawn converted like the other pictures.
        auto* self = const_cast<Engine*>(this);
        blit_named(img, "commlogo.gfx", u.logo_raw ? self->gfx_rgba("commlogo", false) : self->gfx_fit("commlogo", 0, 0, false), 0, 0, kPreview.w, kPreview.h, kPreview.x, kPreview.y);
    }

    // HAIL (0x403fa0): picture line 0 without, 28 with a selection; text SDB 0x3a black
    const formats::Rgba* hb = const_cast<Engine*>(this)->gfx_fit("hailbtn", 0, 0, false);   // converted like all button pictures (0x53dfd0)
    blit_part(img, u.sel >= 0 ? "hailbtn.gfx#hail+" : "hailbtn.gfx#hail", hb, 0, u.sel >= 0 ? 28 : 0, kHail.w, kHail.h, kHail.x, kHail.y, u.sel >= 0 ? 0 : 1);
    const size_t first = text_[0].runs.size();
    draw_button_text(img, 104, kHail.x + 1, kHail.y, kHail.w - 1, kHail.h, sdb.get(0x3a), black, true, 3); center_text(first, kHail);   // 0x546210("Hail", text, 1, 3, 1, 3)

    // mission objectives (0x405240): visible entries from [6], colour by state: 1 [0x631e09] = table 0 + RGB555 (25, 25, 25), 2 [0x62b9f0]
    // (0, 25, 0), 3 [0x631ad0] (25, 0, 0); every other state keeps the colour of the previous entry (ebx, 0x4052ee). For the first
    // entry that would be an unset stack value ([esp+0x10]); grey here (open, scripts only set 1–3).
    fill_rect(img, kGoals.x, kGoals.y, kGoals.w, kGoals.h, black);
    // The entry that no longer fits is still drawn (0x5446d0 before the check 0x40534d), with all lines: 0x544560 does not crop.
    const CommGoals g = comm_goals();
    int y = kGoals.y, shown = 0;
    formats::Rgb c = hud_rgb(25, 25, 25);
    for (size_t i = g.start; i < me.objectives.size() && shown <= g.drawn; ++i) {
        const auto& o = me.objectives[i];
        if (!o.visible) continue;
        if (o.state == 1) c = hud_rgb(25, 25, 25); else if (o.state == 2) c = hud_rgb(0, 25, 0); else if (o.state == 3) c = hud_rgb(25, 0, 0);
        // 0x405240 draws through 0x5446d0 without flag 0x2000000: 0x544560 copies every line opaque (0x54e150), so with index 0 in
        // text width × font height behind the text (picture evidence: lines 248–257, x 271–386)
        y = draw_wrapped(img, 8, kGoals.x, y, kGoals.w, 0, o.text, c, false, true) + 5;
        ++shown;
    }
    // scroll bar: arrows as buttons from commbtns.gfx (0x4054d0: top normal (1,1) / pressed (1,12), bottom (12,1) / (12,12), each 9×9,
    // at y = track − 12 and track + 118 + 3); track black (0x5466d0), thumb cell (0,22) 9×9 (0x4055a0)
    if (g.bar) {
        const formats::Rgba* cb = const_cast<Engine*>(this)->gfx_fit("commbtns", 0, 0, false);
        blit_part(img, u.bar_hold == 2 ? "commbtns.gfx#up+" : "commbtns.gfx#up", cb, 1, u.bar_hold == 2 ? 12 : 1, 9, 9, kBarX, kBarY - 12);
        blit_part(img, u.bar_hold == 3 ? "commbtns.gfx#down+" : "commbtns.gfx#down", cb, 12, u.bar_hold == 3 ? 12 : 1, 9, 9, kBarX, kBarY + kBarH + 3);
        if (g.thumb_y >= 0) {
            fill_rect(img, kBarX, kBarY, kBarW, kBarH, black);
            blit_part(img, "commbtns.gfx#thumb", cb, 0, 22, 9, 9, kBarX, g.thumb_y);
        }
    }
}


void Engine::comm_call() {
    CommUi& u = comm_ui_;
    const std::vector<int> list = comm_list();
    if (u.sel < 0 || size_t(u.sel) >= list.size()) return;
    ShipInst& me = ships_[size_t(player_)];
    if (const int st = res_gate_state(me, "comm")) { res_gate_reject(me, "comm", st); return; }   // gate 0x51c270 (state 0x51c470)
    const int tg = list[size_t(u.sel)];
    auto it = use_handlers_.find(std::to_string(player_) + ":comm");
    if (it == use_handlers_.end() || !it->second.s || it->second.proc < 0) { log_line("hail: no comm handler registered"); return; }
    log_line("hailing: " + ships_[size_t(tg)].name);
    // 0x51c429 → 0x42e9f0: result cell = argument cell, if the call fails it stays (integer, target)
    const script::Cell arg = script::Cell::integer(to_handle(tg));
    std::string msg;
    const script::Cell r = it->second.s->call_handler(uint32_t(it->second.proc), {arg}, msg).value_or(arg);
    if (!msg.empty()) log_line(msg);
    if ((r.t & 0xF7FF) == script::T_INT && r.v == 0) u.sel = -1;   // rejected: selection cleared (0x51c590)
}

void Engine::comm_tick() {
    CommUi& u = comm_ui_;
    const std::vector<int> list = comm_list();
    if (list != u.list) { u.list = list; u.sel = -1; }             // every change of the list cancels the selection (0x403990)
    if (u.bar_hold && now_ >= u.bar_next_ms) { u.bar_next_ms = now_ + 33; comm_mouse(mx_, my_, true, 1); }
    if (u.sel >= 0 && now_ - u.view_tick > 0x20) { viewer_turn(u.view_rot, 24, 6); u.view_tick = now_; }   // tick 0x467120: more than 32 ms → 0x466eb0(24, 6)
}

// wheel over the target window or its bar: one entry per notch; down only while the bar is on and the thumb is not at the bottom
void Engine::comm_wheel(int notches) {
    if (player_ < 0 || size_t(player_) >= ships_.size()) return;
    if (!(inside(kGoals, mx_, my_) || (mx_ >= kBarX && mx_ < kBarX + kBarW && my_ >= kBarY - 12 && my_ < kBarY + kBarH + 12))) return;
    CommUi& u = comm_ui_;
    for (; notches > 0 && u.scroll > 0; --notches) --u.scroll;
    for (; notches < 0; ++notches) {
        const CommGoals g = comm_goals();
        if (!g.bar || g.thumb_y == kBarY + kBarH - 9) break;
        ++u.scroll;
    }
}

void Engine::comm_mouse(int x, int y, bool down, int button) {
    CommUi& u = comm_ui_;
    if (button == 2) return;   // no leaving with the right button (original)
    const ShipInst& me = ships_[size_t(player_)];
    int visible = 0;
    for (const auto& o : me.objectives) if (o.visible) ++visible;
    if (!down) {
        const bool was_hail = u.hail_press;
        u.hail_press = false; u.bar_hold = 0;
        if (was_hail && inside(kHail, x, y) && u.sel >= 0) comm_call();
        else if (y >= kExitY && x >= 5 && x < 635) end_station();
        return;
    }
    // list (0x403a70): 111 < x < 249, 249 < y < 381, line = (y − 249) / 12; lines 0–10 only
    if (x > kList.x && x < kList.x + kList.w && y > kList.y && y < kList.y + kList.h && !u.bar_hold) {
        const int row = (y - kList.y) / 12;
        const std::vector<int> list = comm_list();
        const ResView cv = res_view(ships_[size_t(player_)], "comm");
        bool has_comm = false;
        for (const auto& r : me.def.resources) if (lower_name(r.name) == "comm") has_comm = true;
        if (row <= 10 && has_comm && !cv.destroyed && cv.online) {   // 0x403b20: Comm present, bits 1 and 2
            if (size_t(row) >= list.size()) { if (u.sel >= 0) u.logo_raw = false; u.sel = -1; }
            else if (row != u.sel) { u.sel = row; u.logo_raw = false; u.view_rot = kViewerRot; u.view_tick = now_; }   // 0x466db0 → 0x466970 resets the position, 0x466fa0(24, 6) (0x403da8)
        }
        return;
    }
    if (inside(kHail, x, y) && u.sel >= 0) { u.hail_press = true; return; }
    // scroll bar: arrows top/bottom, track above/below the thumb
    if (x >= kBarX && x < kBarX + kBarW) {
        int act = 0;
        if (y >= kBarY - 12 && y < kBarY - 3) act = 2;
        else if (y >= kBarY + kBarH + 3 && y < kBarY + kBarH + 12) act = 3;
        else if (y >= kBarY && y < kBarY + kBarH) {
            const int ty = std::max(kBarY, comm_goals().thumb_y);
            act = y < ty ? 4 : y >= ty + 9 ? 5 : 6;
        }
        if (act) {
            if (!u.bar_hold) u.bar_next_ms = now_ + 500;
            u.bar_hold = act;
            const int page = 6;
            if (act == 2) u.scroll = std::max(0, u.scroll - 1);
            else if (act == 3) u.scroll = std::min(std::max(0, visible - 1), u.scroll + 1);
            else if (act == 4) u.scroll = std::max(0, u.scroll - page);
            else if (act == 5) u.scroll = std::min(std::max(0, visible - 1), u.scroll + page);
            else if (act == 6) u.scroll = std::clamp((y - kBarY) * std::max(1, visible - 1) / (kBarH - 9), 0, std::max(0, visible - 1));
        }
    }
}

}  // namespace sfa::engine
