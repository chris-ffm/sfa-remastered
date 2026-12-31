// Camera move through the main screen (Remaster/game/passage.hpp): when it runs and how long
#include "Remaster/game/passage.hpp"
#include "test.hpp"

using sfa::remaster::Passage;
using View = Passage::View;

TEST("Camera move: only between bridge and main screen, in both directions, reversible") {
    Passage p;
    uint32_t t = 5000;
    p.update(View::Bridge, t);
    CHECK(!p.running() && p.at() == 0);
    p.update(View::Screen, t += 20);
    CHECK(p.running() && p.at() > 0 && p.at() < .1f);
    uint32_t took = 20;
    while (p.running() && took < 5000) { p.update(View::Screen, t += 20); took += 20; }
    CHECK(took >= Passage::kDuration && took <= Passage::kDuration + 20 && p.at() == 1);
    for (int i = 0; i < 10; ++i) p.update(View::Bridge, t += 20);   // back, turn round again half way
    const float back = p.at();
    CHECK(p.running() && back < 1);
    p.update(View::Screen, t += 20);
    CHECK(p.running() && p.at() > back);
    p.update(View::Bridge, t += 3000);   // loading pause: at most one short step
    CHECK(p.running());
}

TEST("Camera move: from menu, station or film without move") {
    Passage p;
    p.update(View::Bridge, 1000);
    p.update(View::Other, 1020);
    CHECK(!p.running());
    p.update(View::Screen, 1040);
    CHECK(!p.running() && p.at() == 1);
}
