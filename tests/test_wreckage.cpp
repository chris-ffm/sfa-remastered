// Ship destruction of the remaster (Remaster/game/wreckage.hpp): which places of a foreign model are missing, breaking into wreck pieces
#include "test.hpp"

#include "game/attack_points.hpp"
#include "effects.hpp"
#include "wreckage.hpp"

#include <cmath>

using namespace sfa;
using remaster::Point;

namespace {
// two plates in the xz plane as parts 0 (hull, x −10 to 0) and 1 (nacelle, x 4 to 10)
formats::Lwo two_parts() {
    formats::Lwo m;
    auto plate = [&](float a, float b) {
        const auto n = uint16_t(m.points.size());
        m.part_poly_base.push_back(m.polys.size());
        m.part_parent.push_back(-1);
        for (const Point& p : {Point{a, 0, -2}, Point{b, 0, -2}, Point{b, 0, 2}, Point{a, 0, 2}}) m.points.push_back(p);
        m.polys.push_back({{n, uint16_t(n + 1), uint16_t(n + 2), uint16_t(n + 3)}, 0});
    };
    plate(-10, 0);
    plate(4, 10);
    return m;
}
}

TEST("wreckage: a detached part is missing on the foreign model too, the replacement piece stays") {
    const formats::Lwo whole = two_parts();
    formats::Lwo now = whole;
    const std::vector<Point> at{{-5, 1, 0}, {-1, 0.5f, 1}, {7, 1, 0}, {10, -0.5f, 2}};   // next to the original, as with foreign models
    for (float r : remaster::remaining(at, whole, now)) CHECK(r == 1.f);   // intact
    game::remove_model_subtree(now, 1);
    const auto r = remaster::remaining(at, whole, now);
    CHECK(r[0] > 0.2f && r[1] > 0.f && r[2] < -0.2f && r[3] < 0.f);
    now.polys.push_back(whole.polys[1]);   // replacement piece at the same place
    for (float x : remaster::remaining(at, whole, now)) CHECK(x > 0.f);
}

TEST("wreckage: the break up is repeatable, parts drift apart and burn out") {
    std::vector<Point> v;
    for (int i = 0; i < 200; ++i) v.push_back({float(i % 20) - 9.5f, float(i / 100), float(i / 20 % 5)});
    const std::array<float, 9> twice{2, 0, 0, 0, 2, 0, 0, 0, 2};
    const auto a = remaster::break_up(v, twice, 20, {5, 0, 0}, 7), b = remaster::break_up(v, twice, 20, {5, 0, 0}, 7);
    CHECK(a.size() == size_t(remaster::kMaxChunks) && b.size() == a.size());
    float out = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].core == b[i].core && a[i].drift == b[i].drift);
        CHECK(a[i].seconds >= 5.f && a[i].seconds <= 9.f);
        for (size_t k = 0; k < i; ++k) CHECK(a[k].core != a[i].core);
        out += a[i].core[0] * (a[i].drift[0] - 5);   // speed of the ship subtracted: away from the centre
        CHECK(std::abs(a[i].drift[0] - 5) < 20.f);
    }
    CHECK(out > 0);
    CHECK(remaster::break_up(v, twice, 20, {}, 7, 3).size() == 3);
    CHECK(remaster::break_up({{1, 1, 1}, {1, 1, 1}}, twice, 20, {}, 7).size() == 1);   // one position only
    CHECK(remaster::break_up({}, twice, 20, {}, 7).empty());
}

TEST("wreckage: nearest point on the mesh, torn away triangles do not count") {
    const std::vector<float> v{0, 0, 0, 1, 4, 0, 0, 1, 0, 4, 0, 1,   0, 0, 1, -1, 4, 0, 1, -1, 0, 4, 1, -1};   // position + rest
    CHECK((remaster::nearest({1, 1, 3}, v, 4) == Point{1, 1, 1}));
    CHECK((remaster::nearest({1, 1, 3}, v, 4, 3) == Point{1, 1, 0}));
    CHECK((remaster::nearest({-2, -2, 0}, v, 4, 3) == Point{0, 0, 0}));
}

TEST("Phaser hit: holds on to the target until it has faded, ends at once without a target; a miss breaks off when the bank turns away") {
    const auto& w = *weaponfx::find("phaser");
    using remaster::shot_strength;
    for (double turned : {0.0, 31.0, 90.0}) CHECK(shot_strength(w, 0.5, turned, true, true) == 1.f);
    CHECK(shot_strength(w, double(w.hold + w.fade) + 0.01, 0, true, true) == 0.f);
    CHECK(shot_strength(w, 0.1, 0, true, false) == 0.f);
    CHECK(shot_strength(w, 0.1, 0, false, false) == 1.f);
    CHECK(shot_strength(w, 0.1, 31, false, false) == 0.f);
}
