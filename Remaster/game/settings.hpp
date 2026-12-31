#pragma once
// Settings of the remaster rendering (menu page REMASTER, engine::DisplayOption). A new setting needs a line in kOptions
// (settings.cpp), its name in engine::PortText and a field here. Strengths: 1 = default (100 %), 0 = off.
#include "engine/mainmenu.hpp"

#include <vector>

namespace sfa::remaster {

struct Settings {
    float filter = 1, console = 1, glow = 1, nebula = 1, milky_way = 1, alert = 1, film = 1;
    int samples = 4;       // antialiasing: 0, 2, 4
    bool rounded = true;   // rounded models
    bool foreign = true;   // assigned BC models (model_library.hpp) instead of the original models
    bool sounds = true;    // weapon sounds of the remaster or from a weapon package (weapon_sounds.hpp)
    bool side_banks = false;   // phaser points of the BC models including firing arc for the own ship (Engine::set_phaser_mounts)
    int year = 2285;       // simulator time: 2285 shields of HUD and tactical station as points (Star Trek II), 2288 as a glowing band (original film entsld.flc);
};

std::vector<engine::DisplayOption> default_options();
Settings settings_from(const std::vector<engine::DisplayOption>& options);

} // namespace sfa::remaster
