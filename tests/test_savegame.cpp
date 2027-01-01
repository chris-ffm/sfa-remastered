#include "engine/savegame.hpp"
#include "../apps/game/mission_snapshot.hpp"
#include "../apps/game/frame_pace.hpp"
#include "test.hpp"

#include <filesystem>

using namespace sfa::engine;
using sfa::script::Cell;

TEST("Frame rate: mean over half a second, also with uneven frames and after a pause") {
    sfa::FrameRate r;
    uint64_t t = 1000;
    int rate = 0;
    for (int i = 0; i < 100; ++i) rate = r.frame(t += i % 2 ? 10'000'000u : 23'333'333u);   // 60 per second on average
    CHECK(rate >= 58 && rate <= 62);
    rate = r.frame(t += 2'000'000'000u);
    CHECK(rate < 25);
    for (int i = 0; i < 100; ++i) rate = r.frame(t += 33'333'333u);
    CHECK(rate == 30);
}

TEST("Main loop pace: vsync sets the moment, fast screens get about 60 pictures per second") {
    for (const double hz : {59.94, 60.0, 75.0, 100.0, 120.0, 144.0, 165.0, 240.0}) {
        const double least = double(sfa::shortest_frame_ns(hz)) / 1e9 * hz;   // in refreshes
        const double shown = hz / std::ceil(least);
        CHECK(least < std::ceil(least) - 0.05);                          // finished before the refresh
        CHECK(shown > 45 && shown < 90);
    }
    CHECK(sfa::shortest_frame_ns(0) == sfa::shortest_frame_ns(60));
}

TEST("Save game: the slot index writes 48 lines and reads them back") {
    SlotNames n;
    n[0] = "Mission 1";
    n[47] = "Ende";
    const std::string t = format_save_index(n);
    CHECK(t.rfind("0:Mission 1\n1:\n", 0) == 0);
    CHECK(t.find("47:Ende\n") != std::string::npos);
    const SlotNames back = parse_save_index(t);
    CHECK(back[0] == "Mission 1" && back[47] == "Ende" && back[1].empty());
    CHECK(parse_save_index("abc\n99:x\n3:y\r\n")[3] == "y");   // invalid and too large numbers are ignored
}

TEST("Save game: exports survive serialising (number, string) and detect broken data") {
    ExportSet e;
    e.vars["score"] = Cell::integer(-5);
    e.vars["name"] = Cell{0, sfa::script::T_DSTR};
    e.strings["name"] = "Kadett";
    const auto b = serialize_exports(e);
    ExportSet out;
    CHECK(deserialize_exports(b, out));
    CHECK(int32_t(out.vars["score"].v) == -5 && out.strings["name"] == "Kadett");
    auto bad = b;
    bad.pop_back();
    CHECK(!deserialize_exports(bad, out));
    bad = b;
    bad[0] = 0;
    CHECK(!deserialize_exports(bad, out));
}

TEST("Save game: SaveStore writes and reads index and slot") {
    const std::string dir = (std::filesystem::temp_directory_path() / "sfa_save_test").string();
    std::filesystem::remove_all(dir);
    SaveStore s(dir);
    CHECK(s.load_index()[0].empty());
    SlotNames n;
    n[2] = "x";
    CHECK(s.save_index(n));
    CHECK(s.load_index()[2] == "x");
    ExportSet e;
    e.vars["a"] = Cell::integer(7);
    CHECK(s.write_slot(5, e));
    ExportSet o;
    CHECK(s.read_slot(5, o) && o.vars["a"].v == 7);
    CHECK(!s.read_slot(6, o));
    CHECK(s.slot_path(5).find("saveg05.sav") != std::string::npos);
    std::filesystem::remove_all(dir);
}

TEST("Save game: version 2 saves the owner per variable (original 0x4111e0 → 0x410ca0), version 1 stays readable") {
    ExportSet e;
    e.vars["EXITED"] = Cell::integer(1);
    e.owners["EXITED"] = "control.int";
    auto b = serialize_exports(e);
    ExportSet out;
    CHECK(deserialize_exports(b, out));
    CHECK(out.owners["EXITED"] == "control.int" && out.vars["EXITED"].v == 1);
    // version 1: without owner field
    std::vector<uint8_t> v1 = {0x53, 0x46, 0x41, 0x58, 1, 0, 0, 0, 1, 0, 0, 0, 6, 0, 'E', 'X', 'I', 'T', 'E', 'D', 0x01, 0xc0, 1, 0, 0, 0};
    ExportSet o1;
    CHECK(deserialize_exports(v1, o1));
    CHECK(o1.vars["EXITED"].v == 1 && o1.owners.empty());
}

TEST("Mission snapshot: replaying after loading gives the same cockpit pictures and the same flight state") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M06X.INT")) SKIP("no game data");
    snapshot::Workspace live_dir, replay_dir;
    auto journal = snapshot::begin(live_dir.path, {}, "m06x.int", "", false);
    Engine live("gamefiles/cd1-data");
    live.set_save_dir(live_dir.path.string());
    live.start("m06x.int");
    uint32_t t = 0;
    for (; t <= 6000; t += 20) {
        if (t == 300 || t == 800) {
            InputEvent key;
            key.scancode = t == 300 ? 44 : 57;
            journal.event('K', {uint32_t(key.scancode), 0, 16});
            live.key_event(key, true);
        }
        journal.event('U', {t});
        live.update(t);
        journal.event('D');
        live.take_sound_cuts();
        live.take_sounds();
        journal.event('F');
        live.frame();
    }
    const auto file = live_dir.path / "mission.snapshot";
    snapshot::save(file, journal);
    const auto saved = snapshot::load(file);
    Engine restored("gamefiles/cd1-data");
    CHECK(snapshot::restore({saved.bytes}, restored, replay_dir.path) == t - 20);
    CHECK(live.player() >= 0);
    CHECK(live.combat_report() == restored.combat_report());
    for (int i = 0; i < 8; ++i, t += 20) {
        if (i == 2) { live.trigger_action(134); restored.trigger_action(134); }
        live.update(t);
        restored.update(t);
        CHECK(live.frame().data == restored.frame().data);
    }
}

TEST("Debug window: destroy and repair a resource, the mission state replays the click (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    snapshot::Workspace live_dir, replay_dir;
    auto journal = snapshot::begin(live_dir.path, {}, "m01x.int", "s1222", false);
    Engine live("gamefiles/cd1-data");
    live.set_save_dir(live_dir.path.string());
    live.force_system("s1222");
    live.start("m01x.int");
    auto key = [&](int sc) {
        InputEvent k; k.scancode = sc;
        for (int down = 1; down >= 0; --down) { journal.event('K', {uint32_t(sc), 0, uint32_t(down) << 4}); live.key_event(k, down); }
    };
    auto resource = [&](int ship, const std::string& name, bool destroy) {
        journal.event('R', {uint32_t(ship), uint32_t(destroy)}); journal.string(name);
        live.debug_resource(ship, name, destroy);
    };
    auto state = [](const Engine& e, int ship, const std::string& name) {
        const auto& n = e.ships()[size_t(ship)].power;
        return n.res[size_t(n.find(name))];
    };
    int ship = -1;   // first ship with shields (the player is the outside camera on arrival)
    uint32_t t = 0;
    for (; t <= 12000; t += 20) {
        if (t == 5000 || t == 8000) key(44);   // skip film, leave briefing
        if (t == 5100) {
            journal.event('M', {320, 338}); live.mouse_move(320, 338);
            for (int d = 1; d >= 0; --d) { journal.event('B', {320, 338, uint32_t(d), 1}); live.mouse_button(320, 338, d, 1); }
        }
        if (t == 10000) {
            for (size_t k = 0; k < live.ships().size() && ship < 0; ++k) if (live.ships()[k].power.find("shields") >= 0) ship = int(k);
            CHECK(ship >= 0);
            if (ship < 0) return;
            resource(ship, "Shields", true);
            CHECK(state(live, ship, "shields").destroyed && state(live, ship, "shields").health == 0.f);
            resource(ship, "Shields", false);
            CHECK(!state(live, ship, "shields").destroyed && state(live, ship, "shields").health == 1.f);
            resource(ship, "Shields", true);
        }
        journal.event('U', {t}); live.update(t);
        journal.event('D'); live.take_sound_cuts(); live.take_sounds();
        journal.event('F'); (void)live.frame();
    }
    const auto file = live_dir.path / "mission.snapshot";
    snapshot::save(file, journal);
    const auto saved = snapshot::load(file);
    Engine restored("gamefiles/cd1-data");
    snapshot::restore({saved.bytes}, restored, replay_dir.path);
    const auto a = state(live, ship, "shields"), b = state(restored, ship, "shields");
    CHECK(a.destroyed && b.destroyed && a.health == b.health);
    CHECK(live.combat_report() == restored.combat_report());
    CHECK(live.frame().data == restored.frame().data);
}

TEST("Mission snapshot: page of the foreign rendering (menu 21) is replayed with the same buttons (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    snapshot::Workspace live_dir, replay_dir;
    auto journal = snapshot::begin(live_dir.path, {}, "m17x.int", "", false);
    Engine live("gamefiles/cd1-data");
    live.set_save_dir(live_dir.path.string());
    live.start("m17x.int");
    live.set_display_options({{"one", PortText::DisplayFilter, {PortText::ChoiceOff, PortText::ChoiceOn}, 1, 100},
                              {"two", PortText::DisplaySmoothing, {PortText::ChoiceOff, PortText::Choice2x, PortText::Choice4x}, 2, -1}});
    snapshot::note_display(journal, live);
    uint32_t t = 0;
    auto run = [&](int n) {
        for (int i = 0; i < n; ++i) {
            t += 20;
            journal.event('U', {t}); live.update(t);
            journal.event('D'); live.take_sound_cuts(); live.take_sounds();
            journal.event('F'); (void)live.frame();
        }
    };
    auto esc = [&] {
        InputEvent k; k.scancode = 41;
        for (int down = 1; down >= 0; --down) { journal.event('K', {41, 0, uint32_t(down) << 4}); live.key_event(k, down); }
    };
    auto click = [&](const MenuRect& r) {
        const uint32_t x = uint32_t(r.x + 5), y = uint32_t(r.y + 5);
        for (int down = 1; down >= 0; --down) { journal.event('B', {x, y, uint32_t(down), 1}); live.mouse_button(int(x), int(y), down, 1); run(3); }
    };
    run(50);
    for (int i = 0; i < 40 && !live.debug_menu(); ++i) { esc(); run(25); }
    CHECK(live.debug_menu());
    if (!live.debug_menu()) return;
    click(button_rect(0));                                   // SETTINGS (button field in the game)
    click(button_rect(4));
    CHECK(live.debug_menu() && live.debug_menu()->current() == kDisplayMenu);
    click(display_choice_rect(0, 2));
    CHECK(live.display_options()[0].choice == 0);
    Engine restored("gamefiles/cd1-data");
    snapshot::restore({journal.bytes}, restored, replay_dir.path);
    CHECK(restored.debug_menu() && restored.debug_menu()->current() == kDisplayMenu);
    CHECK(restored.display_options()[0].choice == 0 && restored.display_options()[1].choice == 2);
    CHECK(live.debug_crt_seed() == restored.debug_crt_seed());
    click(button_rect(5));                                   // BACK is one line lower
    Engine again("gamefiles/cd1-data");
    snapshot::Workspace again_dir;
    snapshot::restore({journal.bytes}, again, again_dir.path);
    CHECK(bool(live.debug_menu()) == bool(again.debug_menu()));
    if (live.debug_menu() && again.debug_menu()) CHECK(live.debug_menu()->current() == again.debug_menu()->current() && live.debug_menu()->set() == again.debug_menu()->set());
    CHECK(live.debug_crt_seed() == again.debug_crt_seed());
}

TEST("Mission snapshot: phaser points of foreign models are noted before the tick and restored (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    snapshot::Workspace live_dir, replay_dir;
    auto journal = snapshot::begin(live_dir.path, {}, "m17x.int", "", false);
    Engine live("gamefiles/cd1-data"), restored("gamefiles/cd1-data");
    int seen = 0;
    snapshot::note_mounts(journal, live, seen);
    const size_t before = journal.bytes.size();
    live.set_phaser_mounts({{"rel", {{{{1.5, 2, 3}, {1, 0, 0}, {0, 1, 0}, -45, 10, 2, -90}}, {-1, -2, -3}, {1, 2, 3.25}}}});
    snapshot::note_mounts(journal, live, seen);
    const size_t after = journal.bytes.size();
    snapshot::note_mounts(journal, live, seen);   // unchanged: no second entry
    CHECK(after > before && journal.bytes.size() == after);
    snapshot::restore({journal.bytes}, restored, replay_dir.path);
    CHECK(restored.phaser_mounts() == live.phaser_mounts());
}

TEST("Mission snapshot: true size of the space station is noted and restored only on toggling (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    snapshot::Workspace live_dir, replay_dir;
    auto journal = snapshot::begin(live_dir.path, {}, "m17x.int", "", false);
    Engine live("gamefiles/cd1-data"), restored("gamefiles/cd1-data");
    int seen = 0;
    const size_t before = journal.bytes.size();
    snapshot::note_station(journal, live, seen);
    CHECK(journal.bytes.size() == before);
    live.set_true_station_size(true);
    snapshot::note_station(journal, live, seen);
    snapshot::note_station(journal, live, seen);
    CHECK(journal.bytes.size() == before + 5);
    snapshot::restore({journal.bytes}, restored, replay_dir.path);
    CHECK(restored.true_station_size());
}

TEST("Mission snapshot: the change from the bridge into the full screen HUD with Shift+F2/F3 is replayed (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    snapshot::Workspace live_dir, replay_dir;
    auto journal = snapshot::begin(live_dir.path, {}, "m17x.int", "", false);
    Engine live("gamefiles/cd1-data"), restored("gamefiles/cd1-data");
    live.start("m17x.int");
    const auto key = [&](int code) { for (const bool down : {true, false}) { sfa::engine::InputEvent k; k.scancode = code; live.key_event(k, down); journal.event('K', {uint32_t(code), 0u, uint32_t(down << 4)}); } };
    uint32_t t = 0;
    const auto run = [&](uint32_t ms) { for (const uint32_t end = t + ms; t < end; t += 20) { live.update(t); journal.event('U', {t}); } };
    run(300); key(44); run(500); key(41); run(4000);
    CHECK(live.bridge_active() && !live.hud_active());
    live.enter_hud(); journal.event('V');
    CHECK(live.hud_active() && !live.bridge_active());
    snapshot::restore({journal.bytes}, restored, replay_dir.path);
    CHECK(restored.hud_active());
}
