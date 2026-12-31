#include "star_sky.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <vector>

namespace sfa::remaster {
namespace {

constexpr int kFaint = 6000;   // additionally generated faint stars
constexpr int kStride = 7;     // direction 3, colour 3, brightness 1

// mapping like the picture (space_renderer.cpp: central or composition shader of the wide view); camera frame x right, y up,
// z forward
const char* kStarVs = R"(#version 330 core
layout(location = 0) in vec3 a_dir;
layout(location = 1) in vec3 a_col;
layout(location = 2) in float a_b;
uniform mat3 u_rot; uniform int u_wide; uniform float u_tan, u_s, u_aspect, u_px; uniform vec4 u_vp;
out vec3 v_col; out vec2 v_c; out float v_sig, v_b;
void main() {
    vec3 c = u_rot * a_dir;
    vec2 ndc = vec2(0.0);
    bool ok;
    if (u_wide == 0) {
        ok = c.z > 1e-4;
        ndc = c.xy / max(c.z, 1e-4) / u_tan;
    } else {
        float th = acos(clamp(c.z / length(c), -1.0, 1.0));
        ok = th < 3.0;
        float q = length(c.xy);
        if (q > 0.0) ndc = c.xy / q * tan(th * 0.5) / u_s;
    }
    ndc.x /= u_aspect;
    v_sig = u_px * (0.65 + 0.6 * a_b);   // core: soft profile, never smaller than a good half pixel
    v_b = a_b;
    v_col = a_col;
    v_c = u_vp.xy + (ndc * 0.5 + 0.5) * u_vp.zw;
    gl_Position = ok ? vec4(ndc, 0.0, 1.0) : vec4(2.0, 2.0, 2.0, 1.0);
    gl_PointSize = 2.0 * ceil(v_sig * (3.0 + 12.0 * a_b * a_b * a_b)) + 1.0;
})";
const char* kStarFs = R"(#version 330 core
in vec3 v_col; in vec2 v_c; in float v_sig, v_b;
uniform float u_stars;
out vec4 o_col;
void main() {
    vec2 d = gl_FragCoord.xy - v_c;
    float r2 = dot(d, d);
    float core = exp(-r2 / (2.0 * v_sig * v_sig));
    float halo = 0.06 * v_b * v_b * exp(-sqrt(r2) / (3.0 * v_sig));   // halo noticeable only for bright stars
    o_col = vec4(pow(v_col * v_b * (core + halo), vec3(2.2)) * u_stars, 0.0);   // linear
})";

// background: per pixel the view direction (inverse of the mapping), from it band, clouds and dust lanes
const char* kBgVs = R"(#version 330 core
out vec2 v_ndc;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    v_ndc = p;
    gl_Position = vec4(p, 0.0, 1.0);
})";
const std::string kView = R"(#version 330 core
in vec2 v_ndc;
uniform mat3 u_rot; uniform int u_wide; uniform float u_tan, u_s, u_aspect;
vec3 view() {   // direction of the pixel in the world
    vec3 c;
    if (u_wide == 0) c = normalize(vec3(v_ndc.x * u_aspect * u_tan, v_ndc.y * u_tan, 1.0));
    else {
        vec2 q = v_ndc * vec2(u_aspect, 1.0);
        float r = length(q), th = 2.0 * atan(r * u_s);
        c = vec3(r > 0.0 ? q / r * sin(th) : vec2(0.0), cos(th));
    }
    return transpose(u_rot) * c;
}
)";
const std::string kBgFs = kView + R"(
uniform vec3 u_bg, u_band, u_core, u_pos;   // u_pos: Kameralage / 1500
uniform int u_nebula; uniform float u_time, u_strength;   // wisps or Milky Way, 1 = default
out vec4 o_col;
float hash(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float fbm(vec3 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 5; ++i) { s += a * noise(p); p = p * 2.03 + vec3(1.7, 9.2, 3.1); a *= 0.5; }
    return s;
}
// nebula system (space colour set): wisps in space instead of a flat area. The view ray runs through a fixed noise field, in flight the
// wisps therefore pass by. On average the space colour of the game remains, view and cutting distance of the ships do not change.
vec3 nebula(vec3 w) {
    float through = 1.0, t = 0.33;   // without random offset: it would be coarser than the finest wisps and give grain
    vec3 base = pow(u_bg, vec3(2.2)), sum = vec3(0.0);
    const vec3 sun = vec3(0.48, 0.72, 0.50);
    for (int i = 0; i < 12; ++i) {
        vec3 p = u_pos + w * t, q = p * 2.3 + 1.5 * vec3(noise(p * 1.4 + 5.0), noise(p * 1.4 + 25.0), noise(p * 1.4 + 45.0));   // verwirbelt
        float n = fbm(q), thread = 1.0 - abs(2.0 * noise(q * 2.7 + 2.5 * n) - 1.0);   // filaments at the edges of the wisps
        float d = smoothstep(0.47, 0.62, n + 0.10 * (thread * thread - 0.35)) * smoothstep(0.2, 1.5, t);   // thin close in front of the camera
        float shade = clamp((n - 0.5 * noise(q + sun * 0.45) - 0.25 * noise((q + sun * 0.45) * 2.03 + vec3(1.7, 9.2, 3.1)) - 0.12) * 3.6 + 0.35, 0.0, 1.0);   // thinner towards the bright side = lit
        float ember = smoothstep(0.66, 0.92, noise(p * 1.1 + 60.0));   // stars in the gas: places lit from inside
        float lit = 0.06 + 1.7 * shade * shade * shade + 1.3 * thread * thread * thread * shade + 1.7 * ember * (0.2 + shade);
        vec3 hue = mix(base * vec3(0.70, 0.9, 1.30), base * vec3(1.35, 1.05, 0.95) + 0.006, smoothstep(0.3, 0.7, noise(p * 0.5 + 21.0)));
        hue = mix(hue, vec3(dot(base, vec3(0.4))) * vec3(1.4, 0.75, 0.80) + base * 0.7, 0.6 * ember);
        float a = 1.0 - exp(-d * 1.7);
        sum += through * a * hue * lit;
        through *= 1.0 - a;
        t += 0.30 + 0.05 * float(i);
    }
    vec3 c = sum * 1.05 + through * base * 0.40;
    for (int k = 0; k < 2; ++k) {   // distant sheet lightning
        float slot = floor(u_time / 3.7 + float(k) * 0.5), ph = fract(u_time / 3.7 + float(k) * 0.5);
        vec3 dir = normalize(vec3(hash(vec3(slot, 1.0, float(k))), hash(vec3(slot, 2.0, float(k))), hash(vec3(slot, 3.0, float(k)))) - 0.5);
        float flash = exp(-ph * 22.0) + 0.7 * exp(-abs(ph - 0.09) * 60.0);
        c += (base * 5.0 + 0.05) * flash * pow(max(dot(w, dir), 0.0), 24.0) * (0.3 + 1.4 * fbm(w * 5.0 + slot));
    }
    return c;
}
void main() {
    vec3 w = view();
    if (u_nebula != 0) {
        vec3 fog = nebula(w);
        if (u_strength != 1.0) { vec3 base = pow(u_bg, vec3(2.2)); fog = max(base + (fog - base) * u_strength, vec3(0.0)); }
        o_col = vec4(fog, 1.0);
        return;
    }
    // Milky Way: bright star clouds in a band, in front branching dust lanes, a thick bright middle
    float lat = dot(w, u_band), near = dot(w, u_core);
    vec3 col = vec3(0.0);
    if (abs(lat) < 0.55) {
        vec3 flow = vec3(fbm(w * 3.1), fbm(w * 3.1 + 17.0), fbm(w * 3.1 + 41.0)) - 0.48;
        float y = lat + 0.10 * flow.x, rest = smoothstep(0.55, 0.35, abs(lat));
        float bulge = exp(-(1.0 - near) * 9.0 - y * y * 26.0), along = 0.30 + 0.70 * smoothstep(-0.6, 0.9, near);
        float thin = exp(-y * y / 0.0085), thick = exp(-abs(y) / 0.13);
        float cloud = fbm(w * 8.0 + flow * 3.0), fine = fbm(w * 31.0 + flow * 5.0);
        float light = (thin * (0.25 + 1.5 * smoothstep(0.32, 0.68, cloud)) + 0.34 * thick * (0.4 + cloud) + 1.7 * bulge) * along * (0.62 + 0.80 * fine);
        float rift = y + 0.05 * flow.y + 0.012, web = fbm(w * 6.0 + flow * 5.5 + 9.0), twig = fbm(w * 19.0 + flow * 9.0 + 3.0);
        float dust = smoothstep(0.40, 0.62, 0.68 * web + 0.32 * twig + 0.10 * exp(-rift * rift / 0.0016)) * exp(-rift * rift / 0.014);
        vec3 tint = mix(vec3(0.62, 0.76, 1.12), vec3(1.12, 0.88, 0.62), clamp(bulge * 1.3 + 0.35 * (cloud - 0.3), 0.0, 1.0));
        col = tint * light * (1.0 - vec3(0.80, 0.88, 0.94) * dust);
        float knot = smoothstep(0.70, 0.86, noise(w * 17.0 + flow * 6.0)) * thin * (1.0 - 0.6 * dust);
        col += vec3(1.0, 0.26, 0.34) * knot * 0.45 * along;   // hydrogen clouds
        col *= 0.0105 * rest;
    }
    o_col = vec4(col, 1.0);   // linear
})";
// what is drawn into the picture: the stored Milky Way (sky cube) or the nebula computed in half the resolution
const std::string kSkyFs = kView + R"(
uniform samplerCube u_sky; uniform vec3 u_bg; uniform float u_strength;
out vec4 o_col;
void main() { o_col = vec4(pow(max(u_bg, vec3(0.0)), vec3(2.2)) + (u_strength > 0.0 ? texture(u_sky, view()).rgb * u_strength : vec3(0.0)), 1.0); })";
const char* kMistFs = R"(#version 330 core
in vec2 v_ndc;
uniform sampler2D u_mist;
out vec4 o_col;
void main() { o_col = vec4(texture(u_mist, v_ndc * 0.5 + 0.5).rgb, 1.0); })";

// hue by star temperature (slightly: bluish, white, yellowish, orange)
std::array<float, 3> tone(double t) {
    if (t < 0.15) return {0.72f, 0.82f, 1.0f};
    if (t < 0.55) return {0.95f, 0.97f, 1.0f};
    if (t < 0.85) return {1.0f, 0.93f, 0.8f};
    return {1.0f, 0.8f, 0.6f};
}

double hash01(const std::array<float, 3>& p) {
    uint32_t h = 2166136261u;
    for (float f : p) { uint32_t u; std::memcpy(&u, &f, 4); h = (h ^ u) * 16777619u; h ^= h >> 15; }
    return double(h % 100000) / 100000.0;
}

} // namespace

bool StarSky::init(std::string& err) {
    bg_prog_ = gl::program(kBgVs, kBgFs.c_str(), err);
    if (!bg_prog_) { err = "starry sky: " + err; return false; }
    sky_prog_ = gl::program(kBgVs, kSkyFs.c_str(), err);
    if (sky_prog_) mist_prog_ = gl::program(kBgVs, kMistFs, err);
    if (!mist_prog_) { err = "starry sky: " + err; return false; }
    star_prog_ = gl::program(kStarVs, kStarFs, err);
    if (!star_prog_) { err = "starry sky: " + err; return false; }
    gl::GenVertexArrays(1, &empty_vao_);
    gl::GenVertexArrays(1, &vao_);
    gl::GenBuffers(1, &vbo_);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    for (GLuint i = 0; i < 3; ++i) gl::EnableVertexAttribArray(i);
    const GLsizei stride = kStride * sizeof(float);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(3 * sizeof(float)));
    gl::VertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(6 * sizeof(float)));
    gl::BindVertexArray(0);
    return true;
}

void StarSky::build(const game::Starfield& field, uint64_t key) {
    std::mt19937 rng(uint32_t(key ^ (key >> 32)));
    std::uniform_real_distribution<double> u01(0.0, 1.0);
    std::normal_distribution<double> nd;
    auto unit = [&] {
        double v[3], l;
        do { v[0] = nd(rng); v[1] = nd(rng); v[2] = nd(rng); l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); } while (l < 1e-6);
        return std::array<double, 3>{v[0] / l, v[1] / l, v[2] / l};
    };
    // band and brightest spot per system (the star field of the original is seeded differently per system)
    const auto b = unit();
    auto c = unit();
    const double dc = c[0] * b[0] + c[1] * b[1] + c[2] * b[2];
    for (int i = 0; i < 3; ++i) c[size_t(i)] -= dc * b[size_t(i)];
    const double lc = std::max(1e-6, std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]));
    band_ = {float(b[0]), float(b[1]), float(b[2])};
    core_ = {float(c[0] / lc), float(c[1] / lc), float(c[2] / lc)};

    std::vector<float> v;
    v.reserve(size_t(kFaint + 200) * kStride);
    auto add = [&](const std::array<float, 3>& d, const std::array<float, 3>& col, double bright) {
        v.insert(v.end(), {d[0], d[1], d[2], col[0], col[1], col[2], float(bright)});
    };
    // the bright ones: stars of the original (position and colour from there)
    for (const auto& s : field.stars) {
        if (s.type < 1 || s.type > 3) continue;
        const double h = hash01(s.pos);
        if (s.type == 1) add(s.pos, tone(h), 0.55 + 0.45 * hash01({s.pos[2], s.pos[0], s.pos[1]}));
        else if (s.type == 2) add(s.pos, tone(h), 0.7);
        else {
            auto e = [](uint32_t x) { return float(x & 31) / 31.f; };
            std::array<float, 3> col{e(s.value >> 10), e(s.value >> 5), e(s.value)};
            const float m = std::max({col[0], col[1], col[2], 1e-3f});
            for (auto& x : col) x /= m;
            add(s.pos, col, 0.5 + 0.5 * double(m));
        }
    }
    // the faint ones: brightness by a power law (many faint, few bright), clustered towards the band
    for (int n = 0; n < kFaint;) {
        const auto d = unit();
        const double lat = d[0] * b[0] + d[1] * b[1] + d[2] * b[2];
        if (u01(rng) > 0.3 + 0.7 * std::exp(-lat * lat / 0.05)) continue;
        const double bright = std::min(0.45, 0.055 * std::pow(std::max(1e-4, u01(rng)), -0.55));
        add({float(d[0]), float(d[1]), float(d[2])}, tone(u01(rng)), bright);
        ++n;
    }
    count_ = int(v.size() / kStride);
    stored_ = false;   // other band
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.data(), GL_STATIC_DRAW);
    key_ = key;
}

namespace {
std::array<float, 9> turn_of(const render::Mat3& rot) {
    std::array<float, 9> r{};
    for (size_t i = 0; i < 9; ++i) r[i] = float(rot[i]);
    return r;
}
} // namespace

void StarSky::prepare(const game::Starfield* field, const render::Mat3& rot, bool wide, double tan_half, double stereo_s,
                      const std::array<int, 4>& vp, const std::array<float, 3>& bg, const render::Vec3& pos, float seconds) {
    const bool nebula = bg[0] + bg[1] + bg[2] > 0;
    if (field) {   // id of the star field: position and type of the entries (brightness twinkles per frame and does not count)
        uint64_t h = 1469598103934665603ull;
        for (const auto& s : field->stars) {
            for (float f : s.pos) { uint32_t u; std::memcpy(&u, &f, 4); h = (h ^ u) * 1099511628211ull; }
            h = (h ^ uint64_t(s.type)) * 1099511628211ull;
        }
        if (h != key_ || !count_) build(*field, h);
    }
    const float aspect = float(vp[2]) / float(std::max(1, vp[3]));
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::BindVertexArray(empty_vao_);
    gl::ActiveTexture(GL_TEXTURE0);
    auto compute = [&](const float* turn, bool in_wide, float tan, float side) {   // band or wisps into the bound target
        gl::UseProgram(bg_prog_);
        gl::UniformMatrix3fv(gl::location(bg_prog_, "u_rot"), 1, GL_FALSE, turn);
        gl::Uniform1i(gl::location(bg_prog_, "u_wide"), in_wide ? 1 : 0);
        gl::Uniform1f(gl::location(bg_prog_, "u_tan"), tan);
        gl::Uniform1f(gl::location(bg_prog_, "u_s"), float(stereo_s));
        gl::Uniform1f(gl::location(bg_prog_, "u_aspect"), side);
        gl::Uniform3f(gl::location(bg_prog_, "u_bg"), bg[0], bg[1], bg[2]);
        gl::Uniform3f(gl::location(bg_prog_, "u_band"), band_[0], band_[1], band_[2]);
        gl::Uniform3f(gl::location(bg_prog_, "u_core"), core_[0], core_[1], core_[2]);
        gl::Uniform1i(gl::location(bg_prog_, "u_nebula"), nebula ? 1 : 0);
        gl::Uniform1f(gl::location(bg_prog_, "u_strength"), nebula_);
        gl::Uniform1f(gl::location(bg_prog_, "u_time"), seconds);
        gl::Uniform3f(gl::location(bg_prog_, "u_pos"), float(pos[0] / 1500), float(pos[1] / 1500), float(pos[2] / 1500));
        gl::DrawArrays(GL_TRIANGLES, 0, 3);
    };
    auto into = [&](GLenum kind, GLuint tex, int w, int h) {
        gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
        gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, kind, tex, 0);
        gl::Viewport(0, 0, w, h);
    };
    auto smooth = [](GLenum kind) {
        for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(kind, f, GL_LINEAR);
        for (GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(kind, f, GL_CLAMP_TO_EDGE);
    };
    if (!fbo_) gl::GenFramebuffers(1, &fbo_);
    if (nebula && nebula_ > 0) {   // moves with the ship and the time: every frame, the wisps are soft enough for half the resolution
        const int w = std::max(1, vp[2] / 2), h = std::max(1, vp[3] / 2);
        if (!mist_) gl::GenTextures(1, &mist_);
        gl::BindTexture(GL_TEXTURE_2D, mist_);
        if (w != mist_w_ || h != mist_h_) {
            gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_FLOAT, nullptr);
            smooth(GL_TEXTURE_2D);
            mist_w_ = w; mist_h_ = h;
        }
        into(GL_TEXTURE_2D, mist_, w, h);
        compute(turn_of(rot).data(), wide, float(tan_half), aspect);
    } else if (!nebula && milky_way_ > 0 && !stored_) {   // the same from everywhere in the system: once into a cube
        if (!cube_) {
            gl::GenTextures(1, &cube_);
            gl::BindTexture(GL_TEXTURE_CUBE_MAP, cube_);
            for (GLenum i = 0; i < 6; ++i)
                gl::TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, 0x8C3A /* GL_R11F_G11F_B10F */, kSkySize, kSkySize, 0, GL_RGB, GL_FLOAT, nullptr);
            smooth(GL_TEXTURE_CUBE_MAP);
            gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        }
        static constexpr float kSides[6][9] = {   // right, up, forward of the sides of a GL cube
            {0, 0, -1, 0, -1, 0, 1, 0, 0}, {0, 0, 1, 0, -1, 0, -1, 0, 0}, {1, 0, 0, 0, 0, 1, 0, 1, 0},
            {1, 0, 0, 0, 0, -1, 0, -1, 0}, {1, 0, 0, 0, -1, 0, 0, 0, 1}, {-1, 0, 0, 0, -1, 0, 0, 0, -1}};
        for (GLenum i = 0; i < 6; ++i) {
            const float* a = kSides[i];
            const float turn[9] = {a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8]};
            into(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, cube_, kSkySize, kSkySize);
            compute(turn, false, 1, 1);
        }
        stored_ = true;
    }
    gl::BindVertexArray(0);
}

void StarSky::draw(const game::Starfield* field, const render::Mat3& rot, bool wide, double tan_half, double stereo_s,
                   const std::array<int, 4>& vp, const std::array<float, 3>& bg, float stars) {
    const bool nebula = bg[0] + bg[1] + bg[2] > 0;
    const float aspect = float(vp[2]) / float(std::max(1, vp[3]));
    const std::array<float, 9> r = turn_of(rot);
    auto common = [&](GLuint p) {
        gl::UseProgram(p);
        gl::UniformMatrix3fv(gl::location(p, "u_rot"), 1, GL_FALSE, r.data());
        gl::Uniform1i(gl::location(p, "u_wide"), wide ? 1 : 0);
        gl::Uniform1f(gl::location(p, "u_tan"), float(tan_half));
        gl::Uniform1f(gl::location(p, "u_s"), float(stereo_s));
        gl::Uniform1f(gl::location(p, "u_aspect"), aspect);
    };
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::BindVertexArray(empty_vao_);
    gl::ActiveTexture(GL_TEXTURE0);
    if (nebula && nebula_ > 0) {
        gl::UseProgram(mist_prog_);
        gl::Uniform1i(gl::location(mist_prog_, "u_mist"), 0);
        gl::BindTexture(GL_TEXTURE_2D, mist_);
    } else {
        common(sky_prog_);
        gl::Uniform3f(gl::location(sky_prog_, "u_bg"), bg[0], bg[1], bg[2]);
        gl::Uniform1f(gl::location(sky_prog_, "u_strength"), nebula || !stored_ ? 0.f : milky_way_);
        gl::Uniform1i(gl::location(sky_prog_, "u_sky"), 0);
        gl::Enable(0x884F);   // GL_TEXTURE_CUBE_MAP_SEAMLESS
        gl::BindTexture(GL_TEXTURE_CUBE_MAP, cube_);
    }
    gl::DrawArrays(GL_TRIANGLES, 0, 3);

    if (field && count_ && !nebula) {   // no stars can be seen in the nebula
        common(star_prog_);
        gl::Uniform1f(gl::location(star_prog_, "u_stars"), stars);
        gl::Uniform1f(gl::location(star_prog_, "u_px"), std::max(1.f, float(vp[3]) / 1080.f));
        gl::Uniform4f(gl::location(star_prog_, "u_vp"), float(vp[0]), float(vp[1]), float(vp[2]), float(vp[3]));
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_ONE, GL_ONE);
        gl::Enable(0x8642);   // GL_PROGRAM_POINT_SIZE
        gl::BindVertexArray(vao_);
        gl::DrawArrays(GL_POINTS, 0, count_);
        gl::Disable(GL_BLEND);
    }
    gl::BindVertexArray(0);
}

} // namespace sfa::remaster
