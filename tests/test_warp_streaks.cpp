// Streaks of light at the warp jump (Remaster/game/warp_streaks.hpp): path of the ship, points on the hull
#include "test.hpp"

#include <cmath>

#include "warp_streaks.hpp"

using namespace sfa;
using namespace sfa::remaster;

TEST("warp trail: the end stays at the start, then follows and catches up with the ship") {
    WarpTrail t;
    auto x = [](uint32_t ms) { const double s = std::min(ms, 3000u) / 1000.0; return 2000 * s * s; };   // jump of 3 s, then hidden at one place
    for (uint32_t ms = 0; ms <= 3000; ms += 50) {
        t.add(ms, {x(ms), 0, 0}, "a");
        const double want = ms > WarpTrail::kKeep ? x(ms - WarpTrail::kKeep) : 0;
        CHECK(std::abs(t.tail(ms)[0] - want) < 2);
    }
    CHECK(t.rests_at({x(3000), 0, 0}, "a") && !t.rests_at({x(3000), 0, 0}, "b") && !t.rests_at({0, 0, 0}, "a"));
    for (uint32_t ms = 3050; ms <= 3950; ms += 50) t.add(ms, {x(ms), 0, 0}, "a");
    CHECK(std::abs(t.tail(3950)[0] - x(3000)) < 1e-6);
    t.add(4000, {5, 0, 0}, "b");   // arrived in another system: no streak across
    CHECK(t.tail(4000)[0] == 5);
    t.add(100, {7, 0, 0}, "b");    // clock turned back (saved game)
    CHECK(t.tail(100)[0] == 7);
}

TEST("hull points: on the faces, by area, always the same") {
    formats::Lwo m;
    m.points = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 5}, {1, 0, 5}, {0, 1, 5}};
    m.polys = {{{0, 1, 2, 3}, 0}, {{4, 5, 6}, 0}};
    const auto a = hull_points(m, 200);
    CHECK(a.size() == 200 && a == hull_points(m, 200));
    int small = 0;
    for (const auto& p : a) {
        CHECK(p[0] >= 0 && p[0] <= 10 && p[1] >= 0 && p[1] <= 10 && (p[2] == 0 || p[2] == 5));
        small += p[2] == 5;
    }
    CHECK(small <= 2);
    CHECK(hull_points({}, 10).empty());
}
