#include "body_spheres.hpp"
#include "render/texmap.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::remaster {
namespace {

// optical thickness of the ring at distance x (planet radii), px = width of a pixel there. Structure as for Saturn: inside a veil (C),
// then the dense main ring (B), a wide gap with remains, the middle outer ring (A) with a narrow gap, far outside a thread (F).
const char* kRing = R"(
uniform vec4 u_ring;   // inner, outer, density, position in the noise
float rnd(float n) { return fract(sin(n * 12.9898 + u_ring.w) * 43758.5453); }
float wave(float x) { float i = floor(x), f = fract(x); return mix(rnd(i), rnd(i + 1.0), f * f * (3.0 - 2.0 * f)); }
float fine(float x, float freq, float px) { return mix(wave(x * freq), 0.5, smoothstep(0.25, 0.8, freq * px)); }
float band(float t, float a, float b, float soft) { return smoothstep(a - soft, a + soft, t) * (1.0 - smoothstep(b - soft, b + soft, t)); }
float ring(float x, float px) {
    if (u_ring.y <= 0.0 || x < u_ring.x - px || x > u_ring.y + px) return 0.0;
    float t = (x - u_ring.x) / (u_ring.y - u_ring.x), w = 0.6 * px / (u_ring.y - u_ring.x);
    float c = 0.20 + 0.10 * rnd(1.0), gap = 0.58 + 0.10 * rnd(3.0), wide = 0.035 + 0.030 * rnd(5.0), slit = gap + wide + (0.93 - gap - wide) * 0.72;
    float broad = fine(t, 11.0, w), mid = fine(t + 7.0, 47.0, w), thin = fine(t + 3.0, 190.0, w), hair = fine(t + 5.0, 700.0, w);
    float ripple = (0.25 + 1.5 * mid) * (0.40 + 1.2 * thin) * (0.75 + 0.5 * hair);
    float d = band(t, 0.02, c, 0.015 + w) * (0.04 + 0.16 * t / c) * (0.35 + 1.3 * mid) * (0.4 + 1.2 * thin);          // C
    d += band(t, c, gap, 0.008 + w) * (0.22 + 3.0 * broad * broad * smoothstep(c, c + 0.10, t)) * ripple;                      // B
    d += band(t, gap, gap + wide, 0.004 + w) * 0.05 * (0.3 + 1.4 * mid) * (0.3 + 1.4 * thin);                          // gap with remains
    d += band(t, gap + wide, 0.93, 0.005 + w) * (0.26 + 0.34 * broad) * (0.55 + 0.9 * mid) * (0.60 + 0.8 * thin)       // A
         * mix(0.04, 1.0, smoothstep(0.003, 0.003 + max(0.003, w), abs(t - slit)));
    d += 0.35 * 0.006 / max(0.006, w) * exp(-pow((t - 0.975) / max(0.006, w), 2.0));                                   // F
    return u_ring.z * 0.85 * d;
}
)";

const char* kVs = R"(#version 330 core
layout(location = 0) in vec3 a_pos;   // corner in the camera frame
uniform mat4 u_face; uniform mat4 u_proj;
out vec3 v_pos;
void main() {
    v_pos = a_pos;
    gl_Position = u_proj * (u_face * vec4(a_pos, 1.0));
})";

const char* kFs = R"(
in vec3 v_pos;
uniform vec3 u_c; uniform float u_r;
uniform mat3 u_local; uniform int u_axis;
uniform sampler2D u_tex;
uniform int u_sun; uniform vec3 u_light; uniform float u_strength, u_ambient;
uniform float u_fcoef; uniform int u_fog; uniform float u_fog_far;
uniform vec3 u_glow; uniform float u_glow_r;
uniform int u_made;                                  // 1 = generated surface (planet_surface.hpp) or generated sun
uniform samplerCube u_color, u_relief; uniform float u_bump, u_air_h, u_time, u_texel;
uniform vec3 u_air, u_star;
out vec4 o_col;
const float kPi = 3.14159265;
float hash(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float fbm(vec3 p, int n) { float s = 0.0, a = 0.5; for (int i = 0; i < n; ++i) { s += a * noise(p); p = p.yzx * 2.03 + 3.7; a *= 0.5; } return s / (1.0 - a * 2.0); }
// surface of a sun: boiling granulation, bright faculae, dark spots; returns brightness around 1
float star(vec3 q, float px) {
    float t = u_time * 0.05;
    vec3 w = q * 3.0 + 0.5 * vec3(noise(q * 4.0 + t), noise(q * 4.0 + 20.0 - t), noise(q * 4.0 + 40.0 + t));
    float big = fbm(w + vec3(0.0, t, 0.0), 5);
    float fine = mix(noise(q * 46.0 + big * 5.0 + t * 6.0), 0.5, smoothstep(0.010, 0.030, px)) + 0.6 * mix(noise(q * 110.0 + big * 9.0 - t * 9.0) - 0.5, 0.0, smoothstep(0.004, 0.012, px));
    float spot = smoothstep(0.66, 0.76, fbm(q * 2.4 + 17.0 + t * 0.3, 4)) * smoothstep(0.75, 0.35, abs(q.y));
    float vein = pow(1.0 - abs(2.0 * fbm(w * 2.2 + 9.0 - t, 4) - 1.0), 7.0);
    return (0.55 + 0.75 * big + 0.42 * (fine - 0.5) + 0.55 * vein) * (1.0 - 0.72 * spot);
}
vec3 planet(vec3 q, vec3 L, vec3 V) {   // everything in the frame of the planet
    vec4 c = texture(u_color, q);
    vec3 r = texture(u_relief, q).rgb, col = c.rgb * c.rgb;
    float drift = u_time * 0.0009, cs = cos(drift), sn = sin(drift);   // clouds drift slowly
    mat3 turn = mat3(cs, 0.0, sn, 0.0, 1.0, 0.0, -sn, 0.0, cs);
    float cloud = texture(u_relief, turn * q).g, nl0 = dot(q, L);
    vec3 t1 = normalize(abs(q.y) < 0.99 ? cross(vec3(0, 1, 0), q) : vec3(1, 0, 0)), t2 = cross(q, t1);
    float e = max(u_texel, 0.0015);   // slope from the height map
    vec2 g = vec2(texture(u_relief, q + t1 * e).r - texture(u_relief, q - t1 * e).r, texture(u_relief, q + t2 * e).r - texture(u_relief, q - t2 * e).r) / (2.0 * e);
    vec3 N = normalize(q - u_bump * 0.045 * (t1 * g.x + t2 * g.y) * (1.0 - c.a));
    float shade = texture(u_relief, turn * normalize(q + (L - q * nl0) * 0.012)).g;   // Wolkenschatten
    float thick = clamp(u_air_h * 30.0, 0.0, 1.0);
    float dusk = smoothstep(-0.06 * thick - 0.01, 0.10 + 0.08 * thick, nl0);           // day-night boundary, softer with air
    vec3 light = mix(vec3(1.0), mix(vec3(1.0, 0.42, 0.16), vec3(1.0), smoothstep(0.0, 0.32, nl0)), thick) * u_strength * 1.75;
    if (u_ring.y > 0.0 && q.y * L.y < 0.0) {            // shadow of the ring
        float x = length(q - L * (q.y / L.y));
        light *= 0.10 + 0.90 * exp(-ring(x, max(fwidth(x), 0.008)) / max(abs(L.y), 0.15));
    }
    float day = max(dot(N, L), 0.0) * dusk * (1.0 - 0.65 * shade * (1.0 - cloud));
    vec3 res = col * light * day;
    vec3 H = normalize(L + V);
    float nh = max(dot(q, H), 0.0), fres = 0.04 + 0.96 * pow(1.0 - max(dot(V, H), 0.0), 5.0);
    res += light * dusk * c.a * (1.0 - cloud) * fres * (2.2 * pow(nh, 45.0) + 5.0 * pow(nh, 260.0));   // sun in the water
    float puff = clamp(cloud * 1.05, 0.0, 1.0);
    vec3 top = vec3(0.86, 0.88, 0.92) * light * dusk * (0.12 + 0.88 * max(nl0, 0.0)) * (0.72 + 0.35 * cloud);
    res = mix(res, top, puff);
    float mu = max(dot(q, V), 0.0);
    // air in front of the surface: denser towards the limb
    float haze = thick * (0.05 + 0.95 * pow(1.0 - mu, 3.0));
    res = mix(res, u_air * light * smoothstep(-0.12, 0.45, nl0) * 0.95, haze * smoothstep(-0.25, 0.1, nl0));
    res += col * vec3(0.5, 0.7, 1.0) * 0.004;                                          // starlight
    if (u_ring.y > 0.0) res += col * u_strength * 0.05 * smoothstep(-0.1, 0.5, q.y * sign(L.y)) * abs(L.y) * u_ring.z;   // the bright ring lights up the night
    float hot = r.b * (0.8 + 0.2 * noise(q * 30.0 + u_time * 0.4));
    return res + vec3(2.2, 0.42, 0.05) * hot * (1.0 - 0.75 * dusk) * (1.0 - puff);     // lava, clearly visible on the night side
}
void main() {
    vec3 dir = normalize(v_pos);
    float b = dot(dir, u_c);
    float cc = dot(u_c, u_c);
    float perp = sqrt(max(cc - b * b, 0.0));             // distance of the view ray from the centre
    float cov = clamp((u_r - perp) / max(fwidth(perp), 1e-6) + 0.5, 0.0, 1.0);   // smoothed edge
    if (b <= 0.0) discard;
    // glow outside the sphere (premultiplied, covers nothing): corona falls off outwards, haze only on the day side
    vec3 glow = vec3(0.0);
    if (u_glow_r > u_r && perp > u_r * 0.98) {
        float x = clamp((perp - u_r) / (u_glow_r - u_r), 0.0, 1.0);
        vec3 radial = normalize(dir * b - u_c);
        if (u_sun != 0) {
            float ray = 1.0;
            if (u_made != 0) {   // corona of unequal rays, single prominences at the limb
                vec3 k = u_local * radial;
                ray = 0.45 + 1.1 * fbm(k * 4.5 + vec3(0.0, u_time * 0.012, 0.0), 4) * mix(1.0, 0.55 + 0.9 * noise(k * 16.0 + 5.0 + u_time * 0.02), 0.6);
                float jet = smoothstep(0.62, 0.80, noise(k * 7.0 + u_time * 0.01)) * smoothstep(0.35, 0.75, fbm(vec3(k * 26.0) + vec3(0.0, 0.0, perp / u_r * 24.0 - u_time * 0.05), 3));
                glow = u_glow * jet * exp(-pow((perp / u_r - 1.0) * 26.0, 2.0)) * 1.3;
            }
            glow += u_glow * (exp(-5.0 * x) * 0.9 + 0.1 * (1.0 - x)) * (1.0 - x) * ray;
        } else if (u_made != 0) {   // atmosphere: thin rim, running out red towards the night
            float h = (perp / u_r - 1.0) / max(u_air_h, 1e-4), nl = dot(radial, u_light);
            glow = pow(max(mix(vec3(1.0, 0.35, 0.12) * dot(u_air, vec3(0.4)), u_air, smoothstep(-0.05, 0.30, nl)) * exp(-h * 3.2) * smoothstep(-0.22, 0.25, nl) * u_strength * 1.5, 0.0), vec3(1.0 / 2.2)) * step(1e-4, u_air_h);
        }
        else glow = u_glow * exp(-x * 9.0) * clamp(dot(radial, u_light) * 1.2 + 0.3, 0.0, 1.0) * 0.8;
    }
    glow = pow(glow, vec3(2.2));   // linear
    if (cov <= 0.0) {
        if (dot(glow, vec3(1.0)) < 1e-5) discard;
        o_col = vec4(glow, 0.0);
        gl_FragDepth = 1.0;   // glow hides nothing
        return;
    }
    float t = b - sqrt(max(u_r * u_r - perp * perp, 0.0));
    if (u_fog != 0 && t > u_fog_far) discard;              // fog cuts off as for the models
    vec3 P = dir * t;
    vec3 N = (P - u_c) / u_r;
    // texture coordinate as render/texmap.cpp (sphere): axes X (z, x, −y), Y (−x, y, z), Z (−x, z, −y); u = 1 − heading/2π, v = ½ − latitude/π
    vec3 q = u_local * N;
    float a = u_axis == 1 ? q.z : -q.x;
    float ab = u_axis == 1 ? q.x : (u_axis == 2 ? q.y : q.z);
    float c = u_axis == 1 ? -q.y : (u_axis == 2 ? q.z : -q.y);
    vec2 uv = vec2(1.0 + atan(a, c) / (2.0 * kPi), 0.5 - atan(ab, length(vec2(a, c))) / kPi);
    // seam: u jumps at 0.5/1.5 (atan ±π); take the derivatives of fract(u) there (jumps at 1), otherwise the mipmap picks
    // a far too coarse level and the seam becomes visible as a line
    vec2 uv2 = vec2(fract(uv.x), uv.y);
    vec2 dx = dFdx(uv), dy = dFdy(uv), dx2 = dFdx(uv2), dy2 = dFdy(uv2);
    if (abs(dx2.x) < abs(dx.x)) dx.x = dx2.x;
    if (abs(dy2.x) < abs(dy.x)) dy.x = dy2.x;
    vec3 lin = u_made != 0 ? vec3(0.0) : pow(textureGrad(u_tex, uv, dx, dy).rgb, vec3(2.2));
    vec3 V = -dir;
    float mu = max(dot(N, V), 0.0);
    vec3 col;
    // pole of the generated surface = axis of the sphere mapping
    vec3 k = u_axis == 1 ? vec3(q.y, q.x, q.z) : u_axis == 2 ? q : vec3(q.x, q.z, q.y);
    if (u_sun != 0 && u_made != 0) {
        float s = star(normalize(k), 1.0 / max(u_r / max(fwidth(perp), 1e-6), 1.0));
        vec3 dark = mix(vec3(0.42, 0.20, 0.10), vec3(0.80, 0.76, 0.72), sqrt(mu));   // limb darkening, warmer at the limb
        col = pow(max(u_star, vec3(0.004)), mix(vec3(1.0), vec3(1.5), clamp(1.15 - s, 0.0, 1.0))) * s * 2.4 * (0.30 + dark);
        col += vec3(0.5) * u_star * smoothstep(1.15, 1.7, s);
    } else if (u_made != 0) {
        mat3 pole = u_axis == 1 ? mat3(0, 1, 0, 1, 0, 0, 0, 0, 1) : u_axis == 2 ? mat3(1.0) : mat3(1, 0, 0, 0, 0, 1, 0, 1, 0);
        col = planet(normalize(k), normalize(pole * (u_local * u_light)), normalize(pole * (u_local * V)));
    } else if (u_sun != 0) {
        vec3 tint = u_glow_r > u_r ? mix(vec3(1.0), pow(u_glow, vec3(2.2)) / max(max(pow(u_glow.r, 2.2), pow(u_glow.g, 2.2)), max(pow(u_glow.b, 2.2), 1e-3)), 0.35) : vec3(1.0);
        col = lin * tint * 2.3 * (0.45 + 0.55 * sqrt(mu));   // limb darkening, slightly in the colour of the corona; brighter than 1: overexposes
    } else {
        float nl = dot(N, u_light);
        float day = clamp((nl + 0.04) / 1.04, 0.0, 1.0);   // soft day-night boundary
        col = lin * (u_ambient * 0.25 + u_strength * day * 1.15);
        // rim of the atmosphere: towards the limb, only where light reaches
        float rim = pow(1.0 - mu, 4.0) * clamp(nl * 1.5 + 0.35, 0.0, 1.0);
        col += vec3(0.30, 0.45, 0.85) * rim * 0.5 * u_strength;
    }
    o_col = vec4(col * cov + glow * (1.0 - cov), cov);   // premultiplied
    gl_FragDepth = log2(max(1e-6, 1.0 + t * dir.z * -1.0)) * u_fcoef * 0.5;
})";

const char* kRingVs = R"(#version 330 core
layout(location = 0) in vec3 a_pos;
uniform mat4 u_face; uniform mat4 u_proj;
out vec3 v_pos;
void main() { v_pos = a_pos; gl_Position = u_proj * (u_face * vec4(a_pos, 1.0)); })";

const char* kRingFs = R"(
in vec3 v_pos;
uniform mat3 u_local;
uniform vec3 u_c, u_axis, u_light, u_color, u_shine; uniform float u_r, u_strength, u_fcoef, u_fog_far; uniform int u_fog;
out vec4 o_col;
float spot(vec3 i) { i = fract(i * 0.1031); i += dot(i, i.zyx + 31.32); return fract((i.x + i.y) * i.z); }
float grain(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(spot(i), spot(i + vec3(1, 0, 0)), f.x), mix(spot(i + vec3(0, 1, 0)), spot(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(spot(i + vec3(0, 0, 1)), spot(i + vec3(1, 0, 1)), f.x), mix(spot(i + vec3(0, 1, 1)), spot(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
void main() {
    vec3 p = (v_pos - u_c) / u_r;                       // place in the ring, planet = unit sphere
    float x = length(p), dist = length(v_pos);
    float px = fwidth(x);
    if (u_fog != 0 && dist > u_fog_far) discard;
    float d = ring(x, px);
    if (d <= 0.0) discard;
    vec3 V = -v_pos / dist, k = u_local * p;
    float near = 1.0 - smoothstep(0.0015, 0.006, px);
    if (near > 0.0) {   // from close up: clumps and streaks along the orbit
        vec3 q = vec3(x * 260.0, k.xz / x * 34.0);
        d *= 1.0 + near * (1.1 * (grain(q) - 0.5) + 0.8 * (grain(q * vec3(3.1, 3.7, 3.7) + 9.0) - 0.5));
    }
    float sl = dot(u_light, u_axis), sv = dot(V, u_axis), mu = sqrt(sv * sv + 0.022), mu0 = sqrt(sl * sl + 0.03);   // the particle layer has thickness: never fully grazing
    float cover = 1.0 - exp(-d / mu);                   // what lies behind shines through thin places; denser seen flat
    // single scattering in a thin layer: lit side, otherwise transmitted light (dense zones dark, thin ones bright)
    float fwd = max(dot(-V, u_light), 0.0), back = max(dot(V, u_light), 0.0), dusty = exp(-2.5 * d);
    float phase = 0.85 + 0.35 * back * back + 0.45 * pow(back, 40.0) + dusty * (2.2 * pow(fwd, 5.0) + 5.0 * pow(fwd, 60.0));
    float seen;
    if (sl * sv > 0.0) seen = mu0 / (mu + mu0) * (1.0 - exp(-d * (1.0 / mu + 1.0 / mu0))) + 0.22 * mu0 * cover;
    else {
        float gone = abs(mu - mu0) < 0.01 ? d / mu * exp(-d / mu) : mu0 / (mu0 - mu) * (exp(-d / mu0) - exp(-d / mu));
        seen = 0.9 * gone + 0.05 * cover * exp(-0.6 * d);
    }
    // shadow of the planet: the way to the light goes through the sphere; the penumbra grows with distance, its edge is reddened by the haze
    float along = dot(p, u_light), miss = sqrt(max(x * x - along * along, 0.0)), soft = 0.006 + 0.022 * max(-along, 0.0);
    vec3 lit = along < 0.0 ? smoothstep(vec3(1.0 - soft) + vec3(0.0, 0.12, 0.22) * soft, vec3(1.0 + soft) + vec3(0.0, 0.15, 0.32) * soft, vec3(miss)) : vec3(1.0);
    float zone = (x - u_ring.x) / (u_ring.y - u_ring.x);
    vec3 tone = u_color * mix(vec3(0.80, 0.82, 0.86), vec3(1.08, 1.0, 0.90), smoothstep(0.15, 1.2, d)) * (0.80 + 0.40 * fine(zone + 2.0, 31.0, px));   // dense zones warmer, veil grey
    vec3 col = tone * (u_strength * 1.75 * phase * seen * 1.25 * lit);
    col += tone * u_shine * cover * (0.035 * (1.0 + dot(p, u_light) / x) / (x * x));   // reflection of the day side of the planet
    float a = smoothstep(0.004, 0.06, dist / u_r);      // no wall when flying through
    o_col = vec4(col * a, cover * a);
    gl_FragDepth = log2(max(1e-6, 1.0 - v_pos.z)) * u_fcoef * 0.5;
})";

} // namespace

bool BodySpheres::init(std::string& err) {
    const std::string head = std::string("#version 330 core\n") + kRing;
    prog_ = gl::program(kVs, (head + kFs).c_str(), err);
    if (prog_ && !(ring_prog_ = gl::program(kRingVs, (head + kRingFs).c_str(), err))) { err = "Planetenring: " + err; return false; }
    if (prog_ && !surfaces.init(err)) return false;
    if (!prog_) { err = "celestial bodies: " + err; return false; }
    gl::GenVertexArrays(1, &vao_);
    gl::GenBuffers(1, &vbo_);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, 12 * sizeof(float), nullptr, GL_STREAM_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    gl::BindVertexArray(0);
    return true;
}

bool BodySpheres::sphere(const formats::Lwo* mesh, float& radius, int& surface) {
    if (!mesh) return false;
    auto it = cache_.find(mesh);
    if (it == cache_.end()) {
        Info in;
        for (size_t i = 0; i < mesh->surfaces.size(); ++i)
            if (render::texture_mapping(mesh->surfaces[i]) == 0x40) { in.surface = int(i); break; }
        // sphere: enough points, all almost equally far from the origin (mesh pl*: 496.2 … 500), mapping around the origin
        float lo = 1e30f, hi = 0;
        for (const auto& p : mesh->points) {
            const float r = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            lo = std::min(lo, r); hi = std::max(hi, r);
        }
        const bool centered = in.surface >= 0 && std::abs(mesh->surfaces[size_t(in.surface)].tcenter[0]) + std::abs(mesh->surfaces[size_t(in.surface)].tcenter[1]) +
                              std::abs(mesh->surfaces[size_t(in.surface)].tcenter[2]) < 1e-3f * hi;
        in.sphere = in.surface >= 0 && centered && mesh->points.size() >= 50 && hi > 0 && lo > 0.97f * hi;
        in.radius = hi;
        it = cache_.emplace(mesh, in).first;
    }
    radius = it->second.radius;
    surface = it->second.surface;
    return it->second.sphere;
}

void BodySpheres::draw(const Body& b, const std::array<float, 16>& face, const std::array<float, 16>& proj, float fcoef, const Fog& fog) {
    // rectangle perpendicular to the view direction through the centre, as large as the outline (tangent cone) plus a margin for smoothing
    const auto& c = b.center;
    const float d = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    if (d <= b.radius * 1.001f) return;
    const float rr = std::min(std::max(b.radius, b.glow_radius), d * 0.999f);   // outline including glow
    const float h = rr * d / std::sqrt(d * d - rr * rr) * 1.02f + rr * 0.01f;
    const std::array<float, 3> n{c[0] / d, c[1] / d, c[2] / d};
    const std::array<float, 3> ref = std::abs(n[1]) < 0.9f ? std::array<float, 3>{0, 1, 0} : std::array<float, 3>{1, 0, 0};
    std::array<float, 3> e1{ref[1] * n[2] - ref[2] * n[1], ref[2] * n[0] - ref[0] * n[2], ref[0] * n[1] - ref[1] * n[0]};
    const float l1 = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
    for (auto& x : e1) x /= l1;
    const std::array<float, 3> e2{n[1] * e1[2] - n[2] * e1[1], n[2] * e1[0] - n[0] * e1[2], n[0] * e1[1] - n[1] * e1[0]};
    float v[12];
    const float sx[4] = {-1, 1, -1, 1}, sy[4] = {-1, -1, 1, 1};
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 3; ++i) v[k * 3 + i] = c[size_t(i)] + h * (sx[k] * e1[size_t(i)] + sy[k] * e2[size_t(i)]);

    gl::UseProgram(prog_);
    auto U = [&](const char* name) { return gl::location(prog_, name); };
    gl::UniformMatrix4fv(U("u_face"), 1, GL_FALSE, face.data());
    gl::UniformMatrix4fv(U("u_proj"), 1, GL_FALSE, proj.data());
    gl::Uniform3f(U("u_c"), c[0], c[1], c[2]);
    gl::Uniform1f(U("u_r"), b.radius);
    gl::UniformMatrix3fv(U("u_local"), 1, GL_FALSE, b.eye_to_local.data());
    gl::Uniform1i(U("u_axis"), b.axis);
    gl::Uniform1i(U("u_tex"), 0);
    gl::Uniform1i(U("u_made"), b.made ? 1 : 0);
    gl::Uniform1i(U("u_color"), 1);
    gl::Uniform1i(U("u_relief"), 2);
    gl::Uniform1f(U("u_time"), b.time);
    gl::Uniform3f(U("u_star"), b.star[0], b.star[1], b.star[2]);
    gl::Uniform1f(U("u_bump"), b.look.relief);
    gl::Uniform1f(U("u_air_h"), b.look.air_depth);
    gl::Uniform3f(U("u_air"), b.look.air[0], b.look.air[1], b.look.air[2]);
    gl::Uniform4f(U("u_ring"), b.look.ring_in, b.look.ring_out, b.look.ring_density, b.look.seed[0]);
    gl::Uniform1f(U("u_texel"), b.maps.size ? 2.f / float(b.maps.size) : 1.f);
    gl::ActiveTexture(GL_TEXTURE0 + 1);
    gl::BindTexture(GL_TEXTURE_CUBE_MAP, b.maps.color);
    gl::ActiveTexture(GL_TEXTURE0 + 2);
    gl::BindTexture(GL_TEXTURE_CUBE_MAP, b.maps.relief);
    gl::Uniform1i(U("u_sun"), b.sun ? 1 : 0);
    gl::Uniform3f(U("u_light"), b.light[0], b.light[1], b.light[2]);
    gl::Uniform1f(U("u_strength"), b.light_strength);
    gl::Uniform1f(U("u_ambient"), b.ambient);
    gl::Uniform1f(U("u_fcoef"), fcoef);
    gl::Uniform1i(U("u_fog"), fog.on ? 1 : 0);
    gl::Uniform1f(U("u_fog_far"), fog.far);
    gl::Uniform3f(U("u_glow"), b.glow[0], b.glow[1], b.glow[2]);
    gl::Uniform1f(U("u_glow_r"), b.glow_radius);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, b.tex);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STREAM_DRAW);
    gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl::BindVertexArray(0);
}

void BodySpheres::draw_ring(const Body& b, const std::array<float, 16>& face, const std::array<float, 16>& proj, float fcoef, const Fog& fog) {
    const auto& n = b.pole;
    if (!b.made || b.look.ring_out <= 0) return;
    // two directions in the ring plane
    const std::array<float, 3> ref = std::abs(n[0]) < 0.8f ? std::array<float, 3>{1, 0, 0} : std::array<float, 3>{0, 1, 0};
    std::array<float, 3> e1{ref[1] * n[2] - ref[2] * n[1], ref[2] * n[0] - ref[0] * n[2], ref[0] * n[1] - ref[1] * n[0]};
    const float l1 = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
    for (auto& x : e1) x /= l1;
    const std::array<float, 3> e2{n[1] * e1[2] - n[2] * e1[1], n[2] * e1[0] - n[0] * e1[2], n[0] * e1[1] - n[1] * e1[0]};
    float v[12];
    const float sx[4] = {-1, 1, -1, 1}, sy[4] = {-1, -1, 1, 1}, h = b.radius * b.look.ring_out * 1.02f;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 3; ++i) v[k * 3 + i] = b.center[size_t(i)] + h * (sx[k] * e1[size_t(i)] + sy[k] * e2[size_t(i)]);
    gl::UseProgram(ring_prog_);
    auto U = [&](const char* name) { return gl::location(ring_prog_, name); };
    gl::UniformMatrix4fv(U("u_face"), 1, GL_FALSE, face.data());
    gl::UniformMatrix4fv(U("u_proj"), 1, GL_FALSE, proj.data());
    gl::Uniform3f(U("u_c"), b.center[0], b.center[1], b.center[2]);
    gl::Uniform1f(U("u_r"), b.radius);
    gl::Uniform3f(U("u_axis"), n[0], n[1], n[2]);
    gl::Uniform3f(U("u_light"), b.light[0], b.light[1], b.light[2]);
    gl::UniformMatrix3fv(U("u_local"), 1, GL_FALSE, b.eye_to_local.data());
    gl::Uniform3f(U("u_shine"), b.look.air[0], b.look.air[1], b.look.air[2]);
    gl::Uniform3f(U("u_color"), b.look.ring_color[0], b.look.ring_color[1], b.look.ring_color[2]);
    gl::Uniform4f(U("u_ring"), b.look.ring_in, b.look.ring_out, b.look.ring_density, b.look.seed[0]);
    gl::Uniform1f(U("u_strength"), b.light_strength);
    gl::Uniform1f(U("u_fcoef"), fcoef);
    gl::Uniform1i(U("u_fog"), fog.on ? 1 : 0);
    gl::Uniform1f(U("u_fog_far"), fog.far);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl::BufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STREAM_DRAW);
    gl::DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl::BindVertexArray(0);
}

} // namespace sfa::remaster
