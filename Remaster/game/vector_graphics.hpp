#pragma once
// Display graphics of the game as vector drawing. Coordinates in original points of the respective template (top left corner = 0, 0).
// The measures of the radar and frame graphics are computed back from the edge smoothing of the templates, the colours are their palette colours.
#include "engine/text_layer.hpp"
#include "formats/image.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace sfa::remaster {

inline constexpr uint32_t kAlertCycle = 2000;   // ms per cycle of the alert display; the alarm light (alert_light.cpp) fluctuates at the same pace

struct VectorShape {
    enum Kind { Fill, Stroke, Ring, Box, Scale };      // polygon, polyline, ellipse ring, box, tick scale
    static constexpr size_t kMaxPoints = 32;
    Kind kind = Fill;
    std::vector<std::array<float, 2>> points;   // Ring: centre, outer and inner radius (inner 0 = filled)
                                                // Box: corners, radii (top left, top right), (bottom right, bottom left), (open sides, 0)
                                                // Scale: (axis x, y top), (distance of the strokes from the axis, y bottom), (divisions, 1 = left only/2 = both sides), (every how many strokes medium, long), (length short, medium), (long, 0)
    float width = 1;                            // Stroke: line width; Box: wall thickness inwards, 0 = filled
    std::array<formats::Rgb, 2> color{};        // gradient from from to to
    std::array<float, 2> alpha{1, 1};
    std::array<float, 2> from{0, 0}, to{1, 0};
};
// symbol from Remaster/symbols (outline with holes) as a badge in space: symbol measure · scale, origin at (x, y)
struct VectorSymbol {
    std::string name;
    double x = 0, y = 0, scale = 1;
    double roll = 0, turn = 0;                  // rotation in the picture plane (clockwise) and around the vertical axis, degrees
    double z = 0, depth = 0;                    // position in front of the centre and half thickness, symbol measure
    std::array<formats::Rgb, 3> color{};        // gradient from from to to, centre at 0.3
    std::array<float, 2> from{0, 0}, to{1, 0};
    double alpha = 1;
    double reach = 0;                           // half width for the perspective, symbol measure; for signs of several parts the same for all (0 = own outline)
    bool own_colors = false;                    // coat of arms: do not convert into the palette (palette23.hpp)
};
struct VectorText { double cap = 0, width = 0, x = 0, base = 0; std::string text; formats::Rgb color; };   // cap height, total width, left edge, baseline; width 0: natural width, x = centre
struct VectorGraphic {
    std::vector<VectorShape> shapes;   // drawn in this order: shapes, symbols, texts
    std::vector<VectorSymbol> symbols;
    std::vector<VectorText> texts;
    float bleed = 0;                   // shapes and symbols may reach this many points beyond the reported clip
};

// operation of a button: pointer above and pressed/switched on, each 0 to 1 (softly blended)
struct Touch { double hover = 0, press = 0; };
// picture of a button or grip → name at rest; on: the picture shows the pressed state. Empty: not a button
std::string button_name(const std::string& image, bool& on);

// number of the console lighting (backlight.hpp) if image is the background of a console, otherwise 0
float console_backlight(const std::string& image);
// screen in the colours of the 23rd century (palette23.hpp): consoles and menus; for the menus this also applies to the pixel pictures
bool menu_screen(const std::string& image);
bool ui_palette(const std::string& image);

std::set<std::string> vector_graphic_names();
// target marking (outer ring: target and firing range, inner ring: sub target) after the target acquisition of Star Trek II and acquire.flc/locked.flc; h = height of the 3D area
VectorGraphic target_marker(const engine::TextRun::Target& target, int w, int h);
// phaser and photon bars of the full screen HUD, w × h as reported
VectorGraphic weapon_display(const engine::TextRun::Weapons& weapons, int w, int h);
// phaser display of the bridge and points of the radar, each w × h as reported
VectorGraphic bank_display(const engine::TextRun::Weapons& weapons, int w, int h);
VectorGraphic radar_zone(const engine::TextRun::Zone& zone, int w, int h, uint32_t ms);   // dashed gold circle, bright and pulsing while the ship is inside
VectorGraphic radar_blips(const std::vector<engine::TextRun::Blip>& blips);
// speed display of the full screen HUD; division of the scale as fspdbrdr.gfx
VectorGraphic impulse_display(const engine::TextRun::Impulse& impulse, const std::string& name, int w);
// color: colour of the engine (crosshairs, radar rings); ms: clock for moving graphics
// phase: position in the cycle of an FLC widget or fill level of a bar, 0 to 1
VectorGraphic vector_graphic(const std::string& name, int w, int h, formats::Rgb color, uint32_t ms, double phase, Touch touch = {});
// mouse pointer (Engine::external_pointer), origin = hotspot
VectorGraphic pointer_graphic(const std::string& name, int frame, std::optional<double> roll = {});   // roll instead of pointer_roll
std::optional<double> pointer_roll(const std::string& name, int frame);   // direction of the sign of Starfleet in degrees, empty = another pointer
// turns the sign the short way to a new direction instead of jumping
class PointerTurn {
public:
    std::optional<double> update(std::optional<double> target, uint32_t ms);
private:
    std::optional<double> at_;
    uint32_t last_ = 0;
};

} // namespace sfa::remaster
