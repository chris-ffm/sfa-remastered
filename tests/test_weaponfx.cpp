// Weapon module Remaster/weaponfx including synthesiser, without reference to the game and without OpenGL
#include "test.hpp"

#include "Remaster/weaponfx/sfxsynth/sfxsynth.hpp"
#include "Remaster/weaponfx/weaponfx.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>

TEST("sfxsynth: same call, same sound; length, level and error cases") {
    CHECK(sfxsynth::sounds().size() >= 4);
    for (const auto& [name, s] : sfxsynth::sounds()) {
        for (int rate : {8000, 22050, 48000}) {   // at 8000 Hz pitches above half the rate are dropped
            const auto a = sfxsynth::render(s, rate);
            CHECK(a.size() == size_t(s.seconds * rate) && a == sfxsynth::render(s, rate));
            int top = 0;
            for (int16_t v : a) top = std::max(top, std::abs(int(v)));
            CHECK(top == 28000 && std::abs(a.front()) < 600 && std::abs(a.back()) < 600);
        }
    }
    sfxsynth::Sound none;
    none.seconds = 0;
    CHECK(sfxsynth::render(none, 22050).empty() && sfxsynth::render(*sfxsynth::find("phaser"), 0).empty());
    CHECK(!sfxsynth::find("unknown"));
}

TEST("weaponfx: every named sound is there, the beam dies away after the hold time") {
    CHECK(weaponfx::weapons().size() >= 5);
    for (const auto& w : weaponfx::weapons()) CHECK(weaponfx::find(w.name) == &w && weaponfx::sound(w, 22050).empty() == w.sound.empty());
    CHECK(!weaponfx::find("unknown"));
    const auto& p = *weaponfx::find("phaser");
    CHECK(weaponfx::beam_strength(p, 0) == 1 && weaponfx::beam_strength(p, 0.79) > 0.4f && weaponfx::beam_strength(p, 0.79) < 0.6f && weaponfx::beam_strength(p, 0.9) == 0);
    for (const char* n : {"photon-st1", "photon-st3", "photon-st6"}) CHECK(weaponfx::find(n) && weaponfx::find(n)->own_colors && !weaponfx::find(n)->sound.empty());
    for (const char* n : {"phaser-gorn", "phaser-venturi"}) CHECK(weaponfx::find(n) && weaponfx::is_beam(*weaponfx::find(n)) && weaponfx::find(n)->own_colors && weaponfx::beam_strength(*weaponfx::find(n), 1) == 0);
    for (const char* n : {"photon-gorn", "photon-venturi"}) CHECK(weaponfx::find(n) && !weaponfx::is_beam(*weaponfx::find(n)) && weaponfx::find(n)->spin > 90 && weaponfx::find(n)->own_colors);
    CHECK(!p.own_colors && weaponfx::is_beam(p));
    CHECK(weaponfx::is_red(weaponfx::light_color(1, 0, 0)) && !weaponfx::is_red(weaponfx::light_color(0, 1, 0)));
}

TEST("weaponfx: text files replace and add weapons and sounds, errors name the line and change nothing") {
    std::string err;
    const auto phaser = sfxsynth::render(*sfxsynth::find("phaser"), 22050);
    CHECK(sfxsynth::load("sound probe  # remark\n  seconds 0.5\n  layer\n    band 1000 0.5 1\n", err) && err.empty());
    CHECK(sfxsynth::find("probe") && sfxsynth::render(*sfxsynth::find("probe"), 22050).size() == 11025 && sfxsynth::render(*sfxsynth::find("phaser"), 22050) == phaser);
    CHECK(!sfxsynth::load("sound phaser\n  seconds 0.5\n  sekunden 3\n", err) && err.starts_with("line 3") && sfxsynth::render(*sfxsynth::find("phaser"), 22050) == phaser);
    CHECK(!sfxsynth::load("sound x\n  seconds 1,5\n", err) && err.starts_with("line 2"));

    const auto dir = std::filesystem::temp_directory_path() / ("sfa-weaponfx-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);
    auto write = [&](const char* text) { std::ofstream(dir / "weapons.wfx") << text; };
    write("weapon probe\n  look bolt\n  half 9\n  sound probe\n");
    CHECK(weaponfx::load_dir(dir.string(), err) && weaponfx::find("probe")->half == 9 && weaponfx::find("probe")->look == weaponfx::Look::Bolt && weaponfx::find("phaser"));
    write("weapon probe\n  half 5\n  look nonsense\n");
    CHECK(!weaponfx::load_dir(dir.string(), err) && err.starts_with("weapons.wfx, line 3") && weaponfx::find("probe")->half == 9);
    std::filesystem::remove_all(dir);
    CHECK(weaponfx::load_dir(dir.string(), err));   // folder missing: everything stays
}
