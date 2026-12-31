// Console lighting computed in advance (Remaster/game/backlight.hpp), side walls of thick symbols (symbol_renderer.hpp)
#include "backlight.hpp"
#include "symbol_renderer.hpp"
#include "test.hpp"

#include <algorithm>
#include <cmath>

using namespace sfa::remaster;

TEST("Remaster: console lighting is even enough and differs per console") {
    const auto a = backlight_picture(1), b = backlight_picture(5);
    CHECK(a.size() == size_t(kBacklightW) * kBacklightH);
    double sum = 0;
    for (const float v : a) sum += v;
    const double mean = sum / double(a.size());
    CHECK(mean > 1.0 && mean < 1.4);
    CHECK(*std::min_element(a.begin(), a.end()) > .6f);
    CHECK(*std::max_element(a.begin(), a.end()) < 2.f);
    float step = 0;   // soft: no visible edge between neighbouring values
    for (size_t i = 1; i < a.size(); ++i) if (i % size_t(kBacklightW)) step = std::max(step, std::abs(a[i] - a[i - 1]));
    CHECK(step < .05f);
    CHECK(a != b);
}

TEST("Remaster: side walls of a symbol join the back and front edge of every outline") {
    SymbolOutline o;
    o.contours = {{{0, 0}, {4, 0}, {4, 3}}, {{1, 1}, {2, 1}, {2, 1}, {2, 2}}};   // one point twice: no wall without width
    const auto w = symbol_walls(o);
    CHECK(w.size() == 6 * 6);
    int front = 0;
    for (const auto& c : w) { CHECK(c[2] == 1.f || c[2] == -1.f); front += c[2] > 0; }
    CHECK(front * 2 == int(w.size()));
    CHECK(!symbol_walls(symbol_outline("seal_ring")).empty());
}
