// Chase view and target zoom (Remaster/game/chase_camera.hpp): position in the picture, limits of the leaning, travels
#include "Remaster/game/chase_camera.hpp"
#include "test.hpp"

#include <cmath>

using sfa::remaster::ChaseCamera;

namespace {
constexpr double kFocal = 554.256 / 480;   // picture heights
struct Spot { double y, z; };
// point of the world in the picture: height in picture heights from the top, distance along the view direction
Spot spot(const sfa::engine::ExternalView& v, const sfa::game::Vec3& p) {
    double c[3] = {};
    for (size_t i = 0; i < 3; ++i) for (size_t k = 0; k < 3; ++k) c[i] += v.rot[k * 3 + i] * (p[k] - v.pos[k]);
    return {.5 - kFocal * c[1] / c[2], c[2]};
}
void run(ChaseCamera& c, const ChaseCamera::Setup& s, const ChaseCamera::Frame& f, uint32_t& t, uint32_t ms) { for (const uint32_t end = t + ms; t < end;) c.update(s, f, t += 20); }
ChaseCamera::Frame flight() {
    ChaseCamera::Frame f;
    f.active = true; f.pos = {1000, 200, -300}; f.radius = 150; f.max_ang = {.2, .4, .3};
    f.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};   // bow towards +x
    return f;
}
}

TEST("Chase view: ship is at the set place and size, camera inside the ship as long as switched off") {
    ChaseCamera c;
    ChaseCamera::Setup s;
    const auto f = flight();
    uint32_t t = 1000;
    run(c, s, f, t, 100);
    CHECK(!c.view() && c.hud() == 1);
    c.set_chase(true);
    run(c, s, f, t, 300);
    CHECK(c.view() && c.glow() > .3f && c.hud() < .5f);   // under way
    run(c, s, f, t, 1500);
    CHECK(c.view() && c.view()->own && c.view()->clear_low && c.blur() < .001f && c.hud() == 1);
    for (const auto& [size, low, tilt] : {std::array{100., 80., 5.}, std::array{60., 95., 0.}, std::array{150., 70., 20.}}) {
        s.size = size; s.low = low; s.tilt = tilt;
        run(c, s, f, t, 20);
        const Spot p = spot(*c.view(), f.pos);
        const auto at = c.view()->pos;
        const double away = std::hypot(at[0] - f.pos[0], at[1] - f.pos[1], at[2] - f.pos[2]);
        CHECK(std::abs(p.y - low / 100) < .001 && std::abs(2 * f.radius * kFocal / away - size / 100) < .001);
        CHECK(at[0] < f.pos[0] && at[1] > f.pos[1]);   // behind and above
    }
    c.set_chase(false);
    run(c, s, f, t, 1500);
    CHECK(!c.view());
}

TEST("Chase view: ship turns ahead at most up to the limit and banks into the turn") {
    ChaseCamera c;
    const ChaseCamera::Setup s;
    auto f = flight();
    uint32_t t = 1000;
    c.set_chase(true);
    run(c, s, f, t, 100);
    f.ang = {0, .4, 0};   // full turn to the right
    run(c, s, f, t, 5000);
    const auto& m = c.lean();
    CHECK(std::abs(std::asin(m[2]) * 57.29578 - s.turn) < .1);     // bow to the right
    CHECK(m[3] < 0 && std::abs(-std::asin(m[3]) * 57.29578 - s.bank) < .1);   // right side lower
    f.ang = {0, 9, 0};
    run(c, s, f, t, 5000);
    CHECK(std::abs(std::asin(c.lean()[2]) * 57.29578 - s.turn) < .1);
    f.ang = {};
    run(c, s, f, t, 5000);
    CHECK(std::abs(c.lean()[2]) < 1e-4 && std::abs(c.lean()[3]) < 1e-4);
}

TEST("Chase view: manual aiming puts the line of fire into the picture centre, the ship keeps its place, no crosshair in the target zoom") {
    ChaseCamera c;
    const ChaseCamera::Setup s;
    auto f = flight();
    uint32_t t = 1000;
    c.set_chase(true);
    run(c, s, f, t, 100);
    for (double range : {600., 2500., 8000.}) {
        f.aim = range;
        run(c, s, f, t, 6000);
        const Spot shot = spot(*c.view(), {f.pos[0] + range, f.pos[1], f.pos[2]});   // bow towards +x
        CHECK(c.view()->aimed && std::abs(shot.y - .5) < .001);
        CHECK(std::abs(spot(*c.view(), f.pos).y - s.low / 100) < .001);
    }
    f.target = ChaseCamera::Target{7, {5000, 0, 0}, 100};
    c.set_zoom(true);
    run(c, s, f, t, 100);
    CHECK(c.view() && !c.view()->aimed);
}

TEST("Target zoom: target ends up centred and filling the picture, back into the ship, no zoom without target") {
    ChaseCamera c;
    const ChaseCamera::Setup s;
    auto f = flight();
    uint32_t t = 1000;
    c.set_zoom(true);
    run(c, s, f, t, 100);
    CHECK(!c.zoom() && !c.view());
    f.target = ChaseCamera::Target{7, {-3000, 900, 2000}, 90};   // obliquely behind the ship
    c.set_zoom(true);
    run(c, s, f, t, 1500);
    CHECK(c.zoom() && c.view());
    Spot p = spot(*c.view(), f.target->pos);
    CHECK(std::abs(p.y - .5) < 1e-6 && std::abs(2 * 90 * kFocal / p.z - s.zoom / 100) < .001);
    c.set_zoom(false);   // key released: back into the ship although the target is still there
    run(c, s, f, t, 1500);
    CHECK(!c.view());
    c.set_zoom(true);
    run(c, s, f, t, 1500);
    f.target.reset();   // target destroyed: the camera flies back
    run(c, s, f, t, 100);
    CHECK(!c.zoom() && c.view());
    run(c, s, f, t, 1500);
    CHECK(!c.view());
}
