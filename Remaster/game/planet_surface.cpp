#include "planet_surface.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace sfa::remaster {
namespace {

const char* kVs = R"(#version 330 core
out vec2 v_p;
void main() {
    v_p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    gl_Position = vec4(v_p, 0.0, 1.0);
})";

const char* kFs = R"(#version 330 core
in vec2 v_p;
uniform int u_face, u_kind;
uniform vec3 u_col[4]; uniform vec3 u_seed;
uniform float u_sea, u_ice, u_clouds, u_craters, u_cracks, u_lava, u_bands, u_storms, u_churn;
uniform float u_texel;   // edge length of a pixel on the unit sphere: finer structures are dropped
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_relief;
vec3 hash33(vec3 p) { p = fract(p * vec3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yxz + 33.33); return fract((p.xxy + p.yxx) * p.zyx); }
float hash(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
const mat3 kTurn = mat3(0.00, 0.80, 0.60, -0.80, 0.36, -0.48, -0.60, -0.48, 0.64);
// octaves down to pixel size; mean 0.5
float fbm(vec3 p, float freq, int most) {
    float s = 0.0, a = 0.5, n = 0.0;
    p *= freq;
    for (int i = 0; i < most && freq * u_texel < 0.7; ++i) { s += a * noise(p); n += a; p = kTurn * p * 2.03 + 3.1; freq *= 2.03; a *= 0.5; }
    return n > 0.0 ? s / n : 0.5;
}
float ridge(vec3 p, float freq, int most) {   // ridges: 1 on the crest
    float s = 0.0, a = 0.5, n = 0.0, w = 1.0;
    p *= freq;
    for (int i = 0; i < most && freq * u_texel < 0.7; ++i) {
        float r = 1.0 - abs(noise(p) * 2.0 - 1.0); r *= r;
        s += a * r * w; n += a; w = clamp(r * 1.6, 0.0, 1.0);
        p = kTurn * p * 2.07 + 1.7; freq *= 2.07; a *= 0.5;
    }
    return n > 0.0 ? s / n : 0.0;
}
vec3 warp(vec3 p, float freq) { return vec3(noise(p * freq + 11.0), noise(p * freq + 47.0), noise(p * freq + 83.0)) - 0.5; }
// craters: depth (x) and bright ejecta (y); one crater per cell, many small and few large ones
vec2 craters(vec3 p) {
    vec2 r = vec2(0.0);
    float freq = 2.2, k = 1.0;
    for (int o = 0; o < 6 && freq * u_texel < 0.25; ++o) {
        vec3 q = p * freq + float(o) * 17.0, c = floor(q);
        for (int i = 0; i < 27; ++i) {
            vec3 g = c + vec3(i % 3 - 1, i / 3 % 3 - 1, i / 9 - 1), h = hash33(g + u_seed);
            if (h.x > u_craters) continue;
            vec3 at = normalize((g + 0.2 + 0.6 * h.yzx - float(o) * 17.0) / freq);   // laid onto the sphere
            float R = (0.12 + 0.30 * h.y * h.y) / freq, d = distance(p, at) / R;
            if (d > 3.0) continue;
            d += 0.10 * (noise(p * freq * 5.0 + h * 9.0) - 0.5);
            float bowl = d < 1.0 ? mix(-1.0, 0.45, smoothstep(0.35, 1.0, d)) : 0.45 * exp(-(d - 1.0) * 5.0);
            r.x += bowl * R * 9.0;
            if (h.z > 0.80) r.y += exp(-max(d - 0.8, 0.0) * 1.3) * (0.5 + 0.5 * noise(normalize(p - at + 1e-5) * 7.0 + h * 50.0));   // young craters with rays
        }
        freq *= 2.1; k *= 0.7;
    }
    return r;
}
void terra(vec3 d, vec3 p, out vec3 col, out float water, out float height, out float cloud) {
    vec3 w = p + 0.55 * warp(p, 1.7);
    float land = fbm(w, 1.35, 9) + 0.10 * (fbm(p, 6.0, 7) - 0.5), level = mix(0.30, 0.66, u_sea);
    float h = (land - level) / 0.2, lat = abs(d.y);
    float mount = ridge(w, 3.6, 9) * smoothstep(0.02, 0.9, h);
    height = max(h, 0.0) * 0.22 + mount * 0.75;
    float dry = fbm(p + 5.0, 2.1, 6) + 0.30 * (0.5 - abs(lat - 0.38) * 2.2) + 0.12 * (fbm(p, 23.0, 5) - 0.5);
    col = mix(u_col[0], u_col[1], smoothstep(0.50, 0.68, dry));
    col = mix(col, u_col[2], smoothstep(0.30, 0.62, mount + 0.15 * (fbm(p, 31.0, 4) - 0.5)));
    col *= 0.72 + 0.56 * fbm(p, 14.0, 7);
    col = mix(col, vec3(0.75), smoothstep(0.66, 0.80, mount));                       // snow on the peaks
    float shelf = smoothstep(-0.38, 0.0, h);                                         // shallow water off the coasts
    vec3 sea = mix(u_col[3], u_col[3] * 2.2 + vec3(0.0, 0.020, 0.022), shelf * shelf);
    water = 1.0 - smoothstep(-0.012, 0.012, h);
    col = mix(col, sea, water);
    float cap = lat + 0.16 * (fbm(p, 4.0, 7) - 0.5) + 0.03 * clamp(h, -1.0, 1.0), edge = 1.0 - 0.32 * u_ice;
    float ice = u_ice > 0.0 ? smoothstep(edge - 0.006, edge + 0.018, cap) : 0.0;
    col = mix(col, vec3(0.72, 0.78, 0.84) * (0.8 + 0.3 * fbm(p, 17.0, 5)), ice);
    water *= 1.0 - ice;
    height *= 1.0 - 0.7 * ice;
    // clouds: swirls and bands, stretched from east to west
    vec3 c = p * vec3(1.0, 1.9, 1.0) + 9.0;
    c += 0.75 * warp(c, 1.5) + 0.28 * warp(c, 4.1);
    float belt = 0.10 * cos(d.y * 15.0) - 0.04;
    float f = fbm(c, 1.9, 9) + belt * 0.6 + 0.10 * (ridge(c, 5.0, 6) - 0.5), t = mix(0.72, 0.40, u_clouds);
    cloud = u_clouds > 0.0 ? smoothstep(t - 0.02, t + 0.20, f) : 0.0;
}
void rock(vec3 d, vec3 p, out vec3 col, out float height, out float glow) {
    vec3 w = p + 0.4 * warp(p, 2.0);
    float broad = fbm(w, 1.6, 8), rough = ridge(w, 4.0, 9);
    float plain = smoothstep(0.50, 0.60, fbm(p + 21.0, 1.1, 7));                      // dark plains
    height = broad * 0.5 + rough * 0.45 * (1.0 - 0.75 * plain);
    col = mix(u_col[1], u_col[0], smoothstep(0.32, 0.68, broad + 0.25 * (rough - 0.4)));
    col = mix(col, u_col[2], 0.75 * plain);
    col *= 0.70 + 0.60 * fbm(p, 19.0, 7);
    if (u_craters > 0.0) { vec2 c = craters(normalize(d)); height += c.x * (1.0 - 0.5 * plain); col *= 1.0 + 0.30 * clamp(c.x, -1.0, 1.0); col = mix(col, u_col[0] * 1.5 + 0.03, clamp(c.y * 0.40, 0.0, 0.7)); }
    glow = 0.0;
    if (u_cracks > 0.0) {   // long cracks, fine ones in between
        vec3 q = p + 0.16 * warp(p, 3.0) + 0.05 * warp(p, 11.0);
        float a = abs(noise(q * 2.3) - 0.5), b = abs(noise(q * 5.1 + 7.0) - 0.5), e = abs(noise(q * 12.0 + 3.0) - 0.5);
        float line = max(max(smoothstep(0.020, 0.002, a), 0.8 * smoothstep(0.026, 0.003, b)), 0.5 * smoothstep(0.035, 0.004, e)) * u_cracks;
        line *= smoothstep(0.30, 0.55, fbm(p + 33.0, 1.8, 4) + 0.12 * u_cracks);
        col = mix(col, u_col[3], line * (0.6 + 0.4 * noise(p * 40.0)));
        height -= 0.28 * line;
        glow = u_lava * line * smoothstep(0.42, 0.62, fbm(p + 61.0, 2.6, 6));
    }
    if (u_ice > 0.0) col = mix(col, vec3(0.66, 0.70, 0.74), smoothstep(1.0 - 0.30 * u_ice, 1.03 - 0.30 * u_ice, abs(d.y) + 0.12 * (fbm(p, 5.0, 7) - 0.5)));
}
void gas(vec3 d, vec3 p, out vec3 col, out float height) {
    vec3 s = vec3(1.0, 3.4, 1.0);   // turbulence stretched sideways
    float shear = 0.0, y = d.y, eye = 0.0;
    for (int i = 0; i < 7; ++i) {   // swirls: oval spots around which the bands wrap
        vec3 h = hash33(u_seed + float(i) * 7.3);
        if (h.x > u_storms) continue;
        float lat = (h.y - 0.5) * 1.3, lon = h.z * 6.2832, R = (i == 0 ? 0.20 : 0.07) * (0.7 + 0.6 * h.x);
        vec3 at = vec3(cos(lon) * sqrt(1.0 - lat * lat), lat, sin(lon) * sqrt(1.0 - lat * lat)), e = normalize(vec3(-sin(lon), 0.0, cos(lon)));
        vec2 q = vec2(dot(d - at, e) * 0.55, d.y - lat) / R;
        float r = length(q);
        if (dot(d, at) < 0.0 || r > 2.5) continue;
        float in_ = exp(-r * r * 1.6);
        y += R * 0.8 * in_ * sin(r * 5.0 + atan(q.y, q.x) * 1.0);
        eye = max(eye, exp(-r * r * 2.2) * (0.75 + 0.25 * sin(r * 14.0 + atan(q.y, q.x) * 2.0)));
    }
    vec3 q = p * s;
    q += 0.35 * warp(q, 2.2);
    float turb = fbm(q, 2.6, 8) - 0.5, fine = fbm(q + vec3(0.0, turb * 2.0, 0.0), 9.0, 7) - 0.5;
    float v = y * u_bands + (turb * 1.15 + fine * 0.35) * u_churn;
    float a = noise(vec3(v, u_seed.xy)), b = noise(vec3(v * 2.7 + 4.0, u_seed.yz)), c = noise(vec3(v * 6.5, u_seed.zx));
    col = mix(u_col[0], u_col[1], smoothstep(0.25, 0.75, a));
    col = mix(col, u_col[2], 0.7 * smoothstep(0.52, 0.80, b));
    col = mix(col, u_col[3], 0.55 * smoothstep(0.55, 0.85, c));
    col *= 0.86 + 0.5 * (fine + 0.28);
    col = mix(col, u_col[3] * 1.15, 0.8 * eye);
    col = mix(col, u_col[1] * 0.8, 0.45 * smoothstep(0.72, 1.0, abs(d.y)));   // darker poles
    height = 0.10 * fine + 0.12 * eye;
}
void main() {
    vec3 d = u_face == 0 ? vec3(1, -v_p.y, -v_p.x) : u_face == 1 ? vec3(-1, -v_p.y, v_p.x) : u_face == 2 ? vec3(v_p.x, 1, v_p.y)
           : u_face == 3 ? vec3(v_p.x, -1, -v_p.y) : u_face == 4 ? vec3(v_p.x, -v_p.y, 1) : vec3(-v_p.x, -v_p.y, -1);
    d = normalize(d);
    vec3 p = d + u_seed, col = vec3(0.0);
    float water = 0.0, height = 0.0, cloud = 0.0, glow = 0.0;
    if (u_kind == 1) terra(d, p, col, water, height, cloud);
    else if (u_kind == 2) gas(d, p, col, height);
    else {
        rock(d, p, col, height, glow);
        if (u_clouds > 0.0) { vec3 c = p * vec3(1.0, 2.4, 1.0); c += 0.6 * warp(c, 1.6); cloud = 0.6 * smoothstep(0.66 - 0.3 * u_clouds, 0.86 - 0.2 * u_clouds, fbm(c, 1.8, 8)); }
    }
    o_col = vec4(sqrt(clamp(col, 0.0, 1.0)), water);
    o_relief = vec4(height, cloud, glow, 1.0);
})";

std::array<float, 3> lin(int rgb) {
    std::array<float, 3> c{};
    for (int k = 0; k < 3; ++k) c[size_t(k)] = std::pow(float((rgb >> (16 - 8 * k)) & 255) / 255.f, 2.2f);
    return c;
}

} // namespace

using Colors = std::array<int, 4>;
static PlanetLook make_look(int texture, const std::string& name, const Colors* own_colors) {
    using K = PlanetLook;
    struct Type { K::Kind kind; int color[4]; float sea, ice, clouds, craters, cracks, lava, bands, storms, relief; int air; float air_depth; };
    // colours and kind read off the original pictures (order PLTXT1 … PLTXT18)
    static constexpr Type kTypes[18] = {
        /* 1 turquoise sea    */ {K::Terra, {0x4f9a90, 0xa08f86, 0x7a6f70, 0x0a6f7d}, .86f, .25f, .45f, 0, 0, 0, 0, 0, .8f, 0x6fd6dc, .030f},
        /* 2 sulphur, lava    */ {K::Rock, {0xc9a24a, 0x7c3512, 0x3d2418, 0xe8d58a}, 0, 0, 0, .25f, .9f, 1, 0, 0, 1, 0xd9a45a, .012f},
        /* 3 turquoise ice    */ {K::Rock, {0x6fc4bd, 0x2b8a87, 0x1c6a70, 0x0a3a42}, 0, .4f, 0, .15f, 1, 0, 0, 0, .8f, 0x7fdcd8, .010f},
        /* 4 crater desert    */ {K::Rock, {0x9a7a58, 0x6a4f38, 0x4a3a2c, 0x33261c}, 0, 0, 0, .75f, 0, 0, 0, 0, 1, 0, 0},
        /* 5 hot gas giant    */ {K::Gas, {0xd8481a, 0xa82a10, 0xf0922c, 0xf8c060}, 0, 0, 0, 0, 0, 0, 9, .6f, .3f, 0xff8a4a, .030f},
        /* 6 earth, cloudy    */ {K::Terra, {0x2f5a2c, 0x7d7448, 0x5c5446, 0x0a1c40}, .52f, .7f, .62f, 0, 0, 0, 0, 0, 1, 0x5a96ff, .032f},
        /* 7 grey, pale veins */ {K::Rock, {0x8c8c90, 0x57575c, 0x3c3c42, 0xc9ccd4}, 0, .3f, 0, .35f, .9f, 0, 0, 0, .9f, 0, 0},
        /* 8 green, humid     */ {K::Terra, {0x2c6a2a, 0x5f4a30, 0x6b5a48, 0x10264e}, .42f, .1f, .66f, 0, 0, 0, 0, 0, 1, 0x6aa4ff, .034f},
        /* 9 rusty rock       */ {K::Rock, {0xa05a34, 0x6b3018, 0x3f1d12, 0x2a120a}, 0, .45f, .10f, .40f, .35f, 0, 0, 0, 1, 0xd08a5c, .014f},
        /* 10 blue storm      */ {K::Gas, {0x1f3fc0, 0x0c1a6a, 0x4a78e8, 0xa9c4f4}, 0, 0, 0, 0, 0, 0, 6, .9f, .3f, 0x5f8cff, .032f},
        /* 11 green gas giant */ {K::Gas, {0x3f9a4a, 0x1c6b30, 0x82c486, 0xcfe8c0}, 0, 0, 0, 0, 0, 0, 10, .45f, .3f, 0x7fe08a, .030f},
        /* 12 desert with lakes */ {K::Terra, {0xb58a50, 0xc9a06a, 0x8a623a, 0x1f4a66}, .16f, .45f, .22f, 0, 0, 0, 0, 0, 1, 0xd8b890, .022f},
        /* 13 copper          */ {K::Rock, {0xb27a4e, 0x6e4426, 0x3d2a1c, 0x4a7a6a}, 0, 0, 0, .55f, .45f, 0, 0, 0, 1, 0, 0},
        /* 14 yellow gas giant */ {K::Gas, {0xc8b850, 0x94842c, 0xe6dc92, 0xf4efc8}, 0, 0, 0, 0, 0, 0, 12, .5f, .3f, 0xf0e08c, .030f},
        /* 15 ice over sea     */ {K::Terra, {0x79b8b4, 0x5a9a9c, 0xa8ccd0, 0x0a2a4c}, .50f, 1, .30f, 0, 0, 0, 0, 0, .9f, 0x86d0e8, .026f},
        /* 16 sea, islands    */ {K::Terra, {0x3a4a2a, 0x86602e, 0x5a4a38, 0x08183a}, .72f, .8f, .50f, 0, 0, 0, 0, 0, 1, 0x5a92ff, .032f},
        /* 17 grey moon       */ {K::Rock, {0x7c7e8c, 0x50525e, 0x34363f, 0x26272e}, 0, 0, 0, .85f, .15f, 0, 0, 0, 1, 0, 0},
        /* 18 sea, red land   */ {K::Terra, {0xa65f34, 0xb87a48, 0x7a4a30, 0x0b2148}, .66f, .85f, .48f, 0, 0, 0, 0, 0, 1, 0x6aa0ff, .032f}};
    Type t = kTypes[size_t(std::clamp(texture, 1, 18) - 1)];
    if (own_colors) std::copy(own_colors->begin(), own_colors->end(), t.color);
    uint32_t h = 2166136261u;   // FNV-1a: the same planet on every machine
    for (const char c : name) h = (h ^ uint32_t(static_cast<unsigned char>(c))) * 16777619u;
    std::minstd_rand rng(h);
    auto r = [&] { return float(rng() % 10000u) / 9999.f; };   // 0 … 1
    r();
    PlanetLook p;
    p.kind = t.kind;
    for (float& s : p.seed) s = 5 + 90 * r();
    // hue rotated, saturation and brightness shifted: dead worlds and gas giants strongly, earths only little
    float turn = (t.kind == K::Terra ? 0.10f : t.kind == K::Gas ? 0.24f : 0.26f) * (2 * r() - 1), vivid = 0.62f + 0.50f * r(), light = 0.72f + 0.50f * r();
    if (texture == 5) turn = std::abs(turn);   // glowing red: only towards yellow, otherwise it would become pink
    if (own_colors) turn = 0;   // colours read off a picture keep their hue
    auto tint = [&](std::array<float, 3> c) {
        const float cs = std::cos(turn), sn = std::sin(turn) / std::sqrt(3.f), mean = (c[0] + c[1] + c[2]) / 3;
        std::array<float, 3> o{};
        for (size_t i = 0; i < 3; ++i) o[i] = std::max(mean + (cs * (c[i] - mean) + sn * (c[(i + 2) % 3] - c[(i + 1) % 3])) * vivid, 0.002f);
        return o;
    };
    for (size_t i = 0; i < 4; ++i) {
        p.color[i] = i == 3 && t.kind == K::Terra ? lin(t.color[i]) : tint(lin(t.color[i]));   // water stays water
        const float own = light * (0.80f + 0.40f * r());
        for (float& x : p.color[i]) x *= own;
    }
    auto vary = [&](float v, float by) { const float x = v + by * (2 * r() - 1); return v > 0 ? std::clamp(x, 0.02f, 1.f) : 0.f; };
    p.sea = vary(t.sea, .18f); p.ice = vary(t.ice, .4f); p.clouds = vary(t.clouds, .25f);
    p.craters = vary(t.craters, .35f); p.cracks = vary(t.cracks, .45f); p.lava = t.lava;
    p.bands = t.bands * (0.45f + 0.95f * r()); p.storms = vary(t.storms, .45f);
    p.churn = 0.45f + 1.3f * r();
    p.relief = t.relief;
    p.air = tint(lin(t.air));
    p.air_depth = t.air_depth;
    if (t.kind == K::Gas && r() < 0.18f) {   // rare (decision 2026-12-28: only sporadically).
        // outer edge below 2.3: the nearest moon of the game (semi axis) is at 2.34 radii
        p.ring_in = 1.22f + 0.25f * r(); p.ring_out = std::min(p.ring_in + 0.35f + 0.65f * r(), 2.25f); p.ring_density = 0.35f + 0.65f * r();
        const float dust = r();              // bright ice to brown dust, with a share of planet colour
        const std::array<float, 3> ice = lin(0xe6e2da), brown = lin(0xa88a66);
        for (size_t i = 0; i < 3; ++i) p.ring_color[i] = (ice[i] * (1 - dust) + brown[i] * dust) * 0.8f + p.color[2][i] * 0.2f;
        const float tilt = 0.16f + 0.34f * r(), to = 6.2831853f * r();
        p.pole = {std::sin(tilt) * std::cos(to), std::cos(tilt), std::sin(tilt) * std::sin(to)};
    }
    return p;
}
PlanetLook planet_look(int texture, const std::string& name) { return make_look(texture, name, nullptr); }

PlanetLook library_look(int picture, const std::string& name) {
    // from 19 on the pictures show the textures PLTXT themselves or recoloured; 1 to 18 are free paintings: most similar type, colours read off the picture
    struct Entry { int texture; Colors color; };   // colour 0: that of the type
    static constexpr Entry kPictures[38] = {
        {3, {0xa8d4e4, 0x4a94b8, 0x2a6080, 0x1c4660}}, {6, {}}, {4, {0xc89a50, 0x94703a, 0x6a4c26, 0x4a3418}}, {17, {0x94948e, 0x686864, 0x444442, 0x2e2e2c}},
        {2, {0x7ea6c4, 0x3f6a90, 0x24405c, 0xc05028}}, {6, {}}, {13, {0xc47068, 0x8c3a38, 0x5a2424, 0xb89484}}, {8, {}}, {17, {0x5c6468, 0x3a4044, 0x24282a, 0x181a1c}},
        {5, {}}, {9, {0xa89a94, 0x7c6460, 0x5a4442, 0x3c2c2c}}, {15, {}}, {13, {0x8a7a64, 0x5a4a38, 0x3a2e24, 0x7a3c20}}, {3, {0x7cb8cc, 0x34748c, 0x1c4a60, 0x0e2c3c}},
        {3, {0x5a9cb8, 0x2c6484, 0x1a4058, 0x102c40}}, {16, {}}, {2, {0x6a5428, 0x3c2c18, 0x241a10, 0x8a5a28}}, {10, {}}, {14, {}}, {5, {}}, {11, {}},
        {14, {0x8c8a78, 0x6a6858, 0xa8a690, 0xc4c2b0}}, {10, {}}, {13, {0xd8b030, 0xa07c18, 0x6a5410, 0xe8d8a0}}, {7, {}}, {9, {}}, {17, {0x949494, 0x707070, 0x505050, 0x3c3c3c}},
        {13, {0xa08048, 0x6c5c34, 0x4a4238, 0x3a3226}}, {1, {}}, {14, {0xc4c4c8, 0x88888e, 0xe4e4e8, 0xf8f8fa}}, {10, {0x2a5cc4, 0x2450b0, 0x3468d0, 0x5a88e0}}, {17, {}},
        {11, {0x30b0c8, 0x188098, 0x78d8e8, 0xc0f0f8}}, {18, {}}, {16, {}}, {12, {}}, {6, {}}, {8, {}}};
    const Entry& e = kPictures[size_t(std::clamp(picture, 1, 38) - 1)];
    PlanetLook p = make_look(e.texture, name, e.color[0] ? &e.color : nullptr);
    p.ring_in = p.ring_out = p.ring_density = 0;
    p.pole = {0, 1, 0};
    return p;
}

bool PlanetSurfaces::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) { err = "planet surface: " + err; return false; }
    gl::GenVertexArrays(1, &vao_);
    gl::GenFramebuffers(1, &fbo_);
    return true;
}

void PlanetSurfaces::release(Maps& m) {
    if (m.color) gl::DeleteTextures(1, &m.color);
    if (m.relief) gl::DeleteTextures(1, &m.relief);
    m = {};
}

PlanetSurfaces::Maps PlanetSurfaces::get(const std::string& name, const PlanetLook& look, float diameter, uint64_t frame) {
    for (auto it = surfaces_.begin(); it != surfaces_.end();) {   // planets of the previous system
        if (it->first != name && frame - it->second.used > 600) { release(it->second.ready); release(it->second.next); it = surfaces_.erase(it); } else ++it;
    }
    Surface& s = surfaces_[name];
    s.used = frame;
    int size = 128;   // a cube side covers 90°, in the middle so about 0.8 diameters
    while (size < 2048 && float(size) < 0.8f * diameter) size *= 2;
    auto make = [](int n) {
        Maps m;
        m.size = n;
        auto cube = [n](GLint internal, GLenum type) {
            GLuint t = 0;
            gl::GenTextures(1, &t);
            gl::BindTexture(GL_TEXTURE_CUBE_MAP, t);
            for (int i = 0; i < 6; ++i) gl::TexImage2D(GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i), 0, internal, n, n, 0, GL_RGBA, type, nullptr);
            gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            for (GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) gl::TexParameteri(GL_TEXTURE_CUBE_MAP, w, GL_CLAMP_TO_EDGE);
            return t;
        };
        m.color = cube(GL_RGBA8, GL_UNSIGNED_BYTE);
        m.relief = cube(GL_RGBA16F, GL_FLOAT);
        return m;
    };
    auto finish = [](const Maps& m) { for (GLuint t : {m.color, m.relief}) { gl::BindTexture(GL_TEXTURE_CUBE_MAP, t); gl::GenerateMipmap(GL_TEXTURE_CUBE_MAP); } };
    if (!s.ready.size) {   // seen for the first time: at once, but small
        s.ready = make(std::min(size, 256));
        for (int i = 0; i < 6; ++i) bake(s.ready, i, look);
        finish(s.ready);
    } else if (s.next.size || size > s.ready.size) {   // larger: one side per frame, the old one stays that long
        if (!s.next.size) { s.next = make(size); s.face = 0; }
        bake(s.next, s.face++, look);
        if (s.face == 6) { finish(s.next); release(s.ready); s.ready = s.next; s.next = {}; }
    }
    return s.ready;
}

void PlanetSurfaces::bake(const Maps& m, int face, const PlanetLook& look) {
    gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), m.color, 0);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + 1, GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), m.relief, 0);
    const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT0 + 1};
    gl::DrawBuffers(2, both);
    gl::Viewport(0, 0, m.size, m.size);
    gl::Disable(GL_BLEND);
    gl::Disable(GL_DEPTH_TEST);
    gl::UseProgram(prog_);
    auto U = [&](const std::string& n) { return gl::location(prog_, n.c_str()); };
    gl::Uniform1i(U("u_face"), face);
    gl::Uniform1i(U("u_kind"), int(look.kind));
    for (size_t i = 0; i < 4; ++i) gl::Uniform3f(U("u_col[" + std::to_string(i) + "]"), look.color[i][0], look.color[i][1], look.color[i][2]);
    gl::Uniform3f(U("u_seed"), look.seed[0], look.seed[1], look.seed[2]);
    for (const auto& [n, v] : {std::pair{"u_sea", look.sea}, {"u_ice", look.ice}, {"u_clouds", look.clouds}, {"u_craters", look.craters}, {"u_cracks", look.cracks},
                               {"u_lava", look.lava}, {"u_bands", look.bands}, {"u_storms", look.storms}, {"u_churn", look.churn}, {"u_texel", 2.f / float(m.size)}}) gl::Uniform1f(U(n), v);
    gl::BindVertexArray(vao_);
    gl::DrawArrays(GL_TRIANGLES, 0, 3);
    gl::BindVertexArray(0);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace sfa::remaster
