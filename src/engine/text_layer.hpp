#pragma once
// Texts, dialog windows and display graphics of a frame for an alternative rendering (Engine::set_external_text): instead of the pixels, content, position and colour
// are here. Whether a pixel of it is later covered by something else (window, pointer, frame) is recorded by the layer per pixel.
#include "formats/image.hpp"
#include "render/scene.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sfa::engine {

struct ShipInst;

// inner margin of the full screen HUD of an alternative rendering (widescreen): all displays align to it, in original pixels (indent of the mission objectives)
inline constexpr int kHudMargin = 16;

struct TextRun {
    int font = 0;                  // font id of the original (8, 100–104)
    int x = 0, y = 0, width = 0;   // top left corner and width in the original font
    std::string text;              // bytes as in the string tables (Windows-1252)
    formats::Rgb color;            // text or frame line
    int height = 0;                // > 0: dialog window (dlg3x3.gfx) instead of text, width × height
    formats::Rgb fill;             // dialog window only: background
    // graphics only: file name in lower case or kRing (ellipse in the box width × height, colour color). Drawn only in clip.
    // texts: clip = field in which the label shall be centred (w = 0: position as in the original).
    std::string image;
    struct Clip { int x = 0, y = 0, w = 0, h = 0; } clip;
    uint32_t ms = 0;               // clock for moving graphics
    double phase = 0;              // FLC widgets: position in the cycle, 0 to 1
    static constexpr const char* kRing = "@ring";
    // edge picture of a ship (viewer 0x466db0): edges in points from (x, y), rear ones first
    static constexpr const char* kWire = "@wire";
    std::shared_ptr<const std::vector<render::OutlineEdge>> edges = {};
    static constexpr const char* kDots = "@dots";   // points of the star map: edges of length 0, phase = diameter
    static constexpr const char* kShip = "@ship";   // ship symbol of the close range map (GFX/ICONS): plan->ship, fixed oblique view in the box width × height, colour color
    // damage display of a ship instead of its mask pictures (0x521e40); ship and mask are valid until the next update()
    static constexpr const char* kPlan = "@plan";
    struct Plan {
        const ShipInst* ship = nullptr;
        const formats::Indexed* mask = nullptr;        // base picture radarBase
        formats::Rgb base;
        struct Section { const formats::Indexed* mask = nullptr; formats::Rgb color; };
        std::vector<Section> sections = {};            // per entry in ShipDef::radar_sections
        struct Shield { const formats::Indexed* mask = nullptr; float level = 0; };
        std::array<Shield, 6> shields = {};            // order as CombatState::shield (top, front, starboard, aft, port, bottom); mask only from the ship folder
        formats::Rgb shield_color = {};
        static constexpr uint32_t kRise = 1340;        // ms, duration of raising the shields (entsld.flc: 20 frames of 67 ms); lowering runs the same way back
        static constexpr uint32_t kFall = 4000;        // ms, duration of the decay of the points
        uint32_t raised = kRise;                       // ms of the raising that have run, kRise = up, 0 = off
        float lit = 1;                                 // points: raised fraction; grows to 1 within kRise, falls to 0 within kFall after switching off
        bool station = false;                          // shield display of the tactical station (instead of <id>sld.flc): points all around, strength per side
    };
    std::shared_ptr<const Plan> plan = {};
    static constexpr const char* kRock = "@rock";   // asteroid as target (GFX/RDR01AST): plan->ship; edges of its model, ms turns it
    // celestial body as target instead of its grid pictures (GFX/SCInnPLT, SCInnSUN, RDRnnPLT, RDRnnSUN): grid with the outlines of its surface, sphere in the middle
    // of the box, radius phase in points, colour color; ms turns it
    static constexpr const char* kGlobe = "@globe";
    struct Globe { std::string key; int texture = 0; bool sun = false; } globe = {};   // as Engine::ShipPreview::planet and texture
    // target marking instead of the corner frame 0x522b80, in points from (x, y): frame around the target, out of view a pointer at the edge of the picture; plus per weapon
    // one lock as long as its shot would be aimed (Engine::weapon_locked)
    static constexpr const char* kTarget = "@target";
    struct Target {
        static constexpr uint32_t kFrame = 350, kAway = 450, kLock = 700, kLockPhoton = 1100, kUnlock = 500, kMove = 600,
                                  kHold = 900, kFade = 600, kForget = 3000;   // ms: the frame appears, becomes a pointer, phasers and photons lock, the lock ends, change to the sub target; a finished ring stays, fades and may come again after so long without lock
        double x = 0, y = 0;                           // centre of the target; out of view the last one seen
        std::array<double, 4> box = {};                // its bounds in the picture: left, top, right, bottom
        enum Tone { Blue, Green, Red } tone = Blue;    // range, in the original the colour of the frame (0x522d3f): far away, just out of firing range, in firing range
        uint32_t picked = 0;                           // ms since the selection
        double away = 0, bearing = 0;                  // 0 in the picture to 1 out of view; direction to the target (0 right, clockwise)
        double phaser = 0, photon = 0;                 // lock 0 to 1
        double phaser_ring = 1, photon_ring = 1;       // opacity of the rings: they fade once the lock has been shown
        double aim = 0;                                // it lies on the centre (0) up to on the sub target (1)
        std::array<double, 2> aim_at = {};             // sub target relative to the centre: the one of its sections nearest to the viewer (marks 0x523bd0)
    } target = {};
    // weapon displays of the full screen HUD (phaser 0x80, photons 0x200, stock 0x800) together instead of the columns of the original
    static constexpr const char* kWeapons = "@weapons";
    struct Weapons {
        struct Bank { bool on = false; float charge = 0; };   // on: on the grid and present (otherwise the original shows the column empty); charge 0 to 1
        std::vector<Bank> primary = {}, secondary = {};        // phasers in the order of the original (front ones first), tubes as CombatState::photon_banks
        bool disable = false;                                  // disable mode
        int stock = 0;                                         // torpedo stock
        std::string primary_name = {}, secondary_name = {};    // label (Windows-1252)
    };
    std::shared_ptr<const Weapons> weapons = {};
    static constexpr const char* kBanks = "@banks";            // phaser display of the bridge (phaser 0x40): only primary and disable
    // points of the radar (0x521640 ff.): foot point in the plane and tip at the height of the ship, points from (x, y)
    static constexpr const char* kBlips = "@blips";
    struct Blip { float x = 0, base = 0, tip = 0; formats::Rgb color; bool above = false; };
    std::shared_ptr<const std::vector<Blip>> blips = {};
    // zone on the radar (Engine::set_radar_zones): circle around (x, y) with its foot point in the plane, points from the corner of the radar
    static constexpr const char* kZone = "@zone";
    struct Zone { float x = 0, y = 0, rx = 0, ry = 0, foot = 0; bool inside = false; } zone = {};
    // speed display of the full screen HUD (0x20): desired and actual as a fraction of the maximum speed, −1 to 1; text carries the label
    static constexpr const char* kInfo = "@info";              // panel behind the info lines
    static constexpr const char* kImpulse = "@impulse";
    struct Impulse { float set = 0, current = 0; } impulse = {};
};

class TextLayer {
public:
    int width = 0, height = 0;
    std::vector<TextRun> runs;       // order of drawing; number = index + 1
    std::vector<uint16_t> cover;     // per pixel: texts up to this number are covered here

    void reset(int w, int h);
    void add(formats::Rgba& img, TextRun run, int box_h, int clip);   // mark the text box in the picture (alpha only); covered from x + clip on
    void resolve(formats::Rgba& img);                       // evaluate the covering, restore alpha
    void cover_all();                                       // everything so far covered
    void add_window(formats::Rgba& img, TextRun run, const formats::Rgba& pixels);   // dialog window; pixels: its original picture, it covers earlier things opaquely
    void add_image(formats::Rgba& img, TextRun run, const formats::Rgba* pixels);    // graphic; pixels: its original picture (covers earlier things opaquely) or nullptr
private:
    void mark(formats::Rgba& img, size_t first, size_t n, uint16_t id);
    static constexpr uint8_t kMark = 254;
    std::vector<uint16_t> top_;      // text marked last, 0 = none
    std::vector<uint8_t> under_;     // RGBA under the mark
};

} // namespace sfa::engine
