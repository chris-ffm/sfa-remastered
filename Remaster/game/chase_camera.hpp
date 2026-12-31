#pragma once
// Chase view (Shift+F3) and target zoom (Y) of the full screen HUD: computes the camera position for Engine::set_external_view every frame.
// Picture only: the camera is fixed to the ship so that crosshairs and course are right; only the drawn model turns and leans ahead.
#include "engine/chase_view.hpp"

#include <cstdint>
#include <optional>

namespace sfa::remaster {

class ChaseCamera {
public:
    static constexpr uint32_t kPull = 900, kFly = 1100;   // ms: out of the ship, to the target
    struct Setup { double size = 85, low = 91, tilt = 5, turn = 10, bank = 15, zoom = 75; };   // engine::kChaseTuning
    struct Target { int id = -1; game::Vec3 pos{}; double radius = 0; };
    struct Frame {
        bool active = false;                    // full screen HUD in the picture
        bool hold = false;                      // travel through the main viewer still running
        game::Vec3 pos{};                       // cockpit camera (Engine::cockpit_axes)
        game::Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
        game::Vec3 ang{}, max_ang{};            // turn rate of the ship and its limit
        double radius = 0;
        std::optional<Target> target;
        std::optional<double> aim;              // manual aiming: distance at which a shot straight ahead has to pass the picture centre
    };
    void set_chase(bool on) { chase_ = on; }
    void start_outside() { chase_ = outside_ = true; }   // from the bridge straight into the chase view, without the travel out of the hull
    bool chase() const { return chase_; }
    void set_zoom(bool on) { zoom_ = on; }   // on while the key is held
    bool zoom() const { return zoom_; }
    void update(const Setup& s, const Frame& f, uint32_t ms);

    std::optional<engine::ExternalView> view() const { return view_; }   // empty = camera in the ship
    const game::Mat3& lean() const { return lean_; }   // rotation of the drawn model in ship space
    float glow() const { return glow_; }   // blue glow when passing through the hull 0–1
    float blur() const { return blur_; }   // blur of the travel 0–1
    float hud() const { return hud_; }     // opacity of the displays

private:
    bool chase_ = false, zoom_ = false, was_active_ = false, outside_ = false;
    uint32_t last_ = 0;
    double out_ = 0, near_ = 0;                // progress of the travels 0–1
    double aim_ = 0, aim_near_ = 0;            // share of the manual aiming 0–1, reciprocal of its distance
    double yaw_ = 0, pitch_ = 0, roll_ = 0;    // rad
    std::optional<Target> target_;
    std::optional<engine::ExternalView> view_;
    game::Mat3 lean_{1, 0, 0, 0, 1, 0, 0, 0, 1};
    float glow_ = 0, blur_ = 0, hud_ = 1;
};

} // namespace sfa::remaster
