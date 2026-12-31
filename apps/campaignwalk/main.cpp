// sfa-campaignwalk: checks one node of the campaign without a window. CONTROL.INT starts with currentNode = N, the node spawns the
// ground script gNNx.int; films and messages are skipped with the space bar, in choice windows the first option applies, in the
// ground menu CONTINUE (520, 273). If the briefing of the mission is running (mNNx.int:doBriefing), the tool calls the debriefing
// after 60 s of game time without an open dialog (debriefing; M18 calls it deBriefing, scripts look up names case insensitively) and
// waits for the return to the ground menu (simstop, endDeBriefing, exit of the mission script, ground script).
// Usage: sfa-campaignwalk <data root> <node> [name=value ...]   (name=value: external variables, e.g. Next_Study_Scene=70 from G22)
// Output: lines "! …" for errors in the log, final line "node<N>: <result>"; returns 0 if the return succeeded.
#include "engine/engine.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using sfa::engine::Engine;

namespace {
bool is_error(const std::string& l) {
    if (l.find("sound not found") != std::string::npos) return false;   // voices without a file (on no CD, silent as in the original)
    for (const char* k : {"not implemented", "unknown", "error", "not found", "Error"})
        if (l.find(k) != std::string::npos) return true;
    return false;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: sfa-campaignwalk <data root> <node> [name=value ...]\n"); return 2; }
    const int node = std::atoi(argv[2]);
    Engine e(argv[1]);
    e.debug_set_subtitles(true);
    e.start("control.int");
    e.debug_cmd("setvar currentNode " + std::to_string(node));
    for (int i = 3; i < argc; ++i) {
        const std::string v = argv[i];
        const size_t eq = v.find('=');
        if (eq != std::string::npos) e.debug_cmd("setvar " + v.substr(0, eq) + " " + v.substr(eq + 1));
    }
    std::string result = "time limit", mission;
    size_t seen = 0;
    uint32_t brief_t = 0;
    bool called = false, back = false;
    for (uint32_t t = 0; t <= 1200000 && !back; t += 20) {
        e.update(t);
        if (e.dialog_active() && !e.dialog_film_loading()) {
            e.key(44);
            int x = 0, y = 0;
            if (e.dialog_option_point(0, x, y)) { e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); }
        }
        for (; seen < e.log().size(); ++seen) {
            const std::string& l = e.log()[seen];
            if (is_error(l)) std::printf("! %s\n", l.c_str());
            if (l.find("mainmenu(set") != std::string::npos) {
                if (called) { result += " | back in the ground menu"; back = true; break; }
                e.mouse_move(520, 273); e.mouse_button(520, 273, true, 1); e.mouse_button(520, 273, false, 1);   // CONTINUE
            }
            if (l.find("credits:") != std::string::npos) { result += " | credits"; t = 1200000; break; }
            if (mission.empty() && l.find(":doBriefing") != std::string::npos) {
                mission = l.substr(0, l.find(':'));
                if (const size_t sp = mission.rfind(' '); sp != std::string::npos) mission = mission.substr(sp + 1);
                result = "Briefing " + mission;
                brief_t = t;
            }
        }
        if (!mission.empty() && !called && t > brief_t + 60000 && !e.dialog_active()) {
            called = e.debug_call(mission, "debriefing") || e.debug_call(mission, "deBriefing");
            result += called ? " | debriefing" : " | debriefing missing";
            if (!called) break;
        }
    }
    std::printf("node%d: %s\n", node, result.c_str());
    return back ? 0 : 1;
}
