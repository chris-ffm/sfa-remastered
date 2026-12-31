#pragma once
// Chase view and target zoom of the alternative display: the camera position it gives the engine each frame, and the settings of the console command "chase".
#include "game/flight.hpp"

namespace sfa::engine {

// camera of the full screen HUD in another place (display only): the engine computes target frame, marks and crosshair with it.
struct ExternalView {
    game::Vec3 pos{};
    game::Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};   // columns right, up, ahead
    bool own = false;         // own ship in the picture
    bool clear_low = false;   // room for the ship at the bottom: speed display and menu move up
    bool aimed = false;       // the picture centre lies where a manually aimed shot goes (crosshair); false for the target zoom
};

// Camera moves of the remaster by console "shot NAME" (camera_shots.hpp), in the order of its table.
inline constexpr const char* kShotNames[] = {"sun", "dock", "farewell", "nebula", "tos", "tng", "flyby", "above"};

// For calibration: "chase" shows the values, "chase size 90" sets and saves (options.cfg, remaster_chase_…).
struct ChaseTuning { const char* name; double value, lo, hi; const char* what; };
inline constexpr ChaseTuning kChaseTuning[] = {
    {"size", 85, 20, 300, "ship diameter in % of the picture height"},
    {"low", 91, 0, 150, "ship centre in % of the picture height from the top"},
    {"tilt", 5, -30, 60, "the camera looks down by this many degrees"},
    {"turn", 10, 0, 45, "the bow leads a course change by at most this many degrees"},
    {"bank", 15, 0, 45, "the ship banks into the turn by at most this many degrees"},
    {"zoom", 75, 10, 200, "target diameter when zoomed in % of the picture height"},
};

} // namespace sfa::engine
