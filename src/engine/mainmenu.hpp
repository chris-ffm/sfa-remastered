#pragma once
// Main menu logic of the original (FUN_0044bed0 / FUN_0044b4d0 / FUN_0044c3f0): menu table, button fields,
// click and ESC behaviour. Pure logic without display; the engine draws and reports input.
#include "engine/language.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sfa::engine {

constexpr int kMenuCount = 24;      // menu numbers 0..20 (table at 0x5c4940, 21 entries of 0x1c bytes), plus 21 = settings page 22 = assignment page and 23 = overview of keys and commands of the alternative display (port)
constexpr int kDisplayMenu = 21, kItemsMenu = 22, kKeysMenu = 23;
constexpr int kButtonSlots = 8;     // slots per button field

struct MenuInfo {
    int title_str;     // SDB string number of the title (+0)
    int button_str;    // SDB string number of the button text (+4)
    bool enabled;      // active flag (+0xc); menu 19 is locked (no button, reachable through menu 11 with m30x.int)
    const char* bg;    // background (+8) as script name, nullptr = plain rectangle
};
const MenuInfo& menu_info(int menu);

// button field 0..4 (table 0x5c4c30), 5 = field 3 with menu 21, 6 = with 21 and 22 (port): target menus per slot, -1 = empty
const std::array<int, kButtonSlots>& button_set(int set);
// cancel target per slot (table 0x5c4b90), -1 = none
const std::array<int, kButtonSlots>& abort_targets(int set);

// arrangement (FUN_0044b370 / FUN_0044b0c0): background 367x336 at (0x2b, 0x5e), title at (0x3e, 0x51),
// button column at x = 0x1c6, y = 0x65 + 0x20 * slot, 0x85 x 0x1a (order of the parameters read from the call)
struct MenuRect { int x, y, w, h; };
constexpr MenuRect kMenuBackground{0x2b, 0x5e, 0x16f, 0x150};
// network lobby: list 0x4474d0 (x + 7, y + 5, 0xb2 x 0xfe, font 0x65) and the team lists 0x45de00 (x + 7, y + 0x18, 0xb2 x 0x68, font 100)
constexpr MenuRect kNetList{50, 99, 178, 254};
constexpr MenuRect kNetTeamList[2] = {{50, 118, 178, 104}, {50, 250, 178, 104}};
constexpr int kTitleX = 0x51, kTitleY = 0x3e;   // title field: x 81, y 62 (parameters of 0x5447a0: EDX = x)
constexpr MenuRect kConfirmButton{143, 320, 167, 32};
constexpr MenuRect button_rect(int slot) { return {0x1c6, 0x65 + 0x20 * slot, 0x85, 0x1a}; }

// settings of the page VIDEO (menu 13): flag word [0x5c93c8] (default 0x7341), gamma [0x5d0d80], display time of the infos [0x5f6fb0] in ms
struct GameOptions {
    uint32_t flags = 0x7341;
    double gamma = 1.0;
    double info_seconds = 5.0;      // default 5000 ms (History.c, 0x416650; the original shows "Info display: 5.0 seconds.")
    uint32_t sound_flags = 0x2;     // [0x5ba464]: bit 2 set = subtitles off, bit 4 set = speech off (page AUDIO). Default 2 = subtitles off (data value of the exe, the original shows SUBTITLES off); subtitles of the film messages through Engine::subtitles_on()
    int sound_volume = 0x7fff;      // [0x5c940c] 0..32767
    int music_volume = 0x7fff;      // [0x5c5d38] 0..32767
    double joy_speed = 1.0;         // [0x5c53c0] page CONTROLS, 0..1
    // network page (port, stage 1): TCP/IP instead of IPX/modem/direct connection; options.cfg keys "tcpaddress" and "tcpport" (the port's own)
    std::string net_address;        // address of the host; empty = none
    int net_port = 47624;           // default: the TCP port of DirectPlay with which games of that time went online (assumption K66)
    std::string callsign;           // options.cfg "callsign" (reader 0x4461cf, writer 0x45be08 "callsign = %s"), call sign of the lobby
};
// setting of an alternative display (port addition): choice (buttons) and optionally a strength (slider). The display registers its list
// (Engine::set_display_options), the page (menu 21) is built from it; without a list there is none. With choice 0 (off) the slider rests.
struct DisplayOption {
    std::string key;                 // options.cfg: "remaster_<key> = <choice> <amount>"
    PortText name = PortText::Count;
    std::vector<PortText> choices;
    int choice = 0;
    int amount = -1;                 // strength 0..200 %, −1 = no slider
};
constexpr MenuRect kDisplayList{52, 101, 328, 152};
constexpr MenuRect kKeysList{50, 99, 334, 252};   // overview page: key or command left, meaning right
constexpr int kKeysRow = 14, kKeysText = 142;     // line height, start of the right column
constexpr int kDisplayRow = 19;      // line height of the list
constexpr MenuRect kDisplaySlider{150, 322, 152, 23};
constexpr MenuRect display_choice_rect(int i, int n) {   // up to four buttons in one line, more in lines of three
    const int cols = n > 4 ? 3 : n, w = (335 - 8 * (cols - 1)) / cols;
    return {59 + i % cols * (w + 8), 278 + 28 * (i / cols), w, 20};
}
// assignment of an alternative display (port addition, menu 22): on the left the entries, on the right the choice of the selected one, below it its preview
struct DisplayItem {
    std::string key;                 // loading name of the ship (Engine::load_ship) for the preview
    std::string name;                // UTF-8
    std::vector<std::string> choices;
    int choice = 0;
};
constexpr MenuRect kItemChoices{258, 99, 132, 99};
constexpr MenuRect kItemPreview{260, 218, 143, 133};
constexpr MenuRect kVideoPreview{50, 100, 177, 167};   // page VIDEO (0x46c1a0)
constexpr const char* kDisplayLanguage = "language";   // the line with this key chooses the language: 0 = by the game data, otherwise language number + 1
constexpr int kNetDefaultPort = 47624;
constexpr uint32_t kAudioFlags[4] = {0x1000, 0, 0, 0x2000};   // switches of the page AUDIO: AUDIO ON, SPEECH, SUBTITLES, MUSIC AUDIO ON (SPEECH/SUBTITLES through sound_flags, inverted)
constexpr uint32_t kToggleFlags[6] = {0x1, 0x2, 0x4, 0x40, 0x100, 0x4000};   // order of the table 0x5c93d0: HIGHLIGHTS … ANIMATION
constexpr uint32_t kDifficultyFlags[3] = {0x200, 0x400, 0x800};              // novice, cadet, graduate
constexpr MenuRect video_toggle_rect(int i) { return {240, 100 + 24 * i, 166, 20}; }   // 0x46af50: start (240, 100), step 24, 166 x 20
constexpr MenuRect video_slider_rect(int j) { return {247, 294 + 35 * j, 152, 23}; }   // 0x46e4e0: sliders 152 x 23 (y 0x126 and 0x149)
constexpr MenuRect joy_slider_rect() { return {247, 158, 152, 23}; }                   // page CONTROLS: y 0x9e

class MainMenu {
public:
    // set = button field (EDX of FUN_0044b570), start = start menu (ECX)
    MainMenu(int set, int start);

    int current() const { return current_; }
    int set() const { return set_; }
    int result() const { return result_; }          // -1 = still running
    int save_slot() const { return slot_; }
    const std::string& result_name() const { return name_; }   // menu 11: script name of the chosen mission (result 2)
    bool running() const { return result_ == -1; }
    // set the active flag of a menu (FUN_0044c480: menus 1, 2, 6, 11, 18 depend on the procedures passed)
    void set_enabled(int menu, bool on) { if (menu >= 0 && menu < kMenuCount) enabled_[size_t(menu)] = on; }
    bool enabled(int menu) const { return menu >= 0 && menu < kMenuCount && enabled_[size_t(menu)]; }
    // button slot under the point, -1 = none (only occupied slots)
    int slot_at(int x, int y) const;
    int button_count() const;                       // occupied slots of the button field (original: 10, otherwise 8 slots)
    // the slot has the current menu as target (original: the button is then shown "pressed")
    bool slot_active(int slot) const;

    // click on a button with target menu E (FUN_0044b4d0, event 0). Returns: log line or empty.
    std::string click(int item);
    // one pass of the menu loop (FUN_0044bed0, step 4): first the handler of the current menu (table +0x14) with the key
    // (-1 = none), if it returns 0 or is missing, the default handler FUN_0044c3f0 (ESC → cancel target). The handlers of menus 7, 9 and 10
    // react even without a key (return to the main menu or result 4).
    void step(int key);
    void escape() { step(0x1b); }
    // confirm button of the query menus 8 (quit), 12 (restart) and 18 (end mission); the callback data are in the init functions
    // 0x44a110 (0), 0x44a3d0 (5) and 0x44a650 (0); position x 143, y 320, 167x32
    bool has_confirm() const { return current_ == 8 || current_ == 12 || current_ == 18; }
    void confirm() { if (has_confirm() && running()) result_ = current_ == 12 ? 5 : 0; }

    // list widget of the load menus (menu 2, list at (50, 99), 178 x 254, font 101): entries with slot number,
    // selection [0x5fa294], visible lines. Keys as the table at 0x50cf48 (DOS codes: 0x147 Home, 0x148 up, 0x149 page up,
    // 0x14f End, 0x150 down, 0x151 page down), Enter = LOAD.
    struct ListBar {   // state of the scroll bar 0x50c050
        uint32_t poll = 0, press = 0; bool down = false; int zone = 0, grab = 0; int pressed = 0;   // [+0x54], [+0x88], –, [+0x90], [+0x60], arrow picture [+0x94]/[+0x98]
    };
    struct ListEntry {
        ListEntry(int s, std::string n, bool e = true, std::string f = {}) : slot(s), name(std::move(n)), exists(e), file(std::move(f)), has_file(e) {}
        int slot; std::string name; bool exists; std::string file; bool has_file;
    };   // file: script name of the mission (menu 11)   // exists: name in the index   // has_file: savegNN.sav exists (overwrite query 0x448e36–0x448e4f)
    void set_list(std::vector<ListEntry> entries, int rows);
    const std::vector<ListEntry>& list() const { return list_; }
    int list_selected() const { return sel_; }
    int list_first() const { return first_; }
    int list_rows() const { return rows_; }
    void list_select(int index);                    // click on an entry
    void list_key(int key);
    void list_load();                               // button LOAD (callback 0x44a950): result 1 with the slot number
    // scroll bar [0x61ab88] per frame (0x50ca90 from 0x448950 / 0x44aa40; saving 0x448ff0 only without an open input), track like cm_track
    void list_poll(int x, int y, bool held, uint32_t now);
    MenuRect list_rect() const { return current_ == kDisplayMenu ? kDisplayList : current_ == kKeysMenu ? kKeysList : kList; }   // menu 22: kList with kDisplayRow line height
    // mouse wheel (port addition, the original queries no wheel): over list or scroll bar of menus 2, 3 (without input), 11 and 19
    // kWheelRows lines per notch, the selection stays; notches > 0 = away from the user = upwards
    static constexpr int kWheelRows = 3;
    void wheel(int x, int y, int notches);
    const ListBar& list_bar() const { return list_bar_; }
    static constexpr MenuRect kList{50, 99, 178, 254};
    static constexpr MenuRect kLoadButton{259, 321, 144, 31};   // button LOAD / CONFIRM (x, y, width, height from init 0x4489b0 and 0x449340)

    // save menu (menu 3, handler 0x448d30, helper functions 0x449090/0x449340): edit the slot name, overwrite query, message
    static constexpr int kMaxName = 64;             // 5409b0: buffer length 0x40
    enum Message { MsgNone = 0, MsgSaved = 0xfb, MsgAborted = 0xfc, MsgOverwrite = -1 };
    bool editing() const { return edit_ > 0; }
    int edit_index() const { return edit_ - 1; }
    const std::string& edit_text() const { return text_; }
    int edit_cursor() const { return cursor_; }
    int confirm_mode() const { return mode_; }      // 0 normal, 1 overwrite query, 2 confirmed
    int message() const { return msg_; }
    void begin_edit(int index);                     // FUN_00449090
    void confirm_overwrite();
    void exit_save() { edit_ = 0; mode_ = 0; }   // ExitSaveMenu 0x4495d0: [0x5fa308] = 0, close an open query [0x5fa2f8]                       // button CONFIRM (callback 0x4493d0: mode 2)
    // a completed save: slot number (the name is then in list()), after that -1
    int take_save() { const int s = pending_save_; pending_save_ = -1; return s; }

    // page VIDEO (menu 13, init 0x46c1a0): switches, difficulty (radio buttons) and two sliders 0..99 (gamma = (v + 50) / 100, info time = v / 10 s)
    // keyboard page (menu 16, init 0x46ce60, handler 0x46d540): list in two columns (x 80 and 320, from y 102, line spacing 11), selection, waiting for a key
    static constexpr MenuRect kKeyPrevious{50, 384, 90, 26};      // PREVIOUS (SDB 0xda)
    static constexpr MenuRect kKeyDefault{144, 384, 170, 26};    // DEFAULT (SDB 0xd9); position from 0x46cfcf ff. / 0x46d0d1 ff. (640 x 480)
    void set_key_count(int n) { key_count_ = n; key_sel_ = 0; key_wait_ = false; }
    int key_selected() const { return key_sel_; }
    bool key_waiting() const { return key_wait_; }
    void key_select(int i) { if (i >= 0 && i < key_count_) key_sel_ = i; }
    void key_wait(bool w) { key_wait_ = w; }
    int key_count() const { return key_count_; }
    // trigger for the engine (callback 0x46ce20): 0 nothing, 1 PREVIOUS, 2 DEFAULT
    int take_key_command() { const int c = key_cmd_; key_cmd_ = 0; return c; }
    void request_key_command(int c) { key_cmd_ = c; }
    // end credits (menu 9, init 0x44a920 → 0x44e140 → 0x405780): run modally; ESC or the end finishes them, then handler 0x44a930 leads to menu 0
    bool credits_active() const { return credits_active_; }
    void end_credits() { credits_active_ = false; credits_abort_ = false; }
    bool credits_abort() const { return credits_abort_; }
    // opening (menu 7, init 0x449fc0): the film G00KI002 runs through say_message (0x40b6b0); while it runs the menu stands still, then handler 0x44a0d0 leads to menu 0
    bool intro_wanted() const { return current_ == 7 && !intro_started_; }
    void intro_begin() { intro_started_ = true; intro_active_ = true; }
    void intro_end() { intro_active_ = false; }
    bool intro_active() const { return intro_active_; }
    void set_options(GameOptions* o) { opts_ = o; }
    // page of the alternative display (menu 21): options = nullptr or empty removes it from the button field
    void set_display(std::vector<DisplayOption>* options);
    DisplayOption* display_option() const;         // chosen line
    // assignment page (menu 22): items = nullptr or empty removes it from the button field. Also call after every change of the list.
    void set_items(std::vector<DisplayItem>* items);
    DisplayItem* display_item() const;             // chosen entry
    void item_choose(int choice);
    int item_first() const { return item_first_; } // first visible choice
    int item_rows() const { return kItemChoices.h / kDisplayRow; }
    const ListBar& item_bar() const { return item_bar_; }
    bool display_slider() const { const DisplayOption* o = display_option(); return o && o->amount >= 0 && o->choice > 0; }
    void display_choose(int choice);
    void set_radio_top(int y) { radio_top_ = y; }   // y of the first line under the heading "Difficulty" (y 284 + font height)
    int slider_value(int j) const;
    int slider_pos(int j) const;                                  // value of the widget (handle position)
    int slider_zone(int j) const { return poll_page_ == current_ && sliders_[size_t(j)].down ? sliders_[size_t(j)].zone : 0; }   // pressed: 1/2 cap left/right, 5 handle
    void slider_poll(int x, int y, bool held, uint32_t now);     // per frame: press, hold, drag (0x50ca90)
    bool toggle_on(int i) const;               // state of a switch of the current page (13 or 14)
    int toggle_at(int x, int y) const;         // switch of page 13/14 under the point, −1 = none
    int radio_at(int x, int y) const;          // difficulty line (page 13) under the point, −1 = none
    int difficulty() const;                    // chosen difficulty 0..2, −1 = none
    int toggle_count() const { return current_ == 14 ? 4 : current_ == 13 ? 6 : current_ == 15 ? 2 : 0; }
    // message band of the page CONTROLS (0x46b3f0): SDB number, counter (rises with every new message); duration 3000 ms (0x46b3d0)
    int notice() const { return notice_; }
    bool notice_green() const { return notice_green_; }   // colour [0x62bab0] instead of [0x6332d0] (abort of the calibration, 0x46b58d)
    void show_notice(int id, bool green) { notice_ = id; notice_green_ = green; ++notice_seq_; }   // 0x46b3f0
    void clear_notice() { notice_ = 0; }                                                          // 0x46b3a0
    int joy_button_at(int x, int y) const;   // page CONTROLS: 0 USE JOYSTICK, 1 RECALIBRATE, −1 = none
    int notice_seq() const { return notice_seq_; }
    int last_slider() const { return last_slider_; }
    // pointer event (press, drag, release); true = option changed
    bool pointer(int x, int y, bool pressed);

    // create mission (menu 19, init 0x447540, handler 0x4487d0, button dispatcher 0x447c70): two teams from the
    // ship pool (CSHIP.INT, class names through ALIAS.TXT = alias.saf), at most 8 ships, CONTINUE in two steps (teams, then own ship).
    // lists 0 team 1, 1 team 2, 2 pool; each font 100 (0x44d510)
    static constexpr MenuRect kCmList[3] = {{56, 118, 158, 86}, {56, 239, 158, 86}, {243, 118, 145, 207}};
    // buttons 1/2 ADD and 3/4 DELETE share the slots (0x448310), 5 PREVIOUS and 6 CONTINUE (0x447ad0); index = id − 1
    static constexpr MenuRect kCmButton[6] = {{141, 209, 70, 15}, {141, 329, 70, 15}, {141, 209, 70, 15}, {141, 329, 70, 15},
                                              {289, 392, 116, 20}, {289, 367, 116, 20}};
    static constexpr int kCmMaxShips = 8;
    // list 0x50d920 with vertical scroll bar 0x50c050: first = bar value [+0x74] (callbacks 0x4485f0/0x448680 keep both equal),
    // maximum entries − lines, page step = lines (0x44d740 → 0x50c920)
    struct CmList {
        std::vector<ListEntry> items; int sel = -1, first = 0, rows = 1;
        ListBar bar;
    };
    // rebuild on entering: pool (name = class name, file = loading name through 0x45f1b0), visible lines per list
    void cm_init(std::vector<ListEntry> pool, const std::array<int, 3>& rows);
    const CmList& cm_list(int i) const { return cm_[size_t(i)]; }
    void cm_poll(int x, int y, bool held, uint32_t now);   // handler 0x4487d0: per frame the three scroll bars (0x50ca90)
    static MenuRect cm_track(int i);                // 0x50c310: track x + width + 3, y + 20, 14 x (height − 40)
    void cm_click(int list, int index);             // click on an entry: selection and callback 0x448600 / 0x4486b0 / 0x448760
    void cm_button(int id);                         // button dispatcher 0x447c70
    bool cm_button_visible(int id) const;
    bool cm_button_active(int id) const;            // 0x545580: locked buttons accept no click
    int cm_status() const { return cm_status_; }    // SDB number of the message field (0x447a80)
    int cm_step() const { return cm_step_; }
    // result of CONTINUE in the second step: loading names of the team, as last entry the selection ("%d", −1 = none)
    const std::vector<std::string>& cm_team_result(int t) const { return cm_result_[size_t(t)]; }

    // network page (menu 6, init 0x449700 → 0x456980, substates init/step/leave in table 0x5c6178, state [0x6012f4]).
    // Port, stage 1 (project decision 2026-12-11): state 0 protocol page and state 1 SETUP, the only protocol TCP/IP instead of
    // IPX network / modem / direct connection. Button ids as the dispatcher 0x45b7e0: 0 START GAME, 1 JOIN GAME, 2 SETUP,
    // 3 ADDRESS (slot of PHONE NO), 4 PORT (slot of COMM PORT), 7 DEFAULT, 8 ACTION. Buttons 150 x 20 at x 259 (0x4573b0).
    // START / JOIN GAME lead into the lobby in the original (state 2); that follows with stage 2, until then they do nothing.
    static constexpr MenuRect net_button_rect(int id) {
        return {259, id == 0 ? 288 : id == 1 ? 312 : id == 2 ? 336 : id == 3 ? 94 : id == 4 ? 118 : id == 7 ? 312 : 336, 150, 20};
    }
    static constexpr MenuRect kNetPopup{259, 166, 150, 140};       // input window 0x45c370 → 0x543d00 (x 0x103, y 0xa6, 0x96 x 0x8c)
    static constexpr int kNetMaxText = 20;                         // line editor 0x5409b0 with 0x14 characters (PHONE NO)
    int net_state() const { return net_state_; }                   // 0 protocol page, 1 SETUP, 2 lobby (substates 2–7, NetLobby of the engine)
    int net_edit() const { return net_edit_; }                     // open input window: 0 none, 3 ADDRESS, 4 PORT
    bool net_button_visible(int id) const { return net_state_ == 0 ? id <= 2 : net_state_ == 1 && (id == 3 || id == 4 || id == 7 || id == 8); }
    void net_button(int id);
    int take_net_lobby_request() { const int r = net_lobby_request_; net_lobby_request_ = 0; return r; }   // 1 START GAME, 2 JOIN GAME
    // lobby ended: back to the protocol page (0x45b7a0, message as SDB number) or game start (0xc928 ⇒ result 6, 0x449766)
    // with the script of the scenario as argument of networkStart ([0x601ac0], 0x44c26e)
    void net_lobby_done(bool start, const std::string& script, int message);
    int net_message() const { return net_message_; }
    bool take_net_changed() { const bool c = net_changed_; net_changed_ = false; return c; }   // the engine then writes options.cfg

private:
    void net_enter();                       // 0x456a24: sub state 0
    void net_close_edit();                  // 0x457cc0: close the input window, take over the text
    int net_state_ = 0, net_edit_ = 0, net_lobby_request_ = 0, net_message_ = 0;
    bool net_changed_ = false;
    bool handler(int key);                  // menu handler; true = handled
    void standard_handler(int key);         // FUN_0044c3f0
    void enter();                           // init functions on a change of menu: menu 5 (0x449670) and 17 (0x4496d0)
    int set_, current_, entered_ = -1, result_ = -1, slot_ = 0;
    std::vector<int> set_stack_;            // button field stack 0x5fa250 (depth 0x5fa320): menu 5 puts field 3 on top, menu 17 removes it
    std::array<bool, kMenuCount> enabled_{};
    std::vector<ListEntry> list_;
    int sel_ = -1, first_ = 0, rows_ = 1;
    ListBar list_bar_;
    int edit_ = 0, cursor_ = 0, mode_ = 0, msg_ = 0, pending_save_ = -1;   // edit_ = index + 1 like [0x5fa308]
    std::string text_, name_;
    GameOptions* opts_ = nullptr;
    std::vector<DisplayOption>* display_ = nullptr;
    bool display_key(int key);
    bool item_key(int key);
    int options_set() const { return !display_ ? 3 : items_ ? 6 : 5; }
    void refresh_options_set();
    std::vector<DisplayItem>* items_ = nullptr;
    int item_first_ = 0;
    ListBar item_bar_;
    bool credits_active_ = false, credits_abort_ = false, intro_active_ = false, intro_started_ = false;
    int key_count_ = 0, key_sel_ = 0, key_cmd_ = 0;
    bool key_wait_ = false;
    int radio_top_ = 296, last_slider_ = -1, notice_ = 0, notice_seq_ = 0;
    bool notice_green_ = false;
    struct SliderWidget { int value; uint32_t poll, press; bool down; int zone, grab; };   // [+0x74], [+0x84], [+0x88], [+0x8c], [+0x90], [+0x60]
    std::array<SliderWidget, 2> sliders_{};
    int poll_page_ = -1;
    void set_slider_value(int j, int v);
    void edit_key(int key);                         // line editor FUN_00540c50
    bool save_handler(int key);                     // FUN_00448d30
    void commit_save();
    std::array<CmList, 3> cm_;
    std::vector<ListEntry> cm_pool_;              // field [0x5fa2fc] (class names), source for PREVIOUS
    int cm_step_ = 0, cm_total_ = 0, cm_status_ = 0x111, cm_add_mode_ = 0, cm_del_active_ = 0;   // [0x5c4cd0], [0x5c4cd4], –, [0x5c4cdc]
    bool cm_back_ = false;                          // [0x5c4cd8] Bit 1
    std::array<std::vector<std::string>, 2> cm_result_;
    void cm_fill(int i, std::vector<ListEntry> items);   // 0x44d740: rebuild, selection −1
    // vertical scroll bar 0x50ca90 of a list (area list, track track): sets first to 0 … count − rows
    static void poll_bar(ListBar& b, int& first, int count, int rows, const MenuRect& list, const MenuRect& track, int x, int y, bool held, uint32_t now);
    void cm_set(int i, int index);                        // 0x50e090(0) + 0x50e760(index): without callback
};

} // namespace sfa::engine
