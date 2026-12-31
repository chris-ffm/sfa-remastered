#include "warp_streaks.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace sfa::remaster {

namespace {
const char* kVs = R"(#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_col;
layout(location = 2) in float a_side;
uniform mat4 u_proj; uniform mat4 u_face;
out vec3 v_col; out float v_side; out float v_w;
void main() {
    gl_Position = u_proj * (u_face * vec4(a_pos, 1.0));
    v_w = gl_Position.w; v_col = a_col; v_side = a_side;
})";
const char* kFs = R"(#version 330 core
in vec3 v_col; in float v_side; in float v_w;
uniform float u_fcoef;
out vec4 o_col;
void main() {
    float s = 1.0 - v_side * v_side;
    o_col = vec4(v_col * s * s * s, 0.0);
    gl_FragDepth = log2(max(1e-6, 1.0 + v_w)) * u_fcoef * 0.5;
})";
constexpr float kNear = 2;
} // namespace

void WarpTrail::add(uint32_t ms, const game::Vec3& pos, const std::string& system) {
    if (system != system_ || (!path_.empty() && ms < path_.back().ms)) path_.clear();
    system_ = system;
    if (!path_.empty() && ms == path_.back().ms) return;
    path_.push_back({ms, pos});
    while (path_.size() > 2 && ms - path_[1].ms >= kKeep) path_.pop_front();
}

game::Vec3 WarpTrail::tail(uint32_t ms) const {
    if (path_.empty()) return {};
    for (size_t i = 0; i + 1 < path_.size(); ++i) {
        const At &a = path_[i], &b = path_[i + 1];
        if (ms - b.ms >= kKeep) continue;
        const double age = double(ms - a.ms), t = std::clamp((age - kKeep) / double(b.ms - a.ms), 0.0, 1.0);
        return {a.pos[0] + (b.pos[0] - a.pos[0]) * t, a.pos[1] + (b.pos[1] - a.pos[1]) * t, a.pos[2] + (b.pos[2] - a.pos[2]) * t};
    }
    return path_.back().pos;
}

std::vector<std::array<float, 3>> hull_points(const formats::Lwo& mesh, size_t count) {
    struct Tri { std::array<float, 3> a, b, c; };
    std::vector<Tri> tris;
    std::vector<double> sum;
    double area = 0;
    for (const auto& p : mesh.polys)
        for (size_t k = 1; k + 1 < p.verts.size(); ++k) {
            const Tri t{mesh.points[p.verts[0]], mesh.points[p.verts[k]], mesh.points[p.verts[k + 1]]};
            const double u[3] = {t.b[0] - t.a[0], t.b[1] - t.a[1], t.b[2] - t.a[2]}, w[3] = {t.c[0] - t.a[0], t.c[1] - t.a[1], t.c[2] - t.a[2]};
            const double s = std::hypot(u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]);
            if (!(s > 0)) continue;
            tris.push_back(t);
            sum.push_back(area += s);
        }
    std::vector<std::array<float, 3>> out;
    if (tris.empty()) return out;
    std::mt19937 rng(2285);   // own generator: the random numbers of the game stay untouched
    auto unit = [&] { return double(rng()) / 4294967296.0; };
    for (size_t i = 0; i < count; ++i) {
        const Tri& t = tris[std::min(tris.size() - 1, size_t(std::upper_bound(sum.begin(), sum.end(), (double(i) + unit()) / double(count) * area) - sum.begin()))];
        float u = float(unit()), w = float(unit());
        if (u + w > 1) { u = 1 - u; w = 1 - w; }
        std::array<float, 3> q{};
        for (size_t k = 0; k < 3; ++k) q[k] = t.a[k] + (t.b[k] - t.a[k]) * u + (t.c[k] - t.a[k]) * w;
        out.push_back(q);
    }
    return out;
}

bool StreakRenderer::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) return false;
    gl::GenVertexArrays(1, &vao_); gl::GenBuffers(1, &vbo_);
    gl::BindVertexArray(vao_); gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    const GLint size[3] = {3, 3, 1};
    size_t at = 0;
    for (GLuint i = 0; i < 3; ++i) {
        gl::EnableVertexAttribArray(i);
        gl::VertexAttribPointer(i, size[i], GL_FLOAT, GL_FALSE, 7 * sizeof(float), reinterpret_cast<void*>(at * sizeof(float)));
        at += size_t(size[i]);
    }
    gl::BindVertexArray(0);
    return true;
}

void StreakRenderer::quad(const V3& a0, const V3& a1, const V3& ca, const V3& b0, const V3& b1, const V3& cb) {
    auto v = [&](const V3& p, const V3& c, float side) { verts_.insert(verts_.end(), {p[0], p[1], p[2], c[0], c[1], c[2], side}); };
    v(a0, ca, -1); v(a1, ca, 1); v(b1, cb, 1);
    v(a0, ca, -1); v(b1, cb, 1); v(b0, cb, -1);
}

void StreakRenderer::line(const V3& a0, const V3& ca0, const V3& b0, const V3& cb0, float half, float pixel) {
    V3 a = a0, b = b0, ca = ca0, cb = cb0;
    if (a[2] > -kNear && b[2] > -kNear) return;
    auto clip = [](V3& p, V3& c, const V3& q, const V3& d) {
        if (p[2] <= -kNear) return;
        const float t = (-kNear - q[2]) / (p[2] - q[2]);
        for (size_t k = 0; k < 3; ++k) { p[k] = q[k] + (p[k] - q[k]) * t; c[k] = d[k] + (c[k] - d[k]) * t; }
    };
    clip(a, ca, b, cb); clip(b, cb, a, ca);
    const V3 d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    V3 n{d[1] * a[2] - d[2] * a[1], d[2] * a[0] - d[0] * a[2], d[0] * a[1] - d[1] * a[0]};   // across the streak and the line of sight
    const float l = std::hypot(n[0], n[1], n[2]);
    if (!(l > 1e-6f)) return;
    auto end = [&](const V3& p, const V3& c, V3& p0, V3& p1) {   // never thinner than a good pixel, then fainter instead
        const float w = std::max(half, 1.3f * pixel * -p[2]), k = half / w;
        for (size_t i = 0; i < 3; ++i) { p0[i] = p[i] - n[i] / l * w; p1[i] = p[i] + n[i] / l * w; }
        return V3{c[0] * k, c[1] * k, c[2] * k};
    };
    V3 p0, p1, q0, q1;
    const V3 u = end(a, ca, p0, p1), v = end(b, cb, q0, q1);
    quad(p0, p1, u, q0, q1, v);
}

void StreakRenderer::draw(const std::array<float, 16>& face, const std::array<float, 16>& proj, float fcoef) {
    if (verts_.empty()) return;
    gl::UseProgram(prog_);
    gl::UniformMatrix4fv(gl::location(prog_, "u_proj"), 1, GL_FALSE, proj.data());
    gl::UniformMatrix4fv(gl::location(prog_, "u_face"), 1, GL_FALSE, face.data());
    gl::Uniform1f(gl::location(prog_, "u_fcoef"), fcoef);
    gl::BlendFunc(GL_ONE, GL_ONE);   // light, coverage 0
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts_.size() * sizeof(float)), verts_.data(), GL_STREAM_DRAW);
    gl::DrawArrays(GL_TRIANGLES, 0, GLsizei(verts_.size() / 7));
}

} // namespace sfa::remaster
