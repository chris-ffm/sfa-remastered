#include "engine/keymap.hpp"
#include "test.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

using namespace sfa::engine;

static InputEvent ev(int sc, int kc = 0, bool shift = false) { InputEvent e; e.scancode = sc; e.keycode = kc; e.shift = shift; return e; }

TEST("Keys: original bindings (numeric keypad flies, ALT/JOY1 fires, h hails)") {
    KeyBindings k(2);
    std::set<int> held = {0x48};                 // NUM8 held
    CHECK(k.direct_held(11, held, false));       // Hinunterneigen
    CHECK(!k.direct_held(12, held, false));
    CHECK(k.direct_held(7, held, true));         // with shift: slide up
    CHECK(!k.direct_held(11, held, true));       // under shift no longer pitch
    CHECK(k.direct_held(20, {0x38}, false));     // ALT = primary fire
    CHECK(k.direct_held(20, {kJoy1}, false));    // joystick button 1 (0x100 = JOY1, not a mouse button)
    CHECK(k.direct_held(19, {kJoy2}, false));
    auto a = k.event_actions(ev(11, 'h'));       // key h
    CHECK(a.size() == 1 && a[0] == 43);          // hail
    CHECK(k.event_actions(ev(62)).front() == 136);   // F5
    for (const int sc : {59, 60, 61}) {                // Shift+F2, F3, F4: free, the remaster uses them; F5 to F8 are taken
        auto e = ev(sc); e.shift = true;
        CHECK(k.event_actions(e).empty());
    }
    CHECK(k.event_actions(ev(98)).front() == 16);    // NUM0 = next ship
    CHECK(k.event_actions(ev(26, 'w', true)).front() == 22);   // Umschalt+w = Warp
}

TEST("Keys: digit row by layout (DE: shift+3 is §, action 102)") {
    KeyBindings de(2), us(0);
    CHECK(ascii_code(ev(32, '3', true), 2) == 0xa7);
    CHECK(de.event_actions(ev(32, '3', true)).front() == 102);
    CHECK(ascii_code(ev(32, '3', true), 0) == '#');
    // table 0x611990 per layout (gdb dump of the original): DE ⇧. = ":", ⇧ß = "?", Z/Y swapped; FR (AZERTY) digit row without shift "&"
    CHECK(ascii_code(ev(55, '.', true), 2) == ':' && ascii_code(ev(45, '-', true), 2) == '?');
    CHECK(ascii_code(ev(28, 'y', false), 2) == 'z' && ascii_code(ev(29, 'z', false), 2) == 'y' && ascii_code(ev(28, 'y', false), 0) == 'y');
    CHECK(ascii_code(ev(30, '1', false), 1) == '&' && ascii_code(ev(30, '1', true), 1) == '1');
    CHECK(us.event_actions(ev(30, '1')).front() == 81);   // thrust level 1
}

TEST("Keys: save, load, change") {
    KeyBindings k(2);
    CHECK(k.bind(20, "STRG"));                   // CTRL was secondary fire, goes to primary fire
    CHECK(!k.direct_held(19, {0x1d}, false));
    CHECK(k.direct_held(20, {0x1d}, false));
    CHECK(!k.bind(20, "gibtsnicht"));
    const std::string path = (std::filesystem::temp_directory_path() / "sfa_test_keys.cfg").string();
    CHECK(k.save(path));
    KeyBindings l(0);
    std::string err;
    CHECK(l.load(path, &err));
    CHECK(l.direct_held(20, {0x1d}, false));
    CHECK(l.find_action("Primär") == 20 && l.find_action("43") == 43 && l.find_action("zzz") == -1);
    k.unbind(43);
    CHECK(k.event_actions(ev(11, 'h')).empty());
    std::remove(path.c_str());
}

TEST("Keyboard page (0x43b840/0x43bca0): 48 lines in the order of the original (runtime dump under Wine)") {
    sfa::engine::KeyBindings k(2);
    const auto rows = k.page_rows();
    CHECK(rows.size() == 48);
    // action and key name per line, read on the original (gdb breakpoint 0x46d3a0, 2026-11-15)
    static const int act[48] = {45, 44, 41, 42, 43, 39, 46, 133, 2, 0, 1, 159, 156, 158, 157, 160, 20, 19, 120, 22, 132, 121, 47, 36,
                                115, 116, 35, 21, 117, 118, 119, 16, 17, 5, 6, 13, 14, 12, 11, 15, 3, 4, 7, 8, 9, 10, 20, 19};
    for (size_t i = 0; i < rows.size() && i < 48; ++i) CHECK(rows[i].action == act[i]);
    if (rows.size() == 48) {
        CHECK(k.page_key_name(rows[0].key) == "b");
        CHECK(k.page_key_name(rows[16].key) == "JOY1");
        CHECK(k.page_key_name(rows[42].key) == "<S>NUM8");
        CHECK(k.page_key_name(rows[46].key) == "ALT");
        CHECK(k.page_key_name(rows[47].key) == "STRG");
        CHECK(k.page_key_name(rows[9].key) == "BILD\x18");
    }
}

TEST("Keyboard page, new key (0x43b390): ascii swap, change into the shift list, hidden codes, not found") {
    using sfa::engine::KeyList;
    KeyBindings k(2);
    // the line of action 42 (key e) gets b, which action 45 had so far: both swap (0x43b411)
    CHECK(k.actions_for(KeyList::Ascii, 'e') == std::vector<int>{42});
    CHECK(k.actions_for(KeyList::Ascii, 'b') == std::vector<int>{45});
    k.rebind_page(42, {KeyList::Ascii, 'e'}, 'b', 0x30, false);
    CHECK(k.actions_for(KeyList::Ascii, 'b') == std::vector<int>{42});
    CHECK(k.actions_for(KeyList::Ascii, 'e') == std::vector<int>{45});

    // direct line NUM8 (action 11) with shift onto a free key (F12): the action moves into the shift list (0x43b64a)
    KeyBindings m(2);
    CHECK(m.actions_for(KeyList::Direct, 0x58).empty() && m.actions_for(KeyList::Shift, 0x58).empty());
    m.rebind_page(11, {KeyList::Direct, 0x48}, 0x7fff, 0x58, true);
    CHECK(m.actions_for(KeyList::Shift, 0x58) == std::vector<int>{11});
    CHECK(!m.direct_held(11, {0x48}, false));
    CHECK(m.direct_held(7, {0x48}, true));       // shift+NUM8 stays slide up

    // 0x46cce0: digits and enter are not accepted, letters are
    CHECK(k.key_page_hidden('1') && k.key_page_hidden(0xd) && !k.key_page_hidden('b'));

    // action without a code in the old list: "not found", nothing changes
    KeyBindings n(2);
    n.rebind_page(42, {KeyList::Direct, 0x12}, 'b', 0x30, false);
    CHECK(n.actions_for(KeyList::Ascii, 'e') == std::vector<int>{42} && n.actions_for(KeyList::Ascii, 'b') == std::vector<int>{45});
}

TEST("Keyboard page: a second key of the same action stays, changes can be repeated, letters have a name") {
    using sfa::engine::KeyList;
    KeyBindings k(2);
    CHECK(k.actions_for(KeyList::Direct, 0x38) == std::vector<int>{20} && k.actions_for(KeyList::Direct, 0x100) == std::vector<int>{20});
    k.rebind_page(20, {KeyList::Direct, 0x38}, 'b', 0x30, false);   // ALT → B
    CHECK(k.actions_for(KeyList::Direct, 0x38).empty());
    CHECK(k.actions_for(KeyList::Direct, 0x30) == std::vector<int>{20});
    CHECK(k.actions_for(KeyList::Direct, 0x100) == std::vector<int>{20});
    CHECK(k.page_key_name({KeyList::Direct, 0x30}) == "b");
    k.rebind_page(20, {KeyList::Direct, 0x30}, 'c', 0x2e, false);   // and once more: B → C
    CHECK(k.actions_for(KeyList::Direct, 0x30).empty());
    CHECK(k.actions_for(KeyList::Direct, 0x2e) == std::vector<int>{20});
    CHECK(k.actions_for(KeyList::Direct, 0x100) == std::vector<int>{20});
}

TEST("Changing the language keeps the player's keys, untouched defaults follow the layout") {
    using sfa::engine::KeyList;
    KeyBindings k(2);
    k.rebind_page(20, {KeyList::Direct, 0x38}, 'b', 0x30, false);
    k.change_layout(0);
    CHECK(k.layout() == 0);
    CHECK(k.actions_for(KeyList::Direct, 0x30) == std::vector<int>{20});
    KeyBindings d(2);
    d.change_layout(1);
    const KeyBindings fr(1);
    for (int c = 0; c < 0x21d; ++c) CHECK(d.actions_for(KeyList::Ascii, c) == fr.actions_for(KeyList::Ascii, c));
}

TEST("Character table 0x611990: caps lock per layout (preprocessor 0x55b920/0x55bc00/0x55c000/0x55c4f0/0x55c7d0), columns Alt/AltGr/Ctrl (gdb dump, reader 0x55d2bc)") {
    auto mod = [](int sc, bool shift, bool caps, bool alt, bool altgr, bool ctrl) {
        InputEvent e; e.scancode = sc; e.shift = shift; e.caps = caps; e.alt = alt; e.altgr = altgr; e.ctrl = ctrl; return e; };
    CHECK(ascii_code(mod(4, false, true, false, false, false), 2) == 'A');      // DE (0x55c000): caps lock sets shift
    CHECK(ascii_code(mod(4, true, true, false, false, false), 2) == 'A');       // … also with shift (no reversal)
    CHECK(ascii_code(mod(32, false, true, false, false, false), 2) == 0xa7);    // digits too: caps lock + 3 = ⇧3
    CHECK(ascii_code(mod(58, false, true, false, false, false), 2) == 0x154);   // and F1 → shift+F1
    CHECK(ascii_code(mod(4, false, true, false, false, false), 0) == 'A');      // EN (0x55b920): reverse the letters
    CHECK(ascii_code(mod(4, true, true, false, false, false), 0) == 'a');
    CHECK(ascii_code(mod(32, false, true, false, false, false), 0) == '3');     // not the digits
    CHECK(ascii_code(mod(58, false, true, false, false, false), 0) == 0x13b);
    CHECK(ascii_code(mod(4, true, true, false, false, false), 4) == ascii_code(mod(4, false, false, false, false, false), 4));   // 0x55c7d0: letters without
    CHECK(ascii_code(mod(32, false, true, false, false, false), 4) == ascii_code(mod(32, true, false, false, false, false), 4));  // digits with shift
    CHECK(ascii_code(mod(20, false, false, false, true, false), 2) == '@');     // AltGr + Q (DIK 0x10)
    CHECK(ascii_code(mod(31, false, false, false, true, false), 2) == 0xb2);    // AltGr + 2: ²
    CHECK(ascii_code(mod(20, false, true, false, true, false), 2) == '@');      // no reversal with Alt
    CHECK(ascii_code(mod(20, false, false, true, false, false), 2) == 0x110);   // Alt left + Q
    CHECK(ascii_code(mod(20, false, false, false, false, true), 2) == 0x11);    // Strg + Q
}

TEST("Character table 0x611990: letter list of caps lock as 0x55b9c0–0x55bbb7 (per layout)") {
    // fixed DIKs, then A/M/Q/W/Y/Z per layout (0x55b98d, 0x55ba26, 0x55ba7d, 0x55bae4, 0x55bb2b, 0x55bb72)
    const int fixed[] = {0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x31, 0x18, 0x19, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x2d};
    for (int l = 0; l < 5; ++l) {
        std::set<int> want(std::begin(fixed), std::end(fixed));
        want.insert({l == 1 ? 0x10 : 0x1e, l == 1 ? 0x27 : 0x32, l == 1 ? 0x1e : 0x10, l == 1 ? 0x2c : 0x11, l == 2 ? 0x2c : 0x15, l == 2 ? 0x15 : l == 1 ? 0x11 : 0x2c});
        std::set<int> got;
        for (int sc = 0; sc < 256; ++sc) {
            InputEvent e; e.scancode = sc;
            const int c = ascii_code(e, l);
            const int dik = sc == 51 ? 0x27 : direct_code(sc);   // the key to the right of L (DIK 0x27) is missing in direct_code
            if (c >= 'a' && c <= 'z' && dik) got.insert(dik);
        }
        CHECK(got == want);
    }
}

TEST("Dead keys 0x55bc00 (layout 1) and 0x55c000 (layout 2): kind and character with vowel") {
    auto ev = [](int sc, bool shift, bool caps = false) { InputEvent e; e.scancode = sc; e.shift = shift; e.caps = caps; return e; };
    CHECK(dead_key(ev(46, false), 2) == 2);          // ´ (DIK 0x0d)
    CHECK(dead_key(ev(46, true), 2) == 1);           // `
    CHECK(dead_key(ev(46, false, true), 2) == 1);    // caps lock sets shift in the entry
    CHECK(dead_key(ev(53, false), 2) == 3);          // ^ (DIK 0x29)
    CHECK(dead_key(ev(53, true), 2) == 0);           // ° is not a dead key
    CHECK(dead_key(ev(47, false), 1) == 3);          // Layout 1, DIK 0x1a: ^
    CHECK(dead_key(ev(47, true), 1) == 4);           // ¨
    CHECK(dead_key(ev(46, false), 0) == 0);
    CHECK(dead_key(ev(47, false), 2) == 0);          // ü
    CHECK(dead_compose(2, 2, ev(8, false), false) == 0xe9);   // ´e = é
    CHECK(dead_compose(2, 2, ev(8, true), false) == 0xe9);    // shift cleared directly on the vowel (0x55c16a)
    CHECK(dead_compose(2, 2, ev(8, true), true) == 0xc9);     // shift key in between: É
    CHECK(dead_compose(2, 1, ev(4, false), false) == 0xe0);   // `a = à
    CHECK(dead_compose(2, 3, ev(24, false), false) == 0xfb);  // ^u = û
    CHECK(dead_compose(2, 3, ev(27, false), false) == 0);     // no vowel
    CHECK(dead_compose(1, 4, ev(20, false), false) == 0xe4);  // layout 1: A lies on DIK 0x10 → ä
    CHECK(dead_compose(1, 4, ev(4, false), false) == 0);      // DIK 0x1e is Q there
    CHECK(dead_compose(1, 3, ev(12, false), false) == 0xee);  // î
    InputEvent c; c.code = 0xe9;
    CHECK(ascii_code(c, 2) == 0xe9);
}

TEST("Character table 0x611990: special keys with Shift/Alt/AltGr/Ctrl (gdb dump, equal in all layouts)") {
    auto mod = [](int sc, bool shift, bool alt, bool altgr, bool ctrl) {
        InputEvent e; e.scancode = sc; e.shift = shift; e.alt = alt; e.altgr = altgr; e.ctrl = ctrl; return e; };
    for (int l = 0; l < 5; ++l) {
        CHECK(ascii_code(mod(58, false, false, false, false), l) == 0x13b);
        CHECK(ascii_code(mod(58, true, false, false, false), l) == 0x154);     // Umschalt+F1
        CHECK(ascii_code(mod(62, true, false, false, false), l) == 0x158);     // Shift+F5: action 140
        CHECK(ascii_code(mod(58, false, true, false, false), l) == 0x168);
        CHECK(ascii_code(mod(67, false, false, true, false), l) == 0x171);     // AltGr+F10
        CHECK(ascii_code(mod(58, false, false, false, true), l) == 0x15e);
        CHECK(ascii_code(mod(68, true, false, false, false), l) == 0x187);     // F11
        CHECK(ascii_code(mod(69, false, false, false, true), l) == 0x18a);     // Strg+F12
        CHECK(ascii_code(mod(82, true, false, false, false), l) == 0x148);     // shift+↑ as ↑
        CHECK(ascii_code(mod(82, false, true, false, false), l) == 0x198);
        CHECK(ascii_code(mod(82, false, false, false, true), l) == 0x18d);
        CHECK(ascii_code(mod(76, false, false, false, true), l) == 0x193);     // Strg+Entf
        CHECK(ascii_code(mod(42, false, false, false, false), l) == 0x08);     // backspace
        CHECK(ascii_code(mod(42, false, false, false, true), l) == 0x7f);
        CHECK(ascii_code(mod(40, false, false, false, true), l) == 0x0a);      // Strg+Enter
        CHECK(ascii_code(mod(96, true, true, false, true), l) == 0x207);       // numeric keypad: query 0x44daa0, without modifier keys
    }
}

static std::string file_text(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

TEST("Keys: saving and loading keep every table (format 0x43bf30/0x43bdc0)") {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path();
    const std::string path = (tmp / "sfa_keys_roundtrip.kbf").string(), path2 = (tmp / "sfa_keys_roundtrip2.kbf").string();
    KeyBindings a;
    CHECK(a.bind(16, "n"));
    CHECK(a.save(path));
    KeyBindings b(0);
    CHECK(b.load(path));
    CHECK(b.save(path2));
    CHECK(file_text(path) == file_text(path2));
    CHECK(file_text(path).rfind("# Starfleet Academy Key Bindings (do not modify)\r\n1 0 -1\r\n", 0) == 0);
    CHECK(b.event_actions(ev(17, 'n')).front() == 16);
    // an event key for an action of type 2 (like NUM+ 119): line in list 1
    { std::ofstream f(path, std::ios::app | std::ios::binary); f << "1 106 119\r\n"; }
    CHECK(b.load(path));
    CHECK(b.event_actions(ev(13, 'j')).front() == 119);
    std::remove(path.c_str()); std::remove(path2.c_str());
}

TEST("Keys: custom.kbf in the old port format does not empty the bindings (falls back to DEFAULTG.KBF)") {
    const std::string path = (std::filesystem::temp_directory_path() / "sfa_test_keys_old_port.kbf").string();
    { std::ofstream f(path); f << "# KeyBindings für Starfleet Academy (Port)\nformat = 2\nlayout = 2\n44 Alarmstufe ändern = a\n20 Primärfeuer = ALT MAUS1\n"; }
    KeyBindings k(2);
    std::string err;
    CHECK(!k.load(path, &err));
    CHECK(!err.empty());
    CHECK(k.event_actions(ev(4, 'a')).front() == 44);
    std::remove(path.c_str());
}

TEST("Keys: built in bindings (0x434b30) save DEFAULTG.KBF of the CD byte identically") {
    const std::string orig = "gamefiles/cd1-data/DEFAULTG.KBF";
    if (!std::filesystem::exists(orig)) SKIP("no game data");
    const std::string path = (std::filesystem::temp_directory_path() / "sfa_test_keys_default.kbf").string();
    KeyBindings k(2);
    CHECK(k.save(path));
    CHECK(file_text(path) == file_text(orig));
    KeyBindings l(2);
    l.unbind(43);
    CHECK(l.load(orig));
    CHECK(l.event_actions(ev(11, 'h')).front() == 43);
    std::remove(path.c_str());
}

TEST("Keys: shift is DIK 0x2a/0x36 (0x434259/0x434266), shift list only with the shift key held") {
    CHECK(direct_code(225) == 0x2a && direct_code(229) == 0x36);
    KeyBindings m;
    m.set_defaults();
    // shift+NUM8 (0x48) belongs in the original bindings to the shift list, NUM8 alone to the direct list
    const auto d = m.actions_for(KeyList::Direct, 0x48), s = m.actions_for(KeyList::Shift, 0x48);
    CHECK(!d.empty() && !s.empty() && d != s);
    CHECK(m.direct_held(s[0], {0x48}, true) && !m.direct_held(s[0], {0x48}, false));
}

TEST("Help page: key text after 0x4378c0 (direct before shift before ascii, format \"%4s:  \")") {
    KeyBindings b(0);
    CHECK(b.help_key_text(34) == "  F1:  ");    // ascii 0x13b only
    CHECK(b.help_key_text(5) == "NUM1:  ");     // direct 0x4f
    CHECK(b.help_key_text(20) == " ALT:  ");    // direct 0x38 before 0x100 (JOY1)
    CHECK(b.help_key_text(23).empty());         // without SDB name (0x5f8a48 empty): line is dropped
    const auto g = KeyBindings::help_groups();
    CHECK(g.size() == 6);
    CHECK(g[0].size() == 8 && g[1].size() == 9 && g[2].size() == 2 && g[3].size() == 11 && g[4].size() == 5 && g[5].size() == 13);
}

TEST("Keyboard page: names from the string table of the language, saved key names stay the same") {
    KeyBindings k(0);
    const auto rows = k.page_rows();
    const std::string saved = k.key_name(rows[0].key);
    // numbers from the action table 0x435570, the key names 0x437c50 and 0x4381e0
    k.set_texts([](size_t i) { return i == 437 ? std::string("Pitch \xdcp") : i == 651 ? std::string("CTRL") : std::string(); });
    CHECK(k.action_name(12) == "Pitch \xc3\x9cp");                      // UTF-8
    CHECK(KeyBindings::to_font_bytes(k.action_name(12)) == "Pitch \xdcp");
    CHECK(k.action_name(11) == "Hinunterneigen");                       // missing in the table: name of the German edition
    CHECK(k.page_key_name({KeyList::Direct, 0x1d}) == "CTRL");
    CHECK(k.key_name({KeyList::Ascii, 0x1b}) == "ESC" && k.key_name(rows[0].key) == saved);
    k.set_action_name(12, "x");
    CHECK(k.action_name(12) == "x");                                    // renamed by the W menu
}
