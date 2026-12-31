#include "space_renderer.hpp"
#include "frame_bench.hpp"
#include "asteroid.hpp"
#include "texture_enhance.hpp"
#include "foreign_model.hpp"
#include "mesh_upscale.hpp"

#include "game/ai_steer.hpp"
#include "game/flight.hpp"
#include "render/texmap.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <tuple>

namespace sfa::remaster {

namespace {

constexpr double kPi = 3.14159265358979;
constexpr float kNear = 1.0f, kFar = 4.0e6f;   // logarithmic depth (ships to suns in one pass)

using M4 = std::array<float, 16>;   // column wise as OpenGL

// common part of all shaders: world position relative to the camera (double precision subtracted before on the CPU),
// projection with a vertical field of view, depth logarithmic through gl_FragDepth.
const char* kVs = R"(#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_nrm;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec3 a_col;
layout(location = 4) in float a_extra;
uniform mat4 u_model;      // model → world relative to the camera
uniform mat4 u_view;       // world → camera (x right, y up, −z forward)
uniform mat4 u_proj;
out vec3 v_nrm; out vec2 v_uv; out vec3 v_col; out float v_extra; out float v_w; out vec3 v_pos; out vec3 v_obj;
void main() {
    v_obj = a_pos;
    vec4 w = u_model * vec4(a_pos, 1.0);
    v_pos = w.xyz;
    v_nrm = mat3(u_model) * a_nrm;
    v_uv = a_uv; v_col = a_col; v_extra = a_extra;
    gl_Position = u_proj * (u_view * w);
    v_w = gl_Position.w;
})";

// All shaders output linear light (picture value^2.2); values above 1 glow (scene_target.hpp). Unlit (beams, shield flashes,
// galaxies): colour · (addition + LUMI). Otherwise Lambert + specular (Blinn), sun only from the front, plus point lights of the beams and hits.
const char* kFs = R"(#version 330 core
in vec3 v_nrm; in vec2 v_uv; in vec3 v_col; in float v_extra; in float v_w; in vec3 v_pos; in vec3 v_obj;
uniform sampler2D u_tex;
uniform sampler2D u_spec; uniform int u_foreign;   // foreign model: 1 = glow mask in tx.a, 2 = also specular picture
uniform int u_has_tex; uniform int u_vcol; uniform int u_unlit;
uniform vec3 u_color; uniform float u_lumi; uniform float u_opacity; uniform float u_alpha;
uniform float u_ambient; uniform vec3 u_sun_dir; uniform float u_sun;
uniform int u_npoint; uniform vec3 u_ppos[8]; uniform vec3 u_pcol[8]; uniform float u_prange[8]; uniform float u_pstr[8];
uniform float u_fcoef, u_time;
uniform int u_fog; uniform vec3 u_fog_col; uniform float u_fog_max; uniform float u_fog_far;
uniform float u_film; uniform sampler2D u_shadow; uniform int u_shadowed; uniform mat4 u_shadow_mat;
// destroyed ships: v_extra = how far the spot is from the tear (< 0 = gone), in ship lengths; u_grain = 1 / ship length, 0 = intact
uniform float u_grain, u_heat, u_burn; uniform int u_ncore, u_core; uniform vec3 u_cores[12];
uniform mat4 u_model;
uniform int u_nmark; uniform vec4 u_mark[16]; uniform vec3 u_mark_into[16]; uniform float u_mark_heat[16];   // scorch marks: position, radius; shot direction; glow
uniform float u_rock;   // asteroid: 1 / radius in the mesh, v_uv.x = height (craters), 0 = no rock
uniform vec3 u_level; uniform float u_unit;   // brightness of impulse, warp and windows; world units per mesh unit
uniform int u_nemit; uniform vec4 u_emit_at[16]; uniform vec3 u_emit_dir[16]; uniform vec3 u_emit_flux[16];   // ship_lights.hpp: position and area, normal, luminous flux
out vec4 o_col;
float hash3(vec3 p) { p = fract(p * vec3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yxz + 33.33); return fract((p.x + p.y) * p.z); }
float value_noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash3(i), hash3(i + vec3(1, 0, 0)), f.x), mix(hash3(i + vec3(0, 1, 0)), hash3(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash3(i + vec3(0, 0, 1)), hash3(i + vec3(1, 0, 1)), f.x), mix(hash3(i + vec3(0, 1, 1)), hash3(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float rough(vec3 p, float px) {   // height of the fine structure, octaves down to pixel size
    float s = 0.0, a = 0.5, f = 9.0;
    for (int i = 0; i < 5; ++i) { s += a * mix(value_noise(p * f) - 0.5, 0.0, smoothstep(0.3, 0.8, f * px)); p = p.yzx + 2.7; f *= 2.3; a *= 0.52; }
    return s;
}
vec3 rock(vec3 base, vec3 q, inout vec3 N) {   // q = position in the mesh, radius 1; returns the colour, roughens the normal
    float px = max(length(dFdx(q)), length(dFdy(q))), e = max(px, 0.004), h = rough(q, px);
    vec3 g = vec3(rough(q + vec3(e, 0, 0), px), rough(q + vec3(0, e, 0), px), rough(q + vec3(0, 0, e), px)) - h;
    g = mat3(u_model) * (g / e) / length(u_model[0].xyz);
    N = normalize(N - 0.16 * (g - N * dot(g, N)));
    float patches = value_noise(q * 1.7 + 4.0) * 0.6 + value_noise(q * 4.3 + 8.0) * 0.4, vein = smoothstep(0.62, 0.80, value_noise(q * vec3(3.0, 7.0, 3.0) + 21.0));
    vec3 c = base * 2.6 * (0.62 + 0.55 * patches + 0.55 * h);
    c = mix(c, vec3(dot(c, vec3(0.33))) * vec3(1.10, 1.0, 0.90), 0.45 * vein);
    return c * mix(0.42, 1.0, smoothstep(0.05, 0.45, v_uv.x)) * mix(1.0, 1.45, smoothstep(0.52, 0.68, v_uv.x));   // crater floor dark, fresh rim bright
}
float tear() {   // distance to the tear with a ragged edge
    vec3 q = v_obj * u_grain + 7.0;
    float n = 0.6 * value_noise(q * 34.0) + 0.4 * value_noise(q * 90.0) - 0.5, e = v_extra + 0.02 * n;
    if (u_ncore > 0) {   // wreck part: belongs to the nearest core
        float own = distance(v_obj, u_cores[u_core]), other = 1e30;
        for (int i = 0; i < u_ncore; ++i) if (i != u_core) other = min(other, distance(v_obj, u_cores[i]));
        e = min(e, min((other - own) * u_grain, 1.0) * 0.5 + 0.06 * n);
    }
    return u_burn > 0.0 ? min(e, (value_noise(q * 22.0) * 0.8 + 0.2 * value_noise(q * 70.0) - u_burn * 1.05) * 0.12) : e;
}
float lit(vec3 N, vec3 L) {   // 0 = in the shadow of the own ship; soft edge from 16 samples
    if (u_shadowed == 0) return 1.0;
    vec3 q = (u_shadow_mat * vec4(v_pos, 1.0)).xyz;
    float bias = 0.0025 + 0.006 * (1.0 - max(dot(N, L), 0.0)), s = 0.0;
    vec2 px = 1.0 / vec2(textureSize(u_shadow, 0));
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) s += step(q.z - bias, texture(u_shadow, q.xy + (vec2(x, y) - 1.5) * px * 1.3).r);
    return s / 16.0;
}
// light as in the space pictures of Star Trek II: one hard, cool key light, hardly any fill, metallic shimmering hull
vec3 film_light(vec3 lin, vec3 N, vec3 V, float shine) {
    vec3 L = dot(u_sun_dir, u_sun_dir) > 0.25 ? u_sun_dir : normalize(vec3(-0.45, 0.75, -0.45));   // without a sun in the system
    float nl = max(dot(N, L), 0.0), nv = max(dot(N, V), 0.0), nh = max(dot(N, normalize(L + V)), 0.0);
    float lum = dot(lin, vec3(0.3, 0.59, 0.11)), on = nl > 0.0 ? lit(N, L) : 0.0, edge = pow(1.0 - nv, 4.0);
    vec3 key = vec3(0.74, 0.86, 1.10) * u_sun * u_opacity;
    vec3 metal = mix(lin, vec3(lum), 0.35) + 0.04;
    float gloss = (0.45 * pow(nh, 9.0) + 0.9 * pow(nh, 60.0)) * (0.3 + shine) * smoothstep(0.0, 0.15, nl);
    vec3 c = (lin * nl * 0.72 + metal * (gloss + edge * nl * 0.5)) * key * on;
    c += lin * vec3(0.60, 0.80, 1.25) * (0.020 + 0.030 * max(N.y * 0.5 + 0.5, 0.0) + 0.020 * nv);   // starlight
    return c + metal * vec3(0.45, 0.65, 1.0) * edge * 0.05;
}
// shares of impulse and warp of a glowing colour, as drive_of (ship_lights.cpp), only soft
vec2 drive(vec3 c) {
    vec3 q = max(c, vec3(1e-4));
    return vec2(smoothstep(1.5, 2.1, q.r / q.g) * smoothstep(1.7, 2.3, q.r / q.b), smoothstep(1.15, 1.45, q.b / q.r) * smoothstep(0.85, 1.05, q.b / q.g));
}
void main() {
    if (u_fog != 0 && v_w > u_fog_far) discard;   // fog: cut off beyond 4000 (port: whole triangles, here per pixel)
    float edge = 1.0;
    if (u_grain > 0.0) { edge = tear(); if (edge < 0.0) discard; }
    vec4 tx = u_rock > 0.0 ? vec4(0.0) : texture(u_tex, v_uv);
    vec3 base = u_vcol != 0 ? v_col : (u_has_tex != 0 ? tx.rgb : u_color);
    vec3 lin = pow(base, vec3(2.2)), c;
    if (u_unlit == 2) c = tx.rgb;   // distant objects: already linear (deep_sky.hpp)
    else if (u_unlit == 3) {   // shield flash: bright edge of the hull, running waves
        float rim = 1.0 - abs(dot(normalize(v_nrm), normalize(v_pos)));
        float wave = 0.5 + 0.5 * sin(length(v_obj * vec3(1.0, 1.7, 1.0)) * 0.9 - u_time * 14.0 + 2.0 * sin(v_obj.x * 0.12 + v_obj.y * 0.19) + 2.0 * sin(v_obj.z * 0.10 - u_time * 3.0));
        c = (lin + 0.05) * v_extra * v_extra * (0.7 + 0.9 * rim * rim + 0.35 * wave);
    } else if (u_unlit != 0) c = lin * (v_extra + u_lumi);
    else {
        vec3 N = normalize(v_nrm);
        vec3 V = normalize(-v_pos);
        bool inside = dot(N, V) < 0.0;
        if (inside) N = -N;   // the models are not consistently wound the same way
        if (u_rock > 0.0) lin = rock(u_color, v_obj * u_rock, N);
        float ember = 0.0, extra = v_extra;
        if (u_grain > 0.0) {   // charred towards the tear, the edge glows; through the hole one looks into the dark hull
            float n = value_noise(v_obj * u_grain * 60.0 + 3.0);
            extra = 0.0;
            float scorch = smoothstep(0.05, 0.004, edge + 0.02 * (n - 0.5));
            float hot = value_noise(v_obj * u_grain * 14.0 + 11.0);   // the embers sit in nests, not as an even rim
            ember = smoothstep(0.006, 0.0, edge) * smoothstep(0.25, 0.75, hot) + 0.5 * scorch * smoothstep(0.55, 0.9, n) * hot;
            if (u_foreign != 0 && inside) { scorch = 0.95; ember += 0.16 * n * n * hot; }
            lin *= 1.0 - 0.94 * scorch;
            tx *= 1.0 - scorch;
        }
        float glow = 0.0;
        for (int i = 0; i < u_nmark; ++i) {   // phasers on bare hull: soot with a ragged edge, melted open in the middle
            vec3 q = (v_obj - u_mark[i].xyz) / u_mark[i].w;
            if (dot(q, q) > 4.0) continue;
            float side = u_foreign != 0 ? smoothstep(-0.15, 0.25, dot(normalize(v_nrm * mat3(u_model)), -u_mark_into[i])) : 1.0;   // not through thin walls
            float n = value_noise(q * 2.6 + float(i) * 7.0), fine = value_noise(q * 9.0 + float(i) * 3.0), e = length(q) + (n - 0.5) * 1.1 + (fine - 0.5) * 0.35;
            float soot = (1.0 - smoothstep(0.30, 1.25, e)) * side, melt = (1.0 - smoothstep(0.05, 0.45, e)) * side;
            lin *= 1.0 - 0.93 * soot;
            tx *= 1.0 - soot;
            glow += (melt + 0.35 * soot * smoothstep(0.55, 0.8, fine)) * u_mark_heat[i];
        }
        float d = max(dot(N, u_sun_dir), 0.0);
        float sp = d > 0.0 ? pow(max(dot(N, normalize(u_sun_dir + V)), 0.0), 40.0) * 0.35 : 0.0;
        if (u_rock > 0.0) sp = 0.0;   // dust does not shine
        if (u_foreign == 2) sp *= dot(texture(u_spec, v_uv).rgb, vec3(0.6));
        else if (u_foreign == 1) sp *= 0.3;
        float shine = u_foreign == 2 ? dot(texture(u_spec, v_uv).rgb, vec3(0.4)) : u_foreign == 1 ? 0.35 * tx.g : u_rock > 0.0 ? -0.3 : 0.3;
        vec3 plain = lin * (u_ambient * 0.6 + u_sun * d * u_opacity * 1.15) + vec3(sp * u_sun);
        c = mix(plain, film_light(lin, N, V, shine), min(u_film, 1.0)) * mix(1.0, 0.75, max(u_film - 1.0, 0.0));
        vec2 dr = drive(lin);
        float engine = max(dr.x, dr.y), level = dot(dr, u_level.xy) / max(dr.x + dr.y, 1e-3), m = max(lin.r, max(lin.g, lin.b));
        float boost = u_lumi * mix(1.0, 2.6, smoothstep(0.35, 0.9, u_lumi));
        // under load the light becomes white hot: saturated red or blue cannot get brighter in the picture
        vec3 hot = m * (dr.x * vec3(1.0, 0.36, 0.12) * max(u_level.x - 0.6, 0.0) * 1.9 + dr.y * vec3(0.45, 0.65, 1.0) * max(u_level.y - 0.8, 0.0) * 0.3);
        c += hot * boost + lin * (extra + boost * mix(1.0, level, engine));   // engines, deflector overexpose
        if (u_foreign != 0 || (u_has_tex != 0 && u_vcol == 0)) {
            vec3 win = vec3(1.7, 1.25, 0.7);   // windows of the original ships: warm
            if (u_foreign != 0) win = lin * mix(0.7, 1.7 * mix(0.35, 1.15, smoothstep(0.3, 0.65, value_noise(v_obj * u_unit * 0.4 + 5.0))), smoothstep(0.35, 0.8, tx.a * m));   // not every window equally bright
            c += tx.a * mix(win * u_level.z, lin * (u_foreign != 0 ? 2.2 / sqrt(max(m, 0.02)) : 1.7 / max(m, 0.02)) * level + hot * 2.0 / sqrt(max(m, 0.02)), engine * (u_foreign != 0 ? 1.0 : smoothstep(0.03, 0.08, m)));
        }
        for (int i = 0; i < u_nemit; ++i) {   // glow of the own engines on the hull
            vec3 L = u_emit_at[i].xyz - v_pos;
            float at = dot(N, L), from = -dot(u_emit_dir[i], L);
            if (at <= 0.0 || from <= 0.0) continue;   // most of the hull
            float d2 = dot(L, L);
            c += (lin + 0.015) * u_emit_flux[i] * at * from / (max(d2, 1e-6) * (3.1416 * d2 + u_emit_at[i].w));
        }
        c += mix(vec3(0.9, 0.09, 0.01), vec3(2.4, 0.75, 0.14), clamp(ember * u_heat, 0.0, 1.0)) * ember * u_heat;
        c += mix(vec3(0.9, 0.09, 0.01), vec3(2.8, 1.1, 0.3), clamp(glow, 0.0, 1.0)) * glow;
        for (int i = 0; i < u_npoint; ++i) {
            vec3 L = u_ppos[i] - v_pos;
            float dd = length(L), k = clamp(1.0 - dd / u_prange[i], 0.0, 1.0);
            c += (lin + 0.02) * u_pcol[i] * k * k * u_pstr[i] * (0.35 + 0.65 * max(dot(N, L / max(dd, 1e-3)), 0.0));
        }
    }
    // depth fog (spacesetcolor): Direct3D depth clamp(1 − 128/z) up to at most u_fog_max towards the fog colour
    if (u_fog != 0) c = mix(c, u_fog_col, clamp(1.0 - 128.0 / max(v_w, 1.0), 0.0, 1.0) * u_fog_max);
    o_col = vec4(c, u_alpha);
    gl_FragDepth = log2(max(1e-6, 1.0 + v_w)) * u_fcoef * 0.5;
})";

const char* kShadowVs = R"(#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 4) in float a_extra;
uniform mat4 u_mat;
uniform int u_broken;   // destroyed ship: a_extra < 0 = spot missing
out float v_depth; out float v_rest;
void main() { gl_Position = u_mat * vec4(a_pos, 1.0); v_depth = gl_Position.z * 0.5 + 0.5; v_rest = u_broken != 0 ? a_extra : 1.0; })";
const char* kShadowFs = R"(#version 330 core
in float v_depth; in float v_rest; out vec4 o_col;
void main() { if (v_rest < 0.0) discard; o_col = vec4(v_depth); })";

// pictures in the scene (explosions, torpedoes, warp flashes, lens flares, lead marks): always turned to the camera
const char* kSpriteVs = R"(#version 330 core
layout(location = 0) in vec2 a_corner;
uniform vec3 u_center;     // camera frame (x right, y up, −z forward)
uniform vec2 u_half;       // half size: world units or (screen) NDC
uniform int u_screen;
uniform float u_bias;
uniform mat4 u_proj;
out vec2 v_uv; out float v_w;
void main() {
    vec3 c = u_center;
    float z = -c.z;
    float zb = max(z - u_bias, 0.5);
    if (u_screen != 0) {
        vec4 p = u_proj * vec4(c * (zb / z), 1.0);
        gl_Position = p + vec4(a_corner * u_half * p.w, 0.0, 0.0);
    } else {
        vec3 q = (c + vec3(a_corner * u_half, 0.0)) * (zb / z);
        gl_Position = u_proj * vec4(q, 1.0);
    }
    v_w = gl_Position.w;
    v_uv = vec2(a_corner.x * 0.5 + 0.5, 0.5 - a_corner.y * 0.5);
})";
const char* kSpriteFs = R"(#version 330 core
in vec2 v_uv; in float v_w;
uniform sampler2D u_tex; uniform float u_fcoef;
out vec4 o_col;
void main() {
    vec4 t = texture(u_tex, v_uv);
    if (t.a <= 0.0) discard;
    o_col = vec4(pow(t.rgb, vec3(2.2)), t.a);
    gl_FragDepth = log2(max(1e-6, 1.0 + v_w)) * u_fcoef * 0.5;
})";

// warp flash instead of the picture of the game (WARPnn.PCX): a burst of fine rays in the blue of the streaks of light around a white core. A ship that
// leaves sends the rays outwards until they come off the core and fade; for one that arrives they close in and end in the core.
// The engine shows the flash for one second (0x53f490).
const char* kFlashFs = R"(#version 330 core
in vec2 v_uv; in float v_w;
uniform float u_age; uniform int u_arrival; uniform float u_fcoef;
out vec4 o_col;
float hash(float n) { return fract(sin(n * 91.345) * 47453.5453); }
float around(float turn, float n, float seed) {   // soft random value along the circle, n cells, without a seam
    float x = turn * n, i = floor(x), f = x - i;
    return mix(hash(mod(i, n) + seed), hash(mod(i + 1.0, n) + seed), f * f * (3.0 - 2.0 * f));
}
void main() {
    vec2 p = v_uv * 2.0 - 1.0;
    float r = length(p), turn = atan(p.y, p.x) / 6.2831853 + 0.5;
    bool arrival = u_arrival != 0;
    float reach = 0.42 + 0.58 * around(turn, 97.0, 400.0) * (0.55 + 0.45 * around(turn, 23.0, 460.0));   // each ray with its own length
    float head = arrival ? reach * (1.0 - smoothstep(0.08, 0.50, u_age) + 0.75 * smoothstep(0.44, 0.58, u_age)) + 0.02 : reach * (1.0 - exp(-11.0 * u_age));
    float tail = arrival ? head * (1.0 - smoothstep(0.0, 0.30, u_age)) * 0.8 : head * smoothstep(0.06, 0.55, u_age);
    float q = clamp(r / head, 0.0, 1.0), thin = 5.0 + 22.0 * q;                                       // needles: narrower towards the tip
    float px = max(length(dFdx(p)), 1e-5), cell = 6.2831853 * r / px;                                  // circumference in pixels
    float fine = min(thin, max(1.0, pow(cell / 260.0, 2.0))), broad = min(2.2 * thin, max(1.0, pow(cell / 90.0, 2.0)));   // never narrower than a pixel
    float ray = pow(around(turn, 260.0, 3.0), fine) * sqrt(fine / thin) + 1.3 * pow(around(turn, 90.0, 170.0), broad) * sqrt(broad / (2.2 * thin));
    float on = smoothstep(tail * 0.4 - 0.02, tail + 0.05, r) * (1.0 - smoothstep(0.45, 1.0, q));
    float life = arrival ? smoothstep(0.0, 0.15, u_age) * (1.0 - smoothstep(0.58, 0.92, u_age)) : exp(-3.2 * u_age) * (1.0 - smoothstep(0.30, 0.75, u_age));
    vec3 c = mix(vec3(0.85, 0.93, 1.0), vec3(0.14, 0.34, 1.0), smoothstep(0.05, 0.55, r)) * ray * on * life * 1.1;
    float s = arrival ? smoothstep(0.42, 0.60, u_age) * smoothstep(1.0, 0.62, u_age) : smoothstep(0.0, 0.05, u_age) * exp(-6.0 * u_age) * (1.0 - smoothstep(0.5, 0.8, u_age));
    if (s > 0.001) {
        c += vec3(0.95, 0.98, 1.0) * 0.7 * exp(-pow(r / (0.065 * s + 0.004), 2.0)) * s;
        c += vec3(0.10, 0.32, 1.0) * 0.25 * exp(-r / (0.12 * s + 0.004)) * s * pow(1.0 - min(r, 1.0), 2.0);
    }
    c *= smoothstep(1.0, 0.8, r);
    if (max(c.r, max(c.g, c.b)) < 0.0001) discard;
    o_col = vec4(c, 1.0);
    gl_FragDepth = log2(max(1e-6, 1.0 + v_w)) * u_fcoef * 0.5;
})";

// points: particles, position in the camera frame (x right, y up, −z forward)
const char* kPointVs = R"(#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_col;
uniform mat4 u_proj; uniform mat4 u_face;
uniform float u_size; uniform float u_fcoef;
out vec3 v_col;
void main() {
    vec4 p = u_proj * (u_face * vec4(a_pos, 1.0));
    p.z = (log2(max(1e-6, 1.0 + p.w)) * u_fcoef - 1.0) * p.w;
    gl_Position = p;
    gl_PointSize = u_size;
    v_col = a_col;
})";

// wide fields of view: the scene lies in a cube (five sides of 90°) and is brought stereographically onto the picture. Conformal:
// circles (planets, suns) stay round everywhere instead of being stretched at the edge as with central projection.
const char* kComposeVs = R"(#version 330 core
out vec2 v_ndc;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    v_ndc = p;
    gl_Position = vec4(p, 0.0, 1.0);
})";
const char* kComposeFs = R"(#version 330 core
in vec2 v_ndc;
uniform samplerCube u_cube;
uniform float u_aspect;   // width/height
uniform float u_s;        // half picture height corresponds to 2·atan(u_s)
out vec4 o_col;
void main() {
    vec2 q = v_ndc * vec2(u_aspect, 1.0);
    float r = length(q);
    float th = 2.0 * atan(r * u_s);
    vec2 d = r > 0.0 ? q / r * sin(th) : vec2(0.0);
    o_col = texture(u_cube, vec3(d, -cos(th)));   // premultiplied, coverage in a: blended over the sky
})";
const char* kPointFs = R"(#version 330 core
in vec3 v_col; out vec4 o_col;
uniform float u_alpha;
void main() { o_col = vec4(pow(v_col, vec3(2.2)), u_alpha); })";

M4 perspective(double vfov, double aspect) {
    const float t = float(1.0 / std::tan(vfov / 2));
    return {t / float(aspect), 0, 0, 0, 0, t, 0, 0, 0, 0, (kFar + kNear) / (kNear - kFar), -1, 0, 0, 2 * kFar * kNear / (kNear - kFar), 0};
}

// camera frame: columns of cam.rot = right, up, forward (world). GL eye: x right, y up, −z forward.
M4 view_matrix(const render::Mat3& r) {
    return {float(r[0]), float(r[1]), float(-r[2]), 0,
            float(r[3]), float(r[4]), float(-r[5]), 0,
            float(r[6]), float(r[7]), float(-r[8]), 0,
            0, 0, 0, 1};
}

// model: world = rot · (scale · p) + pos (rot row by row); pos relative to the camera
M4 model_matrix(const render::SceneModel& m, const render::Vec3& cam) {
    const float s = float(m.scale);
    const auto& r = m.rot;
    return {float(r[0]) * s, float(r[3]) * s, float(r[6]) * s, 0,
            float(r[1]) * s, float(r[4]) * s, float(r[7]) * s, 0,
            float(r[2]) * s, float(r[5]) * s, float(r[8]) * s, 0,
            float(m.pos[0] - cam[0]), float(m.pos[1] - cam[1]), float(m.pos[2] - cam[2]), 1};
}

M4 mul(const M4& a, const M4& b) {
    M4 r{};
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += a[size_t(k * 4 + rr)] * b[size_t(c * 4 + k)];
            r[size_t(c * 4 + rr)] = v;
        }
    return r;
}

// cube side i (GL order +X, −X, +Y, −Y, +Z, −Z) as a rotation camera frame → side (lookAt with the usual up directions
// for cube textures); rows right, up, backward
M4 cube_face(int i) {
    static const float f[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const float u[6][3] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
    const float* F = f[i]; const float* Up = u[i];
    const float sx = F[1] * Up[2] - F[2] * Up[1], sy = F[2] * Up[0] - F[0] * Up[2], sz = F[0] * Up[1] - F[1] * Up[0];
    const float ux = sy * F[2] - sz * F[1], uy = sz * F[0] - sx * F[2], uz = sx * F[1] - sy * F[0];
    return {sx, ux, -F[0], 0, sy, uy, -F[1], 0, sz, uz, -F[2], 0, 0, 0, 0, 1};
}

std::array<float, 3> rgb(const formats::Rgb& c) { return {float(c.r) / 255.f, float(c.g) / 255.f, float(c.b) / 255.f}; }

std::array<float, 3> linear(std::array<float, 3> c) { for (float& x : c) x = std::pow(x, 2.2f); return c; }

// 1 / longest side of the mesh: measure of the fracture edges
template <class Mesh> float grain(const Mesh& m) { return 1.f / std::max({m.hi[0] - m.lo[0], m.hi[1] - m.lo[1], m.hi[2] - m.lo[2], 1e-6f}); }

} // namespace

bool SpaceRenderer::init(std::string& err) {
    prog_ = gl::program(kVs, kFs, err);
    if (!prog_) return false;
    sprite_prog_ = gl::program(kSpriteVs, kSpriteFs, err);
    if (!sprite_prog_) return false;
    flash_prog_ = gl::program(kSpriteVs, kFlashFs, err);
    if (!flash_prog_) return false;
    point_prog_ = gl::program(kPointVs, kPointFs, err);
    if (!point_prog_) return false;
    if (!sky_.init(err)) return false;
    if (!bodies_.init(err) || !deep_sky_.init(err)) return false;
    compose_prog_ = gl::program(kComposeVs, kComposeFs, err);
    if (!compose_prog_) return false;
    shadow_prog_ = gl::program(kShadowVs, kShadowFs, err);
    if (!shadow_prog_) return false;
    if (!target_.init(err) || !effects_.init(err) || !streaks_.init(err) || !dust_streaks_.init(err)) return false;
    gl::GenVertexArrays(1, &quad_vao_); gl::GenBuffers(1, &quad_vbo_);
    gl::BindVertexArray(quad_vao_); gl::BindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    const float quad[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    gl::BufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    gl::GenVertexArrays(1, &pt_vao_); gl::GenBuffers(1, &pt_vbo_);
    gl::BindVertexArray(pt_vao_); gl::BindBuffer(GL_ARRAY_BUFFER, pt_vbo_);
    gl::EnableVertexAttribArray(0); gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    gl::BindVertexArray(0);
    return true;
}

void SpaceRenderer::set_settings(const Settings& s) {
    target_.set_quality(s.samples, s.glow);
    sky_.set_strength(s.nebula, s.milky_way);
    film_ = s.film;
    if (s.rounded == rounded_on_) return;
    rounded_on_ = s.rounded;
    for (auto& [key, g] : meshes_) { gl::DeleteBuffers(1, &g.vbo); gl::DeleteVertexArrays(1, &g.vao); }   // rebuild the meshes
    meshes_.clear();
}

GLuint SpaceRenderer::texture(const formats::Indexed* img) {
    if (!img || img->width <= 0 || img->height <= 0) return 0;
    if (auto it = textures_.find(img); it != textures_.end()) return it->second;
    const FrameBench::Span span("load textures");
    formats::Rgba src = formats::to_rgba(*img);
    const auto glow = glow_mask(src);   // alpha = glow strength
    for (size_t i = 0; i < glow.size(); ++i) src.data[i * 4 + 3] = glow[i];
    const formats::Rgba rgba = soften(scale2x(scale2x(src)));
    GLuint t = 0;
    gl::GenTextures(1, &t);
    glow_images_[t] = std::move(src);
    sun_color_.erase(t);
    gl::BindTexture(GL_TEXTURE_2D, t);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rgba.width, rgba.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data.data());
    gl::GenerateMipmap(GL_TEXTURE_2D);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    return textures_[img] = t;
}

void SpaceRenderer::set_ship_models(std::map<std::string, std::string> files) {
    ship_files_ = std::move(files);
    clear_damage();   // holds textures and vertices of the previous models
    for (auto it = foreign_.begin(); it != foreign_.end();) {   // release models that nobody needs any more
        Foreign& f = it->second;
        if (it->first == preview_file_ || std::any_of(ship_files_.begin(), ship_files_.end(), [&](const auto& s) { return s.second == it->first; })) { ++it; continue; }
        if (!f.textures.empty()) gl::DeleteTextures(GLsizei(f.textures.size()), f.textures.data());
        if (f.mesh.vao) { gl::DeleteBuffers(1, &f.mesh.vbo); gl::DeleteVertexArrays(1, &f.mesh.vao); }
        it = foreign_.erase(it);
    }
}

std::array<float, 16> SpaceRenderer::fit(const formats::Lwo& original, const Foreign& f) {
    std::array<float, 3> lo = original.points[0], hi = lo;
    for (const auto& p : original.points) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
    const auto longest = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return std::max({b[0] - a[0], b[1] - a[1], b[2] - a[2]}); };
    const float k = longest(lo, hi) / std::max(longest(f.lo, f.hi), 1e-6f);
    M4 m{k, 0, 0, 0, 0, k, 0, 0, 0, 0, k, 0, 0, 0, 0, 1};
    for (size_t i = 0; i < 3; ++i) m[12 + i] = (lo[i] + hi[i]) / 2 - k * (f.lo[i] + f.hi[i]) / 2;
    return m;
}

const SpaceRenderer::Foreign* SpaceRenderer::foreign(const std::string& file) {
    if (const auto it = foreign_.find(file); it != foreign_.end()) return it->second.ok ? &it->second : nullptr;
    Foreign& f = foreign_[file];
    const FrameBench::Span span("load BC models");
    ForeignModel m;
    try { m = load_foreign_model(file); }
    catch (const std::exception& e) { SDL_Log("ship model %s: %s", file.c_str(), e.what()); return nullptr; }
    for (const auto& name : m.missing) SDL_Log("ship model %s: texture missing: %s", file.c_str(), name.c_str());
    auto load = [&](const formats::Rgba& img) {
        if (img.data.empty()) return GLuint(0);
        GLuint t = 0;
        gl::GenTextures(1, &t);
        gl::BindTexture(GL_TEXTURE_2D, t);
        gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.data.data());
        gl::GenerateMipmap(GL_TEXTURE_2D);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        f.textures.push_back(t);
        return t;
    };
    std::vector<std::pair<GLuint, GLuint>> tex;
    for (const auto& t : m.textures) { const GLuint a = load(t.image), b = load(t.specular); tex.emplace_back(a, b); }
    std::vector<float> verts;
    for (const auto& p : m.parts) {
        Batch b;
        b.first = GLint(verts.size() / kStride);
        b.count = GLsizei(p.verts.size());
        b.color = p.color;
        if (p.texture >= 0) std::tie(b.tex, b.spec) = tex[size_t(p.texture)];
        for (const auto& v : p.verts) verts.insert(verts.end(), {v.p[0], v.p[1], v.p[2], v.n[0], v.n[1], v.n[2], v.uv[0], v.uv[1], 1.f, 1.f, 1.f, 0.f});
        f.mesh.batches.push_back(b);
    }
    {
        std::vector<GlowPart> parts;
        for (size_t i = 0; i < m.parts.size(); ++i)
            if (m.parts[i].texture >= 0 && !m.textures[size_t(m.parts[i].texture)].image.data.empty())
                parts.push_back({size_t(f.mesh.batches[i].first), size_t(f.mesh.batches[i].count), &m.textures[size_t(m.parts[i].texture)].image});
        f.mesh.emitters = find_emitters(verts, size_t(kStride), parts, kMaxEmitters);
    }
    upload(f.mesh, verts);
    f.verts = std::move(verts);
    f.lo = f.mesh.lo = m.lo; f.hi = f.mesh.hi = m.hi;
    f.ok = true;
    return &f;
}

GLuint SpaceRenderer::sprite_texture(const render::SpriteTexture* s) {
    if (!s || s->width <= 0 || s->height <= 0) return 0;
    if (auto it = sprites_.find(s); it != sprites_.end()) return it->second;
    std::vector<uint8_t> px(size_t(s->width) * size_t(s->height) * 4);
    for (size_t i = 0; i < s->texels.size() && i * 4 + 3 < px.size(); ++i)
        for (size_t k = 0; k < 4; ++k) px[i * 4 + k] = uint8_t(std::clamp(s->texels[i][k], 0.f, 1.f) * 255.f + 0.5f);
    GLuint t = 0;
    gl::GenTextures(1, &t);
    gl::BindTexture(GL_TEXTURE_2D, t);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s->width, s->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl::TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return sprites_[s] = t;
}

const SpaceRenderer::Rounded& SpaceRenderer::rounded(const formats::Lwo* m) {
    if (auto it = rounded_.find(net_key(*m)); it != rounded_.end()) return it->second;
    float radius = 0;
    int surface = 0;
    if (rock_only(*m) && !bodies_.sphere(m, radius, surface)) {
        RockMesh rock = rock_mesh(*m);
        return rounded_[net_key(*m)] = {rock.mesh, std::move(rock.mesh), std::move(rock.height)};
    }
    UpscaledMesh up = upscale_mesh(*m);
    Rounded r{up.mesh, std::move(up.mesh), {}};
    r.uv_mesh.uv_points.clear();
    r.uv_mesh.points = std::move(up.flat_points);
    // game models are composed of parts and scaled; the texture projection computes with the part positions of the files (uv_points).
    // refine the same mesh with these positions: equal polygons give the same point sequence, of which the points without curvature.
    if (m->uv_points.size() == m->points.size()) {
        formats::Lwo src = *m;
        src.points = m->uv_points;
        src.uv_points.clear();
        UpscaledMesh uv = upscale_mesh(src);
        if (uv.flat_points.size() == r.mesh.points.size() && uv.mesh.polys.size() == r.mesh.polys.size()) r.uv_mesh.points = std::move(uv.flat_points);
    }
    return rounded_[net_key(*m)] = std::move(r);
}

// shield flash without hard polygons: the original switches whole polygons on. Here every vertex gets the share of its visible polygons as
// brightness, all polygons are drawn; so the spot runs out towards the edge. Vertices at the same position count as one.
render::SceneModel SpaceRenderer::soft_shield(const render::SceneModel& m) {
    struct Sum { float light = 0; int seen = 0, all = 0; };
    std::map<std::array<float, 3>, Sum> at;
    for (size_t i = 0; i < m.mesh->polys.size(); ++i) {
        const bool hidden = i < m.poly_hidden.size() && m.poly_hidden[i];
        for (uint16_t vi : m.mesh->polys[i].verts) {
            const auto& p = m.mesh->points[vi];
            Sum& s = at[{p[0], p[1], p[2]}];
            ++s.all;
            if (hidden) continue;
            ++s.seen;
            s.light = std::max(s.light, vi < m.point_light.size() ? m.point_light[vi] : 0.f);
        }
    }
    render::SceneModel r = m;
    r.poly_hidden.clear();
    r.point_light.assign(m.mesh->points.size(), 0.f);
    for (size_t i = 0; i < r.point_light.size(); ++i) {
        const auto& p = m.mesh->points[i];
        if (auto it = at.find({p[0], p[1], p[2]}); it != at.end() && it->second.all) r.point_light[i] = it->second.light * float(it->second.seen) / float(it->second.all);
    }
    return r;
}

// mesh into triangles, one bundle per surface. smooth: vertex normals averaged over polygons of the same face that bend by at most 50°; otherwise flat
void SpaceRenderer::build(const render::SceneModel& m, const formats::Lwo& mesh, const formats::Lwo& uv_mesh, bool smooth, std::vector<float>& verts,
                          std::vector<Batch>& batches, const std::vector<float>& rock) {
    auto surf_of = [&](const formats::LwoPoly& pl) -> const formats::Surface* {
        if (pl.surface < 0 || size_t(pl.surface) >= mesh.surface_names.size()) return nullptr;
        for (const auto& s : mesh.surfaces) if (s.name == mesh.surface_names[size_t(pl.surface)]) return &s;
        return nullptr;
    };
    std::map<int, std::vector<size_t>> by_surface;
    for (size_t i = 0; i < mesh.polys.size(); ++i) {
        if (i < m.poly_hidden.size() && m.poly_hidden[i]) continue;
        by_surface[mesh.polys[i].surface].push_back(i);
    }
    std::vector<std::array<float, 3>> face(mesh.polys.size(), {0, 0, 0});
    for (size_t i = 0; i < mesh.polys.size(); ++i) {
        const auto& pl = mesh.polys[i];
        auto& n = face[i];
        for (size_t k = 1; k + 1 < pl.verts.size(); ++k) {
            const auto& a = mesh.points[pl.verts[0]];
            const auto& p1 = mesh.points[pl.verts[k]];
            const auto& p2 = mesh.points[pl.verts[k + 1]];
            const float ux = p1[0] - a[0], uy = p1[1] - a[1], uz = p1[2] - a[2], vx = p2[0] - a[0], vy = p2[1] - a[1], vz = p2[2] - a[2];
            n[0] += uy * vz - uz * vy; n[1] += uz * vx - ux * vz; n[2] += ux * vy - uy * vx;
        }
        const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (nl > 0) for (auto& x : n) x /= nl;
    }
    std::vector<std::vector<size_t>> point_polys;
    if (smooth) {
        point_polys.resize(mesh.points.size());
        for (size_t i = 0; i < mesh.polys.size(); ++i) for (uint16_t v : mesh.polys[i].verts) point_polys[v].push_back(i);
    }
    const float cos_max = std::cos(50.f * 3.14159265f / 180.f);
    std::vector<std::array<float, 2>> uv;
    for (const auto& [sid, polys] : by_surface) {
        Batch b;
        b.first = GLint(verts.size() / kStride);
        const formats::Surface* s = polys.empty() ? nullptr : surf_of(mesh.polys[polys[0]]);
        if (s) {
            b.color = {float(s->color[0]) / 255.f, float(s->color[1]) / 255.f, float(s->color[2]) / 255.f};
            b.lumi = float(s->luminosity) / 256.f;
            b.transparent = s->transparent;
            if (!s->ctex.empty() && !s->texture_base().empty() && m.tex) b.tex = texture(m.tex(s->texture_base()));
            float radius = 0;
            int surface = 0;
            if (rounded_on_ && b.tex && rock_surface(*s) && !bodies_.sphere(m.mesh, radius, surface)) {   // rock: mean colour of the original picture (linear)
                std::array<double, 3> sum{};
                const auto& img = glow_images_.at(b.tex).data;
                for (size_t i = 0; i + 3 < img.size(); i += 4) for (size_t k = 0; k < 3; ++k) sum[k] += std::pow(img[i + k] / 255.0, 2.2);
                for (size_t k = 0; k < 3; ++k) b.color[k] = float(sum[k] * 4 / double(img.size()));
                std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                for (size_t pi : polys) for (uint16_t v : mesh.polys[pi].verts) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], mesh.points[v][k]); hi[k] = std::max(hi[k], mesh.points[v][k]); }
                b.rock = 2 / std::max(std::cbrt((hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2])), 1e-3f);
            }
        }
        for (size_t pi : polys) {
            const auto& pl = mesh.polys[pi];
            if (pl.verts.size() < 3) continue;
            const std::array<float, 3> fn = face[pi];
            auto normal = [&](uint16_t vi) {
                if (!smooth) return fn;
                std::array<float, 3> n{0, 0, 0};
                for (size_t q : point_polys[vi]) {
                    const auto& g = face[q];
                    if (mesh.polys[q].surface != pl.surface || g[0] * fn[0] + g[1] * fn[1] + g[2] * fn[2] < cos_max) continue;
                    for (int c = 0; c < 3; ++c) n[size_t(c)] += g[size_t(c)];
                }
                const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (l <= 0) return fn;
                for (auto& x : n) x /= l;
                return n;
            };
            const bool has_uv = b.tex && s && render::polygon_uv(*s, uv_mesh, pl, uv);
            const std::array<uint8_t, 3> pc = pi < m.poly_color.size() ? m.poly_color[pi] : std::array<uint8_t, 3>{255, 255, 255};
            for (size_t k = 1; k + 1 < pl.verts.size(); ++k)
                for (size_t c : {size_t(0), k, k + 1}) {
                    const uint16_t vi = pl.verts[c];
                    const auto& p = mesh.points[vi];
                    const float extra = vi < m.point_light.size() ? m.point_light[vi] : 0.f;
                    const std::array<float, 3> n = normal(vi);
                    verts.insert(verts.end(), {p[0], p[1], p[2], n[0], n[1], n[2], b.rock > 0 ? (rock.empty() ? 0.5f : rock[vi]) : has_uv ? uv[c][0] : 0.f, has_uv ? uv[c][1] : 0.f,
                                               float(pc[0]) / 255.f, float(pc[1]) / 255.f, float(pc[2]) / 255.f, extra});
                }
        }
        b.count = GLsizei(verts.size() / kStride) - b.first;
        if (b.count > 0) batches.push_back(b);
    }
}

SpaceRenderer::NetKey SpaceRenderer::net_key(const formats::Lwo& m) {
    return {reinterpret_cast<size_t>(&m), m.points.size(), m.polys.size(), size_t(std::count(m.part_detached.begin(), m.part_detached.end(), uint8_t(1)))};
}

const SpaceRenderer::GpuMesh& SpaceRenderer::mesh_for(const render::SceneModel& m) {
    std::vector<float> verts;
    std::vector<Batch> batches;
    MeshKey key{net_key(*m.mesh), {}};
    for (const auto& s : m.mesh->surfaces) key.tex.push_back(m.tex && !s.ctex.empty() ? static_cast<const void*>(m.tex(s.texture_base())) : nullptr);
    auto it = meshes_.find(key);
    if (it == meshes_.end()) {
        const FrameBench::Span span("build meshes");
        if (rounded_on_) {
            const Rounded& r = rounded(m.mesh);
            build(m, r.mesh, r.uv_mesh, true, verts, batches, r.rock);
        } else build(m, *m.mesh, *m.mesh, true, verts, batches);
        GpuMesh g;
        g.batches = batches;
        std::vector<GlowPart> parts;
        for (const auto& b : batches) {
            const auto img = glow_images_.find(b.tex);
            const float x = std::clamp((b.lumi - 0.35f) / 0.55f, 0.f, 1.f);   // overexposes as in the shader
            parts.push_back({size_t(b.first), size_t(b.count), img == glow_images_.end() || b.rock > 0 ? nullptr : &img->second, b.color, b.lumi * (1 + 1.6f * x * x * (3 - 2 * x)), true});
        }
        g.emitters = find_emitters(verts, size_t(kStride), parts, kMaxEmitters);
    g.lo = g.hi = m.mesh->points[0];
    for (const auto& p : m.mesh->points) for (size_t k = 0; k < 3; ++k) { g.lo[k] = std::min(g.lo[k], p[k]); g.hi[k] = std::max(g.hi[k], p[k]); }
        upload(g, verts);
        it = meshes_.emplace(key, std::move(g)).first;
    }
    it->second.used = frame_;
    return it->second;
}

// unit sphere around the centre, seen slightly from above; camera at the origin, view to +z (LightWave)
void SpaceRenderer::draw_model(const render::SceneModel& m, const std::string& file, double angle, const Rect& dst, int win_h, const formats::Rgba& ramp) {
    const float c = float(std::cos(angle)), s = float(std::sin(angle)), ct = std::cos(.35f), st = std::sin(.35f);
    draw_model(m, file, M4{c, -s * st, -s * ct, 0, 0, ct, -st, 0, s, c * st, c * ct, 0, 0, 0, 4.2f, 1}, nullptr, dst, win_h, ramp);
}

void SpaceRenderer::draw_model(const engine::Engine::ShipPreview& v, const std::string& file, const Rect& dst, int win_h, const formats::Rgba& ramp) {
    M4 turn{};
    for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) turn[i * 4 + j] = float(v.rot[i * 3 + j]);   // columns of rot: right, up, forward
    turn[14] = 4.2f; turn[15] = 1;
    draw_model(v.model, file, turn, &v, dst, win_h, ramp);
}

void SpaceRenderer::draw_model(const render::SceneModel& m, const std::string& file, const M4& turn, const engine::Engine::ShipPreview* video, const Rect& dst, int win_h, const formats::Rgba& ramp) {
    if (!m.mesh || m.mesh->points.empty() || dst.w <= 0 || dst.h <= 0) return;
    ++frame_;
    if (file != preview_file_) { preview_file_ = file; set_ship_models(ship_files_); }
    const Foreign* f = file.empty() ? nullptr : foreign(file);
    const GpuMesh& g = f ? f->mesh : mesh_for(m);
    std::array<float, 3> lo = m.mesh->points[0], hi = lo;
    for (const auto& p : m.mesh->points) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
    float radius = 0;
    for (size_t k = 0; k < 3; ++k) radius += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
    radius = std::max(std::sqrt(radius), 1e-3f);
    const float k = 1 / radius;
    M4 model = mul(turn, M4{k, 0, 0, 0, 0, k, 0, 0, 0, 0, k, 0, -k * (lo[0] + hi[0]) / 2, -k * (lo[1] + hi[1]) / 2, -k * (lo[2] + hi[2]) / 2, 1});
    if (f) model = mul(model, fit(*m.mesh, *f));
    const double aspect = double(dst.w) / double(dst.h);
    const M4 proj = perspective(2 * std::atan(std::tan(0.245) / std::min(1.0, aspect)), aspect), view{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1};
    Shadow shadow;
    if (film_ > 0) { begin_shadows(); shadow = cast_shadow(g, model, {-.48f, .62f, -.62f}, 0); }
    target_.resize(dst.w, dst.h);
    target_.begin();
    gl::Disable(GL_BLEND);
    if (video && !video->dots.empty()) {
        std::vector<float> pts;
        for (const auto& d : video->dots)
            pts.insert(pts.end(), {(2 * (float(d.x) + .5f) / float(video->w) - 1) / proj[0], (1 - 2 * (float(d.y) + .5f) / float(video->h)) / proj[5], -1.f,
                                   float(d.color.r) / 255, float(d.color.g) / 255, float(d.color.b) / 255});
        gl::Disable(GL_DEPTH_TEST);
        draw_points(pts, proj, std::max(1.5f, float(dst.h) / float(video->h) * .7f));
    }
    gl::Enable(GL_DEPTH_TEST);
    gl::DepthFunc(GL_LEQUAL);
    gl::UseProgram(prog_);
    auto U = [&](const char* n) { return gl::location(prog_, n); };
    gl::UniformMatrix4fv(U("u_model"), 1, GL_FALSE, model.data());
    gl::UniformMatrix4fv(U("u_view"), 1, GL_FALSE, view.data());
    gl::UniformMatrix4fv(U("u_proj"), 1, GL_FALSE, proj.data());
    for (const char* n : {"u_unlit", "u_vcol", "u_fog", "u_npoint", "u_tex"}) gl::Uniform1i(U(n), 0);
    gl::Uniform1i(U("u_spec"), 1); gl::Uniform1i(U("u_shadow"), 2);
    gl::ActiveTexture(GL_TEXTURE0 + 2);
    gl::BindTexture(GL_TEXTURE_2D, shadow_tex_);
    gl::Uniform1f(U("u_film"), film_);
    use_shadow(shadow);
    gl::Uniform1f(U("u_fcoef"), float(2.0 / std::log2(kFar + 1.0)));
    gl::Uniform1f(U("u_ambient"), .3f); gl::Uniform1f(U("u_sun"), .75f); gl::Uniform1f(U("u_opacity"), 1.f); gl::Uniform1f(U("u_alpha"), 1.f);
    gl::Uniform3f(U("u_sun_dir"), -.48f, .62f, -.62f);
    use_lights(g.emitters, model, {1, 1, 1});
    gl::BindVertexArray(g.vao);
    for (const auto& b : g.batches) draw_batch(b, f != nullptr);
    gl::BindVertexArray(0);
    gl::Disable(GL_DEPTH_TEST);
    target_.present({dst.x, win_h - dst.y - dst.h, dst.w, dst.h}, ramp);
}

void SpaceRenderer::draw_planet(const engine::Engine::ShipPreview& v, uint32_t now, const Rect& dst, int win_h, const formats::Rgba& ramp) {
    if (v.planet.empty() || dst.w <= 0 || dst.h <= 0) return;
    ++frame_;
    BodySpheres::Body b;
    b.look = v.picture ? library_look(v.picture, v.planet) : planet_look(v.texture, v.planet);
    const double aspect = double(dst.w) / double(dst.h);
    const float half = .2f;   // tangent of half the field of view of the smaller side
    const M4 proj = perspective(2 * std::atan(half / std::min(1.0, aspect)), aspect), one{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float dist = 10, fill = b.look.ring_out > 0 ? std::max(.42f, .94f / b.look.ring_out) : .74f;   // share of the field, with a ring smaller
    b.center = {0, 0, -dist};
    b.radius = dist * std::sin(std::atan(half * fill));
    b.maps = bodies_.surfaces.get(v.planet, b.look, fill * float(std::min(dst.w, dst.h)), frame_);
    b.axis = 2;
    b.made = true;
    b.time = float(double(now % 36000000u) / 1000.0);
    b.light = {-.62f, .42f, .66f};
    b.light_strength = .75f;
    if (b.look.air_depth > 0) b.glow_radius = b.radius * (1 + 2.2f * b.look.air_depth);
    const float turn = float(now % 90000u) / 90000.f * 6.2831853f, c = std::cos(turn), s = std::sin(turn);   // one turn in 90 s
    std::array<float, 3> y{-.26f, .94f, .22f};   // axis in the camera frame, leaning towards the viewer
    const float len = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
    for (float& k : y) k /= len;
    const float flat = std::sqrt(y[1] * y[1] + y[0] * y[0]);
    const std::array<float, 3> x{y[1] / flat, -y[0] / flat, 0}, z{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    for (size_t k = 0; k < 3; ++k) { b.eye_to_local[k * 3] = c * x[k] - s * z[k]; b.eye_to_local[k * 3 + 1] = y[k]; b.eye_to_local[k * 3 + 2] = s * x[k] + c * z[k]; }
    b.pole = y;
    target_.resize(dst.w, dst.h);
    target_.begin();
    gl::Disable(GL_DEPTH_TEST);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    std::minstd_rand rng(uint32_t(v.planet.size() * 977 + size_t(static_cast<unsigned char>(v.planet.back()))));
    const auto r = [&] { return float(rng() % 10000u) / 5000.f - 1; };
    r();
    std::vector<float> stars;
    for (int i = 0; i < 70; ++i) { const float px = r() / proj[0], py = r() / proj[5], l = .10f + .22f * (r() + 1) * (r() + 1) / 2; stars.insert(stars.end(), {px, py, -1, l, l, l * 1.08f}); }
    draw_points(stars, proj, std::max(1.f, float(dst.h) / float(v.h) * .5f));
    gl::Enable(GL_DEPTH_TEST);
    gl::DepthFunc(GL_LEQUAL);
    const float fcoef = float(2.0 / std::log2(kFar + 1.0));
    bodies_.draw(b, one, proj, fcoef, {});
    gl::DepthMask(GL_FALSE);
    bodies_.draw_ring(b, one, proj, fcoef, {});
    gl::DepthMask(GL_TRUE);
    gl::Disable(GL_BLEND);
    gl::Disable(GL_DEPTH_TEST);
    target_.present({dst.x, win_h - dst.y - dst.h, dst.w, dst.h}, ramp);
}

void SpaceRenderer::use_broken(const Broken& b) {
    auto U = [&](const char* n) { return gl::location(prog_, n); };
    gl::Uniform1f(U("u_grain"), b.grain);
    if (b.grain <= 0) return;
    gl::Uniform1f(U("u_heat"), b.heat);
    gl::Uniform1f(U("u_burn"), b.burn);
    gl::Uniform1i(U("u_ncore"), b.wreck ? GLint(b.wreck->chunks.size()) : 0);
    gl::Uniform1i(U("u_core"), b.chunk);
    if (!b.wreck) return;
    for (size_t i = 0; i < b.wreck->chunks.size(); ++i) {
        const auto& c = b.wreck->chunks[i].core;
        gl::Uniform3f(U(("u_cores[" + std::to_string(i) + "]").c_str()), c[0], c[1], c[2]);
    }
}

void SpaceRenderer::use_marks(const std::vector<Mark>* marks, uint32_t now) {
    auto U = [&](const std::string& n) { return gl::location(prog_, n.c_str()); };
    gl::Uniform1i(U("u_nmark"), marks ? GLint(marks->size()) : 0);
    if (!marks) return;
    for (size_t i = 0; i < marks->size(); ++i) {
        const Mark& m = (*marks)[i];
        const std::string k = "[" + std::to_string(i) + "]";
        gl::Uniform4f(U("u_mark" + k), m.at[0], m.at[1], m.at[2], m.radius);
        gl::Uniform3f(U("u_mark_into" + k), m.into[0], m.into[1], m.into[2]);
        gl::Uniform1f(U("u_mark_heat" + k), std::exp(-float(now - m.born) / 2500.f));
    }
}

// in the game debris drifts at 2.5 to 4 units/s almost on the spot; in the picture it flies kHaste faster away from the ship
std::array<double, 3> SpaceRenderer::debris_shift(const void* key, uint32_t now) const {
    constexpr double kHaste = 12;
    const auto f = debris_from_.find(key);
    const auto p = debris_at_.find(key);
    std::array<double, 3> r{};
    if (f == debris_from_.end() || p == debris_at_.end()) return r;
    const double age = double(now - f->second.born) / 1000.0;
    for (size_t k = 0; k < 3; ++k) r[k] = (p->second[k] - f->second.from[k] - f->second.base[k] * age) * (kHaste - 1);
    return r;
}

void SpaceRenderer::clear_damage() {
    auto release = [](GpuMesh& g) { if (g.vao) { gl::DeleteBuffers(1, &g.vbo); gl::DeleteVertexArrays(1, &g.vao); } };
    for (auto& [i, st] : ship_states_) release(st.cut);
    for (auto& w : wrecks_) release(w.mesh);
    ship_states_.clear();
    wrecks_.clear();
    debris_at_.clear();
    debris_life_.clear();
    debris_from_.clear();
}

void SpaceRenderer::update_damage(const engine::Engine& game, const engine::Engine::RemasterView& v) {
    if (v.now_ms - damage_ms_ > 1000u) clear_damage();   // picture was away or another mission: catch up nothing
    const uint32_t passed = v.now_ms - damage_ms_;
    damage_ms_ = v.now_ms;
    std::vector<const engine::Engine::Debris*> fresh;    // debris started since the last frame
    const auto before = std::move(debris_at_);
    debris_at_.clear();
    debris_life_.clear();
    for (const auto& d : game.debug_debris()) {
        const void* key = d.piece.mesh.points.data();    // stays the same when the mesh is moved
        if (!before.count(key)) fresh.push_back(&d);
        debris_at_[key] = d.piece.pos;
        debris_life_[key] = d.piece.life_ms;
        if (before.count(key)) continue;
        Launch l{d.piece.pos, {}, v.now_ms};
        for (const auto& s : game.ships()) {   // ship it stems from
            double r = 0;
            for (size_t k = 0; k < 3; ++k) r += (d.piece.pos[k] - s.flight.pos[k]) * (d.piece.pos[k] - s.flight.pos[k]);
            if (s.system != d.system || r > 4 * s.radius * s.radius || !s.object_dir.empty()) continue;
            for (size_t row = 0; row < 3; ++row) for (size_t c = 0; c < 3; ++c) l.base[row] += s.flight.rot[row * 3 + c] * s.flight.vel[c];
            break;
        }
        debris_from_[key] = l;
    }
    std::erase_if(debris_from_, [&](const auto& x) { return !debris_at_.count(x.first); });
    std::set<uint64_t> shots;
    for (const auto& s : v.shots) if (s.burns && s.hit_ship >= 0) shots.insert(s.id);
    std::erase_if(burned_, [&](uint64_t id) { return !shots.count(id); });
    std::erase_if(hull_hits_, [&](const auto& h) { return !shots.count(h.first); });
    for (size_t i = 0; i < game.ships().size(); ++i) {
        const auto& s = game.ships()[i];
        if (!s.object_dir.empty() || s.model.points.empty()) continue;
        std::string id = s.def.id;
        for (char& c : id) c = char(std::tolower(static_cast<unsigned char>(c)));
        const auto file = ship_files_.find(id);
        const Foreign* f = file == ship_files_.end() ? nullptr : foreign(file->second);
        auto [it, first] = ship_states_.try_emplace(i);
        ShipState& st = it->second;
        if (!first && st.id != id) { if (st.cut.vao) { gl::DeleteBuffers(1, &st.cut.vbo); gl::DeleteVertexArrays(1, &st.cut.vao); } st = {}; first = true; }
        if (first) { st.id = id; st.since = v.now_ms - 60000u; if (f) { st.file = file->second; st.at = fit(s.model, *f); } }
        const size_t lost = size_t(std::count(s.model.part_detached.begin(), s.model.part_detached.end(), uint8_t(1)));
        if (f && lost != st.lost) {
            const formats::Lwo whole = game.undamaged_model(s);
            if (first && !whole.points.empty()) st.at = fit(whole, *f);
            // compute every position only once, vertices of the triangles share it
            const size_t n = f->verts.size() / size_t(kStride);
            std::map<Point, size_t> index;
            std::vector<Point> points;
            std::vector<size_t> at(n);
            for (size_t k = 0; k < n; ++k) {
                const float* p = &f->verts[k * size_t(kStride)];
                const auto [e, added] = index.try_emplace(Point{p[0], p[1], p[2]}, points.size());
                if (added) points.push_back({st.at[0] * p[0] + st.at[12], st.at[5] * p[1] + st.at[13], st.at[10] * p[2] + st.at[14]});
                at[k] = e->second;
            }
            const std::vector<float> rest = remaining(points, whole, s.model);
            std::vector<float> cut = f->verts, gone = f->verts, now(n);
            for (size_t k = 0; k < n; ++k) {
                now[k] = rest[at[k]];
                cut[k * size_t(kStride) + 11] = now[k];
                gone[k * size_t(kStride) + 11] = std::min(st.rest.empty() ? 1.f : st.rest[k], -now[k]);
            }
            st.rest = std::move(now);
            st.lost = lost;
            upload(st.cut, cut);
            st.cut.emitters = f->mesh.emitters;
            st.cut.batches = f->mesh.batches; st.cut.lo = f->mesh.lo; st.cut.hi = f->mesh.hi;
            if (!first) {
                st.since = v.now_ms;
                std::vector<const engine::Engine::Debris*> mine;
                for (const auto* d : fresh) {
                    double r = 0;
                    for (size_t k = 0; k < 3; ++k) r += (d->piece.pos[k] - s.flight.pos[k]) * (d->piece.pos[k] - s.flight.pos[k]);
                    if (d->system == s.system && d->tex_id == "ships/" + id && r < 4 * s.radius * s.radius && mine.size() < size_t(kMaxChunks)) mine.push_back(d);
                }
                add_wreck(s, st, std::move(gone), f->mesh.batches, mine, false, v.now_ms);
            }
        }
        for (const auto& shot : v.shots) {
            if (!shot.burns || shot.hit_ship != int(i) || !burned_.insert(shot.id).second) continue;
            const float k = f ? st.at[0] : 1.f;
            Mark m{shot.hit, shot.into, std::min(9.f, float(s.radius) * 0.11f) / k, uint32_t(std::max(shot.hit_ms, 0.0))};
            if (f) {   // the hit lies on the original model: put onto the hull of the foreign one
                for (size_t c = 0; c < 3; ++c) m.at[c] = (shot.hit[c] - st.at[12 + c]) / k;
                std::vector<float> cut;
                if (!st.rest.empty()) { cut = f->verts; for (size_t n = 0; n < st.rest.size(); ++n) cut[n * size_t(kStride) + 11] = st.rest[n]; }
                m.at = nearest(m.at, st.rest.empty() ? f->verts : cut, size_t(kStride), 11);
                hull_hits_[shot.id] = {m.at[0] * k + st.at[12], m.at[1] * k + st.at[13], m.at[2] * k + st.at[14]};
            }
            if (st.marks.size() >= kMaxMarks) st.marks.erase(st.marks.begin());
            st.marks.push_back(m);
        }
        if (st.dying && s.combat.torn_down) {
            std::vector<float> verts;
            std::vector<Batch> batches;
            if (f) {
                verts = f->verts;
                for (size_t k = 0; k < verts.size() / size_t(kStride); ++k) verts[k * size_t(kStride) + 11] = st.rest.empty() ? 1.f : st.rest[k];
                batches = f->mesh.batches;
            } else {
                render::SceneModel m;
                m.mesh = &s.model;
                m.tex = game.ship_textures(s);
                if (rounded_on_) { const Rounded& r = rounded(m.mesh); build(m, r.mesh, r.uv_mesh, true, verts, batches, r.rock); }
                else build(m, s.model, s.model, true, verts, batches);
                for (size_t k = 11; k < verts.size(); k += size_t(kStride)) verts[k] = 1.f;
            }
            add_wreck(s, st, std::move(verts), std::move(batches), {}, true, v.now_ms);
        }
        st.dying = s.combat.dying;
        st.seed = uint32_t(i);
        const auto health = [&](const char* name) { const auto r = s.res.find(name); return r == s.res.end() ? 1.f : r->second.destroyed ? 0.f : float(r->second.health); };
        st.power = {float(game::speed(s.flight) / std::max(s.def.max_velocity, 1e-3)), v.at_warp.count(int(i)) > 0, s.combat.disabled, s.combat.dying, health("impulse"), health("warp")};
        st.levels = ease(st.levels, st.power, first ? 100.f : float(passed) / 1000.f);
    }
    for (auto it = wrecks_.begin(); it != wrecks_.end();) {
        bool over = true;
        for (size_t k = 0; k < it->chunks.size(); ++k)
            over = over && (it->pieces.empty() ? float(v.now_ms - it->born) > it->chunks[k].seconds * 1000.f : !debris_at_.count(it->pieces[k]));
        if (!over) { ++it; continue; }
        gl::DeleteBuffers(1, &it->mesh.vbo); gl::DeleteVertexArrays(1, &it->mesh.vao);
        it = wrecks_.erase(it);
    }
}

void SpaceRenderer::add_wreck(const engine::ShipInst& s, const ShipState& st, std::vector<float> verts, std::vector<Batch> batches,
                              const std::vector<const engine::Engine::Debris*>& pieces, bool whole_ship, uint32_t now) {
    std::vector<Point> left;   // vertices belonging to this wreck
    for (size_t k = 0; k + size_t(kStride) <= verts.size(); k += size_t(kStride)) if (verts[k + 11] > 0) left.push_back({verts[k], verts[k + 1], verts[k + 2]});
    if (left.empty()) return;
    Wreck w;
    w.system = s.system;
    w.foreign = !st.file.empty();
    w.born = now;
    w.scene.light_dir = st.light;
    w.marks = st.marks;
    const float k = w.foreign ? st.at[0] : 1.f;
    const Point shift = w.foreign ? Point{st.at[12], st.at[13], st.at[14]} : Point{0, 0, 0};
    const auto& r = s.flight.rot;
    for (size_t row = 0; row < 3; ++row) {
        w.pos[row] = s.flight.pos[row];
        for (size_t c = 0; c < 3; ++c) { w.turn[c * 3 + row] = float(r[row * 3 + c]) * k; w.pos[row] += r[row * 3 + c] * double(shift[c]); }
    }
    Point velocity{};
    for (size_t row = 0; row < 3; ++row) for (size_t c = 0; c < 3; ++c) velocity[row] += float(r[row * 3 + c] * s.flight.vel[c]);
    w.chunks = break_up(left, w.turn, float(s.radius), velocity, now, pieces.empty() ? (whole_ship ? kMaxChunks : 3) : int(pieces.size()));
    if (!pieces.empty()) {
        for (size_t i = 0; i < w.chunks.size(); ++i) {   // core where the debris body starts
            const auto& p = pieces[i]->piece.pos;
            for (size_t c = 0; c < 3; ++c) {
                double x = 0;
                for (size_t row = 0; row < 3; ++row) x += r[row * 3 + c] * (p[row] - w.pos[row]);
                w.chunks[i].core[c] = float(x / double(k));
            }
            w.chunks[i].spin *= 1.6f;
            w.pieces.push_back(pieces[i]->piece.mesh.points.data());
            w.from.push_back(p);
        }
    }
    w.mesh.batches = std::move(batches);
    w.mesh.lo = w.mesh.hi = {verts[0], verts[1], verts[2]};
    for (size_t i = 0; i + size_t(kStride) <= verts.size(); i += size_t(kStride))
        for (size_t c = 0; c < 3; ++c) { w.mesh.lo[c] = std::min(w.mesh.lo[c], verts[i + c]); w.mesh.hi[c] = std::max(w.mesh.hi[c], verts[i + c]); }
    upload(w.mesh, verts);
    wrecks_.push_back(std::move(w));
}

// part i: rotated around its core, the core on its path; mesh → world relative to the camera
std::array<float, 16> SpaceRenderer::chunk_matrix(const Wreck& w, size_t i, const render::Vec3& cam, uint32_t now) const {
    const Chunk& c = w.chunks[i];
    const float age = float(now - w.born) / 1000.f, a = c.spin * age, cs = std::cos(a), sn = std::sin(a), t = 1 - cs;
    const auto& u = c.axis;
    const M4 spin{t * u[0] * u[0] + cs, t * u[0] * u[1] + sn * u[2], t * u[0] * u[2] - sn * u[1], 0, t * u[0] * u[1] - sn * u[2], t * u[1] * u[1] + cs, t * u[1] * u[2] + sn * u[0], 0,
                  t * u[0] * u[2] + sn * u[1], t * u[1] * u[2] - sn * u[0], t * u[2] * u[2] + cs, 0, 0, 0, 0, 1};
    M4 m = mul(spin, M4{w.turn[0], w.turn[1], w.turn[2], 0, w.turn[3], w.turn[4], w.turn[5], 0, w.turn[6], w.turn[7], w.turn[8], 0, 0, 0, 0, 1});
    std::array<double, 3> at = w.pos;
    const auto piece = w.pieces.empty() ? debris_at_.end() : debris_at_.find(w.pieces[i]);
    const auto extra = w.pieces.empty() ? std::array<double, 3>{} : debris_shift(w.pieces[i], now);
    for (size_t r = 0; r < 3; ++r) {
        for (size_t k = 0; k < 3; ++k) at[r] += double(w.turn[k * 3 + r]) * double(c.core[k]);
        at[r] += piece != debris_at_.end() ? piece->second[r] - w.from[i][r] + extra[r] : double(c.drift[r] * age);
        m[12 + r] = float(at[r] - cam[r]) - (m[r] * c.core[0] + m[4 + r] * c.core[1] + m[8 + r] * c.core[2]);
    }
    return m;
}

void SpaceRenderer::begin_shadows() {
    constexpr int size = kShadowTile * kShadowTiles;
    if (!shadow_fbo_) {
        gl::GenTextures(1, &shadow_tex_);
        gl::BindTexture(GL_TEXTURE_2D, shadow_tex_);
        gl::TexImage2D(GL_TEXTURE_2D, 0, 0x822E /* GL_R32F */, size, size, 0, GL_RED, GL_FLOAT, nullptr);
        for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_NEAREST);
        for (GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(GL_TEXTURE_2D, w, GL_CLAMP_TO_EDGE);
        gl::GenRenderbuffers(1, &shadow_depth_);
        gl::BindRenderbuffer(GL_RENDERBUFFER, shadow_depth_);
        gl::RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size, size);
        gl::GenFramebuffers(1, &shadow_fbo_);
        gl::BindFramebuffer(GL_FRAMEBUFFER, shadow_fbo_);
        gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, shadow_tex_, 0);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, shadow_depth_);
    }
    gl::BindFramebuffer(GL_FRAMEBUFFER, shadow_fbo_);
    gl::Viewport(0, 0, size, size);
    gl::DepthMask(GL_TRUE);
    gl::ClearColor(1, 1, 1, 1);
    gl::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl::Enable(GL_DEPTH_TEST);
    gl::DepthFunc(GL_LEQUAL);
    gl::Disable(GL_BLEND);
    gl::UseProgram(shadow_prog_);
}

SpaceRenderer::Shadow SpaceRenderer::cast_shadow(const GpuMesh& mesh, const M4& model, std::array<float, 3> sun, int tile, bool broken) {
    if (sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2] <= 0.25f) sun = {-.45f, .75f, -.45f};   // as film_light
    const float l = std::sqrt(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
    for (float& x : sun) x /= l;
    const std::array<float, 3> up = std::fabs(sun[1]) > .9f ? std::array<float, 3>{1, 0, 0} : std::array<float, 3>{0, 1, 0};
    auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return std::array<float, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    std::array<float, 3> x = cross(up, sun);
    const float xl = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (float& v : x) v /= xl;
    const std::array<float, 3> y = cross(sun, x);
    // bounding sphere at the position relative to the camera
    std::array<float, 3> c{};
    float r = 0;
    for (size_t i = 0; i < 3; ++i) c[i] = (mesh.lo[i] + mesh.hi[i]) / 2;
    const std::array<float, 3> at{model[0] * c[0] + model[4] * c[1] + model[8] * c[2] + model[12], model[1] * c[0] + model[5] * c[1] + model[9] * c[2] + model[13],
                                  model[2] * c[0] + model[6] * c[1] + model[10] * c[2] + model[14]};
    for (size_t i = 0; i < 3; ++i) r += (mesh.hi[i] - mesh.lo[i]) * (mesh.hi[i] - mesh.lo[i]) / 4;
    r = std::max(std::sqrt(r) * std::sqrt(model[0] * model[0] + model[1] * model[1] + model[2] * model[2]), 1e-4f) * 1.02f;
    auto dot = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const M4 light{x[0] / r, y[0] / r, -sun[0] / r, 0, x[1] / r, y[1] / r, -sun[1] / r, 0, x[2] / r, y[2] / r, -sun[2] / r, 0, -dot(x, at) / r, -dot(y, at) / r, dot(sun, at) / r, 1};
    gl::Viewport(tile % kShadowTiles * kShadowTile, tile / kShadowTiles * kShadowTile, kShadowTile, kShadowTile);
    gl::Uniform1i(gl::location(shadow_prog_, "u_broken"), broken ? 1 : 0);
    gl::UniformMatrix4fv(gl::location(shadow_prog_, "u_mat"), 1, GL_FALSE, mul(light, model).data());
    gl::BindVertexArray(mesh.vao);
    for (const auto& b : mesh.batches) if (!b.transparent) gl::DrawArrays(GL_TRIANGLES, b.first, b.count);
    const float k = 1.f / float(kShadowTiles), u = (float(tile % kShadowTiles) + .5f) * k, v = (float(tile / kShadowTiles) + .5f) * k;
    return {true, mul(M4{k / 2, 0, 0, 0, 0, k / 2, 0, 0, 0, 0, .5f, 0, u, v, .5f, 1}, light)};
}

void SpaceRenderer::use_lights(const std::vector<Emitter>& emitters, const M4& model, const Levels& levels, const std::vector<float>& rest) {
    auto U = [&](const std::string& n) { return gl::location(prog_, n.c_str()); };
    const float unit = std::sqrt(model[0] * model[0] + model[1] * model[1] + model[2] * model[2]), k2 = unit * unit;
    gl::Uniform3f(U("u_level"), levels.impulse, levels.warp, levels.windows);
    gl::Uniform1f(U("u_unit"), unit);
    int n = 0;
    for (const Emitter& e : emitters) {
        const float level = (e.drive == Drive::Warp ? levels.warp : levels.impulse) * k2;
        if (level <= 0 || (e.vertex < rest.size() && rest[e.vertex] < 0)) continue;
        const std::string i = "[" + std::to_string(n++) + "]";
        const auto& p = e.pos;
        const auto& d = e.normal;
        gl::Uniform4f(U("u_emit_at" + i), model[0] * p[0] + model[4] * p[1] + model[8] * p[2] + model[12], model[1] * p[0] + model[5] * p[1] + model[9] * p[2] + model[13],
                      model[2] * p[0] + model[6] * p[1] + model[10] * p[2] + model[14], e.area * k2);
        gl::Uniform3f(U("u_emit_dir" + i), (model[0] * d[0] + model[4] * d[1] + model[8] * d[2]) / unit, (model[1] * d[0] + model[5] * d[1] + model[9] * d[2]) / unit,
                      (model[2] * d[0] + model[6] * d[1] + model[10] * d[2]) / unit);
        gl::Uniform3f(U("u_emit_flux" + i), e.flux[0] * level, e.flux[1] * level, e.flux[2] * level);
    }
    gl::Uniform1i(U("u_nemit"), n);
}

void SpaceRenderer::use_shadow(const Shadow& s) {
    gl::Uniform1i(gl::location(prog_, "u_shadowed"), s.on ? 1 : 0);
    if (s.on) gl::UniformMatrix4fv(gl::location(prog_, "u_shadow_mat"), 1, GL_FALSE, s.mat.data());
}

void SpaceRenderer::draw_batch(const Batch& b, bool foreign) {
    auto U = [&](const char* n) { return gl::location(prog_, n); };
    gl::Uniform1i(U("u_has_tex"), b.tex ? 1 : 0);
    gl::Uniform1i(U("u_foreign"), !foreign || !b.tex ? 0 : b.spec ? 2 : 1);
    gl::ActiveTexture(GL_TEXTURE0 + 1);
    gl::BindTexture(GL_TEXTURE_2D, b.spec);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, b.tex);
    gl::Uniform3f(U("u_color"), b.color[0], b.color[1], b.color[2]);
    gl::Uniform1f(U("u_lumi"), b.lumi);
    gl::Uniform1f(U("u_rock"), b.rock);
    gl::DrawArrays(GL_TRIANGLES, b.first, b.count);
}

void SpaceRenderer::upload(GpuMesh& g, const std::vector<float>& verts) {
    if (!g.vao) {
        gl::GenVertexArrays(1, &g.vao); gl::GenBuffers(1, &g.vbo);
        gl::BindVertexArray(g.vao); gl::BindBuffer(GL_ARRAY_BUFFER, g.vbo);
        for (GLuint i = 0; i < 5; ++i) gl::EnableVertexAttribArray(i);
        const GLsizei st = kStride * sizeof(float);
        gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(0));
        gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(3 * sizeof(float)));
        gl::VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(6 * sizeof(float)));
        gl::VertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(8 * sizeof(float)));
        gl::VertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(11 * sizeof(float)));
    }
    gl::BindVertexArray(g.vao);
    gl::BindBuffer(GL_ARRAY_BUFFER, g.vbo);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts.size() * sizeof(float)), verts.data(), GL_STATIC_DRAW);
}

void SpaceRenderer::ensure_cube(int size) {
    if (size == cube_size_) return;
    if (!cube_tex_) { gl::GenTextures(1, &cube_tex_); gl::GenFramebuffers(1, &cube_fbo_); gl::GenRenderbuffers(1, &cube_depth_); }
    gl::BindTexture(GL_TEXTURE_CUBE_MAP, cube_tex_);
    for (int i = 0; i < 6; ++i)
        gl::TexImage2D(GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i), 0, GL_RGBA16F, size, size, 0, GL_RGBA, GL_FLOAT, nullptr);
    gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl::TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    gl::BindRenderbuffer(GL_RENDERBUFFER, cube_depth_);
    gl::RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size, size);
    cube_size_ = size;
}

// jump into warp: a ship draws streaks of light from the moment the original shows afterimages, until these have caught up with the hidden ship
void SpaceRenderer::update_trails(const engine::Engine& game, const std::set<size_t>& jumping, uint32_t now) {
    for (auto& [i, st] : ship_states_) {
        const auto& s = game.ships()[i];
        const bool jumps = jumping.count(i) > 0;
        if (!jumps && (!st.streaks || !st.trail.rests_at(s.flight.pos, s.system))) { st.trail = {}; st.streaks = false; continue; }
        if (!st.streaks) st.lamps.clear();
        st.streaks = true;
        st.trail.add(now, s.flight.pos, s.system);
        if (st.skin.empty()) st.skin = hull_points(s.model, 110);
    }
}

void SpaceRenderer::collect_streaks(const engine::Engine& game, const render::SceneLight::Fog& fog, const std::string& system, uint32_t now, float pixel,
                                    const std::function<std::array<float, 3>(const render::Vec3&)>& to_cam) {
    streaks_.clear();
    for (const auto& [i, st] : ship_states_) {
        const auto& s = game.ships()[i];
        const game::Vec3 end = st.trail.tail(now);
        const game::Vec3 back{end[0] - s.flight.pos[0], end[1] - s.flight.pos[1], end[2] - s.flight.pos[2]};
        const double length = std::hypot(back[0], back[1], back[2]), r = std::max(double(s.radius), 1.0);
        if (!st.streaks || s.system != system || length <= 0) continue;
        const float strength = float(std::clamp(length / (3 * r), 0.0, 1.0));
        auto streak = [&](const std::array<float, 3>& at, const std::array<float, 3>& head, const std::array<float, 3>& tail, double part, float half) {
            game::Vec3 from{};
            for (size_t row = 0; row < 3; ++row) { from[row] = s.flight.pos[row]; for (size_t c = 0; c < 3; ++c) from[row] += s.flight.rot[row * 3 + c] * double(at[c]); }
            constexpr int kParts = 8;
            std::array<float, 3> p{}, pc{};
            for (int k = 0; k <= kParts; ++k) {
                const float t = float(k) / kParts, u = t * t, left = 1 - u;   // finer at the ship
                const auto q = to_cam({from[0] + back[0] * part * double(u), from[1] + back[1] * part * double(u), from[2] + back[2] * part * double(u)});
                float light = strength * left * left;
                light *= std::clamp(-q[2] / float(2 * r), 0.f, 1.f);   // not into the face of the camera
                if (fog.enabled) light *= 1 - fog.max_alpha * std::clamp(-q[2] / fog.far_clip, 0.f, 1.f);
                std::array<float, 3> c{};
                const float hue = std::min(1.f, u * 3);
                for (size_t n = 0; n < 3; ++n) c[n] = (head[n] + (tail[n] - head[n]) * hue) * light;
                if (k) streaks_.line(p, pc, q, c, half, pixel);
                p = q; pc = c;
            }
        };
        const std::array<float, 3> deep{0.012f, 0.05f, 0.34f};
        for (size_t k = 0; k < st.skin.size(); ++k) {
            const double part = 0.35 + 0.65 * double((k * 37) % 101) / 100.0;   // of different length
            const bool bright = k % 9 == 0;
            streak(st.skin[k], bright ? std::array<float, 3>{0.35f, 0.42f, 0.55f} : std::array<float, 3>{0.05f, 0.09f, 0.26f}, deep, part, float(r) * (bright ? 0.008f : 0.022f));
        }
        const float share = std::min(1.f, 4.f / float(std::max<size_t>(1, st.lamps.size())));   // many lights lie on top of each other
        for (const Emitter& e : st.lamps) streak(e.pos, {0.42f * share, 0.55f * share, 0.8f * share}, {0.02f * share, 0.15f * share, 0.7f * share}, 1, float(r) * 0.026f);
    }
}

// dust: 48 particles of the original lie in the view cone and are rolled anew after every leaving. Here the same density as a fixed
// field repeated in all directions in dust space (world · 9, in warp · 0.04), so that it also fills the edge in widescreen.
void SpaceRenderer::draw_dust(const engine::Engine::ExternalScene& ext, const render::Camera& cam, const std::array<float, 16>& proj, float px,
                              const std::function<std::array<float, 3>(std::array<float, 3>)>& bend) {
    if (ext.dust.ship < 0) return;
    constexpr double kReach = 16384, kBox = 2 * kReach;   // view range of the points (0x46800000)
    constexpr int kCount = 1150;                           // 48 per view cone (0.577 · 0.433 · 4/3 · z³) on the whole cube
    if (dust_.empty()) {
        std::mt19937 rng(48);
        std::uniform_real_distribution<double> u(0, kBox);
        for (int i = 0; i < kCount; ++i) dust_.push_back({u(rng), u(rng), u(rng)});
    }
    const bool warp = ext.dust.warp;
    const double scale = warp ? double(game::kDustScaleWarp) : double(game::kDustScale);
    const std::array<float, 3> col{0.65f, 0.65f, 1.0f};   // RGB555 (20, 20, 31)
    std::vector<float> pts;
    dust_streaks_.clear();
    auto to_eye = [&](const std::array<double, 3>& d) {
        return std::array<float, 3>{float(cam.rot[0] * d[0] + cam.rot[3] * d[1] + cam.rot[6] * d[2]), float(cam.rot[1] * d[0] + cam.rot[4] * d[1] + cam.rot[7] * d[2]),
                                    -float(cam.rot[2] * d[0] + cam.rot[5] * d[1] + cam.rot[8] * d[2])};
    };
    for (const auto& p : dust_) {
        std::array<double, 3> d{};
        for (size_t k = 0; k < 3; ++k) {
            const double w = p[k] - cam.pos[k] * scale;
            d[k] = w - std::floor(w / kBox) * kBox - kReach;
        }
        const auto e = to_eye(d);
        const float z = -e[2];
        if (z < 2 || z > float(kReach)) continue;
        const float fade = std::clamp((float(kReach) - z) / 6000.f, 0.f, 1.f);
        if (!warp) {
            const auto b = bend(e);
            pts.insert(pts.end(), {b[0], b[1], b[2], col[0] * fade, col[1] * fade, col[2] * fade});
            continue;
        }
        // warp: streaks along the flight direction, length 6/150 s · speed, black – blue – green – red – black at 0, 1, 3, 5 and 6 sixths (0x532b39)
        std::array<double, 3> q{};
        for (size_t k = 0; k < 3; ++k) q[k] = d[k] + ext.dust.forward[k] * double(ext.dust.speed) * 6.0 / 150.0;
        auto a = e, c = to_eye(q);
        if (c[2] > -2 && a[2] > -2) continue;
        auto clip = [](std::array<float, 3>& n, const std::array<float, 3>& f) {   // pull in front of the near plane
            if (n[2] <= -2) return;
            const float t = (-2 - f[2]) / (n[2] - f[2]);
            for (size_t k = 0; k < 3; ++k) n[k] = f[k] + (n[k] - f[k]) * t;
        };
        clip(a, c); clip(c, a);
        a = bend(a); c = bend(c);
        const float ax = a[0] / -a[2], ay = a[1] / -a[2], cx = c[0] / -c[2], cy = c[1] / -c[2];
        const float l = std::hypot(cx - ax, cy - ay);
        if (l < 1e-6f) continue;
        // soft and pale: the colour shift of the original stays, but as a hue of the light instead of pure red, green and blue
        const float hw = 2.4f / proj[5] / 480.f, nx = -(cy - ay) / l * hw, ny = (cx - ax) / l * hw;
        struct Stop { double at; std::array<float, 3> c; };
        constexpr std::array<Stop, 5> kStreak{{{0, {0, 0, 0}}, {1, {0.035f, 0.07f, 0.26f}}, {3, {0.10f, 0.17f, 0.19f}}, {5, {0.16f, 0.05f, 0.045f}}, {6, {0, 0, 0}}}};
        auto place = [&](double at) {
            std::array<double, 3> w{};
            for (size_t k = 0; k < 3; ++k) w[k] = d[k] + ext.dust.forward[k] * double(ext.dust.speed) * at / 150.0;
            return to_eye(w);
        };
        for (size_t i = 0; i + 1 < kStreak.size(); ++i) {   // the colour sits at its place in space, so near pieces are longer in the picture
            auto p0 = place(kStreak[i].at), p1 = place(kStreak[i + 1].at);
            if (p0[2] > -2 && p1[2] > -2) continue;
            clip(p0, p1); clip(p1, p0);
            p0 = bend(p0); p1 = bend(p1);
            auto edge = [&](const std::array<float, 3>& q3, float side) {   // onto z = −1, there x/y = tangent
                return std::array<float, 3>{q3[0] / -q3[2] + nx * side, q3[1] / -q3[2] + ny * side, -1.f};
            };
            auto tone = [&](const std::array<float, 3>& c3) { return std::array<float, 3>{c3[0] * fade, c3[1] * fade, c3[2] * fade}; };
            dust_streaks_.quad(edge(p0, -1), edge(p0, 1), tone(kStreak[i].c), edge(p1, -1), edge(p1, 1), tone(kStreak[i + 1].c));
        }
    }
    const M4 id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    dust_streaks_.draw(id, proj, 0.1f);
    if (!pts.empty()) draw_points(pts, proj, std::max(1.5f, px * 0.9f));
}

// points in the camera frame: position and colour, size in pixels
void SpaceRenderer::draw_points(const std::vector<float>& pts, const M4& proj, float size) {
    const M4 id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    gl::UseProgram(point_prog_);
    gl::UniformMatrix4fv(gl::location(point_prog_, "u_proj"), 1, GL_FALSE, proj.data());
    gl::UniformMatrix4fv(gl::location(point_prog_, "u_face"), 1, GL_FALSE, id.data());
    gl::Uniform1f(gl::location(point_prog_, "u_size"), size);
    gl::Uniform1f(gl::location(point_prog_, "u_fcoef"), 0.1f);
    gl::Uniform1f(gl::location(point_prog_, "u_alpha"), 1.f);
    gl::Enable(0x8642);   // GL_PROGRAM_POINT_SIZE
    gl::BindVertexArray(pt_vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, pt_vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(pts.size() * sizeof(float)), pts.data(), GL_STREAM_DRAW);
    gl::DrawArrays(GL_POINTS, 0, GLsizei(pts.size() / 6));
}

// galaxies of the star field: flat models at sky distance, unlit
void SpaceRenderer::draw_galaxy(const engine::Engine::ExternalScene::Galaxy& g, GLuint image, const render::Camera& cam, const std::array<float, 16>& view,
                                const std::array<float, 16>& proj, const std::function<std::array<float, 3>(std::array<float, 3>)>& bend) {
    render::SceneModel m;
    m.mesh = g.mesh; m.pos = g.pos; m.rot = g.rot;
    const formats::Indexed* tex = g.tex;
    m.tex = [tex](const std::string&) { return tex; };
    std::vector<float> verts;
    std::vector<Batch> batches;
    build(m, *g.mesh, *g.mesh, false, verts, batches);
    const M4 mv = mul(view, model_matrix(m, cam.pos));   // vertices into the camera frame and shift there (wide angle)
    const float scale = deep_sky_scale(deep_sky_kind(g.folder));
    // finely subdivided: the large pictures bend with the wide angle, and at the picture edge only what lies behind the camera is missing
    constexpr int kParts = 12;
    constexpr size_t kS = size_t(kStride);
    std::vector<float> fine;
    for (size_t t = 0; t + 3 * kS <= verts.size(); t += 3 * kS) {
        auto corner = [&](int a, int b) {
            const float u = float(a) / kParts, w = float(b) / kParts;
            std::array<float, kS> c{};
            for (size_t k = 0; k < kS; ++k) c[k] = verts[t + k] * (1 - u - w) + verts[t + kS + k] * u + verts[t + 2 * kS + k] * w;
            std::array<float, 3> e{};
            for (size_t r = 0; r < 3; ++r) e[r] = (mv[r] * c[0] + mv[4 + r] * c[1] + mv[8 + r] * c[2]) * scale + mv[12 + r];
            const bool front = e[2] <= -0.5f;
            if (front) e = bend(e);
            for (size_t r = 0; r < 3; ++r) c[r] = e[r];
            return std::pair{c, front};
        };
        auto add = [&](const auto& a, const auto& b, const auto& c) {
            if (a.second && b.second && c.second) for (const auto* p : {&a, &b, &c}) fine.insert(fine.end(), p->first.begin(), p->first.end());
        };
        for (int a = 0; a < kParts; ++a) for (int b = 0; a + b < kParts; ++b) {
            add(corner(a, b), corner(a + 1, b), corner(a, b + 1));
            if (a + b + 1 < kParts) add(corner(a + 1, b), corner(a + 1, b + 1), corner(a, b + 1));
        }
    }
    if (fine.empty()) return;
    GpuMesh mesh;
    upload(mesh, fine);
    gl::UseProgram(prog_);
    auto U = [&](const char* n) { return gl::location(prog_, n); };
    const M4 id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    gl::UniformMatrix4fv(U("u_model"), 1, GL_FALSE, id.data());
    gl::UniformMatrix4fv(U("u_view"), 1, GL_FALSE, id.data());
    gl::UniformMatrix4fv(U("u_proj"), 1, GL_FALSE, proj.data());
    gl::Uniform1i(U("u_unlit"), 2); gl::Uniform1i(U("u_vcol"), 0); gl::Uniform1i(U("u_fog"), 0);
    gl::Uniform1f(U("u_alpha"), 1.f); gl::Uniform1f(U("u_rock"), 0.f); gl::Uniform1f(U("u_grain"), 0.f);
    gl::Uniform1i(U("u_tex"), 0);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::Uniform1i(U("u_has_tex"), 1);
    gl::BindTexture(GL_TEXTURE_2D, image);
    gl::DrawArrays(GL_TRIANGLES, 0, GLsizei(fine.size() / kS));
    gl::DeleteBuffers(1, &mesh.vbo); gl::DeleteVertexArrays(1, &mesh.vao);
}

void SpaceRenderer::draw(const engine::Engine& game, const Rect& dst, int win_h, int width) {
    const FrameBench::Span span_all("space");
    ++frame_;
    std::optional<FrameBench::Span> stage(std::in_place, "build scene");   // one section open each
    auto v = game.remaster_view();
    engine::Engine::ExternalScene widened;
    if (width) {   // as external_camera (scene.cpp) for 640 points with the field of view of the bridge
        widened = game.external_scene();
        widened.cam.fov_deg = 2 * std::atan(std::tan(widened.cam.fov_deg * kPi / 360.0) * width / 640.0) * 180.0 / kPi;
        widened.cam.width = width; widened.cam.height = 480;
    }
    const auto& ext = width ? widened : game.external_scene();
    if (!ext.active || !ext.focus || dst.w <= 0 || dst.h <= 0) return;
    const auto bg = [&] {   // space colour RGB555 (spacesetcolor), 0 = black
        auto e = [](int x) { return float((x << 3) | (x >> 2)) / 255.f; };
        return std::array<float, 3>{e((v.space_rgb5 >> 10) & 31), e((v.space_rgb5 >> 5) & 31), e(v.space_rgb5 & 31)};
    }();
    // The engine gives camera, field of view (on the longer picture side) and kind of projection; target frame and marks of the engine lie above.
    // zoomed out: stereographic through a cube (render::Camera::stereo).
    const double half_w = ext.cam.fov_deg * kPi / 360.0;
    const double aspect = double(dst.w) / double(dst.h);
    const bool wide = ext.cam.stereo > 0;
    const double vfov = 2 * std::atan(std::tan(half_w) / aspect);
    const double stereo_s = ext.cam.stereo / aspect;
    // tangent per picture height unit (NDC) in the picture centre: scale for pictures of fixed screen size and for points
    const double center_tan = wide ? 2 * stereo_s : std::tan(vfov / 2);
    const float ref_h = float(ext.cam.height);   // picture height of the original
    render::Camera cam = ext.cam;
    cam.stereo = 0;
    const int sub = wide ? 4 : 1;   // particles come projected to integers: finer grid at wide angle
    cam.width = dst.w * sub; cam.height = dst.h * sub;
    cam.fov_deg = wide ? std::min(170.0, 4 * std::atan(ext.cam.stereo) * 180.0 / kPi) : ext.cam.fov_deg;
    engine::Engine::SceneDesc desc = game.describe_scene(cam, *ext.focus, ext.include_own, ext.parent, ext.reticles);
    if (ext.include_own && !v.chase_view)   // chase view: model and shields of the own ship turn ahead
        for (auto& m : desc.models) if (m.pos == ext.focus->flight.pos) m.rot = game::mat_mul(ext.focus->flight.rot, lean_);
    const M4 view = view_matrix(cam.rot);
    const float fcoef = 2.0f / std::log2(kFar + 1.0f);
    auto to_cam = [&](const render::Vec3& w) {   // world → camera frame (x right, y up, −z forward)
        const double d[3] = {w[0] - cam.pos[0], w[1] - cam.pos[1], w[2] - cam.pos[2]};
        return std::array<float, 3>{float(cam.rot[0] * d[0] + cam.rot[3] * d[1] + cam.rot[6] * d[2]),
                                    float(cam.rot[1] * d[0] + cam.rot[4] * d[1] + cam.rot[7] * d[2]),
                                    -float(cam.rot[2] * d[0] + cam.rot[5] * d[1] + cam.rot[8] * d[2])};
    };

    // particles: describe_scene delivers pixels on cam.width × cam.height (focal length as render/scene.cpp) → back into the camera frame
    std::vector<float> particles;
    {
        const double f = (std::max(cam.width, cam.height) / 2.0) / std::tan(cam.fov_deg * kPi / 360.0);
        for (const auto& p : desc.particles)
            particles.insert(particles.end(), {float((p.x - cam.width / 2.0) * p.z / f), float((cam.height / 2.0 - p.y) * p.z / f), float(-p.z),
                                               float(p.color.r) / 255.f, float(p.color.g) / 255.f, float(p.color.b) / 255.f});
    }

    // light of the scene: the last light is the space light (direction), before it point lights (beams, hits)
    const auto& lights = desc.light.set.lights;
    std::array<float, 3> sun_dir{0, 1, 0};
    float sun = 0.75f;
    std::vector<const render::Light*> points;
    for (const auto& l : lights) {
        if (l.point) { if (points.size() < 8) points.push_back(&l); }
        else { sun_dir = l.dir; sun = l.strength; }
    }
    const formats::Palette* pal = desc.light.palette;

    auto U = [&](const char* n) { return gl::location(prog_, n); };
    const auto& fog = desc.light.fog;
    const auto fog_lin = linear({float(fog.color[0]) / 255.f, float(fog.color[1]) / 255.f, float(fog.color[2]) / 255.f});
    auto scene_uniforms = [&] {
    gl::UseProgram(prog_);
    gl::Uniform1f(U("u_time"), float(double(v.now_ms % 3600000u) / 1000.0));
    gl::Uniform1f(U("u_fcoef"), fcoef);
    gl::Uniform1f(U("u_ambient"), desc.light.set.ambient);
    gl::Uniform1i(U("u_tex"), 0);
    gl::Uniform1i(U("u_spec"), 1);
    gl::Uniform1i(U("u_shadow"), 2);
    gl::ActiveTexture(GL_TEXTURE0 + 2);
    gl::BindTexture(GL_TEXTURE_2D, shadow_tex_);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::Uniform1f(U("u_film"), film_);
    gl::Uniform1i(U("u_npoint"), GLint(points.size()));
    gl::Uniform1i(U("u_fog"), fog.enabled ? 1 : 0);
    gl::Uniform3f(U("u_fog_col"), fog_lin[0], fog_lin[1], fog_lin[2]);
    gl::Uniform1f(U("u_fog_max"), fog.max_alpha);
    gl::Uniform1f(U("u_fog_far"), fog.far_clip);
    for (size_t i = 0; i < points.size(); ++i) {
        const auto& l = *points[i];
        const std::string k = "[" + std::to_string(i) + "]";
        gl::Uniform3f(U(("u_ppos" + k).c_str()), float(l.pos[0] - cam.pos[0]), float(l.pos[1] - cam.pos[1]), float(l.pos[2] - cam.pos[2]));
        const auto c = pal ? linear(rgb((*pal)[l.color])) : std::array<float, 3>{1, 1, 1};
        gl::Uniform3f(U(("u_pcol" + k).c_str()), c[0], c[1], c[2]);
        gl::Uniform1f(U(("u_prange" + k).c_str()), float(std::max(1, l.range)));
        gl::Uniform1f(U(("u_pstr" + k).c_str()), l.strength);
    }
    };

    update_damage(game, v);
    for (auto& shot : v.shots)   // the beam ends on the hull that is seen, not on that of the original
        if (const auto h = hull_hits_.find(shot.id); h != hull_hits_.end()) {
            const auto w = game.ship_to_world(game.ships()[size_t(shot.hit_ship)], h->second);
            shot.tip = {double(w[0]), double(w[1]), double(w[2])};
        }
    effects_.collect(game, v, ext.focus->system, ext.include_own, lean_, [&](const game::Vec3& p) { return to_cam(p); });

    struct Item { const render::SceneModel* m; const GpuMesh* mesh; std::vector<Batch> batches; bool transparent; std::optional<M4> fit = {}; Shadow shadow = {}; Broken broken = {}; const std::vector<Mark>* marks = nullptr; std::array<double, 3> shift = {}; Levels levels = {1, 1, 1}; const std::vector<float>* rest = nullptr; };
    // ships with a foreign model: mesh of the scene → ship. Size (longest side) and centre of the hull as for the original
    struct Replacement { const Foreign* f; const ShipState* st; };
    std::map<const formats::Lwo*, Replacement> replaced;
    std::map<const formats::Lwo*, ShipState*> state_of;
    std::map<const ShipState*, size_t> number_of;
    for (auto& [i, st] : ship_states_) {
        const auto& s = game.ships()[i];
        state_of[&s.model] = &st;
        for (const auto& l : s.lods) state_of[&l.model] = &st;
        number_of[&st] = i;
        const Foreign* f = st.file.empty() ? nullptr : foreign(st.file);
        if (!f) continue;
        replaced[&s.model] = {f, &st};
        for (const auto& l : s.lods) replaced[&l.model] = {f, &st};
    }
    std::set<size_t> jumping;   // ships with afterimages (0x524180)
    for (const auto& m : desc.models)
        if (const auto it = state_of.find(m.mesh); m.force_transparent && it != state_of.end()) jumping.insert(number_of[it->second]);
    update_trails(game, jumping, v.now_ms);
    std::set<const formats::Lwo*> flown;   // debris that appears as pieces of a foreign model
    for (const auto& w : wrecks_)
        for (const auto& d : game.debug_debris())
            if (std::find(w.pieces.begin(), w.pieces.end(), static_cast<const void*>(d.piece.mesh.points.data())) != w.pieces.end()) flown.insert(&d.piece.mesh);
    std::vector<GpuMesh> dynamic;
    dynamic.reserve(desc.models.size());
    std::vector<Item> items;
    // celestial bodies: sphere per pixel instead of mesh (body_spheres.hpp)
    std::vector<BodySpheres::Body> bodies;
    float vm[9];   // world → camera frame (row by row)
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) vm[r * 3 + k] = view[size_t(k * 4 + r)];
    const render::SceneModel *last_body = nullptr, *twin = nullptr;
    auto as_body = [&](const render::SceneModel& m) {
        float radius = 0;
        int surf = -1;
        if (!m.poly_color.empty() || !m.tex || !bodies_.sphere(m.mesh, radius, surf)) return false;
        const auto& s = m.mesh->surfaces[size_t(surf)];
        BodySpheres::Body b;
        b.tex = texture(m.tex(s.texture_base()));
        if (!b.tex) return false;
        b.center = to_cam(m.pos);
        b.radius = radius * float(m.scale);
        // DELTA.SYS contains every body twice at the same place (in the original both flicker into each other): only the first counts
        if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& x) { return x.center == b.center; })) { twin = &m; last_body = nullptr; return true; }
        const float d2 = b.center[0] * b.center[0] + b.center[1] * b.center[1] + b.center[2] * b.center[2];
        if (d2 <= b.radius * b.radius * 1.0001f) return false;   // camera inside the sphere: mesh as before
        const int ax = s.tflags & 7;
        b.axis = ax == 1 ? 1 : ax == 2 ? 2 : 3;
        // camera frame → model: p = rotᵀ · world, world = vmᵀ · camera (stored column wise)
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) {
                double e = 0;
                for (int j = 0; j < 3; ++j) e += m.rot[size_t(j * 3 + i)] * double(vm[k * 3 + j]);
                b.eye_to_local[size_t(k * 3 + i)] = float(e);
            }
        b.sun = m.unlit;   // suns glow by themselves (scene.cpp)
        std::array<double, 3> l{sun_dir[0], sun_dir[1], sun_dir[2]};
        if (m.light_dir) {
            l = {(*m.light_dir)[0], (*m.light_dir)[1], (*m.light_dir)[2]};
        }
        for (int r = 0; r < 3; ++r) b.light[size_t(r)] = float(vm[r * 3] * l[0] + vm[r * 3 + 1] * l[1] + vm[r * 3 + 2] * l[2]);
        b.light_strength = sun;
        b.ambient = desc.light.set.ambient;
        const auto info = std::find_if(desc.bodies.begin(), desc.bodies.end(), [&](const auto& x) { return &desc.models[x.model] == &m; });
        if (info != desc.bodies.end()) {
            b.time = float(double(v.now_ms % 36000000u) / 1000.0);
            b.made = true;
            if (b.sun) {   // colour of the original picture
                const auto [mean, fresh] = sun_color_.try_emplace(b.tex);
                if (fresh) {
                    const formats::Rgba& img = glow_images_.at(b.tex);
                    std::array<double, 3> sum{};
                    for (size_t i = 0; i + 3 < img.data.size(); i += 4) for (size_t k = 0; k < 3; ++k) sum[k] += std::pow(img.data[i + k] / 255.0, 2.2);
                    for (size_t k = 0; k < 3; ++k) mean->second[k] = float(sum[k] * 4 / double(img.data.size()));
                }
                b.star = mean->second;
            } else {
                // names occur several times in a system: the place in the list belongs to it
                const std::string name = ext.focus->system + "/" + info->name + "#" + std::to_string(info - desc.bodies.begin());
                b.look = planet_look(info->texture - 7, name);
                b.maps = bodies_.surfaces.get(name, b.look, float(b.radius / std::sqrt(d2) / center_tan * double(dst.h)), frame_);
                if (b.look.ring_out > 0) {   // planet tilted together with its ring; it keeps turning around its own axis
                    const auto& n = b.look.pole;
                    const float f = 1 / (1 + n[1]);
                    const std::array<float, 9> tilt{1 - n[0] * n[0] * f, n[0], -n[0] * n[2] * f, -n[0], n[1], -n[2], -n[0] * n[2] * f, n[2], 1 - n[2] * n[2] * f};   // turns y onto n
                    for (int i = 0; i < 3; ++i)
                        for (int k = 0; k < 3; ++k) {   // camera → world → uprighted → model
                            double e = 0;
                            for (int j = 0; j < 3; ++j) for (int w = 0; w < 3; ++w) e += m.rot[size_t(j * 3 + i)] * double(tilt[size_t(w * 3 + j)]) * double(vm[k * 3 + w]);
                            b.eye_to_local[size_t(k * 3 + i)] = float(e);
                        }
                    for (int k = 0; k < 3; ++k) b.pole[size_t(k)] = vm[k * 3] * n[0] + vm[k * 3 + 1] * n[1] + vm[k * 3 + 2] * n[2];
                }
                if (b.look.air_depth > 0) b.glow_radius = b.radius * (1 + 2.2f * b.look.air_depth);
            }
        }
        bodies.push_back(b);
        last_body = &m;
        twin = nullptr;
        return true;
    };
    // ring (corona, haze) right after its body (scene.cpp): becomes the glow of the sphere instead of polygons
    auto as_glow = [&](const render::SceneModel& m) {
        if (twin && !m.poly_color.empty() && m.pos == twin->pos) return true;
        if (!last_body || bodies.empty() || m.poly_color.empty() || m.pos != last_body->pos) return false;
        float rmax = 0;
        for (const auto& p : m.mesh->points) rmax = std::max(rmax, std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]));
        auto& b = bodies.back();
        b.glow = {float(m.poly_color[0][0]) / 255.f, float(m.poly_color[0][1]) / 255.f, float(m.poly_color[0][2]) / 255.f};
        if (b.sun || !b.made) b.glow_radius = rmax * float(m.scale);
        last_body = nullptr;
        return true;
    };
    for (const auto& m : desc.models) {
        if (!m.mesh || m.mesh->points.empty() || flown.count(m.mesh)) continue;
        if (const auto it = state_of.find(m.mesh); it != state_of.end()) {
            if (it->second->streaks && m.force_transparent) continue;   // afterimages of the original: here streaks of light
            it->second->light = m.light_dir;
        }
        if (as_glow(m) || as_body(m)) continue;
        // phaser beams (truncated mesh from desc.meshes, unlit, without own polygon colours) are drawn by effects_
        const bool own_mesh = std::any_of(desc.meshes.begin(), desc.meshes.end(), [&](const formats::Lwo& x) { return &x == m.mesh; });
        if (own_mesh && m.unlit && m.poly_color.empty()) continue;
        if (const auto it = replaced.find(m.mesh); it != replaced.end() && m.poly_color.empty()) {
            const auto& [f, st] = it->second;
            const GpuMesh& mesh = st->rest.empty() ? f->mesh : st->cut;
            items.push_back({&m, &mesh, mesh.batches, m.force_transparent, st->at});
            items.back().marks = &st->marks;
            items.back().rest = &st->rest;
            if (!st->rest.empty()) items.back().broken = {grain(mesh), 0.12f + 0.88f * std::exp(-float(v.now_ms - st->since) / 5000.f), 0, nullptr, -1};
            continue;
        }
        const bool varying = !m.poly_color.empty() || !m.point_light.empty() || !m.poly_hidden.empty() || own_mesh;
        std::vector<float> verts;
        std::vector<Batch> batches;
        if (varying) {
            if (m.unlit && !m.poly_hidden.empty()) build(soft_shield(m), *m.mesh, *m.mesh, false, verts, batches);
            else build(m, *m.mesh, *m.mesh, false, verts, batches);
            dynamic.emplace_back();
            upload(dynamic.back(), verts);
            items.push_back({&m, &dynamic.back(), batches, m.force_transparent});
            continue;
        }
        const GpuMesh& g = mesh_for(m);
        items.push_back({&m, &g, g.batches, m.force_transparent});
        if (const auto it = state_of.find(m.mesh); it != state_of.end()) items.back().marks = &it->second->marks;
        if (!debris_from_.empty()) items.back().shift = debris_shift(m.mesh->points.data(), v.now_ms);
    }

    for (Item& it : items) {
        const auto st = state_of.find(it.m->mesh);
        if (st == state_of.end()) continue;
        if (st->second->streaks) {
            const M4 at = it.fit.value_or(M4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
            st->second->lamps = it.mesh->emitters;
            for (Emitter& e : st->second->lamps) for (size_t k = 0; k < 3; ++k) e.pos[k] = at[k * 5] * e.pos[k] + at[12 + k];
        }
        it.levels = flicker(st->second->levels, st->second->power, v.now_ms, st->second->seed);
    }

    collect_streaks(game, fog, ext.focus->system, v.now_ms, float(2 * center_tan / double(dst.h)), to_cam);

    for (const auto& w : wrecks_) {
        if (w.system != ext.focus->system) continue;
        for (size_t i = 0; i < w.chunks.size(); ++i) {
            const float age = float(v.now_ms - w.born) / 1000.f;
            float left = w.chunks[i].seconds - age;
            if (!w.pieces.empty()) { const auto l = debris_life_.find(w.pieces[i]); left = l == debris_life_.end() ? 0.f : float(l->second) / 1000.f; }
            if (left <= 0) continue;
            items.push_back({&w.scene, &w.mesh, w.mesh.batches, false});
            items.back().broken = {grain(w.mesh), 0.10f + 0.90f * std::exp(-age / 3.f), std::clamp(1.f - left / (w.pieces.empty() ? 1.6f : 0.8f), 0.f, 1.f), &w, int(i)};
            items.back().marks = &w.marks;
            const ShipPower dead{0, false, false, true, 1, 1};   // wreck parts glimmer on for a while
            items.back().levels = age < 1.2f ? flicker({0.5f, 0.5f, 0.6f}, dead, v.now_ms, uint32_t(i)) : Levels{0, 0, 0};
        }
    }

    stage.reset();
    if (film_ > 0) {   // shadows for the ships that are largest in the picture
        const FrameBench::Span span("shadows");
        std::vector<std::pair<float, Item*>> near;
        for (Item& it : items) {
            if (it.broken.wreck || it.m->unlit || it.transparent || !it.m->poly_color.empty() || it.mesh->hi == it.mesh->lo) continue;
            const M4 model = it.fit ? mul(model_matrix(*it.m, cam.pos), *it.fit) : model_matrix(*it.m, cam.pos);
            float size = 0;
            for (size_t k = 0; k < 3; ++k) size = std::max(size, (it.mesh->hi[k] - it.mesh->lo[k]) * std::sqrt(model[0] * model[0] + model[1] * model[1] + model[2] * model[2]));
            near.emplace_back(-size / std::max(std::sqrt(model[12] * model[12] + model[13] * model[13] + model[14] * model[14]), 1.f), &it);
        }
        std::sort(near.begin(), near.end());
        if (!near.empty()) begin_shadows();
        for (size_t i = 0; i < near.size() && i < size_t(kShadowTiles * kShadowTiles); ++i) {
            Item& it = *near[i].second;
            const M4 model = it.fit ? mul(model_matrix(*it.m, cam.pos), *it.fit) : model_matrix(*it.m, cam.pos);
            std::array<float, 3> ld = sun_dir;
            if (it.m->light_dir) ld = {float((*it.m->light_dir)[0]), float((*it.m->light_dir)[1]), float((*it.m->light_dir)[2])};
            it.shadow = cast_shadow(*it.mesh, model, ld, int(i), it.broken.grain > 0);
        }
        gl::BindVertexArray(0);
    }

    std::sort(bodies.begin(), bodies.end(), [](const BodySpheres::Body& a, const BodySpheres::Body& b) {
        auto d2 = [](const BodySpheres::Body& x) { return x.center[0] * x.center[0] + x.center[1] * x.center[1] + x.center[2] * x.center[2]; };
        return d2(a) > d2(b);
    });

    auto draw_item = [&](const Item& it, bool transparent_pass) {
        const auto& m = *it.m;
        const M4 model = it.broken.wreck ? chunk_matrix(*it.broken.wreck, size_t(it.broken.chunk), cam.pos, v.now_ms) : it.fit ? mul(model_matrix(m, cam.pos), *it.fit) : [&] {
            render::Vec3 eye = cam.pos;
            for (size_t k = 0; k < 3; ++k) eye[k] -= it.shift[k];
            return model_matrix(m, eye);
        }();
        gl::UniformMatrix4fv(U("u_model"), 1, GL_FALSE, model.data());
        gl::Uniform3f(U("u_mpos"), model[12], model[13], model[14]);
        std::array<float, 3> ld = sun_dir;
        if (m.light_dir) {   // direction to the light per model (sun − object), (0, 0, 0) at the same position
            ld = {float((*m.light_dir)[0]), float((*m.light_dir)[1]), float((*m.light_dir)[2])};
        }
        gl::Uniform3f(U("u_sun_dir"), ld[0], ld[1], ld[2]);
        gl::Uniform1f(U("u_sun"), sun);
        gl::Uniform1i(U("u_unlit"), m.unlit ? (m.force_transparent ? 3 : 1) : 0);
        gl::Uniform1i(U("u_vcol"), m.poly_color.empty() ? 0 : 1);
        gl::Uniform1f(U("u_opacity"), m.opacity);
        use_shadow(it.shadow);
        use_broken(it.broken);
        use_marks(it.marks, v.now_ms);
        use_lights(it.mesh->emitters, model, it.levels, it.rest ? *it.rest : std::vector<float>{});
        gl::BindVertexArray(it.mesh->vao);
        for (const auto& b : it.batches) {
            const bool tr = it.transparent || b.transparent;
            if (tr != transparent_pass) continue;
            // shield flashes (unlit, transparent) glow additively; otherwise semi transparent like the mixing table, afterimages with their opacity
            const bool glow = transparent_pass && m.unlit;
            if (transparent_pass) gl::BlendFuncSeparate(GL_SRC_ALPHA, glow ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA, glow ? GL_ZERO : GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            gl::Uniform1f(U("u_alpha"), tr ? (glow ? 1.f : 0.5f * m.alpha * (it.transparent ? m.opacity : 1.f)) : 1.f);
            draw_batch(b, it.fit.has_value() || (it.broken.wreck && it.broken.wreck->foreign));
        }
        if (it.broken.grain > 0) use_broken({});
        if (it.marks) use_marks(nullptr, 0);
    };

    // one pass: face = rotation camera frame → picture frame (identity or cube side), proj with it; px = pixels per
    // original pixel of the picture height (point size)
    auto pass = [&](const M4& face, const M4& proj, float px) {
        auto points_draw = [&](const std::vector<float>& pts, float size) {
            if (pts.empty()) return;
            gl::UseProgram(point_prog_);
            gl::UniformMatrix4fv(gl::location(point_prog_, "u_proj"), 1, GL_FALSE, proj.data());
            gl::UniformMatrix4fv(gl::location(point_prog_, "u_face"), 1, GL_FALSE, face.data());
            gl::Uniform1f(gl::location(point_prog_, "u_size"), size);
            gl::Uniform1f(gl::location(point_prog_, "u_fcoef"), fcoef);
            gl::Uniform1f(gl::location(point_prog_, "u_alpha"), 1.f);
            gl::Enable(0x8642);   // GL_PROGRAM_POINT_SIZE
            gl::BindVertexArray(pt_vao_);
            gl::BindBuffer(GL_ARRAY_BUFFER, pt_vbo_);
            gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(pts.size() * sizeof(float)), pts.data(), GL_STREAM_DRAW);
            gl::DrawArrays(GL_POINTS, 0, GLsizei(pts.size() / 6));
        };
        gl::Enable(GL_DEPTH_TEST);
        gl::DepthFunc(GL_LEQUAL);

        // celestial bodies first, from far to near (edges smoothed semi transparently)
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // premultiplied (edge and glow)
        std::optional<FrameBench::Span> part(std::in_place, "planets and suns");
        for (const auto& b : bodies) bodies_.draw(b, face, proj, fcoef, {fog.enabled, fog.far_clip});

        part.reset();
        part.emplace("ships and models");
        scene_uniforms();
        const M4 fv = mul(face, view);
        gl::UniformMatrix4fv(U("u_view"), 1, GL_FALSE, fv.data());
        gl::UniformMatrix4fv(U("u_proj"), 1, GL_FALSE, proj.data());
        gl::Disable(GL_BLEND);
        for (const auto& it : items) draw_item(it, false);

        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        gl::DepthMask(GL_FALSE);
        for (const auto& b : bodies) bodies_.draw_ring(b, face, proj, fcoef, {fog.enabled, fog.far_clip});
        gl::DepthMask(GL_TRUE);
        gl::Disable(GL_BLEND);

        points_draw(particles, std::max(1.f, px));   // particles

        // pictures (after models and particles, before the transparent faces, in the order passed)
        gl::Enable(GL_BLEND);
        gl::BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        gl::DepthMask(GL_FALSE);
        gl::UseProgram(sprite_prog_);
        auto S = [&](const char* n) { return gl::location(sprite_prog_, n); };
        gl::UniformMatrix4fv(S("u_proj"), 1, GL_FALSE, proj.data());
        gl::Uniform1f(S("u_fcoef"), fcoef);
        gl::Uniform1i(S("u_tex"), 0);
        gl::BindVertexArray(quad_vao_);
        for (const auto& s : desc.sprites) {
            if (s.kind == render::SpriteKind::Explosion || s.kind == render::SpriteKind::Torpedo || s.kind == render::SpriteKind::LensFlare || s.kind == render::SpriteKind::WarpFlash) continue;   // effects_, lens_flare, flash below
            gl::BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            const GLuint t = sprite_texture(s.tex);
            if (!t) continue;
            const auto c0 = to_cam(s.pos);
            if (-c0[2] <= 1.0f) continue;   // behind the camera
            const float cx = face[0] * c0[0] + face[4] * c0[1] + face[8] * c0[2];
            const float cy = face[1] * c0[0] + face[5] * c0[1] + face[9] * c0[2];
            const float cz = face[2] * c0[0] + face[6] * c0[1] + face[10] * c0[2];
            if (-cz <= 1.0f) continue;      // not in this side
            gl::Uniform3f(S("u_center"), cx, cy, cz);
            if (s.screen_size)   // pixels of the 640×480 original: fraction of the picture height in the picture centre → tangent → NDC of this pass
                gl::Uniform2f(S("u_half"), float(s.width / ref_h * center_tan) * proj[0], float(s.height / ref_h * center_tan) * proj[5]);
            else gl::Uniform2f(S("u_half"), s.width / 2, s.height / 2);
            gl::Uniform1i(S("u_screen"), s.screen_size ? 1 : 0);
            gl::Uniform1f(S("u_bias"), s.depth_bias);
            gl::ActiveTexture(GL_TEXTURE0);
            gl::BindTexture(GL_TEXTURE_2D, t);
            gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }

        gl::BlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
        gl::UseProgram(flash_prog_);
        auto W = [&](const char* n) { return gl::location(flash_prog_, n); };
        gl::UniformMatrix4fv(W("u_proj"), 1, GL_FALSE, proj.data());
        gl::Uniform1f(W("u_fcoef"), fcoef);
        for (const auto& f : v.warp_flashes) {
            if (f.system != ext.focus->system) continue;
            const auto c0 = to_cam(f.pos);
            const float cz = face[2] * c0[0] + face[6] * c0[1] + face[10] * c0[2];
            if (-c0[2] <= 1.0f || -cz <= 1.0f) continue;
            gl::Uniform3f(W("u_center"), face[0] * c0[0] + face[4] * c0[1] + face[8] * c0[2], face[1] * c0[0] + face[5] * c0[1] + face[9] * c0[2], cz);
            const float half = float((f.arrival ? 0.42 : 0.65) * center_tan);   // of half the picture height
            gl::Uniform2f(W("u_half"), half * proj[0], half * proj[5]);
            gl::Uniform1i(W("u_screen"), 1);
            gl::Uniform1f(W("u_bias"), 0);
            gl::Uniform1f(W("u_age"), f.age);
            gl::Uniform1i(W("u_arrival"), f.arrival ? 1 : 0);
            gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        gl::BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        // transparent faces (shield flashes, warp afterimages, TRAN surfaces)
        gl::UseProgram(prog_);
        for (const auto& it : items) draw_item(it, true);
        streaks_.draw(face, proj, fcoef);
        part.reset();
        part.emplace("weapons and effects");
        effects_.draw({face, proj, float(2 * center_tan / double(dst.h)), fcoef, {fog.enabled, fog_lin, fog.max_alpha, fog.far_clip}});
        gl::DepthMask(GL_TRUE);
        gl::Disable(GL_BLEND);
        gl::Disable(GL_DEPTH_TEST);
        gl::BindVertexArray(0);
    };

    const M4 identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::array<int, 4> vp{0, 0, dst.w, dst.h};
    std::vector<GLuint> sky_images;
    stage.emplace("sky pictures");
    if (!v.space_rgb5)
        for (const auto& g : ext.galaxies) {   // the rotation is random per sky and stays fixed: from it the details
            if (deep_sky_kind(g.folder) == DeepSkyKind::None) { sky_images.push_back(0); continue; }
            uint32_t seed = 2166136261u;
            for (double x : g.rot) seed = (seed ^ uint32_t(int(std::lround(x * 1000)))) * 16777619u;
            const GLuint t = texture(g.tex);
            sky_images.push_back(deep_sky_.get(g.folder, seed, t, glow_images_.at(t), frame_));
        }
    stage.reset();
    auto background = [&] {   // sky, galaxies, dust: behind everything, without depth
        const FrameBench::Span span("sky and dust");
        sky_.draw(v.starfield, cam.rot, wide, std::tan(vfov / 2), stereo_s, vp, bg,
                  ext.dust.warp ? 1 - 0.8f * std::clamp(ext.dust.speed / 3000.f, 0.f, 1.f) : 1.f);   // the fixed stars step back behind the streaks
        if (v.space_rgb5) return;   // nebula: neither galaxies nor dust
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_SRC_ALPHA, GL_ONE);
        // sky and dust in camera directions; wide angle: shift points stereographically beforehand, then the same central projection
        const M4 proj = perspective(vfov, aspect);
        auto bend = [&](std::array<float, 3> c) {
            const auto b = render::stereo_bend(ext.cam, {c[0], c[1], -c[2]});
            return std::array<float, 3>{float(b[0]), float(b[1]), -float(b[2])};
        };
        for (size_t i = 0; i < ext.galaxies.size(); ++i) if (sky_images[i]) draw_galaxy(ext.galaxies[i], sky_images[i], cam, view, proj, bend);
        draw_dust(ext, cam, proj, float(dst.h) / ref_h, bend);
        gl::Disable(GL_BLEND);
        gl::BindVertexArray(0);
    };
    target_.resize(dst.w, dst.h);
    {
        const FrameBench::Span span("prepare sky");
        sky_.prepare(v.starfield, cam.rot, wide, std::tan(vfov / 2), stereo_s, vp, bg, cam.pos, float(double(v.now_ms % 3600000u) / 1000.0));
    }
    if (!wide) {
        target_.begin();
        background();
        pass(identity, perspective(vfov, aspect), float(dst.h) / ref_h);
    } else {
        // side size such that in the picture centre one cube texel covers about one pixel
        const int size = std::clamp(int(double(dst.h) / center_tan), 256, 2048);
        ensure_cube(size);
        const float px = float(dst.h) / ref_h * float(double(size) * center_tan / double(dst.h));
        const M4 proj = perspective(kPi / 2, 1.0);
        gl::BindFramebuffer(GL_FRAMEBUFFER, cube_fbo_);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, cube_depth_);
        gl::Viewport(0, 0, size, size);
        for (int i = 0; i < 6; ++i) {
            if (i == 4) continue;   // +Z lies behind the camera
            gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i), cube_tex_, 0);
            gl::ClearColor(0, 0, 0, 0);   // empty = transparent, there the sky shines through
            gl::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            pass(cube_face(i), proj, px);
        }
        target_.begin();
        background();
        gl::UseProgram(compose_prog_);
        gl::Uniform1i(gl::location(compose_prog_, "u_cube"), 0);
        gl::Uniform1f(gl::location(compose_prog_, "u_aspect"), float(aspect));
        gl::Uniform1f(gl::location(compose_prog_, "u_s"), float(stereo_s));
        gl::Enable(0x884F);   // GL_TEXTURE_CUBE_MAP_SEAMLESS
        gl::ActiveTexture(GL_TEXTURE0);
        gl::BindTexture(GL_TEXTURE_CUBE_MAP, cube_tex_);
        gl::BindVertexArray(quad_vao_);
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        gl::DrawArrays(GL_TRIANGLES, 0, 3);
        gl::Disable(GL_BLEND);
        gl::BindVertexArray(0);
    }
    stage.emplace("bloom and output");
    // lens flares: suns, weaker explosions and torpedoes
    std::vector<LensFlare::Source> flares;
    if (v.lens_flare) {
        auto add = [&](const std::array<float, 3>& c, double radius, std::array<float, 3> color, float strength, bool ghosts) {
            const double across = std::hypot(double(c[0]), double(c[1])), dist = std::hypot(across, double(c[2]));
            if (dist <= radius || (!wide && -c[2] <= 0)) return;
            const double angle = std::atan2(across, double(-c[2])), size = std::asin(radius / dist);
            const double r = wide ? std::tan(angle / 2) / stereo_s : std::tan(angle) / std::tan(vfov / 2);
            LensFlare::Source s;
            if (across > 0) s.at = {float(c[0] / across * r / aspect), float(c[1] / across * r)};
            s.radius = float(wide ? std::tan(size / 2) / stereo_s : std::tan(std::min(size, 1.5)) / std::tan(vfov / 2));
            const float top = std::max({color[0], color[1], color[2], 1e-3f});
            for (size_t k = 0; k < 3; ++k) s.color[k] = color[k] / top;
            s.strength = strength * std::clamp(1.4f - 1.4f * s.radius, 0.f, 1.f);   // if the source fills the picture, there is no flare any more
            s.ghosts = ghosts;
            if (std::abs(s.at[0]) < 1.2f && std::abs(s.at[1]) < 1.2f && s.strength > 0.02f) flares.push_back(s);
        };
        for (const auto& b : bodies)
            if (b.sun) add(b.center, b.radius, {0.55f + 0.45f * b.glow[0], 0.55f + 0.45f * b.glow[1], 0.55f + 0.45f * b.glow[2]}, 0.8f, true);
        for (const auto& b : v.blasts) if (flares.size() < 12) add(to_cam(b.pos), double(b.radius) * 0.15, {1.f, 0.85f, 0.65f}, 0.7f * (1 - b.age) * (1 - b.age), false);
        for (const auto& t : v.torpedoes)
            if (flares.size() < 12) add(to_cam(t.pos), 2, {float(t.color5[0]) / 31.f, float(t.color5[1]) / 31.f, float(t.color5[2]) / 31.f}, 0.45f, false);
    }
    target_.present({dst.x, win_h - dst.y - dst.h, dst.w, dst.h}, game.display_ramp(), flares);

    // release meshes not needed for a while
    auto release = [](GpuMesh& g) { gl::DeleteBuffers(1, &g.vbo); gl::DeleteVertexArrays(1, &g.vao); };
    for (auto it = meshes_.begin(); it != meshes_.end();) {
        if (frame_ - it->second.used > 600) { release(it->second); it = meshes_.erase(it); } else ++it;
    }
    for (auto& g : dynamic) release(g);   // beams, shield flashes, corona: new every frame
}

} // namespace sfa::remaster
