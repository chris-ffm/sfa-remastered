#pragma once
// Edge picture of a ship (TextRun::kWire) at screen resolution: per edge a smoothed stroke with round ends
#include "gl.hpp"
#include "engine/text_layer.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace sfa::remaster {

class WireRenderer {
public:
    bool init(std::string& err);
    void set_palette(bool on);   // palette23.hpp
    // place: original point → program window 0..1 (origin, scale); scale: pixels per original point; number as SymbolRenderer::Place; warp: gl_matrix (console_view.hpp)
    void draw(const engine::TextRun& run, const std::array<float, 4>& place, float scale, float number, const std::array<float, 9>& warp, const std::function<float(formats::Rgb, int)>& level);
    GLuint program() const { return prog_; }
private:
    GLuint prog_ = 0, vao_ = 0, vbo_ = 0;
    std::vector<float> verts_;
};

} // namespace sfa::remaster
