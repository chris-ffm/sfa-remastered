#pragma once
// Render target of the space view: linear light in floating point with antialiasing (MSAA 4×), then bloom around everything that is brighter
// than 1, tone curve and the fades of the game (Engine::display_ramp).
#include "formats/image.hpp"
#include "gl.hpp"
#include "lens_flare.hpp"

#include <array>
#include <string>
#include <vector>

namespace sfa::remaster {

class SceneTarget {
public:
    bool init(std::string& err);
    void set_quality(int samples, float glow);   // antialiasing (0, 2, 4) and strength of the bloom (1 = default, 0 = off)
    void resize(int w, int h);
    void begin();   // bind and clear
    // picture into the window area (x, y, w, h as glViewport); ramp: 64 × 1 gradient of the fades; flares: lens flares
    void present(const std::array<int, 4>& viewport, const formats::Rgba& ramp, const std::vector<LensFlare::Source>& flares = {});

private:
    struct Level { GLuint tex = 0, fbo = 0; int w = 0, h = 0; };
    GLuint down_ = 0, up_ = 0, final_ = 0, vao_ = 0, ramp_tex_ = 0;
    GLuint ms_fbo_ = 0, ms_color_ = 0, ms_depth_ = 0;
    LensFlare flare_;
    std::vector<Level> levels_;   // 0 = full resolution, then halved each time
    int w_ = 0, h_ = 0, samples_ = 4;
    float glow_ = 1;
};

} // namespace sfa::remaster
