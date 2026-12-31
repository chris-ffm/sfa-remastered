#pragma once
// Screens of the double console on the bridge (sim.gfx): the original puts its displays as rectangles onto the painted fields that narrow towards the
// top. Here every field gets the projection from its rectangle onto the painted trapezoid. The side edges are best fit lines through the borders
// of the dark areas (residual below 0.3 points); radar and the small fields lie in one plane, the speed field stands steeper.
#include "engine/text_layer.hpp"

#include <array>
#include <vector>

namespace sfa::remaster {

struct ConsoleScreen {
    std::array<double, 4> flat;      // rectangle of the display: x0, y0, x1, y1 (original points)
    std::array<double, 4> edges;     // painted trapezoid: top left, top right, bottom left, bottom right (x; top and bottom as flat)
};
inline constexpr std::array<ConsoleScreen, 4> kConsoleScreens{{
    {{214, 357.5, 426, 469}, {227.1, 411.9, 215.5, 423.2}},    // radar or damage display; 2 points of air to the edge
    {{228, 325, 284, 354}, {229.6, 284, 227.5, 284}},          // Torpedos
    {{355, 325, 410.5, 354}, {355, 407.8, 355, 410.9}},        // Alarm
    {{272.8, 247, 368, 270}, {273.9, 367, 271.8, 369.1}},      // Tempo
}};

// 3 × 3, row by row: point (x, y, 1) → (X·w, Y·w, w)
using Projection = std::array<double, 9>;
inline constexpr Projection kFlat{1, 0, 0, 0, 1, 0, 0, 0, 1};
Projection console_projection(const ConsoleScreen& s);
Projection inverse(const Projection& m);
std::array<double, 2> project(const Projection& m, double x, double y);

// does the picture show the double console? The mark of recognition is the alarm lamp of SIM.SDF
bool console_visible(const engine::TextLayer& layer);
// field in which the display lies completely, or nullptr
const ConsoleScreen* console_screen(const engine::TextRun& run);

// for vertex shaders: position p in original points → screen; place as in TextRenderer
inline constexpr const char* kConsoleGlsl = R"(
uniform mat3 warp;
vec4 console_place(vec2 p, vec4 place) {
    vec3 q = warp * vec3(p, 1.0);
    vec2 w = place.xy * q.z + q.xy * place.zw;
    return vec4(w.x * 2.0 - q.z, q.z - w.y * 2.0, 0.0, q.z);
})";
std::array<float, 9> gl_matrix(const Projection& m);   // column wise

} // namespace sfa::remaster
