// Ship light of the remaster (Remaster/game/ship_lights.hpp): light sources from glowing faces, brightness of the drives
#include "test.hpp"

#include "ship_lights.hpp"

#include <cmath>

using namespace sfa::remaster;

namespace {
// rectangle in the xy plane at x0 … x0 + 2, normal +z, u/v 0 … 1
void quad(std::vector<float>& v, float x0) {
    const float q[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int i : {0, 1, 2, 0, 2, 3}) v.insert(v.end(), {x0 + 2 * q[i][0], 2 * q[i][1], 0, 0, 0, 1, q[i][0], q[i][1]});
}
}

TEST("ship light: red is impulse, blue is warp, window light neither") {
    CHECK(drive_of({1.f, 0.1f, 0.05f}) == Drive::Impulse);
    CHECK(drive_of({0.1f, 0.3f, 0.9f}) == Drive::Warp);
    CHECK(drive_of({0.2f, 0.05f, 0.5f}) == Drive::Warp);
    CHECK(drive_of({1.f, 0.8f, 0.5f}) == Drive::None);
    CHECK(drive_of({1.f, 1.f, 1.f}) == Drive::None);
}

TEST("ship light: the source lies on the glowing face, luminous flux = luminance times area") {
    std::vector<float> v;
    quad(v, 0);
    quad(v, 40);
    const auto e = find_emitters(v, 8, {{0, 6, nullptr, {0, 0, 1}, 0.5f}, {6, 6, nullptr, {1, 0, 0}, 0.f}}, 8);
    CHECK(e.size() == size_t(1));   // the red face does not glow
    CHECK(e[0].drive == Drive::Warp);
    CHECK(std::abs(e[0].pos[0] - 1) < 0.01f && std::abs(e[0].pos[1] - 1) < 0.01f && e[0].normal[2] > 0.99f);
    CHECK(std::abs(e[0].flux[2] - 2.f) < 0.01f && std::abs(e[0].area - 4) < 0.01f);
}

TEST("ship light: the glow map counts only where its alpha glows; at most limit sources") {
    sfa::formats::Rgba img;
    img.width = 64; img.height = 64;
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) for (int c : {255, 20, 10, x < 32 ? 255 : 0}) img.data.push_back(uint8_t(c));
    std::vector<float> v;
    quad(v, 0);
    quad(v, 40);
    const auto e = find_emitters(v, 8, {{0, 12, &img, {1, 1, 1}, 0}}, 8);
    CHECK(e.size() == size_t(2));
    CHECK(e[0].drive == Drive::Impulse);
    CHECK(std::abs(std::fmod(e[0].pos[0], 40.f) - 0.5f) < 0.1f);   // left half
    CHECK(std::abs(e[0].area - 2) < 0.3f);
    CHECK(find_emitters(v, 8, {{0, 12, &img, {1, 1, 1}, 0}}, 1).size() == size_t(1));
    CHECK(find_emitters({}, 8, {}, 8).empty());
}

TEST("ship light: impulse follows the speed, nacelles the warp, damage flickers and puts out") {
    ShipPower p;
    Levels idle = ease({}, p, 100), full = ease({}, [&] { auto q = p; q.throttle = 1; return q; }(), 100);
    CHECK(full.impulse > 2 * idle.impulse && full.warp == idle.warp);
    p.warp = true;
    CHECK(ease({}, p, 100).warp > 2 * idle.warp);
    CHECK(ease(idle, p, 0.05f).warp < 0.5f * ease({}, p, 100).warp);   // sluggish
    p = {};
    CHECK(flicker(idle, p, 1234, 1).impulse == idle.impulse);
    p.impulse_health = 0;
    CHECK(flicker(idle, p, 1234, 1).impulse == 0 && flicker(idle, p, 1234, 1).warp == idle.warp);
    p.impulse_health = 0.15f;
    int dark = 0;
    for (uint32_t t = 0; t < 6000; t += 20) dark += flicker(idle, p, t, 1).impulse < idle.impulse ? 1 : 0;
    CHECK(dark > 30 && dark < 270);
}
