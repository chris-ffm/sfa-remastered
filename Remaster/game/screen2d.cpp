#include "screen2d.hpp"
#include "frame_bench.hpp"

#include "backlight.hpp"
#include "console_view.hpp"
#include "palette23.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sfa::remaster {

Rect fit_aspect(int win_w, int win_h, int num, int den) {
    Rect r;
    r.w = win_w;
    r.h = win_w * den / num;
    if (r.h > win_h) { r.h = win_h; r.w = win_h * num / den; }
    r.x = (win_w - r.w) / 2;
    r.y = (win_h - r.h) / 2;
    return r;
}

static const char* kVs = R"(#version 330 core
out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexID & 1) != 0 ? 1.0 : 0.0, (gl_VertexID & 2) != 0 ? 1.0 : 0.0);
    uv = vec2(p.x, 1.0 - p.y);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
})";

// sharp bilinear: the texel centre stays hard, only the transition over one pixel of the output is mixed.
static const char* kFs = R"(#version 330 core
in vec2 uv;
out vec4 color;
uniform sampler2D src;
uniform float scale;   // output points per texel
uniform vec2 size;
void main() {
    vec2 t = uv * size;
    vec2 base = floor(t - 0.5) + 0.5;
    vec2 f = clamp((t - base - 0.5) * scale + 0.5, 0.0, 1.0);
    color = texture(src, (base + f) / size);   // premultiplied
})";

// kept result in window resolution
static const char* kShowFs = R"(#version 330 core
out vec4 color;
uniform sampler2D src;
uniform vec2 corner;
void main() { color = texelFetch(src, ivec2(gl_FragCoord.xy - corner), 0); })";

// picture filter 1, at original resolution: smooth the colour grid of the 256 colour pictures. Only what looks the same in the blurred picture is
// averaged (edges stay), and only deviations of the size of the grid are replaced (lines and small details stay).
static const char* kSmoothFs = R"(#version 330 core
in vec2 uv;
out vec4 color;
uniform sampler2D src;
uniform vec2 size;
ivec2 top;
vec4 at(ivec2 p) { return texelFetch(src, clamp(p, ivec2(0), top), 0); }
vec3 soft(ivec2 p) {
    vec4 s = vec4(0.0);
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) { vec4 c = at(p + ivec2(x, y)); float w = float((2 - abs(x)) * (2 - abs(y))) * c.a; s += vec4(c.rgb * w, w); }
    return s.rgb / max(s.a, 1e-4);
}
void main() {
    top = ivec2(size) - 1;
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 c = at(p);
    if (c.a <= 0.0) { color = c; return; }
    vec3 mid = soft(p), sum = vec3(0.0);
    float all = 0.0;
    for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
        ivec2 q = p + ivec2(x, y);
        vec4 v = at(q);
        vec3 d = soft(q) - mid, e = v.rgb - mid;
        float w = v.a * exp(-float(x * x + y * y) / 4.5 - dot(d, d) * 420.0 - dot(e, e) * 45.0);
        sum += v.rgb * w; all += w;
    }
    vec3 flat_ = all > 1e-4 ? sum / all : c.rgb;
    float far = length(flat_ - c.rgb);
    float keep = smoothstep(0.13, 0.26, far);
    // single grid point in a calm, not dark surrounding (stars stay): replace by the mean of the neighbours
    vec3 ring = vec3(0.0), spread = vec3(0.0);
    for (int i = 0; i < 9; ++i) if (i != 4) ring += at(p + ivec2(i % 3, i / 3) - 1).rgb / 8.0;
    for (int i = 0; i < 9; ++i) if (i != 4) spread += abs(at(p + ivec2(i % 3, i / 3) - 1).rgb - ring) / 8.0;
    if (dot(ring, vec3(0.33)) > 0.15 && length(spread) < 0.09 && length(c.rgb - ring) < 0.45) { flat_ = mix(ring, flat_, 1.0 - keep); keep = 0.0; }
    color = vec4(mix(flat_, c.rgb, keep), c.a);
})";

// picture filter 2, at original resolution: even out block steps of the film compression (8 × 8 and 4 × 4). Only small differences count as a step;
// where the picture is busy (hair, folds, font) or bright (skin would otherwise look waxy) it works weaker.
static const char* kBlockFs = R"(#version 330 core
in vec2 uv;
out vec4 color;
uniform sampler2D src;
uniform vec2 size;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), top = ivec2(size) - 1;
    vec4 c = texelFetch(src, p, 0);
    if (c.a <= 0.0) { color = c; return; }
    vec3 sum = vec3(0.0);
    float all = 0.0, busy = 0.0;
    for (int y = -4; y <= 4; ++y) for (int x = -4; x <= 4; ++x) {
        vec4 v = texelFetch(src, clamp(p + ivec2(x, y), ivec2(0), top), 0);
        vec3 d = v.rgb - c.rgb;
        float g = v.a * exp(-float(x * x + y * y) / 14.0), q = dot(d, d), w = g * exp(-q * 230.0);
        sum += v.rgb * w; all += w;
        if (abs(x) < 3 && abs(y) < 3) busy += sqrt(q) / 24.0;
    }
    float bright = smoothstep(0.12, 0.38, dot(c.rgb, vec3(0.3, 0.6, 0.1)));
    color = vec4(mix(c.rgb, sum / max(all, 1e-4), (1.0 - smoothstep(0.05, 0.14, busy)) * mix(1.0, 0.25, bright)), c.a);
})";

// alarm light on the filtered picture; needs in_room (palette23.hpp), src = picture after filters 1 and 2, size
static const char* kAlertFs = R"(uniform float room;        // alarm light (alert_light.hpp)
uniform int lamps;
uniform vec4 lamp_box[8];     // glowing area in original points
uniform vec4 lamp_color[8];   // colour and reach
uniform float lamp_height[8]; // distance in front of the picture
uniform int screens;
uniform vec4 screen_box[4];
uniform float pillow;
uniform int film;
float relief(vec2 at) { vec4 v = texture(src, at / size); return dot(v.rgb, vec3(0.3, 0.6, 0.1)); }
vec3 alert_lit(vec3 c, vec2 at) {
    float own = 0.0;       // glowing by itself: screens, strongly coloured lamps
    for (int i = 0; i < screens; ++i) {
        vec2 away = (at - 0.5 * (screen_box[i].xy + screen_box[i].zw)) / (0.5 * (screen_box[i].zw - screen_box[i].xy));
        vec2 q = max(screen_box[i].xy - at, at - screen_box[i].zw) + 12.0 + vec2(1.0, 0.4) * pillow * (1.0 - min(away.yx * away.yx, 1.0));   // rounded corners
        own = max(own, smoothstep(1.0, -1.0, length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - 12.0));
    }
    float hi = max(c.r, max(c.g, c.b)), lo = min(c.r, min(c.g, c.b));
    own = max(own, smoothstep(0.5, 0.8, hi - lo) * (film == 0 || c.g > 0.5 * c.r ? 1.0 : 0.0));   // not the red uniforms in the film
    if (film != 0 && screens == 0) own = max(own, smoothstep(0.16, 0.34, max(c.b, c.g) - c.r));    // blue and green displays
    float light = dot(c, vec3(0.35, 0.5, 0.15));
    if (screens == 0) own = max(own, smoothstep(0.02, 0.08, c.g - c.r) * smoothstep(0.32, 0.5, light));   // bright keys (greenish white; not skin and housing)
    // dimmed room light, plus the light sources: falloff by distance, incidence by the relief from the painted shading
    vec2 slope = vec2(relief(at + vec2(2.0, 0.0)) - relief(at - vec2(2.0, 0.0)), relief(at + vec2(0.0, 2.0)) - relief(at - vec2(0.0, 2.0)));
    vec3 n = normalize(vec3(-2.2 * clamp(slope, -0.35, 0.35), 1.0));
    vec3 falling = vec3(0.0);
    for (int i = 0; i < lamps; ++i) {
        vec3 to = vec3(clamp(at, lamp_box[i].xy, lamp_box[i].zw) - at, lamp_height[i]);
        falling += lamp_color[i].rgb * max(dot(n, normalize(to)) * 0.8 + 0.2, 0.0) / (1.0 + dot(to, to) / (lamp_color[i].a * lamp_color[i].a));
    }
    vec3 surface = mix(vec3(light), c, 0.5) * (0.65 + 0.9 * light);
    vec3 lit = c * room + surface * falling;
    return mix(lit, in_room(c), own);
})";

static const char* kLitHead = R"(in vec2 uv;
out vec4 color;
uniform sampler2D src;
uniform vec2 size;
)";

// kept result with the alarm light on it: the light changes in every frame, the filtered picture hardly ever does
static const char* kLitFs = R"(uniform sampler2D kept;
uniform vec2 corner;
void main() {
    color = texelFetch(kept, ivec2(gl_FragCoord.xy - corner), 0);
    if (color.a > 0.0) color.rgb = min(alert_lit(color.rgb / color.a, uv * size), 1.0) * color.a;
})";

// picture filter 3, at window resolution: sampling kernel that stretches along the edge (direction from the structure tensor of the surroundings), limited to
// the value range of the four nearest points (no overshoot), plus fine grain against smooth areas.
static const char* kScaleFs = R"(uniform sampler2D raw;     // unfiltered picture
uniform float strength;    // 1 = default, below it the sharp pixel picture mixes in, above it less structure of the original shines through
uniform float scale;       // output points per texel
uniform vec2 corner;       // of the picture in the window, if it is drawn into a texture (grain)
vec4 sharp(vec2 t) { vec2 b = floor(t - 0.5) + 0.5; return texture(raw, (b + clamp((t - b - 0.5) * scale + 0.5, 0.0, 1.0)) / size); }
uniform int console;       // radar field of the bridge: put painted points (echoes) into the perspective like the graphics
uniform mat3 unwarp;       // painted trapezoid → rectangle of the display
uniform vec4 field;        // this rectangle
vec2 here;                 // sampling place, otherwise uv
vec2 flat_place(vec2 t) { vec3 q = unwarp * vec3(t, 1.0); return q.xy / q.z; }
float in_field(vec2 t) {   // distance to the edge with round corners, negative inside
    vec2 q = abs(t - 0.5 * (field.xy + field.zw)) - 0.5 * (field.zw - field.xy) + 7.0;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - 7.0;
}
vec4 filtered();
void main() {
    here = uv;
    bool blank = false;
    if (console != 0) {
        vec2 t = flat_place(uv * size);
        if (in_field(t) < -1.0) { here = t / size; blank = in_field(flat_place(t)) > -2.0; }   // the housing would lie there in the rectangle
    }
    color = strength <= 0.0 ? sharp(here * size) : filtered();
    if (strength > 0.0 && strength < 1.0) color = mix(sharp(here * size), color, strength);
    if (blank) color = vec4(0.0, 0.0, 0.0, 1.0);
    if (palette > 0.0 && color.a > 0.0) { vec3 q = color.rgb / color.a; color.rgb = mix(q, backlit(ui23(q), uv * size), hue_weight(q)) * color.a; }   // grey housing untouched
    if (room < 0.999 && color.a > 0.0) color.rgb = min(alert_lit(color.rgb / color.a, uv * size), 1.0) * color.a;
}
float luma(vec4 c) { return dot(c.rgb, vec3(0.3, 0.55, 0.15)) + 0.25 * c.a; }
vec4 filtered() {
    vec4 color;
    vec2 t = here * size - 0.5;
    ivec2 base = ivec2(floor(t)), top = ivec2(size) - 1;
    vec2 f = t - vec2(base);
    // all four nearest points transparent: the limit below makes the result exactly 0 (most of the full screen HUD)
    float cover = 0.0;
    for (int i = 0; i < 4; ++i) cover += texelFetch(src, clamp(base + ivec2(i & 1, i >> 1), ivec2(0), top), 0).a;
    if (cover <= 0.0) return vec4(0.0);
    vec4 c[16];
    float l[16];
    for (int i = 0; i < 16; ++i) { c[i] = texelFetch(src, clamp(base + ivec2(i & 3, i >> 2) - 1, ivec2(0), top), 0); l[i] = luma(c[i]); }
    // structure tensor from the slopes of the four inner points, weighted by nearness
    vec3 st = vec3(0.0);
    for (int k = 0; k < 4; ++k) {
        int x = 1 + (k & 1), y = 1 + (k >> 1), i = y * 4 + x;
        float gx = l[i + 1] - l[i - 1], gy = l[i + 4] - l[i - 4], w = ((k & 1) == 1 ? f.x : 1.0 - f.x) * ((k >> 1) == 1 ? f.y : 1.0 - f.y);
        st += w * vec3(gx * gx, gy * gy, gx * gy);
    }
    float diff = sqrt((st.x - st.y) * (st.x - st.y) + 4.0 * st.z * st.z), sum = st.x + st.y;
    float angle = 0.5 * atan(2.0 * st.z, st.x - st.y);                    // direction across the edge
    float edge = sum > 1e-6 ? diff / sum * smoothstep(0.0005, 0.01, sum) : 0.0;
    vec2 n = vec2(cos(angle), sin(angle));
    vec2 k = vec2(mix(1.0, 1.25, edge), mix(1.0, 0.55, edge));              // sharper across, stretched along
    vec4 acc = vec4(0.0), own = vec4(0.0), lo = min(min(c[5], c[6]), min(c[9], c[10])), hi = max(max(c[5], c[6]), max(c[9], c[10]));
    float all = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 d = vec2(i & 3, i >> 2) - 1.0 - f;
        vec2 r = vec2(dot(d, n), dot(d, vec2(-n.y, n.x))) * k;
        float q = min(dot(r, r), 4.0), a = 0.4 * q - 1.0, b = 0.25 * q - 1.0;   // approximation of Lanczos 2 without trigonometric functions
        float w = (25.0 / 16.0 * a * a - 9.0 / 16.0) * b * b;
        acc += c[i] * w; all += w;
        if (sum > 0.0002) own += texelFetch(raw, clamp(base + ivec2(i & 3, i >> 2) - 1, ivec2(0), top), 0) * w;   // below it the original does not shine through
    }
    color = clamp(acc / all, lo, hi);
    own = clamp(own / all, 0.0, 1.0);
    color.rgb = clamp(mix(color.rgb, own.rgb, 0.45 * clamp(2.0 - strength, 0.0, 1.0) * smoothstep(0.0002, 0.003, sum)), 0.0, color.a);   // structure (hair, folds, edges): let the original shine through
    float bright = dot(color.rgb, vec3(0.3, 0.6, 0.1));
    vec2 spot = floor(gl_FragCoord.xy) + corner;
    float grain = chance(spot) + chance(spot + 71.0) - 1.0;
    color.rgb = clamp(color.rgb + grain * 0.022 * smoothstep(0.02, 0.25, bright) * color.a, 0.0, color.a);
    return color;
})";

bool Screen2D::init(std::string& err) {
    smooth_ = gl::program(kVs, kSmoothFs, err);
    block_ = smooth_ ? gl::program(kVs, kBlockFs, err) : 0;
    scale_ = block_ ? gl::program(kVs, (std::string("#version 330 core\n") + kLitHead + kBacklightMap + kBacklight + kPalette + kAlertFs + kScaleFs).c_str(), err) : 0;
    if (!scale_) return false;
    backlight_program(scale_);
    prog_ = gl::program(kVs, kFs, err);
    if (prog_) show_prog_ = gl::program(kVs, kShowFs, err);
    if (show_prog_) lit_prog_ = gl::program(kVs, (std::string("#version 330 core\n") + kLitHead + kPalette + kAlertFs + kLitFs).c_str(), err);
    if (!lit_prog_) return false;
    u_src_ = gl::location(prog_, "src");
    u_scale_ = gl::location(prog_, "scale");
    u_size_ = gl::location(prog_, "size");
    gl::GenVertexArrays(1, &vao_);
    for (GLuint* t : {&tex_, &kept_[0].raw, &kept_[0].pass[0], &kept_[0].pass[1], &kept_[1].raw, &kept_[1].pass[0], &kept_[1].pass[1]}) {
        gl::GenTextures(1, t);
        gl::BindTexture(GL_TEXTURE_2D, *t);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    gl::GenFramebuffers(1, &fbo_);
    return true;
}

static bool lit(const Ambience& room) { return room.room < .999f; }

std::vector<Rect> changed_areas(const uint8_t* before, const uint8_t* now, int w, int h) {
    const int across = (w + kTile - 1) / kTile, down = (h + kTile - 1) / kTile;
    std::vector<uint8_t> dirty(size_t(across) * size_t(down), 0);
    for (int y = 0; y < h; ++y) {
        const size_t row = size_t(y) * size_t(w) * 4;
        if (!std::memcmp(before + row, now + row, size_t(w) * 4)) continue;
        for (int x = 0; x < across; ++x) {
            const size_t from = row + size_t(x) * kTile * 4, n = size_t(std::min(kTile, w - x * kTile)) * 4;
            if (!std::memcmp(before + from, now + from, n)) continue;
            for (int b = std::max(0, y / kTile - 1); b <= std::min(down - 1, y / kTile + 1); ++b)   // with the neighbours: the filters reach over
                for (int a = std::max(0, x - 1); a <= std::min(across - 1, x + 1); ++a) dirty[size_t(b * across + a)] = 1;
        }
    }
    std::vector<Rect> out;
    for (int b = 0; b < down; ++b) {
        const size_t first = out.size();
        for (int a = 0; a < across; ++a) {
            if (!dirty[size_t(b * across + a)]) continue;
            const int from = a;
            while (a < across && dirty[size_t(b * across + a)]) ++a;
            const Rect r{from * kTile, b * kTile, std::min(a * kTile, w) - from * kTile, std::min((b + 1) * kTile, h) - b * kTile};
            const auto up = std::find_if(out.begin(), out.begin() + long(first), [&](const Rect& u) { return u.x == r.x && u.w == r.w && u.y + u.h == r.y; });
            if (up != out.begin() + long(first)) up->h += r.h; else out.push_back(r);
        }
    }
    return out;
}

void Screen2D::alert_uniforms(GLuint prog, const Ambience& room, bool on) {
    gl::Uniform1f(gl::location(prog, "room"), on ? room.room : 1.f);
    gl::Uniform2f(gl::location(prog, "alert_tone"), room.tone, room.tone_red);
    const int lamps = int(std::min<size_t>(room.lamps.size(), 8));
    gl::Uniform1i(gl::location(prog, "lamps"), lamps);
    for (int i = 0; i < lamps; ++i) {
        const Lamp& l = room.lamps[size_t(i)];
        const std::string at = "[" + std::to_string(i) + "]";
        gl::Uniform4f(gl::location(prog, ("lamp_box" + at).c_str()), l.box[0], l.box[1], l.box[2], l.box[3]);
        gl::Uniform4f(gl::location(prog, ("lamp_color" + at).c_str()), l.color[0], l.color[1], l.color[2], l.reach);
        gl::Uniform1f(gl::location(prog, ("lamp_height" + at).c_str()), l.height);
    }
    gl::Uniform1f(gl::location(prog, "pillow"), room.pillow);
    gl::Uniform1i(gl::location(prog, "film"), room.film ? 1 : 0);
    const int boxes = int(std::min<size_t>(room.screens.size(), 4));
    gl::Uniform1i(gl::location(prog, "screens"), boxes);
    for (int i = 0; i < boxes; ++i) {
        const auto& b = room.screens[size_t(i)];
        gl::Uniform4f(gl::location(prog, ("screen_box[" + std::to_string(i) + "]").c_str()), b[0], b[1], b[2], b[3]);
    }
}

void Screen2D::show(const Kept& k, const Rect& dst, int win_h, bool blend, const Ambience& room) {
    const FrameBench::Span span("kept picture");
    const GLuint prog = lit(room) ? lit_prog_ : show_prog_;
    gl::Viewport(dst.x, win_h - dst.y - dst.h, dst.w, dst.h);
    gl::Disable(GL_DEPTH_TEST);
    if (blend) { gl::Enable(GL_BLEND); gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); } else gl::Disable(GL_BLEND);
    gl::UseProgram(prog);
    if (lit(room)) {
        gl::Uniform1i(gl::location(prog, "kept"), 1);
        gl::Uniform2f(gl::location(prog, "size"), float(k.width), float(k.height));
        alert_uniforms(prog, room, true);
        gl::ActiveTexture(GL_TEXTURE1);
        gl::BindTexture(GL_TEXTURE_2D, k.tex);
    }
    gl::Uniform1i(gl::location(prog, "src"), 0);
    gl::Uniform2f(gl::location(prog, "corner"), float(dst.x), float(win_h - dst.y - dst.h));
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, lit(room) ? k.pass[1] : k.tex);
    gl::BindVertexArray(vao_);
    gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl::Disable(GL_BLEND);
}

void Screen2D::draw(const formats::Rgba& image, const Rect& dst, int win_h, bool blend, bool enhance, bool palette, const Ambience& room, bool console) {
    if (image.width <= 0 || image.height <= 0 || image.data.size() < size_t(image.width) * size_t(image.height) * 4u) return;
    const uint8_t* px = image.data.data();
    enhance = enhance && filter_ > 0;
    Kept& k = kept_[image.width == 640 ? 0 : 1];
    bool keep = false;          // filter into the kept picture, otherwise (film, new picture) straight into the window
    std::vector<Rect> areas;    // only these are new; empty = everything
    if (enhance) {
        const std::array<float, 8> state{float(dst.w), float(dst.h), float(dst.x), float(win_h - dst.y), filter_, console_, float(blend) + 2 * float(palette), float(console)};
        const bool same = k.width == image.width && k.height == image.height && k.state == state && k.data.size() == image.data.size();
        if (same) areas = changed_areas(k.data.data(), px, image.width, image.height);
        if (!same || !areas.empty()) {
            k.data = image.data; k.width = image.width; k.height = image.height; k.state = state;
            k.empty = blend;
            for (size_t i = 3; k.empty && i < k.data.size(); i += 4) k.empty = k.data[i] == 0;
        }
        int size = 0;
        for (const Rect& r : areas) size += r.w * r.h;
        keep = same && size < image.width * image.height / 2;   // a second time nearly the same picture: worth keeping
        const bool fine = lit(room);
        if (!keep || k.empty || k.fine != fine) k.ready = false;
        k.fine = fine;
        if (k.empty) return;
        if (k.ready && areas.empty()) { show(k, dst, win_h, blend, room); return; }
        if (!k.ready) areas.clear();
    }
    if (blend) {
        premul_.resize(image.data.size());
        for (size_t i = 0; i + 3 < premul_.size(); i += 4) {
            const int a = px[i + 3];
            if (a == 0) { std::memset(&premul_[i], 0, 4); continue; }
            if (a == 255) { std::memcpy(&premul_[i], px + i, 4); continue; }
            for (size_t c = 0; c < 3; ++c) premul_[i + c] = uint8_t(px[i + c] * a / 255);
            premul_[i + 3] = uint8_t(a);
        }
        px = premul_.data();
    }
    const GLuint raw = enhance ? k.raw : tex_;
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, raw);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    gl::BindVertexArray(vao_);
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    if (!enhance) {
        gl::Viewport(dst.x, win_h - dst.y - dst.h, dst.w, dst.h);
        if (blend) { gl::Enable(GL_BLEND); gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
        gl::UseProgram(prog_);
        gl::Uniform1i(u_src_, 0);
        gl::Uniform1f(u_scale_, std::max(1.0f, float(dst.h) / float(image.height)));
        gl::Uniform2f(u_size_, float(image.width), float(image.height));
        gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        gl::Disable(GL_BLEND);
        return;
    }
    const auto paint = [&](const std::vector<Rect>& parts) {   // whole picture or only these parts of it
        if (parts.empty()) { gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4); return; }
        gl::Enable(GL_SCISSOR_TEST);
        for (const Rect& r : parts) { gl::Scissor(r.x, r.y, r.w, r.h); gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
        gl::Disable(GL_SCISSOR_TEST);
    };
    {   // picture filters 1 and 2 in textures of the same size (row 0 stays at the top)
        if (k.pass_w != image.width || k.pass_h != image.height) {
            k.pass_w = image.width; k.pass_h = image.height;
            for (const GLuint t : k.pass) { gl::BindTexture(GL_TEXTURE_2D, t); gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, k.pass_w, k.pass_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr); }
        }
        const FrameBench::Span span("picture filter");
        gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
        gl::Viewport(0, 0, image.width, image.height);
        for (size_t i = 0; i < 2; ++i) {
            const GLuint prog = i ? block_ : smooth_;
            gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, k.pass[i], 0);
            gl::BindTexture(GL_TEXTURE_2D, i ? k.pass[0] : raw);
            gl::UseProgram(prog);
            gl::Uniform1i(gl::location(prog, "src"), 0);
            gl::Uniform2f(gl::location(prog, "size"), float(image.width), float(image.height));
            paint(areas);
        }
    }
    {
        const FrameBench::Span span("picture scaling");
        std::vector<Rect> parts;   // the areas in the kept picture, there row 0 is at the bottom
        if (keep) {
            if (!k.tex) {
                gl::GenTextures(1, &k.tex);
                gl::BindTexture(GL_TEXTURE_2D, k.tex);
                for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_NEAREST);
            }
            // more than 8 bits while the alarm light is still to be calculated on it
            const GLint format = k.fine ? GL_RGBA16F : GL_RGBA8;
            gl::BindTexture(GL_TEXTURE_2D, k.tex);
            if (k.w != dst.w || k.h != dst.h || k.format != format) gl::TexImage2D(GL_TEXTURE_2D, 0, k.format = format, k.w = dst.w, k.h = dst.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, k.tex, 0);
            gl::Viewport(0, 0, dst.w, dst.h);
            const auto add = [&](const Rect& r) {
                const double kx = double(dst.w) / image.width, ky = double(dst.h) / image.height;
                const int x0 = int(std::floor(r.x * kx)), x1 = int(std::ceil((r.x + r.w) * kx)), y0 = int(std::floor((image.height - r.y - r.h) * ky)), y1 = int(std::ceil((image.height - r.y) * ky));
                parts.push_back({x0, y0, x1 - x0, y1 - y0});
            };
            const Rect radar{208, 350, 224, 126};   // field 0 of the console: painted elsewhere than it lies in the picture
            bool in_radar = false;
            for (const Rect& r : areas) {
                add(r);
                in_radar = in_radar || (r.x < radar.x + radar.w && radar.x < r.x + r.w && r.y < radar.y + radar.h && radar.y < r.y + r.h);
            }
            if (console && in_radar) add(radar);
        } else {
            gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
            gl::Viewport(dst.x, win_h - dst.y - dst.h, dst.w, dst.h);
            if (blend) { gl::Enable(GL_BLEND); gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
        }
        gl::BindTexture(GL_TEXTURE_2D, k.pass[1]);
        gl::UseProgram(scale_);
        gl::Uniform1i(gl::location(scale_, "src"), 0);
        gl::Uniform2f(gl::location(scale_, "size"), float(image.width), float(image.height));
        gl::Uniform1i(gl::location(scale_, "raw"), 1);
        gl::Uniform2f(gl::location(scale_, "corner"), keep ? float(dst.x) : 0.f, keep ? float(win_h - dst.y - dst.h) : 0.f);
        gl::Uniform1f(gl::location(scale_, "palette"), palette ? 1.f : 0.f);
        if (palette) bind_backlight(5);
        gl::Uniform1f(gl::location(scale_, "backlight"), palette ? 5.f : 0.f);
        gl::Uniform1f(gl::location(scale_, "backlight_gain"), console_);
        gl::Uniform1f(gl::location(scale_, "strength"), filter_);
        gl::Uniform1i(gl::location(scale_, "console"), console ? 1 : 0);
        if (console) {
            const ConsoleScreen& s = kConsoleScreens[0];
            gl::UniformMatrix3fv(gl::location(scale_, "unwarp"), 1, GL_FALSE, gl_matrix(inverse(console_projection(s))).data());
            gl::Uniform4f(gl::location(scale_, "field"), float(s.flat[0]), float(s.flat[1]), float(s.flat[2]), float(s.flat[3]));
        }
        alert_uniforms(scale_, room, !keep);
        gl::Uniform1f(gl::location(scale_, "scale"), std::max(1.0f, float(dst.h) / float(image.height)));
        gl::ActiveTexture(GL_TEXTURE1);
        gl::BindTexture(GL_TEXTURE_2D, raw);
        gl::ActiveTexture(GL_TEXTURE0);
        paint(parts);
        gl::Disable(GL_BLEND);
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (keep) { k.ready = true; show(k, dst, win_h, blend, room); }
}

} // namespace sfa::remaster
