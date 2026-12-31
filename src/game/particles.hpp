#pragma once
// Particles (list 0x6030e4, creation 0x470210, tick 0x4703d0, drawing 0x4700d0) and particle sources (list 0x6030e8, creation 0x470300,
// tick 0x4704e0). The only source in the game: replacement parts from pieces1 with the surfaces ParticleStart/ParticleDir (0x52a6c0 → 0x411540).
#include "game/shipmodel.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

struct Particle {
    std::array<float, 3> pos{}, vel{};   // +0, +0xc (units/s); node +0x2c/+0x30 are always 0 for source particles → world space
    uint8_t color = 0;                   // +0x20, row of table 1
    float size = 0, size_rate = 0;       // +0x24 (< 2.0), +0x28 per second
    int life_ms = 0, age_ms = 0;         // +0x18, +0x1c
    std::string system;                  // port: system of the source
};

struct ParticleEmitter {
    std::array<float, 3> pos{}, dir{}, unit{};   // +0 position in part space, +0xc direction (length 5), +0x18 normalised
    float rate = 0, spread = 0, acc = 0;         // +0x24 particles/s, +0x28 scatter angle, +0x2c remainder
    float size = 0, size_rate = 0;               // +0x44, +0x48
    int life_ms = 0;                             // +0x30
    std::array<uint8_t, 8> colors{};             // +0x3c table, +0x40 count 8
    bool on = false;                             // +0x4c bit 0: never set (heap leftover; gdb 2026-11-30 at 0x4703b6: 0x00000000); 0x4702c0 switches
    int ship = -1, part = -1;                    // +0x38 ship node (ship+0xfc), +0x34 part node (port: part index)
    std::vector<PartNode> chain;                 // part node and parents (+0xc) up to before the ship node
};

struct ParticleSystem {
    std::vector<Particle> particles;        // newest first (head insertion)
    std::vector<ParticleEmitter> emitters;  // newest first
};

// 0x52a6c0 → 0x411540 → 0x470300: start/dir_point = first corner of the surfaces ParticleStart/ParticleDir in part space.
// direction = normalised(dir_point − start) · 5; rate 10, scatter 0x3f060a92 (30°), size 2.0, change −0.375, 4000 ms, table 0x5eed70.
ParticleEmitter make_piece_emitter(const std::array<float, 3>& start, const std::array<float, 3>& dir_point, std::vector<PartNode> chain,
                                   int ship, int part);

// 0x4702c0(node, on): all sources with +0x38 or +0x34 = node; the port calls it with the ship (0x52b680 → 0x411580).
void set_ship_emitters(ParticleSystem& ps, int ship, bool on);
// 0x46ff40(node): remove sources with +0x38 or +0x34 = node. part < 0 → all of the ship (removal 0x412130 at the ship node).
void remove_emitters(ParticleSystem& ps, int ship, int part);

// 0x4703d0: first all particles (age, flight, size), then 0x4704e0 (new particles, not moved in the same tick).
// ship_vel(ship) = ship node +0xb0 (speed in ship space), ship_system(ship) = system. rnd = 0x454090.
void particles_step(ParticleSystem& ps, int dt_ms, const std::function<std::array<double, 3>(int)>& ship_vel,
                    const std::function<std::string(int)>& ship_system, const std::function<int()>& rnd);

// 0x4700d0: level = ftol(size · 65536) >> 9 for table 1 [colour · 256 + level] (0x5a6488)
int particle_shade(const Particle& p);
// 0x586aa0 fog level: t = 0x5869e0(z), level = ftol(((view+0x30 − t) · t + 1) · 65536) >> 9. Space fog (0x5869e0 values):
// room colour on → factor 1 → t = 0, level 128; otherwise near 2, far 80000, factor 0.5, view+0x30 = 0 → (1 − t²) · 128 behind the middle.
int particle_fog_level(double z, bool space_color);

}  // namespace sfa::game
