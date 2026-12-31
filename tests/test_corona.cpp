#include "formats/image.hpp"
#include "formats/lwo.hpp"
#include "game/corona.hpp"
#include "game/warp_plan.hpp"
#include "render/scene.hpp"
#include "test.hpp"

#include <bit>
#include <cmath>
#include <filesystem>

using namespace sfa;

TEST("Haze 0x536d70: only pltxt6/8/16/18; corona colour from table 0x6064b0") {
    CHECK(game::body_has_haze(13) && game::body_has_haze(15) && game::body_has_haze(23) && game::body_has_haze(25));
    CHECK(!game::body_has_haze(14) && !game::body_has_haze(8) && !game::body_has_haze(3));
    CHECK((game::corona_rgb5(3) == std::array<int, 3>{31, 15, 4}));
    CHECK((game::corona_rgb5(0) == std::array<int, 3>{3, 3, 22}));
}

TEST("Corona 0x535499: inner points, rand > 0x3fff → start 0.33 and downwards, otherwise 1.0 and upwards") {
    const std::vector<std::array<float, 3>> pts{{1.25f, 0, 0}, {0.9f, 0, 0}, {0, 0.9f, 0}};
    std::vector<int> r{0x4000, 0x3fff};
    size_t i = 0;
    game::CoronaState c = game::corona_init(pts, [&] { return r[i++]; });
    CHECK(c.points.size() == 2 && c.points[0] == 1 && c.points[1] == 2);
    CHECK(c.light[0] == 0.0f);
    CHECK(c.light[1] == std::bit_cast<float>(0x3ea8f5c3u) && c.dir[0] == -1);
    CHECK(c.light[2] == 1.0f && c.dir[1] == 1);
    const game::CoronaState h = game::haze_init(pts);
    CHECK(h.light[0] == 0.0f && h.light[1] == 1.0f && h.points.empty());   // outside 0, inside 1 (picture M02, Huron: edge runs out towards outside)
}

TEST("Corona 0x468420: step only above 125 ms, rest of the sum, limits 1.0 and 0.66") {
    const std::vector<std::array<float, 3>> pts{{0.9f, 0, 0}, {0, 0.9f, 0}};
    std::vector<int> r{0, 0x4000};   // point 0 upwards (1.0), point 1 downwards (0.33)
    size_t i = 0;
    game::CoronaState c = game::corona_init(pts, [&] { return r[i++]; });
    int calls = 0;
    auto rnd = [&] { ++calls; return 0x7fff; };   // surcharge 32767 · [0x5a63d0] ≈ 0.0625
    game::corona_step(c, 50, rnd);
    game::corona_step(c, 50, rnd);
    CHECK(calls == 0 && c.acc_ms == 100);
    game::corona_step(c, 50, rnd);
    CHECK(calls == 2 && c.acc_ms == 25);
    CHECK(c.light[0] == 1.0f && c.dir[0] == -1);                                       // ≥ 1.0 → 1.0, direction reverses
    CHECK(c.light[1] == std::bit_cast<float>(0x3f28f5c3u) && c.dir[1] == 1);           // < 0,66 → 0,66
    for (int k = 0; k < 5; ++k) game::corona_step(c, 50, rnd);   // sums 75, 125, 175 (step, rest 50), 100, 150 (step, rest 25)
    const float d = 32767.0f * std::bit_cast<float>(0x36000100u);
    CHECK(std::fabs(c.light[0] - (1.0f - 2 * d)) < 1e-6f && c.acc_ms == 25);
}

TEST("CORONA.LWO: 32 ring points, surface transparent (TRAN)") {
    const char* p = "gamefiles/cd1-data/OBJECTS/CRNA/OBJ/CORONA.LWO";
    if (!std::filesystem::exists(p)) throw test::Skipped{"no game data"};
    const formats::Lwo m = formats::read_lwo(formats::read_file(p));
    CHECK(m.points.size() == 32);
    CHECK(!m.surfaces.empty() && m.surfaces[0].transparent);
    int outside = 0;
    for (const auto& q : m.points) outside += std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) > 1.0f;
    CHECK(outside == 16);
}

TEST("Ring rotation 0x57cf10/0x57cf40: once +0x393702d3 (float) around z, then step 0") {
    game::CoronaState c;
    game::ring_spin_step(c);
    CHECK(c.spin == std::bit_cast<float>(0x393702d3u));
    CHECK(c.spin_step == 0.0f);
    for (int k = 0; k < 19; ++k) game::ring_spin_step(c);
    CHECK(c.spin == std::bit_cast<float>(0x393702d3u));   // cross check: no further turning
}

TEST("Ring position 0x57d400(2, 1, 0, −1): z to the camera, turned from the previous position; corona only in the 125 ms step (0x4684f8)") {
    game::CoronaState c;
    game::point_axes(c.rot, {0, 0, 0}, {3, 4, 5}, 2, 1, 0, -1);
    const double l = std::sqrt(50.0);
    CHECK(std::fabs(c.rot[2] - 3 / l) < 1e-6 && std::fabs(c.rot[5] - 4 / l) < 1e-6 && std::fabs(c.rot[8] - 5 / l) < 1e-6);
    CHECK(std::fabs(c.rot[3]) < 1e-6);                 // from the base: the x axis stays horizontal
    const auto first = c.rot;
    game::point_axes(c.rot, {0, 0, 0}, {3, 4, 5}, 2, 1, 0, -1);
    for (size_t i = 0; i < 9; ++i) CHECK(std::fabs(c.rot[i] - first[i]) < 1e-6);   // same camera: no change
    game::point_axes(c.rot, {0, 0, 0}, {-5, 1, 2}, 2, 1, 0, -1);
    CHECK(std::fabs(c.rot[3]) > 0.05);                 // cross check: path dependent, the x axis tilts out of the horizontal
    auto rnd = [] { return 0; };
    game::corona_step(c, 125, rnd);
    CHECK(!c.aim_due);
    game::corona_step(c, 1, rnd);
    CHECK(c.aim_due);
}
