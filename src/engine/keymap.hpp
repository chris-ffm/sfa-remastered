#pragma once
// Keyboard control: assignment key -> action, hard coded as in the original (key.c),
// but exchangeable: defaults from keymap_defaults.inc (read from the original exe), changes in a file.
// No SDL dependency: input arrives as InputEvent (SDL scancode, character code, modifiers).
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace sfa::engine {

struct InputEvent {
    int scancode = 0;        // SDL scancode (USB HID values)
    int keycode = 0;         // SDL key code (character by layout, without Shift), 0 = unknown
    bool shift = false, ctrl = false, alt = false;   // alt: left Alt key
    bool altgr = false;      // right Alt key (AltGr)
    bool caps = false;       // caps lock state of the game (engine, 0x5d129c bit 2)
    int code = 0;            // finished character code (dead key + vowel or dead key sent afterwards), 0 = from the table
};

enum class KeyList { Ascii = 0, Direct = 1, Shift = 2 };

// name space of the key codes as in the original:
//   Ascii:    character code, 0x13b… (0x100 + scancode) for function/cursor keys, 0x200… number pad, ALT, CTRL, joystick
//   direct / Shift: DirectInput scancodes (keypad 0x47…0x51, ALT 0x38, CTRL 0x1d, cursor 0xc8…), mouse 0x100/0x101
struct Key { KeyList list = KeyList::Ascii; int code = 0; };

struct OriginalAction { int id; const char* name; int type; uint32_t handler; };
struct OriginalBinding { int list; int code; int action; int layout; };
struct OriginalKeyName { int code; const char* name; };
struct OriginalText { int id; int text; };
struct OriginalContextKey { uint32_t funktion; int code; int action; };

// joystick 1 (JOYSTICKID1) as joyGetPosEx: present = joyGetDevCaps and joyGetPosEx succeed (0x433420 → [0x5f8344]),
// pov_cap = JOYCAPS_HASPOV (0x43345a → [0x5f8358] = 0x40), buttons dwButtons (bit 0 = button 1), d-pad dwPOV in 1/100 degree (0xffff = centred)
struct JoyState { bool present = false, pov_cap = false; int x = 0, y = 0; uint32_t buttons = 0, pov = 0xffff; };
// 0x433660: buttons 1–4 → bits 0x1–0x8, buttons 5–8 → 0x100–0x800, d-pad 0 / 9000 / 18000 / 27000 → 0x10 / 0x20 / 0x40 / 0x80
uint32_t joy_bits(const JoyState& j);
// calibration per device (table 0x5f8320 + device · 0x3c), set by 0x433c90
struct JoyCal { int xmin = 0, ymin = 0, xmax = 0, ymax = 0, xlo = 0, ylo = 0, xhi = 0, yhi = 0, xscale = 0, yscale = 0; };
// 0x433c90: max == min → max = min + 1 (0x433ca5/0x433cb4); dead zone lo/hi = (min − centre) / 5 + centre and (max − centre) / 5 + centre
JoyCal joy_calibrate(int xmin, int ymin, int xmax, int ymax, int xc, int yc, int xscale, int yscale);
// 0x4334c0: raw values & ~7, 0 inside the dead zone, otherwise linear up to ±scale; value == hi falls into the lower branch (0x43354e jle)
void joy_axes(const JoyCal& c, const JoyState& j, int& x, int& y);
// query 0x44daa0 (index 18–29): bit, event code (table 0x5c5348), code of the direct list (0x44d8b0)
struct JoyButton { uint32_t bit; int event; int direct; };
constexpr JoyButton kJoyButtons[12] = {
    {0x1, 0x211, 0x100}, {0x2, 0x212, 0x101}, {0x4, 0x213, 0x102}, {0x8, 0x214, 0x103},
    {0x100, 0x219, 0x108}, {0x200, 0x21a, 0x109}, {0x400, 0x21b, 0x10a}, {0x800, 0x21c, 0x10b},
    {0x10, 0x215, 0x104}, {0x20, 0x216, 0x105}, {0x40, 0x217, 0x106}, {0x80, 0x218, 0x107}};

constexpr int kJoy1 = 0x100, kJoy2 = 0x101;   // in the lists direct/shift: joystick buttons (names JOY1/JOY2, joyGetPosEx 0x433660), no mouse buttons

// translation SDL -> key codes of the original (layout dependent for the number row)
int ascii_code(const InputEvent& e, int layout);   // 0 = no assignment
// dead keys (preprocessor 0x55bc00 layout 1, 0x55c000 layout 2): kind 1 grave, 2 acute, 3 circumflex, 4 diaeresis, 0 = none
int dead_key(const InputEvent& e, int layout);
// dead key + vowel → Latin-1 character; 0 = not a vowel (then 0x55d1a0 first returns the character of the dead key)
int dead_compose(int layout, int kind, const InputEvent& vowel, bool shift_between);
int direct_code(int sdl_scancode);              // 0 = no assignment

class KeyBindings {
public:
    explicit KeyBindings(int layout = 2);    // 0 US, 1 FR, 2 DE, 3 UK, 4 IT/ES
    void set_defaults();                             // built-in original bindings (0x434b30)
    bool load(const std::string& path, std::string* error = nullptr);
    bool save(const std::string& path) const;

    int layout() const { return layout_; }
    void set_layout(int l) { layout_ = l; set_defaults(); }
    void change_layout(int l);   // like set_layout, but keeps an assignment changed by the player

    // queries
    std::vector<int> event_actions(const InputEvent& e) const;                    // actions of the list "Ascii" for this key
    std::vector<int> actions_for(KeyList l, int code) const;                   // all actions on this code
    bool direct_held(int action, const std::set<int>& gehalten_dik, bool shift) const;
    const std::vector<Key>& keys_of(int action) const;
    std::string key_name(const Key& t) const;
    std::string page_key_name(const Key& t) const;   // name as on the keyboard page of the original (ascii 0x437c50, direct/shift 0x4381e0 with "<S>")
    static std::string to_font_bytes(const std::string& utf8);   // UTF-8 → character codes of the game font (CP1252; ↑/↓ = 0x18/0x19 as SDB 631/632)
    static std::vector<std::vector<int>> help_groups();   // groups of the help page (table 0x5f9cd4, setup 0x436c60), order as kKeyPageGroups
    std::string help_key_text(int action) const;   // key column of the help page (0x4378c0): "%4s:  " or "<S>%4s:  ", empty = line omitted
    struct PageRow { int action; Key key; };
    std::vector<PageRow> page_rows() const;          // lines of the keyboard page (setup 0x43b840, sorting 0x43bca0)
    std::string action_name(int action) const;
    void set_action_name(int action, const std::string& name);   // replace a name in the action table (W menu 0x43ad6e), valid until the end of the program
    int action_type(int action) const;
    // names of actions and keys from the string table of the chosen language (SFA_??.SDB, Windows-1252); without it those of the German edition apply.
    // key_name and parse_key keep the German key names: they are the format of the saved assignment.
    void set_texts(const std::function<std::string(size_t)>& text);
    const std::vector<int>& all_actions() const { return ids_; }

    // change
    bool bind(int action, const std::string& taste, std::string* error = nullptr);   // adds a key
    void unbind(int action);                                                              // removes all keys of the action
    // keyboard page, new key for a line (0x46d980 → 0x43b390): old key of the line, new key as ascii and direct code, Shift held
    void rebind_page(int action, Key old, int ascii, int direct, bool shift);
    bool key_page_hidden(int ascii) const;                                               // 0x46cce0: code is not listed on the page and not accepted
    int find_action(const std::string& text) const;                                     // number or start of the name, -1 if nothing

    bool parse_key(int action, const std::string& text, Key& out) const;

private:
    int table_at(KeyList l, int code) const;            // action on the code as in the tables of the original, otherwise −1
    void table_set(KeyList l, int code, int action);    // reassign a code (−1 = free)
    std::string ascii_text(int code) const;             // name in font bytes, empty = none
    std::string direct_text(int code) const;
    int to_direct(int ascii) const;                     // 0x5069a0, derived here through the physical key
    int to_ascii(int direct) const;                     // 0x506b90, likewise
    int layout_;
    std::vector<int> ids_;
    std::map<int, std::vector<Key>> map_;
    std::map<int, std::string> renamed_, action_texts_, key_texts_, direct_key_texts_;
};

const OriginalAction* original_action(int id);
std::string original_key_name(int code);

} // namespace sfa::engine
