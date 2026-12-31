#include "globe_renderer.hpp"

#include "console_view.hpp"
#include "palette23.hpp"

#include <cmath>

namespace sfa::remaster {

namespace {
const char* kVs = R"(uniform vec4 place;
uniform vec4 box;
out vec2 at;
void main() {
    at = box.xy + vec2(gl_VertexID & 1, gl_VertexID >> 1) * box.zw;
    gl_Position = console_place(at, place);
})";
const char* kFs = R"(in vec2 at;
out vec4 color;
uniform vec4 clip;
uniform float number, scale;
uniform sampler2D cover;
uniform samplerCube surface, relief;
uniform vec3 globe;      // centre, radius in original points
uniform vec3 tint;
uniform mat3 turn;       // view → globe
uniform int kind;        // PlanetLook::Kind, 3 = sun
uniform float size, seed;
const float kPi = 3.14159265;
float hash(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float value(vec3 k, float lod) {
    if (kind == 1) return textureLod(surface, k, lod).a;                                        // coast
    if (kind == 2) return dot(textureLod(surface, k, lod).rgb, vec3(0.35, 0.5, 0.15));          // bands
    return textureLod(relief, k, lod).r;                                                        // heights
}
// the surface without its fine structure, otherwise the outlines become a tangle
float smooth_value(vec3 k) {
    if (kind == 3) return noise(k * 9.0 + seed) * 0.65 + noise(k * 17.0 + seed) * 0.35;
    float lod = max(log2(size / 64.0), 0.0), sum = 0.0, all = 0.0;
    vec3 a = normalize(abs(k.y) < 0.99 ? cross(vec3(0, 1, 0), k) : vec3(1, 0, 0)), b = cross(k, a);
    for (int i = -2; i <= 2; ++i) for (int j = -2; j <= 2; ++j) {
        float w = exp(-0.35 * float(i * i + j * j));
        sum += w * value(k + (a * float(i) + b * float(j)) * 0.022, lod); all += w;
    }
    return sum / all;
}
float mean_value() {
    float s = 0.0;
    for (int i = 0; i < 6; ++i) { vec3 k = vec3(0.0); k[i / 2] = i % 2 == 0 ? 1.0 : -1.0; s += value(k, 20.0); }
    return s / 6.0;
}
float slope(float v) { return max(length(vec2(dFdx(v), dFdy(v))), 1e-5); }
float stroke(float pixels, float width) { return clamp(0.5 - (pixels - width * scale * 0.5), 0.0, 1.0); }   // width in original points
float contour(float v, float level) { return stroke(abs(v - level) / slope(v), max(0.85, 1.4 / scale)); }
void main() {
    vec2 d = (at - globe.xy) / globe.z;
    float r = length(d), thin = max(0.5, 1.1 / scale);
    float line = 0.55 * stroke(abs(r - 1.0) * globe.z * scale, thin);
    // derivatives before every branch
    vec3 k = turn * vec3(d.x, -d.y, sqrt(max(1.0 - r * r, 0.0)));
    float lat = asin(clamp(k.y, -1.0, 1.0)) / (kPi / 12.0), lon = atan(k.z, k.x) / (kPi / 12.0), other = fract(lon / 24.0 + 1.0) * 24.0;   // 15° per step
    float dlat = slope(lat), dlon = min(slope(lon), slope(other)), v = smooth_value(k);
    float lines = max(stroke(abs(lat - round(lat)) / dlat, thin), stroke(abs(lon - round(lon)) / dlon, thin) * step(abs(lat), 5.02));
    float edge = kind == 1 ? contour(v, 0.5) : 0.0;
    if (kind == 3) edge = contour(v, 0.62);
    if (kind == 2) edge = max(contour(v, mean_value()), 0.0);
    if (kind == 0) { float m = mean_value(); edge = max(contour(v, m + 0.09), contour(v, m - 0.09)); }
    float inside = smoothstep(0.0, 0.10, 1.0 - r);   // at the rim everything runs together
    line = max(line, r < 1.0 ? max(0.42 * lines, edge * inside) : 0.0);
    if (line <= 0.0 || any(lessThan(at, clip.xy)) || any(greaterThanEqual(at, clip.xy + clip.zw))) discard;
    vec2 c = texelFetch(cover, clamp(ivec2(floor(at)), ivec2(0), textureSize(cover, 0) - 1), 0).rg * 255.0;
    if (c.r + c.g * 256.0 > number - 0.5) discard;
    color = vec4(in_room(ui23(tint)) * line, line);
})";
}

bool GlobeRenderer::init(std::string& err) {
    prog_ = gl::program((std::string("#version 330 core\n") + kConsoleGlsl + kVs).c_str(), (std::string("#version 330 core\n") + kPalette + kFs).c_str(), err);
    if (!prog_) { err = "globe: " + err; return false; }
    gl::UseProgram(prog_);
    gl::Uniform1i(gl::location(prog_, "cover"), 1);
    gl::Uniform1i(gl::location(prog_, "surface"), 2);
    gl::Uniform1i(gl::location(prog_, "relief"), 3);
    gl::Uniform1f(gl::location(prog_, "palette"), 1);
    gl::GenVertexArrays(1, &vao_);
    return true;
}

void GlobeRenderer::draw(const engine::TextRun& run, const std::array<float, 4>& place, float scale, float number, const float (&tone)[2], const std::array<float, 9>& warp,
                         const std::function<float(formats::Rgb, int)>& level) {
    if (!run.globe.sun && !maps_.size) return;
    const auto loc = [&](const char* n) { return gl::location(prog_, n); };
    gl::UseProgram(prog_);
    gl::ActiveTexture(GL_TEXTURE0 + 2);
    gl::BindTexture(GL_TEXTURE_CUBE_MAP, maps_.color);
    gl::ActiveTexture(GL_TEXTURE0 + 3);
    gl::BindTexture(GL_TEXTURE_CUBE_MAP, maps_.relief);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::Uniform4f(loc("place"), place[0], place[1], place[2], place[3]);
    gl::UniformMatrix3fv(loc("warp"), 1, GL_FALSE, warp.data());
    gl::Uniform4f(loc("box"), float(run.x), float(run.y), float(run.width), float(run.height));
    gl::Uniform4f(loc("clip"), float(run.clip.x), float(run.clip.y), float(run.clip.w), float(run.clip.h));
    gl::Uniform1f(loc("number"), number);
    gl::Uniform1f(loc("scale"), scale);
    gl::Uniform2f(loc("alert_tone"), tone[0], tone[1]);
    gl::Uniform3f(loc("globe"), float(run.x) + float(run.width) / 2, float(run.y) + float(run.height) / 2, float(run.phase));
    gl::Uniform3f(loc("tint"), level(run.color, 0), level(run.color, 1), level(run.color, 2));
    gl::Uniform1i(loc("kind"), run.globe.sun ? 3 : int(kind_));
    gl::Uniform1f(loc("size"), float(maps_.size));
    gl::Uniform1f(loc("seed"), float(run.globe.texture) * 7.3f);
    const float a = float(run.ms % 90000u) / 90000.f * 6.2831853f, c = std::cos(a), s = std::sin(a), ct = std::cos(.3f), st = std::sin(.3f);   // one turn in 90 s, seen slightly from above
    const float turn[9] = {c, 0, s, -s * st, ct, c * st, -s * ct, -st, c * ct};
    gl::UniformMatrix3fv(loc("turn"), 1, GL_FALSE, turn);
    gl::BindVertexArray(vao_);
    gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

} // namespace sfa::remaster
