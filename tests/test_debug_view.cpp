#include "engine/debug_view.hpp"
#include "test.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace sfa::engine;

namespace {
ShipInst ship(const std::string& name) { ShipInst s; s.name = name; s.def.id = name.substr(0, 3); return s; }
const DebugRow* row(const DebugShip& d, const std::string& label) {
    for (const auto& r : d.rows) if (r.label == label) return &r;
    return nullptr;
}
}

TEST("Debug window: the player ship is on the first tab, then all others in list order") {
    ShipList v{ship("Alpha"), ship("Banting"), ship("Khyzag")};
    v[2].deleted = true;
    v[0].combat.target = 2;
    const auto d = debug_ships(v, 1);
    CHECK(d.size() == 3);
    CHECK(d[0].index == 1 && d[0].title == "Own: Banting");
    CHECK(d[1].index == 0 && d[2].index == 2);
    CHECK(d[2].title == "Khyzag (deleted)");
    const DebugRow* z = row(d[1], "Target");
    CHECK(z && z->value == "2 Khyzag");
    const DebugRow* a = row(d[0], "Alert level");
    CHECK(a && !a->assumed);   // alert levels are proven from the original (0x52b3c0 / 0x52049b)
    const DebugRow* r = row(d[0], "Hull");
    CHECK(r && r->value == "100.0 %" && !r->assumed);
}

TEST("Debug window: without a player ship all ships come in order") {
    ShipList v{ship("Alpha"), ship("Banting")};
    const auto d = debug_ships(v, -1);
    CHECK(d.size() == 2 && d[0].index == 0 && d[0].title == "Alpha");
}

TEST("Debug clock: runs along, stands in the pause, single step advances by one flight tick") {
    DebugClock c;
    CHECK(c.advance(1000) == 1000);
    CHECK(c.advance(1050) == 1050);
    c.toggle_pause();
    CHECK(c.advance(2000) == 1050);           // pause: real time goes on, game time does not
    c.step();
    CHECK(c.advance(2010) == 1050 + DebugClock::kStepMs);
    CHECK(c.advance(2500) == 1050 + DebugClock::kStepMs);   // only one step per press
    c.toggle_pause();
    CHECK(c.advance(2600) == 1150 + DebugClock::kStepMs);   // goes on without a jump
    c.step();                                  // without pause no effect
    CHECK(c.advance(2700) == 1250 + DebugClock::kStepMs);
}

TEST("Debug window enemy AI: player missing, plan follows the order of step_ai, port simplifications yellow") {
    ShipList v{ship("Alpha"), ship("Banting"), ship("Khyzag"), ship("Tot")};
    v[3].deleted = true;
    v[1].ai_goto.on = true;
    v[1].ai_follow.on = true;   // goto takes precedence
    v[2].combat.target = 0;
    v[2].flight.pos[0] = 300;
    const auto a = debug_ai(v, 0);
    CHECK(a.size() == 2);
    CHECK(a[0].index == 1 && a[0].plan == "GoToPlan" && !a[0].plan_assumed);
    CHECK(a[1].index == 2 && a[1].plan == "no plan (+0x40c = 0)" && !a[1].plan_assumed);   // without a command no plan (0x482750)
    CHECK(a[1].target == "0 Alpha" && a[1].distance == "300");

    v[1].ai_goto.on = false;
    v[1].ai_follow.on = false;
    v[1].ai_action = "attack";
    v[2].ai_action = "off";
    const auto b = debug_ai(v, 0);
    CHECK(b[0].plan == "plan tree PRoot" && !b[0].plan_assumed);
    CHECK(b[1].plan == "off (paused)" && !b[1].plan_assumed);
}

TEST("Debug window mission: objective chains from M01X – objective command through the wrapper, condition, trigger up to the handler") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) throw test::Skipped{"no game data"};
    const auto a = sfa::script::analyse_script(sfa::script::load_int_file("gamefiles/cd1-data/SCRIPTS/M01X.INT"));
    const auto chains = debug_goal_chains(a, {}, 4);
    if (std::getenv("SFA_CHAINS")) for (auto& c : chains) { std::printf("== %s\n", c.id.c_str()); for (auto& l : c.lines) std::printf("  %s\n", l.c_str()); }
    CHECK(chains.size() == 7);
    const DebugGoalChain* two = nullptr;
    for (const auto& c : chains) if (c.id == "Objective 2") two = &c;
    CHECK(two != nullptr);
    if (!two) return;
    auto has = [&](const std::string& s) { for (const auto& l : two->lines) if (l.find(s) != std::string::npos) return true; return false; };
    CHECK(has("create, visible 0 in start (via shipAddObjectiveS)"));
    CHECK(has("state 2 green in passObjectiveTwo (via shipSetObjectiveStateS)  if ((g94 != 2) && (g94 != 0))"));
    CHECK(has("← minedestroy1: passObjectiveTwo()  if (g85 > 14)"));
    CHECK(has("← ssBegins1222: shipdeathhandler(g102, s01Local00Death)"));
    CHECK(has("visible 1 in showObjectiveTwo"));
}
