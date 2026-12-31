#include "debug_window.hpp"
#include <algorithm>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <filesystem>
#include <map>
#include <string>

namespace sfa {

namespace {

SDL_WindowID event_window(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: return e.key.windowID;
    case SDL_EVENT_TEXT_INPUT: return e.text.windowID;
    case SDL_EVENT_MOUSE_MOTION: return e.motion.windowID;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: return e.button.windowID;
    case SDL_EVENT_MOUSE_WHEEL: return e.wheel.windowID;
    default: break;
    }
    if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) return e.window.windowID;
    return 0;
}

// font with umlauts: the built-in ImGui font only knows ASCII
void load_font() {
    ImGuiIO& io = ImGui::GetIO();
    for (const char* p : {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/System/Library/Fonts/Supplemental/Arial.ttf",
                          "/Library/Fonts/Arial.ttf", "C:\\Windows\\Fonts\\segoeui.ttf"}) {
        std::error_code ec;
        if (std::filesystem::exists(p, ec) && io.Fonts->AddFontFromFileTTF(p, 15.0f)) return;
    }
    io.Fonts->AddFontDefault();
}


const ImVec4 kAssumed(1.f, 0.8f, 0.3f, 1.f);

// per resource in the power grid: state and buttons destroy/repair (port addition)
void draw_resource_buttons(const engine::ShipInst& sh, int index, std::optional<DebugWindow::ResourceAction>& action) {
    if (sh.power.res.empty() || !ImGui::CollapsingHeader("Destroy/repair systems", ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (!ImGui::BeginTable("##res", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) return;
    ImGui::TableSetupColumn("System");
    ImGui::TableSetupColumn("State");
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    for (const auto& r : sh.power.res) {
        ImGui::PushID(r.name.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.name.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%.0f %%%s", double(r.health) * 100.0, r.destroyed ? ", destroyed" : "");
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(r.destroyed);
        if (ImGui::SmallButton("Destroy")) action = DebugWindow::ResourceAction{index, r.name, true};
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!r.destroyed && r.health >= 1.f);
        if (ImGui::SmallButton("Repair")) action = DebugWindow::ResourceAction{index, r.name, false};
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void draw_ships(const engine::Engine& eng, std::optional<DebugWindow::ResourceAction>& action) {
    const auto ships = engine::debug_ships(eng.ships(), eng.player());
    if (ships.empty()) ImGui::TextUnformatted("no ships loaded");
    if (ImGui::BeginTabBar("ships", ImGuiTabBarFlags_FittingPolicyScroll)) {
        for (const auto& s : ships) {
            const std::string tab = s.title + "##" + std::to_string(s.index);
            if (!ImGui::BeginTabItem(tab.c_str())) continue;
            ImGui::BeginChild("rows");
            std::string group;
            bool open = false;
            for (size_t i = 0; i <= s.rows.size(); ++i) {
                const bool new_group = i == s.rows.size() || s.rows[i].group != group;
                if (new_group && open) ImGui::EndTable();
                if (i == s.rows.size()) break;
                const auto& r = s.rows[i];
                if (new_group) {
                    group = r.group;
                    open = ImGui::CollapsingHeader(group.c_str(), ImGuiTreeNodeFlags_DefaultOpen)
                           && ImGui::BeginTable(("##t" + group).c_str(), 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable);
                }
                if (!open) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(r.label.c_str());
                ImGui::TableNextColumn();
                if (r.assumed) ImGui::TextColored(kAssumed, "%s", r.value.c_str());
                else ImGui::TextUnformatted(r.value.c_str());
            }
            if (s.index >= 0 && size_t(s.index) < eng.ships().size()) draw_resource_buttons(eng.ships()[size_t(s.index)], s.index, action);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

// enemy AI: one line per ship, plan of the port yellow if it is the simplified steering
void draw_ai(engine::Engine& eng) {
    const auto rows = engine::debug_ai(eng.ships(), eng.player(), true);   // plan tree AI is permanently on
    if (rows.empty()) { ImGui::TextUnformatted("no AI ships"); return; }
    static const char* kHead[] = {"Ship", "System", "Command", "Plan in the port", "Target", "Distance", "Level", "Alert", "Speed", "State"};
    if (!ImGui::BeginTable("ai", 10, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
                           ImVec2(0, ImGui::GetFrameHeightWithSpacing() * float(std::min<size_t>(rows.size(), 12) + 1) + 4.f)))
        return;
    ImGui::TableSetupScrollFreeze(1, 1);
    for (const char* h : kHead) ImGui::TableSetupColumn(h);
    ImGui::TableHeadersRow();
    for (const auto& r : rows) {
        ImGui::TableNextRow();
        for (const std::string* v : {&r.ship, &r.system, &r.command, &r.plan, &r.target, &r.distance, &r.stage, &r.alert, &r.speed, &r.state}) {
            ImGui::TableNextColumn();
            if (v == &r.plan && r.plan_assumed) ImGui::TextColored(kAssumed, "%s", v->c_str());
            else ImGui::TextUnformatted(v->c_str());
        }
    }
    ImGui::EndTable();
    for (const auto& r : rows) {
        const game::PlanAgent* a = eng.plan_agent(r.index);
        if (!a) continue;
        if (ImGui::CollapsingHeader(("Plan tree " + r.ship).c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            for (const auto& l : engine::debug_plan_lines(*a, 40)) ImGui::TextUnformatted(l.c_str());
    }
}

void lines(const std::vector<std::string>& v, const char* empty) {
    if (v.empty()) ImGui::TextDisabled("%s", empty);
    for (const auto& l : v) ImGui::TextUnformatted(l.c_str());
}

// story script: scripts of the VM, timers of the engine, external variables, end of the log
void draw_story(const engine::Engine& eng) {
    ImGui::BeginChild("story");
    const auto& host = eng.debug_script_host();
    if (ImGui::CollapsingHeader("Scripts", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto scripts = engine::debug_scripts(host);
        if (scripts.empty()) ImGui::TextDisabled("no script loaded");
        for (size_t i = 0; i < scripts.size(); ++i) {
            const auto& d = scripts[i];
            ImGui::PushID(int(i));
            if (ImGui::TreeNodeEx("s", ImGuiTreeNodeFlags_DefaultOpen, "%s  –  %s  –  %s", d.name.c_str(), d.proc.c_str(), d.state.c_str())) {
                ImGui::Text("ip %s, stack %s, %s", d.ip.c_str(), d.stack.c_str(), d.links.c_str());
                lines(d.triggers, "no pending calls");
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    if (ImGui::CollapsingHeader("Timers", ImGuiTreeNodeFlags_DefaultOpen))
        lines(engine::debug_timer_lines(eng.debug_timers(), eng.debug_now()), "none");
    if (ImGui::CollapsingHeader("External variables"))
        lines(engine::debug_extvar_lines(host), "none");
    if (ImGui::CollapsingHeader("Log (last 200 lines)", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto& log = eng.log();
        for (size_t i = log.size() > 200 ? log.size() - 200 : 0; i < log.size(); ++i) ImGui::TextUnformatted(log[i].c_str());
    }
    ImGui::EndChild();
}

// static analysis per script file, computed once
const script::ScriptAnalysis& analysis_of(const script::Script& sc) {
    static std::map<std::string, script::ScriptAnalysis> cache;
    auto it = cache.find(sc.name);
    if (it == cache.end()) it = cache.emplace(sc.name, script::analyse_script(sc.file())).first;
    return it->second;
}

// mission: live state at the top, below it the objective chains and the readable version of the procedures of the chosen script
void draw_mission(const engine::Engine& eng) {
    const auto& host = eng.debug_script_host();
    static std::string chosen;
    static char filter[64] = "";
    static std::string proc;
    const script::Script* sc = nullptr;
    for (size_t i = 0; i < host.count() && !sc; ++i) if (host.at(i)->name == chosen) sc = host.at(i);
    for (size_t i = 0; i < host.count() && !sc; ++i) if (!analysis_of(*host.at(i)).objectives.empty()) sc = host.at(i);   // default: first script with objective commands
    if (!sc && host.count()) sc = host.at(0);
    if (ImGui::BeginCombo("Script", sc ? sc->name.c_str() : "-")) {
        for (size_t i = 0; i < host.count(); ++i)
            if (ImGui::Selectable((host.at(i)->name + "##" + std::to_string(i)).c_str(), host.at(i) == sc)) { chosen = host.at(i)->name; proc.clear(); }
        ImGui::EndCombo();
    }
    ImGui::BeginChild("mission");
    if (ImGui::CollapsingHeader("Objectives (live)", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto goals = engine::debug_goals(eng.ships());
        if (goals.empty()) ImGui::TextDisabled("no objectives");
        else if (ImGui::BeginTable("goals", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable)) {
            for (const char* h : {"Ship", "Id", "State", "Visible", "Text"}) ImGui::TableSetupColumn(h);
            ImGui::TableHeadersRow();
            for (const auto& g : goals) {
                ImGui::TableNextRow();
                for (const std::string& v : {g.ship, g.id, g.state, std::string(g.visible ? "ja" : "no"), g.text}) { ImGui::TableNextColumn(); ImGui::TextUnformatted(v.c_str()); }
            }
            ImGui::EndTable();
        }
    }
    if (ImGui::CollapsingHeader("Billboards (live)", ImGuiTreeNodeFlags_DefaultOpen)) lines(engine::debug_billboard_lines(eng.debug_billboards()), "none");
    if (ImGui::CollapsingHeader("Callbacks (live)", ImGuiTreeNodeFlags_DefaultOpen)) lines(engine::debug_handler_lines(eng.debug_handlers(), eng.ships()), "none");
    if (ImGui::CollapsingHeader("Pending calls (live)", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& d : engine::debug_scripts(host)) if (sc && d.name == sc->name) lines(d.triggers, "no time/condition calls");
        lines(engine::debug_timer_lines(eng.debug_timers(), eng.debug_now()), "no timers of the engine");
    }
    if (!sc) { ImGui::EndChild(); return; }
    const auto& an = analysis_of(*sc);
    const engine::DebugLookup live = engine::debug_lookup(*sc, host);
    if (ImGui::CollapsingHeader("Objective chains (from the script code; [ ] = current value)", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto chains = engine::debug_goal_chains(an, live);
        if (chains.empty()) ImGui::TextDisabled("no objective commands in %s", sc->name.c_str());
        for (const auto& c : chains)
            if (ImGui::TreeNode(c.id.c_str())) { lines(c.lines, ""); ImGui::TreePop(); }
    }
    if (ImGui::CollapsingHeader("Procedures")) {
        ImGui::InputText("Filter", filter, sizeof filter);
        ImGui::BeginChild("plist", ImVec2(220, 420), ImGuiChildFlags_Borders);
        std::string f = filter;
        std::transform(f.begin(), f.end(), f.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
        for (const auto& p : an.procs) {
            std::string n = p.name;
            std::transform(n.begin(), n.end(), n.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
            if (!f.empty() && n.find(f) == std::string::npos) continue;
            if (ImGui::Selectable(p.name.c_str(), p.name == proc)) proc = p.name;
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("pcode", ImVec2(0, 420), ImGuiChildFlags_Borders);
        for (const auto& p : an.procs) {
            if (p.name != proc) continue;
            ImGui::Text("%s (%u arguments)", p.name.c_str(), p.nargs);
            lines(engine::debug_callers(an, p.name, live), "");
            ImGui::Separator();
            for (const auto& l : p.lines) ImGui::TextUnformatted(engine::debug_annotate(l, live).c_str());
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

} // namespace

bool DebugWindow::open(SDL_Window* game) {
    win_ = SDL_CreateWindow("SFA Debug", 560, 720, SDL_WINDOW_RESIZABLE);
    if (!win_) return false;
    int x = 0, y = 0, w = 0, h = 0;
    if (game && SDL_GetWindowPosition(game, &x, &y) && SDL_GetWindowSize(game, &w, &h)) SDL_SetWindowPosition(win_, x + w + 8, y);
    ren_ = SDL_CreateRenderer(win_, nullptr);
    if (!ren_) { SDL_DestroyWindow(win_); win_ = nullptr; return false; }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;     // no imgui.ini in the game folder
    io.MouseDrawCursor = true;    // the game hides the system pointer
    ImGui::StyleColorsDark();
    load_font();
    ImGui_ImplSDL3_InitForSDLRenderer(win_, ren_);
    ImGui_ImplSDLRenderer3_Init(ren_);
    return true;
}

void DebugWindow::close() {
    if (!win_) return;
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(ren_);
    SDL_DestroyWindow(win_);
    win_ = nullptr; ren_ = nullptr;
}

bool DebugWindow::owns(const SDL_Event& e) const {
    return win_ && event_window(e) == SDL_GetWindowID(win_);
}

void DebugWindow::process(const SDL_Event& e) {
    if (!win_) return;
    if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && owns(e)) { SDL_HideWindow(win_); visible_ = false; return; }
    ImGui_ImplSDL3_ProcessEvent(&e);
}

DebugWindow::SnapshotAction DebugWindow::draw(engine::Engine& eng, const engine::DebugClock& clock, uint32_t game_ms, int load_percent) {
    if (!win_ || !visible_) return SnapshotAction::None;
    SnapshotAction action = SnapshotAction::None;
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("Debug", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    if (load_percent >= 0) {
        ImGui::TextUnformatted("Load mission state");
        ImGui::ProgressBar(float(load_percent) / 100.f);
        ImGui::TextUnformatted("Esc to cancel");
    } else {
        if (clock.paused()) ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "PAUSE");
        else ImGui::TextUnformatted("running");
        ImGui::SameLine();
        ImGui::Text("  Game time %.3f s   F4 pause, Shift+F4 single step", double(game_ms) / 1000.0);
        if (ImGui::Button("Save snapshot")) action = SnapshotAction::Save;
        ImGui::SameLine();
        if (ImGui::Button("Load snapshot")) action = SnapshotAction::Load;
        ImGui::TextColored(kAssumed, "yellow = value from an assumption of the port, not proven from the original");
        ImGui::Separator();

        if (ImGui::BeginTabBar("main")) {
            if (ImGui::BeginTabItem("Ships")) { draw_ships(eng, resource_action_); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Enemy AI")) { draw_ai(eng); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Mission")) { draw_mission(eng); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Story script")) { draw_story(eng); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    ImGui::Render();
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), ren_);
    SDL_RenderPresent(ren_);
    return action;
}

} // namespace sfa
