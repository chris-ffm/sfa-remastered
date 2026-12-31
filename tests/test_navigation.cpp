#include "engine/navigation.hpp"
#include "test.hpp"
#include <algorithm>
#include <bit>

#include <cmath>
#include <filesystem>

#include "data/starsystem.hpp"
#include "formats/image.hpp"

using namespace sfa::engine;

TEST("Navigation: factorial for real warp factors (0x456770)") {
    CHECK(std::fabs(warp_factorial(0) - 1) < 1e-6);
    CHECK(std::fabs(warp_factorial(1) - 1) < 1e-6);
    CHECK(std::fabs(warp_factorial(5) - 120) < 1e-4);
    CHECK(std::fabs(warp_factorial(9) - 362880) < 1);
    CHECK(warp_factorial(4.5) > warp_factorial(4) && warp_factorial(4.5) < warp_factorial(5));
}

TEST("Navigation: time at warp, warp 0 returns -1 (0x456740)") {
    CHECK(nav_time_at_warp(0, 12) == -1.0);
    CHECK(std::fabs(nav_time_at_warp(5, 240) - 2.0) < 1e-3);
}

TEST("Navigation: distance from three planes (0x456810)") {
    NavPos a{0, 0, 0, 0, 0, 0, 0, 0, 0}, b = a;
    CHECK(nav_distance_ly(a, b) == 0);
    b[3] = 1;                                     // one sector in x = 16 cells = 5 parsec
    CHECK(std::fabs(nav_distance_parsec(a, b) - 5.0) < 1e-3);
    CHECK(std::fabs(nav_distance_ly(a, b) - 16 * 0.3125 * 3.26) < 1e-9);
    NavPos c = a; c[6] = 3; c[7] = 4;             // grid cells 3 and 4 → length 5 cells
    CHECK(std::fabs(nav_distance_parsec(a, c) - 5 * 0.3125) < 1e-3);
    NavPos q = a; q[0] = 1; q[3] = 1;             // quadrant 1, sector 1 → (16 + 1) * 16 cells
    CHECK(std::fabs(nav_distance_parsec(a, q) - 17 * 16 * 0.3125) < 1e-2);
}

TEST("navigation: slider → warp factor (0x456540)") {
    CHECK(warp_from_slider(0, 9.9) > 9.8);                        // all the way up: maximum 9.9 (less one row)
    CHECK(warp_from_slider(kSliderH - 1, 9.9) == 0.0);            // all the way down
    CHECK(warp_from_slider(0, 5.0) == 5.0);                       // limited by the ship
    CHECK(warp_from_slider(-30, 9.9) == warp_from_slider(0, 9.9));
    CHECK(warp_from_slider(1000, 9.9) == 0.0);
    CHECK(std::abs(slider_from_warp(warp_from_slider(100, 9.9)) - 100) <= 1);
}

static NavStation sample() {
    std::vector<NavSystem> s = {
        {"a", "Alpha", {0, 0, 0, 1, 1, 1, 0, 0, 0}},
        {"b", "Beta", {0, 0, 0, 8, 1, 1, 0, 0, 0}},
        {"c", "Gamma", {0, 0, 0, 15, 15, 15, 15, 15, 15}},
    };
    return NavStation(s, s[0].pos, "a", 9.0);
}

TEST("Navigation: selection, course and ENGAGE only with course (0x456700)") {
    auto n = sample();
    CHECK(n.ship_index() == 0 && n.selected() == -1 && !n.has_course());
    CHECK(n.distance_parsec() < 0);
    CHECK(!n.set_course());                       // without selection no course
    CHECK(!n.execute() && !n.done());             // without course the station stays open
    n.select(1);
    CHECK(std::fabs(n.distance_parsec() - 7 * 5.0) < 1e-2);
    CHECK(n.panel() == 1);
    CHECK(n.set_course() && n.course() == 1);
    CHECK(n.panel() == -1 && n.selected() == 1);   // 0x45595d → 0x455820(0): field empty, pick stays
    n.select(-1);
    CHECK(std::fabs(n.distance_parsec() - 35.0) < 1e-2);   // without selection the course counts
    CHECK(n.execute() && n.done() && n.warp_requested());
    n.select(99);
    CHECK(n.selected() == -1);
}

TEST("Navigation: cell choice with the mouse (0x53a2e0, 0x53cb60)") {
    using C = std::array<int, 3>;
    auto n = sample();
    n.map().look_from(1, 1, -1);
    n.map().set_size(8.0);
    n.map().rotate(37, -21);
    CHECK(!n.picking() && n.hover() == n.sector_cursor());
    n.hover_at(300, 200, false);                  // without choice mode ineffective
    CHECK(n.hover() == (C{0, 0, 0}));
    n.set_picking(true);
    // pixel of a world point on the plane z = (0 − 7.5): cell = __ftol(X − 0.5) limited −8..7, + 8
    auto at = [&](double x, double y, double z, bool shift) {
        double sx = 0, sy = 0;
        CHECK(n.map().project(x, y, z, sx, sy));
        n.hover_at(sx, sy, shift);
    };
    at(-3.0, 2.0, -7.5, false);
    CHECK(n.hover() == (C{5, 9, 0}));
    at(-0.3, 0.3, -7.5, false);                   // truncating instead of rounding down: −0.8 → 0, so cell 8 instead of 7 (as in the original)
    CHECK(n.hover() == (C{8, 8, 0}));
    at(30.0, -30.0, -7.5, false);                 // limited outside the cube
    CHECK(n.hover() == (C{15, 0, 0}));
    at(-3.0, -7.5, 4.0, true);                    // shift: plane y = (0 − 7.5) fixed, x and z new
    CHECK(n.hover() == (C{5, 0, 11}));
    CHECK(n.sector_cursor() == (C{0, 0, 0}));     // only the takeover sets the cursor
    n.commit_pick();
    CHECK(n.sector_cursor() == (C{5, 0, 11}) && n.picking());
    {   // cell without .SYS file: chosen too (0x606fe0), name only from 0x534a60, course possible (0x456660)
        const auto& s = n.systems()[size_t(n.selected())];
        CHECK(s.name.empty() && s.id == "cell11150b" && n.panel() == n.selected());
        CHECK(s.pos == (NavPos{0, 0, 0, 1, 1, 1, 5, 0, 11}));
    }
    at(-7.9, -7.5, 3.5, true);                    // plane y = −7.5: x 0, z = __ftol(3.0) + 8 = 11
    CHECK(n.hover() == (C{0, 0, 11}));
    at(-7.9, -7.5, -7.9, true);
    CHECK(n.hover() == (C{0, 0, 0}));
    n.commit_pick();                              // Quadrant (1,1,1), Sektor (0,0,0) = System Alpha
    CHECK(n.sector_cursor() == (C{0, 0, 0}) && n.selected() == 0);
    n.set_picking(false);
    CHECK(n.hover() == n.sector_cursor());
}

TEST("navigation: map view – projection, position, rotation, hits") {
    auto n = sample();
    // position buttons 0x456280 → 0x538f50: sector cursor 0x607040 (mode 2) or quadrant 0x606f68 (mode 1) by one cell, 0..15
    using C = std::array<int, 3>;
    CHECK(n.map_mode() == 2 && n.sector_cursor() == (C{0, 0, 0}));
    n.press_position(3);
    CHECK(n.sector_cursor() == (C{1, 0, 0}));
    CHECK(n.selected() >= 0 && n.panel() == n.selected() && n.systems()[size_t(n.selected())].pos[6] == 1);   // 0x5390b9: the button chooses the cell
    CHECK(n.set_course() && n.course() == n.selected() && n.course_body() == -1);
    n.press_position(2); n.press_position(2);
    CHECK(n.sector_cursor() == (C{0, 0, 0}));     // limited at 0 below
    n.press_position(0); n.press_position(4);
    CHECK(n.sector_cursor() == (C{0, 1, 1}));
    for (int i = 0; i < 20; ++i) n.press_position(0);
    CHECK(n.sector_cursor() == (C{0, 15, 1}));    // limited at 15 above
    n.set_map_mask(0x7001);
    const C q0 = n.sector_quadrant();
    n.press_position(3);
    CHECK(n.sector_quadrant() == (C{std::min(q0[0] + 1, 15), q0[1], q0[2]}) && n.sector_cursor() == (C{0, 15, 1}));
    // system view: pointer 0 (0x5393e2), 0x538f50 returns at once – neither quadrant nor sector cursor change
    n.set_map_mask(0x70a4);
    const C q1 = n.sector_quadrant();
    for (int b = 0; b < 6; ++b) n.press_position(b);
    CHECK(n.sector_quadrant() == q1 && n.sector_cursor() == (C{0, 15, 1}));
    // rotation 0x4540b0: turn rate v = 2, 7, 12, … up to 100 (0x5c5f40); release sets v = 2 and stops
    auto r = sample();
    r.press_rotation(3);
    CHECK(r.map().spin_dx() == 2 && r.map().spin_dy() == 0);
    r.press_rotation(3);
    CHECK(r.map().spin_dx() == 7);
    for (int i = 0; i < 40; ++i) r.press_rotation(0);
    CHECK(r.map().spin_dx() == 0 && r.map().spin_dy() == -100);
    r.release_rotation();
    CHECK(r.map().spin_dx() == 0 && r.map().spin_dy() == 0);
    r.press_rotation(1);                          // after release step 2 again
    CHECK(r.map().spin_dy() == 2);
    r.press_rotation(2);
    CHECK(r.map().spin_dx() == -7 && r.map().spin_dy() == 0);
    // system view 0x539390: system of the map cell; COURSE sets quadrant and sector cursor to the target (0x539200)
    auto k = sample();
    k.select(1);
    CHECK(k.set_course() && k.cursor_system() == 1);
    // 0x539689: camera back only with changed size
    k.map().zoom(0.5);
    const double d = k.map().distance();
    k.set_map_size(8);
    CHECK(k.map().distance() == d);
    k.set_map_size(100);
    CHECK(k.map().distance() == 350 && k.map_size() == 100);
}

#include "engine/engine.hpp"
#include <filesystem>
#include <algorithm>

// left click on option index of the choice window (the window does not evaluate keys, 0x408e46)
static void click_option(sfa::engine::Engine& e, int index) {
    int x = 0, y = 0;
    if (!e.dialog_option_point(index, x, y)) return;
    e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
}


TEST("Navigation: station in the mission – the region clicks, chooses, sets course and warps (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.force_system("s1222");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); click_option(e, 0); run(1500); e.key(44); run(5000);        // briefing: film, Oberth, skip film M01IN001
    CHECK(!e.nav_active());
    e.mouse_move(500, 400);                            // region act-nav (SIM.SDF), a click starts the station
    e.mouse_button(500, 400, true, 1); e.mouse_button(500, 400, false, 1);
    run(100);
    CHECK(e.nav_active());
    auto* n = e.nav();
    CHECK(n && n->systems().size() >= 2 && n->ship_index() >= 0);
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true, 1); e.mouse_button(x, y, false, 1); run(40); };
    click(138, 40);                                    // ENGAGE without course: nothing
    CHECK(e.nav_active());
    click(245, 40);                                    // COURSE without selection: nothing
    CHECK(e.nav_active() && !e.nav()->has_course());
    n->press_position(3);
    click(245, 50);                                    // recess of the L shaped button: mask 0x559e30, pixel 0
    CHECK(!e.nav()->has_course());
    // system ≠ location: in the galaxy choose the quadrant, zoom into the sector, choose the cell there. each time cursor z by
    // position button to the plane of the target, then two short clicks on the cell (0x539640: the first switches the choice mode on,
    // the second takes the cell under the pointer, callbacks 0x53cf00 / 0x53cb60)
    int tgt = -1;
    for (size_t i = 0; i < n->systems().size(); ++i) if (int(i) != n->ship_index()) { tgt = int(i); break; }
    const auto tp = n->systems()[size_t(tgt)].pos;
    auto world = [](int c) { return c >= 8 ? c - 7.0 : c - 8.0; };   // surely inside the cell after __ftol(X − 0.5)
    auto pick = [&](int o) {
        auto cur = [&] { return (n->map_mode() == 1 ? n->sector_quadrant() : n->sector_cursor())[2]; };
        while (cur() < int(tp[size_t(o + 2)] & 15)) n->press_position(4);
        while (cur() > int(tp[size_t(o + 2)] & 15)) n->press_position(5);
        double sx = 0, sy = 0;
        CHECK(n->map().project(world(int(tp[size_t(o)] & 15)), world(int(tp[size_t(o + 1)] & 15)), int(tp[size_t(o + 2)] & 15) - 7.5, sx, sy));
        click(int(std::lround(sx)), int(std::lround(sy)));
        CHECK(e.nav()->picking());
        click(int(std::lround(sx)), int(std::lround(sy)));
    };
    if (n->map_mode() == 2) n->press_rotation(5);      // zoom 5: sector → galaxy
    CHECK(n->map_mode() == 1);
    pick(3);
    CHECK(n->sector_quadrant() == (std::array<int, 3>{int(tp[3] & 15), int(tp[4] & 15), int(tp[5] & 15)}));
    click(326, 391);                                   // zoom 4: galaxy → sector
    CHECK(e.nav()->map_mode() == 2);
    pick(6);
    CHECK(e.nav()->selected() == tgt);
    click(374, 150);                                   // slider
    CHECK(e.nav()->warp() == std::min(sfa::engine::warp_from_slider(150 - sfa::engine::kSliderY, 9.9), e.nav()->max_warp()));   // limited to 0x53f670
    e.mouse_button(374, 150, true, 2); e.mouse_button(374, 150, false, 2); run(40);   // right button: loop 0x4541f0 ends only through 0x5d0778/0x61a9e4
    CHECK(e.nav_active());
    click(245, 40);                                    // course
    CHECK(e.nav()->course() == tgt);
    click(138, 40);                                    // ENGAGE: station closes, warp
    CHECK(!e.nav_active());
    e.key(41);                                         // ESC without station: no effect on nav
    e.mouse_move(500, 400); e.mouse_button(500, 400, true, 1); e.mouse_button(500, 400, false, 1); run(100);
    CHECK(e.nav_active());
    {   // holding a position button: a new press only after more than 250 ms since the last one (0x5539b6–0x5539ff, 0x55a57d)
        n = e.nav();
        auto cur = [&] { return (n->map_mode() == 1 ? n->sector_quadrant() : n->sector_cursor())[2]; };
        const int y = cur() < 8 ? 391 : 404, dir = cur() < 8 ? 1 : -1;   // centre top z+1 (45,385), bottom z−1 (45,398)
        const int z0 = cur();
        const uint32_t p = t - 20;                     // time of the last update = press time
        e.mouse_move(58, y); e.mouse_button(58, y, true, 1);
        CHECK(cur() == z0 + dir);
        e.update(p + 250); CHECK(cur() == z0 + dir);
        e.update(p + 251); CHECK(cur() == z0 + 2 * dir);
        e.update(p + 501); CHECK(cur() == z0 + 2 * dir);
        e.update(p + 502); CHECK(cur() == z0 + 3 * dir);
        e.mouse_button(58, y, false, 1);
        t = p + 520;
        e.update(p + 900); CHECK(cur() == z0 + 3 * dir);
    }
    e.key(41); run(40);                                // ESC: 0x53d670 sets 0x5d0778, loop head 0x454a83 ends
    CHECK(!e.nav_active());
}

TEST("Navigation: clip 0x53a060/0x53a230 against the cube ±d, start value t1 = d, shortens both ends (derived from the disassembly)") {
    using V = std::array<float, 3>;
    V a{0, 0, 0}, b{1, 1, 1};
    CHECK((nav_clip_segment(a, b, 10) && a == V({0, 0, 0}) && b == V({1, 1, 1})));          // inside: unchanged
    a = {0, 0, 0}; b = {20, 0, 0};
    CHECK((nav_clip_segment(a, b, 10) && a == V({0, 0, 0}) && b == V({10, 0, 0})));         // t1 = 0.5 < 1 shortens B
    a = {-20, 0, 0}; b = {0, 0, 0};
    CHECK((nav_clip_segment(a, b, 10) && a == V({-10, 0, 0}) && b == V({0, 0, 0})));        // t0 = 0.5 > 0 shortens A
    a = {0, 20, 0}; b = {5, 20, 0};
    CHECK(!nav_clip_segment(a, b, 10));                                                  // parallel outside (p = 0, q > 0)
    // quirk of the original: t1 starts at d instead of 1, a segment completely outside is not rejected (t0 = 4, t1 = 8)
    a = {-30, 0, 0}; b = {-25, 0, 0};
    CHECK((nav_clip_segment(a, b, 10) && a == V({-10, 0, 0}) && b == V({-25, 0, 0})));
}

TEST("Navigation: system view, cell offset of the course line 0x539dc0 ((q − cq) · d · 2 + (s − cs)) · d · 2") {
    const auto r = nav_system_cell_offset({1, 0, 2}, {2, 3, 0}, {0, 0, 2}, {1, 3, 5}, 100);
    CHECK(r[0] == 40200.0f && r[1] == 0.0f && r[2] == -1000.0f);
}

TEST("Navigation: body choice of the system view (0x53c300) → COURSE with body (0x456660/0x4558a0), cell choice clears it (0x5392fb)") {
    auto n = sample();
    n.select(1);
    CHECK(n.set_course() && n.course() == 1 && n.course_body() == -1);   // kind 1/2: body −1
    n.select(0);                                                         // the selection stays untouched by the body choice (0x454b71)
    n.pick_body(2);
    CHECK(n.picked_body() == 2 && n.selected() == 0);
    CHECK(n.set_course() && n.course() == 1 && n.course_body() == 2);    // cell = map cursor (system Beta), body = entry 2
    n.set_picking(true);
    n.commit_pick();
    CHECK(n.picked_body() == -1);
    n.select(1);
    CHECK(n.set_course() && n.course_body() == -1);
}

TEST("Map widget: start view from (1, 1, -1), distance 8 * 3.5 (0x538c90, 0x539640; values by gdb from cam+0x68/+0xbc)") {
    MapView m(0x22, 0x4e, 0x13e, 0xf2);
    m.look_from(1, 1, -1);
    m.set_size(8.0);
    CHECK(std::fabs(m.distance() - 28.0) < 1e-9);
    const auto& p = m.position();
    CHECK(std::fabs(p[0] - 16.1658) < 1e-3 && std::fabs(p[1] - 16.1658) < 1e-3 && std::fabs(p[2] + 16.1658) < 1e-3);
    const double want[9] = {0.7071, -0.4082, -0.5774, 0, 0.8165, -0.5774, 0.7071, 0.4082, 0.5774};
    for (int i = 0; i < 9; ++i) CHECK(std::fabs(m.matrix()[size_t(i)] - want[i]) < 1e-4);
    double sx = 0, sy = 0;
    CHECK(m.project(0, 0, 0, sx, sy));                 // origin in the middle of the field
    CHECK(std::fabs(sx - (0x22 + 0x13e / 2.0)) < 1e-9 && std::fabs(sy - (0x4e + 0xf2 / 2.0)) < 1e-9);
    m.rotate(64, 0);                                   // turning keeps the distance (0x538bb0)
    const auto& q = m.position();
    CHECK(std::fabs(std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) - 28.0) < 1e-6);
}

TEST("Map widget: zoom 0x5390f0 scales the position by 1 - z, the start distance stays (0x607020 / 0x60712c)") {
    MapView m(19, 120, 221, 154);
    m.set_size(10000.0);
    m.zoom(0.05);
    CHECK(std::fabs(m.distance() - 35000.0 * 0.95) < 1e-6);
    CHECK(std::fabs(m.base_distance() - 35000.0) < 1e-9);
    m.zoom(-0.1);
    CHECK(std::fabs(m.distance() - 35000.0 * 0.95 * 1.1) < 1e-6);
    m.set_size(10000.0);                               // 0x539640: size new → distance 3.5 · size
    CHECK(std::fabs(m.distance() - 35000.0) < 1e-9);
}

TEST("Navigation: zoom buttons 4/5 switch galaxy/sector/system in 0x6010e0 (0x454149–0x454194)") {
    NavStation n({}, NavPos{}, "", 9.9);
    CHECK(n.map_mask() == 0x7002);
    n.press_rotation(4); CHECK(n.map_mask() == (0x7000 | 0xa4));
    n.press_rotation(4); CHECK(n.map_mask() == (0x7000 | 0xa4));   // system is the innermost level
    n.press_rotation(5); CHECK(n.map_mask() == 0x7002);
    n.press_rotation(5); CHECK(n.map_mask() == 0x7001);
    n.press_rotation(5); CHECK(n.map_mask() == 0x7001);
    n.press_rotation(4); CHECK(n.map_mask() == 0x7002);
}

TEST("Navigation: galaxy table from quadrant.qad, file x outer, table [z][y][x] (0x5345e0, 0x53ce20)") {
    std::vector<uint8_t> f(4096, 0);
    f[size_t(3 * 256 + 5 * 16 + 7)] = 4;               // x 3, y 5, z 7
    NavStation n({}, NavPos{}, "", 9.9);
    n.set_galaxy(f);
    CHECK(n.galaxy(3, 5, 7) == 4);
    CHECK(n.galaxy(7, 5, 3) == 0);
}

// sector view: gdb dump of table 0x533290 (quadrant <7,9,5>, galaxy 0), all 33 stars; the other 4063 cells are −1
TEST("Navigation: sector table as in the original (0x533290, only with game data)") {
    namespace fs = std::filesystem;
    const fs::path root = "gamefiles/cd1-data/SYSTEMS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    std::vector<NavKnown> known;
    for (auto& e : fs::directory_iterator(root)) {
        std::string ext = e.path().extension().string();
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".sys") continue;
        const auto s = sfa::data::parse_starsystem(sfa::formats::read_file(e.path().string()));
        int32_t sun = -1;
        for (const auto& b : s.bodies) if (b.kind == sfa::data::BodyKind::Sun) { sun = int32_t(b.packed); break; }
        const auto& q = s.qss;
        known.push_back({nav_hash({int(q[0]), int(q[1]), int(q[2])}, {int(q[3]), int(q[4]), int(q[5])}, {int(q[6]), int(q[7]), int(q[8])}), sun});
    }
    CHECK(known.size() == 82);
    // colour byte from table 0 of the palette is not checked here (zero); known systems give their full value
    const auto tab = nav_sector_table({7, 9, 5}, known, [](int, const void*) -> uint8_t { return 0; }, nullptr);
    static const std::pair<int, int32_t> kStars[] = {
        {218, 0x120301}, {397, 0x40004}, {417, 0x210607}, {422, 0x130300}, {948, 0xe00304}, {981, 0xc0103}, {1239, 0x120101},
        {1297, 0xc0406}, {1302, 0xc0103}, {1377, 0xc0203}, {1382, 0x210607}, {1438, 0x210102}, {1599, 0x40004}, {1725, 0x210607},
        {1852, 0x40404}, {1984, 0xc0103}, {2180, 0x40104}, {2432, 0x40004}, {2597, 0xa10303}, {2637, 0x40304}, {2745, 0x210607},
        {2961, 0xc0303}, {2966, 0x120001}, {3060, 0x210607}, {3157, 0xb0405}, {3212, 0x40004}, {3234, 0xc0303}, {3467, 0x210402},
        {3663, 0x40004}, {3677, 0xc0506}, {3708, 0x130400}, {3864, 0x130100}, {3944, 0x40504}};
    int stars = 0, low_ok = 0;
    for (int32_t v : tab) stars += v >= 0;
    CHECK(stars == 33);
    for (const auto& [i, v] : kStars) low_ok += tab[size_t(i)] >= 0 && (tab[size_t(i)] & 0xffff) == (v & 0xffff);
    CHECK(low_ok == 33);
    // at least one known system in the quadrant: value completely equal (colour byte from the SUN entry)
    int full = 0;
    for (const auto& [i, v] : kStars) full += tab[size_t(i)] == v;
    CHECK(full >= 1);
}

TEST("Navigation: warp slider as 0x456300 – initial value 0x52b610 (request 4.0), red mark at the maximum 0x53f670, green at the value (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); click_option(e, 0); run(1500); e.key(44); run(5000); e.key(44); run(3000);   // end briefing, film, logbook scene
    e.mouse_move(500, 400); e.mouse_button(500, 400, true, 1); e.mouse_button(500, 400, false, 1); run(100);
    CHECK(e.nav_active());
    auto* me = e.debug_player();
    CHECK(me && me->power.find("Warp") >= 0);
    const double maxw = sfa::game::warp_factor(me->power, me->power.find("Warp"));
    CHECK(maxw > 4.0);
    CHECK(e.nav()->max_warp() == maxw);
    CHECK(e.nav()->warp() == 4.0);                     // 0x4548c2: 0x52b610 with request 4.0 from loading (0x517b62)
    const auto f = e.frame();
    auto green = [&](int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + 374) * 4]; return p[1] > 150 && p[0] < 100 && p[2] < 100; };
    auto red = [&](int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + 374) * 4]; return p[0] > 150 && p[1] < 100 && p[2] < 100; };
    // upper edge = 83 + 265 + dy − ftol(265 · value / 9.9): green dy −8 → 233 at 4.0; line in row 20 of the picture (row 6 of the green part)
    int gy = -1, ry = -1;
    for (int y = 60; y < 350; ++y) { if (ry < 0 && red(y)) ry = y; if (gy < 0 && y > 100 && green(y)) gy = y; }   // above y 100 there is green in the background (frame)
    CHECK(gy == 233 + 6);
    const int rtop = 83 + 265 - 13 - int(265.0 * double(float(maxw)) * double(float(1 / 9.9)));
    CHECK(ry >= rtop && ry < rtop + 14);
    // marks of the map in the light of the map (ambient 0.2, map light 0.75, 0x539758–0x53979e): wall squares (0, 125, 0) in the picture of the
    // original (102 s), without light they were (0, 153, 0)
    int lit = 0, unlit = 0;
    for (int y = 78; y < 320; ++y)
        for (int x = 34; x < 352; ++x) {
            const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            if (p[0] < 10 && p[2] < 10 && p[1] >= 115 && p[1] <= 130) ++lit;
            if (p[0] == 0 && p[2] == 0 && p[1] == 153) ++unlit;
        }
    CHECK(lit >= 20);
    CHECK(unlit == 0);
    // galaxy dots through the blend table row 8 = T1[colour, 127] (sprite 0x606fd8, value 8): owner 5 in the original (74, 182, 230),
    // without table (73, 190, 247)
    if (e.nav()->map_mode() == 2) e.nav()->press_rotation(5);   // zoom 5: sector → galaxy
    CHECK(e.nav()->map_mode() == 1);
    const auto g = e.frame();
    int owner5 = 0, raw5 = 0;
    for (int y = 78; y < 320; ++y)
        for (int x = 34; x < 352; ++x) {
            const uint8_t* p = &g.data[(size_t(y) * 640 + size_t(x)) * 4];
            auto is565 = [&](int r, int gg, int b) { return (p[0] >> 3) == (r >> 3) && (p[1] >> 2) == (gg >> 2) && (p[2] >> 3) == (b >> 3); };   // comparison after RGB565
            owner5 += is565(74, 182, 230);
            raw5 += is565(73, 190, 247);
        }
    CHECK(owner5 > 20);
    CHECK(raw5 == 0);
}

TEST("Navigation: generated system 0x536540 bit identical to the original (gdb 2026-12-23: quadrant 3/4/5, cell 0/2/13), empty cell without bodies") {
    struct Row { uint32_t code; const char* name; std::array<uint32_t, 6> bits; };   // major/minor half axis, angle x/z, focal point, period
    const std::vector<Row> want{
        {0x004, "planet 20", {0, 0, 0, 0, 0, 0}},
        {0xb08, "planet 9", {0x492da520, 0x491eb100, 0x3e3c1508, 0x3e0e3854, 0x488cfdc0, 0x4c58f889}},
        {0xa0f, "planet 8", {0x49ad381a, 0x499e4d5f, 0xbe421899, 0xbe2fdce3, 0x490ca53c, 0x4b96f932}},
        {0xc0c, "planet 10", {0x4a01ced2, 0x49ed423e, 0x3d31a5f7, 0x3db38121, 0x4952cb98, 0x4be7fc3d}},
        {0xa17, "planet 8", {0x4a131654, 0x4a066bb2, 0xbf71be1d, 0xbfc10925, 0x496edaf0, 0x4caad41d}},   // large inclination (· 5, · −5)
        {0x818, "planet 2", {0x4a1bba15, 0x4a0e50fb, 0xbe55ce26, 0x3e5af36c, 0x497ce29c, 0x4caaa5c4}}};
    const auto sys = sfa::engine::nav_generated_system(sfa::engine::nav_hash({0, 0, 0}, {3, 4, 5}, {0, 2, 13}));
    CHECK(sys.bodies.size() == want.size());
    for (size_t i = 0; i < std::min(sys.bodies.size(), want.size()); ++i) {
        const auto& b = sys.bodies[i];
        const std::array<float, 6> v{b.semi_major, b.semi_minor, b.angle_a, b.angle_b, b.focal_distance, b.period_ms};
        CHECK(b.packed == want[i].code && b.name == want[i].name);
        for (size_t k = 0; k < 6; ++k) CHECK(std::bit_cast<uint32_t>(v[k]) == want[i].bits[k]);
    }
    CHECK(sfa::engine::nav_generated_system(sfa::engine::nav_hash({0, 0, 0}, {3, 4, 5}, {0, 0, 0})).bodies.empty());
}
