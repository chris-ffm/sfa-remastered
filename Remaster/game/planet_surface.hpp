#pragma once
// Planet surfaces of the remaster: newly generated instead of from the 256 × 256 original pictures (decision 2026-12-28). The original picture only determines
// the type (earth, desert, gas giant, ice …) and the base colours, the name of the planet everything else. Every planet thereby looks different
// but always the same. The GPU computes every surface once into two cube textures, larger only when the planet becomes larger in the picture.
#include "gl.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>

namespace sfa::remaster {

struct PlanetLook {
    enum Kind { Rock = 0, Terra = 1, Gas = 2 };
    Kind kind = Rock;
    std::array<std::array<float, 3>, 4> color{};   // linear. Rock: light, dark, spots, cracks. Earth: green, dry, mountains, sea. Gas: four bands
    float sea = 0, ice = 0, clouds = 0;            // fraction of water, width of the polar caps, cloudiness (0 … 1)
    float craters = 0, cracks = 0, lava = 0;
    float bands = 0, storms = 0, churn = 1;        // gas giants: bands from pole to pole, swirls, turbulence of the edges
    float relief = 0;                              // strength of the heights
    std::array<float, 3> air{};                    // colour of the atmosphere, linear
    float air_depth = 0;                           // thickness in planet radii, 0 = none
    std::array<float, 3> seed{};                   // position in the noise field
    // ring in the equatorial plane (only some gas giants): inner and outer edge in planet radii (0 = none), colour linear, axis in world direction
    float ring_in = 0, ring_out = 0, ring_density = 0;
    std::array<float, 3> ring_color{}, pole{0, 1, 0};
};
// texture: number n of the original picture PLTXT<n> (1 … 18)
PlanetLook planet_look(int texture, const std::string& name);
// planet of the library: number n of the picture LIB<nn>PLT (1 … 38), name = topic. Without a ring
PlanetLook library_look(int picture, const std::string& name);

class PlanetSurfaces {
public:
    // color: colour (root of the linear value), alpha = water. relief: height, clouds, glow
    struct Maps { GLuint color = 0, relief = 0; int size = 0; };
    bool init(std::string& err);
    // diameter = diameter in the picture in pixels. Changes framebuffer and viewport: call before drawing the scene
    Maps get(const std::string& name, const PlanetLook& look, float diameter, uint64_t frame);

private:
    struct Surface { Maps ready, next; int face = 0; uint64_t used = 0; };
    void bake(const Maps& m, int face, const PlanetLook& look);
    static void release(Maps& m);
    std::map<std::string, Surface> surfaces_;
    GLuint prog_ = 0, vao_ = 0, fbo_ = 0;
};

} // namespace sfa::remaster
