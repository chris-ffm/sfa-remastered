#pragma once
// Window of the game: original picture 640 × 480, full screen and (build option SFA_REMASTER) the remaster rendering. With the remaster OpenGL draws
// both renderings, otherwise or if OpenGL 3.3 is missing the SDL renderer draws the original picture.
#include "engine/engine.hpp"
#include "frame_pace.hpp"

#include <SDL3/SDL.h>

#include <functional>
#include <string>

#ifdef SFA_REMASTER
#include "display.hpp"
#endif

namespace sfa {

class GameScreen {
public:
    bool open(const char* title, int w, int h, bool hidden, std::string& note);   // note: hint for the log
    void close();
    SDL_Window* window() const { return win_; }
    void present(engine::Engine& game);                                  // fetch and show frame()
    void present_overlay(const std::function<void(SDL_Renderer*)>& draw);   // picture shown last with an addition (loading display)
    void to_game(engine::Engine& game, float wx, float wy, int& x, int& y) const;   // window point → 640 × 480
    void toggle_fullscreen();
    bool has_remaster() const;
    bool remaster() const;
    void set_remaster(bool on, engine::Engine& game);                    // also after the change of the engine (mission state loaded)
    void set_model_dir(const std::string& dir);                          // storage of the BC models (remaster only), before set_remaster
    void import_models(const std::string& path, engine::Engine& game);   // command "import" of --control
    void replace_sound(engine::Engine::SoundPlay& sound, const engine::Engine& game) const;   // weapon sounds of the remaster
    void start_shot(engine::Engine& game);   // camera move around the ship, remaster only
    void toggle_models(engine::Engine& game);   // BC or original models, remaster only
    bool stop_shot();                        // false = none was running
    void toggle_chase(engine::Engine& game);                             // chase view (remaster only)
    void note_update(double ms);                                         // duration of Engine::update for the performance measurement
    void set_zoom(bool on);                                              // camera to the target (on) or back (remaster only)
    formats::Rgba screenshot(engine::Engine& game);

private:
    void show(const formats::Rgba& image, const std::string& corner = {});
    std::string frame_rate(engine::Engine& game);   // text for the corner of the window, console "fps"
    SDL_Window* win_ = nullptr;
    SDL_Renderer* ren_ = nullptr;
    SDL_Texture* tex_ = nullptr;
    formats::Rgba last_;
    bool fullscreen_ = false, fps_ = false;
    FrameRate rate_;
#ifdef SFA_REMASTER
    remaster::Display display_;
    bool gl_ = false;
#endif
};

} // namespace sfa
