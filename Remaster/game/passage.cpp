#include "passage.hpp"

#include <algorithm>

namespace sfa::remaster {

namespace {
const char* kVs = R"(#version 330 core
void main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 4.0 - 1.0, 0.0, 1.0); })";

const char* kFs = R"(#version 330 core
uniform sampler2D bridge, scene, screen, window;
uniform vec2 size;          // window in pixels
uniform vec4 bridge_area;   // x, y (from the top), width, height
uniform vec4 screen_area;
uniform float at;           // 0 = bridge, 1 = main viewer
uniform float speed;        // way of the travel during one exposure
out vec4 color;

// viewer of the bridge in the 640 × 480 picture (SIM.SDF: 3d 44,42,554,192) including the frame; focal length 480 points, in the main viewer 554 (60° on 554 or 640)
const vec2 kCenter = vec2(321.0, 138.0), kHalf = vec2(291.0, 109.0);
const float kFocal = 480.0 / 554.0, kTravel = 0.86;

float ease(float t) { return t * t * (3.0 - 2.0 * t); }

float within(vec2 px) { vec2 w = step(screen_area.xy, px) * step(px, screen_area.xy + screen_area.zw); return w.x * w.y; }

vec3 look(sampler2D tex, vec2 px) {
    vec2 p = (px - screen_area.xy) / screen_area.zw;   // mirrored beyond the edge: stars stay points
    px = screen_area.xy + clamp(1.0 - abs(1.0 - abs(p)), 0.0005, 0.9995) * screen_area.zw;
    return texture(tex, vec2(px.x, size.y - px.y) / size).rgb;
}

void main() {
    vec2 px = vec2(gl_FragCoord.x, size.y - gl_FragCoord.y);
    float kb = bridge_area.w / 480.0, ks = screen_area.w / 480.0, e = ease(at);
    vec2 middle = screen_area.xy + screen_area.zw * 0.5;
    vec2 center = mix(bridge_area.xy + kCenter * kb, middle, e), q = px - center;
    float flash = exp(-pow((at - 0.64) / 0.11, 2.0));

    // space behind: grows from the focal length of the bridge to that of the main viewer; the displays are added last
    float zoom = mix(kFocal * kb / ks, 1.0, smoothstep(0.0, 0.7, at)), hud = smoothstep(0.6, 1.0, at);
    vec3 space = vec3(0.0);
    const int kTaps = 9;
    for (int i = 0; i < kTaps; ++i) {
        float f = float(i) / float(kTaps - 1) - 0.5;
        vec3 fringe = 1.0 + vec3(-0.010, 0.0, 0.010) * flash + f * 0.045 * flash;
        for (int c = 0; c < 3; ++c) {
            vec2 p = middle + q / (zoom * fringe[c]);
            space[c] += mix(look(scene, p)[c], look(screen, p)[c], hud * within(p));
        }
    }
    space /= float(kTaps);
    vec2 n = (px / size - 0.5) * 2.0;
    space += vec3(0.05, 0.17, 0.46) * flash * (0.30 + 0.35 * exp(-dot(n - vec2(0.25, -0.8), n - vec2(0.25, -0.8)) * 1.6));

    space *= mix(1.0, within(px), smoothstep(0.7, 1.0, at));   // edges above and below 16:9 black at the end

    // bridge as a corridor at whose end the viewer sits: points of the end come closer evenly, walls, ceiling and consoles the faster
    // the further in front they are. Motion blur over the way of one exposure.
    vec4 room = vec4(0.0);
    float view = 1.0 - smoothstep(0.0, 0.2, at);   // near the bridge its own picture in the viewer, including target marks
    q /= kb;
    float m = max(abs(q.x) / kHalf.x, abs(q.y) / kHalf.y);
    for (int i = 0; i < kTaps; ++i) {
        float way = clamp(kTravel * e + speed * (float(i) / float(kTaps - 1) - 0.5), 0.0, 0.97);
        vec2 src = kCenter + (m * (1.0 - way) <= 1.0 ? q * (1.0 - way) : q / (1.0 + m * way));
        vec2 in_room = step(vec2(0.0), src) * step(src, vec2(640.0, 480.0));
        float solid = in_room.x * in_room.y > 0.0 ? max(view, smoothstep(0.25, 0.75, texture(window, src / vec2(640.0, 480.0)).r)) : 1.0;
        vec2 at_px = bridge_area.xy + src * kb;
        room += vec4(texture(bridge, vec2(at_px.x, size.y - at_px.y) / size).rgb * in_room.x * in_room.y * solid, solid);
    }
    room /= float(kTaps);
    color = vec4(room.rgb + space * (1.0 - room.a), 1.0);
})";

const char* kRushFs = R"(#version 330 core
uniform sampler2D scene, screen;
uniform vec2 size;
uniform vec4 area;          // x, y (from the top), width, height
uniform float blur, glow, hud;
out vec4 color;

void main() {
    vec2 px = vec2(gl_FragCoord.x, size.y - gl_FragCoord.y), middle = area.xy + area.zw * 0.5;
    vec3 space = vec3(0.0);
    const int kTaps = 17;
    float grain = fract(sin(dot(px, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;   // resolves the steps of the sampling
    for (int i = 0; i < kTaps; ++i) {
        float f = (float(i) + grain * step(0.001, blur)) / float(kTaps - 1) - 0.5;
        vec3 zoom = 1.0 + vec3(-0.008, 0.0, 0.008) * glow + f * 0.10 * blur;
        for (int c = 0; c < 3; ++c) {
            vec2 p = clamp(middle + (px - middle) / zoom[c], area.xy + 0.5, area.xy + area.zw - 0.5);
            space[c] += texture(scene, vec2(p.x, size.y - p.y) / size)[c];
        }
    }
    space /= float(kTaps);
    vec2 n = (px - middle) / area.zw * 2.0 - vec2(0.25, -0.8);
    space += vec3(0.05, 0.17, 0.46) * glow * (0.30 + 0.35 * exp(-dot(n, n) * 1.6));
    vec2 inside = step(area.xy, px) * step(px, area.xy + area.zw);
    color = vec4(mix(space, texture(screen, vec2(px.x, size.y - px.y) / size).rgb, hud) * inside.x * inside.y, 1.0);
})";
}

bool Passage::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) return false;
    rush_ = gl::program(kVs, kRushFs, err);
    if (!rush_) return false;
    gl::GenVertexArrays(1, &vao_);
    gl::GenTextures(3, tex_);
    gl::GenTextures(1, &mask_tex_);
    for (const GLuint t : {tex_[0], tex_[1], tex_[2], mask_tex_}) {
        gl::BindTexture(GL_TEXTURE_2D, t);
        for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
        for (const GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
    }
    return true;
}

void Passage::update(View now, uint32_t ms) {
    const uint32_t step = std::min(ms - last_, 50u);   // do not jump after a loading pause
    last_ = ms;
    const bool cut = view_ == View::Other;             // out of menu, film, station: without travel
    view_ = now;
    if (now == View::Other) return;
    const float way = float(step) / float(kDuration);
    at_ = cut ? goal() : std::clamp(goal(), at_ - way, at_ + way);
}

void Passage::keep(Layer layer, int win_w, int win_h) {
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, tex_[layer]);
    if (w_[layer] != win_w || h_[layer] != win_h) {
        gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, win_w, win_h, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
        w_[layer] = win_w; h_[layer] = win_h;
    }
    gl::CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, win_w, win_h);
}

void Passage::draw_rush(const Rect& screen, float blur, float glow, float hud, int win_w, int win_h) {
    gl::ActiveTexture(GL_TEXTURE0 + 1);
    gl::BindTexture(GL_TEXTURE_2D, tex_[kScreen]);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, tex_[kScene]);
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::UseProgram(rush_);
    gl::BindVertexArray(vao_);
    const auto loc = [&](const char* name) { return gl::location(rush_, name); };
    gl::Uniform1i(loc("scene"), 0);
    gl::Uniform1i(loc("screen"), 1);
    gl::Uniform2f(loc("size"), float(win_w), float(win_h));
    gl::Uniform4f(loc("area"), float(screen.x), float(screen.y), float(screen.w), float(screen.h));
    gl::Uniform1f(loc("blur"), blur);
    gl::Uniform1f(loc("glow"), glow);
    gl::Uniform1f(loc("hud"), hud);
    gl::DrawArrays(GL_TRIANGLES, 0, 3);
}

void Passage::keep_window(const formats::Rgba& bridge) {
    mask_.resize(bridge.data.size() / 4);
    for (size_t i = 0; i < mask_.size(); ++i) mask_[i] = bridge.data[i * 4 + 3];
}

void Passage::draw(const Rect& bridge, const Rect& screen, int win_w, int win_h) {
    if (mask_.size() != 640 * 480) return;
    gl::ActiveTexture(GL_TEXTURE3);
    gl::BindTexture(GL_TEXTURE_2D, mask_tex_);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_R8, 640, 480, 0, GL_RED, GL_UNSIGNED_BYTE, mask_.data());
    for (int i = 0; i < 3; ++i) { gl::ActiveTexture(GLenum(GL_TEXTURE0 + i)); gl::BindTexture(GL_TEXTURE_2D, tex_[i]); }
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::UseProgram(prog_);
    gl::BindVertexArray(vao_);
    const auto loc = [&](const char* name) { return gl::location(prog_, name); };
    int unit = 0;
    for (const char* name : {"bridge", "scene", "screen", "window"}) gl::Uniform1i(loc(name), unit++);
    gl::Uniform2f(loc("size"), float(win_w), float(win_h));
    gl::Uniform4f(loc("bridge_area"), float(bridge.x), float(bridge.y), float(bridge.w), float(bridge.h));
    gl::Uniform4f(loc("screen_area"), float(screen.x), float(screen.y), float(screen.w), float(screen.h));
    gl::Uniform1f(loc("at"), at_);
    gl::Uniform1f(loc("speed"), .12f * at_ * (1 - at_));
    gl::DrawArrays(GL_TRIANGLES, 0, 3);
    gl::ActiveTexture(GL_TEXTURE0);
}

} // namespace sfa::remaster
