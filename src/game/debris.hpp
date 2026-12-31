#pragma once
// Flying debris pieces2 (blowup 0x529ca2–0x529ee8): start 0x52a340, tick of the object list 0x468880 → 0x57d260, end 0x468720.
#include "formats/lwo.hpp"
#include "game/shipmodel.hpp"

#include <array>
#include <functional>
#include <vector>

namespace sfa::game {

struct DebrisPiece {
    formats::Lwo mesh;                                 // points +0x1c (file · scale)
    std::array<double, 3> centre{};                    // mean of the points +0xd4 (0x57c240) = pivot +0x38 (0x52a680)
    float radius = 0;                                  // +0x30 (0x57c430)
    std::array<double, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};    // +0x68 after 0x52a610 (world)
    std::array<double, 9> spin{1, 0, 0, 0, 1, 0, 0, 0, 1};   // Rz·Ry·Rx of the one-off angles (0x57cf40, steps 0 afterwards)
    std::array<double, 3> pos{}, vel{};                // +0xbc world, +0xa4 units/s
    int life_ms = 0;                                   // +0x100
};

// 0x52a340 for a loaded piece. obj = node of the scene object (position, rotation; the pivot is replaced by the mean of the points),
// parents = parents (+0xc) up to the root: scene objects, scene node, ship node. ship_vel = R_ship · (+0xb0) + (+0xa4).
// rnd = 0x454090 (0..0x7fff), five draws in this order: speed, angle z, y, x, lifetime.
DebrisPiece launch_debris(formats::Lwo mesh, const PartNode& obj, const std::vector<PartNode>& parents,
                          const std::array<double, 3>& ship_vel, const std::function<int()>& rnd);

// Tick 0x468880: lifetime > 0 → −= frame time, below 0 → 0 (0x4688a0); node tick 0x57d260: position += v · frame time / 1000.
// (0x57d27b → 0x57d070 → 0x57b4e0 every 100 ticks is an empty ret function in the original.)
void debris_step(DebrisPiece& d, int frame_ms);

// Drawing position (0x586270 with +0x44 = rot · spin, pivot = centre): world = rot·spin·(p − centre) + pos.
std::array<double, 9> debris_draw_rot(const DebrisPiece& d);
std::array<double, 3> debris_draw_pos(const DebrisPiece& d);

// End 0x468720 at lifetime 0: one draw; < 0xfff → explosion at the position (size 1, kind 0, sound kind 6, 0x468859). Then gone.
inline constexpr int kDebrisExplodeBelow = 0xfff;

}  // namespace sfa::game
