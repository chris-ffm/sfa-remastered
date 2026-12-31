// End credits (credits roll 0x405780) and the end of the credits for the script
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/textlayout.hpp"
#include "render/text.hpp"
#include <cctype>

namespace sfa::engine {

void Engine::credits_script_end() {
    if (!credits_on_) return;
    credits_on_ = false;
    script::Script* s = credits_script_;
    credits_script_ = nullptr;
    if (s) s->block(false);
}

// credits roll (0x405780): CREDITS.TXT line by line, lines "@fon:n#clr:r,g,b#jfy:ctr@Text" (font, colour 0..31, alignment), "@hld:n@" at the end; pictures
// from CREDITS.LST in shuffled order (0x4067c0). Line spacing = font height + 2 (0x406084).
void Engine::load_credits() {
    credits_loaded_ = true;
    credit_lines_.clear(); credit_pics_.clear();
    auto split = [](const std::vector<uint8_t>& raw) {
        std::vector<std::string> out;
        std::string cur;
        for (uint8_t c : raw) { if (c == '\n') { if (!cur.empty() && cur.back() == '\r') cur.pop_back(); out.push_back(cur); cur.clear(); } else if (c != 0x1a) cur += char(c); }
        if (!cur.empty()) out.push_back(cur);
        return out;
    };
    CreditLine style;   // features stay in effect until a mark changes them (0x405fb0 carries them from line to line)
    for (const std::string& line : split(read_rel("gfx/credits/credits.txt"))) {
        int hold = 0;
        std::string text = line;
        if (!text.empty() && text[0] == '@') {
            const size_t end = text.find('@', 1);
            if (end != std::string::npos) {
                const std::string codes = text.substr(1, end - 1);
                text = text.substr(end + 1);
                size_t pos = 0;
                while (pos <= codes.size()) {
                    size_t h = codes.find('#', pos);
                    if (h == std::string::npos) h = codes.size();
                    const std::string c = codes.substr(pos, h - pos);
                    pos = h + 1;
                    if (c.rfind("fon:", 0) == 0) style.font = std::atoi(c.c_str() + 4);                                   // 0x40654a: 0x550840(atoi)
                    else if (c.rfind("clr:", 0) == 0) std::sscanf(c.c_str() + 4, "%d,%d,%d", &style.r, &style.g, &style.b);   // 0x406519
                    else if (c.rfind("jfy:", 0) == 0) style.align = c.substr(4) == "rgt" ? 2 : c.substr(4) == "ctr" ? 1 : 0;   // 0x40656e
                    else if (c.rfind("hld:", 0) == 0) hold = std::atoi(c.c_str() + 4);                                     // 0x4065bf
                }
            }
        }
        CreditLine l = style;
        l.hold = hold;
        l.text = text;
        credit_lines_.push_back(l);
    }
    for (const std::string& n : split(read_rel("gfx/credits/credits.lst"))) {
        std::string t = n;
        for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (t.size() > 4 && t.substr(t.size() - 4) == ".pcx") credit_pics_.push_back("credits/" + t.substr(0, t.size() - 4));
    }
    uint32_t seed = 12345;   // shuffle as 0x4067c0 (random number 0x596f40); the sequence of the original cannot be reproduced
    for (size_t i = credit_pics_.size(); i > 1; --i) { seed = seed * 1103515245u + 12345u; std::swap(credit_pics_[i - 1], credit_pics_[(seed >> 16) % i]); }
}

// One pass of the credits roll loop (0x405780). Every picture pass (0x405a78) starts with a copy of the cross fade state (p = 0,
// counted 0) and fades the destination in through 0x405f50, 3000 pixels per pass ([+0xc] = 0xbb8) on the path p = (p + 0x48583) mod (640 · 480).
// Destination: the next picture from CREDITS.LST; if the @hld deadline is set, black (table 0 [0], 0x405a8a–0x405adf). Done (0x405c13): index + 1
// with wrap around; then check now > deadline → fade out (0x405c34–0x405c48); with a deadline the next pass at once (0x405cb4), otherwise stand for
// 3000 ms (ECX of the caller 0x44e14c). Fade out (0x405d2c–0x405e49): fresh copy, destination black, the text keeps running; then the end.
// Escape (0x4067b0 = 0x1b) and "all lines out at the top" (0x405fb0 = 1) also lead into the fade out. The working picture starts black (0x4057b5).
// The number of passes per second is not limited in the original (machine dependent); the port takes the rate of the minimum machine (kPassUs).
// scrolling (0x405fb0, 0x40609a–0x4060d0): d = (now − last) · 30 / 1000 (speed [+0x34] = 0x1e, 0x4058e8), y −= d,
// last += 1000 · d / 30 (integer). Start: y = picture height − 1 (0x40589f), last = start time (0x4058cc).
void Engine::credits_frame(bool abort) {
    constexpr int kW = 640, kH = 480, kStride = 0x48583, kPerFrame = 3000, kHoldMs = 3000, kSpeed = 30;
    constexpr uint32_t kPassUs = 25000;
    const formats::Rgb black = hud_rgb(0, 0, 0);
    if (credits_screen_.width != kW) {
        credits_screen_.width = kW; credits_screen_.height = kH;
        credits_screen_.data.assign(size_t(kW) * kH * 4, 255);
        for (size_t i = 0; i < credits_screen_.data.size(); i += 4) { credits_screen_.data[i] = black.r; credits_screen_.data[i + 1] = black.g; credits_screen_.data[i + 2] = black.b; }
        credits_pic_ = 0; credits_pos_ = 0; credits_done_ = 0; credits_hold_ = false; credits_black_ = false; credits_phase_ = 0;
        credits_y_ = kH - 1; credits_last_ = now_; credits_end_ = 0;
        credits_pass_t_ = now_; credits_pass_acc_ = 0;
        // window (0x4057c7 → 0x554590), then shuffle the picture list (0x405867 → 0x4067c0): for i = 0 … n−1 swap with rand() % n
        window_created();
        credits_order_.resize(credit_pics_.size());
        for (size_t i = 0; i < credits_order_.size(); ++i) credits_order_[i] = int(i);
        for (size_t i = 0; i < credits_order_.size(); ++i) std::swap(credits_order_[i], credits_order_[size_t(crt_rand()) % credits_order_.size()]);
        // music: base group 1 if the third argument < 5 (0x40579c; 0x44e140 passes 1), otherwise 5; start with the argument (0x405a5d → 0x453810),
        // first change 90 000 ms after the start (0x40592e)
        credits_song_ = 1; credits_base_ = credits_song_ < 5 ? 1 : 5;
        music_.start(credits_song_);
        credits_music_at_ = now_ + 90000; credits_vol_ = -1;
    }
    if (credits_phase_ == 2) return;
    // fade out (0x405d80–0x405da3): step = volume · 3000 / (640 · 480), integer
    auto fade_out = [&]() {
        credits_phase_ = 1; credits_hold_ = false; credits_pos_ = 0; credits_done_ = 0;
        credits_vol_ = opts_.music_volume & 0xffff; credits_vol_step_ = credits_vol_ * kPerFrame / (kW * kH);
    };
    if (credits_phase_ == 0 && abort) fade_out();
    if (credits_phase_ == 0 && credits_hold_ && now_ >= credits_hold_until_) {   // next pass
        credits_hold_ = false; credits_pos_ = 0; credits_done_ = 0; credits_black_ = credits_end_ != 0;
    }
    // passes of this frame: the original runs unthrottled (measured under Wine 3.636 ms per pass, gdb 2026-11-17).
    // Assumption (approved 2026-11-17): rate of the minimum machine from README.TXT (Pentium 90, PCI graphics). Per pass the original copies
    // the whole working picture (640 · 480 · 2 = 614 400 bytes, rep movs 0x405b64) into the locked surface (0x556030) and shows it (0x5554d0);
    // at the then usual about 25 MB/s into video memory that is about 25 ms. 103 passes per picture → about 2.6 s of cross fade.
    if (credits_hold_) { credits_pass_t_ = now_; credits_pass_acc_ = 0; }
    credits_pass_acc_ += (now_ - credits_pass_t_) * 1000u;
    credits_pass_t_ = now_;
    for (; credits_pass_acc_ >= kPassUs && !credits_hold_ && credits_phase_ != 2; credits_pass_acc_ -= kPassUs) {
        const bool to_black = credits_phase_ == 1 || credits_black_;
        const formats::Rgba* pic = to_black || credit_pics_.empty() ? nullptr : gfx_rgba(credit_pics_[size_t(credits_order_[size_t(credits_pic_)])], false);
        for (int n = 0; n < kPerFrame && credits_done_ < kW * kH; ++n) {
            const int x = credits_pos_ % kW, y = credits_pos_ / kW;
            uint8_t* d = &credits_screen_.data[size_t(credits_pos_) * 4];
            if (pic && x < pic->width && y < pic->height) {
                const uint8_t* sp = &pic->data[(size_t(y) * size_t(pic->width) + size_t(x)) * 4];
                d[0] = sp[0]; d[1] = sp[1]; d[2] = sp[2];
            } else { d[0] = black.r; d[1] = black.g; d[2] = black.b; }
            credits_pos_ += kStride;
            if (credits_pos_ >= kW * kH) credits_pos_ -= kW * kH;
            ++credits_done_;
        }
        if (credits_done_ >= kW * kH) {
            if (credits_phase_ == 1) { credits_phase_ = 2; music_.halt(); credits_vol_ = -1; }   // 0x405e4b: music off, volume back (0x405e54)
            else {
                if (!credit_pics_.empty()) credits_pic_ = (credits_pic_ + 1) % int(credit_pics_.size());
                if (credits_end_ != 0 && now_ > credits_end_) fade_out();
                else if (now_ > credits_music_at_) {   // 0x405c4e–0x405caf: change, the next 30 000 ms after the last picture deadline
                    credits_music_at_ = credits_hold_until_ + 30000;
                    const int d = credits_base_ - credits_song_;
                    credits_song_ = d == 0 ? credits_base_ + 2 : d == -1 ? credits_base_ + 3 : d == -3 ? credits_base_ + 2 : credits_base_ + 1;
                    music_.want(credits_song_);   // 0x453d80
                }
                if (credits_phase_ == 1) {}                                          // the fade out starts with the next frame
                else if (credits_end_ != 0) { credits_pos_ = 0; credits_done_ = 0; credits_black_ = true; }   // 0x405cbd
                else { credits_hold_ = true; credits_hold_until_ = now_ + kHoldMs; credits_pass_acc_ = 0; }
            }
        } else if (credits_phase_ == 1) {   // 0x405e15–0x405e23: after every non-final pass volume − step
            credits_vol_ = int(uint16_t(credits_vol_ - credits_vol_step_));
        }
    }
    // evaluate lines as 0x405fb0 (marks before the position check): @hld sets the deadline now + n ms as soon as the line is reached (0x4065bf)
    int ly = credits_y_;
    for (const CreditLine& l : credit_lines_) {
        if (l.hold > 0 && credits_end_ == 0) credits_end_ = now_ + uint32_t(l.hold);
        if (ly >= kH) break;
        ly += font_height(l.font) + 2;
    }
    if (credits_end_ == 0) {   // 0x406093: with a deadline the text no longer scrolls
        const uint32_t dt = now_ - credits_last_;
        const int d = int(uint64_t(dt) * kSpeed / 1000);
        credits_y_ -= d;
        credits_last_ += uint32_t(1000 * d / kSpeed);
    }
    int total = 0;
    for (const CreditLine& l : credit_lines_) total += font_height(l.font) + 2;
    if (credits_phase_ == 0 && credits_y_ + total <= 0) fade_out();   // 0x4060d3: all lines out at the top
}

void Engine::draw_credits(formats::Rgba& img) const {
    if (!credits_loaded_ || !font_loaded_) return;
    if (credits_screen_.width == 640 && credits_screen_.height == 480)
        for (size_t i = 0; i < size_t(640) * 480; ++i) {
            img.data[i * 4] = credits_screen_.data[i * 4];
            img.data[i * 4 + 1] = credits_screen_.data[i * 4 + 1];
            img.data[i * 4 + 2] = credits_screen_.data[i * 4 + 2];
        }
    int y = credits_y_;   // 0x405fb0: lines from the first visible one; 0x4060f0: completely above (y + height + 2 ≤ 0) not drawn, from y ≥ window height on done
    for (const CreditLine& l : credit_lines_) {
        const int fh = font_height(l.font);
        if (y >= 480) break;
        if (y + fh + 2 > 0 && !l.text.empty()) draw_credit_text(img, l, 0, y, 640, l.align, l.text);
        y += fh + 2;
    }
}

// 0x4060f0 (x, y, width, colour, mode): "|" splits into left aligned / right aligned, "^" into right / left, "~" into centre / centre, half the width each
// (rest from x + width / 2, split further); without a separator: text width + 2 (0x40630a), mode 1 x += (width − text width − 2) / 2, mode 2 x += width − text width − 2
void Engine::draw_credit_text(formats::Rgba& img, const CreditLine& l, int x, int y, int w, int mode, std::string t) const {
    for (;;) {
        size_t p;
        int left, right;
        if ((p = t.find('|')) != std::string::npos) { left = 0; right = 2; }
        else if ((p = t.find('^')) != std::string::npos) { left = 2; right = 0; }
        else if ((p = t.find('~')) != std::string::npos) { left = 1; right = 1; }
        else break;
        if (p > 0) draw_credit_text(img, l, x, y, w / 2, left, t.substr(0, p));
        t = t.substr(p + 1);
        if (t.empty()) return;
        mode = right; w /= 2; x += w;
    }
    const int tw = text_width(l.font, t) + 2;
    if (mode == 1) x += (w - tw) / 2;
    else if (mode == 2) x += w - tw;
    draw_text(img, l.font, x, y, t, hud_rgb(l.r, l.g, l.b));   // colour table 0 at (r, g, b) (0x40603b)
}

// end: after the fade out (0x405e47 → 0x405e4b)
bool Engine::credits_finished() const { return credits_screen_.width != 0 && credits_phase_ == 2; }

} // namespace sfa::engine
