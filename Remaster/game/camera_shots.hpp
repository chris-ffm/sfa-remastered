#pragma once
// Camera moves around the player's ship modelled on famous shots of the films and series (Shift+F2, console "shot", warp). Picture only: every
// move is a table of places in ship space; the ship flies on as the game wants. Lengths are measured in ship lengths of the refitted
// Enterprise and follow the hull box of the ship shown, so that all playable ships fit into the picture.
#include "engine/chase_view.hpp"
#include "formats/lwo.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfa::remaster {

// height of the hull above and below every place of the deck plan: keeps the camera out of the ship
class HullField {
public:
    HullField() = default;
    explicit HullField(const formats::Lwo& mesh);
    game::Vec3 place(const game::Vec3& q) const;    // place in ship lengths → ship space
    double push(const game::Vec3& p) const;         // how far p has to go up (> 0) or down (< 0) to be clear of the hull
    double ship_length() const { return size_[2]; }
private:
    static constexpr int kCells = 48;
    game::Vec3 mid_{}, size_{1, 1, 1};              // hull box
    std::vector<std::array<float, 2>> cells_;       // lowest and highest point, low > high = nothing there
};

struct ShotKey {
    double t;            // s
    game::Vec3 at, look; // starboard, up, ahead in ship lengths from the centre of the hull box
    double roll = 0;     // degrees, clockwise tilt of the camera
    double face = 0;     // 0–1: how far the camera moves (same distance) to where the backdrop lies behind the ship
};
enum class Backdrop { None, Sun, SunAndPlanet, Station, Nebula };
inline bool needs_zone(Backdrop b) { return b == Backdrop::SunAndPlanet || b == Backdrop::Station; }   // only at certain places, shown on the radar
struct ShotZone { game::Vec3 pos{}; double radius = 0; bool contains(const game::Vec3& p) const; };
ShotZone station_zone(const game::Vec3& station, double radius);
ShotZone sunrise_zone(const game::Vec3& planet, double radius, const game::Vec3& sun);   // behind the planet, where the sun stands beside its edge
struct Shot {
    const char* name;
    Backdrop backdrop;
    double aside;        // degrees: the backdrop stands this far beside the ship
    std::vector<ShotKey> keys;
};
const std::vector<Shot>& camera_shots();            // in the order of engine::kShotNames
const Shot& warp_shot();                            // ride along until the jump, after Into Darkness

class ShotPath {
public:
    struct Pose { game::Vec3 pos{}; game::Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1}; };   // ship space
    ShotPath() = default;
    ShotPath(const Shot& shot, const HullField& hull, const std::optional<game::Vec3>& backdrop);   // backdrop: direction in ship space
    Pose at(double t, const std::optional<game::Vec3>& backdrop) const;
    double seconds() const { return shot_ ? shot_->keys.back().t : 0; }
private:
    static constexpr int kSteps = 120;
    Pose raw(double t, const std::optional<game::Vec3>& backdrop, double lift) const;
    const Shot* shot_ = nullptr;
    const HullField* hull_ = nullptr;
    std::vector<double> lift_;                      // smoothed push out of the hull along the time
};

class CameraShots {
public:
    static constexpr double kCut = .2;              // s: displays out and glow before the cut, and back after it
    struct Frame {
        bool active = false;                        // full screen HUD in the picture
        bool warp = false, jump = false;            // view from outside during the warp of the player; the ship leaves
        double turn = 0;                            // s until the jump, from the start of that view
        const formats::Lwo* mesh = nullptr;
        game::Vec3 pos{};
        game::Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
        std::array<std::optional<game::Vec3>, 5> backdrops{};   // direction in the world per Backdrop
        int alert = -1;                             // a change ends the shot, as does the start of a dialog and a hit
        bool dialog = false, hit = false;
    };
    // name of a shot, empty = the one of the zone the ship is in, otherwise and on repetition the next general one; second >= 0 holds the camera there. "" = started, otherwise the reason
    std::string start(const std::string& name, double second, const Frame& f, uint32_t ms);
    void stop();                                    // cut back, e.g. on a key
    bool running() const { return shot_ && time_ < path_.seconds(); }
    void update(const Frame& f, uint32_t ms);
    std::optional<engine::ExternalView> view() const { return view_; }   // empty = camera of the game
    float hud() const { return hud_; }
    float glow() const { return glow_; }

private:
    void update_warp(const Frame& f, double dt);
    std::optional<game::Vec3> backdrop(const Frame& f) const;
    const HullField& hull(const formats::Lwo& mesh);
    const Shot* shot_ = nullptr;
    HullField hull_;
    const formats::Lwo* hull_mesh_ = nullptr;
    size_t hull_points_ = 0;
    ShotPath path_;
    double time_ = 0, hold_ = -1;
    uint32_t last_ = 0;
    int next_ = 0, alert_ = -1;
    const Shot* zone_shot_ = nullptr;               // shot of the zone played last
    bool dialog_ = false;
    bool warp_ = false, away_ = false;              // ship leaves: the camera stays where it is in the world
    std::optional<engine::ExternalView> view_;
    float hud_ = 1, glow_ = 0;
};

} // namespace sfa::remaster
