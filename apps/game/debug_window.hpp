#pragma once
// Debug window of the port (start switch --debug, not in the original): second SDL window with Dear ImGui,
// one tab per ship with the values from engine::debug_ships().
#include "engine/debug_view.hpp"

#include <SDL3/SDL.h>

#include <optional>
#include <string>

namespace sfa {

class DebugWindow {
public:
    bool open(SDL_Window* game);                    // window to the right of the game window, create renderer and ImGui; false on error
    void close();
    bool is_open() const { return win_ != nullptr; }
    bool owns(const SDL_Event& e) const;            // the event belongs to this window (do not pass it on to the game)
    void process(const SDL_Event& e);               // event to ImGui; closing hides the window
    enum class SnapshotAction { None, Save, Load };
    SnapshotAction draw(engine::Engine& eng, const engine::DebugClock& clock, uint32_t game_ms, int load_percent = -1);
    // button "Destroy"/"Repair" on a resource; the caller records it for the mission state and carries it out
    struct ResourceAction { int ship = -1; std::string name; bool destroy = false; };
    std::optional<ResourceAction> take_resource_action() { auto a = std::move(resource_action_); resource_action_.reset(); return a; }

private:
    SDL_Window* win_ = nullptr;
    SDL_Renderer* ren_ = nullptr;
    bool visible_ = true;
    std::optional<ResourceAction> resource_action_;
};

} // namespace sfa
