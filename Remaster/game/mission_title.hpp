#pragma once
// Title at the start of a mission (Engine::mission_title) like the titles of Star Trek II: black, the name blue and large in the middle;
// then the black gives way to the fly by of the ship, the title stays a little longer.
#include "engine/engine.hpp"
#include "gl.hpp"
#include "screen2d.hpp"

#include <string>

namespace sfa::remaster {

class MissionTitle {
public:
    static constexpr uint32_t kBlack = 500, kReveal = 1000, kHold = 2500, kLeave = 400;   // ms: title only, fade in of the game, title from the start of the fade in, fade out
    bool init(std::string& err);
    void draw(const engine::Engine::MissionTitle& title, const Rect& area, int win_w, int win_h);   // area: 4:3 area of the game picture in the window
private:
    void rasterize(const std::string& text, const Rect& area);
    // own clock: after loading the mission the game clock jumps on by the loading time (about 1 s), the black would be over with that
    static constexpr uint32_t kStep = 100, kNone = ~0u;   // ms: longest step per frame; last_ without a title
    uint32_t last_ = kNone, shown_ = 0;
    std::string text_;                 // rasterised text
    int height_ = 0, w_ = 0, h_ = 0;   // height of the area for which it applies; size of the texture
    GLuint prog_ = 0, vao_ = 0, tex_ = 0;
};

} // namespace sfa::remaster
