// Captain's log (original: region "history" → 0x40acf0, module History.c).
// List of the stored lines (0x416530, oldest first), buttons PREVIOUS and CLEAR LOG, leaving with ESC or the footer.
// No colour system of its own: the setup only stores the palette (0x54fec0 at 0x40ad8e), colours through the general colour system.
#include "engine/engine.hpp"
#include "engine/mainmenu.hpp"

#include <algorithm>

namespace sfa::engine {

namespace {
constexpr MenuRect kList{58, 102, 515, 270};                                    // 0x50d9c0 (0x40b414–0x40b42c)
constexpr MenuRect kPrev{50, 384, 130, 26}, kClear{184, 384, 130, 26};          // 0x545850 (0x40aecf, 0x40afee)
constexpr MenuRect kUp{577, 99, 14, 17}, kDown{577, 360, 14, 17};                // arrows 0x50c330/0x50c3d0 (0x40b371, 0x40b3aa)
constexpr int kBarY = 119, kBarH = 238, kSpacing = 1;                           // track 0x50c310(577, 119, 14, 238); line spacing +0x48 = 1 (push 1 at 0x40b45e → 0x50da10)
bool hit(const MenuRect& r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
}  // namespace

void Engine::hist_draw(formats::Rgba& img) const {
    auto* self = const_cast<Engine*>(this);
    // background history.gfx (0x544ad0 at 0x40adb1), symbol mainicon.flc (52, 60, 24, 24) (0x40adbe/0x40adca)
    if (const formats::Rgba* bg = self->gfx_rgba("history", false)) blit_rgba(img, bg, 0, 0, 640, 480, 0, 0); else fill_rect(img, 0, 0, 640, 480, {0, 0, 0});
    note_image(img, "history.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});
    blit_widget(img, "mainicon.flc", 24, 24, 52, 60);
    if (!font_loaded_) return;
    auto& sdb = self->strings("sfa_");
    const formats::Rgb white = hud_rgb(31, 31, 31), black{0, 0, 0};   // Byte 0x6336cf = RGB555 0x7fff
    // title SDB 29, font 104 (0x40add8), 0x544840 at (108, 62) width 300, byte 0x62d6b7 = RGB555 0x1fe7 = (7, 31, 7) (0x40ae54)
    draw_text(img, 104, 108, 62, sdb.get(29), hud_rgb(7, 31, 7));
    const auto& lines = history_log_;
    if (lines.empty()) {
        draw_text(img, 100, kList.x, kList.y, sdb.get(28), white);   // empty text SDB 28, font 100 (0x40b0ea); without list and scroll bar
    } else {
        // list 0x50d920 as in the library: area RGB 0,0,0 through the colour system, lines font 100 white, spacing font height + 1;
        // every line opaque with index 0 in text width × font height (picture evidence)
        const int fh = font_height(100), pitch = fh + kSpacing, rows = (kList.h - fh) / pitch + 1;
        const int first = std::clamp(hist_scroll_, 0, std::max(0, int(lines.size()) - rows));
        fill_rect(img, kList.x, kList.y, kList.w, kList.h, hud_rgb(0, 0, 0));
        for (int i = 0; i < rows && first + i < int(lines.size()); ++i) {
            const std::string& l = lines[size_t(first + i)];
            fill_rect(img, kList.x, kList.y + i * pitch, std::min(text_width(100, l), kList.w), fh, pal_[0]);
            draw_text(img, 100, kList.x, kList.y + i * pitch, l, white);   // stored lines are wrapped to 515 = list width (0x40b4e0)
        }
        fill_rect(img, kUp.x, kBarY, 14, kBarH, hud_rgb(0, 0, 0));   // track through the colour system black (like 0x50c050 in the library)
        // scroll bar from mainbtns.gfx (0x40b335): arrows normal cell (0,17)/(14,17), pressed (0,0)/(14,0); grip 14 x 14 cell (0,34) (0x40b3d9),
        // position as in the menu lists (0x50d6d0): track + (length − 14) · first line / (count − visible)
        if (const formats::Rgba* sb = self->gfx_remapped("mainbtns", false)) {
            blit_part(img, hist_bar_.pressed == 1 ? "mainbtns.gfx#up+" : "mainbtns.gfx#up", sb, 0, hist_bar_.pressed == 1 ? 0 : 17, 14, 17, kUp.x, kUp.y);
            blit_part(img, hist_bar_.pressed == 2 ? "mainbtns.gfx#down+" : "mainbtns.gfx#down", sb, 14, hist_bar_.pressed == 2 ? 0 : 17, 14, 17, kDown.x, kDown.y);
            const int max = int(lines.size()) - rows;
            blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, kUp.x, kBarY + (max > 0 ? (kBarH - 14) * first / max : 0));
        }
    }
    // buttons 0x545850 (flag 0x20) + 0x446ed0 (font 101): picture B (3, 16, 3) rounded, pressed A (5, 24, 5), text black mixed into the picture
    for (int b = 0; b < 2; ++b) {
        const MenuRect& r = b ? kClear : kPrev;
        draw_round_button(img, r, hist_down_ == b + 1 ? hud_index(5, 24, 5) : hud_index(3, 16, 3), false);
        draw_label(img, 101, r, sdb.get(b ? 30 : 218), black);
    }
}

void Engine::hist_wheel(int notches) {
    const bool in_list = mx_ >= kList.x && mx_ < kList.x + kList.w && my_ >= kList.y && my_ < kList.y + kList.h;
    const bool in_bar = mx_ >= kUp.x && mx_ < kUp.x + kUp.w && my_ >= kUp.y && my_ < kDown.y + kDown.h;
    if (!in_list && !in_bar) return;
    const int fh = font_height(100), rows = (kList.h - fh) / (fh + kSpacing) + 1;
    hist_scroll_ = std::clamp(hist_scroll_ - notches * MainMenu::kWheelRows, 0, std::max(0, int(history_log_.size()) - rows));
}

void Engine::hist_tick() {
    const int fh = font_height(100), rows = (kList.h - fh) / (fh + kSpacing) + 1;
    scroll_bar_tick(hist_bar_, {kUp.x, kUp.w, kUp.y, kDown.y, kUp.h, kBarY, kBarH, 14}, hist_scroll_, rows, int(history_log_.size()) - rows);
}

void Engine::hist_mouse(int x, int y, bool down, int button) {
    if (button == 2) return;
    if (button == 1) hist_bar_.held = down;   // the scroll bar polls the button every frame (hist_tick)
    if (down) {
        hist_down_ = hit(kPrev, x, y) ? 1 : hit(kClear, x, y) ? 2 : 0;
        return;
    }
    const int was = hist_down_;
    hist_down_ = 0;
    // callback 0x40b2f0: id 0x64 (PREVIOUS) sets 0x5d8ea0 → end; 0x63 (CLEAR) sets 0x5d8e48 → 0x4166d0 and end, without confirmation
    if (was == 1 && hit(kPrev, x, y)) { end_station(); return; }
    if (was == 2 && hit(kClear, x, y)) { history_log_.clear(); info_lines_.clear(); end_station(); return; }
    if (!was && y >= 460 && x >= 5 && x < 635) end_station();
}

}  // namespace sfa::engine
