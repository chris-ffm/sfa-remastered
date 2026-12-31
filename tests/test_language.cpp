#include "engine/engine.hpp"
#include "engine/language.hpp"
#include "test.hpp"

#include <filesystem>
#include <fstream>
#include <regex>
#include <set>

using namespace sfa::engine;

TEST("Language as the original: suffixes en/fr/ge/it/sp (0x5d0538) and letters efgis (0x5c37a8)") {
    CHECK(std::string(language_sdb_suffix(0)) == "en" && std::string(language_sdb_suffix(2)) == "ge" && std::string(language_sdb_suffix(4)) == "sp");
    CHECK(language_letter(0) == 'e' && language_letter(2) == 'g' && language_letter(3) == 'i');
    CHECK(std::string(language_sdb_suffix(7)) == "ge");                    // invalid: German
}

TEST("Port texts per language, a missing translation falls back to English") {
    CHECK(port_text(PortText::NetAddress, kLanguageGerman) == "ADRESSE");
    CHECK(port_text(PortText::NetAddress, 0) == "ADDRESS");
    CHECK(port_text(PortText::NetAddress, 1) == "ADRESSE");
    CHECK(port_text(PortText::WarpDown, kLanguageGerman) == "Warp ausgefallen");
    CHECK(port_text(PortText::ShieldsDown, 0) == "Shields down");
    for (int t = 0; t < int(PortText::Count); ++t)
        for (int l = 0; l < kLanguageCount; ++l) CHECK(!port_text(PortText(t), l).empty());
}

TEST("Language automatically by SFA_??.SDB, options.cfg \"language\" takes precedence (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/STRINGS/SFA_GE.SDB")) SKIP("no game data");
    namespace fs = std::filesystem;
    Engine e("gamefiles/cd1-data");
    CHECK(e.language() == kLanguageGerman);
    CHECK(e.debug_sdb_text("sfa_", 0x13c) == "SPIEL STARTEN");
    const std::string dir = (fs::temp_directory_path() / "sfa_language_test").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    { std::ofstream o(dir + "/options.cfg", std::ios::binary); o << "language = 0\r\n"; }
    Engine en("gamefiles/cd1-data");
    CHECK(en.debug_sdb_text("sfa_", 0x13c) == "SPIEL STARTEN");               // cache before the change
    en.set_save_dir(dir);
    CHECK(en.language() == 0 && en.keys().layout() == 0);                  // keyboard layout follows the language (0x55b4e0)
    CHECK(en.debug_sdb_text("sfa_", 0x13c).empty());                          // SFA_EN.SDB is missing on the German CD
    fs::remove_all(dir);
}

TEST("Key assignment follows the detected language at the start: file of the language, otherwise the built-in one (0x46e690; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/FONT3.AAF")) SKIP("no game data");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "sfa_language_keys_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "data/STRINGS");
    { std::ofstream o(dir / "data/STRINGS/SFA_EN.SDB", std::ios::binary); }
    fs::copy_file("gamefiles/cd1-data/FONT3.AAF", dir / "data/FONT3.AAF");
    const auto level2 = [&](const std::string& saves) {   // action 101, reverse level 2: @ (US), quotation mark (German)
        Engine e((dir / "data").string());
        e.set_save_dir((dir / saves).string());
        CHECK(e.language() == 0 && e.keys().layout() == 0);
        return e.keys().help_key_text(101) + std::to_string(e.keys().keys_of(101).empty() ? -1 : e.keys().keys_of(101)[0].code);
    };
    KeyBindings us(0), de(2);
    CHECK(level2("a") == us.help_key_text(101) + "64");
    CHECK(us.keys_of(101)[0].code == 64 && de.keys_of(101)[0].code == 34);
    CHECK(de.save((dir / "data/DEFAULTG.KBF").string()));   // belongs to the German version: does not count
    CHECK(level2("b") == us.help_key_text(101) + "64");
    fs::rename(dir / "data/DEFAULTG.KBF", dir / "data/DEFAULT.KBF");
    CHECK(level2("c") == us.help_key_text(101) + "34");
    fs::remove_all(dir);
}

TEST("Settings of the foreign rendering: operate the page, write and read options.cfg (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/STRINGS/SFA_GE.SDB")) SKIP("no game data");
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "sfa_display_test").string();
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::vector<DisplayOption> options = {{"one", PortText::DisplayFilter, {PortText::ChoiceOff, PortText::ChoiceOn}, 1, 100},
                                                {"two", PortText::DisplaySmoothing, {PortText::ChoiceOff, PortText::Choice2x, PortText::Choice4x}, 9, -1}};
    {
        Engine e("gamefiles/cd1-data");
        e.set_save_dir(dir);
        CHECK(!e.saved_display_option("one"));
        e.set_display_options(options);
        CHECK(e.display_options()[1].choice == 2);                       // invalid value limited
        e.debug_cmd("menu 0 5");
        uint32_t t = 0;
        auto run = [&](int n) { for (int i = 0; i < n; ++i) { e.update(t += 40); (void)e.frame(); } };
        auto click = [&](const MenuRect& r) { e.mouse_button(r.x + 3, r.y + 3, true, 1); run(2); e.mouse_button(r.x + 3, r.y + 3, false, 1); run(2); };
        run(3);
        click(button_rect(4));
        CHECK(e.debug_menu() && e.debug_menu()->current() == kDisplayMenu);
        click(display_choice_rect(0, 2));
        CHECK(e.display_options()[0].choice == 0);
        click({kDisplayList.x, kDisplayList.y + kDisplayRow, 9, 9});       // second line
        click(display_choice_rect(1, 3));
        CHECK(e.display_options()[1].choice == 1);
        click(button_rect(0));                                             // VIDEO: Verlassen schreibt
        CHECK(e.debug_menu()->current() == 13);
        e.set_display_options({});
        CHECK(e.debug_menu()->set() == 3);
    }
    Engine e("gamefiles/cd1-data");
    e.set_save_dir(dir);
    CHECK(e.saved_display_option("one") == std::pair(0, 100));
    CHECK(e.saved_display_option("two") == std::pair(1, -1));
    fs::remove_all(dir);
}

TEST("Language choice of the foreign rendering: applies to the game only with a matching string table, AUTO restores the detected language (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/STRINGS/SFA_GE.SDB")) SKIP("no game data");
    auto pick = [](int choice) {
        return std::vector<DisplayOption>{{kDisplayLanguage, PortText::DisplayLanguage, {PortText::ChoiceAuto, PortText::ChoiceEnglish, PortText::ChoiceFrench, PortText::ChoiceGerman, PortText::ChoiceItalian, PortText::ChoiceSpanish}, choice, -1}};
    };
    Engine e("gamefiles/cd1-data");
    e.set_display_options(pick(2));
    CHECK(e.language() == kLanguageGerman);                       // SFA_FR.SDB missing: game texts stay German
    // simulated bilingual installation: French table = copy of the German one
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "sfa_two_languages";
    fs::remove_all(root);
    fs::create_directories(root / "STRINGS");
    for (const char* n : {"SFA_GE.SDB", "SFA_FR.SDB"}) fs::copy_file("gamefiles/cd1-data/STRINGS/SFA_GE.SDB", root / "STRINGS" / n);
    fs::copy_file("gamefiles/cd1-data/FONT3.AAF", root / "FONT3.AAF");
    Engine two(root.string());
    const int found = two.language();
    CHECK(found == 1);                                            // first existing table
    two.set_display_options(pick(3));
    CHECK(two.language() == kLanguageGerman);
    two.set_display_options(pick(5));                             // Spanish missing: back to the detected language
    CHECK(two.language() == found);
    two.set_display_options(pick(3));
    two.set_display_options(pick(0));
    CHECK(two.language() == found);
    two.set_display_options(pick(3));
    two.set_display_options({});                                  // Originaldarstellung
    CHECK(two.language() == found);
    fs::remove_all(root);
}

TEST("Overview of keys and commands: complete, translated and narrow enough for its columns (only with game data)") {
    std::set<std::string> listed;
    for (const HelpLine& l : help_lines()) {
        for (const char* t : l.text) CHECK(*t);
        if (l.command) listed.insert(std::string(l.key).substr(0, std::string(l.key).find(' ')));
    }
    if (std::ifstream in("src/engine/console.cpp"); in) {   // every command of the console is in the list
        const std::string source((std::istreambuf_iterator<char>(in)), {}), from = source.substr(source.find("void Engine::console_command"));
        const std::regex command("(?:if|else if) \\(c == \"([a-z_]+)\"");
        for (std::sregex_iterator it(from.begin(), from.end(), command), end; it != end; ++it) { if ((*it)[1] == "movie") continue; CHECK(listed.count((*it)[1]));   // movie: undocumented on purpose
            listed.erase((*it)[1]); }
        CHECK(listed.empty());   // and nothing else
    }
    if (!std::filesystem::exists("gamefiles/cd1-data/STRINGS/SFA_GE.SDB")) SKIP("no game data");
    Engine e("gamefiles/cd1-data");
    e.debug_cmd("menu 0 5");
    e.update(40); (void)e.frame();
    for (int lang = 0; lang < kLanguageCount; ++lang)
        for (const HelpLine& l : help_lines()) {
            const int key = e.debug_text_width(100, KeyBindings::to_font_bytes(help_key(l, lang))), text = e.debug_text_width(100, KeyBindings::to_font_bytes(l.text[size_t(lang)]));
            const bool fits = key <= kKeysText - 8 && text <= (*l.key ? kKeysList.w - kKeysText - 2 : kKeysList.w - 6);
            if (!fits) std::printf("%s | %s: %d %d\n", l.key, l.text[size_t(lang)], key, text);
            CHECK(key > 0 || !*l.key); CHECK(fits);
        }
}
