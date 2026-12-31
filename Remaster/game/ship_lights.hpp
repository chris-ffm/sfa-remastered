#pragma once
// Ship light: glowing faces of a model (engines, nacelles, deflector) as light sources for the own hull and their brightness
// from speed, warp and damage. Pure computation without GL.
#include "formats/image.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace sfa::remaster {

enum class Drive { None, Impulse, Warp };
// which drive glows in this colour (linear): red and orange = impulse, blue and violet = warp, otherwise none (windows).
// The same rule is in the shader as drive() (space_renderer.cpp).
Drive drive_of(const std::array<float, 3>& lin);
float drive_glow(float brightest, bool drawn);   // factor on glow maps of the drives: raises dark colours so that they shine; drawn = original picture whose mask glows only fully or not at all

struct Emitter {
    std::array<float, 3> pos{}, normal{};   // in the space of the mesh
    std::array<float, 3> flux{};            // luminance (linear) · area
    float area = 0;
    Drive drive = Drive::None;
    size_t vertex = 0;                      // vertex of the brightest triangle: if it is missing after a hit, the light is missing
};
struct GlowPart {                           // a bundle of triangles with one material
    size_t first = 0, count = 0;            // corners
    const formats::Rgba* image = nullptr;   // alpha = glow strength (dark colours raised, drive_glow); nullptr = colour only
    std::array<float, 3> color{1, 1, 1};
    float lumi = 0;                         // self brightness of the whole face
    bool drawn = false;                     // Originalbild (drive_glow)
};
// verts: stride values per vertex, position 3, normal 3, u/v 2. At most limit sources, the strongest first
std::vector<Emitter> find_emitters(const std::vector<float>& verts, size_t stride, const std::vector<GlowPart>& parts, size_t limit);

struct ShipPower {                          // what the game knows about a ship
    float throttle = 0;                     // fraction of the top speed
    bool warp = false, disabled = false, dying = false;
    float impulse_health = 1, warp_health = 1;
};
struct Levels { float impulse = 0.75f, warp = 0.8f, windows = 1; };
Levels ease(const Levels& now, const ShipPower& p, float seconds);                             // without flicker, tracked sluggishly
Levels flicker(const Levels& l, const ShipPower& p, uint32_t now_ms, uint32_t seed);           // damaged: flickers, destroyed: dark

} // namespace sfa::remaster
