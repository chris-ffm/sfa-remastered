#pragma once
// Weapons and explosions of the remaster rendering: translates the state of the game (Engine::remaster_view) for the independent module weaponfx,
// which draws them. Position, colour and duration come from the game, only the appearance is new.
#include "engine/engine.hpp"
#include "weaponfx.hpp"

#include <functional>
#include <string>

namespace sfa::remaster {

// Strength 0–1 of a standing phaser beam. A hit holds on to its target until the beam has faded, no matter how far the target or the shooter turn
// away; without a hit it breaks off when the shooter turns the bank away (turned: degrees from the direction of fire). If the hit ship is
// no longer in the picture (destroyed, cloaked, at warp), the beam ends at once instead of standing in empty space.
float shot_strength(const weaponfx::Weapon& w, double since, double turned, bool hit, bool target_shown);

class Effects {
public:
    bool init(std::string& err);
    bool reload(std::string& err) { return renderer_.reload(err); }   // after weaponfx::load_dir
    using Vec = weaponfx::Vec3;
    // once per frame: bring the effects of system into the camera frame (x right, y up, −z forward)
    void collect(const engine::Engine& game, const engine::Engine::RemasterView& v, const std::string& system, bool own_seen, const game::Mat3& lean,
                 const std::function<Vec(const game::Vec3&)>& to_cam);
    void draw(const weaponfx::View& view) { renderer_.draw(view); }   // per pass, face/proj as the models

private:
    weaponfx::Renderer renderer_;
};

} // namespace sfa::remaster
