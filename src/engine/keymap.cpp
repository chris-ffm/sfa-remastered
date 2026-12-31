#include "engine/keymap.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <utility>

namespace sfa::engine {

#include "engine/keymap_defaults.inc"
#include "engine/keymap_layouts.inc"

namespace {

std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// SDL scancode -> DirectInput scancode
struct DikEintrag { int sdl; int dik; const char* name; };
const DikEintrag kDik[] = {
    {89, 0x4f, "NUM1"}, {90, 0x50, "NUM2"}, {91, 0x51, "NUM3"}, {92, 0x4b, "NUM4"}, {93, 0x4c, "NUM5"}, {94, 0x4d, "NUM6"},
    {95, 0x47, "NUM7"}, {96, 0x48, "NUM8"}, {97, 0x49, "NUM9"}, {98, 0x52, "NUM0"},
    {226, 0x38, "ALT"}, {230, 0xb8, "ALTGR"}, {224, 0x1d, "STRG"}, {228, 0x9d, "STRGR"}, {225, 0x2a, "SHIFT"}, {229, 0x36, "SHIFTR"},
    {82, 0xc8, "UP"}, {81, 0xd0, "DOWN"}, {80, 0xcb, "LEFT"}, {79, 0xcd, "RGT"},
    {74, 0xc7, "POS1"}, {77, 0xcf, "END"}, {75, 0xc9, "BILD↑"}, {78, 0xd1, "BILD↓"},
    {44, 0x39, "SP"}, {40, 0x1c, "ENTER"}, {43, 0x0f, "TAB"},
    {20, 0x10, "Q"}, {26, 0x11, "W"}, {8, 0x12, "E"}, {21, 0x13, "R"}, {23, 0x14, "T"}, {28, 0x15, "Y"}, {24, 0x16, "U"}, {12, 0x17, "I"}, {18, 0x18, "O"}, {19, 0x19, "P"},
    {4, 0x1e, "A"}, {22, 0x1f, "S"}, {7, 0x20, "D"}, {9, 0x21, "F"}, {10, 0x22, "G"}, {11, 0x23, "H"}, {13, 0x24, "J"}, {14, 0x25, "K"}, {15, 0x26, "L"},
    {29, 0x2c, "Z"}, {27, 0x2d, "X"}, {6, 0x2e, "C"}, {25, 0x2f, "V"}, {5, 0x30, "B"}, {17, 0x31, "N"}, {16, 0x32, "M"},
    {54, 0x33, ","}, {55, 0x34, "."}, {47, 0x1a, "["}, {48, 0x1b, "]"},
    {30, 0x02, "1"}, {31, 0x03, "2"}, {32, 0x04, "3"}, {33, 0x05, "4"}, {34, 0x06, "5"}, {35, 0x07, "6"}, {36, 0x08, "7"}, {37, 0x09, "8"}, {38, 0x0a, "9"}, {39, 0x0b, "0"},
    {86, 0x4a, "NUM-"}, {87, 0x4e, "NUM+"}, {85, 0x37, "NUM*"}, {84, 0xb5, "NUM/"},
};
const char* kShiftPrefix = "SHIFT+";

} // namespace

const OriginalAction* original_action(int id) {
    for (const auto& a : kOriginalActions) if (a.id == id) return &a;
    return nullptr;
}

std::string original_key_name(int code) {
    for (const auto& t : kOriginalKeyNames) if (t.code == code) return t.name;
    if (code > 0x20 && code < 0x7f) return std::string(1, char(code));
    return "";
}

int direct_code(int sc) {
    for (const auto& d : kDik) if (d.sdl == sc) return d.dik;
    return 0;
}

// SDL scancode of the character keys → DirectInput scancode (same key position)
static int char_dik(int sc) {
    static const std::pair<int, int> kExtra[] = {{45, 0x0c}, {46, 0x0d}, {49, 0x2b}, {50, 0x2b}, {51, 0x27}, {52, 0x28}, {53, 0x29}, {56, 0x35}, {100, 0x56}};
    for (const auto& [s, d] : kExtra) if (s == sc) return d;
    if ((sc >= 4 && sc <= 39) || sc == 47 || sc == 48 || sc == 54 || sc == 55) return direct_code(sc);
    return 0;
}

namespace {

// special keys of the table 0x611990 (identical in all five layouts, gdb dump 2026-11-17): columns none, Shift, left Alt, AltGr, Ctrl
struct SpecialRow { int sdl; uint16_t c[5]; };
const SpecialRow kSpecial[] = {
    {41, {0x1b, 0x1b, 0x1b, 0x1b, 0x1b}}, {42, {0x08, 0x08, 0x08, 0x08, 0x7f}}, {43, {0x09, 0x09, 0x09, 0x09, 0x09}},
    {40, {0x0d, 0x0d, 0x0d, 0x0d, 0x0a}}, {44, {0x20, 0x20, 0x20, 0x20, 0x20}},
    {68, {0x185, 0x187, 0x18b, 0x18b, 0x189}}, {69, {0x186, 0x188, 0x18c, 0x18c, 0x18a}},
    {74, {0x147, 0x147, 0x197, 0x197, 0x177}}, {82, {0x148, 0x148, 0x198, 0x198, 0x18d}}, {75, {0x149, 0x149, 0x199, 0x199, 0x184}},
    {80, {0x14b, 0x14b, 0x19b, 0x19b, 0x173}}, {79, {0x14d, 0x14d, 0x19d, 0x19d, 0x174}}, {77, {0x14f, 0x14f, 0x19f, 0x19f, 0x175}},
    {81, {0x150, 0x150, 0x1a0, 0x1a0, 0x191}}, {78, {0x151, 0x151, 0x1a1, 0x1a1, 0x176}}, {73, {0x152, 0x152, 0x1a2, 0x1a2, 0x192}},
    {76, {0x153, 0x153, 0x1a3, 0x1a3, 0x193}},
};

// caps lock: preprocessor per layout ([0x5d12a0], set 0x55b4fd–0x55b539) before the reader 0x55d1a0. 0/3 (0x55b920/0x55c4f0): for
// letters invert Shift; 1/2 (0x55bc00/0x55c000): set Shift for every key; 4 (0x55c7d0): set, clear for letters
// (0x55c840, 0x55ca74). Letters: list 0x55b9c0–0x55bbb7 (A/M/Q/W/Y/Z shifted per layout) = keys with a–z in the column without Shift
bool shift_column(const InputEvent& e, int layout, bool letter) {
    if (!e.caps) return e.shift;
    if (layout == 0 || layout == 3) return letter ? !e.shift : e.shift;
    return layout == 4 ? !letter : true;
}

} // namespace

int ascii_code(const InputEvent& e, int layout) {
    if (e.code) return e.code;
    const int sc = e.scancode;
    // reader 0x55d2bc: Ctrl → column +10, left Alt → +6, AltGr → +8, Shift → +4, otherwise +2 (flags 0x180 / 0x20 / 0x40 / 0x18, set 0x55b830–0x55b889)
    auto column = [&](bool letter) { return e.ctrl ? 4 : e.alt ? 2 : e.altgr ? 3 : shift_column(e, layout, letter) ? 1 : 0; };
    if (const int dik = char_dik(sc); dik != 0 && layout >= 0 && layout < 5)
        for (const auto& t : kLayoutChars)
            if (t.dik == dik) return t.c[layout][column(t.c[layout][0] >= 'a' && t.c[layout][0] <= 'z')];
    if (sc >= 58 && sc <= 67) { const int i = sc - 58; const int base[5] = {0x13b, 0x154, 0x168, 0x168, 0x15e}; return base[column(false)] + i; }   // F1–F10
    for (const auto& r : kSpecial) if (r.sdl == sc) return r.c[column(false)];
    // number pad, Alt and Ctrl: not from the table (0x55d1a0 returns −1 as long as [0x5d1288] ≠ 0) but the query 0x44daa0 through the
    // key state 0x61b5c0 with codes from 0x5c5348
    switch (sc) {
    case 98: return 0x200; case 89: case 90: case 91: case 92: return 0x200 + (sc - 88);
    case 93: return 0x14c; case 94: case 95: case 96: case 97: return 0x205 + (sc - 94);
    case 99: return 0x209; case 88: return 0x20a; case 87: return 0x20b; case 86: return 0x20c; case 85: return 0x20d; case 84: return 0x20e;
    case 226: case 230: return 0x20f; case 224: case 228: return 0x210;
    default: break;
    }
    if (e.keycode > 0x20 && e.keycode < 0x7f) return e.keycode;
    return 0;
}

KeyBindings::KeyBindings(int layout) : layout_(layout) { set_defaults(); }

void KeyBindings::change_layout(int layout) {
    auto same = [&](const KeyBindings& o) {
        for (KeyList l : {KeyList::Ascii, KeyList::Direct, KeyList::Shift})
            for (int code = 0; code < (l == KeyList::Ascii ? 0x21d : 0x10c); ++code)
                if (table_at(l, code) != o.table_at(l, code)) return false;
        return true;
    };
    bool defaults = false;
    for (int l = 0; l < 5 && !defaults; ++l) defaults = same(KeyBindings(l));
    layout_ = layout;
    if (defaults) set_defaults();
}

void KeyBindings::set_defaults() {
    map_.clear(); ids_.clear();
    for (const auto& a : kOriginalActions) ids_.push_back(a.id);
    auto add = [&](int act, KeyList l, int code) { map_[act].push_back({l, code}); };
    for (const auto& b : kOriginalBinding)
        if (b.layout == -1 || b.layout == layout_) add(b.action, static_cast<KeyList>(b.list), b.code);
}

std::string KeyBindings::to_font_bytes(const std::string& u) {
    std::string out;
    for (size_t i = 0; i < u.size();) {
        const unsigned char c = static_cast<unsigned char>(u[i]);
        uint32_t cp = c; size_t len = 1;
        if (c >= 0xf0 && i + 3 < u.size()) { cp = ((c & 7u) << 18) | ((u[i + 1] & 0x3fu) << 12) | ((u[i + 2] & 0x3fu) << 6) | (u[i + 3] & 0x3fu); len = 4; }
        else if (c >= 0xe0 && i + 2 < u.size()) { cp = ((c & 0xfu) << 12) | ((u[i + 1] & 0x3fu) << 6) | (u[i + 2] & 0x3fu); len = 3; }
        else if (c >= 0xc0 && i + 1 < u.size()) { cp = ((c & 0x1fu) << 6) | (u[i + 1] & 0x3fu); len = 2; }
        i += len;
        if (cp == 0x2191) out += '\x18'; else if (cp == 0x2193) out += '\x19';
        else out += static_cast<char>(cp < 256 ? cp : '?');
    }
    return out;
}

namespace {
std::string utf8(const std::string& font_bytes) {   // reversed by to_font_bytes
    std::string out;
    for (const char ch : font_bytes) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x80) out += ch;
        else { out += char(0xc0 | (c >> 6)); out += char(0x80 | (c & 0x3f)); }
    }
    return out;
}
}

void KeyBindings::set_texts(const std::function<std::string(size_t)>& text) {
    const auto fill = [&](std::map<int, std::string>& to, const auto& table, bool utf) {
        to.clear();
        for (const OriginalText& t : table)
            if (const std::string s = text(size_t(t.text)); !s.empty()) to[t.id] = utf ? utf8(s) : s;
    };
    fill(action_texts_, kActionTexts, true);
    fill(key_texts_, kKeyTexts, false);
    fill(direct_key_texts_, kDirectKeyTexts, false);
}

std::string KeyBindings::ascii_text(int code) const {
    const auto t = key_texts_.find(code);
    return t != key_texts_.end() ? t->second : to_font_bytes(original_key_name(code));
}

std::string KeyBindings::direct_text(int code) const {
    if (const auto t = direct_key_texts_.find(code); t != direct_key_texts_.end()) return t->second;
    for (const auto& d : kOriginalDirectKeyNames) if (d.code == code) return d.name;
    return {};
}

std::string KeyBindings::page_key_name(const Key& t) const {
    if (t.list == KeyList::Ascii) return key_texts_.count(t.code) ? key_texts_.at(t.code) : to_font_bytes(key_name(t));
    std::string n = direct_text(t.code);
    if (n.empty()) n = ascii_text(to_ascii(t.code));   // letters: name as on the help page (0x506b90); the original shows "???"
    if (n.empty()) n = "???";   // 0x5c33c4: unknown key
    return t.list == KeyList::Shift ? "<S>" + n : n;   // prefix [0x5c3640]
}

// help page (0x4378c0): first code of the direct table (0x5f9458, 0..0x10b), then shift (0x5f9d44), then ascii (0..0x21c) on which the
// action lies. Direct/shift: right ALT 0xb8 → 0x38, right CTRL 0x9d → 0x1d; name 0x4381e0, for "???" the ascii name of the key
// (0x506b90 → 0x437c50). Ascii: name 0x437c50, for "???" the direct name (0x5069a0 → 0x4381e0). Format "%4s:  " (0x5c33bc) or
// "<S>%4s:  " (0x5c33b0). Without a name of the action (0x5f8a48 +0/+4 empty) or without a key the line stays empty.
std::vector<std::vector<int>> KeyBindings::help_groups() {
    std::vector<std::vector<int>> g(1);
    for (int a : kKeyPageGroups) { if (a < 0) g.emplace_back(); else g.back().push_back(a); }
    return g;
}

std::string KeyBindings::help_key_text(int action) const {
    bool named = false;
    for (int n : kOriginalNamedActions) if (n == action) named = true;
    if (!named) return {};
    auto direct_name = [&](int c) { const std::string n = direct_text(c); return n.empty() ? std::string("???") : n; };
    auto ascii_name = [&](int c) { const std::string n = ascii_text(c); return n.empty() ? std::string("???") : n; };
    auto fmt = [](const char* f, const std::string& n) { char b[64]; std::snprintf(b, sizeof b, f, n.c_str()); return std::string(b); };
    for (KeyList l : {KeyList::Direct, KeyList::Shift})
        for (int c = 0; c < 0x10c; ++c) {
            if (table_at(l, c) != action) continue;
            if (c == 0xb8) c = 0x38;
            if (c == 0x9d) c = 0x1d;
            std::string n = direct_name(c);
            if (n == "???") n = ascii_name(to_ascii(c));
            return fmt(l == KeyList::Shift ? "<S>%4s:  " : "%4s:  ", n);
        }
    for (int c = 0; c < 0x21d; ++c) {
        if (table_at(KeyList::Ascii, c) != action) continue;
        std::string n = ascii_name(c);
        if (n == "???") n = direct_name(to_direct(c));
        return fmt("%4s:  ", n);
    }
    return {};
}

// keyboard page: 0x43b840 builds one line per assignment (ascii 0..0x21c without the codes from 0x46cce0, then direct and shift 0..0x10b),
// only actions with their own SDB name; 0x43bca0 then fetches, per action of the sort groups (without 24 and 34), every match to the next position.
std::vector<KeyBindings::PageRow> KeyBindings::page_rows() const {
    auto named = [](int a) { for (int n : kOriginalNamedActions) if (n == a) return true; return false; };
    std::vector<PageRow> rows;
    const KeyList lists[3] = {KeyList::Ascii, KeyList::Direct, KeyList::Shift};
    for (KeyList l : lists) {
        const int n = l == KeyList::Ascii ? 0x21d : 0x10c;
        for (int code = 0; code < n; ++code) {
            if (l == KeyList::Ascii && key_page_hidden(code)) continue;
            for (int a : actions_for(l, code))
                if (named(a)) rows.push_back({a, Key{l, code}});
        }
    }
    size_t slot = 0;
    for (int a : kKeyPageGroups) {
        if (a < 0 || a == 24 || a == 34) continue;
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].action == a && slot < rows.size()) std::swap(rows[i], rows[slot]);
        ++slot;
    }
    return rows;
}

bool KeyBindings::key_page_hidden(int code) const {
    for (int c : kKeyPageHidden) if (c == code) return true;
    for (int c : kKeyPageHiddenLayout[std::clamp(layout_, 0, 4)]) if (c == code) return true;
    return false;
}

int KeyBindings::table_at(KeyList l, int code) const {
    for (const auto& [act, ts] : map_) for (const auto& t : ts) if (t.list == l && t.code == code) return act;
    return -1;
}

void KeyBindings::table_set(KeyList l, int code, int action) {
    for (auto& [act, ts] : map_) ts.erase(std::remove_if(ts.begin(), ts.end(), [&](const Key& x) { return x.list == l && x.code == code; }), ts.end());
    if (action >= 0) map_[action].push_back({l, code});
}

// 0x5069a0 (special table 0x506ac0 / keyboard layout 0x55b570) and 0x506b90 (table [0x6033b0]) convert between ascii and direct code
// of the same key. Derived through the physical key: ascii_code and direct_code describe the same SDL key; without a match 0.
int KeyBindings::to_direct(int ascii) const {
    for (int sc = 0; sc < 256; ++sc)
        for (bool sh : {false, true}) {
            InputEvent e; e.scancode = sc; e.shift = sh;
            if (ascii_code(e, layout_) == ascii) return direct_code(sc);
        }
    return 0;
}

int KeyBindings::to_ascii(int direct) const {
    for (int sc = 0; sc < 256; ++sc)
        if (direct_code(sc) == direct) { InputEvent e; e.scancode = sc; return ascii_code(e, layout_); }
    return 0;
}

// 0x43b390: k = code of the chosen line; then swap depending on the old list and Shift. A = ascii, D = direct, S = shift;
// a/d = new key. The input types that 0x43b800 changes along the way ([action·16 + 0x5f8a50] between 2 and 3) have no effect in the port:
// direct_held queries held actions through the list of the key.
// Deliberate deviation: the original takes the last code of the action in the old list, not that of the line. With two keys on one action
// (fire: ALT and JOY1) it therefore changes the wrong line.
void KeyBindings::rebind_page(int act, Key old, int a, int d, bool sh) {
    const KeyList A = KeyList::Ascii, D = KeyList::Direct, S = KeyList::Shift;
    const KeyList old_list = old.list;
    const int k = old.code;
    if (table_at(old_list, k) != act) return;   // 0x43b3f9 / 0x43b50a / 0x43b694: message "not found", change nothing
    auto at = [&](KeyList l, int c) { return table_at(l, c); };
    auto set = [&](KeyList l, int c, int v) { table_set(l, c, v); };
    auto swap_codes = [&](KeyList l, int c1, int c2) { const int v1 = at(l, c1), v2 = at(l, c2); set(l, c1, v2); set(l, c2, v1); };
    if (old_list == A) {   // 0x43b3d9
        if (at(A, a) != -1) { set(A, k, at(A, a)); set(A, a, act); return; }   // 0x43b411: swap both ascii keys
        const KeyList x = sh ? S : D;                                           // 0x43b42d / 0x43b489
        if (at(x, d) != -1) swap_codes(x, to_direct(k), d);
        set(A, k, -1); set(A, a, act);
        return;
    }
    if (old_list == D) {   // 0x43b4ec
        if (!sh) {
            if (at(D, d) != -1) { set(D, k, at(D, d)); set(D, d, act); return; }   // 0x43b52e
            if (at(A, a) != -1) swap_codes(A, to_ascii(k), a);                    // 0x43b54e
            set(D, k, -1); set(D, d, act);
            return;
        }
        if (at(S, d) != -1) { set(D, k, at(S, d)); set(S, d, act); return; }       // 0x43b5b1: the action moves into the shift list
        if (at(A, a) != -1) { swap_codes(A, to_ascii(k), a); set(S, d, act); set(D, k, at(S, k)); set(S, k, -1); return; }   // 0x43b5e3
        set(D, k, -1); set(S, d, act);                                              // 0x43b64a
        return;
    }
    if (sh) {   // 0x43b674, old list shift
        if (at(S, d) != -1) { set(S, k, at(S, d)); set(S, d, act); return; }       // 0x43b6b8
        if (at(A, a) != -1) swap_codes(A, to_ascii(k), a);                        // 0x43b6d0
        set(S, k, -1); set(S, d, act);
        return;
    }
    if (at(D, d) != -1) { set(S, k, at(D, d)); set(D, d, act); return; }           // 0x43b733: the action moves into the direct list
    if (at(A, a) != -1) { swap_codes(A, to_ascii(k), a); set(D, d, act); set(S, k, at(D, k)); set(D, k, -1); return; }   // 0x43b75f
    set(S, k, -1); set(D, d, act);                                                  // 0x43b7ca
}

const std::vector<Key>& KeyBindings::keys_of(int action) const {
    static const std::vector<Key> leer;
    auto it = map_.find(action);
    return it == map_.end() ? leer : it->second;
}

std::vector<int> KeyBindings::actions_for(KeyList l, int code) const {
    std::vector<int> r;
    for (const auto& [act, ts] : map_) for (const auto& t : ts) if (t.list == l && t.code == code) { r.push_back(act); break; }
    return r;
}

uint32_t joy_bits(const JoyState& j) {
    if (!j.present) return 0;   // 0x433671: no joystick → 0
    uint32_t r = 0;
    for (int i = 0; i < 4; ++i) if (j.buttons & (1u << i)) r |= 1u << i;          // 0x4336e5–0x43370e
    for (int i = 4; i < 8; ++i) if (j.buttons & (1u << i)) r |= 0x100u << (i - 4);  // 0x433711–0x433743
    if (j.pov_cap) {                                                                 // 0x433749: only with a d-pad
        if (j.pov == 0) r |= 0x10;
        else if (j.pov == 9000) r |= 0x20;
        else if (j.pov == 18000) r |= 0x40;
        else if (j.pov == 27000) r |= 0x80;
    }
    return r;
}

JoyCal joy_calibrate(int xmin, int ymin, int xmax, int ymax, int xc, int yc, int xscale, int yscale) {
    if (ymax == ymin) ymax = ymin + 1;
    if (xmax == xmin) xmax = xmin + 1;
    JoyCal c;
    c.xmin = xmin; c.ymin = ymin; c.xmax = xmax; c.ymax = ymax;
    c.xlo = (xmin - xc) / 5 + xc; c.ylo = (ymin - yc) / 5 + yc;   // idiv 5 (0x433cda/0x433cf5)
    c.xhi = (xmax - xc) / 5 + xc; c.yhi = (ymax - yc) / 5 + yc;   // 0x433d10/0x433d2c
    c.xscale = xscale; c.yscale = yscale;
    return c;
}

namespace {
int joy_axis(int v, int mn, int mx, int lo, int hi, int scale) {   // 0x433538–0x4335a9 (X) and 0x4335b5–0x43361f (Y)
    int r;
    if (v < hi && lo < v) r = 0;
    else if (v > hi) r = v > mx ? scale : scale * (v - hi) / (mx - hi);
    else r = v < mn ? -scale : scale * (v - lo) / (lo - mn);
    return std::clamp(r, -scale, scale);   // 0x433621–0x433643
}
} // namespace

void joy_axes(const JoyCal& c, const JoyState& j, int& x, int& y) {
    if (!j.present) { x = y = 0; return; }   // 0x4334d2
    x = joy_axis(j.x & ~7, c.xmin, c.xmax, c.xlo, c.xhi, c.xscale);
    y = joy_axis(j.y & ~7, c.ymin, c.ymax, c.ylo, c.yhi, c.yscale);
}

std::vector<int> KeyBindings::event_actions(const InputEvent& e) const {
    const int c = ascii_code(e, layout_);
    return c ? actions_for(KeyList::Ascii, c) : std::vector<int>{};
}

bool KeyBindings::direct_held(int action, const std::set<int>& g, bool shift) const {
    for (const auto& t : keys_of(action)) {
        if (t.list == KeyList::Ascii) continue;
        if (!g.count(t.code)) continue;
        if (t.list == KeyList::Shift) { if (shift) return true; }
        else {
            // If the key is bound differently with Shift (sliding instead of pitching), the shift assignment applies under Shift
            if (shift && !actions_for(KeyList::Shift, t.code).empty()) continue;
            return true;
        }
    }
    return false;
}

std::string KeyBindings::key_name(const Key& t) const {
    std::string n;
    if (t.list == KeyList::Ascii) {
        n = original_key_name(t.code);
        if (n.empty()) { char b[16]; std::snprintf(b, sizeof b, "0x%x", t.code); n = b; }
        return n;
    }
    if (t.code == kJoy1) n = "JOY1";
    else if (t.code == kJoy2) n = "JOY2";
    else {
        for (const auto& d : kDik) if (d.dik == t.code) { n = d.name; break; }
        if (n.empty()) { char b[16]; std::snprintf(b, sizeof b, "0x%x", t.code); n = b; }
    }
    return t.list == KeyList::Shift ? std::string(kShiftPrefix) + n : n;
}

std::string KeyBindings::action_name(int action) const {
    if (const auto r = renamed_.find(action); r != renamed_.end()) return r->second;
    if (const auto t = action_texts_.find(action); t != action_texts_.end()) return t->second;
    const auto* a = original_action(action);
    return a ? a->name : "?";
}

void KeyBindings::set_action_name(int action, const std::string& name) { renamed_[action] = name; }

int KeyBindings::action_type(int action) const { const auto* a = original_action(action); return a ? a->type : -1; }

bool KeyBindings::parse_key(int action, const std::string& text0, Key& out) const {
    std::string text = trim(text0);
    if (text.empty()) return false;
    bool shift_list = false;
    if (lower(text).rfind(lower(kShiftPrefix), 0) == 0) { shift_list = true; text = text.substr(std::string(kShiftPrefix).size()); }
    if (text.empty()) return false;
    if (text.rfind("0x", 0) == 0) { out = {shift_list ? KeyList::Shift : (action_type(action) >= 2 ? KeyList::Direct : KeyList::Ascii), int(std::strtol(text.c_str(), nullptr, 16))}; return true; }
    const bool direct = shift_list || action_type(action) == 2 || action_type(action) == 3;
    if (direct) {
        const std::string t = lower(text);
        if (t == "joy1") { out = {shift_list ? KeyList::Shift : KeyList::Direct, kJoy1}; return true; }
        if (t == "joy2") { out = {shift_list ? KeyList::Shift : KeyList::Direct, kJoy2}; return true; }
        for (const auto& d : kDik) if (lower(d.name) == t) { out = {shift_list ? KeyList::Shift : KeyList::Direct, d.dik}; return true; }
        return false;
    }
    for (const auto& n : kOriginalKeyNames) if (lower(n.name) == lower(text) && n.code >= 0x100) { out = {KeyList::Ascii, n.code}; return true; }
    for (const auto& n : kOriginalKeyNames) if (lower(n.name) == lower(text)) { out = {KeyList::Ascii, n.code}; return true; }
    if (text.size() == 1 && text[0] > 0x20 && text[0] < 0x7f) { out = {KeyList::Ascii, static_cast<unsigned char>(text[0])}; return true; }
    return false;
}

bool KeyBindings::bind(int action, const std::string& text, std::string* error) {
    if (!original_action(action)) { if (error) *error = "unknown action"; return false; }
    Key t;
    if (!parse_key(action, text, t)) { if (error) *error = "unknown key '" + text + "'"; return false; }
    for (const auto& x : map_[action]) if (x.list == t.list && x.code == t.code) return true;
    // In the original a key belongs to exactly one action per list: the old assignment is replaced.
    for (auto& [act, ts] : map_) ts.erase(std::remove_if(ts.begin(), ts.end(), [&](const Key& x) { return x.list == t.list && x.code == t.code; }), ts.end());
    map_[action].push_back(t);
    return true;
}

void KeyBindings::unbind(int action) { map_[action].clear(); }

int KeyBindings::find_action(const std::string& text0) const {
    const std::string text = trim(text0);
    if (text.empty()) return -1;
    if (std::isdigit(static_cast<unsigned char>(text[0]))) { int n = std::atoi(text.c_str()); return original_action(n) ? n : -1; }
    const std::string t = lower(text);
    for (const auto& a : kOriginalActions) if (lower(a.name) == t) return a.id;
    for (const auto& a : kOriginalActions) if (lower(a.name).rfind(t, 0) == 0) return a.id;
    return -1;
}

// File as in the original (custom.kbf, DEFAULTG.KBF): header line, then per code one line "list code action" (−1 = free),
// saving 0x43bf30 in the order list 1 (ascii, 0x21d codes), 3 (direct, 0x10c), 2 (shift, 0x10c), line end CRLF.
bool KeyBindings::save(const std::string& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << "# Starfleet Academy Key Bindings (do not modify)\r\n";
    const std::pair<int, KeyList> lists[3] = {{1, KeyList::Ascii}, {3, KeyList::Direct}, {2, KeyList::Shift}};
    for (const auto& [nr, l] : lists)
        for (int code = 0; code < (l == KeyList::Ascii ? 0x21d : 0x10c); ++code) f << nr << ' ' << code << ' ' << table_at(l, code) << "\r\n";
    return bool(f);
}

// loading 0x43bdc0: lines with '#' at the start are skipped, otherwise "%d %d %d" (other lines and lists are reported and ignored);
// every line reassigns its code. The tables are empty beforehand (0x433de0 in 0x435490).
// Port: a file without a valid line counts as unreadable and leaves the assignment unchanged. This concerns custom.kbf in the old
// port format (up to 2026-11-24, "44 change alert level = a"), which would otherwise empty all tables; load_keys then falls back to DEFAULTG.KBF.
bool KeyBindings::load(const std::string& path, std::string* error) {
    std::ifstream f(path);
    if (!f) { if (error) *error = "file not readable: " + path; return false; }
    struct Row { KeyList list; int code, action; };
    std::vector<Row> rows;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line[0] == '#') continue;
        int list = 0, code = 0, action = 0;
        if (std::sscanf(line.c_str(), "%d %d %d", &list, &code, &action) != 3) continue;
        if (list == 1 && code >= 0 && code < 0x21d) rows.push_back({KeyList::Ascii, code, action});
        else if (list == 3 && code >= 0 && code < 0x10c) rows.push_back({KeyList::Direct, code, action});
        else if (list == 2 && code >= 0 && code < 0x10c) rows.push_back({KeyList::Shift, code, action});
    }
    if (rows.empty()) { if (error) *error = "no line in the format \"list code action\": " + path; return false; }
    map_.clear();
    for (const auto& r : rows) table_set(r.list, r.code, r.action);
    return true;
}

// layout 2: DIK 0x0d with Shift (after caps lock) grave, without acute (0x55c073–0x55c08b), DIK 0x29 without Shift circumflex
// (0x55c08d); layout 1: DIK 0x1a with Shift diaeresis, without circumflex (0x55bc71, 0x55be00)
int dead_key(const InputEvent& e, int layout) {
    if (e.code) return 0;
    const int dik = char_dik(e.scancode);
    const bool shift = e.shift || e.caps;   // caps lock sets 0x8 in the entry (0x55bc69/0x55c06b)
    if (layout == 2 && dik == 0x0d) return shift ? 1 : 2;
    if (layout == 2 && dik == 0x29 && !shift) return 3;
    if (layout == 1 && dik == 0x1a) return shift ? 4 : 3;
    return 0;
}

// vowel DIKs A (layout 1: 0x10, otherwise 0x1e, 0x55c191), E 0x12, I 0x17, O 0x18, U 0x16; capital only if a shift key was pressed
// between dead key and vowel (if the vowel follows directly, 0x55c16a clears its Shift), otherwise +0x20 (0x55c23e)
int dead_compose(int layout, int kind, const InputEvent& vowel, bool shift_between) {
    static const int kBase[4][5] = {{0xc0, 0xc8, 0xcc, 0xd2, 0xd9}, {0xc1, 0xc9, 0xcd, 0xd3, 0xda},
                                    {0xc2, 0xca, 0xce, 0xd4, 0xdb}, {0xc4, 0xcb, 0xcf, 0xd6, 0xdc}};
    if (kind < 1 || kind > 4) return 0;
    const int dik = char_dik(vowel.scancode);
    const int vowels[5] = {layout == 1 ? 0x10 : 0x1e, 0x12, 0x17, 0x18, 0x16};
    for (int i = 0; i < 5; ++i)
        if (dik == vowels[i]) return kBase[kind - 1][i] + (shift_between && vowel.shift ? 0 : 0x20);
    return 0;
}

} // namespace sfa::engine
