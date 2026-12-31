#pragma once
// Room light of the bridge: green dims slightly, yellow clearly, red strongly and switches on red alarm lamps that calmly fluctuate by a fifth
// (one swing per cycle of the alarm display alert_panel, 2 s). In the dimmed room screens and keys also cast their light onto console
// and crew; they themselves dim only a little with it (in_room in palette23.hpp).
#include "engine/engine.hpp"

#include <array>
#include <string>
#include <vector>

namespace sfa::remaster {

struct Lamp {   // light source: glowing area x0, y0, x1, y1 in original points, height points in front of the picture; half strength at reach points
    std::array<float, 4> box;
    float height, reach;
    std::array<float, 3> color;
    bool operator==(const Lamp&) const = default;
};

struct Ambience {
    float room = 1;    // room light, 1 = unchanged (then also no lamps)
    float tone = 0, tone_red = 0;                // displays: dimming (0 to 1) and red shimmer
    std::vector<Lamp> lamps;                     // at most 8
    std::vector<std::array<float, 4>> screens;   // screens x0, y0, x1, y1: glow themselves, at most 4
    float pillow = 0;  // screen edges curved inwards (main viewer), points in the middle of the sides
    bool film = false; // film of the bridge: recognise coloured displays by the hue, since the crew sits in front of them
    bool operator==(const Ambience&) const = default;
};

class AlertLight {
public:
    Ambience update(const engine::Engine& game, const formats::Rgba& frame, float strength);   // frame: current picture
private:
    double room_ = 1, red_ = 0;   // soft transitions on a change of level
    uint32_t last_ = 0;
    bool shown_ = false;
    std::array<double, 3> viewer_{};   // mean colour of the main viewer, smoothed
};

// picture of the bridge (Engine::shown_picture)
enum class BridgeShot { None, Viewer, Science, Comm, Engineering, Captain };
BridgeShot bridge_shot(const std::string& picture);

double alert_pulse(uint32_t ms);   // 0.8 to 1, one swing per cycle of the alarm display, peak with its lighting up

} // namespace sfa::remaster
