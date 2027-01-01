#include "vector_graphics.hpp"
#include "symbol_renderer.hpp"

#include "engine/text_layer.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace sfa::remaster {

namespace {
using formats::Rgb;
using Point = std::array<float, 2>;
constexpr double kPi = 3.14159265358979;

// palette colours of the templates
constexpr Rgb kGreen{0, 151, 0}, kLit{0, 211, 0}, kPale{115, 255, 115};

// box: outside x0 … y1, one radius per corner (top left, top right, bottom right, bottom left), wall inwards (0 = filled). On an open
// side the wall is missing, the neighbouring walls run straight to the edge; the corners there have radius 0.
using Corners = std::array<double, 4>;
enum Side { kTop = 1, kRight = 2, kBottom = 4, kLeft = 8 };
struct Box {
    double x0, y0, x1, y1;
    Corners r{};
    double wall = 0;
    int open = 0;
};

struct Pen {
    std::vector<VectorShape>& out;
    void box(const Box& b, Rgb c, double a = 1) {
        out.push_back({VectorShape::Box, {{float(b.x0), float(b.y0)}, {float(b.x1), float(b.y1)}, {float(b.r[0]), float(b.r[1])}, {float(b.r[2]), float(b.r[3])}, {float(b.open), 0}},
                       float(b.wall), {c, c}, {float(a), float(a)}, {0, 0}, {1, 0}});
    }
    void fill(std::vector<Point> p, Rgb c, double a = 1) { out.push_back({VectorShape::Fill, std::move(p), 1, {c, c}, {float(a), float(a)}, {0, 0}, {1, 0}}); }
    void stroke(std::vector<Point> p, double w, Rgb c, double a = 1) { out.push_back({VectorShape::Stroke, std::move(p), float(w), {c, c}, {float(a), float(a)}, {0, 0}, {1, 0}}); }
    void ring(double cx, double cy, double rx, double ry, double ix, double iy, Rgb c, double a = 1) {
        out.push_back({VectorShape::Ring, {{float(cx), float(cy)}, {float(rx), float(ry)}, {float(ix), float(iy)}}, 1, {c, c}, {float(a), float(a)}, {0, 0}, {1, 0}});
    }
    void box(double x0, double y0, double x1, double y1, Rgb c, double a = 1) { fill(corners(x0, y0, x1, y1), c, a); }
    // gradient along x or y
    void gradient(double x0, double y0, double x1, double y1, bool vertical, Rgb c0, Rgb c1, double a0 = 1, double a1 = 1) {
        VectorShape s{VectorShape::Fill, corners(x0, y0, x1, y1), 1, {c0, c1}, {float(a0), float(a1)}, {float(x0), float(y0)}, {float(vertical ? x0 : x1), float(vertical ? y1 : y0)}};
        out.push_back(std::move(s));
    }
    static std::vector<Point> corners(double x0, double y0, double x1, double y1) {
        return {{float(x0), float(y0)}, {float(x1), float(y0)}, {float(x1), float(y1)}, {float(x0), float(y1)}};
    }
};
std::vector<Point> arc(double cx, double cy, double r, double from_deg, double to_deg) {   // 0° right, clockwise
    std::vector<Point> p;
    const int n = std::clamp(int(std::abs(to_deg - from_deg) / 8), 2, 30);
    for (int i = 0; i <= n; ++i) { const double a = (from_deg + (to_deg - from_deg) * i / n) * kPi / 180; p.push_back({float(cx + r * std::cos(a)), float(cy + r * std::sin(a))}); }
    return p;
}
Rgb shade(double g) { return {0, uint8_t(std::lround(g * 255)), 0}; }
Rgb mix(Rgb a, Rgb b, double t) {
    const auto m = [&](uint8_t x, uint8_t y) { return uint8_t(std::lround(x + (y - x) * t)); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}

struct Line { double x0, y0, x1, y1, width, green; };
void lines(Pen& p, std::initializer_list<Line> l) { for (const Line& s : l) p.stroke({{float(s.x0), float(s.y0)}, {float(s.x1), float(s.y1)}}, s.width, shade(s.green)); }

// ---- radar of the bridge (radshort/radlong.gfx, 208 × 111) ----
void bridge_radar(Pen& p, bool far) {
    if (far) {
        p.ring(103.35, 53.75, 59.8, 33, 58.4, 31.8, shade(.3));
        p.ring(103.4, 52.9, 21, 11.65, 19.2, 10.3, shade(.43));
        lines(p, {{89.5, 45.1, 98, 49.8, 1.2, .4}, {117.3, 45.1, 108.8, 49.8, 1.2, .4}, {89.5, 60.7, 98, 56, 1.2, .4}, {117.3, 60.7, 108.8, 56, 1.2, .4}});
        p.box(102.8, 2.1, 104.4, 5.7, kGreen); p.box(102.8, 104.7, 104.4, 108.6, kGreen);
        p.box(7.2, 54.6, 14.4, 56.4, kGreen); p.box(192.9, 54.6, 200.2, 56.4, kGreen);
    } else {
        lines(p, {{40.4, 17.4, 72, 35.3, 1.5, .43}, {167.4, 17.4, 135.4, 35.3, 1.5, .43}, {34.3, 91, 70.8, 71.2, 1.5, .43}, {173.3, 91, 136.6, 71.2, 1.5, .43},
                  {78.4, 39.4, 84.8, 42.3, 1.6, .4}, {129.4, 39.4, 122.5, 42.3, 1.6, .4}, {78.4, 67, 84.8, 63.9, 1.6, .4}, {129.4, 67, 122.5, 63.9, 1.6, .4}});
        p.box(100.5, 3, 107.5, 6, kGreen); p.box(100.5, 104.6, 107.5, 108, kGreen);
        p.box(8, 54.6, 14.4, 57.7, kGreen); p.box(193.2, 54.6, 200, 57.7, kGreen);
    }
    p.ring(103.7, 55.45, 97.3, 53.8, 93.6, 51.7, shade(.62));
}

// ---- radar of the full screen HUD (frdrbdr/flrdrbdr.gfx, 99 × 99) ----
void hud_radar(Pen& p, bool far) {
    const double c = 49.5;
    const auto four = [&](double x0, double y0, double x1, double y1, double w, double g) {
        for (const int sx : {-1, 1}) for (const int sy : {-1, 1}) lines(p, {{c + sx * x0, c + sy * y0, c + sx * x1, c + sy * y1, w, g}});
    };
    const double t = far ? .5 : 1.5;   // half width of the marks
    if (far) {
        p.ring(c, c, 30.35, 30.35, 29.35, 29.35, shade(.33));
        p.ring(c, c, 10.6, 10.6, 9.4, 9.4, shade(.48));
        four(7.3, 7.3, 2.9, 2.9, 1.2, .37);
    } else {
        four(33.7, 33.7, 16.5, 16.5, 1.4, .45);
        four(12.9, 12.9, 9.8, 9.8, 1.6, .37);
    }
    p.ring(c, c, 49.5, 49.5, 47.4, 47.4, kGreen);
    p.box(c - t, 0, c + t, 4, kGreen); p.box(c - t, 95, c + t, 99, kGreen);
    p.box(0, c - t, 4, c + t, kGreen); p.box(95, c - t, 99, c + t, kGreen);
}

// ---- speed bar of the bridge (sspeed*, scur*): gradient and end mark ----
void speed_bar(Pen& p, bool current, bool reverse) {
    const Rgb green0 = current ? Rgb{11, 32, 17} : Rgb{2, 48, 3}, green1 = current ? Rgb{0, 219, 0} : Rgb{0, 193, 0}, red0{77, 23, 9}, red1{208, 0, 0};
    constexpr double w = 84, cap = 3;
    if (!current) {
        p.gradient(0, 0, w - cap - 2, 23, false, reverse ? red0 : green0, reverse ? red1 : green1);
        p.box(w - cap, 0, w, 23, reverse ? Rgb{219, 0, 0} : Rgb{0, 193, 0});
        return;
    }
    // actual speed: forward red, backward green, as the templates
    p.gradient(0, 7, w, 16, false, reverse ? green0 : Rgb{199, 0, 0}, reverse ? green1 : Rgb{75, 7, 3});
    const Rgb c = reverse ? Rgb{0, 219, 0} : Rgb{203, 0, 0};
    p.box(w - cap, 0, w, 5, c); p.box(w - cap, 18, w, 23, c);
}

// ---- crosshairs (croshair.gfx, 44 × 43): coverage in sixteenths as the template ----
void crosshair(Pen& p, Rgb c) {
    p.ring(21.5, 21.2, 11, 11, 0, 0, c, .125);
    p.ring(21.5, 21.2, 11.4, 11.4, 10.4, 10.4, c, .25);
    p.stroke(arc(21.5, 21.2, 11, 132, 228), 1.3, c, .4);
    for (int i = 0; i < 10; ++i) { p.box(21, 11 + 2 * i, 22, 12 + 2 * i, c, .07); p.box(11.5 + 2 * i, 21, 12.5 + 2 * i, 22, c, .07); }
    p.stroke(arc(21.5, 21.8, 14.8, -109, -45), 1.2, c, .3);
    p.stroke(arc(21.5, 21.8, 14.8, -45, 28), 1.3, c, .48);
    p.stroke({{16.5f, 5}, {16.6f, 7.4f}}, 1, c, .25);
    p.stroke({{34.6f, 28.5f}, {36.8f, 28.9f}}, 1, c, .25);
    p.stroke({{35.3f, 10.6f}, {33.6f, 12.4f}, {31, 10.4f}}, 1, c, .3);
    p.stroke({{12.6f, 10.6f}, {14.4f, 12.4f}}, 1, c, .3);
    p.stroke({{12.6f, 31.9f}, {14.4f, 30}}, 1, c, .3);
    // axes outside with a bright node
    p.stroke({{21.7f, 0}, {21.7f, 6.5f}}, 1.1, c, .22);    p.stroke({{21.9f, 3.9f}, {21.9f, 5.2f}}, 1.5, c, .4);
    p.stroke({{21.7f, 36}, {21.7f, 43}}, 1.1, c, .22);     p.stroke({{21.9f, 37.5f}, {21.9f, 38.8f}}, 1.5, c, .4);
    p.stroke({{0, 21.4f}, {5, 21.4f}}, 1.1, c, .22);       p.stroke({{4.4f, 21.2f}, {5, 21.2f}}, 1.5, c, .4);
    p.stroke({{37, 21.4f}, {44, 21.4f}}, 1.1, c, .22);     p.stroke({{39, 21.2f}, {39.6f, 21.2f}}, 1.5, c, .4);
    p.stroke({{36.8f, 23.6f}, {39.4f, 24.4f}}, 1, c, .2);
    // brackets left and bottom
    p.stroke({{5.4f, 16.6f}, {7.1f, 17.2f}, {7.5f, 21.5f}, {7.1f, 25.2f}, {5.2f, 25.7f}}, 1.1, c, .25);
    p.stroke({{6.7f, 18.8f}, {4.8f, 21.3f}, {6.5f, 23.8f}}, 1.1, c, .3);
    p.stroke({{14.5f, 36.8f}, {15.4f, 34.7f}, {18, 35.6f}, {25.2f, 35.6f}, {27.6f, 34.6f}, {28.9f, 36.6f}}, 1.1, c, .33);
    p.stroke({{18.3f, 36.6f}, {21.6f, 37}, {25, 36.6f}}, 1, c, .2);
}

// ---- alert display of the bridge (44 × 27) and the helm station (96 × 85) ----
// shape and movement from an earlier study, colours and outline as the templates:
// two lanterns, at red bands run in their windows, at yellow sideways to the lettering; after that the lettering lights up. One cycle kAlertCycle.
enum class Level { Green, Yellow, Red };
VectorGraphic alert_panel(Level level, double w, double h, uint32_t ms) {
    VectorGraphic g;
    Pen p{g.shapes};
    const bool red = level == Level::Red, yellow = level == Level::Yellow;
    const Rgb base = red ? Rgb{203, 0, 0} : yellow ? Rgb{203, 203, 31} : Rgb{0, 187, 0};
    const Rgb light = red ? Rgb{255, 60, 50} : yellow ? Rgb{255, 255, 130} : base;
    const double cx = w / 2.0, cy = h / 2.0, kx = std::min(w / 1076.0, h / 844.0), ky = kx;   // drawing 1064 × 824 around the centre, undistorted
    const auto P = [&](double x, double y) { return Point{float(cx + x * kx), float(cy + y * ky)}; };
    const auto box = [&](double x0, double y0, double x1, double y1, Rgb c, double a) {
        p.box(cx + std::min(x0, x1) * kx, cy + std::min(y0, y1) * ky, cx + std::max(x0, x1) * kx, cy + std::max(y0, y1) * ky, c, a);
    };
    const double phase = double(ms % kAlertCycle) / kAlertCycle, run = 0.4, fade = 0.35;
    const double glow = red || yellow ? std::max(0.0, 1 - std::abs(phase - 0.62) / 0.2) : 0;
    // band at position at with a light seam and fading stripes behind it; at(d) = position at distance d from the outer edge
    const auto sweep = [&](bool vertical, double outer, double inner, double from, double to) {
        const double len = std::abs(outer - inner), dir = inner > outer ? 1 : -1;
        const auto bar = [&](double pos, double half, Rgb c, double a) {
            if (vertical) box(from, pos - half, to, pos + half, c, a); else box(pos - half, from, pos + half, to, c, a);
        };
        for (double d = 9.5; d < len; d += 19) {
            const double age = phase - d / len * run;
            if (age >= 0 && age <= fade) bar(outer + dir * d, 4, base, .85 * (1 - age / fade));
        }
        if (phase >= run) return;
        const double pos = outer + dir * len * phase / run;
        for (const int s : {-1, 1}) {
            const double a = pos, b = pos + s * 26;
            const double lo = std::min(a, b), hi = std::max(a, b), a0 = s < 0 ? 0 : .6, a1 = s < 0 ? .6 : 0;
            if (vertical) p.gradient(cx + from * kx, cy + lo * ky, cx + to * kx, cy + hi * ky, true, light, light, a0, a1);
            else p.gradient(cx + lo * kx, cy + from * ky, cx + hi * kx, cy + to * ky, false, light, light, a0, a1);
        }
        bar(pos, 8, light, 1);
    };
    for (const int s : {-1, 1}) {   // lantern at the top, bottom: window open towards the edge, outside curved
        if (red) sweep(true, s * 412, s * 165, -207, 207);
        std::vector<Point> o{P(-270, s * 135), P(270, s * 135)};
        const auto bow = [&](int i) {   // arc from the tip (415, 262) to (240, 412), radius 380
            const double t = i / 6.0, k = 17.9 * 4 * t * (1 - t);
            return std::array<double, 2>{415 - 175 * t + .651 * k, 262 + 150 * t + .759 * k};
        };
        for (int i = 0; i <= 6; ++i) { const auto q = bow(i); o.push_back(P(q[0], s * q[1])); }
        for (const auto& q : {std::array<double, 2>{207, 412}, {207, 165}, {-207, 165}, {-207, 412}}) o.push_back(P(q[0], s * q[1]));
        for (int i = 6; i >= 0; --i) { const auto q = bow(i); o.push_back(P(-q[0], s * q[1])); }
        p.fill(o, base);
    }
    for (const int s : {-1, 1}) {   // end pieces or side bands
        if (yellow) { sweep(false, s * 532, s * 368, -92, 92); continue; }
        std::vector<Point> o{P(s * 368, -92)};
        for (int i = 0; i <= 8; ++i) { const double a = (-90 + 22.5 * i) * kPi / 180; o.push_back(P(s * (492 + 40 * std::cos(a)), 92 * std::sin(a))); }
        o.push_back(P(s * 368, 92));
        p.fill(o, base);
    }
    if (glow > 0) for (int i = 5; i >= 1; --i) p.ring(cx, cy, 390 * kx * i / 5, 110 * ky * i / 5, 0, 0, light, .1 * glow);   // Lichthof
    const Rgb c = mix(base, light, glow);
    g.texts.push_back({92 * ky, 680 * kx, cx - 340 * kx, cy + 10 * ky, "ALERT", c});
    g.texts.push_back({44 * ky, 680 * kx, cx - 340 * kx, cy + 86 * ky, red ? "CONDITION: RED" : yellow ? "CONDITION: YELLOW" : "CONDITION: GREEN", c});
    return g;
}

// view direction marks of the bridge radar (rad*.gfx): bright field with a darker edge
void facing_mark(Pen& p, double x0, double y0, double x1, double y1) {
    p.fill({{float(x0 + .6), float(y0)}, {float(x1 - .6), float(y0)}, {float(x1), float(y0 + .6)}, {float(x1), float(y1 - .6)}, {float(x1 - .6), float(y1)},
            {float(x0 + .6), float(y1)}, {float(x0), float(y1 - .6)}, {float(x0), float(y0 + .6)}}, kLit);
    p.box(x0 + .8, y0 + .7, x1 - .8, y1 - .9, kPale);
}
// ---- symbols of the stations (Remaster/symbols). Film = badge that turns once around the vertical axis in one cycle ----
constexpr Rgb kIcon{50, 190, 50}, kPointer{51, 255, 51};
VectorSymbol symbol(const char* name, double x, double y, double scale, Rgb c) { VectorSymbol s; s.name = name; s.x = x; s.y = y; s.scale = scale; s.color = {c, c, c}; return s; }
VectorSymbol spin(VectorSymbol s, double phase, double depth) { s.turn = phase * 360; s.depth = depth; return s; }

// position everywhere: emblem centred in the field (same margin top and bottom), height 80 % of the field; measures without lettering −148 to 220
// emblem of the movie era (star map, silver laurel, large in the main menu with a lettering arc), turns like the logo of the game; source and licence: Remaster/README.md
void federation_seal(VectorGraphic& g, double x, double y, double scale, double phase, bool lettering, double bright = 1) {
    const auto lit = [&](Rgb c) { return mix({0, 0, 0}, c, bright); };
    const double front = std::cos(phase * 2 * kPi) >= 0 ? 1 : -1;   // the back shows the same picture mirrored
    const auto part = [&](const char* name, Rgb a, Rgb b, Rgb c, float reach, double depth, double z) {
        VectorSymbol s = spin(symbol(name, x, y, scale, a), phase, depth);
        s.color = {lit(a), lit(b), lit(c)}; s.from = {-reach, -reach}; s.to = {reach, reach}; s.z = z * front; s.reach = 220; s.own_colors = true;
        g.symbols.push_back(std::move(s));
    };
    // order: seen obliquely the hoop covers laurel and lettering; the map lies flush on its front edge
    part("seal_laurel", {150, 154, 164}, {118, 122, 132}, {74, 77, 86}, 190, 11, 0);
    part("seal_relief", {250, 251, 254}, {214, 217, 224}, {158, 162, 173}, 190, 0, 11.6);
    if (lettering) {
        part("seal_text", {252, 253, 255}, {226, 230, 238}, {176, 182, 194}, 190, 4, 0);
        if (front < 0) g.symbols.back().turn += 180;   // lettering readable from both sides
    }
    part("seal_ring", {168, 172, 182}, {244, 246, 250}, {112, 116, 126}, 105, 13, 0);
    part("seal_disc", {10, 92, 176}, {5, 73, 143}, {3, 44, 96}, 110, 0, 13);
    part("seal_chart", {250, 251, 255}, {226, 230, 238}, {186, 192, 204}, 110, 0, 13);
}

// emblems of the other powers on the main viewer and in the library (Remaster/symbols/emblems.py), one unit = a quarter point of the main viewer; origin and licence: README.md
bool foreign_emblem(VectorGraphic& g, const std::string& power, double x, double y, double scale) {
    const auto part = [&](const char* name, Rgb a, Rgb b, Rgb c, float reach = 330, double alpha = 1) {
        VectorSymbol s = symbol((power + "_" + name).c_str(), x, y, scale, a);
        s.color = {a, b, c}; s.from = {-reach, -reach}; s.to = {reach, reach}; s.own_colors = true; s.alpha = alpha;
        g.symbols.push_back(std::move(s));
    };
    if (power == "klingon") {
        part("ring", {255, 232, 120}, {250, 214, 62}, {206, 162, 28}, 260);
        part("hub", {248, 255, 214}, {238, 248, 192}, {206, 216, 150}, 260);
        part("gap", {0, 0, 0}, {0, 0, 0}, {0, 0, 0});
        part("edge", {255, 232, 120}, {250, 214, 62}, {214, 170, 34});
        part("blades", {26, 26, 28}, {8, 8, 9}, {0, 0, 0});
    } else if (power == "romulan") {
        // colours of the flag of 2293 (Star Trek VI); the ground a little above black, otherwise its outline would be lost on the dark viewer
        part("body", {24, 26, 24}, {34, 37, 33}, {22, 24, 22}, 420);
        part("seam", {8, 9, 8}, {8, 9, 8}, {8, 9, 8});
        for (const char* side : {"green", "blue"}) part(side, {126, 148, 66}, {112, 132, 56}, {86, 102, 42}, 420);
        for (const char* side : {"eye_green", "eye_blue"}) part(side, {70, 186, 232}, {28, 156, 210}, {14, 112, 164}, 200);
        part("glyphs", {126, 148, 66}, {116, 136, 58}, {100, 118, 50});
    } else if (power == "gorn") {
        part("frame", {112, 110, 96}, {74, 72, 60}, {44, 43, 35});
        part("hoop", {150, 148, 134}, {102, 100, 86}, {62, 60, 50});
        part("panel", {20, 20, 21}, {10, 10, 11}, {4, 4, 4});
        part("stars", {200, 200, 206}, {190, 190, 196}, {170, 170, 176});
        part("moons", {206, 206, 216}, {168, 168, 180}, {104, 104, 116}, 170);
        part("plate", {184, 122, 46}, {154, 96, 32}, {108, 62, 18});
        part("edge", {232, 176, 92}, {190, 132, 54}, {122, 76, 26});
        part("glint", {238, 184, 98}, {206, 146, 64}, {160, 104, 38});
        part("relief", {40, 25, 8}, {34, 20, 6}, {24, 14, 4});
    } else return false;
    return true;
}

// area with rounded corners, r per corner top left, top right, bottom right, bottom left

// ---- consoles: flat print colours, the light comes from backlight.hpp; display bars brighter towards the tip ----
Rgb scaled(Rgb c, double f) { const auto k = [&](uint8_t v) { return uint8_t(std::clamp(std::lround(v * f), 0L, 255L)); }; return {k(c.r), k(c.g), k(c.b)}; }
Rgb touched(Rgb off, Rgb on, Touch t) { return scaled(mix(off, on, t.press), 1 + .16 * t.hover * (1 - t.press)); }
void face(VectorGraphic& g, double x0, double y0, double x1, double y1, std::array<double, 4> r, Rgb c) { Pen{g.shapes}.box({x0, y0, x1, y1, r}, c); }
void level_bar(VectorGraphic& g, double length, double h, Rgb base, Rgb tip) {   // filling with a white edge
    if (length <= 0) return;
    Pen p{g.shapes};
    const double e = length > 4 ? 1 : 0;
    if (e > 0) p.box(0, 0, length, h, {255, 255, 255});
    p.gradient(e, e, length - e, h - e, false, base, tip);
}

// badge of the academy (mainicon.flc, 24 × 24) as a turning badge, readable from both sides; source and licence: Remaster/README.md
void academy_patch(VectorGraphic& g, double x, double y, double scale, double phase) {
    phase -= std::round(phase * 2) / 2;   // back like front: −1/4 to 1/4 of a turn
    const auto part = [&](const char* name, Rgb a, Rgb b, Rgb c, double depth, double z) {
        VectorSymbol s = spin(symbol(name, x, y, scale, a), phase, depth);
        s.color = {a, b, c}; s.from = {-150, -100}; s.to = {150, 170}; s.z = z; s.reach = 200; s.own_colors = true;
        g.symbols.push_back(std::move(s));
    };
    part("patch_body", {206, 58, 44}, {178, 48, 36}, {140, 34, 26}, 15, 0);
    part("patch_sky", {0, 118, 190}, {0, 132, 212}, {0, 124, 200}, 0, 15.4);
    part("patch_rays", {0, 100, 164}, {0, 106, 172}, {0, 100, 164}, 0, 15.5);
    part("patch_sun", {40, 164, 236}, {20, 146, 222}, {10, 136, 212}, 0, 15.6);
    part("patch_bridge", {236, 239, 244}, {214, 217, 223}, {190, 194, 203}, 0, 15.7);
    part("patch_badge", {255, 255, 255}, {250, 251, 255}, {240, 242, 250}, 0, 15.7);
    part("patch_rim", {240, 242, 246}, {214, 217, 223}, {180, 184, 194}, 0, 15.8);
    part("patch_text", {240, 242, 246}, {222, 225, 231}, {204, 207, 215}, 0, 15.8);
}

// main menu: badge and emblem swap places when they stand edge on. Front half turn: badge large in the middle, emblem small in
// the title bar; rear half the other way round. Both films run equally long (60 frames), so small and large stay in step. Both centred in their fields.
void turning_emblems(VectorGraphic& g, bool large, double phase) {
    const bool front = std::abs(phase - std::round(phase)) <= .25;
    g.bleed = large ? 10 : 4;
    if (front == large) academy_patch(g, large ? 107 : 9.7, large ? 86.4 : 12, large ? .463 : .06, phase);
    else federation_seal(g, large ? 109 : 10, large ? 82.2 : 9.8, large ? .392 : .061, phase - (front ? 0 : .5), large);
}

// loading screen (logo.gfx) and mission objectives (logo2.gfx, mission 29), 640 × 480: lines of lettering and emblem, bright = fade
void loading_screen(VectorGraphic& g, bool objectives, bool english, double bright) {
    const Rgb blue = mix({0, 0, 0}, {8, 0, 123}, bright);
    face(g, objectives ? 50 : 135, 88, objectives ? 590 : 505, 367, {0, 0, 0, 0}, {0, 0, 0});
    if (!objectives) english ? face(g, 147, 135, 490, 137, {0, 0, 0, 0}, blue) : face(g, 143, 140, 498, 142, {0, 0, 0, 0}, blue);
    g.symbols.push_back(symbol(objectives ? "objectives_text" : english ? "loading_text_en" : "loading_text", 320, 240, .4, blue));
    federation_seal(g, 319.5, objectives ? 183 : 231.3, .465, 0, false, bright);
}

// ---- menu pages: background and frames of the background pictures, measures from the templates, roundings uniform ----
constexpr Rgb kMenuIdle{40, 40, 180}, kMenuBlue{55, 55, 249}, kMenuLit{150, 150, 255}, kMenuGreen{54, 132, 62}, kMenuGround{7, 7, 7};
constexpr double kMenuWall = 3, kMenuRound = 10.5;
constexpr Corners kLowerLeft{0, 0, 0, kMenuRound}, kLowerRight{0, 0, kMenuRound, 0}, kLower{0, 0, kMenuRound, kMenuRound}, kUpper{kMenuRound, kMenuRound, 0, 0}, kAll{kMenuRound, kMenuRound, kMenuRound, kMenuRound};
// number fields of the pages AUDIO and CONTROLS (opt_snd/opt_con.gfx, position on the page 367 × 264)
struct Cipher { const char* text; double x0, x1, top; bool head; };
constexpr Cipher kAudioCipher[] = {
    {"4685", 12.5, 55.25, 204.5, true}, {"54", 116.5, 137.75, 204.5, true},
    {"0", 12.5, 19, 218, false}, {"A419", 32.75, 59.5, 218, false},
    {"04", 12.5, 26.25, 229, false}, {"B992", 32.75, 61.25, 229, false},
    {"7", 12.5, 18.5, 240, false}, {"HT3394", 32.75, 75, 240, false},
    {"0009", 12.5, 40.5, 262, false}, {"712", 55.5, 75, 262, false},
    {"0000", 12.5, 40.5, 273, false}, {"6654", 55.5, 83.5, 273, false},
    {"1100", 12.5, 39.25, 284, false}, {"1", 55.5, 60.5, 284, false}, {"09", 69.5, 83.5, 284, false},
    {"71", 117.5, 129.75, 219, false}, {"X62", 139.75, 161.25, 219, false},
    {"5", 117.5, 124.25, 230, false}, {"L114", 141.25, 166.25, 230, false},
    {"B1", 117.5, 129.75, 241, false}, {"7766", 140.75, 167.5, 241, false},
    {"90001", 117.5, 152, 263, false}, {"BN", 159.75, 174.5, 263, false},
    {"11100", 117.5, 150.25, 274, false}, {"L", 168.75, 174, 274, false},
    {"633", 117.5, 138, 285, false}, {"B5", 144.5, 158, 285, false}, {"6", 168.75, 175, 285, false},
};
constexpr Cipher kControlCipher[] = {
    {"5783", 4, 46.25, 194.5, true}, {"0046854", 89.5, 165.5, 194.5, true}, {"006", 202, 234, 194.5, true}, {"11", 308.75, 325.5, 194.5, true},
    {"553", 4, 25.25, 209, false}, {"004", 29.75, 51.25, 209, false}, {"033", 55.75, 76.5, 209, false}, {"48233769667356", 88.5, 188.5, 209, false}, {"720", 201.5, 222.75, 209, false}, {"8", 230, 236.5, 209, false}, {"00045664", 241.25, 298.25, 209, false}, {"0096", 310.75, 339.25, 209, false}, {"12", 347.75, 360.25, 209, false},
    {"357", 4, 25.25, 220, false}, {"004", 29.75, 51.25, 220, false}, {"245", 55.75, 76.5, 220, false}, {"456467883556", 88.5, 174.75, 220, false}, {"000", 201.5, 222.25, 220, false}, {"5", 230, 236.5, 220, false}, {"5784623", 241.25, 290.75, 220, false}, {"8784", 310.75, 338.5, 220, false}, {"43", 346, 359.75, 220, false},
    {"008", 4, 25.25, 240, false}, {"36", 29.75, 43.5, 240, false}, {"784", 55, 75.5, 240, false}, {"44893", 88.5, 124.5, 240, false}, {"004", 166.25, 187.5, 240, false}, {"55", 201.5, 216, 240, false}, {"5", 229.5, 236, 240, false}, {"45638784", 240.75, 298.25, 240, false}, {"583", 310.25, 331, 240, false}, {"33", 346, 359.75, 240, false},
    {"06", 10.25, 24.25, 251, false}, {"902", 28.75, 49.75, 251, false}, {"002", 54.5, 75.5, 251, false}, {"09679674564644", 89.5, 189, 251, false}, {"996", 201.5, 222.25, 251, false}, {"6", 230, 236.5, 251, false}, {"00654832", 240.75, 298.25, 251, false}, {"3457", 310.75, 338.5, 251, false}, {"08", 345.5, 359.25, 251, false},
    {"347", 4, 24.75, 262, false}, {"999", 29.75, 50.75, 262, false}, {"585", 55.25, 76, 262, false}, {"67964467494593", 88.5, 188, 262, false}, {"954", 201, 222, 262, false}, {"4", 229.5, 236, 262, false}, {"87969558", 240.75, 297.5, 262, false}, {"4484", 310.25, 338.5, 262, false}, {"07", 346, 359.5, 262, false},
    {"579", 4, 25.25, 273, false}, {"000", 29.25, 50.75, 273, false}, {"44", 55.25, 69.25, 273, false}, {"46747474747", 112.5, 187.5, 273, false}, {"44", 201.5, 215.5, 273, false},
    {"8", 229.75, 236.25, 272, false}, {"36336645", 240.75, 298.25, 272, false}, {"45", 310.75, 324.5, 272, false}, {"3", 352.5, 359, 272, false},
    {"339", 4, 25.25, 284, false}, {"56", 29.75, 43.75, 284, false}, {"889", 55.75, 76.5, 284, false}, {"36957388598588", 89.5, 189.5, 284, false}, {"383", 202, 223.25, 284, false}, {"3", 229.75, 236.25, 284, false}, {"5498698", 241.25, 291.25, 284, false}, {"598", 310.75, 331.5, 284, false}, {"35", 345.5, 359.25, 284, false},
};
// ---- small films of the menu pages: measures and sequences from the film frames, clock = frame number of the film ----
double noise(uint32_t a, uint32_t b) {   // fixed random value 0 to 1
    uint32_t v = a * 2654435761u ^ (b * 40503u + 977u);
    v ^= v >> 13; v *= 0x5bd1e995u; v ^= v >> 15; v *= 0x27d4eb2du; v ^= v >> 14;
    return (v & 0xffff) / 65535.0;
}
void glow(Pen& p, double x, double y, double r, Rgb c, double a) {   // soft spot of light
    constexpr int kSteps = 12;
    for (int i = 0; i < kSteps && a > 0; ++i) { const double q = r * (kSteps - i) / kSteps; p.ring(x, y, q, q, 0, 0, c, a * (i + 1) * 2 / (kSteps * (kSteps + 1.0))); }
}
void star_grid(Pen& p, double frame) {   // mainnern.flc (141 × 52, 30 frames)
    for (int i = 0; i < 11; ++i) p.stroke({{float(12.5 + 12.95 * i), 0}, {float(12.5 + 12.95 * i), 52}}, .9, {50, 100, 215});
    for (const double y : {12.7, 25.8, 39.}) p.stroke({{0, float(y)}, {141, float(y)}}, .9, {50, 100, 215});
    for (uint32_t i = 0; i < 260; ++i) {   // dots, about half the band visible each
        const double t = std::fmod(frame / 30 + noise(i, 3), 1.0), a = std::clamp(std::min(t, .47 - t) * 15, 0.0, 1.0);
        if (a > 0) p.ring(1 + 139 * noise(i, 1), 1 + 50 * noise(i, 2), .65, .65, 0, 0, i % 3 ? Rgb{0, 150, 0} : Rgb{0, 215, 0}, a);
    }
    struct Star { double x, y, start, length; bool green; };
    for (const Star& s : {Star{100, 16, 24, 9, true}, Star{100, 16, 9, 8, true}, Star{118, 26, 28, 18, false}, Star{62, 41, 15, 11, true}, Star{62, 41, 28, 10, true}, Star{19, 39, 4, 9, true}, Star{19, 39, 19, 9, true}, Star{43, 7, 5, 24, false}}) {
        const double t = std::fmod(frame - s.start + 30, 30.0), a = std::clamp(std::min(t, s.length - t) / 2.5, 0.0, 1.0);
        if (a <= 0) continue;
        glow(p, s.x, s.y, 9, s.green ? Rgb{0, 215, 0} : Rgb{85, 95, 255}, .8 * a);
        glow(p, s.x, s.y, 2.6, {225, 255, 225}, 1.4 * a);
    }
}
void data_squares(Pen& p, double frame) {   // mainsqrs.flc (150 × 24, 60 frames): 30 × 2 fields
    p.box(0, 0, 150, 24, {33, 140, 38});
    const auto step = uint32_t(frame / 2) % 30;
    const auto on = [&](uint32_t col, uint32_t row) { return col < 30 && row < 2 && noise(col * 2 + row, step) < .55; };
    for (uint32_t row = 0; row < 2; ++row)
        for (uint32_t col = 0; col < 30; ++col)   // neighbours overlap so that no joint remains
            if (on(col, row)) p.box(5 * col, 12 * row, 5 * col + 5 + (on(col + 1, row) ? .4 : 0), 12 * row + 12 + (on(col, row + 1) ? .4 : 0), {47, 255, 47});
}
void record_lamp(Pen& p, double x, double y, bool bars) {   // mainopti.flc (150 × 65, 30 frames); without bars the field in the background of the load page
    p.ring(x + 75, y + 32.5, 27, 27, 25.1, 25.1, {175, 0, 0});
    glow(p, x + 75, y + 32.5, 13, {150, 10, 0}, .9);
    glow(p, x + 75, y + 32.5, 4.5, {255, 190, 160}, 1.3);
    if (!bars) return;
    for (const double top : {19.7, 41.6}) { p.box(x, y + top, x + 38, y + top + 3.4, {200, 0, 0}); p.box(x + 112, y + top, x + 150, y + top + 3.4, {200, 0, 0}); }
}
void sound_rings(Pen& p, double frame) {   // opt_sndw.flc (182 × 173, 56 frames): every 5.6 frames a new ring, slower and thinner outwards
    struct Step { double age, radius, width, bright; };
    constexpr Step kSteps[] = {{-1, 0, 0, 0}, {-.5, 11, 5, .08}, {0, 18.6, 10.7, .16}, {1, 32.6, 8.7, .34}, {2, 42, 5.7, .4}, {3, 48.9, 4.2, .6}, {4, 54.3, 3.4, .75}, {5.5, 60.4, 2.7, .95}, {7.5, 66.8, 2.3, .9},
                               {9.5, 71.5, 1.8, .85}, {12, 75.3, 1.6, .6}, {14, 77.5, 1.4, .36}, {16, 79, 1.3, .2}, {19, 80, 1.2, 0}};
    for (int k = 0; k < 4; ++k) {
        const double age = std::fmod(frame, 5.6) + 5.6 * k - 1;
        for (size_t i = 1; i < std::size(kSteps); ++i) {
            const Step &a = kSteps[i - 1], &b = kSteps[i];
            if (age < a.age || age >= b.age) continue;
            const double t = (age - a.age) / (b.age - a.age), r = a.radius + (b.radius - a.radius) * t, w = a.width + (b.width - a.width) * t;
            const double in = std::max(0.0, r - w / 2);
            p.ring(91, 86.5, r + w / 2, r + w / 2, in, in, {0, 240, 0}, a.bright + (b.bright - a.bright) * t);
        }
    }
}
void sound_wave(Pen& p, double phase) {   // opt_wave.flc (168 × 74): deflections run through to the left
    constexpr Rgb kGrid{0, 170, 0}, kWave{87, 87, 255};
    for (int i = 0; i < 15; ++i) p.stroke({{float(2.7 + 11.57 * i), 0}, {float(2.7 + 11.57 * i), 74}}, .9, kGrid);
    for (int i = 0; i < 6; ++i) p.stroke({{0, float(8.4 + 11.33 * i)}, {168, float(8.4 + 11.33 * i)}}, .9, kGrid);
    constexpr double kLoop = 840;
    const auto half = [&](double x) {   // half height of the wave at position x of the revolution
        x = std::fmod(x + kLoop, kLoop);
        double h = 2;
        for (uint32_t i = 0; i < 15; ++i) {   // groups of two deflections
            const double at = 56 * i + 14 * noise(i, 11), size = 9 + 19 * noise(i, 12), wide = 5 + 4 * noise(i, 13);
            for (const double off : {0., 15 + 5 * noise(i, 14)}) {
                const double d = std::remainder(x - at - off, kLoop) / wide;
                h = std::max(h, 2 + size * (off > 0 ? .8 : 1) * std::exp(-d * d));
            }
        }
        return h > 3 ? h * (.86 + .22 * noise(uint32_t(x / 2), 15)) : h;
    };
    const double shift = phase * kLoop, first = -std::fmod(shift, 2.0);
    for (int part = 0; part < 7; ++part) {   // a polygon has at most 32 corners: pieces of 13 steps with a common edge
        std::vector<Point> top, low;
        for (int i = 0; i <= 13; ++i) {
            const double x = first + 26 * part + 2 * i, h = half(std::round(x + shift));
            const double at = std::clamp(x + (i == 13 ? .3 : 0), 0.0, 168.0);
            top.push_back({float(at), float(36.8 - h)}); low.push_back({float(at), float(36.8 + h)});
        }
        top.insert(top.end(), low.rbegin(), low.rend());
        p.fill(std::move(top), kWave);
    }
}
void input_grid(Pen& p, double frame) {   // opt_inpt.flc (182 × 173, 30 frames): bars grow to the other side, there the impact glows on
    constexpr Rgb kGrid{0, 200, 0}, kBar{87, 87, 255};
    for (int i = 0; i < 14; ++i) p.stroke({{float(.5 + 13.92 * i), 0}, {float(.5 + 13.92 * i), 173}}, .9, kGrid);
    for (int i = 0; i < 13; ++i) p.stroke({{0, float(.5 + 13.92 * i)}, {182, float(.5 + 13.92 * i)}}, .9, kGrid);
    struct Bar { double y, start; bool left; };   // start: way of the head in frame 0
    for (const Bar& b : {Bar{9, 51, true}, Bar{24.5, 5, true}, Bar{49, 124, false}, Bar{67, 136, true}, Bar{86.5, 10, false}, Bar{102, 19, true}, Bar{123.5, 58, false}, Bar{134, 81, false}, Bar{157.5, 127, true}}) {
        const double way = std::fmod(b.start + frame * 182 / 30, 182.0), origin = b.left ? 182 : 0, head = b.left ? 182 - way : way;
        p.gradient(std::min(origin, head), b.y, std::max(origin, head), b.y + 4, false, b.left ? kBar : Rgb{45, 45, 170}, b.left ? Rgb{45, 45, 170} : kBar);
        const double since = way / 182 * 30;   // frames since the last impact
        if (since < 9) glow(p, b.left ? 5 : 177, b.y + 2, 4 + 1.4 * since, {225, 30, 20}, 1.3 * (1 - since / 9));
    }
}
void input_lamps(Pen& p, double frame) {   // opt_blnk.flc (168 × 74, 40 frames)
    constexpr Rgb kOff{15, 37, 15}, kOn{63, 255, 63}, kBlueOff{23, 51, 87}, kBlueOn{113, 113, 255};
    for (int i = 0; i < 8; ++i) {   // wheel clockwise, five frames per field, then fading out
        const double t = std::fmod(frame - 30 - 5 * i + 80, 40.0), v = t < 5.5 ? 1 : std::clamp(1 - (t - 5.5) / 9, 0.0, 1.0), a = -90 + 45 * i;
        std::vector<Point> s = arc(35.5, 37, 33, a + 3.5, a + 41.5);
        s.push_back({float(35.5 + 6 * std::cos((a + 22.5) * kPi / 180)), float(37 + 6 * std::sin((a + 22.5) * kPi / 180))});
        p.fill(std::move(s), mix(kOff, kOn, v));
    }
    const auto in = [&](std::initializer_list<std::array<double, 2>> spans) { for (const auto& s : spans) if (frame >= s[0] && frame < s[1]) return true; return false; };
    const auto lamp = [&](double x, bool lit, bool blue) { p.box({x, 3, x + 27, 23, {2, 2, 2, 2}}, blue ? lit ? kBlueOn : kBlueOff : lit ? kOn : kOff); };
    lamp(78.2, in({{10, 18}}), false); lamp(108.4, in({{20, 28}}), true); lamp(138.6, in({{30, 38}}), false);
    const auto tri = [&](double x, bool up, Rgb c) { const float y0 = up ? 71 : 50.8f, y1 = up ? 50.8f : 71; p.fill({{float(x - 12), y0}, {float(x + 12), y0}, {float(x), y1}}, c); };
    tri(91.7, true, in({{10, 20}, {30, 40}}) ? kBlueOn : kBlueOff);
    tri(121.9, false, in({{0, 4}, {20, 24}, {30, 34}}) ? kOn : kOff);
    tri(152.1, true, in({{2, 16}, {26, 30}}) ? kBlueOn : kBlueOff);
    for (const double wrap : {0., 100.}) {   // red runner to the left with a tail
        const double head = 79 + 97.5 - 2.5 * frame - wrap, x0 = std::max(head, 79.0), x1 = std::min(head + 55, 165.0);
        if (x0 >= x1) continue;
        const auto a = [&](double x) { return std::clamp(1 - (x - head) / 55, 0.0, 1.0); };
        for (const double y : {32., 39.}) p.gradient(x0, y, x1, y + 4, false, {252, 0, 0}, {252, 0, 0}, a(x0), a(x1));
    }
}
struct MenuFrames {
    Pen p;
    Rgb blue = kMenuBlue, green = kMenuGreen, black = kMenuGround;
    // background without the cut outs that stay pictures
    void ground(const Box& b, std::initializer_list<Box> keep = {}) {
        for (const Box& k : keep) {
            const double x0 = std::max(b.x0, k.x0), y0 = std::max(b.y0, k.y0), x1 = std::min(b.x1, k.x1), y1 = std::min(b.y1, k.y1);
            if (x0 >= x1 || y0 >= y1) continue;
            for (const Box& part : {Box{b.x0, b.y0, b.x1, y0}, Box{b.x0, y1, b.x1, b.y1}, Box{b.x0, y0, x0, y1}, Box{x1, y0, b.x1, y1}})
                if (part.x0 < part.x1 && part.y0 < part.y1) ground(part, keep);
            return;
        }
        p.box(b, black);
    }
    void frame(double x0, double y0, double x1, double y1, Corners r = {}, int open = 0) { p.box({x0, y0, x1, y1, r, kMenuWall, open}, blue); }
    void across(double x0, double x1, double y) { p.box(x0, y, x1, y + kMenuWall, blue); }
    void down(double x, double y0, double y1) { p.box(x, y0, x + kMenuWall, y1, blue); }
    void list(double x0, double y0, double x1, double y1, Corners r = kLowerLeft) {   // list with scroll bar on the right
        frame(x0, y0, x1, y1, r);
        down(x1 - 20, y0, y1);
        across(x1 - 20, x1, y0 + 20);
        across(x1 - 20, x1, y1 - 23);
        if (y1 - y0 != 264) return;   // the other lists always draw their arrows themselves
        const double x = x1 - 17, up = y0 + 5, low = y1 - 22;
        p.fill({{float(x + 7), float(up + 3)}, {float(x + 12), float(up + 14)}, {float(x + 2), float(up + 14)}}, kMenuIdle);
        p.fill({{float(x + 2), float(low + 3)}, {float(x + 12), float(low + 3)}, {float(x + 7), float(low + 14)}}, kMenuIdle);
    }
    void title(double x0, double y0, double x1, double split) {   // title bar, 34 high, with a field for the sign
        ground({x0, y0, x1, y0 + 34});
        frame(x0, y0, x1, y0 + 34, kUpper);
        if (split > 0) down(split, y0, y0 + 34);
    }
};
bool menu_frames(VectorGraphic& g, const std::string& n, int w, int h, Rgb color) {
    MenuFrames m{{g.shapes}};
    const Box page{0, 0, double(w), double(h)};
    const auto preview = [&] { m.p.box({0, 0, 188, 179, {}, kMenuWall}, m.green); };   // preview of the settings pages
    if (n == "main@screen") {
        const double bright = color.r / 255.0;
        m.blue = mix({0, 0, 0}, kMenuBlue, bright); m.black = mix({0, 0, 0}, kMenuGround, bright);
        m.title(43, 55, 410, 78);
        m.title(448, 55, 595, 0);
        m.ground({448, 94, 595, 423.5});
        m.frame(448, 94, 595, 358, kLower);
        m.p.box({448, 367, 593, 423, {}, 2}, m.blue);
    } else if (n == "customiz.gfx" || n == "history.gfx") {
        m.title(44, 55, 595, 79);
        m.ground({44, 95, 595, 417});
        if (n[0] == 'h') m.list(44, 95, 595, 381, {});
        else m.frame(44, 95, 595, 381, kLowerRight);
        m.frame(44, 378, 321, 417, kLower, kTop);
    } else if (n == "helpsrcn.gfx") {
        m.title(26, 44, 613, 61);
        m.ground({26, 84, 613, 416});
        m.frame(26, 84, 613, 416, kLower);
    } else if (n == "mainmenu.gfx" || n == "mainmenu.gfx#en") {
        m.black = {0, 0, 0};
        m.ground(page);
        m.frame(0, 0, 367, 264, kLower);
        VectorSymbol title = symbol(n == "mainmenu.gfx" ? "academy_title" : "academy_title_en", 0, 0, .4, {238, 238, 241});
        title.color = {Rgb{250, 250, 252}, Rgb{232, 232, 236}, Rgb{196, 198, 206}};
        title.from = {0, 100}; title.to = {0, 146};
        g.symbols.push_back(std::move(title));
    } else if (n == "display_page") {   // page REMASTER: list at the top, control panel of the selected line below
        m.frame(0, 0, 367, 166);
        m.frame(0, 174, 367, 264, kLower);
    } else if (n == "keys_page") {   // overview of keys and commands: one list
        m.frame(0, 0, 367, 264, kLower);
    } else if (n == "items_page") {   // page MODELS: ships left, models right, below them the preview
        m.list(0, 0, 205, 264);
        m.list(210, 0, 367, 109, {});
        m.frame(210, 117, 367, 264, kLowerRight);
    } else if (n == "loadgame.gfx" || n == "savegame.gfx") {
        const bool save = n[0] == 's';
        m.ground(page);
        if (!save) record_lamp(m.p, 213, 3, false);
        m.list(0, 0, 205, 264);
        if (save) m.p.box({210, 0, 367, 64, {}, kMenuWall}, m.green);
        else m.across(210, 367, 69);
        m.frame(210, save ? 69 : 0, 367, 264, kLowerRight);
        m.across(210, 367, 192); m.across(210, 367, 221);
    } else if (n == "crewmenu.gfx") {
        m.ground(page);
        m.frame(0, 0, 367, 264, kLower);
        m.across(0, 367, 25); m.down(182, 0, 264);
    } else if (n == "opt_vid.gfx" || n == "opt_snd.gfx" || n == "opt_con.gfx") {
        const char kind = n[4];
        m.ground(page);
        preview();
        const auto cipher = [&](std::span<const Cipher> list) {
            for (const Cipher& c : list) g.texts.push_back({c.head ? 8.0 : 5.2, c.x1 - c.x0, c.x0, c.top + (c.head ? 8 : 5.1), c.text, c.head ? Rgb{47, 255, 47} : kMenuIdle});
        };
        if (kind == 's') cipher(kAudioCipher);
        if (kind == 'c') cipher(kControlCipher);
        m.frame(193, 0, 367, 179);
        if (kind != 'v') m.across(193, 367, 99);
        if (kind == 'v') m.frame(0, 184, 188, 264);
        if (kind != 'c') m.frame(193, 184, 367, 264, kLowerRight);
    } else if (n == "quitmenu.gfx") {
        m.ground(page);
        m.frame(0, 0, 367, 264, kLower);
        m.across(0, 367, 220); m.down(94, 220, 264); m.down(270, 220, 264);
        federation_seal(g, 183.5, 94.1, .47, 0, false, .22);
    } else if (n == "net_pro.gfx" || n == "net_sel.gfx" || n == "net_ship.gfx" || n == "net_wait.gfx") {
        if (n == "net_sel.gfx") m.ground(page, {{210, 0, 367, 60}}); else m.ground(page);
        m.list(0, 0, 205, 264);
        if (n != "net_wait.gfx") m.frame(216, 72, 366, 190, kAll);
        if (n == "net_pro.gfx") federation_seal(g, 291, 122.3, .243, 0, false);
    } else if (n == "net_team.gfx") {
        m.ground(page);
        m.list(0, 20, 205, 132); m.list(0, 152, 205, 264);
    } else if (n == "createmi.gfx") {   // tabs above and below the lists are open towards the list
        m.ground(page);
        m.list(1, 21, 191, 113); m.list(1, 142, 191, 234); m.list(193, 21, 365, 234);
        for (const double y : {0., 121.}) {
            m.frame(1, y, 84, y + 21, {}, kBottom);
            m.frame(85, y + 113, 174, y + 134, kLowerLeft, kTop);
        }
    } else return false;
    return true;
}
// running light next to CONFIRM (linel001, liner001, glinl001, glinr001; 90 × 38, 39 frames): 18 strokes, the head runs to the middle or away from it
// and moves on by half a stroke per frame; brightness by the distance behind the head from the film
void running_light(VectorGraphic& g, bool green, bool right, double phase) {
    constexpr std::array<double, 12> red_trail{252, 199, 165, 150, 126, 119, 80, 55, 30, 18, 0, 0}, green_trail{250, 210, 203, 175, 159, 159, 110, 85, 60, 36, 20, 0};
    MenuFrames m{{g.shapes}};
    m.p.box(0, 0, 90, 38, kMenuGround);
    const double head = (phase * 39 - (green ? 2 : 30)) / 2;
    for (int i = 0; i < 18; ++i) {
        double back = std::fmod(head - i + 39, 19.5);
        if (back > 18.5) back = (19.5 - back) * 10;   // the stroke in front of the head fades in softly
        const auto at = std::min(size_t(back), size_t(10));
        const auto& trail = green ? green_trail : red_trail;
        const double v = back > 10 ? 0 : trail[at] + (trail[at + 1] - trail[at]) * (back - double(at));
        if (v <= 7) continue;
        const double x = right ? 90 - 5 * i - 3.8 : 5 * i + .8;
        const auto c = uint8_t(v);
        m.p.box(x, 0, x + 3, 38, green ? Rgb{0, c, 0} : Rgb{c, 0, 0});
    }
    if (right) m.frame(-274, -223, 93, 41, kLower); else m.frame(-3, -223, 364, 41, kLower);   // frame of the page that the film covers
}

// ---- engineering: frame and bars of the backgrounds engalloc.gfx and engdamag.gfx (640 × 480), straightened ----
constexpr Rgb kCyan{72, 176, 222}, kBlue{8, 78, 152}, kConsoleGreen{49, 172, 49}, kTitleBlue{16, 78, 145}, kTitleRed{170, 0, 0};
// three layers: all coloured areas assembled (title bars and boxes of one colour become one area), above them the black
// cut outs, last the inner life. The buttons themselves only draw what belongs into their cut out.
void engineering_console(VectorGraphic& g, bool damage) {
    Pen p{g.shapes};
    const Rgb black{0, 0, 0};
    face(g, 5.5, damage ? 108 : 112, 632, 370.2, {8, 8, 9, 12}, black);
    std::vector<VectorShape> cuts;
    const auto cut = [&](double x0, double y0, double x1, double y1, std::array<double, 4> r) { Pen{cuts}.box({x0, y0, x1, y1, r}, black); };
    const auto box = [&](double x0, double y0, double x1, double y1, double r, double w, Rgb c) {   // box with an even wall
        face(g, x0, y0, x1, y1, {r, r, r, r}, c);
        const double i = r - w;
        cut(x0 + w, y0 + w, x1 - w, y1 - w, {i, i, i, i});
    };
    // Transporter
    face(g, 13, 115.5, 163, 133.4, {9, 1.2, 1.2, 0}, kConsoleGreen);
    p.box(13, 130, 51, 282.5, kConsoleGreen);
    cut(15, 133.4, 49, 280.5, {0, 0, 0, 0});
    face(g, 13, 285, 51, 332, {0, 0, 10, 10}, kConsoleGreen);
    cut(15, 287, 49, 330, {0, 0, 8, 8});
    // ship window and title
    box(56.8, 137.1, 267.1, 330.9, 11.4, 2.9, kCyan);
    box(7, 334.8, 267.1, 367.5, 12.4, 2.9, kCyan);
    // title bars run into the rounding of the boxes
    face(g, 483, 352.4, 580, 369.4, {1.2, 0, 0, 1.2}, kTitleBlue);
    box(569.9, 315.9, 630.1, 369.4, 10, 2.2, kTitleBlue);
    if (damage) {
        box(272.5, 109.5, 630.8, 312.3, 11.4, 2.9, kCyan);
        face(g, 500.5, 309.4, 562.5, 346.9, {0, 0, 10.4, 10.4}, kCyan);   // RESET hangs on the frame
        cut(503.4, 312.3, 559.6, 344, {0, 0, 7.5, 7.5});
    } else {
        box(272.5, 113.7, 630.8, 217.4, 11.4, 2.9, kCyan);
        face(g, 310, 220.8, 494.5, 237.8, {0, 1.2, 1.2, 0}, kTitleBlue);     // SYSTEM ONLINE
        face(g, 272.3, 220.8, 316.7, 287, {1.8, 0, 1.2, 1.8}, kTitleBlue);
        cut(274.5, 224.5, 314.5, 284, {.8, .8, .8, .8});
        face(g, 310, 352.4, 478, 369.4, {0, 1.2, 1.2, 0}, kTitleRed);        // NOTENERGIE
        face(g, 272.3, 301.2, 316.7, 369.4, {1.8, 1.2, 0, 1.8}, kTitleRed);
        cut(274.5, 304.5, 314.5, 365.5, {.8, .8, .8, .8});
        face(g, 500, 220.8, 580, 237.8, {1.2, 0, 0, 1.2}, kTitleBlue);
        box(569.9, 220.8, 630.1, 310.4, 10, 2.2, kTitleBlue);
    }
    g.shapes.insert(g.shapes.end(), std::make_move_iterator(cuts.begin()), std::make_move_iterator(cuts.end()));
    p.box(56, 337, 58.4, 365.5, kCyan);
    if (damage) return;
    p.box(571, 265.9, 629, 268, kTitleBlue);
    p.gradient(540, 118, 613, 212, false, black, {255, 0, 0});   // overload range
    for (const double y : {124.0, 156.0, 188.0}) {   // holders of the bars
        const auto shelf = [&](double e, Rgb c) {
            p.fill({{float(284 + e), float(y + e)}, {float(307 - e), float(y + e)}, {float(307 - e), float(y + 6 + e)}, {float(350 - e), float(y + 6 + e)}, {float(350 - e), float(y + 12 - e)}, {float(284 + e), float(y + 12 - e)}}, c);
        };
        shelf(0, {255, 255, 255});
        shelf(1, kConsoleGreen);
    }
}

// transporter field, fills the cut out of engineering_console (15 … 49 × 133.4 … 280.5; x0 = position of the film): dark background; when beaming (tr_eng02/tr_dam02.flc, 120 frames) the middle glows up and two light edges run
// apart. Gradient from the brightnesses of the film frames.
Rgb beam(double v) {
    v = std::clamp(v, 0.0, 1.0);
    if (v < .55) return mix({4, 22, 6}, {38, 150, 36}, v / .55);
    if (v < .85) return mix({38, 150, 36}, {125, 255, 125}, (v - .55) / .3);
    return mix({125, 255, 125}, {255, 255, 255}, (v - .85) / .15);
}
void transporter_field(VectorGraphic& g, double x0, double frame, uint32_t ms) {
    const double c = 73.55, mid = .4 + c;   // half height and centre from y = 133
    g.bleed = 3;
    face(g, 15 - x0, -.1, 49 - x0, 148.1, {}, kConsoleGreen);   // frame edges that the film covers
    const auto pair = [&](double d0, double d1, double v0, double v1) {   // stripes at the distances d0 to d1 from the centre, both sides
        d1 = std::min(d1, c); d0 = std::max(d0, 0.0);
        if (d1 <= d0) return;
        for (const int side : {-1, 1}) {   // overlapping inwards so that the edge smoothing leaves no joints
            const double y0 = mid + side * (d0 - .5), y1 = mid + side * d1;
            g.shapes.push_back({VectorShape::Fill, Pen::corners(15 - x0, std::min(y0, y1), 49 - x0, std::max(y0, y1)), 1, {beam(v0), beam(v1)}, {1, 1}, {0, float(mid + side * d0)}, {0, float(mid + side * d1)}});
        }
    };
    const double idle = .05 + .025 * std::sin(ms * 2 * kPi / 5200.0);
    if (frame <= 0 || frame >= 118) { pair(0, c, idle + .03, idle); return; }
    const double edge = frame < 36 ? 1 + frame * .25 : 10 + (frame - 36) * .79;                 // Lichtkante
    const double band = frame < 36 ? 4 : std::max(1.4, 7 - (frame - 36) * .1);                  // their half width
    const double centre = frame < 36 ? 1 : frame < 58 ? 1 - (frame - 36) * .02 : std::max(.16, .56 - (frame - 58) * .0068);
    const double glow = std::min(1.0, frame / 22) * (frame < 45 ? .5 : std::max(.12, .5 - (frame - 45) * .009));
    pair(edge + 22, c, glow * .75, std::max(idle, glow * .35));
    pair(edge + band, edge + 22, glow * 1.25, glow * .75);
    const double line = frame < 40 ? 1 : .9;
    pair(edge, edge + band, line, glow * 1.25);
    pair(edge - band, edge, centre, line);
    pair(0, edge - band, centre, centre);
}

// lamp field of damage control (bgr.flc, 201 × 53): 13 × 3 lamps whose brightness changes softly
void lamp_field(VectorGraphic& g, uint32_t ms) {
    Pen p{g.shapes};
    p.box({1, 1, 200, 53, {8, 8, 8, 8}}, {6, 8, 8});
    const auto level = [](uint32_t cell, uint32_t step) {   // three levels, about half bright
        uint32_t v = cell * 2654435761u ^ (step * 40503u + 12345u);
        v ^= v >> 13; v *= 0x5bd1e995u; v ^= v >> 15;
        return v % 8 < 4 ? .66 : v % 8 < 7 ? .33 : .19;
    };
    for (uint32_t i = 0; i < 39; ++i) {
        const uint32_t t = ms + i * 137, step = t / 1300;
        const double part = std::clamp((t % 1300) / 450.0, 0.0, 1.0), v = level(i, step) + (level(i, step + 1) - level(i, step)) * part * part * (3 - 2 * part);
        const float x = float(14 + 14.45 * (i % 13)), y = float(13 + 14.45 * (i / 13));
        const Rgb c{0, uint8_t(v * 255), 0};
        p.ring(x, y, 6.8, 6.8, 0, 0, c);
    }
    p.box({1, 1, 200, 53, {9, 9, 9, 9}, 2}, {16, 192, 200});
}

// buttons of engineering: measures of the template, brought to the button size w × h
void round_button(VectorGraphic& g, const char* name, double w, double h, double y, double scale, Touch t) {   // ea_*, damctrl*
    Pen p{g.shapes};
    p.box({0, 0, w, h, {5, 5, 5, 5}}, {0, 16, 41});
    face(g, .8, .8, w - .8, h - .8, {4.5, 4.5, 4.5, 4.5}, touched({32, 32, 156}, {40, 40, 190}, t));
    g.symbols.push_back(symbol(name, w / 2, y, scale, touched({46, 190, 46}, {123, 255, 123}, t)));
}
void power_button(VectorGraphic& g, bool emergency, Touch t) {   // stdpwr*, empowr*
    Pen p{g.shapes};
    const double x0 = 2, x1 = 39, y0 = emergency ? 2 : 0, y1 = emergency ? 60 : 56.5;   // in the cut out of the console (engineering_console), position at (274, 304) or (274, 226)
    face(g, x0, y0, x1, y1, {.6, .6, .6, .6}, emergency ? touched({158, 0, 0}, {255, 52, 38}, t) : touched({16, 82, 148}, {16, 121, 239}, t));
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, k = 1;
    if (emergency) {   // symbol in the octagon, above and below it an angle
        const Rgb c = touched({225, 140, 0}, {255, 225, 90}, t);
        for (const int s : {-1, 1}) p.stroke({{float(cx - 14.3 * k), float(cy + s * 16.6 * k)}, {float(cx), float(cy + s * 21.8 * k)}, {float(cx + 14.3 * k), float(cy + s * 16.6 * k)}}, 2.2 * k, c);
        g.symbols.push_back(symbol("engineering", cx, cy, .137 * k, c));
    } else g.symbols.push_back(symbol("engineering", cx, cy, .143 * k, touched({245, 180, 0}, {255, 200, 30}, t)));
}
// three ovals in the lower part of the alert box (572.1 to 627.9 × 268 to 308.2): 3 points distance everywhere, also between them. row = 0 to 2, the
// button fields of the original (54 × 12 from y = 268) stay valid for the mouse.
void lamp_button(VectorGraphic& g, int row, Rgb c) {   // grna_*, yloa_*, reda_*
    Pen{g.shapes}.ring(27, 7.7 + .4 * row, 24.9, 4.7, 0, 0, c);
    g.bleed = 2;
}
void reset_button(VectorGraphic& g, Touch t) {   // dcalrt* (63 × 35)
    face(g, 5, 0, 58, 30.4, {0, 0, 6, 6}, touched({49, 117, 148}, {66, 174, 215}, t));
}
// small parts of engineering; false: unknown
bool engineering_part(VectorGraphic& g, const std::string& n, int w, int h, Rgb color, uint32_t ms, double phase, Touch t) {
    Pen p{g.shapes};
    if (n == "engalloc.gfx" || n == "engdamag.gfx") engineering_console(g, n == "engdamag.gfx");
    else if (n == "buttons.gfx") face(g, .4, .4, w - .4, h - .4, {1.6, 1.6, 1.6, 1.6}, touched({16, 82, 148}, {107, 156, 255}, t));
    else if (n == "grnslide.gfx") level_bar(g, w * phase, h, {40, 165, 40}, {92, 245, 92});
    else if (n == "redslide.gfx") level_bar(g, w * phase, h, {205, 195, 0}, {255, uint8_t(255 * (1 - phase)), 0});
    else if (n == "dcslide.gfx") level_bar(g, w * phase, h, {205, 155, 0}, {255, 206, 10});
    else if (n == "chiq.gfx") {
        for (const double y : {4.0, 10.0}) p.box(0, y, 6.5, y + 2, kBlue);
        p.box(4, 4, 6.5, 12, kBlue);
        p.box(6, 0, 16, 16, kBlue);
        face(g, 7, 1, 15, 15, {0, 0, 0, 0}, touched({44, 225, 44}, {115, 255, 115}, t));
    } else if (n == "dcchick.gfx") {
        face(g, 0, 0, w, h, {0, 0, 0, 0}, touched({190, 0, 0}, {255, 0, 0}, t));
        p.box(6.3, 1, 8.7, h - 1, {0, 0, 0});
    } else if (n == "dcdmglvl.gfx") face(g, 0, 0, w, h, {1.6, 1.6, 1.6, 1.6}, scaled(color, .92));
    else if (n == "dclockup.gfx") {
        face(g, 0, 0, w, h, {1.6, 1.6, 1.6, 1.6}, touched({115, 0, 0}, {255, 0, 0}, t));
        p.box(1, 5, w - 1, 9, {40, 0, 0}, .8 * (1 - t.press));
    } else if (n == "dcalrtup.gfx") reset_button(g, t);
    else if (n == "grna_off.gfx") lamp_button(g, 0, touched({0, 100, 0}, {0, 215, 0}, t));
    else if (n == "yloa_off.gfx") lamp_button(g, 1, touched({181, 130, 0}, {255, 210, 0}, t));
    else if (n == "reda_off.gfx") lamp_button(g, 2, touched({102, 0, 0}, {225, 0, 0}, t));
    else if (n == "tr_eng01.flc" || n == "tr_dam01.flc") transporter_field(g, 16, 0, ms);
    else if (n == "tr_eng02.flc" || n == "tr_dam02.flc") transporter_field(g, 17, phase * 120, ms);
    else if (n == "bgr.flc") lamp_field(g, ms);
    else return false;
    return true;
}
void transporter_button(VectorGraphic& g, bool pressed, Touch t) {   // tranupea, trandnea (40 × 47)
    Pen p{g.shapes};
    const Rgb green = scaled(kConsoleGreen, 1 + .16 * t.hover), black{0, 0, 0};
    if (pressed) p.box({4.5, 3.5, 35.5, 43.5, {0, 0, 6.5, 6.5}}, green);   // the frames are drawn by engineering_console
    const double cx = 20, cy = 23.5, k = pressed ? .118 : .122;
    std::vector<Point> arrow;
    for (const auto& q : std::initializer_list<std::array<double, 2>>{{0, -146}, {126, -62}, {69, -62}, {69, 62}, {126, 62}, {0, 146}, {-126, 62}, {-69, 62}, {-69, -62}, {-126, -62}})
        arrow.push_back({float(cx + q[0] * k), float(cy + q[1] * k)});
    if (pressed) p.fill(arrow, black);
    else { arrow.push_back(arrow[0]); arrow.push_back(arrow[1]); p.stroke(arrow, .75, green); }
    g.symbols.push_back(symbol("figure", cx, cy, k, green));
}
// ---- common building blocks of the blue consoles (science, library) ----
constexpr Rgb kFrame{40, 95, 196}, kKeyGreen{33, 136, 33}, kKeyLit{50, 209, 50}, kRowBlue{28, 72, 151}, kRowLit{44, 104, 220}, kBlack{0, 0, 0};
// first all coloured boxes, then the black cut outs (order of the three layers)
struct Desk {
    VectorGraphic& g;
    std::vector<VectorShape> cuts;
    void box(double x0, double y0, double x1, double y1, std::array<double, 4> r, double w, Rgb c) {
        face(g, x0, y0, x1, y1, r, c);
        std::array<double, 4> in{};
        for (size_t i = 0; i < 4; ++i) in[i] = std::max(0.0, r[i] - w);
        Pen{cuts}.box({x0 + w, y0 + w, x1 - w, y1 - w, in}, kBlack);
    }
    void box(double x0, double y0, double x1, double y1, double r, double w, Rgb c) { box(x0, y0, x1, y1, {r, r, r, r}, w, c); }
    void bar(double x0, double y0, double x1, double y1, Rgb c) { Pen{cuts}.box(x0, y0, x1, y1, c); }   // dividing line in the cut out
    void finish() { g.shapes.insert(g.shapes.end(), std::make_move_iterator(cuts.begin()), std::make_move_iterator(cuts.end())); }
};
void digits(VectorGraphic& g, const char* text, double x0, double x1, double top, double base, Rgb c) { g.texts.push_back({base - top, x1 - x0, x0, base, text, c}); }
void science_console(VectorGraphic& g) {   // science.gfx
    Pen p{g.shapes};
    p.box({12, 112, 476, 397, {20, 4, 4, 14}}, kBlack);
    p.box({507, 112, 632, 396, {4, 20, 20, 4}}, kBlack);
    Desk d{g, {}};
    d.box(15.6, 116.6, 243.4, 296.4, 3.6, 2.6, kFrame);      // map
    d.bar(17, 274.6, 242, 277.2, kFrame);
    d.bar(68.8, 276, 71.2, 295, kFrame);
    d.box(248.6, 116.6, 471.4, 145.4, 3.6, 2.6, kFrame);     // Titel
    d.bar(275.8, 118, 278.2, 144, kFrame);
    d.bar(441.8, 118, 444.2, 144, kFrame);
    d.box(248.6, 147.6, 471.4, 296.4, 3.6, 2.6, kFrame);     // ship
    d.box(508.6, 211.6, 629.4, 338.4, 3.6, 2.6, kFrame);     // data
    d.finish();
    digits(g, "7", 395.5, 407.5, 384, 393, kFrame);
    digits(g, "4336", 421.5, 472.5, 384, 393, kFrame);
    digits(g, "7", 540.5, 552.5, 384, 393, kFrame);
    digits(g, "4331", 567, 615, 384, 393, kFrame);
}
void library_console(VectorGraphic& g) {   // library.gfx
    Pen{g.shapes}.box(9, 104, 631.5, 379, kBlack);
    Desk d{g, {}};
    d.box(12.6, 107.6, 249.4, 294.4, 3.6, 2.6, kFrame);      // picture
    d.box(12.6, 297.6, 249.4, 326.4, 3.6, 2.6, kFrame);      // Titel
    d.bar(39.8, 299, 42.2, 325, kFrame);
    d.bar(219.8, 299, 222.2, 325, kFrame);
    d.box(254.6, 107.6, 485.4, 376.4, 3.6, 2.6, kFrame);     // text
    d.box(490.6, 107.6, 628.4, 260.4, 3.6, 2.6, kFrame);     // topics with scroll bar
    d.bar(492, 124.7, 627, 127.2, kFrame);
    d.bar(614.05, 126, 615.55, 259, kFrame);   // list lines reach to 614
    d.bar(614, 137.8, 627, 139.3, kFrame);
    d.bar(614, 245.8, 627, 247.3, kFrame);
    d.box(490.6, 263.6, 628.4, 376.4, 3.6, 2.6, kFrame);     // cross references
    d.finish();
    digits(g, "7", 177, 188.5, 330, 339, kFrame);
    digits(g, "7241", 203.5, 249.5, 330, 339, kFrame);
}
// red field of the library (libanim1.flc, 98 × 47): 4 × 8 fields, single ones light up
void library_field(VectorGraphic& g, uint32_t ms) {
    face(g, 3, 4, 94, 44, {6, 6, 6, 6}, kFrame);
    face(g, 5, 6, 92, 42, {4, 4, 4, 4}, {115, 0, 0});
    Pen p{g.shapes};
    const auto lit = [](uint32_t cell, uint32_t step) {
        uint32_t v = cell * 2654435761u ^ (step * 40503u + 977u);
        v ^= v >> 13; v *= 0x5bd1e995u; v ^= v >> 15;
        return v % 4 == 0 ? 1.0 : 0.0;
    };
    for (uint32_t i = 0; i < 32; ++i) {
        const uint32_t t = ms + i * 211, step = t / 700, col = i % 4, row = i / 4;
        const double v = lit(i, step) + (lit(i, step + 1) - lit(i, step)) * std::clamp((t % 700) / 130.0, 0.0, 1.0);
        if (v <= 0) continue;
        const std::array<double, 4> r{i == 0 ? 4.0 : 0, i == 3 ? 4.0 : 0, i == 31 ? 4.0 : 0, i == 28 ? 4.0 : 0};
        p.box({5 + 21.75 * col, 6 + 4.5 * row, 26.75 + 21.75 * col, 10.5 + 4.5 * row, r}, {207, 0, 0}, v);
    }
}
// arrows and grip of the scroll bars (commbtns.gfx, 9 × 9)
// slider of the menu pages: track of any width, caps (8 wide) left and right beside it, grip (9 wide); height 23 each
bool slider_part(VectorGraphic& g, const std::string& n, int w, Touch t) {
    constexpr Rgb kRim{55, 55, 255}, kRimLit{0, 255, 255}, kDark{0, 93, 0}, kBright{47, 255, 47};
    Pen p{g.shapes};
    if (n == "slider#track") {
        p.box(0, 3, w, 20, {0, 0, 0});
        p.box(w * .6, 6, w, 17, kBright);
        p.gradient(w * .33, 6, w * .68, 17, false, kDark, kBright);
        p.gradient(0, 6, w * .335, 17, false, {0, 0, 0}, kDark);
        p.box(0, 5, w, 6, kRim); p.box(0, 17, w, 18, kRim);
    } else if (n == "slider#left") face(g, 1.5, 5, 8, 18, {6.5, 0, 0, 6.5}, touched(kRim, kRimLit, t));
    else if (n == "slider#right") face(g, 0, 5, 6.5, 18, {0, 6.5, 6.5, 0}, touched(kRim, kRimLit, t));
    else if (n == "slider#thumb") {
        const Rgb rim = touched({135, 135, 135}, {215, 215, 215}, t), arrow = touched({0, 123, 0}, {47, 255, 47}, t);
        p.fill({{0, 0}, {9, 0}, {9, 1.4f}, {5.9f, 5}, {5.9f, 18}, {9, 21.6f}, {9, 23}, {0, 23}, {0, 21.6f}, {3.1f, 18}, {3.1f, 5}, {0, 1.4f}}, rim);
        p.fill({{1.3f, .9f}, {7.7f, .9f}, {5, 4.3f}, {4, 4.3f}}, arrow);
        p.fill({{4, 18.7f}, {5, 18.7f}, {7.7f, 22.1f}, {1.3f, 22.1f}}, arrow);
        p.box(4, 4.9, 5, 18.1, touched({255, 0, 0}, {255, 120, 110}, t));
    } else return false;
    return true;
}
void scroll_arrow(Pen& p, double x, double y, bool up, Rgb c) {
    if (up) p.fill({{float(x + 4.5), float(y + 1.2)}, {float(x + 8), float(y + 8)}, {float(x + 1), float(y + 8)}}, c);
    else p.fill({{float(x + 1), float(y + 1)}, {float(x + 8), float(y + 1)}, {float(x + 4.5), float(y + 7.8)}}, c);
}
constexpr Rgb kCommBlue{48, 115, 239}, kCommCyan{49, 188, 242};
void communications_console(VectorGraphic& g) {   // commstat.gfx
    Pen p{g.shapes};
    p.box({97, 19, 542, 455, {14, 14, 14, 14}}, kBlack);
    Desk d{g, {}};
    d.box(103.6, 22.7, 535.3, 59.3, {7, 7, 0, 0}, 2.6, kCommBlue);       // Titel
    d.bar(139.7, 24, 142.3, 58, kCommBlue);
    d.box(103.6, 65.6, 257.7, 234.2, 0, 2.6, kCommBlue);                 // preview
    d.box(103.6, 241.6, 257.7, 423.3, {0, 0, 0, 7}, 2.6, kCommBlue);     // list and HAIL
    d.bar(105, 388, 256, 390.6, kCommBlue);
    d.bar(139.7, 390, 142.3, 422, kCommBlue);
    d.bar(173.7, 231, 187.4, 245, kBlack);                               // connection of the two boxes
    d.bar(173.7, 234.2, 187.4, 241.6, kCommBlue);
    d.box(263.6, 241.6, 535.3, 423.3, {0, 0, 7, 0}, 2.6, kCommBlue);     // targets
    d.bar(265, 388, 534, 390.6, kCommBlue);
    d.bar(519.9, 243, 521.9, 389, kCommBlue);
    d.bar(521, 254.8, 534, 256.2, kCommBlue);
    d.bar(521, 375.8, 534, 377.2, kCommBlue);
    d.finish();
    scroll_arrow(p, 523, 245, true, {33, 80, 164});
    scroll_arrow(p, 523, 378, false, {33, 80, 164});
    digits(g, "7", 417, 431, 436.5, 449, kCommBlue);
    digits(g, "4114", 452, 516, 436.5, 449, kCommBlue);
}
// signal display of communication (commstat.flc, 274 × 170, 60 frames): signs, colour change, bar lengths and digits from the film
void signal_display(VectorGraphic& g, double phase) {
    const double f = phase * 60;
    Pen p{g.shapes};
    const Rgb lime{0, 255, 0}, yellow{255, 255, 0}, red{255, 0, 0}, small{40, 95, 196};
    struct Step { double at; Rgb c; };
    const auto colour = [&](std::initializer_list<Step> s) { Rgb c = s.begin()->c; for (const Step& q : s) if (f >= q.at) c = q.c; return c; };
    const auto tri = [&](double x, double y0, double y1, Rgb c) { p.fill({{float(x - 13.3), float(y0)}, {float(x + 13.3), float(y0)}, {float(x), float(y1)}}, c); };
    tri(18.9, 11.4, 38.4, colour({{0, lime}, {15, kCommCyan}, {30, lime}, {45, kCommCyan}}));
    tri(52.2, 38.4, 11.4, colour({{0, kCommBlue}, {29, lime}, {59, kCommBlue}}));
    tri(18.9, 71.8, 44.8, colour({{0, lime}, {20, kCommBlue}, {41, lime}}));
    tri(52.2, 44.8, 71.8, colour({{0, kCommBlue}, {10, kCommCyan}, {21, kCommBlue}, {31, kCommCyan}, {42, kCommBlue}, {52, kCommCyan}}));
    p.box({4.2, 83.2, 33.8, 107.4, {3, 3, 3, 3}}, colour({{0, kCommCyan}, {18, kCommBlue}, {36, kCommCyan}, {54, kCommBlue}}));
    p.box({37.6, 83.2, 67.2, 107.4, {3, 3, 3, 3}}, colour({{0, lime}, {22, kCommCyan}, {45, lime}}));
    digits(g, "113", 21, 31, 101.6, 104.8, {8, 40, 60});
    digits(g, "068", 53.4, 64, 101.6, 104.8, {0, 60, 20});
    // frame and bars: fixed division, visible up to the length of the moment
    face(g, 79.7, 2.4, 270.2, 94.2, {1.5, 1.5, 7, 7}, lime);
    face(g, 82.4, 5.1, 267.5, 91.5, {.5, .5, 4.6, 4.6}, kBlack);
    const auto at = [&](std::initializer_list<std::array<double, 2>> k) {
        const std::array<double, 2>* a = k.begin();
        for (const auto* b = a + 1; b != k.end(); a = b++) if (f < (*b)[0]) return (*a)[1] + ((*b)[1] - (*a)[1]) * (f - (*a)[0]) / ((*b)[0] - (*a)[0]);
        return (*a)[1];
    };
    const std::array<double, 3> ends{at({{0, 244}, {9, 213}, {19, 213}, {39, 147}, {49, 180}, {60, 246}}), at({{0, 174}, {14, 134}, {29, 134}, {60, 176}}),
                                     at({{0, 214}, {10, 157}, {15, 146}, {17, 146}, {29, 180}, {41, 147}, {44, 146}, {49, 163}, {60, 222}})};
    for (int i = 0; i < 3; ++i) {
        const double y = 15.2 + 24.05 * i, end = ends[size_t(i)];
        for (const auto& [x0, x1, c] : {std::tuple{131.4, 134.4, yellow}, {136.6, 154.4, yellow}, {155.2, 159.2, lime}, {160.2, 205.4, yellow}, {207.4, 213.2, lime}, {214.8, 220.4, red}, {222, 244.2, red}})
            if (end > x0) p.box(x0, y, std::min(x1, end), y + 8.6, c);
        const bool on = i == 0 || (i == 2) == ((f >= 10 && f < 25) || f >= 45);
        if (on) p.fill({{86, float(y + .6)}, {92.4f, float(y + 4.3)}, {86, float(y + 8)}}, red);
        digits(g, i == 0 ? "035" : i == 1 ? "258" : "004", 96, 124.6, y + .4, y + 8.3, kCommCyan);
        const double x = end + 1.4;
        digits(g, i == 0 ? "118" : i == 1 ? "7741" : "00471", x, x + (i == 0 ? 11 : i == 1 ? 14 : 19), y - .2, y + 3, small);
        digits(g, i == 0 ? "01" : i == 1 ? "821" : "94", x + (i == 0 ? 4 : i == 1 ? 4 : 11), x + (i == 0 ? 11 : i == 1 ? 14 : 19), y + 4.6, y + 7.8, small);
    }
    for (const double x : {157.3, 210.3}) p.fill({{float(x - 3.4), 81.6f}, {float(x), 75.2f}, {float(x + 3.4), 81.6f}}, red);
    digits(g, "6316  20552970512", 202, 258, 85, 88.4, {200, 200, 0});
    digits(g, "SIGNAL STRENGTH  114", 87.6, 172, 98, 102.6, {0, 170, 0});
    digits(g, "7", 200.6, 211, 98.6, 107, lime);
    digits(g, "4105", 220, 261.4, 98.6, 107, lime);
    // Zahlenkolonnen
    const auto pick = [&](std::initializer_list<std::pair<double, const char*>> s) { const char* t = s.begin()->second; for (const auto& q : s) if (f >= q.first) t = q.second; return t; };
    const auto put = [&](int row, double right, const char* t, Rgb c) {   // right aligned, 6 points per digit
        if (!*t) return;
        const double base = std::array{123.7, 137.8, 151.6, 165.5}[size_t(row)];
        digits(g, t, right - 6.15 * double(std::string(t).size()), right, base - 5.5, base, c);
    };
    put(0, 23.8, "758", kCommBlue); put(0, 41.2, "24", kCommBlue);
    put(0, 81.2, "9", kCommBlue); put(0, 98.6, "24", kCommBlue); put(0, 116, "44", kCommBlue); put(0, 145, "0001", kCommBlue);
    put(1, 17.8, "99", kCommCyan); put(1, 35.2, pick({{0, "16"}, {35, ""}}), kCommCyan); put(1, 52.4, "44", kCommCyan);
    put(1, 93.4, pick({{0, "035"}, {10, "560"}, {24, "9"}, {34, "039"}, {46, "92"}}), kCommCyan);
    put(1, 104.6, "5", kCommCyan); put(1, 128.4, "758", kCommCyan); put(1, 146.2, "24", kCommCyan); put(1, 164, "99", kCommCyan); put(1, 194, "0000", kCommCyan);
    put(1, 261.4, f >= 12 && f < 30 ? "0326001342" : f >= 30 && f < 41 ? "0326001325" : f >= 41 && f < 48 ? "0376001325" : f >= 48 && f < 57 ? "0376001342" : "0356001342", kCommCyan);
    put(2, 17.8, "4", kCommCyan); put(2, 35.2, pick({{0, "33"}, {7, "58"}, {28, "71"}, {49, "33"}}), kCommCyan); put(2, 52.4, pick({{0, "01"}, {45, "93"}, {49, "01"}}), kCommCyan);
    put(2, 93.4, "0", kCommCyan); put(2, 104.6, pick({{0, "4"}, {22, "0"}, {55, "4"}}), kCommCyan); put(2, 128.4, "81", kCommCyan); put(2, 146.2, "2", kCommCyan); put(2, 164, "33", kCommCyan);
    put(2, 194, pick({{0, "0013"}, {14, "0004"}, {33, "142"}, {44, "0013"}}), kCommCyan); put(2, 243.2, "1001427", kCommCyan);
    put(3, 17.8, pick({{0, "81"}, {26, "00"}, {52, "81"}}), kCommCyan); put(3, 35.2, "4", kCommCyan); put(3, 53, "86", kCommCyan);
    put(3, 93.4, "002", kCommCyan); put(3, 104.6, "7", kCommCyan); put(3, 128.4, pick({{0, "331"}, {28, "334"}, {50, "331"}}), kCommCyan); put(3, 146.2, "67", kCommCyan);
    put(3, 164, "77", kCommCyan); put(3, 194, "43", kCommCyan); put(3, 249, "59258011", kCommCyan);
}
// control cross (guide.gfx): 0 up, 1 down, 2 left, 3 right, 4 plus, 5 minus; centre of the circle from the cell w × h
void pad_key(VectorGraphic& g, int part, double w, double h, Touch t) {
    constexpr double kOut = 29.3, kIn = 14.9, kHub = 13.3, kGap = .8;
    Pen p{g.shapes};
    const Rgb c = touched({41, 190, 41}, {107, 255, 115}, t);
    if (part >= 4) {
        const double cx = w / 2, cy = part == 4 ? 13.5 : .5, s = part == 4 ? -1 : 1, y = cy + s * 6.2;
        std::vector<Point> o;
        const double lift = std::asin(kGap / kHub) * 180 / kPi;
        for (int i = 0; i <= 24; ++i) { const double a = (lift + (180 - 2 * lift) * i / 24) * kPi / 180; o.push_back({float(cx + kHub * std::cos(a)), float(cy + s * kHub * std::sin(a))}); }
        p.fill(std::move(o), c);
        p.box(cx - 3.8, y - .9, cx + 3.8, y + .9, kBlack);
        if (part == 4) p.box(cx - .9, y - 3.8, cx + .9, y + 3.8, kBlack);
        return;
    }
    const double cx = part == 2 ? 29.5 : part == 3 ? w - 29.5 : part == 1 ? w / 2 + 1 : w / 2, cy = part == 0 ? 29.5 : part == 1 ? h - 29.5 : h / 2;
    const double mid = std::array{270.0, 90.0, 180.0, 0.0}[size_t(part)];
    const auto at = [&](double r, double deg) { return Point{float(cx + r * std::cos(deg * kPi / 180)), float(cy + r * std::sin(deg * kPi / 180))}; };
    std::vector<Point> o;   // sides parallel to the joint between the fields
    const double a0 = 45 - std::asin(kGap / kOut) * 180 / kPi, a1 = 45 - std::asin(kGap / kIn) * 180 / kPi;
    for (int i = 0; i <= 17; ++i) o.push_back(at(kOut, mid - a0 + 2 * a0 * i / 17));
    for (int i = 0; i <= 11; ++i) o.push_back(at(kIn, mid + a1 - 2 * a1 * i / 11));
    p.fill(std::move(o), c);
    const Point tip = at(26.6, mid), foot = at(17.2, mid);
    const double nx = -std::sin(mid * kPi / 180) * 4.8, ny = std::cos(mid * kPi / 180) * 4.8;
    p.fill({tip, {float(foot[0] + nx), float(foot[1] + ny)}, {float(foot[0] - nx), float(foot[1] - ny)}}, kBlack);
}
// button with symbol field and bar of one area (LIBRARY scibtns.gfx, SCIENCE libbtns.gfx): the bar sits at the top or bottom of the field
void wide_button(VectorGraphic& g, double w, double h, double field, double bar0, double bar1, const char* name, double scale, Touch t) {
    const bool low = bar1 > h - 1;
    const Rgb green = touched(kKeyGreen, kKeyLit, t);
    face(g, .6, .6, field, h - .6, {2.4, low ? 2.4 : 0, low ? 0 : 2.4, 2.4}, green);
    face(g, field - 3, bar0, w - .6, bar1, {0, 2.4, 2.4, 0}, green);
    face(g, 2.8, 2.8, field - 2.2, h - 2.8, {1.6, 1.6, 1.6, 1.6}, kBlack);
    face(g, 3.8, 3.8, field - 3.2, h - 3.8, {1, 1, 1, 1}, touched({16, 33, 72}, {36, 84, 176}, t));
    g.symbols.push_back(symbol(name, (field + .6) / 2, h / 2, scale, touched({46, 190, 46}, {95, 255, 95}, t)));
}
// lamps of science (scianim1 to 3.flc, 30 frames of 67 ms): colour change per lamp from the films, softly blended
struct LampStep { int frame; char c; };
Rgb lamp_colour(std::initializer_list<LampStep> steps, double frame) {
    const auto rgb = [](char c) { return c == 'B' ? kFrame : c == 'b' ? Rgb{16, 33, 72} : c == 'G' ? Rgb{45, 187, 45} : c == 'g' ? Rgb{30, 124, 30} : c == 'R' ? Rgb{255, 0, 0} : Rgb{139, 0, 0}; };
    const LampStep *now = steps.begin(), *before = steps.end() - 1;
    for (const LampStep* s = steps.begin() + 1; s != steps.end(); ++s) if (frame >= s->frame) { before = now; now = s; }
    return mix(rgb(before->c), rgb(now->c), std::clamp((frame - now->frame) / 2.0, 0.0, 1.0));
}
bool science_lamps(VectorGraphic& g, const std::string& n, double phase) {
    Pen p{g.shapes};
    const double f = phase * 30;
    const auto oval = [&](int row, std::initializer_list<LampStep> s) { p.ring(15.5, 9.5 + 17 * row, 11.4, 6.4, 0, 0, lamp_colour(s, f)); };
    const auto pill = [&](double x, std::initializer_list<LampStep> s) { p.box({x, 2.1, x + 29, 13.9, {5.9, 5.9, 5.9, 5.9}}, lamp_colour(s, f)); };
    if (n == "scianim1.flc") {
        oval(0, {{0, 'b'}, {6, 'g'}, {14, 'B'}, {19, 'G'}, {26, 'B'}});
        oval(1, {{0, 'G'}, {6, 'g'}, {10, 'b'}, {14, 'g'}, {19, 'B'}, {23, 'b'}});
        oval(2, {{0, 'g'}, {3, 'B'}, {10, 'G'}, {14, 'b'}, {19, 'g'}, {23, 'b'}, {26, 'G'}});
    } else if (n == "scianim2.flc") {
        oval(0, {{0, 'B'}, {1, 'G'}, {5, 'b'}, {10, 'g'}, {14, 'b'}, {17, 'G'}, {21, 'g'}, {24, 'B'}});
        oval(1, {{0, 'g'}, {1, 'b'}, {5, 'g'}, {10, 'B'}, {14, 'b'}, {21, 'G'}, {27, 'g'}});
        oval(2, {{0, 'g'}, {5, 'B'}, {10, 'G'}, {17, 'B'}, {21, 'b'}, {27, 'g'}});
    } else if (n == "scianim3.flc") {
        pill(4, {{0, 'B'}, {6, 'b'}, {20, 'B'}});
        pill(38, {{0, 'b'}, {6, 'B'}, {14, 'b'}, {20, 'B'}, {23, 'b'}, {26, 'B'}});
        pill(72, {{0, 'B'}, {3, 'b'}, {9, 'B'}, {14, 'b'}, {17, 'B'}, {20, 'b'}, {23, 'B'}});
        p.ring(112, 8, 5.9, 5.9, 0, 0, lamp_colour({{0, 'R'}, {9, 'r'}, {14, 'R'}, {20, 'r'}}, f));
    } else return false;
    return true;
}
// ---- helm (weapons.gfx, wbuttons.gfx) and navigation (nav.gfx, navb.gfx, navslide.gfx) ----
constexpr Rgb kKeyBlue{28, 72, 151}, kNavBlue{14, 92, 176};
void helm_console(VectorGraphic& g) {
    Pen p{g.shapes};
    p.box({33, 29, 189.5, 294, {11, 11, 11, 11}}, kBlack);       // power
    p.box({22, 362, 209, 443, {13, 13, 13, 13}}, kBlack);        // tractor beam and phasers
    p.box({253.5, 68, 614.5, 443, {12, 12, 13, 13}}, kBlack);    // Waffenkontrolle
    Desk d{g, {}};
    d.box(36.6, 32.6, 186.6, 61.4, {7, 7, 0, 0}, 2.6, kCyan);
    d.box(27.6, 366.6, 203.4, 437.4, 7, 2.6, kCyan);
    d.bar(100.3, 368, 102.9, 436, kCyan);
    d.box(258.4, 72.6, 611, 105.4, {7, 7, 0, 0}, 2.6, kCyan);    // Titel
    d.bar(290.4, 74, 293, 104, kCyan);
    d.box(258.4, 110.4, 443.4, 315.4, {0, 0, 0, 7}, 2.6, kCyan); // target
    d.bar(260, 128.2, 442, 130.8, kCyan);
    d.box(448.4, 110.4, 611, 217.4, 0, 2.6, kCyan);              // shields
    d.bar(450, 128.2, 610, 130.8, kCyan);
    d.box(448.4, 222.4, 611, 315.4, {0, 0, 7, 0}, 2.6, kCyan);   // Alarm
    d.bar(508.4, 224, 511, 314, kCyan);
    d.bar(450, 246, 509, 248.6, kCyan);
    d.finish();
    p.gradient(40, 70, 183.2, 101, true, {200, 0, 0}, kBlack);   // overload range
    for (const double x : {44.0, 88.0, 135.0}) {   // holders of the bars with the number field
        const double x1 = x == 44 ? 86 : x + 45;
        const auto shelf = [&](double e, Rgb c) {
            p.fill({{float(x + e), float(267 + e)}, {float(x + 11.5 + e), float(267 + e)}, {float(x + 11.5 + e), float(258 + e)}, {float(x1 - e), float(258 + e)}, {float(x1 - e), float(274 - e)}, {float(x + e), float(274 - e)}}, c);
        };
        shelf(0, {255, 255, 255});
        shelf(.9, kConsoleGreen);
    }
}
constexpr Rgb kAim{255, 120, 20};   // sub target: orange from the film, glowing
// ticks of the viewer (wborder.gfx, acquire.flc with 30, locked.flc with 8 frames, 178 × 181): first the red strokes run to the middle, then
// the whole ring contracts and turns by 6° per frame, acquired it keeps turning. Measures and sequence from the film frames.
// acquired it is orange like the inner ring of the full screen HUD (sub target; red in the film), the colour passes over while contracting.
void sight(VectorGraphic& g, const std::string& n, double frame) {
    Pen p{g.shapes};
    const double aimed = n == "locked.flc" ? 1 : n == "acquire.flc" ? std::clamp((frame - 18) / 11, 0.0, 1.0) : 0;
    const Rgb red = mix({255, 0, 0}, kAim, aimed), cyan = mix({85, 215, 255}, kAim, aimed);
    const auto marks = [&](double angle, double reds, double scale, bool blue, bool all_red, double alpha) {   // reds: outer radius of the red strokes
        for (int i = 0; i < 24; ++i) {
            const bool axis = i % 6 == 0, half = i % 6 == 3;
            if (!axis && !half && !blue) continue;
            const double out = axis || half ? reds : 90 * scale, len = (axis ? 27 : half ? 17 : 9) * (axis || half ? std::max(.25, reds / 90) : scale);
            const double a = (angle + 15 * i) * kPi / 180, c = std::cos(a), s = std::sin(a);
            const double e = axis || half ? 1 : out / (90 * scale);
            p.stroke({{float(89 + c * (out - len)), float(90.5 + s * (out - len))}, {float(89 + c * out * e), float(90.5 + s * out * e)}}, (axis ? 2.2 : 1.5) * (.45 + .55 * scale), axis || half || all_red ? red : cyan, axis || half ? alpha : 1);
        }
    };
    if (n == "wborder.gfx") marks(0, 90, 1, true, false, 1);
    else if (n == "locked.flc") marks(6 * 15 + 9.6 * frame, 20.5, 20.5 / 90, true, true, 1);
    else if (frame < 15) marks(0, std::max(4.0, 90 - 6 * frame), 1, true, false, std::clamp((15 - frame) / 6, 0.0, 1.0));
    else {
        const double r = 90 - 4.68 * std::min(frame - 14, 15.0);
        marks(-6 * (std::min(frame, 29.0) - 14.5), r, r / 90, true, false, 1);
    }
}
// error message on the main viewer (guru.flc, 554 × 192, 2 frames of 1 s each): the frame blinks. Lies above the film that brings the viewer frame
void guru(VectorGraphic& g, double phase) {
    Pen p{g.shapes};
    const Rgb red{204, 0, 0}, ground{8, 8, 8};
    p.box(8, 46, 546, 146, ground);
    if (phase < .5) { p.box(8, 49, 546, 143, red); p.box(12.5, 53.5, 541.5, 138.5, ground); }
    digits(g, "Guru Meditation Error.", 130, 417, 66.5, 80, red);
    digits(g, "Error:8100 05  Task:07006392", 20, 262, 112.5, 122, red);
    digits(g, "Error:3.14159  Task:X000F", 318, 534, 112.5, 122, red);
}
void helm_level(VectorGraphic& g, double h) {   // vertical bar: white edge, brighter towards the tip
    Pen p{g.shapes};
    const double e = h > 4 ? .9 : 0;
    if (e > 0) p.box(0, 0, 8, h, {255, 255, 255});
    p.gradient(e, e, 8 - e, h - e, true, {92, 245, 92}, {20, 110, 20});
}
void navigation_console(VectorGraphic& g) {
    Pen p{g.shapes};
    p.box({22, 18, 394, 459, {14, 14, 14, 14}}, kBlack);
    p.box({490, 35.5, 596, 445, {10, 10, 10, 10}}, kBlack);
    Desk d{g, {}};
    d.box(30.4, 55.4, 355.6, 346.6, {9, 9, 0, 0}, 2.6, kNavBlue);    // map
    d.box(102.4, 365.4, 284.6, 428.6, 0, 2.6, kCyan);                // selection
    d.box(365.4, 65.4, 383.6, 345.6, {0, 0, 9.1, 9.1}, 2.6, kCyan);  // Warp
    d.box(493.4, 39.4, 592.6, 440.6, 7, 2.6, kCyan);
    d.bar(495, 97.7, 591, 100.3, kCyan);
    d.bar(495, 283.5, 591, 286.1, kCyan);
    d.finish();
    p.box({35.5, 322.6, 119, 341.5}, kNavBlue);                      // label of the control crosses, between them the title
    p.box({267, 322.6, 350.5, 341.5}, kNavBlue);
    g.shapes.push_back({VectorShape::Box, {{369, 69}, {380, 342}, {0, 0}, {5.5, 5.5}, {0, 0}}, 0, {Rgb{75, 190, 240}, Rgb{8, 44, 84}}, {1, 1}, {0, 69}, {0, 342}});
    digits(g, "7", 263, 279, 440.5, 454.5, {16, 121, 239});
    digits(g, "4982", 304, 383.6, 440.5, 454.5, {16, 121, 239});
}
// angled button of navigation: bar with a web that continues below the frame line of the map; stem0 to stem1 = web
void nav_key(VectorGraphic& g, double w, double stem0, double stem1, bool parted, Rgb c) {
    const bool right = stem1 > w - 1;
    face(g, .4, .4, w - .4, 20.6, {2, 2, right ? 0. : 2., right ? 2. : 0.}, c);
    face(g, stem0, 19.6, stem1, parted ? 27.9 : 33.6, {0, 0, parted ? 0 : 2., parted ? 0 : 2.}, c);
    if (parted) face(g, stem0, 35.5, stem1, 51, {0, 0, 2, 2}, c);
}
bool helm_nav_part(VectorGraphic& g, const std::string& n, int w, int h, double phase, Touch t) {
    Pen p{g.shapes};
    const auto key = [&](double x0, double y0, double x1, double y1, double r, Rgb off, Rgb on) { face(g, x0, y0, x1, y1, {r, r, r, r}, touched(off, on, t)); };
    if (n == "weapons.gfx") helm_console(g);
    else if (n == "guru.flc") guru(g, phase);
    else if (n == "nav.gfx") navigation_console(g);
    else if (n == "wborder.gfx" || n == "acquire.flc" || n == "locked.flc") sight(g, n, phase);
    else if (n == "wbuttons.gfx#key") { key(-2, .5, w - 3, h - .5, 2, kKeyBlue, kRowLit); g.bleed = 3; }   // centred below the control cross (x = 303.5)
    else if (n == "wbuttons.gfx#row1") key(4.8, .8, w - .2, h - .8, 1.4, kRowBlue, kRowLit);   // sub targets: the right column ends flush with the frame, distance 5
    else if (n == "wbuttons.gfx#row2") key(.8, .8, 119.8, h - .8, 1.4, kRowBlue, kRowLit);
    else if (n == "wbuttons.gfx#tractor") key(.5, .5, w - .5, h - .5, 5, kKeyBlue, kRowLit);
    else if (n == "wbuttons.gfx#phaser") key(.5, .5, w - .5, h - .5, h / 2. - .5, {115, 0, 0}, {255, 0, 0});
    // lamps: equal distances in the field (4.1 points)
    else if (n == "wbuttons.gfx#red") { key(0, .7, 49, 16.7, 1.6, {115, 0, 0}, {255, 0, 0}); g.bleed = 2; }
    else if (n == "wbuttons.gfx#yellow") { key(0, .8, 49, 16.8, 1.6, {150, 130, 0}, {255, 235, 0}); g.bleed = 2; }
    else if (n == "wbuttons.gfx#green") { key(0, 1.8, 49, 17.8, 1.6, {0, 100, 0}, {0, 230, 0}); g.bleed = 2; }
    else if (n == "wbuttons.gfx@level") helm_level(g, h);
    else if (n == "wbuttons.gfx#knob") {
        const Rgb c = touched({40, 215, 40}, {150, 255, 150}, t);
        for (const int s : {-1, 1}) {   // two brackets around the bar
            const auto x = [&](double d) { return float(7 + s * d); };
            p.fill({{x(1.6), .4f}, {x(6.8), .4f}, {x(6.8), 8.6f}, {x(1.6), 8.6f}, {x(1.6), 6.8f}, {x(5), 6.8f}, {x(5), 2.2f}, {x(1.6), 2.2f}}, c);
        }
    }
    else if (n == "navb.gfx#execute") nav_key(g, w, 78, w - .4, true, touched(kNavBlue, {60, 165, 235}, t));
    else if (n == "navb.gfx#course") nav_key(g, w, .4, 27, true, touched(kNavBlue, {60, 165, 235}, t));
    else if (n == "navb.gfx@warp") nav_key(g, w, 43, w - .4, false, kNavBlue);
    else if (n == "navslide.gfx@max") {
        p.fill({{12, 0}, {23, 0}, {17.5f, 9.5f}}, {255, 0, 0});
        p.box(12, 11, 23, 13.8, {255, 0, 0});
    } else if (n == "navslide.gfx#set") {
        const Rgb c = touched({0, 215, 0}, {120, 255, 120}, t);
        p.box(12, 6.1, 23, 8.9, c);
        p.fill({{0, 0}, {7.9f, 7.5f}, {0, 15}}, c);
        p.fill({{35, 0}, {27.1f, 7.5f}, {35, 15}}, c);
    } else return false;
    return true;
}
bool desk_part(VectorGraphic& g, const std::string& n, int w, int h, uint32_t ms, double phase, Touch t) {
    Pen p{g.shapes};
    if (n == "science.gfx") science_console(g);
    else if (n == "library.gfx") library_console(g);
    else if (n == "libanim1.flc") library_field(g, ms);
    else if (n == "libbtns.gfx#back") wide_button(g, w, h, 47, 18.6, 42.4, "science", .137, t);
    else if (n == "commbtns.gfx#up" || n == "commbtns.gfx#down") scroll_arrow(p, 0, 0, n.back() == 'p', touched(kFrame, {130, 175, 255}, t));
    else if (n == "commbtns.gfx#thumb") face(g, .3, .3, 8.7, 8.7, {1, 1, 1, 1}, touched(kFrame, {130, 175, 255}, t));
    else if (n == "commstat.gfx") communications_console(g);
    else if (n == "commstat.flc") signal_display(g, phase);
    else if (n == "mainbtns.gfx#up") p.fill({{7, 3}, {12, 14}, {2, 14}}, touched(kMenuBlue, kMenuLit, t));
    else if (n == "mainbtns.gfx#down") p.fill({{2, 3}, {12, 3}, {7, 14}}, touched(kMenuBlue, kMenuLit, t));
    else if (n == "mainbtns.gfx#thumb") face(g, 1, 0, w - 1, h, {}, touched(kMenuIdle, kMenuLit, t));
    else if (n.starts_with("slider#")) return slider_part(g, n, w, t);
    else if (n == "hailbtn.gfx#hail") face(g, .2, .6, 109, 26.8, {1.6, 1.6, 1.6, 1.6}, touched(kRowBlue, kRowLit, t));
    else if (n.starts_with("guide.gfx#")) pad_key(g, n.back() - '0', w, h, t);
    else if (n == "scibtns.gfx#row") face(g, .8, .8, w - .8, h - .8, {1.4, 1.4, 1.4, 1.4}, touched(kRowBlue, kRowLit, t));
    else if (n == "scibtns.gfx#wide") face(g, .9, .9, 117.1, h - .9, {2.2, 2.2, 2.2, 2.2}, touched(kKeyGreen, kKeyLit, t));
    else if (n == "scibtns.gfx#half") face(g, .9, .9, 58.1, h - .9, {2.2, 2.2, 2.2, 2.2}, touched(kKeyGreen, kKeyLit, t));
    else if (n == "scibtns.gfx#range") face(g, .6, .4, 55, 14.1, {1.2, 1.2, 1.2, 1.2}, touched(kKeyGreen, kKeyLit, t));
    else if (n == "scibtns.gfx#archive") wide_button(g, w, h, 28, .6, 20.4, "book", .21, t);
    else return helm_nav_part(g, n, w, h, phase, t) || science_lamps(g, n, phase);
    return true;
}
// buttons and small films of the menu pages
bool menu_part(VectorGraphic& g, const std::string& n, int w, int h, Rgb color, double phase, Touch t) {
    Pen p{g.shapes};
    if (n == "round#key") face(g, 0, 0, w, h, {2, 2, 2, 2}, touched({24, 132, 24}, {41, 197, 41}, t));
    else if (n == "round@off") face(g, 0, 0, w, h, {2, 2, 2, 2}, color);
    else if (n == "optselct.gfx") {   // selection of the key page
        p.box({0, 0, 240, 11, {2, 2, 2, 2}, 1}, {255, 0, 0});
        p.box(0, 1, 2.2, 10, {255, 0, 0});
        p.fill({{4, 1.7f}, {8.6f, 5.5f}, {4, 9.3f}}, {255, 0, 0});
        p.box(9.6, .5, 11.8, 10.5, {255, 0, 0});
    }
    else if (n == "mainnern.flc") star_grid(p, phase * 30);
    else if (n == "mainsqrs.flc") data_squares(p, phase * 60);
    else if (n == "mainopti.flc") { p.box(0, 0, 150, 65, kMenuGround); const double f = phase * 30; record_lamp(p, 0, 0, (f >= 9 && f < 15) || (f >= 21 && f < 27)); }
    else if (n == "opt_sndw.flc") sound_rings(p, phase * 56);
    else if (n == "opt_wave.flc") sound_wave(p, phase);
    else if (n == "opt_inpt.flc") input_grid(p, phase * 30);
    else if (n == "opt_blnk.flc") input_lamps(p, phase * 40);
    else return false;
    return true;
}
// alert display of engineering (eng_red/eng_yel.flc, grna001.gfx, 62 × 49): shield in the upper part of the box
VectorGraphic framed_alert(Level level, uint32_t ms) {
    // upper part of the box: inside 572.1 to 627.9 × 223 to 265.9. Undistorted (drawing 1064 × 824), 3 points distance top and bottom, centred
    const double k = 36.9 / 824, w = 1076 * k, h = 844 * k;
    const auto dx = float(31 - w / 2), dy = float(24.45 - h / 2);
    VectorGraphic in = alert_panel(level, w, h, ms), g;
    for (VectorShape& s : in.shapes) {
        const size_t n = s.kind == VectorShape::Ring ? 1 : s.points.size();   // ring: only the centre is a position
        for (size_t i = 0; i < n; ++i) { s.points[i][0] += dx; s.points[i][1] += dy; }
        for (auto* q : {&s.from, &s.to}) { (*q)[0] += dx; (*q)[1] += dy; }
        g.shapes.push_back(std::move(s));
    }
    for (VectorText& t : in.texts) { t.x += dx; t.base += dy; g.texts.push_back(std::move(t)); }
    return g;
}

// films, buttons and pictures with symbols or the Federation logo; false: unknown
bool symbol_graphic(VectorGraphic& g, const std::string& n, int w, int h, Rgb color, double phase, Touch t) {
    Pen p{g.shapes};
    const auto icon = [&](const char* name, double x, double y, double scale, double depth = 14) { g.symbols.push_back(spin(symbol(name, x, y, scale, kIcon), phase, depth)); };
    if (n == "sciicon1.flc" || n == "sciicon2.flc") icon("science", 11.5, 11, .094);
    else if (n == "ea_icon.flc") icon("engineering", 20, 13, .105);
    else if (n == "dc_icon.flc") icon("services", 20.5, 13.4, .115);
    else if (n == "comicon1.flc" || n == "comicon2.flc") icon("communications_wave", 14.5, 13.8, .121, 9);
    else if (n == "helmicon.flc") { p.box(0, 0, w, h, {0, 0, 0}); icon("weapons", 13.5, 13, .108); }
    else if (n == "libicon1.flc" || n == "libicon2.flc") icon("book", 9.6, 11, .185, 6);
    else if (n == "nav_icon.flc") {
        constexpr std::array<std::array<float, 2>, 16> stars{{{5, 6}, {13, 38}, {21, 11}, {27, 43}, {33, 4}, {41, 40}, {52, 8}, {56, 42}, {61, 33}, {66, 5}, {70, 38}, {76, 12}, {80, 29}, {83, 43}, {9, 24}, {47, 45}}};
        for (const auto& q : stars) p.ring(q[0], q[1], .55, .55, 0, 0, {90, 90, 90});
        icon("planet", 43.5, 20.5, .4, 4);
    }
    else if (n == "linel001.flc" || n == "liner001.flc" || n == "glinl001.flc" || n == "glinr001.flc") running_light(g, n[0] == 'g', n.find("r001") != n.npos, phase);
    else if (menu_frames(g, n, w, h, color)) return true;
    else if (n == "mainicon.flc") turning_emblems(g, false, phase);
    else if (n == "biglogo.flc") turning_emblems(g, true, phase);
    else if (n == "logo.flc") federation_seal(g, 75.5, 50.6, .261, phase, false);
    else if (n == "liblogo.gfx" || n == "scilogo.gfx" || n == "commlogo.gfx") {
        p.box(0, 0, w, h, {0, 0, 0});
        if (n[0] == 'l') federation_seal(g, 115, 86.5, .345, 0, true);
        else if (n[0] == 's') federation_seal(g, 108, 68.5, .272, 0, true);
        else federation_seal(g, 73.7, 67, .272, 0, true);
    }
    else if (n.ends_with(".gfx@viewer")) {   // main viewer with an emblem: its inner area anew, the frame stays the picture
        const std::string power = n.substr(0, n.find('.'));
        p.box(180, 129, 460, 329, power == "gorn" ? Rgb{7, 7, 7} : Rgb{0, 0, 0});
        if (power == "fed") federation_seal(g, 320, 218, .44, 0, true);
        else return foreign_emblem(g, power, power == "romulan" ? 320.5 : 320, power == "gorn" ? 230 : 229, .25);
    }
    else if (n == "liblogok.gfx" || n == "liblogor.gfx" || n == "liblogog.gfx") {
        p.box(0, 0, w, h, {0, 0, 0});
        if (n[7] == 'k') foreign_emblem(g, "klingon", 115, 90, .205);
        else if (n[7] == 'r') foreign_emblem(g, "romulan", 114, 92, .1935);
        else foreign_emblem(g, "gorn", 115, 89, .224);
    }
    else if (n == "logo.gfx@screen" || n == "logo.gfx@screen#en" || n == "logo2.gfx@screen") loading_screen(g, n == "logo2.gfx@screen", n == "logo.gfx@screen#en", color.r / 255.0);
    else if (n == "ea_up.gfx") round_button(g, "engineering", w, h, h * .497, .19 * w / 53, t);
    else if (n == "damctrlu.gfx") round_button(g, "services", w, h, h * .507, .168 * w / 52, t);
    else if (n == "stdpwrup.gfx" || n == "empowrup.gfx") power_button(g, n == "empowrup.gfx", t);
    else if (n == "tranupea.gfx") transporter_button(g, t.press > .5, t);
    else return false;
    return true;
}

// mouse pointer of the stations: uniformly in the frame of the department signs, centre of the symbol on the hotspot
struct PointerSymbol { const char* pointer; const char* symbol; double scale; };
constexpr PointerSymbol kPointers[] = {
    {"sci", "science", 1}, {"eng", "engineering", 1}, {"comm", "communications_wave", 1}, {"helm", "weapons", 1}, {"elevatr", "turbolift", .62}, {"library", "book", 1.75},
    {"nav", "planet", 1.22}, {"chase", "constitution", 1.3}, {"fullscrn", "viewer", .92}, {"fulscrn", "viewer", .92}, {"caplog", "log", .96}};
constexpr double kBadge = 44.0 / 407;   // frame height 44 original points: the symbol in it is as large as the pointer of the game
constexpr double kEmblem = .0865, kTipX = 5.9, kTipY = -153.2;   // drawing measure of the game pointer, tip of the sign
}

std::optional<double> pointer_roll(const std::string& name, int frame) {
    if (name == "cross" || std::any_of(std::begin(kPointers), std::end(kPointers), [&](const PointerSymbol& q) { return name == q.pointer; })) return {};
    return name == "star1l" ? -90 : name == "star1r" ? 90 : name == "star1d" ? 180 : name == "default" ? -15.0 * frame : 0;
}

std::optional<double> PointerTurn::update(std::optional<double> target, uint32_t ms) {
    constexpr double kTime = 50;   // ms: a quarter turn takes about 0.2 s
    const double dt = ms - last_;
    last_ = ms;
    if (!target || !at_) return at_ = target;
    const double rest = std::remainder(*target - *at_, 360.0) * std::exp(-dt / kTime);
    return at_ = std::fabs(rest) < .5 ? *target : *target - rest;
}

VectorGraphic pointer_graphic(const std::string& name, int frame, std::optional<double> turned) {
    VectorGraphic g;
    if (name == "cross") { g.symbols.push_back(symbol("cross", 0, 0, 1, {255, 255, 255})); return g; }
    for (const PointerSymbol& q : kPointers)
        if (name == q.pointer) {
            const double y = name == "caplog" ? 24 : 0;   // log: the area is the upper picture edge, the hotspot lies at the top edge as in the original
            const auto put = [&](const char* part, double scale) {   // centre of the outline onto the hotspot: origin and box centre do not coincide
                const std::array<float, 4> b = symbol_outline(part).box;
                g.symbols.push_back(symbol(part, -(b[0] + b[2]) / 2 * scale, y - (b[1] + b[3]) / 2 * scale, scale, kPointer));
            };
            put("badge_plate", kBadge);
            g.symbols.back().color = {};
            put("badge_line", kBadge);
            put(q.symbol, kBadge * q.scale);
            return g;
        }
    // sign of Starfleet: 24 positions anticlockwise (default.mdf) or a fixed one; the tip is the hotspot
    const double roll = turned ? *turned : pointer_roll(name, frame).value_or(0);
    const double k = kEmblem, c = std::cos(roll * kPi / 180), s = std::sin(roll * kPi / 180);
    const double x = -(kTipX * c - kTipY * s) * k, y = -(kTipX * s + kTipY * c) * k;
    VectorSymbol ground = symbol("pointer_plate", x, y, k, {});
    ground.roll = roll;
    g.symbols.push_back(std::move(ground));
    VectorSymbol e = symbol("pointer", x, y, k, {222, 160, 33});
    e.color = {Rgb{240, 176, 44}, Rgb{226, 160, 32}, Rgb{168, 112, 20}};   // brighter at the top left as the template
    e.roll = roll;
    e.from = {float(-110 * c - 110 * s), float(110 * s - 110 * c)};
    e.to = {-e.from[0], -e.from[1]};
    g.symbols.push_back(std::move(e));
    return g;
}

bool menu_screen(const std::string& image) { return image == "mainicon.flc" || image == "logo.gfx@screen" || image == "logo2.gfx@screen"; }   // the sign of the title bar is on all menu pages
bool ui_palette(const std::string& image) { return console_backlight(image) > 0; }

float console_backlight(const std::string& image) { return image == "engalloc.gfx" || image == "engdamag.gfx" ? 1.f : image == "science.gfx" ? 2.f : image == "library.gfx" ? 3.f : image == "commstat.gfx" ? 4.f : image == "weapons.gfx" ? 6.f : image == "nav.gfx" ? 7.f : menu_screen(image) ? 5.f : 0.f; }   // engineering: two pages of the same console

std::string button_name(const std::string& image, bool& on) {
    if (image.find('#') != std::string::npos) {   // cell of a button sheet: sheet.gfx#cell, switched on with + at the end
        on = image.back() == '+';
        return on ? image.substr(0, image.size() - 1) : image;
    }
    struct Pair { const char *off, *on; };
    constexpr Pair kPairs[] = {{"buttons.gfx", "buttons.gfx@on"}, {"ea_up.gfx", "ea_dn.gfx"}, {"damctrlu.gfx", "damctrld.gfx"}, {"stdpwrup.gfx", "stdpwrdn.gfx"}, {"empowrup.gfx", "empowrdn.gfx"},
                               {"tranupea.gfx", "trandnea.gfx"}, {"dclockup.gfx", "dclockdn.gfx"}, {"dcalrtup.gfx", "dcalrtdn.gfx"}, {"grna_off.gfx", "grna_on.gfx"},
                               {"yloa_off.gfx", "yloa_on.gfx"}, {"reda_off.gfx", "reda_on.gfx"}, {"chiq.gfx", ""}, {"dcchick.gfx", ""}};
    for (const Pair& p : kPairs) {
        on = image == p.on;
        if (on || image == p.off) return p.off;
    }
    on = false;
    return {};
}

// target marking. Selection: four bevelled corners (like the bracket of the weapon display), stroke width equal at every distance; if the target is out of
// view they become a triangle at the edge of the free field between the displays and point to the target. They stay on, also with a lock.
// lock: phasers light blue outside, photons orange inside, only while the weapon has locked; the closer the target, the larger and stronger.
VectorGraphic target_marker(const engine::TextRun::Target& t, int w, int h) {
    constexpr Rgb kSelect{231, 209, 130}, kPhaser{137, 229, 255};   // ui23: amber like the labels of the weapons, pale like the phaser bars
    using P = std::array<double, 2>;
    VectorGraphic g;
    Pen p{g.shapes};
    const auto smooth = [](double x) { x = std::clamp(x, 0.0, 1.0); return x * x * (3 - 2 * x); };
    const auto lerp = [](double a, double b, double s) { return a + (b - a) * s; };
    const bool hud = h > 400;
    const double free[4] = {hud ? 206. : 12., hud ? 24. : 12., w - (hud ? 134. : 12.), hud ? 412. : h - 12.};
    const double screen[4] = {12, 12, w - 12., h - 12.};
    // frame: square around the target, not beyond the picture edge, but at least 14 points around the centre
    const double extent = std::max({13.0, t.box[2] - t.x, t.x - t.box[0], t.box[3] - t.y, t.y - t.box[1]}), half = extent * 1.15 + 16;
    const double come = smooth(double(t.picked) / t.kFrame), grow = 1.5 - .5 * come;
    double box[4];
    for (size_t i = 0; i < 4; ++i) {
        const double mid = i % 2 ? t.y : t.x, side = i < 2 ? -1 : 1;
        const double limit = side * std::max(side * screen[i], side * mid + 14), edge = mid + side * half;
        box[i] = mid + (side * std::min(side * edge, side * limit) - mid) * grow;
    }
    const auto [x0, y0, x1, y1] = box;
    const double arm = std::clamp(.2 * half, 6.0, 13.0), cut = arm * .45;
    std::array<std::array<P, 4>, 4> corner;   // clockwise from the top left: end, bevelled corner, end
    for (size_t j = 0; j < 4; ++j) {
        const double cx = j == 0 || j == 3 ? x0 : x1, cy = j < 2 ? y0 : y1, ix = cx == x0 ? 1 : -1, iy = cy == y0 ? 1 : -1;
        const P up[2] = {{cx, cy + iy * arm}, {cx, cy + iy * cut}}, along[2] = {{cx + ix * cut, cy}, {cx + ix * arm, cy}};
        if (j % 2 == 0) corner[j] = {up[0], up[1], along[0], along[1]};
        else corner[j] = {along[1], along[0], up[1], up[0]};
    }
    const double away = smooth(t.away), seen = come;   // the corners stay for as long as the target is selected, also while a weapon has locked
    if (away > 0) {
        const double dx = std::cos(t.bearing), dy = std::sin(t.bearing), mx = w / 2.0, my = h / 2.0;
        const double reach = std::min(std::abs(dx) > 1e-6 ? ((dx > 0 ? free[2] : free[0]) - mx) / dx : 1e9, std::abs(dy) > 1e-6 ? ((dy > 0 ? free[3] : free[1]) - my) / dy : 1e9);
        const P tip{mx + dx * reach, my + dy * reach}, base{tip[0] - 13 * dx, tip[1] - 13 * dy}, right{base[0] - 8 * dy, base[1] + 8 * dx}, left{base[0] + 8 * dy, base[1] - 8 * dx};
        const std::array<P, 4> to{tip, right, base, left};
        const auto turn = size_t((std::lround((t.bearing * 180 / kPi - 225) / 90) % 4 + 4) % 4);   // the corner pointing to the target becomes the tip
        for (size_t j = 0; j < 4; ++j) {
            const P &at = to[j], &before = to[(j + 3) % 4], &after = to[(j + 1) % 4];
            const std::array<P, 4> goal{P{(at[0] + before[0]) / 2, (at[1] + before[1]) / 2}, at, at, P{(at[0] + after[0]) / 2, (at[1] + after[1]) / 2}};
            for (size_t i = 0; i < 4; ++i) for (size_t k = 0; k < 2; ++k) { double& c = corner[(turn + j) % 4][i][k]; c = lerp(c, goal[i][k], away); }
        }
    }
    if (seen > 0) for (const auto& [wide, alpha] : {std::pair{4., .1}, {1.5, .9}}) {
        for (const auto& l : corner) {
            std::vector<std::array<float, 2>> pts;
            for (const P& q : l) if (pts.empty() || std::hypot(q[0] - pts.back()[0], q[1] - pts.back()[1]) > .05) pts.push_back({float(q[0]), float(q[1])});
            p.stroke(pts, wide, kSelect, alpha * seen);
        }
    }
    // locked and no ring in the picture (any more): on the middle of each side of the frame a point for the phasers, from there a stroke outwards for
    // the photons
    const double rings = std::max(smooth(t.phaser) * smooth(t.phaser_ring), smooth(t.photon) * smooth(t.photon_ring));
    const double calm = seen * (1 - rings) * (1 - away), phaser = calm * smooth(t.phaser), photon = calm * smooth(t.photon), mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
    if (phaser > 0 || photon > 0)
        for (const auto& [at, out] : {std::pair<P, P>{{mx, y0}, {0, -1}}, {{x1, my}, {1, 0}}, {{mx, y1}, {0, 1}}, {{x0, my}, {-1, 0}}}) {
            for (const auto& [wide, alpha] : {std::pair{4., .1}, {1.5, .9}}) {   // the point is as long as the stroke is wide and becomes its beginning
                const double r = wide / 2;
                p.box(at[0] - r, at[1] - r, at[0] + r, at[1] + r, kSelect, alpha * phaser * (1 - photon));
                p.stroke({{float(at[0] - out[0] * .75), float(at[1] - out[1] * .75)}, {float(at[0] + out[0] * arm), float(at[1] + out[1] * arm)}}, wide, kSelect, alpha * photon);
            }
        }
    // lock as on the target screen of the Reliant (Star Trek II): the phaser ring comes in at 2.5 times the size with half a turn; the photon ring
    // separates from it and screws in the opposite direction into the small, dense ring on the target. After that both stand still and fade, so that
    // the view of the target is free; on losing the target it runs backwards
    const double aim = smooth(t.aim), x = t.x + t.aim_at[0] * aim, y = t.y + t.aim_at[1] * aim, size = lerp(std::min((extent + 9) * .88, 90.0), 17, aim);
    const double w1 = std::clamp(size * .026, .5, 2.2);   // stroke width in proportion to the size
    const auto ring = [&](double lock, double from, double to, double from_turn, const std::array<double, 3>& len, Rgb c0, double level) {   // stroke lengths: cross, diagonals, others
        if (lock <= 0 || level <= 0) return;
        const double in = smooth(lock), r = lerp(from, to, in);
        for (const auto& [wide, alpha] : {std::pair{3.2 * w1, .13}, {w1, 1.}})
            for (int i = 0; i < 24; ++i) {
                const double a = (from_turn * (1 - in) + 15. * i) * kPi / 180, c = std::cos(a), s = std::sin(a), inner = r * (1 - len[i % 6 == 0 ? 0 : i % 3 == 0 ? 1 : 2]);
                p.stroke({{float(x + c * inner), float(y + s * inner)}, {float(x + c * r), float(y + s * r)}}, wide, c0, alpha * level * std::min(1.0, lock * 3));
            }
    };
    ring(t.phaser, size * 2.5, size, -180, {.3, .2, .1}, kPhaser, smooth(t.phaser_ring));
    ring(t.photon, size, std::max(size * .42, 9.0), 180, {.42, .2, .2}, kAim, smooth(t.photon_ring));
    return g;
}

VectorGraphic bank_display(const engine::TextRun::Weapons& weapons, int w, int h) {
    constexpr Rgb kStun{48, 123, 251};
    VectorGraphic g;
    Pen p{g.shapes};
    const double split = 7.5, n = double(weapons.primary.size()), pitch = (w - 2) / n, wide = std::min(4.5, pitch * .4);
    p.box({0, 0, double(w), double(h), {1.5, 1.5, 1.5, 1.5}, 1}, kGreen);
    p.box(1, split - .5, w - 1, split + .5, kGreen);
    for (int y = 14; y < h - 1; y += 7) {   // stroke marks as hud.cpp (distance = height of the line)
        p.box(1.5, y, 3, y + 1, {123, 123, 0}); p.box(w - 3, y, w - 1.5, y + 1, {123, 123, 0});
    }
    for (size_t i = 0; i < weapons.primary.size(); ++i) {   // at the top the lamp of the loaded bank, below it its bar
        const auto& b = weapons.primary[i];
        if (!b.on) continue;
        const double x0 = 1 + pitch * (double(i) + .5) - wide / 2, x1 = x0 + wide, bottom = h - 2.5, top = split + 2, charge = std::clamp(double(b.charge), 0.0, 1.0);
        const Rgb c = weapons.disable ? kStun : Rgb{0, 255, 0};
        p.box({x0, 2.5, x1, split - 2, {.8, .8, .8, .8}}, c, charge >= 1 ? 1 : .15);
        p.box(x0, top, x1, bottom, c, .12);
        if (charge > 0) p.gradient(x0, bottom - (bottom - top) * charge, x1, bottom, true, scaled(c, charge >= 1 ? .85 : .65), scaled(c, .3));
    }
    return g;
}

VectorGraphic radar_zone(const engine::TextRun::Zone& z, int w, int h, uint32_t ms) {
    constexpr Rgb gold{231, 178, 40};
    constexpr int kDashes = 20, kSteps = 6;
    VectorGraphic g;
    Pen p{g.shapes};
    const double pulse = z.inside ? .8 + .2 * std::sin(ms * 2 * kPi / 1600) : .6;
    const auto on_disc = [&](const Point& q) { return std::hypot(2 * double(q[0]) / w - 1, 2 * double(q[1]) / h - 1) < .97; };
    const auto at = [&](double turn, double k) { return Point{float(z.x + k * z.rx * std::cos(turn * 2 * kPi)), float(z.y + k * z.ry * std::sin(turn * 2 * kPi))}; };
    if (std::abs(z.y - z.foot) > .5 && on_disc({z.x, z.y}) && on_disc({z.x, z.foot})) {
        p.stroke({{z.x, z.foot}, {z.x, z.y}}, .6, gold, .5);
        p.stroke({{z.x - 1.2f, z.foot}, {z.x + 1.2f, z.foot}}, .6, gold, .5);
    }
    for (int i = 0; i < kDashes; ++i) {
        std::vector<Point> dash;
        for (int k = 0; k <= kSteps; ++k)
            if (const Point q = at((i + .62 * k / kSteps) / kDashes, 1); on_disc(q)) dash.push_back(q);
        if (dash.size() > 1) p.stroke(std::move(dash), z.inside ? 1.1 : .8, gold, pulse);
    }
    if (on_disc({z.x, z.y})) p.ring(z.x, z.y, 1, 1, 0, 0, gold, pulse);
    if (z.inside) p.ring(w / 2.0, h / 2.0, w * .465, h * .465, w * .465 - 1, h * .465 - 1, gold, pulse);   // the circle itself may be larger than the radar
    return g;
}

VectorGraphic radar_blips(const std::vector<engine::TextRun::Blip>& blips) {
    VectorGraphic g;
    Pen p{g.shapes};
    for (const bool above : {false, true})   // ships above the plane lie on top
        for (const auto& b : blips) {
            if (b.above != above) continue;
            if (std::abs(b.tip - b.base) > .5) {
                p.stroke({{b.x, b.base}, {b.x, b.tip}}, .8, b.color, .75);
                p.stroke({{b.x - 1.2f, b.base}, {b.x + 1.2f, b.base}}, .7, b.color, .75);   // foot point
            }
            p.ring(b.x, b.tip, 1.35, 1.35, 0, 0, b.color);
        }
    return g;
}

VectorGraphic weapon_display(const engine::TextRun::Weapons& weapons, int w, int h) {
    constexpr Rgb scale{0, 215, 54}, phaser{137, 229, 255}, photon{224, 248, 254}, stun{48, 123, 251}, label{231, 209, 130};   // signal, pale, frost, blue, amber
    constexpr double kHeight = 66.7, kLine = .7, kWidest = 24, kDense = 17.8, kBar = 2.7, kCap = 4.4;   // scale height, stroke, widest column, below that without the finest strokes, bar, cap height
    VectorGraphic g;
    g.bleed = 2;
    Pen p{g.shapes};
    const double mid = w / 2.0;
    double y = 1;
    // bar in the bay: loaded bright with glow, otherwise dimmed from below
    const auto bar = [&](double x, double width, double charge, Rgb c) {
        const double top = y + .9, bottom = y + kHeight - .9, r = width / 2;
        p.box(Box{x - r, top, x + r, bottom, {r, r, r, r}}, c, .1);
        if (charge <= 0) return;
        const bool ready = charge >= 1;
        const double from = std::min(bottom - (bottom - top) * std::min(1.0, charge), bottom - width);
        if (ready) for (const auto& [more, alpha] : {std::pair{2.2, .05}, {1.4, .08}, {.7, .14}}) p.box(Box{x - r - more, from - more, x + r + more, bottom + more, {r + more, r + more, r + more, r + more}}, c, alpha);
        p.box(Box{x - r, from, x + r, bottom, {r, r, r, r}}, c, ready ? 1 : .6);
    };
    const auto ticks = [&](double x, double inner, int n, int sides, int medium, int major, double s, double m, double l, double alpha) {
        g.shapes.push_back({VectorShape::Scale, {{float(x), float(y)}, {float(inner), float(y + kHeight)}, {float(n), float(sides)}, {float(medium), float(major)}, {float(s), float(m)}, {float(l), 0}},
                            float(kLine), {scale, scale}, {float(alpha), float(alpha)}, {0, 0}, {1, 0}});
    };
    const auto text = [&](const std::string& s, double base) { g.texts.push_back({kCap, 0, mid, base, s, label}); };
    if (const size_t n = weapons.primary.size()) {
        const double pitch = std::min(double(w - 2) / double(n), kWidest);
        const bool dense = pitch < kDense;
        for (size_t i = 0; i < n; ++i) {
            const auto& b = weapons.primary[i];
            const double x = mid + pitch * (double(i) + .5 - double(n) / 2) + pitch * .1, alpha = b.on ? 1 : .35;
            ticks(x, 0, dense ? 16 : 32, 1, dense ? 1 : 2, dense ? 4 : 8, pitch * .13, pitch * .21, pitch * .42, alpha);
            p.box(x - kLine / 2, y - kLine / 2, x + kLine / 2, y + kHeight + kLine / 2, scale, alpha);
            if (b.on) bar(x + pitch * .22, std::min(kBar, pitch * .16), double(b.charge), weapons.disable ? stun : phaser);
        }
        text(weapons.primary_name, y + kHeight + 9.8);
    }
    y = h - kHeight - 19;   // torpedoes at the lower edge
    if (const size_t n = weapons.secondary.size()) {
        const double pitch = std::min(double(w - 2) / double(n), kWidest);
        const bool dense = pitch < kDense;
        for (size_t i = 0; i < n; ++i) {
            const auto& b = weapons.secondary[i];
            const double x = mid + pitch * (double(i) + .5 - double(n) / 2);
            ticks(x, pitch * .085, dense ? 10 : 30, 2, dense ? 1 : 3, dense ? 2 : 6, pitch * .085, pitch * .185, pitch * .295, b.on ? 1 : .35);
            if (b.on) bar(x, std::min(kBar, pitch * .13), std::floor(double(b.charge) * 10) / 10, photon);   // ten steps like the lines of the original (0x200)
        }
        // bracket with the stock
        const double top = y + kHeight + 4, line = top + 3.1, half = mid - 5;
        for (const int s : {-1, 1}) p.stroke({{float(mid + s * half), float(top)}, {float(mid + s * (half - 3.1)), float(line)}, {float(mid + s * 10.5), float(line)}}, kLine, label);
        text(std::to_string(weapons.stock), line + kCap / 2);
        text(weapons.secondary_name, y + kHeight + 18.7);
    }
    return g;
}

VectorGraphic impulse_display(const engine::TextRun::Impulse& impulse, const std::string& name, int w) {
    constexpr Rgb white{248, 248, 248}, label{231, 209, 130}, track{137, 229, 255};   // white, amber, pale
    constexpr double kZero = 12.5 / 57;                  // zero stroke of the template: column 12 of 57
    const bool plain = name.empty();                       // on the console of the bridge: field 93 × 23 without scale and name
    const double kBar = plain ? 12.5 : 9.8, kLine = .67, kMid = plain ? 11.5 : 8.2;   // bar height, stroke, centre of the bar
    VectorGraphic g;
    g.bleed = 2;
    Pen p{g.shapes};
    const double left = plain ? 7 : 5, width = w - 2 * left, zero = left + width * kZero, ahead = width * (1 - kZero), astern = width * kZero;
    // the template shows backwards at the scale of forwards and ends at 30 %; here the full speed backwards lies at the left
    const auto at = [&](double v) { return zero + v * (v > 0 ? ahead : astern); };
    const double top = kMid - kBar / 2, bottom = kMid + kBar / 2;
    if (plain) p.box(-1.5, -.3, 12, 23.4, Rgb{0, 0, 0});   // over the green block that the picture of the console carries here
    p.box(Box{left - 1, top, left + width + 1, bottom, {1.8, 1.8, 1.8, 1.8}}, track, .13);
    // actual speed with the gradients of sspeedf/sspeedrf: the gradient hangs at the tip and is cut off towards standstill
    if (const double v = double(impulse.current); std::abs(v) > .004) {
        const double part = std::abs(v);
        const Rgb dark = v > 0 ? Rgb{2, 48, 3} : Rgb{77, 23, 9}, bright = v > 0 ? Rgb{0, 219, 0} : Rgb{219, 0, 0}, foot = mix(bright, dark, part);
        if (v > 0) p.gradient(zero, top, at(v), bottom, false, foot, bright);
        else p.gradient(at(v), top, zero, bottom, false, bright, foot);
    }
    p.box(zero - kLine / 2, top, zero + kLine / 2, bottom, Rgb{0, 0, 0});   // standstill
    // slider: target speed
    const double x = at(double(impulse.set));
    for (const auto& [grow, color] : {std::pair{.5, Rgb{0, 0, 0}}, {0.0, white}}) {
        std::vector<Point> k;
        const double out = 2.8 + grow, in = 1.3 + grow, half = 7.8 + grow;
        // right edge from top to bottom, then mirrored back
        const std::array<Point, 8> edge{{{float(out - .9), float(-half)}, {float(out), float(-half + .9)}, {float(out), float(-half + 2.3)}, {float((out + in) / 2 - .1), float(-half + 3.5)},
                                         {float(in), float(-half + 5)}, {float(in), float(half - 5)}, {float((out + in) / 2 - .1), float(half - 3.5)}, {float(out), float(half - 2.3)}}};
        for (const Point& e : edge) k.push_back({float(x) + e[0], float(kMid) + e[1]});
        k.push_back({float(x + out), float(kMid + half - .9)}); k.push_back({float(x + out - .9), float(kMid + half)});
        for (size_t i = k.size(); i-- > 0;) k.push_back({float(2 * x) - k[i][0], k[i][1]});
        p.fill(std::move(k), color);
    }
    if (plain) return g;
    // scale: forwards strokes every 5 %, backwards every 10 %
    const double base = 22.2;
    const auto tick = [&](double v, double length) { p.box(at(v) - kLine / 2, base - length, at(v) + kLine / 2, base, white); };
    for (int i = 0; i <= 20; ++i) tick(i / 20.0, i % 10 == 0 ? 4.9 : i % 2 == 0 ? 3.5 : 2);
    for (int i = 1; i <= 10; ++i) tick(-i / 10.0, i % 5 == 0 ? 4.9 : 2);
    for (const int v : {-10, -5, 0, 2, 4, 6, 8, 10}) g.texts.push_back({3.1, 0, at(v / 10.0), base + 4.9, std::to_string(std::abs(v)), white});
    // bracket with the name
    const double mid = w / 2.0, y = base + 7.5, line = y + 3.1, half = mid - 3, gap = 5 + double(name.size()) * 2.7;
    for (const int s : {-1, 1}) p.stroke({{float(mid + s * half), float(y)}, {float(mid + s * (half - 3.1)), float(line)}, {float(mid + s * gap), float(line)}}, .7f, label);
    g.texts.push_back({4, 0, mid, line + 2, name, label});
    return g;
}

std::set<std::string> vector_graphic_names() {
    return {engine::TextRun::kRing, engine::TextRun::kZone, engine::TextRun::kWire, engine::TextRun::kTarget, engine::TextRun::kPlan, engine::TextRun::kWeapons, engine::TextRun::kImpulse, engine::TextRun::kInfo, engine::TextRun::kBanks, engine::TextRun::kBlips, engine::TextRun::kShip, engine::TextRun::kGlobe, engine::TextRun::kRock, "guru.flc", "radshort.gfx", "radlong.gfx", "radfore.gfx", "radaft.gfx", "radleft.gfx", "radright.gfx", "frdrbdr.gfx", "flrdrbdr.gfx",
            "sspeed.gfx", "sspeedr.gfx", "scurrent.gfx", "scurrntr.gfx", "photload.gfx", "croshair.gfx", "sralert.flc", "syalert.flc", "sgalert.gfx", "ralert.flc",
            "yalert.flc", "galert.gfx", "eng_red.flc", "eng_yel.flc", "grna001.gfx",
            "sciicon1.flc", "sciicon2.flc", "ea_icon.flc", "dc_icon.flc", "comicon1.flc", "comicon2.flc", "helmicon.flc", "libicon1.flc", "libicon2.flc", "nav_icon.flc",
            "linel001.flc", "liner001.flc", "glinl001.flc", "glinr001.flc", "mainmenu.gfx", "display_page", "items_page", "keys_page", "main@screen", "customiz.gfx", "history.gfx", "helpsrcn.gfx", "loadgame.gfx", "savegame.gfx", "crewmenu.gfx", "opt_vid.gfx", "opt_snd.gfx", "opt_con.gfx",
            "net_sel.gfx", "net_ship.gfx", "net_wait.gfx", "net_team.gfx", "createmi.gfx", "mainbtns.gfx#up", "mainbtns.gfx#up+", "mainbtns.gfx#down", "mainbtns.gfx#down+", "mainbtns.gfx#thumb",
             "slider#track", "slider#left", "slider#left+", "slider#right", "slider#right+", "slider#thumb", "slider#thumb+", "mainicon.flc", "biglogo.flc", "logo.flc", "liblogo.gfx", "liblogok.gfx", "liblogor.gfx", "liblogog.gfx", "fed.gfx@viewer", "klingon.gfx@viewer", "romulan.gfx@viewer", "gorn.gfx@viewer", "scilogo.gfx", "commlogo.gfx", "logo.gfx@screen", "logo2.gfx@screen", "quitmenu.gfx", "net_pro.gfx", "ea_up.gfx", "ea_dn.gfx",
            "damctrlu.gfx", "damctrld.gfx", "stdpwrup.gfx", "stdpwrdn.gfx", "empowrup.gfx", "empowrdn.gfx", "tranupea.gfx", "trandnea.gfx", "libbtns.gfx#back", "library.gfx", "libanim1.flc",
            "commbtns.gfx#up", "commbtns.gfx#up+", "commbtns.gfx#down", "commbtns.gfx#down+", "commbtns.gfx#thumb", "commstat.gfx", "commstat.flc", "hailbtn.gfx#hail", "hailbtn.gfx#hail+",
            "science.gfx", "guide.gfx#0", "guide.gfx#1", "guide.gfx#2", "guide.gfx#3", "guide.gfx#4", "guide.gfx#5", "scibtns.gfx#row", "scibtns.gfx#row+", "scibtns.gfx#wide",
            "scibtns.gfx#half", "scibtns.gfx#range", "scibtns.gfx#range+", "scibtns.gfx#archive", "scianim1.flc", "scianim2.flc", "scianim3.flc",
            "pointers/default", "pointers/startrek", "pointers/star1l", "pointers/star1r", "pointers/star1d", "pointers/sci", "pointers/eng", "pointers/comm", "pointers/helm",
            "pointers/elevatr", "pointers/chase", "pointers/library", "pointers/nav", "pointers/fullscrn", "pointers/fulscrn", "pointers/caplog", "pointers/cross",
            "engalloc.gfx", "engdamag.gfx", "buttons.gfx", "buttons.gfx@on", "grnslide.gfx", "redslide.gfx", "dcslide.gfx", "chiq.gfx", "dcchick.gfx", "dcdmglvl.gfx",
            "dclockup.gfx", "dclockdn.gfx", "dcalrtup.gfx", "dcalrtdn.gfx", "grna_off.gfx", "grna_on.gfx", "yloa_off.gfx", "yloa_on.gfx", "reda_off.gfx", "reda_on.gfx",
            "round#key", "round#key+", "round@off", "optselct.gfx", "mainnern.flc", "mainsqrs.flc", "mainopti.flc", "opt_sndw.flc", "opt_wave.flc", "opt_inpt.flc", "opt_blnk.flc",
            "weapons.gfx", "wborder.gfx", "acquire.flc", "locked.flc", "wbuttons.gfx#row1", "wbuttons.gfx#row1+", "wbuttons.gfx#row2", "wbuttons.gfx#row2+", "wbuttons.gfx#key", "wbuttons.gfx#tractor", "wbuttons.gfx#tractor+", "wbuttons.gfx#phaser", "wbuttons.gfx#phaser+",
            "wbuttons.gfx#red", "wbuttons.gfx#red+", "wbuttons.gfx#yellow", "wbuttons.gfx#yellow+", "wbuttons.gfx#green", "wbuttons.gfx#green+", "wbuttons.gfx@level", "wbuttons.gfx#knob",
            "nav.gfx", "navb.gfx#execute", "navb.gfx#execute+", "navb.gfx#course", "navb.gfx#course+", "navb.gfx@warp", "navslide.gfx@max", "navslide.gfx#set",
            "guide.gfx#0+", "guide.gfx#1+", "guide.gfx#2+", "guide.gfx#3+", "guide.gfx#4+", "guide.gfx#5+", engine::TextRun::kDots,
            "tr_eng01.flc", "tr_eng02.flc", "tr_dam01.flc", "tr_dam02.flc", "bgr.flc"};
}

VectorGraphic vector_graphic(const std::string& n, int w, int h, Rgb color, uint32_t ms, double phase, Touch touch) {
    if (n == "ralert.flc" || n == "sralert.flc") return alert_panel(Level::Red, w, h, ms);
    if (n == "yalert.flc" || n == "syalert.flc") return alert_panel(Level::Yellow, w, h, ms);
    if (n == "galert.gfx" || n == "sgalert.gfx") return alert_panel(Level::Green, w, h, ms);
    if (n == "eng_red.flc") return framed_alert(Level::Red, ms);
    if (n == "eng_yel.flc") return framed_alert(Level::Yellow, ms);
    if (n == "grna001.gfx") return framed_alert(Level::Green, ms);
    VectorGraphic g;
    if (symbol_graphic(g, n, w, h, color, phase, touch) || engineering_part(g, n, w, h, color, ms, phase, touch) || menu_part(g, n, w, h, color, phase, touch) || desk_part(g, n, w, h, ms, phase, touch)) return g;
    Pen p{g.shapes};
    if (n == engine::TextRun::kRing) p.ring(w / 2.0, h / 2.0, w / 2.0, h / 2.0, std::max(0.0, w / 2.0 - 1), std::max(0.0, h / 2.0 - 1), color);
    else if (n == engine::TextRun::kInfo) {   // panel of the info lines: the blue of the original frame [0x253f]
        p.box(Box{0, 0, double(w), double(h), {5, 5, 5, 5}}, Rgb{0, 0, 0}, .7);
        p.box(Box{0, 0, double(w), double(h), {5, 5, 5, 5}, .8}, Rgb{74, 74, 255});
    }
    else if (n == "radshort.gfx" || n == "radlong.gfx") bridge_radar(p, n == "radlong.gfx");
    else if (n == "frdrbdr.gfx" || n == "flrdrbdr.gfx") hud_radar(p, n == "flrdrbdr.gfx");
    else if (n == "radfore.gfx") facing_mark(p, 100, 3, 108, 6);
    else if (n == "radaft.gfx") facing_mark(p, 100, 104, 108, 107);
    else if (n == "radleft.gfx") facing_mark(p, 10, 54, 15, 58);
    else if (n == "radright.gfx") facing_mark(p, 192, 54, 197, 58);
    else if (n == "croshair.gfx") crosshair(p, color);
    else if (n == "photload.gfx") p.fill({{1, 0}, {3, 0}, {4, 1.2f}, {4, 5.8f}, {3, 7}, {1, 7}, {0, 5.8f}, {0, 1.2f}}, {0, 255, 0});
    else if (n == "sspeed.gfx") speed_bar(p, false, false);
    else if (n == "sspeedr.gfx") speed_bar(p, false, true);
    else if (n == "scurrent.gfx") speed_bar(p, true, false);
    else if (n == "scurrntr.gfx") speed_bar(p, true, true);
    return g;
}

} // namespace sfa::remaster
