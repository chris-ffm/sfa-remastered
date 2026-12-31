#pragma once
// Camera travel on the change bridge ↔ main viewer (action 24): the camera travels through the viewer, frame and consoles pass by in perspective,
// on passing through a short blue glow with blur and colour fringes. Picture only: the game keeps running and has already switched.
#include "formats/image.hpp"
#include "gl.hpp"
#include "screen2d.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sfa::remaster {

class Passage {
public:
    enum class View { Other, Bridge, Screen };
    static constexpr uint32_t kDuration = 800;   // ms
    bool init(std::string& err);
    void update(View now, uint32_t ms);          // per frame before drawing
    bool running() const { return view_ != View::Other && at_ != goal(); }
    View view() const { return view_; }
    float at() const { return at_; }             // 0 = bridge, 1 = main viewer
    // hold the window content: the bridge picture, the space view of the main viewer without displays, the main viewer including displays
    enum Layer { kBridge, kScene, kScreen };
    void keep(Layer layer, int win_w, int win_h);
    GLuint kept(Layer layer) const { return tex_[layer]; }
    void keep_window(const formats::Rgba& bridge);   // where the bridge picture (640 × 480) lets the space view through
    void draw(const Rect& bridge, const Rect& screen, int win_w, int win_h);
    // travel in space (chase_camera.hpp): draws kScene with blur towards the picture centre and blue glow, above it kScreen with the opacity hud
    void draw_rush(const Rect& screen, float blur, float glow, float hud, int win_w, int win_h);

private:
    float goal() const { return view_ == View::Screen ? 1.f : 0.f; }
    View view_ = View::Other;
    uint32_t last_ = 0;
    float at_ = 0;
    GLuint prog_ = 0, rush_ = 0, vao_ = 0, tex_[3] = {}, mask_tex_ = 0;
    int w_[3] = {}, h_[3] = {};
    std::vector<uint8_t> mask_;
};

} // namespace sfa::remaster
