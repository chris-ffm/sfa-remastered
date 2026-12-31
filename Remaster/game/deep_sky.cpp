#include "deep_sky.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <random>

namespace sfa::remaster {
namespace {

constexpr int kSize = 1536;

const char* kVs = R"(#version 330 core
out vec2 v_uv;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    v_uv = p * 0.5 + 0.5;   // row 0 = top in the original picture
    gl_Position = vec4(p, 0.0, 1.0);
})";

const char* kFs = R"(#version 330 core
in vec2 v_uv;
uniform sampler2D u_guide; uniform int u_kind; uniform vec3 u_seed; uniform float u_lods, u_two;   // u_two: 1 = two star clusters
out vec4 o_col;
float hash(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
const mat3 kTurn = mat3(0.00, 0.80, 0.60, -0.80, 0.36, -0.48, -0.60, -0.48, 0.64);
float fbm(vec3 p, int n) { float s = 0.0, a = 0.5, t = 0.0; for (int i = 0; i < n; ++i) { s += a * noise(p); t += a; p = kTurn * p * 2.03 + 3.1; a *= 0.53; } return s / t; }
float ridge(vec3 p, int n) {   // bright filaments
    float s = 0.0, a = 0.5, t = 0.0, w = 1.0;
    for (int i = 0; i < n; ++i) { float r = 1.0 - abs(noise(p) * 2.0 - 1.0); r *= r; s += a * r * w; t += a; w = clamp(r * 1.5, 0.0, 1.0); p = kTurn * p * 2.1 + 1.7; a *= 0.55; }
    return s / t;
}
vec3 guide(vec2 uv, float lod) {
    vec2 e = smoothstep(vec2(0.0), vec2(0.06), 0.5 - abs(uv - 0.5));
    return max(pow(textureLod(u_guide, clamp(uv, 0.0, 1.0), max(u_lods - lod, 0.0)).rgb, vec3(2.2)) - 0.0025, 0.0) * e.x * e.y;   // lod = log2 of the pixels per edge
}
float lum(vec3 c) { return dot(c, vec3(0.30, 0.59, 0.11)); }
vec3 nebula(vec2 p) {
    vec3 q = vec3(p, 0.0) + u_seed;
    vec2 flow = vec2(fbm(q * 2.6, 5), fbm(q * 2.6 + 31.0, 5)) - 0.5, fine = vec2(fbm(q * 9.0 + 7.0, 5), fbm(q * 9.0 + 57.0, 5)) - 0.5;
    vec2 uv = v_uv + flow * 0.10 + fine * 0.045;
    vec3 near = guide(uv, 5.6), wide = guide(v_uv + flow * 0.16, 3.6);
    // several layers behind each other: gas glows in filaments, cold dust in front darkens
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        vec3 s = vec3(p * (1.0 + 0.10 * float(i)), float(i) * 0.7) + u_seed + vec3(flow, 0.0) * 1.3;
        float gas = fbm(s * 3.2, 6), thread = ridge(s * 4.2 + 5.0, 6), dust = smoothstep(0.48, 0.70, fbm(s * 4.6 + 19.0, 6));
        vec3 here = mix(wide, near, 0.80) * (0.18 + 1.5 * smoothstep(0.32, 0.72, gas) + 2.4 * thread * thread * thread);
        sum = sum * (1.0 - 0.72 * dust) + here * 0.42;
    }
    float l = lum(near);
    vec3 tone = near / max(max(near.r, max(near.g, near.b)), 1e-4);
    // ionisation: hot centre brighter and paler, edges in a neighbouring hue
    sum = mix(sum, vec3(lum(sum)) * mix(tone, vec3(1.0, 0.92, 0.88), 0.55) * 1.5, smoothstep(0.10, 0.55, l) * 0.6);
    sum += lum(sum) * tone.brg * 0.32 * smoothstep(0.45, 0.75, fbm(q * 2.0 + 77.0, 3));
    sum = sum * 1.35 + wide * 0.30;
    sum = mix(sum, vec3(lum(sum)) * vec3(0.9, 1.0, 1.15), 0.16) + sum.b * vec3(0.0, 0.16, 0.0);   // break the pure blue and green of the source a little
    return 0.62 * sum / (1.0 + 0.55 * lum(sum));
}
vec3 edge_on(vec2 p) {
    vec2 q = mat2(0.7071, 0.7071, -0.7071, 0.7071) * vec2(p.x, -p.y);   // disc from bottom left to top right
    q = vec2(q.x, q.y);
    vec3 s = vec3(q * vec2(4.0, 26.0), 0.0) + u_seed;
    float x = abs(q.x), warp = 0.010 * sin(q.x * 3.0 + u_seed.x), y = q.y - warp;
    float thick = 0.020 + 0.012 * x, disc = exp(-abs(y) / thick) * exp(-x * 2.3) * smoothstep(1.15, 0.55, x) * (0.65 + 0.7 * fbm(s * 1.4, 5));
    float bulge = exp(-length(q * vec2(1.0, 1.75)) * 8.5), halo = exp(-length(q * vec2(1.0, 2.2)) * 4.2);
    float lane = exp(-pow((y + 0.004) / (0.0085 + 0.004 * x), 2.0)) * smoothstep(0.25, 0.62, fbm(s * vec3(2.6, 1.0, 1.0) + 13.0, 6)) * smoothstep(1.0, 0.7, x);
    float wisps = smoothstep(0.52, 0.72, fbm(vec3(q * vec2(15.0, 34.0), 3.0) + u_seed, 5)) * exp(-pow(y / 0.034, 2.0));
    vec3 col = mix(vec3(1.0, 0.76, 0.50), vec3(0.66, 0.74, 1.0), smoothstep(0.15, 0.75, x)) * disc * 1.25 + vec3(1.0, 0.78, 0.52) * (bulge * 1.5 + halo * 0.05);
    return col * (1.0 - vec3(0.80, 0.88, 0.94) * clamp(lane + 0.35 * wisps, 0.0, 1.0));
}
vec3 planetary(vec2 p) {
    vec3 q = vec3(p, 0.0) + u_seed;
    p += (vec2(fbm(q * 2.2, 5), fbm(q * 2.2 + 21.0, 5)) - 0.5) * 0.16;
    p = mat2(0.92, 0.39, -0.39, 0.92) * p * vec2(1.0, 1.14);
    float r = length(p), th = atan(p.y, p.x);
    vec2 dir = vec2(cos(th), sin(th));
    float ray = fbm(vec3(dir * 13.0, r * 2.2) + u_seed, 5), thread = ridge(vec3(p * 5.0, 1.0) + u_seed, 6), gas = fbm(vec3(p * 4.0, 5.0) + u_seed, 6);
    float ring = exp(-pow((r - 0.56) / 0.125, 2.0)), outer = exp(-pow((r - 0.76) / 0.12, 2.0)), inner = smoothstep(0.62, 0.15, r);
    vec3 col = mix(vec3(0.10, 0.75, 0.62), vec3(1.0, 0.46, 0.10), smoothstep(0.44, 0.62, r + 0.10 * (gas - 0.5))) * ring * (0.10 + 1.3 * smoothstep(0.25, 0.75, gas) + 1.7 * thread * thread) * 0.62;
    col += vec3(0.85, 0.20, 0.10) * outer * smoothstep(0.35, 0.75, ray) * 0.34;
    col += vec3(0.10, 0.38, 0.52) * inner * (0.35 + 0.8 * gas) * 0.20;
    float knots = smoothstep(0.58, 0.80, fbm(vec3(dir * 30.0, r * 3.0) + u_seed, 4)) * exp(-pow((r - 0.44) / 0.07, 2.0));   // knots with a tail outwards
    return (col + vec3(1.0, 0.55, 0.22) * knots * 0.35) * smoothstep(1.0, 0.8, r);
}
vec3 quasar(vec2 p) {
    float a = 1.03;   // axis as in the original
    vec2 q = mat2(cos(a), -sin(a), sin(a), cos(a)) * p;   // q.x along the jet
    float along = abs(q.x), side = sign(q.x), r = length(p);
    vec3 s = vec3(along * 7.0, q.y * 34.0 / (0.6 + along), side * 5.0) + u_seed;
    float bend = 0.030 * along * sin(along * 7.0 + u_seed.y + side), y = q.y - bend, w = 0.008 + 0.050 * along * along;
    float turb = fbm(s, 6), knot = pow(0.5 + 0.5 * sin(along * 34.0 + 5.0 * noise(vec3(along * 4.0, side, 2.0) + u_seed)), 4.0);
    float jet = exp(-pow(y / w, 2.0)) * exp(-along * 2.1) * (0.35 + 1.1 * turb + 0.9 * knot * exp(-along * 2.0)) * smoothstep(0.92, 0.70, along);
    float sheath = exp(-abs(y) / (0.020 + 0.10 * along)) * exp(-along * 3.0) * (0.3 + 0.9 * turb);
    vec2 lob = vec2(along - 0.68, y * 1.25);
    float lobe = exp(-dot(lob, lob) * 60.0) * smoothstep(0.30, 0.75, fbm(vec3(p * 6.0, 2.0) + u_seed, 6));
    vec2 disc = vec2(q.x * 3.6, q.y);
    float torus = exp(-length(disc) * 11.0) * (0.55 + 0.9 * fbm(vec3(disc * 12.0, 8.0) + u_seed, 5));
    vec3 col = vec3(0.42, 0.56, 1.30) * (jet * 1.5 + sheath * 0.30) + vec3(0.40, 0.30, 1.0) * lobe * 0.45 + vec3(1.0, 0.66, 0.40) * torus * 0.55;
    return col + vec3(0.80, 0.88, 1.15) * (exp(-r * r * 2600.0) * 5.0 + exp(-r * 24.0) * 0.9 + 0.03 * exp(-r * 8.0));
}
vec3 cluster(vec2 p) {   // unresolved light; the stars come as points
    float two = u_two, a = length(v_uv - mix(vec2(0.49, 0.50), vec2(0.29, 0.38), two)), b = length(v_uv - vec2(0.77, 0.71));
    return vec3(1.0, 0.86, 0.66) * (0.16 * exp(-a * mix(17.0, 24.0, two)) + 0.14 * two * exp(-b * 42.0));
}
void main() {
    vec2 p = v_uv * 2.0 - 1.0, e = smoothstep(vec2(0.0), vec2(0.30), 1.0 - abs(p));
    vec3 c = u_kind == 0 ? nebula(p) : u_kind == 1 ? edge_on(p) : u_kind == 2 ? cluster(p) : u_kind == 3 ? planetary(p) : quasar(p);
    c = mix(vec3(lum(c)), c, 0.68);   // far and pale
    o_col = vec4(max(c, 0.0) * (u_kind == 0 ? 0.25 : u_kind == 3 ? 0.16 : 0.34) * e.x * e.y, 1.0);
})";

const char* kStarVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos; layout(location = 1) in vec3 a_col; layout(location = 2) in float a_size;
uniform float u_px;
out vec3 v_col; out float v_sig;
void main() { v_col = a_col; v_sig = a_size * u_px; gl_PointSize = 2.0 * ceil(v_sig * 7.0) + 1.0; gl_Position = vec4(a_pos * 2.0 - 1.0, 0.0, 1.0); })";
const char* kStarFs = R"(#version 330 core
in vec3 v_col; in float v_sig; out vec4 o_col;
void main() {
    float r = length(gl_PointCoord - 0.5) * (2.0 * ceil(v_sig * 7.0) + 1.0) / v_sig;
    o_col = vec4(v_col * (exp(-r * r * 0.5) + 0.05 * exp(-r * 0.8)) * smoothstep(7.0, 5.0, r), 1.0);
})";

std::string lower(std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }

} // namespace

DeepSkyKind deep_sky_kind(const std::string& folder) {
    const std::string f = lower(folder);
    if (f == "gal2" || f == "gal7") return DeepSkyKind::None;   // spiral galaxies: judged out of place in the sky (2026-12-28)
    if (f == "gal1") return DeepSkyKind::EdgeOn;
    if (f == "ga14" || f == "gal6") return DeepSkyKind::Cluster;
    if (f == "ga12") return DeepSkyKind::PlanetaryNebula;
    if (f == "gal4") return DeepSkyKind::Quasar;
    return DeepSkyKind::Nebula;
}

float deep_sky_scale(DeepSkyKind kind) {
    switch (kind) {
    case DeepSkyKind::Nebula: return 5.0f;
    case DeepSkyKind::EdgeOn: return 3.8f;
    case DeepSkyKind::PlanetaryNebula: case DeepSkyKind::Quasar: return 3.0f;
    case DeepSkyKind::Cluster: case DeepSkyKind::None: break;
    }
    return 2.6f;
}

std::vector<DeepSkyStar> image_stars(const formats::Rgba& img) {
    std::vector<DeepSkyStar> out;
    const int w = img.width, h = img.height, d = std::max(w / 40, 2);
    auto at = [&](int x, int y, int k) { return int(img.data[(size_t(y) * size_t(w) + size_t(x)) * 4 + size_t(k)]); };
    auto light = [&](int x, int y) { return 2 * at(x, y, 0) + 3 * at(x, y, 1) + 2 * at(x, y, 2); };
    for (int y = d; y < h - d; ++y)
        for (int x = d; x < w - d; ++x) {
            const int l = light(x, y);
            if (l < 7 * 120) continue;
            bool top = true;
            int around = 0;
            for (int j = -d; j <= d && top; ++j) for (int i = -d; i <= d; ++i) {
                if (!i && !j) continue;
                const int o = light(x + i, y + j);
                const bool far = std::max(std::abs(i), std::abs(j)) == d;
                if (o > l || (o == l && (far || j < 0 || (j == 0 && i < 0)))) { top = false; break; }
                if (far) around += o;
            }
            if (!top || around / (8 * d) > l * 6 / 10) continue;   // only points that stand out clearly
            DeepSkyStar s;
            s.x = (float(x) + 0.5f) / float(w); s.y = (float(y) + 0.5f) / float(h);
            const float b = float(l) / (7 * 255.f);
            for (int k = 0; k < 3; ++k) s.color[size_t(k)] = std::pow((float(at(x, y, k)) / 255.f + 1.f) / 2, 2.2f) * 2.2f * b * b;
            s.size = 1.0f + 1.6f * b * b;
            out.push_back(s);
        }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.size > b.size; });
    if (out.size() > 60) out.resize(60);
    return out;
}

std::vector<DeepSkyStar> deep_sky_stars(const std::string& folder, const formats::Rgba& img, uint32_t seed) {
    const DeepSkyKind kind = deep_sky_kind(folder);
    std::minstd_rand rng(seed | 1u);
    auto r = [&] { return (float(rng() % 100000u) + 0.5f) / 100000.f; };
    auto tone = [&](float warm) -> std::array<float, 3> {   // warm: fraction of yellow and red stars
        const float t = r();
        if (t < warm * 0.35f) return {1.0f, 0.52f, 0.28f};
        if (t < warm) return {1.0f, 0.82f, 0.58f};
        return t < 0.9f ? std::array<float, 3>{0.95f, 0.95f, 1.0f} : std::array<float, 3>{0.62f, 0.76f, 1.15f};
    };
    std::vector<DeepSkyStar> out;
    if (kind == DeepSkyKind::Nebula) out = image_stars(img);
    if (kind == DeepSkyKind::Cluster) {
        const bool two = lower(folder) == "ga14";   // two clusters, position and size from the original picture
        for (int i = 0; i < 4200; ++i) {
            const bool small = two && r() < 0.24f;
            const float scale = small ? 0.026f : two ? 0.050f : 0.075f, u = std::pow(r(), 0.92f), rad = scale * std::sqrt(1 / std::max(1 - u, 0.004f) - 1), a = 6.2831853f * r();
            DeepSkyStar s;
            s.x = (small ? 0.77f : two ? 0.29f : 0.49f) + rad * std::cos(a);
            s.y = (small ? 0.71f : two ? 0.38f : 0.50f) + rad * std::sin(a);
            if (s.x < 0.03f || s.x > 0.97f || s.y < 0.03f || s.y > 0.97f) continue;
            const float b = 0.035f + 0.9f * std::pow(r(), 9.f);
            s.color = tone(b > 0.3f ? 0.75f : 0.45f);
            for (float& c : s.color) c *= b * 1.5f;
            s.size = 0.62f + 0.75f * b;
            out.push_back(s);
        }
    } else {
        const int count = kind == DeepSkyKind::Nebula ? 260 : 120;   // foreground, fewer towards the picture edge
        for (int i = 0; i < count; ++i) {
            const float rad = 0.46f * std::sqrt(r()), a = 6.2831853f * r(), b = (0.04f + 0.5f * std::pow(r(), 7.f)) * (1 - rad * 1.6f);
            DeepSkyStar s;
            s.x = 0.5f + rad * std::cos(a); s.y = 0.5f + rad * std::sin(a); s.color = tone(0.4f);
            for (float& c : s.color) c *= b;
            s.size = 0.65f + 0.6f * b;
            out.push_back(s);
        }
    }
    if (kind == DeepSkyKind::PlanetaryNebula) out.push_back({0.5f, 0.5f, {2.2f, 2.5f, 3.0f}, 2.2f});
    return out;
}

bool DeepSky::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (prog_) star_prog_ = gl::program(kStarVs, kStarFs, err);
    if (!prog_ || !star_prog_) { err = "distant objects: " + err; return false; }
    gl::GenVertexArrays(1, &vao_); gl::GenVertexArrays(1, &star_vao_);
    gl::GenBuffers(1, &vbo_); gl::GenFramebuffers(1, &fbo_);
    gl::BindVertexArray(star_vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    const GLsizei st = 6 * sizeof(float);
    for (GLuint i = 0; i < 3; ++i) gl::EnableVertexAttribArray(i);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(0));
    gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(2 * sizeof(float)));
    gl::VertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(5 * sizeof(float)));
    gl::BindVertexArray(0);
    return true;
}

GLuint DeepSky::get(const std::string& folder, uint32_t seed, GLuint guide, const formats::Rgba& img, uint64_t frame) {
    for (auto it = images_.begin(); it != images_.end();) {   // sky of the previous system
        if (frame - it->second.used > 600) { gl::DeleteTextures(1, &it->second.tex); it = images_.erase(it); } else ++it;
    }
    Image& im = images_[{folder, seed}];
    im.used = frame;
    if (im.tex) return im.tex;
    gl::GenTextures(1, &im.tex);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, im.tex);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, kSize, kSize, 0, GL_RGBA, GL_FLOAT, nullptr);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, im.tex, 0);
    gl::Viewport(0, 0, kSize, kSize);
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::UseProgram(prog_);
    auto U = [&](const char* n) { return gl::location(prog_, n); };
    gl::BindTexture(GL_TEXTURE_2D, guide);
    gl::Uniform1i(U("u_guide"), 0);
    gl::Uniform1i(U("u_kind"), int(deep_sky_kind(folder)));
    gl::Uniform1f(U("u_lods"), std::log2(float(img.width) * 4));   // the texture is enlarged fourfold (SpaceRenderer::texture)
    gl::Uniform1f(U("u_two"), lower(folder) == "ga14" ? 1.f : 0.f);
    gl::Uniform3f(U("u_seed"), 3 + float(seed % 89u), 5 + float(seed / 89u % 97u), 7 + float(seed / 8633u % 83u));
    gl::BindVertexArray(vao_);
    gl::DrawArrays(GL_TRIANGLES, 0, 3);
    std::vector<float> v;
    for (const DeepSkyStar& s : deep_sky_stars(folder, img, seed)) v.insert(v.end(), {s.x, s.y, s.color[0], s.color[1], s.color[2], s.size});
    if (!v.empty()) {
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_ONE, GL_ONE);
        gl::Enable(0x8642);   // GL_PROGRAM_POINT_SIZE
        gl::UseProgram(star_prog_);
        gl::Uniform1f(gl::location(star_prog_, "u_px"), 1.0f);
        gl::BindVertexArray(star_vao_);
        gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
        gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
        gl::DrawArrays(GL_POINTS, 0, GLsizei(v.size() / 6));
        gl::Disable(GL_BLEND);
    }
    gl::BindVertexArray(0);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl::BindTexture(GL_TEXTURE_2D, im.tex);
    gl::GenerateMipmap(GL_TEXTURE_2D);
    return im.tex;
}

} // namespace sfa::remaster
