#pragma once
// Console backlighting for the shaders of shapes, symbols and font: the displays are printed film on acrylic glass, behind it sit a few lamps at
// unequal distances and of unequal strength. The print colours stay flat, the light depends only on the place on the console (original points) and
// lies between about 0.95 and 1.6 (on average a good 1.2), so that the console does not look darker than in the original. backlight = 0: off, otherwise number of the console (different lamp distribution);
// backlight_gain: strength of the light, 1 = as described, 0 = flat print colours.
#include "gl.hpp"

#include <vector>

namespace sfa::remaster {
inline constexpr int kBacklightW = 320, kBacklightH = 240, kBacklightUnit = 6;
// The light only depends on the place, so it is computed once per console into a picture (one value per 2 × 2 original points, it is soft) instead of for every pixel
std::vector<float> backlight_picture(int number);
void backlight_program(GLuint program);   // after linking a shader with kBacklight: which texture unit holds the picture
void bind_backlight(float number);        // before drawing with it

inline constexpr const char* kBacklightMap = R"(
uniform float backlight, backlight_gain;
uniform sampler2D backlight_map;   // backlight_picture
float chance(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031 + backlight * 0.137); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float console_light(vec2 p) { return texture(backlight_map, p / vec2(640.0, 480.0)).r; }
)";
// the same light computed per pixel, for the symbols: with the picture their colours turned black in places on the Mac (Apple M3)
inline constexpr const char* kBacklightDirect = R"(
uniform float backlight, backlight_gain;
float chance(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031 + backlight * 0.137); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float grain(vec2 p) {
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(chance(i), chance(i + vec2(1, 0)), f.x), mix(chance(i + vec2(0, 1)), chance(i + vec2(1, 1)), f.x), f.y);
}
float console_light(vec2 p) {
    const vec2 grid = vec2(118.0, 92.0);
    float lamps = 0.0;
    for (int n = 0; n < 9; ++n) {
        vec2 id = floor(p / grid) + vec2(n % 3 - 1, n / 3 - 1);
        vec2 lamp = (id + 0.5 + 0.6 * (vec2(chance(id), chance(id + 17.0)) - 0.5)) * grid;
        vec2 d = (p - lamp) / vec2(74.0, 58.0);
        lamps += (0.7 + 0.6 * chance(id + 41.0)) * exp(-dot(d, d));
    }
    float film = grain(p / 61.0) + 0.6 * grain(p / 19.0) - 0.8;   // unevenly thick print
    float light = 0.62 + 0.52 * lamps + 0.14 * film;
    return light;
}
)";
// after one of the two
inline constexpr const char* kBacklight = R"(
vec3 backlit(vec3 c, vec2 p) {
    if (backlight <= 0.0 || backlight_gain <= 0.0) return c;
    float light = console_light(p);
    c *= backlight_gain == 1.0 ? light : max(1.0 + (light - 1.0) * backlight_gain, 0.15);
    float top = max(max(c.r, max(c.g, c.b)), 1.0);                // too bright: keep the hue (orange stays orange), a little towards white
    return mix(c / top, vec3(1.0), 0.45 * (top - 1.0));
}
)";
} // namespace sfa::remaster
