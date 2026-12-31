#include "lens_flare.hpp"

namespace sfa::remaster {
namespace {

const char* kVs = R"(#version 330 core
uniform vec2 u_at, u_mid, u_half;   // light source; centre and half size of the element in half picture heights
uniform float u_aspect, u_radius;
uniform sampler2D u_scene, u_ramp;
out vec2 v_p; flat out float v_seen;
void main() {
    // visible fraction: 32 samples on the light source, bright = free
    float seen = 0.0;
    vec2 k = vec2(1.0 / u_aspect, 1.0);
    for (int i = 0; i < 32; ++i) {
        float a = float(i) * 2.39996, r = u_radius * 0.9 * sqrt((float(i) + 0.5) / 32.0);
        vec2 q = u_at + vec2(cos(a), sin(a)) * r * k;
        if (abs(q.x) > 1.0 || abs(q.y) > 1.0) continue;
        vec3 c = textureLod(u_scene, q * 0.5 + 0.5, 0.0).rgb;
        seen += smoothstep(0.55, 0.95, max(c.r, max(c.g, c.b)));
    }
    v_seen = smoothstep(0.0, 1.0, seen / 32.0) * texture(u_ramp, vec2(0.99, 0.5)).r;
    v_p = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0;
    gl_Position = v_seen > 0.0 ? vec4((u_mid + v_p * u_half) * k, 0.0, 1.0) : vec4(2.0, 2.0, 2.0, 1.0);
})";

const char* kFs = R"(#version 330 core
in vec2 v_p; flat in float v_seen;
uniform int u_part;   // 0 streak, 1 rays, 2 spot
uniform vec3 u_color; uniform vec2 u_half; uniform float u_radius;
out vec4 o_col;
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
void main() {
    float a = 0.0;
    vec3 tint = vec3(1.0);
    if (u_part == 0) {
        float x = abs(v_p.x), y = v_p.y * u_half.y, fall = pow(1.0 - x, 2.5);
        float thin = 0.0025 + 0.35 * u_radius * exp(-x * u_half.x / (u_radius * 1.6 + 0.02));   // converging out of the source
        a = fall * (0.75 * exp(-y * y / (thin * thin)) + 0.10 * exp(-abs(y) / 0.03));
        a *= smoothstep(1.0, 0.7, abs(v_p.y));
        tint = mix(vec3(0.40, 0.62, 1.0), vec3(1.0), exp(-x * 9.0));
    } else if (u_part == 1) {
        float r = length(v_p), w = atan(v_p.y, v_p.x), rays = 0.0;
        for (int i = 0; i < 3; ++i) rays += pow(abs(sin(w * (3.0 + float(i) * 2.0) + float(i) * 1.7)), 24.0) * (0.5 - 0.12 * float(i));
        a = pow(max(1.0 - r, 0.0), 3.0) * (0.30 + 0.55 * rays);
    } else {
        float r = length(v_p);
        a = smoothstep(1.0, 0.86, r) * (0.35 + 0.65 * pow(min(r, 1.0), 5.0));
        tint = mix(vec3(1.0), vec3(1.15, 1.0, 0.8), smoothstep(0.75, 1.0, r));   // slight colour fringe
    }
    vec3 c = u_color * tint * a * v_seen;
    o_col = vec4(clamp(c + (hash(gl_FragCoord.xy) - 0.5) / 255.0 * step(0.002, a), 0.0, 1.0), 1.0);
})";

} // namespace

bool LensFlare::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) { err = "Linsenreflex: " + err; return false; }
    gl::GenVertexArrays(1, &vao_);
    return true;
}

void LensFlare::draw(const std::vector<Source>& sources, GLuint scene, GLuint ramp, float aspect) {
    if (sources.empty()) return;
    gl::UseProgram(prog_);
    auto U = [&](const char* n) { return gl::location(prog_, n); };
    gl::Uniform1i(U("u_scene"), 0);
    gl::Uniform1i(U("u_ramp"), 1);
    gl::ActiveTexture(GL_TEXTURE0 + 1);
    gl::BindTexture(GL_TEXTURE_2D, ramp);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, scene);
    gl::Uniform1f(U("u_aspect"), aspect);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);   // light over light without burning out
    gl::BindVertexArray(vao_);
    for (const Source& s : sources) {
        const std::array<float, 2> p{s.at[0] * aspect, s.at[1]};
        gl::Uniform2f(U("u_at"), s.at[0], s.at[1]);
        gl::Uniform1f(U("u_radius"), s.radius);
        auto part = [&](int kind, float x, float y, float hw, float hh, std::array<float, 3> c, float k) {
            gl::Uniform1i(U("u_part"), kind);
            gl::Uniform2f(U("u_mid"), x, y);
            gl::Uniform2f(U("u_half"), hw, hh);
            gl::Uniform3f(U("u_color"), c[0] * k, c[1] * k, c[2] * k);
            gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        };
        part(0, p[0], p[1], s.ghosts ? 1.5f : 0.25f + 6 * s.radius, 0.12f + s.radius * 0.5f, s.color, s.strength);
        if (!s.ghosts) continue;
        part(1, p[0], p[1], s.radius * 2.2f + 0.30f, s.radius * 2.2f + 0.30f, s.color, 0.55f * s.strength);
        struct Ghost { float at, size, k; std::array<float, 3> tint; };   // at: 0 = source, 1 = picture centre, 2 = opposite
        static constexpr Ghost kGhosts[] = {{0.55f, 0.035f, 0.10f, {0.5f, 0.8f, 1.f}}, {0.78f, 0.075f, 0.045f, {0.6f, 1.f, 0.8f}}, {1.30f, 0.05f, 0.08f, {1.f, 0.75f, 0.5f}},
                                            {1.62f, 0.13f, 0.035f, {0.55f, 0.7f, 1.f}}, {2.05f, 0.21f, 0.025f, {0.9f, 0.6f, 1.f}}};
        for (const Ghost& g : kGhosts)
            part(2, p[0] * (1 - g.at), p[1] * (1 - g.at), g.size, g.size * 1.25f, {s.color[0] * g.tint[0], s.color[1] * g.tint[1], s.color[2] * g.tint[2]}, g.k * s.strength);
    }
    gl::Disable(GL_BLEND);
    gl::BindVertexArray(0);
}

} // namespace sfa::remaster
