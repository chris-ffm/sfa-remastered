#include "data/shipdef.hpp"
#include "formats/lwo.hpp"
#include "game/combat.hpp"
#include "game/tractor_beam.hpp"
#include "test.hpp"

#include <bit>

using namespace sfa;

TEST("Tractor beam 0x53e5c2: width r · 1.5 below 30, otherwise r · 0.6667") {
    CHECK(game::tractor_beam_width(20.0f) == 30.0f);
    CHECK(game::tractor_beam_width(29.0f) == 29.0f * 1.5f);
    CHECK(game::tractor_beam_width(30.0f) == 30.0f * std::bit_cast<float>(0x3f2aaaabu));   // limit: 30 is no longer \"small\"
    CHECK(game::tractor_beam_width(90.0f) == 90.0f * std::bit_cast<float>(0x3f2aaaabu));
}

TEST("Tractor beam 0x53e660: direction from rand & 1, addition rand/32767 only up to z = 1.0, the tip z = 0 stays") {
    // tip (z 0), side (z 0.5), bottom (z 1.0) and one point above 1.0 (addition 0 without a second random draw, 0x53e75d)
    const std::vector<std::array<float, 3>> tmpl{{0.1f, 0.2f, 0.0f}, {1.0f, 0.0f, 0.5f}, {0.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 2.0f}};
    std::vector<int> r{1, 0x7fff, 2, 16384, 3, 100, 4, 5};   // draw 5 is left over
    size_t i = 0;
    const game::TractorBeamFx fx = game::tractor_beam_init(tmpl, 10.0f, 400.0f, [&] { return r[i++]; });
    CHECK(i == 7);   // 2 draws per point, above z = 1.0 only one
    CHECK(fx.max_z == 2.0f);
    CHECK((fx.dir == std::vector<int>{1, -1, 1, -1}));
    CHECK(fx.light[0] == float(0x7fff) * std::bit_cast<float>(0x38000100u) && fx.light[0] > 0.9999f);
    CHECK(fx.light[1] == 16384.0f * std::bit_cast<float>(0x38000100u));
    CHECK(fx.light[2] == 100.0f * std::bit_cast<float>(0x38000100u));   // z = 1.0 still counts
    CHECK(fx.light[3] == 0.0f);                               // cross check: z > 1.0 → 0
    CHECK((fx.points[0] == std::array<float, 3>{0.1f, 0.2f, 0.0f}));   // z = 0: neither width nor length
    CHECK((fx.points[1] == std::array<float, 3>{10.0f, 0.0f, 100.0f}));
    CHECK((fx.points[3] == std::array<float, 3>{10.0f, 10.0f, 400.0f}));
}

TEST("Tractor beam 0x53eb30: ±0.05 with limits 0.75 and 0, rand < 0x7ff reverses, z > 1.0 without random") {
    const std::vector<std::array<float, 3>> tmpl{{0, 0, 0.5f}, {0, 0, 0.5f}, {0, 0, 2.0f}};
    std::vector<int> r{0, 0, 0, 0, 0, 0};
    size_t i = 0;
    game::TractorBeamFx fx = game::tractor_beam_init(tmpl, 1.0f, 100.0f, [&] { return r[i++]; });
    fx.light = {0.72f, 0.02f, 0.0f};
    fx.dir = {1, -1, 1};
    std::vector<int> s{0x7ff, 0x7fe};
    size_t j = 0;
    game::tractor_beam_step(fx, tmpl, 200.0f, [&] { return s[j++]; });
    CHECK(j == 2);   // point 2 (z > 1.0) draws no random
    CHECK(fx.light[0] == 0.75f && fx.dir[0] == -1);   // upper limit, 0x7ff does not reverse
    CHECK(fx.light[1] == 0.0f && fx.dir[1] == -1);    // lower limit → +1, then 0x7fe < 0x7ff → −1 again
    CHECK(fx.light[2] == 0.0f && fx.dir[2] == 1);     // unchanged
    CHECK(fx.points[0][2] == 0.5f / 2.0f * 200.0f && fx.points[2][2] == 200.0f);
    // cross check: in the middle only ±0.05
    fx.light = {0.4f, 0.4f, 0.0f};
    fx.dir = {1, -1, 1};
    std::vector<int> t{0x7fff, 0x7fff};
    j = 0;
    game::tractor_beam_step(fx, tmpl, 200.0f, [&] { return t[j++]; });
    CHECK(fx.light[0] == 0.4f + 0.05f && fx.dir[0] == 1);
    CHECK(fx.light[1] == 0.4f - 0.05f && fx.dir[1] == -1);
}

TEST("TractorStart 0x516f31: first point of the first polygon of the surface, name to 12 characters, case counts") {
    formats::Lwo m;
    m.points = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    m.surface_names = {"Hull", "TractorStart01", "tractorstart"};
    m.polys = {{{0, 1, 2}, 0}, {{1, 2, 0}, 1}, {{2, 0, 1}, 1}};
    const game::CombatState c = game::initial_combat(data::ShipDef{}, m);
    CHECK((c.tractor_start == game::Vec3{4, 5, 6}));   // not the second polygon of the surface (7, 8, 9)
    m.polys = {{{0, 1, 2}, 0}, {{1, 2, 0}, 2}};   // cross check: lower case only → stays 0
    CHECK((game::initial_combat(data::ShipDef{}, m).tractor_start == game::Vec3{0, 0, 0}));
}
