#pragma once
// Ship plan of the damage displays (TextRun::kPlan): grid and shield band from the rounded model instead of the bitmaps ships/<ID>/damage/*.pcx.
// View direction, position and size come per ship from the comparison with the base picture (most from above, stations from the side).
#include "gl.hpp"
#include "engine/text_layer.hpp"

#include <array>
#include <functional>
#include <map>
#include <string>

namespace sfa::remaster {

class PlanRenderer {
public:
    bool init(std::string& err);
    // place, scale, number and level as WireRenderer::draw; tone: alarm light (in_room); warp: gl_matrix (console_view.hpp)
    void draw(const engine::TextRun& run, const std::array<float, 4>& place, float scale, float number, const float (&tone)[2], const std::array<float, 9>& warp, const std::function<float(formats::Rgb, int)>& level);
    // ship symbol (TextRun::kShip): grid in a fixed oblique view, bow to the top right; centre at 0, longer side 1; hull: black stripes of height stripe under the grid
    struct Symbol { std::vector<render::OutlineEdge> hull, lines; float stripe = 0; };
    const Symbol& symbol(const engine::ShipInst& ship);
    void set_year(int year) { dots_ = year < 2288; }   // Settings::year
private:
    // slot: place per shield in the band or bottom left
    struct Drawing { GLuint lines = 0, field = 0, dots = 0; GLsizei count = 0, dot_count = 0, dot_verts = 0; std::array<float, 4> box{}; std::array<int, 6> slot{}; std::array<float, 2> zoom{1, 1}; };   // box: centre and half axes of the outline, pixels of the base picture; zoom: scale of the display, negative = mirrored
    const Drawing& drawing(const engine::TextRun::Plan& plan);
    std::map<std::string, Drawing> cache_;
    std::map<std::string, Symbol> symbols_;
    bool dots_ = true;
    GLuint line_prog_ = 0, shield_prog_ = 0, dot_prog_ = 0, line_vao_ = 0, quad_vao_ = 0, dot_vao_ = 0, quad_ = 0;
};

} // namespace sfa::remaster
