// Script commands screen: windows, images, palettes, regions, keys, status bar, library
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"

namespace sfa::engine {

bool Engine::ops_screen(Script& s, const OpInfo& /*o*/, const std::string& n) {
    if (n == "createwin") {
        int h = popi(s), w = popi(s), y = popi(s), x = popi(s);
        std::string name = pops(s);
        windows_[lower(name)] = {x, y, w, h};
        return true;
    }
    if (n == "select") { current_window = lower(pops(s)); return true; }
    if (n == "mouseshape") {   // 0x427ab0: file, hotspot x, y
        const int hy = popi(s), hx = popi(s);
        set_pointer_shape(pops(s), hx, hy);
        return true;
    }
    if (n == "loadpalettetable") {
        std::string pn = pops(s);
        log_line("loadpalettetable(" + pn + ")");
        load_palette_table(pn);
        return true;
    }
    if (n == "displayraw" || n == "display") {
        std::string name = pops(s);
        log_line(n + "(" + name + ")");
        Window w = windows_.count(current_window) ? windows_[current_window] : Window{};
        show_gfx(name, n == "display", w);
        return true;
    }
    if (n == "winupdate") return true;
    if (n == "fadein" || n == "fadeout") {
        int ms = popi(s);
        // fadein 0x425860: first set the black palette 0x5f7940 (never written) (0x4258ac → 0x54e980), then black → picture palette
        // 0x5d0d98 (0x424290); fadeout 0x4258f0 → 0x424250: from the hardware palette 0x60bcd0 (0x54e860) to black
        fade_from_ = n == "fadein" ? 0.f : brightness(now_);
        fade_to_ = n == "fadein" ? 1.f : 0.f;
        fade_start_ = now_;
        fade_len_ = uint32_t(std::max(0, ms));
        if (n == "fadein") color_fade_.reset();   // the standing colour is only in the hardware palette (0x41f7a9), fadein ends on 0x5d0d98
        s.add_wait(uint32_t(std::max(0, ms)));   // the script waits until the cross fade is through
        return true;
    }
    if (n == "addkey") {   // 0x427f20: key −1 → default key 0x5f7c44/0x5f7c48, otherwise table 0x5f7140
        uint32_t proc = uint32_t(popi(s));
        int key = popi(s);
        KeyBinding b{&s, proc};
        if (key < 0) default_key_ = b; else if (key < 256) keys_[key] = b;
        return true;
    }
    if (n == "region") {
        int count = popi(s);
        int pairs = count / 2;
        std::vector<std::pair<int, int>> pts(static_cast<size_t>(pairs), std::pair<int, int>{0, 0});
        for (int i = pairs; i-- > 0;) { int y = popi(s); int x = popi(s); pts[size_t(i)] = {x, y}; }
        Region r;
        r.name = lower(pops(s));
        r.window = current_window;
        r.pts = std::move(pts);
        r.owner = &s;
        if (windows_.count(current_window)) for (auto& p : r.pts) { p.first += windows_[current_window].x; p.second += windows_[current_window].y; }
        regions_.push_back(std::move(r));
        return true;
    }
    if (n == "addregionproc") {
        int p4 = popi(s), p3 = popi(s), p2 = popi(s), p1 = popi(s);
        std::string name = lower(pops(s));
        for (auto& r : regions_) if (r.name == name) { r.proc[0] = p1; r.proc[1] = p2; r.proc[2] = p3; r.proc[3] = p4; r.owner = &s; }
        return true;
    }
    if (n == "deleteregion") { std::string name = lower(pops(s)); regions_.erase(std::remove_if(regions_.begin(), regions_.end(), [&](const Region& r) { return r.name == name; }), regions_.end()); return true; }
    if (n == "deletekey") { int k = popi(s); if (k < 0) default_key_ = {}; else if (k < 256) keys_[k] = {}; return true; }
    if (n == "unk_818e") return true;                                         // 0x424040: sets 0x5d0780 and 0x5d0778 to 1 (display switch, no counterpart in the port)
    if (n == "spacesetcolor") {
        // 0x422700: b, g, r from the stack (r pushed first), each ftol(value · 31) (0x5a60e8, truncate). All 0 → 0x538050(0),
        // otherwise 0x538050(palette index from table 0x62b6d0[r<<10 | g<<5 | b]); so index 0 switches off as well.
        // The original does not mask the levels (values above 31 read outside the table), hud_index masks to 5 bits.
        const auto v5 = [&] { return int(double(float(numd(s.pop()))) * 31.0); };   // x87: float · 31 without rounding to float
        const int b = v5(), g = v5(), r = v5();
        set_space_color(r, g, b);
        return true;
    }
    if (n == "fadefromcolor" || n == "fadetocolor") {   // (r, g, b, ms) 0x41f7e0/0x41f640: colour = ftol(fraction · 31.0f [0x5a60e8]) per channel (6 bit palette)
        const int ms = popi(s);                          // fadetocolor: palette → colour; fadefromcolor: first set the colour (0x54e980), then → palette
        const double b = numd(s.pop()), g = numd(s.pop()), r = numd(s.pop());
        auto six = [](double v) { return int(float(v) * 31.0f); };
        color_fade_ = ColorFade{six(r), six(g), six(b), n == "fadetocolor", now_, uint32_t(std::max(0, ms))};
        fade_from_ = fade_to_ = 1.f; fade_len_ = 0;      // source or target is the full picture palette 0x5d0d98 (0x41f7a9, 0x41f8xx), not the hardware palette
        s.add_wait(uint32_t(std::max(0, ms)));           // 0x424160 returns only after the fade
        return true;
    }
    if (n == "unk_8183") return true;   // 0x423cf0 → 0x43c2c0 (key.c): update the display of the script key menu (scriptkeystart/-add: code that is never called)
    if (n == "sound_b") return true;    // 0x427aa0 → 0x553580: copies the changed rectangle of the window buffer to the screen (the port redraws every frame)
    if (n == "createlib") { libraries_.insert(lower(pops(s))); return true; }   // 0x417b10 → 0x43c500: entry in the library table (name ≤ 32 characters); nothing if the name exists
    if (n == "deletelib") { libraries_.erase(lower(pops(s))); return true; }    // 0x417b90 → 0x43c890
    if (n == "setstatusbar") {   // (name, bar image, background image, x, y) Widget.c 0x5422a0: both images must be the same size; draws at 0
        const int y = popi(s), x = popi(s); const std::string back = pops(s), bar = pops(s); pops(s);
        status_bar_ = StatusBar{};
        try {
            status_bar_.bar = formats::read_pcx(load_asset("gfx", bar, ".pcx"));
            status_bar_.back = formats::read_pcx(load_asset("gfx", back, ".pcx"));
        } catch (...) { log_line("setstatusbar: picture missing"); return true; }
        if (status_bar_.bar.width != status_bar_.back.width || status_bar_.bar.height != status_bar_.back.height) { log_line("status bar dimensions not the same"); return true; }
        status_bar_.x = x; status_bar_.y = y; status_bar_.on = true;
        loading_pal_ = pal_;
        draw_status_bar(0.0);
        return true;
    }
    if (n == "updatestatusbar") {   // (name, from, to) 0x41e6d0 → 0x5421b0: level = start = ftol(from·width), end = ftol(to·width), drawn at the level
        // The bar only moves towards the end through 0x542210 (level = start + ftol((end − start)·fraction)), which the loading steps of simstart call
        // (0x4433b0: 0.55 … 0.95; world 0x5152c9 ff.: 0.25/0.5/0.75). The port loads without waiting time, the space view covers the bar at once.
        s.pop(); const double from = numd(s.pop()); pops(s);
        if (status_bar_.on) draw_status_bar(from);
        return true;
    }
    if (n == "deletestatusbar") { pops(s); status_bar_ = StatusBar{}; return true; }   // 0x542270: release the images
    if (n == "setfont") { font_id_ = popi(s); return true; }          // 0x4280e0: font 100 for the choice windows (mySayStart); the port always uses font3 for this
    return false;
}

} // namespace sfa::engine
