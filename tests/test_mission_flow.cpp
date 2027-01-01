// Game flow through the original scripts: CONTROL.INT → G01X.INT (academy, ground menu) → M01X.INT (mission) → debriefing → back into the ground menu
#include "engine/script_ops.hpp"
#include "render/scene.hpp"
#include "engine/engine.hpp"
#include "game/damage.hpp"
#include "engine/handle.hpp"
#include "data/starsystem.hpp"
#include "formats/image.hpp"
#include "game/attack_points.hpp"
#include "game/orbit.hpp"
#include "game/warp_plan.hpp"
#include "test.hpp"

#include <cstring>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

using sfa::engine::Engine;

// left click on option index of the choice window (the window does not evaluate keys, 0x408e46)
static void click_option(Engine& e, int index) {
    int x = 0, y = 0;
    if (!e.dialog_option_point(index, x, y)) return;
    e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
}

static int count(const Engine& e, const char* needle) {
    int n = 0;
    for (const auto& l : e.log()) if (l.find(needle) != std::string::npos) ++n;
    return n;
}

TEST("Flow: control script → ground menu → mission 1 → debriefing → ground menu (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    CHECK(count(e, "Setting current mission to -1") == 1);   // setspacemissionnum(-1): "G01" is in CDLIST.LST → branch with address instead of "CD missing"
    CHECK(count(e, "essage") == 1);                      // message or film message (g01ca007)
    e.key(44);                                              // space bar (SDL scancode 44): skip the address
    run(400);
    CHECK(count(e, "mainmenu(set 2)") == 1);                // ground menu
    e.mouse_move(520, 273);                                 // button CONTINUE
    e.mouse_button(520, 273, true, 1);
    e.mouse_button(520, 273, false, 1);
    run(800);
    CHECK(count(e, "Setting current mission to 1") == 1);   // G01X spawns M01X; the control script stays halted (spawn waits for exit)
    CHECK(count(e, "m01x.int:doBriefing") >= 1);
    CHECK(count(e, "g01x.int:start op_history") == 1);
    e.key(44); click_option(e, 0);                                              // briefing: ship choice
    run(1500);
    e.key(44);                                              // skip film M01IN001: the mission begins (ships, sector)
    run(5000);
    e.key(41); run(1000);                                   // captain's log (docaptainslog): ESC ends the scene (0x432d12), fades 250 + 700 ms
    CHECK(e.logbook_camera() < 0);
    CHECK(e.debug_call("m01x.int", "debriefing"));
    run(200);
    e.key(44); click_option(e, 0);                                              // "continue" after the score announcement
    run(600);
    CHECK(count(e, "endDeBriefing") >= 1);
    CHECK(count(e, "g01x.int:start op_history") == 2);                 // M01X and G01X have called exit: the control script spawns the node again
    CHECK(count(e, "mainmenu(set 2)") == 2);                // back in the ground menu
}

TEST("Ground menu: SAVE GAME calls the save callback [0x5fa28c] of the script (myGroundDoSave2 sets afterGrndMove = 1, then saveexports; 0x448f02) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_ground_save_test").string();
    fs::remove_all(dir);
    {
        Engine e("gamefiles/cd1-data");
        e.set_save_dir(dir);
        e.start("control.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        auto press = [&](int scancode, int keycode) { sfa::engine::InputEvent k{}; k.scancode = scancode; k.keycode = keycode; e.key_event(k, true); e.key_event(k, false); };
        run(400); e.key(44); run(400);
        CHECK(count(e, "mainmenu(set 2)") == 1);
        e.set_export("afterGrndMove", 0);                                                                   // cross check: only the script sets it again
        e.mouse_move(520, 210); e.mouse_button(520, 210, true, 1); e.mouse_button(520, 210, false, 1);   // field 2, slot 3: SAVE GAME
        run(200);
        CHECK(e.debug_menu() && e.debug_menu()->current() == 3);
        e.mouse_move(100, 105); e.mouse_button(100, 105, true, 1); e.mouse_button(100, 105, false, 1);   // choose first line (a click does not open the input)
        press(40, 0x0d); press(23, 't'); press(40, 0x0d);                                                  // Enter, Name "t", Enter
        run(200);
        CHECK(fs::exists(fs::path(dir) / "saveg00.sav"));
        CHECK(e.export_value("afterGrndMove") == 1);                                                        // set through the script only
        CHECK(e.debug_menu() && e.debug_menu()->current() == 3);                                            // the menu stays open
    }
    Engine e2("gamefiles/cd1-data");
    e2.set_save_dir(dir);
    CHECK(e2.load_exports(0));
    CHECK(e2.export_value("afterGrndMove") == 1);                                                           // is in the save game
    fs::remove_all(dir);
}

TEST("Save menu: overwrite query only if saveg%02d.sav exists, not by the index (0x448e36–0x448e4f) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_overwrite_test").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    sfa::engine::SlotNames names;
    names[0] = "with"; names[1] = "without";
    CHECK(sfa::engine::SaveStore(dir).save_index(names));
    { std::ofstream f(sfa::engine::SaveStore(dir).slot_path(0), std::ios::binary); f << "x"; }    // only slot 0 has a file
    Engine e("gamefiles/cd1-data");
    e.set_save_dir(dir);
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto press = [&](int scancode, int keycode) { sfa::engine::InputEvent k{}; k.scancode = scancode; k.keycode = keycode; e.key_event(k, true); e.key_event(k, false); };
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true, 1); e.mouse_button(x, y, false, 1); };
    run(400); e.key(44); run(400);
    click(520, 210); run(200);
    CHECK(e.debug_menu() && e.debug_menu()->current() == 3);
    if (!e.debug_menu()) return;
    click(100, 105); press(40, 0x0d); press(40, 0x0d);                                                 // slot 0: file there
    CHECK(e.debug_menu()->confirm_mode() == 1);
    press(17, 'n');                                                                                     // cancel
    CHECK(e.debug_menu()->confirm_mode() == 0);
    click(100, 99 + 254 / e.debug_menu()->list_rows() + 2); press(40, 0x0d); press(40, 0x0d);                                   // slot 1: only in the index
    CHECK(e.debug_menu()->confirm_mode() == 0);
    CHECK(e.debug_menu()->message() == sfa::engine::MainMenu::MsgSaved);
    fs::remove_all(dir);
}

TEST("Start: main.int plays Dolby, claim and intro as a dialog tree (nodes next, next1), keys skip, then main menu (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g00/g00dlbtk.mve")) SKIP("no intro films");
    Engine e("gamefiles/cd1-data");
    e.start("main.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1000);
    CHECK(count(e, "mainmenu(") == 0);                      // the first film runs (checkcd g00 = 1)
    auto films = [&] { int n = 0; for (const auto& sp : e.take_sounds()) n += sp.name.rfind("film:", 0) == 0; return n; };
    CHECK(films() == 1 && e.film_cuts() == 0);              // sound track of the Dolby film queued
    CHECK(e.sounds_paused());                               // dialog loop 0x4079b0 (sayrun): running sounds and music stand (0x407a1b → 0x531230)
    e.key(44); run(100);
    CHECK(count(e, "node next") == 1);                    // Dolby skipped → claim
    CHECK(e.film_cuts() == 1 && films() == 1);              // sound of the skipped film discarded, claim with its own sound track
    e.key(44); run(100);
    CHECK(count(e, "node next1") == 1);                   // claim skipped → intro
    e.key(44); run(4500);                                   // intro skipped → picture intro.gfx, after 3 s the menu
    CHECK(count(e, "mainmenu(set 0)") == 1);
    CHECK(!e.sounds_paused());                              // end of dialog: sounds keep running (0x407b50 → 0x531270)
}

TEST("Pointer: not drawn during a film, in the menu it is (original under Wine: intro films and OPENING without pointer; only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g00/g00dlbtk.mve")) SKIP("no intro films");
    Engine e("gamefiles/cd1-data");
    e.start("main.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    e.mouse_move(320, 240); run(1000);                      // Dolby film runs
    const auto a = e.frame(); e.mouse_move(100, 100); const auto b = e.frame();
    CHECK(a.data == b.data);                                // pointer position does not change the picture
    for (int i = 0; i < 3; ++i) { e.key(44); run(100); }
    run(4500);
    CHECK(count(e, "mainmenu(set 0)") == 1);
    const auto c = e.frame(); e.mouse_move(320, 240); const auto d = e.frame();
    CHECK(c.data != d.data);                                // the pointer is there in the menu
}

TEST("Crew menu: value with appended % as 0x4499be (Wine menu4: \"85%\" reaches to x 328; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(400);
    CHECK(count(e, "mainmenu(set 2)") == 1);
    e.mouse_move(520, 145); e.mouse_button(520, 145, true, 1); e.mouse_button(520, 145, false, 1); run(300);   // CREW
    CHECK(e.debug_menu() && e.debug_menu()->current() == 4);
    const auto f = e.frame();
    int hi = -1;
    for (int y = 126; y < 140; ++y) for (int x = 285; x < 400; ++x) {
        const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (std::max({p[0], p[1], p[2]}) > 100) hi = std::max(hi, x);
    }
    CHECK(hi == 328);                                       // without "%": 311
}

TEST("Briefing M01: ship choice only after the film, click and digit ineffective during the film, space bar ends it (0x408763, Wine 2026-11-17; only with game data and film)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m01/M01IN100.MVE")) SKIP("no film m01");
    Engine e("gamefiles/cd1-data");
    e.debug_set_subtitles(true);
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto subtitle = [&] {   // light lettering below the film picture
        const auto f = e.frame();
        int n = 0;
        for (int y = 425; y < 480; ++y) for (int x = 100; x < 540; ++x) n += f.data[(size_t(y) * 640 + size_t(x)) * 4] > 200;
        return n;
    };
    auto blue = [&] {   // upper edge of the choice window (170, 320), 300 wide: frame dlg3x3 is blue
        const auto f = e.frame();
        int n = 0;
        for (int x = 186; x < 454; ++x) { const uint8_t* p = &f.data[(size_t(324) * 640 + size_t(x)) * 4]; n += p[2] > 80 && p[2] > p[0] + 60 && p[2] > p[1] + 60; }
        return n;
    };
    run(3000);
    CHECK(count(e, "film: M01IN100.MVE") == 1);
    CHECK(blue() < 10);                                     // film runs, no window (Wine s06–s20)
    e.mouse_move(320, 335); e.mouse_button(320, 335, true); e.mouse_button(320, 335, false); run(500);
    e.key(30); run(500);
    CHECK(count(e, "dialog: chose") == 0);                // click and key 1 choose nothing during the film (Wine c1)
    CHECK(e.film_cuts() == 0);
    e.key(44); run(500);                                    // space bar (0x407600: 0x20) stops the film, the window appears (Wine c2)
    CHECK(e.film_cuts() == 1);
    CHECK(blue() > 200);
    CHECK(subtitle() > 100);                                // the last subtitle stays below the window (Wine a1)
    {   // lines of the .gve end with ' ', the original centres with the blank: lettering left of the centre by half a blank width
        const auto f = e.frame();
        int lo = 640, hi = -1;
        for (int y = 425; y < 480; ++y) for (int x = 0; x < 640; ++x) if (f.data[(size_t(y) * 640 + size_t(x)) * 4] > 200) { lo = std::min(lo, x); hi = std::max(hi, x); }
        CHECK(hi > lo);
        CHECK(lo + hi <= 634);                           // here 197 … 435, without blank 199 … 437 (Wine menu3, 61 s: 152 … 480 instead of 155 … 483)
    }
    e.key(30); e.key(40); e.key(81); run(300);              // key 1, enter, arrow down: the window evaluates mouse events only (0x408e46; Wine 2026-11-17)
    CHECK(count(e, "dialog: chose") == 0);
    int x = 0, y = 0;
    CHECK(e.dialog_option_point(0, x, y));
    e.mouse_button(x, y, true, 2); e.mouse_button(x, y, false, 2); run(300);   // right button gives no 0x100 (Wine)
    CHECK(count(e, "dialog: chose") == 0);
    e.mouse_button(x, y, true); run(100);
    CHECK(count(e, "dialog: chose") == 0);                // the choice happens only on release (Wine: 0x100 after mouseup)
    e.mouse_button(x, y, false); run(300);
    CHECK(count(e, "dialog: chose") == 1);
}

TEST("Story: node 1 plays the film message g01ca007 with subtitles, only space bar/ESC skip it (only with game data and film)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g01/g01ca007.mve")) SKIP("no film g01");
    Engine e("gamefiles/cd1-data");
    e.debug_set_subtitles(true);                            // the default of the original is \"subtitles off\" ([0x5ba464] = 2); switched on here
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(14000);                                             // frame ~210: "given by the simulator," (.gve: frame 203)
    CHECK(count(e, "film message") == 1 && count(e, "mainmenu(set 2)") == 0);   // film runs, the ground menu waits
    const auto f = e.frame();
    int bright = 0;
    for (int y = 425; y < 480; ++y) for (int x = 100; x < 540; ++x) if (f.data[(size_t(y) * 640 + size_t(x)) * 4] > 200) ++bright;
    CHECK(bright > 100);                                    // subtitle below the picture (film 640x360 at y 60)
    int top = 480, bottom = 0;
    for (int y = 400; y < 480; ++y) for (int x = 0; x < 640; ++x) if (f.data[(size_t(y) * 640 + size_t(x)) * 4] > 200) { top = std::min(top, y); bottom = y; }
    CHECK(top > 420 && std::abs((top + bottom) / 2 - 450) <= 6);   // 0x451280: centred in the strip 420–480 below the film (field position (60 − H) / 2 + 420)
    e.key(30); e.mouse_button(320, 240, true); e.mouse_button(320, 240, false); run(600);
    CHECK(count(e, "mainmenu(set 2)") == 0);                // key 1 and click do not abort the film (0x4086ce: only 0x407600, film type 2 without mouse)
    e.key(44); run(600);
    CHECK(count(e, "mainmenu(set 2)") == 1);                // skipped → ground menu
}

TEST("Story: G02 – cast variant by the chosen player line (G02CA005 → G02WE005.005), saygoto jumps into the tree (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/G02X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g02/G02WE005.005")) SKIP("no films g02");
    Engine e("gamefiles/cd1-data");
    e.start("g02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    CHECK(e.debug_call("g02x.int", "doMainDialogG02"));
    run(100);
    for (int i = 0; i < 40 && count(e, "film: G02WE003.MVE") == 0; ++i) { e.key(44); run(200); }   // skip the scene (nodes g1 … g14 run by themselves, keys skip the films)
    CHECK(count(e, "film: G02WE003.MVE") == 1);
    e.key(44); click_option(e, 2); run(300);                                    // third option: "Corin, that goes too far" (G02CA005) → node corin
    CHECK(count(e, "film: G02WE005.005") == 1);             // variant .005 instead of .mve
    e.key(44); click_option(e, 0); run(300);                                    // first option: G02CA015 → node bad_boy
    CHECK(count(e, "film: G02WE006.015") == 1);
}

TEST("Message without film and sound (mmsaymessage): window waits for a key, with saymsgtimeout it ends after the time (0x40b6b0)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAIN.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    e.say_message(nullptr, "Chekov", "Testtext", "DLGCH000");   // DLGCH000 has neither film nor sound on the CDs
    CHECK(e.dialog_active());
    CHECK(!e.sounds_paused());               // cross check: the wait loop 0x40b7cd does not call 0x531230, sounds keep running
    CHECK(count(e, "message (Chekov): Testtext") == 1);
    run(10000);
    CHECK(e.dialog_active());                // no timeout set: waits
    e.key(57); e.key(30); e.key(40); run(40);
    CHECK(e.dialog_active());                // other keys do not close (0x40b7cd → 0x40b610 → 0x407600: only 0x20/0x1b)
    e.key(44); run(40);
    CHECK(!e.dialog_active());               // space bar closes
    e.set_msg_timeout(2);
    e.say_message(nullptr, "Chekov", "Testtext", "DLGCH000");
    run(1500);
    CHECK(e.dialog_active());
    run(700);
    CHECK(!e.dialog_active());               // closed by itself after 2 s
}

TEST("Direct start mNNx.int makes up for setspacemissionnum of the ground script: M22 speaks m13coxx3 from sounds/m22 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd-movies/sounds/m22/m13coxx3.acm")) SKIP("no voice files");
    Engine e("gamefiles/cd1-data");
    e.start("m22x.int");
    uint32_t busy = 0;
    CHECK(e.play_speech("m13coxx3", busy));
}

TEST("Mission sound from the folder of the running mission (0x44ce94 → 0x444140 sounds\\m%02d), not by the start of the name: M19 speaks m27co005 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd-movies/sounds/m19/M27CO005.acm")) SKIP("no voice files");
    Engine e("gamefiles/cd1-data");
    uint32_t busy = 0;
    e.debug_set_space_mission(19);
    CHECK(e.play_speech("m27co005", busy));       // is only in sounds/m19 (no sounds/m27 on the CDs)
    CHECK(e.play_speech("m10na011", busy));
    e.debug_set_space_mission(1);
    CHECK(!e.play_speech("m19ca003", busy));      // other mission: not in the copied set
}

TEST("SPEECH off (bit 4 of [0x5ba464], 0x53ed5e): no sound, assignment by file size, message window does not end with the sound") {
    if (!std::filesystem::exists("gamefiles/cd-movies/sounds/m01/m01ca001.acm")) SKIP("no voice files");
    Engine e("gamefiles/cd1-data");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    uint32_t busy = 0;
    CHECK(e.play_speech("m01ca001", busy));
    const uint32_t on_ms = busy;                                     // length of the sound
    e.debug_set_speech(false);
    CHECK(e.play_speech("m01ca001", busy));
    CHECK(busy == 18760u * 1000u / 44100u);                          // 0x53efa3–0x53efbe: file size · 1000 / 44100
    CHECK(busy != on_ms);
    CHECK(!e.play_speech("DLGCH000", busy) && busy == 2000);          // without file 2000 ms (0x53f024)
    e.debug_set_subtitles(true);
    e.say_message(nullptr, "Kirk", "Testtext", "m01ca001");
    run(on_ms + 3000);
    CHECK(e.dialog_active());                                        // 0x409d6d: no handle, end only by space bar/ESC (0x40b610 → 0x407600)
    e.key(41); run(40);
    CHECK(!e.dialog_active());
    e.debug_set_speech(true);
    e.say_message(nullptr, "Kirk", "Testtext", "m01ca001");
    run(on_ms + 200);
    CHECK(!e.dialog_active());                                       // with speech the window ends with the sound
}

TEST("say_message with voice \"empty\" does not try to load a sound; console warp keeps names of several words (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M06X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.debug_set_speech(true);
    e.say_message(nullptr, "Game", "Kein Ziel", "empty");
    CHECK(e.dialog_active());
    CHECK(std::none_of(e.log().begin(), e.log().end(), [](const std::string& l) { return l.find("sound not found: empty") != std::string::npos; }));
    e.key(41);
    e.update(20);
    CHECK(!e.dialog_active());

    Engine m6("gamefiles/cd1-data");
    m6.start("m06x.int");
    uint32_t t = 0;
    for (int i = 0; i < 40 && m6.ships().empty(); ++i) {
        t += 200;
        m6.update(t);
        m6.mouse_move(320, 338); m6.mouse_button(320, 338, true, 1); m6.mouse_button(320, 338, false, 1);
        m6.key(44);
    }
    m6.console_command("warp Alpha CN625");
    m6.console_command("pos");
    CHECK(std::any_of(m6.log().begin(), m6.log().end(), [](const std::string& l) { return l.find("warp target 'Alpha CN625'") != std::string::npos; }));
}

TEST("Mission 2: loadship2 loads hidden ships (0x400000), shipaddobjective creates the mission objectives (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(8000);   // skip the briefing film, start up to the bridge
    bool hidden = false;
    for (const auto& sh : e.ships()) if (sh.hidden) hidden = true;
    CHECK(hidden);           // Deirdre's Folly / Hecate Probe: loadship2(…, 4194304)
    CHECK(e.player() >= 0);
    if (e.player() >= 0) {
        const auto& ob = e.ships()[size_t(e.player())].objectives;
        CHECK(ob.size() == 7);
        if (ob.size() == 7) { CHECK(ob[0].visible && !ob[1].visible); CHECK(ob[0].text.find("Huron") != std::string::npos); }
        for (const auto& o : ob) CHECK(o.state == 1);   // new entry: state 1 (0x40499f/0x404ab2)
    }
}

TEST("Mission 2: log ties the player ship, warp to Huron fulfils objective 1 and shows objective 2 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);     // skip the briefing film
    CHECK(count(e, "log:") == 1);           // docaptainslog from GlobalFirstEvent
    CHECK(e.player() >= 0 && e.ships()[size_t(e.player())].name == "USS Banting");
    e.key(57); run(2000);    // click the logbook away
    e.debug_cmd("con warp Huron");
    // warp sequence 0x53f790 … 0x540010 (750 ms + TurnToClear + 3000 ms + 1000 ms + approach RWarpIn2), after that radio message as dialog node with sound (M02RO019 etc.): 0x408640 is modal
    auto in_huron = [&] { const auto& sy = e.ships()[size_t(e.player())].system; return sy == "huron" || sy == "Huron"; };
    for (int i = 0; i < 600 && (e.dialog_active() || !in_huron() || e.debug_warp_running()); ++i) run(100);
    CHECK(e.ships()[size_t(e.player())].system == "huron" || e.ships()[size_t(e.player())].system == "Huron");   // ssBeginHuron ran: the player ship is in the system
    const auto& ob = e.ships()[size_t(e.player())].objectives;
    CHECK(ob.size() == 7);
    if (ob.size() == 7) { CHECK(ob[0].state == 2); CHECK(ob[1].visible); }
    bool fol = false;
    for (const auto& l : e.log()) if (l.find("ssBeginOnyx") != std::string::npos) fol = true;
    CHECK(!fol);             // the Khyzag warps later on its own – the Onyx system only begins when the view arrives there
    e.debug_cmd("con target Debris");
    e.trigger_action(115);   // send the probe (P): use handler "Probe" with the piece of debris
    run(100);
    CHECK(count(e, "hit right target") == 1);
    if (ob.size() == 7) CHECK(ob[1].state == 2);
}

TEST("Mission 6: regsolarsystem finds the system by the name of the .SYS (Alpha CN625 → alpha), not by digits in the procedure name (ssBeginAlpha_CN625); warp from the starbase arrives (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M06X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m06x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);
    e.key(57); run(2000);
    e.trigger_action(22);    // warp target sets ssBegins1022 (setwarpname 'Alpha CN625')
    auto sys = [&] { return e.ships()[size_t(e.player())].system; };
    for (int i = 0; i < 600 && (e.dialog_active() || sys() != "alpha" || e.debug_warp_running()); ++i) run(100);
    CHECK(sys() == "alpha");
}

static void pruefe_warpfilm(const char* script, const char* film, const char* ziel = nullptr) {
    for (bool skip_film : {false, true}) {
        Engine e("gamefiles/cd1-data");
        e.start(script);
        uint32_t film_start = 0, film_cut = 0, warpdown = 0;
        int arrivals = 0;
        for (uint32_t t = 0; t <= 60000; t += 20) {
            if (t == 300) e.key(44);
            if (t == 800) e.key(57);
            if (t == 2800) {
                if (ziel) e.debug_cmd(std::string("con warp ") + ziel);
                else e.trigger_action(22);
            }
            if (skip_film && film_start && t == film_start + 500) e.key(44);
            e.update(t);
            for (const auto& ch : e.take_sound_cuts())
                if (film_start && ch == "film") film_cut = t;
            for (const auto& sp : e.take_sounds()) {
                if (sp.name == std::string("film:") + film) film_start = t;
                if (sp.name == "warp" + std::to_string(e.player()) + ":warpdown") {
                    warpdown = t;
                    ++arrivals;
                    CHECK(film_start && film_cut && !e.sounds_paused());
                    if (!ziel) CHECK(e.space_switch());   // spacesetcolor follows in the entry handler on sayrun
                }
            }
            if (warpdown && !e.debug_warp_running()) break;
        }
        CHECK(arrivals == 1 && film_cut > film_start && warpdown >= film_cut);
        CHECK(skip_film ? film_cut == film_start + 500 : film_cut > film_start + 500);
        CHECK(!e.debug_warp_running());
    }
}

TEST("M06 sector entry: warpdown follows on M06RELIN and the entry handler, also when skipping") {
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m06/M06RELIN.MVE") ||
        !std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M06X.INT")) SKIP("no film or game data");
    pruefe_warpfilm("m06x.int", "m06relin");
}

TEST("M07 galactic barrier: warp arrival sound only after the end of the film or skipping") {
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m07/M07BARRI.MVE") ||
        !std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no film or game data");
    pruefe_warpfilm("m07x.int", "m07barri", "Omega 12-300");
}

TEST("M07 mission objectives: escort, survey after the warp and return after the scan of Rocky Omega") {
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m07/M07BARRI.MVE") ||
        !std::filesystem::exists("gamefiles/cd-movies/movies/m07/M07SC016.MVE") ||
        !std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no film or game data");
    Engine e("gamefiles/cd1-data");
    e.start("m07x.int");
    uint32_t t = 0;
    auto bis = [&](uint32_t ende) { for (; t < ende; t += 20) e.update(t); };
    bis(300); e.key(44);
    bis(800); e.key(57);
    bis(2800);
    CHECK(e.player() >= 0);
    const auto& ziele = e.ships()[size_t(e.player())].objectives;
    CHECK(ziele.size() == 3 && ziele[0].visible && !ziele[1].visible && !ziele[2].visible);
    e.debug_cmd("con warp Omega 12-300");
    bis(48000);
    CHECK(ziele.size() == 3 && !ziele[0].visible && ziele[1].visible && ziele[1].state == 1 && !ziele[2].visible);
    auto zeilen = e.debug_billboards();
    auto anzahl = [&](const char* name, int farbe) {
        return std::count_if(zeilen.begin(), zeilen.end(), [&](const auto& z) { return z.name == name && z.color == farbe; });
    };
    CHECK(anzahl("Line2", 8) == 1);
    e.debug_cmd("con target Rocky Omega");
    e.trigger_action(35);
    bis(110000);
    CHECK(ziele.size() == 3 && ziele[1].state == 2 && ziele[2].visible && ziele[2].state == 1);
    zeilen = e.debug_billboards();
    CHECK(anzahl("Line2", 2) == 1 && anzahl("Line3", 8) == 1);
}

TEST("Mission 18: PreWarp diverts from Gamma to Narayan; the target ship+0x460 applies only in warpThem (0x5401f0 → 0x540470), not at the start (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M18X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m18x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);
    auto me = [&]() -> const auto& { return e.ships()[size_t(e.player())]; };
    for (int i = 0; i < 100 && me().warp_name.empty(); ++i) { e.key(57); run(200); }
    CHECK(me().warp_name == "Gamma");
    e.trigger_action(22);    // warp target 'Gamma' from the log; s00PreWarp sets 'Narayan' and reports the warp failure
    auto sys = [&] { return e.ships()[size_t(e.player())].system; };
    CHECK(sys() == "s1022");   // regsolarsystem 'StarBase' → S1022.SYS "Starbase" (stricmp over all *.sys, 0x533500/0x5347e0)
    for (int i = 0; i < 600 && (e.dialog_active() || sys() == "s1022" || e.debug_warp_running()); ++i) run(100);
    CHECK(sys() == "narayan");
    CHECK(count(e, "doDeBriefing") == 0);
}

TEST("Mission 14: torpedo death runs via 0x526020 into the dying phase, also with a zone hit after the area damage, then message and death handler (s00PlayerDeath) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M14X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m14x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);
    for (int i = 0; i < 100 && count(e, "Bereitmachen") == 0; ++i) { e.key(57); run(200); }
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    int owner = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (e.ships()[i].name == "Ber'taa") owner = int(i);
    CHECK(owner >= 0);
    if (owner < 0) return;
    p->ai_goto.on = false; p->flight.vel = {0, 0, 0}; p->flight.target_vel = {0, 0, 0};
    // Hull Body (DeathCondition) such that the weakened area damage 0x52e840 is not enough, only the zone hit kills
    for (auto& r : p->power.res) { if (r.name.rfind("Shield", 0) == 0) r.online = false; if (r.dflags & sfa::game::kResDeath) r.health = 0.10f; }
    const auto pos = p->flight.pos;
    e.debug_add_torpedo(owner, {pos[0], pos[1] + 200, pos[2]}, {0, -10, 0});
    for (int i = 0; i < 80 && e.debug_torpedo_count() > 0; ++i) run(20);
    CHECK(e.debug_torpedo_count() == 0);
    run(3000);
    CHECK(count(e, "destroyed: USS Agincourt") == 1);
    CHECK(count(e, "s00PlayerDeath") == 1);
    // menuselection: Kirk lets you choose while IsInMagicDialog returns 0 – tokenize stores the number 0 for a missing part (0x4254bb;
    // comparison 2026-12-24: the port went to the debriefing at once)
    int x = 0, y = 0;
    for (int i = 0; i < 40 && !e.dialog_option_point(3, x, y); ++i) { e.key(44); run(300); }
    CHECK(e.dialog_option_point(3, x, y));
    CHECK(!e.dialog_option_point(4, x, y));
    CHECK(count(e, "in debriefing") == 0);
    click_option(e, 2); run(6000);   // "I don't give up that easily." (StartAgain): battle starts anew
    CHECK(count(e, "in debriefing") == 0);
    CHECK(e.debug_player() != nullptr);
}

TEST("All 23 mission scripts start and run 12 s without script errors, the player ship is tied (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    const char* const list[] = {"m01x", "m02x", "m05x", "m06x", "m07x", "m08x", "m09x", "m12x", "m13x", "m14x", "m15x", "m16x",
                                "m17x", "m18x", "m19x", "m20x", "m21x", "m22x", "m23x", "m26x", "m28x", "m29x", "m30x"};
    for (const char* m : list) {
        Engine e("gamefiles/cd1-data");
        e.start(std::string(m) + ".int");
        uint32_t t = 0;
        bool threw = false;
        try {
            for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
        } catch (const std::exception& ex) { threw = true; std::fprintf(stderr, "%s: %s\n", m, ex.what()); }
        for (size_t i = 0; i < e.debug_script_host().count(); ++i)   // aborts are caught by Script::run (0x42e660) and mark the script
            if (const auto* sc = e.debug_script_host().at(i); !sc->error().empty() && std::string(m) != "m30x") { threw = true; std::fprintf(stderr, "%s: %s\n", m, sc->error().c_str()); }
        CHECK(!threw);   // M30: docaptainslog aborts because the player ship is missing (external variable pShipO, open)
        if (e.player() < 0 && std::string(m) != "m30x") std::fprintf(stderr, "no player ship: %s\n", m);
        if (std::string(m) != "m30x") CHECK(e.player() >= 0);   // M30 stays with the outside camera (open)
    }
}

TEST("shipsetdbaseindexmsg: AUTO1 stores crew messages per resource/event kind, a resource event of the player ship queues one (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    size_t stored = e.resource_message_count();
    for (const auto& s : e.ships()) for (const auto& r : s.res_msgs) for (const auto& k : r.second) stored += k.second.size();
    CHECK(stored > 0);                                     // AUTO1:start has stored messages (ship 0 and/or player ship)
    e.debug_cmd("setvar 0 0");
    const size_t before = e.queued_messages();
    e.debug_resource_event("warp", 2);
    e.debug_resource_event("phasers", 3);
    CHECK(e.queued_messages() >= before);                  // only if a message is stored for the kind
}

TEST("Ship messages (0x510bc0–0x522af0): duplicates dropped, the most urgent first, the displaced one expires after 1000 ms (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("setvar 0 0");
    sfa::engine::ShipInst* p = e.debug_player();
    if (!p || p->power.find("Warp") < 0) SKIP("no player ship with warp");
    p->res_msgs["warp"][2] = {{"Test", "Warp repaired", "keinton"}};    // Art 2: 25 + Warp 5 = 30
    p->res_msgs["warp"][3] = {{"Test", "Warp damaged", "keinton"}};  // Art 3: 5 + 5 = 10
    for (int i = 0; i < 600 && (!e.debug_speech_free() || e.queued_messages()); ++i) run(100);   // channel free: otherwise text only (0x53ecde)
    if (!e.debug_speech_free()) SKIP("voice channel stays occupied");
    const size_t q0 = e.queued_messages();
    e.debug_resource_event("Warp", 2);
    e.debug_resource_event("Warp", 2);                                       // 0x510e04: same resource and kind → dropped
    e.debug_resource_event("Warp", 3);
    CHECK(e.queued_messages() == q0 + 2);
    run(1100);
    CHECK(count(e, "message (Test): Warp damaged") == 1);              // smallest priority first (0x522993)
    CHECK(count(e, "message (Test): Warp repaired") == 0);                // 30 ≥ 10: waits and expires (0x522980)
    CHECK(e.queued_messages() == q0);
}

TEST("Planet proximity (Ship.c 0x52c550): warning levels at 2.5·r and 2·r (plus ship radius), heat damage, crash at 1.5·r, shipsetstrings sets the messages (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m02")) SKIP("no films m02");   // the flow (space bar skips the briefing) requires the films
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("con warp Huron");
    // warp sequence 0x53f790 … 0x540010 (750 ms + TurnToClear + 3000 ms + 1000 ms + approach RWarpIn2), after that radio message as dialog node with sound (M02RO019 etc.): 0x408640 is modal
    auto in_huron = [&] { const auto& sy = e.ships()[size_t(e.player())].system; return sy == "huron" || sy == "Huron"; };
    for (int i = 0; i < 600 && (e.dialog_active() || !in_huron() || e.debug_warp_running()); ++i) run(100);
    run(2000);   // setwarpcomplete at the end of the approach creates a further radio message that halts the flight
    for (int i = 0; i < 600 && e.dialog_active(); ++i) run(100);
    const auto* sy = e.debug_system(e.ships()[size_t(e.player())].system);
    CHECK(sy != nullptr);
    if (!sy) return;
    const sfa::data::Body* pl = nullptr;
    for (const auto& b : sy->bodies) if (b.kind == sfa::data::BodyKind::Planet && b.focal_distance > 0) { pl = &b; break; }
    CHECK(pl != nullptr);
    if (!pl) return;
    const double r = e.debug_body_radius(*pl);                // model radius ("planet N" → objects/plN), not Body::radius
    const double rs = e.ships()[size_t(e.player())].radius;
    CHECK(r >= 500.0 && rs > 0.0);
    double cur = 0;   // current distance; in steps below 3000 units, so that every zone is entered individually
    auto at = [&](double d) {
        const int n = std::max(1, int(std::ceil(std::fabs(cur - d) / 2500.0)));
        const double from = cur;
        for (int i = 1; i <= n; ++i) { e.debug_set_player_pos(double(pl->pos[0]), double(pl->pos[1]), double(pl->pos[2]) - (from + (d - from) * i / n)); run(40); }
        cur = d;
    };
    cur = 4.0 * r + rs;
    e.debug_set_player_pos(double(pl->pos[0]), double(pl->pos[1]), double(pl->pos[2]) - cur); run(60);   // starting position outside all zones
    at(4.0 * r + rs);                                        // outside all zones
    const std::string rch = "rumble" + std::to_string(e.player());
    auto rumbles = [&](bool& loop, float& vol) { int n = 0; for (const auto& sp : e.take_sounds()) if (sp.name == rch + ":rumble") { ++n; loop = sp.loop; vol = sp.volume; } return n; };
    bool rloop = false; float rvol = 0.f;
    CHECK(rumbles(rloop, rvol) == 0);
    const size_t q0 = e.queued_messages();
    const int w0 = count(e, "to planet");
    at(2.25 * r + rs);                                       // level 1 (sphere test with ship radius)
    CHECK(count(e, "Getting too close to planet") >= 1);
    CHECK(rumbles(rloop, rvol) == 1);                        // rumble.sfx created once, endless (0x52c99a–0x52c9ef)
    CHECK(rloop && rvol > 0.f && rvol < 1.f);                // x = distance − 2·r > 0 → quieter than full
    CHECK(e.queued_messages() + size_t(count(e, "to planet") - w0) > q0 || e.queued_messages() > 0);
    const int g1 = count(e, "Getting too close to planet");
    e.debug_cmd("con action 160"); run(100);                 // outside camera mode 1: 0x52d1b0 → 0x5257b0 sets the level ship+0x2b0 to 0
    CHECK(count(e, "Getting too close to planet") == g1 + 1);   // still within 2.5·r: level 1 is entered again
    const double hull0 = e.ships()[size_t(e.player())].combat.hull;
    (void)e.take_sound_volumes();
    at(1.75 * r + rs);                                       // level 2
    run(300);
    {
        const auto vols = e.take_sound_volumes();            // only the volume of the running sound (0x52ca0f)
        CHECK(!vols.empty() && vols.back().first == rch && vols.back().second > rvol);
        CHECK(rumbles(rloop, rvol) == 0);
    }
    CHECK(count(e, "Too close to planet") >= 1);
    CHECK(e.ships()[size_t(e.player())].combat.hull < hull0);   // heat damage "Hull Body" 2 points per 100 ms (0x52c8c7)
    at(1.2 * r);                                             // crash (1.5·r + ship radius)
    CHECK(count(e, "Ran into planet/sun") == 1);
    CHECK(count(e, "destroyed: ") == 0);                      // 0x526020: first the dying phase (1500 ms)
    const uint32_t cuts0 = e.sound_cut_count(rch);
    run(1600);
    CHECK(count(e, "destroyed: ") >= 1);                      // 0x5260d0 from the ship tick
    CHECK(e.sound_cut_count(rch) > cuts0);                   // removal frees the sound slot +0x1c0 (0x5138fc)
}

TEST("Celestial bodies: radius from the object model with the name of the .SYS (0x4682f0, 0x57c430), belt without model (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/OBJECTS/PL10/PL10.OBJ")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    sfa::data::Body b;
    b.texture_label = "planet 10";
    CHECK(std::fabs(e.debug_body_radius(b) - 5000.0) < 0.01);   // objects/pl10/high/obj/object.lwo
    b.texture_label = "Planet 2";
    CHECK(std::fabs(e.debug_body_radius(b) - 1000.0) < 0.01);
    b.texture_label = "";
    CHECK(e.debug_body_radius(b) == 0.0);
}

TEST("spacesetcolor (0x422700 → 0x52d080): M17 ssBeginAeres sets (0.35, 0.15, 0.7) = levels (10, 4, 21), shields of all ships off with flag 8, system change switches off (0x536e92) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m17x.int");
    uint32_t t = 0;
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
    CHECK(!e.space_switch());
    CHECK(e.debug_call("m17x.int", "ssBeginAeres"));   // arrival at Aeres: spacesetcolor at 0x01457a
    for (int k = 0; k < 10 && !e.space_switch(); ++k) { e.key(44); for (uint32_t end = t + 500; t < end; t += 20) e.update(t); }   // space bar: skip film m17entin (sayrun)
    CHECK(e.space_switch());
    int shields = 0;
    for (const auto& s : e.ships()) {
        const int r = s.power.find("Shields");
        if (r < 0) continue;
        ++shields;
        CHECK(!s.power.res[size_t(r)].online && s.power.res[size_t(r)].held);
    }
    CHECK(shields > 0);
    // system change 0x536e60: after the entry of the old sector (0x534a10) 0x538050(0) → switch off, shields on again (0x52d080(0))
    e.debug_enter_system("allendon");
    CHECK(!e.space_switch());
    // green locks the shields (0x510fc0 → message 14–16), flag 8 stays; red switches them on, in the nebula actShields refuses (0x51bb40)
    CHECK(e.debug_request_alert(0));
    for (uint32_t end = t + 10000; t < end; t += 20) e.update(t);
    const int pr = e.debug_player()->power.find("Shields");
    CHECK(pr >= 0 && e.debug_player()->power.res[size_t(pr)].online);
}

TEST("Colour fades (0x41f7e0/0x41f640 → 0x424160): M07 doFade fades from grey 31 to the picture, M19 s03Local02Death to black, which stays (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    {
        Engine e("gamefiles/cd1-data");
        e.start("m07x.int");
        uint32_t t = 0;
        for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
        CHECK(e.debug_call("m07x.int", "doFade"));
        for (int k = 0; k < 100 && !e.debug_color_fade(); ++k) e.update(t += 1);
        const auto& f = e.debug_color_fade();
        CHECK(f && !f->to_color && f->r == 31 && f->g == 31 && f->b == 31 && f->len == 1000);   // ftol(1 · 31,0f)
        const auto img = e.frame();
        bool grey = true;
        for (size_t i = 0; i + 3 < img.data.size(); i += 4) grey = grey && img.data[i] == 125 && img.data[i + 1] == 125 && img.data[i + 2] == 125;   // 31 << 2 | 31 >> 4
        CHECK(grey);
        for (uint32_t end = t + 1100; t < end; t += 20) e.update(t);
        CHECK(!e.debug_color_fade());   // at the end the picture again
    }
    Engine e("gamefiles/cd1-data");
    e.start("m19x.int");
    uint32_t t = 0;
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
    CHECK(e.debug_call("m19x.int", "s03Local02Death"));
    for (uint32_t end = t + 3000; t < end; t += 20) e.update(t);
    const auto& f = e.debug_color_fade();
    CHECK(f && f->to_color && f->r == 0 && f->len == 2500);
    const auto img = e.frame();
    bool black = true;
    for (size_t i = 0; i + 3 < img.data.size(); i += 4) black = black && img.data[i] == 0 && img.data[i + 1] == 0 && img.data[i + 2] == 0;
    CHECK(black);
}

TEST("shipaction: AI commands (enemy, off, orbitship, cloak …) act on enemy list, plan and cloak (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    const char* const list[] = {"m01x", "m02x", "m07x", "m12x", "m16x"};
    int enemies = 0, offs = 0, orbit = 0, cloaked = 0;
    for (const char* m : list) {
        Engine e("gamefiles/cd1-data");
        e.start(std::string(m) + ".int");
        uint32_t t = 0;
        for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
        for (const auto& s : e.ships()) {
            if (!s.enemies.empty()) ++enemies;
            if (s.ai_action == "off") ++offs;
            if (s.ai_action == "orbit" || s.ai_action == "orbitship") ++orbit;
            if (s.cloaked()) ++cloaked;
        }
    }
    CHECK(enemies + offs + orbit + cloaked > 0);   // at least one command had an effect
}

TEST("Mission 2: surrender of the Khyzag sets objective 6, then debriefing without script errors (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("con warp Onyx");
    run(1500);
    for (int i = 0; i < 400 && e.dialog_active(); ++i) run(100);   // wait for the radio message as dialog node with sound (M02RO019 etc.): 0x408640 is modal
    CHECK(e.debug_call("m02x.int", "funcKhyzagSurrender"));
    run(2000);
    const auto& ob = e.ships()[size_t(e.player())].objectives;
    CHECK(ob.size() == 7);
    if (ob.size() == 7) CHECK(ob[5].state == 2);          // "Objective 6"
    CHECK(e.debug_call("m02x.int", "setDone"));
    run(500);
    for (int k = 0; k < 6; ++k) { e.key(44); click_option(e, 0); run(600); }
    CHECK(count(e, "endDeBriefing") >= 1);
}

TEST("Radio picture in flight: before the dialog film the original fills the whole screen with index 0 (0x4092bb → 0x5550f0), the HUD is gone (M02 KhyzagTalkDlg; only with game data and film)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m02/M02MC001.MVE")) SKIP("no film M02MC001");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    // without dialog: there is HUD above the later film band (y 20..59, below the info line)
    auto lit = [&](const sfa::formats::Rgba& f) {
        int n = 0;
        for (int y = 20; y < 60; ++y) for (int x = 0; x < 640; ++x) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; if (p[0] | p[1] | p[2]) ++n; }
        return n;
    };
    CHECK(lit(e.frame()) > 0);                              // cross check: otherwise there is something to see there
    CHECK(e.debug_call("m02x.int", "KhyzagTalkDlg"));
    run(1000);
    CHECK(e.dialog_active());
    const auto f = e.frame();
    CHECK(lit(f) == 0);
    if (const char* shot = std::getenv("SFA_SHOT_DIR")) {   // visual check
        const auto png = sfa::formats::write_png(f);
        std::ofstream(std::string(shot) + "/funkbild.png", std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    }
}

TEST("All missions: the debriefing runs after 12 s game time without script errors to endDeBriefing (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    const char* const list[] = {"m01x", "m02x", "m05x", "m06x", "m07x", "m08x", "m09x", "m12x", "m13x", "m14x", "m15x", "m16x",
                                "m17x", "m18x", "m19x", "m20x", "m21x", "m22x", "m23x", "m26x", "m28x", "m29x"};
    for (const char* m : list) {
        Engine e("gamefiles/cd1-data");
        e.start(std::string(m) + ".int");
        uint32_t t = 0;
        bool threw = false;
        try {
            for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
            if (!e.debug_call(std::string(m) + ".int", "debriefing") && !e.debug_call(std::string(m) + ".int", "deBriefing")) std::fprintf(stderr, "%s: no debriefing\n", m);   // M18 writes "deBriefing"
            for (int k = 0; k < 16; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 600; t < end; t += 20) e.update(t); }
        } catch (const std::exception& ex) { threw = true; std::fprintf(stderr, "%s: %s\n", m, ex.what()); }
        for (size_t i = 0; i < e.debug_script_host().count(); ++i)   // aborts are caught by Script::run (0x42e660) and mark the script
            if (const auto* sc = e.debug_script_host().at(i); !sc->error().empty()) { threw = true; std::fprintf(stderr, "%s: %s\n", m, sc->error().c_str()); }
        CHECK(!threw);
        CHECK(count(e, "endDeBriefing") >= 1);
    }
}

TEST("End credits: exitControl (unk_818b) shows text over pictures, the script waits, a key ends it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/GFX/CREDITS/CREDITS.TXT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.debug_cmd("credits");                                 // as unk_818b, without a waiting script (control.int is in the film)
    run(6000);
    const auto f = e.frame();
    int lit = 0;
    for (size_t i = 0; i < f.data.size(); i += 4) if (f.data[i] + f.data[i + 1] + f.data[i + 2] > 60) ++lit;
    CHECK(lit > 5000);                                      // picture and lettering visible
    e.key(57); run(200);
    const auto g = e.frame();
    int same = 0;
    for (size_t i = 0; i < g.data.size() && i < f.data.size(); ++i) if (g.data[i] == f.data[i]) ++same;
    CHECK(same < int(g.data.size()));                       // the display has changed after ending
}

TEST("Main menu in the script: NEW GAME starts control.int, ESC → quit query, ESC back (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    CHECK(count(e, "mainmenu(set 0)") == 1);
    e.key(27); run(200);                                    // ESC in the main menu → menu 8 (quit query), menu keeps running
    e.key(27); run(200);                                    // ESC there → cancel target main menu
    CHECK(count(e, "mainmenu(set 0)") == 1);                // no new call: the same menu
    e.mouse_move(480, 110); run(100);
    e.mouse_button(480, 110, true); run(60);                // slot 0 (x 454, y 101): NEUES SPIEL
    e.mouse_button(480, 110, false); run(1500);
    CHECK(count(e, "in loadmission save") >= 1);            // result 3, slot −1 → loadMissionSave(−1)
    CHECK(count(e, "currentnode 0") >= 1);                  // spawn control.int (without myLoadExports): node 0 …
    CHECK(count(e, "g01x.int:start") >= 1);                 // … spawns the ground script of the first mission
}

TEST("Main menu: OPENING plays G00KI002 full screen, a key skips, then the main menu again (only with game data and film)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g00/G00KI002.MVE")) SKIP("no film g00");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(480, 101 + 32 * 5 + 10); run(100);          // slot 5: VORSPANN
    e.mouse_button(480, 101 + 32 * 5 + 10, true); run(60);
    e.mouse_button(480, 101 + 32 * 5 + 10, false); run(500);
    CHECK(count(e, "film message") == 1 && count(e, "G00KI002") >= 1);
    e.key(44); run(300);                                      // a key skips the film
    e.mouse_move(480, 110); run(100);
    e.mouse_button(480, 110, true); run(60);                  // back in the menu: a click on NEW GAME proves that the menu takes input again
    e.mouse_button(480, 110, false); run(1500);
    CHECK(count(e, "in loadmission save") >= 1);
}

TEST("Repair (0x51d150): a damaged hull heals 1 % per period = repair time / rate, rate 0 stops (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    auto& hull = p->power.res[size_t(p->power.find("Hull Body"))];     // health lies in the power grid
    auto& fore = p->power.res[size_t(p->power.find("ShieldFore"))];
    hull.health = 0.5f;
    p->repair_rate = 1.0;
    run(21000);                                             // 21 s: Hull Body 5000 ms per percent -> 4 steps (tick 500 ms, first step after the period)
    CHECK(hull.health > 0.52f && hull.health < 0.56f && p->combat.hull == double(hull.health));
    const float h = hull.health;
    p->repair_rate = 0.0;
    run(20000);
    CHECK(hull.health == h);                             // rate 0: no repair
    p->repair_rate = 10.0;
    fore.health = 0.2f;                              // shield segment: 500 ms repair time -> 1 % per 50 ms (tick 500 ms: 1 % per tick)
    run(5000);
    CHECK(fore.health > 0.25f);
    hull.health = 0.f; hull.destroyed = true;              // destroyed (flag 1 off) is repaired further: 0x51d1d4 skips only 0x400
    run(5000);
    CHECK(hull.health > 0.f);
}

TEST("Repair (0x51d200): message \"repaired\" (kind 2) only once, when a step brings the health to 1.0, not per percent (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    auto count = [&](const char* needle) { int n = 0; for (const auto& l : e.log()) if (l.find(needle) != std::string::npos) ++n; return n; };
    const int before = count("Bugschilde repariert");
    auto& fore = p->power.res[size_t(p->power.find("ShieldFore"))];
    fore.health = 0.95f;
    p->repair_rate = 10.0;                                   // 1 % per tick (500 ms) -> 5 steps to 1.0
    run(30000);
    CHECK(fore.health == 1.0f);
    CHECK(count("Bugschilde repariert") - before == 1);
}

TEST("Alert level (0x52b4d0): red switches the red resources on, green off; switched off weapons are not usable (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p || p->def.red_alert.empty()) return;
    CHECK(p->alert_set && p->alert == 2);                   // green after loading (0x515748 → 0x52b3c0)
    CHECK(!e.debug_res_usable("phasers"));                  // phasers belong to red only
    e.debug_request_alert(0); e.debug_request_alert(2);     // first red, then green (the handler of the mission may agree)
    if (p->alert == 2) CHECK(!e.debug_res_usable("phasers"));   // green: phasers belong to red only
    e.debug_request_alert(0);
    if (p->alert == 0) CHECK(e.debug_res_usable("phasers"));
    // read access for the alert light of the remaster: level only while the bridge is in the picture
    CHECK(e.bridge_alert() == p->alert && (e.bridge_screen() == 0 || e.bridge_screen() == 8));
    CHECK(e.shown_picture().empty());
    CHECK(e.debug_open_station(2) && e.bridge_alert() == p->alert && e.bridge_screen() == 2);
}

TEST("Sub menus of the prefix keys (0x43aae0, 0x43a000, 0x43ac20): own key level, a choice closes, ESC and timeout close (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    e.key(4); run(100);                                   // A: Alarmstatus
    const auto* m = e.debug_submenu();
    CHECK(m != nullptr);
    if (!m) return;
    CHECK(m->title == "Alarmstatus");
    CHECK(m->keys.size() == 3 && m->keys[0] == std::make_pair(int('r'), 114) && m->keys[2] == std::make_pair(int('g'), 112));
    e.key(26); run(100);                                  // W does not belong to the level: menu stays, no second one
    CHECK(e.debug_submenu() && e.debug_submenu()->title == "Alarmstatus");
    e.key(21); run(100);                                  // R: red, overlay gone
    CHECK(e.debug_submenu() == nullptr);
    if (!p->def.red_alert.empty()) CHECK(p->alert == 0);
    e.key(4); run(100); e.key(41); run(100);              // ESC → 48
    CHECK(e.debug_submenu() == nullptr);
    e.key(4); run(100);
    CHECK(e.debug_submenu() != nullptr);
    run(uint32_t(e.options().info_seconds * 1000.0) + 100);   // runs out after [0x5f6fb0] ms
    CHECK(e.debug_submenu() == nullptr);
    e.key(26); run(100);                                  // W: target mode with "<weapon>: auto"
    m = e.debug_submenu();
    CHECK(m && m->title == "Derzeitiger Zielmodus" && e.keys().action_name(134).find(": auto") != std::string::npos);   // 0x43ad6e: name in the action table
    if (p->def.primary_name == "Phasers") CHECK(e.keys().action_name(134) == "Phaser: auto");        // 0x44f150: SDB 508
    if (p->def.secondary_name == "Photons") CHECK(e.keys().action_name(135) == "Photonen: auto");    // SDB 507
    CHECK(e.resource_display_name("tractor beam") == "Greifstrahl" && e.resource_display_name("Comm") == "Kommunikation" && e.resource_display_name("Xyz") == "Xyz");
    e.key(30); run(100);                                  // 1: switch the phaser targeting mode, overlay gone
    CHECK(e.debug_submenu() == nullptr && p->combat.aim_phaser);
    CHECK(e.keys().action_name(134).find(": auto") != std::string::npos);   // stays until the next W
    e.key(26); run(100); CHECK(e.keys().action_name(134).find(": manuell") != std::string::npos);   // 0x55b560 == 2 → "manuell"
    e.key(41); run(100);                                  // ESC
    e.key(5); run(100);                                   // B: ship stations
    CHECK(e.debug_submenu() && e.debug_submenu()->title == "Schiffstationen" && e.debug_submenu()->keys.size() == 7);
    e.key(36); run(100);                                  // 7: Navigation
    CHECK(e.debug_submenu() == nullptr && e.nav_active());
}

TEST("Menu 41 damage control (0x439e10): entries 1…, value level 0x439ae0 with + / * in steps of 500000 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_player() != nullptr);
    e.trigger_action(41); run(100);
    const auto* m = e.debug_submenu();
    CHECK(m != nullptr);
    if (!m) return;
    CHECK(!m->names.empty() && m->names.size() <= 10 && m->keys[0] == std::make_pair(int('1'), 71) && m->res.empty());
    e.trigger_action(50); run(100);                       // without value level no effect
    e.trigger_action(71); run(100);                       // first entry → value level
    m = e.debug_submenu();
    CHECK(m && m->res == m->names[0] && m->keys.size() == 2 && m->keys[0] == std::make_pair(int('+'), 49) && m->keys[1] == std::make_pair(int('*'), 50));
    if (!m) return;
    const auto d0 = e.debug_dc_value(m->res);
    CHECK(d0.val <= d0.max && d0.min <= d0.max);
    e.trigger_action(50); run(100);                       // − 500000 without limit; if the stock of the others is not enough, 0x40e1e0 changes nothing
    const auto d1 = e.debug_dc_value(m->res);
    // if a receiver hits 500, 0x40e140 returns the whole share and the target goes on (desired − sum, 0x40dfce)
    if (d0.listed && !d0.locked && d0.val - 500000 > d0.min + 2) CHECK(d1.val < d0.val && d1.val >= d0.val - 1000000);
    if (d0.listed && !d0.locked && d0.val - 500000 < d0.min - 2) CHECK(d1.val == d0.val);
    e.trigger_action(49); run(100);                       // + 500000, limited by the maximum
    const auto d2 = e.debug_dc_value(m->res);
    if (d0.listed && !d0.locked) CHECK(std::abs(d2.val - std::min(d1.val + 500000, d1.max)) <= 2);
    // sub resource (not in the DC list): 0x40df10 → 0x40dff0 sets its time
    const std::vector<std::string> names = m->names;
    size_t sub = 0;
    while (sub < names.size() && e.debug_dc_value(names[sub]).listed) ++sub;
    CHECK(sub < names.size());
    if (sub < names.size()) {
        e.key(41); run(100);
        e.trigger_action(41); run(100);
        e.trigger_action(71 + int(sub)); run(100);
        const auto s0 = e.debug_dc_value(names[sub]);
        e.trigger_action(s0.val > 5000000 ? 50 : 49); run(100);
        CHECK(e.debug_dc_value(names[sub]).val != s0.val);
    }
    e.key(41); run(100);                                  // ESC → 48
    CHECK(e.debug_submenu() == nullptr);
}

TEST("Menu 42 power allocation (0x43a2e0): entries 1…, value level 0x43a120 with + / * in steps of 50, 't' toggles and closes (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    const auto* sh = e.debug_player();
    CHECK(sh != nullptr);
    if (!sh) return;
    e.trigger_action(42); run(100);
    const auto* m = e.debug_submenu();
    CHECK(m != nullptr);
    if (!m) return;
    CHECK(!m->names.empty() && m->names.size() <= 10 && m->keys[0] == std::make_pair(int('1'), 61) && m->res.empty() && !m->power);
    size_t n = 0;                                         // switched on entry (switched off, − would switch it on again through 0x510b30)
    while (n + 1 < m->names.size() && !(sh->power.find(m->names[n]) >= 0 && sh->power.res[size_t(sh->power.find(m->names[n]))].online)) ++n;
    e.trigger_action(61 + int(n)); run(100);              // entry → value level
    m = e.debug_submenu();
    CHECK(m && m->power && m->res == m->names[n] && m->keys.size() == 3 && m->keys[0] == std::make_pair(int('+'), 49)
          && m->keys[1] == std::make_pair(int('*'), 50) && m->keys[2].first == 't');
    if (!m) return;
    const std::string key = m->res;
    const int r = sh->power.find(key);
    CHECK(r >= 0);
    if (r < 0) return;
    const auto a0 = sfa::game::power_slider(sh->power, r);
    e.trigger_action(50); run(100);                       // − 50 (0x439010), 0x510b30 limited to 0
    const auto a1 = sfa::game::power_slider(sh->power, r);
    if (sh->power.res[size_t(r)].children.empty()) CHECK(a1.alloc == std::max(0, a0.alloc - 50));
    e.trigger_action(49); run(100);                       // + 50, at most up to the reachable output (0x4387d0)
    const auto a2 = sfa::game::power_slider(sh->power, r);
    CHECK(a2.alloc >= a1.alloc && a2.alloc <= std::max(a1.alloc, a1.obt));
    const bool was = sh->power.res[size_t(r)].online;
    CHECK(m->keys[2].second == (was ? 111 : 110));
    e.trigger_action(was ? 111 : 110); run(100);          // off/on, then the level closes (0x433e10)
    CHECK(e.debug_submenu() == nullptr);
    if (!was) return;
    CHECK(!sh->power.res[size_t(r)].online);
    e.trigger_action(42); run(100); e.trigger_action(61 + int(n)); run(100);
    m = e.debug_submenu();
    CHECK(m && m->keys.size() == 3 && m->keys[2] == std::make_pair(int('t'), 110));
    e.trigger_action(110); run(100);
    CHECK(e.debug_submenu() == nullptr);
}

TEST("Menu 40 shield power allocation (0x439520): u/d toggle the shields, 1–6 open the segments (0x439190) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    const auto* sh = e.debug_player();
    CHECK(sh != nullptr);
    if (!sh) return;
    const int r = sh->power.find("shields");
    CHECK(r >= 0);
    if (r < 0) return;
    e.trigger_action(40); run(100);
    const auto* m = e.debug_submenu();
    CHECK(m && m->res.empty() && m->keys.size() == 8 && m->keys[0] == std::make_pair(int('u'), 53) && m->keys[1] == std::make_pair(int('d'), 54)
          && m->keys[2] == std::make_pair(int('1'), 55) && m->keys[7] == std::make_pair(int('6'), 60));
    auto shields_on = [&] { int on = 0; for (int c : sh->power.res[size_t(r)].children) on += sh->power.res[size_t(c)].online; return on; };
    e.trigger_action(53); run(3000);                      // shields on (0x511a60), then closed; locked at green (message 16)
    CHECK(e.debug_submenu() == nullptr && sh->power.res[size_t(r)].children.size() == 6);
    if (sh->alert_set && sh->alert == 2) CHECK(shields_on() == 0);
    e.trigger_action(114); run(3000);                     // red: shields free
    e.trigger_action(40); run(100); e.trigger_action(54); run(100);   // off (0x510e60)
    CHECK(e.debug_submenu() == nullptr && shields_on() == 0);
    e.trigger_action(40); run(100); e.trigger_action(53); run(3000);  // on, after the activation time
    CHECK(shields_on() > 0);
    e.trigger_action(40); run(100);
    e.trigger_action(55); run(100);                       // ShieldFore → value level with title "Fore"
    m = e.debug_submenu();
    CHECK(m && m->power && m->res == "shieldfore" && m->title == "Fore" && m->keys.size() == 3 && m->keys[2].first == 't');
    e.key(41); run(100);
    CHECK(e.debug_submenu() == nullptr);
}

TEST("Menu 43 hail (0x43a730): radio list as key level, choice 122+i hails after 2015 ms (0x43a550 → 0x43a5d0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    const size_t n = e.debug_player()->hails.size();
    e.trigger_action(43); run(20);
    const auto* m = e.debug_submenu();
    CHECK(m != nullptr);
    if (!m) return;
    if (n == 0) { CHECK(m->title == "Kommunikation" && m->message == "Nichts zu Rufen" && m->keys.empty()); return; }   // 0x43a7ef, 0x51ff20
    CHECK(m->title == "Kommunikation");
    CHECK(m->keys.size() == std::min<size_t>(n, 10) + 2);
    CHECK(m->keys[0].first == '1' && m->keys[0].second == 122);
    CHECK(m->keys[m->keys.size() - 2] == std::make_pair(0x150, 154) && m->keys.back() == std::make_pair(0x148, 155));   // 0x43aa41
    CHECK(!m->labels.at(122).empty());
    e.key(81); run(20);                                   // arrow down → 154 (0x43a690): scrolling + 1
    CHECK(e.debug_submenu() && e.debug_submenu()->scroll == 1);
    e.frame();                                            // 0x4389df: if everything fits into the column, scrolling 0 again
    if (n <= 5) CHECK(e.debug_submenu()->scroll == 0);
    e.key(82); e.key(82); run(20);                        // arrow up → 155 (0x43a6e0): not below 0
    CHECK(e.debug_submenu() && e.debug_submenu()->scroll == 0);
    e.trigger_action(122); run(20);
    CHECK(e.debug_submenu() == nullptr && e.debug_comm_selected() == 0);
    auto hailed = [&] { for (const auto& l : e.log()) if (l.rfind("hailing", 0) == 0) return true; return false; };
    run(1900);
    CHECK(!hailed());
    run(200);
    CHECK(hailed());
}

TEST("Menu 43 without radio list (0x43a7ef): \"Nothing to hail\" centred; emptied list only with arrow keys (0x52947a, 0x43a860) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_player()->hails.clear();
    e.debug_player()->hail_list = false;
    e.trigger_action(43); run(20);
    const auto* m = e.debug_submenu();
    CHECK(m && m->title == "Kommunikation" && m->message == "Nichts zu Rufen" && m->keys.empty());
    e.key(41); run(20);
    e.debug_player()->hail_list = true;                   // created, all entries removed: count 0
    e.trigger_action(43); run(20);
    m = e.debug_submenu();
    CHECK(m && m->title == "Kommunikation" && m->message.empty() && m->keys.size() == 2 && m->keys[0] == std::make_pair(0x150, 154));
}

TEST("Action 32 leave game (0x4387b0 → 0x440cc0): quit flag [0x5c3e68] (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    CHECK(!e.quit_requested());
    e.trigger_action(32);
    CHECK(e.quit_requested());
}

TEST("Action 34 view help (0x4375d0 → 0x46dca0): modal, ESC or PREVIOUS closes (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.trigger_action(34);
    CHECK(e.debug_help_page());
    e.key(30);                                         // other key: consumed, page stays
    CHECK(e.debug_help_page());
    e.key(41);                                         // ESC (0x46e091: ascii 0x1b)
    CHECK(!e.debug_help_page());
    e.trigger_action(34);
    e.mouse_button(10, 10, true); e.mouse_button(10, 10, false);
    CHECK(e.debug_help_page());                        // click outside the button
    e.mouse_button(300, 430, true); e.mouse_button(300, 430, false);
    CHECK(!e.debug_help_page());                       // callback 0x46ce20 (id 0x63) on release
}

TEST("Action 39 view objectives (0x439db0): shared display changes to the billboard (bit 0x400) and back to the lowest bit (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    // SIM.SDF: main = radar, playerdamage, targetdamage, submenu, billboard
    e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() != 0);
    e.trigger_action(39); run(20);
    CHECK(e.debug_radar_display() == 3);                  // radar, targetdamage, playerdamage, billboard
    e.trigger_action(39); run(20);
    CHECK(e.debug_radar_display() == 0);                  // lowest other bit: radar (1)
}

TEST("Action 120 (0x43ae50 → 0x522700): main in turn in bit order, target damage only with a target, without billboard (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    // Index in radar, targetdamage, playerdamage, billboard (= Bits 1, 2, 4, 0x400)
    CHECK(e.debug_radar_display() == 0);
    auto* p = e.debug_player();
    if (!p) SKIP("no player");
    for (size_t i = 0; i < e.debug_ship_count() && p->combat.target < 0; ++i) if (e.debug_ship(int(i)) != p) p->combat.target = int(i);
    {
        e.trigger_action(120); run(20); CHECK(e.debug_radar_display() == 1);
        e.trigger_action(120); run(20); CHECK(e.debug_radar_display() == 2);
        e.trigger_action(120); run(20); CHECK(e.debug_radar_display() == 0);   // billboard skipped, upwards from bit 1
        p->combat.target = -1;
    }
    e.trigger_action(120); run(20); CHECK(e.debug_radar_display() == 2);       // without target: bit 2 skipped (0x52279b)
    e.trigger_action(120); run(20); CHECK(e.debug_radar_display() == 0);
}

TEST("Action 47 auxiliary drive (0x43a510 → 0x4103a0): switch on secondary lines of the resources in repair (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* sh = e.debug_player();
    CHECK(sh != nullptr);
    if (!sh) return;
    int rr = -1;   // resource with secondary line
    for (size_t r = 0; r < sh->power.res.size() && rr < 0; ++r)
        for (int c : sh->power.res[r].conns) if (sh->power.conns[size_t(c)].secondary) rr = int(r);
    if (rr < 0) SKIP("no secondary line in the player ship");
    auto sec_active = [&] { int n = 0; for (int c : sh->power.res[size_t(rr)].conns) n += sh->power.conns[size_t(c)].secondary && sh->power.conns[size_t(c)].active; return n; };
    const int before = sec_active();
    for (auto& x : sh->power.res) x.repairing = false;
    e.trigger_action(47); run(100);                       // nothing in repair: nothing switched
    CHECK(sec_active() == before);
    sh->power.res[size_t(rr)].repairing = true;
    e.trigger_action(47); run(100);
    CHECK(sec_active() > 0);
}

TEST("Communications station (0x403120): open, choose list, leave by click on the footer (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(1));
    CHECK(e.station_active());
    run(100);
    e.mouse_move(130, 255); e.mouse_button(130, 255, true, 1); e.mouse_button(130, 255, false, 1);
    CHECK(e.debug_comm_selected() >= -1);
    e.mouse_move(300, 470); e.mouse_button(300, 470, true, 1); e.mouse_button(300, 470, false, 1);
    CHECK(!e.station_active());
}

TEST("Mission 19: addhail on a loadobject object with model is kind 2 (0x41a200 → 0x431480), line = object name (0x404140), also in the hail menu (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m19x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_call("m19x.int", "ssBegins1421"));   // loads three asteroids "Outpost 2", addhail(player, global119)
    run(500);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    int outpost = -1;
    for (int h : p->hails) if (auto* s = e.debug_ship(h); s && s->name == "Outpost 2") outpost = h;
    CHECK(outpost >= 0);
    if (outpost < 0) return;
    CHECK(!e.debug_ship(outpost)->model.points.empty());
    CHECK(e.debug_comm_label(outpost) == "Outpost 2");
}

TEST("Comm station 0x404140/0x405240/0x4055a0: class for unknown ones, bar and thumb by raw index (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    // ship+0x20 = class from the .SHP (0x51b010); identified = name
    const int me = e.player();
    p->identified = false;
    CHECK(e.debug_comm_label(me) == p->def.klass);
    p->identified = true;
    CHECK(e.debug_comm_label(me) == p->name);
    // 20 single line entries, before them one invisible: bar on, thumb at the top
    p->objectives.clear();
    sfa::engine::ShipInst::Objective hid; hid.id = "h"; hid.text = "X"; hid.state = 1; hid.visible = false;
    p->objectives.push_back(hid);
    for (int i = 0; i < 20; ++i) { sfa::engine::ShipInst::Objective o; o.id = "k" + std::to_string(i); o.text = "A"; o.state = 1; o.visible = true; p->objectives.push_back(o); }
    CHECK(e.debug_open_station(1));
    run(100);
    auto g = e.debug_comm_goals();
    CHECK(g.start == 0); CHECK(g.bar); CHECK(g.thumb_y == 257);
    CHECK(g.drawn > 0 && g.drawn < 20);
    const int drawn = g.drawn;
    // arrow down (523, 378): one step; [6] counts raw, so behind the first visible entry = raw index 2
    e.mouse_move(526, 381); e.mouse_button(526, 381, true, 1); e.mouse_button(526, 381, false, 1);
    g = e.debug_comm_goals();
    CHECK(g.start == 2);
    const int steps = 21 - drawn;   // first raw start from which everything fits (0x405080): 21 entries, of which drawn fit
    CHECK(g.thumb_y == 257 + 109 * 2 / steps);
    // until count − [6] = drawn ones: thumb at the bottom (257 + 118 − 9)
    for (int i = 0; i < 40 && g.start + size_t(g.drawn) < p->objectives.size(); ++i) {
        e.mouse_button(526, 381, true, 1); e.mouse_button(526, 381, false, 1);
        g = e.debug_comm_goals();
    }
    CHECK(g.start + size_t(g.drawn) == p->objectives.size());
    CHECK(g.thumb_y == 366);
    // mouse wheel (port addition): it stops at the bottom, upwards one entry per notch, nothing next to the window
    e.mouse_move(400, 300);
    const size_t bottom = g.start;
    e.mouse_wheel(-3);
    CHECK(e.debug_comm_goals().start == bottom);
    e.mouse_wheel(1);
    CHECK(e.debug_comm_goals().start == bottom - 1);
    e.mouse_move(200, 300); e.mouse_wheel(5);
    CHECK(e.debug_comm_goals().start == bottom - 1);
    e.mouse_move(400, 300); e.mouse_wheel(40);
    CHECK(e.debug_comm_goals().start == 0);
}

TEST("Animated pointer default.mdf converted on setting into the active palette (0x450370), here in the menu (K65 proven, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(400);
    CHECK(e.debug_pointer() == "default.mdf");
    auto has = [&](int r, int g, int b) {
        e.mouse_move(620, 300); run(20);
        const auto off = e.frame();
        e.mouse_move(600, 300); run(20);
        const auto on = e.frame();
        for (int y = 295; y < 330; ++y)
            for (int x = 580; x < 620; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (on.data[i] == off.data[i] && on.data[i + 1] == off.data[i + 1] && on.data[i + 2] == off.data[i + 2]) continue;
                if (on.data[i] == r && on.data[i + 1] == g && on.data[i + 2] == b) return true;
            }
        return false;
    };
    // PO32000 index 5 (222,156,32) → menu palette (251,174,40); in the original (RGB565) (255,174,41)
    CHECK(has(251, 174, 40));
    CHECK(!has(222, 156, 32));
}

TEST("Single frame pointer converted on setting into the active palette (0x4500c0 → 0x406810): engineering station shows startrek.mdf in colours of the engalloc palette (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(2));
    run(100);
    e.mouse_move(620, 30); run(20);
    const auto off = e.frame();
    e.mouse_move(320, 30); run(20);
    const auto on = e.frame();
    std::set<uint32_t> pal;
    for (int i = 0; i < 256; ++i) { const auto c = e.debug_pal(i); pal.insert(uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | c.b); }
    int changed = 0, in_pal = 0;
    for (int y = 25; y < 60; ++y)
        for (int x = 300; x < 340; ++x) {
            const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (on.data[i] == off.data[i] && on.data[i + 1] == off.data[i + 1] && on.data[i + 2] == off.data[i + 2]) continue;
            ++changed;
            in_pal += pal.count(uint32_t(on.data[i]) << 16 | uint32_t(on.data[i + 1]) << 8 | on.data[i + 2]) ? 1 : 0;
        }
    CHECK(changed > 100);
    CHECK(in_pal == changed);
}

TEST("mouseshape (0x427ab0): mouse.int sets single frame with hot spot, default.mou shows startrek.pcx (0x443073) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MOUSE.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    for (; t < 300; t += 20) e.update(t);
    CHECK(e.debug_call("mouse.int", "mousedefault"));
    for (; t < 400; t += 20) e.update(t);
    CHECK(e.debug_pointer() == "default.mou@16,2");
    CHECK(e.debug_call("mouse.int", "mouseleftptr"));
    for (; t < 500; t += 20) e.update(t);
    CHECK(e.debug_pointer() == "star1l.mou@2,13");
    // picture: the pointer lies with the hot spot at the mouse position
    e.mouse_move(320, 240);
    const auto img = e.frame();
    bool drawn = false;
    for (int y = 227; y < 253 && !drawn; ++y)
        for (int x = 318; x < 350 && !drawn; ++x) {
            const uint8_t* p = &img.data[(size_t(y) * 640 + size_t(x)) * 4];
            drawn = p[0] > 100 || p[1] > 100;
        }
    CHECK(drawn);
}

TEST("Station setup sets the pointer (0x4500c0): engineering startrek.mdf, otherwise default.mdf, log none; exit region shows the arrow downwards (0x53df70) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    const char* want[] = {"", "default.mdf", "startrek.mdf", "default.mdf", "default.mdf", "default.mdf"};
    for (int s = 1; s <= 5; ++s) {
        e.debug_set_pointer("eng.mdf");          // standing region pointer of the bridge
        CHECK(e.debug_open_station(s));
        CHECK(e.debug_pointer() == want[s]);
        // exit region (5,460)–(635,480), callback 0x53df70: entering arrow downwards (frame 12), leaving frame 0
        e.mouse_move(320, 470);
        CHECK(e.debug_pointer() == "default.mdf" && e.debug_pointer_frame() == 12);
        e.mouse_move(320, 400);
        CHECK(e.debug_pointer() == "default.mdf" && e.debug_pointer_frame() == 0);
        e.key(41); run(200);                     // ESC
        CHECK(!e.station_active());
    }
    e.debug_set_pointer("caplog.mdf");
    CHECK(e.debug_open_station(6));
    CHECK(e.debug_pointer() == "caplog.mdf");
    e.mouse_move(320, 470);                      // the log (0x40acf0) creates no exit region
    CHECK(e.debug_pointer() == "caplog.mdf");
    e.key(41); run(200);
    // end of station → 0x525690 → 0x50a7c0: mouse position checked at once (0x542640): below lies the bridge region with arrow downwards (default.mdf 12)
    CHECK(!e.station_active());
    CHECK(e.debug_pointer() == "default.mdf" && e.debug_pointer_frame() == 12);
    // above the main screen of the bridge (region FullView): its pointer without further movement
    CHECK(e.debug_open_station(2));
    e.mouse_move(360, 200);
    e.key(41); run(200);
    CHECK(!e.station_active());
    CHECK(e.debug_pointer() == "fullscrn.mdf");
}

TEST("Scene file of the resource animation (0x43ec90 → 0x440d90, branch scs): folder from the name up to the first '_'") {
    CHECK(Engine::scene_file_path("ent_shld") == "ships/ent/ent_shld.lws");    // GRIS shields: folder of the Enterprise
    CHECK(Engine::scene_file_path("GRIS_COM") == "ships/gris/gris_com.lws");
    CHECK(Engine::scene_file_path("egsd_hul") == "ships/egsd/egsd_hul.lws");  // GSD: file missing in the original too
    CHECK(Engine::scene_file_path("shield") == "shield.scsshield.lws");       // without '_' 0x440d90 returns the name unchanged
    CHECK(Engine::scene_file_path("sub\\ent_shld") == "ships/ent/sub/ent_shld.lws");
    CHECK(Engine::scene_file_path("ent_shld.lws") == "ent_shld.lwsent_shld.lws");   // extension lws is not in the table
    if (!std::filesystem::exists("gamefiles/cd1-data/SHIPS/ENT/ENT_SHLD.LWS")) SKIP("no game data");
    const std::string base = "gamefiles/cd1-data/";
    std::string up = base + Engine::scene_file_path("ent_shld");
    for (size_t i = base.size(); i < up.size(); ++i) up[i] = char(std::toupper(static_cast<unsigned char>(up[i])));
    CHECK(std::filesystem::exists(up));
}

TEST("Engineering station (0x40c410/0x40e600): alert button, change to damage control, slider shifts repair time, leave (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(2));
    CHECK(!e.debug_eng_dc());
    e.debug_eng_click(600, 298);                 // red alert button
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (p && p->alert_set) CHECK(p->alert == 0);
    e.debug_eng_click(600, 340);                 // GotoDamage
    CHECK(e.debug_eng_dc());
    const double before = e.debug_repair_ms_row(0);
    // widget 0x50ca90: click on the track behind the grip is a step of 10⁷ (invisible), selects no line
    const int hx = e.debug_eng_dc_handle_x(0);
    CHECK(hx >= 451 && hx < 595);
    if (hx + 30 < 610) {
        e.mouse_move(hx + 30, 123); e.mouse_button(hx + 30, 123, true, 1); run(100); e.mouse_button(hx + 30, 123, false, 1); run(100);
        CHECK(e.debug_eng_dc_handle_x(0) == hx);
        CHECK(std::abs(e.debug_repair_ms_row(0) - before) < 1.0);
    }
    // grab the grip and drag to the right: follows the mouse (0x50d1a0), shorter time
    e.mouse_move(hx + 7, 123); e.mouse_button(hx + 7, 123, true, 1); run(100);
    e.mouse_move(600, 123); run(100);
    e.mouse_button(600, 123, false, 1); run(100);
    CHECK(e.debug_eng_dc_handle_x(0) > hx);
    CHECK(e.debug_repair_ms_row(0) < before);
    e.debug_eng_click(300, 470);
    CHECK(!e.station_active());
}

TEST("Engineering station energy view: slider system allocation 0x40d120 bound to line 0, sets only with a selection (0x40da20) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(2));
    run(100);
    CHECK(e.debug_eng_slider_res() >= 0);        // without selection bound to the first line (0x40d10e)
    auto* p = e.debug_player();
    const int r0 = e.debug_eng_slider_res();
    const int a0 = p->power.res[size_t(r0)].alloc;
    // press right of the grip (zone 4) without selection: the slider jumps, the allocation stays (0x40da20 checks 0x5ba6e8)
    e.mouse_move(560, 190); e.mouse_button(560, 190, true); run(100); e.mouse_button(560, 190, false); run(200);
    CHECK(p->power.res[size_t(r0)].alloc == a0);
    // with the selection of a switched on resource: zone 4 gives a step and the allocation follows (horizontal: value = allocation)
    int row = -1;
    for (int i = 0; i < 24 && row < 0; ++i) {
        e.debug_eng_click(i % 2 ? 441 + 5 : 324 + 5, 246 + 14 * (i / 2) + 5);
        for (int k = 0; k < 200 && (k < 2 || e.debug_eng_view().state != 7); ++k) run(40);   // bound only in state 7 (0x40d33e)
        const int r = e.debug_eng_slider_res();
        // not impulse: the flight step (0x4c75d1 → 0x52af40) sets its allocation per tick from |v|, also in the station
        if (r >= 0 && r != p->power.find("Impulse") && p->power.res[size_t(r)].online && e.debug_eng_slider() < sfa::game::power_alloc_max(p->power, r)
            && e.debug_eng_slider() < sfa::game::power_obtainable(p->power, r)) row = i;
    }
    CHECK(row >= 0);
    if (row >= 0) {
        const int r = e.debug_eng_slider_res();
        const int v0 = e.debug_eng_slider();
        CHECK(v0 == p->power.res[size_t(r)].alloc);
        e.mouse_move(584, 190); e.mouse_button(584, 190, true); run(100); e.mouse_button(584, 190, false); run(200);
        CHECK(e.debug_eng_slider() == v0 + 1);
        CHECK(p->power.res[size_t(r)].alloc == v0 + 1);
    }
    e.debug_eng_click(300, 470);
    CHECK(!e.station_active());
}

TEST("Captain's log (History.c): messages are saved, clear deletes and leaves (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(4000);
    CHECK(e.debug_open_station(6));
    e.debug_eng_click(200, 395);                 // LOGBUCH LEEREN
    CHECK(!e.station_active());
    CHECK(e.debug_history_size() == 0);
}

TEST("Helm station (0x413570): alert and phaser button, target choice, leave (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(3));
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    const bool before = p->combat.disable_mode;
    e.debug_eng_click(150, 420);                 // PhaserDisable (107..197, 410..430)
    CHECK(p->combat.disable_mode != before);
    e.debug_eng_click(480, 260);                 // Rot-Alarm
    e.debug_eng_click(300, 470);
    CHECK(!e.station_active());
}

TEST("Helm station: power slider 0x50c050 changes the allocation, palette from weapons.gfx (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_request_alert(0); run(3000);   // red alert: weapons on; switched off the slider is locked to [amax, amax] (0x50bb90)
    const auto pal10 = e.debug_pal(10);
    CHECK(e.debug_open_station(3));
    // 0x4135f2: colour system from the palette of WEAPONS.PCX, entry 10 = (82,115,231) >> 2
    CHECK(e.debug_pal(10).r == 81 && e.debug_pal(10).g == 113 && e.debug_pal(10).b == 231);
    run(100);
    const int v0 = e.debug_helm_slider(0);
    // press below the grip (zone 4, 0x50d420): one step; the value stays because the allocation goes along (0x50bb90 sets per frame amax − allocation)
    e.mouse_move(140, 262);
    e.mouse_button(140, 262, true);
    run(100);
    e.mouse_button(140, 262, false);
    run(200);
    CHECK(e.debug_helm_slider(0) == v0 + 1);
    e.debug_eng_click(300, 470);
    CHECK(!e.station_active());
    CHECK(e.debug_pal(10).r == pal10.r && e.debug_pal(10).g == pal10.g && e.debug_pal(10).b == pal10.b);   // 0x54ff40 on leaving
}

TEST("Helm station 0x414850: detection level switches the list, target lock 0x414520/0x4145c0 sets the sub target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    me->subtarget = {};
    CHECK(e.debug_open_station(3));
    e.debug_eng_click(320, 393);                 // CONTINUE (0x528d00): selectable target
    const int q = me->combat.target;
    CHECK(q >= 0);
    if (q < 0) return;
    auto* tg = e.debug_ship(q);
    auto place = [&](double d) { tg->flight.pos = {me->flight.pos[0] + d, me->flight.pos[1], me->flight.pos[2]}; };
    place(1000);
    run(100);
    // list line 0 (363,342), level 1: 0x416230 notes the index; the viewer flies to the part animation, only state 9 starts the
    // lock (0x413d08 → 0x414520, sub target cleared 0x4145a3), whose end sets the sub target (0x4145c0)
    e.debug_eng_click(368, 347);
    CHECK(me->subtarget.type == 0 && e.debug_helm_lock() == 1);
    bool nine = false, lock_before_nine = false;
    for (int k = 0; k < 400 && me->subtarget.type == 0; ++k) {
        place(1000); run(20);
        nine = nine || e.debug_helm_view().state == 9 || e.debug_helm_view().state == 1;
        lock_before_nine = lock_before_nine || (!nine && e.debug_helm_lock() != 1);
    }
    CHECK(nine && !lock_before_nine);
    CHECK(me->subtarget.type == 1 && me->subtarget.owner == q);
    const int first = me->subtarget.idx;
    CHECK(first >= 0 && tg->power.res[size_t(first)].parent < 0);
    place(30000); run(100);                      // level 7: list removed, sub target stays
    e.debug_eng_click(496, 347);                 // line 1 no longer exists
    run(100);
    CHECK(me->subtarget.type == 1 && me->subtarget.idx == first);
    place(1000); run(100);                       // back to level ≤ 3: preselection of the root resource, 0x4145c0 sets it again
    CHECK(me->subtarget.type == 1 && me->subtarget.idx == first);
    CHECK(e.debug_helm_view().state == 7 && e.debug_helm_view().anim.own_pos);   // 0x4670a0: last frame without flight, state 8 → 7
    {   // model pad ZoomIn (290,337) in kind 1: 0x416250 → 0x53de00 → 0x466fb0(0.05), distance · 0.95
        const double d0 = e.debug_helm_dist();
        e.debug_eng_click(295, 341);
        CHECK(std::abs(e.debug_helm_dist() - d0 * 0.95) < 1e-4);
    }
    if (const char* shot = std::getenv("SFA_SHOT_DIR")) {
        const auto png = sfa::formats::write_png(e.frame());
        std::ofstream(std::string(shot) + "/helm_view.png", std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    }
    e.debug_eng_click(300, 470);
}

TEST("Helm station picture: edge image with wborder, fill black through table 0, blinking while locking, list pictures and removal (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    me->subtarget = {};
    CHECK(e.debug_open_station(3));
    e.debug_eng_click(320, 393);                 // WEITER
    const int q = me->combat.target;
    CHECK(q >= 0);
    if (q < 0) return;
    auto* tg = e.debug_ship(q);
    auto place = [&] { tg->flight.pos = {me->flight.pos[0] + 1000, me->flight.pos[1], me->flight.pos[2]}; };
    place(); run(200);
    struct Px { int r, g, b; };
    auto px = [&](const sfa::formats::Rgba& f, int x, int y) { const size_t i = (size_t(y) * 640 + size_t(x)) * 4; return Px{f.data[i], f.data[i + 1], f.data[i + 2]}; };
    auto same = [](Px a, sfa::formats::Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    const auto ink = e.debug_hud_rgb(0, 0, 0), red = e.debug_hud_rgb(31, 0, 0);
    auto count = [&](const sfa::formats::Rgba& f, int x0, int y0, int w, int h, sfa::formats::Rgb c) {
        int n = 0;
        for (int y = y0; y < y0 + h; ++y) for (int x = x0; x < x0 + w; ++x) n += same(px(f, x, y), c);
        return n;
    };
    {   // state 1: ground of the view and clear field of the status line in (0,0,0) through table 0 (0x5466d0), target as edge image in base green,
        // above it wborder with red marks (0x414100 → 0x468180)
        const auto f = e.frame();
        CHECK(same(px(f, 264, 300), ink));
        CHECK(same(px(f, 262, 127), ink));
        int edges = 0;   // edges lit in steps (0x584b30): greenish, no face
        for (int y = 131; y < 312; ++y) for (int x = 262; x < 440; ++x) { const Px c = px(f, x, y); edges += c.g > c.r + 40 && c.g > c.b + 40; }
        CHECK(edges > 50);
        CHECK(count(f, 262, 131, 178, 181, red) > 20);
    }
    {   // level 9–11 (0x414a6c): view cleared with index 0 (0x5466d0 without colour switch), SDB 99 green, wborder2 above it
        tg->flight.pos = {me->flight.pos[0] + 200000, me->flight.pos[1], me->flight.pos[2]};
        run(100);
        const auto f = e.frame();
        CHECK(same(px(f, 264, 300), e.debug_pal(0)));
        CHECK(count(f, 262, 131, 178, 181, e.debug_hud_rgb(0, 31, 0)) > 10);
        place(); run(200);
    }
    // list line 0 (0x416230): selected cyan from wbuttons (0,14), locking blinks (0x414400 every 250 ms, counter 10)
    e.debug_eng_click(368, 347);
    bool off = false, on_again = false;
    uint32_t t2 = 0;
    for (int k = 0; k < 300 && e.debug_helm_lock() != 3; ++k) {
        place(); run(20);
        if (e.debug_helm_lock() != 2) continue;
        if (!t2) t2 = t;
        const int n = count(e.frame(), 261, 114, 178, 14, red);
        if (t - t2 >= 300 && t - t2 < 450) off = off || n == 0;
        if (t - t2 >= 550 && t - t2 < 700) on_again = on_again || n > 0;
    }
    CHECK(t2 != 0 && off && on_again);
    {
        const auto f = e.frame();
        CHECK(!same(px(f, 370, 350), ink));   // line picture set
    }
    // way to the map: removal of the list clears (363,342)–(615, 342 + (n+1)·7) with fill black
    {   // pointer default.mdf converted into the palette of the helm (0x413bca → 0x450370): PO32000 index 5 (222,156,32) → table 0 at RGB555 (27,19,4)
        const auto want = e.debug_hud_rgb(27, 19, 4);
        e.mouse_move(600, 300); run(20);
        const auto without = e.frame();
        e.mouse_move(580, 300); run(20);
        const auto with = e.frame();
        bool found = false;
        for (int y = 295; y < 335; ++y)
            for (int x = 560; x < 600; ++x) {
                const Px a = px(without, x, y), b = px(with, x, y);
                if (a.r == b.r && a.g == b.g && a.b == b.b) continue;
                found = found || same(b, want);
            }
        CHECK(found);
    }
    e.debug_eng_click(306, 422);                 // ScanToggle → map
    run(100);
    CHECK(e.debug_helm_list_clear() > 0);
    {
        const auto f = e.frame();
        CHECK(same(px(f, 370, 345), ink));
    }
    e.debug_eng_click(300, 470);
}

TEST("Helm station: target change from the target view does not overwrite NO TARGET, map labels only after a map click (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    CHECK(e.debug_open_station(3));
    const auto red = e.debug_hud_rgb(31, 0, 0);
    auto status_red = [&] {
        const auto f = e.frame();
        int n = 0;
        for (int y = 114; y < 128; ++y)
            for (int x = 261; x < 439; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                n += f.data[i] == red.r && f.data[i + 1] == red.g && f.data[i + 2] == red.b;
            }
        return n;
    };
    // continue to a ship target (target view), then on until no ship is the target any more: the view closes in the same
    // frame tick (0x41485f → 0x414170 ends the blink timer), NO TARGET stays invisible
    e.debug_eng_click(320, 393);
    run(100);
    CHECK(!e.debug_helm_map());
    for (int k = 0; k < 20 && !e.debug_helm_map(); ++k) { e.debug_eng_click(320, 393); run(40); }
    CHECK(e.debug_helm_map());
    CHECK(status_red() == 0);
    CHECK(e.debug_helm_map_sel() == -1);   // map setup 0x414717 clears the selection; 0x539150 never calls the helm
    // mouse loop 0x539640: the first short click only switches on the choice mode, the second chooses (here the own ship in the middle);
    // a long press with movement turns the map and chooses nothing, a press outside ends the choice mode
    e.debug_eng_click(350, 220); run(40);
    CHECK(e.debug_helm_map_sel() == -1);
    e.debug_eng_click(350, 220); run(40);
    CHECK(e.debug_helm_map_sel() == e.player());
    {
        const auto m0 = e.debug_helm_lm_matrix();
        e.mouse_move(350, 220); e.mouse_button(350, 220, true); run(100);
        e.mouse_move(380, 230); run(100);
        e.mouse_button(380, 230, false); run(40);
        CHECK(e.debug_helm_lm_matrix() != m0);
        CHECK(e.debug_helm_map());
    }
    // if the map stays open (no ship target before), the message stays (0x416170, 2 s)
    if (me->combat.target < 0 || e.debug_ship(me->combat.target) == nullptr || e.debug_ship(me->combat.target)->def.id.empty()) {
        e.debug_eng_click(306, 422);             // ScanToggle without ship target: NO TARGET
        run(40);
        CHECK(status_red() > 0);
    }
    e.debug_eng_click(300, 470);
}

TEST("gfx_fit with a section (0x53dfd0) and button size (0x5476c0): pad bottom 40 → 41 wide; opaque FLC pictures (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/GFX/GUIDE.PCX")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    const auto* full = e.debug_gfx_fit("guide", 0, 0, true);
    const auto* part = e.debug_gfx_fit("guide", 41, 20, true, 8, 59, 40, 20);
    CHECK(full != nullptr && part != nullptr);
    if (!full || !part) return;
    CHECK(part->width == 41 && part->height == 20);
    auto eq = [&](int px_, int py_, int fx, int fy) {
        const size_t a = (size_t(py_) * size_t(part->width) + size_t(px_)) * 4, b = (size_t(fy) * size_t(full->width) + size_t(fx)) * 4;
        return std::equal(part->data.begin() + std::ptrdiff_t(a), part->data.begin() + std::ptrdiff_t(a + 4), full->data.begin() + std::ptrdiff_t(b));
    };
    bool ok = true;
    for (int y = 0; y < 20; ++y) {
        ok = ok && eq(0, y, 8, 59 + y) && eq(40, y, 8 + 39, 59 + y);   // column 40 ← source 40·40/41 = 39
        for (int x = 1; x < 40; ++x) ok = ok && eq(x, y, 8 + x * 40 / 41, 59 + y);
    }
    CHECK(ok);
    // index 0 transparent (default) or opaque (helmicon)
    const auto* tr = e.debug_anim_frame("helmicon.flc", 0, false);
    const auto* op = e.debug_anim_frame("helmicon.flc", 0, true);
    CHECK(tr != nullptr && op != nullptr);
    if (!tr || !op) return;
    CHECK(tr->data[3] == 0 && op->data[3] == 255);   // point (0,0) has index 0
}

TEST("Science station (0x5077d0): scanning without target reports, target choice, leave (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(4));
    e.debug_eng_click(600, 132);                 // NextTarget
    e.debug_eng_click(560, 132);
    e.debug_eng_click(560, 130);
    e.debug_eng_click(300, 470);
    CHECK(!e.station_active());
}

TEST("Science picture: range buttons latch (entry SHORT 0x5084fe, 0x509590/0x5095e0/0x509630), fill black through table 0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(4));
    run(100);
    auto px = [&](const sfa::formats::Rgba& f, int x, int y) {
        const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
        return sfa::formats::Rgb{f.data[i], f.data[i + 1], f.data[i + 2]};
    };
    auto same = [](sfa::formats::Rgb a, sfa::formats::Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    // button ground on the left in the button (without lettering): latched (0,122) brighter than normal (0,106)
    auto down = [&](const sfa::formats::Rgba& f) {
        int n = -1, k = 0;
        const sfa::formats::Rgb a = px(f, 72 + 3, 285), b = px(f, 128 + 3, 285), c = px(f, 184 + 3, 285);
        const sfa::formats::Rgb v[3] = {a, b, c};
        for (; k < 3; ++k) if (!same(v[k], v[(k + 1) % 3]) && !same(v[k], v[(k + 2) % 3])) n = k;
        return n;
    };
    {
        const auto f = e.frame();
        CHECK(down(f) == 1);                                       // SHORT on entry
        CHECK(same(px(f, 620, 330), e.debug_hud_rgb(0, 0, 0)));    // data field 0x5466d0 in (0,0,0) through table 0
    }
    e.debug_eng_click(156, 285); run(40); CHECK(down(e.frame()) == 1);   // another click leaves SHORT standing
    e.debug_eng_click(212, 285); run(40); CHECK(down(e.frame()) == 2);   // LANG
    e.debug_eng_click(100, 285); run(40); CHECK(down(e.frame()) == 0);   // SYST.
    e.debug_eng_click(156, 285); run(40); CHECK(down(e.frame()) == 1);
}

TEST("Library (Libstat.c): index with 333 topics, load topic, follow cross reference, back to science (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(5));
    CHECK(e.debug_library_entries() == 333);
    e.debug_eng_click(520, 135);                 // first line of the main list
    e.debug_eng_click(150, 350);                 // WISSEN → Science
    CHECK(e.station_active());
    e.debug_eng_click(300, 470);
    CHECK(!e.station_active());
}

TEST("Library: cross reference (source 1, 0x43e1d0) shows the topic, main list and cross reference list stay, the reference is selected (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(5));
    // search the first topic with a cross reference, then click the first reference (field 496,270)
    for (int row = 0; row < 8 && e.debug_library_cross().empty(); ++row) { e.debug_eng_click(540, 133 + 10 * row); run(40); }
    CHECK(!e.debug_library_cross().empty());
    if (e.debug_library_cross().empty()) return;
    const std::string want = e.debug_library_cross()[0];
    const auto cross_before = e.debug_library_cross_list();
    const int sel_before = e.debug_library_sel();
    e.debug_eng_click(540, 274); run(40);
    CHECK(strcasecmp(e.debug_library_topic().c_str(), want.c_str()) == 0);
    CHECK(e.debug_library_sel() == sel_before);              // 0x43e6c9: source 1 leaves the main list
    CHECK(e.debug_library_cross_list() == cross_before);     // and the cross reference list standing
    CHECK(e.debug_library_cross_sel() == 0);
}

TEST("Science: model control cross as 0x53de00 – holding turns (0x466fa0, tick 0x467120), release stops, zoom 0x466fb0 in 0.5r…4r (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(4));
    run(100);
    const auto r0 = e.debug_science_view();
    run(200);
    CHECK(e.debug_science_view() == r0);           // base 0x466970: turn rates 0, no self rotation
    e.mouse_move(428, 336); e.mouse_button(428, 336, true); run(200);   // ShipPanRight (418,316,20×41)
    const auto r1 = e.debug_science_view();
    CHECK(r1 != r0);
    e.mouse_button(428, 336, false); run(100);
    const auto r2 = e.debug_science_view();
    run(200);
    CHECK(e.debug_science_view() == r2);           // release: turn rates 0
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(40); e.mouse_button(x, y, false); run(40); };
    click(408, 329);                                // ShipZoomIn (395,323,27×14): distance · (1 − 0.05)
    CHECK(std::fabs(e.debug_science_dist() - 1.75 * 0.95) < 1e-9);
    for (int i = 0; i < 40; ++i) click(408, 329);   // never below 0.5 · radius
    CHECK(e.debug_science_dist() >= 0.5);
    for (int i = 0; i < 80; ++i) click(408, 342);   // ShipZoomOut (395,336,27×13): never above 4 · radius
    CHECK(e.debug_science_dist() <= 4.0);
    CHECK(e.debug_science_dist() > 3.0);
    // holding (0x5539d1): event 0 again after > 250 ms, with grown z (0.05 → 0.10)
    const double d0 = e.debug_science_dist();
    e.mouse_move(408, 329); e.mouse_button(408, 329, true); run(240);
    CHECK(std::fabs(e.debug_science_dist() - d0 * 0.95) < 1e-9);
    run(40);
    CHECK(std::fabs(e.debug_science_dist() - d0 * 0.95 * 0.90) < 1e-9);
    e.mouse_button(408, 329, false); run(400);
    CHECK(std::fabs(e.debug_science_dist() - d0 * 0.95 * 0.90) < 1e-9);
}

TEST("Science: dragging in the target picture turns the model (0x467120 state 5/6), release keeps the momentum, right button does not turn (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(4));
    run(100);
    const auto r0 = e.debug_science_view();
    e.mouse_move(360, 220); e.mouse_button(360, 220, true, 2); run(60);   // right button: mask 5 MK_LBUTTON only (0x5539b1)
    e.mouse_move(390, 230); run(100);
    e.mouse_button(390, 230, false, 2); run(100);
    CHECK(e.debug_science_view() == r0);
    e.mouse_move(360, 220); e.mouse_button(360, 220, true); run(60);      // press in the window (252,151,216×142)
    CHECK(e.debug_science_view() == r0);
    e.mouse_move(362, 220); run(100);              // first movement: state 5, in the tick state 6 (last mouse = mouse)
    CHECK(e.debug_science_view() == r0);
    e.mouse_move(380, 226); run(20);               // state 6: turn step 0x466eb0(delta)
    const auto r1 = e.debug_science_view();
    CHECK(r1 != r0);
    run(200);
    CHECK(e.debug_science_view() == r1);           // mouse stands: delta 0, no rates
    for (int i = 1; i <= 5; ++i) { e.mouse_move(380 + 10 * i, 226); run(20); }
    e.mouse_move(440, 226); e.mouse_button(440, 226, false); run(20);   // release: rates = momentum 0x6026c8/0x6026d0
    const auto r2 = e.debug_science_view();
    run(200);
    const auto r3 = e.debug_science_view();
    CHECK(r3 != r2);                               // keeps turning in the tick
    e.mouse_move(300, 200); e.mouse_button(300, 200, true); run(40);   // press in the window: rates 0
    e.mouse_button(300, 200, false); run(20);
    const auto r4 = e.debug_science_view();
    run(200);
    CHECK(e.debug_science_view() == r4);
}

TEST("Science: click into the target picture without a resource hit releases the selection (0x46750f → state 5), a hit on a resource with part animation selects it (0x4678b8) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(40); e.mouse_button(x, y, false); run(40); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(4));
    run(100);
    click(120, 305);                               // Listenzeile 0
    CHECK(!e.debug_science_sel().empty());
    click(253, 152);                               // window corner (rx 1, ry 1): no polygon
    CHECK(e.debug_science_sel().empty());
    const auto r0 = e.debug_science_view();
    bool picked = false;
    for (int y = 160; y < 290 && !picked; y += 6)
        for (int x = 260; x < 466 && !picked; x += 6) { click(x, y); picked = !e.debug_science_sel().empty(); }
    CHECK(picked);
    CHECK(e.debug_science_view() == r0);           // clicking without movement does not turn
}

TEST("Science: target change releases the resource selection (0x509ef5–0x509f01: [0x603400] = −1) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(40); e.mouse_button(x, y, false); run(40); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(4));
    run(100);
    click(120, 305);                               // list line 0 of the own ship
    CHECK(!e.debug_science_sel().empty());
    run(500);
    CHECK(!e.debug_science_sel().empty());         // without target change it stays
    int other = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (int(i) != e.player() && e.ships()[i].combat.alive) { other = int(i); break; }
    CHECK(other >= 0);
    if (other < 0) return;
    e.debug_cmd("con target " + std::to_string(other));
    run(100);
    CHECK(e.debug_science_sel().empty());
}

TEST("Engineering: click into the model without a resource hit releases the line selection (state 5, 0x40d392), a hit on a resource with part animation selects it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(40); e.mouse_button(x, y, false); run(40); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(2));
    run(100);
    auto settle = [&] { for (int k = 0; k < 200 && (k < 2 || e.debug_eng_view().state != 7); ++k) run(40); };   // choice only in state 7 (0x40d33e)
    click(329, 251);                               // Energiezeile 0
    settle();
    CHECK(!e.debug_eng_sel().empty());
    click(64, 145);                                // window corner (rx 1, ry 1): no polygon
    CHECK(e.debug_eng_sel().empty());
    bool picked = false;
    for (int y = 150; y < 320 && !picked; y += 6)
        for (int x = 70; x < 258 && !picked; x += 6) { click(x, y); settle(); picked = !e.debug_eng_sel().empty(); }
    CHECK(picked);
}

TEST("Library: ship topic loads the class by Name: of the .SHP (0x510870/0x5273a0) and turns it in the viewer (0x467120, 24/6) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(5));
    const size_t ships = e.debug_ship_count();
    e.debug_library_select("Bird of Prey");    // Type: ship / Data: Bird of Prey
    CHECK(e.debug_library_ship() != nullptr);
    if (e.debug_library_ship()) CHECK(e.debug_library_ship()->name == "Bird of Prey");
    CHECK(e.debug_ship_count() == ships);    // the preview ship does not belong to the world
    const auto r0 = e.debug_library_view();
    run(200);
    CHECK(e.debug_library_view() != r0);       // turns by itself
    const auto img = e.frame();                 // picture field (16,111) 230×180 shows the model, not black
    int lit = 0;
    for (int y = 111; y < 291; ++y) for (int x = 16; x < 246; ++x) { const size_t i = (size_t(y) * 640 + size_t(x)) * 4; if (img.data[i] | img.data[i + 1] | img.data[i + 2]) ++lit; }
    CHECK(lit > 500);
    e.debug_library_select("AMC");              // picture topic: preview ship closed (0x43e230)
    CHECK(e.debug_library_ship() == nullptr);
}

TEST("Library: scroll bar as 0x50c050 – arrow ±1, repetition after 500 ms, track ± page, drag thumb after 0x50d6a0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/LIBRARY/INDEXG.DBI")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(5));
    auto press = [&](int x, int y, uint32_t ms) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(ms); e.mouse_button(x, y, false); run(100); };
    press(620, 250, 100);                       // arrow down, short: one step
    CHECK(e.debug_library_scroll() == 1);
    press(620, 130, 100);                       // arrow up
    CHECK(e.debug_library_scroll() == 0);
    press(620, 250, 1000);                      // held: from 500 ms one step per query (≥ 33 ms)
    const int held = e.debug_library_scroll();
    CHECK(held > 5 && held < 20);
    press(620, 200, 60);                        // track below the thumb: one page (V lines) further
    const int page = e.debug_library_scroll() - held;
    CHECK(page > 1 && page < 15);
    const int t0 = 140 + 96 * e.debug_library_scroll() / (333 - page);   // thumb up (0x50d6d0), V = page size
    e.mouse_move(620, t0 + 4); e.mouse_button(620, t0 + 4, true); run(100);
    e.mouse_move(620, 300); run(100);           // thumb dragged beyond the end of the track → maximum
    CHECK(e.debug_library_scroll() == 333 - page);
    e.mouse_move(620, 140 + 4 + 48); run(100);  // centre of the track (offset 48 of 96)
    CHECK(e.debug_library_scroll() == (333 - page) * 48 / 96);
    e.mouse_button(620, 192, false); run(100);
    // mouse wheel (port addition): 3 lines per notch over list or bar, limited
    const int s0 = e.debug_library_scroll();
    e.mouse_move(550, 200); e.mouse_wheel(-2);
    CHECK(e.debug_library_scroll() == s0 + 6);
    e.mouse_move(620, 200); e.mouse_wheel(1);
    CHECK(e.debug_library_scroll() == s0 + 3);
    e.mouse_move(300, 200); e.mouse_wheel(1);
    CHECK(e.debug_library_scroll() == s0 + 3);
    e.mouse_move(550, 200); e.mouse_wheel(-1000);
    CHECK(e.debug_library_scroll() == 333 - page);
}

TEST("Story: choice window of the ship choice as in the original – film at y 60, dlg3x3 frame, font 100, margins 14/12, movies.pal (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g01/g01ca007.mve")) SKIP("no film g01");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(2000); e.key(41); run(1500);                        // film message skipped → ground menu SAVE GAME
    CHECK(count(e, "mainmenu(set 2)") == 1);
    e.mouse_move(520, 273); e.mouse_button(520, 273, true); run(200); e.mouse_button(520, 273, false); run(3000);   // CONTINUE → film of the admiral
    e.key(41); run(3000);                                   // film skipped → choice
    e.mouse_move(600, 470); run(100);
    const auto f = e.frame();
    auto px = [&](int x, int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    auto rgb = [](int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; };
    // samples from the original picture (Wine, RGB565): bar, frame ring, window inside, text of the first option (gdb: 0x406c40 with 170/320/300/82)
    CHECK(px(5, 5) == rgb(0, 0, 0) && px(5, 470) == rgb(0, 0, 0));
    CHECK(px(181, 320) == rgb(0, 0, 255) && px(181, 321) == rgb(0, 0, 222));
    CHECK(px(200, 360) == rgb(0, 0, 0));
    int white = 0;
    for (int y = 332; y < 345; ++y) for (int x = 184; x < 440; ++x) if (px(x, y) == rgb(255, 255, 255)) ++white;
    CHECK(white == 201);                                    // white text pixels of the first line in the original
    e.mouse_move(250, 337); run(100);                       // mouse over the first option: index 0x17 (gdb: flag 0x2010017)
    const auto g = e.frame();
    // after the main menu the pointer is startrek.mdf (0x44c1fb, 32×32, hot spot 16/3) and covers some text pixels: compared is outside
    // its rectangle – every white text pixel visible there turns orange
    auto under_pointer = [](int x, int y) { return x >= 250 - 16 && x < 250 + 16 && y >= 337 - 3 && y < 337 + 29; };
    int orange = 0, white_vis = 0;
    for (int y = 332; y < 345; ++y) for (int x = 184; x < 440; ++x) {
        if (under_pointer(x, y)) continue;
        const uint8_t* p = &g.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3) == rgb(230, 166, 33)) ++orange;   // original: 201 pixels (230, 166, 33)
        if (px(x, y) == rgb(255, 255, 255)) ++white_vis;
    }
    CHECK(white_vis > 150);                                 // 201 minus the pixels under the pointer rectangle
    CHECK(orange == white_vis);
}

TEST("Story: info line at the top at mission start and menu from flight as in the original – window y 1..17, frame 0x44c8d0, font 100 white; ESC in flight shows main.gfx, CONTINUE back (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g01/g01ca007.mve")) SKIP("no film g01");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(2000); e.key(41); run(1500);
    e.mouse_move(520, 273); e.mouse_button(520, 273, true); run(200); e.mouse_button(520, 273, false); run(3000);
    e.key(41); run(3000);
    e.key(44); click_option(e, 0);                                              // Oberth → Missionsstart
    for (int i = 0; i < 2000 && count(e, "radio (M'Giia)") == 0; ++i) run(100);
    run(800);                                               // original picture about 0.8 s after the message
    CHECK(count(e, "radio (M'Giia)") == 1);
    const auto f = e.frame();
    auto px = [&](int x, int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    auto rgb = [](int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; };
    // samples from the original picture (Wine, neu/v1.png): corners 2 x 2, edge, text
    CHECK(px(0, 1) == rgb(16, 16, 140) && px(1, 1) == rgb(33, 45, 222) && px(1, 2) == rgb(16, 16, 140));
    CHECK(px(2, 1) == rgb(82, 85, 255));
    CHECK(px(639, 17) == rgb(16, 16, 140) && px(638, 17) == rgb(33, 45, 222) && px(639, 16) == rgb(16, 16, 140));
    CHECK(px(5, 10) == rgb(255, 255, 255));
    long sum = 0;
    for (int y = 1; y < 18; ++y) for (int x = 0; x < 640; ++x) sum += px(x, y);
    CHECK(sum == 70782461);                                 // sum of the RGB565 values of lines 1..17 in the original
    // ESC in flight: menu from the space branch (0x44bf64) with main.gfx in the flight palette; samples from the original (neu/f3.png)
    for (int i = 0; i < 300 && count(e, "radio (Corin)") == 0; ++i) run(100);   // M01RO501 (dialog, 12 s) before Corin's message (Wine/gdb)
    run(5500);                                              // info lines run out (5 s), as in the original picture
    const auto before = e.frame();
    const auto menus = count(e, "mainmenu(set 1)");
    e.key(41); run(500);
    CHECK(count(e, "mainmenu(set 1)") == menus + 1);
    const auto m = e.frame();
    auto mpx = [&](int x, int y) { const uint8_t* p = &m.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    CHECK(mpx(5, 5) == rgb(25, 28, 25) && mpx(30, 30) == rgb(25, 24, 16) && mpx(320, 470) == rgb(115, 113, 99) && mpx(630, 240) == rgb(115, 113, 99));
    e.mouse_move(520, 145); e.mouse_button(520, 145, true); run(200); e.mouse_button(520, 145, false); run(500);   // WEITER
    const auto w = e.frame();
    auto same = [&](int x, int y) { const size_t k = (size_t(y) * 640 + size_t(x)) * 4; return std::equal(&w.data[k], &w.data[k + 3], &before.data[k]); };
    CHECK(same(5, 5) && same(320, 470) && same(30, 30));    // the cockpit again in the flight palette (0x54ff40 at 0x44c135); bridge frame unmoved
}

TEST("Menu 12 (RESTART): two text fields font 102 with shrinking, second line single as in the original (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.debug_cmd("menu 0 12");
    e.update(100);
    const auto f = e.frame();
    auto q = [](const uint8_t* p) { return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    const int green = (8 >> 3) << 11 | (251 >> 2) << 5 | 8 >> 3;
    auto band = [&](int y0, int y1) {
        int n = 0;
        for (int y = y0; y < y1; ++y) for (int x = 50; x < 410; ++x) if (q(&f.data[(size_t(y) * 640 + size_t(x)) * 4]) == green) ++n;
        return n;
    };
    // original (Wine, neu/g1.png): 752 / 751 text pixels (8, 251, 8), no third line below (shrinking, 0x44a3d0 does not switch off 0x5485c0)
    CHECK(band(180, 199) == 752);
    CHECK(band(199, 216) == 751);
    CHECK(band(216, 240) == 0);
}

TEST("SAVE GAME: changing the page discards the open name input (ExitSaveMenu 0x4495d0: [0x5fa308] = 0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    e.start("mainmenu.int");
    run(1500);
    e.debug_cmd("menu 2 3");                                 // button set 2 (in the game): LOAD and SAVE
    run(100);
    e.mouse_move(100, 104); e.mouse_button(100, 104, true); run(40); e.mouse_button(100, 104, false); run(40);
    sfa::engine::InputEvent ev; ev.scancode = 40; ev.keycode = 0x0d; e.key_event(ev, true); run(40);
    CHECK(e.debug_menu() && e.debug_menu()->editing());
    auto go = [&](int item) {                                // click the button of the page in the running button set
        const auto& set = sfa::engine::button_set(e.debug_menu()->set());
        for (int i = 0; i < sfa::engine::kButtonSlots; ++i)
            if (set[size_t(i)] == item) {
                const auto r = sfa::engine::button_rect(i);
                const int x = r.x + r.w / 2, y = r.y + r.h / 2;
                e.mouse_move(x, y); e.mouse_button(x, y, true); run(40); e.mouse_button(x, y, false); run(100);
                return true;
            }
        return false;
    };
    CHECK(go(2));                                            // other page (LOAD)
    CHECK(e.debug_menu()->current() == 2);
    CHECK(go(3));                                            // back to SAVE
    CHECK(e.debug_menu()->current() == 3 && !e.debug_menu()->editing() && e.debug_menu()->confirm_mode() == 0);
}

TEST("Name input SAVE GAME: letters and digits by game layout, characters above 0x7f dropped (original under Wine 2026-11-17)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    e.start("mainmenu.int");
    run(1500);
    e.debug_cmd("menu 0 3");                                 // save menu over the main menu (palette as in the original picture)
    run(100);
    auto press = [&](int sc, int kc, bool shift) { sfa::engine::InputEvent ev; ev.scancode = sc; ev.keycode = kc; ev.shift = shift; e.key_event(ev, true); run(40); };
    e.mouse_move(100, 104); e.mouse_button(100, 104, true); run(40); e.mouse_button(100, 104, false); run(40);   // choose first line
    CHECK(e.debug_menu() && !e.debug_menu()->editing());     // a click alone opens no input
    press(40, 0x0d, false);                                   // enter: input in the selected line
    CHECK(e.debug_menu() && e.debug_menu()->editing());
    press(4, 'a', false); press(4, 'a', true);                // a, ⇧a
    press(32, '3', true);                                     // ⇧3: DE 0xa7 → discarded
    press(32, '3', false); press(36, '7', true);              // 3, ⇧7: DE 0xa6 → discarded
    press(30, '1', true);                                     // ⇧1: !
    CHECK(e.debug_menu()->edit_text() == "aA3!");
    press(45, '-', true); press(55, '.', true);               // ⇧ß: ?, ⇧.: : (table 0x611990, DE)
    press(28, 'y', false); press(29, 'z', false);             // DIK 0x15 / 0x2c: in the DE layout z / y
    press(47, '[', false);                                    // DIK 0x1a: ü (0xfc) → dropped
    CHECK(e.debug_menu()->edit_text() == "aA3!?:zy");
    press(46, '=', false); press(8, 'e', false);              // dead key ´ (0x55c000) + e → é (0xe9) → dropped, no "e"
    press(46, '=', false); press(27, 'x', false);             // ´ + x: first ´ (0xb4, dropped), then x
    CHECK(e.debug_menu()->edit_text() == "aA3!?:zyx");
    // input field (0x449090 → 0x548500): ground table 0 at (5, 0, 0), in the original picture (49, 12, 0), height = font height (y 99..111)
    const auto f = e.frame();
    auto px = [&](int x, int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    const int bg = (49 >> 3) << 11 | (12 >> 2) << 5;
    CHECK(px(150, 99) == bg && px(150, 111) == bg && px(150, 112) != bg);
    // blinking 0x540f79: when drawing, if ≥ 500 ms have passed since the last change, toggle (not by clock time)
    auto lit = [&]() { const auto g = e.frame(); int n = 0;
        for (int y = 99; y < 112; ++y) for (int x = 50; x < 228; ++x) n += g.data[(size_t(y) * 640 + size_t(x)) * 4] > 200;
        return n; };
    int prev = lit(), toggles = 0;
    for (int i = 0; i < 40 && toggles == 0; ++i) { run(20); const int n = lit(); if (n != prev) ++toggles; prev = n; }   // wait for the first change
    CHECK(toggles == 1);
    run(480); CHECK(lit() == prev);                           // 480 ms later: no change yet
    run(1500); const int once = lit(); CHECK(once != prev);   // 1.5 s without drawing, then one frame: exactly one change
    run(20); CHECK(lit() == once);
}

TEST("Menu button pressed shows picture A, change only on release (0x55a490; original under Wine 2026-11-17, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    auto px = [&](int x, int y) { const auto f = e.frame(); const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    auto rgb = [](int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; };
    CHECK(px(520, 200) == rgb(25, 134, 33));                        // SETTINGS normal: picture B
    e.mouse_move(520, 209); e.mouse_button(520, 209, true); run(500);
    CHECK(px(520, 200) == rgb(49, 186, 66));                        // held: picture A, menu not changed yet
    CHECK(px(470, 305) == rgb(25, 134, 33));                        // CREDITS stays B
    e.mouse_button(520, 209, false); run(500);
    e.mouse_move(630, 470); run(100);
    CHECK(px(470, 113) == rgb(49, 186, 66));                        // after release VIDEO (first button of the option column latched)
}

TEST("Menu VIDEO through SETTINGS as in the original: difficulty buttons opaque (corners black), track opt_fill through table 0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(520, 209); e.mouse_button(520, 209, true); run(60); e.mouse_button(520, 209, false); run(500);   // EINSTELLUNGEN → VIDEO
    e.mouse_move(630, 470); run(100);
    const auto f = e.frame();
    auto px = [&](int x, int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    auto rgb = [](int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; };
    // original picture t01: corners of the buttons without flag 0x20 opaque in palette colour 0 (0x55b00c → 0x54e150), next to it the background
    CHECK(px(51, 301) == rgb(0, 0, 0) && px(222, 301) == rgb(0, 0, 0) && px(51, 350) == rgb(0, 0, 0));
    CHECK(px(50, 301) == rgb(0, 4, 0));
    // track: opt_fill index 13 (31, 31, 28) → table 0 → index 12 (original (25, 24, 25), not index 13 (25, 28, 25))
    CHECK(px(280, 302) == rgb(25, 24, 25) && px(283, 310) == rgb(25, 24, 25) && px(276, 300) == rgb(0, 49, 0));
}

TEST("Gamma as in the original (0x54f350): table i^g over the 6 bit palette, frame at 1.49 as the original picture (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(520, 209); e.mouse_button(520, 209, true); run(60); e.mouse_button(520, 209, false); run(500);   // EINSTELLUNGEN → VIDEO
    e.mouse_move(323, 305); e.mouse_button(323, 305, true); run(60); e.mouse_move(420, 305); run(60); e.mouse_button(420, 305, false); run(200);   // grip all the way to the right
    e.mouse_move(630, 470); run(100);
    const auto f = e.frame();
    auto px = [&](int x, int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3; };
    auto rgb = [](int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; };
    // original under Wine (2026-11-17), grip dragged, \"Gamma: 1.49\": frame pixel before → after
    CHECK(px(0, 0) == rgb(107, 105, 74));        // before (33, 36, 25)
    CHECK(px(105, 7) == rgb(74, 57, 41));        // before (25, 24, 16)
    CHECK(px(637, 14) == rgb(181, 182, 140));    // before (49, 53, 41)
    CHECK(px(630, 21) == rgb(165, 206, 123));    // before (49, 57, 41)
    CHECK(px(637, 21) == rgb(255, 255, 230));    // before (66, 69, 58): green 17 → 63 (limit)
}

TEST("Main menu: OPENING plays with the dialog system switched off too (0x44a025–0x44a063: 0x40c2b0(1) around the film) (only with game data and film)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g00/G00KI002.MVE")) SKIP("no film g00");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(630, 470); run(100);
    const auto before = e.frame();
    e.debug_set_history(-1);
    e.mouse_move(480, 101 + 32 * 5 + 10); run(100);
    e.mouse_button(480, 101 + 32 * 5 + 10, true); run(60);
    e.mouse_button(480, 101 + 32 * 5 + 10, false); run(500);
    CHECK(count(e, "film message") == 1);
    CHECK(e.debug_history() == 0);                            // 0x449fdf: 0x40abc0(0)
    // after the film (a key aborts): palette back (0x54fec0 saves, 0x54e820 / 0x54e980(0x5d0d98) set it again), menu picture as before
    e.key(44); run(1500);
    e.mouse_move(630, 470); run(100);
    const auto after = e.frame();
    size_t diff = 0;   // frame (main.gfx) outside the animation fields (x 52–590, y 60–420): in the original back after the film (Wine o0/o2)
    for (size_t i = 0; i < before.data.size(); i += 4) {
        const size_t x = (i / 4) % 640, y = (i / 4) / 640;
        if (x >= 52 && x <= 590 && y >= 60 && y <= 420) continue;
        diff += before.data[i] != after.data[i] || before.data[i + 1] != after.data[i + 1] || before.data[i + 2] != after.data[i + 2];
    }
    CHECK(diff == 0);
}

TEST("options.cfg as in the original (0x4437f0, Wine 2026-11-17): leave VIDEO, SPEECH off, BACK gives the same file (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_options_cfg_test").string();
    fs::remove_all(dir);
    {
        Engine e("gamefiles/cd1-data");
        e.set_save_dir(dir);
        e.start("mainmenu.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        auto click = [&](int x, int y) { e.mouse_move(x, y); run(60); e.mouse_button(x, y, true); run(60); e.mouse_button(x, y, false); run(500); };
        run(1500);
        click(520, 209);   // EINSTELLUNGEN → VIDEO
        click(520, 146);   // AUDIO: leaving VIDEO writes infospeed (ms · 0.001f ≠ float) and difficulty
        click(320, 134);   // SPEECH off: links SUBTITLES on, 0x46bdb0 writes subtitle and speech
        CHECK(!(e.options().sound_flags & 2) && (e.options().sound_flags & 4));
        click(520, 242);   // ZURÜCK
    }
    std::ifstream f(dir + "/options.cfg", std::ios::binary);
    const std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(got == "infospeed = 5.0\r\n\r\ndifficulty = 0\r\nsubtitle = 1\r\nspeech = 0\r\n");   // file of the original after the same sequence
    f.close();   // Windows does not delete open files
    fs::remove_all(dir);
}

TEST("Network page: net_pro.gfx, protocol TCP/IP, input window and options.cfg tcpaddress/tcpport (port stage 1; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_net_page_test").string();
    fs::remove_all(dir);
    {
        Engine e("gamefiles/cd1-data");
        e.set_save_dir(dir);
        e.start("mainmenu.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        auto click = [&](int x, int y) { e.mouse_move(x, y); run(60); e.mouse_button(x, y, true); run(60); e.mouse_button(x, y, false); run(300); };
        auto px = [&](const auto& f, int x, int y) { const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4]; return std::array<int, 3>{p[0] >> 3, p[1] >> 2, p[2] >> 3}; };
        run(1500);
        click(520, 241);                                    // NETZWERK
        CHECK(e.debug_menu() && e.debug_menu()->current() == 6);
        auto f = e.frame();
        auto blue = [&](const auto& g, int x, int y) { const auto c = px(g, x, y); return c[2] >= 30 && c[0] <= 11 && c[1] <= 22; };   // (82, 85, 255) of the original
        CHECK(blue(f, 44, 200));                            // list frame from net_pro.gfx (original picture net1)
        int red = 0;                                        // selected list entry TCP/IP in red
        for (int y = 99; y < 110; ++y) for (int x = 50; x < 100; ++x) red += px(f, x, y)[0] > 25 && px(f, x, y)[1] < 8;
        CHECK(red > 20);
        click(333, 345);                                    // SETUP
        click(333, 103);                                    // ADRESSE
        f = e.frame();
        CHECK(blue(f, 259, 200) && !blue(f, 258, 200));     // window frame 0x44c8d0 at (259, 166), 150 x 140
        CHECK(px(f, 300, 250) == (std::array<int, 3>{0, 1, 0}));                   // reason [0x62b6d0]
        for (int sc : {30, 31}) { e.key(sc); run(100); }    // "12"
        e.key(40); run(100);                                // Enter
        CHECK(e.options().net_address == "12");
    }
    std::ifstream f(dir + "/options.cfg", std::ios::binary);
    const std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(got == "tcpaddress = 12\r\n\r\ntcpport = 47624\r\n");   // empty line on creation as 0x4438c8
    Engine e2("gamefiles/cd1-data");
    e2.set_save_dir(dir);
    CHECK(e2.options().net_address == "12" && e2.options().net_port == 47624);
    f.close();   // Windows does not delete open files
    fs::remove_all(dir);
}

TEST("Reading options.cfg as 0x445880: comment, white space, upper/lower case, bits, limits of the info duration") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_options_read_test").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        std::ofstream o(dir + "/options.cfg", std::ios::binary);
        o << "; comment\r\nGAMMA   =  1.23\r\ninfospeed = 12.0\r\ndifficulty = 2\r\nspecular = 0\r\nanims = 1\r\nsubtitle = 1\r\nspeech = 0\r\n"
             "musicvolume = 70000\r\nefxvolume = 1234\r\ngamespeed = 0.25\r\ndatapath = c:\\sfa\\\r\n";
    }
    Engine e("gamefiles/cd1-data");
    const sfa::engine::GameOptions def = e.options();
    e.set_save_dir(dir);
    const sfa::engine::GameOptions& o = e.options();
    CHECK(o.gamma == double(1.23f));
    CHECK(o.info_seconds == def.info_seconds);              // 12 is above 10: dropped (0x41669d)
    CHECK((o.flags & 0xe00) == 0x800);
    CHECK(!(o.flags & 0x1) && (o.flags & 0x4000));
    CHECK(!(o.sound_flags & 2) && (o.sound_flags & 4));
    CHECK(o.music_volume == (70000 & 0xffff) && o.sound_volume == 1234);
    CHECK(o.joy_speed == double(0.25f));
    fs::remove_all(dir);
}

TEST("Caps lock as 0x55b6e0: on with the key, off again in layout 0, otherwise off with shift (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    auto key = [&](int sc, bool ctrl = false) { sfa::engine::InputEvent ev; ev.scancode = sc; ev.ctrl = ctrl; e.key_event(ev, true); e.key_event(ev, false); };
    e.console_command("layout 2");
    key(57, true); CHECK(!e.caps_lock());     // with Ctrl: no change
    key(57); CHECK(e.caps_lock());
    key(57); CHECK(e.caps_lock());            // layout ≠ 0: the key does not switch off
    key(225); CHECK(!e.caps_lock());          // shift switches off
    e.console_command("layout 0");
    key(57); CHECK(e.caps_lock());
    key(229); CHECK(e.caps_lock());           // layout 0: shift changes nothing
    key(57); CHECK(!e.caps_lock());
}

TEST("Credits as 0x4060f0/0x406490: lines centred as in the original picture, @hld holds the text, after the period fade out and end (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(480, 101 + 32 * 6 + 10); run(100);           // NACHSPANN
    e.mouse_button(480, 101 + 32 * 6 + 10, true); run(60);
    e.mouse_button(480, 101 + 32 * 6 + 10, false); run(12000);
    // red text bands (x from–to) as in the original under Wine (2026-11-17, picture c2): \"A Brian Fargo Game\" 206–429, \"Alan Pavlish\" 271–364, \"Producer\" 277–358
    const auto f = e.frame();
    std::set<std::pair<int, int>> bands;
    int lo = 640, hi = -1;
    for (int y = 0; y < 480; ++y) {
        int a = 640, b = -1;
        for (int x = 0; x < 640; ++x) {
            const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            if (p[0] > 200 && p[1] < 40 && p[2] < 40) { a = std::min(a, x); b = std::max(b, x); }
        }
        if (b >= 0) { lo = std::min(lo, a); hi = std::max(hi, b); }
        else if (hi >= 0) { bands.insert({lo, hi}); lo = 640; hi = -1; }
    }
    CHECK(bands.count({206, 429}) == 1 && bands.count({271, 364}) == 1 && bands.count({277, 358}) == 1);
    // @hld:2000 (last line): once reached, the text stands; end when now > period (0x405c48)
    sfa::engine::Engine c("gamefiles/cd1-data");
    uint32_t u = 0;
    c.debug_cmd("credits");
    int last = c.debug_credits_y();
    uint32_t still = 0;
    while (c.debug_credits_on() && u < 600000) {
        u += 20; c.update(u);
        if (c.debug_credits_y() != last) { last = c.debug_credits_y(); still = 0; }
        else if (still == 0) still = u;
    }
    CHECK(!c.debug_credits_on());
    // end at the earliest period + fade out (103 passes of 25 ms ≈ 2575 ms), at the latest after the frame pause (3000 ms) and two black passes
    CHECK(u - still > 2000 + 2560 && u - still <= 2000 + 3000 + 3 * 2620);
}

TEST("Credits: click and other keys do not abort, escape fades out, then the menu picture as before (0x405b81, 0x554590/0x5547f0; Wine c0–c3; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(630, 470); run(100);
    const auto before = e.frame();
    e.mouse_move(480, 101 + 32 * 6 + 10); run(100);
    e.mouse_button(480, 101 + 32 * 6 + 10, true); run(60);
    e.mouse_button(480, 101 + 32 * 6 + 10, false); run(3000);
    e.mouse_button(630, 470, true); run(40); e.mouse_button(630, 470, false); run(500);
    e.key(4); run(500);                                       // "a"
    CHECK(e.debug_menu() && e.debug_menu()->current() == 9 && e.debug_menu()->credits_active());
    e.key(41); run(2000);                                     // escape: fade out still running (≈ 2575 ms)
    CHECK(e.debug_menu()->credits_active());
    run(3000);
    CHECK(!e.debug_menu()->credits_active());
    e.mouse_move(630, 470); run(100);
    const auto after = e.frame();
    size_t diff = 0;
    for (size_t i = 0; i < before.data.size(); i += 4) {
        const size_t x = (i / 4) % 640, y = (i / 4) / 640;
        if (x >= 52 && x <= 590 && y >= 60 && y <= 420) continue;
        diff += before.data[i] != after.data[i] || before.data[i + 1] != after.data[i + 1] || before.data[i + 2] != after.data[i + 2];
    }
    CHECK(diff == 0);
}

TEST("Credits music as 0x405780: start EX1 (0x453810), after 90 s request CT1, the fade out lowers the volume, then music off and volume back (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine c("gamefiles/cd1-data");
    if (!c.music().ready()) SKIP("no music tables");
    uint32_t u = 20;
    c.update(u);
    const float gain = c.music_gain();
    c.debug_cmd("credits");
    c.update(u += 20);
    CHECK(c.music().group() == 1 && c.music().wanted() == 1);
    bool changed = false, faded = false;
    float low = gain;
    while (c.debug_credits_on() && u < 600000) {
        c.update(u += 20);
        if (c.music().wanted() == 3) changed = changed || u > 90000;
        if (c.music_gain() < gain) { faded = true; low = std::min(low, c.music_gain()); }
    }
    CHECK(changed);
    CHECK(faded && low < gain * 0.05f);
    CHECK(c.music().group() == -1 && !c.music().playing());
    CHECK(c.music_gain() == gain);
}

TEST("Credits picture order as the original: rand() from 1, window (2) and click sound (1) before the shuffle 0x4067c0 (Wine/gdb 2026-11-17; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    CHECK(e.debug_crt_seed() == 0x0029e2c0u * 214013u + 2531011u);   // after the start window (gdb: 1 → 0x0029e2c0 → …)
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(480, 101 + 32 * 6 + 10); run(100);           // NACHSPANN
    e.mouse_button(480, 101 + 32 * 6 + 10, true); run(60);
    e.mouse_button(480, 101 + 32 * 6 + 10, false); run(500);
    // gdb: seed at the shuffle 0xcae1df84, result (indices of CREDITS.LST)
    const std::vector<int> want = {15, 5, 9, 6, 0, 12, 16, 4, 13, 10, 21, 7, 11, 20, 2, 18, 19, 3, 17, 22, 8, 14, 1};
    CHECK(e.debug_credits_order() == want);
    CHECK(e.debug_crt_seed() == 0x491c86cdu);
}

TEST("Click sounds 0x44ccd0: a button press draws rand() only with a free slot, switching AUDIO ON off still beeps on release, after that no sounds (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto adv = [](uint32_t s, int k) { while (k-- > 0) s = s * 214013u + 2531011u; return s; };
    auto click = [&](int x, int y, uint32_t hold) { e.mouse_move(x, y); run(20); e.mouse_button(x, y, true); run(hold); e.mouse_button(x, y, false); run(20); };
    run(1500);
    uint32_t s = e.debug_crt_seed();
    click(480, 101 + 32 * 3 + 10, 20); run(1000);              // SETTINGS: sound on press
    CHECK(e.debug_crt_seed() == adv(s, 1));
    s = e.debug_crt_seed();
    click(480, 101 + 10, 20);                                  // VIDEO (page 13): press beeps, release 20 ms later finds the slot occupied (shortest sound beepc4: 52 ms)
    CHECK(e.debug_crt_seed() == adv(s, 1));
    run(1000);
    click(480, 101 + 32 + 10, 20); run(1000);                  // AUDIO
    s = e.debug_crt_seed();
    click(320, 106, 1000); run(1000);                          // AUDIO ON off: no sound on press (the switch stays \"pressed\"), release still beeps
    CHECK(e.debug_crt_seed() == adv(s, 1));
    s = e.debug_crt_seed();
    click(480, 101 + 10, 1000); run(1000);                     // without sound: no rand()
    CHECK(e.debug_crt_seed() == s);
}

TEST("Click sounds of the simple buttons (0x55b0a0): beepc on press and release, locked ones only beeper on press (Wine/gdb 2026-12-23, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto adv = [](uint32_t s, int k) { while (k-- > 0) s = s * 214013u + 2531011u; return s; };
    auto click = [&](int x, int y) {   // hold 1 s: the slot 0x5fa4e0 is free again on release; returns: drawn random numbers
        const uint32_t s = e.debug_crt_seed();
        e.mouse_move(x, y); run(20); e.mouse_button(x, y, true); run(1000); e.mouse_button(x, y, false); run(1000);
        for (int k = 0; k < 6; ++k) if (e.debug_crt_seed() == adv(s, k)) return k;
        return -1;
    };
    run(1500);
    CHECK(click(520, 177) == 2);                               // MISSIONS: press 0x55b0e2, release 0x55b101
    CHECK(click(140, 104) == 0);                               // line \"create mission\": list, not a button
    CHECK(click(330, 335) == 2);                               // LADEN
    CHECK(e.debug_menu()->current() == 19);
    CHECK(click(345, 377) == 1);                               // CONTINUE without teams: locked
    CHECK(click(175, 216) == 2);                               // ADD
}

TEST("srand with a string 0x41cf50: strtol to base 36 with growing weight plus separator") {
    CHECK(sfa::engine::script_string_seed("") == 0);
    CHECK(sfa::engine::script_string_seed("A1") == 361);       // 10 · 36 + 1
    CHECK(sfa::engine::script_string_seed("a b") == 10 + 32 + 2 * 11);
    CHECK(sfa::engine::script_string_seed("-") == 45);
}

TEST("Viewer 0x466eb0: turn step (24, 6) of the comm preview, (0, 0) without effect, base Ry(−π/2)") {
    sfa::render::Mat3 m = Engine::kViewerRot;
    CHECK(m[2] == -1 && m[4] == 1 && m[6] == 1);               // view axis (column 3) = −x, so the camera is on +x
    Engine::viewer_turn(m, 0, 0);
    CHECK(m == Engine::kViewerRot);                             // helm/engineering/science: no 0x466fa0 → stands still
    Engine::viewer_turn(m, 24, 6);
    const double a = 24.0 / 640 * 2, b = 6.0 / 480 * 2, ang = std::sqrt(a * a + b * b);   // 0,075 / 0,025 → 0,0790569 rad
    const double cosang = m[2] * -1 + m[5] * 0 + m[8] * 0;      // angle of the view axis before/after (the axis lies in the picture plane)
    CHECK(std::fabs(std::acos(cosang) - ang) < 1e-12);
    double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    CHECK(std::fabs(det - 1) < 1e-12);
}

TEST("VIDEO preview as 0x46c1a0/0x467120: Reliant, camera at 1.75 radii on +x, rotation per tick above 32 ms by 0.0625 rad, stars (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    e.mouse_move(480, 207); run(20); e.mouse_button(480, 207, true); run(20); e.mouse_button(480, 207, false);
    e.update(t += 20);                                         // enter page 13
    CHECK(e.debug_menu()->current() == 13);
    const auto c0 = e.debug_video_cam();
    const double d = std::sqrt(c0[0] * c0[0] + c0[1] * c0[1] + c0[2] * c0[2]);
    CHECK(d > 0 && std::fabs(c0[0] - d) < 1e-9 && c0[1] == 0 && c0[2] == 0);
    CHECK(std::fabs(d / 1.75 - 162.79942) < 1e-3);                // radius [+0x30] as gdb on the original (0x466ab0: 0x4322cca7)
    e.update(t += 20);                                         // 20 ms: no tick
    CHECK(e.debug_video_cam() == c0);
    e.update(t += 20);                                         // 40 ms > 32: one tick
    const auto c1 = e.debug_video_cam();
    const double cosang = (c0[0] * c1[0] + c0[1] * c1[1] + c0[2] * c1[2]) / (d * d);
    // angle between the camera positions: rotation around (0.8; 0.6; 0) local by 0.0625 rad; the view axis z is perpendicular to the axis → exactly 0.0625
    CHECK(std::fabs(std::acos(std::min(1.0, cosang)) - 0.0625) < 1e-9);
    const auto f = e.frame();
    int bright = 0, ship = 0;
    for (int y = 100; y < 267; ++y)
        for (int x = 50; x < 227; ++x) {
            const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            if (p[0] + p[1] + p[2] > 0) ++bright;
            if (p[0] > 120 && p[1] > 120 && p[2] > 120) ++ship;
        }
    CHECK(ship > 300);                                         // ship in the middle
    CHECK(bright > ship + 50);                                 // plus stars
}

// story run as sfa-storywalk: let films load first, then skip with the space bar (choice windows stay open), until a log line comes
static bool story_until(Engine& e, uint32_t& t, const char* needle, uint32_t max_ms, bool pick_first = false) {
    for (const uint32_t end = t + max_ms; t < end; t += 20) {
        e.update(t);
        if (count(e, needle) > 0) return true;
        int x = 0, y = 0;
        if (!e.dialog_active() || e.dialog_film_loading()) continue;
        if (!e.dialog_option_point(0, x, y)) e.key(44);
        else if (pick_first) { e.key(44); click_option(e, 0); }
    }
    return false;
}

TEST("Story G23: node without film and without option shows the text window and waits for space bar/ESC or click into the window (0x407b70, 0x409bf0, 0x409d00; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/G23X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("g23x.int");
    e.debug_cmd("setvar Next_Study_Scene 72");          // state after G22 (sets 70/80) and two study weeks
    e.debug_cmd("setvar Next_Meclanti_Scene 80");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    CHECK(story_until(e, t, "text window: Ganz bestimmt.", 300000, true));   // choice of the week (first option), then scene V73
    CHECK(count(e, "text window: Ganz bestimmt.") == 1);   // film G30HEA01 is missing on all CDs: media kind 0 → text window
    run(3000);
    CHECK(e.dialog_active());                               // no timeout
    e.key(30); e.mouse_button(20, 20, true); e.mouse_button(20, 20, false); run(200);
    CHECK(e.dialog_active());                               // key 1 and click next to the window do not end it
    e.mouse_button(320, 60, true); e.mouse_button(320, 60, false); run(200);
    CHECK(!e.dialog_active());                              // click into the window (top, y from 50) ends it (last node: dialog over)
}

TEST("Story G08: node without film with two options shows text window and choice at once, choice by click (0x409bf0, 0x408640; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/G08X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("g08x.int");
    uint32_t t = 0;
    CHECK(story_until(e, t, "text window: Sie wollten mich sprechen?", 120000));   // film G09EN000 is missing (only .GVE on CD 2)
    for (int i = 0; i < 10; ++i) e.update(t += 20);
    int x = 0, y = 0;
    CHECK(e.dialog_option_point(1, x, y));                  // two options visible
    const int before = count(e, "dialog: chose");
    e.key(30); e.key(44); e.update(t += 20);
    CHECK(count(e, "dialog: chose") == before);           // keys do not choose
    click_option(e, 0); e.update(t += 20);
    CHECK(count(e, "dialog: chose Robin, danke") == 1);
}

TEST("Story G16: exactly one visible option is chosen by itself without window (0x4086af ≤ 1 → 0x408740; only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/G16X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g17/G17SL001.MVE")) SKIP("no films g17");
    Engine e("gamefiles/cd1-data");
    e.start("g16x.int");
    uint32_t t = 0;
    CHECK(story_until(e, t, "film: G17SL001.MVE", 300000, true));   // first option up to the break into the lab
    for (int i = 0; i < 20; ++i) e.update(t += 20);
    int x = 0, y = 0;
    CHECK(!e.dialog_option_point(0, x, y));                 // node unlawful5: only option \"Sulu\" without window
    e.key(44);
    for (int i = 0; i < 20; ++i) e.update(t += 20);
    CHECK(count(e, "dialog: chose Sulu") == 1);
}

TEST("Story G16 dead end: break into the lab → LEAVE sets globalAborted = 2 → control.int exitControl: end credits, then end (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/g17/G17SL001.MVE")) SKIP("no films g17");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    e.debug_cmd("setvar currentNode 16");                   // story state: node 16 (academy day G16)
    uint32_t t = 0;
    CHECK(story_until(e, t, "Called exitControl", 600000, true));
    CHECK(count(e, "dialog: chose Sulu -> g16x.int:LEAVE") == 1);
    CHECK(count(e, "credits:") == 1);                       // exitControl → unk_818b (0x405780)
    for (int i = 0; i < 20; ++i) { e.key(41); for (uint32_t end = t + 500; t < end; t += 20) e.update(t); }
    CHECK(!e.debug_credits_on());                           // ESC fades out, control.int runs on to exit (back to mainmenu.int, which started it by spawn)
    CHECK(count(e, "mainmenu(set 2)") == 0);                // no ground menu: the day is aborted
}

TEST("Story: text window (nodes without medium) as in the original – y 50, speaker centred, empty line, white through table 0, wrapping 0x544340 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    // data root without film folder next to it: M01IN100 and M01IN001 then have no medium (original: gdb forced media kind 0 at 0x409c35)
    const auto root = std::filesystem::temp_directory_path() / "sfa-test-without-films";
    std::filesystem::create_directories(root);
    std::error_code link;
    if (!std::filesystem::exists(root / "cd1-data")) std::filesystem::create_directory_symlink(std::filesystem::absolute("gamefiles/cd1-data"), root / "cd1-data", link);
    if (link) SKIP("no links possible (Windows without developer mode)");
    Engine e((root / "cd1-data").string());
    e.start("m01x.int");
    e.debug_cmd("setstr instructor Rotherot");              // set in the game by mainmenu.int (0x000c14)
    e.debug_cmd("setstr captain Forester");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(1500);
    auto white = [&](int x0, int y0, int x1, int y1) {
        const auto f = e.frame();
        int n = 0;
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
            const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            if (p[0] >= 248 && p[1] >= 252 && p[2] >= 248) ++n;   // RGB565 (31, 63, 31)
        }
        return n;
    };
    CHECK(count(e, "text window: Kadetten") == 1);
    CHECK(white(176, 56, 466, 200) == 1712);                  // white text pixels in the original (Wine, color.pal active, 11 lines)
    click_option(e, 0); run(1000);                           // Oberth → node ship0: speaker Rotherot
    CHECK(count(e, "text window: Rotherot: Ein Schiff der Oberth-Klasse?") == 1);
    CHECK(white(176, 56, 466, 116) == 340);
    e.mouse_move(320, 60); e.mouse_button(320, 60, true); e.mouse_button(320, 60, false); run(200);
    CHECK(count(e, "text window: Rotherot: Ein Schiff der Oberth-Klasse?") == 1);   // click into the window: on (not the same node a second time)
}

TEST("Alert levels on the power grid: green switches shields and weapons off, red on again after the activation time (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);
    e.key(57); run(2000);
    CHECK(e.player() >= 0);
    if (e.player() < 0) return;
    auto online = [&](const char* n) { const auto& p = e.ships()[size_t(e.player())].power; const int r = p.find(n); return r >= 0 && p.res[size_t(r)].online; };
    // green after loading (0x515739–0x51574f): RedAlert/YellowAlert resources off (GRIS: Shields, Phasers, Photons)
    CHECK(!online("Shields") && !online("ShieldFore") && !online("Phaser 1"));
    CHECK(online("Impulse"));                                    // unlisted: stays
    CHECK(!e.debug_request_alert(2));                            // already green: no change (0x52b520)
    (void)e.take_sounds();
    CHECK(e.debug_request_alert(0));                             // Rot: Aktivierungszeit 1000 ms
    auto bridge = [&] { std::string n; for (const auto& sp : e.take_sounds()) if (sp.name.rfind("bridge:", 0) == 0) n = sp.name; return n; };
    CHECK(bridge() == "bridge:redalrt1.sfx");                    // Alarmton 0x52b431 → sounds/stereo/REDALRT1.SCM
    run(500);
    CHECK(!online("Shields"));
    run(700);
    CHECK(online("Shields") && online("ShieldFore") && online("Phasers") && online("Phaser 1"));
    (void)e.take_sounds();
    CHECK(e.debug_request_alert(1));                             // yellow: shields only, phasers off
    CHECK(bridge() == "bridge:yelalrt1.sfx");                    // 0x52b475
    CHECK(online("ShieldFore") && !online("Phaser 1"));
    CHECK(e.debug_request_alert(2));                             // green: everything listed off
    CHECK(!online("ShieldFore") && !online("Phaser 1") && online("Impulse"));
}

TEST("Hit zones (0x5159f0): the player ship loads its .dmg, the hull zone contains Hull Body (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    CHECK(!p->zones.zones.empty() && !p->zones.poly_zone.empty());
    bool hull = false;
    for (const auto& z : p->zones.zones) for (const auto& r : z.resources) hull = hull || r == "hull body";
    CHECK(hull);
}

TEST("Area damage (0x52ebd0/0x52e530): the hull of the ship within the radius takes damage, with shield the beam hits the shield hull (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr && p->radius > 0);
    if (!p) return;
    const int me = e.player();
    auto& pw = p->power;
    const int hb = pw.find("Hull Body"), sh = pw.find("Shields");
    CHECK(hb >= 0 && sh >= 0);
    if (hb < 0 || sh < 0) return;
    const float h0 = pw.res[size_t(hb)].health;
    const auto& pos = p->flight.pos;
    std::vector<std::array<int, 4>> notes;   // hit observer 0x52ea13: (victim, damage of 0x52e840, weapon kind, attacker)
    e.debug_record_damage_notices(&notes);
    const double f = p->def.scale;   // model and shield hull are scaled with the Scale of the .SHP (0x514cd0): distances of the test with
                                     // the same factor, so that the ratio to the ship size stays equal
    // point ship radius + 150·f away, explosion radius 100·f: outside ship radius + 100·f → nothing
    e.debug_area_damage({pos[0] + p->radius + 150 * f, pos[1], pos[2]}, 100.0 * f, 50, me);
    CHECK(pw.res[size_t(hb)].health == h0);
    CHECK(notes.empty());
    // close to the hull, shield excluded (direct hit): the hull way hits
    e.debug_area_damage({pos[0], pos[1] + p->radius * 0.5, pos[2]}, 100.0 * f, 50, me);
    CHECK(count(e, ("hit: " + p->name).c_str()) == 1);
    const int sc = pw.find("Hull Saucer");   // point above the centre: zones of saucer/nacelles, not Hull Body
    CHECK(sc >= 0 && pw.res[size_t(sc)].health < 1.f);
    CHECK(pw.res[size_t(hb)].health == h0);
    CHECK((notes == std::vector<std::array<int, 4>>{{me, 50, 1, -1}}));
    notes.clear();
    // with shield: shield hull (shield.lwb) loaded, segments by the surface names; a beam from the point to the centre hits a segment
    CHECK(!p->shield_model.polys.empty() && p->shield_seg.size() == p->shield_model.polys.size());
    int nseg = 0;
    for (int sg : p->shield_seg) nseg += sg >= 0;
    CHECK(nseg == int(p->shield_seg.size()));
    pw.res[size_t(sh)].online = true;
    for (const char* nm : {"ShieldTop", "ShieldFore", "ShieldStarboard", "ShieldAft", "ShieldPort", "ShieldBottom"})
        if (const int r = pw.find(nm); r >= 0) pw.res[size_t(r)].online = true;
    const int top = pw.find("ShieldTop");
    CHECK(top >= 0);
    if (top < 0) return;
    const float st0 = pw.res[size_t(top)].health;
    const int k = (100 - int(sfa::game::power_efficiency(pw, top) * 100.0)) / 10 + 2;   // effectiveness 1, efficiency 0
    // the shield hull reaches up to y = 55·f: point at y + 100·f → t = 45·f < 100·f → the top segment gets 50 − ftol(50/(100·f) · 45·f) = 28, loss 28 · ArmorRating · 0.01 (GRIS: 2.25 · 1.0 = 2.25 → 0.63)
    e.debug_area_damage({pos[0], pos[1] + 100.0 * f, pos[2]}, 100.0 * f, 50, -1);
    const float expected_loss = float(28.0 * p->def.armor_rating * 0.01);
    CHECK(std::fabs(pw.res[size_t(top)].health - (st0 - expected_loss)) < 1e-5);
    // observer only if the penetration reaches 0x52e840 (k > 0), with its damage
    if (k > 0) CHECK((notes == std::vector<std::array<int, 4>>{{me, int(28.0 * (k + 1) * k * 0.0125), 1, -1}}));
    else CHECK(notes.empty());
    e.debug_record_damage_notices(nullptr);
}

TEST("Blowup 0x529560 in the area damage: ship+0x1cc 0x1000 notes it (0x5295a3), the ship tick triggers (0x51f637) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    auto& pw = p->power;
    const int sc = pw.find("Hull Saucer");
    CHECK(sc >= 0);
    if (sc < 0) return;
    const bool body = sfa::game::blowup_hits_main_body(p->res_areas[size_t(sc)], p->model);
    pw.res[size_t(sc)].dflags = (pw.res[size_t(sc)].dflags & ~sfa::game::kResDeath) | sfa::game::kResBlowup;
    pw.res[size_t(sc)].health = 0.001f;
    const auto& pos = p->flight.pos;
    const double f = p->def.scale;
    e.debug_area_damage({pos[0], pos[1] + p->radius * 0.5, pos[2]}, 100.0 * f, 50, e.player());   // as above: hits the saucer
    CHECK(pw.res[size_t(sc)].health == 0.f);
    CHECK(p->combat.blowup_deferred);
    CHECK((pw.res[size_t(sc)].dflags & sfa::game::kResBlowupPending) != 0);
    CHECK(count(e, "Resource Hull Saucer blowing up") == 0);
    run(100);   // one flight tick (50 ms)
    CHECK(!p->combat.blowup_deferred);
    CHECK((pw.res[size_t(sc)].dflags & sfa::game::kResBlowupPending) == 0);
    CHECK(count(e, "Resource Hull Saucer blowing up") == 1);
    CHECK(count(e, "Found main body, blowing up ship") == (body ? 1 : 0));
    CHECK(p->combat.alive == !body);
    if (!body) {   // the whole model is kept for the ship plan of the alternative display
        const auto filled = [](const sfa::formats::Lwo& m) { return std::count_if(m.polys.begin(), m.polys.end(), [](const auto& q) { return !q.verts.empty(); }); };
        CHECK(p->whole && filled(*p->whole) > filled(p->model));
    }
    std::fprintf(stderr, "ENT: Hull Saucer lies %son the main body\n", body ? "" : "not ");
}

TEST("Torpedo animation 0x52ece0 → 0x57ede0: 15 frames/s integer, first time 1 step, loop over 10 frames (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    if (!p) SKIP("no player");
    const auto pos = p->flight.pos;
    e.debug_add_torpedo(e.player(), {pos[0] + 5000, pos[1] + 5000, pos[2]}, {0, 0, 0});   // rests far from all ships
    const size_t i = e.debug_torpedo_count() - 1;
    int changes = 0, last = 0;
    bool wrapped = false;
    uint32_t last_change = 0;
    for (int k = 0; k < 75; ++k) {
        run(20);
        const int f = e.debug_torpedo_frame(i);
        if (f != last) {
            if (changes > 0) CHECK(t - last_change >= 67);    // (now − last) · 15 / 1000 ≥ 1
            CHECK(f == (last + 1) % 10);                      // at a 20 ms tick always exactly one step
            wrapped = wrapped || f == 0;
            last = f; last_change = t; ++changes;
        }
    }
    CHECK(changes >= 15);                                    // 1500 ms: 1 + ⌊1500 / 80⌋ steps at a 20 ms tick
    CHECK(wrapped);
}

TEST("Torpedo hit (0x52d850/0x57ea80/0x52dc80/0x52d9a0): flight segment against shield hull or hull, a switched off segment lets through (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int me = e.player();
    int owner = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (int(i) != me) { owner = int(i); break; }
    CHECK(owner >= 0);
    if (owner < 0) return;
    e.debug_ship(owner)->system = p->system;
    p->ai_goto.on = false; p->flight.vel = {0, 0, 0}; p->flight.target_vel = {0, 0, 0};   // stop the log approach (goto): fixed target
    auto& pw = p->power;
    const int sh = pw.find("Shields"), top = pw.find("ShieldTop");
    CHECK(sh >= 0 && top >= 0);
    if (sh < 0 || top < 0) return;
    auto shields = [&](bool on, bool top_on) {
        pw.res[size_t(sh)].online = on;
        for (const char* nm : {"ShieldTop", "ShieldFore", "ShieldStarboard", "ShieldAft", "ShieldPort", "ShieldBottom"})
            if (const int r = pw.find(nm); r >= 0) pw.res[size_t(r)].online = on;
        pw.res[size_t(top)].online = top_on;
    };
    const auto pos = p->flight.pos;
    // shield on: a torpedo from above hits the hull (upper edge y = 55), the upper segment takes damage
    shields(true, true);
    const float st0 = pw.res[size_t(top)].health;
    e.debug_add_torpedo(owner, {pos[0], pos[1] + 400, pos[2]}, {0, -60, 0});
    run(400);
    CHECK(e.debug_torpedo_count() == 0);
    CHECK(pw.res[size_t(top)].health < st0);
    // upper segment off: the torpedo is inside the shield (+0x4) and then hits the hull
    shields(true, false);
    auto hull_sum = [&]() { float x = 0; for (const auto& r : pw.res) if (r.name.rfind("Hull", 0) == 0) x += r.health; return x; };
    const float hull0 = hull_sum();
    const int hits0 = count(e, "hit: USS Banting");
    e.debug_add_torpedo(owner, {pos[0], pos[1] + 200, pos[2]}, {0, -10, 0});
    bool was_inside = false;
    for (int i = 0; i < 80 && e.debug_torpedo_count() > 0; ++i) { run(20); was_inside = was_inside || e.debug_torpedo_inside(0) == me; }
    CHECK(was_inside);
    CHECK(e.debug_torpedo_count() == 0);
    CHECK(count(e, "hit: USS Banting") > hits0);
    CHECK(hull_sum() < hull0);   // hull way (zones contain \"Shields\", therefore no comparison on the segment)
}

TEST("Ship against ship (0x52b7a0): head-on push reverses the speed, damage ftol(|Δv|·0.25) with weapon kind 3, log (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    const int me = e.player();
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    int other = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { other = int(i); break; }
    CHECK(other >= 0);
    if (other < 0) return;
    auto* o = e.debug_ship(other);
    o->system = p->system; o->hidden = false; o->deleted = false;
    o->flight.rot = p->flight.rot;
    const double gap = double(p->box.max[2]) - double(o->box.min[2]) - 1.0;   // hulls overlap by 1 along the nose
    for (size_t k = 0; k < 3; ++k) o->flight.pos[k] = p->flight.pos[k] + p->flight.rot[k * 3 + 2] * gap;
    p->flight.vel = {0, 0, 300};
    o->flight.vel = {0, 0, -300};
    p->flight.impulse = {}; o->flight.impulse = {};
    std::vector<std::array<int, 4>> notes;
    e.debug_record_damage_notices(&notes);
    const bool hit = e.debug_ship_collision(me, other);
    e.debug_record_damage_notices(nullptr);
    if (!hit) { std::printf("  (hulls do not touch at distance %.1f)\n", gap); return; }
    // head-on, equal speed against each other: Δv_A z ≈ −600 (with masses r³ depending on the radius), sign certain
    CHECK(p->flight.last_dv[2] < 0.f && o->flight.last_dv[2] > 0.f);
    CHECK(p->flight.impulse[2] == p->flight.last_dv[2]);
    // order B, then A (0x52b8a9…): per hit observer of the shield way/zone hit and of the area damage 0x52ea13
    const auto mag = [](const std::array<float, 3>& v) { return std::sqrt(double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2]); };
    CHECK(notes.size() == 4);
    if (notes.size() == 4) {
        CHECK(notes[0][0] == other && notes[0][1] == int(mag(o->flight.last_dv) * 0.25) && notes[0][2] == 3 && notes[0][3] == me);
        CHECK(notes[2][0] == me && notes[2][1] == int(mag(p->flight.last_dv) * 0.25) && notes[2][2] == 3 && notes[2][3] == other);
    }
    int coll = 0;
    for (const auto& l : e.log()) if (l.find("collided with") != std::string::npos) ++coll;
    CHECK(coll == 1);
}

TEST("Firing: after each shot all banks of the weapon are locked for 100 ms (0x51f188 flag 0x1000000, timer 0x64; 0x525e40 → 0x51c270) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr && p->combat.phaser_banks.size() >= 2);
    if (!p || p->combat.phaser_banks.size() < 2) return;
    p->combat.target = -1;
    CHECK(e.debug_request_alert(0)); run(1500);   // green after loading (phasers off): red first
    const auto shots = [&] { int n = 0; for (const auto& l : e.log()) if (l.find("phasers fired") != std::string::npos) ++n; return n; };
    const int n0 = shots();
    e.debug_fire(false);
    e.debug_fire(false);                 // same frame: lock
    CHECK(shots() == n0 + 1);
    run(60);
    e.debug_fire(false);                 // after 60 ms: still locked
    CHECK(shots() == n0 + 1);
    run(60);
    e.debug_fire(false);                 // after 120 ms: next bank
    CHECK(shots() == n0 + 2);
}

TEST("Briefing M01: sound track of the option on hovering (0x408cca → 0x409040), a new sound ends the old one (0x409300), click without sound (0x408f2a) and ends the sound track (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    std::vector<std::string> voices;
    auto take = [&] { for (auto& s : e.take_sounds()) if (s.name.rfind("voice:", 0) == 0) voices.push_back(s.name); };
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) { e.update(t); take(); } };
    run(400);
    e.key(44); run(300);                 // skip film M01IN100: choice window
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    CHECK(e.dialog_option_point(0, x0, y0) && e.dialog_option_point(1, x1, y1));
    const uint32_t c0 = e.voice_cuts();
    e.mouse_move(x0, y0); take();        // Oberth-Option
    CHECK(voices.size() == 1 && voices[0] == "voice:m01ca000");
    CHECK(e.voice_cuts() == c0 + 1);
    e.mouse_move(x0 + 1, y0); take();    // same option: nothing
    CHECK(voices.size() == 1 && e.voice_cuts() == c0 + 1);
    e.mouse_move(x1, y1); take();        // other option: the old sound is ended (counter), a new one runs
    CHECK(voices.size() == 2 && voices[1] != voices[0]);
    CHECK(e.voice_cuts() == c0 + 2);
    e.mouse_button(x1, y1, true); e.mouse_button(x1, y1, false);
    CHECK(e.voice_cuts() == c0 + 3);     // a click ends the sound track of the option (Wine M22: [0x607150] = 0 at the click)
    run(1000);
    CHECK(voices.size() == 2);           // click: no sound
}

TEST("Dialog: skipping by space bar ends the voice too (0x409e10 → 0x53ec60) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) { e.update(t); (void)e.take_sounds(); } };
    run(400);
    const uint32_t c0 = e.voice_cuts();
    e.key(44);                           // skip the film with the waiting choice
    CHECK(e.voice_cuts() == c0 + 1);
    run(300);
    int x = 0, y = 0;
    CHECK(e.dialog_option_point(0, x, y));
    e.mouse_move(x, y);
    e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    run(300);                            // answer film runs, dialog without choice
    const uint32_t c1 = e.voice_cuts();
    e.key(44);
    CHECK(e.voice_cuts() == c1 + 1);
}

TEST("Log M05: message with window and sound reports its end twice (0x4093e0 and 0x409e90), due items in the order of the original (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M05X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.debug_set_subtitles(true);   // without subtitles no window and only one report (0x409ebc: bit 2 of [0x5ba464])
    e.start("m05x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    for (int i = 0; i < 60 && e.logbook_camera() < 0; ++i) { if (e.dialog_active()) { e.key(44); run(200); click_option(e, 0); } run(500); }
    CHECK(e.logbook_camera() >= 0);
    CHECK(count(e, "m = +M05CA000+") == 0);
    e.key(41); run(3000);
    CHECK(count(e, "m = +M05CA000+") == 2);
    // log of the original (Wine 2026-12-24): B before A, in the counting leipzigCnt before motherlodeCnt
    run(60000);
    size_t b = 0, a = 0, l = 0, m = 0, i = 0;
    for (const auto& line : e.log()) {
        ++i;
        if (!b && line.find("ShowObjective(B)") != std::string::npos) b = i;
        if (!a && line.find("ShowObjective(A)") != std::string::npos) a = i;
        if (!l && line.find("leipzigCnt = 5") != std::string::npos) l = i;
        if (!m && line.find("motherlodeCnt = 0") != std::string::npos) m = i;
    }
    CHECK(b && a && b < a);
    CHECK(l && m && l < m);
}

TEST("Mission start M01: docaptainslog without info line (history 0, 0x432ca0), ship in front of the starbase with a view to it (0x432b3d–0x432be9, gdb) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);   // ship choice
    run(1500);
    e.key(44);                                 // skip the answer film: the mission begins, log (docaptainslog)
    run(200);
    CHECK(count(e, "log: Captains Logbuch") == 1);
    CHECK(count(e, "info line") == 0);
    CHECK(e.player() >= 0);
    if (e.player() < 0) return;
    const auto& me = e.ships()[size_t(e.player())];
    const sfa::engine::ShipInst* base = nullptr;
    for (const auto& sh : e.ships()) if (sh.name == "Starbase") base = &sh;
    CHECK(base != nullptr);
    if (!base) return;
    // original (gdb): starbase (30000, 30000, 30000), R 371.98; ship R 60.14 (Banting); distance 3000 → z = 30000 − 3804.1 − 4000
    const double z = base->flight.pos[2] - (2.0 * base->radius + me.radius + 3000.0) - 4000.0;
    CHECK(std::abs(me.flight.pos[0] - base->flight.pos[0]) < 1e-6 && std::abs(me.flight.pos[1] - base->flight.pos[1]) < 1e-6);
    CHECK(me.flight.pos[2] >= z && me.flight.pos[2] - z < 5.0);   // after 200 ms the goto approach has just begun (per tick + 6/s)
    CHECK(me.flight.rot[8] == 1.0 && me.flight.rot[0] == 1.0);   // unit: view towards +z, to the base
    // camera (0x432bff–0x432c94): outside camera at position + (±4·ftol R, r % (4·ftol R) − 2·ftol R, 2000), follow plan to the ship, view = camera
    CHECK(e.logbook_camera() >= 0);
    if (e.logbook_camera() < 0) return;
    {
        const auto& cam = e.ships()[size_t(e.logbook_camera())];
        CHECK(cam.camera && cam.cam_follow.on && cam.cam_follow.target == e.player() && cam.cam_max_speed == 200.f);
        const double ox = cam.flight.pos[0] - me.flight.pos[0], oy = cam.flight.pos[1] - me.flight.pos[1], oz = cam.flight.pos[2] - z;
        CHECK(std::abs(std::abs(ox) - 240.0) < 2.0 && oy >= -121.0 && oy < 121.0);   // driven at most 40 units in 200 ms (vmax 200)
        CHECK(oz > 2000.0 - 41.0 && oz <= 2000.0);
        const double fz = cam.flight.rot[8];                                          // forward (column 2) points to the ship (−z)
        CHECK(fz < -0.98);
    }
    // goto 0x482f70 (GoToPlan): approach up to 4000 further ahead, stop exactly there (gdb: 22195.9 → 26195.9), then AI off (0x4da4b2)
    const int me_i = e.player();
    for (int k = 0; k < 120 && e.ships()[size_t(me_i)].ai_goto.on; ++k) run(1000);
    const auto& me2 = e.ships()[size_t(me_i)];
    CHECK(!me2.ai_goto.on);
    CHECK(std::abs(me2.flight.pos[2] - (z + 4000.0)) < 0.05);
    CHECK(std::abs(z - 22195.9) < 0.1 && std::abs(me2.flight.pos[2] - 26195.9) < 0.1);   // gdb values; radii with Scale (0x514cd0)
    CHECK(std::abs(base->radius - 371.98) < 0.01 && std::abs(me.radius - 60.14) < 0.01);
    CHECK(std::abs(me2.flight.pos[0] - base->flight.pos[0]) < 1e-3 && std::abs(me2.flight.pos[1] - base->flight.pos[1]) < 1e-3);
    CHECK(count(e, "reached goto point") == 1);
    // end of scene: message over (0x40b610, \"got a keypress 1\") or time limit (0x432d42, \"timeout 1\"), then end of the medium;
    // view back, \"off\" to camera and ship
    for (int k = 0; k < 120 && e.logbook_camera() >= 0; ++k) run(1000);
    CHECK(e.logbook_camera() < 0);
    CHECK(count(e, "got a keypress 1") + count(e, "timeout 1") == 1);
    for (const auto& sh : e.ships()) if (sh.camera) CHECK(!sh.cam_follow.on);
}

TEST("Log scene M01: after the time limit the waiting for the medium ends as soon as the ship moves away (0x432ea3, ship moving away 2, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44);
    run(200);
    CHECK(e.logbook_camera() >= 0);
    uint32_t t_timeout = 0, t_end = 0;
    for (uint32_t stop = t + 60000; t < stop && !t_end; t += 20) {
        e.update(t);
        if (!t_timeout && count(e, "timeout 1") == 1) t_timeout = t;
        if (e.logbook_camera() >= 0 && e.debug_brightness() < 1.f) t_end = t;   // fade out 0x432f1a begins
    }
    CHECK(t_timeout != 0 && t_end != 0);
    CHECK(count(e, "ship moving away 2 ") == 1);
    CHECK(count(e, "Got escape") == 0);
    CHECK(t_end >= t_timeout && t_end - t_timeout <= 200);   // log sound M01CA004 (21.76 s) would run for about another 1.7 s
}

TEST("Log scene M01 ends with a fade: 250 ms to black (0x424250), view back, 700 ms from black (0x424290), only then M'Giia (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto mean = [&]() { const auto f = e.frame(); double m = 0; for (size_t i = 0; i < f.data.size(); i += 4) m += f.data[i] + f.data[i + 1] + f.data[i + 2]; return m / double(f.data.size()); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44);
    run(200);
    CHECK(e.logbook_camera() >= 0);
    CHECK(e.debug_brightness() == 1.f);   // 0x432c9b: 0x424290(0) cancels the fadeout(0) of doLog
    // end of scene (time limit or message over, then end of the medium) up to the cut of the view and to the next radio message
    uint32_t t_end = 0, t_cut = 0, t_msg = 0;
    double black = -1, half = -1, after = -1;
    for (uint32_t stop = t + 120000; t < stop && !(t_msg && t > t_cut + 800); t += 20) {
        e.update(t);
        if (e.logbook_camera() >= 0) {   // fade down: first frame below full brightness during the scene
            if (e.debug_brightness() >= 1.f) t_end = 0;
            else if (!t_end) t_end = t;
        }
        if (!t_cut && e.logbook_camera() < 0) { t_cut = t; black = mean(); }
        if (t_cut && t == t_cut + 340) half = mean();
        if (t_cut && t == t_cut + 800) after = mean();
        if (!t_msg && count(e, "radio (M'Giia)") == 1) t_msg = t;
    }
    CHECK(t_end != 0); CHECK(t_cut != 0); CHECK(t_msg != 0);
    CHECK(count(e, "timeout 1") + count(e, "got a keypress 1") == 1);
    CHECK(t_cut - t_end >= 220 && t_cut - t_end <= 260);   // 250 ms fade down before the cut (first frame from 20 ms after the start)
    CHECK(black >= 0 && black < 1.0);                       // black at the cut
    CHECK(half > 0 && after > 0 && half < after * 0.7);     // after 340 ms about half bright, after 800 ms full
    CHECK(t_msg >= t_cut + 700);                            // docaptainslog returns only after the fade up
}

TEST("Log scene M01 (0x432d12/0x432f2c → 0x40b670(1)): space bar/ESC aborts both the scene and the running log voice (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/sounds/m01/M01CA004.acm")) SKIP("no voice files");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44);
    run(400);
    CHECK(e.logbook_camera() >= 0);
    CHECK(!e.debug_speech_free());                            // M01CA004 (~22 s) runs
    const uint32_t cuts0 = e.sound_cut_count("voice");
    e.key(44);                                                // space bar skips the log (0x432d1b → 0x432e0a)
    run(400);                                                 // after the 250 ms fade down the scene ends together with cut_speech()
    CHECK(e.logbook_camera() < 0);
    CHECK(e.sound_cut_count("voice") > cuts0);                // the running log sound was cut off (0x409e10)
    CHECK(e.debug_speech_free());                             // voice channel free at once, not only after 22 s
}

TEST("Dialog node with sound (media kind 1, 0x409bf0 → 0x409040 → 0x409300): M01 sayWarpMessage plays M01RO501 and waits for its end (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd-movies/sounds/m01/M01RO501.acm")) SKIP("no voice files");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44);
    bool voiced = false;
    for (uint32_t end = t + 40000; t < end && !voiced; t += 20) {
        e.update(t);
        for (const auto& p : e.take_sounds()) if (p.name == "voice:M01RO501" || p.name == "voice:m01ro501") voiced = true;
    }
    CHECK(voiced);                                   // sound on the voice channel
    CHECK(count(e, "sound of the node: M01RO501") == 1);
    CHECK(count(e, "film missing: M01RO501") == 0);    // no film searched
    CHECK(e.dialog_active());                        // 0x409d00: waits for the end of the sound
    run(1000);
    CHECK(e.dialog_active());
    run(13000);                                      // M01RO501 runs about 12 s (Wine/gdb: 0x409300 at 390.79 s, 0x409e10 at 402.77 s)
    CHECK(!e.dialog_active());
}

TEST("Dialog node with picture (media kind 3, 0x407e10 \"%s.gfx\" → 0x409490): M01 hailing the starbase shows FED.PCX full screen, no \"film missing\" (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/GFX/FED.PCX")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(5000);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog (M01RO501) after an aborted log
    e.trigger_action(43); run(300); e.trigger_action(122); run(3000);
    CHECK(count(e, "picture of the node: fed") == 1);
    CHECK(count(e, "film missing: fed") == 0);
    CHECK(e.dialog_active());
    const auto f = e.frame();
    const sfa::formats::Indexed img = sfa::formats::read_pcx(sfa::formats::read_file("gamefiles/cd1-data/GFX/FED.PCX"));
    int same = 0, n = 0;   // upper half of the picture (above the choice window): colours of the picture palette at every place
    for (int y = 100; y < 300; y += 7) for (int x = 200; x < 440; x += 7, ++n) {
        const auto c = img.palette[img.pixels[size_t(y) * size_t(img.width) + size_t(x)]];
        const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (std::abs(p[0] - c.r) <= 12 && std::abs(p[1] - c.g) <= 12 && std::abs(p[2] - c.b) <= 12) ++same;
    }
    CHECK(same > n * 9 / 10);
    // answer under the mouse: (31,31,0) through the table of the picture palette, orange as in the original (0x5424c0; M18 in the comparison 2026-12-24)
    int ox = 0, oy = 0, orange = 0;
    CHECK(e.dialog_option_point(0, ox, oy));
    e.mouse_move(ox, oy); run(200);
    const auto hov = e.frame();
    for (size_t i = 0; i + 3 < hov.data.size(); i += 4) orange += hov.data[i] > 215 && hov.data[i + 1] > 150 && hov.data[i + 1] < 185 && hov.data[i + 2] < 60;
    CHECK(orange > 50);
    // follow node of media kind 1 (GRSCOZ13) + choice window leave the full picture standing until the dialog ends (0x409300/0x407a69)
    click_option(e, 0); run(200);
    CHECK(!e.dialog_active());
    const auto after = e.frame();
    int same_after = 0;
    for (int y = 100; y < 300; y += 7) for (int x = 200; x < 440; x += 7) {
        const auto c = img.palette[img.pixels[size_t(y) * size_t(img.width) + size_t(x)]];
        const uint8_t* p = &after.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (std::abs(p[0] - c.r) <= 12 && std::abs(p[1] - c.g) <= 12 && std::abs(p[2] - c.b) <= 12) ++same_after;
    }
    CHECK(same_after < n / 2);
}

TEST("Displays at alert level green: phaser banks and torpedo tubes only when on the grid (0x520f2c, 0x5211c0), shield masks only with the shield on the grid (0x522139) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);                                     // skip the log
    e.debug_cmd("con view full");
    run(100);
    auto lit = [&](int x0, int y0, int w, int h) {           // bright pixels in the field (bars/tiles, not the dark frame)
        const auto f = e.frame();
        int n = 0;
        for (int y = y0 + 2; y < y0 + h - 2; ++y) for (int x = x0 + 2; x < x0 + w - 2; ++x) {
            const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            if (p[1] > 230 && p[0] < 60) ++n;                  // full green (0,31,0): bar; frame (0,19,0) and tick marks (15,15,0) not
        }
        return n;
    };
    const int ph_green = lit(581, 143, 59, 77), pt_green = lit(571, 219, 69, 79);
    CHECK(e.debug_request_alert(0));
    run(8000);                                               // red: weapons go on the grid after their activation time
    const int ph_red = lit(581, 143, 59, 77), pt_red = lit(571, 219, 69, 79);
    CHECK(ph_green == 0);
    CHECK(ph_red > 0);
    CHECK(pt_red > pt_green);
}

TEST("Damage diagram in full screen: shield masks without background (0x51b4e0 kind 2: bytes below 0x10 → 0), the ship picture stays visible (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    e.debug_cmd("con view full");
    CHECK(e.debug_request_alert(0));
    run(8000);                                               // red: shields on the grid, shield masks are drawn
    const auto f = e.frame();
    if (const char* out = std::getenv("SFA_TEST_PNG")) { const auto png = sfa::formats::write_png(f); std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size())); }
    // player diagram myDamage 0,370,182,110 (FULLSCR.SDF): GRIS.PCX draws the outline in green; without the threshold the last
    // drawn shield mask (GRIS_STR, background index 11) would cover the whole area in dark
    int green = 0;
    for (int y = 372; y < 478; ++y) for (int x = 2; x < 180; ++x) {
        const uint8_t* p = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (p[1] > 150 && p[0] < 80 && p[2] < 80) ++green;
    }
    CHECK(green > 500);
}

TEST("Phaser beam flies: segment 400 with PrimaryVelocity · 20 = 8000/s, hit only on arrival, range through the decay time 1050 ms (0x46f830, 0x46ea80, 0x46f1f0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    auto setup = [](Engine& e, uint32_t& t, double dist) -> int {
        e.start("m02x.int");
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(300); e.key(44); run(500); e.key(57); run(2000);
        auto* p = e.debug_player();
        if (!p) return -1;
        int k = -1;
        for (size_t i = 0; i < e.debug_ship_count(); ++i) {
            auto* s = e.debug_ship(int(i));
            if (s != p && s->system == p->system && s->combat.alive && !s->hidden) { k = int(i); break; }
        }
        if (k < 0) return -1;
        e.debug_request_alert(0); run(1500);
        auto* s = e.debug_ship(k);
        const auto& f = p->flight;
        for (int a = 0; a < 3; ++a) s->flight.pos[size_t(a)] = f.pos[size_t(a)] + f.rot[size_t(2 + 3 * a)] * dist;
        s->flight.vel = {0, 0, 0};
        p->combat.target = -1;                                // M02 forbids shots at the target (use handler): target mode straight ahead
        p->combat.aim_phaser = true;
        return k;
    };
    {
        Engine e("gamefiles/cd1-data");
        uint32_t t = 0;
        const int k = setup(e, t, 3000);
        CHECK(k >= 0);
        if (k < 0) return;
        auto health = [&] { const auto& c = e.debug_ship(k)->combat; double h = c.hull; for (double v : c.shield) h += v; return h; };
        const double h0 = health();
        e.update(t += 10);                                    // run ends 20 ms before t: after that every step advances exactly one flight tick
        e.debug_fire(false);
        CHECK(e.debug_beam_count() == 1);
        const auto s0 = e.debug_beam_start(0);
        e.update(t += 50); e.update(t += 50);                 // first frame: age only, second: 400 further
        CHECK(e.debug_beam_count() == 1);
        const auto s1 = e.debug_beam_start(0);
        const double moved = std::sqrt((s1[0] - s0[0]) * (s1[0] - s0[0]) + (s1[1] - s0[1]) * (s1[1] - s0[1]) + (s1[2] - s0[2]) * (s1[2] - s0[2]));
        CHECK(std::fabs(moved - 400.0) < 1.0);
        CHECK(health() == h0);                                // still under way: no damage
        // the target is the starbase: the hit makes M02 fail, the debriefing calls simstop and removes the space
        // (0x5279a0). Therefore record the health per tick while the ship is still there.
        double h_min = h0;
        for (int i = 0; i < 12; ++i) {                        // arrived after 3000 units (about 8 ticks)
            e.update(t += 50);
            if (e.debug_ship(k)) h_min = std::min(h_min, health());
        }
        CHECK(e.debug_beam_count() == 0);                     // hit: flag 2, removed in the next tick
        CHECK(h_min < h0);
    }
    {
        Engine e("gamefiles/cd1-data");
        uint32_t t = 0;
        const int k = setup(e, t, 12000);                     // beyond 400 + 8000 · 1.05 = 8800
        CHECK(k >= 0);
        if (k < 0) return;
        auto health = [&] { const auto& c = e.debug_ship(k)->combat; double h = c.hull; for (double v : c.shield) h += v; return h; };
        const double h0 = health();
        e.debug_fire(false);
        CHECK(e.debug_beam_count() == 1);
        for (int i = 0; i < 30; ++i) e.update(t += 50);
        CHECK(e.debug_beam_count() == 0);                     // expired
        CHECK(health() == h0);
    }
}

namespace sfa::engine {
struct EngineOps {   // access to engine internals for command tests (friend in engine.hpp)
    static bool keys_locked(const Engine& e) { return e.keys_locked_; }
    static std::string mission_list(const Engine& e, const std::string& f) { return e.mission_list(f); }
    static std::string find(const Engine& e, const std::string& f) { return e.find(f); }
    static void use_expansion(Engine& e, bool on) { e.use_expansion(on); }
    static void set_hidden(Engine& e, int h, bool on) { e.set_ship_hidden(e.ships_[size_t(h)], h, on); }
    static const formats::Indexed* rad_image(const Engine& e, const std::string& file) { return e.rad_image(file); }
    static void blowup_parts(Engine& e, int h, const std::vector<int>& removed) { e.blowup_parts(h, removed); }
    static void draw_stars(Engine& e, formats::Rgba& img, const render::Camera& cam, render::TileUpdate* tiles) { e.draw_stars(img, cam, tiles); }
    static void load_palette_table(Engine& e, const std::string& name) { e.load_palette_table(name); }
    static void set_galaxy_switches(Engine& e, bool fewer, bool color) {
        if (fewer) e.opts_.flags |= 4u; else e.opts_.flags &= ~4u;
        e.space_switch_ = color;
    }
    static bool op(Engine& e, script::Script& s, uint16_t code) { return e.op_impl(s, *script::op_info(code)); }
    static void net_warp_flag(Engine& e, int h, bool on) { e.net_set_warp_flag(h, on); }
    static void set_warp_out(Engine& e, int h, bool on) {   // warp sequence in Phase Out (RWarpOut, +0x1cc & 0x8000000) or none
        if (on) e.warp_seqs_[h].phase = Engine::WarpSeq::Out; else e.warp_seqs_.erase(h);
    }
    static sfa::engine::ShipList& ships(Engine& e) { return e.ships_; }
    static script::Script* script0(Engine& e) { return e.host_.at(0); }
    static size_t info_lines(Engine& e) { return e.info_lines_.size(); }
    static std::string info_line_text(Engine& e, size_t i) { return e.info_lines_[i].text; }
    static size_t history_log_size(Engine& e) { return e.history_log_.size(); }
    static void start_menu(Engine& e, script::Script& s, int set, int start) { e.start_menu(s, set, start, 0, 0, 0, 0, 0); }
    static void finish_menu(Engine& e) { e.finish_menu(); }
    static std::string& pointer(Engine& e) { return e.pointer_mdf_; }
    static size_t death_handler_count(Engine& e) { return e.death_handlers_.size(); }
    static void add_info(Engine& e, const std::string& sp, const std::string& t) { e.add_info(sp, t); }
    static auto& host(Engine& e) { return e.host_; }
    static const data::StarSystem* system(Engine& e, const std::string& n) { return e.system(n); }
    static auto& beams(Engine& e) { return e.beams_; }
    static auto& hit_lights(Engine& e) { return e.hit_lights_; }
    static void step_hit_lights(Engine& e) { e.step_hit_lights(); }
    static auto& torpedoes(Engine& e) { return e.torpedoes_; }
    static formats::Rgba camera_view(Engine& e, int cam, int focus) { return e.render_camera_view(e.ships_[size_t(cam)], e.ships_[size_t(focus)]); }
    static uint32_t& option_flags(Engine& e) { return e.opts_.flags; }
    static auto& use_handlers(Engine& e) { return e.use_handlers_; }
    static int weapon_locked(const Engine& e, int ship, bool photon) { return e.weapon_locked(ship, photon); }
    static void fire_phasers(Engine& e, int a) { e.fire_phasers(a); }
    static int transporter_use(Engine& e) { return e.transporter_use(e.ships_[size_t(e.player_)]); }
    static std::vector<game::Vec3> subtarget_points(Engine& e, int a, int t) { return e.subtarget_points(a, t); }
    static game::Vec3 attack_point_world(Engine& e, int t, const game::Vec3& from) { return e.attack_point_world(t, from); }
    static void destroy_ship(Engine& e, int k) { e.destroy_ship(k); }
    static uint32_t& script_rand(Engine& e) { return e.script_rand_; }
    static void target_loss(Engine& e, int h) { e.step_target_loss(h); }
    static bool& target_hidden(Engine& e) { return e.target_hidden_; }
    static uint32_t& target_hide_until(Engine& e) { return e.target_hide_until_; }
    static uint32_t& now(Engine& e) { return e.now_; }
    static void set_subtarget(Engine& e, int h, int type, int idx) { e.set_subtarget(e.ships_[size_t(h)], type, idx); }
    static const sfa::game::Starfield& starfield(Engine& e) { return e.starfield_; }
    static const std::vector<std::string>& star_backgrounds(Engine& e) { return e.star_backgrounds(); }
    static void enter_system(Engine& e, int h, const std::string& n) { e.enter_system(h, n); }
    static void set_player(Engine& e, int h) { e.player_ = h; }
    static Engine::HitLight hit_light() { return {}; }
    static const render::SpriteTexture* explosion_texture(Engine& e, const Engine::HitLight& l) { return e.explosion_texture(l); }
    static void add_hit_light(Engine& e, int ship, const std::array<float, 3>& p, float size, game::ExplosionType t) { e.add_hit_light(ship, p, size, t, 6, ""); }
    static void release_hit_lights(Engine& e, int ship) { e.release_hit_lights(ship); }
    static auto& particles(Engine& e) { return e.particles_; }
    static Engine::CollisionHit ray_hit(Engine& e, int v, int a, const std::array<float, 3>& o, const std::array<float, 3>& d, float len) {
        return e.ship_ray_hit(v, a, o, d, len, true, 1, 1.0, 0, game::WeaponKind::Phaser, game::HitMode::Normal);
    }
    static bool torpedo_hit(Engine& e, size_t ti, int k, const game::Vec3& from) { return e.torpedo_hits_ship(ti, k, from); }
    static void explosion_sound(Engine& e, int tone, const std::array<float, 3>& p, const std::string& sys) { e.play_explosion_sound(tone, p, sys); }
    static auto& explosion_sound_slots(Engine& e) { return e.explosion_sound_slots_; }
    static int player(Engine& e) { return e.player_; }
    static uint32_t& crt_seed(Engine& e) { return e.crt_seed_; }
    static formats::Rgba render_space(Engine& e) { return e.render_space(); }
    static void player_death_camera(Engine& e, int v) { e.player_death_camera(v); }
    static formats::Rgba render_camera_view(Engine& e, int k) { return e.render_camera_view(e.ships_[size_t(k)], e.ships_[size_t(k)]); }
    static int hud_index(Engine& e, int r, int g, int b) { return e.hud_index(r, g, b); }
    static const game::ExplosionTable& explosion_table(Engine& e) { return e.explosion_table(); }
    static std::array<uint8_t, 3> beam_color(Engine& e, const std::string& n, bool dis) { return e.beam_color(n, dis); }
    static auto& opts(Engine& e) { return e.opts_; }
    static int ai_difficulty(Engine& e) { return e.ai_difficulty(); }
    static sfa::game::ReplanInput replan_input(Engine& e, int h) { return e.replan_input(h); }
    static float brightness(Engine& e) { return e.brightness(e.now_); }
    static const auto& status_bar(Engine& e) { return e.status_bar_; }
    static uint8_t fb(Engine& e, int x, int y) { return e.fb_[size_t(y) * 640 + size_t(x)]; }
    static int load_ship(Engine& e, const std::string& n) { return e.load_ship(n); }
    static auto option_lines(Engine& e) { return e.dialog_option_lines(); }
    static auto option_wrap(Engine& e, size_t i) { return e.dialog_option_wrap(i); }
    static int dialog_hover(Engine& e) { return e.dialog_.hover; }
    static void cloak(Engine& e, int h) { e.cloak_ship(e.ships_[size_t(h)]); }
    static auto& default_msgs(Engine& e) { return e.res_msgs_; }
    static void toggle_tractor(Engine& e, int h) { e.toggle_tractor(h); }
    static void tractor_activated(Engine& e, int h) { e.tractor_activated(h); }
    static void uncloak(Engine& e, int h) { e.uncloak_ship(e.ships_[size_t(h)]); }
    static void cloak_begin(Engine& e, int h) { e.cloak_begin(e.ships_[size_t(h)]); }
    static int gate_state(Engine& e, int h, const std::string& lname) { return e.res_gate_state(e.ships_[size_t(h)], lname); }
    static void eng_toggle(Engine& e, const std::string& key) { e.eng_toggle(key); }
    static bool engage(Engine& e, int h, const char* n) { auto& sh = e.ships_[size_t(h)]; return e.power_engage(sh, sh.power.find(n)); }
    static bool do_warp(Engine& e, int h) { auto& sh = e.ships_[size_t(h)]; return e.do_warp(sh, sh.power.find("Warp")); }
    static void disengage(Engine& e, int h, const char* n) { auto& sh = e.ships_[size_t(h)]; e.power_disengage(sh, sh.power.find(n)); }
    static void set_activate_handler(Engine& e, int h, const std::string& lname, int proc) {
        e.activate_handlers_[std::to_string(h) + ":" + lname] = {e.host_.at(0), proc};
    }
    static bool request_alert(Engine& e, int h, int level) { return e.request_alert(h, level); }
    static void apply_alert(Engine& e, int h, int level) { e.apply_alert(e.ships_[size_t(h)], level); }
    static int anim_idx(const Engine& e, int h) { return e.ships_[size_t(h)].anim_idx; }
    static int anim_dir(const Engine& e, int h) { return e.ships_[size_t(h)].anim_dir; }
    static int anim_frame(const Engine& e, int h) { return e.ships_[size_t(h)].anim_frame; }
    static std::string anim_trigger(const Engine& e, int h) {
        const auto& s = e.ships_[size_t(h)];
        return s.anim_idx >= 0 && size_t(s.anim_idx) < s.anims.size() ? s.anims[size_t(s.anim_idx)].trigger : "";
    }
    static std::vector<std::array<float, 12>> ship_xforms(const Engine& e, int h) { return e.ships_[size_t(h)].model.part_xform; }
    static std::vector<std::array<float, 3>> ship_points(const Engine& e, int h) { return e.ships_[size_t(h)].model.points; }
    static bool has_activate_handler(Engine& e, int h, const std::string& lname) { return e.activate_handlers_.count(std::to_string(h) + ":" + lname) != 0; }
    static bool warp_running(Engine& e) { return e.warp_running(); }
    static bool keys_locked(Engine& e) { return e.keys_locked_; }
    static bool any_dik_held(Engine& e) { return !e.held_dik_.empty(); }
    static int warp_phase_of(Engine& e, int h) { auto it = e.warp_seqs_.find(h); return it == e.warp_seqs_.end() ? 0 : int(it->second.phase); }
    static std::string& view_system(Engine& e) { return e.view_system_; }
    static int warp_phase(Engine& e) { auto it = e.warp_seqs_.find(e.player_); return it == e.warp_seqs_.end() ? 0 : int(it->second.phase); }
    static void say(Engine& e, const std::string& sp, const std::string& t) { e.say_message(nullptr, sp, t, ""); }
    static bool say_window(Engine& e) { return e.dialog_.active && e.dialog_.say; }
    static bool info_shown(const Engine& e) { return e.info_shown_; }
    static size_t info_lines(const Engine& e) { return e.info_lines_.size(); }
    static bool menu_open(const Engine& e) { return e.menu_ != nullptr; }
    static bool start_science(Engine& e) { return e.start_station(Engine::Station::Science); }
    static bool start_library(Engine& e) { return e.start_station(Engine::Station::Library); }
    static void end_station(Engine& e) { e.end_station(); }
    static std::string say_speaker(Engine& e) { return e.dialog_.speaker; }
    static bool node_text(Engine& e, const std::string& sp, const std::string& t) {
        e.dialog_ = {}; e.dialog_.speaker = sp; e.dialog_.title = t;
        Engine::DialogOpt a; a.text = "a"; a.proc = 1; Engine::DialogOpt b; b.text = "b"; b.proc = 2;
        e.dialog_.opts = {a, b}; e.dialog_enter(""); return e.dialog_.node_text;
    }
    static void media_after(Engine& e, const std::string& n, uint32_t ms) { e.media_pending_.push_back({n, e.debug_now() + ms}); }
    static auto& media_events(Engine& e) { return e.media_events_; }
    static void cut_speech(Engine& e) { e.cut_speech(); }
    static void queue_msg(Engine& e, const std::string& sp, const std::string& t) { e.msg_queue_.push_back({sp, t, ""}); }   // as mmqmessage
    static void keep_media_events(Engine& e) { e.media_cb_.s = e.host_.at(0); e.media_cb_.proc = -1; }   // callback without procedure: nothing consumed
    static void history_off(Engine& e) { e.history_ = 0; }
    static void destroy(Engine& e, int v) { e.destroy_ship(v); }
    static void open_view(Engine& e, int mode) {
        if (mode == 0) e.start_station(Engine::Station::Engineering);
        else if (mode == 1) e.start_navigation();
        else { e.dialog_ = {}; e.dialog_.active = e.dialog_.say = e.dialog_.body_runs = e.dialog_.message = true; e.dialog_media_ = true; }   // as a running film message at history 0
    }
    static bool view_open(const Engine& e) { return e.player_view_open(); }
    static void end_film_view(Engine& e) { e.dialog_ = {}; }
    static int player(const Engine& e) { return e.player_; }
    static bool speech(Engine& e, const std::string& n) { uint32_t b = 0; return e.play_speech(n, b); }
    static const std::string& media_deferred(Engine& e) { return e.media_deferred_; }
    static sfa::game::AttackPlanHooks attack_hooks(Engine& e, int h) { return e.attack_hooks(h); }
    static sfa::game::ManeuverRules maneuver_rules(Engine& e, int h) { return e.maneuver_rules(h); }
    static auto& plan_agents(Engine& e) { return e.plan_agents_; }
    static double body_model_radius(Engine& e, const data::Body& b) { return e.body_model_radius(b); }
    static void update_path(Engine& e, int h) { e.update_path(h); }
    static bool step_ai_plan(Engine& e, int h) { return e.step_ai_plan(h); }
    static int planet_object(Engine& e, const std::string& n) { return e.planet_object(n); }
    static const auto& sys_handlers(const Engine& e) { return e.sys_handlers_; }
    static void station_cycle_target(Engine& e, int dir) { e.station_cycle_target(dir); }
    static const data::Body* body(Engine& e, int h) { return e.object_body(e.ships_[size_t(h)]); }
    static const formats::Rgba* fit(const Engine& e, const std::string& n) { return e.gfx_fit(n, 0, 0, false); }
    static int add_object(Engine& e, const std::string& name, const std::string& sys) {
        ShipInst o; o.name = name; o.system = sys; e.ships_.push_back(std::move(o)); return int(e.ships_.size()) - 1;
    }
    static void warp_sound(Engine& e, const ShipInst& sh, const char* nm) { e.play_warp_sound(sh, nm); }
    static void avoid_obstacles(Engine& e, int h, sfa::game::Vec3& p, sfa::game::Vec3& d) { e.avoid_obstacles(h, -1, p, d); }
    static int ray_hit(Engine& e, int victim, int attacker, const std::array<float, 3>& o, const std::array<float, 3>& d, float len, int damage) {
        return e.ship_ray_hit(victim, attacker, o, d, len, false, damage, 1.0, 1, sfa::game::WeaponKind::Phaser, sfa::game::HitMode::Normal).result;
    }
    static double section_health(const Engine& e, int h, const std::string& n) { return e.section_health(e.ships_[size_t(h)], n); }
    static uint16_t space_rgb5(const Engine& e) { return e.space_rgb5_; }
    static void nebula_noise(Engine& e, formats::Rgba& img) {
        auto& sh = e.ships_[size_t(e.player_)];
        sh.power.res[size_t(sh.power.find("sensors"))].online = true;
        e.nebula_noise(sh, img.width, img.height, &img);
    }
    static const auto& pal_tables(const Engine& e) { return e.pal_tables_; }
    static const auto& pal(const Engine& e) { return e.pal_; }
    static formats::Rgba render_cockpit(const Engine& e) { return e.render_cockpit(); }
    static bool start_comm(Engine& e) { return e.start_station(Engine::Station::Comm); }
    static bool station_open(const Engine& e) { return e.station_ != Engine::Station::None; }
    static void start_nav(Engine& e) { e.start_navigation(); }
    static bool station_pal(const Engine& e) { return e.station_pal_; }
};
}

TEST("Log: scroll bar as 0x50c050 (arrow ±1, repetition after 500 ms, track ± page), line spacing 1 (0x40b45e) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    const size_t before = sfa::engine::EngineOps::history_log_size(e);
    for (int i = 0; i < 60; ++i) sfa::engine::EngineOps::add_info(e, "Test", "Line " + std::to_string(i));
    const int lines = int(sfa::engine::EngineOps::history_log_size(e));
    CHECK(size_t(lines) > before);
    CHECK(e.debug_open_station(6));
    {
        const auto f = e.frame();                   // first line (y 102, height 12): white lettering on the opaque box
        int lit = 0;
        for (int y = 102; y < 114; ++y) for (int x = 58; x < 300; ++x) if (f.data[(size_t(y) * 640 + size_t(x)) * 4] > 200) ++lit;
        CHECK(lit > 50);
    }
    auto press = [&](int x, int y, uint32_t ms) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(ms); e.mouse_button(x, y, false); run(100); };
    press(583, 368, 100);                       // arrow down, short: one step
    CHECK(e.debug_history_scroll() == 1);
    press(583, 107, 100);                       // arrow up
    CHECK(e.debug_history_scroll() == 0);
    press(583, 368, 1000);                      // held: from 500 ms one step per query (≥ 33 ms)
    const int held = e.debug_history_scroll();
    CHECK(held > 5 && held < 20);
    press(583, 340, 60);                        // track below the grip: one page further (20 lines: (270 − 12) / 13 + 1)
    CHECK(e.debug_history_scroll() == std::min(held + 20, lines - 20));
    e.mouse_move(300, 200); e.mouse_wheel(1000);   // mouse wheel (port addition): all the way up, then 3 lines per notch
    CHECK(e.debug_history_scroll() == 0);
    e.mouse_wheel(-2);
    CHECK(e.debug_history_scroll() == 6);
}

TEST("fadeout/fadein (0x4258f0/0x425860): fadeout fades the standing colour to black, fadein starts at black and lifts it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m19x.int");
    uint32_t t = 0;
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
    CHECK(e.debug_call("m19x.int", "s03Local02Death"));   // fadetocolor(0, 0, 0, 2500): black stays
    for (uint32_t end = t + 3000; t < end; t += 20) e.update(t);
    CHECK(e.debug_color_fade() && EngineOps::brightness(e) == 1.f);
    // fadeout 0x4258f0 → 0x424250: from the hardware palette (the standing colour) to black, the colour stays
    sc::Script* s = EngineOps::script0(e);
    s->push(sc::Cell::integer(500));
    CHECK(EngineOps::op(e, *s, 0x8070));
    CHECK(e.debug_color_fade());
    for (uint32_t end = t + 600; t < end; t += 20) e.update(t);
    CHECK(EngineOps::brightness(e) == 0.f);
    // fadein 0x425860: first black (0x5f7940 → 0x54e980), then black → picture palette 0x5d0d98 (0x424290): colour gone, start at 0
    s->push(sc::Cell::integer(1000));
    CHECK(EngineOps::op(e, *s, 0x806f));
    CHECK(!e.debug_color_fade());
    CHECK(EngineOps::brightness(e) == 0.f);
    for (uint32_t end = t + 1100; t < end; t += 20) e.update(t);
    CHECK(EngineOps::brightness(e) == 1.f);
}

TEST("simstop sets no palette (0x41e4a0 → 0x443650): the standing colour stays, only the film of the message lifts it (0x40926e, 0x40b922) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m19x.int");
    uint32_t t = 0;
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
    CHECK(e.debug_call("m19x.int", "s03Local02Death"));   // fadetocolor(0, 0, 0, 2500)
    for (uint32_t end = t + 3000; t < end; t += 20) e.update(t);
    CHECK(e.debug_color_fade().has_value());
    CHECK(EngineOps::op(e, *EngineOps::script0(e), 0x8112));   // simstop
    CHECK(e.debug_color_fade().has_value());
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m01/M01IN001.MVE")) SKIP("films not unpacked");
    e.say_message(nullptr, "Kirk", "Testtext", "M01IN001");
    for (uint32_t end = t + 200; t < end; t += 20) e.update(t);
    CHECK(!e.debug_color_fade());
    CHECK(EngineOps::brightness(e) == 1.f);
}

TEST("saysettitle: the title is the speaker of the text window, window also without text (0x409cbf → 0x406a20, abort only without both 0x406a5b)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    CHECK(sfa::engine::EngineOps::node_text(e, "Kirk", "Text"));
    CHECK(sfa::engine::EngineOps::node_text(e, "Kirk", ""));    // speaker only: 0x406a20 builds the window
    CHECK(sfa::engine::EngineOps::node_text(e, "", "Text"));
    CHECK(!sfa::engine::EngineOps::node_text(e, "", ""));       // neither speaker nor text: no window
}

TEST("updatestatusbar (0x41e6d0 → 0x5421b0): draws at the value \"from\", not at the end \"to\" (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    sc::Script* s = EngineOps::script0(e);
    s->push(s->new_string("bar")); s->push(s->new_string("logobar.gfx")); s->push(s->new_string("logoback.gfx"));
    s->push(sc::Cell::integer(166)); s->push(sc::Cell::integer(384));
    CHECK(EngineOps::op(e, *s, 0x8113));
    const auto& b = EngineOps::status_bar(e);
    CHECK(b.on && b.back.width > 4); if (!b.on || b.back.width <= 4) return;
    // find a column where bar and background picture differ
    int col = -1, row = b.back.height / 2;
    for (int c = b.back.width / 4; c < b.back.width && col < 0; ++c)
        if (b.bar.pixels[size_t(row * b.back.width + c)] != b.back.pixels[size_t(row * b.back.width + c)]) col = c;
    CHECK(col >= 0); if (col < 0) return;
    const auto bar_px = b.bar.pixels[size_t(row * b.back.width + col)], back_px = b.back.pixels[size_t(row * b.back.width + col)];
    auto upd = [&](float from, float to) {
        s->push(s->new_string("bar")); s->push(sc::Cell::real(from)); s->push(sc::Cell::real(to));
        CHECK(EngineOps::op(e, *s, 0x8114));
        return EngineOps::fb(e, 166 + col, 384 + row);
    };
    CHECK(upd(0.f, 1.f) == back_px);   // state 0: background
    CHECK(upd(1.f, 1.f) == bar_px);    // level full: bar
    CHECK(upd(0.f, 0.5f) == back_px);
}

TEST("movetooffset (0x4320f0): position of the reference + offset in world axes, also with a rotated reference (0x43211e–0x432138) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int me = e.player(), ref = me == 0 ? 1 : 0;
    ships[size_t(ref)].flight.pos = {100, 200, 300};
    ships[size_t(ref)].flight.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};   // rotated around y: local z axis points to +x
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(sc::Cell::integer(sfa::engine::to_handle(ref)));
    s->push(sc::Cell::real(10)); s->push(sc::Cell::real(20)); s->push(sc::Cell::real(2000));
    CHECK(EngineOps::op(e, *s, 0x80e5));
    const auto& p = ships[size_t(me)].flight.pos;
    CHECK(p[0] == 110.0 && p[1] == 220.0 && p[2] == 2300.0);
}

TEST("getrelpos (1.20, 0x424850): point in ship space as world coordinate; keyboardignore (0x4247f0): 0 releases the keys (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    CHECK(e.player() >= 0);
    if (e.player() < 0) return;
    auto& f = EngineOps::ships(e)[size_t(e.player())].flight;
    f.pos = {100, 200, 300};
    f.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};   // local z axis points to +x
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    auto at = [&](int axis) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(e.player()))); s->push(sc::Cell::integer(axis));
        s->push(sc::Cell::integer(0)); s->push(sc::Cell::real(5)); s->push(sc::Cell::integer(1000));
        CHECK(EngineOps::op(e, *s, 0x8196));
        return s->pop().f();
    };
    CHECK(at(0) == 1100.0f && at(1) == 205.0f && at(2) == 300.0f);
    CHECK_THROWS(at(3), sc::ScriptError);
    for (const int on : {1, 0}) {
        s->push(sc::Cell::integer(on));
        CHECK(EngineOps::op(e, *s, 0x8195) && EngineOps::keys_locked(e) == (on != 0));
    }
}

TEST("Expansion: missions, titles and main menu always, its star systems only while one of its missions runs (only with its data)") {
    if (!std::filesystem::exists("gamefiles/cd6-data/SCRIPTS/M04X.INT")) SKIP("no expansion data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    const std::string list = EngineOps::mission_list(e, "miss_ge.txt");
    CHECK(list.find("m01x.int:") != std::string::npos && list.find("m04x.int:Old Soldiers") != std::string::npos);
    CHECK(EngineOps::find(e, "scripts/mainmenu.int").find("cd6-data") != std::string::npos);
    CHECK(EngineOps::find(e, "scripts/m07x.int").find("cd1-data") != std::string::npos);
    const auto in_cd6 = [&](const char* f) { return EngineOps::find(e, f).find("cd6-data") != std::string::npos; };
    CHECK(!in_cd6("systems/divan.sys") && EngineOps::find(e, "systems/augustus.sys").empty());
    EngineOps::use_expansion(e, true);
    CHECK(in_cd6("systems/divan.sys") && in_cd6("systems/augustus.sys") && EngineOps::system(e, "augustus"));
    EngineOps::use_expansion(e, false);
    CHECK(!in_cd6("systems/divan.sys") && !EngineOps::system(e, "augustus"));
}

TEST("shipaction follow (0x480eb0): FollowPlan with node values, approach, stop in another sector (0x4fe690) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int tg = e.player(), me = tg == 0 ? 1 : 0;
    auto& f = ships[size_t(me)];
    f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false; f.system = ships[size_t(tg)].system;
    f.flight.pos = {ships[size_t(tg)].flight.pos[0] + 8000, ships[size_t(tg)].flight.pos[1], ships[size_t(tg)].flight.pos[2]};
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("follow")); s->push(sc::Cell::integer(sfa::engine::to_handle(tg))); s->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *s, 0x80a7));
    CHECK(f.ai_follow.on && f.ai_follow.target == tg && f.ai_action == "follow");
    CHECK(f.ai_follow.d == std::max(500.0, 2.0 * (ships[size_t(tg)].radius + f.radius)));   // 0x49d500
    CHECK(f.ai_follow.r_own == f.radius && std::fabs(f.ai_follow.v2 - 2.0 * f.ai_follow.v1) < 1e-9 && f.ai_follow.v1 > 0.0);
    const auto dist = [&] { const auto& a = f.flight.pos; const auto& b = ships[size_t(tg)].flight.pos; return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); };
    const double d0 = dist();
    run(20000);   // first turn in (the target is abeam), then approach
    CHECK(f.ai_follow.on && dist() < d0 - 1000.0);
    f.system = "elsewhere";   // FollowMonitorTarget: different sector → plan "Stop"
    run(100);
    CHECK(!f.ai_follow.on && f.ai_action == "stop");
}

TEST("moveto/loadship M01 as the run log of the original: position stays (0x527e10), new ships in the displayed sector (0x5104e0), entry only through the player (0x536e60) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const auto& ships = EngineOps::ships(e);
    auto find = [&](const std::string& nm, int nth) -> const sfa::engine::ShipInst* {
        for (const auto& s : ships) if (s.name == nm && nth-- == 0) return &s;
        return nullptr;
    };
    // gdb on the original (M01): Mine Controller after moveto(-1, \"s1222\") in 07/09/05·04/0b/03, position 0,0,0
    const auto* m1 = find("Mine Controller", 0);
    CHECK(m1 != nullptr);
    if (m1) { CHECK(m1->system == "s1222"); CHECK(m1->flight.pos[0] == 0 && m1->flight.pos[1] == 0 && m1->flight.pos[2] == 0); }
    // the camera becomes the player, moveto starbase → entry ssBegins1022 loads the station; it inherits the displayed sector
    const auto* st = find("Starbase", 0);
    CHECK(st != nullptr);
    if (st) CHECK(st->system == "s1022");
    CHECK(e.player() >= 0 && ships[size_t(e.player())].system == "s1022");
}

TEST("moveto with position M02 as the run log of the original: entry of the entry list (0x537450 → 0x535c30), position (x, y, y) (0x4325f2) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(1100); e.key(44); run(1000);
    const auto& ships = EngineOps::ships(e);
    // entry 2 of Huron (Huron II) at the current stardate; between moveto and here only a few ticks pass (orbit ≈ 0.05 per tick)
    std::vector<sfa::data::Body> bb = sfa::data::parse_starsystem(sfa::formats::read_file("gamefiles/cd1-data/SYSTEMS/HURON.SYS")).bodies;
    sfa::game::place_bodies(bb, sfa::game::stardate(e.debug_now()));
    std::array<float, 3> p{};
    CHECK(sfa::game::record_position(bb, 2, p));
    int n = 0;
    for (const auto& s : ships) {
        if (s.name != "Khyzag" && s.name != "Artifact Bouy 1") continue;
        ++n;
        CHECK(s.system == "huron");
        CHECK(std::fabs(s.flight.pos[0] - p[0]) < 100 && std::fabs(s.flight.pos[1] - p[1]) < 100);
        CHECK(s.flight.pos[2] == s.flight.pos[1]);   // z = y as in the original (456653.5; 154449.4; 154449.4)
    }
    CHECK(n == 2);
    // the original position lies on the orbit of Huron II: at tick 22352720 the orbit hits x and y to < 0.1
    std::vector<sfa::data::Body> b2 = sfa::data::parse_starsystem(sfa::formats::read_file("gamefiles/cd1-data/SYSTEMS/HURON.SYS")).bodies;
    sfa::game::place_bodies(b2, 22352720u);
    CHECK(sfa::game::record_position(b2, 2, p));
    CHECK(std::fabs(p[0] - 456653.5f) < 1 && std::fabs(p[1] - 154449.4f) < 1);
}

TEST("shipaction stop (0x482180): plan Stop brakes; a resting ship first moves to the origin as in the original (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int me = e.player() == 0 ? 1 : 0;
    auto& f = ships[size_t(me)];
    f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    auto stop = [&] { s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("stop")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0)); CHECK(EngineOps::op(e, *s, 0x80a7)); };
    // moving: the speed goes to 0; away from the other ships, which since 0x5104e0/0x527e10 all stand at the origin (evasion 0x4c0870)
    f.flight.pos = {-30000, -30000, -26000};
    f.flight.vel = {0, 0, 150}; f.flight.target_vel = {0, 0, 150};
    run(100);
    stop();
    CHECK(f.ai_stop.on && f.ai_action == "stop");
    run(8000);
    CHECK(std::hypot(f.flight.vel[0], f.flight.vel[1], f.flight.vel[2]) < 1.0);
    // resting: outputs stay at (0,0,0)/(0,0,1) → first thrust towards the origin (gdb, 0x4b9137)
    f.flight.vel = {0, 0, 0}; f.flight.target_vel = {0, 0, 0}; f.flight.ang = {0, 0, 0}; f.flight.target_ang = {};
    f.flight.pos = {30000, 30000, 26000};
    run(100);
    stop();
    const auto p0 = f.flight.pos;
    run(200);
    CHECK(f.flight.pos[0] < p0[0] && f.flight.pos[1] < p0[1] && f.flight.pos[2] < p0[2]);
}

TEST("StopThenAIOff 0x4821d0/0x49cb50: brakes with a·0.1 down to standstill, then AI off (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int me = e.player() == 0 ? 1 : 0;
    auto& f = ships[size_t(me)];
    f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    f.flight.vel = {0, 0, 150}; f.flight.target_vel = {0, 0, 150};
    run(100);
    s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("stopthenoff")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *s, 0x80a7));
    CHECK(f.ai_stop.on && f.ai_stop.seq == 4 && f.ai_action == "stop");
    const double a = double(float(f.def.max_acceleration[2] * sfa::game::kShpAccScale)) * 0.1;
    CHECK(std::fabs(f.ai_stop.a - a) < 1e-12);
    int ticks = 0;
    while (f.ai_stop.on && ticks < 4000) { e.update(t); t += 20; ++ticks; }
    std::fprintf(stderr, "StopThenAIOff: AI off after %d frames, speed %.6f\n", ticks, std::hypot(f.flight.vel[0], f.flight.vel[1], f.flight.vel[2]));
    CHECK(!f.ai_stop.on && f.ai_action == "off" && f.ai_stop.seq == 0);
    CHECK(ticks > 1);
    CHECK(std::hypot(f.flight.vel[0], f.flight.vel[1], f.flight.vel[2]) < 1e-6);
}

TEST("XStop 0x482640/0x4a0c30: rotation off at once, travel ends no later than with \"stop\" (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    auto run_case = [](const char* act, double& w_after, int& ticks_to_rest, std::string& action) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return false;
        const int me = e.player() == 0 ? 1 : 0;
        auto& f = ships[size_t(me)];
        f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
        sc::Script* s = EngineOps::script0(e);
        if (!s) return false;
        f.flight.vel = {0, 0, 150}; f.flight.target_vel = {0, 0, 150};
        run(100);
        f.flight.ang = {0.2f, 0, 0}; f.flight.target_ang = {0.2f, 0, 0};
        s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string(act)); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
        if (!EngineOps::op(e, *s, 0x80a7)) return false;
        action = f.ai_action;
        run(60);   // at least one flight tick (50 ms)
        w_after = std::hypot(f.flight.ang[0], f.flight.ang[1], f.flight.ang[2]);
        ticks_to_rest = 3;
        while (std::hypot(f.flight.vel[0], f.flight.vel[1], f.flight.vel[2]) > 1e-6 && ticks_to_rest < 4000) { e.update(t); t += 20; ++ticks_to_rest; }
        return true;
    };
    double wx = 0, ws = 0; int nx = 0, ns = 0; std::string ax, as;
    CHECK(run_case("xstop", wx, nx, ax));
    CHECK(run_case("stop", ws, ns, as));
    std::fprintf(stderr, "XStop: standstill after %d frames (stop: %d), ω after one tick %.6f\n", nx, ns, wx);
    CHECK(ax == "xstop" && as == "stop");
    CHECK(wx < 1e-12);       // 0x4c95e0: +0x2c4 = 0
    CHECK(nx <= ns && nx < 4000);   // both brake with full acceleration; the former distance (120/127) came from the wrong body radius
}

TEST("CoastThenStop 0x480670/0x4a6180: coast 3 s, then brake without standstill (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int me = e.player() == 0 ? 1 : 0;
    auto& f = ships[size_t(me)];
    f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    f.flight.vel = {0, 0, 150}; f.flight.target_vel = {0, 0, 150};
    f.flight.pos = {30000, 30000, 26000};
    run(100);
    s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("coastthenstop")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *s, 0x80a7));
    CHECK(f.ai_coast.on && f.ai_action == "coastthenstop");
    auto speed = [&] { return std::hypot(f.flight.vel[0], f.flight.vel[1], f.flight.vel[2]); };
    run(2500);
    const double v_coast = speed();
    CHECK(f.ai_coast.coasting);
    run(1000);
    CHECK(!f.ai_coast.coasting);
    run(6000);
    const double v_slow = speed();
    std::fprintf(stderr, "CoastThenStop: speed while coasting %.3f, 6 s later %.3f\n", v_coast, v_slow);
    CHECK(std::fabs(v_coast - 150.0) < 1.0);
    CHECK(v_slow < v_coast * 0.9 && v_slow > 30.0);   // brakes but does not stand (desired v = v·e^(−dt/15) per tick)
    CHECK(f.ai_action == "coastthenstop");   // both rules always report 3: the plan does not end
}

TEST("shipsetabsv 0x419dd0 → 0x480af0: direction (x,y,z) normalised, speed |v|; (0,0,0) → own forward axis, speed 0, aborts on wrong arguments (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int me = e.player() == 0 ? 1 : 0;
    auto& f = ships[size_t(me)];
    f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    f.flight.pos = {30000, 30000, 26000};
    s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(30)); s->push(sc::Cell::integer(40));
    CHECK(EngineOps::op(e, *s, 0x80d4));
    CHECK(f.ai_fly.on && f.ai_action == "flyindirection");
    CHECK(f.ai_fly.dir[0] == 0.0 && std::fabs(f.ai_fly.dir[1] - 0.6) < 1e-7 && std::fabs(f.ai_fly.dir[2] - 0.8) < 1e-7);
    CHECK(f.ai_fly.speed == 50.0);
    bool logged = false;
    for (const auto& l : e.log()) if (l.find("ordered to fly in direction (  0.000   0.600   0.800) at speed    50.0") != std::string::npos) logged = true;
    CHECK(logged);
    const auto p0 = f.flight.pos;
    run(3000);
    const double dy = f.flight.pos[1] - p0[1], dz = f.flight.pos[2] - p0[2];
    CHECK(dy > 0 && dz > 0 && std::fabs(dy / dz - 0.75) < 0.1);   // flies along (0, 0.6, 0.8)
    s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *s, 0x80d4));
    const double fx = double(float(f.flight.rot[2])), fy = double(float(f.flight.rot[5])), fz = double(float(f.flight.rot[8]));
    const double l = std::sqrt(fx * fx + fy * fy + fz * fz);
    CHECK(f.ai_fly.speed == 0.0 && std::fabs(f.ai_fly.dir[0] - fx / l) < 1e-9 && std::fabs(f.ai_fly.dir[2] - fz / l) < 1e-9);
    // aborts through 0x429720: ship as string (0x419e88), number as string (0x4183f0), unknown ship (0x419ee2)
    auto bad = [&](sc::Cell h, sc::Cell z, const char* msg) {
        s->push(h); s->push(sc::Cell::integer(1)); s->push(sc::Cell::integer(2)); s->push(z);
        bool hit = false;
        try { EngineOps::op(e, *s, 0x80d4); } catch (const sc::ScriptError& ex) { hit = std::string(ex.what()).find(msg) != std::string::npos; }
        CHECK(hit);
    };
    bad(s->new_string("x"), sc::Cell::integer(3), "Invalid arg 1 to shipsetabsv");
    bad(sc::Cell::integer(sfa::engine::to_handle(me)), s->new_string("x"), "Invalid type given to shipsetabsv");
    bad(sc::Cell::integer(999), sc::Cell::integer(3), "Bad parameter to shipsetabsv.");
}

TEST("Evasion 0x4c0870 in plan Stop: a ship on a collision course evades sideways away from the other (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    auto run_case = [](bool with_obstacle) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return 0.0;
        const int me = e.player() == 0 ? 1 : 0;
        int other = -1;
        for (size_t i = 0; i < ships.size(); ++i)
            if (int(i) != me && int(i) != e.player() && !ships[i].camera && !ships[i].hidden && !ships[i].deleted) { other = int(i); break; }
        if (other < 0) other = e.player();
        auto& f = ships[size_t(me)];
        auto& g = ships[size_t(other)];
        f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
        f.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        f.flight.pos = {50000, 50000, 50000};
        f.flight.vel = {0, 0, 300}; f.flight.target_vel = {0, 0, 300};
        g.system = f.system;
        g.flight.pos = with_obstacle ? sfa::game::Vec3{50020, 50000, 50900} : sfa::game::Vec3{90000, 90000, 90000};
        g.flight.vel = {0, 0, 0}; g.flight.target_vel = {0, 0, 0};
        sc::Script* s = EngineOps::script0(e);
        if (!s) return 0.0;
        s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("stop")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
        EngineOps::op(e, *s, 0x80a7);
        run(1500);
        return f.flight.pos[0] - 50000.0;
    };
    const double free_x = run_case(false), avoid_x = run_case(true);
    std::fprintf(stderr, "Evasion: x free %.3f, with obstacle %.3f\n", free_x, avoid_x);
    CHECK(std::fabs(free_x) < 1.0);
    CHECK(avoid_x < -5.0);   // the obstacle lies at +x → away to −x (0x4bbdf0: side = (own − other) ⟂ front)
}

TEST("Evasion 0x4c0870 before celestial bodies (0x4bffb0): a ship on a course just past the body evades outwards (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    auto run_case = [](bool near_body) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return 0.0;
        const int me = e.player() == 0 ? 1 : 0;
        auto& f = ships[size_t(me)];
        f.system = ships[size_t(e.player())].system;
        const auto* sy = EngineOps::system(e, f.system);
        if (!sy) return 0.0;
        const sfa::data::Body* b = nullptr;
        for (const auto& x : sy->bodies)   // smallest body, so that it lies in the search box 0x4c109d
            if (x.kind != sfa::data::BodyKind::Belt && (!b || e.debug_body_radius(x) < e.debug_body_radius(*b))) b = &x;
        if (!b) return 0.0;
        const double rr = double(float(e.debug_body_radius(*b)) * 2.5f);
        for (size_t i = 0; i < ships.size(); ++i)   // other ships far away, so that only the body acts
            if (int(i) != me) ships[i].flight.pos = {double(b->pos[0]) - 1e7, double(b->pos[1]) - 1e7, double(b->pos[2]) - 1e7};
        f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
        f.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        // start inside the evasion zone R = 2.5·body radius + own radius, body at −x of the course
        const double off = near_body ? rr * 0.3 : 1e6;
        f.flight.pos = {double(b->pos[0]) + off, double(b->pos[1]), double(b->pos[2]) - rr * 0.9};
        f.flight.vel = {0, 0, 300}; f.flight.target_vel = {0, 0, 300};
        sc::Script* s = EngineOps::script0(e);
        if (!s) return 0.0;
        s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("stop")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
        EngineOps::op(e, *s, 0x80a7);
        const double x0 = f.flight.pos[0];
        run(1500);
        return f.flight.pos[0] - x0;
    };
    const double free_x = run_case(false), avoid_x = run_case(true);
    std::fprintf(stderr, "Evasion body: x free %.3f, close to the body %.3f\n", free_x, avoid_x);
    CHECK(std::fabs(free_x) < 1.0);
    CHECK(avoid_x > 5.0);   // body at −x → away to +x
}

TEST("Evasion 0x4c0870 before phaser beams (0x4bcc40): a ship in plan Stop evades an approaching beam (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    auto run_case = [](bool with_beam) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return 0.0;
        const int me = e.player() == 0 ? 1 : 0;
        auto& f = ships[size_t(me)];
        for (size_t i = 0; i < ships.size(); ++i)
            if (int(i) != me) ships[i].flight.pos = {-1e7, -1e7, -1e7};
        f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
        f.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        f.flight.pos = {50000, 50000, 50000};
        f.flight.vel = {0, 0, 300}; f.flight.target_vel = {0, 0, 300};
        sc::Script* s = EngineOps::script0(e);
        if (!s) return 0.0;
        s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("stop")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
        EngineOps::op(e, *s, 0x80a7);
        if (with_beam) {   // beam from the front, just left (+x) past the ship
            auto& beams = EngineOps::beams(e);
            beams.emplace_back();
            auto& b = beams.back();
            b.owner = e.player(); b.bank = 0; b.system = f.system;
            b.start = {50100, 50000, 53000}; b.dir = {0, 0, -1}; b.prev = b.start;
            b.tip = {50100, 50000, 52600};
            b.speed = 8000; b.len = 400; b.life = 1e9;
        }
        const double x0 = f.flight.pos[0];
        run(1000);
        return f.flight.pos[0] - x0;
    };
    const double free_x = run_case(false), avoid_x = run_case(true);
    std::fprintf(stderr, "Evasion beam: x free %.3f, with beam %.3f\n", free_x, avoid_x);
    CHECK(std::fabs(free_x) < 1.0);
    CHECK(avoid_x < -5.0);   // beam at +x → away to −x
}

TEST("Evasion 0x4c0870 before torpedoes (0x4bd900): a ship in plan Stop evades an approaching torpedo (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    auto run_case = [](bool with_torpedo) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return 0.0;
        const int me = e.player() == 0 ? 1 : 0;
        auto& f = ships[size_t(me)];
        for (size_t i = 0; i < ships.size(); ++i)
            if (int(i) != me) ships[i].flight.pos = {-1e7, -1e7, -1e7};
        f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
        f.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        f.flight.pos = {50000, 50000, 50000};
        f.flight.vel = {0, 0, 300}; f.flight.target_vel = {0, 0, 300};
        sc::Script* s = EngineOps::script0(e);
        if (!s) return 0.0;
        s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string("stop")); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
        EngineOps::op(e, *s, 0x80a7);
        if (with_torpedo) {   // torpedo from the front, just left (+x) past the ship; speed per tick as fire_photon
            auto& tps = EngineOps::torpedoes(e);
            tps.emplace_back();
            auto& tp = tps.back();
            tp.owner = e.player(); tp.pos = {50060, 50000, 50800}; tp.dir = {0, 0, -1};
            tp.speed = 45; tp.vmax = 45; tp.acc = 0; tp.vel = {0, 0, -45}; tp.life = 1e9;
        }
        const double x0 = f.flight.pos[0];
        run(300);
        return f.flight.pos[0] - x0;
    };
    const double free_x = run_case(false), avoid_x = run_case(true);
    std::fprintf(stderr, "Evasion torpedo: x free %.3f, with torpedo %.3f\n", free_x, avoid_x);
    CHECK(std::fabs(free_x) < 1.0);
    CHECK(avoid_x < -1.0);   // torpedo at +x → away to −x
}

TEST("shipaction caOff/caOn/ShotCAOff/caOffFor (0x480540/0x480570/0x481f10/0x4805b0): controller flags lock the evasion 0x4c0870 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    // pre: commands before the stop; result: sideways offset x after 1.5 s (obstacle at +x)
    auto run_case = [](std::vector<std::string> pre) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return 0.0;
        const int me = e.player() == 0 ? 1 : 0;
        int other = -1;
        for (size_t i = 0; i < ships.size(); ++i)
            if (int(i) != me && int(i) != e.player() && !ships[i].camera && !ships[i].hidden && !ships[i].deleted) { other = int(i); break; }
        if (other < 0) other = e.player();
        auto& f = ships[size_t(me)];
        auto& g = ships[size_t(other)];
        f.immovable = false; f.ai_goto.on = false; f.combat.alive = true; f.combat.disabled = false;
        f.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        f.flight.pos = {50000, 50000, 50000};
        f.flight.vel = {0, 0, 300}; f.flight.target_vel = {0, 0, 300};
        g.system = f.system;
        g.flight.pos = {50020, 50000, 50900};
        g.flight.vel = {0, 0, 0}; g.flight.target_vel = {0, 0, 0};
        sc::Script* s = EngineOps::script0(e);
        if (!s) return 0.0;
        pre.push_back("stop");
        for (const auto& a : pre) {
            s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string(a)); s->push(sc::Cell::integer(sfa::engine::to_handle(other))); s->push(sc::Cell::integer(0));
            EngineOps::op(e, *s, 0x80a7);
        }
        run(1500);
        return f.flight.pos[0] - 50000.0;
    };
    const double base = run_case({}), off = run_case({"caOff"}), on = run_case({"caOff", "caOn"});
    const double ignore = run_case({"caOffFor"}), cleared = run_case({"caOffFor", "clearCAOffFor"}), shots = run_case({"ShotCAOff"});
    std::fprintf(stderr, "caOff: free %.3f, caOff %.3f, caOn %.3f, caOffFor %.3f, clear %.3f, ShotCAOff %.3f\n", base, off, on, ignore, cleared, shots);
    CHECK(base < -5.0);
    CHECK(std::fabs(off) < 1.0);
    CHECK(on == base);
    CHECK(std::fabs(ignore) < 1.0);
    CHECK(cleared == base);
    CHECK(shots == base);   // 0x4000 locks beams and torpedoes only
}

TEST("shipaction XTargetOn/XTargetOff (0x4826c0/0x482690): set and clear controller +0x12c bit 0x8000, caOn leaves it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr && !ships.empty());
    if (!s || ships.empty()) return;
    auto act = [&](const char* a) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(0))); s->push(s->new_string(a)); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(0));
        EngineOps::op(e, *s, 0x80a7);
    };
    auto& c = ships[0].avoid_ctl;
    CHECK(!c.exclusive_target);
    act("XTargetOn");
    CHECK(c.exclusive_target);
    act("caOn");   // 0x480570 clears 0x2000 and 0x4000 only
    CHECK(c.exclusive_target);
    act("xtargetoff");   // comparison case insensitive (0x598a60)
    CHECK(!c.exclusive_target);
}

TEST("Homing 0x4879c0/0x487a20: a torpedo with a target bends to the attack point, without a target it flies straight (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    auto run_case = [](bool guided) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        auto& ships = EngineOps::ships(e);
        if (ships.size() < 2 || e.player() < 0) return 0.0;
        const int me = e.player() == 0 ? 1 : 0;
        for (size_t i = 0; i < ships.size(); ++i)
            if (int(i) != me) ships[i].flight.pos = {-1e7, -1e7, -1e7};
        auto& f = ships[size_t(me)];
        f.immovable = true; f.combat.alive = true;
        f.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        f.flight.pos = {50000, 50000, 50000};
        f.flight.vel = {0, 0, 0}; f.flight.target_vel = {0, 0, 0};
        auto& tps = EngineOps::torpedoes(e);
        tps.emplace_back();
        auto& tp = tps.back();   // 800 to the side, 2000 before the target, flight along +z; values as ROMH (0.5 · 20, 0.01 · 400)
        tp.owner = e.player(); tp.pos = {50800, 50000, 48000}; tp.dir = {0, 0, 1};
        tp.speed = 45; tp.vmax = 45; tp.acc = 0; tp.vel = {0, 0, 45}; tp.life = 1e9;
        if (guided) { tp.guide = me; tp.av = 10; tp.aa = 4; }
        run(500);
        return tps.empty() ? -1e9 : tps.back().pos[0] - 50800.0;
    };
    const double straight = run_case(false), guided = run_case(true);
    std::fprintf(stderr, "Homing: x straight %.3f, with target %.3f\n", straight, guided);
    CHECK(std::fabs(straight) < 1e-9);
    CHECK(guided < -20.0);
}

TEST("Cloak 0x51e710/0x51e740/0x51f3f9/0x51e810: switch on cloak, opacity per frame, flag 4, homing flies straight, decloak (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& ships = EngineOps::ships(e);
    auto net = [&](const char* n) { const int r = ships[size_t(h)].power.find(n); return r >= 0 && ships[size_t(h)].power.res[size_t(r)].online; };
    CHECK(!net("Cloak") && !net("Shields") && !net("Disruptors"));   // ROMH at green: shields and weapons only at red/yellow
    const std::string ch = "cloak" + std::to_string(h);       // sound handle ship+0x1b0 as channel per ship
    auto played = [&](const char* nm) {
        bool hit = false;
        for (const auto& p : e.take_sounds()) hit = hit || p.name == ch + ":" + nm;
        return hit;
    };
    e.take_sounds();
    EngineOps::cloak(e, h);
    CHECK(ships[size_t(h)].cloak == 0x10);                      // "Cloak" is off: first activation (timer), then callback 0x51e740
    CHECK(!played("cloak"));                                  // cross check: no sound before the callback
    run(1100);                                                // Aktivierungszeit 1000 ms (0x5122c6)
    CHECK(net("Cloak"));
    CHECK(ships[size_t(h)].cloak == 2);
    CHECK(played("cloak"));                                   // 0x51e7d0 with cloak.efx
    const uint32_t cuts0 = e.sound_cut_count(ch);
    CHECK(ships[size_t(h)].cloak_alpha < 1.f && ships[size_t(h)].cloak_alpha > 0.5f);
    run(5000);                                                // 76 frames of 0.0125 down to below 0.05
    CHECK(ships[size_t(h)].cloak == 4 && ships[size_t(h)].cloak_alpha == 0.f);
    CHECK(ships[size_t(h)].cloaked());
    CHECK(e.sound_cut_count(ch) == cuts0 + 1);                // 0x51e8b0 ends the cloak sound (0x530230)
    {   // 0x4879c0: a fully cloaked target with cloaking device → normal flight, the plan stays
        auto& s = ships[size_t(h)];
        s.flight.pos = {50000, 50000, 50000};
        s.immovable = true;
        auto& tps = EngineOps::torpedoes(e);
        tps.emplace_back();
        auto& tp = tps.back();
        tp.owner = e.player(); tp.pos = {50800, 50000, 48000}; tp.dir = {0, 0, 1};
        tp.speed = 45; tp.vmax = 45; tp.acc = 0; tp.vel = {0, 0, 45}; tp.life = 1e9;
        tp.guide = h; tp.av = 10; tp.aa = 4;
        run(500);
        CHECK(!tps.empty() && tps.back().pos[0] == 50800.0 && tps.back().guide == h);
        tps.clear();
    }
    e.take_sounds();
    EngineOps::uncloak(e, h);
    CHECK(ships[size_t(h)].cloak == 8 && !net("Cloak"));    // flag 8, "Cloak" switched off (0x510e60)
    CHECK(played("decloak"));                                 // 0x51e891 with decloak.efx
    const uint32_t cuts1 = e.sound_cut_count(ch);
    run(5000);
    CHECK(ships[size_t(h)].cloak == 0x10 && ships[size_t(h)].cloak_alpha == 1.f);
    CHECK(e.sound_cut_count(ch) == cuts1 + 1);                // 0x51e900 ends it as well
    CHECK(!ships[size_t(h)].cloaked());
    // red, weapons and shields on. switching on "Cloak" calls actCloak(1) before the activation time (0x511326 → 0x51be50): silent
    // primary, secondary weapon and shields off, so that the power suffices (before 1550 < 2500), the cloak begins.
    ships[size_t(h)].alert = 0;                               // red: shields and weapons free (RedAlert of the .SHP), "Cloak" listed nowhere
    ships[size_t(h)].alert_set = true;
    for (const char* n : {"Shields", "Disruptors", "Plasma"}) sfa::game::res_activate(ships[size_t(h)].power, ships[size_t(h)].power.find(n));
    CHECK(net("Shields") && net("Disruptors") && net("Plasma"));
    EngineOps::cloak(e, h);
    CHECK(!net("Shields") && !net("Disruptors") && !net("Plasma"));   // off before the timer already
    run(1100);
    CHECK(net("Cloak") && ships[size_t(h)].cloak == 2);
    // cloaked: actShields/actPhotons/actPhasers refuse (ship+0x1cc & 6, 0x51bb7a/0x51bf6a/0x51c00a)
    CHECK(!EngineOps::engage(e, h, "Shields") && !net("Shields"));
    // decloak: "Cloak" off → actCloak(0) (0x510eb1) switches weapons and shields on again (0x51bed0, not silent: activation time
    // with timer, 0x51140b). at expiry "Cloak" has given up its power (0x511da0), the timer switches on (0x5116d0).
    EngineOps::uncloak(e, h);
    CHECK(!net("Cloak") && ships[size_t(h)].cloak == 8);
    run(1100);
    CHECK(net("Shields") && net("Disruptors") && net("Plasma"));
}

TEST("Callbacks act… 0x518df0/0x51bc00: a handler without procedure permits on and refuses off, without handler unchanged, actTrans without callback (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& ships = EngineOps::ships(e);
    auto net = [&](const char* n) { const int r = ships[size_t(h)].power.find(n); return r >= 0 && ships[size_t(h)].power.res[size_t(r)].online; };
    CHECK(net("Sensors") && net("Comm"));
    // without handler (+0x5c = 0): actComm permits, switching off as before
    EngineOps::disengage(e, h, "Comm");
    CHECK(!net("Comm"));
    // handler without a valid procedure: the result cell stays (integer, on/off) (0x42ea4b) → off is refused (0x510eb1 → 0x510f96)
    EngineOps::set_activate_handler(e, h, "sensors", -1);
    EngineOps::disengage(e, h, "Sensors");
    CHECK(net("Sensors"));
    // transporter: actTrans is missing in table 0x5cd8b8 → no callback, the handler has no effect
    EngineOps::set_activate_handler(e, h, "transporter", -1);
    ships[size_t(h)].alert = 0;
    ships[size_t(h)].alert_set = true;
    sfa::game::res_activate(ships[size_t(h)].power, ships[size_t(h)].power.find("Transporter"));
    CHECK(net("Transporter"));
    EngineOps::disengage(e, h, "Transporter");
    CHECK(!net("Transporter"));
}

TEST("Alert handler 0x432820: genericAlertHandler (2 parameters) gets {ship handle, level} through 0x42e9f0, a wrong number of arguments refuses (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = nullptr;   // the script with genericAlertHandler
    uint32_t generic = 0, noargs = 0;
    for (size_t i = 0; i < EngineOps::host(e).count() && !generic; ++i) {
        s = EngineOps::host(e).at(i);
        noargs = 0;
        for (size_t k = 1; k < s->file().procs.size(); ++k) {
            const auto& p = s->file().procs[k];
            if (p.start && p.name == "genericAlertHandler") generic = uint32_t(k);
            if (p.start && p.nargs == 0 && !(p.flags & 4) && !noargs) noargs = uint32_t(k);
        }
    }
    CHECK(generic != 0 && s->file().procs[generic].nargs == 2 && noargs != 0);
    if (!generic || !noargs) return;
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto set = [&](uint32_t p) { s->push(sc::Cell::integer(p)); CHECK(EngineOps::op(e, *s, 0x811d)); };
    auto wrong = [&] { return std::count(e.log().begin(), e.log().end(), "Wrong number of args to procedure " + s->file().procs[noargs].name); };
    set(noargs);
    CHECK(!EngineOps::request_alert(e, h, 0));                    // 0 instead of 2 arguments: 0x42eb1e, the call fails
    CHECK(wrong() == 1);
    set(generic);
    EngineOps::request_alert(e, h, 0);
    CHECK(wrong() == 1);                                           // two arguments fit
}

TEST("0x510fc0 children through 0x511a60: the immediate way without immediate switch gives sub resources their own activation time, timer 0x5116d0 switches them at once (0x51182c) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(300);   // close the start dialog: it is modal and halts the event list (0x410920)
    { int x = 0, y = 0; if (e.dialog_option_point(0, x, y)) { e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); } }
    run(1500); e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sh.alert_set = false;                                          // without lock of the alert level (0x510ff4)
    auto& net = sh.power;
    const int s = net.find("Shields");
    CHECK(s >= 0 && !net.res[size_t(s)].children.empty());
    if (s < 0 || net.res[size_t(s)].children.empty()) return;
    const int c = net.res[size_t(s)].children[0];
    CHECK(!net.res[size_t(s)].online && net.res[size_t(c)].activate_ms > 0);
    // timer of the parent resource: after expiry the children at once too
    EngineOps::engage(e, h, "Shields");
    run(500);
    CHECK(!net.res[size_t(s)].online);
    run(700);
    CHECK(net.res[size_t(s)].online && net.res[size_t(c)].online);
    // immediate way (activation time 0): children with their own activation time
    EngineOps::disengage(e, h, "Shields");
    CHECK(!net.res[size_t(s)].online && !net.res[size_t(c)].online);
    net.res[size_t(s)].activate_ms = 0;
    CHECK(EngineOps::engage(e, h, "Shields"));
    CHECK(net.res[size_t(s)].online && !net.res[size_t(c)].online);
    run(1100);
    CHECK(net.res[size_t(c)].online);
}

TEST("Pause 0x440cf0 → 0x410920: the help page halts the power timer (0x51144f) and shifts it by its duration, also the running reload lock (0x52ccb0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);   // lead up as in test \"Action 34 …\"
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sh.alert_set = false;
    const int s = sh.power.find("Shields");
    CHECK(s >= 0);
    if (s < 0) return;
    const uint32_t act = uint32_t(sh.power.res[size_t(s)].activate_ms);
    CHECK(act > 200 && act < 5000);
    EngineOps::engage(e, h, "Shields");
    run(100);
    auto& pb = sh.combat.phaser_banks;                   // reload lock (0x51bc60, flag 0x10): one is running, one has expired
    CHECK(pb.size() >= 2);
    if (pb.size() < 2) return;
    pb[0].ready_ms = double(e.debug_now()) + 500.0;
    pb[1].ready_ms = double(e.debug_now()) - 1.0;
    const double r0 = pb[0].ready_ms, r1 = pb[1].ready_ms;
    e.trigger_action(34);                                // help 0x46dca0: pause on
    CHECK(e.debug_help_page());
    run(act + 1000);                                     // cross check: without pause the period would be long over
    CHECK(!sh.power.res[size_t(s)].online);
    e.key(41);                                           // ESC: pause off, period shifted by the duration of the page
    CHECK(!e.debug_help_page());
    run(act - 100 - 60);
    CHECK(!sh.power.res[size_t(s)].online);
    CHECK(pb[0].ready_ms - r0 >= double(act + 1000) && pb[0].ready_ms - r0 < double(act + 1100));   // 0x52ccb0: +0x8c by the pause duration
    CHECK(pb[1].ready_ms == r1);                                                                     // without flag 0x10 unchanged
    run(120);
    CHECK(sh.power.res[size_t(s)].online);
}

TEST("Pause 0x440cf0 → 0x42f990/0x42f9b0: timed calls of the scripts (call_delayed) stand still during the help page and are shifted (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);   // lead up as in test \"Action 34 …\"
    auto timed = [&] {   // procedure name → due time of all waiting timed calls (flag 1)
        std::map<std::string, uint32_t> m;
        const auto& h = e.debug_script_host();
        for (size_t i = 0; i < h.count(); ++i) {
            std::istringstream in(h.at(i)->describe_triggers());
            for (std::string l; std::getline(in, l);) {
                const size_t z = l.find(": time"), f = l.find("due "), a = l.find("-> ");
                if (z == std::string::npos || f == std::string::npos || a == std::string::npos) continue;
                m[l.substr(0, z) + "/" + l.substr(a + 3)] = uint32_t(std::stoul(l.substr(f + 4)));
            }
        }
        return m;
    };
    const auto before = timed();
    CHECK(!before.empty());
    if (before.empty()) return;
    e.trigger_action(34);
    CHECK(e.debug_help_page());
    const uint32_t t0 = e.debug_now();
    run(5000);
    CHECK(timed() == before);                            // 0x42f6f0 skipped, nothing became due or was shifted
    e.key(41);
    run(20);
    const uint32_t d = e.debug_now() - t0;
    const auto after = timed();
    for (const auto& [k, due] : before)
        if (after.count(k)) CHECK(after.at(k) - due + 20 >= d && after.at(k) - due <= d);   // 0x42f9b0: +8 += pause duration (detection per frame, ±20 ms)   // 0x42f9b0: +8 += pause duration
    CHECK(!after.empty());
}

TEST("0x510fc0 destroyed (flag 1 missing): 0x51131a restores through 0x511a70; detached (0x400) it stays off, timer 0x5116f3 does not switch (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(300);   // close the start dialog: it is modal and halts the event list (0x410920)
    { int x = 0, y = 0; if (e.dialog_option_point(0, x, y)) { e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); } }
    run(1500); e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sh.alert_set = false;
    auto& net = sh.power;
    const int s = net.find("Shields");
    CHECK(s >= 0 && !net.res[size_t(s)].online && net.res[size_t(s)].activate_ms > 0);
    if (s < 0) return;
    net.res[size_t(s)].destroyed = true;
    EngineOps::engage(e, h, "Shields");
    CHECK(!net.res[size_t(s)].destroyed);
    run(1200);
    CHECK(net.res[size_t(s)].online);
    EngineOps::disengage(e, h, "Shields");
    net.res[size_t(s)].destroyed = true;
    net.res[size_t(s)].detached = true;                            // 0x511a78: flag 0x400 → not restored
    EngineOps::engage(e, h, "Shields");
    CHECK(net.res[size_t(s)].destroyed);
    run(1200);
    CHECK(!net.res[size_t(s)].online);
}

TEST("setactivatehandler 0x527fc0: handler for the direct sub resources too, procedure 0 removes; 0x42e9f0 with a wrong number of arguments leaves the cell (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::script0(e);
    uint32_t proc0 = 0;   // a procedure with code and without arguments
    for (size_t k = 1; k < s->file().procs.size() && !proc0; ++k)
        if (s->file().procs[k].start && s->file().procs[k].nargs == 0 && !(s->file().procs[k].flags & 4)) proc0 = uint32_t(k);
    CHECK(proc0 != 0);
    if (!proc0) return;
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto set = [&](const char* res, uint32_t p) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
        s->push(s->new_string(res));
        s->push(sc::Cell::integer(p));
        CHECK(EngineOps::op(e, *s, 0x80ca));
    };
    set("Shields", proc0);
    CHECK(EngineOps::has_activate_handler(e, h, "shields") && EngineOps::has_activate_handler(e, h, "shieldtop") &&
          EngineOps::has_activate_handler(e, h, "shieldbottom"));
    CHECK(!EngineOps::has_activate_handler(e, h, "sensors"));
    set("Nichtda", proc0);                                         // 0x512630 finds nothing → no entry
    CHECK(!EngineOps::has_activate_handler(e, h, "nichtda"));
    // Sensors: procedure without arguments, call with one → 0x42eb1e \"Wrong number of args\", cell stays (integer 0) → off refused
    set("Sensors", proc0);
    auto& ships = EngineOps::ships(e);
    const int r = ships[size_t(h)].power.find("Sensors");
    CHECK(ships[size_t(h)].power.res[size_t(r)].online);
    EngineOps::disengage(e, h, "Sensors");
    CHECK(ships[size_t(h)].power.res[size_t(r)].online);
    CHECK(std::count(e.log().begin(), e.log().end(), "Wrong number of args to procedure " + s->file().procs[proc0].name) >= 1);
    set("Sensors", 0);                                             // procedure 0: script 0, no handler (0x527fd5)
    CHECK(!EngineOps::has_activate_handler(e, h, "sensors"));
    EngineOps::disengage(e, h, "Sensors");
    CHECK(!ships[size_t(h)].power.res[size_t(r)].online);
}

TEST("loadship2 flag 4 (0x51303f): with cloaking device fully cloaked at once (0x51e8b0), without only message 0x5cdef4 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    auto load2 = [&](const char* type, int flags) {
        s->push(s->new_string(type));
        s->push(sc::Cell::integer(uint32_t(flags)));
        CHECK(EngineOps::op(e, *s, 0x8133));
        return sfa::engine::from_handle(s->pop().v);
    };
    auto& ships = EngineOps::ships(e);
    const int h = load2("Romulan Heavy Cruiser", 4);
    CHECK(h >= 0);
    if (h < 0) return;
    const auto& r = ships[size_t(h)];
    CHECK(r.cloak == 4 && r.cloak_alpha == 0.f && r.cloaked());
    const int c = r.power.find("Cloak");
    CHECK(c >= 0 && !r.power.res[size_t(c)].online);   // 0x51e8b0 does not switch the resource on
    const int f = load2("USS Enterprise", 4);
    CHECK(f >= 0);
    if (f < 0) return;
    CHECK(ships[size_t(f)].cloak == 0x10 && ships[size_t(f)].cloak_alpha == 1.f && !ships[size_t(f)].cloaked());
}

TEST("Failure callback (shipresourcefail 0x41e930 → 0x52b380, call 0x51c1c0): gate 0x51c270 calls the procedure at state 1/5 with (Name, code) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = nullptr;   // M01X; setFirstEvent puts its first argument into global variable 14
    uint32_t proc = 0;
    for (size_t i = 0; i < EngineOps::host(e).count() && !proc; ++i) {
        s = EngineOps::host(e).at(i);
        for (size_t k = 0; k < s->file().procs.size(); ++k) if (s->file().procs[k].start && s->file().procs[k].name == "setFirstEvent") proc = uint32_t(k);
    }
    CHECK(proc != 0);
    if (!proc) return;
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto set_cb = [&](uint32_t p) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
        s->push(sc::Cell::integer(p));
        CHECK(EngineOps::op(e, *s, 0x8117));
    };
    auto calls = [&] { return std::count(e.log().begin(), e.log().end(), std::string("Failure callback called for resource Cloak")); };
    auto& sh = EngineOps::ships(e)[size_t(h)];
    const int c = sh.power.find("Cloak");
    CHECK(c >= 0 && !sh.power.res[size_t(c)].online);
    set_cb(proc);
    EngineOps::cloak_begin(e, h);                                  // off, no activation: state 1
    CHECK(calls() == 1);
    CHECK(s->to_string(s->debug_global(14)) == "Cloak");           // name in the spelling of the .SHP (res+0)
    CHECK(sh.cloak == 0x10);   // constructor 0x510514
    EngineOps::cloak(e, h);                                        // 0x51e710: activation running → state 8, no callback
    EngineOps::cloak_begin(e, h);
    CHECK(calls() == 1);
    set_cb(0);                                                     // procedure 0 deletes (0x52b3a0)
    sh.power_timers.clear();
    EngineOps::cloak_begin(e, h);
    CHECK(calls() == 1);
    CHECK(sh.fail_cb_script == nullptr && sh.fail_cb_proc == 0);
}

TEST("Warp: warpThem 0x5401f0 / doWarp 0x540510 – switch on silently, failure callback when off (1) and without power (4), useWarp locks when towed, then warp off (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int me = e.player();
    CHECK(me >= 0);
    if (me < 0) return;
    sc::Script* s = nullptr;   // callback: setFirstEvent puts the first argument (name of the resource) into global variable 14
    uint32_t proc = 0;
    for (size_t i = 0; i < EngineOps::host(e).count() && !proc; ++i) {
        s = EngineOps::host(e).at(i);
        for (size_t k = 0; k < s->file().procs.size(); ++k) if (s->file().procs[k].start && s->file().procs[k].name == "setFirstEvent") proc = uint32_t(k);
    }
    CHECK(proc != 0);
    if (!proc) return;
    s->push(sc::Cell::integer(sfa::engine::to_handle(me)));
    s->push(sc::Cell::integer(proc));
    CHECK(EngineOps::op(e, *s, 0x8117));
    auto count = [&](const std::string& line) { return std::count(e.log().begin(), e.log().end(), line); };
    auto& sh = EngineOps::ships(e)[size_t(me)];
    const int w = sh.power.find("Warp");
    CHECK(w >= 0);
    if (w < 0) return;
    auto& wr = sh.power.res[size_t(w)];
    CHECK(!wr.online);                                             // off on loading (flag 1 only)
    CHECK(sh.warp_desired == 4.0f);                                // 0x517b62
    const std::string home = sh.system;
    const float health = wr.health;
    auto warp = [&] { e.debug_cmd("con warp s1222"); for (int i = 0; i < 400 && EngineOps::warp_running(e); ++i) run(100); };   // wait for the sequence to the end
    // destroyed: the silent switching on fails → \"warp not on\", message 1, callback (Warp, 1)
    wr.health = 0.f;
    warp();
    CHECK(sh.system == home && !wr.online);
    CHECK(count("warpThem failed: warp not switched on") == 1);
    CHECK(count("Failure callback called for resource Warp") == 1);
    CHECK(s->to_string(s->debug_global(14)) == "Warp");
    // switched on, but no effective factor (power · health < 2500): NOPOWER → callback (Warp, 4), warp off again
    // switching on requires demand 2000 ≤ reachable · health (0x511491), the factor power · health ≥ 2500 (0x5a81a8): 0.25 lies in between
    wr.health = 0.25f;
    warp();
    CHECK(sh.system == home && !wr.online);
    CHECK(count("warpThem failed: warp not switched on") == 1);
    CHECK(count("Failure callback called for resource Warp") == 2);
    CHECK(sh.warp_desired == 0.0f);                                // 0x540840: the desired factor drops to the reachable one (0x54086e–0x540872)
    // towed (ship+0x4bc): useWarp returns 1 → no jump, no callback, allocation stays at the jump demand
    wr.health = health;
    sh.warp_desired = sfa::game::warp_set_desired(sh.power, w, 4.0);   // as the navigation (0x454f90 → 0x53f6f0)
    sh.combat.tractored_by = me == 0 ? 1 : 0;
    warp();
    CHECK(sh.system == home);
    CHECK(count("doWarp failed: use() returned ≠ 0") == 1);
    CHECK(count("Failure callback called for resource Warp") == 2);
    CHECK(wr.online && wr.alloc == sfa::game::warp_need(sh.power, w, sh.warp_desired));
    // free: jump; allocation and demand back, then warp off (0x510e60)
    sh.combat.tractored_by = -1;
    wr.alloc = wr.need = wr.need_base;
    // sequence from the key: key lock (0x43c000), 750 ms until TurnToClear, warp at the earliest after its duration (3000·0.001 − 0.75 s),
    // RWarpOut 3000 ms, 1000 ms timer; only then system change and release of the keys (0x53ffa4)
    const uint32_t t0 = t;
    e.debug_cmd("con warp s1222");
    CHECK(EngineOps::warp_running(e) && EngineOps::keys_locked(e));
    e.debug_cmd("con warp s1222");                                  // second start while warp runs: nothing (0x9800000)
    e.key_hold(82);                                                 // held in the lock: table 0x61b5c0 keeps filling
    CHECK(EngineOps::any_dik_held(e));
    run(740);
    CHECK(EngineOps::warp_phase(e) == 1);                           // still in the 750 ms timer
    uint32_t t_change = 0;
    for (int i = 0; i < 2000 && EngineOps::warp_running(e); ++i) {
        run(20);
        if (!t_change && EngineOps::ships(e)[size_t(me)].system == "s1222") t_change = t;
        if (!t_change) CHECK(EngineOps::keys_locked(e));
    }
    CHECK(t_change != 0 && t_change - t0 >= 750 + 2250 + 3000 + 1000);
    CHECK(!EngineOps::keys_locked(e));
    CHECK(!EngineOps::any_dik_held(e));                             // 0x43c000(0) → 0x55b3f0: release empties the key table
    const auto& after = EngineOps::ships(e)[size_t(me)];           // enter_system loads the ships of the target: fetch references anew
    CHECK(after.system == "s1222");
    CHECK(!after.power.res[size_t(w)].online);
    CHECK(after.power.res[size_t(w)].need == after.power.res[size_t(w)].need_base);   // 0x5407a2: demand back
    CHECK(after.warp_name == "Starbase");                         // 0x53fbea releases s1222, after that setwarpsuccess (m01x) sets the next target
}

TEST("Warp with tractor target 0x53fbc0/0x53fee0: the towed ship changes into the target system too, beam stays (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int me = e.player();
    CHECK(me >= 0);
    if (me < 0) return;
    const int tow = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(tow >= 0);
    if (tow < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(me)];
    auto& to = EngineOps::ships(e)[size_t(tow)];
    to.system = sh.system;
    // switch on in front of the bow and through t (0x5284a0): without beam power or behind the stern 0x4dfb4f/0x4dfc28 releases at once
    to.flight.pos = {sh.flight.pos[0] + sh.flight.rot[2] * 1000, sh.flight.pos[1] + sh.flight.rot[5] * 1000, sh.flight.pos[2] + sh.flight.rot[8] * 1000};
    to.flight.vel = {0, 0, 0};
    { sfa::game::DamageOutcome out; sfa::game::disable_ship(to.power, out); to.combat.disabled = true; }   // 0x52b060 as after disabling
    sh.combat.target = tow;
    run(500); e.key(23); run(3000);
    CHECK(sh.combat.tractor_target == tow);
    e.debug_cmd("con warp s1222");
    for (int i = 0; i < 2000 && EngineOps::warp_running(e); ++i) run(20);
    CHECK(EngineOps::ships(e)[size_t(me)].system == "s1222");
    CHECK(EngineOps::ships(e)[size_t(tow)].system == "s1222");
    CHECK(EngineOps::ships(e)[size_t(me)].combat.tractor_target == tow);
}

TEST("Pause 0x440cf0 → 0x410920: the warp delay (0x53f945, 750 ms through 0x4107d0) stands still during the help page (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);   // lead up as in test \"Action 34 …\"
    e.debug_cmd("con warp Huron");
    CHECK(EngineOps::warp_phase(e) == 1);   // Delay
    run(400);
    e.trigger_action(34);
    CHECK(e.debug_help_page());
    run(3000);
    CHECK(EngineOps::warp_phase(e) == 1);   // stands still
    e.key(41);
    run(300);
    CHECK(EngineOps::warp_phase(e) == 1);   // 400 + 300 < 750 (±1 frame detection)
    run(100);
    CHECK(EngineOps::warp_phase(e) == 2);   // Turn
}

TEST("Message window 0x40b6b0 without pause: the wait loop 0x40b7cd calls the frame body, the warp delay runs out in the window (K77: frame body measured, event list without pause statically 0x444f15) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("con warp Huron");
    CHECK(EngineOps::warp_phase(e) == 1);
    run(200);
    EngineOps::history_off(e);   // otherwise info line without window (0x40b74f)
    EngineOps::say(e, "Test", "message text");
    CHECK(EngineOps::say_window(e));
    if (!EngineOps::say_window(e)) return;
    run(400);
    CHECK(EngineOps::warp_phase(e) == 1);   // 200 + 400 < 750
    run(400);
    CHECK(EngineOps::say_window(e));
    CHECK(EngineOps::warp_phase(e) >= 2);   // event list 0x4107d0 in the frame body (0x444f55 → 0x410870): due in the open window
    e.key(44);
    run(60);
    CHECK(!EngineOps::say_window(e));
}

TEST("Message window 0x40b7cd: timed calls become due in the window, in the waiting script too (0x42ecd0 sets +0x8c = 0, then locked again) (K77) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    // earliest waiting timed call (flag 1): script and due time
    sfa::script::Script* owner = nullptr;
    std::string key;
    uint32_t due = UINT32_MAX;
    const auto& h = e.debug_script_host();
    auto pending = [&](const std::string& k) {
        for (size_t i = 0; i < h.count(); ++i) {
            std::istringstream in(h.at(i)->describe_triggers());
            for (std::string l; std::getline(in, l);) if (l.find(": time") != std::string::npos && l.find(k) != std::string::npos) return true;
        }
        return false;
    };
    for (size_t i = 0; i < h.count(); ++i) {
        std::istringstream in(h.at(i)->describe_triggers());
        for (std::string l; std::getline(in, l);) {
            const size_t z = l.find(": time"), f = l.find("due "), a = l.find("-> ");
            if (z == std::string::npos || f == std::string::npos || a == std::string::npos) continue;
            const uint32_t d = uint32_t(std::stoul(l.substr(f + 4)));
            if (d < due) { due = d; owner = const_cast<sfa::script::Script*>(h.at(i)); key = l.substr(f); }
        }
    }
    CHECK(owner != nullptr);
    if (!owner) return;
    EngineOps::history_off(e);   // window instead of info line (0x40b74f)
    e.say_message(owner, "Test", "message text", "DLGCH000");   // without medium: waits for a key
    CHECK(EngineOps::say_window(e));
    CHECK(pending(key));
    run(due > e.debug_now() ? due - e.debug_now() + 200 : 200);
    CHECK(EngineOps::say_window(e));
    CHECK(!pending(key));                                       // ran in the window (0x42f6f0 in the frame body)
    CHECK((owner->flags() & sfa::script::Script::F_CHILD) != 0);   // locked again afterwards (+0x8c back from the frame)
    e.key(44);
    run(60);
    CHECK(!EngineOps::say_window(e));
}

TEST("Info line window 0x40abe0: the menu in flight removes it (0x44bf64/0x44c144), only the expiry of a line builds it anew (0x4162b4) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    run(8000);   // let existing info lines expire
    EngineOps::add_info(e, "Test", "first line");
    run(1000);
    EngineOps::add_info(e, "Test", "second line");
    CHECK(EngineOps::info_shown(e) && EngineOps::info_lines(e) >= 2);
    const size_t n = EngineOps::info_lines(e);
    e.key(41);   // ESC: mission menu (action 33)
    run(200);
    CHECK(EngineOps::menu_open(e));
    CHECK(!EngineOps::info_shown(e));
    e.mouse_move(480, 101 + 32 * 1 + 10); run(100);   // slot 1: WEITER
    e.mouse_button(480, 101 + 32 * 1 + 10, true); run(60);
    e.mouse_button(480, 101 + 32 * 1 + 10, false); run(200);
    CHECK(!EngineOps::menu_open(e));
    CHECK(EngineOps::info_lines(e) == n);       // lines stay (the pause shifts their expiry)
    CHECK(!EngineOps::info_shown(e));           // window stays away
    run(4500);                                  // first line expires (5 s after the entry, shifted by the pause)
    CHECK(EngineOps::info_lines(e) == n - 1);
    CHECK(EngineOps::info_shown(e));
}

TEST("Info line window 0x40abe0: stations remove it on entering and leaving (doX 0x53d6f9 ff.), science builds it anew during setup (0x5084c7) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    EngineOps::add_info(e, "Test", "line");
    run(40);
    CHECK(EngineOps::info_shown(e));
    CHECK(EngineOps::start_comm(e));
    run(40);
    CHECK(!EngineOps::info_shown(e));            // radio (0x403120) does not build it anew
    EngineOps::end_station(e);
    run(40);
    CHECK(!EngineOps::info_shown(e));
    EngineOps::add_info(e, "Test", "new line");
    run(40);
    CHECK(EngineOps::info_shown(e));
    CHECK(EngineOps::start_science(e));
    run(40);
    CHECK(EngineOps::info_shown(e));             // 0x5084c7
    EngineOps::end_station(e);                   // button LIBRARY of science (station_science.cpp: end_station + start_station in the same step)
    CHECK(EngineOps::start_library(e));
    run(40);
    CHECK(EngineOps::info_shown(e));             // library 0x43d9e0 in the same wrapper doScience: no 0x40abe0 on the change
    EngineOps::end_station(e);
    run(40);
    CHECK(!EngineOps::info_shown(e));            // 0x53d78e
}

TEST("Conversation over an open radio station (HAIL 0x403f90 → sayrun 0x4079b0): keys and clicks belong to the dialog, the station stays open (0x53e480) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true); run(40); e.mouse_button(x, y, false); run(40); };
    int x = 0, y = 0;
    run(400); e.key(44); run(300);
    CHECK(e.dialog_option_point(0, x, y)); click(x, y);
    run(1500); e.key(44); run(200); e.key(44); run(3000);
    CHECK(!e.dialog_active() && EngineOps::start_comm(e));
    run(100);
    click(150, 255);                 // first entry of the radio list: starbase
    click(198, 405);                 // RUFEN
    run(500);
    for (int i = 0; i < 40 && e.dialog_active() && !e.dialog_option_point(0, x, y); ++i) run(500);
    CHECK(e.dialog_active() && EngineOps::station_open(e) && e.dialog_option_point(0, x, y));
    if (!e.dialog_active()) return;
    const auto before = e.frame();
    e.key(41); run(100);             // ESC: the choice stays, the station does not close (comparison \"comm\", 136 s)
    CHECK(e.dialog_active() && EngineOps::station_open(e));
    CHECK(e.frame().data == before.data);
    const size_t n = e.log().size();
    click(x, y);                     // the answer is selectable
    bool chosen = false;
    for (size_t i = n; i < e.log().size(); ++i) chosen = chosen || e.log()[i].find("dialog: chose") != std::string::npos;
    CHECK(chosen);
}

TEST("Pause 0x4093e0: the end of a sound during the help page is noted in [0x5d8f60] (one slot) and made up for after the pause in 0x40a9f0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.trigger_action(34);
    CHECK(e.debug_help_page());
    run(40);
    EngineOps::keep_media_events(e);
    EngineOps::media_events(e).clear();
    EngineOps::media_after(e, "first", 100);
    EngineOps::media_after(e, "second", 300);
    run(1000);
    CHECK(EngineOps::media_events(e).empty());
    CHECK(EngineOps::media_deferred(e) == "second");   // 0x40940a overwrites the slot
    e.key(41);
    run(40);
    CHECK(EngineOps::media_deferred(e).empty());
    bool zweiter = false, erster = false;
    for (const auto& n : EngineOps::media_events(e)) { zweiter |= n == "second"; erster |= n == "first"; }
    CHECK(zweiter && !erster);
}

TEST("Pause 0x440cf0 → 0x410920: with SPEECH off the voice timer (0x53f029, 2000 ms, callback 0x53f190) stands and is shifted (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(5000);
    for (int i = 0; i < 4 && e.dialog_active(); ++i) { e.key(44); run(300); }   // finish the M02 start dialog after an aborted log
    EngineOps::cut_speech(e); run(100);
    EngineOps::opts(e).sound_flags |= 4;   // SPEECH off
    e.trigger_action(34);
    CHECK(e.debug_help_page());
    run(40);
    EngineOps::speech(e, "gibtesnicht");   // without file: 2000 ms
    CHECK(!e.debug_speech_free());
    run(5000);
    CHECK(!e.debug_speech_free());         // stands in the pause
    e.key(41);
    run(1800);
    CHECK(!e.debug_speech_free());         // 2000 ms from the start of the pause, after the pause
    run(300);
    CHECK(e.debug_speech_free());
}

TEST("Ship list: references stay valid when further ships are loaded (objects are fixed in the original) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    const int a = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(a >= 0);
    if (a < 0) return;
    const sfa::engine::ShipInst* p = &EngineOps::ships(e)[size_t(a)];
    for (int i = 0; i < 40; ++i) EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(p == &EngineOps::ships(e)[size_t(a)]);
    CHECK(e.handle_of(*p) == a);
}

TEST("getshipsysdamage 0x41eac0 → 0x4327c0: damage +0x20 · 100 / hit points +0x24 (integer), missing system −1, missing ship 0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::host(e).at(0);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sys = EngineOps::ships(e)[size_t(h)].power.systems;
    CHECK(!sys.empty()); if (sys.empty()) return;
    sys[0].hit_points = 300; sys[0].damage = 200;
    auto get = [&](uint32_t handle, const std::string& name) {
        s->push(sc::Cell::integer(handle)); s->push(s->new_string(name));
        CHECK(EngineOps::op(e, *s, 0x8119));
        return int32_t(s->pop().v);
    };
    std::string upper = sys[0].name; for (auto& c : upper) c = char(std::toupper(uint8_t(c)));
    CHECK(get(sfa::engine::to_handle(h), upper) == 66);          // 20000 / 300 truncated, name case insensitive (0x598a60)
    CHECK(get(sfa::engine::to_handle(h), "gibtesnicht") == -1);  // 0x4327e0
    CHECK(get(9999, upper) == 0);                       // 0x41eac3: result stays 0
}

TEST("moveinfrontof 0x422530 → 0x433260: (ship, object, name, distance), area direction normalised · distance + object position, without rotation; if the area is missing (0,0,1) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::host(e).at(0);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& ships = EngineOps::ships(e);
    ships.emplace_back();   // object without ship data (def.id empty), like a celestial body from findobj
    const int o = int(ships.size()) - 1;
    ships[size_t(o)].flight.pos = {1000, 2000, 3000};
    sfa::engine::ShipInst::Named nd; nd.name = "Western Kurat Desert"; nd.p[0] = 0; nd.p[1] = 3; nd.p[2] = 4;
    ships[size_t(o)].subtargets.push_back(nd);
    const auto rot0 = ships[size_t(h)].flight.rot;
    auto mv = [&](const std::string& name) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(sc::Cell::integer(sfa::engine::to_handle(o)));
        s->push(s->new_string(name)); s->push(sc::Cell::integer(500));
        CHECK(EngineOps::op(e, *s, 0x8164));
        return ships[size_t(h)].flight.pos;
    };
    auto p = mv("western kurat desert");                 // comparison case insensitive (0x598a60)
    CHECK(std::fabs(p[0] - 1000) < 1e-6 && std::fabs(p[1] - 2300) < 1e-6 && std::fabs(p[2] - 3400) < 1e-6);
    CHECK(ships[size_t(h)].flight.rot == rot0);           // 0x51e650 sets the position only
    // 0x433260: hit point mark (+0x24) takes precedence over p and is turned into world space with the object rotation
    sfa::engine::ShipInst::Named mk; mk.name = "Dock"; mk.p[0] = 0; mk.p[1] = 1; mk.p[2] = 0;
    mk.mark[0] = 0; mk.mark[1] = 0; mk.mark[2] = 10; mk.has_mark = true;
    ships[size_t(o)].subtargets.push_back(mk);
    ships[size_t(o)].flight.rot = {0, 0, 1,  0, 1, 0,  -1, 0, 0};   // +z local → +x world
    p = mv("dock");
    CHECK(std::fabs(p[0] - 1500) < 1e-6 && std::fabs(p[1] - 2000) < 1e-6 && std::fabs(p[2] - 3000) < 1e-6);
    p = mv("gibtesnicht");                                // 0x4332a9: (0,0,1)
    CHECK(std::fabs(p[0] - 1000) < 1e-6 && std::fabs(p[1] - 2000) < 1e-6 && std::fabs(p[2] - 3500) < 1e-6);
}

TEST("inrangeof 0x41a460 → 0x431750: mask & 8 = sun (kind 4), & 2 = planet (1), & 0x16 = moon (3), & 0x32 alone hits no SYS body (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::host(e).at(0);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    auto& sh = EngineOps::ships(e)[size_t(h)];
    s->push(s->new_string("onyx")); s->push(sc::Cell::integer(0)); CHECK(EngineOps::op(e, *s, 0x80cb));   // bodies only after registration as objects
    sh.system = "onyx";
    const sfa::data::StarSystem* sy = EngineOps::system(e, sh.system);
    if (!sy) SKIP("no system");
    auto in = [&](int mask) { s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(sc::Cell::integer(uint32_t(mask))); s->push(sc::Cell::integer(1));
                              CHECK(EngineOps::op(e, *s, 0x80d9)); return int(s->pop().v); };
    auto at = [&](sfa::data::BodyKind k) {
        for (const auto& b : sy->bodies) if (b.kind == k) { sh.flight.pos = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}; return true; }
        return false; };
    CHECK(at(sfa::data::BodyKind::Sun));
    CHECK(in(8) != 0);                       // sun: kind 4
    CHECK(in(0x32) == 0);                    // kind 2 is set by no SYS loader
    CHECK(in(2) == 0);                       // the planet bit does not hit the sun
    CHECK(at(sfa::data::BodyKind::Moon));
    CHECK(in(0x10) != 0);                    // moon: kind 3 (0x16)
    CHECK(in(8) == 0);
    CHECK(count(e, "inRangeOf: no match") == 3);
}

TEST("iogetint 0x41ce30: text requests (0x5bd630), without input field result as empty input atoi(\"\") = 0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::host(e).at(0);
    s->push(s->new_string("Number?"));
    CHECK(EngineOps::op(e, *s, 0x80fa));
    CHECK(s->pop().v == 0);
    CHECK(count(e, "not implemented: iogetint") == 1);
    s->push(sc::Cell::integer(5));
    CHECK_THROWS(EngineOps::op(e, *s, 0x80fa), sc::ScriptError);
}

TEST("sayreply 0x426b90 → 0x407530: text window (title = speaker), end by space bar/ESC, click only into the window, timeout (now − start)/1000 > saymsgtimeout (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    e.update(t);
    sc::Script* s = EngineOps::host(e).at(0);
    auto reply = [&] { s->push(s->new_string("Kirk")); s->push(s->new_string("Ready?")); CHECK(EngineOps::op(e, *s, 0x8054)); };
    reply();
    CHECK(EngineOps::say_window(e) && EngineOps::say_speaker(e) == "Kirk");
    e.mouse_move(5, 5); e.mouse_button(5, 5, true); e.mouse_button(5, 5, false);
    CHECK(EngineOps::say_window(e));                     // click outside: window under the mouse ≠ window (0x4075c0)
    e.mouse_move(320, 240); e.mouse_button(320, 240, true); e.mouse_button(320, 240, false);
    CHECK(!EngineOps::say_window(e));                    // y −1: centred, 300 wide
    reply();
    e.key(44);
    CHECK(!EngineOps::say_window(e));                    // space bar (0x407600)
    s->push(sc::Cell::integer(2)); CHECK(EngineOps::op(e, *s, 0x8061));   // saymsgtimeout 2
    reply();
    for (const uint32_t end = t + 2980; t < end; t += 20) e.update(t);
    CHECK(EngineOps::say_window(e));                     // 2.98 s: 2980/1000 = 2, not > 2
    for (const uint32_t end = t + 60; t < end; t += 20) e.update(t);
    CHECK(!EngineOps::say_window(e));                    // from 3 s: 3 > 2
}

TEST("setwarpname 0x41dc00 → 0x5408f0: third argument is the target body (warp target+0x24), is saved with the name (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::host(e).at(0);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("s1222")); s->push(sc::Cell::integer(3));
    CHECK(EngineOps::op(e, *s, 0x8106));
    CHECK(EngineOps::ships(e)[size_t(h)].warp_name == "s1222");
    CHECK(EngineOps::ships(e)[size_t(h)].warp_planet == 3);
    // getwarptargetplanet 0x41ef50 → 0x432900: warp target +0x24, without target −1
    s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    CHECK(EngineOps::op(e, *s, 0x811f));
    CHECK(int32_t(s->pop().v) == 3);
    EngineOps::ships(e)[size_t(h)].warp_name.clear();
    s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    CHECK(EngineOps::op(e, *s, 0x811f));
    CHECK(int32_t(s->pop().v) == -1);
    // getwarptargetname 0x41d430 / shipgetwarpname 0x41f980: without target integer 0 instead of a string, an unknown system in setwarpname clears the target
    s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    CHECK(EngineOps::op(e, *s, 0x8104));
    { const sc::Cell c = s->pop(); CHECK(c.t == sc::T_INT && c.v == 0); }
    s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    CHECK(EngineOps::op(e, *s, 0x8129));
    { const sc::Cell c = s->pop(); CHECK(c.t == sc::T_INT && c.v == 0); }
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("s1222")); s->push(sc::Cell::integer(2));
    CHECK(EngineOps::op(e, *s, 0x8106));
    s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    CHECK(EngineOps::op(e, *s, 0x8129));
    { const sc::Cell c = s->pop(); CHECK((c.t & 0xF7FF) == sc::T_STR && s->to_string(c) == "s1222"); }
    // 0x432920/0x41d430 read the name through 0x534a60 from the system (as getsystemname): M19 sets 'starbase' and compares with 'Starbase'
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("starbase")); s->push(sc::Cell::integer(-1));
    CHECK(EngineOps::op(e, *s, 0x8106));
    for (const uint16_t op : {uint16_t(0x8129), uint16_t(0x8104)}) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
        CHECK(EngineOps::op(e, *s, op));
        const sc::Cell c = s->pop();
        CHECK((c.t & 0xF7FF) == sc::T_STR && s->to_string(c) == "Starbase");
    }
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("does_not_exist")); s->push(sc::Cell::integer(1));
    CHECK(EngineOps::op(e, *s, 0x8106));
    CHECK(EngineOps::ships(e)[size_t(h)].warp_name.empty() && EngineOps::ships(e)[size_t(h)].warp_planet == -1);
}

TEST("movebetween 0x432300 / movebetween2 0x4323b0: A + (B − A) · fraction; movebetween2 sets the warp end position +0x490 only (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::host(e).at(0);
    const int m = EngineOps::load_ship(e, "USS Enterprise"), a = EngineOps::load_ship(e, "USS Enterprise"), b = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(m >= 0 && a >= 0 && b >= 0);
    if (m < 0 || a < 0 || b < 0) return;
    auto& sh = EngineOps::ships(e);
    sh[size_t(m)].flight.pos = {5, 5, 5}; sh[size_t(a)].flight.pos = {0, 100, -200}; sh[size_t(b)].flight.pos = {1000, 300, 200};
    auto call = [&](uint16_t code) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(m))); s->push(sc::Cell::integer(sfa::engine::to_handle(a))); s->push(sc::Cell::integer(sfa::engine::to_handle(b)));
        s->push(sc::Cell::real(0.25f));
        CHECK(EngineOps::op(e, *s, code));
    };
    call(0x812f);
    CHECK((sh[size_t(m)].flight.pos == sfa::game::Vec3{5, 5, 5}));
    CHECK(sh[size_t(m)].warp_final_set && (sh[size_t(m)].warp_final == sfa::game::Vec3{250, 150, -100}));
    call(0x80e6);
    CHECK((sh[size_t(m)].flight.pos == sfa::game::Vec3{250, 150, -100}));
}

TEST("shipdisableresource/shipenableresource (0x511b40/0x511a70): destroying disablers disables (rate 0.1), restoring ×1.25 up to the last 0x82000 resource, then 0x52b020 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sc::Script* s = EngineOps::script0(e);
    auto call = [&](uint16_t code, const char* n) { s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string(n)); CHECK(EngineOps::op(e, *s, code)); };
    call(0x8137, "Disabler");                                       // 0x420840 → 0x511b40 → 0x52b060
    CHECK(sh.combat.disabled && sh.repair_rate == 0.1);
    CHECK(std::count(e.log().begin(), e.log().end(), "Ship " + sh.name + " is disabled") == 1);
    call(0x8138, "Disabler");                                       // other DisableWithShip resources still destroyed: × 1.25
    CHECK(sh.combat.disabled && sh.repair_rate == double(0.1f * 1.25f));
    for (const auto& x : sh.power.res)
        if ((x.dflags & sfa::game::kResDisableWithShip) && x.name != "Disabler") call(0x8138, x.name.c_str());
    CHECK(sh.combat.disabled);                                      // only flag 0x2000 resources end the disabling
    call(0x8137, "Disabler");
    call(0x8138, "Disabler");
    CHECK(!sh.combat.disabled && sh.repair_rate == 1.0);            // 0x52b020: +0x110 = +0x108
    CHECK(std::count(e.log().begin(), e.log().end(), "Ship " + sh.name + " no longer disabled") == 1);
}

TEST("Repair step 0x51d200 (shiprepairresource 0x52d130): a destroyed resource with flag 8 is restored and switched on silently, flag 8 cleared (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sh.alert_set = false;
    auto& net = sh.power;
    const int p = net.find("Disruptors"), r = net.find("Disruptor Bank 1");   // demand 400; without demand 0x51d222 never applies
    CHECK(p >= 0 && r >= 0);
    if (p < 0 || r < 0) return;
    auto& x = net.res[size_t(r)];
    net.res[size_t(p)].activate_ms = 0; x.activate_ms = 0;
    EngineOps::engage(e, h, "Disruptors");
    EngineOps::engage(e, h, "Disruptor Bank 1");
    CHECK(net.res[size_t(p)].online && x.online && x.need_base > 0);
    sc::Script* s = EngineOps::script0(e);
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("Disruptor Bank 1"));
    CHECK(EngineOps::op(e, *s, 0x8137));                            // destroyed in operation: offline, flag 8
    CHECK(!x.online && x.destroyed && x.held);
    x.health = 0.f;
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("Disruptor Bank 1")); s->push(sc::Cell::integer(50));
    CHECK(EngineOps::op(e, *s, 0x8180));                            // 0x51d200(0,5 − 0)
    CHECK(x.health == 0.5f && !x.destroyed && x.online && !x.held);
}

TEST("loadobject 0x4301c0: name case insensitive (0x4682f0), unknown → 0, position (0,0,0), radius of the model root (0x468d7e) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/OBJECTS/AS18/AS18.OBJ")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    auto& ships = EngineOps::ships(e);
    const size_t n0 = ships.size();
    s->push(s->new_string("no object"));
    CHECK(EngineOps::op(e, *s, 0x80a8));
    CHECK(s->pop().v == 0 && ships.size() == n0);
    s->push(s->new_string("Astriod#18"));                // M05 writes upper case, AS18.OBJ \"Name: astriod#18\"
    CHECK(EngineOps::op(e, *s, 0x80a8));
    CHECK(s->pop().v == sfa::engine::to_handle(int(n0)) && ships.size() == n0 + 1);
    if (ships.size() != n0 + 1) return;
    const auto& o = ships.back();
    CHECK(o.def.id.empty() && o.flight.pos[0] == 0.0 && o.flight.pos[1] == 0.0 && o.flight.pos[2] == 0.0);
    CHECK(o.radius > 0 && o.radius == e.debug_body_radius([] { sfa::data::Body b; b.texture_label = "astriod#18"; return b; }()));
    CHECK(o.object_dir == "objects/as18" && !o.model.points.empty());   // display through the object list (scene.cpp)
    CHECK(o.hidden && !o.combat.alive);                                  // not in the ship list 0x510440
}

TEST("Cloak times ship+0x430/+0x434 (0x51f465): only with \"Cloak\", uncloaked +0x430 counts, cloaked +0x434 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    CHECK(s.def.min_recloak == 5.f && s.def.max_ai_cloaked == 30.f);
    const float u0 = s.time_uncloaked;
    run(1000);
    CHECK(s.time_uncloaked > u0 + 0.5f && s.time_cloaked == 0.f);
    EngineOps::cloak(e, h);
    run(7000);
    CHECK(s.cloak == 4);
    CHECK(s.time_uncloaked == 0.f && s.time_cloaked > 0.5f);
    const int p = e.player();   // player ship without \"Cloak\": times stay 0
    if (p >= 0 && ships[size_t(p)].power.find("Cloak") < 0) CHECK(ships[size_t(p)].time_uncloaked == 0.f && ships[size_t(p)].time_cloaked == 0.f);
}

TEST("Enemy list: enemy/enemytokill 0x4aa7d0 without, enemytodisable/disable 0x4aa890 with disable bit; attack commands enter (0x480080) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    auto& ships = EngineOps::ships(e);
    CHECK(ships.size() >= 2 && e.player() >= 0);
    if (ships.size() < 2 || e.player() < 0) return;
    const int tg = e.player(), me = tg == 0 ? 1 : 0;
    auto& f = ships[size_t(me)];
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    auto act = [&](const char* a, int target) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(me))); s->push(s->new_string(a)); s->push(sc::Cell::integer(sfa::engine::to_handle(target))); s->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *s, 0x80a7));
    };
    auto has = [](const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); };
    f.enemies.clear(); f.disable_marks.clear();
    act("enemytodisable", tg);
    CHECK(has(f.enemies, tg) && has(f.disable_marks, tg));
    act("enemy", tg);
    CHECK(has(f.enemies, tg) && !has(f.disable_marks, tg) && f.enemies.size() == 1);
    act("disable", tg);
    CHECK(has(f.disable_marks, tg));
    act("notenemy", tg);
    CHECK(!has(f.enemies, tg) && !has(f.disable_marks, tg));
    act("attack", me);   // target = self: no entry
    CHECK(f.enemies.empty());
    act("attack", tg);
    CHECK(has(f.enemies, tg) && !has(f.disable_marks, tg));
    act("noenemies", tg);
    CHECK(f.enemies.empty() && f.disable_marks.empty());
}

TEST("Command TractorFight1 0x482370: leaf plan 0x4a0460 with command target, setup 0x49ff20 without tow warning; command change 0x476af0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    act("TractorFight1", h);   // target = self: log, nothing else (0x4823a4)
    CHECK(logged(s.name + " ordered to tractor fight1 " + s.name) && s.ai_action != "tractorfight1");
    act("TractorFight1", p);
    CHECK(logged(s.name + " ordered to tractor fight1 " + ships[size_t(p)].name));
    CHECK(s.ai_action == "tractorfight1" && s.ai_target == p);
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "TractorFight1Plan");
    if (ag) {
        auto in_log = [&](const std::string& x) { return std::any_of(ag->log.begin(), ag->log.end(), [&](const std::string& l) { return l.find(x) != std::string::npos; }); };
        CHECK(in_log("Loading TractorFight1Process (" + s.name + " fights tractoring ship " + ships[size_t(p)].name + ")"));
        CHECK(!in_log("Warning - TargetShip differs") && !in_log("not implemented"));
    }
    CHECK(s.alert == 0);   // GoToRedAlertProcess 0x4bba30
    act("attack", p);
    run(100);
    ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name != "TractorFight1Plan");
}

TEST("shipAction Off 0x4ac4ad only halts the plan (+0x40c = 0), On 0x4abf2b continues the same plan; controller target stays (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    act("dumbattack", p);
    run(300);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr);
    if (!ag || !ag->root()) return;
    const auto* root = ag->root();
    const std::string name = root->name;
    act("off", 0);
    CHECK(s.ai_action == "off" && s.ai_target == p);   // 0x4ac4ad does not touch agent+0x54
    const size_t n = ag->log.size();
    run(500);
    CHECK(e.plan_agent(h) == ag && ag->root() == root && ag->log.size() == n);   // no tick, plan stays
    act("on", 0);
    CHECK(s.ai_action == "dumbattack");
    run(200);
    CHECK(e.plan_agent(h) == ag && ag->root() == root && ag->root()->name == name);   // the same tree runs on, no rebuild
}

TEST("Commands Attack/AttackEng/AttackImpulse/AttackWarp 0x480080–0x480230: log, target = self → nothing, PRoot 0x4a5380 with subsystem name (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    const std::string pn = ships[size_t(p)].name;
    act("AttackEng", h);   // target = self: log, nothing else (0x48010b)
    CHECK(logged(s.name + " ordered to attack engineering on " + s.name) && s.ai_action != "attack");
    const struct { const char* cmd; const char* line; const char* sub; } cases[] = {
        {"Attack", " ordered to attack ", nullptr},   // first: agent log and +0xcc stay across the plan change
        {"AttackEng", " ordered to attack engineering on ", "Engineering"},
        {"AttackImpulse", " ordered to attack impulse on ", "Impulse"},
        {"AttackWarp", " ordered to attack warp cells on ", "Warp"},
    };
    for (const auto& c : cases) {
        act(c.cmd, p);
        CHECK(logged(s.name + c.line + pn));
        CHECK(s.ai_action == "attack" && s.ai_target == p);
        run(100);
        const auto* ag = e.plan_agent(h);
        CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "PRoot");
        if (!ag) continue;
        auto in_log = [&](const std::string& x) { return std::any_of(ag->log.begin(), ag->log.end(), [&](const std::string& l) { return l.find(x) != std::string::npos; }); };
        if (c.sub) CHECK(in_log(std::string("node->GetChosenTarget() ") + c.sub) && ag->preferred == c.sub);
        else CHECK(!in_log("node->GetChosenTarget()"));
    }
}

TEST("Command shootphoton1xat 0x481d00 (ShootPhoton1xPlan 0x495e40): log, self target, plan tree, exactly one torpedo (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    // sideways next to the player, 1500 away: RTurnToShip turns towards them
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const std::string pn = ships[size_t(p)].name;
    act("shootphoton1xat", h);
    CHECK(count(s.name + " ordered to shoot photon 1 time at " + s.name) == 1 && s.ai_action != "shootphoton1xat");
    act("ShootPhoton1xAt", p);
    CHECK(count(s.name + " ordered to shoot photon 1 time at " + pn) == 1 && s.ai_action == "shootphoton1xat" && s.ai_target == p);
    run(6000);
    CHECK(count("Loading ShootPhoton1xProcess") >= 1);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());
    CHECK(s.combat.target == p);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "ShootPhoton1xPlan" && s.alert == 0);   // GoToRedAlertProcess at the front of the sequence
    // shot fired → node+0x2c = 1: after that no further log, at most one torpedo
    const int shots = count(s.name + " shooting at ");
    CHECK(shots >= 1);
    run(6000);
    CHECK(count(s.name + " shooting at ") == shots);
}

TEST("Command shootphaser1xat 0x481c50 (ShootPhaser1xPlan 0x495320): log, self target, alert red in the setup, exactly one phaser shot (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const std::string pn = ships[size_t(p)].name;
    act("shootphaser1xat", h);   // self target: log, then 0
    CHECK(count(s.name + " ordered to shoot phaser 1 time at " + s.name) == 1 && s.ai_action != "shootphaser1xat");
    CHECK(count("not implemented: shipAction shootphaser1xat") == 0);
    act("ShootPhaser1xAt", p);
    CHECK(count(s.name + " ordered to shoot phaser 1 time at " + pn) == 1 && s.ai_action == "shootphaser1xat" && s.ai_target == p);
    const double lock0 = s.combat.phaser_lock_until;
    run(6000);
    CHECK(count("Loading ShootPhaser1xProcess") == 1);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "ShootPhaser1xPlan" && s.alert == 0 && s.combat.target == p);
    const double lock1 = s.combat.phaser_lock_until;
    CHECK(lock1 != lock0);   // one shot
    run(6000);
    CHECK(s.combat.phaser_lock_until == lock1);   // node+0x2c = 1: no further one
}

TEST("RShootPhaser1x/RShootPhoton1x without controller target (agent+0x54 = 0): target choice 0x4ff6c0 through the enemy list, mask 5/6 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    for (int photon = 0; photon < 2; ++photon) {
        for (int listed = 0; listed < 2; ++listed) {
            Engine e("gamefiles/cd1-data");
            e.start("m01x.int");
            uint32_t t = 0;
            auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
            run(400);
            e.key(44); run(300); click_option(e, 0);
            run(1500);
            e.key(44); run(200);
            const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
            const int p = e.player();
            sc::Script* scr = EngineOps::script0(e);
            CHECK(h >= 0 && p >= 0 && scr != nullptr);
            if (h < 0 || p < 0 || !scr) return;
            auto& ships = EngineOps::ships(e);
            auto& s = ships[size_t(h)];
            s.system = ships[size_t(p)].system;
            s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // bow towards +z, player 90° to the side: no shot possible in the first tick
            s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
            s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
            scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(photon ? "shootphoton1xat" : "shootphaser1xat"));
            scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(0));
            CHECK(EngineOps::op(e, *scr, 0x80a7));
            const double lock00 = s.combat.phaser_lock_until;
            const size_t n00 = EngineOps::torpedoes(e).size();
            // up to the setup with plan+0x48 = player (RTurnToShip holds them); until then no shot
            auto built = [&] { for (const auto& l : e.log()) if (l.find(photon ? "Loading ShootPhoton1xProcess" : "Loading ShootPhaser1xProcess") != std::string::npos) return true; return false; };
            for (int k = 0; k < 100 && !built(); ++k) run(20);
            CHECK(built());
            CHECK(s.combat.phaser_lock_until == lock00 && EngineOps::torpedoes(e).size() == n00);
            s.ai_target = -1;   // after that agent+0x54 = 0 (as 0x4aa600(0)): the shooting rule chooses itself
            s.enemies.clear();
            if (listed) s.enemies.push_back(p);
            const double lock0 = s.combat.phaser_lock_until;
            const size_t n0 = EngineOps::torpedoes(e).size();
            const int target0 = s.combat.target, torp0 = s.combat.torpedoes;
            run(3000);
            const auto* ag = e.plan_agent(h);
            CHECK(ag && ag->root() && ag->root()->name == (photon ? "ShootPhoton1xPlan" : "ShootPhaser1xPlan"));
            const bool shot = photon ? EngineOps::torpedoes(e).size() > n0 || s.combat.torpedoes < torp0 : s.combat.phaser_lock_until != lock0;
            if (listed) CHECK(shot && s.combat.target == p);
            else CHECK(!shot && s.combat.target == target0);
        }
    }
}

TEST("RShootAtEnemies 0x4ffa30 (JustShoot): target by 0x4ff6c0 with mask 0xf from the enemy list, not from the plan (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    for (int listed = 0; listed < 2; ++listed) {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
        const int p = e.player();
        sc::Script* scr = EngineOps::script0(e);
        CHECK(h >= 0 && p >= 0 && scr != nullptr);
        if (h < 0 || p < 0 || !scr) return;
        auto& ships = EngineOps::ships(e);
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.rot = {0, 0, -1, 0, 1, 0, 1, 0, 0};   // bow towards −x, player 1500 ahead (at +x the line of fire is clear)
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("shootat"));
        scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        s.enemies.clear();
        if (listed) s.enemies.push_back(p);
        const double lock0 = s.combat.phaser_lock_until;
        const size_t n0 = EngineOps::torpedoes(e).size();
        const int torp0 = s.combat.torpedoes;
        run(3000);
        const auto* ag = e.plan_agent(h);
        CHECK(ag && ag->root() && ag->root()->name == "JustShoot");
        const bool phaser = s.combat.phaser_lock_until != lock0;
        const bool torpedo = EngineOps::torpedoes(e).size() > n0 || s.combat.torpedoes < torp0;
        if (listed) CHECK(phaser && torpedo && s.combat.target == p);
        else CHECK(!phaser && !torpedo && s.combat.target != p);
    }
}

TEST("Cloak lock 0x4f39b0/0x4f5850: an AI ship without ship+0x1cc & 0x10 does not shoot, controller+0x12c |= 1 (0x4f39f8) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const std::string pn = ships[size_t(p)].name;
    s.cloak = 2;   // is just cloaking: bit 0x10 missing
    act("ShootPhaser1xAt", p);
    const double lock0 = s.combat.phaser_lock_until;
    run(6000);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "ShootPhaser1xPlan");
    CHECK(s.combat.phaser_lock_until == lock0);   // no shot
    CHECK(ag && (ag->flags & sfa::game::agent_flag::kShotWhileCloaked) != 0);
    (void)pn; (void)count;
}

TEST("Controller+0x12c bit 2: attack sets, stop/xstop clear; notenemy/noenemies → WaitMid 0x4a1530 only with the bit (0x4aa950/0x4aa9c0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    namespace af = sfa::game::agent_flag;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const std::string pn = ships[size_t(p)].name;
    act("Attack", p);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && (ag->flags & af::kWaitAfterEnemyDrop) != 0);   // 0x4800a3
    run(200);
    act("NotEnemy", p);
    CHECK(count(pn + " not an enemy of " + s.name) == 1);            // 0x5cbee4
    CHECK(count(s.name + " removing " + pn + " from list of enemies") == 1);   // 0x5ca9ec
    CHECK(s.ai_target == p);                                         // agent+0x54 stays
    run(100);
    ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "WaitMid " + s.name);
    act("XStop", -1);
    CHECK(ag && (ag->flags & af::kWaitAfterEnemyDrop) == 0);   // 0x482655
    run(100);
    act("NoEnemies", -1);
    CHECK(count(s.name + " clearing list of enemies") == 1);   // 0x5ca620
    run(100);
    CHECK(s.ai_action == "xstop");   // without bit no plan change (XStop runs outside the plan tree in the port)
    act("Wait", -1);
    CHECK(ag && (ag->flags & af::kWaitAfterEnemyDrop) != 0);   // 0x48246b
    act("Stop", -1);
    CHECK(ag && (ag->flags & af::kWaitAfterEnemyDrop) == 0);   // 0x482195
}

TEST("Command blindlyshoot 0x4802a0 (BlindlyShootPlan 0x493bd0): log after the plan change, front straight ahead, without target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    CHECK(s.combat.torpedoes > 0);
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const int alert0 = s.alert;
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("BlindlyShoot")); scr->push(sc::Cell::integer(0)); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to blindly shoot") == 1 && s.ai_action == "blindlyshoot");
    CHECK(count("not implemented: shipAction") == 0);
    const int torp0 = s.combat.torpedoes;
    const size_t tn0 = EngineOps::torpedoes(e).size();
    run(2000);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "BlindlyShootPlan");
    CHECK(s.alert == alert0);                      // no GoToRedAlertProcess in setup 0x493bd0
    CHECK(s.combat.torpedoes == torp0);            // weapons off (not alert red): gate 0x51c270 rejects
    CHECK(EngineOps::request_alert(e, h, 0));
    run(3000);
    CHECK(s.combat.torpedoes < torp0 && EngineOps::torpedoes(e).size() > tn0);
    bool ahead = false;                            // tube direction (0x4f1820): front tube, so with the view direction
    for (const auto& tp : EngineOps::torpedoes(e))
        if (tp.owner == h) {
            const auto& r = s.flight.rot;
            const double v = std::hypot(tp.vel[0], tp.vel[1], tp.vel[2]);
            if (v > 0 && (tp.vel[0] * r[2] + tp.vel[1] * r[5] + tp.vel[2] * r[8]) / v > 0.5) ahead = true;
        }
    CHECK(ahead);
    bool beam = false;
    for (const auto& b : EngineOps::beams(e)) if (b.owner == h) beam = true;
    CHECK(beam || s.combat.phaser_lock_until > 0);
}

TEST("Command shootphoton1xatobject 0x481e60 (ShootPhoton1xAtObjectPlan 0x496460): log, plan tree, exactly one torpedo (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    CHECK(s.combat.torpedoes > 0);
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const std::string pn = ships[size_t(p)].name;
    act("ShootPhoton1xAtObject", p);
    CHECK(count(s.name + " ordered to shoot photon 1 time at " + pn) == 1 && s.ai_action == "shootphoton1xatobject" && s.ai_target == p);
    CHECK(count("not implemented: shipAction") == 0);
    const size_t en = s.enemies.size();
    const int torp0 = s.combat.torpedoes;
    // keep the target still: 0x4f5850 advances the target travel per step without dt (0x4f620f), with travel the lead would lie outside the arc
    auto still = [&](uint32_t ms) {
        for (uint32_t end = t + ms; t < end; t += 20) {
            auto& pf = ships[size_t(p)].flight;
            pf.vel = {0, 0, 0}; pf.target_vel = {};
            e.update(t);
        }
    };
    still(6000);
    CHECK(count("Loading ShootPhoton") == 0);   // 0x496460 writes no loading log
    CHECK(s.enemies.size() == en);               // and no enemy entry
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "ShootPhoton1xAtObjectPlan" && s.alert == 0);
    const int shots = count(s.name + " shooting photon 1x at " + pn);
    CHECK(shots >= 1 && s.combat.target == p && s.combat.torpedoes == torp0 - 1);
    still(6000);
    CHECK(count(s.name + " shooting photon 1x at " + pn) == shots && s.combat.torpedoes == torp0 - 1);   // node+0x2c = 1
}

TEST("Command shootphaser1xatobject 0x481db0 (ShootPhaser1xAtObjectPlan 0x495840): log, plan tree, one phaser shot (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    // sideways next to the player, 1500 away: RTurnToShip turns towards them
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    const std::string pn = ships[size_t(p)].name;
    act("ShootPhaser1xAtObject", p);
    CHECK(count(s.name + " ordered to shoot phaser 1 time at " + pn) == 1 && s.ai_action == "shootphaser1xatobject" && s.ai_target == p);
    const size_t en = s.enemies.size();
    run(6000);
    CHECK(count("Loading ShootPhaser") == 0);   // 0x495840 writes no loading log
    CHECK(s.enemies.size() == en);                                        // and no enemy entry
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "ShootPhaser1xAtObjectPlan" && s.alert == 0);
    const int shots = count(s.name + " shooting phaser 1x at " + pn);
    CHECK(shots == 1 && s.combat.target == p);
    run(6000);
    CHECK(count(s.name + " shooting phaser 1x at " + pn) == shots);   // node+0x2c = 1: no further shot
    // object target as in M29X (planet \"Kurat I\" through findobj): objects are entries without life in the port (combat.alive = false)
    {
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 200;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] - 3000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s2 = ships[size_t(h)];
    act("shootphaser1xatobject", ob);
    run(8000);
    CHECK(count("Trying to shoot phaser ") >= 2);
    CHECK(count(s2.name + " shooting phaser 1x at Testobjekt") == 1);
}

TEST("Command fleeobject 0x480a20 (FleeObjectPlan 0x496f20): log, object in controller+0x78, command target stays, distance grows (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0] + 2000.0, s.flight.pos[1], s.flight.pos[2]};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    act("FleeObject", ob);
    CHECK(count(s.name + " ordered to flee Testobjekt ") == 1 && s.ai_action == "fleeobject");
    CHECK(s.ai_target == tg0);   // 0x480a20 does not set controller+0x54
    const double d0 = dist();
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FleeObjectPlan" && ag->object == ob);
    CHECK(count("Loading FleeObject for Testobjekt") == 1);
    run(8000);
    CHECK(dist() > d0 + 500);
    CHECK(count("Loading FleeObject") == 1);   // plan stays, no rebuild
}

TEST("Command attackobject 0x4801d0 (PRoot 0x4a5f80 with AttackObjectPlan 0x4a5570): log, object in controller+0x78, approach, shot (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 15000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("AttackObject")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to attack Testobjekt ") == 1 && s.ai_action == "attackobject");
    CHECK(s.ai_target == tg0);   // 0x4801d0 does not set controller+0x54
    const double d0 = dist();
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "PRoot" && !ag->root()->children.empty() &&
          ag->root()->children[0]->name == "AttackObjectPlan" && ag->object == ob);
    const double lock0 = s.combat.phaser_lock_until;
    double dmin = d0;
    for (int k = 0; k < 300; ++k) { run(100); dmin = std::min(dmin, dist()); }
    CHECK(dmin < d0 - 3000);                       // RDiveAtObject approaches
    CHECK(s.combat.phaser_lock_until != lock0);    // RShootAtObject has shot
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "PRoot");   // no plan change
}

TEST("Command CameraFollow 0x480480 (CameraFollowPlan 0x494c60 with 500 and π/4): the ship follows the object on the cone, ends with the next command (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1] + 2000.0, ships[size_t(p)].flight.pos[2] - 4000.0};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(p)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const std::size_t n0 = e.log().size();
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("CameraFollow")); scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(e.log().size() == n0);   // 0x480480 writes no log
    CHECK(s.ai_action == "camerafollow" && s.cam_follow.on && s.cam_follow.target == p);
    CHECK(s.cam_follow.radius == 500.0 && std::abs(s.cam_follow.cone - 3.141592653589793 / 4) < 1e-15);
    const double d0 = dist();
    run(4000);
    CHECK(dist() < d0 - 1000.0);   // moves towards the cone point
    // view to the target: forward axis (column 2) points roughly at the ship of the player (0x4c95e0)
    {
        const auto& m = s.flight.rot; const auto& a = s.flight.pos; const auto& b = ships[size_t(p)].flight.pos;
        double v[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const double l = std::hypot(v[0], v[1], v[2]);
        CHECK(l > 0 && (m[2] * v[0] + m[5] * v[1] + m[8] * v[2]) / l > 0.9);
    }
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("Off")); scr->push(sc::Cell::integer(0)); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    run(100);
    CHECK(!s.cam_follow.on);
}

TEST("Command BuzzAroundShip 0x4803c0 (BuzzAroundShipPlan 0x494790/0x494320): log before the check, target, activity Loitering, circling at d (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 20000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(p)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    // own ship: the log is already there, then abort (0x4803f4)
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("BuzzAroundShip")); scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to buzz around " + s.name) == 1 && s.ai_action != "buzzaroundship");
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("BuzzAroundShip")); scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to buzz around " + ships[size_t(p)].name) == 1 && s.ai_action == "buzzaroundship");
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "BuzzAroundShipPlan" && ag->object == p);
    CHECK(ag && (ag->flags & sfa::game::agent_flag::kActivityMask) == sfa::game::agent_flag::kLoitering);   // 0x49436a
    CHECK(s.ai_target == p);                                                                                  // 0x4aa600
    const auto* root0 = ag ? ag->root() : nullptr;
    const double d = std::max((double(float(ships[size_t(p)].radius)) + double(float(s.radius))) * 1.5, 4000.0);
    double dmin = dist();
    for (int k = 0; k < 600; ++k) { run(100); dmin = std::min(dmin, dist()); }
    CHECK(dmin < 20000.0 - 5000.0);             // approaches the target
    CHECK(dmin > d * 0.3);                      // does not ram it
    CHECK(ag == e.plan_agent(h) && ag->root() == root0);   // no end of plan, no rebuild
}

TEST("Command HideBehindPlanet 0x481710 (HideBehindPlanetPlan 0x498f50/0x498480): log, object becomes target, enemy, red, plan stays (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    const auto* sy = EngineOps::system(e, s.system);
    CHECK(sy != nullptr);
    if (!sy) return;
    const sfa::data::Body* body = nullptr;
    for (const auto& b : sy->bodies) if (b.kind != sfa::data::BodyKind::Belt) { body = &b; break; }
    CHECK(body != nullptr);
    if (!body) return;
    s.flight.pos = {double(body->pos[0]) + 15000.0, double(body->pos[1]), double(body->pos[2])};   // within r = 20000 (0x4985fa)
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    // own ship as object: 0x481739 aborts
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("HideBehindPlanet")); scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(" ordered to hide from ") == 0 && s.ai_action != "hidebehindplanet");
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("HideBehindPlanet")); scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to hide from " + ships[size_t(p)].name + " behind nearest planet") == 1 && s.ai_action == "hidebehindplanet");
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "HideBehindPlanetPlan" && ag->object == p);
    const auto* root0 = ag ? ag->root() : nullptr;
    CHECK(s.ai_target == p);                                                              // 0x4aa540
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());           // 0x4aa7d0
    CHECK(s.alert_set);                                                                    // 0x52b3c0(own, 0x20000)
    run(3000);
    CHECK(ag == e.plan_agent(h) && ag->root() == root0);                                   // no rebuild
    CHECK(count("not implemented: setup HideBehindPlanet") == 0);
}

TEST("Command HitObject 0x4817c0 (HitObjectAtSpecifiedTimePlan 0x498380/0x497ef0): log with 30 s, object in controller+0x78, approach, no end of plan (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 15000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("HitObject")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to hit Testobjekt in 30.000000 sec") == 1 && s.ai_action == "hitobject");
    CHECK(s.ai_target == tg0);
    const double d0 = dist();
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "HitObjectAtSpecifiedTimePlan" && ag->object == ob);
    const auto* root0 = ag ? ag->root() : nullptr;
    double dmin = d0;
    for (int k = 0; k < 200; ++k) { run(100); dmin = std::min(dmin, dist()); }
    CHECK(dmin < d0 - 3000);                                       // approach with (L − r_o)/rest
    CHECK(ag == e.plan_agent(h) && ag->root() == root0);   // no rebuild: the elapsed time (rule+0x2c) keeps running   // step always reports 3
}

TEST("Command FlyToObjectThenAIOff 0x480df0 (FlyToObjectThenAIOffPlan 0x4976d0/0x497020): log, approach behind the object, AI off at standstill (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 15000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("FlyToObjectThenAIOff")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to fly to Testobjekt then turn AI off") == 1 && s.ai_action == "flytoobjectthenaioff");
    CHECK(s.ai_target == tg0);
    const double d0 = dist();
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FlyToObjectThenAIOffPlan" && ag->object == ob);
    CHECK(count("  Loading FlyToObjectThenAIOffProcess for ship " + s.name + " object Testobjekt") == 1);
    double dmin = d0;
    int k = 0;
    for (; k < 1200 && s.ai_action != "off"; ++k) { run(100); dmin = std::min(dmin, dist()); }
    CHECK(dmin < d0 - 8000);                    // RFlyToPointBehindObject approaches
    CHECK(s.ai_action == "off");                 // SucceedWhenStopped → TurnShipAIOff
    const auto p0 = s.flight.pos;
    run(2000);
    CHECK(s.ai_action == "off" && std::hypot(s.flight.pos[0] - p0[0], s.flight.pos[1] - p0[1], s.flight.pos[2] - p0[2]) < 1.0);   // stays
}

TEST("Command CrashIntoObject 0x480730 (FollowObjectPlan 0x497e60/0x4977d0 with distance 0): log, object in controller+0x78, the ship flies into the object (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 15000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("CrashIntoObject")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(count(s.name + " ordered to crash into Testobjekt ") == 1 && s.ai_action == "crashintoobject");
    CHECK(s.ai_target == tg0);
    const double d0 = dist();
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FollowObjectPlan" && ag->object == ob);
    double dmin = d0;
    for (int k = 0; k < 700; ++k) { run(100); dmin = std::min(dmin, dist()); }   // includes a game pause of the mission (all ships stand)
    const double dfollow = double(float(s.radius)) * 2.0 + 500.0 * 2.5;   // distance of FollowObject (plan+0x4c = −1)
    CHECK(dmin < dfollow * 0.5);                                          // d = 0: the point behind the object lies inside the object
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "FollowObjectPlan");   // RFlyToPointBehindObject always reports 3
}

TEST("Command FollowObject 0x480f80 (FollowObjectPlan 0x497d60/0x4977d0): log, object in controller+0x78, the ship stays with the object (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 12000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    const size_t log0 = e.log().size();
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("FollowObject")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(s.ai_action == "followobject" && s.ai_target == tg0);
    bool ordered = false;
    for (size_t k = log0; k < e.log().size(); ++k) if (e.log()[k].find("ordered to follow Testobjekt") != std::string::npos) ordered = true;
    CHECK(ordered);   // 0x5ca80c
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FollowObjectPlan" && ag->object == ob);
    const double d = double(float(s.radius)) * 2.0 + 500.0 * 2.5;
    run(30000);
    double lo = 1e18, hi = 0;
    for (int k = 0; k < 100; ++k) { run(100); lo = std::min(lo, dist()); hi = std::max(hi, dist()); }
    CHECK(lo > d * 0.5 && hi < d * 1.5 + 500);   // resting object: desired point at distance d on the own side
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "FollowObjectPlan");
}

TEST("Object commands 0x4aa690 with a celestial body: controller+0x78 = body, evasion 0x4c0fc9 excludes it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    ships[size_t(h)].system = ships[size_t(p)].system;
    const auto* sy = EngineOps::system(e, ships[size_t(h)].system);
    CHECK(sy != nullptr);
    if (!sy) return;
    int k = -1;
    for (size_t i = 0; i < sy->bodies.size(); ++i) if (sy->bodies[i].kind != sfa::data::BodyKind::Belt) { k = int(i); break; }
    CHECK(k >= 0);
    if (k < 0) return;
    const auto& b = sy->bodies[size_t(k)];
    std::string ln = b.name;
    for (auto& c : ln) c = char(std::tolower(static_cast<unsigned char>(c)));
    const int ob = EngineOps::planet_object(e, ln);
    CHECK(ob >= 0);
    if (ob < 0) return;
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("FollowObject")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->object == ob && ag->object_body == k);
    if (!ag) return;
    // ship 0.9 · evasion radius before the body centre, top speed towards it: the body does not deflect
    auto& s = ships[size_t(h)];
    const double rb = double(float(EngineOps::body_model_radius(e, b)) * 2.5f) + double(float(s.radius));
    const double vm = double(float(s.def.max_velocity * sfa::game::kShpVelScale));
    for (size_t i = 0; i < ships.size(); ++i)   // other ships out of the way
        if (int(i) != h && ships[i].body_radius <= 0) ships[i].flight.pos = {double(b.pos[0]) + 1e7, double(b.pos[1]), double(b.pos[2])};
    s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    s.flight.pos = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2]) - 0.9 * rb};
    s.flight.vel = {0, 0, vm};
    s.hist_pos[1] = s.flight.pos;
    s.hist_pos[0] = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] - vm / sfa::game::kTicksPerSecond};
    s.hist_rot[0] = s.flight.rot;
    EngineOps::update_path(e, h);
    sfa::game::Vec3 q{double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}, d{0, 0, 1};
    EngineOps::avoid_obstacles(e, h, q, d);
    CHECK(q[0] == double(b.pos[0]) && q[1] == double(b.pos[1]) && q[2] == double(b.pos[2]));
    // ship as object (0x4aa690 with ship): the body is flown around again
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("FollowObject")); scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(ag->object == p && ag->object_body == -1);
    sfa::game::Vec3 q2{double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}, d2{0, 0, 1};
    EngineOps::avoid_obstacles(e, h, q2, d2);
    CHECK(q2[0] != double(b.pos[0]) || q2[1] != double(b.pos[1]) || q2[2] != double(b.pos[2]));
}

TEST("Command stickto 0x4820c0 (StickToTargetShipPlan 0x48bc20/0x48b490): log, self target, target and enemy, plan StickToTargetShip2 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto order = [&](int tg) {
        const size_t log0 = e.log().size();
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("stickto")); scr->push(sc::Cell::integer(sfa::engine::to_handle(tg))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        bool logged = false;
        for (size_t k = log0; k < e.log().size(); ++k)
            if (e.log()[k].find(s.name + " ordered to stick to " + ships[size_t(tg)].name) != std::string::npos) logged = true;
        return logged;
    };
    const std::string act0 = s.ai_action;
    CHECK(order(h));   // 0x5cab94 stands before the self test
    CHECK(s.ai_action == act0);   // target = self → 0, no plan
    CHECK(order(p));
    CHECK(s.ai_action == "stickto" && s.ai_target == p);   // 0x4aa540
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());   // 0x4aa7d0
    CHECK(std::find(s.disable_marks.begin(), s.disable_marks.end(), p) == s.disable_marks.end());
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "StickToTargetShipPlan");
    bool loaded = false;
    if (ag) for (const auto& l : ag->log) if (l == "  Loading StickToTargetShip2 for " + s.name) loaded = true;
    CHECK(loaded);
    run(2000);
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "StickToTargetShipPlan");
}

TEST("Command dumbattack 0x480820 (DumbAttackPlan 0x49f9d0/0x49f8d0): log, self target, plan with target and enemy (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto order = [&](int tg) {
        const size_t log0 = e.log().size();
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("dumbattack")); scr->push(sc::Cell::integer(sfa::engine::to_handle(tg))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        bool logged = false;
        for (size_t k = log0; k < e.log().size(); ++k)
            if (e.log()[k].find(s.name + " ordered to (dumb) attack " + ships[size_t(tg)].name) != std::string::npos) logged = true;
        return logged;
    };
    const std::string act0 = s.ai_action;
    CHECK(order(h));   // 0x5ca6c0 stands before the self test
    CHECK(s.ai_action == act0);   // target = self → 0, no plan
    CHECK(order(p));
    CHECK(s.ai_action == "dumbattack" && s.ai_target == p);
    run(200);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());   // Planaufbau 0x49f8d0: 0x4aa7d0
    CHECK(std::find(s.disable_marks.begin(), s.disable_marks.end(), p) == s.disable_marks.end());
    CHECK(s.alert_set);   // 0x52b3c0(own, 0x20000)
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "DumbAttackPlan" && (ag->flags & 2u) != 0);
    run(2000);
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "DumbAttackPlan");
}

TEST("Command faceandshoot 0x480930 (FaceAndShootPlan 0x49b710/0x49a960): log, self target, plan with enemy, alert and flag 0x100 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto order = [&](int tg) {
        const size_t log0 = e.log().size();
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("faceandshoot")); scr->push(sc::Cell::integer(sfa::engine::to_handle(tg))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        bool logged = false;
        for (size_t k = log0; k < e.log().size(); ++k)
            if (e.log()[k].find(s.name + " ordered to face and shoot " + ships[size_t(tg)].name) != std::string::npos) logged = true;
        return logged;
    };
    const std::string act0 = s.ai_action;
    CHECK(order(h));   // 0x5ca70c stands before the self test
    CHECK(s.ai_action == act0);   // target = self → 0, no plan
    CHECK(order(p));
    CHECK(s.ai_action == "faceandshoot" && s.ai_target == p);
    run(200);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());   // construction 0x49a960: MakeEnemyProcess 0x4bbbf0
    CHECK(std::find(s.disable_marks.begin(), s.disable_marks.end(), p) == s.disable_marks.end());
    CHECK(s.alert_set);   // GoToRedAlertProcess 0x4bba70
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FaceAndShootPlan" && (ag->flags & 0x1f8u) == 0x100u);
    run(2000);
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "FaceAndShootPlan");
}

TEST("Command spinandshoot 0x481f70 (SpinAndShootPlan 0x49c620/0x49c310): log, self target, plan with enemy, alert, RSpinAt (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto order = [&](int tg) {
        const size_t log0 = e.log().size();
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("spinandshoot")); scr->push(sc::Cell::integer(sfa::engine::to_handle(tg))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        bool logged = false;
        for (size_t k = log0; k < e.log().size(); ++k)
            if (e.log()[k].find(s.name + " ordered to spin and shoot " + ships[size_t(tg)].name) != std::string::npos) logged = true;
        return logged;
    };
    const std::string act0 = s.ai_action;
    CHECK(order(h));   // 0x5cab50 stands before the self test
    CHECK(s.ai_action == act0);   // target = self → 0, no plan
    CHECK(order(p));
    CHECK(s.ai_action == "spinandshoot" && s.ai_target == p);
    run(200);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());   // construction 0x49c310: MakeEnemyProcess 0x4bbbf0
    CHECK(std::find(s.disable_marks.begin(), s.disable_marks.end(), p) == s.disable_marks.end());
    CHECK(s.alert_set);   // GoToRedAlertProcess 0x4bba70
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "SpinAndShootPlan");
    CHECK(s.flight.target_ang[1] == float(3.141592653589793 * 0.16666666666666666));   // RSpinAt 0x4ed1b9: target ω.y = π/6
    run(2000);
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "SpinAndShootPlan");
}

TEST("Command followandshoot 0x480f10 (FollowAndShoot 0x49e7d0/0x49e160): log, self target, enemy, alert, plan (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto order = [&](int tg) {
        const size_t log0 = e.log().size();
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("followandshoot")); scr->push(sc::Cell::integer(sfa::engine::to_handle(tg))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        bool logged = false;
        for (size_t k = log0; k < e.log().size(); ++k)
            if (e.log()[k].find(s.name + " ordered to follow and shoot " + ships[size_t(tg)].name) != std::string::npos) logged = true;
        return logged;
    };
    const std::string act0 = s.ai_action;
    CHECK(order(h));   // 0x5ca7e8 stands before the self test
    CHECK(s.ai_action == act0);   // target = self → 0, no plan
    CHECK(order(p));
    CHECK(s.ai_action == "followandshoot" && s.ai_target == p);
    run(200);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());   // command 0x480f10: 0x4aa7d0
    CHECK(std::find(s.disable_marks.begin(), s.disable_marks.end(), p) == s.disable_marks.end());
    CHECK(s.alert_set);   // GoToRedAlertProcess 0x4bba70
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FollowAndShoot");
    auto dist = [&] { const auto& a = s.flight.pos; const auto& b = ships[size_t(p)].flight.pos;
                      return std::sqrt((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1]) + (a[2]-b[2])*(a[2]-b[2])); };
    const double d0 = dist();
    run(2000);
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "FollowAndShoot");
    CHECK(dist() < d0);   // RFlyToPointBehind 0x4af890: approach to the point behind the target
}

TEST("Commands Warp 0x482580 (log only), Save/Learn (target type 3 never arrives), LearnOn/LearnOff 0x4818c0 and unknown ones (0x4ac476) do not change the plan (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& s = EngineOps::ships(e)[size_t(h)];
    auto order = [&](const char* act, int v, const std::string& want) {
        const size_t log0 = e.log().size();
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(act)); scr->push(sc::Cell::integer(uint32_t(v))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
        int n = 0;
        for (size_t k = log0; k < e.log().size(); ++k) if (e.log()[k].find(want) != std::string::npos) ++n;
        return n;
    };
    s.ai_action = "follow"; s.ai_target = p;
    CHECK(order("Warp", 0, "AI for " + s.name + " ordered to warp out") == 1);
    CHECK(s.ai_action == "follow" && s.ai_target == p);   // 0x482580 sets no plan
    const bool keyed = sfa::game::lrn_key(s.def.file, EngineOps::ships(e)[size_t(p)].def.file).has_value();
    CHECK(keyed);
    // Save 0x4abffd, Learn 0x4abe2f: target type 3 only; shipAction passes 0 or 6 on and rejects the bare 1 earlier (0x43071e)
    CHECK(order("Save", 0, "AI for ") == 0);
    CHECK(order("Learn", 0, "AI for ") == 0);
    CHECK(order("Save", 1, "Invalid target given to shipAction 3") == 1);
    CHECK(s.ai_action == "follow" && s.ai_target == p);
    // LearnOn/LearnOff 0x4818c0: entry 0x478020 (creation), log 0x5ca970/0x5ca954; without target 0x5ca998
    CHECK(order("LearnOn", 0, "AI for " + s.name + " will learn (and be saved).") == 1);
    CHECK(order("LearnOff", 0, "AI for " + s.name + " will NOT learn.") == 1);
    CHECK(s.ai_action == "follow" && s.ai_target == p);
    s.ai_target = -1;
    CHECK(order("LearnOn", 0, "Learn command for " + s.name + " ignored (no target ship).") == 1);
    s.ai_target = p;
    // 0x4ac476: unknown name → nothing; known, missing command → gap line only
    CHECK(order("nonsense", 0, "not implemented") == 0);
    CHECK(order("+", 0, "AI for " + s.name + " rewarded.") == 1);   // 0x4808d0 with +1.0 (0x5ca6f4)
    CHECK(order("-", 0, "AI for " + s.name + " spanked.") == 1);    // 0x4808d0 with −1.0 (0x5ca6e0)
    // AvoidShip 0x4ab82b / ClearAvoidShip 0x4aba38 → 0x4aa640: no log, controller+0x9c; AvoidShipDist (target type 5) never arrives
    CHECK(order("AvoidShip", int(sfa::engine::to_handle(p)), "") == 0);
    CHECK(e.plan_agent(h) != nullptr && e.plan_agent(h)->avoid_object == p && e.plan_agent(h)->avoid_dist == 10000.0);
    CHECK(order("AvoidShipDist", 0, "") == 0 && e.plan_agent(h)->avoid_dist == 10000.0);
    CHECK(order("ClearAvoidShip", 0, "") == 0 && e.plan_agent(h)->avoid_object == -1);
    CHECK(order("Goto", 0, "not implemented") == 0);   // target type 2 never arrives (0x4abd1f)
    CHECK(order("BuzzAroundPoint", 0, "not implemented") == 0);   // target type 7 (0x4ab8c7)
    CHECK(order("ShotCAOn", 0, s.name + "'s shot collision avoidance turned on") == 1);   // 0x481f40
    CHECK(s.ai_action == "follow" && s.ai_target == p);
}

TEST("Command Orbit 0x481a80 (OrbitObject 0x499f60/0x499910): no log, object in controller+0x78, orbit around the object (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 12000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    const size_t log0 = e.log().size();
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("Orbit")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(s.ai_action == "orbitobject" && s.ai_target == tg0);
    bool ordered = false;
    for (size_t k = log0; k < e.log().size(); ++k) if (e.log()[k].find("ordered") != std::string::npos) ordered = true;
    CHECK(!ordered);   // 0x481a80 writes no log
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "OrbitObject" && ag->object == ob);
    const double d = double(float(s.radius)) * 1.5 + 500.0 * 2.5;
    run(30000);
    double lo = 1e18, hi = 0;
    for (int k = 0; k < 100; ++k) { run(100); lo = std::min(lo, dist()); hi = std::max(hi, dist()); }
    CHECK(lo > d * 0.5 && hi < d * 3 + 2000);   // stays near the orbit
    CHECK(ag == e.plan_agent(h) && ag->root()->name == "OrbitObject");
}

TEST("Command dispatcher 0x4ab6a0: the target type ship/object must fit the command, otherwise no effect (M15 \"orbit\" around the Klingon Base; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 12000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(25));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    const std::string before = s.ai_action;
    const size_t log0 = e.log().size();
    for (const char* a : {"orbit", "fleeobject", "waitinorbit"}) act(a, p);                 // objects only (0x4abf69, 0x4abc17, 0x4ac379)
    for (const char* a : {"attack", "orbitship", "follow", "stickto", "wait"}) act(a, ob);   // ships only
    CHECK(s.ai_action == before);
    bool ordered = false;
    for (size_t k = log0; k < e.log().size(); ++k) if (e.log()[k].find("ordered") != std::string::npos) ordered = true;
    CHECK(!ordered);
    act("orbitship", p);
    CHECK(s.ai_action == "orbitship");
    act("orbit", ob);
    CHECK(s.ai_action == "orbitobject");
}

TEST("Target choice 0x528d00: an object gets its first named area at once, chosen again the next one; a ship clears the sub target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    sfa::engine::ShipInst o;
    o.name = "Testobjekt"; o.system = ships[size_t(p)].system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
    o.subtargets.resize(2);
    o.subtargets[0].name = "Ceti Prison Colony"; o.subtargets[1].name = "Second";
    ships.push_back(o);
    const int ob = int(ships.size()) - 1;
    auto& me = ships[size_t(p)];
    auto target = [&](int i) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(p))); scr->push(sc::Cell::integer(sfa::engine::to_handle(i)));
        CHECK(EngineOps::op(e, *scr, 0x814e));   // shipsettarget
    };
    target(ob);
    CHECK(me.combat.target == ob && me.subtarget.type == 3 && me.subtarget.idx == 0 && me.subtarget.owner == ob);
    target(ob);
    CHECK(me.subtarget.type == 3 && me.subtarget.idx == 1);
    target(ob);
    CHECK(me.subtarget.idx == 0);
    target(h);
    CHECK(me.combat.target == h && me.subtarget.type == 0);
    me.subtarget = {1, 0, h};
    target(h);
    CHECK(me.subtarget.type == 0);   // with the same ship too (0x528db5)
}

TEST("Space light 0x440670: without sun the direction last set from the previous system applies; asteroids (loadobject) are on the radar (0x468720), stem without the line of the tip (0x521670; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200); e.key(44); run(3000);
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(p >= 0 && scr != nullptr);
    if (p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    for (size_t i = 0; i < ships.size(); ++i) if (int(i) != p) ships[i].system = "s1222";
    scr->push(scr->new_string("astriod#5"));
    CHECK(EngineOps::op(e, *scr, 0x80a8));   // loadobject
    auto& me = ships[size_t(p)];
    auto& ast = ships.back();
    CHECK(ast.def.object_type == "asteroid" && ast.radius > 0);
    // AST5_DEF.LWS: 60 frames of 6° (keys 1–60), runs through once after loading and stays at 360° (0x468a90, 0x4688d6)
    const auto first = ast.model.points;
    for (int i = 0; i < 300 && ast.anim_dir != 0; ++i) run(100);
    CHECK(ast.anim_frame == 59 && ast.anim_dir == 0);
    CHECK(first != ast.model.points);
    ast.flight.pos = {me.flight.pos[0] + 3000, me.flight.pos[1], me.flight.pos[2] + 3000};
    auto light = [&](const char* system) {
        me.system = ast.system = system;
        const auto d = e.describe_scene({}, me, false);
        for (const auto& m : d.models) if (m.mesh == &ast.model) return m.light_dir;
        CHECK(false);   // asteroid missing in the scene
        return decltype(d.models[0].light_dir){};
    };
    const auto sunny = light("s1022");
    CHECK(sunny && std::fabs((*sunny)[0]) > 0.1);              // object − sun
    const auto after = light("s1421");                         // S1022 has the sun only: last its ring → direction 0
    CHECK(after && (*after)[0] == 0 && (*after)[1] == 0 && (*after)[2] == 0);
    // radar: pixels that are there only with the asteroid
    me.system = "s1421";
    me.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (int i = 0; i < 4 && e.debug_radar_display() != 0; ++i) { e.trigger_action(120); run(20); }
    CHECK(e.debug_radar_display() == 0);
    e.debug_starfield() = {};                                  // dust changes every frame
    auto blip = [&](double height) {
        ast.flight.pos = {me.flight.pos[0] + 3000, me.flight.pos[1] + height, me.flight.pos[2] + 1000};
        ast.system = "s1222"; const auto without = e.frame();
        ast.system = me.system; const auto with = e.frame();
        std::vector<std::pair<int, int>> px;
        for (int y = 358; y < 469; ++y)
            for (int x = 216; x < 424; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (with.data[i] != without.data[i] || with.data[i + 1] != without.data[i + 1] || with.data[i + 2] != without.data[i + 2]) px.push_back({x, y});
            }
        return px;
    };
    const auto flat = blip(0);                                 // tip = foot point: one dot and the cross dot beside it
    CHECK(flat.size() == 2 && flat[0].second == flat[1].second && flat[0].first + 1 == flat[1].first);
    if (flat.size() != 2) return;
    const auto [fx, fy] = flat[0];
    const auto high = blip(2000);                              // 11 lines (111 / 20000 · 2000): foot point to one line below the tip (0x5218dd)
    CHECK(high.size() == 12 && high[0] == std::make_pair(fx, fy - 10) && high[1] == std::make_pair(fx + 1, fy - 10) && high.back() == flat[0]);
    const auto low = blip(-2000);
    CHECK(low.size() == 12 && low[0] == flat[0] && low[10] == std::make_pair(fx, fy + 10) && low[11] == std::make_pair(fx + 1, fy + 10));
    ast.def.object_type = "background";                        // kind 5 without blip (0x46877e)
    CHECK(blip(0).empty());
}

TEST("Choice window 0x4096e0: an option over two lines ends with \"<more>\", under the pointer the full text in the window above (texts from M18, original under Wine; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    sc::Script* s = EngineOps::script0(e);
    CHECK(s != nullptr);
    if (!s) return;
    auto option = [&](const char* text) {
        s->push(s->new_string(text)); s->push(s->new_string("ende")); s->push(s->new_string("empty"));
        CHECK(EngineOps::op(e, *s, 0x80de));   // mmsayoption
    };
    CHECK(EngineOps::op(e, *s, 0x804e));       // saystart
    s->push(sc::Cell::integer(0)); s->push(s->new_string("Frage")); s->push(s->new_string("empty"));
    CHECK(EngineOps::op(e, *s, 0x80dd));       // mmsayoptionx
    option("Das wei\xdf ich, Jana, aber das \xe4ndert nichts an der Tatsache, da\xdf wir diese Zivilisten da drau\xdf" "en nicht sterben lassen k\xf6nnen!");
    option("Da bleibt uns nur eins, Jana, Kurs auf das Orestes System.");
    e.mouse_move(20, 20);
    CHECK(EngineOps::op(e, *s, 0x804d));       // sayrun
    run(200);
    const auto rows = EngineOps::option_lines(e);
    CHECK(rows.size() == 2);
    if (rows.size() != 2) return;
    CHECK(rows[0].size() == 2 && rows[0][0] == "Das wei\xdf ich, Jana, aber das \xe4ndert nichts" && rows[0][1] == "an der Tatsache, da\xdf wir diese <mehr>");
    CHECK(rows[1].size() == 2 && rows[1][1] == "Orestes System.");
    CHECK(EngineOps::option_wrap(e, 0).size() == 3);
    const auto frame_above = [&] {   // pixels of the frame blue in the 60 lines above the choice window (170, 320), 300 wide
        const auto f = e.frame();
        int n = 0;
        for (int y = 260; y < 320; ++y) for (int x = 170; x < 470; ++x) {
            const uint8_t* q = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            if (q[0] == 0 && q[1] == 0 && q[2] > 200) ++n;
        }
        return n;
    };
    const int none = frame_above();
    int x = 0, y = 0;
    CHECK(e.dialog_option_point(0, x, y));
    e.mouse_move(x, y); run(40);
    CHECK(EngineOps::dialog_hover(e) == 0 && frame_above() > none + 300);
    CHECK(e.dialog_option_point(1, x, y));
    e.mouse_move(x, y); run(40);
    CHECK(EngineOps::dialog_hover(e) == 1 && frame_above() == none);   // two lines: no full text window
}

TEST("Command WaitInOrbit 0x482500 (plan 0x4a1db0/0x4a1670): log with object position, orbit, FindEnemyTarget 10000/5000 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    {
        auto& s = ships[size_t(h)];
        s.system = ships[size_t(p)].system;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + 30000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        s.enemies.clear();
        sfa::engine::ShipInst o;
        o.name = "Testobjekt"; o.system = s.system; o.hidden = true; o.combat.alive = false; o.body_radius = 500;
        o.flight.pos = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] + 12000.0};
        ships.push_back(o);
    }
    const int ob = int(ships.size()) - 1;
    auto& s = ships[size_t(h)];
    auto dist = [&] {
        const auto& a = ships[size_t(h)].flight.pos; const auto& b = ships[size_t(ob)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const int tg0 = s.ai_target;
    char want[160];
    const auto& op = ships[size_t(ob)].flight.pos;
    std::snprintf(want, sizeof want, " ordered to wait in orbit around Testobjekt @(%10.2e %10.2e %10.2e)", op[0], op[1], op[2]);
    const size_t log0 = e.log().size();
    scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string("WaitInOrbit")); scr->push(sc::Cell::integer(sfa::engine::to_handle(ob))); scr->push(sc::Cell::integer(0));
    CHECK(EngineOps::op(e, *scr, 0x80a7));
    CHECK(s.ai_action == "waitinorbit" && s.ai_target == tg0);
    bool ordered = false;
    for (size_t k = log0; k < e.log().size(); ++k) if (e.log()[k].find(s.name + want) != std::string::npos) ordered = true;
    CHECK(ordered);   // 0x5cad0c
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "WaitInOrbit" && ag->object == ob);
    const double d = (double(float(s.radius)) + 500.0) * 1.5;
    run(30000);
    double lo = 1e18, hi = 0;
    for (int k = 0; k < 100; ++k) { run(100); lo = std::min(lo, dist()); hi = std::max(hi, dist()); }
    CHECK(lo > d * 0.5 && hi < d * 3 + 2000);   // stays near the orbit
    CHECK(s.ai_action == "waitinorbit" && e.plan_agent(h)->root()->name == "WaitInOrbit");   // no enemy entered
    // enemy at 3000 units: FindEnemyTarget (r_near 5000) chooses them, message 7 → attack tree
    s.enemies.push_back(p);
    auto& pl = ships[size_t(p)];
    pl.flight.pos = {s.flight.pos[0] + 3000.0, s.flight.pos[1], s.flight.pos[2]};
    run(400);
    CHECK(s.ai_target == p && s.ai_action == "attack");
    CHECK(e.plan_agent(h)->root() && e.plan_agent(h)->root()->name == "PRoot");
}

TEST("Commands XFollow/XSamePlace 0x4825a0 (XFollowPlan 0x4a0b00): log, self target, position behind or on the target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    const std::string pn = ships[size_t(p)].name;
    act("XFollow", h);   // target = self: log only (0x4825e6)
    CHECK(logged(s.name + " ordered to xfollow " + s.name) && s.ai_action != "xfollow");
    act("XSamePlace", p);
    CHECK(logged(s.name + " ordered to be at same place as " + pn) && s.ai_action == "xsameplace" && s.ai_target == p);
    run(200);
    auto dist = [&] { double d = 0; for (size_t k = 0; k < 3; ++k) { const double x = s.flight.pos[k] - ships[size_t(p)].flight.pos[k]; d += x * x; } return std::sqrt(d); };
    CHECK(dist() < 50.0);   // on the (estimated) target position
    act("XFollow", p);
    CHECK(logged(s.name + " ordered to xfollow " + pn) && s.ai_action == "xfollow");
    run(200);
    const double d1 = std::max(500.0, (double(float(ships[size_t(p)].radius)) + double(float(s.radius))) * 2.0), d2 = double(float(s.radius)) * 0.5;
    CHECK(std::fabs(dist() - std::sqrt(d1 * d1 + d2 * d2)) < 50.0);
    // line of sight as the target
    const auto& pr = ships[size_t(p)].flight.rot;
    CHECK(s.flight.rot[2] * pr[2] + s.flight.rot[5] * pr[5] + s.flight.rot[8] * pr[8] > 0.99);
}

TEST("Formation commands fp* 0x4ab2e0 → 0x481040: log before the self test, offset, plan FollowPattern (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    const std::string pn = ships[size_t(p)].name;
    act("FPTL", h);   // self target: log, then 0
    CHECK(logged(s.name + " ordered to follow " + s.name + " at location tl") && s.ai_action != "followpattern");
    act("fpbrf", p);
    CHECK(logged(s.name + " ordered to follow " + pn + " at location brf") && s.ai_action == "followpattern" && s.ai_target == p);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr);
    if (!ag) return;
    const double d = (double(float(s.radius)) + double(float(ships[size_t(p)].radius))) * 2.0;
    CHECK(std::fabs(ag->pattern_offset[0] - 0.7 * d) < 1e-9 && std::fabs(ag->pattern_offset[1] + 0.7 * d) < 1e-9 && std::fabs(ag->pattern_offset[2] - 2 * d) < 1e-9);
    run(100);
    ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "FollowPattern");
    CHECK(!logged("not implemented: RFollowPattern 0x4d7920"));
    const sfa::game::Vec3 p0 = s.flight.pos;
    run(1000);
    CHECK(s.flight.pos[0] != p0[0] || s.flight.pos[1] != p0[1] || s.flight.pos[2] != p0[2]);   // the plan is in control
}

TEST("Commands ShootAt 0x481bf0 (plan \"JustShoot\" 0x4991a0), WaitAfar 0x482490 (plan 0x4a15d0), Wait 0x482420, StopAndFace 0x482220 and Enemy 0x481950: log and plan choice (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    auto root = [&] { const auto* ag = e.plan_agent(h); return ag && ag->root() ? ag->root()->name : std::string(); };
    const std::string pn = ships[size_t(p)].name;
    act("ShootAt", h);   // target = self: log, nothing else (0x481c0b)
    CHECK(logged(s.name + " ordered to shoot at " + s.name) && s.ai_action != "shootat");
    act("ShootAt", p);
    CHECK(logged(s.name + " ordered to shoot at " + pn) && s.ai_action == "shootat" && s.ai_target == p);
    CHECK(std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end());   // 0x4aa7d0
    run(100);
    CHECK(root() == "JustShoot" && s.alert == 0);   // alert red in setup 0x4990c0 (0x499121)
    act("WaitAfar", -1);   // without target (0x4824bc)
    CHECK(logged(s.name + " ordered to wait to attack (from afar)") && s.ai_action == "waitafar");
    CHECK(s.ai_target == -1);
    // plan WaitAfar: FindEnemyTarget 0x4fe1a0 finds the enemy (entry from ShootAt), sets the target and sends message 7 with PRoot
    run(200);
    CHECK(root() == "PRoot" && s.ai_action == "attack" && s.ai_target == p);
    act("WaitAfar", p);
    CHECK(logged(s.name + " ordered to wait to attack " + pn + " (from afar)") && logged(s.name + " now considers " + pn + " to be an enemy"));
    CHECK(s.ai_action == "waitafar");
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 8000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    act("Wait", -1);   // 0x482420 without target: log 0x5cac6c, plan WaitClose 0x4a1490 (5000/10000)
    CHECK(logged(s.name + " ordered to wait to attack"));
    CHECK(s.ai_action == "wait");
    run(200);   // 8000 > 5000 (near box of WaitClose): no target, the plan waits (WaitAfar with 50000 would have applied)
    CHECK(root() == "WaitClose " + s.name && s.ai_action == "wait");
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    run(200);
    CHECK(root() == "PRoot" && s.ai_action == "attack" && s.ai_target == p);   // enemy at 3000 < 5000
    act("Attack", p);
    run(100);
    CHECK(root() == "PRoot");
    act("StopAndFace", h);   // 0x482220: target = self → log 0x5cabec only
    CHECK(logged(s.name + " ordered to stop and face " + s.name) && s.ai_action == "attack");
    act("StopAndFace", p);   // Plan 0x49a610 "StopAndFacePlan"
    CHECK(logged(s.name + " ordered to stop and face " + pn) && s.ai_action == "stopandface" && s.ai_target == p);
    run(100);
    CHECK(root() == "StopAndFacePlan");
    act("Enemy", p);   // 0x4ac4f5 → 0x481950
    CHECK(logged(s.name + " now considers " + pn + " to be an enemy"));
}

TEST("Command RamAttack 0x481ac0: leaf plan \"RamAttackPlan\" 0x49f7e0, setup 0x49f2b0, RDiveToHit 0x4ed4e0 flies towards the target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, int target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(sc::Cell::integer(sfa::engine::to_handle(target))); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    act("RamAttack", h);   // target = self: log, nothing else (0x481af4)
    CHECK(logged(s.name + " ordered to RamAttack " + s.name) && s.ai_action != "ramattack");
    act("RamAttack", p);
    CHECK(logged(s.name + " ordered to RamAttack " + ships[size_t(p)].name));
    CHECK(s.ai_action == "ramattack" && s.ai_target == p);
    auto dist = [&] {
        double d2 = 0;
        for (size_t k = 0; k < 3; ++k) { const double d = s.flight.pos[k] - ships[size_t(p)].flight.pos[k]; d2 += d * d; }
        return std::sqrt(d2);
    };
    const double d0 = dist();
    run(3000);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "RamAttackPlan");
    if (ag) {
        auto in_log = [&](const std::string& x) { return std::any_of(ag->log.begin(), ag->log.end(), [&](const std::string& l) { return l.find(x) != std::string::npos; }); };
        CHECK(in_log("Loading RamAttackProcess (" + s.name + " fights tractoring ship " + ships[size_t(p)].name + ")"));
        CHECK(!in_log("Warning - TargetShip differs") && !in_log("not implemented") && !in_log("AI difficulty"));
    }
    CHECK(dist() < d0);   // approach (phase 0): direction d̂ to the target
    act("attack", p);
    run(100);
    ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name != "RamAttackPlan");
}

TEST("Command Tractor 0x482310: leaf plan 0x49c280, setup 0x49b880, RTractorShip 0x4ba420 switches the beam; \"off\" releases (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.flight.rot = {0, 0, -1, 0, 1, 0, 1, 0, 0};   // front (column 2) = world −x, to the player: cone 0x4e0950 fulfilled
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, sc::Cell target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(target); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    act("Tractor", sc::Cell::integer(sfa::engine::to_handle(h)));   // target = self: log, nothing else (0x482310)
    CHECK(logged(s.name + " ordered to tractor " + s.name) && s.ai_action != "tractor");
    const int beam = s.power.find("Tractor Beam");
    CHECK(beam >= 0);
    if (beam < 0) return;
    // 0x518d5a → 0x512339 → 0x511a70: \"off\" resources too start with +0x30 = +0x34 (allocation = demand)
    CHECK(!s.power.res[size_t(beam)].online && s.power.res[size_t(beam)].alloc == s.power.res[size_t(beam)].need_base);
    const std::string pn = ships[size_t(p)].name;
    // cross check 0x4e0fd0 → 0x4e0ea0 with deactivated allocation (+0x30 = 0, e.g. destroyed 0x511c7a) → pull 0, target slow → 0x11
    const int saved_alloc = s.power.res[size_t(beam)].alloc;
    s.power.res[size_t(beam)].alloc = 0;
    act("Tractor", sc::Cell::integer(sfa::engine::to_handle(p)));
    CHECK(logged(s.name + " ordered to tractor " + pn));
    CHECK(s.ai_action == "tractor" && s.ai_target == p);
    run(400);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "Tractor");
    if (ag) CHECK(std::any_of(ag->log.begin(), ag->log.end(), [&](const std::string& l) { return l == "  Loading TractorProcess for " + s.name; }));
    CHECK(logged("shipSetTractor called by AI."));
    CHECK(logged("(!) " + pn + " too massive to be tractored by " + s.name + " (too little power)"));
    CHECK(logged(pn + " TOO MASSIVE for " + s.name + " to tractor.") && s.combat.tractor_target == -1);
    s.power.res[size_t(beam)].alloc = saved_alloc;   // regular start state from the .SHP loader (0x518d5a)
    act("Tractor", sc::Cell::integer(sfa::engine::to_handle(p)));
    run(400);
    CHECK(s.combat.tractor_target == -1 && s.power.res[size_t(beam)].online == false);   // 0x528040: the beam powers up (activation time 1000 ms)
    run(800);
    CHECK(s.combat.tractor_target == p && ships[size_t(p)].combat.tractored_by == h && s.combat.target == p);   // callback 0x5281c0 → 0x53e510
    CHECK(s.power.res[size_t(beam)].online);
    act("Tractor", scr->new_string("off"));   // 0x528640
    CHECK(s.combat.tractor_target == -1 && ships[size_t(p)].combat.tractored_by == -1);
    const auto r_p = ships[size_t(p)].radius;
    ships[size_t(p)].radius = s.radius * 4.1f;   // r³ ratio 68.9 > 64 (0x5a7558)
    {   // after towing place the player 1500 ahead again: cone/distance 0x4e10b3 is checked before the mass ratio
        const auto& f = s.flight;
        ships[size_t(p)].flight.pos = {f.pos[0] + f.rot[2] * 1500.0, f.pos[1] + f.rot[5] * 1500.0, f.pos[2] + f.rot[8] * 1500.0};
    }
    act("Tractor", sc::Cell::integer(sfa::engine::to_handle(p)));
    run(400);
    CHECK(logged(pn + " too massive to be tractored by " + s.name + " (mass ratio too big)") && s.combat.tractor_target == -1);
    ships[size_t(p)].radius = r_p;
    act("Tractor", sc::Cell::integer(sfa::engine::to_handle(p)));   // the same command once more: new node through 0x476af0, new handle
    run(1200);
    ag = e.plan_agent(h);
    if (ag) CHECK(std::count(ag->log.begin(), ag->log.end(), "  Loading TractorProcess for " + s.name) == 4);
    CHECK(s.combat.tractor_target == p);
    act("attack", sc::Cell::integer(sfa::engine::to_handle(p)));
    run(100);
    ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name != "Tractor");
}

TEST("Command OrbitShip 0x481a20: leaf plan \"Orbit\" 0x499880 (RFlyToOrbit + RUpdateShipCoords), target = self → nothing (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 6000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, sc::Cell target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(target); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    act("OrbitShip", sc::Cell::integer(sfa::engine::to_handle(h)));   // 0x481a20: log, target = self → 0
    CHECK(logged(s.name + " ordered to orbit " + s.name) && s.ai_action != "orbitship");
    act("OrbitShip", sc::Cell::integer(sfa::engine::to_handle(p)));
    CHECK(logged(s.name + " ordered to orbit " + ships[size_t(p)].name) && s.ai_action == "orbitship" && s.ai_target == p);
    auto dist = [&] {
        const auto& a = s.flight.pos; const auto& b = ships[size_t(p)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const double d0 = dist();
    run(3000);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "Orbit");
    CHECK(dist() < d0);   // outside the sphere d: approach to the tangent point
    act("attack", sc::Cell::integer(sfa::engine::to_handle(p)));
    run(100);
    ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name != "Orbit");
}

TEST("Command flee 0x4809e0: leaf plan \"Flee\" 0x49d470 (RFleeEnemies + RUpdateShipCoords), target stays, away from the enemy (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    auto act = [&](const char* a, sc::Cell target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(target); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    act("enemy", sc::Cell::integer(sfa::engine::to_handle(p)));
    const int tg0 = s.ai_target;
    act("flee", sc::Cell::integer(0));
    CHECK(logged(s.name + " ordered to flee") && s.ai_action == "flee" && s.ai_target == tg0);   // no 0x4aa600
    auto dist = [&] {
        const auto& a = s.flight.pos; const auto& b = ships[size_t(p)].flight.pos;
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const double d0 = dist();
    run(3000);
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "Flee");
    CHECK(dist() > d0);
}

TEST("Command tailgunner 0x4822d0: leaf plan \"TailGunnerPlan\" 0x49fc80, rear banks only (mask 0xb), no steering (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    int h = -1;   // first ship with a rear phaser bank (direction z < 0, 0x51b5d0)
    for (const char* n : {"Romulan Heavy Cruiser", "USS Enterprise", "USS Reliant", "USS Excelsior", "Advanced Cruiser", "USS Grissom"}) {
        const int k = EngineOps::load_ship(e, n);
        if (k < 0) continue;
        bool r = false;
        for (const auto& b : EngineOps::ships(e)[size_t(k)].combat.phaser_banks) r |= !b.fore;
        if (r) { h = k; break; }
    }
    const int p = e.player();
    sc::Script* scr = EngineOps::script0(e);
    CHECK(h >= 0 && p >= 0 && scr != nullptr);
    if (h < 0 || p < 0 || !scr) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    s.flight.vel = {0, 0, 0};
    auto act = [&](const char* a, sc::Cell target) {
        scr->push(sc::Cell::integer(sfa::engine::to_handle(h))); scr->push(scr->new_string(a)); scr->push(target); scr->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *scr, 0x80a7));
    };
    auto logged = [&](const std::string& x) { for (const auto& l : e.log()) if (l.find(x) != std::string::npos) return true; return false; };
    act("enemy", sc::Cell::integer(sfa::engine::to_handle(p)));
    act("tailgunner", sc::Cell::integer(0));
    CHECK(logged(s.name + " ordered to do tailgunning") && s.ai_action == "tailgunner");
    int rear = 0;
    for (const auto& b : s.combat.phaser_banks) rear += b.fore ? 0 : 1;
    CHECK(rear > 0);   // otherwise bit 1 would drop out (0x12c == 0x12e)
    for (auto& r : s.power.res) r.online = true;   // flag 2 direct: bank resources switched on (0x4fd9e0)
    bool fore_shot = false, rear_shot = false;
    for (int k = 0; k < 100; ++k) {
        // player 1500 behind the ship (−z in ship space), target stays set
        const auto& pp = ships[size_t(p)].flight.pos;
        s.flight.pos = {pp[0], pp[1], pp[2] + 1500.0};
        s.combat.target = p;
        run(20);
        for (const auto& b : s.combat.phaser_banks) (b.fore ? fore_shot : rear_shot) |= b.ready_ms > 0;
    }
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr && ag->root() != nullptr && ag->root()->name == "TailGunnerPlan");
    CHECK(rear_shot && !fore_shot);
    // target in front of the ship (+z): no rear bank in the arc, so no shot at the front either
    for (auto& b : s.combat.phaser_banks) b.ready_ms = 0;
    fore_shot = rear_shot = false;
    for (int k = 0; k < 50; ++k) {
        const auto& pp = ships[size_t(p)].flight.pos;
        s.flight.pos = {pp[0], pp[1], pp[2] - 1500.0};
        s.combat.target = p;
        run(20);
        for (const auto& b : s.combat.phaser_banks) (b.fore ? fore_shot : rear_shot) |= b.ready_ms > 0;
    }
    CHECK(!fore_shot && !rear_shot);
}

TEST("Plan tree AI MonitorCloaking 0x4722b0: StayCloaked (0x800) cloaks, StayUncloaked (0x1000) decloaks (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    CHECK(h >= 0 && p >= 0);
    if (h < 0 || p < 0) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 30000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    s.ai_action = "attack"; s.ai_target = p;
    // \"Cloak\" on beforehand: 0x51e710 then goes directly to 0x51e740. if it is off, every call of 0x510fc0 re-enters and discards the
    // running timer (0x51140b → 0x410850) while flag 0x10 is set – with a step per frame the cloak then never arrives.
    sfa::game::res_activate(s.power, s.power.find("Cloak"));
    s.stay_cloak = 1;
    run(5000);
    CHECK(e.plan_agent(h) != nullptr);
    CHECK(s.cloak == 4);   // 76 frames of fading out
    s.stay_cloak = -1;
    run(200);
    CHECK((s.cloak & 8) || (s.cloak & 0x10));   // 0x51e810: decloaking runs
}

TEST("Plan tree AI WaitAfar 0x4a15d0: target in another sector → WaitAfar, enemy nearby → new target and attack tree (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int q = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    CHECK(h >= 0 && q >= 0 && p >= 0);
    if (h < 0 || q < 0 || p < 0) return;
    auto& ships = EngineOps::ships(e);
    for (int k : {h, q}) {
        auto& s = ships[size_t(k)];
        s.system = "elsewhere";
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        s.flight.pos = {k == h ? 0.0 : 30000.0, 0, 0};
    }
    auto& s = ships[size_t(h)];
    s.ai_action = "attack"; s.ai_target = p;   // MonitorTarget: target in another sector → message 7 with WaitAfar (0x4fe38c)
    s.enemies.clear();
    run(200);
    const auto* ag = e.plan_agent(h);
    CHECK(ag && ag->root() && ag->root()->name == "WaitAfar " + s.name);
    CHECK(s.ai_target == p);   // no enemy entry → FindEnemyTarget finds nothing (3)
    s.enemies.push_back(q);    // q 30000 away (< 50000 per axis)
    run(100);
    ag = e.plan_agent(h);
    CHECK(s.ai_target == q);   // 0x4aa540
    CHECK(ag && ag->root() && ag->root()->name == "PRoot");   // message 7 with 0x4a5380(agent, 0)
}

TEST("Plan tree AI AttackTow 0x4fe3ed: towed with FightingTractoring → new PRoot with the tug as preferred sub target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int q = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    CHECK(h >= 0 && q >= 0 && p >= 0);
    if (h < 0 || q < 0 || p < 0) return;
    auto& ships = EngineOps::ships(e);
    for (int k : {h, q}) {
        auto& s = ships[size_t(k)];
        s.system = ships[size_t(p)].system;
        s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
        s.flight.pos = {ships[size_t(p)].flight.pos[0] + (k == h ? 30000.0 : 32000.0), ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    }
    ships[size_t(q)].name = "Tug with a long name";
    auto& s = ships[size_t(h)];
    s.ai_action = "attack"; s.ai_target = p;
    // S+0x4bc = B ≠ Z from the start: without a tug an already set FightingTractoring would go to WaitAfar (0x4fe3c1)
    s.combat.tractored_by = q;
    run(100);
    auto* ag = const_cast<sfa::game::PlanAgent*>(e.plan_agent(h));
    CHECK(ag != nullptr);
    if (!ag) return;
    // depending on the random state a TractorFight branch has set 0x80 already and AttackTow ran; reset for the proof
    ag->flags &= ~0x400u;
    ag->preferred.clear();
    ag->log.clear();
    // set FightingTractoring (0x4bb787) anew per tick: activity rules and 0x4fe33f clear 0x1f8 again
    bool set = false, chosen = false, root = false, bit = false;
    for (int k = 0; k < 50 && !(set && chosen); ++k) {
        ag->flags |= 0x80;
        e.update(t); t += 20;
        for (const auto& l : ag->log) {
            set |= l == "Setting preferred target to Tug with a long";   // 0x4aa5b0, 15 characters from B+0 (0x4a6160)
            chosen |= l == "node->GetChosenTarget() Tug with a long";   // 0x5cb170
        }
        if (set && chosen) { root = ag->root() && ag->root()->name == "PRoot"; bit = (ag->flags & 0x400) != 0; }   // 0x48888f
    }
    CHECK(set && chosen);
    CHECK(root && bit);
    s.combat.tractored_by = -1;
}

TEST("Plan tree AI node check VMCTarget 0x48a2c0: part name at target agent+0x54, case insensitive, 0x400 forces (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    CHECK(h >= 0 && p >= 0);
    if (h < 0 || p < 0) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 30000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.ai_action = "attack"; s.ai_target = p;
    run(40);
    auto* ag = const_cast<sfa::game::PlanAgent*>(e.plan_agent(h));
    CHECK(ag != nullptr);
    if (!ag) return;
    const auto hooks = EngineOps::attack_hooks(e, h);
    CHECK(bool(hooks.vmc_target));
    const auto& pw = ships[size_t(p)].power;
    CHECK(!pw.res.empty() && !pw.systems.empty());
    if (pw.res.empty() || pw.systems.empty()) return;
    std::string res = pw.res[0].name, sys = pw.systems[0].name;
    for (char& c : res) c = c == ' ' ? '_' : char(std::toupper(static_cast<unsigned char>(c)));   // '_' → ' ' (0x482730), 0x598a60 case insensitive
    for (char& c : sys) if (c == ' ') c = '_';
    ag->flags &= ~0x400u;
    CHECK(hooks.vmc_target("Target" + res) == 0);              // resource 0x512630
    CHECK(hooks.vmc_target("Target" + sys) == 0);              // System 0x5125e0
    CHECK(hooks.vmc_target("TargetGibtEsNicht") == 1);         // 0x48a359
    ag->log.clear();
    CHECK(hooks.vmc_target("Target") == 1);                    // length ≤ 6 (0x48a2fc)
    CHECK(!ag->log.empty() && ag->log.back() == "Bad plan name (Target) given to VMCTarget!");
    ag->flags |= 0x400;
    ag->preferred = pw.res[0].name;
    CHECK(hooks.vmc_target("Target" + res) == 2);              // 0x48a36b, comparison with agent+0xcc
    CHECK(hooks.vmc_target("Target" + sys) == 0);
    s.ai_target = -1;
    CHECK(hooks.vmc_target("Target" + res) == 1);              // without target: the port excludes
}

TEST("Plan tree AI node checks 0x49a710/0x489fd0/0x4894a0/0x489690/0x4a1e40/0x489880/0x49fd10 and difficulty 0x46c150 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int p = e.player();
    CHECK(h >= 0 && p >= 0);
    if (h < 0 || p < 0) return;
    auto& ships = EngineOps::ships(e);
    auto& s = ships[size_t(h)];
    s.system = ships[size_t(p)].system;
    s.immovable = false; s.hidden = false; s.combat.alive = true; s.combat.disabled = false;
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + 30000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    s.ai_action = "attack"; s.ai_target = p;
    run(40);
    CHECK(e.plan_agent(h) != nullptr);
    if (!e.plan_agent(h)) return;
    auto& o = EngineOps::opts(e);
    const uint32_t keep = o.flags;
    // difficulty: 0x200 → 0, 0x400 → 1, 0x800 → 2 (0x46c150)
    o.flags = (keep & ~0xe00u) | 0x200; CHECK(EngineOps::ai_difficulty(e) == 0);
    o.flags = (keep & ~0xe00u) | 0x400; CHECK(EngineOps::ai_difficulty(e) == 1);
    o.flags = (keep & ~0xe00u) | 0x800; CHECK(EngineOps::ai_difficulty(e) == 2);
    auto hooks = EngineOps::attack_hooks(e, h);
    CHECK(hooks.face_and_shoot && hooks.target && hooks.evade && hooks.hide_behind_planet && hooks.wait_to_see_enemy && hooks.loiter &&
          hooks.tractor_fight_target);
    // FaceAndShoot: level < 2 → 1; level 2, distance 30000 > r + 5000, not close to death → 1; distance between r + 1000 and r + 5000 → 0
    o.flags = (keep & ~0xe00u) | 0x400; CHECK(hooks.face_and_shoot() == 1);
    o.flags = (keep & ~0xe00u) | 0x800; CHECK(hooks.face_and_shoot() == 1);
    const double r = double(float(s.radius)) + double(float(ships[size_t(p)].radius));
    s.flight.pos = {ships[size_t(p)].flight.pos[0] + r + 3000.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    const auto rin = EngineOps::replan_input(e, h);
    if (!(20.0 > rin.top_speed) || !rin.threatened()) CHECK(hooks.face_and_shoot() == 0);   // 0x49a7.. band check
    s.cloak |= 4; CHECK(hooks.face_and_shoot() == 1);                // own ship cloaked (0x49a737)
    s.cloak &= ~4;
    // TractorFightTarget: level < 2 → 1; level 2 without tug → 1; tug as enemy → 2
    CHECK(hooks.tractor_fight_target() == 1);
    s.combat.tractored_by = p;
    const bool enemy = std::find(s.enemies.begin(), s.enemies.end(), p) != s.enemies.end();
    CHECK(hooks.tractor_fight_target() == (enemy ? 2 : 1));
    o.flags = (keep & ~0xe00u) | 0x400; CHECK(hooks.tractor_fight_target() == 1);
    s.combat.tractored_by = -1;
    // utility 0x4772e0: level 0 → 1.0 ([0x5a6610]) for both estimate functions; from level 1 a gap (0, log)
    o.flags = (keep & ~0xe00u) | 0x200;
    CHECK(hooks.utility && hooks.attack_site_utility);
    CHECK(hooks.utility(50) == 1.0 && hooks.attack_site_utility(100, 0) == 1.0);
    o.flags = (keep & ~0xe00u) | 0x800;
    CHECK(hooks.utility(50) == 0.0);
    o.flags = keep;
    // target/evade: AttackWhen/FleeWhen from ROMH.SHP (Hull_Body >= 0.80 … / Hull_Body <= 0.50 …), values of the own ship
    CHECK(!s.def.flee_when.empty() && !s.def.attack_when.empty());
    CHECK(hooks.target() == 2);                                      // full health: AttackWhen fulfilled → forced
    CHECK(hooks.evade() == 0);
    for (auto& x : s.power.res) x.health = 0.f;
    for (auto& y : s.power.systems) y.damage = y.hit_points;        // system 1 − damage/hit points = 0
    CHECK(hooks.target() == 0);
    CHECK(hooks.evade() == 1);                                       // FleeWhen fulfilled → Evade excluded
    for (auto& x : s.power.res) x.health = 1.f;
    for (auto& y : s.power.systems) y.damage = 0;
    // HideBehindPlanet: far away from all bodies → 1; at the body → 0
    const auto* sy = EngineOps::system(e, s.system);
    CHECK(sy != nullptr);
    if (sy) {
        s.flight.pos = {1e9, 1e9, 1e9}; CHECK(hooks.hide_behind_planet() == 1);
        for (const auto& b : sy->bodies)
            if (b.kind != sfa::data::BodyKind::Belt) { s.flight.pos = {double(b.pos[0]) + 9999.0, double(b.pos[1]), double(b.pos[2])}; break; }
        CHECK(hooks.hide_behind_planet() == 0);
    }
    // attack point agent+0xc8 (0x48a4c0 → 0x4aa520): point 0 of the target; unrotated = point position, rotated = target position · point (0x4715e0)
    {
        auto& z = ships[size_t(p)];
        CHECK(hooks.select_attack_site != nullptr);
        if (!z.attack_points.empty() && hooks.select_attack_site) {
            const auto m = EngineOps::maneuver_rules(e, h);
            hooks.select_attack_site(0);
            const sfa::game::Vec3 a = z.attack_points[0].p;
            CHECK(m.attack_site_local() == a);
            const auto keep_rot = z.flight.rot;
            z.flight.rot = {0, -1, 0, 1, 0, 0, 0, 0, 1};   // 90° around z: (x, y, z) → (−y, x, z)
            const auto ra = m.attack_site();
            CHECK(std::fabs(ra[0] + a[1]) < 1e-6 && std::fabs(ra[1] - a[0]) < 1e-6 && std::fabs(ra[2] - a[2]) < 1e-6);
            z.flight.rot = keep_rot;
            hooks.select_attack_site(int(z.attack_points.size()));   // behind the end of the list → 0 (0x4aa4e0)
            CHECK(m.attack_site_local() == (sfa::game::Vec3{0, 0, 0}));
        }
    }
    // Loiter/WaitToSeeEnemy without target: Loiter 0 (0x489880), WaitToSeeEnemy sees nothing → 0
    s.ai_target = -1;
    CHECK(hooks.loiter() == 0);
    CHECK(hooks.wait_to_see_enemy() == 0);
}

TEST("Ship files 0x4fc316/0x515a6d: .atk and .dmg from ships/<folder ship+0x60>/<file ship+0x6c> (KLID/KLDA) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    const int h = EngineOps::load_ship(e, "Klingon D7-A");
    CHECK(h >= 0);
    if (h < 0) return;
    auto bytes = [](const char* p) {
        std::ifstream f(p, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
    };
    const auto& s = EngineOps::ships(e)[size_t(h)];
    const auto klda = sfa::game::parse_attack_points(bytes("gamefiles/cd1-data/SHIPS/KLID/KLDA.ATK"));
    const auto klid = sfa::game::parse_attack_points(bytes("gamefiles/cd1-data/SHIPS/KLID/KLID.ATK"));
    CHECK(s.def.file == "KLDA" && !klda.empty());
    CHECK(s.attack_points.size() == klda.size());
    bool same = s.attack_points.size() == klda.size(), as_klid = s.attack_points.size() == klid.size();
    for (size_t k = 0; same && k < klda.size(); ++k) same = s.attack_points[k].p == klda[k].p && s.attack_points[k].ref == klda[k].ref;
    for (size_t k = 0; as_klid && k < klid.size(); ++k) as_klid = s.attack_points[k].p == klid[k].p && s.attack_points[k].ref == klid[k].ref;
    CHECK(same && !as_klid);
    CHECK(!s.zones.zones.empty());
}

TEST("Hit 0x46ef40: the beam hits the shield hull → segment of the polygon and shield flash; segment off → beam against the model (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int q = EngineOps::load_ship(e, "Klingon D7-A");   // KLID: shield hull with 6 surfaces → segment table
    CHECK(h >= 0 && q >= 0);
    if (h < 0 || q < 0) return;
    auto& v = EngineOps::ships(e)[size_t(q)];
    v.hidden = false; v.combat.alive = true; v.combat.disabled = false;
    CHECK(!v.shield_model.polys.empty() && !v.shield_seg.empty() && v.shield_flash.has_value());
    if (v.shield_model.polys.empty() || v.shield_seg.empty() || !v.shield_flash) return;
    v.power.res[size_t(v.power.find("Shields"))].online = true;   // flag 2 directly (without power allocation engage does not switch)
    for (int r : v.shield_seg) if (r >= 0) v.power.res[size_t(r)].online = true;
    const auto seg_health = [&] { double x = 0; for (int r : v.shield_seg) if (r >= 0) x += v.power.res[size_t(r)].health; return x; };
    const double h0 = seg_health();
    const std::array<float, 3> o{0, 0, 5000}, d{0, 0, -1};
    CHECK(EngineOps::ray_hit(e, q, h, o, d, 10000, 200) == 2);
    CHECK(seg_health() < h0);                    // segment of the hit polygon
    CHECK(!v.shield_flash->flashes.empty());     // 0x46f019
    CHECK(EngineOps::ray_hit(e, q, h, o, d, 10, 200) == -1);   // 0x46eefc: t > len discarded
    for (int r : v.shield_seg) if (r >= 0) v.power.res[size_t(r)].online = false;
    const double h1 = seg_health();
    const int res = EngineOps::ray_hit(e, q, h, o, d, 10000, 200);
    CHECK(res == 1 || res == -2);                // segment off → model (hull) or missed
    CHECK(seg_health() == h1);
}

TEST("Hull hit 0x46f17c: explosion 0.25/kind 2 before the damage (at a hidden ship too) and at a ship collision, none at the shield (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    const int me = e.player();
    int other = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { other = int(i); break; }
    CHECK(me >= 0 && other >= 0);
    if (me < 0 || other < 0) return;
    auto* p = e.debug_player();
    auto* o = e.debug_ship(other);
    const auto shields = [&](int k, bool on) {
        auto& s = EngineOps::ships(e)[size_t(k)];
        if (const int r = s.power.find("Shields"); r >= 0) s.power.res[size_t(r)].online = on;
        for (int r : s.shield_seg) if (r >= 0) s.power.res[size_t(r)].online = on;
    };
    auto& hl = EngineOps::hit_lights(e);
    // hidden ship: the damage 0x51b8b0 is dropped, explosion and draw come before it
    hl.clear();
    shields(other, false);
    o->hidden = true;
    // beam from +z onto the centroid of the first polygon, so that it surely hits the hull
    std::array<float, 3> from{};
    const auto& poly = o->model.polys.front();
    for (auto v : poly.verts) for (size_t a = 0; a < 3; ++a) from[a] += o->model.points[v][a] / float(poly.verts.size());
    from[2] = 5000;
    uint32_t r = EngineOps::script_rand(e);
    r = r * 0x41C64E6Du + 0x3039u;
    CHECK(EngineOps::ray_hit(e, other, me, from, {0, 0, -1}, 10000, 1) == 1);
    CHECK(hl.size() == 1 && hl[0].ship == other && hl[0].size == 0.25f && hl[0].type == 2);
    CHECK(EngineOps::script_rand(e) == r);   // 0x411e37: exactly one draw
    // shield hit (0x46f019): no explosion
    o->hidden = false;
    if (!o->shield_model.polys.empty() && o->power.find("Shields") >= 0) {
        hl.clear();
        shields(other, true);
        CHECK(EngineOps::ray_hit(e, other, me, {0, 0, 5000}, {0, 0, -1}, 10000, 1) == 2);
        CHECK(hl.empty());
    }
    // ship collision (0x52b9a4 …): without shields at least one explosion with the values of the hull hit
    shields(me, false);
    shields(other, false);
    o->system = p->system; o->deleted = false;
    o->flight.rot = p->flight.rot;
    p->flight.impulse = {}; o->flight.impulse = {};
    hl.clear();
    bool hit = false;
    for (double in = 1; !hit && in < 400; in += 10) {   // closer, until the hulls touch
        const double gap = double(p->box.max[2]) - double(o->box.min[2]) - in;
        for (size_t k = 0; k < 3; ++k) o->flight.pos[k] = p->flight.pos[k] + p->flight.rot[k * 3 + 2] * gap;
        p->flight.vel = {0, 0, 10};
        o->flight.vel = {0, 0, -10};
        hit = e.debug_ship_collision(me, other) && !hl.empty();
    }
    CHECK(hit);
    for (const auto& l : hl) CHECK((l.ship == me || l.ship == other) && l.size == 0.25f && l.type == 2);
}

TEST("Rule factories MakeEnemy 0x4bbb90 and RStopAndFace 0x4ea600 in the engine; FaceAndShoot leaf complete (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace g = sfa::game;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    const int q = EngineOps::load_ship(e, "Klingon D7-A");
    CHECK(h >= 0 && q >= 0);
    if (h < 0 || q < 0) return;
    auto& s = EngineOps::ships(e)[size_t(h)];
    auto& v = EngineOps::ships(e)[size_t(q)];
    s.flight.pos = {0, 0, 0}; s.flight.vel = {0, 0, 0};
    s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    v.flight.pos = {0, 0, 1000}; v.flight.vel = {0, 0, 0};
    for (auto* x : {&s, &v}) { x->hist_pos[0] = x->hist_pos[1] = x->flight.pos; x->hist_rot[0] = x->flight.rot; }   // resting, no apparent travel
    s.ai_target = q;
    s.disable_marks.push_back(q);
    const g::ManeuverRules m = EngineOps::maneuver_rules(e, h);
    // MakeEnemy: target stays, enemy list without disable bit, result 1
    g::RulePtr enemy = m.make_enemy();
    CHECK(g::rule_tick(*enemy) == g::rule::kDone1);
    CHECK(std::count(s.enemies.begin(), s.enemies.end(), q) == 1 && std::count(s.disable_marks.begin(), s.disable_marks.end(), q) == 0);
    // RStopAndFace: own ship stands (g = 0) → direction Δ̂ = +z; target 1000 away, d = 2000 → fall back (desired z < 0), result 3
    g::SteerOut out = std::make_shared<g::SteerOutputs>();
    g::RulePtr face = m.stop_and_face(2000.0, out);
    CHECK(g::rule_tick(*face) == g::rule::kRunning);
    CHECK(out->pos[0] == 0.0 && out->pos[1] == 0.0 && out->pos[2] < 0.0 && std::fabs(out->dir[2] - 1.0) < 1e-9);
    // FaceAndShoot now builds without \"not implemented\"
    g::Ran2 rng;
    std::vector<std::string> log;
    CHECK(g::face_and_shoot_rules(m, rng, log) != nullptr);
    CHECK(!log.empty() && log.front() == "  Loading FaceAndShootProcess2");
    // RHideFromShipBehindObject 0x4e9bb0: without body no output; with a body of the system a desired position on the orbit, result always 3
    auto body = std::make_shared<int>(-1);
    g::SteerOut ho = std::make_shared<g::SteerOutputs>();
    ho->pos = {7, 7, 7};
    g::RulePtr hide = m.hide_behind_object(ho, body);
    CHECK(g::rule_tick(*hide) == g::rule::kRunning && ho->pos[0] == 7.0);
    if (e.player() >= 0) s.system = v.system = EngineOps::ships(e)[size_t(e.player())].system;   // scene: body of the player system
    if (const auto* sy = EngineOps::system(e, s.system))
        for (size_t k = 0; k < sy->bodies.size(); ++k)
            if (sy->bodies[k].kind != sfa::data::BodyKind::Belt) { *body = int(k); break; }
    CHECK(*body >= 0);
    CHECK(g::rule_tick(*hide) == g::rule::kRunning);
    if (*body >= 0) {
        CHECK(std::isfinite(ho->pos[0]) && std::isfinite(ho->pos[1]) && std::isfinite(ho->pos[2]) && ho->pos[0] != 7.0);
        CHECK(std::fabs(std::hypot(ho->dir[0], ho->dir[1], ho->dir[2]) - 1.0) < 1e-6);
    }
    // 0x4e5302–0x4e530f: status 4 (first tick) sets 0x4aa690(controller, K); 0x4c0fc9 then excludes the body from evasion
    if (*body >= 0) {
        auto& agents = EngineOps::plan_agents(e);
        auto& ag = agents[h];
        if (!ag) ag = std::make_unique<g::PlanAgent>();
        ag->set_object(q);
        g::RulePtr hide2 = m.hide_behind_object(ho, body);
        g::rule_tick(*hide2);
        CHECK(ag->object_body == *body && ag->object == q);   // port: the plan object stays (see set_object_body)
        g::rule_tick(*hide2);   // only at the first tick
        CHECK(ag->object_body == *body);
        // evasion: the ship flies at top speed exactly towards the body, 0.9 · evasion radius before its centre (inside the sphere)
        const auto& b = EngineOps::system(e, s.system)->bodies[size_t(*body)];
        const double rb = double(float(EngineOps::body_model_radius(e, b)) * 2.5f) + double(float(s.radius));
        const double vm = double(float(s.def.max_velocity * sfa::game::kShpVelScale));
        s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        s.flight.pos = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2]) - 0.9 * rb};
        s.flight.vel = {0, 0, vm};
        s.hist_pos[1] = s.flight.pos;
        s.hist_pos[0] = {s.flight.pos[0], s.flight.pos[1], s.flight.pos[2] - vm / sfa::game::kTicksPerSecond};
        s.hist_rot[0] = s.flight.rot;
        v.flight.pos = {s.flight.pos[0] + 1e6, s.flight.pos[1], s.flight.pos[2]};   // ship q out of the way
        EngineOps::update_path(e, h);
        auto run_avoid = [&] {
            sfa::game::Vec3 p{double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}, d{0, 0, 1};
            EngineOps::avoid_obstacles(e, h, p, d);
            return p;
        };
        const sfa::game::Vec3 kept = run_avoid();
        CHECK(kept[0] == double(b.pos[0]) && kept[1] == double(b.pos[1]) && kept[2] == double(b.pos[2]));
        // Stop 0x482190 does not call 0x4aa690: the controller and its object stay, the body stays excluded
        const std::string act = s.ai_action;
        s.ai_action = "stop";
        CHECK(!EngineOps::step_ai_plan(e, h));
        CHECK(agents.count(h) == 1 && agents[h] && agents[h]->object_body == *body);
        const sfa::game::Vec3 kept2 = run_avoid();
        CHECK(kept2[0] == double(b.pos[0]) && kept2[1] == double(b.pos[1]) && kept2[2] == double(b.pos[2]));
        s.ai_action = act;
        ag->set_object(-1);   // 0x4aa690(controller, 0) as in the root setup 0x4886d0: the body is flown around again
        const sfa::game::Vec3 moved = run_avoid();
        CHECK(moved[0] != double(b.pos[0]) || moved[1] != double(b.pos[1]) || moved[2] != double(b.pos[2]));
        agents.erase(h);
    }
    // TimeToDecloak 0x4720f0: always 3. RCloakShipWhenNotFacing 0x471b50: target ahead (+z) → 3; abeam → cloak wish, 1
    CHECK(g::rule_tick(*m.time_to_decloak()) == g::rule::kRunning);
    s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    s.flight.pos = {0, 0, 0}; v.flight.pos = {0, 0, 1000};
    CHECK(g::rule_tick(*m.cloak_when_not_facing()) == g::rule::kRunning);
    v.flight.pos = {1000, 0, 0};
    CHECK(g::rule_tick(*m.cloak_when_not_facing()) == g::rule::kDone1);
    // RTractorFight1 0x4c34c0: with a target always 3 and desired from the own position; without a target the tractor target; without both 1
    {
        g::SteerOut to = std::make_shared<g::SteerOutputs>();
        s.flight.pos = {0, 0, 0}; v.flight.pos = {0, 0, 1000};
        g::RulePtr tf = m.tractor_fight1(to);
        CHECK(g::rule_tick(*tf) == g::rule::kRunning);
        CHECK(std::fabs(std::hypot(to->dir[0], to->dir[1], to->dir[2]) - 1.0) < 1e-6);
        const int keep = s.ai_target;
        s.ai_target = -1; s.combat.tractor_target = -1;
        CHECK(g::rule_tick(*m.tractor_fight1(to)) == g::rule::kDone1);
        s.combat.tractor_target = keep;
        CHECK(g::rule_tick(*m.tractor_fight1(to)) == g::rule::kRunning);
        s.combat.tractor_target = -1; s.ai_target = keep;
    }
    // RFlySpiralFrom 0x4b64c0: with target 3, direction unit vector; SpiralAway now builds without \"not implemented\"
    {
        g::SteerOut so = std::make_shared<g::SteerOutputs>();
        s.flight.pos = {0, 0, 0}; v.flight.pos = {0, 0, 1000};
        g::RulePtr sp = m.fly_spiral_from({1, 0, 0}, 3.141592653589793 / 7, 3.141592653589793 / 9, 1000.0, so);
        CHECK(g::rule_tick(*sp) == g::rule::kRunning);
        CHECK(std::fabs(std::hypot(so->dir[0], so->dir[1], so->dir[2]) - 1.0) < 1e-6);
        log.clear();
        CHECK(g::spiral_away_rules(m, rng, log) != nullptr);
        CHECK(std::none_of(log.begin(), log.end(), [](const std::string& l) { return l.find("SpiralAway") != std::string::npos; }));
    }
    // RPrepareFlybyApproachC 0x4b8d80: with target arc step (3), direction unit vector
    {
        g::SteerOut po = std::make_shared<g::SteerOutputs>();
        s.flight.pos = {1000, 0, 0}; v.flight.pos = {0, 0, 0};
        g::RulePtr pf = m.prepare_flyby({0, 0, 1}, po);
        CHECK(g::rule_tick(*pf) == g::rule::kRunning);
        CHECK(std::fabs(std::hypot(po->dir[0], po->dir[1], po->dir[2]) - 1.0) < 1e-6);
    }
    // RFlyToAttackSite 0x4d14e0: with target step 3, direction unit vector; DiveAttackSiteAndVeer builds without \"not implemented\"
    {
        g::SteerOut fo = std::make_shared<g::SteerOutputs>();
        s.flight.pos = {500, 0, -3000}; v.flight.pos = {0, 0, 0};
        g::RulePtr fa = m.fly_to_attack_site(1000.0, 2000.0, {0, 0, 1}, fo);
        CHECK(g::rule_tick(*fa) == g::rule::kRunning);
        CHECK(std::fabs(std::hypot(fo->dir[0], fo->dir[1], fo->dir[2]) - 1.0) < 1e-6);
        log.clear();
        CHECK(g::dive_attack_site_and_veer_rules(m, rng, log) != nullptr);
        CHECK(std::none_of(log.begin(), log.end(), [](const std::string& l) { return l.find("not implemented") != std::string::npos; }));
    }
    // RStickToAttackSite 0x4d16b0 as engine factory; StickToAttackSiteAndVeer builds without \"not implemented\"
    {
        g::SteerOut fo = std::make_shared<g::SteerOutputs>();
        s.flight.pos = {500, 0, -3000}; v.flight.pos = {0, 0, 0};
        g::RulePtr sa = m.stick_to_attack_site(1000.0, 2000.0, {0, 0, 1}, fo);
        CHECK(g::rule_tick(*sa) == g::rule::kRunning);
        CHECK(std::fabs(std::hypot(fo->dir[0], fo->dir[1], fo->dir[2]) - 1.0) < 1e-6);
        log.clear();
        CHECK(g::stick_to_attack_site_and_veer_rules(m, rng, log) != nullptr);
        CHECK(std::none_of(log.begin(), log.end(), [](const std::string& l) { return l.find("not implemented") != std::string::npos; }));
    }
    // HideBehindPlanet now builds without \"not implemented\"
    log.clear();
    CHECK(g::hide_behind_planet_rules(m, rng, log) != nullptr);
    CHECK(std::none_of(log.begin(), log.end(), [](const std::string& l) { return l.find("HideBehindPlanet") != std::string::npos; }));
}

TEST("shipsetv 0x419c40: position = Rz·Ry·Rx (0x57d130), v goes to the desired velocity (0x51e550); the travel itself stays unchanged (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int me = e.player();
    CHECK(me >= 0);
    if (me < 0) return;
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sh.system = EngineOps::ships(e)[size_t(me)].system;
    sh.flight.pos = {0, 0, 0}; sh.flight.vel = {0, 0, 0}; sh.flight.target_vel = {0, 0, 0};
    sc::Script* s = EngineOps::script0(e);
    s->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    s->push(sc::Cell::real(0.f)); s->push(sc::Cell::real(1.2f)); s->push(sc::Cell::real(0.f)); s->push(sc::Cell::integer(4));
    CHECK(EngineOps::op(e, *s, 0x80d3));
    CHECK(std::abs(sh.flight.rot[2] - std::sin(double(1.2f))) < 1e-6 && std::abs(sh.flight.rot[8] - std::cos(double(1.2f))) < 1e-6);   // Ry: forward = (sin, 0, cos)
    CHECK(sh.flight.target_vel[2] == 4.f && sh.flight.vel[2] == 0.0);
    // the travel follows only in the next movement step (0x51ed10 → 0x51f206); there without a plan desired v = v applies (0x4c4570)
}

TEST("shipsetaim 0x419f30: rotation 0x57d400(2, 1, 0, −1) from the current orientation, roll stays (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "USS Enterprise"), g = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0 && g >= 0);
    if (h < 0 || g < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    auto& tg = EngineOps::ships(e)[size_t(g)];
    const double c = std::cos(0.5), sn = std::sin(0.5);
    sh.flight.pos = {0, 0, 0}; sh.flight.rot = {c, -sn, 0, sn, c, 0, 0, 0, 1}; sh.flight.target_vel = {0, 0, 0};   // rolled around z
    sc::Script* s = EngineOps::script0(e);
    auto aim = [&](std::array<double, 3> p) {
        tg.flight.pos = p;
        s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(sc::Cell::integer(sfa::engine::to_handle(g))); s->push(sc::Cell::integer(0));
        CHECK(EngineOps::op(e, *s, 0x80d5));
    };
    aim({0, 0, 1000});   // target exactly ahead: atan2(0, l) = 0 → orientation stays including roll
    CHECK(std::abs(sh.flight.rot[0] - c) < 1e-6 && std::abs(sh.flight.rot[3] - sn) < 1e-6);
    aim({300, 200, 600});   // otherwise column 2 points to the target
    const double L = std::sqrt(300.0 * 300 + 200 * 200 + 600 * 600);
    CHECK(std::abs(sh.flight.rot[2] - 300 / L) < 1e-5 && std::abs(sh.flight.rot[5] - 200 / L) < 1e-5 && std::abs(sh.flight.rot[8] - 600 / L) < 1e-5);
}

TEST("shipsetcourse 0x41a080: nose to the target (0x57d4a0), +0x2f4 = (distance − target radius) / duration, then command crashintoobject (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "USS Enterprise"), g = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0 && g >= 0);
    if (h < 0 || g < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    auto& tg = EngineOps::ships(e)[size_t(g)];
    sh.flight.pos = {0, 0, 0}; sh.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    tg.flight.pos = {300, 200, 600};
    tg.def.id.clear();   // target as object (type 2): ship handles are rejected by 0x431480 (0x41a148)
    sc::Script* s = EngineOps::script0(e);
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(sc::Cell::integer(sfa::engine::to_handle(g))); s->push(sc::Cell::integer(10));
    CHECK(EngineOps::op(e, *s, 0x80d6));
    const double L = std::sqrt(300.0 * 300 + 200 * 200 + 600 * 600);   // 700
    CHECK(std::abs(sh.flight.rot[2] - 300 / L) < 1e-5 && std::abs(sh.flight.rot[5] - 200 / L) < 1e-5 && std::abs(sh.flight.rot[8] - 600 / L) < 1e-5);
    const float want = float((L - double(float(tg.radius))) / 10.0);   // 0x41a191 fsub node+0x30, 0x41a198 fdiv duration, fst +0x2f4
    CHECK(float(sh.def.max_velocity * sfa::game::kShpVelScale) == want);
    CHECK(sh.ai_action == "crashintoobject");
    const auto* ag = e.plan_agent(h);
    CHECK(ag != nullptr);
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(sc::Cell::integer(0)); s->push(sc::Cell::integer(10));
    CHECK(EngineOps::op(e, *s, 0x80d6));   // without object: message 0x5bc0dc, nothing changed
    CHECK(float(sh.def.max_velocity * sfa::game::kShpVelScale) == want);
}

TEST("damagesys 0x41aef0: points = ftol(amount / (ArmorRating · DamageModifier)), callback 0x51d720 in mode 0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    const int r = sh.power.find("Impulse");
    CHECK(r >= 0);
    if (r < 0) return;
    sh.def.armor_rating = 0.7; sh.power.res[size_t(r)].damage_mod = 1.5f;
    sc::Script* s = EngineOps::script0(e);
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("impulse")); s->push(sc::Cell::integer(30));
    CHECK(EngineOps::op(e, *s, 0x80e7));
    const float am = float(0.7) * 1.5f;
    const int pts = int(30.0 / double(am));   // 28
    CHECK(pts == 28);
    const float want = float(1.0 - double(am * float(pts)) * 0.01);   // 0x51d720: loss = armor · modifier · points, condition − loss/100
    CHECK(sh.power.res[size_t(r)].health == want);
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("gibtsnicht")); s->push(sc::Cell::integer(30));
    CHECK_THROWS(EngineOps::op(e, *s, 0x80e7), sc::ScriptError);   // unknown: abort through 0x429720 (0x41b033), no damage
    CHECK(sh.power.res[size_t(r)].health == want);
}

TEST("Ship tick 0x51ed10: ships without a plan get the movement step with desired v = v, disabled ones drift damped (0x4c72c7) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "USS Enterprise"), g = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0 && g >= 0);
    if (h < 0 || g < 0) return;
    auto& a = EngineOps::ships(e)[size_t(h)];
    auto& b = EngineOps::ships(e)[size_t(g)];
    a.enemies.clear(); b.enemies.clear(); a.ai_action.clear(); b.ai_action.clear();
    a.flight.pos = {0, 0, 0}; a.flight.vel = {0, 0, 2}; a.flight.target_vel = {0, 0, 0};
    b.flight.pos = {5000, 0, 0}; b.flight.vel = {0, 0, 2}; b.flight.target_vel = {0, 0, 0};
    a.flight.rot = b.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    a.flight.ang = b.flight.ang = {0, 0, 0}; a.flight.target_ang = b.flight.target_ang = {0, 0, 0};
    b.combat.disabled = true;
    run(1000);
    // without plan: 0x4c4570 false → desired v = v, the travel stays (desired 0 would brake)
    // without plan: 0x4c4570 false → desired v = v; the impulse power (0x4c75d1) limits once, after that the travel stays (desired 0 would brake)
    const double v1 = a.flight.vel[2], z1 = a.flight.pos[2];
    CHECK(v1 > 1.0);
    run(1000);
    CHECK(std::abs(a.flight.vel[2] - v1) < 1e-6);
    CHECK(std::abs(a.flight.pos[2] - z1 - v1) < 1e-3);   // 20 steps · v/20
    // disabled: v · e^(−0.02·dt) per step (dt = 1/20 s) → ratio = e^(−0.001·k) with integer k ≥ 1
    const double k = -std::log(b.flight.vel[2] / 2.0) / 0.001;
    CHECK(k > 0.5 && std::abs(k - std::round(k)) < 1e-3);
    CHECK(b.flight.pos[2] > 0.0);
}

TEST("Alert change 0x52b3c0: setting the same level again switches nothing and does not cut off the alert sound (0x52b3ce, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);
    e.key(57); run(2000);
    CHECK(e.player() >= 0);
    if (e.player() < 0) return;
    (void)e.take_sounds();
    CHECK(e.debug_request_alert(0));
    const uint32_t cuts = e.bridge_cuts();
    (void)e.take_sounds();
    sfa::engine::EngineOps::apply_alert(e, e.player(), 0);                    // AI/script set red again (e.g. GoToRedAlertProcess)
    CHECK(e.bridge_cuts() == cuts);                              // running redalrt1 stays
    bool bridge = false;
    for (const auto& sp : e.take_sounds()) bridge = bridge || sp.name.rfind("bridge:", 0) == 0;
    CHECK(!bridge);
    sfa::engine::EngineOps::apply_alert(e, e.player(), 1);                    // real change: sound
    CHECK(e.bridge_cuts() == cuts + 1);
}

TEST("Left mouse button does not fire: 0x100 of the direct list is JOY1 (joyGetPosEx 0x433660), ALT fires (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    e.debug_request_alert(0); run(1500);
    p->combat.target = -1;
    p->combat.aim_phaser = true;
    e.mouse_move(320, 200); e.mouse_button(320, 200, true);      // click on the bridge or the screen
    run(400);
    CHECK(e.debug_beam_count() == 0);
    e.mouse_button(320, 200, false);
    e.key_hold(226); run(400); e.key_up(226);                    // left ALT key = primary fire
    CHECK(e.debug_beam_count() > 0);
}

TEST("Script release 0x429be0 → 0x429600: warp callbacks (0x53f5d0), general ship handlers (0x4240c0) and media callback (0x40a670) of the script deleted, foreign ones stay (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    for (; t < 300; t += 20) e.update(t);
    auto& h = const_cast<sfa::script::ScriptHost&>(e.debug_script_host());
    CHECK(h.count() >= 2);
    if (h.count() < 2) return;
    e.debug_set_release_handlers(h.at(0));
    h.on_release(*h.at(1));
    CHECK(e.debug_release_handlers() == 8);
    h.on_release(*h.at(0));
    CHECK(e.debug_release_handlers() == 0);
}

TEST("addkey 0x4294d0: only codes 0..255, default key before the table, procedure 0 not called (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    for (; t < 300; t += 20) e.update(t);
    for (int i = 0; i < 50 && e.dialog_active(); ++i) { e.key(44); for (int j = 0; j < 10; ++j, t += 20) e.update(t); }   // skip films
    CHECK(!e.dialog_active());
    const auto& h = e.debug_script_host();
    sfa::script::Script* a = nullptr;
    sfa::script::Script* b = nullptr;
    for (size_t i = 0; i < h.count(); ++i) {
        auto* sc = const_cast<sfa::script::Script*>(h.at(i));
        if (sc->file().procs.size() < 2) continue;
        if (!a) a = sc; else if (!b) { b = sc; break; }
    }
    CHECK(a && b);
    if (!a || !b) return;
    auto fired = [](const sfa::script::Script* s, size_t pend, uint32_t ip) { return s->pending() != pend || s->ip() != ip; };
    e.debug_set_key(-1, nullptr, 0);
    e.debug_set_key('x', a, 1);
    size_t pa = a->pending(); uint32_t ia = a->ip();
    e.key(27);                                  // SDL 27 = 'x'
    CHECK(fired(a, pa, ia));
    e.debug_set_key(-1, b, 1);                  // default key set: it alone runs, not the table (0x4294ea)
    pa = a->pending(); ia = a->ip(); size_t pb = b->pending(); uint32_t ib = b->ip();
    e.key(27);
    CHECK(!fired(a, pa, ia));
    CHECK(fired(b, pb, ib));
    pb = b->pending(); ib = b->ip();
    e.key(58);                                  // F1 = 0x13b ≥ 0x100: neither table nor default key (0x4294dd)
    CHECK(!fired(b, pb, ib));
    e.debug_set_key(-1, b, 0);                  // procedure 0: nothing called (0x4294f4)
    pb = b->pending(); ib = b->ip();
    e.key(27);
    CHECK(!fired(b, pb, ib));
}

TEST("Stations 0x413570 … through 0x53d670 → 0x550cc0: frame body 0x444ea0 keeps running (flight), held keys 0x4341f0 not (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    e.debug_request_alert(0); run(1500);
    p->combat.target = -1;
    CHECK(e.debug_open_station(3));                              // helm: own loop 0x413570, no pause 0x440cf0
    p->flight.target_vel[2] = float(p->def.max_velocity * 10.0);   // half speed (+0x2f4 · 0.5)
    const auto pos0 = p->flight.pos;
    e.key_hold(226); run(1000); e.key_up(226);                   // ALT = primary fire: 0x4341f0 does not run in the station
    CHECK(e.station_active());
    CHECK(e.debug_beam_count() == 0);
    const double moved = std::abs(p->flight.pos[0] - pos0[0]) + std::abs(p->flight.pos[1] - pos0[1]) + std::abs(p->flight.pos[2] - pos0[2]);
    CHECK(moved > 0.0);                                          // ship tick 0x5228a0 in the frame body keeps running
}

TEST("Joystick buttons 0x433660: buttons 1–4 → 0x1–0x8, 5–8 → 0x100–0x800, hat only with JOYCAPS_HASPOV and only at 0/9000/18000/27000") {
    using sfa::engine::JoyState;
    using sfa::engine::joy_bits;
    JoyState j;
    j.buttons = 0xff;
    CHECK(joy_bits(j) == 0);                     // no joystick (0x433671)
    j.present = true;
    CHECK(joy_bits(j) == 0xf0f);
    j.buttons = 0x100;                           // button 9 is not evaluated by 0x433660
    CHECK(joy_bits(j) == 0);
    j.buttons = 0; j.pov = 9000;
    CHECK(joy_bits(j) == 0);                     // without hat capability ([0x5f8358] & 0x40)
    j.pov_cap = true;
    CHECK(joy_bits(j) == 0x20);
    j.pov = 0; CHECK(joy_bits(j) == 0x10);
    j.pov = 18000; CHECK(joy_bits(j) == 0x40);
    j.pov = 27000; CHECK(joy_bits(j) == 0x80);
    j.pov = 4500; CHECK(joy_bits(j) == 0);       // diagonal: no comparison matches
    j.pov = 0xffff; CHECK(joy_bits(j) == 0);
}

TEST("Joystick axes 0x433c90/0x4334c0: dead zone one fifth, linear up to ±0x40, raw value & ~7, value == hi in the lower branch") {
    using namespace sfa::engine;
    const JoyCal c = joy_calibrate(0, 0, 800, 800, 400, 400, 0x40, 0x40);
    CHECK(c.xlo == 320 && c.xhi == 480 && c.ylo == 320 && c.yhi == 480);
    auto ax = [&](int x) { JoyState j; j.present = true; j.x = x; j.y = 400; int rx = 0, ry = 0; joy_axes(c, j, rx, ry); CHECK(ry == 0); return rx; };
    CHECK(ax(400) == 0);
    CHECK(ax(472) == 0);                         // in the dead zone
    CHECK(ax(480) == 32);                        // == hi: 0x40 · (480 − 320) / (320 − 0), peculiarity 0x43354e
    CHECK(ax(487) == 32);                        // & ~7 → 480
    CHECK(ax(488) == 1);                         // 0x40 · 8 / 320
    CHECK(ax(800) == 64 && ax(808) == 64);
    CHECK(ax(0) == -64);
    CHECK(ax(160) == -32);                       // 0x40 · (160 − 320) / 320
    JoyState off; off.x = 800;
    int rx = 1, ry = 1;
    joy_axes(c, off, rx, ry);
    CHECK(rx == 0 && ry == 0);                   // no device (0x4334d2)
    const JoyCal d = joy_calibrate(5, 7, 5, 7, 5, 7, 0x40, 0x40);
    CHECK(d.xmax == 6 && d.ymax == 8);           // max == min → min + 1
    const JoyCal w = joy_calibrate(0, 0, 65535, 65535, 32768, 32768, 0x40, 0x40);
    CHECK(w.xlo == 26215 && w.xhi == 39321);     // idiv: −32768 / 5 = −6553
}

TEST("Joystick flight 0x445600: with the line \"joystick\" the stick sets pitch/yaw (y · −1/64, x · 1/64) and overrides the keys (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_joystick_flight_test").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    { std::ofstream o(dir + "/options.cfg", std::ios::binary); o << "joystick = 0 0 0 800 800 400 400\r\n"; }
    Engine e("gamefiles/cd1-data");
    e.set_save_dir(dir);
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) { fs::remove_all(dir); return; }
    sfa::engine::JoyState j;
    j.present = true; j.x = 400; j.y = 800;      // pulled all the way back: y = +0x40
    e.joystick(j);
    run(10000);                                  // fly in: up to about 9 s the sequence sets the desired values, not the input
    const auto& d = p->def;
    CHECK(p->flight.target_ang[0] == float(-1.0 * d.max_angular_velocity[0] * sfa::game::kShpVelScale));
    e.key_hold(96);                              // numeric keypad 8 = 11 pitch down, does not apply with a joystick
    run(300);
    CHECK(p->flight.target_ang[0] == float(-1.0 * d.max_angular_velocity[0] * sfa::game::kShpVelScale));
    CHECK(p->flight.target_ang[1] == 0.0f);
    j.x = 160; j.y = 400;
    e.joystick(j); run(100);
    CHECK(p->flight.target_ang[0] == 0.0f);
    CHECK(p->flight.target_ang[1] == float(-0.5 * d.max_angular_velocity[1] * sfa::game::kShpVelScale));
    e.key_up(96);
    fs::remove_all(dir);
}

TEST("Joystick button 1 fires held through the direct list 0x100 → 20 (0x434750), without joystick not (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    e.debug_request_alert(0); run(1500);
    p->combat.target = -1;
    p->combat.aim_phaser = true;
    sfa::engine::JoyState j;
    j.buttons = 1;                               // button 1, device missing
    e.joystick(j); run(400);
    CHECK(e.debug_beam_count() == 0);
    j.present = true;
    e.joystick(j); run(400);
    CHECK(e.debug_beam_count() > 0);
    e.joystick(sfa::engine::JoyState{});
}

TEST("Message table 0x510ee5: a sub resource reports through the ancestor with table +0x9c; default 0x61aa04 not for the player ship (0x510f28) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("setvar 0 0");
    sfa::engine::ShipInst* p = e.debug_player();
    if (!p) SKIP("no player ship");
    int c = -1;
    for (size_t i = 0; i < p->power.res.size() && c < 0; ++i) if (p->power.res[i].parent >= 0) c = int(i);
    if (c < 0) SKIP("no sub resource");
    const int par = p->power.res[size_t(c)].parent;
    const auto low = [](std::string x) { for (auto& ch : x) ch = char(std::tolower(static_cast<unsigned char>(ch))); return x; };
    const std::string cn = low(p->power.res[size_t(c)].name), pn = low(p->power.res[size_t(par)].name);
    p->res_msgs.erase(cn);
    p->res_msgs[pn][7] = {{"Test", "Ancestor off", "keinton"}};
    for (int i = 0; i < 600 && (!e.debug_speech_free() || e.queued_messages()); ++i) run(100);
    if (!e.debug_speech_free()) SKIP("voice channel stays occupied");
    size_t q0 = e.queued_messages();
    e.debug_resource_event(cn, 7);                                           // child without own table → table of the ancestor
    CHECK(e.queued_messages() == q0 + 1);
    run(1100);
    CHECK(count(e, "message (Test): Ancestor off") == 1);
    p->res_msgs.clear();
    sfa::engine::EngineOps::default_msgs(e)[cn][7] = {{"Test", "default", "keinton"}};
    q0 = e.queued_messages();
    e.debug_resource_event(cn, 7);                                           // player ship without table: no default
    CHECK(e.queued_messages() == q0);
    p->res_msgs[pn][2] = {{"Test", "other kind", "keinton"}};
    e.debug_resource_event(cn, 7);                                           // table present, kind missing: nothing (0x52a920)
    CHECK(e.queued_messages() == q0);
}

TEST("Tractor beam messages 0x5284a0/0x5281c0: reason 0x14/0x15 through Tractor Beam, callback without target 0x17 switches off (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("setvar 0 0");
    const int pi = e.player();
    if (pi < 0) SKIP("no player ship");
    auto& ships = sfa::engine::EngineOps::ships(e);
    auto& p = ships[size_t(pi)];
    const int beam = p.power.find("Tractor Beam");
    if (beam < 0) SKIP("no tractor beam");
    int q = -1, r = -1;
    for (int i = 0; i < int(ships.size()); ++i) {
        const auto& c = ships[size_t(i)];
        if (i == pi || c.def.id.empty() || c.camera || c.deleted || !c.combat.alive || c.hidden || c.cloaked() || c.system != p.system) continue;
        (q < 0 ? q : r) = i;
        if (r >= 0) break;
    }
    if (q < 0) SKIP("no second ship");
    p.res_msgs.clear();
    p.res_msgs["tractor beam"][0x14] = {{"Test", "Towed yourself", "keinton"}};
    p.res_msgs["tractor beam"][0x15] = {{"Test", "Target towed", "keinton"}};
    p.res_msgs["tractor beam"][0x17] = {{"Test", "no target", "keinton"}};
    for (int i = 0; i < 600 && (!e.debug_speech_free() || e.queued_messages()); ++i) run(100);
    if (!e.debug_speech_free()) SKIP("voice channel stays occupied");
    const auto pending = [&] { for (const auto& pt : p.power_timers) if (pt.res == beam) return true; return false; };
    p.combat.target = q;
    ships[size_t(q)].combat.tractored_by = r >= 0 ? r : pi;   // 0x528434: target+0x4bc → 0x15
    size_t q0 = e.queued_messages();
    sfa::engine::EngineOps::toggle_tractor(e, pi);
    CHECK(e.queued_messages() == q0 + 1 && p.combat.tractor_target == -1 && !pending());
    run(1100);
    CHECK(count(e, "message (Test): Target towed") == 1);
    ships[size_t(q)].combat.tractored_by = -1;
    p.combat.tractored_by = q;                                   // 0x52841a: own+0x4bc → 0x14
    q0 = e.queued_messages();
    sfa::engine::EngineOps::toggle_tractor(e, pi);
    CHECK(e.queued_messages() == q0 + 1 && !pending());
    run(1100);
    CHECK(count(e, "message (Test): Towed yourself") == 1);
    p.combat.tractored_by = -1;
    sfa::engine::EngineOps::engage(e, pi, "Tractor Beam");       // beam powered up, target gone meanwhile
    run(1100);
    CHECK(p.power.res[size_t(beam)].online);
    p.combat.target = -1;
    q0 = e.queued_messages();
    sfa::engine::EngineOps::tractor_activated(e, pi);            // 0x52832d: beam off (0x510e60), message 0x17
    CHECK(!pending() && !p.power.res[size_t(beam)].online && p.combat.tractor_target == -1);
    CHECK(e.queued_messages() == q0 + 1);
    run(1100);
    CHECK(count(e, "message (Test): no target") == 1);
}

TEST("Joystick calibration 0x46b480 through RECALIBRATE / USE JOYSTICK: three steps, options.cfg line, ESC abort (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/MAINMENU.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_joy_calib_test").string();
    fs::remove_all(dir);
    Engine e("gamefiles/cd1-data");
    e.set_save_dir(dir);
    e.start("mainmenu.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int x, int y) { e.mouse_move(x, y); run(60); e.mouse_button(x, y, true); run(60); e.mouse_button(x, y, false); run(500); };
    run(1500);
    click(520, 209);   // EINSTELLUNGEN → VIDEO
    click(520, 178);   // STEUERUNG
    CHECK(e.debug_menu()->current() == 15);
    if (e.debug_menu()->current() != 15) return;
    // without device: USE JOYSTICK shows 0xdb, stays off
    click(300, 110);
    CHECK(e.debug_menu()->notice() == 0xdb && !e.debug_joy_on() && e.debug_joy_calib_step() == 0);
    sfa::engine::JoyState j; j.present = true; j.x = 32768; j.y = 32768;
    e.joystick(j); run(100);
    click(300, 134);   // NEU KALIBRIEREN
    CHECK(e.debug_joy_calib_step() == 1);
    CHECK(e.debug_menu()->notice() == 0);   // 0x46b3a0 removes the message
    auto press = [&](int x, int y) {
        j.x = x; j.y = y; j.buttons = 1; e.joystick(j); run(100);
        j.buttons = 0; e.joystick(j); run(100);
    };
    j.x = 0; j.y = 0; e.joystick(j); run(100);
    CHECK(e.debug_joy_cursor() == std::make_pair(46, 97));   // 150·0/(2·512)+46, 141·0/(2·512)+97
    j.x = 65535; j.y = 65535; e.joystick(j); run(100);
    CHECK(e.debug_joy_cursor() == std::make_pair(195, 237));   // 150·1023/(2·512)+46 = 195, 141·1023/(2·512)+97 = 237
    press(100, 200);
    CHECK(e.debug_joy_calib_step() == 2);
    click(300, 110);   // mouse without effect during calibration
    CHECK(e.debug_joy_calib_step() == 2 && e.debug_menu()->current() == 15);
    press(65000, 64000);
    CHECK(e.debug_joy_calib_step() == 3);
    press(32000, 33000);
    CHECK(e.debug_joy_calib_step() == 0);
    CHECK(!e.debug_joy_on());   // RECALIBRATE does not switch on
    {
        std::ifstream f(dir + "/options.cfg", std::ios::binary);
        const std::string s((std::istreambuf_iterator<char>(f)), {});
        CHECK(s.find("joystick = 0 100 200 65000 64000 32000 33000\r\n") != std::string::npos);   // Textmodus 0x4437f0
    }
    // USE JOYSTICK with calibration: on without new calibration, second click off
    click(300, 110);
    CHECK(e.debug_joy_on() && e.debug_joy_calib_step() == 0);
    click(300, 110);
    CHECK(!e.debug_joy_on());
    // ESC while waiting for the button: abort with 0xdc, no new line
    click(300, 134);
    CHECK(e.debug_joy_calib_step() == 1);
    sfa::engine::InputEvent esc; esc.scancode = 41;
    e.key_event(esc, true); run(100);
    CHECK(e.debug_joy_calib_step() == 0 && e.debug_menu()->notice() == 0xdc && e.debug_menu()->notice_green());
}

TEST("Quirk 0x434548: button 8 with direct binding 0x10b consumes its event 0x21c, button 1 with 0x100 does not (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    CHECK(e.debug_player() != nullptr);
    CHECK(e.keys().bind(0, "0x21c"));   // zoom in on the event of button 8 (ascii table)
    CHECK(e.keys().bind(0, "0x211"));   // and on button 1
    CHECK(e.keys().bind(7, "0x10b"));   // slide up on button 8 (direct table)
    CHECK(e.keys().bind(8, "0x100"));   // slide down on button 1 (direct table)
    auto press = [&](uint32_t bits) {
        sfa::engine::JoyState j; j.present = true; j.buttons = bits;
        e.joystick(j); run(200);
        e.joystick(sfa::engine::JoyState{.present = true}); run(200);
    };
    const float fov = e.debug_view_fov();
    press(0x80);   // button 8 (raw), joy_bits → 0x800
    CHECK(e.debug_view_fov() == fov);          // consumed: zoom in does not run
    press(0x1);
    CHECK(e.debug_view_fov() < fov);           // button 1: on into the ascii table
    const float fov2 = e.debug_view_fov();
    e.keys().unbind(7);
    press(0x80);   // button 8 (raw), joy_bits → 0x800
    CHECK(e.debug_view_fov() < fov2);          // without direct binding not consumed
}

TEST("Warp flash 0x53f280/0x53f490: entry on disappearing, one frame per 67 ms, removed after warp15 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);
    e.key(57); run(2000);
    CHECK(e.debug_warp_flash_count() == 0);
    e.debug_cmd("con warp Huron");
    uint32_t born = 0;
    for (int i = 0; i < 2000 && e.debug_warp_flash_count() == 0; ++i) { e.update(t); born = t; t += 20; }
    CHECK(e.debug_warp_flash_count() == 1);
    if (e.debug_warp_flash_count() != 1) return;
    CHECK(e.ships()[size_t(e.player())].hidden);   // 0x53faf0: hidden at the same time
    CHECK(e.debug_warp_flash_frame(0) == 0);      // creation after the advance in the same tick
    // first advance: 1 step (last = −1); after that (now − last)·15/1000 integer, last only for steps > 0
    // index 0 stays the first flash; the entry flash (0x53fbc0, after 1000 ms) lies behind it in the target system
    const std::string from = e.debug_warp_flash_system(0);
    auto first = [&] { return e.debug_warp_flash_count() > 0 && e.debug_warp_flash_system(0) == from; };
    std::vector<std::pair<uint32_t, int>> seen;
    for (int i = 0; i < 200 && first(); ++i) {
        e.update(t);
        if (first() && (seen.empty() || seen.back().second != e.debug_warp_flash_frame(0))) seen.push_back({t, e.debug_warp_flash_frame(0)});
        t += 20;
    }
    CHECK(!first());
    CHECK(seen.size() == 14);
    if (seen.size() != 14) return;
    CHECK(seen[0].first == born + 20 && seen[0].second == 1);
    for (size_t k = 1; k < seen.size(); ++k) {
        CHECK(seen[k].second == int(k) + 1);
        CHECK(seen[k].first - seen[k - 1].first == 80);   // first multiple of the 20 ms tick with Δ·15/1000 ≥ 1
    }
}

TEST("Ship sound slot +0x1b8 (0x53f390) and entry flash 0x53fbc0 → 0x53f280(ship, 1) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    std::vector<std::string> names;
    auto step = [&] { e.update(t); t += 20; for (auto& p : e.take_sounds()) names.push_back(p.name); };
    for (int i = 0; i < 15; ++i) step();
    e.key(44); for (int i = 0; i < 25; ++i) step();
    e.key(57); for (int i = 0; i < 100; ++i) step();
    const std::string ch = "warp" + std::to_string(e.player());
    const std::string from = e.ships()[size_t(e.player())].system;
    CHECK(e.sound_cut_count(ch) == 0);
    e.debug_cmd("con warp Huron");
    auto played = [&](const char* n) { return std::find(names.begin(), names.end(), ch + ":" + n) != names.end(); };
    for (int i = 0; i < 2000 && !played("warpent1"); ++i) step();
    CHECK(played("warpent1") && e.sound_cut_count(ch) == 1);   // a new sound first ends the (empty) slot
    for (int i = 0; i < 2000 && !played("warpexp"); ++i) step();
    CHECK(played("warpexp") && e.sound_cut_count(ch) == 2);    // warpexp ends warpent1 (cross check: before, 0 cuts)
    CHECK(e.debug_warp_flash_count() == 1 && e.debug_warp_flash_system(0) == from);
    for (int i = 0; i < 2000 && !played("warpdown"); ++i) step();
    CHECK(played("warpdown") && e.sound_cut_count(ch) == 4);   // 0x53f36e on entry, then warpdown
    const auto& me = e.ships()[size_t(e.player())];
    bool arrive = false;
    for (size_t k = 0; k < e.debug_warp_flash_count(); ++k) {
        if (e.debug_warp_flash_system(k) != me.system || me.system == from) continue;
        const auto p = e.debug_warp_flash_pos(k);
        arrive = p[0] == me.warp_final[0] && p[1] == me.warp_final[1] && p[2] == double(sfa::game::warp_in_start_z(float(me.warp_final[2])));
    }
    CHECK(arrive);   // at the start position 400000 before the end position, not at the end position itself
}

TEST("Phaser colour in disable mode: default +0x141 = RGB555 (8, 8, 31) from 0x510546, choice by +0x137 & 8 (0x46f883) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    const std::array<uint8_t, 3> blue{65, 65, 255}, red{255, 0, 0};
    CHECK(EngineOps::beam_color(e, "red", true) == blue);    // PhaserColor applies in normal mode only
    CHECK(EngineOps::beam_color(e, "", true) == blue);
    CHECK(EngineOps::beam_color(e, "red", false) == red);    // cross check: without disabling the colour of the .SHP stays
    const std::array<uint8_t, 3> gold{246, 197, 49};         // default +0x140 = (30, 24, 6) (0x510534): without value or unreadable (0x51a158)
    CHECK(EngineOps::beam_color(e, "", false) == gold);
    CHECK(EngineOps::beam_color(e, "lila", false) == gold);
}

TEST("Crosshairs Direct3D 0x577a70: every dot = RGB565 blend with hi colour 0x0fc1 (gdb), raw value 0 transparent (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    for (int i = 0; i < 600 && e.logbook_camera() >= 0; ++i) run(100);   // docaptainslog scene: outside camera until the end (0x525680)
    CHECK(e.logbook_camera() < 0);
    run(800);                                                              // Aufblende 0x432f8d (700 ms)
    for (int i = 0; i < 7 && e.debug_camera_mode() != 0; ++i) e.trigger_action(160);   // 0x52d180: on until mode 0 (bridge, render_cockpit)
    CHECK(e.debug_chase_mode() == 0);
    e.debug_starfield() = {};   // twinkling and dust change every frame
    p->combat.aim_phaser = false;
    const auto a = e.frame();
    p->combat.aim_phaser = true;
    const auto b = e.frame();
    CHECK(a.width == b.width && a.height == b.height);
    if (a.width != b.width || a.height != b.height) return;
    const auto ch = sfa::formats::read_pcx(sfa::formats::read_file("gamefiles/cd1-data/GFX/CROSHAIR.PCX"));
    const int x0 = (554 - ch.width) / 2, y0 = (192 - ch.height) / 2;   // 3D area of the bridge 554 × 192 (test_data), Wine picture (255, 74)
    int changed = 0, wrong = 0, mixed = 0;
    for (int y = 0; y < a.height; ++y)
        for (int x = 0; x < a.width; ++x) {
            const uint8_t* pa = &a.data[(size_t(y) * size_t(a.width) + size_t(x)) * 4];
            const uint8_t* pb = &b.data[(size_t(y) * size_t(b.width) + size_t(x)) * 4];
            const int cx = x - x0, cy = y - y0;
            const int v = cx >= 0 && cy >= 0 && cx < ch.width && cy < ch.height ? ch.pixels[size_t(cy) * size_t(ch.width) + size_t(cx)] : 0;
            uint8_t want[4] = {pa[0], pa[1], pa[2], pa[3]};
            if (v) { sfa::render::blend_rgb565(want, 0x0fc1, v); ++mixed; }
            if (pa[0] != pb[0] || pa[1] != pb[1] || pa[2] != pb[2]) ++changed;
            if (want[0] != pb[0] || want[1] != pb[1] || want[2] != pb[2]) ++wrong;
        }
    CHECK(mixed == 683);                       // CROSHAIR.PCX: 683 dots ≠ 0
    CHECK(changed > 300 && changed <= 683);
    CHECK(wrong == 0);
}

TEST("Crosshairs and tiles 0x579c90: clear only the tiles of the shifted note, the rest adds up (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    for (int i = 0; i < 600 && e.logbook_camera() >= 0; ++i) run(100);
    run(800);
    for (int i = 0; i < 7 && e.debug_camera_mode() != 0; ++i) e.trigger_action(160);
    e.debug_starfield() = {};   // twinkling and dust change every frame
    p->combat.aim_phaser = false;
    const auto a = e.frame();
    p->combat.aim_phaser = true;
    sfa::formats::Rgba c;
    for (int i = 0; i < 8; ++i) c = e.frame();   // same state, only the crosshairs accumulate
    const auto ch = sfa::formats::read_pcx(sfa::formats::read_file("gamefiles/cd1-data/GFX/CROSHAIR.PCX"));
    const int x0 = (554 - ch.width) / 2, y0 = (192 - ch.height) / 2;   // window position (255, 74); area at (44, 42) (test_data)
    int once = 0, more = 0, wrong = 0;
    for (int cy = 0; cy < ch.height; ++cy)
        for (int cx = 0; cx < ch.width; ++cx) {
            const int v = ch.pixels[size_t(cy) * size_t(ch.width) + size_t(cx)];
            if (!v) continue;
            const int wx = x0 + cx, wy = y0 + cy, tx = (wx - 44) / 16, ty = (wy - 42) / 16;
            const uint8_t* pa = &a.data[(size_t(wy) * 640 + size_t(wx)) * 4];
            const uint8_t* pc = &c.data[(size_t(wy) * 640 + size_t(wx)) * 4];
            uint8_t want[4] = {pa[0], pa[1], pa[2], pa[3]};
            sfa::render::blend_rgb565(want, 0x0fc1, v);
            const bool overlay = tx >= x0 / 16 && tx <= (x0 + ch.width) / 16 && ty >= y0 / 16 && ty <= (y0 + ch.height) / 16;   // tile (15, 4)
            if (overlay) { ++once; if (want[0] != pc[0] || want[1] != pc[1] || want[2] != pc[2]) ++wrong; }
            else if (pc[1] > want[1]) ++more;
        }
    CHECK(once > 0);
    CHECK(wrong == 0);
    CHECK(more > 50);                            // 2026-11-29: 97; the rest lies in tiles that the station (model bounds ± 1) clears every frame
}

TEST("Console is on shift+F12 (code 0x188 free in the original bindings), ^ stays a game key") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    sfa::engine::InputEvent f12; f12.scancode = 69;
    e.key_event(f12, true); e.key_event(f12, false);
    CHECK(!e.console_open());            // F12 alone: action 157 of the original
    f12.shift = true;
    e.key_event(f12, true); e.key_event(f12, false);
    CHECK(e.console_open());
    e.key_event(f12, true); e.key_event(f12, false);
    CHECK(!e.console_open());
    e.key(53);                           // ^ or `: no longer opens the console
    CHECK(!e.console_open());
}

TEST("Player death 0x5260d0 → 0x526960: [0x603c9c] = 1 (0x526133 edx = 1, 0x526a7e), other ships leave it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    const int me = EngineOps::player(e);
    CHECK(me >= 0 && e.debug_death_state() == 0);
    if (me < 0) return;
    int other = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (int(i) != me && e.ships()[i].combat.alive) { other = int(i); break; }
    CHECK(other >= 0);
    if (other < 0) return;
    EngineOps::destroy(e, other);
    run(1600);
    CHECK(e.debug_death_state() == 0);   // 0x52696f: the player ship only
    EngineOps::destroy(e, me);
    CHECK(e.debug_death_state() == 0);   // 0x526020 sets the dying phase only
    for (int k = 0; k < 80 && e.debug_death_state() == 0; ++k) run(20);
    CHECK(e.debug_death_state() == 1);   // 0x5260d0 after 1500 ms (+0x1d8) and one further tick
    // 0x526960: in the same tick the outside camera is the player (M02 removes the space afterwards by simstop)
    CHECK(EngineOps::player(e) != me && EngineOps::player(e) >= 0 && e.ships()[size_t(EngineOps::player(e))].camera);
}

TEST("Player death with an open view 0x526104: station and navigation close, death one tick later, film message postpones it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    for (int mode = 0; mode < 3; ++mode) {   // 0 engineering, 1 navigation, 2 film message
        Engine e("gamefiles/cd1-data");
        e.start("m02x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 10) e.update(t); };
        run(300); e.key(44); run(500); e.key(57); run(2000);
        const int me = EngineOps::player(e);
        CHECK(me >= 0);
        if (me < 0) return;
        EngineOps::open_view(e, mode);
        CHECK(EngineOps::view_open(e));
        EngineOps::destroy(e, me);
        const auto combat = [&]() -> const auto& { return EngineOps::ships(e)[size_t(me)].combat; };
        for (int k = 0; k < 300 && !combat().death_waiting && e.debug_death_state() == 0; ++k) run(10);
        CHECK(combat().death_waiting);                    // 0x526121
        CHECK(e.debug_death_state() == 0);         // return before 0x526133
        CHECK(!combat().handle_gone);
        if (mode == 2) {
            CHECK(EngineOps::view_open(e));        // the wait loop 0x40b7cd does not read [0x5d0780]
            run(500);
            CHECK(e.debug_death_state() == 0);
            EngineOps::end_film_view(e);
        }
        CHECK(!EngineOps::view_open(e));           // 0x53d660 → 0x53d640
        int ms = 0;
        for (; ms < 200 && e.debug_death_state() == 0; ms += 10) run(10);
        CHECK(e.debug_death_state() == 1 && ms <= 60);   // next ship tick (0x51ed73); M02 removes the space afterwards by simstop
    }
}

TEST("Player death 0x526960: outside camera becomes player and view, position player + 3 · radius per axis, view to the wreck (gdb 2026-11-29, M01; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); click_option(e, 0); run(1500); e.key(44); run(25000);   // after the camera flight of the mission start
    const int me = EngineOps::player(e);
    CHECK(me >= 0);
    if (me < 0) return;
    int cam = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (e.ships()[i].camera) { cam = int(i); break; }
    CHECK(cam >= 0);   // M01 has the outside camera already (gdb: [0x61a9f8] set, 0x5104e0 skipped)
    if (cam < 0) return;
    auto& me_sh = EngineOps::ships(e)[size_t(me)];
    CHECK(std::fabs(me_sh.radius - 60.13581) < 1e-3);   // ship+0x3b0 of the USS Banting
    // position at death in the ramming run. the camera turns from its previous orientation (0x57d4a0); that was not recorded in the run
    me_sh.flight.pos = {30000, 30000, 29574.5664};
    const size_t n = e.ships().size();
    EngineOps::ships(e)[size_t(cam)].system.clear();   // a newly created camera has no system; 0x536ff0 takes over that of the player
    EngineOps::player_death_camera(e, me);
    CHECK(e.debug_death_state() == 1);
    CHECK(EngineOps::player(e) == cam);
    CHECK(e.ships().size() == n);
    const auto& c = e.ships()[size_t(cam)];
    const double want[3] = {30180.4082, 30180.4082, 29754.9746};
    for (size_t k = 0; k < 3; ++k) CHECK(std::fabs(c.flight.pos[k] - want[k]) < 2e-3);
    const double rot[9] = {-0.70711, -0.40825, -0.57735, 0, 0.81650, -0.57735, 0.70711, -0.40825, -0.57735};
    for (size_t k = 0; k < 9; ++k) CHECK(std::fabs(c.flight.rot[k] - rot[k]) < 1e-4);
    CHECK(c.system == e.ships()[size_t(me)].system);
    e.debug_starfield() = {};
    EngineOps::pointer(e).clear();   // the pointer stays visible in the original (photos), here only removed from the comparison
    const auto img = e.frame();
    e.debug_starfield() = {};
    const auto want_img = EngineOps::render_camera_view(e, cam);   // full screen of the camera, no cockpit, no ship name
    // the message box at the top stays (as in the photos of the original): compared from line 40
    CHECK(img.width == 640 && img.height == 480 && want_img.data.size() == img.data.size());
    CHECK(std::equal(img.data.begin() + 40 * 640 * 4, img.data.end(), want_img.data.begin() + 40 * 640 * 4));
    run(2000);   // gdb: position and rotation stay equal until the 160th ship tick (about 2 s)
    for (size_t k = 0; k < 3; ++k) CHECK(std::fabs(c.flight.pos[k] - want[k]) < 2e-3);
    for (size_t k = 0; k < 9; ++k) CHECK(std::fabs(c.flight.rot[k] - rot[k]) < 1e-4);
    // cross check K53 (0x526960/0x5257b0 → 0x5228a0 → 0x51ed10 → 0x4c7d50): an active camerafollow plan of the outside camera keeps running
    {
        Engine e2("gamefiles/cd1-data");
        e2.start("m01x.int");
        uint32_t t2 = 0;
        auto run2 = [&](uint32_t ms) { for (uint32_t end = t2 + ms; t2 < end; t2 += 20) e2.update(t2); };
        run2(300); e2.key(44); click_option(e2, 0); run2(1500); e2.key(44); run2(500);
        const int p2 = EngineOps::player(e2);
        int cam2 = -1;
        for (size_t i = 0; i < e2.ships().size(); ++i) if (e2.ships()[i].camera) { cam2 = int(i); break; }
        CHECK(p2 >= 0 && cam2 >= 0);
        if (p2 >= 0 && cam2 >= 0) {
            EngineOps::player_death_camera(e2, p2);
            const auto p0 = e2.ships()[size_t(cam2)].flight.pos;
            run2(200);
            const auto p1 = e2.ships()[size_t(cam2)].flight.pos;
            CHECK(p1[0] != p0[0] || p1[1] != p0[1] || p1[2] != p0[2]);
        }
    }
}

TEST("Mission restart: simstop removes the space (0x4432e0 → 0x5279a0), simstart sets [0x603c9c] = 0 (0x4433b0 → 0x526b40, 0x526c78) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); click_option(e, 0); run(1500); e.key(44); run(5000);   // briefing with ship choice, skip film
    const int me = EngineOps::player(e);
    CHECK(me >= 0 && !e.ships().empty());
    if (me < 0) return;
    EngineOps::destroy(e, me);
    run(1600);
    CHECK(e.debug_death_state() == 1);
    auto* s = EngineOps::script0(e);
    CHECK(EngineOps::op(e, *s, 0x8112));   // simstop: player 0 (0x5257b0(0)), all objects free (0x5133c0)
    CHECK(e.ships().empty());
    CHECK(EngineOps::player(e) == -1);
    CHECK(e.debug_death_state() == 1);     // simstop leaves [0x603c9c]
    CHECK(EngineOps::op(e, *s, 0x8112));   // second simstop: [0x5c3ec8] == 0, nothing (0x4432e7)
    CHECK(EngineOps::op(e, *s, 0x8111));   // simstart
    CHECK(e.debug_death_state() == 0);
    CHECK(EngineOps::load_ship(e, "USS Grissom") == 0);   // new mission starts at handle 0
}

TEST("simstop cuts off speech (0x4432e0 → 0x40a310/0x40c310 → 0x530230) and empties the message queue (0x40a870) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); click_option(e, 0); run(1500); e.key(44); run(5000);   // briefing with ship choice, skip film
    CHECK(EngineOps::player(e) >= 0);
    if (!EngineOps::speech(e, "m01ca000")) SKIP("Voice sound cannot be played");
    EngineOps::queue_msg(e, "Test", "first");
    EngineOps::queue_msg(e, "Test", "second");
    CHECK(!e.debug_speech_free());
    CHECK(e.queued_messages() >= 2);
    const uint32_t c0 = e.voice_cuts();
    CHECK(EngineOps::op(e, *EngineOps::script0(e), 0x8112));   // simstop
    CHECK(e.voice_cuts() == c0 + 1);
    CHECK(e.debug_speech_free());
    CHECK(e.queued_messages() == 0);
    run(2000);
    CHECK(count(e, "message (Test)") == 0);                   // nothing from the old mission is spoken any more
}

TEST("simstop empties info lines (0x4166d0) and closes the music (0x453e20); clearhandlers empties the info lines only (0x41d140 → 0x4166d0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); click_option(e, 0); run(1500); e.key(44); run(5000);
    CHECK(EngineOps::player(e) >= 0);
    // clearhandlers: info lines gone, ship handlers stay
    EngineOps::add_info(e, "Brady", "Heckschilde repariert.");
    CHECK(EngineOps::info_lines(e) > 0);
    const size_t deaths = EngineOps::death_handler_count(e);
    CHECK(deaths > 0);
    CHECK(EngineOps::op(e, *EngineOps::script0(e), 0x80ff));   // clearhandlers
    CHECK(EngineOps::info_lines(e) == 0);
    CHECK(EngineOps::death_handler_count(e) == deaths);
    // simstop: info lines gone, music closed
    EngineOps::add_info(e, "Brady", "Heckschilde repariert.");
    CHECK(EngineOps::info_lines(e) > 0);
    CHECK(EngineOps::op(e, *EngineOps::script0(e), 0x8112));   // simstop
    CHECK(EngineOps::info_lines(e) == 0);
    CHECK(e.music().group() == -1);
    CHECK(!e.music().playing());
}

TEST("Main menu sets default.mdf on entry (0x44bf4b), startrek.mdf on leaving (0x44c1fb), then mousedefault of the script (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    EngineOps::pointer(e) = "fullscrn.mdf";   // standing region pointer from flight (mouse over the screen at death)
    run(400); e.key(44); run(400);
    CHECK(count(e, "mainmenu(set 2)") == 1);
    CHECK(EngineOps::pointer(e) == "default.mdf");
    e.mouse_move(520, 273); e.mouse_button(520, 273, true, 1); e.mouse_button(520, 273, false, 1);   // WEITER
    run(800);
    // 0x44c1fb sets startrek.mdf; right after that the story script calls mousedefault (default.mou, picture startrek.pcx, hot spot 16/2).
    // runtime proof 2026-12-10: 1 s after CONTINUE the entry 16/2 is active in the original (0x600f70 = 2)
    CHECK(EngineOps::pointer(e) == "default.mou@16,2");
}

TEST("Mission restart in the flow: player destroyed → debriefing → ground menu → CONTINUE → mission 1 starts without remains of the old one (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto weiter = [&] {                                     // ground menu: CONTINUE spawns M01X, briefing, skip film
        e.mouse_move(520, 273); e.mouse_button(520, 273, true, 1); e.mouse_button(520, 273, false, 1);
        run(800); e.key(44); click_option(e, 0); run(1500); e.key(44); run(5000);
    };
    run(400); e.key(44); run(400);
    CHECK(count(e, "mainmenu(set 2)") == 1);
    weiter();
    const size_t n = e.ships().size();
    const int me = EngineOps::player(e);
    CHECK(n > 0 && me >= 0);
    if (me < 0) return;
    for (int i = 0; i < 3; ++i) e.trigger_action(160);     // F2: outside view, camera mode 3
    CHECK(e.debug_chase_mode() == 3);
    EngineOps::destroy(e, me);                              // as ramming the station: player ship lost
    run(4000);                                              // death state, then M01X calls the debriefing
    CHECK(count(e, "doDeBriefing") >= 1);
    CHECK(e.ships().empty());                               // simstop in doDeBriefing removes the space (0x5279a0)
    for (int i = 0; i < 6 && count(e, "mainmenu(set 2)") < 2; ++i) { e.key(44); click_option(e, 0); run(3000); }
    CHECK(count(e, "mainmenu(set 2)") == 2);                // back in the ground menu
    weiter();
    CHECK(e.ships().size() == n);                           // the same lineup as the first time, no old ships
    const int me2 = EngineOps::player(e);
    CHECK(me2 >= 0 && me2 < int(n));
    if (me2 < 0) return;
    CHECK(e.ships()[size_t(me2)].combat.alive);
    CHECK(e.debug_death_state() == 0);                      // simstart (0x526c78)
    CHECK(e.debug_chase_mode() == 0);                       // cockpit: simstop detaches the view (0x5257b0(0)) and deletes the outside camera
    CHECK(e.debug_camera_mode() == 3);                      // simstop does not write [0x5cd774] (only 0x52d180/0x52d2d5)
    for (const auto& sh : e.ships()) CHECK(sh.camera || sh.combat.alive);   // no debris of the old mission
}

TEST("Death explosion 0x5268ce: area damage maximum power/10, radius maximum power/15, the ship itself excluded (mine MIN2, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);   // briefing up to the space
    const int me = EngineOps::player(e);
    CHECK(me >= 0);
    if (me < 0) return;
    e.debug_cmd("con warp s1222");   // minefield (mission objective \"destroy all mines in system S1222\")
    for (int i = 0; i < 400 && e.debug_warp_running(); ++i) run(100);
    run(2000);
    for (int i = 0; i < 20 && e.dialog_active(); ++i) { e.key(44); run(300); }   // the arrival dialog halts the game (0x40b6b0), otherwise the dying phase too
    CHECK(!e.dialog_active());
    auto& ships = EngineOps::ships(e);
    std::vector<int> mines;
    for (size_t i = 0; i < ships.size(); ++i) if (ships[i].def.id == "MIN2" && ships[i].combat.alive) mines.push_back(int(i));
    CHECK(mines.size() >= 2);
    if (mines.size() < 2) return;
    CHECK(!ships[size_t(mines[0])].power.gens.empty() && ships[size_t(mines[0])].power.gens[0].max == 6000);   // MIN2.SHP "Main Power:6000"
    std::vector<std::array<int, 4>> notes;
    e.debug_record_damage_notices(&notes);
    auto place = [&](int m, double d) {
        auto& p = ships[size_t(me)];
        auto& o = ships[size_t(m)];
        o.system = p.system;
        o.flight.pos = {p.flight.pos[0], p.flight.pos[1], p.flight.pos[2] + d};
    };
    // radius 6000 · 1/15 = 400 plus ship radius: at 2000 out of range, at 200 hit
    auto run_sim = [&](uint32_t ms) {   // M01X dialogs (e.g. Ok2Go after M01CO002) halt the dying phase (0x40b6b0)
        for (uint32_t got = 0; got < ms; ) {
            if (e.dialog_active()) { e.key(44); t += 20; e.update(t); continue; }
            t += 20; e.update(t); got += 20;
        }
    };
    place(mines[0], 2000.0);
    EngineOps::destroy(e, mines[0]);
    run_sim(1600);   // Sterbephase 0x526020 → 0x5260d0
    bool hit_far = false;
    for (const auto& n : notes) if (n[0] == me) hit_far = true;
    CHECK(!hit_far);
    notes.clear();
    place(mines[1], 200.0);
    EngineOps::destroy(e, mines[1]);
    for (const auto& n : notes) CHECK(n[0] != me);   // before the 1500 ms have passed no explosion yet
    run_sim(1600);
    bool hit = false;
    for (const auto& n : notes) {
        CHECK(n[0] != mines[1]);   // arg. 9: the ship itself is excluded
        if (n[0] == me) { hit = true; CHECK(n[2] == 3); CHECK(n[3] == mines[1]); }   // weapon kind 3, attacker = mine
    }
    CHECK(hit);
    e.debug_record_damage_notices(nullptr);
}

TEST("Radar section 0x521e40: mean of the resource healths, unknown names count too (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);   // briefing up to the space
    const int me = EngineOps::player(e);
    CHECK(me >= 0);
    if (me < 0) return;
    auto& s = EngineOps::ships(e)[size_t(me)];
    const int a = s.power.find("Hull"), b = s.power.find("Shields");
    CHECK(a >= 0 && b >= 0);
    if (a < 0 || b < 0) return;
    s.power.res[size_t(a)].health = 0.5f;
    s.power.res[size_t(b)].health = 0.25f;
    CHECK(std::abs(EngineOps::section_health(e, me, "Hull") - 0.5) < 1e-6);
    CHECK(std::abs(EngineOps::section_health(e, me, "Hull,Shields") - 0.375) < 1e-6);
    CHECK(std::abs(EngineOps::section_health(e, me, "Hull,gibtsnicht") - 0.25) < 1e-6);   // 0x51ad40: every name counts, without a hit 0
}

TEST("Target mode 0x501920/0x501ed0 without target: sphere 7000 around the own position, intersection with the view direction (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    p->combat.target = -1;
    CHECK(e.debug_request_alert(0)); run(1500);
    CHECK(!p->combat.phaser_banks.empty() && !p->combat.photon_banks.empty());
    if (p->combat.phaser_banks.empty() || p->combat.photon_banks.empty()) return;
    p->combat.aim_phaser = p->combat.aim_photon = true;
    for (auto* b : {&p->combat.phaser_banks[0], &p->combat.photon_banks[0]}) { b->dir = {0, 0, 1}; b->arc = 1.0; }
    // expected: w = bank − position (node +0xbc float), t = w·F, d² = |w|² − t², point = position + F·(√(7000² − d²) + t)
    auto expect = [&](const sfa::game::Bank& bank) {
        const auto& f = p->flight;
        const sfa::game::Vec3 pos{double(float(f.pos[0])), double(float(f.pos[1])), double(float(f.pos[2]))}, F{f.rot[2], f.rot[5], f.rot[8]};
        const auto s0 = sfa::game::bank_world_start(f, bank);
        double w[3], tt = 0, ww = 0;
        for (int k = 0; k < 3; ++k) { w[k] = s0[size_t(k)] - pos[size_t(k)]; tt += w[k] * F[size_t(k)]; ww += w[k] * w[k]; }
        const double u = std::sqrt(7000.0 * 7000.0 - (ww - tt * tt)) + tt;
        sfa::game::Vec3 d{pos[0] + F[0] * u - s0[0], pos[1] + F[1] * u - s0[1], pos[2] + F[2] * u - s0[2]};
        const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (auto& c : d) c = double(float(c / l));
        return d;
    };
    auto& beams = sfa::engine::EngineOps::beams(e);
    const size_t n0 = beams.size();
    const auto pe = expect(p->combat.phaser_banks[0]);
    e.debug_fire(false);
    CHECK(beams.size() == n0 + 1);
    if (beams.size() == n0 + 1) {
        CHECK(beams.back().bank == 0);
        for (size_t k = 0; k < 3; ++k) CHECK(std::fabs(beams.back().dir[k] - pe[k]) < 1e-6);
    }
    auto& torps = sfa::engine::EngineOps::torpedoes(e);
    const size_t m0 = torps.size();
    const auto te = expect(p->combat.photon_banks[0]);
    e.debug_fire(true);
    CHECK(torps.size() == m0 + 1);
    if (torps.size() == m0 + 1) for (size_t k = 0; k < 3; ++k) CHECK(std::fabs(torps.back().dir[k] - te[k]) < 1e-6);
    CHECK(p->combat.photon_banks[0].lead_ms == 0);   // counter 0 without target → lifetime 0 to 0x525f10
}

TEST("Player shot 0x502490 without target: first ready bank, fire along the bank direction (0x501740/0x5017c0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    p->combat.target = -1;
    CHECK(e.debug_request_alert(0)); run(1500);
    CHECK(p->combat.phaser_banks.size() >= 2 && !p->combat.photon_banks.empty());
    if (p->combat.phaser_banks.size() < 2 || p->combat.photon_banks.empty()) return;
    // bank 0 and tube 0 slanted with a narrow arc: straight ahead is not in the arc, the original fires along the bank all the same
    const double r = std::sqrt(0.5);
    for (auto* b : {&p->combat.phaser_banks[0], &p->combat.photon_banks[0]}) { b->dir = {r, 0, r}; b->arc = 0.1; }
    auto& beams = sfa::engine::EngineOps::beams(e);
    const size_t n0 = beams.size();
    e.debug_fire(false);
    CHECK(beams.size() == n0 + 1);
    if (beams.size() == n0 + 1) {
        const auto& b = beams.back();
        const auto d = sfa::game::bank_world_dir(p->flight, p->combat.phaser_banks[0]);
        CHECK(b.bank == 0);
        CHECK(std::fabs(b.dir[0] - d[0]) < 1e-9 && std::fabs(b.dir[2] - d[2]) < 1e-9);
    }
    auto& torps = sfa::engine::EngineOps::torpedoes(e);
    const size_t m0 = torps.size();
    e.debug_fire(true);
    CHECK(torps.size() == m0 + 1);
    if (torps.size() == m0 + 1) {
        const auto d = sfa::game::bank_world_dir(p->flight, p->combat.photon_banks[0]);
        CHECK(std::fabs(torps.back().dir[0] - d[0]) < 1e-9 && std::fabs(torps.back().dir[2] - d[2]) < 1e-9);
    }
}

TEST("Player shot 0x502490 at a ship: sub target 0x5014d0 steers bank and point, otherwise attack point; a foreign sub target has no effect; arc error → blind fire (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    using sfa::game::Vec3;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    CHECK(e.debug_request_alert(0)); run(1500);
    const int pi = e.player();
    std::vector<int> others;
    for (int i = 0; i < int(e.debug_ship_count()); ++i)
        if (i != pi && !e.debug_ship(i)->def.id.empty() && e.debug_ship(i)->system == p->system && e.debug_ship(i)->combat.alive) others.push_back(i);
    CHECK(!others.empty());
    if (others.empty()) return;
    const int q = others[0];
    auto* o = e.debug_ship(q);
    // target resting 3 radii in front of the player (lead = straight line), player decloaked (0x4f39b0)
    const auto& f = p->flight;
    const double dist = 3.0 * o->radius;
    o->flight.pos = {f.pos[0] + f.rot[2] * dist, f.pos[1] + f.rot[5] * dist, f.pos[2] + f.rot[8] * dist};
    o->flight.vel = {0, 0, 0};
    for (auto& h : o->hist_pos) h = o->flight.pos;
    for (auto& h : o->hist_rot) h = o->flight.rot;
    p->flight.vel = {0, 0, 0};   // the torpedo lead counts in the own velocity (0x4fb9fb)
    p->cloak |= 0x10;
    p->combat.target = q;
    EngineOps::use_handlers(e).clear();   // M02 forbids the shot at this ship by use handler
    auto unit = [](Vec3 v) { const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); return Vec3{v[0] / l, v[1] / l, v[2] / l}; };
    auto dot = [](const Vec3& x, const Vec3& y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    const Vec3 ap = EngineOps::attack_point_world(e, q, f.pos);
    // sub target with the point whose direction deviates most from that of the attack point
    sfa::engine::ShipInst::SubTarget best{};
    double best_cos = 2.0;
    for (int r = 0; r < int(o->power.res.size()); ++r) {
        p->subtarget = {1, r, q};
        for (const auto& pt : EngineOps::subtarget_points(e, pi, q)) {
            const double c = dot(unit({pt[0] - f.pos[0], pt[1] - f.pos[1], pt[2] - f.pos[2]}), unit({ap[0] - f.pos[0], ap[1] - f.pos[1], ap[2] - f.pos[2]}));
            if (c < best_cos) { best_cos = c; best = p->subtarget; }
        }
    }
    CHECK(best.type == 1 && best_cos < std::cos(0.15));   // otherwise the test distinguishes nothing
    if (best.type != 1) return;
    auto& beams = EngineOps::beams(e);
    using BeamT = std::decay_t<decltype(beams.front())>;
    auto shoot = [&](const sfa::engine::ShipInst::SubTarget& st) {
        p->subtarget = st;
        for (auto& b : p->combat.phaser_banks) b.ready_ms = 0;
        p->combat.phaser_lock_until = 0;
        const size_t n0 = beams.size();
        e.debug_fire(false);
        CHECK(beams.size() == n0 + 1);
        return beams.size() == n0 + 1 ? beams.back() : BeamT{};
    };
    // closer to which point? (spread 0x4f5850 at most (1 − accuracy) · 0.05)
    auto toward = [&](const BeamT& b, const Vec3& pt) { return dot(b.dir, unit({pt[0] - b.start[0], pt[1] - b.start[1], pt[2] - b.start[2]})); };
    p->subtarget = best;
    const auto pts = EngineOps::subtarget_points(e, pi, q);
    std::vector<bool> online(p->combat.phaser_banks.size(), true);
    for (auto& b : p->combat.phaser_banks) b.ready_ms = 0;
    const auto ba = sfa::game::pick_bank_centered(p->combat.phaser_banks, f, pts, double(e.debug_now()), true);
    CHECK(ba.bank >= 0);
    if (ba.bank < 0) return;
    const Vec3 sp = pts[size_t(ba.point)];
    const auto b1 = shoot(best);
    CHECK(b1.bank == ba.bank);
    CHECK(toward(b1, sp) > toward(b1, ap));
    // cross check: without sub target and with a sub target of another ship (0x4f9440 compares pointers) to the attack point
    const auto b2 = shoot({});
    CHECK(toward(b2, ap) > toward(b2, sp));
    auto foreign = best; foreign.owner = pi;   // same resource number, other ship
    const auto b3 = shoot(foreign);
    CHECK(toward(b3, ap) > toward(b3, sp));
    // destroyed sub target (0x5014c0, bit 0x400) → attack point
    o->power.res[size_t(best.idx)].dflags |= 0x400;
    const auto b4 = shoot(best);
    CHECK(toward(b4, ap) > toward(b4, sp));
    o->power.res[size_t(best.idx)].dflags &= ~0x400;
    // photon likewise: the sub target steers the torpedo
    auto& torps = EngineOps::torpedoes(e);
    auto torp = [&](const sfa::engine::ShipInst::SubTarget& st) {
        p->subtarget = st;
        for (auto& b : p->combat.photon_banks) b.ready_ms = 0;
        p->combat.photon_lock_until = 0;
        const size_t m0 = torps.size();
        e.debug_fire(true);
        CHECK(torps.size() == m0 + 1);
        return torps.size() == m0 + 1 ? torps.back().dir : Vec3{0, 0, 0};
    };
    const auto tb = sfa::game::pick_bank_centered(p->combat.photon_banks, f, pts, double(e.debug_now()), true);
    CHECK(tb.bank >= 0);
    if (tb.bank >= 0) {
        const Vec3 tp = pts[size_t(tb.point)];
        const Vec3 from = sfa::game::bank_world_start(f, p->combat.photon_banks[size_t(tb.bank)]);
        auto tow = [&](const Vec3& d, const Vec3& pt) { return dot(d, unit({pt[0] - from[0], pt[1] - from[1], pt[2] - from[2]})); };
        const Vec3 d1 = torp(best);
        CHECK(tow(d1, tp) > tow(d1, ap));
        const Vec3 d2 = torp({});
        CHECK(tow(d2, ap) > tow(d2, tp));
    }
    // arc error: no bank covers the point → blind fire 0x501740 along the first ready bank
    for (auto& b : p->combat.phaser_banks) { b.arc = 0.0001; b.ready_ms = 0; }
    const int first = sfa::game::first_ready_bank(p->combat.phaser_banks, double(e.debug_now()), true, online);
    CHECK(first >= 0);
    if (first < 0) return;
    const auto bd = sfa::game::bank_world_dir(f, p->combat.phaser_banks[size_t(first)]);
    const auto b5 = shoot(best);
    CHECK(b5.bank == first);
    CHECK(std::fabs(b5.dir[0] - bd[0]) < 1e-9 && std::fabs(b5.dir[1] - bd[1]) < 1e-9 && std::fabs(b5.dir[2] - bd[2]) < 1e-9);
}

TEST("Cutting off sound 0x53ec60 → 0x530230 → 0x530ea0 (0x530ecc status 1) → 0x53f060 → 0x53ec90 → 0x4093e0 → 0x409450: callback at once (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    EngineOps::cut_speech(e); run(100);   // end the start radio message beforehand after an aborted log
    EngineOps::keep_media_events(e);
    EngineOps::media_events(e).clear();
    EngineOps::media_after(e, "lang", 5000);
    run(100);
    CHECK(EngineOps::media_events(e).empty());
    EngineOps::cut_speech(e);
    run(40);
    bool lang = false;
    for (const auto& n : EngineOps::media_events(e)) lang |= n == "lang";
    CHECK(lang);
}

TEST("Alert display 0x52049b–0x5204c6: red 0x20000 → graphic 0, yellow 0x40000 → 1, green 0x80000 → 2, without flag −1 (not drawn) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const bool was = p->alert_set; const int lvl = p->alert;
    p->alert_set = false; p->alert = 2;
    const auto none = e.frame();
    p->alert_set = true;
    const auto green = e.frame();
    p->alert_set = was; p->alert = lvl;
    CHECK(none.data != green.data);   // without flag no green
}

TEST("Planet proximity 0x52c550: no special case after repositioning (crash on a jump into the zone too, 0x52c60a), outside camera excluded (0x52c57c) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const auto* sy = e.debug_system(p->system);
    CHECK(sy != nullptr);
    if (!sy) return;
    const sfa::data::Body* pl = nullptr;
    for (const auto& b : sy->bodies) if ((b.kind == sfa::data::BodyKind::Planet || b.kind == sfa::data::BodyKind::Sun) && e.debug_body_radius(b) > 0) { pl = &b; break; }
    CHECK(pl != nullptr);
    if (!pl) return;
    const double r = e.debug_body_radius(*pl);
    p->camera = true;                                         // as outside camera: no check
    e.debug_set_player_pos(double(pl->pos[0]), double(pl->pos[1]), double(pl->pos[2]) - r); run(100);
    CHECK(count(e, "Ran into planet/sun") == 0);
    CHECK(e.debug_player() && e.debug_player()->combat.alive);
    e.debug_player()->camera = false;                         // as ship: a jump into the middle of the crash radius counts at once
    run(100);
    CHECK(count(e, "Ran into planet/sun") == 1);
}

TEST("warp2 0x421700 → 0x540880: script warp of a non player runs the sequence 0x53f790; in the shown system WarpIn and setwarpcomplete, otherwise end position without approach (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int me = e.player();
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(me >= 0 && h >= 0 && h != me);
    if (me < 0 || h < 0) return;
    const std::string home = EngineOps::view_system(e);
    EngineOps::ships(e)[size_t(h)].system = home;
    sc::Script* s = EngineOps::script0(e);
    auto warp2 = [&](const char* sys, int planet) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string(sys)); s->push(sc::Cell::integer(uint32_t(planet)));
        CHECK(EngineOps::op(e, *s, 0x8149));
    };
    // invalid arguments: abort through 0x429720 (0x5bbe60, 0x5bbe3c), no sequence
    s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string("gibtsnicht")); s->push(sc::Cell::integer(1));
    CHECK_THROWS(EngineOps::op(e, *s, 0x8149), sc::ScriptError);
    s->push(sc::Cell::integer(999)); s->push(s->new_string(home.c_str())); s->push(sc::Cell::integer(1));
    CHECK_THROWS(EngineOps::op(e, *s, 0x8149), sc::ScriptError);
    CHECK(EngineOps::warp_phase_of(e, h) == 0);
    EngineOps::ships(e)[size_t(me)].warp_name = "s1222";   // s00PreWarp (M01X) checks the warp target of SCH003, not that of the warping ship
    // shown system: TurnToClear at once (0x53f841, without the 750 ms timer), the player stays free
    const int complete0 = count("in warp complete callback");
    auto& ships = EngineOps::ships(e);
    int cam = -1;
    for (size_t i = 0; i < ships.size(); ++i) if (ships[i].camera) cam = int(i);
    CHECK(cam >= 0);
    if (cam < 0) return;
    ships[size_t(cam)].cam_follow.on = true;   // outside camera with follow plan (as after camerafollow)
    ships[size_t(cam)].cam_follow.target = me;
    ships[size_t(cam)].ai_action = "camerafollow";
    warp2(home.c_str(), 1);
    CHECK(EngineOps::warp_phase_of(e, h) >= 2);
    CHECK(EngineOps::warp_phase_of(e, me) == 0);
    CHECK(!EngineOps::keys_locked(e));
    for (int i = 0; i < 1000 && EngineOps::warp_phase_of(e, h) != 0; ++i) run(20);
    CHECK(EngineOps::warp_phase_of(e, h) == 0);
    CHECK(count("in warp complete callback") == complete0 + 1);   // 0x540059: setwarpcomplete with the ship handle
    CHECK(!ships[size_t(cam)].cam_follow.on);   // 0x540090: 0x486ff0(outside camera, \"off\") on the warp of a non player too
    CHECK(EngineOps::view_system(e) == home);
    // other system: end position +0x490 without WarpIn and without setwarpcomplete (0x53ffbe, no network game 0x463cd0)
    ships[size_t(cam)].cam_follow.on = true;   // cross check: without callback 0x540010 the follow plan stays
    warp2("s1222", 1);
    for (int i = 0; i < 1000 && EngineOps::warp_phase_of(e, h) != 0; ++i) run(20);
    const auto& sh = EngineOps::ships(e)[size_t(h)];
    CHECK(sh.system == "s1222");
    CHECK(EngineOps::view_system(e) == home);
    CHECK(count("in warp complete callback") == complete0 + 1);
    CHECK(ships[size_t(cam)].cam_follow.on);
    CHECK(sh.flight.pos == sh.warp_final);
}

TEST("getshipreseff 0x432780 / shipgetreseffect 0x432950: ftol(0x510930 · 100), messages, return −1 or 0, without a ship shipgetreseffect aborts (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(h)];
    const int r = sh.power.find("Sensors");
    CHECK(r >= 0);
    if (r < 0) return;
    sc::Script* s = EngineOps::script0(e);
    auto ask = [&](uint16_t op, int handle, const char* name) {
        s->push(sc::Cell::integer(uint32_t(handle))); s->push(s->new_string(name));
        CHECK(EngineOps::op(e, *s, op));
        return int32_t(s->pop().v);
    };
    const uint16_t get = 0x8118, gef = 0x813d;
    const int want = int(sfa::game::power_efficiency(sh.power, r) * 100.0);
    CHECK(ask(get, int(sfa::engine::to_handle(h)), "sensors") == want);
    CHECK(ask(gef, int(sfa::engine::to_handle(h)), "SENSORS") == want);
    sh.power.res[size_t(r)].health = 0.37f;
    const int want2 = int(sfa::game::power_efficiency(sh.power, r) * 100.0);
    CHECK(want2 <= 37);
    CHECK(ask(get, int(sfa::engine::to_handle(h)), "Sensors") == want2);
    CHECK(ask(get, int(sfa::engine::to_handle(h)), "gibtsnicht") == -1);
    CHECK(count("interpretGetShipResEff: no such resource gibtsnicht") == 1);
    CHECK(ask(gef, int(sfa::engine::to_handle(h)), "gibtsnicht") == 0);
    CHECK(count("interpretGetResEfEff: invalid resource gibtsnicht") == 1);
    CHECK(ask(get, 999, "Sensors") == -1);
    CHECK(count("Ship not valid passed to getShipResEff.") == 1);
    s->push(sc::Cell::integer(999)); s->push(s->new_string("Sensors"));
    CHECK_THROWS(EngineOps::op(e, *s, gef), sc::ScriptError);   // 0x420b97 through 0x429720: abort
}

TEST("shipsetnumphotons 0x416a30 / shipgetnumphotons2 0x416af0 / shipgetnumphotons 0x416b70: stock +0x182 and initial stock +0x184 as int16 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto count = [&](const std::string& x) { int n = 0; for (const auto& l : e.log()) if (l.find(x) != std::string::npos) ++n; return n; };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(h >= 0);
    if (h < 0) return;
    sc::Script* s = EngineOps::script0(e);
    auto get = [&](uint16_t op, int handle) { s->push(sc::Cell::integer(uint32_t(handle))); CHECK(EngineOps::op(e, *s, op)); return int32_t(s->pop().v); };
    auto set = [&](int handle, int32_t c) { s->push(sc::Cell::integer(uint32_t(handle))); s->push(sc::Cell::integer(uint32_t(c))); CHECK(EngineOps::op(e, *s, 0x8155)); };
    const int start = get(0x8160, int(sfa::engine::to_handle(h)));
    CHECK(start == EngineOps::ships(e)[size_t(h)].def.num_torpedoes);
    CHECK(get(0x8156, int(sfa::engine::to_handle(h))) == start);
    set(int(sfa::engine::to_handle(h)), 7);
    CHECK(get(0x8156, int(sfa::engine::to_handle(h))) == 7);
    CHECK(get(0x8160, int(sfa::engine::to_handle(h))) == start);       // +0x184 stays
    set(int(sfa::engine::to_handle(h)), -3);                            // no limit (0x416ac4)
    CHECK(get(0x8156, int(sfa::engine::to_handle(h))) == -3);
    set(int(sfa::engine::to_handle(h)), 0x10005);                       // WORD
    CHECK(get(0x8156, int(sfa::engine::to_handle(h))) == 5);
    set(999, 4);
    CHECK(count("Error unknown ship passed to shipsetnumphotons") == 1);
    CHECK(get(0x8156, 999) == 0);
}

TEST("Engineering viewer: a line click flies to the part animation ent_com and plays it (0x467120, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(2));
    run(100);
    // the choice happens only in state 7 after flight and animation (0x40d33e): click and wait per line.
    int cx = 0, cy = 0;
    std::set<int> seen;
    for (int i = 0; i < 24 && e.debug_eng_sel() != "comm"; ++i) {
        cx = i % 2 ? 441 + 5 : 324 + 5; cy = 246 + 14 * (i / 2) + 5;
        e.debug_eng_click(cx, cy);
        for (int k = 0; k < 200 && (k < 2 || e.debug_eng_view().state != 7); ++k) { run(40); seen.insert(e.debug_eng_view().state); }
    }
    CHECK(e.debug_eng_sel() == "comm");
    CHECK(seen.count(4) && seen.count(1));   // flight to the animation, playing
    // the same line once more: 7 → 2 (backwards to frame 0) → 3; the camera is in the first frame already, angle < 1e−6 → 0
    // (0x467c6c) → 9 → 1 → 8 → 7, without flight.
    e.debug_eng_click(cx, cy);
    bool cleared = false;
    seen.clear();
    const char* shot = std::getenv("SFA_SHOT_DIR");   // visual check: frames during the rewind and the animation
    for (int k = 0; k < 120; ++k) {
        run(40);
        seen.insert(e.debug_eng_view().state);
        cleared = cleared || e.debug_eng_sel().empty();   // states 2/3 release the selection (0x40d392)
        if (shot && k % 15 == 0) {
            const auto png = sfa::formats::write_png(e.frame());
            std::ofstream(std::string(shot) + "/eng_view_" + std::to_string(k) + ".png", std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        }
    }
    CHECK(seen.count(2) && seen.count(3) && !seen.count(4) && seen.count(1) && e.debug_eng_view().state == 7);
    CHECK(e.debug_eng_view().anim.own_pos && e.debug_eng_view().anim.res >= 0);
    CHECK(cleared && e.debug_eng_sel() == "comm");
}

TEST("Alert sound by key (a, r/y/g) and helm station: the engine passes redalrt1/yelalrt1 on as bridge sound (0x52b42f → 0x5280e0, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data"); e.start("m01x.int"); uint32_t t = 0;
    std::vector<std::string> sounds;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) { e.update(t); for (auto& sp : e.take_sounds()) if (sp.name.rfind("bridge:", 0) == 0) sounds.push_back(sp.name); } };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    auto press = [&](int sc, int kc) { sfa::engine::InputEvent in; in.scancode = sc; in.keycode = kc; e.key_event(in, true); run(60); e.key_event(in, false); };
    auto tap = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); run(500); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(5000);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    sounds.clear();
    auto alert = [&] { return e.ships()[size_t(e.player())].alert; };
    press(4, 'a'); run(300); press(21, 'r'); run(500);      // action 44 → sub menu, 'r' → 114
    CHECK(alert() == 0 && sounds.size() == 1 && sounds.back() == "bridge:redalrt1.sfx");
    press(4, 'a'); run(300); press(29, 'y'); run(500);      // German layout: scancode 29 = 'y' → 113
    CHECK(alert() == 1 && sounds.size() == 2 && sounds.back() == "bridge:yelalrt1.sfx");
    press(4, 'a'); run(300); press(10, 'g'); run(500);      // green: no sound, the bridge sound ends (counter)
    CHECK(alert() == 2 && sounds.size() == 2);
    CHECK(e.debug_open_station(3)); run(500);
    tap(470, 258);                                          // Steuerstation Rot (kRed 455,252)
    CHECK(alert() == 0 && sounds.size() == 3 && sounds.back() == "bridge:redalrt1.sfx");
    tap(470, 278);                                          // yellow (kYellow 455,272)
    CHECK(alert() == 1 && sounds.size() == 4 && sounds.back() == "bridge:yelalrt1.sfx");
}

TEST("Zone colours in the engineering viewer: recolouring only every > 3000 ms in state 3/6/7 (0x4671b1–0x4671e4, 0x466ce0, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    CHECK(e.debug_open_station(2));
    run(100);
    const auto& v = e.debug_eng_view();
    CHECK(!v.tint.empty() && v.state == 3);
    const auto rows = v.tint.size();
    // damage the first line of the list: the colour stays until the next recolouring
    auto* p = e.debug_ship(e.player());
    size_t k = rows;
    for (size_t i = 0; i < rows && k == rows; ++i) if (v.tint[i] == 0) k = i;
    CHECK(k < rows);
    const uint32_t t0 = v.tint_t;
    // all resources to 0.3 (red after 0x53d6a0); the list is the lines of eng_rows
    for (auto& r : p->power.res) r.health = 0.3f;
    run(40);
    CHECK(v.tint[k] == 0);   // within 3000 ms: unchanged
    while (t <= t0 + 3000) run(20);
    run(40);
    CHECK(v.tint[k] == 2 && v.tint_t > t0);
}

TEST("Object handles 0x4301ae/0x42fbe0: (index+1)|0xC0000000, without bit 0x40000000 no object") {
    using sfa::engine::to_handle; using sfa::engine::from_handle;
    CHECK(to_handle(0) == 0xC0000001u && to_handle(14) == 0xC000000Fu && to_handle(-1) == 0u);
    CHECK(from_handle(0xC0000001u) == 0 && from_handle(0x40000005u) == 4);
    CHECK(from_handle(0) == -1 && from_handle(1) == -1 && from_handle(0xffffffffu) == int(0x3fffffff) - 1);
}

TEST("Start view: flag 0x80 (options.cfg fullscreen) chooses Fullview instead of SelectScreen (0x519d80); action 24 sets/clears it and writes options.cfg (0x4385a3) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_fullview_test").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto cfg = [&] { std::ifstream f(dir + "/options.cfg", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
    uint32_t t = 0;
    auto mission = [&](Engine& e) {                          // M01 into the flight (skip ship choice, log)
        e.set_save_dir(dir);
        e.start("m01x.int");
        t = 0;
        auto run = [&e, &t](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };   // t outside: run survives mission()
        run(400);
        e.key(44); run(300); click_option(e, 0);
        run(1500);
        e.key(44); run(200);
        e.key(44); run(200);
        return run;
    };
    {   // cross check: without flag SelectScreen of the .SHP applies (Mainview)
        Engine e("gamefiles/cd1-data");
        auto run = mission(e);
        CHECK(e.debug_active_screen() == "mainview");
        CHECK(!(e.options().flags & 0x80));
        e.key(60); run(100);                                 // F3 = action 24
        CHECK(e.debug_active_screen() == "fullview");
        CHECK(e.options().flags & 0x80);
        CHECK(cfg().find("fullscreen = 1") != std::string::npos);
    }
    {   // new start with this options.cfg: Fullview from the beginning
        Engine e("gamefiles/cd1-data");
        auto run = mission(e);
        CHECK(e.debug_active_screen() == "fullview");
        e.key(60); run(100);
        CHECK(e.debug_active_screen() == "mainview");
        CHECK(!(e.options().flags & 0x80));
        CHECK(cfg().find("fullscreen = 0") != std::string::npos);
    }
    fs::remove_all(dir);
}

TEST("Beam light at the start (beam+0x28, 0x46eac1–0x46ead8): exists in the shot tick, cleared in the first tick with age > 0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    uint32_t t = 0;
    e.start("m02x.int");
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    e.debug_request_alert(0); run(1500);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    p->combat.target = -1;
    p->combat.aim_phaser = true;
    e.update(t += 10);                                   // run ends 20 ms before t: after that every step advances exactly one flight tick
    e.debug_fire(false);
    auto& bs = sfa::engine::EngineOps::beams(e);
    CHECK(bs.size() == 1);
    if (bs.empty()) return;
    CHECK(bs[0].start_light && bs[0].age == 0);
    e.update(t += 50);                                   // first frame: age becomes > 0, light still stays
    CHECK(!bs.empty() && bs[0].start_light && bs[0].age > 0);
    e.update(t += 50);                                   // second frame: age > 0 on entry → cleared
    CHECK(!bs.empty() && !bs[0].start_light);
}

TEST("Hit light 0x411de0 on hull hits (0x46f17c): 0.075 − 0.00375 per tick, counter 0..7, off at strength 0 (gdb: 0.075 → 0.07125) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    {
        Engine e("gamefiles/cd1-data");
        uint32_t t = 0;
        e.start("m02x.int");
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(300); e.key(44); run(500); e.key(57); run(2000);
        auto* p = e.debug_player();
        CHECK(p != nullptr);
        if (!p) return;
        int k = -1;
        for (size_t i = 0; i < e.debug_ship_count(); ++i) {
            auto* s = e.debug_ship(int(i));
            if (s != p && s->system == p->system && s->combat.alive && !s->hidden) { k = int(i); break; }
        }
        CHECK(k >= 0);
        if (k < 0) return;
        e.debug_request_alert(0); run(1500);
        auto* s = e.debug_ship(k);
        const auto& f = p->flight;
        for (int a = 0; a < 3; ++a) s->flight.pos[size_t(a)] = f.pos[size_t(a)] + f.rot[size_t(2 + 3 * a)] * 1000;
        s->flight.vel = {0, 0, 0};
        const int sh = s->power.find("Shields");
        if (sh >= 0) s->power.res[size_t(sh)].online = false;   // force a hull hit
        p->combat.target = -1;
        p->combat.aim_phaser = true;
        auto& hl = sfa::engine::EngineOps::hit_lights(e);
        e.debug_fire(false);
        for (int i = 0; i < 10 && hl.empty(); ++i) e.update(t += 50);   // only until the hit tick: the hit makes M02 fail (simstop)
        CHECK(hl.size() == 1);
        if (hl.empty()) return;
        CHECK(hl[0].ship == k);
        CHECK(hl[0].strength == 0.075f + -0.00375f);             // creation and first decay tick in the same tick (gdb)
        CHECK(hl[0].counter == 1);
        CHECK(std::fabs(hl[0].local[2]) > 1.0f);                 // hit point in ship space, not the ship centre
        CHECK(hl[0].size == 0.25f && hl[0].type == 2 && hl[0].set == 0 && hl[0].anim.frame == 1);   // 0x46f1ab; gdb: frame 1 at the first drawing
    }
    {
        Engine e("gamefiles/cd1-data");
        auto& hl = sfa::engine::EngineOps::hit_lights(e);
        hl.push_back(sfa::engine::EngineOps::hit_light());
        int life = 0;
        std::vector<int> counters;
        while (hl[0].strength > 0 && life < 40) { sfa::engine::EngineOps::step_hit_lights(e); ++life; counters.push_back(hl[0].counter); }
        CHECK(life == 20 || life == 21);                          // 0.075 / 0.00375 = 20 ticks (float)
        for (int i = 0; i < 5; ++i) sfa::engine::EngineOps::step_hit_lights(e);
        CHECK(hl.size() == 1 && hl[0].strength == 0.0f);          // 0x4120a0: without picture the object is never removed, the light is off
        CHECK(counters.size() >= 9 && counters[6] == 7 && counters[7] == 0 && counters[8] == 1);   // counter 0..7 rotating
    }
}

TEST("Explosion light of the torpedoes (0x411de0): hull hit 0x52dc23 in ship space 0.04 · distance before the hit, end of life 0x52eda2 in world position (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int me = e.player();
    int owner = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (int(i) != me) { owner = int(i); break; }
    CHECK(owner >= 0);
    if (owner < 0) return;
    e.debug_ship(owner)->system = p->system;
    p->ai_goto.on = false; p->flight.vel = {0, 0, 0}; p->flight.target_vel = {0, 0, 0};
    if (const int sh = p->power.find("Shields"); sh >= 0) p->power.res[size_t(sh)].online = false;   // Rumpftreffer
    auto& hl = sfa::engine::EngineOps::hit_lights(e);
    hl.clear();
    const auto pos = p->flight.pos;
    e.debug_add_torpedo(owner, {pos[0], pos[1] + 200, pos[2]}, {0, -10, 0});
    for (int i = 0; i < 80 && e.debug_torpedo_count() > 0; ++i) run(20);
    CHECK(e.debug_torpedo_count() == 0);
    CHECK(hl.size() == 1);
    if (hl.size() != 1) return;
    CHECK(hl[0].ship == me);
    CHECK(hl[0].size == 0.5f && hl[0].type == 0);   // 0x52dc23
    // world position of the light: above the hull on the trajectory (x, z as the ship), below the start point
    const auto& r = p->flight.rot;
    double w[3];
    for (size_t i = 0; i < 3; ++i) w[i] = r[3 * i] * double(hl[0].local[0]) + r[3 * i + 1] * double(hl[0].local[1]) + r[3 * i + 2] * double(hl[0].local[2]);
    CHECK(std::fabs(w[0]) < 0.01 && std::fabs(w[2]) < 0.01);
    CHECK(w[1] > 0 && w[1] < 200);
    // cross check for the reset: 0.04 · 10 = 0.4 above the hull hit (beam along −y against the model)
    {
        const auto& v = *p;
        const std::array<float, 3> o{float(w[0] + 0), float(w[1] + 50), float(w[2])};
        std::array<float, 3> ol{}, dl{};
        for (size_t j = 0; j < 3; ++j) { ol[j] = float(r[j] * double(o[0]) + r[3 + j] * double(o[1]) + r[6 + j] * double(o[2])); dl[j] = float(-r[3 + j]); }
        const auto h = sfa::game::ray_hit_polys(v.model, ol, dl);
        CHECK(h.poly >= 0);
        if (h.poly >= 0) CHECK(std::fabs((h.t - 50.0) - 0.4) < 0.01);   // light 0.4 before the hull
    }
    // end of life without hit: light without ship at the torpedo position
    hl.clear();
    e.debug_add_torpedo(owner, {pos[0] + 5000, pos[1] + 5000, pos[2]}, {0, 0, 0});
    sfa::engine::EngineOps::torpedoes(e).back().life = 1;
    run(60);
    CHECK(hl.size() == 1);
    if (hl.size() == 1) {
        CHECK(hl[0].ship == -1);
        CHECK(hl[0].size == 0.5f && hl[0].type == 0);   // 0x52eda2
        CHECK(std::fabs(double(hl[0].local[0]) - (pos[0] + 5000)) < 0.01);
    }
}

TEST("Explosion light at the end of the dying phase (0x51f3e2): small explosions at random points of the parts (0x51f27c), one light at the ship at 1500 ms, decayed once in the same frame (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    const int me = e.player();
    int k = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { k = int(i); break; }
    CHECK(k >= 0);
    if (k < 0) return;
    auto& hl = sfa::engine::EngineOps::hit_lights(e);
    hl.clear();
    sfa::engine::EngineOps::destroy_ship(e, k);
    const uint32_t t0 = t;
    // small explosions 0x51f27c before it: note the random state per frame, check new lights against the replayed draws
    const auto& m = e.debug_ship(k)->model;
    const float scale = float(e.debug_ship(k)->def.scale);   // 0x514dc1: one factor (+0x3a8) for all axes
    CHECK(scale != 0.f && scale != 1.f);
    auto big = [&] { for (auto& l : hl) if (l.local[0] == 0.f && l.local[1] == 0.f && l.local[2] == 0.f && l.strength == 0.075f + -0.00375f) return true; return false; };
    int small = 0;
    while (!big() && t < t0 + 5000) {
        uint32_t r = sfa::engine::EngineOps::script_rand(e);
        auto rnd = [&r] { r = r * 0x41C64E6Du + 0x3039u; return int((r & 0x7fff0000u) >> 16); };
        const uint64_t serial = hl.empty() ? 0 : hl.front().light_serial;
        const bool was_empty = hl.empty();
        run(20);
        if (big() || hl.empty() || (!was_empty && hl.front().light_serial == serial)) continue;
        ++small;
        CHECK(rnd() & 1);   // 0x51f29e: even draw → no explosion
        const size_t parts = m.part_point_base.size() - 1;
        size_t part = 0;
        do part = size_t(rnd()) % parts; while (m.part_point_base[part + 1] == m.part_point_base[part]);
        const size_t pt = m.part_point_base[part] + size_t(rnd()) % (m.part_point_base[part + 1] - m.part_point_base[part]);
        CHECK(hl.front().ship == k);
        CHECK(hl.front().local == m.points[pt]);
        for (size_t a = 0; a < 3; ++a) CHECK(hl.front().part_local[a] == m.uv_points[pt][a] * scale);
        CHECK(hl.front().type == 0 && hl.front().set == rnd() % 2);   // 0x411e3c: draw for the frame set after the point
        const float sz = hl.front().size * 1500 / 4 - 0.5f * 1500 / 4;   // 4 · time / 1500 + 0.5 (0x51f350)
        CHECK(sz >= 250 && sz < 1500 && std::fabs(sz / 50 - std::round(sz / 50)) < 0.01f);
    }
    CHECK(small >= 1);
    while (hl.size() > 1) hl.pop_back();   // only the large light (inserted at the front)
    CHECK(hl.size() == 1);
    if (hl.size() != 1) return;
    CHECK(hl[0].ship == k);
    CHECK(hl[0].local[0] == 0.f && hl[0].local[1] == 0.f && hl[0].local[2] == 0.f);
    CHECK(hl[0].strength == 0.075f + -0.00375f);
    CHECK(t - t0 >= 1480 && t - t0 <= 1560);   // +0x1d8 = 1500 ms
    CHECK(hl[0].size == 10.f && hl[0].type == 1 && hl[0].set >= 0 && hl[0].set < 2);
    e.debug_ship(k)->flight.pos[0] += 7;       // 0x412130: when the ship is removed the explosion stays at the world position
    const auto at = e.debug_ship(k)->flight.pos;
    const size_t serial = hl[0].light_serial;
    for (int i = 0; i < 4 && !hl.empty() && hl[0].ship >= 0; ++i) run(50);
    CHECK(!hl.empty());
    if (hl.empty()) return;
    const auto& b = hl.back();
    CHECK(b.light_serial == serial && b.ship == -1);
    for (size_t i = 0; i < 3; ++i) CHECK(std::fabs(double(b.local[i]) - at[i]) < 100);
    CHECK(!e.debug_ship(k)->combat.dying);
    const int frames = sfa::engine::EngineOps::explosion_table(e)[1][size_t(b.set)].frames;
    CHECK(frames == 28 || frames == 24);
    for (int i = 0; i < 40 && !hl.empty(); ++i) run(50);   // 20 frames per second: over after 1.4 s
    CHECK(hl.empty());
}

TEST("Explosion in the engine (0x411de0, 0x412060): one random draw per call, phaser colour 0xde, picture in the space view, end with the last frame (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/GFX/EXPLOS/EXPLOS.CFG")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    e.debug_starfield() = {};
    auto& hl = Ops::hit_lights(e);
    hl.clear();
    uint32_t r = Ops::script_rand(e);
    auto rnd = [&r] { r = r * 0x41C64E6Du + 0x3039u; return int((r & 0x7fff0000u) >> 16); };
    std::array<float, 3> at{};
    for (size_t i = 0; i < 3; ++i) at[i] = float(p->flight.pos[i] + 600 * p->flight.rot[3 * i + 2]);
    const auto before = Ops::render_space(e);
    Ops::add_hit_light(e, -1, at, 2.5f, sfa::game::kExplosionPhaser);
    rnd();                                                            // with only one frame set too (gdb)
    CHECK(Ops::script_rand(e) == r);
    CHECK(hl.size() == 1 && hl[0].set == 0);
    Ops::add_hit_light(e, -1, at, 2.5f, sfa::game::kExplosionFire2);
    CHECK(hl.size() == 2 && hl[0].set == rnd() % 2 && Ops::script_rand(e) == r);
    {   // 0x412130: on removal the position in the part counts, rotated and shifted by the ship node only
        const int ship = Ops::player(e);
        const size_t n = hl.size();
        Ops::add_hit_light(e, ship, {10, 20, 30}, 0.5f, sfa::game::kExplosionFire1);
        rnd();
        hl[0].part_local = {1, 2, 3};
        Ops::release_hit_lights(e, ship);
        CHECK(hl[0].ship == -1);
        for (size_t i = 0; i < 3; ++i) {
            const auto& fl = p->flight;
            CHECK(std::fabs(double(hl[0].local[i]) - (fl.pos[i] + fl.rot[3 * i] + 2 * fl.rot[3 * i + 1] + 3 * fl.rot[3 * i + 2])) < 0.01);
        }
        hl.erase(hl.begin());
        CHECK(hl.size() == n);
    }
    CHECK(Ops::hud_index(e, 0, 0, 31) == 0xde);                       // gdb: colour byte of the phaser entry
    auto changed = [&] {
        const auto img = Ops::render_space(e);
        int n = 0;
        for (size_t i = 0; i < img.data.size() && i < before.data.size(); i += 4)
            n += img.data[i] != before.data[i] || img.data[i + 1] != before.data[i + 1] || img.data[i + 2] != before.data[i + 2];
        return n;
    };
    for (auto& l : hl) l.strength = 0;                                // check the picture only, not the light
    const auto blank = [](const sfa::render::SpriteTexture* x) {
        return x && std::all_of(x->texels.begin(), x->texels.end(), [](const auto& q) { return q[3] == 0.f; });
    };
    CHECK(blank(Ops::explosion_texture(e, hl[1])));                   // EXP_0101 is empty
    CHECK((changed() == 0) == blank(Ops::explosion_texture(e, hl[0])));   // EXP_0401 empty, EXP_0201 not
    for (auto& l : hl) l.anim.frame = 6;
    const auto* tex = Ops::explosion_texture(e, hl[0]);
    CHECK(tex && tex->width >= 32 && tex->texels.size() == size_t(tex->width) * size_t(tex->height));
    CHECK(changed() > 300);
    // end: times are set by hand, 0x4120a0 removes only the expired object
    hl[0].anim = {3, int64_t(t)};
    hl[1].anim = {9, -1};
    Ops::step_hit_lights(e);
    CHECK(hl.size() == 1 && hl[0].type == sfa::game::kExplosionFire2);
}

TEST("Galaxy model in the engine (0x5324fb): folder model around the camera, not with option 0x4 or space colour, tiles noted (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    sfa::engine::EngineOps::load_palette_table(e, "color.pal");
    e.debug_sim_start();
    e.debug_starfield() = {};
    sfa::game::Star& s = e.debug_starfield().stars[0];
    s.type = sfa::game::kStarGalaxy;
    s.galaxy = "GA13";
    s.pos = {0.0f, 0.0f, 24.0f};
    sfa::render::Camera cam;
    cam.pos = {30000.0, 30000.0, 30000.0};   // the galaxy follows the camera
    auto lit = [&](bool fewer, bool color, sfa::render::TileUpdate& tiles) {
        sfa::engine::EngineOps::set_galaxy_switches(e, fewer, color);
        sfa::formats::Rgba img;
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 1);   // occurs neither in the picture nor at the dot
        tiles.reset(640, 480);
        sfa::engine::EngineOps::draw_stars(e, img, cam, &tiles);
        int n = 0;
        for (size_t i = 0; i < img.data.size(); i += 4) n += img.data[i] != 1 || img.data[i + 1] != 1 || img.data[i + 2] != 1;
        return n;
    };
    sfa::render::TileUpdate tiles;
    // edge length 2 · 2.23378 · 554.256 / 24 = 103.17 pixels: 103 × 103 sample points
    CHECK(lit(false, false, tiles) == 103 * 103);
    CHECK(tiles.scene[size_t(12 * tiles.cols + 17)] == 2 && tiles.scene[size_t(17 * tiles.cols + 22)] == 2 && tiles.scene[0] == 0);
    CHECK(lit(true, false, tiles) == 1);      // only the white dot (0x53296f)
    CHECK(lit(false, true, tiles) == 0);
}

TEST("Celestial bodies: rings and sun without light (+0x50 = 1, 0x535313/0x535423/0x53560d), sun with own brightness 1.0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(500);     // skip the briefing film
    e.key(57); run(2000);    // click the logbook away
    e.debug_cmd("con warp Huron");
    const int me = e.player();
    CHECK(me >= 0);
    if (me < 0) return;
    for (int i = 0; i < 600 && (e.ships()[size_t(me)].system == "s1022" || e.debug_warp_running()); ++i) run(100);
    const auto desc = e.describe_scene({}, e.ships()[size_t(me)], false);
    int rings = 0, suns = 0, planets = 0;
    for (const auto& m : desc.models) {
        if (m.unlit && !m.poly_color.empty() && m.point_light.size() == 32) {   // ring: inside > 0, outside 0
            ++rings;
            int zero = 0;
            for (float v : m.point_light) zero += v == 0.0f;
            CHECK(zero == 16);
        } else if (m.unlit && m.tex) {
            ++suns;
            CHECK(!m.point_light.empty() && std::all_of(m.point_light.begin(), m.point_light.end(), [](float v) { return v == 1.0f; }));
        } else if (!m.unlit && m.tex && m.light_dir && m.point_light.empty()) ++planets;
    }
    CHECK(suns == 1 && rings >= 2 && planets >= 2);
}

TEST("Star field in the engine: simulation start (0x4433b0, 0x537c70) and entry into S1022 (0x536e60 → 0x534de0) as in the gdb extract (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    // order of the list [0x602760]/[0x60276c] in the running original (2026-12-24, entries 55–69)
    const std::vector<std::string> bg{"GAL2", "GAL3", "GAL4", "GAL5", "GAL6", "GAL7", "GAL8", "GAL9", "GA10", "GA11", "GA12", "GA13", "GA14", "GA15", "GAL1"};
    CHECK(sfa::engine::EngineOps::star_backgrounds(e) == bg);
    e.debug_sim_start();
    const auto& f = sfa::engine::EngineOps::starfield(e);
    CHECK(f.twinkle[0] == -8191 && f.twinkle[255] == -4228);
    const int me = sfa::engine::EngineOps::load_ship(e, "Romulan Heavy Cruiser");
    sfa::engine::EngineOps::set_player(e, me);
    CHECK(me >= 0);
    if (me < 0) return;
    sfa::engine::EngineOps::enter_system(e, me, "s1022");
    CHECK(sfa::engine::EngineOps::script_rand(e) == 0xac54eb19u);   // gdb after 0x5375f0 on entry (seed nav_hash(QSS) = 0x5942a)
    uint32_t x;
    std::memcpy(&x, &f.stars[0].pos[0], 4);
    CHECK(x == 0xc141ee02u && f.stars[0].type == 3 && f.stars[3].type == 4);
    int n4 = 0;
    for (const auto& st : f.stars) n4 += st.type == 4;
    CHECK(n4 == 3);
}

TEST("Target loss 0x51e000: hide at draw · effectiveness < 0.05, back after the pause, player and space colour only (only with game data)") {
    using sfa::engine::EngineOps;
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int p = EngineOps::player(e);
    CHECK(p >= 0);
    if (p < 0) return;
    auto& ships = EngineOps::ships(e);
    auto& me = ships[size_t(p)];
    int other = -1;
    for (int i = 0; i < int(ships.size()); ++i) if (i != p && !ships[size_t(i)].deleted && !ships[size_t(i)].def.id.empty()) { other = i; break; }
    CHECK(other >= 0 && me.power.find("sensors") >= 0);
    if (other < 0) return;
    auto& seed = EngineOps::script_rand(e);
    auto next = [](uint32_t x) { return x * 0x41C64E6Du + 0x3039u; };
    uint32_t inv = 0x41C64E6Du;                                   // inverse mod 2^32
    for (int i = 0; i < 5; ++i) inv *= 2u - 0x41C64E6Du * inv;
    auto seed_for = [&](uint32_t after) { return (after - 0x3039u) * inv; };   // next draw = after >> 16 & 0x7fff
    CHECK(next(seed_for(0x12340000u)) == 0x12340000u);
    me.combat.target = other;
    EngineOps::set_subtarget(e, p, 1, 0);
    // cross check without space colour: nothing, no draw
    EngineOps::set_galaxy_switches(e, false, false);
    seed = seed_for(0);
    EngineOps::target_loss(e, p);
    CHECK(seed == seed_for(0) && me.combat.target == other && !EngineOps::target_hidden(e));
    EngineOps::set_galaxy_switches(e, false, true);
    // cross check: large draw (0x7fff) at effectiveness > 0.1 → stays
    seed = seed_for(0x7fff0000u);
    EngineOps::target_loss(e, p);
    CHECK(seed == 0x7fff0000u && me.combat.target == other && !EngineOps::target_hidden(e));
    // not the player ship: nothing
    seed = seed_for(0);
    EngineOps::target_loss(e, other);
    CHECK(seed == seed_for(0) && !EngineOps::target_hidden(e));
    // draw 0 → hide; pause = clock + 500 + second draw · 500/32767
    seed = seed_for(0);
    EngineOps::now(e) = 10000;
    {
        uint32_t want2 = next(0);                                  // the second draw follows from the first
        const int r2 = int((want2 & 0x7fff0000u) >> 16);
        EngineOps::target_loss(e, p);
        CHECK(EngineOps::target_hidden(e));
        CHECK(me.combat.target == -1 && me.hidden_target == other);
        CHECK(me.subtarget.type == 0 && me.hidden_subtarget.type == 1 && me.hidden_subtarget.owner == other);
        CHECK(EngineOps::target_hide_until(e) == uint32_t(r2 * 500 / 0x7fff) + 10000u + 500u);
    }
    const uint32_t until = EngineOps::target_hide_until(e);
    // pause running: nothing, no draw
    EngineOps::now(e) = until;
    const uint32_t s_wait = seed;
    EngineOps::target_loss(e, p);
    CHECK(seed == s_wait && EngineOps::target_hidden(e) && me.combat.target == -1);
    // pause over: one draw, target and sub target back, [0x603ac0] = 500 + draw · 1000/32767
    EngineOps::now(e) = until + 1;
    const int r3 = int((next(seed) & 0x7fff0000u) >> 16);
    EngineOps::target_loss(e, p);
    CHECK(!EngineOps::target_hidden(e) && me.combat.target == other && me.hidden_target == -1);
    CHECK(me.subtarget.type == 1 && me.subtarget.owner == other && me.hidden_subtarget.type == 0);
    CHECK(EngineOps::target_hide_until(e) == uint32_t(r3 * 1000 / 0x7fff + 500));
    // hide again, then a new target during the pause → is hidden at once, pause stays
    seed = seed_for(0);
    EngineOps::now(e) = 20000;
    EngineOps::target_loss(e, p);
    const uint32_t until2 = EngineOps::target_hide_until(e);
    CHECK(EngineOps::target_hidden(e) && me.hidden_target == other);
    me.combat.target = p;   // any newly chosen target
    const uint32_t s_new = seed;
    EngineOps::target_loss(e, p);
    CHECK(seed == s_new && me.combat.target == -1 && me.hidden_target == p && EngineOps::target_hide_until(e) == until2);
}

TEST("Debris 0x52a340/0x468720: detaching starts the flights, they fly and expire after their lifetime (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    if (!p) SKIP("no player");
    auto& pw = p->power;
    int b = -1;   // first part off the main body with a surface
    for (size_t i = 0; i < pw.res.size() && b < 0; ++i)
        if (!p->res_areas[i].empty() && !sfa::game::blowup_hits_main_body(p->res_areas[i], p->model)) b = int(i);
    if (b < 0) SKIP("no detachable part");
    const bool png = std::getenv("SFA_TEST_PNG") != nullptr;
    if (png) { e.key(59); run(40); }   // visual check in the outside view (F2)
    pw.res[size_t(b)].dflags |= sfa::game::kResBlowupPending;
    p->combat.blowup_deferred = true;
    CHECK(e.debug_debris().empty());
    run(60);
    const auto& d = e.debug_debris();
    CHECK(!d.empty());
    if (d.empty()) return;
    int longest = 0;
    for (const auto& x : d) {
        CHECK(x.piece.life_ms >= 1500 - 100 && x.piece.life_ms <= 1500 + int(x.piece.radius * 10) + 1);
        longest = std::max(longest, x.piece.life_ms);
    }
    const auto p0 = d.front().piece.pos;
    run(200);
    CHECK(!e.debug_debris().empty() && e.debug_debris().front().piece.pos != p0);   // flies
    if (png) {
        const auto img = sfa::formats::write_png(e.frame());
        std::ofstream(std::getenv("SFA_TEST_PNG"), std::ios::binary).write(reinterpret_cast<const char*>(img.data()), std::streamsize(img.size()));
    }
    std::fprintf(stderr, "%s: %zu debris pieces, longest lifetime %d ms\n", pw.res[size_t(b)].name.c_str(), d.size(), longest);
    run(uint32_t(longest) + 200);
    CHECK(e.debug_debris().empty());
}

TEST("Explosion sounds 0x411590 → 0x46fd40: sound kind, C rand slot, volume by distance, stereo position, displayed sector only (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    if (!e.debug_player()) SKIP("no player");
    Ops::opts(e).flags |= 0x1000;
    Ops::opts(e).sound_volume = 32767;
    auto& pl = Ops::ships(e)[size_t(Ops::player(e))];
    pl.flight.pos = {0, 0, 0};
    pl.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::string sys = pl.system;
    Ops::view_system(e) = sys;
    e.take_sounds(); e.take_sound_cuts();
    Ops::explosion_sound_slots(e) = {};
    auto next_r = [&] { uint32_t s = Ops::crt_seed(e) * 214013u + 2531011u; return int((s >> 16) & 0x7fff) % 2; };
    // straight ahead, half the maximum distance: (1 − 0.25) · 32767 → 24575, position centred
    int r = next_r();
    Ops::explosion_sound(e, 0, {0, 0, 7500}, sys);
    auto snd = e.take_sounds();
    CHECK(snd.size() == 1);
    if (snd.size() != 1) return;
    CHECK(snd[0].name == "explo" + std::to_string(r) + ":lshull" + std::to_string(r + 1));
    CHECK(std::fabs(snd[0].volume - 24575.f / 32767.f) < 1e-5f && snd[0].pan == 0);
    // second sound of the same kind: the other slot (occupied → next free)
    Ops::explosion_sound(e, 0, {7500, 0, 7500}, sys);   // right front: word −23170 → 42366 → 2929
    snd = e.take_sounds();
    CHECK(snd.size() == 1 && snd[0].name == "explo" + std::to_string(1 - r) + ":lshull" + std::to_string(2 - r) && snd[0].pan == 2929);
    Ops::explosion_sound(e, 2, {-7500, 0, 7500}, sys);   // left front: word 23170 → −2929
    snd = e.take_sounds();
    CHECK(snd.size() == 1 && snd[0].pan == -2929 && snd[0].name.find(":lsshld") != std::string::npos);
    // both slots playing → draw slot is rewound (cut), played again
    e.take_sound_cuts();
    r = next_r();
    Ops::explosion_sound(e, 0, {0, 0, 100}, sys);
    snd = e.take_sounds();
    const auto cuts = e.take_sound_cuts();
    CHECK(snd.size() == 1 && std::find(cuts.begin(), cuts.end(), "explo" + std::to_string(r)) != cuts.end());
    // cross checks: too far (> 15000) and foreign sector → silent, slot stays loaded
    Ops::explosion_sound_slots(e) = {};
    Ops::explosion_sound(e, 6, {0, 0, 15001}, sys);
    CHECK(e.take_sounds().empty());
    Ops::explosion_sound(e, 6, {0, 0, 10}, sys + "x");
    CHECK(e.take_sounds().empty());
    const auto& sl = Ops::explosion_sound_slots(e)[6];
    CHECK(sl[0].loaded && sl[1].loaded && !sl[0].playing && !sl[1].playing);
    // explosion 0x411de0 plays its sound at the end (test aid: sound kind 6 explo21/22, sector empty → not displayed)
    Ops::explosion_sound_slots(e) = {};
    Ops::add_hit_light(e, -1, {0, 0, 10}, 1.f, sfa::game::kExplosionFire1);
    CHECK(e.take_sounds().empty() && Ops::explosion_sound_slots(e)[6][0].loaded != Ops::explosion_sound_slots(e)[6][1].loaded);
    // the end of the sound frees the slot (0x411780)
    Ops::explosion_sound_slots(e) = {};
    Ops::explosion_sound(e, 4, {0, 0, 10}, sys);
    CHECK(e.take_sounds().size() == 1);
    Ops::now(e) += 60000;
    Ops::explosion_sound(e, 4, {0, 0, 10}, sys);
    const auto& s4 = Ops::explosion_sound_slots(e)[4];
    CHECK(int(s4[0].loaded) + int(s4[1].loaded) == 1);
}

TEST("Particle source 0x52a6c0 → 0x470300: a spare part with ParticleStart/Dir creates a switched off source, shipsethidden switches (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    if (!p) SKIP("no player");
    const int h = Ops::load_ship(e, "Federation Shuttle");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& ships = Ops::ships(e);
    ships[size_t(h)].system = e.debug_player()->system;
    const auto& ps = e.debug_particles();
    Ops::blowup_parts(e, h, {1});   // warpl: only ParticleStart → no source (cross check)
    CHECK(ps.emitters.empty());
    Ops::blowup_parts(e, h, {2});   // warpr: ParticleStart and ParticleDir
    CHECK(ps.emitters.size() == 1);
    if (ps.emitters.empty()) return;
    const auto& em = ps.emitters.front();
    CHECK(!em.on && em.ship == h && std::fabs(std::hypot(em.dir[0], em.dir[1], em.dir[2]) - 5) < 1e-3);
    run(1000);
    CHECK(ps.particles.empty());   // off (assumption +0x4c bit 0 = 0)
    Ops::set_hidden(e, h, true);
    run(1000);
    const size_t n = ps.particles.size();
    CHECK(n >= 9 && n <= 11);   // 10 per second
    Ops::set_hidden(e, h, false);
    run(1000);
    CHECK(ps.particles.size() == n);   // no new ones, the old ones live 4 s
    run(3500);
    CHECK(ps.particles.empty());
    Ops::set_hidden(e, h, true);
    Ops::blowup_parts(e, h, {ships[size_t(h)].model.part_parent.size() > 0 ? int(ships[size_t(h)].model.part_parent.size()) - 1 : 0});
    CHECK(ps.emitters.empty());   // spare part detached itself → 0x46ff40
}

TEST("Log camera 0x525680: the root of the camera chain is the camera ship, its torpedoes without lens flare (0x46fcb0, gdb 2026-11-30; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto& ships = EngineOps::ships(e);
    const auto* p = e.debug_player();
    CHECK(p != nullptr && ships.size() >= 2);
    if (!p || ships.size() < 2) return;
    int cam = 0;
    while (&ships[size_t(cam)] != p) ++cam;
    int other = 0;
    while (size_t(other) < ships.size() && (other == cam || ships[size_t(other)].system != p->system)) ++other;   // foreign ship in the same sector
    CHECK(size_t(other) < ships.size());
    if (size_t(other) >= ships.size()) return;
    EngineOps::set_galaxy_switches(e, false, false);
    e.debug_starfield() = {};              // twinkling and dust change every frame
    auto& torps = EngineOps::torpedoes(e);
    torps.clear();
    std::remove_reference_t<decltype(torps)>::value_type tp{};
    for (size_t k = 0; k < 3; ++k) tp.pos[k] = p->flight.pos[k] + 300 * p->flight.rot[k * 3 + 2];   // 300 in front of the camera
    tp.life = 1e9;
    auto shot = [&](int owner, bool flare) {
        tp.owner = owner;
        torps = {tp};
        auto& f = EngineOps::option_flags(e);
        f = flare ? f | 0x40u : f & ~0x40u;
        return EngineOps::camera_view(e, cam, cam).data;
    };
    shot(other, true);                                // load textures
    CHECK(shot(cam, true) == shot(cam, false));       // shooter = chain root → no flare
    CHECK(shot(other, true) != shot(other, false));   // cross check: foreign shooter → flare
}

TEST("Hit light from precision test (K52, 0x412130): phaser, collision and torpedo hits note part_local in the hit part (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    if (!p) SKIP("no player");
    const int h = Ops::load_ship(e, "Mine");
    CHECK(h >= 0);
    if (h < 0) return;
    auto& ships = Ops::ships(e);
    auto& sh = ships[size_t(h)];
    sh.system = p->system;
    sh.flight.pos = {1000, 2000, 3000};
    sh.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // MIN2 part 4 (top arm) has a real rotation (-119.2°) and offset in part_xform
    const int part = 4;
    CHECK(sh.model.part_xform.size() > size_t(part));
    const size_t pb = sh.model.part_poly_base[size_t(part)];
    const auto& pl = sh.model.polys[pb];
    std::array<float, 3> pc{};
    for (uint16_t vi : pl.verts) for (size_t a = 0; a < 3; ++a) pc[a] += sh.model.points[vi][a] / float(pl.verts.size());
    const auto& p0 = sh.model.points[pl.verts[0]];
    const auto& p1 = sh.model.points[pl.verts[1]];
    const auto& p2 = sh.model.points[pl.verts[2]];
    const std::array<float, 3> u{p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
    const std::array<float, 3> v{p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
    std::array<float, 3> n{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (auto& c : n) c /= nl;
    auto& hl = Ops::hit_lights(e);
    hl.clear();
    // 1) ship_ray_hit (phaser/collision) against the model
    const auto rh = Ops::ray_hit(e, h, 0, {pc[0] + n[0] * 1.f, pc[1] + n[1] * 1.f, pc[2] + n[2] * 1.f}, {-n[0], -n[1], -n[2]}, 5.f);
    CHECK(rh.result == 1 && !hl.empty());
    if (hl.empty()) return;
    const auto exp_part_local = sfa::game::model_ship_to_part_local(sh.model, part, hl.front().local);
    CHECK(hl.front().part_local == exp_part_local && hl.front().part_local != hl.front().local);
    // 0x412130: on removal the part offset is dropped
    Ops::release_hit_lights(e, h);
    CHECK(hl.front().ship == -1 && std::fabs(hl.front().local[0] - (sh.flight.pos[0] + exp_part_local[0])) < 1e-3f);
    // 2) torpedo hull hit on part 4
    hl.clear();
    auto& torps = Ops::torpedoes(e);
    std::remove_reference_t<decltype(torps)>::value_type tp{};
    tp.owner = 0; tp.pos = {sh.flight.pos[0] + pc[0] - n[0] * 1.0, sh.flight.pos[1] + pc[1] - n[1] * 1.0, sh.flight.pos[2] + pc[2] - n[2] * 1.0};
    tp.eff = 1.0; tp.life = 100;
    torps.push_back(tp);
    const sfa::game::Vec3 from{sh.flight.pos[0] + pc[0] + n[0] * 1.0, sh.flight.pos[1] + pc[1] + n[1] * 1.0, sh.flight.pos[2] + pc[2] + n[2] * 1.0};
    CHECK(Ops::torpedo_hit(e, torps.size() - 1, h, from) && !hl.empty());
    if (!hl.empty()) {
        const auto exp_tp = sfa::game::model_ship_to_part_local(sh.model, part, hl.front().local);
        CHECK(hl.front().part_local == exp_tp && hl.front().part_local != hl.front().local);
    }
    torps.clear();
}

TEST("Particles 0x4700d0 (K63): drawn before explosion pictures and advanced in frame time (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/GFX/EXPLOS/EXPLOS.CFG")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    if (!p) SKIP("no player");
    e.debug_starfield() = {};
    int cam = 0;
    while (&Ops::ships(e)[size_t(cam)] != p) ++cam;
    p->hidden = true;   // the own hull does not cover the beam
    Ops::hit_lights(e).clear();
    auto& ps = Ops::particles(e);
    ps.emitters.clear(); ps.particles.clear();
    const auto bg = Ops::camera_view(e, cam, cam);
    const size_t mid = (size_t(bg.height / 2) * size_t(bg.width) + size_t(bg.width / 2)) * 4;
    const std::array<uint8_t, 3> bg_rgb{bg.data[mid], bg.data[mid + 1], bg.data[mid + 2]};
    sfa::game::Particle pt;
    for (size_t k = 0; k < 3; ++k) pt.pos[k] = float(p->flight.pos[k] + 500 * p->flight.rot[k * 3 + 2]);
    pt.color = uint8_t(Ops::hud_index(e, 0, 0, 31));
    pt.life_ms = 4000; pt.size = 2; pt.system = p->system;
    ps.particles.push_back(pt);
    const auto with_part = Ops::camera_view(e, cam, cam);
    const std::array<uint8_t, 3> p_rgb{with_part.data[mid], with_part.data[mid + 1], with_part.data[mid + 2]};
    CHECK(p_rgb != bg_rgb);
    // an explosion sprite in front of the particle overlays it (particles first → sprite blends over them)
    std::array<float, 3> ep{};
    for (size_t k = 0; k < 3; ++k) ep[k] = float(p->flight.pos[k] + 450 * p->flight.rot[k * 3 + 2]);
    Ops::add_hit_light(e, -1, ep, 4.f, sfa::game::kExplosionFire2);
    Ops::step_hit_lights(e);
    const auto with_both = Ops::camera_view(e, cam, cam);
    const std::array<uint8_t, 3> b_rgb{with_both.data[mid], with_both.data[mid + 1], with_both.data[mid + 2]};
    CHECK(b_rgb != p_rgb);
    p->hidden = false;
    // frame time: a step over 100 ms creates exactly 1 particle (10/s), a 20 ms step none
    ps.particles.clear();
    sfa::game::ParticleEmitter em = sfa::game::make_piece_emitter({0, 0, 0}, {0, 0, 5}, {}, cam, 0);
    em.on = true;
    ps.emitters.push_back(em);
    t += 20; e.update(t);
    CHECK(ps.particles.empty());
    t += 100; e.update(t);
    CHECK(ps.particles.size() == 1);
}

TEST("Levels of detail ship+0x3f4[i>=1] (0x523e90, 0x5296ab): load/draw distance LODs and update them on detaching (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SHIPS/ENT/ENT.SHP")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    const int h = Ops::load_ship(e, "USS Enterprise");
    if (h < 0) SKIP("ENT not loaded");
    auto& s = Ops::ships(e)[size_t(h)];
    CHECK(s.lods.size() == 2);
    CHECK(s.lods[0].kind == "medium" && s.lods[0].min_dist == 1200.f);
    CHECK(s.lods[1].kind == "low" && s.lods[1].min_dist == 2500.f);
    CHECK(s.model.points.size() > s.lods[0].model.points.size());
    CHECK(s.lods[0].model.points.size() >= s.lods[1].model.points.size());
    CHECK(sfa::game::find_matching_part(s.model, 1, s.lods[0].model) == 1);
    CHECK(sfa::game::find_matching_part(s.model, 1, s.lods[1].model) == 1);

    // detaching a part (1 = Lftwarp) updates all levels of detail without a \"not implemented\" log
    const size_t n0_before = s.lods[0].model.part_source.size();
    const size_t n1_before = s.lods[1].model.part_source.size();
    Ops::blowup_parts(e, h, {1});
    CHECK(count(e, "not implemented: Detailstufen") == 0);
    CHECK(s.lods[0].model.part_detached.size() > 1 && s.lods[0].model.part_detached[1] == 1);
    CHECK(s.lods[1].model.part_detached.size() > 1 && s.lods[1].model.part_detached[1] == 1);
    CHECK(s.lods[0].model.part_source.size() == n0_before + 1 && s.lods[0].model.part_source.back() == 1);
    CHECK(s.lods[1].model.part_source.size() == n1_before + 1 && s.lods[1].model.part_source.back() == 1);

    // 0x523e90: camera distance 3000 chooses LOW, 500 chooses HIGH (visibly different edges/pixels)
    Ops::set_player(e, h);
    s.system = "s1022"; s.combat.alive = true; s.hidden = false;
    s.flight.pos = {0, 0, 0};
    s.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const int cam = Ops::load_ship(e, "USS Enterprise");
    auto& cs = Ops::ships(e)[size_t(cam)];
    cs.system = "s1022"; cs.hidden = true; cs.combat.alive = false;
    cs.flight.pos = {0, 0, -3000};
    cs.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto far_img = Ops::render_camera_view(e, cam);
    cs.flight.pos = {0, 0, -500};
    const auto near_img = Ops::render_camera_view(e, cam);
    CHECK(far_img.data != near_img.data);
}

TEST("Space colour and depth fog (0x538050, 0x578320): spacesetcolor colours the background and fogs distant faces, cut off at z > 4000 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m17x.int");
    uint32_t t = 0;
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } for (uint32_t end = t + 700; t < end; t += 20) e.update(t); }
    CHECK(e.debug_call("m17x.int", "ssBeginAeres"));
    for (int k = 0; k < 10 && !e.space_switch(); ++k) { e.key(44); for (uint32_t end = t + 500; t < end; t += 20) e.update(t); }
    CHECK(e.space_switch() && Ops::space_rgb5(e) == ((10 << 10) | (4 << 5) | 21));
    // outside view: background is the palette colour (index 218, Wine: 33,45,156), no noise (camera is not on the ship, 0x46fcb0)
    const auto sp = Ops::render_space(e);
    for (size_t x = 0; x < 32; ++x) CHECK(sp.data[x * 4] == 33 && sp.data[x * 4 + 1] == 45 && sp.data[x * 4 + 2] == 156);

    // noise 0x50fb30/0x5100f0: every third line; effectiveness 1 → share 1/4 (s > 0.33, one shade of grey) or 5/8 (five shades)
    std::set<int> shares;
    for (int k = 0; k < 80; ++k) {
        sfa::formats::Rgba img{300, 90, std::vector<uint8_t>(300 * 90 * 4, 0)};
        Ops::nebula_noise(e, img);
        std::array<int, 3> n{};
        std::set<std::array<uint8_t, 3>> tones;
        for (size_t i = 0; i < 300 * 90; ++i) {
            const std::array<uint8_t, 3> c{img.data[i * 4], img.data[i * 4 + 1], img.data[i * 4 + 2]};
            if (c != std::array<uint8_t, 3>{0, 0, 0}) { ++n[(i / 300) % 3]; tones.insert(c); }
        }
        CHECK(n[1] == 0 && n[2] == 0);
        if (n[0] == 0) continue;   // not triggered yet
        const bool strong = tones.size() == 5;
        CHECK(strong || tones.size() == 1);
        CHECK(std::abs(n[0] / 9000.0 - (strong ? 0.625 : 0.25)) < 0.03);
        shares.insert(strong);
    }
    CHECK(shares.size() == 2);

    // Direct3D depth fog in render_scene: z=2000 fogs towards (80,40,160), z=4500 is cut off behind far_clip=4000
    sfa::formats::Lwo q;
    q.surface_names = {"s"};
    sfa::formats::Surface sf; sf.name = "s"; sf.color = {248, 248, 248}; sf.luminosity = 255;
    q.surfaces = {sf};
    q.points = {{-200, -200, 0}, {200, -200, 0}, {200, 200, 0}, {-200, 200, 0}};
    q.polys = {{{0, 1, 2, 3}, 0}};
    sfa::render::Camera cam;
    cam.width = 64; cam.height = 64;
    sfa::render::SceneModel mdl; mdl.mesh = &q; mdl.pos = {0, 0, 2000};
    sfa::render::SceneLight light;
    light.tables = &Ops::pal_tables(e);
    light.palette = &Ops::pal(e);
    light.set.ambient = 1.0f;
    light.fog = {true, {80, 40, 160}, 4000.f, 0.75f};
    sfa::formats::Rgba img_fog{64, 64, std::vector<uint8_t>(64 * 64 * 4, 0)};
    sfa::render::render_scene(img_fog, cam, {mdl}, &light);
    const size_t cidx = (32 * 64 + 32) * 4;
    CHECK(img_fog.data[cidx] < 200 && img_fog.data[cidx + 2] > img_fog.data[cidx]);   // clearly blended to the blue fog
    CHECK(std::abs(img_fog.data[cidx] - (248 * (1 - 0.753 * 0.872) + 80 * 0.753 * 0.872)) < 6);   // sz = 0,936 → (0,936 − 0,5) / 0,5
    mdl.pos = {0, 0, 250};   // sz < 0.5: no fog yet (0x578358)
    sfa::formats::Rgba img_near{64, 64, std::vector<uint8_t>(64 * 64 * 4, 0)};
    sfa::render::render_scene(img_near, cam, {mdl}, &light);
    CHECK(img_near.data[cidx] >= 240 && img_near.data[cidx + 1] >= 240);
    mdl.pos = {0, 0, 4500};
    sfa::formats::Rgba img_clip{64, 64, std::vector<uint8_t>(64 * 64 * 4, 0)};
    sfa::render::render_scene(img_clip, cam, {mdl}, &light);
    CHECK(img_clip.data[cidx] == 0 && img_clip.data[cidx + 1] == 0 && img_clip.data[cidx + 2] == 0);   // cut off behind 4000
}

TEST("Campaign success path: CONTROL.INT -> g01x -> m01x (passed) -> node2 -> g02x -> m02x (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT") || !std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/G02X.INT"))
        SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(400);                                   // g01ca007 -> ground menu
    CHECK(count(e, "mainmenu(set 2)") == 1);
    e.mouse_move(520, 273); e.mouse_button(520, 273, true, 1); e.mouse_button(520, 273, false, 1);
    run(800);
    e.key(44); click_option(e, 0); run(1500);              // M01 Briefing
    e.key(44); run(5000);                                  // M01IN001
    e.key(41); run(1000);                                  // close the captain's log
    CHECK(e.logbook_camera() < 0);

    // fulfil the M01X objectives: visit s1222 and s1622 (create control ships +0x38/+0x39), finish -> starbase
    e.debug_enter_system("s1222"); run(200);
    e.debug_enter_system("s1622"); run(200);
    e.debug_enter_system("s1022"); run(200);
    CHECK(e.debug_call("m01x.int", "finish"));
    run(200);
    CHECK(e.debug_call("m01x.int", "stdHailStarbase"));    // Raumbasis anfunken
    run(400);
    e.key(44); run(400);                                   // skip \"fed\" -> forwarding -> g0 (\"GRSCOZ13\")
    e.key(44); run(200);                                   // skip \"GRSCOZ13\" -> choice window
    click_option(e, 1);                                    // pickedExit (global 16 = 0 -> debriefing)
    run(400);
    // due at the same time here is sayWarpMessage (\"mines still left\", with sayrun): its frame lies above that of doDeBriefing (0x42f350),
    // so the debriefing waits for the end of the radio message
    CHECK(count(e, "in debriefing") == 0);
    e.key(44); run(400);
    CHECK(count(e, "in debriefing") >= 1);
    e.key(44); run(400);                                   // SayPass/SayPassWell ("GRSIN001") -> score log -> mySayStart
    CHECK(count(e, "score") >= 1 && count(e, "score0") == 0);   // passed (>= 75)
    e.key(44); click_option(e, 0); run(800);               // debriefing continue -> endDeBriefing -> g01x exit
    CHECK(count(e, "mission m01x.int flag 1") >= 1);       // CONTROL.INT node1 releases the replay flag
    CHECK(count(e, "mainmenu(set 2)") >= 2);               // CONTROL.INT intermediate ground menu (doGroundMenu)
    e.mouse_move(520, 273); e.mouse_button(520, 273, true, 1); e.mouse_button(520, 273, false, 1);   // WEITER -> buildNode -> node2 -> g02x.int
    run(800);
    // click through the G02X dialog tree up to the ground menu (node2), then CONTINUE -> m02x.int
    for (int step = 0; step < 35 && count(e, "mainmenu(set 2)") < 3; ++step) {
        e.key(44); click_option(e, 0); run(500);
    }
    CHECK(count(e, "mainmenu(set 2)") >= 3);
    e.mouse_move(520, 273); e.mouse_button(520, 273, true, 1); e.mouse_button(520, 273, false, 1);
    run(800);
    CHECK(count(e, "Setting current mission to 2") == 1);
    CHECK(count(e, "m02x.int:doBriefing") >= 1);
}

TEST("showview 0x525690: closes an open bridge station and navigation including palette and changes the ship view (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); click_option(e, 0); run(1500);
    e.key(44); run(5000);
    e.key(41); run(3500);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    const int p0 = Ops::player(e);
    const int other = Ops::load_ship(e, "USS Reliant");
    CHECK(p0 >= 0 && other >= 0 && other != p0);
    sfa::script::Script* s = Ops::host(e).at(0);
    CHECK(Ops::start_comm(e) && Ops::station_open(e) && Ops::station_pal(e));
    s->push(sc::Cell::integer(sfa::engine::to_handle(other)));
    CHECK(Ops::op(e, *s, 0x80be));   // showview
    CHECK(!Ops::station_open(e) && !Ops::station_pal(e) && Ops::player(e) == other);

    Ops::start_nav(e);
    CHECK(e.nav_active());
    s->push(sc::Cell::integer(sfa::engine::to_handle(p0)));
    CHECK(Ops::op(e, *s, 0x80be));   // showview closes navigation too
    CHECK(!e.nav_active() && !Ops::station_pal(e) && Ops::player(e) == p0);

    // warp target with body (setwarpname, +0x24): the setup takes both as course (0x4549f3), leaving without ENGAGE changes nothing
    auto& me = Ops::ships(e)[size_t(p0)];
    Ops::start_nav(e);
    int tgt = -1;
    for (size_t i = 0; i < e.nav()->systems().size(); ++i) if (int(i) != e.nav()->ship_index()) { tgt = int(i); break; }
    CHECK(tgt >= 0);
    if (tgt < 0) return;
    const std::string name = e.nav()->systems()[size_t(tgt)].name;
    e.key(41); run(40);
    CHECK(!e.nav_active());
    me.warp_name = name; me.warp_planet = 2;
    Ops::start_nav(e);
    CHECK(e.nav()->course() == tgt && e.nav()->course_body() == 2 && e.nav()->selected() == -1);
    e.key(41); run(40);
    CHECK(!e.nav_active() && me.warp_name == name && me.warp_planet == 2);
    // COURSE writes into the ship at once (0x4559e8 → 0x5408f0), without ENGAGE too; kind 1/2 without body: −1
    me.warp_name.clear();
    Ops::start_nav(e);
    CHECK(!e.nav()->has_course());
    // without course the choice field shows the own system (0x454a3e, M22 in the original), nothing is chosen (COURSE stays ineffective)
    CHECK(e.nav()->selected() == -1 && e.nav()->panel() == e.nav()->ship_index() && e.nav()->map_mode() == 2);
    e.nav()->select(tgt);
    e.mouse_move(245, 40); e.mouse_button(245, 40, true, 1); e.mouse_button(245, 40, false, 1); run(40);
    CHECK(me.warp_name == name && me.warp_planet == -1);
    e.key(41); run(40);
    CHECK(!e.nav_active() && me.warp_name == name);
    // target in the same quadrant (Tasocles → Astarea, M26): sector view, otherwise galaxy (0x454a0e–0x454a20)
    const std::string home = me.system;
    me.warp_name = "astarea";
    Ops::start_nav(e);
    CHECK(e.nav()->has_course() && e.nav()->map_mode() == 1);
    e.key(41); run(40);
    me.system = "tasocles";
    Ops::start_nav(e);
    CHECK(e.nav()->has_course() && e.nav()->map_mode() == 2);
    e.key(41); run(40);
    me.system = home;
}

TEST("Model animation of the alert level 0x512f30 / 0x440740: BOP wings and HHC follow chain (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); click_option(e, 0); run(1500);
    e.key(44); run(5000);
    e.key(41); run(3500);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log

    // 1. Bird of Prey: loading sets alert level green -> bop_up (+1, 30 frames -> wings up)
    const int bop = Ops::load_ship(e, "Bird of Prey");
    CHECK(bop >= 0);
    if (bop < 0) return;
    CHECK(Ops::anim_trigger(e, bop) == "green");
    CHECK(Ops::anim_dir(e, bop) == 1);
    CHECK(Ops::anim_frame(e, bop) == 0);
    const auto pts_down = Ops::ship_points(e, bop);
    const auto xf_down = Ops::ship_xforms(e, bop);
    CHECK(!pts_down.empty());
    CHECK(!xf_down.empty());
    if (pts_down.empty() || xf_down.empty()) return;

    run(1200);
    CHECK(Ops::anim_trigger(e, bop) == "green");
    CHECK(Ops::anim_dir(e, bop) == 0);
    CHECK(Ops::anim_frame(e, bop) == 29);
    const auto pts_up = Ops::ship_points(e, bop);
    const auto xf_up = Ops::ship_xforms(e, bop);
    double max_dy_up = 0.0, max_dx_up = 0.0;
    for (size_t i = 0; i < pts_down.size(); ++i)
        max_dy_up = std::max(max_dy_up, std::abs(double(pts_up[i][1]) - double(pts_down[i][1])));
    for (size_t i = 0; i < xf_down.size(); ++i)
        for (int k = 0; k < 12; ++k)
            max_dx_up = std::max(max_dx_up, std::abs(double(xf_up[i][k]) - double(xf_down[i][k])));
    CHECK(max_dy_up > 1.0);
    CHECK(max_dx_up > 0.1);

    // alert level red (-bop_up) returns from the current frame (29 -> 0) to the initial position
    Ops::apply_alert(e, bop, 0);
    CHECK(Ops::anim_trigger(e, bop) == "red");
    CHECK(Ops::anim_dir(e, bop) == -1);
    CHECK(Ops::anim_frame(e, bop) == 29);
    run(400);
    const int mid_frame = Ops::anim_frame(e, bop);
    CHECK(mid_frame > 0 && mid_frame < 29);

    // switching to green in mid run keeps the current frame and reverses the direction
    Ops::apply_alert(e, bop, 2);
    CHECK(Ops::anim_trigger(e, bop) == "green");
    CHECK(Ops::anim_dir(e, bop) == 1);
    CHECK(Ops::anim_frame(e, bop) == mid_frame);
    run(900);
    CHECK(Ops::anim_frame(e, bop) == 29);
    CHECK(Ops::anim_dir(e, bop) == 0);

    // fold back completely to red -> initial pose as frame 0
    Ops::apply_alert(e, bop, 0);
    run(1200);
    CHECK(Ops::anim_frame(e, bop) == 0);
    CHECK(Ops::anim_dir(e, bop) == 0);
    const auto pts_back = Ops::ship_points(e, bop);
    double max_diff_back = 0.0;
    for (size_t i = 0; i < pts_down.size(); ++i)
        for (int k = 0; k < 3; ++k)
            max_diff_back = std::max(max_diff_back, std::abs(double(pts_back[i][k]) - double(pts_down[i][k])));
    CHECK(max_diff_back < 1e-3);

    // 2nd Cygnus (HHC): follow-up chain Red (hhc_out) -> gunsout (hhc_gun endless loop)
    const int hhc = Ops::load_ship(e, "Cygnus");
    CHECK(hhc >= 0);
    if (hhc < 0) return;
    Ops::apply_alert(e, hhc, 0);
    CHECK(Ops::anim_trigger(e, hhc) == "red");
    CHECK(Ops::anim_dir(e, hhc) == 1);
    run(4000);
    CHECK(Ops::anim_trigger(e, hhc) == "gunsout");
    CHECK(Ops::anim_dir(e, hhc) == 1);
}

TEST("actWarp 0x51bdd0 and doWarp call_handler 0x51c5d0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); click_option(e, 0); run(1500);
    e.key(44); run(5000);
    e.key(41); run(3500);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    const int p0 = Ops::player(e);
    CHECK(p0 >= 0);
    if (p0 < 0) return;

    auto& sh = Ops::ships(e)[size_t(p0)];
    const int w = sh.power.find("Warp");
    CHECK(w >= 0);
    if (w < 0) return;

    // 1. actWarp 0x51bdd0: 0 -> 1.0 on switching on
    Ops::disengage(e, p0, "Warp");
    sh.warp_desired = 0.0f;
    Ops::engage(e, p0, "Warp");
    CHECK(sh.warp_desired == 1.0f);

    // 2. actWarp: a value above the reachable warp factor is limited to warp_factor
    const float max_w = float(sfa::game::warp_factor(sh.power, w));
    CHECK(max_w > 1.0f && max_w <= 9.9f);
    sh.warp_desired = max_w + 1.0f;
    Ops::engage(e, p0, "Warp");
    CHECK(sh.warp_desired == max_w);

    // 3. doWarp: useWarp through call_handler (0x42e9f0) reports a wrong number of parameters instead of crashing and gets the default (arg != 0 -> permitted)
    run(3500);
    CHECK(sh.power.res[size_t(w)].online);
    auto* s = Ops::host(e).at(0);
    int noargs = -1;
    for (size_t i = 0; i < s->file().procs.size(); ++i)
        if (s->file().procs[i].nargs == 0) { noargs = int(i); break; }
    CHECK(noargs >= 0);
    if (noargs >= 0) {
        Ops::use_handlers(e)[std::to_string(p0) + ":warp"] = {s, noargs};
        const size_t before = e.log().size();
        CHECK(Ops::do_warp(e, p0));
        bool logged = false;
        for (size_t i = before; i < e.log().size(); ++i)
            if (e.log()[i].rfind("Wrong number of args to procedure ", 0) == 0) logged = true;
        CHECK(logged);
    }
}

TEST("shipaction currentplan 0x4abafd: logs the active plan path and rule nodes (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); click_option(e, 0); run(1500);
    e.key(44); run(5000);
    e.key(41); run(3500);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    const int p0 = Ops::player(e);
    const int ai = Ops::load_ship(e, "Bird of Prey");
    CHECK(p0 >= 0 && ai >= 0);
    if (p0 < 0 || ai < 0) return;

    sfa::script::Script* s = Ops::host(e).at(0);
    s->push(sc::Cell::integer(sfa::engine::to_handle(ai)));
    s->push(s->new_string("attack"));
    s->push(sc::Cell::integer(sfa::engine::to_handle(p0)));
    s->push(sc::Cell::integer(0));
    CHECK(Ops::op(e, *s, 0x80a7));   // shipaction
    run(200);

    const size_t n0 = e.log().size();
    s->push(sc::Cell::integer(sfa::engine::to_handle(ai)));
    s->push(s->new_string("currentplan"));
    s->push(sc::Cell::integer(0));
    s->push(sc::Cell::integer(0));
    CHECK(Ops::op(e, *s, 0x80a7));
    bool has_hdr = false, has_root = false, has_proc = false;
    for (size_t k = n0; k < e.log().size(); ++k) {
        const std::string& l = e.log()[k];
        if (l == "Active part of plan") has_hdr = true;
        if (l.rfind("  plan node PRoot", 0) == 0) has_root = true;
        if (l.find(" | MainProcess ") != std::string::npos) has_proc = true;
    }
    CHECK(has_hdr && has_root && has_proc);
}

TEST("Bridge / HUD: cloak text (543/544), sub target text (mask 4), quality threshold > 7 and sensor failure (0x5211a9–0x5213c5, 0x5202f5; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(300); click_option(e, 0); run(1500); e.key(44); run(200); e.key(44); run(5000);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    e.debug_starfield() = {};
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;

    const int q = Ops::load_ship(e, "USS Enterprise");
    CHECK(q >= 0);
    if (q < 0) return;
    auto* tg = e.debug_ship(q);
    tg->system = me->system;
    tg->identified = true;
    tg->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 1000.0};
    me->combat.target = q;
    const int wp = tg->power.find("phasers");
    CHECK(wp >= 0);

    // radar (0x521192, SIM.SDF mask 7): distance top left and name bottom centre here too; ground opaque black (0x44d7a0 → 0x54e150)
    const auto green_px = [&](int x0, int y0, int x1, int y1) {
        const auto im = e.frame();
        int n = 0;
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) { const size_t k = (size_t(y) * 640 + size_t(x)) * 4; n += im.data[k + 1] > 200 && im.data[k] < 40 && im.data[k + 2] < 40; }
        return n;
    };
    CHECK(green_px(226, 359, 270, 372) > 20);
    CHECK(green_px(280, 454, 360, 465) > 20);
    {
        const auto im = e.frame();
        const size_t k = (365 * 640 + 300) * 4;
        CHECK(im.data[k] == 0 && im.data[k + 1] == 0 && im.data[k + 2] == 0);
    }
    me->combat.target = -1;
    CHECK(green_px(226, 359, 270, 372) == 0);      // cross check without target
    me->combat.target = q;

    // TargetDamage (radar_display_ == 1, SIM.SDF main = 216,358,208,111)
    e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() == 1);

    auto diff_rect = [](const sfa::formats::Rgba& a, const sfa::formats::Rgba& b, int x0, int y0, int x1, int y1) {
        size_t n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (a.data[i] != b.data[i] || a.data[i + 1] != b.data[i + 1] || a.data[i + 2] != b.data[i + 2]) ++n;
            }
        return n;
    };

    me->subtarget = {0, -1, -1};
    const auto td_nosub = e.frame();
    me->subtarget = {1, wp, q};
    const auto td_sub = e.frame();
    // sub target text top right in main (x ≥ 320, y 358..376)
    CHECK(diff_rect(td_nosub, td_sub, 320, 358, 424, 376) > 20);

    // quality > 7 (large distance): name bottom centre and sub target top right disappear, distance top left stays
    tg->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 1.0e6};
    const auto td_far_sub = e.frame();
    me->subtarget = {0, -1, -1};
    const auto td_far_nosub = e.frame();
    CHECK(diff_rect(td_sub, td_far_sub, 250, 444, 390, 469) > 20);   // name vanished
    CHECK(diff_rect(td_far_nosub, td_far_sub, 320, 358, 424, 376) == 0);   // no sub target text at q > 7
    CHECK(diff_rect(td_nosub, td_far_nosub, 216, 358, 300, 376) > 10);     // distance text top left adapted (\"1000k\")

    // sensor failure (0x5202f5): with sensors online and health <= 0.66 the diagram content disappears, offline it stays visible
    tg->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 1000.0};
    const int sr = me->power.find("sensors");
    CHECK(sr >= 0);
    me->power.res[size_t(sr)].online = true;
    me->power.res[size_t(sr)].health = 0.5;
    const auto td_blackout = e.frame();
    me->power.res[size_t(sr)].online = false;
    const auto td_offline = e.frame();
    CHECK(diff_rect(td_blackout, td_offline, 224, 366, 416, 460) > 400);
    me->power.res[size_t(sr)].online = true;
    me->power.res[size_t(sr)].health = 1.0;

    // PlayerDamage (radar_display_ == 2): cloak text 543 (blue) / 544 (dark red) with cloak resource
    e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() == 2);
    sfa::game::PowerNet::Res clk{};
    clk.name = "Cloak";
    me->power.res.push_back(clk);
    me->cloak = 0;
    const auto pd_uncloaked = e.frame();
    me->cloak = 4;
    const auto pd_cloaked = e.frame();
    size_t blue_un = 0, red_cl = 0;
    for (int y = 442; y < 469; ++y)
        for (int x = 250; x < 390; ++x) {
            const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (pd_uncloaked.data[i + 2] > pd_uncloaked.data[i] * 2 && pd_uncloaked.data[i + 2] > pd_uncloaked.data[i + 1] * 2) ++blue_un;
            if (pd_cloaked.data[i] > pd_cloaked.data[i + 1] * 2 && pd_cloaked.data[i] > pd_cloaked.data[i + 2] * 2) ++red_cl;
        }
    CHECK(blue_un > 15);
    CHECK(red_cl > 15);
    CHECK(diff_rect(pd_uncloaked, pd_cloaked, 250, 442, 390, 469) > 20);
}

TEST("Bridge / HUD: phaser order (front before rear), radar ring (> 1000), hidden tug (0x523c50) and sensor noise (0x50fb30; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(300); click_option(e, 0); run(1500); e.key(44); run(200); e.key(44); run(5000);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    e.debug_starfield() = {};
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;

    auto diff_rect = [](const sfa::formats::Rgba& a, const sfa::formats::Rgba& b, int x0, int y0, int x1, int y1) {
        size_t n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (a.data[i] != b.data[i] || a.data[i + 1] != b.data[i + 1] || a.data[i + 2] != b.data[i + 2]) ++n;
            }
        return n;
    };

    // 1. phaser order (SIM.SDF phasInterface = 289,327,62,26): front banks first (fore), then rear ones
    e.trigger_action(114); run(100);   // alert red → weapons on the grid
    const int pw = me->power.find(me->def.primary_name);
    CHECK(pw >= 0 && me->power.res[size_t(pw)].children.size() >= 2 && me->combat.phaser_banks.size() >= 2);
    const auto& pch = me->power.res[size_t(pw)].children;
    for (int ci : pch) me->power.res[size_t(ci)].online = false;
    me->power.res[size_t(pch[1])].online = true;   // only bank 1 on the grid; bank 0 stays switched off
    for (auto& bk : me->combat.phaser_banks) bk.fore = false;
    me->combat.phaser_banks[0].fore = true;
    me->combat.phaser_banks[1].fore = false;
    const auto ph_a = e.frame();   // bank 1 (rear) stands on the right
    me->combat.phaser_banks[0].fore = false;
    me->combat.phaser_banks[1].fore = true;
    const auto ph_b = e.frame();   // bank 1 (front) moves to the left position
    CHECK(diff_rect(ph_a, ph_b, 290, 328, 350, 352) > 10);

    // 2. radar (radar_display_ == 0): ship ring from radius > 1000 and hiding with a hidden tug
    CHECK(e.debug_radar_display() == 0);
    const int q = Ops::load_ship(e, "USS Enterprise");
    const int qtug = Ops::load_ship(e, "USS Enterprise");
    CHECK(q >= 0 && qtug >= 0);
    if (q < 0 || qtug < 0) return;
    auto* sp = e.debug_ship(q);
    auto* tug = e.debug_ship(qtug);
    sp->system = me->system;
    sp->flight.pos = {me->flight.pos[0] + 3000.0, me->flight.pos[1], me->flight.pos[2]};
    sp->radius = 100.0;
    const auto r_small = e.frame();
    sp->radius = 2500.0;
    const auto r_ring = e.frame();
    CHECK(diff_rect(r_small, r_ring, 216, 358, 424, 469) > 30);   // ship ring visible

    tug->system = me->system;
    tug->hidden = false;
    sp->combat.tractored_by = qtug;
    tug->hidden = true;
    const auto r_tug_hidden = e.frame();
    sp->hidden = true;
    const auto r_both_hidden = e.frame();
    CHECK(diff_rect(r_ring, r_tug_hidden, 216, 358, 424, 469) > 30);       // a hidden tug hides the towed ship too
    CHECK(diff_rect(r_tug_hidden, r_both_hidden, 216, 358, 424, 469) == 0);

    // 3. sensor disturbance on the radar (0x50fb30) at sensors <= 0.66
    const int sr = me->power.find("sensors");
    CHECK(sr >= 0);
    me->power.res[size_t(sr)].online = true;
    me->power.res[size_t(sr)].health = 1.0f;
    const auto r_clean = e.frame();
    me->power.res[size_t(sr)].health = 0.1f;
    bool saw_glitch = false;
    for (int i = 0; i < 20 && !saw_glitch; ++i) {
        run(20);
        if (diff_rect(r_clean, e.frame(), 220, 362, 420, 465) > 20) saw_glitch = true;
    }
    CHECK(saw_glitch);
}

TEST("Bridge / 3D: object target frame (loadobject), type 3 sub target mark (0x522e60) and lead marks PHLK/PTLK (0x522ec4 / 0x4f6ff0; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT") || !std::filesystem::exists("gamefiles/cd1-data/OBJECTS/AS18/AS18.OBJ"))
        SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(300); click_option(e, 0); run(1500); e.key(44); run(200); e.key(44); run(5000);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    e.debug_starfield() = {};
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    me->flight.vel = {0, 0, 0};

    auto diff_rect = [](const sfa::formats::Rgba& a, const sfa::formats::Rgba& b, int x0, int y0, int x1, int y1) {
        size_t n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (a.data[i] != b.data[i] || a.data[i + 1] != b.data[i + 1] || a.data[i + 2] != b.data[i + 2]) ++n;
            }
        return n;
    };

    // 1. loadobject + objsettarget: target frame in 3D, sub target mark kind 3 (0x522e60) and targetdamage
    sfa::script::Script* s = Ops::host(e).at(0);
    s->push(s->new_string("Astriod#18"));
    CHECK(Ops::op(e, *s, 0x80a8));   // loadobject
    const int obj_h = int(s->pop().v);
    const int obj_i = sfa::engine::from_handle(obj_h);
    CHECK(obj_i >= 0 && obj_i < int(e.debug_ship_count()));
    if (obj_i < 0) return;

    s->push(sc::Cell::integer(obj_h));
    s->push(s->new_string("Bridge"));
    s->push(sc::Cell::real(0));
    s->push(sc::Cell::real(0));
    s->push(sc::Cell::real(-1));   // side facing the player (-z)
    CHECK(Ops::op(e, *s, 0x8143));   // objsettarget
    auto* ob = e.debug_ship(obj_i);
    CHECK(!ob->subtargets.empty() && ob->subtargets[0].has_mark);
    ob->system = me->system;
    ob->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    ob->flight.pos = {me->flight.pos[0] + me->flight.rot[2] * 1200.0,
                      me->flight.pos[1] + me->flight.rot[5] * 1200.0,
                      me->flight.pos[2] + me->flight.rot[8] * 1200.0};

    me->combat.target = obj_i;
    e.trigger_action(114); run(3000);   // alert red + load weapons fully → red target frame (quality <= 3)
    e.trigger_action(120); run(20);     // targetdamage (1)
    CHECK(e.debug_radar_display() == 1);
    me->subtarget = {0, -1, -1};
    const auto f_obj_tgt = e.frame();
    me->subtarget = {3, 0, obj_i};
    const auto f_obj_sub = e.frame();
    me->combat.target = -1;
    const auto f_no_tgt = e.frame();
    // 3D frame around the loadobject in the 3D window (44,42,554,192), targetdamage text in main and type 3 sub target mark in 3D + HUD
    CHECK(diff_rect(f_no_tgt, f_obj_tgt, 44, 42, 598, 234) > 30);
    CHECK(diff_rect(f_no_tgt, f_obj_tgt, 216, 358, 424, 469) > 20);
    CHECK(diff_rect(f_obj_tgt, f_obj_sub, 44, 42, 598, 234) > 8);
    CHECK(diff_rect(f_obj_tgt, f_obj_sub, 320, 358, 424, 376) > 10);

    // 2. lead marks PHLK / PTLK (0x522ec4 / 0x4f6ff0) at the moving ship target to the side of the screen centre
    const int q = Ops::load_ship(e, "USS Enterprise");
    CHECK(q >= 0);
    if (q < 0) return;
    auto* tg = e.debug_ship(q);
    tg->system = me->system;
    tg->flight.rot = me->flight.rot;
    tg->flight.vel = {600, 0, 0};   // across to the right
    tg->flight.pos = {me->flight.pos[0] + me->flight.rot[2] * 2500.0 + me->flight.rot[0] * 350.0,
                      me->flight.pos[1] + me->flight.rot[5] * 2500.0 + me->flight.rot[3] * 350.0,
                      me->flight.pos[2] + me->flight.rot[8] * 2500.0 + me->flight.rot[6] * 350.0};
    tg->hist_pos[0] = {tg->flight.pos[0] - tg->flight.rot[0] * 30.0, tg->flight.pos[1] - tg->flight.rot[3] * 30.0, tg->flight.pos[2] - tg->flight.rot[6] * 30.0};
    tg->hist_pos[1] = {tg->flight.pos[0] - tg->flight.rot[0] * 60.0, tg->flight.pos[1] - tg->flight.rot[3] * 60.0, tg->flight.pos[2] - tg->flight.rot[6] * 60.0};
    tg->hist_rot[0] = tg->flight.rot;
    me->combat.target = q;
    me->subtarget = {0, -1, -1};
    me->combat.aim_phaser = false;
    me->combat.aim_photon = false;
    const auto f_base = e.frame();

    // PHLK visible on the right in the 3D window (far right of the crosshairs x = 299..343), gone again offline
    me->combat.aim_phaser = true;
    const auto f_phlk = e.frame();
    CHECK(diff_rect(f_base, f_phlk, 370, 42, 598, 234) > 20);
    const int pr = me->power.find(me->def.primary_name);
    CHECK(pr >= 0);
    me->power.res[size_t(pr)].online = false;
    CHECK(diff_rect(f_base, e.frame(), 370, 42, 598, 234) == 0);
    me->power.res[size_t(pr)].online = true;

    // PTLK visible on the right in the 3D window
    me->combat.aim_phaser = false;
    me->combat.aim_photon = true;
    const auto f_ptlk = e.frame();
    CHECK(diff_rect(f_base, f_ptlk, 370, 42, 598, 234) > 20);
}

TEST("Bridge / HUD: radar filter unscannable (0x523c95), height shading y >= 0 (0x5217d9), quality > 7 notice text (0x5203bc) and asteroid mask (0x522360; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400); e.key(44); run(300); click_option(e, 0); run(1500); e.key(44); run(200); e.key(44); run(5000);
    if (e.dialog_active()) { e.key(44); run(200); }   // press away the M01 Ok2Go dialog after an aborted log
    e.debug_starfield() = {};
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;

    auto diff_rect = [](const sfa::formats::Rgba& a, const sfa::formats::Rgba& b, int x0, int y0, int x1, int y1) {
        size_t n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (a.data[i] != b.data[i] || a.data[i + 1] != b.data[i + 1] || a.data[i + 2] != b.data[i + 2]) ++n;
            }
        return n;
    };
    auto max_red_rect = [](const sfa::formats::Rgba& a, int x0, int y0, int x1, int y1) {
        int mx = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (a.data[i] > a.data[i + 1] * 2 && a.data[i] > a.data[i + 2] * 2) mx = std::max(mx, int(a.data[i]));
            }
        return mx;
    };
    auto place_local = [&](sfa::engine::ShipInst& s, double lx, double ly, double lz) {
        const auto& r = me->flight.rot;
        s.flight.pos = {me->flight.pos[0] + r[0] * lx + r[1] * ly + r[2] * lz,
                        me->flight.pos[1] + r[3] * lx + r[4] * ly + r[5] * lz,
                        me->flight.pos[2] + r[6] * lx + r[7] * ly + r[8] * lz};
    };

    // 1. radar (radar_display_ == 0): unscannable hidden, brightness by y >= 0 instead of x >= 0
    CHECK(e.debug_radar_display() == 0);
    const auto r_clean = e.frame();
    const int q = Ops::load_ship(e, "USS Enterprise");
    CHECK(q >= 0);
    if (q < 0) return;
    auto* sp = e.debug_ship(q);
    sp->system = me->system;
    sp->radius = 100.0;
    place_local(*sp, -3500.0, 3000.0, 0.0);
    sp->unscannable = true;
    CHECK(diff_rect(r_clean, e.frame(), 216, 358, 424, 469) == 0);   // 0x523c95: a ship that cannot be scanned is missing on the radar
    sp->unscannable = false;

    const auto r_left_above = e.frame();
    place_local(*sp, 3500.0, 3000.0, 0.0);
    const auto r_right_above = e.frame();
    place_local(*sp, 3500.0, -3000.0, 0.0);
    const auto r_right_below = e.frame();
    const int red_la = max_red_rect(r_left_above, 220, 362, 320, 465);
    const int red_ra = max_red_rect(r_right_above, 320, 362, 420, 465);
    const int red_rb = max_red_rect(r_right_below, 320, 362, 420, 465);
    CHECK(red_la > 150);
    CHECK(red_la == red_ra);       // left and right above the plane equally bright
    CHECK(red_rb > 0);
    CHECK(red_rb < red_ra);        // below the plane (y < 0) dimmed to level 0x40

    // 2. targetDamage at quality > 7 (0x5203bc): notice text \"Außer Scan-Reichweite\" centred instead of the hull mask
    me->combat.target = q;
    e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() == 1);
    const auto td_near = e.frame();
    sp->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 1.0e6};
    const auto td_far = e.frame();
    // the central area (y 402..424) shows \"Außer Scan-Reichweite\", and the hull mask at the top centre is missing at td_far
    size_t hull_near = 0, hull_far = 0, text_far = 0;
    for (int y = 376; y < 395; ++y)
        for (int x = 290; x < 350; ++x) {
            const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (td_near.data[i + 1] > 30) ++hull_near;
            if (td_far.data[i + 1] > 30) ++hull_far;
        }
    for (int y = 403; y < 423; ++y)
        for (int x = 240; x < 400; ++x) {
            const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (td_far.data[i + 1] > 120 && td_far.data[i] < 40) ++text_far;
        }
    CHECK(hull_near > 200);
    CHECK(hull_far == 0);
    CHECK(text_far > 40);

    // 3. loadobject asteroid (Type: asteroid): targetDamage draws RDR01AST.PCX in green (0x522360 / 0x468e45)
    sfa::script::Script* s = Ops::host(e).at(0);
    s->push(s->new_string("astriod#7"));
    CHECK(Ops::op(e, *s, 0x80a8));   // loadobject
    const int oh = sfa::engine::from_handle(s->pop().v);
    CHECK(oh >= 0);
    if (oh < 0) return;
    auto* ob = e.debug_ship(oh);
    ob->system = me->system;
    ob->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 3000.0};
    me->combat.target = oh;
    // with the target stay on targetdamage once more (already radar_display_ == 1)
    const auto td_ast = e.frame();
    size_t ast_green = 0;
    for (int y = 376; y < 444; ++y)
        for (int x = 232; x < 408; ++x) {
            const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (td_ast.data[i + 1] > 20 && td_ast.data[i + 1] > td_ast.data[i] * 2) ++ast_green;
        }
    CHECK(ast_green > 400);

    // 4. blip without 3D model is missing on the radar (0x524180)
    e.trigger_action(120); run(20); e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() == 0);
    sp->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 3000.0};
    sp->lods.clear();
    sp->model = {};
    me->combat.target = -1;   // r_clean is taken without target: otherwise name and distance would be in the radar (0x521192)
    CHECK(diff_rect(r_clean, e.frame(), 216, 358, 424, 469) > 0);    // the asteroid from step 3 is on the radar (0x468720)
    e.debug_ship(oh)->system.clear();                                 // without it only the ship without model remains: no blip
    CHECK(diff_rect(r_clean, e.frame(), 216, 358, 424, 469) == 0);

    // 5. celestial body as target (station_cycle_target / planet_object): target frame in 3D and RDR%02dPLT/SUN.PCX in targetDamage (0x534de0)
    const auto* sy = Ops::system(e, me->system);
    CHECK(sy != nullptr && !sy->bodies.empty());
    if (sy && !sy->bodies.empty()) {
        std::string bname = sy->bodies[0].name;
        for (char& ch : bname) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        const int p_obj = Ops::planet_object(e, bname);
        CHECK(p_obj >= 0);
        if (p_obj >= 0) {
            me->combat.target = p_obj;
            e.trigger_action(120); run(20);
            CHECK(e.debug_radar_display() == 1);
            const auto td_sun = e.frame();
            size_t sun_green = 0;
            for (int y = 376; y < 444; ++y)
                for (int x = 232; x < 408; ++x) {
                    const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                    if (td_sun.data[i + 1] > 20 && td_sun.data[i + 1] > td_sun.data[i] * 2) ++sun_green;
                }
            CHECK(sun_green > 300);
            auto* pb = e.debug_ship(p_obj);
            const auto& bpos = sy->bodies[0].pos;
            me->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            me->flight.pos = {double(bpos[0]), double(bpos[1]), double(bpos[2]) - 150000.0};
            pb->flight.pos = {double(bpos[0]), double(bpos[1]), double(bpos[2])};
            me->combat.target = -1;
            const auto f_no_body = e.frame();
            me->combat.target = p_obj;
            const auto f_body = e.frame();
            CHECK(diff_rect(f_no_body, f_body, 44, 42, 598, 234) > 20);
        }
    }

    // 6. warp sound ways (0x53f390 / 0x50f6e0): the player uses stereo SCM (.sfx), a foreign ship uses spatial sound (<= 15000)
    const std::string ws_path = e.sound_path("warpent1.sfx");
    CHECK(!ws_path.empty());
    CHECK(ws_path.find("STEREO") != std::string::npos || ws_path.find("stereo") != std::string::npos);
    (void)e.take_sounds();
    Ops::warp_sound(e, *me, "warpent1");
    const auto qp = e.take_sounds();
    CHECK(qp.size() == 1 && qp[0].name.find(":warpent1") != std::string::npos);
    sp->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 30000.0};
    Ops::warp_sound(e, *sp, "warpent1");
    CHECK(e.take_sounds().empty());   // > 15000 units away: silent
    sp->flight.pos = {me->flight.pos[0], me->flight.pos[1], me->flight.pos[2] + 3000.0};
    Ops::warp_sound(e, *sp, "warpent1");
    const auto qs = e.take_sounds();
    CHECK(qs.size() == 1 && qs[0].name.find(":warpent1") != std::string::npos);
}

TEST("NEXT/PREV. of the stations: objects from youngest to oldest (0x468f60 inserts at the front), asteroids without sub targets selectable, bodies in reverse .SYS order (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(2000);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    const std::string sys = [&] { for (const auto& [id, h] : Ops::sys_handlers(e)) if (const auto* s = Ops::system(e, id); s && s->bodies.size() >= 3) return id; return std::string(); }();
    const auto* sy = Ops::system(e, sys);
    CHECK(sy != nullptr);
    if (!sy) return;
    me->system = sys;   // no further ship there
    for (size_t i = 0; i < e.ships().size(); ++i) if (int(i) != e.player() && e.ships()[i].system == sys) e.debug_ship(int(i))->system = "nowhere";
    Ops::planet_object(e, [&] { std::string n = sy->bodies[1].name; for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c))); return n; }());   // created beforehand: does not change the order
    Ops::add_object(e, "old", sys);
    Ops::add_object(e, "jung", sys);
    std::vector<std::string> want = {"jung", "old"};
    for (size_t i = sy->bodies.size(); i-- > 0;) want.push_back(sy->bodies[i].name);
    e.debug_player()->combat.target = -1;
    std::vector<std::string> got;
    for (size_t i = 0; i < want.size(); ++i) { Ops::station_cycle_target(e, 1); const int g = e.debug_player()->combat.target; got.push_back(g < 0 ? "-" : e.ships()[size_t(g)].name); }
    CHECK(got == want);
    Ops::station_cycle_target(e, 1);
    CHECK(e.ships()[size_t(e.debug_player()->combat.target)].name == "jung");   // revolution
    Ops::station_cycle_target(e, -1);
    CHECK(e.ships()[size_t(e.debug_player()->combat.target)].name == want.back());
}

TEST("AI: RUpdateShipCoords 0x4ca510 evades foreign obstacles in the attack tree with a reference ship too (0x4ca8b1–0x4c0870, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    namespace sc = sfa::script;
    auto run_case = [](bool ca_off) -> double {
        Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        for (; t < 400; t += 20) e.update(t);
        e.key(44);
        for (uint32_t end = t + 300; t < end; t += 20) e.update(t);
        click_option(e, 0);
        for (uint32_t end = t + 1500; t < end; t += 20) e.update(t);
        e.key(44);
        for (uint32_t end = t + 200; t < end; t += 20) e.update(t);

        const int p0 = Ops::player(e);
        auto& ships = Ops::ships(e);
        const int ai = p0 == 0 ? 1 : 0;
        const int blk = Ops::load_ship(e, "USS Enterprise");
        CHECK(p0 >= 0 && size_t(ai) < ships.size() && blk >= 0);
        if (p0 < 0 || size_t(ai) >= ships.size() || blk < 0) return 0.0;
        auto* s_p0 = e.debug_ship(p0);
        auto* s_ai = e.debug_ship(ai);
        auto* s_blk = e.debug_ship(blk);
        s_ai->immovable = false; s_ai->ai_goto.on = false; s_ai->combat.alive = true; s_ai->combat.disabled = false;
        s_ai->system = s_p0->system;
        s_blk->system = s_p0->system;
        s_p0->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        s_p0->flight.pos = {50000, 50000, 55000};
        s_p0->flight.vel = {0, 0, 0};
        s_p0->flight.target_vel = {0, 0, 0};
        // the attacker starts with travel +z towards target p0; foreign ship blk stands at +x in the approach corridor
        s_ai->flight.pos = {50000, 50000, 50000};
        s_ai->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        s_ai->flight.vel = {0, 0, 300};
        s_ai->flight.target_vel = {0, 0, 300};
        s_blk->flight.pos = {50020, 50000, 50900};
        s_blk->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        s_blk->flight.vel = {0, 0, 0};
        s_blk->flight.target_vel = {0, 0, 0};

        sc::Script* s = Ops::script0(e);
        CHECK(s != nullptr);
        if (!s) return 0.0;
        auto act = [&](const char* cmd, const sc::Cell& arg) {
            s->push(sc::Cell::integer(sfa::engine::to_handle(ai)));
            s->push(s->new_string(cmd));
            s->push(arg);
            s->push(sc::Cell::integer(0));
            CHECK(Ops::op(e, *s, 0x80a7));
        };
        if (ca_off) act("caOff", sc::Cell::integer(0));
        // FaceAndShoot uses maneuver_rules().update_coords (0x49ad42) with reference = target ship
        act("faceandshoot", sc::Cell::integer(sfa::engine::to_handle(p0)));
        for (uint32_t end = t + 1500; t < end; t += 20) e.update(t);
        return e.debug_ship(ai)->flight.pos[0] - 50000.0;
    };
    const double dx_avoid = run_case(false);
    const double dx_caoff = run_case(true);
    std::fprintf(stderr, "RUpdateShipCoords: free %.3f, caOff %.3f\n", dx_avoid, dx_caoff);
    CHECK(dx_avoid < -5.0);
    CHECK(std::fabs(dx_caoff) < 1.0);
}

TEST("State observer 0x5101c0 / shipdisablehandler 0x419340: passes (ship, 1) on failure and (ship, 0) on Restore::Undisable 0x52b020 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    namespace sc = sfa::script;
    // minimal .INT with globals [handle, state, count], start and two parameter callback cb(handle, state)
    auto w16 = [](std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); };
    auto w32 = [&](std::vector<uint8_t>& v, uint32_t x) { w16(v, uint16_t(x >> 16)); w16(v, uint16_t(x)); };
    auto pushi = [&](std::vector<uint8_t>& v, int32_t x) { w16(v, 0xC001); w32(v, uint32_t(x)); };
    auto op = [&](std::vector<uint8_t>& v, uint16_t o) { w16(v, o); };

    const std::string names = std::string("..\0start\0cb\0", 12);
    const uint32_t codestart = 0x2a + 4 + 3 * 24 + 4 + uint32_t(names.size()) + 8 + 4;
    std::vector<uint8_t> start_code;
    op(start_code, 0x802c);                                                // set_gbase
    for (int i = 0; i < 3; ++i) pushi(start_code, 0);                      // globals 0..2
    op(start_code, 0x801c);                                                // ret → 0x12 (halt)
    const uint32_t cb_start = codestart + uint32_t(start_code.size());
    std::vector<uint8_t> cb_code;
    op(cb_code, 0x802b);                                                   // enter
    pushi(cb_code, 0); op(cb_code, 0x8032); pushi(cb_code, 0); op(cb_code, 0x8013);   // g0 = local 0 (handle)
    pushi(cb_code, 1); op(cb_code, 0x8032); pushi(cb_code, 1); op(cb_code, 0x8013);   // g1 = local 1 (state)
    pushi(cb_code, 2); op(cb_code, 0x8012); pushi(cb_code, 1); op(cb_code, 0x8039); pushi(cb_code, 2); op(cb_code, 0x8013);   // g2 += 1
    pushi(cb_code, 0); op(cb_code, 0x800d); op(cb_code, 0x8019); op(cb_code, 0x802a); op(cb_code, 0x8029); op(cb_code, 0x800c); op(cb_code, 0x801c);

    std::vector<uint8_t> img;
    op(img, 0x8002); pushi(img, 0x12); op(img, 0x800d); pushi(img, int32_t(codestart)); op(img, 0x8004);
    while (img.size() < 0x12) img.push_back(0);
    op(img, 0x8010);
    while (img.size() < 0x2a) img.push_back(0);
    w32(img, 3);
    auto entry = [&](uint32_t noff, uint32_t s) { w32(img, noff); w32(img, 0); w32(img, 0); w32(img, 0); w32(img, s); w32(img, 0); };
    entry(0, 0); entry(3, codestart); entry(9, cb_start);
    w32(img, uint32_t(names.size()));
    img.insert(img.end(), names.begin(), names.end());
    w32(img, 0xFFFFFFFF); w32(img, 0);
    img.insert(img.end(), 4, 0);
    img.insert(img.end(), start_code.begin(), start_code.end());
    img.insert(img.end(), cb_code.begin(), cb_code.end());

    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    Ops::host(e).set_resolver([&](const std::string&) { return img; });
    sc::Script* cb = Ops::host(e).load("cb_disable_probe.int");
    CHECK(cb != nullptr);
    if (!cb) return;
    cb->run(1000);

    const int h = Ops::load_ship(e, "Federation Shuttle");
    CHECK(h >= 0);
    if (h < 0) return;
    auto* sh = e.debug_ship(h);
    CHECK(sh != nullptr && !sh->combat.disabled);

    cb->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    cb->push(sc::Cell::integer(2));                                        // procedure cb
    CHECK(Ops::op(e, *cb, 0x80fb));                                        // shipdisablehandler
    CHECK(int32_t(cb->debug_global(2).v) == 0);

    // disable: shipdisableresource 0x8137 on \"Disabler\" (disable flag) triggers failure + (handle, 1)
    cb->push(sc::Cell::integer(sfa::engine::to_handle(h)));
    cb->push(cb->new_string("Disabler"));
    CHECK(Ops::op(e, *cb, 0x8137));
    CHECK(sh->combat.disabled);
    CHECK(int32_t(cb->debug_global(2).v) == 1);
    CHECK(int32_t(cb->debug_global(0).v) == int32_t(sfa::engine::to_handle(h)));
    CHECK(int32_t(cb->debug_global(1).v) == 1);
    CHECK(count(e, "0x5101c0") == 0);

    // undisable: restore all failed Disable/DisableWithShip resources by shipenableresource 0x8138 → (handle, 0)
    std::vector<std::string> res_names;
    for (const auto& r : sh->power.res)
        if ((r.dflags & (sfa::game::kResDisable | sfa::game::kResDisableWithShip)) && r.destroyed)
            res_names.push_back(r.name);
    CHECK(!res_names.empty());
    for (const auto& nm : res_names) {
        cb->push(sc::Cell::integer(sfa::engine::to_handle(h)));
        cb->push(cb->new_string(nm));
        CHECK(Ops::op(e, *cb, 0x8138));
    }
    CHECK(!sh->combat.disabled);
    CHECK(int32_t(cb->debug_global(2).v) == 2);
    CHECK(int32_t(cb->debug_global(0).v) == int32_t(sfa::engine::to_handle(h)));
    CHECK(int32_t(cb->debug_global(1).v) == 0);
    CHECK(count(e, "no longer disabled") == 1);
    CHECK(count(e, "0x5101c0") == 0);
}

TEST("Campaign: missed mission 1 (SayFail, <= 75) sets no replay flag, does not advance and starts mission 1 again (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/CONTROL.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("control.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44);
    run(400);
    CHECK(count(e, "mainmenu(set 2)") == 1);
    auto click_weiter = [&] {
        e.mouse_move(520, 273);
        e.mouse_button(520, 273, true, 1);
        e.mouse_button(520, 273, false, 1);
    };
    click_weiter();
    run(800);
    CHECK(count(e, "Setting current mission to 1") == 1);
    e.key(44); click_option(e, 0);
    run(1500);
    e.key(44);
    run(5000);
    e.key(41);
    run(1000);
    CHECK(e.debug_call("m01x.int", "debriefing"));
    run(200);
    e.key(44); click_option(e, 0);
    run(600);
    CHECK(count(e, "endDeBriefing") >= 1);
    CHECK(count(e, "g01x.int:start op_history") == 2);
    CHECK(count(e, "mainmenu(set 2)") == 2);
    CHECK(count(e, "mission m01x.int flag 1") == 0);
    CHECK(count(e, "Setting current mission to 2") == 0);
    click_weiter();
    run(800);
    CHECK(count(e, "Setting current mission to 1") == 2);
}

TEST("simstop (mission end/restart): active tractor beam, warp, sub menu and system state are cleared (0x4432e0 / 0x53e4f0, only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int me = e.player();
    CHECK(me >= 0);
    if (me < 0) return;
    const int tow = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(tow >= 0);
    if (tow < 0) return;
    auto& sh = EngineOps::ships(e)[size_t(me)];
    auto& to = EngineOps::ships(e)[size_t(tow)];
    to.system = sh.system;
    to.flight.pos = {sh.flight.pos[0] + sh.flight.rot[2] * 1000, sh.flight.pos[1] + sh.flight.rot[5] * 1000, sh.flight.pos[2] + sh.flight.rot[8] * 1000};
    to.flight.vel = {0, 0, 0};
    { sfa::game::DamageOutcome out; sfa::game::disable_ship(to.power, out); to.combat.disabled = true; }
    sh.combat.target = tow;
    run(500);
    e.key(23);   // T: switch on the tractor beam
    run(3000);
    CHECK(sh.combat.tractor_target == tow);
    CHECK(e.debug_tractor_beam_count() >= 1);
    e.key(60);   // F3: switch on FullView
    run(100);
    CHECK(e.debug_active_screen() == "fullview");
    (void)e.frame();   // fill cockpit_view_.buffers with the tractor beam
    e.key(4);    // a: open the sub menu
    run(100);
    CHECK(e.debug_submenu() != nullptr);
    e.debug_cmd("con warp s1222");
    run(200);
    CHECK(e.debug_warp_running());
    e.debug_sim_stop();
    CHECK(e.debug_tractor_beam_count() == 0);
    CHECK(e.debug_submenu() == nullptr);
    CHECK(!e.debug_warp_running());
    CHECK(!e.space_switch());
    CHECK(e.debug_active_screen() != "fullview");
    CHECK(e.debug_history_size() == 0);
    CHECK(e.debug_radar_display() == 0);
    CHECK(e.debug_view_fov() == 1.0471976f);
    e.debug_sim_start();
    run(200);
    CHECK(e.debug_tractor_beam_count() == 0);
}

TEST("Mission 2 buoy & photon targeting: tractor on a moving buoy, target mode without NaN, 1x lead over real ticks and blind shot lifetime (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace g = sfa::game;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    auto& ships = EngineOps::ships(e);
    const int pi = e.player();
    int bi = -1;
    for (size_t i = 0; i < ships.size(); ++i) if (ships[i].name == "Artifact Bouy 1") bi = int(i);
    CHECK(pi >= 0 && bi >= 0);
    if (pi < 0 || bi < 0) return;
    CHECK(e.debug_request_alert(0));
    run(1500);
    auto& p = ships[size_t(pi)];
    auto& buoy = ships[size_t(bi)];
    // 1) moving buoy (v = 400 ≥ kTractorFastSpeed = 40) directly ahead of the player: a freshly loaded tractor beam has +0x30 = demand → no false kTractorFast
    buoy.system = p.system;
    buoy.hidden = false;
    buoy.friendly = false;
    buoy.ai_action = "off";
    p.flight.pos = {50000, 10000, 20000};
    p.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    p.flight.vel = {0, 0, 400}; p.flight.target_vel = {0, 0, 400};
    buoy.flight.pos = {50000, 10000, 20800};
    buoy.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    buoy.flight.vel = {0, 0, 400}; buoy.flight.target_vel = {0, 0, 400};
    run(100);
    p.combat.target = bi;
    e.key(23);   // T: switch on the tractor beam
    run(2000);
    CHECK(p.combat.tractor_target == bi);
    e.key(23);   // T: release again
    run(100);
    CHECK(p.combat.tractor_target == -1);
    // 2) photons in target mode (crosshairs) on a rotated axis (Grissom bank collinear): hits the resting buoy instead of turning away by 20°
    auto rot_y = [](double a) -> g::Mat3 { const double c = std::cos(a), s = std::sin(a); return {c, 0, s, 0, 1, 0, -s, 0, c}; };
    auto rot_x = [](double a) -> g::Mat3 { const double c = std::cos(a), s = std::sin(a); return {1, 0, 0, 0, c, -s, 0, s, c}; };
    const g::Mat3 R1 = g::mat_mul(rot_y(1.1), rot_x(0.4));
    const g::Mat3 R2 = g::mat_mul(rot_y(-0.7), rot_x(-0.3));
    const g::Vec3 fwd{R1[2], R1[5], R1[8]};
    auto setup = [&](bool aim_mode, double buoy_vz) {
        buoy.combat.alive = true; buoy.combat.dying = false; buoy.combat.hull = 1.0;
        buoy.power = g::build_power_net(buoy.def);
        p.flight.pos = {50000, 10000, 20000}; p.flight.rot = R1;
        p.flight.vel = {0, 0, 0}; p.flight.target_vel = {0, 0, 0}; p.flight.ang = {0, 0, 0}; p.flight.accel = {0, 0, 0};
        buoy.flight.pos = {50000 + fwd[0] * 1000, 10000 + fwd[1] * 1000, 20000 + fwd[2] * 1000};
        buoy.flight.rot = R2;
        buoy.flight.vel = {0, 0, buoy_vz}; buoy.flight.target_vel = {0, 0, float(buoy_vz)}; buoy.flight.ang = {0, 0, 0}; buoy.flight.accel = {0, 0, 0};
        p.combat.target = bi; p.combat.aim_photon = aim_mode; p.combat.torpedoes = 50; p.combat.photon_lock_until = 0;
        for (auto& b : p.combat.photon_banks) b.ready_ms = 0;
        EngineOps::torpedoes(e).clear();
    };
    setup(true, 0.0);
    run(150);
    const size_t l0 = e.log().size();
    e.debug_fire(true);
    CHECK(EngineOps::torpedoes(e).size() == 1);
    run(500);
    bool hit1 = false;
    for (size_t i = l0; i < e.log().size(); ++i) if (e.log()[i].find("hit: Artifact Bouy 1") != std::string::npos) hit1 = true;
    CHECK(hit1);
    // 3) auto lead on a moving buoy over real ticks (0x51f760 after the movement → 1× instead of 2× travel): hits
    setup(false, 400.0);
    run(150);
    const size_t l1 = e.log().size();
    e.debug_fire(true);
    CHECK(EngineOps::torpedoes(e).size() == 1);
    const int prev_lead = p.combat.photon_banks[0].lead_ms;
    CHECK(prev_lead > 0);
    run(500);
    bool hit2 = false;
    for (size_t i = l1; i < e.log().size(); ++i) if (e.log()[i].find("hit: Artifact Bouy 1") != std::string::npos) hit2 = true;
    CHECK(hit2);
    // 4) blind shot without target after a short targeted shot: the old lead_ms is cleared (full lifetime ship+0x17c, 0x5018b2)
    p.combat.target = -1;
    p.combat.aim_photon = false;
    p.combat.photon_lock_until = 0;
    for (auto& b : p.combat.photon_banks) b.ready_ms = 0;
    EngineOps::torpedoes(e).clear();
    e.debug_fire(true);
    CHECK(EngineOps::torpedoes(e).size() == 1);
    if (!EngineOps::torpedoes(e).empty()) {
        CHECK(p.combat.photon_banks[0].lead_ms == 0);
        CHECK(EngineOps::torpedoes(e).back().life > 25.0);
    }
}

TEST("Info lines (0x40a621/0x416460): at most 3 visible lines on the screen, all lines stay in the history (up to 99) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    const size_t h0 = EngineOps::history_log_size(e);
    for (int i = 1; i <= 7; ++i) EngineOps::add_info(e, "Brady", "Message " + std::to_string(i));
    CHECK(EngineOps::info_lines(e) == 3);   // 0x40a621: [0x5f6fa0] = 3; 0x416460 each time throws out the oldest visible line
    CHECK(EngineOps::info_line_text(e, 0) == "Brady:  Message 5");
    CHECK(EngineOps::info_line_text(e, 1) == "Brady:  Message 6");
    CHECK(EngineOps::info_line_text(e, 2) == "Brady:  Message 7");
    CHECK(EngineOps::history_log_size(e) == h0 + 7);   // the history keeps all 7 lines
}

TEST("Mission 2 surrender (0x407b4b/0x42f9b0): call_delayed(0, funcKhyzagSurrender) after a natural end of dialog fires at once instead of delayed by the dialog duration (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m02/M02MC003.MVE")) SKIP("no films m02");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(1500);
    sfa::script::Script* s0 = nullptr;
    for (size_t k = 0; k < EngineOps::host(e).count(); ++k)
        if (EngineOps::host(e).at(k)->name == "m02x.int") s0 = EngineOps::host(e).at(k);
    CHECK(s0 != nullptr);
    if (!s0) return;
    // state as in the Onyx sector after hailing the Khyzag: global[78] = 1 (buoy done), global[34] = 0, khyzagTalkDlgStub by call_delayed(0)
    int khyzag_stub = -1;
    for (size_t i = 0; i < s0->file().procs.size(); ++i)
        if (s0->file().procs[i].name == "khyzagTalkDlgStub") khyzag_stub = int(i);
    CHECK(khyzag_stub >= 0);
    if (khyzag_stub < 0) return;
    s0->debug_set_global(78, 1);
    s0->debug_set_global(34, 0);
    s0->debug_set_global(68, 0);
    s0->call_sync(uint32_t(khyzag_stub));   // starts KhyzagTalkDlg → sayrun (blocks the script in a modal dialog)
    CHECK(e.dialog_active());
    // stay 10 s in the dialog (ev_paused_ = true, so that a wrong shift_timed produces a delay clearly > 10 s)
    run(200);
    e.key(44);   // skip the opening film M02MC001, so that options are clickable (dialog_options_pending == false)
    run(10000);
    CHECK(e.dialog_active());
    int ox = 0, oy = 0;
    CHECK(e.dialog_option_point(1, ox, oy));
    // choose option 1 (kdiag2: global[68] = 1, saygoto \"G5\" with M02MC003.MVE) and let the film run NATURALLY (without space bar) to the end
    click_option(e, 1);
    CHECK(e.dialog_active());
    for (int i = 0; i < 600 && e.dialog_active(); ++i) run(50);
    CHECK(!e.dialog_active());
    CHECK(s0->debug_global(68).v == 1);
    // funcKhyzagSurrender (call_delayed(0) right after sayrun) must fire within 500 ms — NOT only after >= 10 s!
    run(500);
    CHECK(s0->debug_global(34).v == 1);
    CHECK(count(e, "radio (") >= 1);
    bool got_follow = false;
    for (const auto& l : e.log()) if (l.find("Khyzag folgt") != std::string::npos || l.find("follows") != std::string::npos) got_follow = true;
    CHECK(got_follow);
}

TEST("Save menu: slots are loaded at once when menu 3 is opened again (menu_list_for_ reset) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    const std::string reload_dir = (std::filesystem::temp_directory_path() / "sfa_test_menu_reload").string();
    e.set_save_dir(reload_dir);
    std::filesystem::remove_all(reload_dir);
    e.start("m01x.int");
    sfa::script::Script* s0 = EngineOps::script0(e);
    CHECK(s0 != nullptr);
    if (!s0) return;
    EngineOps::start_menu(e, *s0, 1, 3);
    CHECK(e.debug_menu() != nullptr);
    CHECK(e.debug_menu()->current() == 3);
    CHECK(e.debug_menu()->list().size() == 48);   // filled at once, without changing the page first
    EngineOps::finish_menu(e);                    // close the menu (finish_menu resets menu_list_for_)
    CHECK(e.debug_menu() == nullptr);
    EngineOps::start_menu(e, *s0, 1, 3);          // open the same save menu (3) again
    CHECK(e.debug_menu() != nullptr);
    CHECK(e.debug_menu()->current() == 3);
    CHECK(e.debug_menu()->list().size() == 48);   // must not stay empty because of an old menu_list_for_ == 3
    std::filesystem::remove_all(reload_dir);
}

TEST("Cloaking ship (0x51e2b1/0x528751/0x5288cd: 0x12400005): stays targetable during the cloaking (bit 2), target lost only at full cloak (bit 4) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    const int bop = EngineOps::load_ship(e, "Bird of Prey");
    CHECK(bop >= 0);
    if (bop < 0) return;
    auto& ships = EngineOps::ships(e);
    ships[size_t(bop)].system = ships[size_t(p)].system;
    ships[size_t(bop)].friendly = false;
    ships[size_t(bop)].flight.pos = {ships[size_t(p)].flight.pos[0] + 1500.0, ships[size_t(p)].flight.pos[1], ships[size_t(p)].flight.pos[2]};
    ships[size_t(p)].combat.target = bop;
    EngineOps::cloak(e, bop);               // Bird of Prey switches cloak on (activation time 1000 ms, then cloaking bit 2)
    run(1100);
    CHECK(ships[size_t(bop)].cloak == 2);
    run(500);                               // still in the middle of cloaking (cloak == 2, shields off, still visible for ~3 s)
    CHECK(ships[size_t(bop)].cloak == 2);
    CHECK(ships[size_t(p)].combat.target == bop);   // target lock stays (0x51e2b1: & 0x12400005)
    ships[size_t(p)].combat.target = -1;
    e.debug_cmd("con action 119");          // next enemy (0x528720: & 0x12600005) finds the cloaking ship
    CHECK(ships[size_t(p)].combat.target == bop);
    run(5000);                              // now fully cloaked (cloak == 4) → target is lost
    CHECK(ships[size_t(bop)].cloak == 4);
    CHECK(ships[size_t(p)].combat.target != bop);
}

TEST("M12X restart (myExitThing -1): become (0x42e450) + init_globals (0x42aa20) discard the old DrakeKilled call_delayed completely (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m12x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto skip_intro = [&] {
        for (int k = 0; k < 12; ++k) {
            if (k % 2) e.key(57); else e.key(44);
            run(500);
        }
    };
    skip_intro();
    CHECK(e.player() >= 0);
    // trigger DrakeDistressFunc → makes mission objective \"Save D\" visible and schedules DrakeKilled by call_delayed(80 s)
    CHECK(e.debug_call("m12x.int", "DrakeDistressFunc"));
    run(200);
    CHECK(count(e, "objective visible:") >= 1);

    // open the pause menu by ESC (sets global[13] = \"m12x.int\" as in the real game), then RESTART → myExitThing(-1)
    // runs init_globals|init_globals|simstop|become(\"m12x.int\")
    e.key(41);
    run(500);
    CHECK(count(e, "mainmenu(set 1)") >= 1);
    EngineOps::finish_menu(e);
    auto is_m12 = [](const std::string& nm) {
        std::string lo = nm;
        for (char& c : lo) c = char(std::tolower(static_cast<unsigned char>(c)));
        return lo == "m12x.int";
    };
    auto find_m12 = [&]() -> sfa::script::Script* {
        for (size_t i = 0; i < EngineOps::host(e).count(); ++i) {
            auto* s = EngineOps::host(e).at(i);
            if (is_m12(s->name) && !s->removed()) return s;
        }
        return nullptr;
    };
    sfa::script::Script* old_s = find_m12();
    CHECK(old_s != nullptr);
    if (!old_s) return;
    int my_exit = -1;
    for (size_t i = 0; i < old_s->file().procs.size(); ++i)
        if (old_s->file().procs[i].name == "myExitThing") { my_exit = int(i); break; }
    CHECK(my_exit >= 0);
    if (my_exit < 0) return;
    old_s->invoke(uint32_t(my_exit), {sfa::script::Cell::integer(-1)});
    run(400);
    // the old m12x.int must have been removed at once by become(0x8009 → exit); only a new m12x.int may be alive
    int m12_active = 0;
    for (size_t i = 0; i < EngineOps::host(e).count(); ++i) {
        auto* s = EngineOps::host(e).at(i);
        if (is_m12(s->name) && !s->removed()) ++m12_active;
    }
    CHECK(old_s->removed());
    CHECK(m12_active == 1);
    CHECK(find_m12() != old_s);

    const int obj_before = count(e, "objective visible:");
    const int state_before = count(e, "objective Save D: state");
    const int drake_boom_before = count(e, "blowup");
    skip_intro();
    // wait 90 seconds at the starbase (longer than the 80 s from the old DrakeDistressFunc):
    // nothing from the aborted run may fire any more!
    run(90000);
    CHECK(count(e, "objective visible:") == obj_before);
    CHECK(count(e, "objective Save D: state") == state_before);
    CHECK(count(e, "blowup") == drake_boom_before);
}

TEST("Shield HUD (0x51b280–0x51b3e8): ShieldTop and ShieldBottom are rendered through GFX/TOP.PCX and GFX/BOT.PCX and dimmed (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT") || !std::filesystem::exists("gamefiles/cd1-data/GFX/TOP.PCX")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    e.debug_cmd("con view full");
    CHECK(e.debug_request_alert(0));
    run(8000);   // alert level red: all 6 shield segments on the grid
    auto* pl = e.debug_ship(e.player());
    CHECK(pl != nullptr);
    if (!pl) return;
    const int r_top = pl->power.find("ShieldTop");
    const int r_bot = pl->power.find("ShieldBottom");
    CHECK(r_top >= 0 && r_bot >= 0);
    if (r_top < 0 || r_bot < 0) return;
    pl->power.res[size_t(r_top)].online = true;
    pl->power.res[size_t(r_bot)].online = true;
    pl->combat.shield[0] = 1.0;
    pl->combat.shield[5] = 1.0;

    // pixel comparison in the own damage window (myDamage lies bottom left: x ∈ [0,182), y ∈ [370,480))
    auto diff_damage = [](const sfa::formats::Rgba& a, const sfa::formats::Rgba& b) {
        size_t n = 0;
        for (int y = 370; y < 480; ++y)
            for (int x = 0; x < 182; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (a.data[i] != b.data[i] || a.data[i + 1] != b.data[i + 1] || a.data[i + 2] != b.data[i + 2]) ++n;
            }
        return n;
    };
    const auto f_all = e.frame();
    pl->power.res[size_t(r_top)].online = false;
    const auto f_notop = e.frame();
    CHECK(diff_damage(f_all, f_notop) > 50);

    pl->power.res[size_t(r_top)].online = true;
    pl->power.res[size_t(r_bot)].online = false;
    const auto f_nobot = e.frame();
    CHECK(diff_damage(f_all, f_nobot) > 50);
    CHECK(diff_damage(f_notop, f_nobot) > 50);

    pl->power.res[size_t(r_bot)].online = true;
    pl->combat.shield[0] = 0.1;
    const auto f_dim = e.frame();
    CHECK(diff_damage(f_all, f_dim) > 50);
}

TEST("Auxiliary power (0x4103a0 / 0x51db80 / 0x51b9d9): switches on the emergency generator with a damaged resource and off automatically with an empty repair list (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    e.debug_cmd("con view full");   // has the sub menu widget (precondition of action 47, 0x43a510)
    run(200);
    auto* pl = e.debug_ship(e.player());
    CHECK(pl != nullptr);
    if (!pl) return;
    const int r_sen = pl->power.find("Sensors");
    CHECK(r_sen >= 0 && pl->power.gens.size() >= 2);
    if (r_sen < 0 || pl->power.gens.size() < 2) return;

    // 1. undamaged ship: action 47 (auxiliary drive / power) must switch on nothing
    e.debug_cmd("con action 47");
    CHECK(!sfa::game::emergency_active(pl->power));
    CHECK(pl->power.gens[1].used == 0);

    // 2. damage the sensors (to 0.20 health, demand 500 → requires 2500 > primary limit 2000 of the GRIS):
    // the repair tick must set power.res[r_sen].repairing = true; then action 47 switches on the secondary line
    sfa::game::res_change_health(pl->power, r_sen, -0.80);
    run(600);
    CHECK(pl->power.res[size_t(r_sen)].repairing);
    const int del_before = sfa::game::power_delivered(pl->power, r_sen);
    e.take_sounds();
    e.debug_cmd("con action 47");
    CHECK(sfa::game::emergency_active(pl->power));
    CHECK(pl->power.gens[1].used > 0);
    CHECK(sfa::game::power_delivered(pl->power, r_sen) > del_before);
    auto has_sfx = [&](const std::string& name) {
        for (const auto& s : e.take_sounds()) if (s.name.find(name) != std::string::npos) return true;
        return false;
    };
    CHECK(has_sfx("emerpowr"));

    // 3. raise the sensors to 0.99 and let them be repaired to 1.0 in the next repair tick:
    // an empty repair list (0x51b9d9) must switch auxiliary power off automatically and play powrdown.sfx
    sfa::game::res_change_health(pl->power, r_sen, 0.99 - double(pl->power.res[size_t(r_sen)].health));
    pl->res["sensors"].repair_ms = 500.0;
    run(1200);
    CHECK(pl->power.res[size_t(r_sen)].health >= 1.f);
    CHECK(!pl->power.res[size_t(r_sen)].repairing);
    CHECK(!sfa::game::emergency_active(pl->power));
    CHECK(pl->power.gens[1].used == 0);
    CHECK(has_sfx("powrdown"));
}

TEST("Repair (shield bottleneck): a destroyed shield (flag 8) switches on automatically when power is free again, after 34 % and at 100 % too; a manually switched off one stays off (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m12x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 12; ++k) { if (k % 2) e.key(57); else e.key(44); run(500); }
    e.debug_request_alert(0);   // red alert (shields online)
    run(1000);
    auto* pl = e.debug_player();
    CHECK(pl != nullptr);
    if (!pl) return;
    const int r_top = pl->power.find("ShieldTop");
    const int r_sh = pl->power.find("Shields");
    CHECK(r_top >= 0 && r_sh >= 0 && !pl->power.gens.empty());
    if (r_top < 0 || r_sh < 0 || pl->power.gens.empty()) return;
    auto& top = pl->power.res[size_t(r_top)];
    auto& g0 = pl->power.gens[0];
    CHECK(pl->power.res[size_t(r_sh)].online && top.online);

    // case 1: shield failed by damage (held = true), while the main generator is at capacity up to 65 % health;
    // after that power is freed → the next repair step switches the shield online again automatically (no sticking until 100 %)
    top.online = false;
    top.destroyed = true;
    top.held = true;
    top.health = 0.65f;
    sfa::game::res_change_health(pl->power, r_top, 0.0);
    const int saved_used = g0.used;
    g0.used = g0.max - 100;   // bottleneck: 100 * 0.66 = 66 < 500 → switching on still fails
    pl->res["shieldtop"].repair_ms = 500.0;
    run(600);
    CHECK(!top.online && top.held);
    g0.used = saved_used;     // bottleneck solved (e.g. thrust reduced): was_ok would already be true, flag 8 saves the switching on again
    run(600);
    CHECK(top.online && !top.held);

    // case 2: the shield reaches 100 % during the bottleneck, power is freed only afterwards → tick_repairs switches it on again
    top.online = false;
    top.held = true;
    top.health = 1.0f;
    sfa::game::res_change_health(pl->power, r_top, 0.0);
    g0.used = g0.max - 100;
    run(600);
    CHECK(!top.online && top.held);
    g0.used = saved_used;
    run(600);
    CHECK(top.online && !top.held);

    // case 3: a manually switched off shield (held = false) at 80 % health stays off during the repair
    top.online = false;
    top.held = false;
    top.health = 0.80f;
    sfa::game::res_change_health(pl->power, r_top, 0.0);
    run(1200);
    CHECK(!top.online && !top.held && top.health > 0.80f);
}

TEST("Mission 4 (M13X): cutscene of the science officer (AlexRuthReadyB, named first node 'n5e' / M13SC001) and dialog of several nodes (KumasSpeechDialog 'n36a' → 'n36c' / M13KM001) run as in the original (0x42673a → 0x4076e8) (only with game data and films)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M13X.INT")) SKIP("no game data");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m13/M13SC001.MVE")) SKIP("no film M13SC001");
    if (!std::filesystem::exists("gamefiles/cd-movies/movies/m13/M13KM001.MVE")) SKIP("no film M13KM001");
    Engine e("gamefiles/cd1-data");
    e.start("m13x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 12; ++k) { if (k % 2) e.key(57); else e.key(44); run(500); }
    CHECK(!e.dialog_active());
    (void)e.take_sounds();

    // 1. AlexRuthReadyB: mmsayoptionx('n5e', str 61, 'M13SC001') + sayrun (without unnamed node 0)
    CHECK(e.debug_call("m13x.int", "AlexRuthReadyB"));
    run(100);
    CHECK(e.dialog_active());
    CHECK(e.sounds_paused());
    CHECK(count(e, "film: M13SC001.MVE") == 1);
    bool film_audio = false;
    for (const auto& sp : e.take_sounds()) if (sp.name == "film:m13sc001") film_audio = true;
    CHECK(film_audio);

    // picture check: film centre not black, upper strip (0..59) black (no HUD, no info line over the film: 0x4091c9 → 0x40abe0)
    const auto f0 = e.frame();
    int mid_lit = 0, top_lit = 0;
    for (int y = 120; y < 360; ++y) for (int x = 100; x < 540; ++x) {
        const uint8_t* p = &f0.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (p[0] | p[1] | p[2]) ++mid_lit;
    }
    for (int y = 0; y < 58; ++y) for (int x = 0; x < 640; ++x) {
        const uint8_t* p = &f0.data[(size_t(y) * 640 + size_t(x)) * 4];
        if (p[0] | p[1] | p[2]) ++top_lit;
    }
    CHECK(mid_lit > 1000);
    CHECK(top_lit == 0);

    // after aborting by space bar the script runs on behind sayrun and queues M13CA007 (\"Sturek's plan\") + M13CO002
    e.key(44);
    run(200);
    CHECK(!e.dialog_active());
    CHECK(!e.sounds_paused());
    for (int i = 0; i < 120 && count(e, "Stureks Plan") == 0; ++i) run(100);
    CHECK(count(e, "Stureks Plan") >= 1);

    // 2. KumasSpeechDialog: named first node 'n36a' (sound M12CO009) → forwarding 'n36c' (film M13KM001.MVE)
    CHECK(e.debug_call("m13x.int", "KumasSpeechDialog"));
    run(100);
    CHECK(e.dialog_active());
    e.key(44);   // skip node 'n36a' (M12CO009) → forwarding to 'n36c' (M13KM001)
    run(200);
    CHECK(e.dialog_active());
    CHECK(count(e, "film: M13KM001.MVE") == 1);
    e.key(44);
    run(200);
    CHECK(!e.dialog_active());
}

TEST("M17: if the Oberon (AI) fires, the shot calls its use handler s01Global00PrimaryUse with the target (0x525e40 → usePhasers 0x51c220 → 0x51c270); global[54] = 1 permits disabling the Oberon (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m17x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } run(700); }
    CHECK(e.debug_call("m17x.int", "ssBeginEgeus"));   // arrival at Egeus: setusehandler(Oberon, getprimaryname, s01Global00PrimaryUse) at 0x012c68
    for (int k = 0; k < 10; ++k) { e.key(44); run(500); }
    sfa::script::Script* s0 = nullptr;
    for (size_t k = 0; k < EngineOps::host(e).count(); ++k)
        if (EngineOps::host(e).at(k)->name == "m17x.int") s0 = EngineOps::host(e).at(k);
    auto* p = e.debug_player();
    int ob = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "USS Oberon") ob = i;
    CHECK(s0 != nullptr && p != nullptr && ob >= 0);
    if (!s0 || !p || ob < 0) return;
    CHECK(EngineOps::use_handlers(e).count(std::to_string(ob) + ":phasers") == 1);
    auto* o = e.debug_ship(ob);
    o->system = p->system;
    // Oberon 3 radii behind the player, facing (+z) them
    const double dist = 3.0 * o->radius;
    o->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    o->flight.pos = {p->flight.pos[0], p->flight.pos[1], p->flight.pos[2] - dist};
    o->flight.vel = {0, 0, 0};
    for (auto& h : o->hist_pos) h = o->flight.pos;
    for (auto& h : o->hist_rot) h = o->flight.rot;
    o->combat.target = e.player();
    o->cloak |= 0x10;   // fully decloaked (0x4f39e2)
    for (auto& r : o->power.res) if (r.name == "Phasers" || r.name.find("Bank") != std::string::npos) r.online = true;   // as at red (RedAlert: Phasers)
    for (auto& b : o->combat.phaser_banks) b.ready_ms = 0;
    o->combat.phaser_lock_until = 0;
    s0->debug_set_global(54, 0);
    EngineOps::fire_phasers(e, ob);
    CHECK(s0->debug_global(54).v == 1);   // s01Global00PrimaryUse: target == pShipO → global[54] = 1 (before, only called for the player ship)
}

TEST("M17: GotCodesC lowers the shields of the Oberon with modifyresource (0x4326d0 → 0x510e60 in the power grid), then the transporter beams the supervisor (PlayerTransUse: global[50] = 1) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m17x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } run(700); }
    CHECK(e.debug_call("m17x.int", "ssBeginEgeus"));
    for (int k = 0; k < 10; ++k) { e.key(44); run(500); }
    sfa::script::Script* s0 = nullptr;
    for (size_t k = 0; k < EngineOps::host(e).count(); ++k)
        if (EngineOps::host(e).at(k)->name == "m17x.int") s0 = EngineOps::host(e).at(k);
    auto* p = e.debug_player();
    int ob = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "USS Oberon") ob = i;
    CHECK(s0 != nullptr && p != nullptr && ob >= 0);
    if (!s0 || !p || ob < 0) return;
    auto* o = e.debug_ship(ob);
    o->system = p->system;
    const int os = o->power.find("Shields"), ps = p->power.find("Shields");
    CHECK(os >= 0 && ps >= 0);
    if (os < 0 || ps < 0) return;
    for (auto& r : o->power.res) if (r.name.rfind("Shield", 0) == 0) r.online = true;   // Oberon with shields
    p->power.res[size_t(ps)].online = true;                                             // own shields up → branch modifyresource(Oberon, \"Shields\", 0)
    CHECK(e.debug_call("m17x.int", "GotCodesC"));
    run(500);
    CHECK(!o->power.res[size_t(os)].online);
    CHECK(s0->debug_global(72).v == 1);
    // player 1000 in front of the Oberon, target Oberon, transporter (key i, 0x51c8c0)
    p->flight.pos = {o->flight.pos[0], o->flight.pos[1], o->flight.pos[2] + 1000};
    p->combat.target = ob;
    s0->debug_set_global(51, 0);
    CHECK(EngineOps::transporter_use(e) == 0);
    run(200);
    CHECK(s0->debug_global(50).v == 1);   // PlayerTransUse: supervisor on board
}

TEST("Target picture .rad (0x440d90, branch 0x442da9): folder from the file name up to the first '_' – Ezili (MEL2, M20 Vigilantes4) names mel.rad and mel_*.rad from ships/mel/damage (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SHIPS/MEL2/MEL2.SHP")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    CHECK(EngineOps::rad_image(e, "mel.rad") != nullptr);       // base picture, before that ships/mel2/damage/mel.pcx (missing)
    CHECK(EngineOps::rad_image(e, "mel_hul.rad") != nullptr);   // section
    CHECK(EngineOps::rad_image(e, "nc_pho.rad") != nullptr);    // Tenkai Star: folder = ship folder as before
    CHECK(EngineOps::rad_image(e, "mel2_for") != nullptr);      // shield mask \"%s_%s.rad\" (0x51b380) with ship id
}

TEST("M19: dialog outpostdistress reports every node with a medium to the media callback (0x408710/0x40a089 → 0x409e90 → 0x409450); DiaCallback \"M19CO006\" makes Objective 4 visible and sets warp target s1423 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m19x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } run(700); }
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    auto obj4 = [&] { for (const auto& o : p->objectives) if (o.id == "Objective 4") return o.visible; return false; };
    for (int k = 0; k < 120; ++k) { e.key(44); run(500); }   // wait for the greeting (beginingspeach, last message M19CA001 → warp target s1421)
    CHECK(!obj4());
    CHECK(e.debug_call("m19x.int", "outpostdistress"));
    for (int k = 0; k < 40 && !obj4(); ++k) { e.key(44); run(500); }
    CHECK(obj4());
    CHECK(Engine::lower_(p->warp_name) == "s1423");
}

TEST("simstop: the media callback of the cut off announcement runs at once in the script, before the ships are removed (0x40a31b → 0x4093e0 → 0x409450; comparison run M19) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m19x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 17; ++k) { if (k % 2) e.key(57); else { e.key(44); click_option(e, 0); } run(700); }
    CHECK(e.debug_player() != nullptr);
    EngineOps::media_after(e, "PROBE", 60000);   // announcement still running
    CHECK(e.debug_call("m19x.int", "debriefing"));
    run(200);
    int begin = -1, callback = -1, after = -1;
    for (size_t i = 0; i < e.log().size(); ++i) {
        const std::string& l = e.log()[i];
        if (l.find("in debriefing") != std::string::npos) begin = int(i);
        if (l.find("in DiaCallback == PROBE") != std::string::npos) callback = int(i);
        if (l.find("after shipsetplayer") != std::string::npos) after = int(i);
    }
    CHECK(begin >= 0);
    CHECK(callback > begin);
    CHECK(after > callback);
}

TEST("Ship against ship (0x52b7f8): no push while one of the ships is in a warp jump (+0x1cc & 0x8000000, warpThem until 0x53fbc0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    const int me = e.player();
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    int other = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { other = int(i); break; }
    CHECK(other >= 0);
    if (other < 0) return;
    auto* o = e.debug_ship(other);
    o->system = p->system; o->hidden = false; o->deleted = false;
    o->flight.rot = p->flight.rot;
    for (size_t k = 0; k < 3; ++k) o->flight.pos[k] = p->flight.pos[k];   // same position: sphere and hull surely touch
    EngineOps::set_warp_out(e, other, true);
    CHECK(!e.debug_ship_collision(me, other));
    CHECK(!e.debug_ship_collision(other, me));
    EngineOps::set_warp_out(e, other, false);
    EngineOps::set_warp_out(e, me, true);
    CHECK(!e.debug_ship_collision(me, other));
    EngineOps::set_warp_out(e, me, false);
    CHECK(e.debug_ship_collision(me, other));   // cross check without warp
    EngineOps::net_warp_flag(e, other, true);    // foreign network ship: flag from 0x19 / state message (0x462430)
    CHECK(!e.debug_ship_collision(me, other));
    EngineOps::net_warp_flag(e, other, false);
    CHECK(e.debug_ship_collision(me, other));
}

TEST("Ship messages in the message window: the ship tick 0x5228a0 keeps running in the frame body of the wait loop 0x40b7cd (K77) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    e.debug_cmd("setvar 0 0");
    sfa::engine::ShipInst* p = e.debug_player();
    if (!p || p->power.find("Warp") < 0) SKIP("no player ship with warp");
    p->res_msgs["warp"][3] = {{"Test", "Warp damaged", "keinton"}};
    for (int i = 0; i < 600 && (!e.debug_speech_free() || e.queued_messages()); ++i) run(100);
    if (!e.debug_speech_free()) SKIP("voice channel stays occupied");
    e.debug_set_history(0);   // history off: window instead of info line (0x40b74f)
    e.say_message(nullptr, "Chekov", "Testtext", "DLGCH000");   // window without sound, waits for a key
    CHECK(e.dialog_active());
    e.debug_resource_event("Warp", 3);
    run(500);
    CHECK(e.dialog_active());
    CHECK(count(e, "message (Test): Warp damaged") == 1);   // window open, ship tick runs
    e.key(44);
    run(200);
    CHECK(!e.dialog_active());
    CHECK(count(e, "message (Test): Warp damaged") == 1);
}

TEST("Radio queue 0x40a9f0: keeps running in the message window and at history 0, then without info line (0x40aa7f, 0x40aadb) (K77) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/AUTO1.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    for (int i = 0; i < 600 && (!e.debug_speech_free() || e.queued_messages()); ++i) run(100);
    if (!e.debug_speech_free()) SKIP("voice channel stays occupied");
    sc::Script* s = EngineOps::script0(e);
    auto queue = [&](const char* text) { for (const char* x : {"Test", text, "keinton"}) s->push(s->new_string(x)); EngineOps::op(e, *s, 0x8169); };
    e.debug_set_history(0);
    size_t lines = EngineOps::history_log_size(e);
    queue("Message without window");
    run(200);
    CHECK(count(e, "radio (Test): Message without window") == 1);
    CHECK(EngineOps::history_log_size(e) == lines);        // history 0: no line
    e.say_message(nullptr, "Chekov", "Testtext", "DLGCH000");   // window without sound, waits for a key
    CHECK(e.dialog_active());
    queue("Message in the window");
    run(200);
    CHECK(e.dialog_active());
    CHECK(count(e, "radio (Test): Message in the window") == 1);
    e.key(44);
    run(200);
    CHECK(!e.dialog_active());
    e.debug_set_history(1);
    lines = EngineOps::history_log_size(e);
    queue("Message with history");
    run(200);
    CHECK(EngineOps::history_log_size(e) == lines + 1);
}

TEST("setshiprate Phaser/Photon Damage (0x43203b/0x432064): _ftol into the 16 bit word, getshiprate reads without sign (0x431bc1) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(44); run(2000);
    sc::Script* s = EngineOps::script0(e);
    const auto h = sc::Cell::integer(int32_t(sfa::engine::to_handle(e.player())));
    auto set = [&](const char* nm, float v) { s->push(h); s->push(s->new_string(nm)); s->push(sc::Cell::real(v)); return EngineOps::op(e, *s, 0x80e2); };
    auto get = [&](const char* nm) { s->push(h); s->push(s->new_string(nm)); EngineOps::op(e, *s, 0x80e1); return s->pop().f(); };
    CHECK(set("Phaser Damage", 12.9f));
    CHECK(get("phaser damage") == 12.f);                 // truncated
    CHECK(set("Photon Damage", -1.f));
    CHECK(get("Photon Damage") == 65535.f);              // word without sign
    CHECK(e.debug_player()->def.secondary_damage == 65535.0);
    CHECK(set("Phaser Damage", 2147483904.0f));
    CHECK(get("Phaser Damage") == 256.f);                // 64 bit truncation, lower word
}

TEST("Death hook 0x526d50 → 0x5148e0: a destroyed ship drops out of the radio list, a later addhail does not enter it again (M26 Venturi, hook 0x526c90; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M26X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m26x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    for (int i = 0; i < 20 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    run(2000);
    e.key(41); run(1000);                                  // close the captain's log
    for (int i = 0; i < 10 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    CHECK(e.logbook_camera() < 0);
    const int me = e.player();
    int k = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { k = int(i); break; }
    CHECK(k >= 0);
    if (k < 0) return;
    auto& hails = e.debug_player()->hails;
    if (std::find(hails.begin(), hails.end(), k) == hails.end()) hails.push_back(k);
    sfa::engine::EngineOps::destroy_ship(e, k);
    for (int i = 0; i < 300 && e.debug_ship(k)->combat.dying; ++i) run(20);
    CHECK(!e.debug_ship(k)->combat.dying);
    CHECK(std::find(e.debug_player()->hails.begin(), e.debug_player()->hails.end(), k) == e.debug_player()->hails.end());
    // HailAstareaIII: addhail(player, global 74) without validshiphandle check
    e.debug_cmd("setglobal m26x.int 74 " + std::to_string(int32_t(sfa::engine::to_handle(k))));
    CHECK(e.debug_call("m26x.int", "HailAstareaIII"));
    run(200);
    CHECK(count(e, "inside HailAstareaIII") >= 1);
    CHECK(count(e, "Couldn't make out what targ was in addhail.") == 1);   // 0x41a2c3 → 0x431480 = 0 → abort of the run (K79)
    CHECK(std::find(e.debug_player()->hails.begin(), e.debug_player()->hails.end(), k) == e.debug_player()->hails.end());
}

TEST("Second unnamed node (0x40b9b0) and missing option target (0x40a2ba): M26 BeamDownDia plays M26CO039 and ends (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M26X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m26x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    for (int i = 0; i < 20 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    run(2000);
    e.key(41); run(1000);                                  // close the captain's log
    for (int i = 0; i < 10 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    CHECK(e.logbook_camera() < 0);
    CHECK(!e.dialog_active());
    // BeamDownDia: root M26CO039 with \"forwarding\" → \"g1\", then a second node without name (M26CA040); \"g1\" does not exist
    CHECK(e.debug_call("m26x.int", "BeamDownDia"));
    run(200);
    CHECK(e.dialog_active());
    for (int i = 0; i < 400 && e.dialog_active(); ++i) run(50);
    CHECK(!e.dialog_active());
    CHECK(count(e, "dialog: target node missing: g1") == 1);
    bool co = false, ca = false;
    for (const auto& l : e.log()) { co |= l.find("M26CO039") != std::string::npos; ca |= l.find("M26CA040") != std::string::npos; }
    CHECK(co);
    CHECK(!ca);                                            // the second node is unreachable, does not overwrite the root
}

TEST("validshiphandle 0x42fbe0: 0 from the dying phase (+0x1cc & 0x2000081); validshiphandle2 0x42fc30 only after removal (handle entry zeroed) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M26X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m26x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    for (int i = 0; i < 20 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    run(2000);
    e.key(41); run(1000);                                  // close the captain's log
    for (int i = 0; i < 10 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    const int me = e.player();
    int k = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { k = int(i); break; }
    CHECK(k >= 0);
    if (k < 0) return;
    sc::Script* s = EngineOps::script0(e);
    auto valid = [&](uint16_t op) { s->push(sc::Cell::integer(int32_t(sfa::engine::to_handle(k)))); EngineOps::op(e, *s, op); return int32_t(s->pop().v); };
    CHECK(valid(0x80db) == 1);
    CHECK(valid(0x8142) == 1);
    EngineOps::destroy_ship(e, k);                         // 0x526020: +0x1cc |= 1
    CHECK(e.debug_ship(k)->combat.dying);
    CHECK(valid(0x80db) == 0);                             // 0x42fc1b: bit 1 → invalid
    CHECK(valid(0x8142) == 1);                             // 0x42fc57: entry still exists
    for (int i = 0; i < 300 && e.debug_ship(k)->combat.dying; ++i) run(20);
    CHECK(e.debug_ship(k)->combat.torn_down);              // 0x5260d0 → 0x2000000, removal 0x5133c0 in the same tick (0x5228e6)
    CHECK(valid(0x80db) == 0);
    CHECK(valid(0x8142) == 0);                             // 0x526c90 → 0x430020 has zeroed the entry
}

TEST("K79: ships and objects are separate handle kinds (0x431290/0x431480/0x431600); deleteobject on a ship takes effect only in the ship tick (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M26X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m26x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    for (int i = 0; i < 20 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    run(2000);
    e.key(41); run(1000);
    for (int i = 0; i < 10 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    const int me = e.player();
    int k = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { k = int(i); break; }
    CHECK(k >= 0);
    if (k < 0) return;
    sc::Script* s = EngineOps::script0(e);
    auto call = [&](uint16_t op, std::vector<sc::Cell> args) -> std::string {
        const size_t depth = s->stack_size();
        for (const auto& c : args) s->push(c);
        try { EngineOps::op(e, *s, op); } catch (const std::exception& ex) { while (s->stack_size() > depth) s->pop(); return ex.what(); }
        while (s->stack_size() > depth) s->pop();
        return {};
    };
    auto get = [&](uint16_t op, std::vector<sc::Cell> args) { for (const auto& c : args) s->push(c); EngineOps::op(e, *s, op); return s->pop(); };
    const auto num = [](int v) { return sc::Cell::integer(uint32_t(v)); };
    const auto hk = num(int32_t(sfa::engine::to_handle(k))), hp = num(int32_t(sfa::engine::to_handle(me)));
    const sc::Cell ho = get(0x812c, {num(0)});             // getplanet(0): sun of the player system, an object (type 2)
    CHECK(ho.v != 0);
    if (ho.v == 0) return;
    // object to ship commands: 0x431290 requires type 1
    CHECK(int32_t(get(0x80db, {ho}).v) == 0);              // validshiphandle
    CHECK(int32_t(get(0x8142, {ho}).v) == 1);              // validshiphandle2: Typ != 0
    CHECK(call(0x8150, {ho}).find("passed to shipGetTarget") != std::string::npos);
    CHECK((get(0x80e0, {ho}).t & 0xF7FF) == sc::T_INT);    // shipgetname: Ganzzahl 0
    CHECK((get(0x8165, {ho}).t & 0xF7FF) != sc::T_INT);    // objectgetname: Name
    // ship to object commands: 0x431480 rejects ship handles
    const sc::Cell on = get(0x8165, {hk});                 // objectgetname 0x4226df
    CHECK((on.t & 0xF7FF) == sc::T_INT); CHECK(on.v == 0);
    const auto bad = count(e, "Bad object passed to shipsetcourse.");
    CHECK(call(0x80d6, {hp, hk, num(10)}).empty());
    CHECK(count(e, "Bad object passed to shipsetcourse.") == bad + 1);
    CHECK(call(0x8143, {hk, s->new_string("x"), num(0), num(1), num(0)}).find("Couldn't find object") != std::string::npos);
    // both kinds
    CHECK(call(0x814e, {hp, ho}).empty());                 // shipsettarget
    CHECK(call(0x80d7, {hp, ho}).empty());                 // addhail
    CHECK(call(0x80ab, {hp, ho, num(100)}).empty());       // objectrange
    CHECK(call(0x80ab, {hp, num(0), num(100)}).find("Error calculating range") != std::string::npos);
    // deleteobject(ship) 0x512ec0: 0x2000000 set, entry exists until the next ship tick (0x5228e6)
    CHECK(call(0x80aa, {hk}).empty());
    CHECK(int32_t(get(0x80db, {hk}).v) == 0);
    CHECK(int32_t(get(0x8142, {hk}).v) == 1);
    CHECK(call(0x8150, {hk}).empty());
    CHECK(call(0x80aa, {hk}).empty());                     // once more in the same pass: no error
    run(200);
    CHECK(int32_t(get(0x8142, {hk}).v) == 0);
    CHECK(call(0x8150, {hk}).find("passed to shipGetTarget") != std::string::npos);
    CHECK(call(0x80aa, {hk}).find("Error deleting object") != std::string::npos);
    // deleteobject(object) 0x469d90: at once
    CHECK(call(0x80aa, {ho}).empty());
    CHECK(int32_t(get(0x8142, {ho}).v) == 0);
}

TEST("K79: commands with the handle of a removed ship abort as in the original (0x431290 = 0 → 0x429720), living ships do not (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M26X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m26x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    for (int i = 0; i < 20 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    run(2000);
    e.key(41); run(1000);                                  // close the captain's log
    for (int i = 0; i < 10 && e.dialog_active(); ++i) { e.key(44); click_option(e, 0); run(500); }
    const int me = e.player();
    int k = -1;
    for (size_t i = 0; i < e.debug_ship_count(); ++i)
        if (int(i) != me && e.debug_ship(int(i))->combat.alive && !e.debug_ship(int(i))->model.points.empty()) { k = int(i); break; }
    CHECK(k >= 0);
    if (k < 0) return;
    sc::Script* s = EngineOps::script0(e);
    const auto hk = sc::Cell::integer(int32_t(sfa::engine::to_handle(k))), hp = sc::Cell::integer(int32_t(sfa::engine::to_handle(me)));
    // result: empty string = no abort, otherwise the abort message
    auto call = [&](uint16_t op, std::vector<sc::Cell> args) -> std::string {
        const size_t depth = s->stack_size();
        for (const auto& c : args) s->push(c);
        try { EngineOps::op(e, *s, op); } catch (const std::exception& ex) { while (s->stack_size() > depth) s->pop(); return ex.what(); }
        while (s->stack_size() > depth) s->pop();
        return {};
    };
    CHECK(call(0x8150, {hk}).empty());                     // shipgettarget, alive
    CHECK(call(0x8136, {hp, hk}).empty());                 // shipgetrelativepos, alive
    s->push(hk); EngineOps::op(e, *s, 0x80e0); CHECK((s->pop().t & 0xF7FF) != sfa::script::T_INT);   // shipgetname alive: string
    // handle 0: 0x431290 without bit 0xC0000000 → 0, no pre check for 0 (not for the target of shipsettarget either, 0x431480 returns 0 too)
    const auto h0 = sc::Cell::integer(0);
    CHECK(call(0x8150, {h0}).find("invalid ship 0 passed to shipGetTarget") != std::string::npos);
    CHECK(call(0x814e, {hp, h0}).find("invalid target 0 passed to shipSetTarget") != std::string::npos);
    EngineOps::destroy_ship(e, k);
    CHECK(call(0x8150, {hk}).empty());                     // dying phase: entry still exists (type 1)
    {   // state in the script death handler (0x52615b → 0x510260 → 0x4193d0): 0x2000000 set, entry not zeroed yet (0x5133c0 follows)
        auto& c = EngineOps::ships(e)[size_t(k)].combat;
        c.dying = false; c.torn_down = true;
        auto valid = [&](uint16_t op) { s->push(hk); EngineOps::op(e, *s, op); return int32_t(s->pop().v); };
        CHECK(valid(0x80db) == 0);                         // validshiphandle: 0x2000000
        CHECK(valid(0x8142) == 1);                         // validshiphandle2: Typ 1
        CHECK(call(0x8150, {hk}).empty());                 // no abort
        CHECK(call(0x8136, {hp, hk}).empty());
        c.dying = true; c.torn_down = false;               // back into the dying phase, removal as regular
    }
    for (int i = 0; i < 300 && e.debug_ship(k)->combat.dying; ++i) run(20);
    CHECK(e.debug_ship(k)->combat.torn_down);
    CHECK(e.debug_ship(k)->combat.handle_gone);
    char want[96]; std::snprintf(want, sizeof want, "invalid ship %d passed to shipGetTarget", int32_t(sfa::engine::to_handle(k)));
    CHECK(call(0x8150, {hk}).find(want) != std::string::npos);
    CHECK(call(0x8136, {hp, hk}).find("Couldn't find ship 2") != std::string::npos);
    CHECK(call(0x8136, {hk, hp}).find("Couldn't find ship 1") != std::string::npos);
    CHECK(call(0x813a, {hk}).find("getSystemName: couldn't find ship") != std::string::npos);
    CHECK(call(0x811e, {hk, sc::Cell::integer(1)}).find("Invalid Ship passed to shipsetfriendly") != std::string::npos);
    CHECK(call(0x814e, {hp, hk}).find("invalid target") != std::string::npos);   // target removed
    CHECK(call(0x80d7, {hk, hp}).find("Can't find ship pointer in addhail.") != std::string::npos);   // source torn down
    CHECK(call(0x80d7, {hp, hk}).find("Couldn't make out what targ was in addhail.") != std::string::npos);   // target removed: 0x431480 → abort
    CHECK(call(0x80e3, {hk}).find("blowShipUp") != std::string::npos);
    // second group (abort behind the jump of the 0 way)
    CHECK(call(0x80ed, {hk}).find("passed to istractoring") != std::string::npos);
    CHECK(call(0x811a, {hk}).find("shipGetAlertStatus: couldn't find ship") != std::string::npos);
    CHECK(call(0x811c, {hk, sc::Cell::integer(1)}).find("shipSetIdentified: Couldn't find ship") != std::string::npos);
    CHECK(call(0x8120, {hk, s->new_string("x"), s->new_string("y"), sc::Cell::integer(1)}).find("Invalid ship passed to shipaddobjective") != std::string::npos);
    // getshipreseff does not abort: removed = not found, result −1 (0x54d790 log only)
    s->push(hk); s->push(s->new_string("Hull Body")); EngineOps::op(e, *s, 0x8118);
    CHECK(int32_t(s->pop().v) == -1);
    // third group (silent 0 way): no abort, the ship counts as not present
    auto get = [&](uint16_t op) { s->push(hk); EngineOps::op(e, *s, op); return s->pop(); };
    sc::Cell c = get(0x80e0);                              // shipgetname 0x41a77f: Ganzzahl 0
    CHECK((c.t & 0xF7FF) == sc::T_INT); CHECK(int32_t(c.v) == 0);
    c = get(0x8109);                                       // getprimaryname
    CHECK((c.t & 0xF7FF) == sc::T_INT); CHECK(int32_t(c.v) == 0);
    CHECK(int32_t(get(0x8156).v) == 0);                    // shipgetnumphotons2
    CHECK(get(0x8161).f() == 0.0f);                        // shipgetarmorrating
    CHECK(call(0x80d6, {hk, hp, sc::Cell::integer(10)}).empty());   // shipsetcourse: message only
    CHECK(count(e, "Bad ship parameter to shipsetcourse.") >= 1);
}

TEST("Comm preview 0x403e80: planet shows COMPLTnn (texture byte − 7), asteroid stays black (ASTEROID is missing on the CD), never 3D (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M19X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    auto channel = [](const sfa::formats::Rgba& p, int x, int y, int k) { return int(p.data[size_t((y * p.width + x) * 4 + k)]); };
    // start mission, make the object hailable, open the station, choose first line; preview field (107, 70) 147×161
    auto preview = [&](Engine& e, const char* script, const char* proc, const std::string& name) {
        e.start(script);
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(300); e.key(44); run(500); e.key(44); run(2000);
        int h = -1;
        if (proc) {
            CHECK(e.debug_call(script, proc)); run(500);
            for (int k : e.debug_player()->hails) if (auto* q = e.debug_ship(k); q && q->name == name) h = k;
        } else h = Ops::planet_object(e, name);
        CHECK(h >= 0);
        if (h < 0) return h;
        e.debug_player()->hails = {h};
        CHECK(e.debug_open_station(1));
        run(100);
        e.mouse_move(130, 255); e.mouse_button(130, 255, true, 1); e.mouse_button(130, 255, false, 1);
        run(60);
        CHECK(e.debug_comm_selected() == 0);
        return h;
    };
    {
        Engine e("gamefiles/cd1-data");
        if (preview(e, "m19x.int", "ssBegins1421", "Outpost 2") < 0) return;
        const auto img = e.frame();
        int lit = 0;
        for (int y = 0; y < 161; ++y) for (int x = 0; x < 147; ++x) for (int k = 0; k < 3; ++k) lit += channel(img, 107 + x, 70 + y, k) > 8;
        CHECK(lit == 0);
    }
    Engine e("gamefiles/cd1-data");
    const int h = preview(e, "m21x.int", nullptr, "thaxius i");
    if (h < 0) return;
    const auto* body = Ops::body(e, h);
    CHECK(body != nullptr);
    if (!body) return;
    char fn[16];
    std::snprintf(fn, sizeof fn, "complt%02d", (body->texture() & 0xff) - 7);
    const auto* pic = Ops::fit(e, fn);
    CHECK(pic != nullptr);
    if (!pic) return;
    const auto img = e.frame();
    auto differs = [&](const sfa::formats::Rgba& p) {
        int n = 0;
        for (int y = 0; y < 161; ++y) for (int x = 0; x < 147; ++x) for (int k = 0; k < 3; ++k) n += channel(img, 107 + x, 70 + y, k) != channel(p, x, y, k);
        return n;
    };
    CHECK(differs(*pic) == 0);
    CHECK(differs(*Ops::fit(e, "commlogo")) > 1000);   // cross check: before, the logo stood here
}

TEST("shipaction with an unassigned target handle (0x43064a–0x4306a9, 0x43071e): message, no effect; target 0 stays permitted (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using Ops = sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    for (uint32_t t = 0; t < 1000; t += 20) e.update(t);
    const int ai = Ops::load_ship(e, "Bird of Prey"), dead = Ops::load_ship(e, "Bird of Prey");
    CHECK(ai >= 0 && dead >= 0);
    if (ai < 0 || dead < 0) return;
    Ops::ships(e)[size_t(dead)].combat.handle_gone = true;   // removed: entry zeroed (0x430020)
    sc::Script* s = Ops::host(e).at(0);
    const auto order = [&](const char* act, uint32_t target) {
        s->push(sc::Cell::integer(sfa::engine::to_handle(ai)));
        s->push(s->new_string(act));
        s->push(sc::Cell::integer(target));
        s->push(sc::Cell::integer(0));
        CHECK(Ops::op(e, *s, 0x80a7));
        return e.log().empty() ? std::string() : e.log().back();
    };
    Ops::ships(e)[size_t(ai)].enemies.clear();
    const std::string before = Ops::ships(e)[size_t(ai)].ai_action;
    // M18X FirstWave after the death of the player: handle far outside the table (the port accessed it unchecked and crashed)
    CHECK(order("attack", 0xffffffffu) == "shipAction error: Invalid target given to shipAction 1");
    CHECK(order("attack", sfa::engine::to_handle(dead)) == "shipAction error: Invalid target given to shipAction 1");
    CHECK(order("attack", 5) == "shipAction error: Invalid target given to shipAction 3");
    CHECK(Ops::ships(e)[size_t(ai)].enemies.empty() && Ops::ships(e)[size_t(ai)].ai_action == before);
    CHECK(order("stop", 0).find("Invalid target") == std::string::npos);
    CHECK(Ops::ships(e)[size_t(ai)].ai_action == "stop");
}

TEST("Warp into a map cell without .SYS file: course 0x4558a0 → 0x5408f0, 0x53f7a1 checks the target only, content 0x535c30/0x536540 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(400);
    e.key(44); run(300); click_option(e, 0);
    run(1500);
    e.key(44); run(200);
    const int me = e.player(), h = EngineOps::load_ship(e, "USS Enterprise");
    CHECK(me >= 0 && h >= 0);
    if (me < 0 || h < 0) return;
    auto& ships = EngineOps::ships(e);
    CHECK(ships[size_t(me)].power.find("Warp") >= 0);
    auto* s = EngineOps::script0(e);
    s->push(sfa::script::Cell::integer(uint32_t(-1)));
    CHECK(EngineOps::op(e, *s, 0x813f));   // prewarp without handler: s00PreWarp (M01X) permits only three targets
    e.mouse_move(500, 400); e.mouse_button(500, 400, true, 1); e.mouse_button(500, 400, false, 1); run(100);
    CHECK(e.nav_active());
    if (!e.nav_active()) return;
    auto click = [&](int x, int y) { e.mouse_move(x, y); e.mouse_button(x, y, true, 1); e.mouse_button(x, y, false, 1); run(40); };
    e.nav()->press_position(3);
    const std::string id = e.nav()->systems()[size_t(e.nav()->selected())].id;
    CHECK(id.rfind("cell", 0) == 0);
    CHECK(e.debug_system("cell000000") != nullptr && e.debug_system("cell00000g") == nullptr);
    CHECK(e.debug_system(id) && e.debug_system(id)->name == (e.debug_system(id)->bodies.empty() ? "Unbekannt" : "Undefined name"));
    click(245, 40);                                    // course
    CHECK(ships[size_t(me)].warp_name == id);
    click(138, 40);                                    // ENGAGE
    CHECK(!e.nav_active());
    run(30000);
    CHECK(ships[size_t(me)].system == id);
    CHECK(e.frame().width == 640);
}

TEST("Helm station: shield animation runs once and stays on the last frame (0x415450 → 0x50b0d0(1), end 0x415560; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto step = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) { e.update(t); if (e.station_active()) e.frame(); } };
    step(300); e.key(44); step(500); e.key(44); step(2000);
    CHECK(e.debug_open_station(3));
    auto shot = [&] {
        const auto f = e.frame();
        std::vector<uint8_t> v;
        for (int y = 131; y < 214; ++y) v.insert(v.end(), f.data.begin() + (y * 640 + 451) * 4, f.data.begin() + (y * 640 + 609) * 4);
        return v;
    };
    step(100);
    const auto off = shot();
    e.debug_eng_click(479, 260);                              // red alert: shields on
    step(4000);                                               // 20 frames of 67 ms are long over
    const auto on = shot();
    CHECK(on != off);
    for (int i = 0; i < 6; ++i) { step(220); CHECK(shot() == on); }
}

TEST("shipgetresflags 0x423800: flag word +0x40; a switched off or shot up warp drive reports no 0x400, only detaching does (0x511cc0) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    namespace sc = sfa::script;
    Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    e.update(0);
    const int h = EngineOps::load_ship(e, "USS Reliant");
    CHECK(h >= 0);
    if (h < 0) return;
    sc::Script* s = EngineOps::script0(e);
    auto call = [&](uint16_t code, const char* n) { s->push(sc::Cell::integer(sfa::engine::to_handle(h))); s->push(s->new_string(n)); CHECK(EngineOps::op(e, *s, code)); };
    auto flags = [&](const char* n) { call(0x817f, n); return uint32_t(s->pop().v); };
    CHECK((flags("Warp") & 0x401u) == 1u);
    CHECK((flags("Warp") & 0x80000u) != 0u);      // the damage flags are in the word too
    call(0x8137, "Warp");                         // shipdisableresource, z. B. M07 ssBeginStarbase
    CHECK((flags("Warp") & 0x403u) == 0u);        // M01/M02 PreDamage, M07 s00PlayerCommUse, M23 MEscape check & 1024
    auto& sh = EngineOps::ships(e)[size_t(h)];
    sh.power.res[size_t(sh.power.find("warp"))].detached = true;
    CHECK((flags("Warp") & 0x401u) == 0x400u);
    CHECK(flags("does not exist") == 0u);          // 0x4238cb
}

TEST("EngageSystem 0x40fec0: a switched off warp drive (M07 ssBeginStarbase) can be switched on again in engineering; gate 0x51c470 reports 5 only at 0x400 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no game data");
    using sfa::engine::EngineOps;
    Engine e("gamefiles/cd1-data");
    e.start("m07x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(3000); e.key(44); run(3000); e.key(1); run(3000);
    auto me = [&]() -> auto& { return EngineOps::ships(e)[size_t(EngineOps::player(e))]; };
    CHECK(me().name == "USS Tempest");
    const int w = me().power.find("warp");
    CHECK(w >= 0);
    if (w < 0) return;
    auto res = [&]() -> auto& { return me().power.res[size_t(w)]; };
    CHECK(res().destroyed && !res().detached && !res().online && res().health == 1.f);   // shipdisableresource 0x511b40
    CHECK(EngineOps::gate_state(e, EngineOps::player(e), "warp") == 1);
    EngineOps::eng_toggle(e, "warp");
    run(4000);
    CHECK(!res().destroyed && res().online);
    CHECK(EngineOps::gate_state(e, EngineOps::player(e), "warp") == 0);
    EngineOps::eng_toggle(e, "warp");
    CHECK(!res().online && !res().destroyed);
    res().destroyed = res().detached = true;
    CHECK(EngineOps::gate_state(e, EngineOps::player(e), "warp") == 5);
    EngineOps::eng_toggle(e, "warp");
    run(4000);
    CHECK(res().destroyed);
}

TEST("Port addition side banks: a target 50° to the right is hit from one phaser point, the charge stays that of the banks; without points blind fire (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    for (const bool with : {false, true}) {
        Engine e("gamefiles/cd1-data");
        e.start("m17x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(300); e.key(44); run(500); e.key(57); run(2000);
        auto* p = e.debug_player();
        int k = -1;
        for (size_t i = 0; p && i < e.debug_ship_count(); ++i) if (auto* s = e.debug_ship(int(i)); s != p && s->system == p->system && s->combat.alive) { k = int(i); break; }
        CHECK(p && k >= 0);
        if (!p || k < 0) return;
        CHECK(e.debug_request_alert(0)); run(1500);
        const auto& f = p->flight;
        const double a = 50 * 3.14159265358979 / 180;
        auto* s = e.debug_ship(k);
        for (size_t c = 0; c < 3; ++c) s->flight.pos[c] = f.pos[c] + (f.rot[3 * c] * std::sin(a) + f.rot[3 * c + 2] * std::cos(a)) * 1200;
        s->flight.vel = {0, 0, 0};
        s->hist_pos[0] = s->hist_pos[1] = s->flight.pos;
        p->cloak |= 0x10;
        sfa::engine::EngineOps::use_handlers(e).clear();
        p->combat.target = k;
        std::string id = p->def.id;
        for (char& c : id) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (with) e.set_phaser_mounts({{id, {{{{30, 0, 40}, {1, 0, 0}, {0, 1, 0}, -45, 45, -90, 90}}, {-50, -20, -100}, {50, 20, 100}}}});
        CHECK((sfa::engine::EngineOps::weapon_locked(e, e.player(), false) > 0) == with);
        auto& beams = sfa::engine::EngineOps::beams(e);
        const size_t n = beams.size();
        e.debug_fire(false);
        CHECK(beams.size() == n + 1);
        if (beams.size() != n + 1) return;
        const auto& b = beams.back();
        const double right = b.dir[0] * f.rot[0] + b.dir[1] * f.rot[3] + b.dir[2] * f.rot[6];
        CHECK(with ? right > 0.6 : right < 0.5);
        CHECK(p->combat.phaser_banks[size_t(b.bank)].ready_ms > double(t));
        int loading = 0;
        for (const auto& bank : p->combat.phaser_banks) loading += bank.ready_ms > double(t);
        CHECK(loading == 1);
        bool hit = false;   // ask per step: after the hit on the own starbase the script aborts the mission
        for (int i = 0; i < 15; ++i) { run(20); for (const auto& shot : e.remaster_view().shots) hit = hit || shot.hit_ms >= 0; }
        CHECK(hit == with);
    }
}

TEST("Port addition space station: shots of the player do nothing to the enlarged friendly station unless it is the target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no game data");
    for (const bool photon : {false, true})
        for (const bool shields : {false, true})
            for (const int c : {0, 1, 2}) {   // original size, enlarged, enlarged and targeted
                Engine e("gamefiles/cd1-data");
                e.set_true_station_size(c > 0);
                e.start("m07x.int");
                uint32_t t = 0;
                auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
                run(300); e.key(44); run(500); e.key(57); run(2000);
                CHECK(e.debug_request_alert(0)); run(6000);
                int st = -1;
                for (size_t i = 0; i < e.debug_ship_count(); ++i) {
                    auto* s = e.debug_ship(int(i));
                    if (s->def.id == "FSTA") st = int(i);
                    else if (s != e.debug_player() && !s->camera) { s->combat.alive = false; s->flight.pos[0] += 1e6; }   // only the player fires, nobody in the way
                }
                CHECK(st >= 0);
                if (st < 0) return;
                auto& s = *e.debug_ship(st);
                auto* p = e.debug_player();
                CHECK(s.friendly);
                s.power.res[size_t(s.power.find("Shields"))].online = shields;
                const auto& r = p->flight.rot;
                const double d = std::max(s.radius, s.shield_radius) + 800;
                e.debug_set_player_pos(s.flight.pos[0] - r[2] * d, s.flight.pos[1] - r[5] * d, s.flight.pos[2] - r[8] * d);
                p->combat.target = -1;
                const auto hits = [&] { return std::count_if(e.log().begin(), e.log().end(), [&](const std::string& l) { return l.rfind("hit: " + s.name, 0) == 0; }); };
                const auto before = hits();
                e.debug_fire(photon);
                if (c == 2) p->combat.target = st;   // what counts is the target at the moment of the hit
                run(6000);
                CHECK((hits() > before) == (c != 1));
            }
}

TEST("Port addition space station: true height 5795 m, in every mission the distance to the hull stays and no ship is inside it (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M22X.INT")) SKIP("no game data");
    for (const char* mission : {"m07x.int", "m09x.int", "m16x.int", "m22x.int"}) {
        std::map<std::string, double> gaps;   // ship → distance to the hull in the original
        for (const bool big : {false, true}) {
            Engine e("gamefiles/cd1-data");
            e.set_true_station_size(big);
            e.start(mission);
            uint32_t t = 0;
            auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
            run(300); e.key(44); run(500); e.key(57); run(2000);
            int st = -1;
            for (size_t i = 0; i < e.debug_ship_count(); ++i) if (e.debug_ship(int(i))->def.id == "FSTA") st = int(i);
            CHECK(st >= 0);
            if (st < 0) return;
            const auto& s = *e.debug_ship(st);
            float lo = 0, hi = 0;
            for (const auto& p : s.model.points) { lo = std::min(lo, p[1]); hi = std::max(hi, p[1]); }
            CHECK(std::fabs(double(hi - lo) - (big ? 4883.0 : 707.6)) < 1);
            CHECK((s.grown > 0) == big);
            for (size_t i = 0; i < e.debug_ship_count(); ++i) {
                const auto& o = *e.debug_ship(int(i));
                if (int(i) == st || o.camera || o.system != s.system || o.radius <= 0) continue;
                double d2 = 0;
                for (size_t k = 0; k < 3; ++k) d2 += (o.flight.pos[k] - s.flight.pos[k]) * (o.flight.pos[k] - s.flight.pos[k]);
                const double gap = std::sqrt(d2) - s.radius;
                CHECK(gap > o.radius);
                const std::string key = o.name + std::to_string(i);
                if (!big) gaps[key] = gap;
                else CHECK(std::fabs(gap - gaps[key]) < 60);
            }
        }
    }
}

TEST("Port addition space station: switching in flight gives the same station as loading, in the original its size again (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no game data");
    const auto begin = [](Engine& e, uint32_t& t) {
        e.start("m07x.int");
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(300); e.key(44); run(500); e.key(57); run(2000);
        for (size_t i = 0; i < e.debug_ship_count(); ++i) if (e.debug_ship(int(i))->def.id == "FSTA") return int(i);
        return -1;
    };
    Engine small("gamefiles/cd1-data"), big("gamefiles/cd1-data"), e("gamefiles/cd1-data");
    big.set_true_station_size(true);
    uint32_t ts = 0, tb = 0, t = 0;
    const int a = begin(small, ts), b = begin(big, tb), k = begin(e, t);
    CHECK(a >= 0 && b >= 0 && k >= 0);
    if (a < 0 || b < 0 || k < 0) return;
    const auto same = [](const sfa::engine::ShipInst& x, const sfa::engine::ShipInst& y) {
        const auto near = [](double p, double q) { return std::fabs(p - q) <= 1e-5 * std::max(1.0, std::fabs(q)); };
        bool ok = near(x.radius, y.radius) && near(x.shield_radius, y.shield_radius) && near(x.grown, y.grown) && near(x.def.scale, y.def.scale) && near(x.model.point_scale, y.model.point_scale) &&
                  x.lods.size() == y.lods.size() && x.model.points.size() == y.model.points.size() && x.combat.phaser_banks.size() == y.combat.phaser_banks.size();
        for (size_t i = 0; ok && i < x.lods.size(); ++i) ok = near(x.lods[i].min_dist, y.lods[i].min_dist) && near(sfa::game::model_radius(x.lods[i].model), sfa::game::model_radius(y.lods[i].model));
        for (size_t i = 0; ok && i < x.combat.phaser_banks.size(); ++i) for (size_t c = 0; c < 3; ++c) ok = ok && std::fabs(x.combat.phaser_banks[i].start[c] - y.combat.phaser_banks[i].start[c]) < .01;
        return ok;
    };
    auto& s = *e.debug_ship(k);
    CHECK(same(s, *small.debug_ship(a)));
    e.debug_set_player_pos(s.flight.pos[0] + s.radius + 300, s.flight.pos[1], s.flight.pos[2]);   // close to the small hull = inside the large one
    e.set_true_station_size(true);
    CHECK(same(s, *big.debug_ship(b)));
    const auto& p = *e.debug_player();
    CHECK(std::hypot(p.flight.pos[0] - s.flight.pos[0], p.flight.pos[1] - s.flight.pos[1], p.flight.pos[2] - s.flight.pos[2]) >= s.radius + p.radius);
    e.set_true_station_size(false);
    CHECK(same(s, *small.debug_ship(a)) && s.grown == 0 && s.radius < 1000);   // from 1000 the radar of the original draws rings around an object
}

TEST("Lock of the target marking: in the targeting mode only while the view direction hits, otherwise only if a loaded bank covers the target (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.start("m17x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    int k = -1;
    for (size_t i = 0; p && i < e.debug_ship_count(); ++i) if (auto* s = e.debug_ship(int(i)); s != p && s->system == p->system && s->combat.alive) { k = int(i); break; }
    CHECK(p && k >= 0);
    if (!p || k < 0) return;
    CHECK(e.debug_request_alert(0)); run(6000);
    auto* s = e.debug_ship(k);
    const auto place = [&](double deg) {
        const auto& f = p->flight;
        const double a = deg * 3.14159265358979 / 180;
        for (size_t c = 0; c < 3; ++c) s->flight.pos[c] = f.pos[c] + (f.rot[3 * c] * std::sin(a) + f.rot[3 * c + 2] * std::cos(a)) * 1500;
        s->flight.vel = {0, 0, 0};
        s->hist_pos[0] = s->hist_pos[1] = s->flight.pos;
    };
    p->cloak |= 0x10;
    p->combat.target = k;
    const auto locked = [&](bool photon) { return sfa::engine::EngineOps::weapon_locked(e, e.player(), photon) > 0; };
    for (const double deg : {0.0, 8.0}) {
        place(deg);
        p->combat.aim_phaser = p->combat.aim_photon = false;
        CHECK(locked(false) && locked(true));
        p->combat.aim_phaser = p->combat.aim_photon = true;
        CHECK(locked(false) == (deg == 0) && locked(true) == (deg == 0));
    }
    p->combat.aim_phaser = p->combat.aim_photon = false;
    place(0);
    auto& banks = p->combat.phaser_banks;
    const auto covers = [&](const sfa::game::Bank& b) { return b.fore && std::acos(std::clamp(b.dir[2], -1.0, 1.0)) < b.arc; };
    CHECK(std::any_of(banks.begin(), banks.end(), covers));
    for (auto& b : banks) b.ready_ms = t + 5000.0;
    CHECK(locked(false));   // everything charging: no shot possible, the lock stays
    sfa::game::Bank aside = banks[0];
    aside.dir = {1, 0, 0}; aside.ready_ms = 0; aside.fore = true; aside.destroyed = false;
    banks[0] = aside;
    CHECK(!locked(false));  // the next shot would come from this bank, past the target
}
