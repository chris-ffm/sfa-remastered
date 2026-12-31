#pragma once
// Launcher: set up the game data, basic settings, info and licences. Own window with RmlUi, before the game and independent of it.
// The texts of the launcher are English only (decision 2026-12-29), therefore not through port_text; "Language" sets the language of the game.
#include <functional>
#include <string>

struct SDL_Window;

namespace sfa::launcher {

// Settings of the launcher (launcher.cfg in the save folder); language, volume and ship models are in options.cfg of the game
struct Choice {
    bool remaster = true;      // which start button (original or remaster); not stored, in the game Shift+F9 as before
    bool fullscreen = true;
    bool skip_intro = false;   // straight into the main menu (script mainmenu.int instead of main.int)
    bool debug = false;        // debug window as --debug
    int width = 1280, height = 960;   // window size
};
Choice load_choice(const std::string& saves);
void save_choice(const std::string& saves, const Choice& c);
int load_volume(const std::string& saves);              // 0..100: the larger of the two sliders of the game
void save_volume(const std::string& saves, int percent);   // keeps the ratio of music and effects

enum class Result { Start, Quit, Unavailable };   // Unavailable: no OpenGL 3.3
struct ModelImport { std::string text; bool bad = false; };   // text: one line per result
struct Setup {
    std::string data_base;     // folder above cd1-data
    std::string saves;
    std::string log;           // log in which to look for a crash; empty: no crash report
    bool has_remaster = true;
    std::function<ModelImport(const std::string& path)> import_model;   // take over a ZIP or folder with ship models; runs in a thread of its own
    std::function<int()> model_count;                                   // models taken over so far
};
Result run(const Setup& setup, Choice& choice);

void set_window_icon(SDL_Window* window);

} // namespace sfa::launcher
