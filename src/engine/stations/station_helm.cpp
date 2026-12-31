// Helm station = weapons control (original: doHelm 0x53da80 → interface 0x413570, module helm.c).
// Target choice (next/previous, click in the map), subsystem view of the target, alert level, phaser disable mode, tractor beam, shield and alert display.
// Target map: 3D close range map (local_map.cpp, 0x538630), pads turn the map camera (0x539130).
// Recognition level (0x502c40) per frame (0x414850): ≤ 3 model and list, 4–8 model only, 9–11 "Out of scanning range".
// Target acquisition acquire.flc → locked.flc sets the sub target ship+0x440 (0x414520/0x4145c0); the camera flight 0x467120 before it is missing.
// Power column on the left after 0x4159e0/0x415c80 with the controllers 0x50bda0 (allocation through game::power_set_alloc).
#include "engine/engine.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::engine {

namespace {
struct R { int x, y, w, h; };
bool inside(const R& r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
constexpr R kView{262, 131, 178, 181}, kNext{310, 388, 34, 12}, kPrev{268, 388, 34, 12}, kScan{272, 408, 68, 28};
constexpr R kRed{455, 252, 49, 16}, kYellow{455, 272, 49, 16}, kGreen{455, 291, 49, 16}, kPhaser{107, 410, 90, 20}, kTractor{35, 404, 62, 27};
constexpr R list_row(size_t i) { return {i % 2 ? 491 : 363, 342 + 14 * int(i / 2), 124, 14}; }
// power column (0x4159e0): track 14×190 from y 77; controller primary weapon x 135, secondary weapon x 88 (0x50bda0), main bar x 44
constexpr int kBarY = 77, kBarH = 190, kKnob = 9, kHelmSliderX[2] = {135, 88}, kNumX[2] = {149, 102};
// camera pads (guide.gfx, index 0 transparent; 0x413790–0x413b92): button area, picture normal (clip 0x53dfd0). The picture is brought
// to the area (0x5476c0): "down" is 40 wide (0x413877), the area 41 (0x413816–0x413830)
struct Pad { R r; int sx, sy, sw, sh; };
constexpr Pad kPads[6] = {{{283, 321, 41, 20}, 8, 5, 41, 20}, {{282, 360, 41, 20}, 8, 59, 40, 20}, {{274, 330, 20, 41}, 56, 5, 20, 41},
                          {{313, 330, 20, 41}, 56, 48, 20, 41}, {{290, 337, 27, 14}, 104, 5, 27, 14}, {{290, 350, 27, 13}, 104, 48, 27, 13}};
// values of the controller (0x50b9d0): with subresources the mean of the allocation over the switched-on ones, maximum allocation and attainable output
// over all (integer division); none switched on → allocation 0. Without subresources its own values.
struct SliderGet { int alloc = 0, amax = 0, obt = 0; };
SliderGet slider_get(const game::PowerNet& n, int r) {
    const auto s = game::power_slider(n, r);
    return {s.alloc, s.amax, s.obt};
}
}  // namespace

std::vector<std::string> Engine::helm_systems(const ShipInst& t) const {
    std::vector<std::string> out;
    static const char* const names[] = {"phasers", "photons", "impulse", "warp", "engineering", "tractor beam", "sensors", "cloak"};
    for (const auto& rd : t.def.resources) {
        if (!rd.parent.empty()) continue;
        const std::string k = lower_name(rd.name);
        for (const char* n : names) if (k == n) out.push_back(rd.name);
    }
    return out;
}

void Engine::helm_draw(formats::Rgba& img) const {
    const HelmUi& u = helm_ui_;
    auto* self = const_cast<Engine*>(this);
    const ShipInst& me = ships_[size_t(player_)];
    if (const formats::Rgba* bg = self->gfx_remapped("weapons", false, false)) blit_rgba(img, bg, 0, 0, 640, 480, 0, 0); else fill_rect(img, 0, 0, 640, 480, {0, 0, 0});
    const bool vector = note_image(img, "weapons.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative rendering: frame above the console, fields pure black
    if (!font_loaded_) return;
    auto& sdb = self->strings("sfa_");
    // colours through 0x5424f0: fraction · 31, _ftol truncates (0x596b58) → table 0. Blue 0x3ea4a4a5/0x3ee6e6e7/0x3f67e7e8 (0x415594,
    // 0x4141ce), dark 0x3e44c4c5/0x3e909091/0x3f09898a (map 0x414241, decorative font 0x4158bc)
    const formats::Rgb blue = hud_rgb(9, 13, 28), dark = hud_rgb(5, 8, 16), red = hud_rgb(31, 0, 0), black = vector ? formats::Rgb{0, 0, 0} : hud_rgb(0, 0, 0), white = hud_rgb(31, 31, 31);
    auto txt = [&](int x, int y, int w, int idx, formats::Rgb c, int font = 104) { draw_wrapped(img, font, x, y, w, 2, sdb.get(size_t(idx)), c); };
    txt(294, 81, 306, 169, blue);       // WEAPONS CONTROL
    txt(451, 116, 156, 168, blue, 101);      // SHIELD STATUS
    txt(107, 379, 88, 172, blue, 102); txt(107, 392, 88, 173, blue, 102);
    txt(35, 379, 62, 185, blue, 100); txt(35, 392, 62, 186, blue, 100);
    txt(451, 226, 56, 170, blue, 100); txt(451, 236, 56, 171, blue, 100);
    txt(47, 37, 128, 177, blue, 100); txt(47, 47, 128, 178, blue, 100);   // DRIVE/ALLOCATION (0x4156xx)
    {   // decorative numbers right aligned: 162 ends at x 179 (0x41574c–0x41579c), 161 at x 601 (0x415903–0x415953, font 0x67)
        const std::string a = sdb.get(162), b = sdb.get(161);
        draw_wrapped(img, 100, 179 - text_width(100, a), 278, text_width(100, a), 1, a, blue);
        const formats::Rgb deco = dark;   // 0x4158bc
        draw_wrapped(img, 103, 368, 325, 240, 2, sdb.get(163), deco);   // PHASER TARGETING
        draw_wrapped(img, 103, 601 - text_width(103, b), 427, text_width(103, b), 1, b, deco);
    }
    // helmicon opaque: the original shows index 0 of the film (0,0,0) also where the background is different (picture comparison 2026-12-10,
    // column x 289 and point (263,77)); helmlgts matches in both ways
    blit_widget(img, "helmicon.flc", 27, 26, 263, 77, true);
    if (const auto* f = flc_widget("helmlgts.flc")) blit_rgba(img, f, 0, 0, 129, 23, 266, 0);

    const int tg = me.combat.target;
    const bool has_target = tg >= 0 && size_t(tg) < ships_.size() && ships_[size_t(tg)].combat.alive;
    // status line (261,115,178×17)
    {
        const bool warn = now_ < u.warn_until;
        // 0x414170: map 167, state 1 "TARGET SIGHTED" 164 blue, 2 "ACQUIRING TARGET" 166 red, 3 "TARGET ACQUIRED" 165 red.
        // State 2 blinks (0x4141e9: counter 0x5f6f54 = 10, timer 0x414400 every 250 ms through 0x4107d0): visible on setting, every call flips
        // the flag 0x5f6ef4 and counts down; flag 0 clears the field (height − 4), at counter 0 it is drawn and the timer ends (after 2.5 s)
        const bool view = !u.map && has_target;
        const uint32_t blink = now_ - u.lock_t0;
        const bool blink_off = view && u.lock == 2 && blink < 2500 && (blink / 250) % 2 == 1;
        const int idx = warn ? 183 : !view ? 167 : u.lock == 2 ? 166 : u.lock == 3 ? 165 : 164;
        const formats::Rgb c = warn || (view && u.lock >= 2) ? red : !view ? dark : blue;
        // 0x414199 clears (261,114,178×14) still without a colour switch: index 0; 0x4142d6 clears after 0x542480(0x2000000) the text field (height − 4,
        // so 115–127) in (0,0,0) through table 0. Picture comparison 2026-12-10: line 114 (0,0,0), 115–127 (0,0,8), the frame from 128 stays
        fill_rect(img, 261, 114, 178, 14, pal_[0]);
        fill_rect(img, 261, 115, 178, 13, black);
        // NO TARGET blinks with the same timer from setting on (0x416182: counter 8, visible first), after 2 s 0x416200 restores the line
        const uint32_t wdt = now_ - (u.warn_until - 2000);
        const bool warn_off = warn && (wdt / 250) % 2 == 1;
        if (warn ? !warn_off : !blink_off) txt(261, 115, 178, idx, c, 102);
    }
    const formats::Rgba* wb = self->gfx_fit("wbuttons", 0, 0, false);   // background 0x544a80 → 0x4068c0: indices raw, button pictures converted into the colour system
    const auto btn = [&](const char* cell, const R& r, int sx, int sy) { blit_part(img, cell, wb, sx, sy, r.w, r.h, r.x, r.y); };
    const auto label = [&](const R& r, int font, const std::string& t, int dy, int shift = 0) {   // 0x546210 with offset; alternative rendering: centred in the button (there narrower or shifted by shift)
        const size_t first = text_[0].runs.size();
        draw_button_text(img, font, r.x, r.y, r.w, r.h, t, black, true, dy);
        center_text(first, {r.x + std::max(shift, 0), r.y, r.w - std::abs(shift), r.h});
    };
    // view: map (kind 2) or model of the target with system list (kind 1)
    fill_rect(img, kView.x, kView.y, kView.w, kView.h, black);   // fills 0x5466d0 in the set colour (0,0,0) → table 0 (index 7 = (0,0,8) in the colour system of weapons.gfx)
    // background 0x544a80 → 0x4068c0: indices raw, colour from the colour system of the station (entries 0 and 255 from the old palette).
    // Button pictures (wbuttons, guide, …) converted into the colour system through 0x53e000 → 0x406960
    if (u.list_clear_h > 0) fill_rect(img, 363, 342, 252, u.list_clear_h, black);
    if (u.map || !has_target) {
        // close range map 0x538630 (callback 0x53c4c0). Only the selection of the map [0x606fd4] is labelled (0x53bc52): the helm does not call
        // 0x539150, so it only sets it through the map click (0x413dad → 0x539360 → 0x53c8c4); the setup 0x414717 clears it
        draw_local_map(img, u.lm, player_, u.map_sel);
    } else {
        const ShipInst& t = ships_[size_t(tg)];
        const int lv = sci_level(me, t);
        // overlay of the viewer 0x468180 (index 0 transparent): state 1 wborder (0x414100), acquiring/acquired wborder2 (0x414520)
        const formats::Rgba* overlay = self->gfx_fit(u.lock == 1 ? "wborder" : "wborder2", 0, 0, true);
        if (lv <= 8) {   // 0x414a45: model 0x467120, above it the acquisition anim (painter 0x414780 at (262,131))
            // The helm gives 0x4668e0 no colouring callbacks (0x414c65–0x414c74); the original nevertheless shows the target as an edge picture in
            // base colour (0, 31, 0) on the fill black (picture comparison 2026-12-10): empty colouring list
            const std::vector<std::string> none;
            draw_ship_outline(img, kView.x, kView.y, t, kView.w, kView.h, u.view_rot, u.dist, none, u.drag.anim.own_pos ? &u.drag.anim.pos : nullptr,
                                                         nullptr, &black);
            const char* film = u.lock == 2 ? "acquire.flc" : u.lock == 3 ? "locked.flc" : "wborder.gfx";
            const auto view_part = [&](const char* name, const formats::Rgba* f, double phase) { return note_image(img, name, f, kView.x, kView.y, kView.w, kView.h, {kView.x, kView.y, kView.w, kView.h}, {}, phase); };
            const uint32_t locking = now_ - u.lock_t0;
            const formats::Rgba* f = u.lock == 2 || u.lock == 3 ? anim_frame(film, locking) : nullptr;
            if (!view_part(film, nullptr, f ? double(locking) / anim_cache_.at(film).first : 0)) {   // phase: frame of the film, smooth
                blit_rgba(img, overlay, 0, 0, kView.w, kView.h, kView.x, kView.y);
                blit_rgba(img, f, 0, 0, 178, 181, kView.x, kView.y);
            }
        } else {   // 0x414a6c–0x414b55: SDB 99 in font 8, colour [0x62bab0], centred in 178×20, y = 131 + (131 − font height) / 2 (so in the code)
            fill_rect(img, kView.x, kView.y, kView.w, kView.h, pal_[0]);   // 0x414a97: 0x5466d0 without colour switch → index 0 (as 0x414199)
            draw_wrapped(img, 8, kView.x, 131 + (131 - font_height(8)) / 2, kView.w, 2, sdb.get(99), hud_rgb(0, 31, 0));
            if (!vector) blit_rgba(img, self->gfx_fit("wborder2", 0, 0, true), 0, 0, kView.w, kView.h, kView.x, kView.y);
        }
        const auto sys = lv <= 3 ? helm_systems(t) : std::vector<std::string>{};   // list only at level ≤ 3 (0x4148c6)
        for (size_t i = 0; i < sys.size() && i < 12; ++i) {
            const R r = list_row(i);
            const bool sel = lower_name(sys[i]) == u.sel;
            // 0x414b70 → 0x53e160: pictures from wbuttons 124×14, normal (0,0) blue, selected (0,14) cyan (structure +0/+2 and +4/+6); text = display name
            // (0x44f150) in font 0x65 (0x414b7e), black, through 0x546210 with offset (0,2,0,2) (0x53e2f8–0x53e318)
            btn(i % 2 ? sel ? "wbuttons.gfx#row2+" : "wbuttons.gfx#row2" : sel ? "wbuttons.gfx#row1+" : "wbuttons.gfx#row1", r, 0, sel ? 14 : 0);
            label(r, 101, self->resource_display_name(sys[i]), 2, i % 2 ? -4 : 4);
        }
    }
    for (const Pad& p : kPads)   // effect in helm_mouse
        blit_part(img, "guide.gfx#" + std::to_string(&p - kPads), self->gfx_fit("guide", p.r.w, p.r.h, true, p.sx, p.sy, p.sw, p.sh), 0, 0, p.r.w, p.r.h, p.r.x, p.r.y);
    // label through 0x546210 with offset (0,2,0,2), font 0x64 black (0x415169–0x41523x)
    btn("wbuttons.gfx#key", kNext, 0, 28); label(kNext, 100, sdb.get(179), 2, -5);
    btn("wbuttons.gfx#key", kPrev, 0, 28); label(kPrev, 100, sdb.get(180), 2, -5);
    btn("wbuttons.gfx#key", kScan, 34, 28);   // pictures (34,28) normal / (34,56) pressed (0x414ed2–0x414ef6)
    // ScanToggle in two lines (0x4150a2–0x415164, branch 0x55b560 == 2): 37 in 0x65 with offset −2, 42 in 0x66 with font height(0x66) − 5
    {
        const size_t first = text_[0].runs.size();
        draw_button_text(img, 101, kScan.x, kScan.y, kScan.w, kScan.h, sdb.get(37), black, true, -2);
        center_text(first, {kScan.x, kScan.y + 3, kScan.w - 5, 11});   // two lines with equal distances
        const size_t second = text_[0].runs.size();
        draw_button_text(img, 102, kScan.x, kScan.y, kScan.w, kScan.h, sdb.get(42), black, true, font_height(102) - 5);
        center_text(second, {kScan.x, kScan.y + 14, kScan.w - 5, 11});
    }
    const bool on[3] = {me.alert == 0 && me.alert_set, me.alert == 1, me.alert == 2 && me.alert_set};
    btn(on[0] ? "wbuttons.gfx#red+" : "wbuttons.gfx#red", kRed, 102, on[0] ? 48 : 32);
    btn(on[1] ? "wbuttons.gfx#yellow+" : "wbuttons.gfx#yellow", kYellow, 150, on[1] ? 48 : 32);
    btn(on[2] ? "wbuttons.gfx#green+" : "wbuttons.gfx#green", kGreen, on[2] ? 150 : 102, 64);
    btn(me.combat.disable_mode ? "wbuttons.gfx#phaser+" : "wbuttons.gfx#phaser", kPhaser, 0, me.combat.disable_mode ? 154 : 176);
    // 174 comes right after ScanToggle without its own font choice (0x415169–0x415187): the current font is still 0x66 (layout 2 branch, 0x4150d1),
    // 0x64 only after that (0x41518c); 0x546210 shrinks down to 100 for language > 0 (0x444994)
    label(kPhaser, 102, sdb.get(174), 2);
    btn(me.combat.tractor_target >= 0 ? "wbuttons.gfx#tractor+" : "wbuttons.gfx#tractor", kTractor, me.combat.tractor_target >= 0 ? 63 : 0, 109);
    label(kTractor, 100, sdb.get(187), 2);

    // alert symbol (512,225,96×85) and shield (451,131,158×83)
    const auto symbol = [&](const char* name, const formats::Rgba* f) {
        if (f && !note_image(img, name, f, 512, 225, 96, 85, {512, 225, 96, 85})) blit_rgba(img, f, 0, 0, 96, 85, 512, 225);
    };
    if (me.alert_set && me.alert == 0) symbol("ralert.flc", flc_widget("ralert.flc"));
    else if (me.alert == 1) symbol("yalert.flc", flc_widget("yalert.flc"));
    else symbol("galert.gfx", self->gfx_fit("galert", 0, 0, false));
    const std::string sld = lower_name(me.def.id) + "sld";
    const auto shields = res_view(me, "shields");
    const bool shields_up = !shields.destroyed && shields.on && shields.health > 0;
    const formats::Indexed* base = me.def.radar_base.empty() || me.model.polys.empty() ? nullptr : self->rad_image(me.def.radar_base);
    if (base && note_image(img, TextRun::kPlan, nullptr, 451, 131, 158, 83, {451, 131, 158, 83})) {   // alternative rendering: the ship itself instead of the film
        auto plan = std::make_shared<TextRun::Plan>(TextRun::Plan{&me, base, hud_rgb(0, 31, 0)});
        plan->station = true;
        constexpr std::pair<const char*, const char*> sides[] = {{"top", "ShieldTop"}, {"for", "ShieldFore"}, {"str", "ShieldStarboard"}, {"aft", "ShieldAft"}, {"prt", "ShieldPort"}, {"bot", "ShieldBottom"}};
        for (size_t i = 0; i < 6; ++i) {   // strength also with switched-off shields: the decay runs out with it
            const int r = me.power.find(sides[i].second);
            plan->shields[i] = {self->rad_image(lower_name(me.def.id) + "_" + sides[i].first), r >= 0 && !me.power.res[size_t(r)].destroyed ? std::clamp(float(me.combat.shield[i]), 0.f, 1.f) : 0.f};
        }
        const ShieldRise& r = shields_raised(-1, shields_up, true);
        plan->raised = r.raised;
        plan->lit = r.lit;
        text_[img.width != 640].runs.back().plan = std::move(plan);
    } else if (shields_up) {
        // 0x415450: play once (0x50b0d0(1) at 0x4154dd), the end (0x415560) releases the player, the last frame stays
        if (const auto* f = flc_widget(sld + ".flc", false, true)) blit_rgba(img, f, 0, 0, 158, 83, 451, 131);
    } else {
        flc_clocks_.erase(sld + ".flc");   // 0x415461: player gone, the next switching on starts from the beginning
        blit_rgba(img, self->gfx_fit(sld, 0, 0, false), 0, 0, 158, 83, 451, 131);
    }

    // main bar (0x415c80): gradient wbuttons column 199 (8 wide) from line h = 190 · used / maximum output → shows the free power
    if (!me.power.gens.empty() && me.power.gens[0].max > 0) {
        const int h = kBarH * me.power.gens[0].used / me.power.gens[0].max;
        if (h < kBarH) blit_part(img, "wbuttons.gfx@level", wb, 199, h, 8, kBarH - h, 44, kBarY + h);
    }
    // controller (0x50ca90): filling from pos = value · 190 / maximum allocation (0x50bd20, maximum allocation 0 → empty), grip at value · 181 / range (0x50d6d0)
    for (size_t k = 0; k < 2; ++k) {
        const PowerSlider& sl = u.sl[k];
        if (sl.res < 0) continue;
        const int x = kHelmSliderX[k];
        const int pos = sl.amax ? int(double(sl.value) * kBarH / sl.amax) : kBarH;
        if (pos < kBarH) blit_part(img, "wbuttons.gfx@level", wb, 199, std::max(pos, 0), 8, kBarH - std::max(pos, 0), x + 3, kBarY + std::max(pos, 0));
        const int ky = kBarY + (sl.range ? sl.value * (kBarH - kKnob) / sl.range : 0);
        if (!note_image(img, "wbuttons.gfx#knob", nullptr, x, ky, 14, kKnob, {x, ky, 14, kKnob})) {
            blit_rgba(img, wb, 0, 52, 6, kKnob, x, ky);   // grip picture 0x5f6ec8: two halves from wbuttons (0,52)/(6,52), transparent in between
            blit_rgba(img, wb, 6, 52, 6, kKnob, x + 8, ky);
        }
        // number: system value · 100 as %3d, white, font 0x64, right aligned in (x, 262, 29×16) (0x415d81–0x415dc5)
        char b[8]; std::snprintf(b, sizeof b, "%3d", int(game::power_system_value(me.power, sl.res) * 100.0f));
        draw_wrapped(img, 100, kNumX[k], 262, 29, 1, b, white);
    }
    // vertical labels (0x415970): characters below each other, font 0x64 red, end at y 261; x centred on the widest character (0x413200)
    if (const HudFont* f = hud_font(100); f && f->aaf) {
        int widest = f->a.space_width;
        for (const auto& g : f->a.glyphs) widest = std::max(widest, int(g.width));   // loader 0x412ee2–0x412f32: maximum of the glyph widths
        widest += f->a.h_gap;
        const int h = font_height(100);
        auto vert = [&](int xc, int idx) {
            const std::string t = sdb.get(size_t(idx));
            int y = 261 - int(t.size()) * (h + 1);
            for (char ch : t) {
                const std::string one(1, ch);
                const int d = widest - text_width(100, one);
                draw_text(img, 100, xc + (d - (d >> 31)) / 2, y, one, red);   // cdq/sub/sar: rounded towards zero
                y += h + 1;
            }
        };
        vert(151, 181); vert(104, 182); vert(60, 184);
    }
}

// bind the controller to a resource (0x50bcd0): only resource and range = maximum allocation (0x50c920, step 1); value and limits stay until the next frame
void Engine::power_slider_bind(PowerSlider& sl, const ShipInst& me, int res) {
    sl.res = res;
    if (res >= 0) sl.range = slider_get(me.power, res).amax;
}

void Engine::power_slider_frame(PowerSlider& sl, ShipInst& me, const SliderGeom& sg, bool held, bool can_set) {
    if (sl.res < 0) return;
    const int r = sl.res;
    const bool inv = sl.vertical;
    // 0x50c940 / 0x50d7d0: clamp to the limits; only for a changed value callback 0x50bee0 → allocation (0x50bf20: vertical maximum allocation − value)
    auto set = [&](int v) {
        if (sl.lo != -1 && v < sl.lo) v = sl.lo;
        if (sl.hi != -1 && v > sl.hi) v = sl.hi;
        if (v == sl.value) return;
        sl.value = v;
        if (can_set) game::power_set_alloc(me.power, r, inv ? sl.amax - v : v);
    };
    // per frame 0x50bb90: fetch values, set value, then limits (0x50bbcf–0x50bc42)
    const SliderGet g = slider_get(me.power, r);
    sl.amax = g.amax;
    set(inv ? g.amax - g.alloc : g.alloc);
    if (me.power.res[size_t(r)].online) {
        if (inv) { sl.lo = g.amax > g.obt ? g.amax - g.obt : 0; sl.hi = g.amax; }
        else { sl.lo = 0; sl.hi = g.amax > g.obt ? g.obt : g.amax; }
    } else sl.lo = sl.hi = inv ? g.amax : 0;
    // poll 0x50ca90: at most every 33 ms; zones 0x50d420: before the grip 3, grip 5, behind it 4; no arrows
    if (now_ - sl.poll < 0x21) return;
    sl.poll = now_;
    if (sl.range < 1) return;
    const int span = sg.len - sg.knob;
    const int t = sl.value * span / sl.range;
    const int along = sl.vertical ? my_ : mx_, across = sl.vertical ? mx_ : my_;
    const int a0 = sl.vertical ? sg.y : sg.x, c0 = sl.vertical ? sg.x : sg.y;
    const bool in = across >= c0 && across < c0 + sg.thick && along >= a0 && along < a0 + sg.len;
    const int zone = !in ? 0 : along < a0 + t ? 3 : along < a0 + t + sg.knob ? 5 : 4;
    if (!held) { sl.down = false; return; }
    if (!sl.down) {   // 0x50cf80: press; track step 1
        sl.down = true; sl.zone = zone; sl.press = now_;
        if (zone == 3) set(sl.value - 1);
        else if (zone == 4) set(sl.value + 1);
        else if (zone == 5) sl.grab = along - t - a0;   // 0x50d170
        return;
    }
    if (sl.zone == 5) {   // 0x50d1a0: the grip follows the mouse with the grab offset
        if (a0 + t + sl.grab == along) return;
        if (a0 + sl.grab > along) set(0);
        else if (a0 + sl.grab + span <= along) set(sl.range);
        else set((along - sl.grab - a0) * sl.range / span);
        return;
    }
    // 0x50d020: held in the same zone, at the earliest 500 ms after the press, one step per poll
    if (sl.zone != 0 && zone == sl.zone && now_ - sl.press >= 0x1f4) set(sl.value + (zone == 3 ? -1 : 1));
}

void Engine::helm_tick() {
    HelmUi& u = helm_ui_;
    if (player_ < 0 || size_t(player_) >= ships_.size()) return;
    ShipInst& me = ships_[size_t(player_)];
    if (!u.ready) {   // setup 0x4159e0: controller only if the weapon has a resource (ship+0x33c / +0x340)
        u.ready = true;
        for (size_t k = 0; k < 2; ++k) {
            u.sl[k].vertical = true;
            power_slider_bind(u.sl[k], me, me.power.find(k ? me.def.secondary_name : me.def.primary_name));
        }
    }
    for (size_t k = 0; k < 2; ++k) power_slider_frame(u.sl[k], me, {kHelmSliderX[k], kBarY, kBarH, 14, kKnob}, u.held, true);
    local_map_hold(u.lm);
    u.lm.view.tick(now_);
    if (u.pad >= 0 && now_ >= u.repeat) model_pad(u, u.pad);   // held: event 0 again after > 250 ms (0x5539d1)

    // 0x414850 (mode 1) per frame
    // dismantling the list clears its area (363,342)–(615, 342 + (n+1)·7) with fill black; it stays so until something is above it again
    // (picture comparison 2026-12-10: (363,342)–(614,376) with 4 lines)
    if (!u.built && u.list_n > 0) { u.list_clear_h = std::max(u.list_clear_h, (u.list_n + 1) * 7); u.list_n = 0; }
    const int tg = me.combat.target;
    if (tg != u.shown) {   // 0x41485f: change of target dismantles, 0x414650 → 0x414100 (state 1); 0x414c50 → 0x4668e0 sets the viewer anew
        u.shown = tg; u.built = false; u.sel.clear(); u.lock = 1;
        u.view_rot = kViewerRot; u.dist = 1.75; u.rate_x = u.rate_y = 0; u.view_tick = now_;
        u.drag.pressed = u.drag.dragging = false; u.drag.state = 3; u.drag.anim = {};
    }
    if (u.map || tg < 0 || size_t(tg) >= ships_.size() || !ships_[size_t(tg)].combat.alive) return;
    const ShipInst& t = ships_[size_t(tg)];
    const int lv = sci_level(me, t);
    if (lv <= 3) {
        if (!u.built) {   // once (0x5f6f34): build the list, preselect the root resource of an existing sub target of kind 1 (0x414940–0x4149c2)
            u.built = true;
            u.list_n = int(helm_systems(t).size());
            const auto& st = me.subtarget;
            if (st.type == 1 && st.owner == tg && st.idx >= 0 && size_t(st.idx) < t.power.res.size()) {
                int r = st.idx;
                while (t.power.res[size_t(r)].parent >= 0) r = t.power.res[size_t(r)].parent;   // +0x50 up to the root
                const std::string root = lower_name(t.power.res[size_t(r)].name);
                const auto sys = helm_systems(t);
                for (size_t i = 0; i < sys.size(); ++i)
                    if (lower_name(sys[i]) == root) {   // 0x4670a0: part animation without flight to its last frame, state 8
                        const auto clips = viewer_clips(t, sys);
                        double abs = viewer_radius(t) * u.dist;
                        if (game::viewer_anim_jump(u.drag.anim, clips[i], u.view_rot, abs)) { u.dist = abs / viewer_radius(t); u.drag.state = 8; }
                        u.sel = root; helm_lock_done(me);   // line snaps in, 0x5f6ec0 = index, 0x4145c0
                        break;
                    }
            }
        }
    } else if (u.built) {   // 0x4149e1: level > 3 dismantles the list, 0x414100 (state 1), selection released; the sub target stays
        u.built = false; u.sel.clear(); u.lock = 1;
    }
    // 0x414a45: up to level 8 viewer 0x467120 with the list 0x5f6f48/0x5f6f10 (dismantled from level 4, 0x414a16 → empty): tick turning step,
    // dragging, click into the model, camera flight. Evaluation 0x413cc4–0x413d91: 0x61a9d8 ≠ −1 → line snaps in, 0x5f6ec0 = index; state 2/5/6
    // → release the lines (0x61a9d4, 0x5f6ec0 = −1), 0x414100 (state 1), clear the sub target (0x5290e0(ship, 0, 0)); state 9 (flight at the target)
    // → 0x414100, 0x414520 (acquiring, acquire.flc).
    if (lv <= 8) {
        const bool tick = now_ - u.view_tick >= 0x21;
        if (tick) { if (u.rate_x || u.rate_y) { viewer_turn(u.view_rot, u.rate_x, u.rate_y); u.drag.anim.own_pos = false; } u.view_tick = now_; }
        const auto sys = u.built ? helm_systems(t) : std::vector<std::string>{};
        std::function<bool(int, int)> pick;
        if (!t.model.points.empty())
            pick = [&](int rx, int ry) { return viewer_pick(t, sys, u.dist, kView.w, kView.h, u.view_rot, rx, ry, u.drag.anim); };
        const auto clips = viewer_clips(t, sys);
        viewer_drag(u.drag, kView.x, kView.y, kView.w, kView.h, u.held, tick, u.view_rot, u.rate_x, u.rate_y, pick, &clips, viewer_radius(t), &u.dist);
        if (const int s = u.drag.anim.sel; s >= 0 && size_t(s) < sys.size()) u.sel = lower_name(sys[size_t(s)]);
        const int vs = u.drag.state;
        if (vs == 2 || vs == 5 || vs == 6) { u.sel.clear(); u.lock = 1; set_subtarget(me, 0, -1); }
        else if (vs == 9) {   // 0x414520: state 2, acquire.flc, clear the sub target (0x4145a3)
            u.lock = 2; u.lock_t0 = now_;
            set_subtarget(me, 0, -1);
            anim_frame("acquire.flc", 0);   // loads the anim (length below)
        }
    }
    if (u.lock == 2) {   // end of acquire.flc (once, 0x412cc0) calls 0x4145c0 (callback 0x412cd0)
        const auto it = anim_cache_.find("acquire.flc");
        if (it == anim_cache_.end() || now_ - u.lock_t0 >= uint32_t(it->second.first) * uint32_t(it->second.second.size())) helm_lock_done(me);
    }
}

void Engine::helm_lock_done(ShipInst& me) {
    HelmUi& u = helm_ui_;
    u.lock = 3; u.lock_t0 = now_;   // locked.flc in a loop (flag +0x434 bit 1 from 0x4121d0 → 0x412cb0)
    const int tg = me.combat.target;
    if (tg < 0 || size_t(tg) >= ships_.size()) return;
    if (const int r = ships_[size_t(tg)].power.find(u.sel); r >= 0) set_subtarget(me, 1, r);
}

void Engine::helm_mouse(int x, int y, bool down, int button) {
    HelmUi& u = helm_ui_;
    if (button == 1) u.held = down;   // controllers poll the mouse button every frame (helm_tick)
    if (button == 2) return;
    // camera pads (callback 0x416250): kind 2 map 0x53dca0 (held turns 0x539130), kind 1 model 0x53de00 (0x466fa0/0x466fb0,
    // as science); release (event 1, table 0x53df5c) stops or resets step/zoom
    if (!down && u.lm.pad >= 0) { local_map_pad(u.lm, 0, false); return; }
    if (!down && u.pad >= 0) { if (u.pad < 4) { u.rate_x = u.rate_y = 0; u.step = 2; } else u.zoom = 0.05; u.pad = -1; return; }
    const bool was_drag = u.lm.drag;
    const bool picked = u.map && local_map_mouse(u.lm, x, y, down);
    if (down) {
        for (int i = 0; i < 6; ++i)
            if (const Pad& p = kPads[i]; button_hit("guide", x, y, p.r.x, p.r.y, p.r.w, p.r.h, p.sx, p.sy, p.sw, p.sh)) { if (u.map) local_map_pad(u.lm, i, true); else model_pad(u, i); return; }
        return;   // event 1 (released) triggers
    }
    ShipInst& me = ships_[size_t(player_)];
    // next/previous (0x416079/0x4160ad): 0x413fb0 only returns a ship target (kind 1); a celestial body counts as no target (map, message
    // NO TARGET 0x416170). If the target view was open and the target has changed, the frame tick dismantles it in the same pass (0x41485f →
    // 0x414100 → 0x414170 with state ≠ 2 ends the blink timer, 0x4143dd): the message is overwritten at once (picture comparison 2026-12-10)
    auto retarget = [&](int before, bool was_view) {
        const int t = me.combat.target;
        u.sel.clear();
        if (t >= 0 && !ships_[size_t(t)].def.id.empty()) u.map = false;
        else {
            if (!u.map) { u.map_sel = -1; local_map_reset(u.lm); }   // map setup 0x414717 → 0x538630
            u.map = true;
            if (!(was_view && t != before)) u.warn_until = now_ + 2000;
        }
    };
    if (was_drag && !picked) return;   // the press started in the map
    if (y >= 460 && x >= 5 && x < 635) { end_station(); return; }
    if (inside(kNext, x, y) || inside(kPrev, x, y)) {
        const int before = me.combat.target;
        const bool was_view = !u.map;
        station_cycle_target(inside(kNext, x, y) ? 1 : -1);
        retarget(before, was_view);
        return;
    }
    if (inside(kScan, x, y)) {
        // 0x4160e1: target view → map; map → target view only with a ship target (0x413fb0, kind 1), otherwise NO TARGET (0x41611a)
        const int t = me.combat.target;
        if (!u.map) { u.map = true; u.map_sel = -1; local_map_reset(u.lm); }
        else if (t >= 0 && !ships_[size_t(t)].def.id.empty()) u.map = false;
        else u.warn_until = now_ + 2000;
        u.sel.clear(); u.built = false; u.lock = 1;   // 0x414650: change of mode, 0x414100; the sub target stays
        return;
    }
    if (inside(kRed, x, y)) { request_alert(player_, 0); return; }
    if (button_hit("wbuttons", x, y, kYellow.x, kYellow.y, kYellow.w, kYellow.h, 150, 32, kYellow.w, kYellow.h)) { request_alert(player_, 1); return; }
    if (inside(kGreen, x, y)) { request_alert(player_, 2); return; }
    if (inside(kPhaser, x, y)) { set_disable_mode(player_, !me.combat.disable_mode); return; }   // 0x52ca50: ship+0x137 Bit 8
    if (inside(kTractor, x, y)) { toggle_tractor(player_); return; }                           // 0x52cff0
    if (!inside(kView, x, y) && !(x >= 363 && y >= 342)) return;
    if (u.map) {   // choosing a ship of the map (0x53c850) other than the own one makes it the target (0x528d00)
        if (!picked) return;
        const int best = pick_local_map(u.lm, player_, x, y);
        if (best >= 0) u.map_sel = best;   // 0x53c8c4
        if (best >= 0 && best != player_) { set_target(me, best); u.map = false; u.sel.clear(); }
        return;
    }
    const int tg = me.combat.target;
    if (tg < 0) return;
    if (!u.built) return;   // list only at level ≤ 3
    const auto sys = helm_systems(ships_[size_t(tg)]);
    for (size_t i = 0; i < sys.size() && i < 12; ++i)
        if (inside(list_row(i), x, y)) {   // 0x416230 → selection in 0x467120 → state 9 → 0x414520: state 2, acquire.flc, clear the sub target (0x4145a3)
            u.drag.anim.sel = int(i);   // 0x41623d/0x416243: 0x61a9d8 = 0x61a9d4 = index, the viewer does the rest (helm_tick)
            return;
        }
}

}  // namespace sfa::engine
