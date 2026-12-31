#pragma once
// Grid sphere of a celestial body in the target displays (TextRun::kGlobe) instead of the pictures SCInnPLT, SCInnSUN, RDRnnPLT and RDRnnSUN: circles of longitude and
// latitude and the outlines of the surface, computed per pixel. The outlines come from the generated surface of the planet (planet_surface.hpp) and thereby
// match what is seen outside: coasts, heights or cloud bands; suns get granules.
#include "engine/text_layer.hpp"
#include "gl.hpp"
#include "planet_surface.hpp"

#include <array>
#include <functional>
#include <string>

namespace sfa::remaster {

class GlobeRenderer {
public:
    bool init(std::string& err);
    void set_surface(const PlanetSurfaces::Maps& maps, PlanetLook::Kind kind) { maps_ = maps; kind_ = kind; }   // valid until the next frame
    // parameters as PlanRenderer::draw
    void draw(const engine::TextRun& run, const std::array<float, 4>& place, float scale, float number, const float (&tone)[2], const std::array<float, 9>& warp,
              const std::function<float(formats::Rgb, int)>& level);
private:
    PlanetSurfaces::Maps maps_;
    PlanetLook::Kind kind_ = PlanetLook::Rock;
    GLuint prog_ = 0, vao_ = 0;
};

} // namespace sfa::remaster
