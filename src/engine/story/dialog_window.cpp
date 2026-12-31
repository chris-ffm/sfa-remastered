// dialog windows: choice window, text window, info lines (position, wrapping, drawing, hits)
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "render/raster.hpp"
#include "render/text.hpp"
#include "engine/textlayout.hpp"

namespace sfa::engine {

// wrap the header text to the dialog width
std::vector<std::string> Engine::dialog_lines() const {
    std::vector<std::string> out;
    if (dialog_.title.empty()) return out;
    std::string cur, word;
    auto flush_word = [&] {
        if (word.empty()) return;
        std::string t = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && render::text_width_aaf(font_dialog_, t) > 500) { out.push_back(cur); cur = word; } else cur = t;
        word.clear();
    };
    for (char c : dialog_.title) { if (c == ' ') flush_word(); else word += c; }
    flush_word();
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// choice window after Dialog.c: 300 px wide (screenW*300/640), centred, top at y=320 (screenH*320/480), at most 2 text lines per option.
// gdb on the original (G01, ship choice): 0x406c40 with (170, 320, 300, 82) and picture dlg3x3.gfx (0x5c3010, default from 0x444bc6).
// Margins x 14 / y 12: the start sets 0x40a3b0(0xe, 0xc) (0x444bdd–0x444be7), data value 7/7 only applies before; distance between options 5 ([0x5ba450]).
// lines through 0x544130 with flag 0x2010007 (transparent, palette index 7) in the font of the option, line height = font height ([0x5d1128], 0x409911).
namespace {
constexpr int kSayW = 300, kSayY = 320, kSaySpacing = 5, kNodeTextY = 50;
constexpr int kOptMarginX = 14, kOptMarginY = 12;
}

std::vector<std::string> Engine::dialog_option_wrap(size_t index) const {
    const auto& o = dialog_.opts[index];
    return wrap_text(o.text, kSayW - 2 * kOptMarginX, [&](const std::string& t) { return text_width(o.font, t); }, text_gap(o.font));   // width 272 (gdb: 0x110)
}

// 0x4096e0: more than two lines → two, the second ends with " %s" (0x5ba5a0) from sfa_ 0x1a0 ("<more>").
std::vector<std::vector<std::string>> Engine::dialog_option_lines() const {
    std::vector<std::vector<std::string>> all;
    for (size_t i = 0; i < dialog_.opts.size(); ++i) {
        auto rows = dialog_option_wrap(i);
        if (rows.size() > 2) {
            rows.resize(2);
            const int font = dialog_.opts[i].font;
            const std::string more = const_cast<Engine*>(this)->strings("sfa_").get(0x1a0), tail = " " + more;
            std::string& row = rows[1];
            if (text_width(font, tail) <= text_width(font, row) && tail.size() <= row.size()) {
                // 0x409870: remove characters from the end of the line until the width of the addition is reached, then back to the space
                size_t k = row.size() - 1;
                for (int rest = text_width(font, tail); rest > 0 && k > 0; --k) rest -= text_width(font, row.substr(k, 1));
                while (k > 0 && row[k] != ' ') --k;
                row = row.substr(0, k) + tail;
            } else row = more;   // 0x4097de
        }
        all.push_back(std::move(rows));
    }
    return all;
}

// text window 0x406a20 (node without medium 0x409cc5: y 0x32 · 480/480 = 50; messages 0x40b5e8: y −1 = 240 − h/2, at least 0, 0x406b0d):
// frame dlg3x3 like the choice window (0x406c40), 300 wide (640 · 300 / 640, 0x406a7a), horizontally centred, margins 14/12 ([0x5ba448]/[0x5ba44c]);
// height = lines · line height + 2 · 12, with a speaker + 2 line heights (0x406ab5–0x406af1); speaker centred, an empty line, then the text.
// font [0x5d8f48] (node field +0x3a through 0x40bbc6, messages 0x40b5db): BSS, written nowhere, at runtime = font 100 (pixel identical).
// Proven by picture: original under Wine with forced media kind 0 (gdb at 0x409c35, M01 briefing and node ship0), 2026-11-17.
constexpr int kTextWindowFont = 100;
std::vector<std::string> Engine::text_window_rows(const std::string& speaker, const std::string& text, int font, int& h) const {
    if (text.empty()) { h = speaker.empty() ? 0 : 2 * font_height(font); return {}; }
    const auto rows = wrap_text(text, kSayW - 2 * kOptMarginX, [&](const std::string& t) { return text_width(font, t); }, text_gap(font));   // 0x544340, width 272 (gdb)
    h = int(rows.size()) * font_height(font) + 2 * kOptMarginY + (speaker.empty() ? 0 : 2 * font_height(font));
    return rows;
}

int Engine::text_window_y(int h) const {
    if (!dialog_.message) return kNodeTextY;
    return dialog_.message_y ? dialog_.message_y : std::max(0, 240 - h / 2);   // [0x5d8f58] ≠ 0 applies unchanged (0x406b04), otherwise y −1 = centred
}

void Engine::draw_text_window(formats::Rgba& f, const std::string& speaker, const std::string& text) const {
    const int font = kTextWindowFont;
    int h = 0;
    const auto rows = text_window_rows(speaker, text, font, h);
    const int y0 = text_window_y(h);
    const int x0 = (640 - kSayW) / 2, lh = font_height(font);
    draw_dlg3x3(f, x0, y0, kSayW, h);
    int y = y0 + kOptMarginY;
    const formats::Rgb c = hud_rgb(31, 31, 31);   // white through table 0 (flag under movies.pal 0x2010007, under color.pal 0x201004b; gdb at 0x544130)
    if (!speaker.empty()) { draw_text(f, font, x0 + (kSayW - text_width(font, speaker)) / 2, y, speaker, c); y += 2 * lh; }
    for (const auto& r : rows) { draw_text(f, font, x0 + kOptMarginX, y, r, c); y += lh; }
}

bool Engine::text_window_hit(int x, int y) const {
    int h = 0;
    text_window_rows(dialog_.speaker, dialog_.title, kTextWindowFont, h);
    const int x0 = (640 - kSayW) / 2, y0 = text_window_y(h);
    return x >= x0 && x < x0 + kSayW && y >= y0 && y < y0 + h;
}

int Engine::dialog_hit(int x, int y) const {
    if (!dialog_.active) return -1;
    const auto lines = dialog_option_lines();
    const int x0 = (640 - kSayW) / 2;
    int top = kSayY + kOptMarginY;
    for (size_t i = 0; i < lines.size(); ++i) {
        const int h = int(lines[i].size()) * font_height(dialog_.opts[i].font);   // hit area: line y to y + height, horizontally the whole window (0x408b02, window hit 0x556070)
        if (x >= x0 && x < x0 + kSayW && y >= top && y < top + h) return int(i);
        top += h + kSaySpacing;
    }
    return -1;
}

bool Engine::dialog_option_point(int index, int& x, int& y) const {
    int first = -1, last = -1;
    for (int yy = 0; yy < 480; ++yy) if (dialog_hit(320, yy) == index) { if (first < 0) first = yy; last = yy; }
    if (first < 0) return false;
    x = 320; y = (first + last) / 2;
    return true;
}

void Engine::draw_dialog(formats::Rgba& f) const {
    if (!font_loaded_) return;
    if (dialog_.image.width > 0) {   // full screen picture of media kind 3 (0x544c10 to 0, 0, 640, 480), indices in the palette computed from the picture
        const formats::Rgba im = formats::to_rgba(dialog_.image, &pal_, -1);
        for (int y = 0; y < std::min(im.height, f.height); ++y)
            std::memcpy(&f.data[size_t(y) * size_t(f.width) * 4], &im.data[size_t(y) * size_t(im.width) * 4], size_t(std::min(im.width, f.width)) * 4);
        note_image(f, lower_name(dialog_.image_name) + ".gfx@viewer", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});   // alternative display: emblem over the picture
    }
    const bool playing = movie_ && movie_->img.width > 0;
    const int film_y = playing ? std::max(0, (f.height - movie_->img.height) / 2) : 0;
    if (playing) {   // film vertically centred: the MVE library sets y = (screen height − film height) / 2 for a negative position (0x5705fd–0x570622), 640x360 → y 60
        const formats::Rgba& im = movie_->img;
        // before every film 0x409180 fills the window "fullscreen" (0x543300) completely with index 0 (0x4092bb–0x4092da: 0x5550f0 with
        // width 0x5560c0 and height 0x556100); the 3D view is switched off before (0x4431b0, 0x57aae0), the HUD is no longer drawn
        fill_rect(f, 0, 0, f.width, f.height, {0, 0, 0});
        for (int y = 0; y < im.height && film_y + y < f.height; ++y)
            std::memcpy(&f.data[size_t(film_y + y) * 640 * 4], &im.data[size_t(y) * size_t(im.width) * 4], size_t(std::min(im.width, 640)) * 4);
    }
    // subtitle 0x451280 (only with bit 0x10 of [0x600f80] set): field (0, y, 640 = screen width 0x544d60, height = font height + 4
    // (0x4510c6, on loading), limited to the screen at the bottom (0x4512ce–0x4512e6)); y = (480 − font height − film height − film position) / 2 + film height
    // + film position, so centred in the strip below the film (0x4512a2–0x4512cc). Height in each case through the font pointer [0x5d1128] of the current font.
    // Fill the field with index 0 (0x5550f0), text in font [0x5c5a74] = 101 (only setter 0x450dd0, at start with 0x65 from 0x444aaa), colour RGB555
    // (31, 31, 31) = white, alignment 2 = centred, through 0x5446d0 → 0x544560 (shrink down to 100, wrap at 640).
    auto draw_subs = [&] {
        if (!playing || !subtitles_on()) return;
        std::string cur;
        for (const auto& [frame, t] : movie_->subs) { if (frame <= movie_->shown) cur = t; else break; }
        if (cur.empty()) return;                // drawn only when a subtitle starts (0x451312–0x451421)
        const int fh = font_height(font_id_);   // current font: in the port the one last set by setfont
        const int film_bottom = film_y + movie_->img.height;
        const int y = (480 - fh - film_bottom) / 2 + film_bottom;
        const int h = std::min(fh + 4, f.height - y);
        fill_rect(f, 0, y, 640, h, {0, 0, 0});   // 0x5550f0 with palette index 0 (ebp = 0) in the film context [0x5c5a70]
        draw_wrapped(f, 101, 0, y, 640, 2, cur, {255, 255, 255}, true);
    };
    const auto lines = dialog_lines();
    draw_subs();
    if (lines.empty() && dialog_.opts.empty()) return;   // pure film: subtitles only
    if (dialog_options_pending()) return;   // choice window only after the film (0x40899a)
    if (dialog_.message) { draw_text_window(f, dialog_.speaker, dialog_.title); return; }
    if (dialog_.node_text) draw_text_window(f, dialog_.speaker, dialog_.title);   // node without a medium (0x409bf0), with options additionally the choice window
    // choice window (0x409960): frame picture dlg3x3.gfx, options without numbers
    const auto ol = dialog_option_lines();
    int h = 2 * kOptMarginY;
    for (size_t i = 0; i < ol.size(); ++i) h += int(ol[i].size()) * font_height(dialog_.opts[i].font) + kSaySpacing;
    if (!ol.empty()) h -= kSaySpacing;
    const int x0 = (640 - kSayW) / 2;
    if (!ol.empty()) draw_dlg3x3(f, x0, kSayY, kSayW, h);
    int top = kSayY + kOptMarginY;
    for (size_t i = 0; i < ol.size(); ++i) {
        // option under the mouse: highlight colour 0x5424c0 = RGB555 (31,31,0) through table 0 (default 0x544d97–0x544dc4; sethighlightcolor
        // 0x4284d0 is used by no script), in movies.pal index 0x17 orange, in color.pal 0xfd; after a picture node (M18 "fed") by its table.
        // Other white:
        // flag 0x2010007 under movies.pal, 0x201004b under color.pal (gdb at 0x544130 from 0x409944) = RGB555 (31,31,31) through table 0
        const int lh = font_height(dialog_.opts[i].font);
        const formats::Rgb c = int(i) == dialog_.hover ? hud_rgb(31, 31, 0) : hud_rgb(31, 31, 31);
        for (size_t k = 0; k < ol[i].size(); ++k)
            draw_text(f, dialog_.opts[i].font, x0 + kOptMarginX, top + int(k) * lh, ol[i][k], c);
        top += int(ol[i].size()) * lh + kSaySpacing;
    }
    // 0x408d4a–0x408e41: if the option under the mouse has more than two lines, its whole text is shown in a window of its own directly above the
    // choice window (same width and margins, y at least 0), in the same colour. Original: current font; the port takes that of the option.
    if (dialog_.hover >= 0 && size_t(dialog_.hover) < ol.size()) {
        const int font = dialog_.opts[size_t(dialog_.hover)].font, lh = font_height(font);
        const auto rows = dialog_option_wrap(size_t(dialog_.hover));
        if (rows.size() > 2) {
            const int ph = int(rows.size()) * lh + 2 * kOptMarginY, py = std::max(0, kSayY - ph);
            draw_dlg3x3(f, x0, py, kSayW, ph);
            for (size_t k = 0; k < rows.size(); ++k) draw_text(f, font, x0 + kOptMarginX, py + kOptMarginY + int(k) * lh, rows[k], hud_rgb(31, 31, 0));
        }
    }
}

// frame picture 3 x 3 (0x548140): cells = picture / 3 (dlg3x3.gfx 48 x 48 → 16), copied opaque (0x54e150) and cut off at the window edge.
// Order: middle over the whole area from (0, 0), then top/bottom edge per column, (rest: left/right edge, corners; by picture comparison)
void Engine::draw_dlg3x3(formats::Rgba& f, int x0, int y0, int w, int h) const {
    const formats::Rgba* g = gfx_remapped("dlg3x3", true);   // index 0 transparent (the corners show the film in the original)
    if (!g) return;
    const int cw = g->width / 3, ch = g->height / 3;
    // opaque into the window surface (0x54e150 also copies index 0), index 0 only becomes transparent when the window is placed
    formats::Rgba win{w, h, std::vector<uint8_t>(size_t(w) * size_t(h) * 4, 0)};
    auto cell = [&](int cx, int cy, int dx, int dy) {
        for (int y = std::max(0, dy); y < std::min(h, dy + ch); ++y)
            for (int x = std::max(0, dx); x < std::min(w, dx + cw); ++x)
                std::memcpy(&win.data[(size_t(y) * size_t(w) + size_t(x)) * 4], &g->data[(size_t(cy * ch + y - dy) * size_t(g->width) + size_t(cx * cw + x - dx)) * 4], 4);
    };
    for (int x = 0; x < w; x += cw) for (int y = 0; y < h; y += ch) cell(1, 1, x, y);
    for (int x = 0; x < w; x += cw) { cell(1, 0, x, 0); cell(1, 2, x, h - ch); }
    for (int y = 0; y < h; y += ch) { cell(0, 1, 0, y); cell(2, 1, w - cw, y); }
    cell(0, 0, 0, 0); cell(2, 0, w - cw, 0); cell(0, 2, 0, h - ch); cell(2, 2, w - cw, h - ch);
    if (external_chars_.any() && f.width == 640 && f.height == 480 && g->width == 48 && g->height == 48) {   // alternative rendering: line and background as colours
        auto at = [&](int x, int y) { const uint8_t* p = &g->data[(size_t(y) * 48 + size_t(x)) * 4]; return formats::Rgb{p[0], p[1], p[2]}; };
        text_[0].add_window(f, {0, x0, y0, w, {}, at(5, 24), h, at(24, 24), {}, {}, 0}, win);
        return;
    }
    blit_rgba(f, &win, 0, 0, w, h, x0, y0);
}

// 0x40abf0: window (0, 1), 640 wide, height lines · (font height 100 + 1) + 4, background table 0 [0]; frame 0x44c8d0: 1 px in [0x253f],
// corners 2 x 2 each with [0x108f] (outer/inner) and [0x1cfa] (neighbours); lines through 0x544840 at (5, 2 + i · line height), width 0x276, white [0x7fff]
void Engine::draw_info(formats::Rgba& f) const {
    if (draw_info_panel(f)) return;
    const int lh = font_height(100) + 1;
    const int x0 = 0, y0 = 1, w = 640, h = int(info_lines_.size()) * lh + 4;
    draw_window_frame(f, x0, y0, w, h);
    for (size_t i = 0; i < info_lines_.size(); ++i) draw_text(f, 100, x0 + 5, y0 + 2 + int(i) * lh, info_lines_[i].text, hud_rgb(31, 31, 31));
}

// alternative display: panel with the messages wrapped again so that it stays between the instruments at the sides;
// at the bottom where the speed display has moved up
bool Engine::draw_info_panel(formats::Rgba& f) const {
    if (external_chars_.none() || !external_images_.count(TextRun::kInfo)) return false;
    constexpr int kPadX = 10, kPadY = 6, kWidest = 535;
    const bool hud = external_.active, low = hud && external_view_ && external_view_->clear_low;
    const int view = external_.wide ? external_.overlay.width : 640;
    const int w = hud ? std::min(kWidest, view - 2 * (low ? 176 : 114)) : kWidest;   // free of the ship display (bottom left) or the radar (top right)
    std::vector<std::string> messages, rows;
    for (const InfoLine& l : info_lines_) {
        if (l.more && !messages.empty()) messages.back() += " " + l.text;
        else messages.push_back(l.text);
    }
    int widest = 0;
    for (const std::string& m : messages)
        for (std::string& r : wrap_text(m, w - 2 * kPadX, [&](const std::string& t) { return text_width(100, t); })) {
            widest = std::max(widest, text_width(100, r));
            rows.push_back(std::move(r));
        }
    const int lh = font_height(100) + 2, bw = widest + 2 * kPadX, h = int(rows.size()) * lh - 2 + 2 * kPadY;
    const int x0 = (f.width - bw) / 2, y0 = low ? f.height - kHudMargin - h : hud ? kHudMargin : 4;
    if (!note_image(f, TextRun::kInfo, nullptr, x0, y0, bw, h, {x0, y0, bw, h})) return false;
    for (size_t i = 0; i < rows.size(); ++i) draw_text(f, 100, x0 + kPadX, y0 + kPadY + int(i) * lh, rows[i], hud_rgb(31, 31, 31));
    return true;
}

// window 0x543d00 with background table 0 [0] and frame 0x44c8d0: 1 px in [0x253f], corners 2 x 2 each with [0x108f] (outer/inner) and [0x1cfa] (neighbours)
void Engine::draw_window_frame(formats::Rgba& f, int x0, int y0, int w, int h) const {
    const formats::Rgb bg = hud_rgb(0, 0, 0), edge = hud_rgb(9, 9, 31), dark = hud_rgb(4, 4, 15), mid = hud_rgb(7, 7, 26);
    auto put = [&](int x, int y, formats::Rgb c) {
        x += x0; y += y0;
        if (x < 0 || y < 0 || x >= f.width || y >= f.height) return;
        uint8_t* d = &f.data[(size_t(y) * size_t(f.width) + size_t(x)) * 4]; d[0] = c.r; d[1] = c.g; d[2] = c.b; d[3] = 255;
    };
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) put(x, y, (y == 0 || y == h - 1 || x == 0 || x == w - 1) ? edge : bg);
    for (auto [cx, cy, sx, sy] : {std::array<int, 4>{0, 0, 1, 1}, {w - 1, 0, -1, 1}, {0, h - 1, 1, -1}}) {   // checkerboard 2 x 2
        put(cx, cy, dark); put(cx + sx, cy + sy, dark); put(cx + sx, cy, mid); put(cx, cy + sy, mid);
    }
    for (int y : {h - 2, h - 1}) { put(w - 1, y, dark); put(w - 2, y, mid); }   // bottom right both lines equal (0x44c9cb–0x44c9e1)
}

} // namespace sfa::engine
