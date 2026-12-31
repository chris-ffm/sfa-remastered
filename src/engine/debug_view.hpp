#pragma once
// Debug window (port addition, not in the original): state values of all ships as lines, and a game clock with pause.
// Without SDL and without ImGui so that it stays testable; the display is in apps/game/debug_window.cpp.
#include "engine/engine.hpp"
#include "script/analysis.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::engine {

struct DebugRow {
    std::string group, label, value;
    bool assumed = false;   // value comes from a port assumption (not proven from the original)
};

struct DebugShip {
    int index = -1;         // Index in Engine::ships()
    std::string title;      // tab: name and system
    std::vector<DebugRow> rows;
};

// player ship first, then all others in the order of ships (deleted ones included, marked)
std::vector<DebugShip> debug_ships(const ShipList& ships, int player);

// tab "enemy AI": one line per ship except the player (deleted ones left out). plan = which AI branch of the port
// (Engine::step_ai) steers the ship in this tick, checked in the same order; plan_assumed = simplified port steering.
struct DebugAi {
    int index = -1;
    std::string ship, system, command, plan, target, distance, stage, alert, speed, state;
    bool plan_assumed = false;
};
std::vector<DebugAi> debug_ai(const ShipList& ships, int player, bool plan_ai = true);
// plan tree AI of a ship: first line the path of the running nodes (root → running child +0x30), then the last n log lines
std::vector<std::string> debug_plan_lines(const game::PlanAgent& a, size_t n);

// tab "story script": state per loaded script, timers of the engine, external variables
struct DebugScript {
    std::string name, state, proc, ip, stack, links;
    std::vector<std::string> triggers;   // waiting timed/conditional calls and queued calls
};
std::vector<DebugScript> debug_scripts(const script::ScriptHost& host);
std::vector<std::string> debug_timer_lines(const std::vector<Engine::DebugTimer>& timers, uint32_t now);
std::vector<std::string> debug_extvar_lines(const script::ScriptHost& host);

// tab "mission": live state (objectives, billboards, callbacks) and the static script analysis as objective chains
struct DebugGoal { std::string ship, id, text, state; bool visible = false; };
std::vector<DebugGoal> debug_goals(const ShipList& ships);           // all objectives of all ships (list ship+0x4c0)
std::string debug_goal_state(int state);                              // 1 grey, 2 green, 3 red (colours of the communication station)
std::vector<std::string> debug_handler_lines(const std::vector<Engine::DebugHandler>& h, const ShipList& ships);
std::vector<std::string> debug_billboard_lines(const std::vector<Engine::DebugBillboard>& b);
// live value of an identifier from the readable version (gN, $Name); empty = unknown
using DebugLookup = std::function<std::string(const std::string&)>;
DebugLookup debug_lookup(const script::Script& s, const script::ScriptHost& host);
std::string debug_annotate(const std::string& text, const DebugLookup& live);   // appends "[g93=1, $x=0]"
// per objective id: every objective command with its condition, below it indented the triggers (callers, handlers, timed calls) up to depth levels
struct DebugGoalChain { std::string id; std::vector<std::string> lines; };
std::vector<DebugGoalChain> debug_goal_chains(const script::ScriptAnalysis& a, const DebugLookup& live, int depth = 4);
// triggers of a procedure (one level): "caller: statement  if …"
std::vector<std::string> debug_callers(const script::ScriptAnalysis& a, const std::string& proc, const DebugLookup& live);

// game clock for pause and single step: runs with real time, stands in the pause, one step = one flight tick
class DebugClock {
public:
    static constexpr uint32_t kStepMs = 50;   // = 1000 / kTicksPerSecond (20): one step triggers exactly one flight tick
    uint32_t advance(uint32_t real_ms);       // new game time
    void restore(uint32_t game, uint32_t real) { game_ = game; last_real_ = real; steps_ = 0; started_ = true; }
    void toggle_pause() { paused_ = !paused_; }
    void step() { if (paused_) ++steps_; }
    bool paused() const { return paused_; }
private:
    bool started_ = false, paused_ = false;
    uint32_t last_real_ = 0, game_ = 0;
    int steps_ = 0;
};

} // namespace sfa::engine
