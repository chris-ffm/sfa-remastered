#include "wire_renderer.hpp"

#include "console_view.hpp"
#include "palette23.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::remaster {

namespace {
constexpr int kFloats = 12;
const char* kVs = R"(layout(location = 0) in vec2 pos;     // original points
layout(location = 1) in vec4 ends;
layout(location = 2) in vec3 color0;
layout(location = 3) in vec3 color1;
uniform vec4 place;
out vec2 at;
flat out vec4 line;
flat out vec3 c0;
flat out vec3 c1;
void main() {
    at = pos; line = ends; c0 = color0; c1 = color1;
    gl_Position = console_place(pos, place);
})";
const char* kFs = R"(in vec2 at;
flat in vec4 line;
flat in vec3 c0;
flat in vec3 c1;
out vec4 color;
uniform vec4 clip;
uniform float number;
uniform float scale;
uniform float width;
uniform sampler2D cover;
void main() {
    if (any(lessThan(at, clip.xy)) || any(greaterThanEqual(at, clip.xy + clip.zw))) discard;
    vec2 c = texelFetch(cover, clamp(ivec2(floor(at)), ivec2(0), textureSize(cover, 0) - 1), 0).rg * 255.0;
    if (c.r + c.g * 256.0 > number - 0.5) discard;
    vec2 e = line.zw - line.xy, w = at - line.xy;
    float t = clamp(dot(w, e) / max(dot(e, e), 1e-9), 0.0, 1.0);
    float a = clamp(0.5 - (length(w - e * t) - width * 0.5) * scale, 0.0, 1.0);
    if (a <= 0.0) discard;
    color = vec4(in_room(min(ui23(mix(c0, c1, t)) * 1.3, 1.0)) * a, a);   // narrower than in the original, brighter instead
})";
}

bool WireRenderer::init(std::string& err) {
    prog_ = gl::program((std::string("#version 330 core\n") + kConsoleGlsl + kVs).c_str(), (std::string("#version 330 core\n") + kPalette + kFs).c_str(), err);
    if (!prog_) return false;
    gl::UseProgram(prog_);
    gl::Uniform1i(gl::location(prog_, "cover"), 1);
    gl::GenVertexArrays(1, &vao_);
    gl::GenBuffers(1, &vbo_);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    const int sizes[] = {2, 4, 3, 3};
    for (int i = 0, at = 0; i < 4; at += sizes[i++]) {
        gl::EnableVertexAttribArray(GLuint(i));
        gl::VertexAttribPointer(GLuint(i), sizes[i], GL_FLOAT, GL_FALSE, kFloats * sizeof(float), reinterpret_cast<const void*>(size_t(at) * sizeof(float)));
    }
    gl::BindVertexArray(0);
    return true;
}

void WireRenderer::set_palette(bool on) {
    gl::UseProgram(prog_);
    gl::Uniform1f(gl::location(prog_, "palette"), on ? 1.f : 0.f);
}

void WireRenderer::draw(const engine::TextRun& run, const std::array<float, 4>& place, float scale, float number, const std::array<float, 9>& warp, const std::function<float(formats::Rgb, int)>& level) {
    if (!run.edges || run.edges->empty()) return;
    const float width = run.image == engine::TextRun::kDots ? float(run.phase) : std::max(.62f, 1.2f / scale), reach = width / 2 + 1 / scale;   // narrower than the original point, at least a good pixel
    verts_.clear();
    for (const render::OutlineEdge& e : *run.edges) {
        const float ax = float(run.x) + e.x0, ay = float(run.y) + e.y0, bx = float(run.x) + e.x1, by = float(run.y) + e.y1;
        const float len = std::hypot(bx - ax, by - ay), dx = len > 1e-4f ? (bx - ax) / len * reach : reach, dy = len > 1e-4f ? (by - ay) / len * reach : 0;
        const float corner[4][2] = {{ax - dx - dy, ay - dy + dx}, {ax - dx + dy, ay - dy - dx}, {bx + dx - dy, by + dy + dx}, {bx + dx + dy, by + dy - dx}};
        const formats::Rgb c0{e.c0[0], e.c0[1], e.c0[2]}, c1{e.c1[0], e.c1[1], e.c1[2]};
        for (const int i : {0, 1, 2, 2, 1, 3}) {
            verts_.insert(verts_.end(), {corner[i][0], corner[i][1], ax, ay, bx, by});
            for (const auto& c : {c0, c1}) for (int k = 0; k < 3; ++k) verts_.push_back(level(c, k));
        }
    }
    gl::UseProgram(prog_);
    const auto loc = [&](const char* n) { return gl::location(prog_, n); };
    gl::Uniform4f(loc("place"), place[0], place[1], place[2], place[3]);
    gl::UniformMatrix3fv(loc("warp"), 1, GL_FALSE, warp.data());
    gl::Uniform4f(loc("clip"), float(run.clip.x), float(run.clip.y), float(run.clip.w), float(run.clip.h));
    gl::Uniform1f(loc("number"), number);
    gl::Uniform1f(loc("scale"), scale);
    gl::Uniform1f(loc("width"), width);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts_.size() * sizeof(float)), verts_.data(), GL_STREAM_DRAW);
    gl::DrawArrays(GL_TRIANGLES, 0, GLsizei(verts_.size() / kFloats));
}

} // namespace sfa::remaster
