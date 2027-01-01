#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

#include "text_renderer.hpp"
#include "asteroid.hpp"
#include "frame_bench.hpp"
#include "console_view.hpp"
#include "backlight.hpp"
#include "palette23.hpp"
#include "engine/crash.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::remaster {

namespace {
const unsigned char kBold[] = {
#include "sfa_michroma_bold.inc"
};
constexpr int kAtlas = 2048;
constexpr int kSub = 4;   // subdivisions of a pixel for the horizontal position

// measures of the original fonts in original points: cap height (from the coverage of the "H"), baseline below the top of the text, width in percent
struct Face { int id; double cap, base; int stretch; };
constexpr Face kFaces[] = {{8, 6.0, 7, 80}, {100, 5.7, 8, 100}, {101, 6.8, 8, 100}, {102, 8.0, 10, 100}, {103, 9.4, 12, 100}, {104, 12.0, 15, 100}};
const Face& face(int id) {
    for (const Face& f : kFaces) if (f.id == id) return f;
    return kFaces[1];
}

// characters of the game → Unicode: Windows-1252 0x80–0x9f, 0x18/0x19 = arrows, 0 = none
constexpr int kHigh[32] = {0x20ac, 0, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17d, 0,
                           0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0, 0x17e, 0x178};
int unicode(unsigned char ch) { return ch == 0x18 ? 0x2191 : ch == 0x19 ? 0x2193 : ch < 0x20 ? 0 : ch >= 0x80 && ch < 0xa0 ? kHigh[ch - 0x80] : ch; }

const char* kVs = R"(#version 330 core
layout(location = 0) in vec4 pos;    // window 0..1 (from the top), atlas in texels
layout(location = 1) in vec3 tint;
layout(location = 2) in vec3 place;  // original picture in points, number of the text
out vec2 uv;
out vec3 col;
out vec2 at;
flat out float number;
void main() {
    uv = pos.zw; col = tint; at = place.xy; number = place.z;
    gl_Position = vec4(pos.x * 2.0 - 1.0, 1.0 - pos.y * 2.0, 0.0, 1.0);
})";
const char* kFs = R"(in vec2 uv;
in vec3 col;
in vec2 at;
flat in float number;
out vec4 color;
uniform sampler2D atlas;
uniform sampler2D cover;   // per point of the original picture: texts up to this number are covered (low, high)
void main() {
    ivec2 p = ivec2(floor(at));
    if (all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, textureSize(cover, 0)))) {
        vec2 c = texelFetch(cover, p, 0).rg * 255.0;
        if (c.r + c.g * 256.0 > number - 0.5) discard;
    }
    float a = texelFetch(atlas, ivec2(floor(uv)), 0).r;
    color = vec4(in_room(backlit(ui23(col), at)) * a, a);
})";

// dialog window after dlg3x3.gfx: two lines in one colour, between them a transparent gap, inside the background. Measures in original points,
// computed back from the edge smoothing of the template (mean deviation 0.7 %): margins 0 / 1.83 / 4 / inside (7.83 left, 5.83 top and
// right, 7.83 bottom), corner radii 12 / 10.5 / 8.2 / 4.8 (inside top right 6.7).
const char* kWindowVs = R"(#version 330 core
uniform vec4 box;     // window position in the original picture: x, y, width, height
uniform vec4 place;   // original picture in the program window: origin and scale in 0..1
out vec2 at;
void main() {
    at = vec2(gl_VertexID & 1, gl_VertexID >> 1) * box.zw;
    vec2 p = place.xy + (box.xy + at) * place.zw;
    gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
})";
const char* kWindowFs = R"(#version 330 core
in vec2 at;
out vec4 color;
uniform vec4 box;
uniform vec3 line;
uniform vec3 fill;
uniform float number;
uniform float scale;       // pixels per original point
uniform sampler2D cover;
// coverage of a rounded rectangle with the margins left, top, right, bottom
float inside(vec4 edge, float r, float r_top_right) {
    vec2 lo = edge.xy, hi = box.zw - edge.zw, mid = (lo + hi) * 0.5;
    if (at.x > mid.x && at.y < mid.y) r = r_top_right;
    vec2 q = abs(at - mid) - (hi - lo) * 0.5 + r;
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    return clamp(0.5 - d * scale, 0.0, 1.0);
}
void main() {
    vec2 c = texelFetch(cover, clamp(ivec2(floor(box.xy + at)), ivec2(0), textureSize(cover, 0) - 1), 0).rg * 255.0;
    if (c.r + c.g * 256.0 > number - 0.5) discard;
    float outer = inside(vec4(0.0), 12.0, 12.0) - inside(vec4(1.83), 10.5, 10.5);
    float body = inside(vec4(4.0), 8.2, 8.2), ground = inside(vec4(7.83, 5.83, 5.83, 7.83), 4.8, 6.7);
    color = vec4(line * (outer + body - ground) + fill * ground, outer + body);
})";

// shape of a graphic (VectorShape) through its distance to the edge
const char* kShapeVs = R"(uniform vec4 clip;     // visible box in the original picture
uniform vec4 place;
uniform vec2 origin;   // origin of the graphic in the original picture
out vec2 at;
out vec2 screen;
void main() {
    screen = clip.xy + vec2(gl_VertexID & 1, gl_VertexID >> 1) * clip.zw;
    at = screen - origin;
    gl_Position = console_place(screen, place);
})";
const char* kShapeFs = R"(in vec2 at;
in vec2 screen;
out vec4 color;
uniform int kind;          // 0 polygon, 1 polyline, 2 ellipse ring, 3 box, 4 tick scale
uniform int count;
uniform vec2 points[32];
uniform float width;
uniform vec4 color0;
uniform vec4 color1;
uniform vec2 from;
uniform vec2 to;
uniform float number;
uniform float scale;
uniform sampler2D cover;
float ellipse(vec2 p, vec2 r) {
    if (r.x <= 0.0 || r.y <= 0.0) return 1e6;
    float f = length(p / r), g = length(p / (r * r));
    return g < 1e-6 ? -min(r.x, r.y) : (f - 1.0) * f / g;
}
float rounded_box(vec2 p) {   // open sides: push the wall far out, then cut off at the edge
    vec2 lo = points[0], hi = points[1], cut = vec2(-1e6);
    vec4 r = vec4(points[2], points[3]);
    vec2 corner[4] = vec2[4](vec2(lo.x, lo.y) + r.x, vec2(hi.x - r.y, lo.y + r.y), hi - r.z, vec2(lo.x + r.w, hi.y - r.w));
    vec2 way[4] = vec2[4](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    int open = int(points[4].x + 0.5);
    if ((open & 1) != 0) { cut.y = max(cut.y, lo.y - p.y); lo.y -= 1000.0; }
    if ((open & 2) != 0) { cut.x = max(cut.x, p.x - hi.x); hi.x += 1000.0; }
    if ((open & 4) != 0) { cut.y = max(cut.y, p.y - hi.y); hi.y += 1000.0; }
    if ((open & 8) != 0) { cut.x = max(cut.x, lo.x - p.x); lo.x -= 1000.0; }
    vec2 q = abs(p - (lo + hi) * 0.5) - (hi - lo) * 0.5;
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0);
    for (int i = 0; i < 4; ++i) {   // in the corner square the circular arc counts
        vec2 w = (p - corner[i]) * way[i];
        if (r[i] > 0.0 && w.x > 0.0 && w.y > 0.0) d = max(d, length(w) - r[i]);
    }
    if (width > 0.0) d = max(d, -d - width);
    return max(d, max(cut.x, cut.y));
}
float ticks(vec2 p) {   // next tick of the scale
    vec2 top = points[0], end = points[1];
    float n = points[2].x, i = round(clamp((p.y - top.y) / (end.y - top.y) * n, 0.0, n));
    float len = mod(i, points[3].y) < 0.5 ? points[5].x : mod(i, points[3].x) < 0.5 ? points[4].y : points[4].x;
    float x = points[2].y > 1.5 ? abs(p.x - top.x) : top.x - p.x;
    vec2 q = abs(vec2(x - end.x - len * 0.5, p.y - mix(top.y, end.y, i / n))) - vec2(len, width) * 0.5;
    return max(q.x, q.y);
}
void main() {
    ivec2 cell = ivec2(floor(screen));
    if (all(greaterThanEqual(cell, ivec2(0))) && all(lessThan(cell, textureSize(cover, 0)))) {
        vec2 c = texelFetch(cover, cell, 0).rg * 255.0;
        if (c.r + c.g * 256.0 > number - 0.5) discard;
    }
    float d;
    if (kind == 4) {
        d = ticks(at);
    } else if (kind == 3) {
        d = rounded_box(at);
    } else if (kind == 2) {
        d = max(ellipse(at - points[0], points[1]), -ellipse(at - points[0], points[2]));
    } else {
        float best = 1e12, side = 1.0;
        for (int i = kind == 1 ? 1 : 0; i < count; ++i) {
            vec2 a = points[i], b = points[i == 0 ? count - 1 : i - 1], e = b - a, w = at - a;
            vec2 q = w - e * clamp(dot(w, e) / max(dot(e, e), 1e-9), 0.0, 1.0);
            best = min(best, dot(q, q));
            bvec3 s = bvec3(at.y >= a.y, at.y < b.y, e.x * w.y > e.y * w.x);
            if (all(s) || all(not(s))) side = -side;
        }
        d = kind == 1 ? sqrt(best) - width * 0.5 : side * sqrt(best);
    }
    vec2 axis = to - from;
    vec4 c = mix(color0, color1, clamp(dot(at - from, axis) / dot(axis, axis), 0.0, 1.0));
    float a = c.a * clamp(0.5 - d * scale, 0.0, 1.0);
    if (a <= 0.0) discard;
    color = vec4(in_room(backlit(ui23(c.rgb), screen)) * a, a);
})";

// colour after fade and gamma
float level(const formats::Rgba& ramp, formats::Rgb c, int k) { return float(ramp.data[size_t((k == 0 ? c.r : k == 1 ? c.g : c.b) >> 2) * 4 + size_t(k)]) / 255.f; }
}

struct TextRenderer::Font {
    stbtt_fontinfo info{};
    double cap = 1;
    double advance(unsigned char ch) const {   // in cap heights
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&info, unicode(ch), &adv, &lsb);
        return adv / cap;
    }
};

TextRenderer::TextRenderer() = default;
TextRenderer::~TextRenderer() { delete font_; }

bool TextRenderer::init(std::string& err) {
    font_ = new Font;
    if (!stbtt_InitFont(&font_->info, kBold, 0)) { err = "font not readable"; return false; }
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointBox(&font_->info, 'H', &x0, &y0, &x1, &y1);
    font_->cap = y1;
    prog_ = gl::program(kVs, (std::string("#version 330 core\n") + kBacklightMap + kBacklight + kPalette + kFs).c_str(), err);
    if (!prog_) return false;
    window_prog_ = gl::program(kWindowVs, kWindowFs, err);
    if (!window_prog_) return false;
    gl::UseProgram(window_prog_);
    gl::Uniform1i(gl::location(window_prog_, "cover"), 1);
    if (!symbols_.init(err) || !wires_.init(err) || !plans_.init(err) || !globes_.init(err)) return false;
    shape_prog_ = gl::program((std::string("#version 330 core\n") + kConsoleGlsl + kShapeVs).c_str(), (std::string("#version 330 core\n") + kBacklightMap + kBacklight + kPalette + kShapeFs).c_str(), err);
    if (!shape_prog_) return false;
    backlight_program(shape_prog_);
    gl::Uniform1i(gl::location(shape_prog_, "cover"), 1);
    backlight_program(prog_);
    gl::Uniform1i(gl::location(prog_, "atlas"), 0);
    gl::Uniform1i(gl::location(prog_, "cover"), 1);
    gl::GenVertexArrays(1, &vao_);
    gl::GenBuffers(1, &vbo_);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    const int sizes[3] = {4, 3, 3};
    for (int i = 0, at = 0; i < 3; at += sizes[i++]) {
        gl::EnableVertexAttribArray(GLuint(i));
        gl::VertexAttribPointer(GLuint(i), sizes[i], GL_FLOAT, GL_FALSE, 10 * sizeof(float), reinterpret_cast<const void*>(size_t(at) * sizeof(float)));
    }
    gl::BindVertexArray(0);
    for (GLuint* t : {&atlas_tex_, &cover_tex_}) {
        gl::GenTextures(1, t);
        gl::BindTexture(GL_TEXTURE_2D, *t);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return true;
}

std::bitset<256> TextRenderer::chars() const {
    std::bitset<256> out;
    for (int c = 0; c < 256; ++c) if (const int u = unicode(static_cast<unsigned char>(c)); u && stbtt_FindGlyphIndex(&font_->info, u)) out.set(size_t(c));
    return out;
}

const TextRenderer::Glyph& TextRenderer::glyph(double cap, unsigned char ch, int sub, int stretch) {
    const auto [it, fresh] = glyphs_.try_emplace({int(std::lround(cap * 1000)), ch, sub, stretch});
    Glyph& g = it->second;
    if (!fresh) return g;
    const float sy = float(cap * scale_ / font_->cap), sx = sy * float(stretch) / 100.0f, shift = float(sub) / float(kSub);
    int x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBoxSubpixel(&font_->info, unicode(ch), sx, sy, shift, 0, &g.dx, &g.dy, &x1, &y1);
    g.w = x1 - g.dx; g.h = y1 - g.dy;
    if (g.w <= 0 || g.h <= 0) { g.w = g.h = 0; return g; }
    if (pen_x_ + g.w > kAtlas) { pen_x_ = 0; pen_y_ += row_h_ + 1; row_h_ = 0; }
    if (g.w > kAtlas || pen_y_ + g.h > kAtlas) { g.w = g.h = 0; return g; }   // atlas full: draw() creates it anew in the next frame
    g.x = pen_x_; g.y = pen_y_;
    stbtt_MakeCodepointBitmapSubpixel(&font_->info, &atlas_[size_t(g.y) * kAtlas + size_t(g.x)], g.w, g.h, kAtlas, sx, sy, shift, 0, unicode(ch));
    pen_x_ += g.w + 1;
    row_h_ = std::max(row_h_, g.h);
    dirty_ = true;
    return g;
}

void TextRenderer::draw_shape_list(const std::vector<VectorShape>& shapes, const formats::Rgba& ramp, const std::array<float, 4>& clip, const std::array<float, 2>& origin, float scale) {
    const auto loc = [&](const char* name) { return gl::location(shape_prog_, name); };
    const GLint kind = loc("kind"), count = loc("count"), points = loc("points"), width = loc("width"), c0 = loc("color0"), c1 = loc("color1"), from = loc("from"), to = loc("to"), box = loc("clip");
    for (const VectorShape& s : shapes) {
        const size_t m = std::min(s.points.size(), VectorShape::kMaxPoints);
        gl::Uniform1i(kind, int(s.kind));
        gl::Uniform1i(count, int(m));
        gl::Uniform2fv(points, GLsizei(m), s.points[0].data());
        gl::Uniform1f(width, s.width);
        gl::Uniform4f(c0, level(ramp, s.color[0], 0), level(ramp, s.color[0], 1), level(ramp, s.color[0], 2), s.alpha[0]);
        gl::Uniform4f(c1, level(ramp, s.color[1], 0), level(ramp, s.color[1], 1), level(ramp, s.color[1], 2), s.alpha[1]);
        gl::Uniform2f(from, s.from[0], s.from[1]);
        gl::Uniform2f(to, s.to[0], s.to[1]);
        // only the area of the shape instead of the whole graphic: otherwise every line of the radar costs its full area
        std::array<float, 2> lo{clip[0], clip[1]}, hi{clip[0] + clip[2], clip[1] + clip[3]};
        if (s.kind != VectorShape::Scale && m > 0) {
            const float edge = s.width / 2 + 1 / scale + 1;
            for (size_t k = 0; k < 2; ++k) {
                float a = s.points[0][k], b = a;
                if (s.kind == VectorShape::Ring) { a -= s.points[1][k]; b += s.points[1][k]; }
                else for (size_t i = 1; i < (s.kind == VectorShape::Box ? 2 : m); ++i) { a = std::min(a, s.points[i][k]); b = std::max(b, s.points[i][k]); }
                lo[k] = std::max(lo[k], origin[k] + a - edge);
                hi[k] = std::min(hi[k], origin[k] + b + edge);
            }
            if (lo[0] >= hi[0] || lo[1] >= hi[1]) continue;
        }
        const auto part = [&](float x0, float y0, float x1, float y1) {
            if (x0 >= x1 || y0 >= y1) return;
            gl::Uniform4f(box, x0, y0, x1 - x0, y1 - y0);
            gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        };
        if (s.kind == VectorShape::Box && s.width > 0 && m >= 4) {   // frame: only its four sides, the inside stays empty
            const float side = std::max({s.width, s.points[2][0], s.points[2][1], s.points[3][0], s.points[3][1]}) + 1 / scale + 1;
            const float x0 = std::clamp(origin[0] + s.points[0][0] + side, lo[0], hi[0]), y0 = std::clamp(origin[1] + s.points[0][1] + side, lo[1], hi[1]);
            const float x1 = std::clamp(origin[0] + s.points[1][0] - side, x0, hi[0]), y1 = std::clamp(origin[1] + s.points[1][1] - side, y0, hi[1]);
            part(lo[0], lo[1], hi[0], y0);
            part(lo[0], y1, hi[0], hi[1]);
            part(lo[0], y0, x0, y1);
            part(x1, y0, hi[0], y1);
        } else part(lo[0], lo[1], hi[0], hi[1]);
    }
}

// asteroid as in GFX/RDR01AST: all edges of the side facing the viewer, turned by angle around the vertical axis, in a square of side size
static std::vector<render::OutlineEdge> rock_net(const formats::Lwo& m, float angle, float size, formats::Rgb color) {
    if (m.points.empty()) return {};
    using P = std::array<float, 3>;
    P lo = m.points[0], hi = lo;
    for (const auto& p : m.points) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
    const float c = std::cos(angle), s = std::sin(angle), ct = std::cos(.35f), st = std::sin(.35f);
    std::vector<P> at;
    float reach = 1e-6f;   // over all directions, so that the size does not pulsate while turning
    for (const auto& p : m.points) {
        const P q{p[0] - (lo[0] + hi[0]) / 2, p[1] - (lo[1] + hi[1]) / 2, p[2] - (lo[2] + hi[2]) / 2};
        reach = std::max(reach, std::hypot(q[0], q[1], q[2]));
        const float x = c * q[0] + s * q[2], z = c * q[2] - s * q[0];
        at.push_back({x, ct * q[1] - st * z, st * q[1] + ct * z});   // z towards the viewer
    }
    const float k = size * .48f / reach;
    std::map<std::pair<size_t, size_t>, float> edges;   // brightness: the more the face is turned to the viewer
    for (const auto& poly : m.polys) {
        const size_t n = poly.verts.size();
        if (n < 3) continue;
        P normal{}, mid{};
        for (size_t i = 0; i < n; ++i) {
            const P &a = at[poly.verts[i]], &b = at[poly.verts[(i + 1) % n]];
            for (size_t d = 0; d < 3; ++d) { normal[d] += a[(d + 1) % 3] * b[(d + 2) % 3] - a[(d + 2) % 3] * b[(d + 1) % 3]; mid[d] += a[d]; }
        }
        const float len = std::hypot(normal[0], normal[1], normal[2]), out = normal[0] * mid[0] + normal[1] * mid[1] + normal[2] * mid[2];
        const float facing = len > 0 ? (out < 0 ? -normal[2] : normal[2]) / len : 0;
        if (facing <= 0) continue;
        for (size_t i = 0; i < n; ++i) {
            const size_t v = poly.verts[i], w = poly.verts[(i + 1) % n];
            float& l = edges[{std::min(v, w), std::max(v, w)}];
            l = std::max(l, .35f + .55f * facing);
        }
    }
    std::vector<render::OutlineEdge> net;
    for (const auto& [e, l] : edges) {
        const std::array<uint8_t, 3> tone{uint8_t(float(color.r) * l), uint8_t(float(color.g) * l), uint8_t(float(color.b) * l)};
        net.push_back({size / 2 + at[e.first][0] * k, size / 2 - at[e.first][1] * k, size / 2 + at[e.second][0] * k, size / 2 - at[e.second][1] * k, 0, tone, tone});
    }
    return net;
}

// windows and graphics in the order of the game (radar rings at the bottom, in the original they leave the radar disc free); the texts follow
// after that, the covering map hides what is covered
void TextRenderer::draw_shapes(const engine::TextLayer& layer, const std::vector<VectorGraphic>& graphics, const formats::Rgba& ramp, const Place& pl) {
    const float px = float(pl.x0 / pl.win_w), py = float(pl.y0 / pl.win_h), sx = float(pl.kx / pl.win_w), sy = float(pl.ky / pl.win_h);
    const bool console = console_visible(layer);
    for (const bool rings : {true, false})
        for (size_t n = 0; n < layer.runs.size(); ++n) {
            const engine::TextRun& r = layer.runs[n];
            if (r.height <= 0 || rings != (r.image == engine::TextRun::kRing)) continue;
            const auto flat = [&] { const ConsoleScreen* s = console ? console_screen(r) : nullptr; return gl_matrix(s ? console_projection(*s) : kFlat); };
            if (r.image == engine::TextRun::kGlobe) {
                globes_.draw(r, {px, py, sx, sy}, float(pl.ky), float(n + 1), tone_, flat(), [&](formats::Rgb c, int k) { return level(ramp, c, k); });
                gl::BindVertexArray(vao_);
                continue;
            }
            if (r.image == engine::TextRun::kRock) {
                if (!r.plan || !r.plan->ship) continue;
                const formats::Lwo& model = r.plan->ship->model;
                if (rock_.points != model.points) { rock_.points = model.points; rock_.mesh = rock_mesh(model, 420).mesh; }   // rock as outside, coarser
                engine::TextRun net = r;
                net.edges = std::make_shared<std::vector<render::OutlineEdge>>(rock_net(rock_.mesh, float(r.ms % 60000u) / 60000.f * 6.2831853f, float(r.width), r.color));
                wires_.draw(net, {px, py, sx, sy}, float(pl.ky), float(n + 1), flat(), [&](formats::Rgb c, int k) { return level(ramp, c, k); });
                gl::BindVertexArray(vao_);
                continue;
            }
            if (r.image == engine::TextRun::kShip) {
                if (!r.plan || !r.plan->ship) continue;
                const PlanRenderer::Symbol& symbol = plans_.symbol(*r.plan->ship);
                const float size = .94f * float(std::max(r.width, r.height));
                for (const auto* part : {&symbol.hull, &symbol.lines}) {
                    auto edges = std::make_shared<std::vector<render::OutlineEdge>>(*part);
                    for (auto& e : *edges) {
                        e.x0 = float(r.width) / 2 + e.x0 * size; e.x1 = float(r.width) / 2 + e.x1 * size;
                        e.y0 = float(r.height) / 2 + e.y0 * size; e.y1 = float(r.height) / 2 + e.y1 * size;
                        for (auto* c : {&e.c0, &e.c1}) *c = {uint8_t((*c)[0] * r.color.r / 255), uint8_t((*c)[1] * r.color.g / 255), uint8_t((*c)[2] * r.color.b / 255)};
                    }
                    engine::TextRun net = r;
                    if (part == &symbol.hull) { net.image = engine::TextRun::kDots; net.phase = symbol.stripe * size; }
                    net.edges = std::move(edges);
                    wires_.draw(net, {px, py, sx, sy}, float(pl.ky), float(n + 1), flat(), [&](formats::Rgb c, int k) { return level(ramp, c, k); });
                }
                gl::BindVertexArray(vao_);
                continue;
            }
            if (r.edges) {
                wires_.draw(r, {px, py, sx, sy}, float(pl.ky), float(n + 1), flat(), [&](formats::Rgb c, int k) { return level(ramp, c, k); });
                gl::BindVertexArray(vao_);
                continue;
            }
            if (r.plan) {
                plans_.draw(r, {px, py, sx, sy}, float(pl.ky), float(n + 1), tone_, flat(), [&](formats::Rgb c, int k) { return level(ramp, c, k); });
                gl::BindVertexArray(vao_);
                continue;
            }
            const GLuint prog = r.image.empty() ? window_prog_ : shape_prog_;
            const auto loc = [&](const char* name) { return gl::location(prog, name); };
            gl::UseProgram(prog);
            gl::Uniform4f(loc("place"), px, py, sx, sy);
            gl::Uniform1f(loc("scale"), float(pl.ky));
            gl::Uniform1f(loc("number"), float(n + 1));
            if (r.image.empty()) {
                gl::Uniform4f(loc("box"), float(r.x), float(r.y), float(r.width), float(r.height));
                gl::Uniform3f(loc("line"), float(r.color.r) / 255.f, float(r.color.g) / 255.f, float(r.color.b) / 255.f);
                gl::Uniform3f(loc("fill"), float(r.fill.r) / 255.f, float(r.fill.g) / 255.f, float(r.fill.b) / 255.f);
                gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                continue;
            }
            const ConsoleScreen* s = console ? console_screen(r) : nullptr;
            gl::UniformMatrix3fv(loc("warp"), 1, GL_FALSE, gl_matrix(s ? console_projection(*s) : kFlat).data());
            const float e = graphics[n].bleed;
            gl::Uniform2f(loc("origin"), float(r.x), float(r.y));
            const bool outside = r.image == engine::TextRun::kTarget || r.image == engine::TextRun::kImpulse || r.image == engine::TextRun::kWeapons;   // lies in the space picture, not in the room: without alarm light
            if (outside) gl::Uniform2f(loc("alert_tone"), 0, 0);
            draw_shape_list(graphics[n].shapes, ramp, {float(r.clip.x) - e, float(r.clip.y) - e, float(r.clip.w) + 2 * e, float(r.clip.h) + 2 * e}, {float(r.x), float(r.y)}, float(pl.ky));
            if (outside) { gl::UseProgram(prog); gl::Uniform2f(loc("alert_tone"), tone_[0], tone_[1]); }
            symbols_.draw(graphics[n].symbols, {px, py, sx, sy, {float(r.clip.x) - e, float(r.clip.y) - e, float(r.clip.w) + 2 * e, float(r.clip.h) + 2 * e}, float(r.x), float(r.y), float(n + 1)},
                          [&](formats::Rgb c, int k) { return level(ramp, c, k); });
            gl::BindVertexArray(vao_);
        }
}

void TextRenderer::add_line(const std::string& text, double cap, int stretch, double x, double baseline, double width, formats::Rgb color, size_t number, const Place& pl) {
    double natural = 0;
    for (const char c : text) natural += font_->advance(static_cast<unsigned char>(c));
    // if the original font runs narrower, the font becomes narrower instead of pushing the characters into each other
    if (!stretch) stretch = std::max(1, int(width / (natural * cap) * 100));
    while (stretch > 50 && natural * cap * stretch / 100.0 > width) stretch -= 2;
    const double em = cap * stretch / 100.0;                                      // original points per cap height, horizontal
    const double gap = (width - natural * em) / double(text.size());              // rest evenly onto the characters
    double pen = pl.x0 + (x + gap / 2) * pl.kx;
    const int base = int(std::lround(pl.y0)) + int(std::lround(baseline * pl.ky));
    for (const char c : text) {
        const auto ch = static_cast<unsigned char>(c);
        const int at = int(std::floor(pen * kSub + 0.5)), px = at >= 0 ? at / kSub : -((-at + kSub - 1) / kSub);
        const Glyph& g = glyph(cap, ch, at - px * kSub, stretch);
        pen += (font_->advance(ch) * em + gap) * pl.kx;
        if (!g.w) continue;
        const double x0 = px + g.dx, y0 = base + g.dy;
        for (const int corner : {0, 1, 2, 2, 1, 3}) {
            const int cx = corner & 1 ? g.w : 0, cy = corner & 2 ? g.h : 0;
            const double vx = x0 + cx, vy = y0 + cy;
            const double v[10] = {vx / pl.win_w, vy / pl.win_h, double(g.x + cx), double(g.y + cy), color.r / 255.0, color.g / 255.0, color.b / 255.0,
                                  (vx - pl.x0) / pl.kx, (vy - pl.y0) / pl.ky, double(number)};
            for (const double e : v) verts_.push_back(float(e));
        }
    }
}

Touch TextRenderer::touch(const engine::TextRun& r, const std::string& name, bool pressed, bool wide) {
    const bool handle = name == "chiq.gfx" || name == "dcchick.gfx" || name == "slider#thumb";   // grip moves horizontally: one entry per line
    const auto [it, fresh] = feedback_.try_emplace(name + "@" + (handle ? "" : std::to_string(r.x)) + "," + std::to_string(r.y));
    Feedback& f = it->second;
    const bool over = pointer_.on && pointer_.wide == wide && r.phase == 0 && pointer_.x >= r.clip.x && pointer_.x < r.clip.x + r.clip.w && pointer_.y >= r.clip.y && pointer_.y < r.clip.y + r.clip.h;
    const double dt = double(r.ms - f.ms);
    if (fresh || dt > 1000) f.touch = {over ? 1.0 : 0.0, pressed ? 1.0 : 0.0};   // page built anew
    else {
        f.touch.hover = over ? std::min(1.0, f.touch.hover + dt / 100) : std::max(0.0, f.touch.hover - dt / 160);
        f.touch.press = pressed ? 1.0 : std::max(0.0, f.touch.press - dt / 200);
    }
    f.ms = r.ms;
    return f.touch;
}

void TextRenderer::set_scale(double scale) {
    if (scale == scale_ && pen_y_ <= kAtlas * 7 / 8) return;
    scale_ = scale;
    glyphs_.clear();
    atlas_.assign(size_t(kAtlas) * kAtlas, 0);
    pen_x_ = pen_y_ = row_h_ = 0;
}

void TextRenderer::draw_corner(const std::string& text, bool fit, int win_w, int win_h) {
    if (text.empty()) return;
    if (fit || scale_ <= 0) set_scale(double(win_h) / 480);
    constexpr double kCap = 6, kEdge = 5;
    constexpr size_t kAbove = 1u << 20;   // number: no window covers it
    double width = 0;
    for (const char c : text) width += font_->advance(static_cast<unsigned char>(c)) * kCap;
    const Place pl{0, 0, scale_, scale_, win_w, win_h};
    const double x = win_w / scale_ - kEdge - width, base = win_h / scale_ - kEdge;
    verts_.clear();
    add_line(text, kCap, 100, x + .8, base + .8, width, {0, 0, 0}, kAbove, pl);   // shadow, readable on bright pictures
    add_line(text, kCap, 100, x, base, width, {255, 255, 255}, kAbove, pl);
    gl::ActiveTexture(GL_TEXTURE1);
    gl::BindTexture(GL_TEXTURE_2D, cover_tex_);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, atlas_tex_);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (dirty_) gl::TexImage2D(GL_TEXTURE_2D, 0, GL_R8, kAtlas, kAtlas, 0, GL_RED, GL_UNSIGNED_BYTE, atlas_.data());
    dirty_ = false;
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl::BindVertexArray(vao_);
    gl::UseProgram(prog_);
    for (const char* off : {"backlight", "palette"}) gl::Uniform1f(gl::location(prog_, off), 0);   // draw sets them anew
    gl::Uniform2f(gl::location(prog_, "alert_tone"), 0, 0);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts_.size() * sizeof(float)), verts_.data(), GL_STREAM_DRAW);
    gl::DrawArrays(GL_TRIANGLES, 0, GLsizei(verts_.size() / 10));
    gl::BindVertexArray(0);
    gl::Disable(GL_BLEND);
}

void TextRenderer::draw(const engine::TextLayer& layer, const formats::Rgba& ramp, const Rect& dst, int win_w, int win_h) {
    if (layer.runs.empty() || layer.width <= 0 || dst.h <= 0) return;
    const FrameBench::Span span("text and graphics");
    const Place pl{double(dst.x), double(dst.y), double(dst.w) / double(layer.width), double(dst.h) / double(layer.height), win_w, win_h};
    set_scale(pl.ky);
    verts_.clear();
    // line on a field of the double console: position and scale follow the projection, the characters stay upright and sharp
    const bool console = console_visible(layer);
    const auto line = [&](const engine::TextRun& r, const std::string& text, double cap, int stretch, double x, double base, double width, formats::Rgb c, size_t number) {
        if (const ConsoleScreen* s = console ? console_screen(r) : nullptr) {
            const Projection m = console_projection(*s);
            const auto a = project(m, x, base), b = project(m, x + width, base);
            cap *= (b[0] - a[0]) / width; x = a[0]; base = a[1]; width = b[0] - a[0];
        }
        add_line(text, cap, stretch, x, base, width, c, number, pl);
    };
    std::vector<VectorGraphic> graphics(layer.runs.size());
    for (size_t n = 0; n < layer.runs.size(); ++n) {
        const engine::TextRun& r = layer.runs[n];
        if (!r.image.empty()) {
            bool pressed = false;
            const std::string button = button_name(r.image, pressed);
            graphics[n] = r.image == engine::TextRun::kTarget ? target_marker(r.target, r.width, r.height)
                        : r.blips ? radar_blips(*r.blips)
                        : r.image == engine::TextRun::kZone ? radar_zone(r.zone, r.width, r.height, r.ms)
                        : r.image == engine::TextRun::kBanks ? bank_display(*r.weapons, r.width, r.height)
                        : r.weapons ? weapon_display(*r.weapons, r.width, r.height)
                        : r.image == engine::TextRun::kImpulse ? impulse_display(r.impulse, r.text, r.width)
                        : button.empty() ? vector_graphic(!german_ && (r.image == "mainmenu.gfx" || r.image == "logo.gfx@screen") ? r.image + "#en" : r.image, r.width, r.height, r.color, r.ms, r.phase)
                                         : vector_graphic(button, r.width, r.height, r.color, r.ms, 0, touch(r, button, pressed, layer.width != 640));
            for (const VectorText& t : graphics[n].texts) {
                const uint8_t* q = ramp.data.data();
                const formats::Rgb c{q[size_t(t.color.r >> 2) * 4], q[size_t(t.color.g >> 2) * 4 + 1], q[size_t(t.color.b >> 2) * 4 + 2]};
                double width = t.width, x = t.x;
                if (width <= 0) {
                    for (const char ch : t.text) width += font_->advance(static_cast<unsigned char>(ch)) * t.cap;
                    x -= width / 2;
                }
                line(r, t.text, t.cap, t.width > 0 ? 0 : 100, r.x + x, r.y + t.base, width, c, n + 1);
            }
        } else if (!r.text.empty()) {
            const Face& f = face(r.font);
            std::string text = r.text;
            double x = r.x, width = r.width;
            if (text.starts_with("MMX(tm)")) {   // version line of the main menu: version of the remaster behind it, right aligned as before, at most as wide as the field
                const auto natural = [&] { double w = 0; for (const char c : text) w += font_->advance(static_cast<unsigned char>(c)); return w; };
                const double before = natural();
                text += "  SFA Remastered v" + engine::release_version();
                width = std::min(351.0, width * natural() / before);
                x += r.width - width;
            }
            double base = r.y + f.base;
            if (r.clip.w > 0) {   // label centred in its field, at least 4 points of air at the sides
                width = std::min(width, double(r.clip.w - 8));
                x = r.clip.x + (r.clip.w - width) / 2;
                base = r.clip.y + (r.clip.h + f.cap) / 2;
            }
            line(r, text, f.cap, f.stretch, x, base, width, r.color, n + 1);
        }
    }
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::ActiveTexture(GL_TEXTURE1);
    gl::BindTexture(GL_TEXTURE_2D, cover_tex_);
    if (cover_ != layer.cover || cover_width_ != layer.width) {   // mostly unchanged
        cover_ = layer.cover; cover_width_ = layer.width;
        std::vector<uint8_t> cover(cover_.size() * 2);
        for (size_t i = 0; i < cover_.size(); ++i) { cover[i * 2] = uint8_t(cover_[i]); cover[i * 2 + 1] = uint8_t(cover_[i] >> 8); }
        gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RG8, layer.width, layer.height, 0, GL_RG, GL_UNSIGNED_BYTE, cover.data());
    }
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, atlas_tex_);
    if (dirty_) gl::TexImage2D(GL_TEXTURE_2D, 0, GL_R8, kAtlas, kAtlas, 0, GL_RED, GL_UNSIGNED_BYTE, atlas_.data());
    dirty_ = false;
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl::BindVertexArray(vao_);
    float light = 0;   // console with backlighting: its frames are the first graphic in the layer
    bool recolor = false;
    for (const engine::TextRun& r : layer.runs) { if (light == 0) light = console_backlight(r.image); recolor = recolor || ui_palette(r.image); }
    bind_backlight(light);
    for (const GLuint prog : {prog_, shape_prog_}) { gl::UseProgram(prog); gl::Uniform1f(gl::location(prog, "backlight"), light); gl::Uniform1f(gl::location(prog, "backlight_gain"), console_gain_); gl::Uniform1f(gl::location(prog, "palette"), recolor ? 1.f : 0.f); }
    for (const GLuint prog : {prog_, shape_prog_, wires_.program()}) { gl::UseProgram(prog); gl::Uniform2f(gl::location(prog, "alert_tone"), tone_[0], tone_[1]); }
    symbols_.set_window(win_w, win_h);
    symbols_.set_tone(tone_[0], tone_[1]);
    symbols_.set_console(light, console_gain_, recolor);
    wires_.set_palette(recolor);
    draw_shapes(layer, graphics, ramp, pl);
    symbols_.set_console(0, 0, false);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, atlas_tex_);
    gl::UseProgram(prog_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts_.size() * sizeof(float)), verts_.data(), GL_STREAM_DRAW);
    gl::DrawArrays(GL_TRIANGLES, 0, GLsizei(verts_.size() / 10));
    gl::BindVertexArray(0);
    gl::Disable(GL_BLEND);
}

void TextRenderer::draw_pointer(const VectorGraphic& graphic, double x, double y, int width, const formats::Rgba& ramp, const Rect& dst, int win_w, int win_h) {
    symbols_.set_window(win_w, win_h);
    symbols_.set_tone(0, 0);
    const float sx = float(dst.w) / float(width) / float(win_w), sy = float(dst.h) / 480.f / float(win_h), px = float(dst.x) / float(win_w), py = float(dst.y) / float(win_h);
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl::BindVertexArray(vao_);
    const SymbolRenderer::Place place{px, py, sx, sy, {0, 0, float(width), 480}, float(x), float(y), 0};
    symbols_.draw(graphic.symbols, place, [&](formats::Rgb c, int k) { return level(ramp, c, k); });
    gl::BindVertexArray(0);
    gl::Disable(GL_BLEND);
}

} // namespace sfa::remaster
