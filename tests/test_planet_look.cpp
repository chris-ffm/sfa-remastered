// Planets of the remaster (Remaster/game/planet_surface.hpp): looks from original type and name
#include "test.hpp"

#include "planet_surface.hpp"

using namespace sfa::remaster;

TEST("planet: the same name always gives the same planet, another name another one") {
    const PlanetLook a = planet_look(6, "Allendon I"), b = planet_look(6, "Allendon I"), c = planet_look(6, "Allendon II");
    CHECK(a.seed == b.seed && a.sea == b.sea && a.color == b.color);
    CHECK(a.seed != c.seed && a.sea != c.sea);
    CHECK(a.kind == PlanetLook::Terra && c.kind == PlanetLook::Terra);
}

TEST("planet: all 18 types have valid values, only earths have sea, only gas giants bands") {
    for (int t = 1; t <= 18; ++t)
        for (const char* name : {"A", "B", "Alpha Herculae I-B"}) {
            const PlanetLook p = planet_look(t, name);
            CHECK((p.sea > 0) == (p.kind == PlanetLook::Terra));
            CHECK((p.bands > 0) == (p.kind == PlanetLook::Gas));
            for (float v : {p.sea, p.ice, p.clouds, p.craters, p.cracks, p.storms}) CHECK(v >= 0 && v <= 1);
            for (const auto& col : p.color) for (float v : col) CHECK(v > 0 && v < 1.6f);
        }
    int rings = 0;
    for (int k = 0; k < 200; ++k) {   // some gas giants have a ring, it stays inside the next moon orbit (2.34)
        const PlanetLook p = planet_look(11, "G" + std::to_string(k));
        if (p.ring_out <= 0) continue;
        ++rings;
        CHECK(p.ring_in > 1.1f && p.ring_out > p.ring_in + 0.3f && p.ring_out < 2.3f);
        CHECK(std::abs(p.pole[0] * p.pole[0] + p.pole[1] * p.pole[1] + p.pole[2] * p.pole[2] - 1) < 1e-4f && p.pole[1] > 0.8f);
    }
    CHECK(rings > 8 && rings < 45);
    CHECK(planet_look(17, "x").ring_out == 0);
    CHECK(planet_look(0, "x").kind == planet_look(1, "x").kind);   // outside the list: next type
}

TEST("planet: the 38 pictures of the library have valid looks without a ring, every topic its own planet") {
    for (int n = 1; n <= 38; ++n) {
        const PlanetLook p = library_look(n, "Topic");
        CHECK(p.ring_out == 0 && p.pole[1] == 1);
        CHECK((p.bands > 0) == (p.kind == PlanetLook::Gas));
        for (const auto& col : p.color) for (float v : col) CHECK(v > 0 && v < 1.7f);
    }
    CHECK(library_look(37, "Albegad").seed != library_look(37, "Altair VI").seed);
    CHECK(library_look(37, "Albegad").seed == library_look(37, "Albegad").seed);
}
