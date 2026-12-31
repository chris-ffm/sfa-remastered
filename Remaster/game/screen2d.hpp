#pragma once
// Pictures of the port (640 × 480 from Engine::frame(), displays of the widescreen) in the window. Remaster: picture filters (smooth colour grid and film blocks,
// edge directed upscaling). Original rendering "sharp bilinear": integer upscaled, soft only at the pixel edges. Alpha 0 lets the space view underneath through.
#include "alert_light.hpp"
#include "formats/image.hpp"
#include "gl.hpp"

#include <array>
#include <string>
#include <vector>

namespace sfa::remaster {

struct Rect { int x = 0, y = 0, w = 0, h = 0; };
Rect fit_aspect(int win_w, int win_h, int num, int den);   // largest rectangle num:den centred in the window

// areas (whole tiles) in which two RGBA pictures differ, with the neighbouring tiles; without overlap. A tile is wider than the reach of all filters
inline constexpr int kTile = 16;
std::vector<Rect> changed_areas(const uint8_t* before, const uint8_t* now, int w, int h);

class Screen2D {
public:
    bool init(std::string& err);
    void draw(const formats::Rgba& image, const Rect& dst, int win_h, bool blend, bool enhance = false, bool palette = false, const Ambience& room = {}, bool console = false);   // console: put the radar field of the bridge into its perspective (console_view.hpp); enhance: picture filters instead of hard pixels; palette: menu in the colours from palette23.hpp with console light
    void set_strength(float filter, float console) { filter_ = filter; console_ = console; }   // picture filter (0 = off) and console lighting, 1 = default
private:
    // A picture that stays the same (menus, stations, bridge) is filtered and scaled only once: kept in window resolution, then only copied; if a
    // small part of it changes, only that is filtered anew. The alarm light is calculated on it in every frame.
    // Two of them, because the widescreen shows two pictures on top of each other
    struct Kept {
        std::vector<uint8_t> data;
        int width = 0, height = 0;
        std::array<float, 8> state{};   // size and strengths
        bool empty = false, ready = false, fine = false;   // empty: everything transparent; ready: tex holds the result; fine: tex with 16 bits
        GLuint raw = 0, pass[2] = {}, tex = 0;   // picture, after the filters 1 and 2, result
        int pass_w = 0, pass_h = 0, w = 0, h = 0;
        GLint format = 0;
    };
    std::array<Kept, 2> kept_;
    void show(const Kept& k, const Rect& dst, int win_h, bool blend, const Ambience& room);
    static void alert_uniforms(GLuint prog, const Ambience& room, bool on);
    GLuint show_prog_ = 0, lit_prog_ = 0;
    GLuint prog_ = 0, smooth_ = 0, block_ = 0, scale_ = 0, tex_ = 0, fbo_ = 0, vao_ = 0;
    float filter_ = 1, console_ = 1;
    GLint u_src_ = -1, u_scale_ = -1, u_size_ = -1;
    std::vector<uint8_t> premul_;
};

} // namespace sfa::remaster
