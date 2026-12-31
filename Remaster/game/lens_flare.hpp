#pragma once
// Lens flare as with a film camera with an anamorphic lens: horizontal streak of light, delicate rays and a few pale spots on
// the axis through the picture centre. Goes into the picture after the tone curve and disappears where something stands in front of the light source (checked on the picture itself).
#include "gl.hpp"

#include <array>
#include <string>
#include <vector>

namespace sfa::remaster {

class LensFlare {
public:
    struct Source {
        std::array<float, 2> at{};              // picture centre = 0, edge = ±1 (y up)
        std::array<float, 3> color{1, 1, 1};    // display values, brightest component 1
        float radius = 0;                       // radius of the light source in half picture heights
        float strength = 1;
        bool ghosts = false;                    // rays and spots, otherwise only the streak
    };
    bool init(std::string& err);
    // onto the bound target; scene: the picture in linear light (brighter than 1 = glows), ramp: fades of the game
    void draw(const std::vector<Source>& sources, GLuint scene, GLuint ramp, float aspect);

private:
    GLuint prog_ = 0, vao_ = 0;
};

} // namespace sfa::remaster
