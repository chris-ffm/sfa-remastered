#include "formats/image.hpp"
#include "formats/lwo.hpp"
#include "render/texmap.hpp"
#include "test.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace sfa::formats;

static bool exists(const char* p) { return std::ifstream(p).good(); }

TEST("PNG output has signature and IHDR") {
    Rgba img; img.width = 2; img.height = 2; img.data.assign(16, 255);
    auto png = write_png(img);
    CHECK(png.size() > 40);
    CHECK(png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');
    CHECK(png[12] == 'I' && png[13] == 'H' && png[14] == 'D' && png[15] == 'R');
}

TEST("PCX: INTRO.PCX is 640x480 with palette (only with game data)") {
    if (!exists("gamefiles/cd1-data/GFX/INTRO.PCX")) throw test::Skipped{"no game data"};
    Indexed img = read_pcx(read_file("gamefiles/cd1-data/GFX/INTRO.PCX"));
    CHECK(img.width == 640 && img.height == 480);
    CHECK(img.has_palette);
}

TEST("PAL: 768 byte palette + 7 tables (only with game data)") {
    if (!exists("gamefiles/cd1-data/PALETTES/INTRO.PAL")) throw test::Skipped{"no game data"};
    GamePalette g = read_pal(read_file("gamefiles/cd1-data/PALETTES/INTRO.PAL"));
    CHECK(g.tables.size() == 7 * 32768 + 4);
    Indexed pcx = read_pcx(read_file("gamefiles/cd1-data/GFX/INTRO.PCX"));
    // the 6 bit palette of the game corresponds (>>2) to the PCX palette
    CHECK(g.palette[100].r >> 2 == pcx.palette[100].r >> 2);
}

TEST("LWO: Enterprise hull (only with game data)") {
    if (!exists("gamefiles/cd1-data/SHIPS/ENT/MEDIUM/OBJ/BODY.LWO")) throw test::Skipped{"no game data"};
    Lwo m = read_lwo(read_file("gamefiles/cd1-data/SHIPS/ENT/MEDIUM/OBJ/BODY.LWO"));
    CHECK(m.points.size() == 224);
    CHECK(m.polys.size() == 224);
    CHECK(m.surfaces.size() == 26);
}

TEST("LWO: REFL/SPEC are read, defaults as the original (REFL 1.0, SPEC 0; 0x58fb1a–0x58fb38)") {
    auto be32 = [](std::vector<uint8_t>& v, uint32_t x) { for (int i = 3; i >= 0; --i) v.push_back(uint8_t(x >> (8 * i))); };
    auto sub = [](std::vector<uint8_t>& v, const char* id, uint16_t x) {
        const std::array<uint8_t, 8> c{uint8_t(id[0]), uint8_t(id[1]), uint8_t(id[2]), uint8_t(id[3]), 0, 2, uint8_t(x >> 8), uint8_t(x)};
        v.insert(v.end(), c.begin(), c.end());
    };
    std::vector<uint8_t> a{'A', 0}, b{'B', 0};
    sub(a, "REFL", 128); sub(a, "SPEC", 64);
    std::vector<uint8_t> body{'L', 'W', 'O', 'B', 'S', 'U', 'R', 'F'};
    be32(body, uint32_t(a.size()));
    body.insert(body.end(), a.begin(), a.end());
    body.insert(body.end(), {'S', 'U', 'R', 'F'});
    be32(body, uint32_t(b.size()));
    body.insert(body.end(), b.begin(), b.end());
    std::vector<uint8_t> f{'F', 'O', 'R', 'M'};
    be32(f, uint32_t(body.size()));
    f.insert(f.end(), body.begin(), body.end());
    Lwo m = read_lwo(f);
    CHECK(m.surfaces.size() == 2);
    if (m.surfaces.size() != 2) return;
    CHECK(m.surfaces[0].reflection == 128 && m.surfaces[0].specular == 64);
    CHECK(m.surfaces[1].reflection == 256 && m.surfaces[1].specular == 0);
}

TEST("LWO: shield colour = COLR of the surface of the first polygon of the shield hull (only with game data)") {
    // base colour of the shield masks in the top view (0x522148–0x522156 ← 0x59082b ← COLR 0x5900e7)
    auto first = [](const char* path) {
        Lwo m = read_lwo(read_file(path));
        CHECK(!m.polys.empty() && m.polys[0].surface >= 0 && size_t(m.polys[0].surface) < m.surfaces.size());
        if (m.polys.empty() || m.polys[0].surface < 0 || size_t(m.polys[0].surface) >= m.surfaces.size()) return std::array<uint8_t, 3>{};
        return m.surfaces[size_t(m.polys[0].surface)].color;
    };
    if (!exists("gamefiles/cd1-data/SHIPS/ENT/SHIELD.LWB")) throw test::Skipped{"no game data"};
    CHECK((first("gamefiles/cd1-data/SHIPS/ENT/SHIELD.LWB") == std::array<uint8_t, 3>{0, 0, 255}));
    CHECK((first("gamefiles/cd1-data/SHIPS/KLID/SHIELD.LWB") == std::array<uint8_t, 3>{0, 255, 0}));
    CHECK((first("gamefiles/cd1-data/SHIPS/ROM1/SHIELD.LWB") == std::array<uint8_t, 3>{255, 0, 0}));
}

#include "engine/engine.hpp"

// left click on option index of the choice window (the window does not evaluate keys, 0x408e46)
static void click_option(sfa::engine::Engine& e, int index) {
    int x = 0, y = 0;
    if (!e.dialog_option_point(index, x, y)) return;
    e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
}


TEST("Engine: MAIN.INT shows the first intro film after 1 s (only with game data and films)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) throw test::Skipped{"no game data"};
    if (!exists("gamefiles/cd-movies/movies/g00/g00dlbtk.mve")) throw test::Skipped{"no intro films"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("main.int");
    for (uint32_t t = 0; t <= 1000; t += 20) e.update(t);
    Rgba f = e.frame();
    CHECK(f.width == 640 && f.height == 480);
    // the middle of the picture (coat of arms) is not black
    size_t i = (240 * 640 + 320) * 4;
    CHECK(f.data[i] + f.data[i + 1] + f.data[i + 2] > 60);
}

// the intro films (Dolby, Starfleet Academy opening, intro) are with the game data; keys skip them. runs until the main menu appears.
static uint32_t run_to_menu(sfa::engine::Engine& e) {
    auto has_menu = [&] { for (const auto& l : e.log()) if (l.find("mainmenu(") != std::string::npos) return true; return false; };
    uint32_t t = 0;
    for (; t <= 60000 && !has_menu(); t += 20) { e.update(t); if (t % 300 == 0) e.key(44); }
    return t;
}

TEST("Engine: after 3 s the intro loads the main menu script") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("main.int");
    run_to_menu(e);
    bool menu = false;
    for (const auto& l : e.log()) if (l.find("mainmenu(") != std::string::npos) menu = true;
    CHECK(menu);
}

#include "formats/flc.hpp"

TEST("FLC: MAINSQRS.FLC has 60 frames 150x24 (only with game data)") {
    if (!exists("gamefiles/cd1-data/ANIMS/MAINSQRS.FLC")) throw test::Skipped{"no game data"};
    Flc f = read_flc(read_file("gamefiles/cd1-data/ANIMS/MAINSQRS.FLC"));
    CHECK(f.width == 150 && f.height == 24 && f.frames == 60);
    Flc::Player p(f);
    int n = 0;
    while (p.next()) ++n;
    CHECK(n >= 60);
}

#include "formats/mve.hpp"

TEST("MVE: 1COR.MVE has 22 frames 208x312, all block operations known, picture not empty (only with game data)") {
    if (!exists("gamefiles/cd1-data/MOVIES/1COR.MVE")) throw test::Skipped{"no game data"};
    Mve m = read_mve(read_file("gamefiles/cd1-data/MOVIES/1COR.MVE"));
    CHECK(m.width == 208 && m.height == 312);
    Mve::Player p(m);
    int n = 0, last_nonzero = 0;
    while (p.next()) {
        ++n;
        last_nonzero = 0;
        for (uint8_t v : p.image().pixels) last_nonzero += v != 0;
    }
    CHECK(n == 22 && p.unknown_ops() == 0 && last_nonzero > 1000);
    CHECK(std::abs(m.frame_ms - 100.0) < 1.0);
}

#include "formats/acm.hpp"
#include <cmath>

TEST("ACM: BEEPC1.ACM decodes to 3328 samples and agrees with the 1024 byte preview block (only with game data)") {
    if (!exists("gamefiles/cd1-data/SOUNDS/BEEPC1.ACM")) throw test::Skipped{"no game data"};
    const auto file = read_file("gamefiles/cd1-data/SOUNDS/BEEPC1.ACM");
    Pcm p = read_sfad(file);
    CHECK(p.rate == 22050 && p.channels == 1 && p.samples.size() == 3328);
    // preview: 512 samples PCM directly behind the header; the course must correlate strongly
    double sab = 0, saa = 0, sbb = 0;
    for (size_t i = 0; i < 512; ++i) {
        const double a = int16_t(file[8 + 2 * i] | file[9 + 2 * i] << 8), b = p.samples[i];
        sab += a * b; saa += a * a; sbb += b * b;
    }
    CHECK(sab / std::sqrt(saa * sbb) > 0.95);
}

#include "formats/font.hpp"
#include "render/text.hpp"

TEST("FON: FONT3.FON has 128 glyphs, height 10, 'A' is 7 wide (only with game data)") {
    if (!exists("gamefiles/cd1-data/FONT3.FON")) throw test::Skipped{"no game data"};
    FonFont f = read_fon(read_file("gamefiles/cd1-data/FONT3.FON"));
    CHECK(f.glyphs.size() == 128 && f.height == 10);
    CHECK(f.width('A') == 7);
    bool any = false;
    for (int y = 0; y < f.height; ++y) for (int x = 0; x < 7; ++x) any = any || f.pixel('A', x, y);
    CHECK(any);
}

TEST("AAF: FONT3.AAF has height 15 and antialias values up to 7 (only with game data)") {
    if (!exists("gamefiles/cd1-data/FONT3.AAF")) throw test::Skipped{"no game data"};
    AafFont f = read_aaf(read_file("gamefiles/cd1-data/FONT3.AAF"));
    CHECK(f.max_height == 15 && f.space_width == 4);
    uint8_t mx = 0;
    for (uint8_t v : f.pixels) mx = std::max(mx, v);
    CHECK(mx == 7);
}

TEST("Text: AAF draws visible pixels into the palette (only with game data)") {
    if (!exists("gamefiles/cd1-data/FONT3.AAF")) throw test::Skipped{"no game data"};
    AafFont f = read_aaf(read_file("gamefiles/cd1-data/FONT3.AAF"));
    GamePalette p = read_pal(read_file("gamefiles/cd1-data/PALETTES/COLOR.PAL"));
    Indexed img; img.width = 100; img.height = 30; img.pixels.assign(3000, 0); img.palette = p.palette;
    int w = sfa::render::draw_aaf(img, f, p, 2, 2, "Test", {255, 255, 255});
    CHECK(w > 20);
    int lit = 0;
    for (uint8_t v : img.pixels) lit += v != 0;
    CHECK(lit > 30);
}

TEST("PAL: table 1 follows behind table 0 and the id CWEN (loader 0x54eae0, only with game data)") {
    if (!exists("gamefiles/cd1-data/PALETTES/COLOR.PAL")) throw test::Skipped{"no game data"};
    GamePalette p = read_pal(read_file("gamefiles/cd1-data/PALETTES/COLOR.PAL"));
    CHECK(p.tables.size() == 32768 + 4 + 3 * 65536);
    CHECK(std::string(p.tables.begin() + 32768, p.tables.begin() + 32772) == "CWEN");
}

TEST("Text: AAF blending after 0x54f080 hits the original pixels (white, levels 2/4/7, only with game data)") {
    if (!exists("gamefiles/cd1-data/PALETTES/COLOR.PAL")) throw test::Skipped{"no game data"};
    GamePalette p = read_pal(read_file("gamefiles/cd1-data/PALETTES/COLOR.PAL"));
    AafFont f;
    f.max_height = 1;
    f.glyphs['A'] = {3, 1, 0};
    f.pixels = {2, 4, 7};
    Rgba img; img.width = 3; img.height = 1; img.data.assign(12, 0);
    auto map = [&](int r, int g, int b) { return p.palette[p.tables[size_t(r << 10 | g << 5 | b)]]; };
    sfa::render::draw_aaf_mix(img, f, 0, 0, "A", Rgb{31, 31, 31}, map, false);
    // original picture (Wine, LOAD GAME): indices 23, 59, 75 of COLOR.PAL
    const int want[3] = {23, 59, 75};
    for (int i = 0; i < 3; ++i) {
        const Rgb w = p.palette[size_t(want[i])];
        CHECK(img.data[size_t(i) * 4] == w.r && img.data[size_t(i) * 4 + 1] == w.g && img.data[size_t(i) * 4 + 2] == w.b);
    }
    // into the button picture (target = existing pixel): red 31 over target 10 at level 4 → (31·4 + 10·3) / 7 = 22
    Rgba btn; btn.width = 1; btn.height = 1; btn.data = {80, 0, 0, 255};
    AafFont g; g.max_height = 1; g.glyphs['B'] = {1, 1, 0}; g.pixels = {4};
    sfa::render::draw_aaf_mix(btn, g, 0, 0, "B", Rgb{31, 0, 0}, [](int r, int gg, int b) { return Rgb{uint8_t(r), uint8_t(gg), uint8_t(b)}; }, true);
    CHECK(btn.data[0] == 22);
}

TEST("PAL: colour system from the main.gfx palette hits the runtime state of the original (0x54f430, gdb dump, only with game data)") {
    if (!exists("gamefiles/cd1-data/GFX/MAIN.PCX")) throw test::Skipped{"no game data"};
    const Indexed img = read_pcx(read_file("gamefiles/cd1-data/GFX/MAIN.PCX"));
    const GamePalette g = derive_palette_tables(img.palette);
    // samples from the memory of the original (0x62b6d0 / 0x6336d0) in the LOAD GAME menu
    const int t0[][2] = {{0, 2}, {13741, 160}, {2114, 9}, {31710, 73}, {6373, 20}, {21222, 146}, {9886, 200}, {25875, 243},
                         {3164, 196}, {4747, 46}, {6168, 195}, {23965, 201}};
    for (const auto& e : t0) CHECK(g.tables[size_t(e[0])] == e[1]);
    const int t1[][3] = {{75, 3, 2}, {88, 64, 39}, {198, 64, 192}, {23, 200, 61}, {29, 109, 32}, {19, 44, 8}, {222, 214, 202},
                         {35, 123, 184}, {46, 217, 66}, {30, 63, 182}};
    for (const auto& e : t1) CHECK(g.tables[size_t(32768 + 4 + e[0] * 256 + e[1])] == e[2]);
    CHECK(g.palette[1].r == 0 && g.palette[255].r == 255);   // runtime: entry 1 = 00 00 00, 255 = 3f 3f 3f
    CHECK(g.tables[0x7fff] == 0x4b && g.tables[0x7c00] == 0x7e);   // list colours 0x44d510: bytes 0x6336cf / 0x6332d0, gdb: flags 0x4b / 0x7e
}

#include "render/scene.hpp"

TEST("Engine: mouse – pointer shape of the region and screen change by click (only with game data)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.debug_cmd("pick");   // ignored without player ship; we choose the briefing through time and choice below
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto shown = [&](const std::string& s) { for (const auto& l : e.log()) if (l.find(s) != std::string::npos) return true; return false; };
    run(1000); e.key(44); click_option(e, 0); run(500); e.key(44);   // space bar ends the briefing film, click chooses Oberth, space bar skips M01IN001
    for (int i = 0; i < 80 && !shown("Ansicht:"); ++i) { run(700); e.debug_cmd("pick"); }
    e.debug_cmd("k:view");   // help, if there is no player ship yet: harmless
    run(2000);
    // pointer into the region "go-right" (bridge): picture differs from the state without pointer
    Rgba before = e.frame();
    e.mouse_move(630, 200);
    Rgba after = e.frame();
    bool differs = false;
    for (int y = 190; y < 215 && !differs; ++y)
        for (int x = 600; x < 640; ++x) {
            size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (before.data[i] != after.data[i] || before.data[i + 1] != after.data[i + 1] || before.data[i + 2] != after.data[i + 2]) { differs = true; break; }
        }
    CHECK(differs);
    e.mouse_button(630, 200, true); e.mouse_button(630, 200, false);
    CHECK(shown("view: LibraryScreen"));
    e.mouse_move(10, 200);   // go-left of the library leads back to the bridge
    e.mouse_button(10, 200, true); e.mouse_button(10, 200, false);
    CHECK(shown("view: Mainview"));
}

TEST("MRA: 1COR.MRA has 22 alpha planes 208x312 with a soft edge (only with game data)") {
    if (!exists("gamefiles/cd1-data/MOVIES/1COR.MRA")) throw test::Skipped{"no game data"};
    Mra m = read_mra(read_file("gamefiles/cd1-data/MOVIES/1COR.MRA"));
    CHECK(m.width == 208 && m.height == 312 && m.frames.size() == 22);
    int solid = 0, soft = 0, clear = 0;
    for (uint8_t a : m.frames[0]) { if (a == 255) ++solid; else if (a == 0) ++clear; else ++soft; }
    CHECK(solid > 5000 && soft > 100 && clear > 5000);
}

TEST("Engine: sound – name is found in sounds/ and the sub folders and queued (only with game data)") {
    if (!exists("gamefiles/cd1-data/SOUNDS/PHASER.ACM")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    CHECK(e.play_sound("phaser"));
    CHECK(e.play_sound("GRSCO001"));         // Unterordner sounds/grs
    CHECK(!e.play_sound("gibtesnicht"));
    auto v = e.take_sounds();
    CHECK(v.size() == 2 && v[0].pcm && v[0].pcm->samples.size() > 1000 && v[1].pcm && v[1].pcm->rate == 22050);
    CHECK(e.take_sounds().empty());
    // player ship sounds "name.sfx" (0x50f6e0) exist as sounds/stereo/name.scm (0x441fa4/0x442063), e.g. the alert sound
    CHECK(e.play_sound("redalrt1.sfx") && e.play_sound("YELALRT1.SFX"));
    CHECK(!e.play_sound("redalrt1"));        // without extension only sounds/…/*.acm: does not exist
    v = e.take_sounds();
    CHECK(v.size() == 2 && v[0].pcm && v[0].pcm->samples.size() > 1000);
}

TEST("Engine: click on NEW GAME in the main menu calls the script procedure and closes the menu") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("main.int");
    uint32_t t = run_to_menu(e);
    for (uint32_t end = t + 500; t <= end; t += 20) e.update(t);
    const size_t before = e.log().size();
    e.mouse_button(500, 112, true);    // first button (y = 101..127)
    e.mouse_button(500, 112, false);
    for (uint32_t end = t + 3000; t <= end; t += 20) e.update(t);
    bool loading = false;
    for (size_t i = before; i < e.log().size(); ++i) if (e.log()[i].find("Loading saved game") != std::string::npos) loading = true;
    CHECK(loading);
}

TEST("Engine: main menu QUIT + confirm ends the game") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("main.int");
    uint32_t t = run_to_menu(e);
    for (uint32_t end = t + 500; t <= end; t += 20) e.update(t);
    e.mouse_button(500, 330, true); e.mouse_button(500, 330, false);   // eighth button: QUIT
    e.mouse_button(200, 330, true); e.mouse_button(200, 330, false);   // CONFIRM
    for (uint32_t end = t + 3000; t <= end; t += 20) e.update(t);
    CHECK(e.quit_requested());
}

TEST("Engine: lift door (ExitMission) calls the callback and opens the menu of the mission (only with game data)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto shown = [&](const std::string& s) { for (const auto& l : e.log()) if (l.find(s) != std::string::npos) return true; return false; };
    run(1000); e.key(44); click_option(e, 0); run(500); e.key(44);   // space bar ends the briefing film, click chooses Oberth, space bar skips M01IN001
    for (int i = 0; i < 80 && !shown("Ansicht:"); ++i) { run(700); e.debug_cmd("pick"); }
    run(2000);
    e.debug_cmd("k:view TurboLift");
    run(200);
    e.mouse_move(280, 300); e.mouse_button(280, 300, true); e.mouse_button(280, 300, false);
    run(1000);
    CHECK(shown("mainmenu(set 1)"));
    CHECK(e.menu_active());
    e.mouse_move(500, 140); e.mouse_button(500, 140, true); e.mouse_button(500, 140, false);   // WEITER
    run(500);
    CHECK(!e.menu_active());
}

TEST("Engine: ESC in flight opens the mission menu, ESC in the menu resumes the mission (only with game data)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto shown = [&](const std::string& s) { for (const auto& l : e.log()) if (l.find(s) != std::string::npos) return true; return false; };
    run(1000); e.key(44); click_option(e, 0); run(500); e.key(44);   // space bar ends the briefing film, click chooses Oberth, space bar skips M01IN001
    for (int i = 0; i < 80 && !shown("Ansicht:"); ++i) { run(700); e.debug_cmd("pick"); }
    run(2000);
    sfa::engine::InputEvent esc{}; esc.scancode = 41; esc.keycode = 27;
    e.key_event(esc, true); e.key_event(esc, false);
    run(500);
    CHECK(e.menu_active());
    e.key_event(esc, true); e.key_event(esc, false);   // menu 0 → menu 10 → result 4 (resume)
    run(500);
    CHECK(!e.menu_active());
}

TEST("Engine: RESTART in the mission menu (C) starts the mission anew with the briefing (only with game data)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto shown = [&](const std::string& s) { for (const auto& l : e.log()) if (l.find(s) != std::string::npos) return true; return false; };
    run(1000); e.key(44); click_option(e, 0); run(500); e.key(44);   // space bar ends the briefing film, click chooses Oberth, space bar skips M01IN001
    for (int i = 0; i < 80 && !shown("Ansicht:"); ++i) { run(700); e.debug_cmd("pick"); }
    run(2000);
    sfa::engine::InputEvent esc{}; esc.scancode = 41; esc.keycode = 27;
    e.key_event(esc, true); e.key_event(esc, false);
    run(500);
    e.mouse_move(500, 175); e.mouse_button(500, 175, true); e.mouse_button(500, 175, false);   // third button: RESTART
    run(300);
    const size_t before = e.log().size();
    sfa::engine::InputEvent c{}; c.scancode = 6; c.keycode = 'c';
    e.key_event(c, true); e.key_event(c, false);
    run(3000);
    CHECK(!e.menu_active());
    bool briefing = false;
    for (size_t i = before; i < e.log().size(); ++i) if (e.log()[i].find("display(briefing.gfx)") != std::string::npos) briefing = true;
    CHECK(briefing);
}

TEST("Engine: QUIT in the mission menu confirmed, calls returnMain and closes the menu (only with game data)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto shown = [&](const std::string& s) { for (const auto& l : e.log()) if (l.find(s) != std::string::npos) return true; return false; };
    run(1000); e.key(44); click_option(e, 0); run(500); e.key(44);   // space bar ends the briefing film, click chooses Oberth, space bar skips M01IN001
    for (int i = 0; i < 80 && !shown("Ansicht:"); ++i) { run(700); e.debug_cmd("pick"); }
    run(2000);
    sfa::engine::InputEvent esc{}; esc.scancode = 41; esc.keycode = 27;
    e.key_event(esc, true); e.key_event(esc, false);
    run(500);
    e.mouse_move(500, 210); e.mouse_button(500, 210, true); e.mouse_button(500, 210, false);   // fourth button: QUIT (menu 18)
    run(300);
    e.mouse_move(200, 330); e.mouse_button(200, 330, true); e.mouse_button(200, 330, false);   // CONFIRM
    run(2000);
    CHECK(!e.menu_active());
    CHECK(shown("returnMain"));
}

TEST("Engine: saveexports and read save and restore export variables") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_engine_save_test").string();
    fs::remove_all(dir);
    {
        sfa::engine::Engine e("gamefiles/cd1-data");
        e.set_save_dir(dir);
        e.set_export("score", 42);
        CHECK(e.save_exports(7));
    }
    sfa::engine::Engine e2("gamefiles/cd1-data");
    e2.set_save_dir(dir);
    CHECK(e2.load_exports(7));
    CHECK(e2.export_value("score") == 42);
    fs::remove_all(dir);
}

TEST("PAL: picture conversion 0x406810 hits the colours of the choice picture in the original (TASTATUR, only with game data)") {
    if (!exists("gamefiles/cd1-data/GFX/OPTSELCT.PCX")) throw test::Skipped{"no game data"};
    const GamePalette g = derive_palette_tables(read_pcx(read_file("gamefiles/cd1-data/GFX/MAIN.PCX")).palette);
    const Indexed sel = read_pcx(read_file("gamefiles/cd1-data/GFX/OPTSELCT.PCX"));
    const auto map = palette_remap(sel.palette, g.tables);
    CHECK(map[0] == 0);
    // pixel → index; the palette colours of these indices are to be seen in the original picture t04 at (58 + x, 102 + y) (equal after RGB565)
    const int s[][3] = {{237, 1, 121}, {239, 1, 125}, {239, 10, 117}, {100, 0, 126}, {0, 0, 113}};
    for (const auto& e : s) CHECK(map[sel.pixels[size_t(e[1] * sel.width + e[0])]] == e[2]);
}

TEST("Texture mapping 0x590660: planar, cylinder (0x590f00), sphere (0x590fa0) and seam per vertex") {
    sfa::formats::Lwo m;
    m.points = {{0, 0, 1}, {-1, 0, 0}, {0, 0, -1}, {0, 1, 0}, {2, 3, 4}};
    sfa::formats::Surface s;
    s.tflags = 2;                       // Y axis
    s.tsize = {4, 2, 8};
    std::vector<std::array<float, 2>> uv;
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    s.ctex = "Planar Image Map";
    sfa::formats::LwoPoly p{{4}, 0};
    CHECK(sfa::render::polygon_uv(s, m, p, uv));
    CHECK(near(uv[0][0], 2.f / 4 + 0.5f) && near(uv[0][1], 0.5f - 4.f / 8));   // Y axis: u = x/sx, v = 0.5 − z/sz (0x590a55)
    s.ctex = "Cylindrical Image Map";
    p.verts = {0}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 1.f) && near(uv[0][1], 0.5f));          // a = 0, c = 1: angle 0
    p.verts = {1}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 1.25f));                               // a = −x = 1 > 0, c = 0: −π/2 → 1 + 1/4
    p.verts = {2}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 0.5f));                                // c < 0: π − atan
    p.verts = {3}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][1], 0.0f));                                // v = 0,5 − y/sy
    p.verts = {0, 1}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 1.f) && near(uv[1][0], 1.25f));    // no seam
    m.points.push_back({-0.2f, 0, -1});   // u ≈ 0.47: next to 1.25 the seam (0x590d40): the large vertex reduced by 1
    p.verts = {1, 5}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 0.25f) && uv[1][0] < 0.5f);
    s.ctex = "Spherical Image Map";
    p.verts = {3}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 0.5f) && near(uv[0][1], 0.f));        // pole: heading π, latitude +π/2
    p.verts = {0}; CHECK(sfa::render::polygon_uv(s, m, p, uv)); CHECK(near(uv[0][0], 1.f) && near(uv[0][1], 0.5f));
    s.ctex = "";
    CHECK(!sfa::render::polygon_uv(s, m, p, uv));
}

TEST("Engine: MISSIONS → create mission → menu 19 → teams → CONTINUE starts m30x.int with the team lists (only with game data)") {
    if (!exists("gamefiles/cd1-data/SCRIPTS/M30X.INT")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("main.int");
    uint32_t t = run_to_menu(e);
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t <= end; t += 20) e.update(t); };
    auto click = [&](int x, int y) { e.mouse_button(x, y, true); e.mouse_button(x, y, false); run(200); };
    auto count_log = [](const sfa::engine::Engine& en, const char* needle) {
        int n = 0;
        for (const auto& l : en.log()) if (l.find(needle) != std::string::npos) ++n;
        return n;
    };
    run(500);
    click(520, 178);   // MISSIONEN
    click(100, 102);   // line "create mission"
    click(330, 335);   // LOAD → menu 19 instead of load (0x44a9f0)
    const auto* m = e.debug_menu();
    CHECK(m && m->current() == 19);
    if (!m) return;
    const auto& pool = m->cm_list(2).items;
    CHECK(pool.size() == 29);                                   // 29 lines in CSHIP.INT
    CHECK(!pool.empty() && pool[0].name == "Klingon Supercruiser");   // class name from ALIAS.TXT (original picture)
    CHECK(m->cm_list(2).rows == 16);                            // (207 + 1) / 13
    click(300, 160);   // stock line 3
    click(170, 216);   // add 1
    click(300, 199);   // stock line 6
    click(170, 336);   // add 2
    click(340, 377);   // CONTINUE: choose own ship
    click(100, 121);   // team 1, line 0
    click(340, 377);   // WEITER: start the mission
    run(2000);
    CHECK(count_log(e, "Team1Handle 0 Team2Handle 1") == 1);
    CHECK(count_log(e, "Setting current mission to 30") == 1);
    // log without voice ('empty'): window open, the scene runs all the same (own loop 0x432d0d instead of 0x40b6b0) – ship approaches
    for (int k = 0; k < 60 && e.logbook_camera() < 0; ++k) run(500);
    CHECK(e.logbook_camera() >= 0 && e.dialog_active() && e.player() >= 0);
    if (e.player() < 0) return;
    const double z0 = e.ships()[size_t(e.player())].flight.pos[2];
    run(3000);
    CHECK(e.dialog_active() && e.ships()[size_t(e.player())].flight.pos[2] > z0 + 100.0);
}

TEST("Engine: sound – sounddelete and simstop stop the sound of the slot (0x424370, 0x424340), other slots keep playing (only with game data)") {
    if (!exists("gamefiles/cd1-data/SOUNDS/STEREO/SNSONG2.SCM")) throw test::Skipped{"no game data"};
    sfa::engine::Engine e("gamefiles/cd1-data");
    const int a = e.debug_soundplay("snsong2.sfx"), b = e.debug_soundplay("snangry.sfx");
    CHECK(a == 0 && b == 1);
    auto v = e.take_sounds();
    CHECK(v.size() == 2 && v[0].name.rfind("slot0:", 0) == 0 && v[1].name.rfind("slot1:", 0) == 0);
    CHECK(e.take_sound_cuts().empty());
    e.debug_sounddelete(a);
    CHECK((e.take_sound_cuts() == std::vector<std::string>{"slot0"}));   // only slot 0 stopped
    e.debug_sounddelete(a);
    CHECK(e.take_sound_cuts().empty());                                  // cross check: free slot, nothing to stop
    CHECK(e.debug_soundplay("snsong2.sfx") == 0);                        // slot free again
    e.debug_sounddelete(0);
    CHECK(e.take_sounds().empty());                                      // still queued: discarded with it
    e.debug_sim_start(); e.take_sounds(); e.take_sound_cuts();
    e.debug_sim_stop();
    const auto cuts = e.take_sound_cuts();
    CHECK(std::count(cuts.begin(), cuts.end(), "slot1") == 1);          // simstop: all occupied slots (plus the voice channel 0x53f1f0)
    CHECK(std::count(cuts.begin(), cuts.end(), "slot0") == 0);          // cross check: not the free slots
    CHECK(e.debug_soundplay("snangry.sfx") == 0);                        // all slots free
}

#include "data/shipdef.hpp"
#include "game/shipmodel.hpp"

#include <strings.h>

TEST("u/v from the file points (loader 0x590660): Scale 0x57ce10 of the space base FSTA (3.0) does not change the texture coordinates") {
    namespace fs = std::filesystem;
    const fs::path root = "gamefiles/cd1-data";
    if (!fs::exists(root / "SHIPS/FSTA/HIGH/OBJ/STAT.LWO")) SKIP("no game data");
    auto read = [&](const std::string& rel) {
        fs::path p = root;
        for (size_t a = 0, b; a < rel.size(); a = b + 1) {   // resolve path parts case insensitively
            b = rel.find('/', a);
            if (b == std::string::npos) b = rel.size();
            std::string part = rel.substr(a, b - a), hit;
            if (!fs::is_directory(p)) return std::vector<uint8_t>{};
            for (const auto& e : fs::directory_iterator(p))
                if (strcasecmp(e.path().filename().string().c_str(), part.c_str()) == 0) hit = e.path().filename().string();
            if (hit.empty()) return std::vector<uint8_t>{};
            p /= hit;
        }
        return read_file(p.string());
    };
    sfa::data::ShipDef def;
    def.id = "FSTA";
    Lwo m = sfa::game::build_ship_model(def, read);
    const Lwo raw = read_lwo(read_file((root / "SHIPS/FSTA/HIGH/OBJ/STAT.LWO").string()));
    sfa::game::scale_model(m, 3.0f);
    CHECK(m.polys.size() == raw.polys.size() && m.surfaces.size() == raw.surfaces.size());
    if (m.polys.size() != raw.polys.size()) return;
    int textured = 0;
    double worst = 0, worst_scaled = 0;
    std::vector<std::array<float, 2>> a, b;
    for (size_t i = 0; i < m.polys.size(); ++i) {
        const auto& pl = m.polys[i];
        if (pl.surface < 0) continue;
        const Surface& s = m.surfaces[size_t(pl.surface)];
        if (!sfa::render::polygon_uv(s, m, pl, a) || !sfa::render::polygon_uv(s, raw, raw.polys[i], b)) continue;
        ++textured;
        for (size_t k = 0; k < a.size(); ++k) worst = std::max({worst, double(std::fabs(a[k][0] - b[k][0])), double(std::fabs(a[k][1] - b[k][1]))});
        Lwo plain = m;                              // cross check: without file points the scaled points apply, v repeats
        plain.uv_points.clear();
        if (sfa::render::polygon_uv(s, plain, pl, a))
            for (size_t k = 0; k < a.size(); ++k) worst_scaled = std::max(worst_scaled, double(std::fabs(a[k][1] - b[k][1])));
    }
    CHECK(textured > 50);
    CHECK(worst < 1e-5);
    CHECK(worst_scaled > 0.5);
}

TEST("scale_indexed (0x5476c0): nearest neighbour with step (s << 16) / d, same size = copy") {
    using namespace sfa::formats;
    Indexed img;
    img.width = 3; img.height = 2;
    img.pixels = {1, 2, 3, 4, 5, 6};
    const Indexed same = scale_indexed(img, 3, 2);
    CHECK(same.pixels == img.pixels);
    const Indexed up = scale_indexed(img, 5, 3);   // x step 0x9999: 0,0,1,1,2; y step 0xaaaa: 0,0,1
    CHECK(up.width == 5 && up.height == 3);
    CHECK((up.pixels == std::vector<uint8_t>{1, 1, 2, 2, 3, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6}));
    const Indexed down = scale_indexed(img, 2, 1); // x step 0x18000: 0, 1
    CHECK((down.pixels == std::vector<uint8_t>{1, 2}));
}
