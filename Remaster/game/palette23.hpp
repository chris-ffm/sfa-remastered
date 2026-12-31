#pragma once
// Colours of the 23rd century for stations and menus: maps the display colours of the original onto the nearest ones of the palette from
// the film era style (approved 2026-12-26; yellow → gold instead of cream, dark blue → steel instead of dusk). Support colours per hue, smooth in
// between, so that gradients, brightening and fades stay continuous; grey and white stay. palette = 0: off.
namespace sfa::remaster {
inline constexpr const char* kPalette = R"(
uniform float palette;
vec3 hex(int v) { return vec3(float(v >> 16), float((v >> 8) & 255), float(v & 255)) / 255.0; }
vec3 hue_color(int i, float v) {   // support colour i at brightness v
    if (i == 0 || i == 8) return v < 0.6 ? hex(0x950b1d) * v / 0.6 : mix(hex(0x950b1d), hex(0xe4354a), (v - 0.6) / 0.4);          // garnet, rose
    if (i < 3) return hex(0xdea808) * v;                                                                                         // gold
    if (i == 3) return v < 0.53 ? hex(0x009933) * v / 0.53 : mix(hex(0x009933), hex(0x00d736), min((v - 0.53) / 0.22, 1.0));       // leaf, signal
    if (i == 4) return hex(0x89e5ff) * v;                                                                                        // pale
    if (i == 5) return hex(0x78b8f8) * v / 0.95;                                                                                 // light
    if (i == 6) return v < 0.6 ? hex(0x4876bb) * v / 0.6 : v < 0.94 ? mix(hex(0x4876bb), hex(0x307bfb), (v - 0.6) / 0.34) : hex(0x307bfb) * v / 0.94;   // steel, blue
    return hex(0x0036ff) * v / 0.98;                                                                                             // royal
}
float hue_weight(vec3 c) { float v = max(c.r, max(c.g, c.b)); return v <= 0.0 ? 0.0 : smoothstep(0.3, 0.5, (v - min(c.r, min(c.g, c.b))) / v); }
vec3 ui23(vec3 c) {
    float v = max(c.r, max(c.g, c.b)), d = v - min(c.r, min(c.g, c.b));
    if (palette <= 0.0 || d <= 0.0) return c;
    float h = 60.0 * (v == c.r ? mod((c.g - c.b) / d, 6.0) : v == c.g ? (c.b - c.r) / d + 2.0 : (c.r - c.g) / d + 4.0);
    const float stop[9] = float[9](0.0, 44.0, 60.0, 120.0, 180.0, 197.0, 219.0, 240.0, 360.0);
    int i = 0;
    while (i < 7 && h >= stop[i + 1]) ++i;
    vec3 n = mix(hue_color(i, v), hue_color(i + 1, v), (h - stop[i]) / (stop[i + 1] - stop[i]));
    return mix(c, mix(vec3(v), n, min(d / v / 0.78, 1.0)), hue_weight(c));   // pale tones (pressed buttons) stay pale
}
uniform vec2 alert_tone;   // alarm light (alert_light.hpp) on the displays: dimming and red shimmer, 0 = off
vec3 in_room(vec3 c) { return min(c * mix(vec3(1.0), vec3(0.82, 0.6, 0.68), alert_tone.x) + vec3(0.22, 0.02, 0.0) * alert_tone.y * dot(c, vec3(0.3, 0.6, 0.1)), 1.0); }
)";
} // namespace sfa::remaster
