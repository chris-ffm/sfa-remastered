// Distant objects of the remaster (Remaster/game/deep_sky.hpp): assignment to the original pictures, stars
#include "test.hpp"

#include <cmath>

#include "deep_sky.hpp"

using namespace sfa;
using namespace sfa::remaster;

TEST("distant objects: kind by folder of the original") {
    CHECK(deep_sky_kind("GAL2") == DeepSkyKind::None && deep_sky_kind("gal7") == DeepSkyKind::None);
    CHECK(deep_sky_kind("gal1") == DeepSkyKind::EdgeOn && deep_sky_kind("ga14") == DeepSkyKind::Cluster && deep_sky_kind("gal6") == DeepSkyKind::Cluster);
    CHECK(deep_sky_kind("ga12") == DeepSkyKind::PlanetaryNebula && deep_sky_kind("gal4") == DeepSkyKind::Quasar);
    for (auto k : {DeepSkyKind::Nebula, DeepSkyKind::EdgeOn, DeepSkyKind::Cluster, DeepSkyKind::PlanetaryNebula, DeepSkyKind::Quasar}) CHECK(deep_sky_scale(k) >= 2 && deep_sky_scale(k) <= 5);
    for (const char* n : {"ga10", "ga11", "ga13", "ga15", "gal3", "gal5", "gal8", "gal9"}) CHECK(deep_sky_kind(n) == DeepSkyKind::Nebula);
}

TEST("distant objects: bright points of the picture become stars, areas do not; same number, same sky") {
    formats::Rgba img{80, 80, std::vector<uint8_t>(80 * 80 * 4, 0)};
    auto set = [&](int x, int y, uint8_t v) { for (size_t k = 0; k < 3; ++k) img.data[(size_t(y) * 80 + size_t(x)) * 4 + k] = v; };
    set(20, 30, 250);
    for (int y = 50; y < 70; ++y) for (int x = 40; x < 70; ++x) set(x, y, 200);
    const auto stars = image_stars(img);
    CHECK(stars.size() == 1);
    if (!stars.empty()) CHECK(std::abs(stars[0].x - 20.5f / 80) < 1e-4f && std::abs(stars[0].y - 30.5f / 80) < 1e-4f);
    for (const char* n : {"ga14", "gal6", "gal1", "ga10"}) {
        const auto a = deep_sky_stars(n, img, 7), b = deep_sky_stars(n, img, 7), c = deep_sky_stars(n, img, 8);
        CHECK(a.size() == b.size() && a.back().x == b.back().x && a.back().x != c.back().x);
        bool inside = true;
        for (const auto& s : a) inside = inside && s.x > 0 && s.x < 1 && s.y > 0 && s.y < 1 && s.size > 0;
        CHECK(inside);
    }
}
