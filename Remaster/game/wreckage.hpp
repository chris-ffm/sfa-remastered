#pragma once
// Ship destruction in the remaster, display only: which parts of a model are missing and how a ship breaks into wreck parts. Hits,
// damage and the randomness of the game stay untouched. Without OpenGL; fracture edges and embers are drawn by the ship shader (space_renderer.cpp).
#include "formats/lwo.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace sfa::remaster {

using Point = std::array<float, 3>;

// foreign model after the loss of parts: per point (in the space of the original) whether there is still ship. whole = undamaged original, now = with
// split off parts (empty polygons) and their attached replacement pieces. > 0 = still there, < 0 = torn away, near 0 = fracture edge; in ship lengths
std::vector<float> remaining(const std::vector<Point>& points, const formats::Lwo& whole, const formats::Lwo& now);

// closest point on a triangle list (per vertex stride values, the first three the position); rest: value per vertex, triangles with a value < 0 do not count (−1 = none)
Point nearest(const Point& p, const std::vector<float>& verts, size_t stride, int rest = -1);

// one wreck part: everything that is closer to its core than to the other cores
struct Chunk {
    Point core{};             // in the space of the mesh
    Point drift{};            // space, units per second
    Point axis{0, 1, 0};      // axis of rotation (world)
    float spin = 0;           // radians per second
    float seconds = 6;        // until burnt out
};
constexpr int kMaxChunks = 12;

// splits a ship into at most count parts: cores on its vertices, as far apart as possible. to_world = rotation and size mesh → world (column wise, 3 × 3),
// radius = half the ship length in the world, velocity = speed of the ship. Same seed, same result
std::vector<Chunk> break_up(const std::vector<Point>& vertices, const std::array<float, 9>& to_world, float radius, const Point& velocity, uint32_t seed,
                            int count = kMaxChunks);

} // namespace sfa::remaster
