#pragma once
// Light of the warp jump: soft streaks of light, for the stars passing by in warp and for ships that jump. In the original a departing
// ship drags three transparent copies of itself (0x524180); here its lights and its hull draw out into streaks that stay behind for a
// moment and then catch up with the ship, modelled on the films. Picture only, length and duration are design choices of the remaster.
#include "formats/lwo.hpp"
#include "game/flight.hpp"
#include "gl.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace sfa::remaster {

// path of a ship over the last moments (engine clock)
class WarpTrail {
public:
    static constexpr uint32_t kKeep = 900;   // ms until the end of a streak follows the ship
    void add(uint32_t ms, const game::Vec3& pos, const std::string& system);   // other system or clock turned back: starts afresh
    game::Vec3 tail(uint32_t ms) const;      // where the ship was kKeep ago, at the earliest the first known place
    bool rests_at(const game::Vec3& pos, const std::string& system) const { return !path_.empty() && system == system_ && pos == path_.back().pos; }
private:
    struct At { uint32_t ms; game::Vec3 pos; };
    std::deque<At> path_;
    std::string system_;
};

// evenly spread points on the hull (by area, always the same ones), in the space of the mesh
std::vector<std::array<float, 3>> hull_points(const formats::Lwo& mesh, size_t count);

// soft ribbons: light only, brightest along the middle
class StreakRenderer {
public:
    using V3 = std::array<float, 3>;
    bool init(std::string& err);
    void clear() { verts_.clear(); }
    void quad(const V3& a0, const V3& a1, const V3& ca, const V3& b0, const V3& b1, const V3& cb);   // edges at both ends, colours linear
    // straight streak in the camera frame (−z forward), always turned to the camera; half width in world units, pixel = tangent of one pixel
    void line(const V3& a, const V3& ca, const V3& b, const V3& cb, float half, float pixel);
    void draw(const std::array<float, 16>& face, const std::array<float, 16>& proj, float fcoef);
private:
    std::vector<float> verts_;   // position 3, colour 3, side 1
    GLuint prog_ = 0, vao_ = 0, vbo_ = 0;
};

} // namespace sfa::remaster
