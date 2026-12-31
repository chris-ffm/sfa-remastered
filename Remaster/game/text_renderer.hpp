#pragma once
// Game texts, dialog windows and display graphics (engine::TextLayer): windows and graphics (vector_graphics.hpp) as vector drawing, texts as the vector font "SFA Michroma Bold" at window resolution. Position and total width of every line come from the
// original font; every size is rasterised separately and set onto whole pixels, so that the edges stay sharp.
#include "engine/text_layer.hpp"
#include "gl.hpp"
#include "screen2d.hpp"
#include "symbol_renderer.hpp"
#include "plan_renderer.hpp"
#include "globe_renderer.hpp"
#include "wire_renderer.hpp"
#include "vector_graphics.hpp"

#include <array>
#include <bitset>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace sfa::remaster {

class TextRenderer {
public:
    TextRenderer();
    ~TextRenderer();
    bool init(std::string& err);
    std::bitset<256> chars() const;   // printable characters (Windows-1252)
    // ramp: fade and gamma (Engine::display_ramp) for the colours of the graphics; dst: area of the corresponding picture in the window
    void draw(const engine::TextLayer& layer, const formats::Rgba& ramp, const Rect& dst, int win_w, int win_h);
    void set_console_light(float gain) { console_gain_ = gain; }   // strength of the console lighting (backlight.hpp)
    void set_year(int year) { plans_.set_year(year); }
    void set_globe(const PlanetSurfaces::Maps& maps, PlanetLook::Kind kind) { globes_.set_surface(maps, kind); }   // planet of TextRun::kGlobe, for draw
    void set_language(int language) { german_ = language == engine::kLanguageGerman; }   // language of the game data: title in the main menu and loading picture
    void set_ambience(const Ambience& a) { tone_[0] = a.tone; tone_[1] = a.tone_red; }   // alarm light on the displays, for draw
    void set_pointer(bool on, bool wide, int x, int y) { pointer_ = {on, wide, x, y}; }   // for draw: brighten buttons under the pointer
    // mouse pointer above everything; dst: area with width × 480 original points
    void draw_pointer(const VectorGraphic& graphic, double x, double y, int width, const formats::Rgba& ramp, const Rect& dst, int win_w, int win_h);
    // text at the bottom right of the window, above everything; fit: size after the window instead of after the picture drawn last
    void draw_corner(const std::string& text, bool fit, int win_w, int win_h);
private:
    bool german_ = false;
    void set_scale(double scale);   // empties the atlas if another scale applies
    struct Glyph { int x = 0, y = 0, w = 0, h = 0, dx = 0, dy = 0; };   // position in the atlas, offset to the writing position
    const Glyph& glyph(double cap, unsigned char ch, int sub, int stretch);   // stretch: width in percent
    struct Font;                       // stb_truetype
    Font* font_ = nullptr;
    double scale_ = 0;                 // pixels per original point for which the atlas is valid
    std::map<std::tuple<int, int, int, int>, Glyph> glyphs_;
    std::vector<uint8_t> atlas_;
    int pen_x_ = 0, pen_y_ = 0, row_h_ = 0;
    bool dirty_ = false;
    std::vector<float> verts_;
    struct Place { double x0, y0, kx, ky; int win_w, win_h; };   // original picture in the program window
    // line with cap height cap, width width; stretch: largest character width in percent, 0 = fitted to width
    void add_line(const std::string& text, double cap, int stretch, double x, double baseline, double width, formats::Rgb color, size_t number, const Place& pl);
    void draw_shapes(const engine::TextLayer& layer, const std::vector<VectorGraphic>& graphics, const formats::Rgba& ramp, const Place& pl);
    void draw_shape_list(const std::vector<VectorShape>& shapes, const formats::Rgba& ramp, const std::array<float, 4>& clip, const std::array<float, 2>& origin, float scale);   // shape_prog_ active
    // button and grip: brightening under the pointer, afterglow after pressing (game time)
    struct Pointer { bool on = false, wide = false; int x = 0, y = 0; } pointer_;
    struct Feedback { Touch touch; uint32_t ms = 0; };
    std::map<std::string, Feedback> feedback_;
    Touch touch(const engine::TextRun& r, const std::string& name, bool pressed, bool wide);
    float console_gain_ = 1;
    std::vector<uint16_t> cover_;   // covering map in cover_tex_
    int cover_width_ = 0;
    float tone_[2] = {0, 0};
    SymbolRenderer symbols_;
    WireRenderer wires_;
    PlanRenderer plans_;
    GlobeRenderer globes_;
    struct { std::vector<std::array<float, 3>> points; formats::Lwo mesh; } rock_;   // asteroid shown last: points of its original model, net for the display
    GLuint window_prog_ = 0, shape_prog_ = 0;
    GLuint prog_ = 0, vao_ = 0, vbo_ = 0, atlas_tex_ = 0, cover_tex_ = 0;
};

} // namespace sfa::remaster
