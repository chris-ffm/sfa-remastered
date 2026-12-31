// Engineering station (original: doEng 0x53db80 → power view 0x40c410 / damage control 0x40e600, module engineer.c).
// Power view: system list, alert level, system on/off. Damage control: damage per system, repair time sliders with locks and reset.
// Power view: bars 0x50aec0, numbers 0x40d940, controller system allocation 0x50bda0 (shared with helm, power_slider_frame).
// 3D viewer: turning, selecting parts and camera flight as 0x467120 (viewer_drag/viewer_pick, station.cpp).
#include "engine/engine.hpp"
#include "game/ship_systems.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::engine {

namespace {
using R = MenuRect;
bool inside(const R& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
constexpr R kEngage{274, 226, 39, 57}, kEmerg{274, 304, 40, 61}, kGoDamage{574, 320, 52, 45}, kGoEnergy{574, 319, 53, 47};
constexpr R kTrans{12, 285, 40, 47};   // ActTrans (id 0x54), flag 0 (0x40cf1b)
constexpr R kGreen{573, 268, 54, 12}, kYellow{573, 280, 54, 12}, kRed{573, 292, 54, 12}, kReset{500, 312, 63, 35};
constexpr int kExitY = 460;
// power view (0x40cf6c–0x40d120): bars and controllers at x 353, width [0x5d90a0] = 232, height [0x5d909c] = 16; grip chiq 16×16
constexpr int kGaugeX = 353, kGaugeW = 232, kGaugeH = 16, kAllocY = 184;
constexpr int kTrackX = 451, kTrackW = 159, kHandleW = 15, kRowY = 116, kRowH = 16, kLockX = 612;
constexpr R energy_row(size_t i) { return {i % 2 ? 441 : 324, 246 + 14 * int(i / 2), 113, 14}; }
constexpr R dc_row(size_t i) { return {294, kRowY + kRowH * int(i), 113, 14}; }
}  // namespace

// line filter: power = top resources with demand (0x40c350), never "Hull"; damage (0x40e590) = name "shields" (0x5ba924, stricmp 0x598a60)
// or hit zone list res+0x24 not empty (0x40e5b0) or a subresource meets that (recursively through +0x4c/+0x54, 0x40e5c0)
std::vector<Engine::EngRow> Engine::eng_rows(const ShipInst& sh, bool dc, bool children) const {
    auto has = [&](const data::Resource& rd, auto&& pred, auto&& self) -> bool {
        if (pred(rd)) return true;
        for (const auto& c : sh.def.resources) if (!c.parent.empty() && lower_name(c.parent) == lower_name(rd.name) && self(c, pred, self)) return true;
        return false;
    };
    // "Hide:" sets res+0x40 |= 0x20 (0x518775)
    auto hidden = [&](const data::Resource& r) {
        for (const auto& h : sh.def.hide) if (lower_name(h) == lower_name(r.name)) return true;
        return false;
    };
    std::vector<EngRow> out;
    for (const auto& rd : sh.def.resources) {
        if ((!children && !rd.parent.empty()) || hidden(rd)) continue;   // list 0x53e060: top resources (+0x50 = 0) without flag 0x20 (0x53e0a4–0x53e0b4); children: ship+0x328 (menu 41)
        const std::string k = lower_name(rd.name);
        if (!dc) {
            if (!children && k == "hull") continue;   // the station only (0x40c5cd); menu 42 filters with 0x40c350 alone
            if (has(rd, [&](const data::Resource& r) { return !hidden(r) && r.power != 0; }, has)) out.push_back({k, rd.name});   // 0x40c358: hidden → no
        } else if (has(rd, [&](const data::Resource& r) {
                       if (lower_name(r.name) == "shields") return true;
                       const int i = sh.power.find(r.name);
                       return i >= 0 && size_t(i) < sh.res_areas.size() && !sh.res_areas[size_t(i)].empty();
                   }, has)) out.push_back({k, rd.name});
    }
    return out;
}

std::vector<game::DcSlot> Engine::eng_slots(const ShipInst& sh, const std::vector<EngRow>& rows) const {
    std::vector<game::DcSlot> v;
    for (const auto& r : rows) {
        game::DcSlot s;
        double base = game::kRepairMinMs;
        for (const auto& rd : sh.def.resources) if (lower_name(rd.name) == r.key) base = std::max(game::kRepairMinMs, double(rd.repair_ms));
        s.base = base;
        s.time = res_repair_ms(sh, r.key);   // +0x7c unclamped (0x40db80, 0x40df9c); 0x40df10 can set subresources above 3·base
        const auto l = eng_ui_.locked.find(r.key);
        s.locked = l != eng_ui_.locked.end() && l->second;
        s.destroyed = res_view(sh, r.key).destroyed;
        v.push_back(s);
    }
    return v;
}

void Engine::eng_set_slider(size_t row, double position) {
    const auto rows = eng_rows(ships_[size_t(player_)], true);
    if (row < rows.size()) dc_set(rows[row].key, position);
}

// 0x40df10 for a resource of the DC list or a subresource outside it (menu 41). Subresources of a moved entry
// without flag 0x20 take over its time (0x40e0d9), before the target itself (0x40dfce).
void Engine::dc_set(const std::string& key, double position) {
    ShipInst& me = ships_[size_t(player_)];
    const auto rows = eng_rows(me, true);
    auto v = eng_slots(me, rows);
    size_t i = 0;
    while (i < rows.size() && rows[i].key != key) ++i;
    std::vector<game::DcSlot> ext;
    if (i == rows.size()) ext = eng_slots(me, {{key, key}});
    if (!game::dc_set_position(v, i, position, ext.empty() ? nullptr : &ext[0])) return;
    for (size_t k = 0; k < rows.size(); ++k) {
        if (v[k].child_time < 0) continue;
        for (const auto& rd : me.def.resources) {
            if (rd.parent.empty() || lower_name(rd.parent) != rows[k].key) continue;
            bool hidden = false;   // flag 0x20 from "Hide:" (0x518775)
            for (const auto& h : me.def.hide) hidden = hidden || lower_name(h) == lower_name(rd.name);
            if (!hidden) me.res[lower_name(rd.name)].repair_ms = v[k].child_time;
        }
    }
    if (!ext.empty()) me.res[key].repair_ms = ext[0].time;
    for (size_t k = 0; k < rows.size(); ++k) me.res[rows[k].key].repair_ms = v[k].time;
}

// switch a system on/off (button EngageSystem → 0x511a60 = 0x510fc0 / 0x510e60): systems locked at this alert level stay off
void Engine::eng_toggle(const std::string& key) {
    ShipInst& me = ships_[size_t(player_)];
    const ResView v = res_view(me, key);
    const int pr = me.power.find(key);   // power grid: the same path as the alert change (messages there)
    if (pr < 0 && v.destroyed) { res_event(me, key, 5); return; }
    // position of the latching button = flag 2 (0x40d840). Switching on does not ask for "destroyed" (0x40fed3): 0x511a60 restores through 0x511a70
    if (pr >= 0 ? v.online : v.on) {
        me.res[key].enabled = false;
        if (pr >= 0) {
            power_disengage(me, pr);
            me.power.res[size_t(pr)].held = false;
            for (int ch : me.power.res[size_t(pr)].children) me.power.res[size_t(ch)].held = false;
        } else res_event(me, key, 7);
        return;
    }
    if (pr >= 0) {
        if (me.alert_set && game::alert_lock(me.power, pr, game::alert_flag(static_cast<game::Alert>(me.alert)))) { power_engage(me, pr); return; }   // locked: message 14–16
        me.res[key].enabled = true;
        power_engage(me, pr);
        return;
    }
    game::AlertLists l;
    for (const auto& x : me.def.red_alert) l.red = l.red || lower_name(x) == key;
    for (const auto& x : me.def.yellow_alert) l.yellow = l.yellow || lower_name(x) == key;
    const bool listed = l.red || l.yellow;
    if (me.alert_set && listed && !game::alert_allows(l, static_cast<game::Alert>(me.alert))) { res_event(me, key, 14 + me.alert); return; }
    me.res[key].enabled = true;
    res_event(me, key, 8);
}

// view change (0x53db80 loop): each view restores the palette on leaving (power 0x40d6d7, damage 0x40f3b7) and the new one
// computes its colour system from its own background (power 0x40c524 from engalloc, damage 0x40e705 from engdamag), mask 0 and 0xfc–0xff
void Engine::eng_set_view(bool dc) {
    eng_ui_.dc = dc;
    eng_ui_.sel.clear();
    eng_ui_.lit = -1;                             // line buttons created anew (0x40ca34)
    eng_ui_.gauge[0] = eng_ui_.gauge[1] = 0;      // the setup of the power view creates bars and controllers anew
    eng_ui_.sl = PowerSlider{};
    eng_ui_.trans_anim.clear();                   // dismantle 0x40d66d / 0x40f352: running transporter anim gone, 0x5ba6e0 = 0
    eng_ui_.sl.vertical = false;
    // viewer anew (0x40c9e0/0x40e9a1 → 0x466db0 → 0x466970): position, rates 0x6026e4/0x602744 = 0, drag flag 0, state 3
    eng_ui_.view_rot = kViewerRot; eng_ui_.rate_x = eng_ui_.rate_y = 0; eng_ui_.drag_view = ViewerDrag{}; eng_ui_.dist = 1.75; eng_ui_.view_tick = now_;
    if (!dc) eng_ui_.emergency = game::emergency_active(ships_[size_t(player_)].power);   // 0x40ce99: [0x5d9034] = 0x410510(ship)
    station_palette_pop();
    station_palette_push(dc ? "engdamag" : "engalloc", {0, 0xfc, 0xfd, 0xfe, 0xff});
}

void Engine::eng_draw(formats::Rgba& img) const {
    const EngUi& u = eng_ui_;
    auto* self = const_cast<Engine*>(this);
    const ShipInst& me = ships_[size_t(player_)];
    const formats::Rgba* bg = self->gfx_rgba(u.dc ? "engdamag" : "engalloc", false);
    if (bg) blit_rgba(img, bg, 0, 0, 640, 480, 0, 0); else fill_rect(img, 0, 0, 640, 480, {0, 0, 0});
    note_image(img, u.dc ? "engdamag.gfx" : "engalloc.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative rendering: frame above the console
    if (!font_loaded_) return;
    auto& sdb = self->strings("sfa_");
    const formats::Rgb black{0, 0, 0};
    const auto rows = eng_rows(me, u.dc);
    // part of the display: only reported to the alternative rendering (part = fill level 0 to 1), otherwise w × h from (sx, sy) from src
    auto piece = [&](const char* n, const R& r, double part, const formats::Rgba* src, int sx, int sy, int w = -1) {
        if (!note_image(img, n, nullptr, r.x, r.y, r.w, r.h, {r.x, r.y, r.w, r.h}, {}, part)) blit_rgba(img, src, sx, sy, w < 0 ? r.w : w, r.h, r.x, r.y);
    };
    auto widget = [&](const char* n, const R& r) {   // film without cutting out the console
        if (!note_image(img, n, nullptr, r.x, r.y, r.w, r.h, {r.x, r.y, r.w, r.h})) blit_widget(img, n, r.w, r.h, r.x, r.y);
    };
    // button picture (0x545c20): loaded through 0x406960 and brought to the button size (0x5476c0); flag 0x20 = index 0 transparent
    auto button = [&](const char* n, const R& r, bool transparent, bool usable = true) {   // phase 1 = currently without effect
        piece((std::string(n) + ".gfx").c_str(), r, usable ? 0 : 1, self->gfx_fit(n, r.w, r.h, transparent), 0, 0);
    };
    std::vector<std::string> tint;   // line list of the viewer call (0x40c9e0/0x40e9a1)
    for (const auto& r : rows) tint.push_back(r.label);
    draw_ship_outline(img, u.dc ? 62 : 63, u.dc ? 145 : 144, me, u.dc ? 199 : 198, u.dc ? 180 : 179, u.view_rot, u.dist, tint,
                      u.drag_view.anim.own_pos ? &u.drag_view.anim.pos : nullptr, &u.drag_view.tint);
    // text as 0x544840: left aligned at (x, y), the font shrinks down to 100 while the text is wider than w. Drawn directly onto the
    // window surface (0x5448f3 → 0x554c50, no intermediate buffer), hence the edge levels mix with the background (original picture engineering)
    auto label = [&](int font, int x, int y, int w, const std::string& t, formats::Rgb c) {
        while (font > 100 && text_width(font, t) > w) --font;
        draw_text(img, font, x, y, t, c, true);
    };
    // text as 0x40d6f0: horizontally centred, x + (w − text width) / 2 (CDQ/SAR), then 0x554c50 at y
    auto centred = [&](int font, int x, int y, int w, const std::string& t, formats::Rgb c) {
        const int d = w - text_width(font, t);
        draw_text(img, font, x + (d - (d < 0 ? -1 : 0)) / 2, y, t, c, true);
    };
    label(101, 24, 119, 138, sdb.get(9), pal_color(0));                         // TRANSPORTER: font 0x65, colour 0x6000000 (0x40e7ce–0x40e849)
    button(u.pressed == 0x54 ? "trandnea" : "tranupea", kTrans, false);   // flag 0 (0x40cf1b, 0x40ebca): opaque
    blit_widget(img, u.dc ? "tr_dam01.flc" : "tr_eng01.flc", 31, 148, 16, 133);
    if (!u.trans_anim.empty())   // 0x50b2f0: buffer (17,133), anim at (0,0) inside it; draw order relative to the idle anim derived (anim last)
        if (const auto* f = anim_frame(u.trans_anim, now_ - u.trans_t0)) {
            const auto& a = anim_cache_.at(u.trans_anim);
            blit_named(img, u.trans_anim, f, 0, 0, 31, 148, 17, 133, std::min(1.0, double(now_ - u.trans_t0) / (double(a.first) * double(a.second.size()))));
        }
    blit_widget(img, u.dc ? "dc_icon.flc" : "ea_icon.flc", 40, 26, 16, u.dc ? 338 : 339);

    if (!u.dc) {
        // labels 0x40c606–0x40c949: font 0x65 colour 0x6000000, from 0x40c785 font 0x66, from 0x40c807 0x64 with colour 0x600008a
        label(101, 320, 356, 165, sdb.get(12), pal_color(0));                  // EMERGENCY POWER (0x40c6ec)
        label(101, 324, 225, 165, sdb.get(24), pal_color(0));                  // SYSTEM ONLINE (0x40c751)
        centred(101, 485, 356, 85, sdb.get(8), pal_color(0));                  // DAMAGE (0x40c77b)
        label(102, 64, 346, 190, sdb.get(10), pal_color(0x8a));                // POWER ALLOCATION (0x40c7f8)
        label(100, 352, 138, 160, sdb.get(17), pal_color(0x8a));               // TOTAL POWER (0x40c86e)
        label(100, 352, 170, 160, sdb.get(18), pal_color(0x8a));               // (0x40c8e1)
        label(100, 352, 202, 160, sdb.get(19), pal_color(0x8a));               // (0x40c949)
        const formats::Rgba* btn = self->gfx_fit("buttons", 0, 0, true);   // 0x53e000 → 0x406960; lines with flag 0x25 (index 0 transparent)
        for (size_t i = 0; i < rows.size() && i < 24; ++i) {
            const R r = energy_row(i);
            const bool sel = int(i) == u.lit;   // button state, not the selection 0x5d902c (which only follows in state 7)
            // line list 0x53e3a0: normal = buttons (0,18), selected = (0,0) (0x545e7a–0x545f0c); text = display name (0x44f150), font 0x65 (0x40ca29)
            piece(sel ? "buttons.gfx@on" : "buttons.gfx", r, 0, btn, 0, sel ? 0 : 18);
            // always black (0x53e1d3–0x53e1d6); 0x546210(name, text, 0, 2, 0, 2) at 0x53e318–0x53e32b: second offset 2, onto the button picture
            draw_label(img, 101, r, self->resource_display_name(rows[i].label), black, 2);
        }
        // bars (0x50b5d0): columns 0..filling of grnslide at (353, y); numbers 0x40d940 from the values 0x40d840
        const formats::Rgba* grn = self->gfx_fit("grnslide", kGaugeW, kGaugeH, false);   // 0x50b130: picture (250×16) to the bar size 232×16 (0x5476c0)
        piece("grnslide.gfx", {kGaugeX, 120, kGaugeW, kGaugeH}, double(u.gauge[0]) / kGaugeW, grn, 0, 0, u.gauge[0]);
        piece("grnslide.gfx", {kGaugeX, 152, kGaugeW, kGaugeH}, double(u.gauge[1]) / kGaugeW, grn, 0, 0, u.gauge[1]);
        // 0x40d940: black field 40×10 at (313, y), then ftol(v·100) at most 999 as "%03d%%", 0x544840 width 40, font 0x64, colour 0x600008a; only for v ≥ 0
        auto number = [&](int y, double v) {
            fill_rect(img, 313, y, 40, 10, black);
            if (v < 0) return;
            char b[16]; std::snprintf(b, sizeof b, "%03d%%", std::min(999, int(v * 100)));
            label(100, 313, y, 40, b, pal_color(0x8a));
        };
        const int sr = u.sel.empty() ? -1 : me.power.find(u.sel);
        number(120, !me.power.gens.empty() && me.power.gens[0].max > 0 ? double(me.power.gens[0].used) / me.power.gens[0].max : 0.0);
        if (sr >= 0) {
            const auto& res = me.power.res[size_t(sr)];
            number(152, res.destroyed ? 0.0 : res.health);
        } else number(152, -1.0);
        if (sr < 0) number(184, -1.0);
        else {
            const auto& res = me.power.res[size_t(sr)];
            number(184, res.need_base ? double(res.need) / res.need_base : double(game::power_system_value(me.power, sr)));
        }
        // controller (0x50bf40, horizontal): redslide columns 0..filling, filling = width · value / maximum allocation (0x50bd20, maximum allocation 0 → 0);
        // grip chiq at x + value · (232 − 16) / range
        if (u.sl.res >= 0) {
            const int fill = std::clamp(u.sl.amax ? int(double(kGaugeW) * u.sl.value / u.sl.amax) : 0, 0, kGaugeW);
            piece("redslide.gfx", {kGaugeX, kAllocY, kGaugeW, kGaugeH}, double(fill) / kGaugeW, self->gfx_fit("redslide", 0, 0, false), 0, 0, fill);
            const int hx = u.sl.range ? u.sl.value * (kGaugeW - 16) / u.sl.range : 0;
            piece("chiq.gfx", {kGaugeX + hx, kAllocY, 16, 16}, 0, self->gfx_fit("chiq", 0, 0, false), 0, 0);
        }
        const ResView sv = u.sel.empty() ? ResView{} : res_view(me, u.sel);
        // alert symbol (569,220) 62×49 before the buttons: the buttons lie above it, line 268 belongs to the green button (original picture)
        if (me.alert_set && me.alert == 0) widget("eng_red.flc", {569, 220, 62, 49});
        else if (me.alert == 1) widget("eng_yel.flc", {569, 220, 62, 49});
        else if (const formats::Rgba* f = self->gfx_fit("grna001", 0, 0, false)) piece("grna001.gfx", {569, 220, f->width, f->height}, 0, f, 0, 0);
        button(sv.online && !u.sel.empty() ? "stdpwrdn" : "stdpwrup", kEngage, true, !u.sel.empty());   // latching buttons, flag 0x21
        button(u.emergency ? "empowrdn" : "empowrup", kEmerg, true);
        button(u.pressed == 99 ? "damctrld" : "damctrlu", kGoDamage, true);
        // alert buttons are push buttons (flag 0x20, not latching, 0x40cba7–0x40ccfd): picture A only while pressed; the alert level
        // is shown by the symbol above alone (0x40d790)
        button(u.pressed == 0x51 ? "grna_on" : "grna_off", kGreen, true);
        button(u.pressed == 0x52 ? "yloa_on" : "yloa_off", kYellow, true);
        button(u.pressed == 0x53 ? "reda_on" : "reda_off", kRed, true);
    } else {
        centred(101, 485, 356, 85, sdb.get(7), pal_color(0));                  // ENERGY: 0x40d6f0, font 0x65, colour 0x6000000 (0x40e852–0x40e888)
        label(102, 67, 346, 190, sdb.get(11), pal_color(0xc3));               // DAMAGE CONTROL: font 0x66, colour 0x60000c3 (0x40e88d–0x40e906)
        button(u.pressed == 99 ? "ea_dn" : "ea_up", kGoEnergy, true);
        button(u.pressed == 0x55 ? "dcalrtdn" : "dcalrtup", kReset, false);   // flag 0 (0x40ec78)
        // RESET: button 0x545850 (500,312,63,35), text SDB 26 through 0x546210 with (0,2,0,2), black (0x40ecb5–0x40ecde). Font = the one
        // active on entry (0x40e7c0 remembers 0x550830, 0x40eb52 restores it); 100 derived from the glyph height 5 in the original
        draw_label(img, 100, kReset, sdb.get(26), black, 2);
        widget("bgr.flc", {272, 315, 201, 53});
        fill_rect(img, 170, 120, 100, 10, black);                          // field emptied every frame (0x40efbb, 0x5466d0)
        if (me.combat.disabled) {                                          // SHIP DISABLED, pulsing (0x40efbb)
            const int a = int(std::fmod(double(now_), 1000.0) * 0.031);
            label(100, 170, 120, 100, sdb.get(27), hud_rgb(std::clamp(a, 0, 31), 0, 0));   // 0x544840, width 100, entry font as RESET
        }
        const auto v = eng_slots(me, rows);
        const formats::Rgba* btn = self->gfx_fit("buttons", 0, 0, true);   // flag 0x1025 (index 0 transparent)
        for (size_t i = 0; i < rows.size() && i < 12; ++i) {
            const R r = dc_row(i);
            const bool sel = rows[i].key == u.sel;
            // line list 0x53e3a0 as in the power view, font 0x65 (0x40ea09), black (0x53e1c7–0x53e1d6)
            piece(sel ? "buttons.gfx@on" : "buttons.gfx", r, 0, btn, 0, sel ? 0 : 18);
            const ResView rv = res_view(me, rows[i].key);
            draw_label(img, 101, r, self->resource_display_name(rows[i].label), black, 2);   // as power (0x53e32b)
            // damage square (0x40fde0, 0x40fa90): v = 1 − health², green → yellow → red; destroyed (+0x40 & 0x400) r = g = 0
            // (0x40fb8e); off and v > 0.9: red blinking. Colour = table 0 at (ftol(31·r), ftol(31·g), 0) (0x40fd41–0x40fd75)
            const float d = float(1.0 - rv.health * rv.health);
            float cr = d > 0.5f ? 1.f : d * 2.f, cg = d < 0.5f ? 1.f : (d - 0.5f) * -2.f + 1.f;
            if (rv.destroyed) cr = cg = 0.f;
            else if (!rv.on && d > 0.9f) { cg = 0.f; cr = float(double(uint32_t(now_ * 2u) % 1000u) * double(0.001f)); }
            // 0x5794c0: dcdmglvl.gfx loaded raw (0x4068c0), every picture value p becomes table 1 at (colour, p >> 1), opaque 10×14
            const int color = hud_index(int(cr * 31.f), int(cg * 31.f), 0);
            if (note_image(img, "dcdmglvl.gfx", nullptr, 282, r.y, 10, 14, {282, r.y, 10, 14}, hud_rgb(int(cr * 31.f), int(cg * 31.f), 0))) {}
            else if (const formats::Indexed* lv = mask_image("gfx/dcdmglvl"))
                for (int yy = 0; yy < std::min(14, lv->height); ++yy)
                    for (int xx = 0; xx < std::min(10, lv->width); ++xx)
                        fill_rect(img, 282 + xx, r.y + yy, 1, 1, pal_color(shade_index(color, lv->pixels[size_t(yy * lv->width + xx)] >> 1)));
            const double p = game::dc_position(v[i]);
            // number (0x40d940): ftol(s·100) truncated, at most 999, "%03d%%", font 0x64 (0x40faa5), white (0x6336cf), at
            // (411, 116 + 16·i + 2) (y 0x40fc1e–0x40fc69, call 0x40fcd5); 0x544840 draws directly onto the surface
            char b[16]; std::snprintf(b, sizeof b, "%03d%%", std::min(999, int(p * 100)));
            fill_rect(img, 411, r.y + 2, 40, 10, black);   // 0x40d949–0x40d953: field 40×10 black (0x5466d0)
            draw_text(img, 100, 411, r.y + 2, b, hud_rgb(31, 31, 31), true);
            // slider 0x50bda0 (horizontal), call 0x40f86f: x 451, width 159 (0x40f5a3–0x40f79e), height 14, picture width +0x1c = width.
            // Drawing 0x50bfca: saved background, then the filling dcslide from x + (159 − 159)/2, above it the grip (15 px)
            const int hx = int(p * (kTrackW - kHandleW));
            blit_rgba(img, bg, kTrackX, r.y, kTrackW, 14, kTrackX, r.y);
            piece("dcslide.gfx", {kTrackX, r.y, kTrackW - kHandleW, 14}, double(hx) / (kTrackW - kHandleW), self->gfx_fit("dcslide", 0, 0, false), 0, 0, hx);
            piece("dcchick.gfx", {kTrackX + hx, r.y, kHandleW, 14}, 0, self->gfx_fit("dcchick", 0, 0, false), 0, 0);
            button(v[i].locked ? "dclockdn" : "dclockup", R{kLockX, r.y, 6, 14}, false);   // sliderwin%d, flag 3 without 0x20: opaque (0x40f93c)
        }
    }
}

// per frame of the power view (loop 0x40d247): track the bars (0x50b3b0) and controller 0x50bb90
void Engine::eng_tick() {
    EngUi& u = eng_ui_;
    if (!u.trans_anim.empty()) {   // end of the anim: callback 0x410160 (0x5ba6e0 = 0), background back in the next frame (0x40d266)
        const auto it = anim_cache_.find(u.trans_anim);
        if (it == anim_cache_.end() || now_ - u.trans_t0 >= uint32_t(it->second.first) * uint32_t(it->second.second.size())) u.trans_anim.clear();
    }
    // viewer 0x467120 (power 0x40d2ba, damage 0x40eea9) with the line list 0x5ba684/count 0x5d90c4 (eng_rows, 0x40c5d1–0x40c5f4):
    // tick turning step after more than 32 ms, then dragging and click into the model (viewer_pick) and camera flight to the part animation of the
    // line hit (game::viewer_anim_step). Return 0x61a9d8 ≠ −1 → note 0x61a9d4 (0x40d339/0x40eeed). Power: selected
    // (0x5d902c, controller 0x50bcd0) only in state 7 after flight and animation, note then −1 (0x40d33e–0x40d38a); in states
    // 2, 3, 5, 6 the selection is released (0x40d392–0x40d3d6). Damage: selection = note in every frame, state 5/6 releases both
    // (0x40eef2–0x40ef2e).
    const bool tick = now_ - u.view_tick >= 0x21;
    if (tick) { if (u.rate_x || u.rate_y) { viewer_turn(u.view_rot, u.rate_x, u.rate_y); u.drag_view.anim.own_pos = false; } u.view_tick = now_; }
    if (player_ < 0 || size_t(player_) >= ships_.size()) {
        viewer_drag(u.drag_view, u.dc ? 62 : 63, u.dc ? 145 : 144, u.dc ? 199 : 198, u.dc ? 180 : 179, u.held, tick, u.view_rot, u.rate_x, u.rate_y);
        return;
    }
    ShipInst& me = ships_[size_t(player_)];
    const auto rows = eng_rows(me, u.dc);
    std::vector<std::string> list;
    for (const auto& r : rows) list.push_back(r.label);
    std::function<bool(int, int)> pick;
    if (!me.model.points.empty())
        pick = [&](int rx, int ry) { return viewer_pick(me, list, u.dist, u.dc ? 199 : 198, u.dc ? 180 : 179, u.view_rot, rx, ry, u.drag_view.anim); };
    const auto clips = viewer_clips(me, list);
    const int vstate = u.drag_view.state;
    viewer_drag(u.drag_view, u.dc ? 62 : 63, u.dc ? 145 : 144, u.dc ? 199 : 198, u.dc ? 180 : 179, u.held, tick, u.view_rot, u.rate_x, u.rate_y, pick,
                &clips, viewer_radius(me), &u.dist);
    viewer_tint(u.drag_view, vstate, me, list);
    if (u.drag_view.anim.sel != -1) { u.pending = u.drag_view.anim.sel; if (!u.dc) u.lit = u.pending; }   // power: other buttons off (0x40d306)
    const int vs = u.drag_view.state;
    if (u.dc) {
        if (vs == 5 || vs == 6) u.pending = -1;
        u.sel = u.pending >= 0 && size_t(u.pending) < rows.size() ? rows[size_t(u.pending)].key : std::string{};
    } else if (vs == 7) {
        if (u.pending >= 0 && size_t(u.pending) < rows.size()) u.sel = rows[size_t(u.pending)].key;
        u.pending = -1;
    } else if ((vs == 2 || vs == 3 || vs == 5 || vs == 6) && !u.sel.empty()) {   // button of the selection off (0x40d3c4)
        if (u.lit >= 0 && size_t(u.lit) < rows.size() && rows[size_t(u.lit)].key == u.sel) u.lit = -1;
        u.sel.clear();
    }
    if (u.dc) { eng_dc_slider(); return; }
    // controller bound to the first line on setup (0x40d10e–0x40d120), anew on every selection (0x40d35e); deselecting keeps the binding
    if (!u.sel.empty()) { const int r = me.power.find(u.sel); if (r != u.sl.res) power_slider_bind(u.sl, me, r); }
    else if (u.sl.res < 0 && !rows.empty()) power_slider_bind(u.sl, me, me.power.find(rows[0].key));
    // setting 0x40da20 only with a selection and a switched-on resource (+0x40 bit 1)
    const bool can_set = !u.sel.empty() && u.sl.res >= 0 && me.power.res[size_t(u.sl.res)].online;
    power_slider_frame(u.sl, me, {kGaugeX, kAllocY, kGaugeW, kGaugeH, 16}, u.held, can_set);
    // bars 0x50b3b0: target = ftol(width · fraction), at most width − 1; the filling runs 2 px towards it per frame (jumps if closer)
    double ratio[2] = {0, 0};
    if (!me.power.gens.empty() && me.power.gens[0].max > 0) ratio[0] = double(me.power.gens[0].used) / me.power.gens[0].max;   // type 1 (0x50afb0)
    if (!u.sel.empty()) { const int r = me.power.find(u.sel); if (r >= 0) ratio[1] = me.power.res[size_t(r)].health; }        // type 2 (0x50afd0, +0x3c)
    for (int k = 0; k < 2; ++k) {
        const int t = std::min(int(kGaugeW * ratio[k]), kGaugeW - 1);
        int& f = u.gauge[k];
        if (std::abs(t - f) <= 2) f = t; else f += t > f ? 2 : -2;
    }
}


int Engine::debug_eng_dc_handle_x(size_t row) const {
    const ShipInst& me = ships_[size_t(player_)];
    const auto v = eng_slots(me, eng_rows(me, true));
    return row < v.size() ? kTrackX + int(game::dc_position(v[row]) * (kTrackW - kHandleW)) : -1;
}

// sliders of damage control as the widget 0x50bda0/0x50ca90 (the same as power_slider_frame): value 0..10 000 000 (0x989680),
// actual value and limits from 0x40da80 (0x40db80/0x40dca0/0x40dbe0 · 10⁷), setting 0x40df10. Poll at most every 33 ms; a press before the grip
// −1, behind it +1 (a step of 10⁷, so invisible), on the grip grabbing with offset; held in the same zone from 500 ms on one step
// per poll (0x50d020), the grip follows the mouse (0x50d1a0)
void Engine::eng_dc_slider() {
    EngUi& u = eng_ui_;
    if (u.drag < 0) return;
    if (!u.held) { u.drag = -1; return; }
    if (now_ - u.dc_poll < 0x21 && u.dc_zone != 0) return;
    u.dc_poll = now_;
    ShipInst& me = ships_[size_t(player_)];
    const auto v = eng_slots(me, eng_rows(me, true));
    const size_t row = size_t(u.drag);
    if (row >= v.size()) { u.drag = -1; return; }
    constexpr int kRange = 10000000, span = kTrackW - kHandleW;
    const int value = int(game::dc_position(v[row]) * kRange);
    const int lo = int(game::dc_min_position(v, row) * kRange), hi = int(game::dc_max_position(v, row) * kRange);
    auto set = [&](int nv) {
        nv = std::clamp(nv, lo, std::max(lo, hi));
        if (nv != value) eng_set_slider(row, double(nv) / kRange);
    };
    const int t = int(int64_t(value) * span / kRange);
    const int y0 = dc_row(row).y;
    const bool in = my_ >= y0 && my_ < y0 + 14 && mx_ >= kTrackX && mx_ < kTrackX + kTrackW;
    const int zone = !in ? 0 : mx_ < kTrackX + t ? 3 : mx_ < kTrackX + t + kHandleW ? 5 : 4;
    if (u.dc_zone == 0) {   // 0x50cf80: press
        u.dc_zone = zone == 0 ? -1 : zone; u.dc_press = now_;
        if (zone == 3) set(value - 1);
        else if (zone == 4) set(value + 1);
        else if (zone == 5) u.dc_grab = mx_ - t - kTrackX;   // 0x50d170
        return;
    }
    if (u.dc_zone == 5) {
        if (kTrackX + t + u.dc_grab == mx_) return;
        if (kTrackX + u.dc_grab > mx_) set(0);
        else if (kTrackX + u.dc_grab + span <= mx_) set(kRange);
        else set(int(int64_t(mx_ - u.dc_grab - kTrackX) * kRange / span));
        return;
    }
    if (u.dc_zone > 0 && zone == u.dc_zone && now_ - u.dc_press >= 0x1f4) set(value + (zone == 3 ? -1 : 1));
}

void Engine::eng_key(int sc) {
    if (!eng_ui_.dc || eng_ui_.sel.empty() || (sc != 80 && sc != 79)) return;   // arrow left/right: slider of the selection ±0.05 (0x40f9c0)
    ShipInst& me = ships_[size_t(player_)];
    const auto rows = eng_rows(me, true);
    const auto v = eng_slots(me, rows);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].key != eng_ui_.sel || v[i].locked) continue;
        bool other = false;
        for (size_t j = 0; j < v.size(); ++j) other = other || (j != i && !v[j].locked);
        if (other) eng_set_slider(i, std::clamp(game::dc_position(v[i]) + (sc == 79 ? 0.05 : -0.05), 0.0, 1.0));
    }
}

// 0x40ffc0: not during the anim (0x5ba6e0), only with system "Transporter" (0x5baa44); 0x4102e0: off → switch on (0x510fc0) with
// callback 0x410000/0x410180, on → use (+0x70 = useTransporter 0x51c8c0) and at 0 the same callback (which calls use once more).
void Engine::eng_transporter(bool dc) {
    if (!eng_ui_.trans_anim.empty() || player_ < 0) return;
    ShipInst& me = ships_[size_t(player_)];
    const int r = me.power.find("Transporter");
    if (r < 0) return;
    if (!me.power.res[size_t(r)].online) { power_engage(me, r, dc ? 5 : 4); return; }
    if (transporter_use(me) == 0) eng_transporter_use(me, dc);
}

// 0x410000 / 0x410180: use; at 0 anim tr_eng02.flc or tr_dam02.flc once in the buffer (17,133) 31x148, 0x5ba6e0 = 1;
// after that system off in any case (0x510e60, 0x41014b / 0x4102cb)
void Engine::eng_transporter_use(ShipInst& sh, bool dc) {
    if (transporter_use(sh) == 0) {
        eng_ui_.trans_anim = dc ? "tr_dam02.flc" : "tr_eng02.flc";
        eng_ui_.trans_t0 = now_;
        anim_frame(eng_ui_.trans_anim, 0);   // loads the anim (length for eng_tick)
    }
    power_disengage(sh, sh.power.find("Transporter"));
}

void Engine::eng_mouse(int x, int y, bool down, int button) {
    EngUi& u = eng_ui_;
    if (button == 1) u.held = down;   // the controller polls the mouse button every frame (eng_tick)
    if (button == 2) return;
    auto on = [&](const char* gfx, const R& r) { return button_hit(gfx, x, y, r.x, r.y, r.w, r.h); };   // flag 0x20: picture as hit mask
    ShipInst& me = ships_[size_t(player_)];
    if (!u.dc && inside(kTrans, x, y)) { u.pressed = down ? 0x54 : -1; eng_transporter(false); return; }   // 0x40fe40: events 0 and 1 (press and release)
    if (!down) {
        const bool was_drag = u.drag >= 0;
        const int pressed = u.pressed;
        u.drag = -1;
        u.pressed = -1;
        // release (event 1): GotoDamage 0x40ff0e, alert buttons 0x40fee9 → 0x40ff60, GotoEnergy 0x410356
        if (!u.dc && pressed == 99 && on("damctrlu", kGoDamage)) { eng_set_view(true); return; }
        if (!u.dc && pressed == 0x51 && inside(kGreen, x, y)) { request_alert(player_, 2); return; }
        if (!u.dc && pressed == 0x52 && inside(kYellow, x, y)) { request_alert(player_, 1); return; }
        if (!u.dc && pressed == 0x53 && inside(kRed, x, y)) { request_alert(player_, 0); return; }
        if (u.dc && pressed == 99 && on("ea_up", kGoEnergy)) { eng_set_view(false); return; }
        if (!was_drag && y >= kExitY && x >= 5 && x < 635) end_station();
        return;
    }
    const auto rows = eng_rows(me, u.dc);
    if (!u.dc) {
        for (size_t i = 0; i < rows.size() && i < 24; ++i) if (inside(energy_row(i), x, y)) { u.pending = u.drag_view.anim.sel = u.lit = int(i); return; }   // 0x40fe69/0x40fe70
        if (on("damctrlu", kGoDamage)) { u.pressed = 99; return; }
        if (inside(kEngage, x, y) && !u.sel.empty()) { eng_toggle(u.sel); return; }
        if (inside(kEmerg, x, y)) {   // 0x40fe77: [0x5d9034] = 0 → 0x4103a0 (switch on), otherwise 0x410460 (switch off, flag always 0)
            if (!u.emergency) emergency_action_on();
            else { u.emergency = false; if (game::emergency_off(me.power)) play_sound("powrdown.sfx"); }   // 0x4104f4 "powrdown" only for the player ship
            return;
        }
        if (inside(kGreen, x, y)) u.pressed = 0x51;
        else if (inside(kYellow, x, y)) u.pressed = 0x52;
        else if (inside(kRed, x, y)) u.pressed = 0x53;
        return;
    }
    if (inside(kTrans, x, y)) { u.pressed = 0x54; eng_transporter(true); return; }   // 0x410310: event 0 only (press), id 0x54 → 0x410338
    if (on("ea_up", kGoEnergy)) { u.pressed = 99; return; }
    if (inside(kReset, x, y)) {   // 0x40e410: release the locks, all to the desired value (on press)
        u.pressed = 0x55;
        auto v = eng_slots(me, rows);
        u.locked.clear();
        for (auto& s : v) s.locked = false;
        game::dc_reset(v);
        for (size_t i = 0; i < rows.size(); ++i) me.res[rows[i].key].repair_ms = v[i].time;
        return;
    }
    for (size_t i = 0; i < rows.size() && i < 12; ++i) {
        const R r = dc_row(i);
        if (inside(r, x, y)) { u.sel = rows[i].key; u.pending = u.drag_view.anim.sel = int(i); return; }
        if (x >= kLockX && x < kLockX + 6 && y >= r.y && y < r.y + 14) { u.locked[rows[i].key] = !u.locked[rows[i].key]; return; }
        // slider 0x50bda0: the press is evaluated by the poll 0x50ca90 in eng_tick; no line choice (original: the selection stays)
        if (x >= kTrackX && x < kTrackX + kTrackW && y >= r.y && y < r.y + 14) { u.drag = int(i); u.dc_zone = 0; u.dc_poll = 0; return; }
    }
}

}  // namespace sfa::engine
