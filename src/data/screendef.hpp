#pragma once
// Screen description (*.SDF, text): background, 3D window, displays (radar, speed, weapons), regions.
#include <array>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::data {

struct Rect { int x = 0, y = 0, w = 0, h = 0; };

struct Interface {
    std::string name;                 // e.g. "main", "speedIndicator"
    int mask = 0;
    Rect rect;
    std::string gfx;                  // optional frame graphic
};

struct Widget {                       // radar/phaser/photon/speed/alert/... lines: type, display, mask, graphics
    std::string type, iface;
    int mask = 0;
    std::vector<std::string> gfx;
};

struct ScreenRegion {
    std::string name;
    std::vector<std::pair<int, int>> pts;
    std::string target, mdf;
    int sound = 0;
};

struct ScreenDef {
    std::string background;
    bool has_3d = false;
    Rect view3d;
    std::string view3d_border;
    std::vector<Interface> interfaces;
    std::vector<Widget> widgets;
    std::vector<ScreenRegion> regions;
    std::vector<std::string> other;   // anim, bridgeanim, … (raw lines)
};

ScreenDef parse_screendef(const std::string& text);

} // namespace sfa::data
