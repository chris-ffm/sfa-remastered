#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

#include "symbol_renderer.hpp"
#include "backlight.hpp"
#include "palette23.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace sfa::remaster {

namespace {
struct Outline { const char* name; const short* data; size_t size; float x0, y0, x1, y1; };   // data: per outline point count, then x, y in 1/32
#include "symbols.inc"
constexpr int kMaskSize = 1024, kMargin = 4;

const char* kVs = R"(#version 330 core
uniform vec4 box;       // box of the mask, symbol measure
uniform vec4 pose;      // cosine/sine of the rotation in the picture plane and around the vertical axis
uniform vec4 spot;      // origin (original points), scale, position in front of the centre
uniform float reach;    // half width for the perspective
uniform vec4 place;
out vec2 at;                          // symbol measure
noperspective out vec2 screen;        // original points
void main() {
    at = mix(box.xy, box.zw, vec2(gl_VertexID & 1, gl_VertexID >> 1));
    vec2 p = vec2(at.x * pose.x - at.y * pose.y, at.x * pose.y + at.y * pose.x);
    vec3 v = vec3(p.x * pose.z - spot.w * pose.w, p.y, p.x * pose.w + spot.w * pose.z);   // z towards the viewer; the right side comes to the front
    float w = 1.0 - 0.22 * v.z / reach;
    screen = spot.xy + v.xy * spot.z / w;
    vec2 q = place.xy + screen * place.zw;
    gl_Position = vec4((q.x * 2.0 - 1.0) * w, (1.0 - q.y * 2.0) * w, 0.0, w);
})";
// common to front side and side walls: visible part, covering, colour with light
const char* kPaint = R"(in vec2 at;
noperspective in vec2 screen;
out vec4 color;
uniform vec4 clip;
uniform vec3 color0;
uniform vec3 color1;
uniform vec3 color2;
uniform vec2 from;
uniform vec2 to;
uniform float alpha;
uniform float number;
uniform sampler2D cover;
void check() {
    if (any(lessThan(screen, clip.xy)) || any(greaterThanEqual(screen, clip.xy + clip.zw))) discard;
    if (number > 0.0) {
        vec2 c = texelFetch(cover, clamp(ivec2(floor(screen)), ivec2(0), textureSize(cover, 0) - 1), 0).rg * 255.0;
        if (c.r + c.g * 256.0 > number - 0.5) discard;
    }
}
vec4 paint(float a) {
    vec2 axis = to - from;
    float t = clamp(dot(at - from, axis) / dot(axis, axis), 0.0, 1.0);
    vec3 c = t < 0.3 ? mix(color0, color1, t / 0.3) : mix(color1, color2, (t - 0.3) / 0.7);
    return vec4(in_room(backlit(ui23(c), screen)) * a, a);
})";
const char* kFs = R"(uniform vec4 box;
uniform sampler2D mask;
void main() {
    vec2 uv = (at - box.xy) / (box.zw - box.xy), dx = dFdx(uv), dy = dFdy(uv);
    check();
    float a = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 o = (vec2(i & 3, i >> 2) - 1.5) * 0.25;
        a += textureGrad(mask, uv + dx * o.x + dy * o.y, dx * 0.25, dy * 0.25).r;
    }
    a *= alpha / 16.0;
    if (a <= 0.002) discard;
    color = paint(a);
})";

// side walls: the same projection as kVs, from geometry
const char* kWallVs = R"(#version 330 core
layout(location = 0) in vec3 corner;   // symbol measure, side
uniform vec4 pose;
uniform vec4 spot;      // w = half thickness
uniform float reach;
uniform vec4 place;
out vec2 at;
noperspective out vec2 screen;
void main() {
    at = corner.xy;
    vec2 p = vec2(at.x * pose.x - at.y * pose.y, at.x * pose.y + at.y * pose.x);
    float z = corner.z * spot.w;
    vec3 v = vec3(p.x * pose.z - z * pose.w, p.y, p.x * pose.w + z * pose.z);
    float w = 1.0 - 0.22 * v.z / reach;
    screen = spot.xy + v.xy * spot.z / w;
    vec2 q = place.xy + screen * place.zw;
    gl_Position = vec4((q.x * 2.0 - 1.0) * w, (1.0 - q.y * 2.0) * w, clamp(-v.z / (4.0 * reach), -0.9, 0.9) * w, w);
})";
const char* kWallFs = "void main() { check(); color = paint(alpha); }";
// the finished walls into the window
const char* kLayVs = R"(#version 330 core
void main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0, 0.0, 1.0); })";
const char* kLayFs = R"(#version 330 core
out vec4 color;
uniform sampler2D walls;
uniform vec2 corner;
void main() { color = texelFetch(walls, ivec2(gl_FragCoord.xy - corner), 0); })";
}

std::vector<std::array<float, 3>> symbol_walls(const SymbolOutline& outline) {
    std::vector<std::array<float, 3>> out;
    for (const auto& c : outline.contours)
        for (size_t i = 0; i < c.size(); ++i) {
            const auto &a = c[i], &b = c[(i + 1) % c.size()];
            if (a == b) continue;
            for (const auto& [p, side] : {std::pair{a, -1.f}, {b, -1.f}, {a, 1.f}, {a, 1.f}, {b, -1.f}, {b, 1.f}}) out.push_back({p[0], p[1], side});
        }
    return out;
}

SymbolOutline symbol_outline(const std::string& name) {
    SymbolOutline out;
    for (const Outline& o : kOutlines) {
        if (name != o.name) continue;
        out.box = {o.x0, o.y0, o.x1, o.y1};
        for (size_t i = 0; i < o.size;) {
            const int n = o.data[i++];
            auto& c = out.contours.emplace_back();
            for (int k = 0; k < n; ++k, i += 2) c.push_back({float(o.data[i]) / 32.f, float(o.data[i + 1]) / 32.f});
        }
    }
    return out;
}

bool SymbolRenderer::init(std::string& err) {
    const std::string paint = std::string("#version 330 core\n") + kBacklightDirect + kBacklight + kPalette + kPaint;
    prog_ = gl::program(kVs, (paint + kFs).c_str(), err);
    if (prog_) wall_prog_ = gl::program(kWallVs, (paint + kWallFs).c_str(), err);
    if (wall_prog_) lay_prog_ = gl::program(kLayVs, kLayFs, err);
    if (!lay_prog_) return false;
    gl::UseProgram(lay_prog_);
    gl::Uniform1i(gl::location(lay_prog_, "walls"), 0);
    for (const GLuint p : {prog_, wall_prog_}) {
        gl::UseProgram(p);
        gl::Uniform1i(gl::location(p, "mask"), 0);
        gl::Uniform1i(gl::location(p, "cover"), 1);
    }
    gl::GenVertexArrays(1, &empty_vao_);
    return true;
}

void SymbolRenderer::set_console(float number, float gain, bool palette) {
    palette_ = palette;
    for (const GLuint p : {prog_, wall_prog_}) {
        gl::UseProgram(p);
        gl::Uniform1f(gl::location(p, "backlight"), number);
        gl::Uniform1f(gl::location(p, "backlight_gain"), gain);
    }
}

void SymbolRenderer::set_tone(float dim, float red) {
    for (const GLuint p : {prog_, wall_prog_}) {
        gl::UseProgram(p);
        gl::Uniform2f(gl::location(p, "alert_tone"), dim, red);
    }
}

bool SymbolRenderer::begin_walls(int w, int h) {
    if (!fbo_) {
        for (GLuint* f : {&fbo_, &flat_fbo_}) gl::GenFramebuffers(1, f);
        for (GLuint* r : {&color_, &depth_}) gl::GenRenderbuffers(1, r);
        gl::GenTextures(1, &flat_);
    }
    if (w > target_w_ || h > target_h_) {
        target_w_ = std::max(w, target_w_); target_h_ = std::max(h, target_h_);
        GLint most = 0;
        gl::GetIntegerv(GL_MAX_SAMPLES, &most);
        const GLsizei samples = std::min(most, 8);
        gl::BindRenderbuffer(GL_RENDERBUFFER, color_);
        gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, target_w_, target_h_);
        gl::BindRenderbuffer(GL_RENDERBUFFER, depth_);
        gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, target_w_, target_h_);
        gl::BindTexture(GL_TEXTURE_2D, flat_);
        gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, target_w_, target_h_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_NEAREST);
        gl::BindFramebuffer(GL_FRAMEBUFFER, flat_fbo_);
        gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, flat_, 0);
        gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    }
    gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
    return gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

const SymbolRenderer::Mask& SymbolRenderer::mask(const std::string& name) {
    const auto [it, fresh] = masks_.try_emplace(name);
    Mask& m = it->second;
    if (!fresh) return m;
    const SymbolOutline o = symbol_outline(name);
    if (o.contours.empty()) return m;
    const float bw = o.box[2] - o.box[0], bh = o.box[3] - o.box[1], k = float(kMaskSize - 2 * kMargin) / std::max(bw, bh);
    const int w = int(std::ceil(bw * k)) + 2 * kMargin, h = int(std::ceil(bh * k)) + 2 * kMargin;
    std::vector<stbtt_vertex> v;
    for (const auto& c : o.contours)
        for (size_t i = 0; i <= c.size(); ++i) {
            stbtt_vertex q{};
            q.x = short(std::lround(c[i % c.size()][0] * 32.f)); q.y = short(std::lround(c[i % c.size()][1] * 32.f));
            q.type = i ? STBTT_vline : STBTT_vmove;
            v.push_back(q);
        }
    std::vector<uint8_t> px(size_t(w) * size_t(h));
    stbtt__bitmap bm{w, h, w, px.data()};
    stbtt_Rasterize(&bm, 0.35f, v.data(), int(v.size()), k / 32.f, k / 32.f, float(kMargin) - o.box[0] * k, float(kMargin) - o.box[1] * k, 0, 0, 0, nullptr);
    m.box = {o.box[0] - float(kMargin) / k, o.box[1] - float(kMargin) / k, o.box[0] + float(w - kMargin) / k, o.box[1] + float(h - kMargin) / k};
    gl::GenTextures(1, &m.tex);
    gl::BindTexture(GL_TEXTURE_2D, m.tex);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, px.data());
    gl::GenerateMipmap(GL_TEXTURE_2D);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    const auto walls = symbol_walls(o);
    m.wall_count = int(walls.size());
    gl::GenVertexArrays(1, &m.walls);
    gl::GenBuffers(1, &m.wall_data);
    gl::BindVertexArray(m.walls);
    gl::BindBuffer(GL_ARRAY_BUFFER, m.wall_data);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(walls.size() * sizeof(walls[0])), walls.data(), GL_STATIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(walls[0]), nullptr);
    return m;
}

void SymbolRenderer::draw_one(const VectorSymbol& s, const Place& pl, const std::array<std::array<float, 3>, 3>& color) {
    gl::ActiveTexture(GL_TEXTURE0);
    const Mask& m = mask(s.name);
    if (!m.tex) return;
    const double rad = 3.14159265358979 / 180, cr = std::cos(s.roll * rad), sr = std::sin(s.roll * rad), ct = std::cos(s.turn * rad), st = std::sin(s.turn * rad);
    // f: brightness, z: position in front of the centre
    const auto prepare = [&](GLuint prog, double f, double z) {
        gl::UseProgram(prog);
        const auto loc = [&](const char* n) { return gl::location(prog, n); };
        gl::Uniform4f(loc("box"), m.box[0], m.box[1], m.box[2], m.box[3]);
        gl::Uniform4f(loc("pose"), float(cr), float(sr), float(ct), float(st));
        gl::Uniform1f(loc("reach"), s.reach > 0 ? float(s.reach) : std::max(m.box[2], m.box[3]));
        gl::Uniform4f(loc("place"), pl.x0, pl.y0, pl.kx, pl.ky);
        gl::Uniform4f(loc("clip"), pl.clip[0], pl.clip[1], pl.clip[2], pl.clip[3]);
        gl::Uniform1f(loc("number"), pl.number);
        gl::Uniform2f(loc("from"), s.from[0], s.from[1]);
        gl::Uniform2f(loc("to"), s.to[0], s.to[1]);
        gl::Uniform1f(loc("alpha"), float(s.alpha));
        gl::Uniform1f(loc("palette"), palette_ && !s.own_colors ? 1.f : 0.f);
        gl::Uniform4f(loc("spot"), pl.ox + float(s.x), pl.oy + float(s.y), float(s.scale), float(z));
        for (size_t i = 0; const char* n : {"color0", "color1", "color2"}) { const auto& c = color[i++]; gl::Uniform3f(loc(n), c[0] * float(f), c[1] * float(f), c[2] * float(f)); }
    };
    // the front side darkens when turned away, the back side more; the walls are darker still
    const double face = s.turn == 0 ? 1 : ct >= 0 ? .62 + .38 * ct : .62 - .16 * ct;
    if (s.depth > 0 && m.wall_count > 0) {
        // visible part of the window in pixels, from the bottom
        const auto px = [](double v, int n) { return int(std::clamp(v * n, 0.0, double(n))); };
        const int x0 = px(double(pl.x0) + double(pl.clip[0]) * double(pl.kx), win_w_), x1 = std::min(px(double(pl.x0) + double(pl.clip[0] + pl.clip[2]) * double(pl.kx), win_w_) + 1, win_w_);
        const int y0 = px(1 - double(pl.y0) - double(pl.clip[1] + pl.clip[3]) * double(pl.ky), win_h_), y1 = std::min(px(1 - double(pl.y0) - double(pl.clip[1]) * double(pl.ky), win_h_) + 1, win_h_);
        const int w = x1 - x0, h = y1 - y0;
        if (w <= 0 || h <= 0) return;
        if (begin_walls(w, h)) {
            gl::Disable(GL_BLEND);
            gl::Enable(GL_DEPTH_TEST);
            gl::DepthFunc(GL_LEQUAL);
            gl::DepthMask(GL_TRUE);
            gl::ClearColor(0, 0, 0, 0);
            gl::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            gl::Viewport(-x0, -y0, win_w_, win_h_);   // the same picture as in the window, of which only this part exists
            prepare(wall_prog_, .5 + .15 * std::abs(st), s.depth);
            gl::BindVertexArray(m.walls);
            gl::DrawArrays(GL_TRIANGLES, 0, m.wall_count);
            gl::Disable(GL_DEPTH_TEST);
            gl::Enable(GL_BLEND);
            gl::BindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
            gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, flat_fbo_);
            gl::BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
            gl::Viewport(x0, y0, w, h);
            gl::UseProgram(lay_prog_);
            gl::Uniform2f(gl::location(lay_prog_, "corner"), float(x0), float(y0));
            gl::BindTexture(GL_TEXTURE_2D, flat_);
            gl::BindVertexArray(empty_vao_);
            gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl::Viewport(0, 0, win_w_, win_h_);
    }
    prepare(prog_, face, s.depth > 0 ? s.depth * (ct >= 0 ? 1 : -1) : s.z);
    gl::BindTexture(GL_TEXTURE_2D, m.tex);
    gl::BindVertexArray(empty_vao_);
    gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

} // namespace sfa::remaster
