#include "render/light.hpp"

#include <cmath>

namespace sfa::render {

namespace {
float dot3(const LightVec& a, const LightVec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
LightVec sub3(const LightVec& a, const LightVec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float normalize3(LightVec& v) {   // 0x57ae10: normalises in place, yields the length
    const float len = std::sqrt(dot3(v, v));
    if (len != 0) for (float& c : v) c /= len;
    return len;
}
// Gloss (0x582238–0x5822b6 or 0x58239f–0x582421): h = (eye − point) + light direction (0x57ae90, eye vector not normalised),
// normalised; s = h·n, s^8·g is added for s > 0.
float add_specular(float d, const LightVec& p, const LightVec& n, const LightVec& eye, const LightVec& to_light, float g) {
    if (g == 0) return d;
    const LightVec e = sub3(eye, p);
    LightVec h{e[0] + to_light[0], e[1] + to_light[1], e[2] + to_light[2]};
    normalize3(h);
    const float s = dot3(n, h);
    if (!(s > 0)) return d;
    float s8 = s * s;
    s8 *= s8;
    s8 *= s8;
    return s8 * g + d;
}
float clamp_light(float v) {   // Clamping through the bit pattern: ≥ 2.0 → 1.99998 ([0x5a8398]), negative → 0
    if (v >= 2.0f) return 1.9999847f;
    if (v < 0) return 0;
    return v;
}
}

float surface_light(const LightSet& ls, const LightVec& p, const LightVec& n, const LightVec& eye, float k, float g, uint8_t* color) {
    float total = ls.ambient != 0 ? ls.ambient * k : 0;   // 0x582188–0x5821a0
    const bool colored = color && ls.t1 && ls.t2;
    uint8_t acc = 0;                                       // [0x660544]
    // level from the intensity: __ftol(v·65536) >> 9 (0x596b58, 0x5821a9 or 0x58248a)
    auto step = [](float v) { return size_t(int(v * 65536.0f) >> 9); };
    if (colored && ls.ambient != 0) acc = ls.t1[0 * 256 + step(ls.ambient)];   // 0x5821a4–0x5821b7, ambient colour [0x615544] = 0
    for (const Light& l : ls.lights) {
        if (!l.on) continue;
        float i;
        if (!l.point) {
            float d = dot3(l.dir, n);                     // 0x5821f0–0x582219, only d > 0
            if (!(d > 0)) continue;
            d *= k;
            if (ls.specular) d = add_specular(d, p, n, eye, l.dir, g);
            i = l.strength * d;                           // 0x5822be
        } else {
            LightVec v = sub3(l.pos, p);                  // 0x58230a–0x582333
            if (int(dot3(v, v)) > l.range * l.range) continue;
            const float len = normalize3(v);
            float d = dot3(v, n);                         // 0x582342–0x582380: |v| < range and d > 0
            if (!(float(l.range) > len) || !(d > 0)) continue;
            d *= k;
            if (ls.specular) d = add_specular(d, p, n, eye, v, g);
            i = l.strength * d * (float(l.range) / len - 1.0f);   // falloff 0x582429–0x582443
        }
        total += i;
        if (colored && l.color != 0)                       // 0x5822c5/0x582439: only lights with a colour byte
            acc = ls.t2[size_t(acc) * 256 + ls.t1[size_t(l.color) * 256 + step(clamp_light(i))]];   // 0x58247b–0x5824af
    }
    if (color) *color = acc;
    return clamp_light(total);                            // 0x5824bf–0x5824f5
}

} // namespace sfa::render
