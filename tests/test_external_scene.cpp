// Foreign 3D rendering (Engine::set_external_scene) and stereographic point position (render::stereo_bend)
#include "engine/engine.hpp"
#include "render/scene.hpp"
#include "test.hpp"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <set>

using sfa::engine::Engine;

TEST("Foreign 3D rendering: same random and same ship position as the original picture, bridge picture congruent, widescreen 854 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    b.set_external_scene(true, 854);
    uint32_t t = 0;
    sfa::formats::Rgba ia, ib;
    auto run = [&](uint32_t ms) {
        for (uint32_t end = t + ms; t < end; t += 40) { a.update(t); b.update(t); ia = a.frame(); ib = b.frame(); }
    };
    auto key = [&](int k) { a.key(k); b.key(k); };
    auto same = [&] {
        CHECK(a.debug_crt_seed() == b.debug_crt_seed());
        CHECK(a.ships().size() == b.ships().size());
        for (size_t i = 0; i < std::min(a.ships().size(), b.ships().size()); ++i) CHECK(a.ships()[i].flight.pos == b.ships()[i].flight.pos);
    };
    // transparent only in the 3D area, everything opaque as in the original. Soft edges of the bridge frame mix with the key colour
    // (1, 2, 1) instead of with the space picture: there up to 2 levels. Returns: count of transparent
    auto clear_pixels = [&](bool compare) {
        int clear = 0, wrong = 0;
        for (size_t i = 0; i < ib.data.size(); i += 4) {
            if (ib.data[i + 3] == 0) ++clear;
            else if (compare && ib.data[i + 3] == 255) 
                for (size_t k = 0; k < 3; ++k) wrong += std::abs(int(ia.data[i + k]) - int(ib.data[i + k])) > 2;
        }
        CHECK(wrong == 0);
        return clear;
    };
    a.start("m17x.int"); b.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { key(41); run(400); }
    same();
    CHECK(b.external_scene().active && !b.external_scene().wide && !a.external_scene().active);
    CHECK(clear_pixels(true) > 60000);          // window of the bridge
    a.debug_cmd("con view full"); b.debug_cmd("con view full");
    run(400);
    same();
    CHECK(b.external_scene().wide && b.external_scene().overlay.width == 854 && b.external_scene().overlay.height == 480);
    CHECK(b.external_scene().cam.width == 854 && b.external_scene().cam.height == 480);
    CHECK(clear_pixels(false) > 300000);         // displays lie in the widescreen picture, not in the 640 picture
    a.debug_cmd("con view outside"); b.debug_cmd("con view outside");
    run(1200);
    same();
    CHECK(b.external_scene().active && b.external_scene().wide);
}

TEST("Offset camera (chase view): only the widescreen HUD changes, random and flight stay equal, settings are noted within limits (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    a.set_external_scene(true, 854); b.set_external_scene(true, 854);
    uint32_t t = 0;
    auto run = [&](uint32_t ms) {
        for (uint32_t end = t + ms; t < end; t += 40) {
            a.update(t); b.update(t);
            const auto [pos, rot] = b.cockpit_axes();
            sfa::engine::ExternalView v;
            for (size_t i = 0; i < 3; ++i) v.pos[i] = pos[i] + 90 * rot[i * 3 + 1] - 400 * rot[i * 3 + 2];
            v.rot = rot; v.own = v.clear_low = true;
            b.set_external_view(v);
            (void)a.frame(); (void)b.frame();
        }
    };
    a.start("m17x.int"); b.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    CHECK(!b.external_scene().wide && b.external_scene().cam.pos == b.cockpit_axes().first && !b.external_scene().include_own);   // bridge: camera inside the ship
    CHECK(!b.hud_active());
    a.debug_cmd("con view full"); b.debug_cmd("con view full");
    a.key_hold(94); b.key_hold(94);
    run(1200);
    CHECK(a.external_scene().wide && b.external_scene().wide && b.hud_active());
    CHECK(b.external_scene().include_own && !a.external_scene().include_own && b.external_scene().cam.pos != b.cockpit_axes().first);
    CHECK(a.debug_crt_seed() == b.debug_crt_seed() && a.ships().size() == b.ships().size());
    for (size_t i = 0; i < std::min(a.ships().size(), b.ships().size()); ++i) CHECK(a.ships()[i].flight.pos == b.ships()[i].flight.pos && a.ships()[i].flight.rot == b.ships()[i].flight.rot);
    sfa::engine::InputEvent y, f3, turn;
    y.scancode = 29; y.keycode = 'y'; f3.scancode = 60; f3.shift = true; turn.scancode = 94;
    CHECK(b.key_unused(y) && b.key_unused(f3) && !b.key_unused(turn));   // zoom and toggle are on free keys
    CHECK(b.chase_tuning("size") == 85);
    b.console_command("chase size 62.5");
    CHECK(b.chase_tuning("size") == 62.5);
    b.console_command("chase size 9999");
    CHECK(b.chase_tuning("size") == 300);
    b.console_command("chase reset");
    CHECK(b.chase_tuning("size") == 85);
}

TEST("Mouse buttons in the full screen HUD: left primary, right secondary, also on a short click; not without the flag, at the edge and on the bridge (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    e.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { e.key(41); run(400); }
    e.console_command("tp 90000 90000 90000");   // away from the starbase: a hit there ends the mission
    e.console_command("action 114");   // red alert loads the weapons
    run(12000);
    auto beams = [&] { return e.remaster_view().shots.size(); };
    auto photons = [&] { return e.remaster_view().torpedoes.size(); };
    constexpr int kL = 1 | Engine::kMouseFire, kR = 2 | Engine::kMouseFire;
    auto click = [&](int x, int y, int button) { e.mouse_button(x, y, true, button); e.mouse_button(x, y, false, button); run(200); };
    click(320, 100, kR);
    CHECK(beams() == 0 && photons() == 0);   // bridge: the click only switches the view
    e.console_command("view full");
    run(200);
    click(320, 240, 1); click(320, 240, 2);
    CHECK(beams() == 0 && photons() == 0);
    click(320, 240, kL);
    CHECK(beams() == 1 && photons() == 0);
    click(320, 240, kR);
    CHECK(beams() == 1 && photons() == 1);
    run(1000);
    const auto newest = [&] { uint64_t id = 0; for (const auto& s : e.remaster_view().shots) id = std::max(id, s.id); return id; };
    const uint64_t before = newest();
    e.mouse_button(320, 240, true, kL); run(600);   // held: further banks
    CHECK(newest() > before);
    e.mouse_button(320, 470, false, kL); run(200);  // released over the bridge edge: belongs to the shot
    CHECK(e.debug_active_screen() == "fullview");
    run(9000);
    const uint64_t rest = newest();
    click(320, 470, kL);                            // click on the edge: back to the bridge, no shot
    CHECK(e.debug_active_screen() == "mainview" && newest() <= rest);
}

TEST("stereo_bend: picture centre and distance stay, half picture side = 2 · atan(stereo), unchanged without stereo") {
    sfa::render::Camera c;
    c.width = 854; c.height = 480; c.fov_deg = 100;
    const auto same = sfa::render::stereo_bend(c, {3, 4, 5});
    CHECK(same[0] == 3 && same[1] == 4 && same[2] == 5);
    c.stereo = std::tan(100 * 3.14159265358979 / 180 / 4);
    const auto mid = sfa::render::stereo_bend(c, {0, 0, 7});
    CHECK(std::abs(mid[0]) < 1e-9 && std::abs(mid[1]) < 1e-9 && mid[2] == 7);
    const double half = 50 * 3.14159265358979 / 180;   // point exactly at the picture edge
    const auto edge = sfa::render::stereo_bend(c, {std::sin(half), 0, std::cos(half)});
    CHECK(std::abs(edge[0] / edge[2] - std::tan(half)) < 1e-6);
}

TEST("Foreign text rendering: picture without texts otherwise pixel identical, covering by later areas, unknown characters as pixel font (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    std::bitset<256> chars;
    for (size_t c = 32; c < 256; ++c) chars.set(c);
    b.set_external_text(chars);
    uint32_t t = 0;
    sfa::formats::Rgba ia, ib;
    auto run = [&](uint32_t ms) {
        for (uint32_t end = t + ms; t < end; t += 40) { a.update(t); b.update(t); ia = a.frame(); ib = b.frame(); }
    };
    auto both = [&](const char* c) { a.debug_cmd(c); b.debug_cmd(c); };
    // deviations only within the text boxes; there the pixel font must be missing
    auto compare = [&] {
        const auto& layer = b.external_text(false);
        CHECK(!layer.runs.empty());
        int outside = 0, inside = 0;
        for (int y = 0; y < 480; ++y)
            for (int x = 0; x < 640; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (std::equal(&ia.data[i], &ia.data[i] + 4, &ib.data[i])) continue;
                bool in = false;
                for (const auto& r : layer.runs) in = in || (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + 24);
                ++(in ? inside : outside);
            }
        CHECK(outside == 0);
        CHECK(inside > 100);
    };
    a.start("m17x.int"); b.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    both("con view full"); run(400);
    compare();
    CHECK(a.debug_crt_seed() == b.debug_crt_seed());
    const size_t hud_runs = b.external_text(false).runs.size();
    both("menu 0 0"); run(400);
    compare();
    // the menu window lies over the mission objectives of the display: right part hidden, left edge free
    const auto& layer = b.external_text(false);
    CHECK(layer.runs.size() > hud_runs);
    size_t goal = layer.runs.size();
    for (size_t i = 0; i < layer.runs.size(); ++i) if (layer.runs[i].text == "MISSIONSZIELE") goal = i;
    CHECK(goal < layer.runs.size());
    if (goal < layer.runs.size()) {
        const auto& r = layer.runs[goal];
        const size_t row = size_t(r.y + 3) * 640;
        CHECK(layer.cover[row + size_t(r.x + 2)] < goal + 1);
        CHECK(layer.cover[row + size_t(r.x + r.width - 2)] >= goal + 1);
    }
    b.set_external_text({});
    run(40);
    CHECK(b.external_text(false).runs.empty() && ia.data == ib.data);
    chars.reset('M');   // line with a missing character: as in the original
    b.set_external_text(chars);
    run(40);
    for (const auto& r : b.external_text(false).runs) CHECK(r.text.find('M') == std::string::npos);
}

TEST("Foreign text rendering: dialog window stored as frame with colours, hides earlier texts, its own texts stay free (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    std::bitset<256> chars;
    e.set_external_text(chars.set());
    e.start("m01x.int");
    const auto& layer = e.external_text(false);
    auto window = [&] { size_t i = 0; while (i < layer.runs.size() && !layer.runs[i].height) ++i; return i; };
    uint32_t t = 0;
    for (; t < 20000; t += 40) {   // skip films up to the ship selection
        e.update(t);
        if (t % 400 == 0) e.key(41);
        (void)e.frame();
        if (window() < layer.runs.size()) break;
    }
    const size_t w = window();
    CHECK(w < layer.runs.size());
    if (w >= layer.runs.size()) return;
    const auto& r = layer.runs[w];
    CHECK(r.color.b > 200 && r.color.r < 40 && r.fill.b < 40);
    CHECK(layer.runs.size() > w + 1);
    for (size_t i = w + 1; i < layer.runs.size(); ++i) {
        const auto& l = layer.runs[i];
        CHECK(l.x >= r.x && l.x + l.width <= r.x + r.width && l.y >= r.y && l.y < r.y + r.height);
        CHECK(layer.cover[size_t(l.y + 2) * 640 + size_t(l.x + 1)] <= w);
    }
}

TEST("Foreign text rendering: display graphics stored with name and position only, random equal, without permission as in the original (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    std::bitset<256> chars;
    chars.set(1);   // graphics only: texts stay pixel font
    b.set_external_text(chars, {"radshort.gfx", "sgalert.gfx", "frdrbdr.gfx", "fullbdr1.gfx", "croshair.gfx"});
    uint32_t t = 0;
    sfa::formats::Rgba ia, ib;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { a.update(t); b.update(t); ia = a.frame(); ib = b.frame(); } };
    a.start("m17x.int"); b.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    const auto& layer = b.external_text(false);
    auto find = [&](const char* n) { size_t i = 0; while (i < layer.runs.size() && layer.runs[i].image != n) ++i; return i; };
    auto outside = [&] {   // deviations outside the stored graphics
        int n = 0;
        for (int y = 0; y < 480; ++y)
            for (int x = 0; x < 640; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (std::equal(&ia.data[i], &ia.data[i] + 4, &ib.data[i])) continue;
                bool in = false;
                for (const auto& r : layer.runs) in = in || (x >= r.clip.x && x < r.clip.x + r.clip.w && y >= r.clip.y && y < r.clip.y + r.clip.h);
                n += !in;
            }
        return n;
    };
    const size_t radar = find("radshort.gfx"), alert = find("sgalert.gfx");
    CHECK(radar < layer.runs.size() && alert < layer.runs.size());
    CHECK(ia.data != ib.data && outside() == 0);
    if (radar < layer.runs.size()) {
        const auto& r = layer.runs[radar];
        CHECK(r.x == 216 && r.y == 358 && r.width == 208 && r.height == 111 && r.clip.w == 208);
        CHECK(layer.cover[size_t(r.y + 56) * 640 + size_t(r.x + 11)] < radar + 1);     // left mark of the disc stays visible
    }
    a.debug_cmd("con view full"); b.debug_cmd("con view full");
    run(400);
    CHECK(find("frdrbdr.gfx") < layer.runs.size() && find("fullbdr1.gfx") < layer.runs.size() && outside() == 0);
    CHECK(a.debug_crt_seed() == b.debug_crt_seed());
    b.set_external_text({});
    run(40);
    CHECK(ia.data == ib.data);
}

TEST("Foreign text rendering: station symbols with rotation phase, buttons and mouse pointer only reported, otherwise original picture (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    std::bitset<256> chars;
    chars.set(1);
    b.set_external_text(chars, {"ea_icon.flc", "stdpwrup.gfx", "comicon1.flc", "commlogo.gfx", "pointers/default", "pointers/startrek",
                                  "engalloc.gfx", "buttons.gfx", "buttons.gfx@on", "grnslide.gfx", "chiq.gfx", "tr_eng01.flc", sfa::engine::TextRun::kWire,
                                  "science.gfx", "guide.gfx#0", "scibtns.gfx#range", "scibtns.gfx#range+", "commstat.gfx", "hailbtn.gfx#hail"});
    uint32_t t = 0;
    sfa::formats::Rgba ia, ib;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { a.update(t); b.update(t); ia = a.frame(); ib = b.frame(); } };
    a.start("m17x.int"); b.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    const auto& layer = b.external_text(false);
    auto find = [&](const char* n) { size_t i = 0; while (i < layer.runs.size() && layer.runs[i].image != n) ++i; return i; };
    auto outside = [&] {   // deviations outside the stored graphics and the pointer
        const auto& p = b.external_pointer();
        int n = 0;
        for (int y = 0; y < 480; ++y)
            for (int x = 0; x < 640; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                if (std::equal(&ia.data[i], &ia.data[i] + 4, &ib.data[i])) continue;
                bool in = std::abs(x - p.x) <= 32 && std::abs(y - p.y) <= 32;
                for (const auto& r : layer.runs) in = in || (x >= r.clip.x && x < r.clip.x + r.clip.w && y >= r.clip.y && y < r.clip.y + r.clip.h);
                n += !in;
            }
        return n;
    };
    a.debug_cmd("eng"); b.debug_cmd("eng");
    a.mouse_move(300, 200); b.mouse_move(300, 200);
    run(600);
    CHECK(b.external_pointer().visible && !b.external_pointer().wide && b.external_pointer().x == 300 && b.external_pointer().y == 200);
    CHECK(!a.external_pointer().visible);
    CHECK(find("stdpwrup.gfx") < layer.runs.size() && ia.data != ib.data && outside() == 0);
    // console: the background stays a picture and is reported in addition, bar with fill level, button without choice as ineffective (phase 1)
    const size_t wire = find(sfa::engine::TextRun::kWire);   // ship grid: edges in the field, rear ones first
    CHECK(wire < layer.runs.size() && layer.runs[wire].edges && layer.runs[wire].edges->size() > 50);
    if (wire < layer.runs.size() && layer.runs[wire].edges)
        CHECK(layer.runs[wire].edges->front().z >= layer.runs[wire].edges->back().z);
    const size_t power = find("stdpwrup.gfx"), bar = find("grnslide.gfx");
    CHECK(find("engalloc.gfx") == 0 && find("buttons.gfx") < layer.runs.size() && find("buttons.gfx@on") == layer.runs.size());
    CHECK(power < layer.runs.size() && layer.runs[power].phase == 1);
    CHECK(bar < layer.runs.size() && layer.runs[bar].width == 232 && layer.runs[bar].phase > 0 && layer.runs[bar].phase < .5);
    CHECK(ib.data[(size_t(20) * 640 + 300) * 4] == ia.data[(size_t(20) * 640 + 300) * 4]);
    const size_t icon = find("ea_icon.flc");
    CHECK(icon < layer.runs.size());
    if (icon < layer.runs.size()) {   // 60 frames of 67 ms: about 4 s per revolution, flowing in between
        const double p0 = layer.runs[icon].phase;
        run(400);
        const double d = layer.runs[find("ea_icon.flc")].phase - p0;
        CHECK(p0 >= 0 && p0 <= 1 && d - std::floor(d) > .05 && d - std::floor(d) < .15);
    }
    a.key(41); b.key(41);
    run(400);
    a.debug_cmd("comm"); b.debug_cmd("comm");
    run(600);
    CHECK(find("comicon1.flc") < layer.runs.size() && find("commlogo.gfx") < layer.runs.size() && outside() == 0);
    CHECK(find("commstat.gfx") == 0 && find("hailbtn.gfx#hail") < layer.runs.size() && layer.runs[find("hailbtn.gfx#hail")].phase == 1);   // ineffective without choice
    a.key(41); b.key(41);
    run(400);
    a.debug_cmd("sci"); b.debug_cmd("sci");
    run(600);
    // science: console, control cross and button cells; the map stores its grid as edges
    const size_t grid = find(sfa::engine::TextRun::kWire);
    const auto count = [&](const char* n) { return std::count_if(layer.runs.begin(), layer.runs.end(), [&](const auto& r) { return r.image == n; }); };
    CHECK(find("science.gfx") < layer.runs.size() && count("guide.gfx#0") == 2 && count("scibtns.gfx#range") == 2 && count("scibtns.gfx#range+") == 1 && outside() == 0);
    CHECK(grid < layer.runs.size() && layer.runs[grid].edges && layer.runs[grid].edges->size() > 60);
    CHECK(a.debug_crt_seed() == b.debug_crt_seed());
    b.set_external_text({});
    run(40);
    CHECK(ia.data == ib.data && !b.external_pointer().visible);
}

TEST("Foreign rendering: weapon, alert and speed display of the full screen HUD with their values (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine b("gamefiles/cd1-data");
    b.set_external_scene(true, 854);
    std::bitset<256> chars;
    b.set_external_text(chars.set(), {sfa::engine::TextRun::kWeapons, sfa::engine::TextRun::kImpulse, "sralert.flc", "syalert.flc", "sgalert.gfx"});
    b.start("m17x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { b.update(t); (void)b.frame(); } };
    run(1000);
    for (int i = 0; i < 12; ++i) { b.key(41); run(400); }
    b.debug_cmd("con view full");
    run(200);
    const auto weapons = [&]() -> const sfa::engine::TextRun::Weapons* {
        for (const auto& r : b.external_text(true).runs) if (r.weapons) return r.weapons.get();
        return nullptr;
    };
    const auto* w = weapons();
    CHECK(w != nullptr);
    if (!w) return;
    const auto& cs = b.ships()[size_t(b.player())].combat;
    CHECK(w->primary.size() == cs.phaser_banks.size() && w->secondary.size() == cs.photon_banks.size() && !w->primary.empty() && !w->secondary.empty());
    CHECK(w->stock == cs.torpedoes && !w->disable && !w->primary_name.empty() && !w->secondary_name.empty());
    for (const auto& x : w->primary) CHECK(!x.on);   // alert green: weapons off the grid
    b.key(4); run(200); b.key(21); run(6000);
    w = weapons();
    CHECK(w != nullptr);
    if (!w) return;
    for (const auto* v : {&w->primary, &w->secondary}) for (const auto& x : *v) CHECK(x.on && x.charge == 1.f);
    b.key(9);
    run(80);
    w = weapons();
    CHECK(w && w->disable);
    // alert display of the bridge in radar width, speed display with desired and actual
    const auto find = [&](const char* name) -> const sfa::engine::TextRun* {
        for (const auto& r : b.external_text(true).runs) if (r.image == name) return &r;
        return nullptr;
    };
    const auto* alert = find("sralert.flc");
    CHECK(alert && alert->width == 99);
    b.debug_cmd("con action 104");   // reverse level 5
    run(80);
    const auto* impulse = find(sfa::engine::TextRun::kImpulse);
    CHECK(impulse && !impulse->text.empty() && impulse->impulse.set == -0.5f && impulse->impulse.current > -0.5f);
    run(20000);
    impulse = find(sfa::engine::TextRun::kImpulse);
    CHECK(impulse && std::abs(impulse->impulse.current + 0.5f) < 0.02f);
}

TEST("Foreign rendering: target marking with lock only on an aimed shot, pointer for a target out of sight (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    using Target = sfa::engine::TextRun::Target;
    Engine b("gamefiles/cd1-data");
    b.set_external_scene(true, 854);
    std::bitset<256> chars;
    b.set_external_text(chars.set(), {sfa::engine::TextRun::kTarget});
    b.start("m17x.int");
    uint32_t t = 0;
    int target = -1;
    double ahead = 0;   // distance of the target in flight direction, 0 = leave position
    const auto run = [&](uint32_t ms) {
        for (uint32_t end = t + ms; t < end; t += 40) {
            if (ahead != 0) {
                const auto& f = b.ships()[size_t(b.player())].flight;
                const auto& p = b.ships()[size_t(target)].flight.pos;
                b.debug_set_player_pos(p[0] - f.rot[2] * ahead, p[1] - f.rot[5] * ahead, p[2] - f.rot[8] * ahead);
            }
            b.update(t);
            (void)b.frame();
        }
    };
    run(1000);
    for (int i = 0; i < 12; ++i) { b.key(41); run(400); }
    b.debug_cmd("con view full");
    b.key(4); run(200); b.key(21); run(6000);   // alert red: weapons on the grid
    for (size_t i = 0; i < b.ships().size(); ++i) {
        const auto& s = b.ships()[i];
        if (target < 0 && int(i) != b.player() && s.combat.alive && !s.deleted && s.system == b.ships()[size_t(b.player())].system && s.radius > 0) target = int(i);
    }
    CHECK(target >= 0);
    if (target < 0) return;
    const double r = b.ships()[size_t(target)].radius + b.ships()[size_t(b.player())].radius;
    const auto shown = [&]() -> const Target* {
        for (const auto& x : b.external_text(true).runs) if (x.image == sfa::engine::TextRun::kTarget) return &x.target;
        return nullptr;
    };
    ahead = r + 1000;
    b.debug_cmd("con target " + std::to_string(target));
    run(2000);
    CHECK(b.debug_target() == target);
    const Target* m = shown();
    CHECK(m && m->tone == Target::Red && m->away == 0 && m->phaser == 1 && m->photon == 1 && m->aim == 0);
    CHECK(m && m->phaser_ring > 0);
    run(2500);   // shown long enough: the rings fade, the lock itself stays
    m = shown();
    CHECK(m && m->phaser == 1 && m->photon == 1 && m->phaser_ring == 0 && m->photon_ring == 0);
    b.debug_cmd("con ring stay"); run(400);
    m = shown();
    CHECK(m && m->phaser_ring == 1 && m->photon_ring == 1);
    b.debug_cmd("con ring off"); run(1500);   // no rings: the frame stays, the lock is told by the points and strokes on its sides
    m = shown();
    CHECK(m && m->tone == Target::Red && m->phaser == 1 && m->photon == 1 && m->phaser_ring == 0 && m->photon_ring == 0);
    b.debug_cmd("con ring fade");
    ahead = r + 60000;   // out of range: the frame only
    run(2000);
    m = shown();
    CHECK(m && m->tone == Target::Blue && m->away == 0 && m->phaser == 0 && m->photon == 0);
    ahead = -(r + 1000);   // behind the ship: pointer instead of frame, no lock
    run(2000);
    m = shown();
    CHECK(m && m->away == 1 && m->phaser == 0 && m->photon == 0);
    run(2000);
    ahead = r + 1000;   // back in the picture after more than kForget: first the frame, then the lock with its ring
    run(200);
    m = shown();
    CHECK(m && m->away > 0 && m->away < 1 && m->phaser == 0);
    run(2000);
    m = shown();
    CHECK(m && m->away == 0 && m->phaser == 1 && m->phaser_ring > 0);
}

TEST("Foreign rendering: phaser box and radar points of the bridge, consoles of helm and navigation; the game state runs as in the original (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    using sfa::engine::TextRun;
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    std::bitset<256> chars;
    b.set_external_text(chars.set(), {TextRun::kBanks, TextRun::kBlips, TextRun::kDots, TextRun::kWire, "weapons.gfx", "wborder.gfx", "nav.gfx", "navb.gfx#execute", TextRun::kShip});
    a.start("m17x.int"); b.start("m17x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) for (Engine* e : {&a, &b}) { e->update(t); (void)e->frame(); } };
    const auto find = [&](const char* name) -> const TextRun* {
        for (const auto& r : b.external_text(false).runs) if (r.image == name) return &r;
        return nullptr;
    };
    const auto both = [&](const char* cmd) { for (Engine* e : {&a, &b}) e->debug_cmd(cmd); run(400); };
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    both("con view main");
    const TextRun* banks = find(TextRun::kBanks);
    CHECK(banks && banks->weapons && banks->weapons->primary.size() == b.ships()[size_t(b.player())].combat.phaser_banks.size());
    const TextRun* blips = find(TextRun::kBlips);
    CHECK(blips && blips->blips && !blips->blips->empty());   // Raumbasis
    if (blips && blips->blips)
        for (const auto& p : *blips->blips) CHECK(p.x >= 0 && p.x <= float(blips->width) && p.tip >= 0 && p.tip <= float(blips->height));
    for (Engine* e : {&a, &b}) e->key(98);   // nearest ship as target, otherwise the helm station shows no ring
    run(400);
    both("helm");
    CHECK(find("weapons.gfx") && find("wborder.gfx"));
    for (Engine* e : {&a, &b}) e->key(41);
    run(400);
    both("sci");
    const TextRun* symbol = find(TextRun::kShip);   // Nahbereichskarte
    CHECK(symbol && symbol->plan && symbol->plan->ship && symbol->width > 0);
    for (Engine* e : {&a, &b}) e->key(41);
    run(400);
    both("nav");
    CHECK(find("nav.gfx") && find("navb.gfx#execute"));
    const auto written = [&](const char* text) { for (const auto& r : b.external_text(false).runs) if (r.text == text) return true; return false; };
    CHECK(written("POSITION") && written("ROTATION"));   // painted in the original
    const TextRun* dots = find(TextRun::kDots);
    CHECK(dots && dots->edges && dots->edges->size() > 500);
    const auto &x = a.ships()[size_t(a.player())], &y = b.ships()[size_t(b.player())];
    CHECK(x.flight.pos == y.flight.pos && a.ships().size() == b.ships().size());
}

TEST("Foreign rendering: damage display stores ship, section colours and shields, the game state runs as in the original (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    b.set_external_scene(true, 854);
    std::bitset<256> chars;
    b.set_external_text(chars.set(), {sfa::engine::TextRun::kPlan});   // empty set of characters = off
    a.start("m17x.int"); b.start("m17x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) for (Engine* e : {&a, &b}) { e->update(t); (void)e->frame(); } };
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    for (Engine* e : {&a, &b}) { e->debug_cmd("con view full"); e->key(4); }
    run(200);
    for (Engine* e : {&a, &b}) e->key(21);   // red alert: shields on the grid
    run(2000);
    auto plan = [&]() -> const sfa::engine::TextRun::Plan* {
        for (const auto& r : b.external_text(true).runs) if (r.plan && r.plan->ship == &b.ships()[size_t(b.player())]) return r.plan.get();
        return nullptr;
    };
    const auto* p = plan();
    CHECK(p != nullptr);
    if (!p) return;
    const size_t n = p->ship->def.radar_sections.size();
    CHECK(p->mask && n > 0 && p->sections.size() == n);
    for (const auto& s : p->sections) CHECK(s.color.g > s.color.r);   // undamaged: green
    CHECK(p->shields[1].mask && p->shields[1].level > 0.9f);
    size_t hull = n;
    for (size_t i = 0; i < n; ++i) if (p->ship->def.radar_sections[i].second == "Hull Body") hull = i;
    CHECK(hull < n);
    if (hull >= n) return;
    for (Engine* e : {&a, &b}) e->debug_resource(e->player(), "Hull Body", true);
    run(40);
    p = plan();
    CHECK(p && p->sections[hull].color.r > p->sections[hull].color.g);   // destroyed: red
    // shield raising: after the end the band stands; after switching on again it runs once from the start
    run(1500);
    p = plan();
    constexpr uint32_t full = sfa::engine::TextRun::Plan::kRise;
    CHECK(p && p->raised == full && !p->station);
    for (Engine* e : {&a, &b}) e->key(4);
    run(200);
    for (Engine* e : {&a, &b}) e->key(10);   // alert green: shields off the grid
    run(2000);   // lowering: the band is gone after kRise, the points go out within kFall, both with the last strengths
    p = plan();
    CHECK(p && p->shields[1].level > .9f && p->raised == 0 && p->lit > .4f && p->lit < .7f);
    run(2400);
    p = plan();
    CHECK(p && p->shields[1].level == 0 && p->lit == 0.f);
    for (Engine* e : {&a, &b}) e->key(4);
    run(200);
    for (Engine* e : {&a, &b}) e->key(21);
    uint32_t first = full;
    for (int i = 0; i < 75 && first == full; ++i) { run(40); p = plan(); if (p && p->shields[1].level > 0) first = p->raised; }
    CHECK(first < 100);
    run(2000);
    p = plan();
    CHECK(p && p->raised == full);
    // tactical station: the own ship instead of entsld.flc, the raising runs on opening
    for (Engine* e : {&a, &b}) e->debug_cmd("helm");
    run(200);
    const auto station = [&]() -> const sfa::engine::TextRun::Plan* {
        for (const bool wide : {false, true}) for (const auto& r : b.external_text(wide).runs) if (r.plan && r.plan->station) return r.plan.get();
        return nullptr;
    };
    p = station();
    CHECK(p && p->ship == &b.ships()[size_t(b.player())] && p->shields[1].level == 1 && p->raised < 300);
    run(2000);
    p = station();
    CHECK(p && p->raised == full);
    CHECK(p && p->lit == 1.f);
    // switching off (green field): the ring builds down in kFall; every side shows its strength
    for (Engine* e : {&a, &b}) { e->mouse_move(479, 299); e->mouse_button(479, 299, true); e->mouse_button(479, 299, false); }
    float left = 1;
    for (int i = 0; i < 75 && left == 1.f; ++i) { run(40); p = station(); if (p) left = p->lit; }
    CHECK(left < 1.f && left > .95f);
    CHECK(p && p->raised < full && p->raised > full - 200);   // the band runs back
    run(2000);
    p = station();
    CHECK(p && p->lit < left - .4f && p->lit > left - .6f && p->raised == 0);
    for (size_t i = 0; p && i < 6; ++i) CHECK(p->shields[i].level == float(b.ships()[size_t(b.player())].combat.shield[i]));
    run(2400);
    p = station();
    CHECK(p && p->lit == 0.f);
    CHECK(a.debug_crt_seed() == b.debug_crt_seed());
}

TEST("Loading picture stays until the log scene, in its own colours (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no game data");
    for (const char* script : {"m02x.int", "m07x.int"}) {
        Engine e("gamefiles/cd1-data");
        e.start(script);
        uint32_t t = 0;
        int held = 0;
        for (; t < 6000 && e.logbook_camera() < 0; t += 20) {
            if (t % 200 == 0) e.key(44);
            e.update(t);
            const auto img = e.frame();
            if (!e.mission_title().loading) continue;
            ++held;
            // bar at (166, 384), middle of the first half: blue as in LOGO.PAL (with COLOR.PAL yellow green)
            const uint8_t* p = &img.data[(size_t(392) * 640 + 200) * 4];
            CHECK(p[2] > 100 && p[0] < 40 && p[1] < 40);
        }
        CHECK(held > 0);
        CHECK(e.logbook_camera() >= 0);
    }
}

TEST("Mission title: only with the log scene after the briefing, name from the mission list of the chosen language, gone after ESC (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M28X.INT")) SKIP("no game data");
    const char* names[] = {"The Ultimate Klingon", nullptr, "Der gr\xf6\xdfte Klingone", "Il Klingon Assoluto", nullptr};
    for (int lang = 0; lang < 5; ++lang) {
        Engine e("gamefiles/cd1-data");
        e.set_language(lang);
        e.start("m28x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { e.update(t); (void)e.frame(); } };
        run(400);
        CHECK(e.mission_title().text.empty());   // Briefing
        for (int i = 0; i < 40 && e.logbook_camera() < 0; ++i) { e.key(41); run(200); }
        const auto title = e.mission_title();
        CHECK(!title.text.empty() && title.ms < 240);
        if (names[lang]) CHECK(title.text == names[lang]);
        run(400);
        CHECK(e.mission_title().ms == title.ms + 400);
        e.key(41);
        CHECK(e.mission_title().text.empty());
    }
}

TEST("Extra areas of the display in the full screen HUD: above the regions of the game, own pointer, click reported once; none = captain's log as before (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.set_external_scene(true, 854);
    std::bitset<256> chars; chars.set('A');
    e.set_external_text(chars, {"pointers/default", "pointers/caplog"});
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { e.update(t); (void)e.frame(); } };
    e.start("m17x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { e.key(41); run(400); }
    const std::vector<std::pair<int, int>> top{{0, 0}, {640, 0}, {640, 55}, {0, 55}};
    e.set_extra_regions({{7, true, top, "default", 12, ""}});
    e.mouse_move(300, 5); run(80);
    CHECK(e.external_pointer().name == "caplog");   // bridge: the area belongs to the HUD
    e.debug_cmd("con view full");
    run(1200);
    auto click = [&] { e.mouse_button(300, 20, true); run(80); e.mouse_button(300, 20, false); run(80); };
    e.mouse_move(300, 200); run(80); e.mouse_move(300, 20); run(80);
    CHECK(e.external_pointer().name == "default" && e.external_pointer().frame == 12);
    click();
    CHECK(e.take_extra_click() == 7 && e.take_extra_click() == 0 && e.hud_active());
    e.set_extra_regions({{8, true, top, "default", 0, "Mainview"}});
    click();
    CHECK(e.take_extra_click() == 8 && e.debug_active_screen() == "mainview");
    e.debug_cmd("con view full"); e.set_extra_regions({});
    run(400);
    e.mouse_move(300, 200); run(80); e.mouse_move(300, 20); run(80);
    CHECK(e.external_pointer().name == "caplog");
    click();
    CHECK(e.take_extra_click() == 0 && !e.hud_active());   // log open
}

TEST("Ship previews of library and communications: with the alternative display only reported, without it drawn by the engine (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    b.set_external_scene(true, 854);
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { a.update(t); b.update(t); (void)a.frame(); (void)b.frame(); } };
    a.start("m12x.int"); b.start("m12x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    a.console_command("call m12x.int ssBeginBeta_Epsilon"); b.console_command("call m12x.int ssBeginBeta_Epsilon");   // scene with a Klingon ship
    run(1000);
    CHECK(!b.ship_preview());
    a.debug_cmd("comm"); b.debug_cmd("comm");
    run(600);
    for (int y = 254; y < 380 && !b.ship_preview(); y += 12)   // first ship in the list, bases show a sign
        for (const bool down : {true, false}) { a.mouse_button(130, y, down); b.mouse_button(130, y, down); run(120); }
    CHECK(!a.ship_preview());
    CHECK(b.ship_preview().has_value());
    if (b.ship_preview()) {
        const auto v = *b.ship_preview();
        CHECK(!v.id.empty() && v.model.mesh && !v.model.mesh->points.empty() && v.w == 147 && v.h == 161);
        const auto pa = a.frame(), pb = b.frame();
        int drawn = 0, left = 0;
        for (int y = v.y; y < v.y + v.h; ++y)
            for (int x = v.x; x < v.x + v.w; ++x) {
                const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
                drawn += pa.data[i] > 40; left += pb.data[i] > 40;
            }
        CHECK(drawn > 200); CHECK(left == 0);
    }
    a.key(41); b.key(41);
    run(600);
    CHECK(!b.ship_preview());
}

TEST("Planets of the library: every picture LIBnnPLT is reported for the alternative display, all other topics are not (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.set_external_scene(true, 854);
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) { e.update(t); (void)e.frame(); } };
    e.start("m12x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { e.key(41); run(400); }
    e.debug_cmd("lib");
    run(600);
    for (const bool down : {true, false}) { e.mouse_button(520, 134, down); run(60); }
    std::set<std::string> topics;
    std::set<int> pictures;
    for (int i = 0; i < 340; ++i) {
        const auto& v = e.ship_preview();
        if (v && !v->planet.empty()) {
            CHECK(v->picture >= 1 && v->picture <= 38 && v->w == 230 && v->h == 180);
            topics.insert(v->planet); pictures.insert(v->picture);
        }
        e.key(81); run(20);
    }
    CHECK(topics.size() == 36 && pictures.size() == 17);
}

TEST("Planet as target: science reports a grid sphere of the same planet that the scene describes (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.set_external_scene(true, 854);
    std::bitset<256> chars; chars.set();
    e.set_external_text(chars, {sfa::engine::TextRun::kGlobe});
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 40) { e.update(t); (void)e.frame(); } };
    e.start("m12x.int");
    run(1000);
    for (int i = 0; i < 12; ++i) { e.key(41); run(400); }
    e.console_command("call m12x.int ssBeginBeta_Epsilon"); run(9000);
    e.console_command("tp betaep"); run(200);
    e.console_command("target Beta Epsilon I"); run(200);
    e.console_command("near 90000"); run(200);
    const auto& x = e.external_scene();
    CHECK(x.active && x.focus);
    std::set<std::string> outside;
    if (x.active && x.focus) {
        const auto desc = e.describe_scene(x.cam, *x.focus, x.include_own, x.parent, x.reticles);
        for (size_t i = 0; i < desc.bodies.size(); ++i) outside.insert(x.focus->system + "/" + desc.bodies[i].name + "#" + std::to_string(i));
    }
    e.debug_cmd("sci"); run(400);
    int globes = 0;
    for (const auto& r : e.external_text(false).runs)
        if (r.image == sfa::engine::TextRun::kGlobe) { ++globes; CHECK(outside.count(r.globe.key) == 1 && !r.globe.sun && r.globe.texture >= 1 && r.globe.texture <= 18 && r.phase == 66); }
    CHECK(globes == 1);
}
