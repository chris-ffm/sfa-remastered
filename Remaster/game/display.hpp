#pragma once
// Remaster rendering of the game: the only interface apps/game uses (only with the build option SFA_REMASTER). Draws the picture of the
// engine into an OpenGL window of any size; switched on, the space view comes anew from the GPU, otherwise it is the original picture.
#include "engine/engine.hpp"

#include <memory>
#include <string>

struct SDL_Window;

namespace sfa::remaster {

class Display {
public:
    Display();
    ~Display();
    static void prepare_window();                       // GL attributes, before SDL_CreateWindow(… SDL_WINDOW_OPENGL …)
    bool open(SDL_Window* win, std::string& err);       // create context and shaders
    void close();
    void set_enabled(bool on, engine::Engine& game);    // switch in the running game; also call after a change of the engine
    bool enabled() const;
    void set_model_dir(const std::string& dir);         // folder of the BC models (model_library.hpp), before set_enabled
    void import_models(const std::string& path, engine::Engine& game);   // ZIP or folder (console of --control); result on the page MODELS and in the log
    // import without a game (launcher): one line per result, in English
    struct ModelImport { std::string text; bool complete = true; };      // complete: nothing was rejected
    static ModelImport import_models(const std::string& dir, const std::string& path);
    static int model_count(const std::string& dir);
    void replace_sound(engine::Engine::SoundPlay& sound, const engine::Engine& game) const;   // weapon sounds from a package of the player
    const formats::Rgba& last() const;                  // picture of the engine shown last (640×480)
    void draw(engine::Engine& game, const std::string& corner = {});   // fetch and show game.frame(); corner: text at the bottom right of the window
    void draw_image(const formats::Rgba& image);        // finished 640×480 picture (loading display)
    void to_game(engine::Engine& game, float wx, float wy, int& x, int& y) const;   // Fensterpunkt → 640×480
    void toggle_chase(engine::Engine& game);            // chase view instead of the view from the ship, is stored (chase_camera.hpp)
    void start_shot(engine::Engine& game);              // next camera move that fits the surroundings (camera_shots.hpp)
    void toggle_models(engine::Engine& game);           // assigned BC models or the original ones, is stored
    bool stop_shot();                                   // cut back; false = none was running
    void note_update(double ms);                        // duration of Engine::update for the measurement (frame_bench.hpp)
    void set_zoom(bool on);                             // the camera flies to the target (on) or back
    formats::Rgba screenshot(engine::Engine& game, const std::string& corner = {});     // picture in window size without showing it
    std::string driver() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

} // namespace sfa::remaster
