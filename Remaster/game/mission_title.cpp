#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

#include "mission_title.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sfa::remaster {

namespace {
const unsigned char kFont[] = {
#include "montalban_bold.inc"
};

// fractions, measured on the film font: cap height on the picture height, largest width on the picture width, word spacing on the space of the font,
// reduction of the tracking and radius of the glow on the cap height
constexpr double kCap = .056, kWidest = .86, kSpace = .55, kTight = -.02, kGlow = .16;

const char* kVs = R"(#version 330 core
uniform vec4 box;   // window 0..1, from the top
out vec2 uv;
void main() {
    uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    vec2 p = box.xy + uv * box.zw;
    gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
})";
// colours measured from the film picture: letters 24/118/188, rim dark violet blue
const char* kFs = R"(#version 330 core
in vec2 uv;
uniform sampler2D ink;    // r letters, g blurred
uniform float black, show;
uniform bool text;
out vec4 color;
void main() {
    if (!text) { color = vec4(0.0, 0.0, 0.0, black); return; }
    vec2 t = texture(ink, uv).rg;
    float halo = min(1.0, t.g * 1.5) * 0.75;
    color = vec4(mix(vec3(0.03, 0.05, 0.27) * halo, vec3(0.094, 0.463, 0.737), t.r), max(t.r, halo)) * show;
})";

int upper(unsigned char ch) {   // Windows-1252; ß becomes SS before
    if (ch >= 'a' && ch <= 'z') return ch - 32;
    if (ch >= 0xe0 && ch != 0xf7 && ch != 0xff) return ch - 32;
    return ch >= 0x91 && ch <= 0x92 ? 0x2019 : ch;
}

void blur(std::vector<float>& a, int w, int h, int r) {   // box filter, three passes per direction
    std::vector<float> line;
    const auto run = [&](size_t start, size_t step, int n) {
        line.assign(size_t(n), 0);
        float sum = 0;
        for (int i = -r; i < n; ++i) {
            if (i + r < n) sum += a[start + size_t(i + r) * step];
            if (i - r - 1 >= 0) sum -= a[start + size_t(i - r - 1) * step];
            if (i >= 0) line[size_t(i)] = sum / float(2 * r + 1);
        }
        for (int i = 0; i < n; ++i) a[start + size_t(i) * step] = line[size_t(i)];
    };
    for (int k = 0; k < 3; ++k) {
        for (int y = 0; y < h; ++y) run(size_t(y) * size_t(w), 1, w);
        for (int x = 0; x < w; ++x) run(size_t(x), size_t(w), h);
    }
}
}

bool MissionTitle::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) return false;
    gl::GenVertexArrays(1, &vao_);
    gl::GenTextures(1, &tex_);
    gl::BindTexture(GL_TEXTURE_2D, tex_);
    for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
    for (const GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
    return true;
}

void MissionTitle::rasterize(const std::string& text, const Rect& area) {
    text_ = text;
    height_ = area.h;
    w_ = h_ = 0;
    stbtt_fontinfo font{};
    if (!stbtt_InitFont(&font, kFont, 0)) return;
    std::vector<int> chars;
    for (const char c : text) {
        const auto ch = static_cast<unsigned char>(c);
        if (ch == 0xdf) chars.insert(chars.end(), {'S', 'S'}); else chars.push_back(upper(ch));
    }
    int x0 = 0, y0 = 0, x1 = 0, cap = 1;
    stbtt_GetCodepointBox(&font, 'H', &x0, &y0, &x1, &cap);
    const auto advance = [&](size_t i) {   // font units to the next character
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font, chars[i], &adv, &lsb);
        if (chars[i] == ' ') return adv * kSpace;
        return adv - kTight * cap + (i + 1 < chars.size() ? stbtt_GetCodepointKernAdvance(&font, chars[i], chars[i + 1]) : 0);
    };
    double units = 0;
    for (size_t i = 0; i < chars.size(); ++i) units += advance(i);
    if (units <= 0) return;
    const double px = std::min(area.h * kCap, area.w * kWidest / units * cap), scale = px / cap;   // cap height in pixels
    const int r = std::max(1, int(std::lround(px * kGlow))), pad = 3 * r + 2, above = int(px * .45);   // space for glow and accents
    const int w = int(std::ceil(units * scale)) + 2 * pad, h = int(std::ceil(px)) + 2 * (pad + above), base = pad + above + int(std::lround(px));
    std::vector<float> sharp(size_t(w) * size_t(h));
    std::vector<unsigned char> glyph;
    double pen = pad;
    for (size_t i = 0; i < chars.size(); pen += advance(i++) * scale) {
        const int at = int(std::floor(pen));
        int gx0 = 0, gy0 = 0, gx1 = 0, gy1 = 0;
        const float s = float(scale), shift = float(pen - at);
        stbtt_GetCodepointBitmapBoxSubpixel(&font, chars[i], s, s, shift, 0, &gx0, &gy0, &gx1, &gy1);
        const int gw = gx1 - gx0, gh = gy1 - gy0;
        if (gw <= 0 || gh <= 0) continue;
        glyph.assign(size_t(gw) * size_t(gh), 0);
        stbtt_MakeCodepointBitmapSubpixel(&font, glyph.data(), gw, gh, gw, s, s, shift, 0, chars[i]);
        for (int y = 0; y < gh; ++y)
            for (int x = 0; x < gw; ++x) {
                const int tx = at + gx0 + x, ty = base + gy0 + y;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                float& p = sharp[size_t(ty) * size_t(w) + size_t(tx)];
                p = std::min(1.f, p + float(glyph[size_t(y) * size_t(gw) + size_t(x)]) / 255.f);
            }
    }
    std::vector<float> soft = sharp;
    blur(soft, w, h, r);
    std::vector<uint8_t> data(size_t(w) * size_t(h) * 2);
    for (size_t i = 0; i < sharp.size(); ++i) { data[i * 2] = uint8_t(std::lround(sharp[i] * 255)); data[i * 2 + 1] = uint8_t(std::lround(std::clamp(soft[i], 0.f, 1.f) * 255)); }
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RG8, w, h, 0, GL_RG, GL_UNSIGNED_BYTE, data.data());
    w_ = w; h_ = h;
}

void MissionTitle::draw(const engine::Engine::MissionTitle& title, const Rect& area, int win_w, int win_h) {
    if (title.text.empty() && !title.loading) { last_ = kNone; return; }
    shown_ = title.ms < last_ ? 0 : shown_ + std::min(title.ms - last_, kStep);   // new title: from the beginning
    last_ = title.ms;
    if (shown_ >= kBlack + kHold + kLeave) return;
    const float t = std::clamp((float(shown_) - float(kBlack)) / float(kReveal), 0.f, 1.f);
    const float black = 1 - t * t * (3 - 2 * t), show = std::min(1.f, float(kBlack + kHold + kLeave - shown_) / float(kLeave));
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, tex_);
    if (title.text != text_ || area.h != height_) rasterize(title.text, area);
    const auto loc = [&](const char* name) { return gl::location(prog_, name); };
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl::UseProgram(prog_);
    gl::BindVertexArray(vao_);
    gl::Uniform1i(loc("ink"), 0);
    gl::Uniform1f(loc("black"), black);
    gl::Uniform1f(loc("show"), show);
    gl::Uniform1i(loc("text"), 0);
    gl::Uniform4f(loc("box"), 0, 0, 1, 1);
    if (black > 0) gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl::Uniform1i(loc("text"), 1);
    const int x = area.x + (area.w - w_) / 2, y = area.y + (area.h - h_) / 2;   // whole pixels, so that the edges stay sharp
    gl::Uniform4f(loc("box"), float(x) / float(win_w), float(y) / float(win_h), float(w_) / float(win_w), float(h_) / float(win_h));
    if (w_) gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl::BindVertexArray(0);
    gl::Disable(GL_BLEND);
}

} // namespace sfa::remaster
