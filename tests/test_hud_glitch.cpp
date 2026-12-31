// Flickering displays in the nebula (Remaster/game/hud_glitch.hpp): grouping of the displays, frequency and length of the disturbances
#include "Remaster/game/hud_glitch.hpp"
#include "test.hpp"

using namespace sfa::remaster;
using sfa::engine::TextLayer;
using sfa::engine::TextRun;

TEST("HUD glitch: neighbouring graphics form one display, the target marking stands alone") {
    TextLayer l;
    const auto image = [&](const char* name, int x, int y, int w, int h) { TextRun r; r.image = name; r.clip = {x, y, w, h}; l.runs.push_back(r); };
    image("a", 600, 20, 40, 40);
    image("b", 680, 20, 40, 40);
    image("c", 638, 30, 44, 10);   // joins both
    image("d", 600, 300, 40, 40);
    TextRun t; t.image = TextRun::kTarget; t.clip = {0, 0, 853, 480}; t.target.box = {610, 30, 630, 50};
    l.runs.push_back(t);
    const auto e = hud_elements(l);
    CHECK(e.size() == 3);
    size_t vital = 0;
    for (const auto& x : e) {
        vital += x.vital;
        if (x.box.x == 600 && x.box.y == 20) CHECK(x.box.w == 120 && x.box.h == 40);
    }
    CHECK(vital == 1);
}

TEST("HUD glitch: displays are readable most of the time, vital ones only fail briefly") {
    for (const bool vital : {false, true})
        for (uint32_t id = 1; id < 40; ++id) {
            uint32_t disturbed = 0, run = 0, longest = 0;
            for (uint32_t ms = 0; ms < 120000; ms += 10) {
                const bool on = glitch_at(id, vital, ms).kind != Glitch::None;
                disturbed += on;
                run = on ? run + 10 : 0;
                longest = std::max(longest, run);
            }
            CHECK(disturbed > 0);
            CHECK(disturbed < 12000 * (vital ? 8 : 30) / 100);
            CHECK(longest <= (vital ? 300u : 1600u));
        }
}
