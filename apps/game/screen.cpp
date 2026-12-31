#include "screen.hpp"

#include <algorithm>
#include <cmath>

namespace sfa {

bool GameScreen::open(const char* title, int w, int h, bool hidden, std::string& note) {
    const SDL_WindowFlags hide = hidden ? SDL_WINDOW_HIDDEN : 0;
#ifdef SFA_REMASTER
    remaster::Display::prepare_window();
    win_ = SDL_CreateWindow(title, w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | hide);
    std::string err = win_ ? std::string() : SDL_GetError();
    gl_ = win_ && display_.open(win_, err);
    if (gl_) { note = display_.driver(); return true; }
    note = "remaster not available (" + err + ")";
    if (win_) SDL_DestroyWindow(win_);
#else
    note = "built without remaster (SFA_REMASTER=OFF)";
#endif
    win_ = SDL_CreateWindow(title, w, h, SDL_WINDOW_RESIZABLE | hide);
    ren_ = win_ ? SDL_CreateRenderer(win_, nullptr) : nullptr;
    tex_ = ren_ ? SDL_CreateTexture(ren_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 640, 480) : nullptr;
    if (!tex_) return false;
    SDL_SetRenderLogicalPresentation(ren_, 640, 480, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    return true;
}

void GameScreen::close() {
#ifdef SFA_REMASTER
    display_.close();
#endif
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
    win_ = nullptr; ren_ = nullptr; tex_ = nullptr;
}

std::string GameScreen::frame_rate(engine::Engine& game) {
    const int rate = rate_.frame(SDL_GetTicksNS());
    if (game.take_fps_request()) fps_ = !fps_;
    return fps_ ? std::to_string(rate) + " FPS" : std::string();
}

void GameScreen::show(const formats::Rgba& image, const std::string& corner) {
#ifdef SFA_REMASTER
    if (gl_) { display_.draw_image(image); return; }
#endif
    SDL_UpdateTexture(tex_, nullptr, image.data.data(), 640 * 4);
    SDL_RenderClear(ren_);
    SDL_RenderTexture(ren_, tex_, nullptr, nullptr);
    for (const float shadow : {1.f, 0.f}) {
        const auto grey = uint8_t(shadow > 0 ? 0 : 255);
        SDL_SetRenderDrawColor(ren_, grey, grey, grey, 255);
        if (!corner.empty()) SDL_RenderDebugText(ren_, 636 - 8 * float(corner.size()) + shadow, 468 + shadow, corner.c_str());
    }
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderPresent(ren_);
}

void GameScreen::present(engine::Engine& game) {
#ifdef SFA_REMASTER
    if (gl_) { display_.draw(game, frame_rate(game)); return; }
#endif
    last_ = game.frame();
    show(last_, frame_rate(game));
}

void GameScreen::present_overlay(const std::function<void(SDL_Renderer*)>& draw) {
#ifdef SFA_REMASTER
    if (gl_) last_ = display_.last();
#endif
    if (last_.data.empty()) last_ = {640, 480, std::vector<uint8_t>(640 * 480 * 4, 0)};
    formats::Rgba img = last_;
    for (size_t i = 3; i < img.data.size(); i += 4) img.data[i] = 255;
    SDL_Surface* s = SDL_CreateSurfaceFrom(640, 480, SDL_PIXELFORMAT_RGBA32, img.data.data(), 640 * 4);
    if (SDL_Renderer* r = s ? SDL_CreateSoftwareRenderer(s) : nullptr) {
        draw(r);
        SDL_RenderPresent(r);
        SDL_DestroyRenderer(r);
    }
    SDL_DestroySurface(s);
    show(img);
}

void GameScreen::to_game(engine::Engine& game, float wx, float wy, int& x, int& y) const {
#ifdef SFA_REMASTER
    if (gl_) { display_.to_game(game, wx, wy, x, y); return; }
#endif
    (void)game;
    float fx = wx, fy = wy;
    SDL_RenderCoordinatesFromWindow(ren_, wx, wy, &fx, &fy);
    x = std::clamp(int(std::floor(fx)), 0, 639);
    y = std::clamp(int(std::floor(fy)), 0, 479);
}

void GameScreen::toggle_fullscreen() {
    if (SDL_SetWindowFullscreen(win_, !fullscreen_)) fullscreen_ = !fullscreen_;
}

bool GameScreen::has_remaster() const {
#ifdef SFA_REMASTER
    return gl_;
#else
    return false;
#endif
}

bool GameScreen::remaster() const {
#ifdef SFA_REMASTER
    return gl_ && display_.enabled();
#else
    return false;
#endif
}

void GameScreen::set_remaster(bool on, engine::Engine& game) {
    game.take_fps_request();   // commands replayed on loading a mission state switch nothing
#ifdef SFA_REMASTER
    if (!gl_) return;
    int w = 0, h = 0;
    SDL_GetWindowSize(win_, &w, &h);
    if (on && !display_.enabled() && !fullscreen_ && w == 640 && h == 480) {   // from the original window: as large as fits on the screen
        SDL_Rect area{0, 0, 1920, 1080};
        SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(win_), &area);
        const int nh = std::max(480, std::min(area.h * 85 / 100, area.w * 85 / 100 * 9 / 16));
        SDL_SetWindowSize(win_, nh * 16 / 9, nh);
        SDL_SetWindowPosition(win_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    display_.set_enabled(on, game);
#else
    (void)on; (void)game;
#endif
}

void GameScreen::set_model_dir(const std::string& dir) {
#ifdef SFA_REMASTER
    if (gl_) display_.set_model_dir(dir);   // without OpenGL there is nothing to load the weapon shaders into
#else
    (void)dir;
#endif
}

void GameScreen::replace_sound(engine::Engine::SoundPlay& sound, const engine::Engine& game) const {
#ifdef SFA_REMASTER
    if (gl_) display_.replace_sound(sound, game);
#else
    (void)sound; (void)game;
#endif
}

void GameScreen::import_models(const std::string& path, engine::Engine& game) {
#ifdef SFA_REMASTER
    if (gl_) display_.import_models(path, game);
#else
    (void)path; (void)game;
#endif
}

void GameScreen::start_shot(engine::Engine& game) {
#ifdef SFA_REMASTER
    if (gl_) display_.start_shot(game);
#else
    (void)game;
#endif
}

void GameScreen::toggle_models(engine::Engine& game) {
#ifdef SFA_REMASTER
    if (gl_) display_.toggle_models(game);
#else
    (void)game;
#endif
}

bool GameScreen::stop_shot() {
#ifdef SFA_REMASTER
    return gl_ && display_.stop_shot();
#else
    return false;
#endif
}

void GameScreen::toggle_chase(engine::Engine& game) {
#ifdef SFA_REMASTER
    if (gl_) display_.toggle_chase(game);
#else
    (void)game;
#endif
}

void GameScreen::note_update(double ms) {
#ifdef SFA_REMASTER
    if (gl_) display_.note_update(ms);
#else
    (void)ms;
#endif
}

void GameScreen::set_zoom(bool on) {
#ifdef SFA_REMASTER
    if (gl_) display_.set_zoom(on);
#else
    (void)on;
#endif
}

formats::Rgba GameScreen::screenshot(engine::Engine& game) {
#ifdef SFA_REMASTER
    if (gl_) return display_.screenshot(game, frame_rate(game));
#endif
    return game.frame();
}

} // namespace sfa
