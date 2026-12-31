#include "hud_glitch.hpp"

#include <algorithm>

namespace sfa::remaster {

namespace {
const char* kVs = R"(#version 330 core
uniform vec4 box;    // x, y (from the top), width, height in the window
uniform vec2 size;
void main() {
    vec2 p = (box.xy + vec2(gl_VertexID & 1, gl_VertexID >> 1) * box.zw) / size;
    gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
})";

const char* kFs = R"(#version 330 core
uniform sampler2D scene, screen;
uniform vec4 box;
uniform vec2 size;
uniform float scale;   // window pixels per original pixel
uniform float amount;  // 0 to 1
uniform float seed;
uniform int torn;      // 1 = torn lines, 0 = outage
out vec4 color;

float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec3 at(sampler2D tex, vec2 px) { return texture(tex, vec2(px.x, size.y - px.y) / size).rgb; }
// what the display adds to the picture here; nothing beyond its box
vec3 shown(vec2 px) {
    vec2 in_box = step(box.xy, px) * step(px, box.xy + box.zw);
    return (at(screen, px) - at(scene, px)) * in_box.x * in_box.y;
}
void main() {
    vec2 px = vec2(gl_FragCoord.x, size.y - gl_FragCoord.y), p = (px - box.xy) / scale;
    vec3 part;
    if (torn == 1) {
        float band = floor(p.y / 5.0), row = floor(p.y);
        float jump = step(1.0 - 0.55 * amount, hash(vec2(band, seed))) * (hash(vec2(band, seed + 7.0)) - 0.5) * 34.0 * amount;
        float dx = (jump + (hash(vec2(row, seed + 3.0)) - 0.5) * 3.0 * amount) * scale, fringe = 1.2 * amount * scale;
        part = vec3(shown(px + vec2(dx - fringe, 0.0)).r, shown(px + vec2(dx, 0.0)).g, shown(px + vec2(dx + fringe, 0.0)).b);
        part *= 1.0 - 0.7 * amount * step(0.72, hash(vec2(row, seed + 11.0)));   // single lines weak
    } else part = shown(px) * (1.0 - amount);
    color = vec4(at(scene, px) + part, 1.0);
})";

uint32_t mix(uint32_t a, uint32_t b) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
}

std::vector<HudElement> hud_elements(const engine::TextLayer& layer) {
    constexpr int kNear = 7, kGrid = 48;
    std::vector<HudElement> out;
    for (const engine::TextRun& r : layer.runs) {
        const bool image = !r.image.empty();
        engine::TextRun::Clip b = image ? r.clip : engine::TextRun::Clip{r.x, r.y, r.width, 10};
        if (b.w <= 0 || b.h <= 0) continue;
        if (r.image == engine::TextRun::kTarget) {   // its clip is the whole view: take the frame around the target
            const auto& t = r.target.box;
            b = {int(t[0]) - 24, int(t[1]) - 24, int(t[2] - t[0]) + 48, int(t[3] - t[1]) + 48};
            out.push_back({b, 1, true});
            continue;
        }
        HudElement e{b, 0, r.plan || r.edges};
        for (size_t i = 0; i < out.size();) {   // unite with everything close by, again from the start after each growth
            const auto& o = out[i].box;
            auto& n = e.box;
            if (out[i].id == 1 || o.x > n.x + n.w + kNear || n.x > o.x + o.w + kNear || o.y > n.y + n.h + kNear || n.y > o.y + o.h + kNear) { ++i; continue; }
            const int x1 = std::max(o.x + o.w, n.x + n.w), y1 = std::max(o.y + o.h, n.y + n.h);
            n.x = std::min(o.x, n.x); n.y = std::min(o.y, n.y);
            n.w = x1 - n.x; n.h = y1 - n.y;
            e.vital = e.vital || out[i].vital;
            out.erase(out.begin() + long(i));
            i = 0;
        }
        out.push_back(e);
    }
    for (HudElement& e : out)
        if (!e.id) e.id = 2 + uint32_t(std::max(0, e.box.x + e.box.w / 2) / kGrid) * 64 + uint32_t(std::max(0, e.box.y + e.box.h / 2) / kGrid);
    return out;
}

Glitch glitch_at(uint32_t id, bool vital, uint32_t ms) {
    constexpr uint32_t kSlot = 2200;   // at most one disturbance per display and slot
    const uint32_t t = ms + mix(id, 0) % kSlot, slot = t / kSlot, h = mix(id, slot + 1);
    if (h % 100 >= 60) return {};
    const uint32_t length = vital ? 60 + (h >> 8) % 90 : 180 + (h >> 8) % 620, start = (h >> 18) % (kSlot - length), at = t % kSlot;
    if (at < start || at >= start + length) return {};
    const uint32_t beat = mix(h, (at - start) / 45);   // changes about 22 times a second
    if ((h >> 5) % 3 == 0) return {Glitch::Out, beat % 4 == 0 ? .35f : 1.f};
    return {Glitch::Torn, .35f + .65f * float(beat % 1000) / 1000.f};
}

bool HudGlitch::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) return false;
    gl::GenVertexArrays(1, &vao_);
    return true;
}

void HudGlitch::draw(const std::vector<HudElement>& elements, int layer_w, int layer_h, GLuint scene, GLuint screen, const Rect& area, uint32_t ms, int win_w, int win_h) {
    constexpr float kEdge = 3;   // lines may stick out of their box a little
    const float kx = float(area.w) / float(layer_w), ky = float(area.h) / float(layer_h);
    gl::ActiveTexture(GL_TEXTURE0 + 1);
    gl::BindTexture(GL_TEXTURE_2D, screen);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, scene);
    gl::Viewport(0, 0, win_w, win_h);
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::UseProgram(prog_);
    gl::BindVertexArray(vao_);
    const auto loc = [&](const char* name) { return gl::location(prog_, name); };
    gl::Uniform1i(loc("scene"), 0);
    gl::Uniform1i(loc("screen"), 1);
    gl::Uniform2f(loc("size"), float(win_w), float(win_h));
    gl::Uniform1f(loc("scale"), ky);
    for (const HudElement& e : elements) {
        const Glitch g = glitch_at(e.id, e.vital, ms);
        if (g.kind == Glitch::None) continue;
        gl::Uniform4f(loc("box"), float(area.x) + (float(e.box.x) - kEdge) * kx, float(area.y) + (float(e.box.y) - kEdge) * ky, (float(e.box.w) + 2 * kEdge) * kx, (float(e.box.h) + 2 * kEdge) * ky);
        gl::Uniform1f(loc("amount"), g.amount);
        gl::Uniform1f(loc("seed"), float((ms / 45 + e.id * 37) % 1024));
        gl::Uniform1i(loc("torn"), g.kind == Glitch::Torn);
        gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

} // namespace sfa::remaster
