#include "game/particles.hpp"
#include "test.hpp"

#include <bit>
#include <cmath>
#include <memory>

using namespace sfa;

namespace {
std::function<int()> seq(std::vector<int> v, std::shared_ptr<size_t> i = std::make_shared<size_t>(0)) {
    return [v, i] { return v[(*i)++]; };
}
bool near(double a, double b, double e = 1e-4) { return std::fabs(a - b) < e; }
auto no_vel = [](int) { return std::array<double, 3>{0, 0, 0}; };
auto sys = [](int) { return std::string("s1222"); };
}

TEST("Particle source 0x52a6c0/0x470300: direction length 5, unit vector, values from 0x411540, off until 0x4702c0") {
    const auto e = game::make_piece_emitter({1, 2, 3}, {1, 2, 13}, {}, 4, 7);
    CHECK(near(e.dir[2], 5) && near(e.dir[0], 0) && near(e.unit[2], 1));
    CHECK(e.rate == 10.f && e.size == 2.f && e.size_rate == -0.375f && e.life_ms == 4000 && near(e.spread, 0.5236));
    CHECK(e.colors[0] == 109 && e.colors[7] == 60 && !e.on && e.ship == 4 && e.part == 7);
    game::ParticleSystem ps;
    ps.emitters.push_back(e);
    int calls = 0;
    auto rnd = [&] { ++calls; return 0; };
    game::particles_step(ps, 1000, no_vel, sys, rnd);
    CHECK(ps.particles.empty() && calls == 0);   // cross check: off → nothing
    game::set_ship_emitters(ps, 5, true);
    CHECK(!ps.emitters[0].on);                   // other ship
    game::set_ship_emitters(ps, 4, true);
    game::particles_step(ps, 1000, no_vel, sys, rnd);
    CHECK(ps.particles.size() == 10 && calls == 30);   // 10/s · 1 s, three draws per particle
}

TEST("Source tick 0x4704e0: rest, direction without spread, ship travel, colour, position in ship space") {
    game::PartNode nd;
    nd.pos = {100, 0, 0};   // part node: shifted, no rotation
    auto e = game::make_piece_emitter({0, 0, 0}, {0, 0, 1}, {nd}, 0, 0);
    e.on = true;
    game::ParticleSystem ps;
    ps.emitters.push_back(e);
    // 50 ms · 10/s = 0.5 → no particle, rest stays
    game::particles_step(ps, 50, no_vel, sys, seq({}));
    CHECK(ps.particles.empty() && near(ps.emitters[0].acc, 0.5));
    // second tick: 1.0 → one particle; draws 16383/16384 ≈ middle → almost no spread, colour draw 2 → table[2] = 148
    auto vel = [](int) { return std::array<double, 3>{1, 2, 3}; };
    game::particles_step(ps, 50, vel, sys, seq({16383, 16383, 2}));
    CHECK(ps.particles.size() == 1 && near(ps.emitters[0].acc, 0));
    const auto& p = ps.particles[0];
    CHECK(near(p.pos[0], 100) && near(p.pos[2], 0));   // part node only, no ship node
    CHECK(near(p.vel[0], 1, 1e-3) && near(p.vel[1], 2, 1e-3) && near(p.vel[2], 8, 1e-3));
    CHECK(p.color == 148 && std::bit_cast<uint32_t>(p.size) == 0x3fffff80u && p.system == "s1222");   // 2.0 → capped (0x47025d)
    // cross check: spread draw 0 → tilted by −15° (axis perpendicular to z)
    game::particles_step(ps, 100, no_vel, sys, seq({0, 16383, 0}));
    const auto& q = ps.particles[0];
    CHECK(ps.particles.size() == 2 && near(std::hypot(q.vel[0], q.vel[1], q.vel[2]), 5, 1e-3) && near(q.vel[2], 5 * std::cos(0.2618), 1e-3));
    CHECK(q.color == 109);
}

TEST("Source tick 0x4704e0: perpendicular per axis, zero direction draws two numbers and creates nothing") {
    game::ParticleSystem ps;
    auto e = game::make_piece_emitter({0, 0, 0}, {0, 1, 0}, {}, 0, 0);   // u = (0,1,0) → perpendicular (1, −0, 0)
    e.on = true;
    e.rate = 1000;
    ps.emitters.push_back(e);
    game::particles_step(ps, 1, no_vel, sys, seq({16383, 16383, 0}));
    CHECK(ps.particles.size() == 1 && near(ps.particles[0].vel[1], 5, 1e-3));
    ps.emitters[0].dir = ps.emitters[0].unit = {0, 0, 0};
    auto i = std::make_shared<size_t>(0);
    game::particles_step(ps, 1, no_vel, sys, seq({1, 2, 3, 4}, i));
    CHECK(ps.particles.size() == 1 && *i == 2);
}

TEST("Particle tick 0x4703d0: flight, shrinking to 0, end of life only after exceeding") {
    game::ParticleSystem ps;
    game::Particle p;
    p.vel = {10, 0, 0};
    p.size = 2.f;
    p.size_rate = -0.375f;
    p.life_ms = 100;
    ps.particles.push_back(p);
    game::particles_step(ps, 50, no_vel, sys, seq({}));
    CHECK(near(ps.particles[0].pos[0], 0.5) && near(ps.particles[0].size, 2 - 0.375 * 0.05));
    game::particles_step(ps, 50, no_vel, sys, seq({}));
    CHECK(ps.particles.size() == 1);   // age 100 = lifetime → stays
    game::particles_step(ps, 50, no_vel, sys, seq({}));
    CHECK(ps.particles.empty());
    // negative → size and change 0; growth above 2 → 0x3fffff80, change 0
    p.life_ms = 100000;
    p.size = 0.01f;
    ps.particles = {p};
    game::particles_step(ps, 1000, no_vel, sys, seq({}));
    CHECK(ps.particles[0].size == 0.f && ps.particles[0].size_rate == 0.f);
    p.size = 1.9f;
    p.size_rate = 1.f;
    ps.particles = {p};
    game::particles_step(ps, 1000, no_vel, sys, seq({}));
    CHECK(std::bit_cast<uint32_t>(ps.particles[0].size) == 0x3fffff80u && ps.particles[0].size_rate == 0.f);
    CHECK(game::particle_shade(ps.particles[0]) == 255);
    p.size = 1.f;
    CHECK(game::particle_shade(p) == 128);
}

TEST("Removing sources 0x46ff40: per part or whole ship") {
    game::ParticleSystem ps;
    ps.emitters = {game::make_piece_emitter({}, {0, 0, 1}, {}, 1, 2), game::make_piece_emitter({}, {0, 0, 1}, {}, 1, 3),
                   game::make_piece_emitter({}, {0, 0, 1}, {}, 2, 2)};
    game::remove_emitters(ps, 1, 2);
    CHECK(ps.emitters.size() == 2 && ps.emitters[0].part == 3);
    game::remove_emitters(ps, 1, -1);
    CHECK(ps.emitters.size() == 1 && ps.emitters[0].ship == 2);
}
