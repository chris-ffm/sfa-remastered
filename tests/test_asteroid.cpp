// Asteroids of the remaster (Remaster/game/asteroid.hpp): fine rock mesh on the frame of the original
#include "test.hpp"

#include "asteroid.hpp"

#include <cmath>
#include <map>

using namespace sfa;

namespace {
formats::Lwo box(const char* surface) {   // box 200 × 120 × 100, one face the wrong way round
    formats::Lwo m;
    for (int i = 0; i < 8; ++i) m.points.push_back({i & 1 ? 100.f : -100.f, i & 2 ? 60.f : -60.f, i & 4 ? 50.f : -50.f});
    m.surface_names = {surface};
    formats::Surface s;
    s.name = surface;
    m.surfaces = {s};
    m.polys = {{{0, 2, 3, 1}, 0}, {{4, 5, 7, 6}, 0}, {{0, 1, 5, 4}, 0}, {{2, 6, 7, 3}, 0}, {{0, 4, 6, 2}, 0}, {{1, 5, 7, 3}, 0}};
    return m;
}
}

TEST("asteroid: rock faces recognised by name") {
    formats::Surface s;
    for (const char* n : {"ast10 ", "ast0", "as14  ", "pl2 ", "AST9"}) { s.name = n; CHECK(remaster::rock_surface(s)); }
    for (const char* n : {"", "as", "ast", "asx1", "struc", "tube  ", "pl20", "domeface"}) { s.name = n; CHECK(!remaster::rock_surface(s)); }
    CHECK(remaster::rock_only(box("ast10 ")));
    CHECK(!remaster::rock_only(box("tube  ")));
    CHECK(!remaster::rock_only(formats::Lwo{}));
}

TEST("asteroid: mesh is tight, consistently wound, about as large as the original and always the same") {
    const formats::Lwo m = box("ast10 ");
    const auto a = remaster::rock_mesh(m), b = remaster::rock_mesh(m);
    CHECK(a.mesh.points == b.mesh.points && a.height == b.height);
    CHECK(a.mesh.polys.size() > 10000 && a.mesh.polys.size() <= 24000 && a.mesh.points.size() < 65536);
    CHECK(a.height.size() == a.mesh.points.size());
    std::map<std::pair<int, int>, int> edges;
    for (const auto& p : a.mesh.polys) for (size_t k = 0; k < 3; ++k) ++edges[{p.verts[k], p.verts[(k + 1) % 3]}];
    size_t open = 0;
    for (const auto& [e, n] : edges) { const auto it = edges.find({e.second, e.first}); if (n != 1 || it == edges.end()) ++open; }
    CHECK(open == 0);   // every edge exactly once in each direction
    const float want[3] = {100, 60, 50};
    for (size_t k = 0; k < 3; ++k) {
        float lo = 0, hi = 0;
        for (const auto& p : a.mesh.points) { lo = std::min(lo, p[k]); hi = std::max(hi, p[k]); }
        CHECK(hi > want[k] * 0.75f && hi < want[k] * 1.3f && lo < -want[k] * 0.75f && lo > -want[k] * 1.3f);
    }
}
