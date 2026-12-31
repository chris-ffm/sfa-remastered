#pragma once
// Nebula: the displays of the full screen HUD flicker one by one (torn lines, short outages). Works on the finished picture: the difference between the frame with and
// without displays is what a display shows, so it can be shifted or left out without knowing its graphics.
#include "engine/text_layer.hpp"
#include "gl.hpp"
#include "screen2d.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sfa::remaster {

struct HudElement {
    engine::TextRun::Clip box;   // in original pixels of the layer
    uint32_t id = 0;             // the same from frame to frame
    bool vital = false;          // target marking and own ship: only very short disturbances
};
// graphics and texts lying close together form one display; the target marking always stands alone
std::vector<HudElement> hud_elements(const engine::TextLayer& layer);

struct Glitch { enum Kind { None, Torn, Out } kind = None; float amount = 0; };
Glitch glitch_at(uint32_t id, bool vital, uint32_t ms);   // depends on the clock only

class HudGlitch {
public:
    bool init(std::string& err);
    // scene and screen: the frame without and with displays (window size); area: place of the layer in the window
    void draw(const std::vector<HudElement>& elements, int layer_w, int layer_h, GLuint scene, GLuint screen, const Rect& area, uint32_t ms, int win_w, int win_h);

private:
    GLuint prog_ = 0, vao_ = 0;
};

} // namespace sfa::remaster
