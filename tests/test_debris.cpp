#include "game/debris.hpp"
#include "test.hpp"

#include <cmath>
#include <memory>

using namespace sfa;

namespace {
formats::Lwo two_points() {
    formats::Lwo m;
    m.points = {{2, 0, 0}, {4, 0, 0}};
    m.polys.push_back({});
    return m;
}
std::function<int()> seq(std::vector<int> v) {
    auto i = std::make_shared<size_t>(0);
    return [v, i] { return v[(*i)++]; };
}
bool near(double a, double b, double e = 1e-5) { return std::fabs(a - b) < e; }
}

TEST("Debris start 0x52a340: centre, position through the chain, speed, sign of the z rotation, velocity, lifetime") {
    game::PartNode obj;
    obj.pos = {10, 0, 0};
    obj.pivot = {7, 7, 7};   // is replaced by the mean of the points (0x52a680)
    game::PartNode ship;
    ship.pos = {100, 0, 0};
    // parent node = ship: comparison position = ship applied twice (200), piece at 113 → direction −x → sign +1
    const auto d = game::launch_debris(two_points(), obj, {ship}, {1, 2, 3}, seq({0, 32767, 16383, 16383, 32767}));
    CHECK(near(d.centre[0], 3) && d.radius == 4.f);
    CHECK(near(d.pos[0], 113) && near(d.pos[1], 0));
    CHECK(near(d.vel[0], -2.5 + 1) && near(d.vel[1], 2) && near(d.vel[2], 3));   // speed 2.5 at draw 0
    const double az = 0.06981316953897476;   // draw 32767 · 1/32767 · 4° in rad, sign +1
    CHECK(near(d.spin[0], std::cos(az)) && near(d.spin[3], std::sin(az)) && near(d.spin[8], 1));
    CHECK(d.life_ms == 1539);
    // cross check: ship at the origin → direction +x → sign −1, speed 4 at draw 32767, shorter lifetime
    ship.pos = {0, 0, 0};
    const auto e = game::launch_debris(two_points(), obj, {ship}, {0, 0, 0}, seq({32767, 32767, 16383, 16383, 16000}));
    CHECK(near(e.pos[0], 13) && near(e.vel[0], 2.5 + 32767 * 4.577776421399579e-05, 1e-4));
    CHECK(near(e.spin[3], -std::sin(az)));
    CHECK(e.life_ms == 1519);
}

TEST("Debris start 0x52a340: parent node enters the comparison position twice; direction 0 → first point") {
    game::PartNode obj, parent, ship;
    parent.pos = {5, 0, 0};
    obj.pos = {-3, 0, 0};   // piece at −3 + 3 + 5 = 5, comparison 5 + 5 = 10 → direction −x
    const auto d = game::launch_debris(two_points(), obj, {parent, ship}, {0, 0, 0}, seq({0, 0, 16383, 16383, 0}));
    CHECK(near(d.pos[0], 5) && near(d.vel[0], -2.5));
    obj.pos = {2, 0, 0};    // piece at 10 = comparison → direction = first point (2, 0, 0) → +x
    const auto e = game::launch_debris(two_points(), obj, {parent, ship}, {0, 0, 0}, seq({0, 0, 16383, 16383, 0}));
    CHECK(near(e.vel[0], 2.5) && e.life_ms == 1500);
}

TEST("Debris tick 0x468880/0x57d260: lifetime down to 0, flight v · frame time; drawing position around the centre") {
    game::DebrisPiece d;
    d.life_ms = 60;
    d.vel = {20, 0, -40};
    game::debris_step(d, 50);
    CHECK(d.life_ms == 10 && near(d.pos[0], 1) && near(d.pos[2], -2));
    game::debris_step(d, 50);
    CHECK(d.life_ms == 0 && near(d.pos[0], 2));
    game::debris_step(d, 50);
    CHECK(d.life_ms == 0);   // stays 0 (expiry only in 0x468720)
    d.centre = {3, 0, 0};
    d.spin = {0, -1, 0, 1, 0, 0, 0, 0, 1};   // 90° around z
    const auto p = game::debris_draw_pos(d);
    CHECK(near(p[0], 3) && near(p[1], -3));   // the centre lands on the position
}
