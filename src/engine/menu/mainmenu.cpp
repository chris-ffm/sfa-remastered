#include "engine/mainmenu.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace sfa::engine {

namespace {
// labels from FUN_0044b570 (string numbers in SFA_GE.SDB)
constexpr MenuInfo kMenus[kMenuCount] = {
    {0xe4, 0xe4, true, "mainmenu.gfx"},  {0xe7, 0xe7, true, nullptr},  {0xe8, 0xe8, true, "loadgame.gfx"},  {0xe9, 0xe9, true, "savegame.gfx"},
    {0xeb, 0xea, true, "crewmenu.gfx"},  {0xec, 0xec, true, nullptr},  {0xed, 0xed, true, "net_pro.gfx"},  {0xee, 0xee, true, nullptr},
    {0xf0, 0xef, true, "quitmenu.gfx"},  {0xf7, 0xf7, true, nullptr},  {0xf5, 0xf5, true, nullptr},  {0xf8, 0xf9, true, "loadgame.gfx"},
    {0xff, 0xff, true, "quitmenu.gfx"},  {0xbc, 0xbc, true, "opt_vid.gfx"},  {0xbd, 0xbd, true, "opt_snd.gfx"},  {0xbf, 0xbf, true, "opt_con.gfx"},
    {0xc0, 0xc0, true, nullptr},  {0xc1, 0xc1, true, nullptr},  {0xf2, 0xf1, true, "quitmenu.gfx"},  {0x10f, 0xf6, false, "createmi.gfx"},
    {0xf6, 0xf6, true, nullptr},   // 20 REPLAY: label 0x44b99f–0x44b9d0, flag/handler as 10 (0x5c4b70 ff.)
    {0, 0, true, nullptr},         // 21 port addition: label PortText::DisplayPage
    {0, 0, true, nullptr},         // 22 port addition: label PortText::ItemsPage
    {0, 0, true, nullptr},         // 23 port addition: label PortText::KeysPage
};
constexpr std::array<int, kButtonSlots> kSets[7] = {
    {1, 2, 11, 5, 6, 7, 9, 8}, {5, 10, 12, 18, -1, -1, -1, -1}, {2, 4, 11, 3, 5, 10, 8, -1},
    {13, 14, 15, 16, 17, -1, -1, -1}, {2, 4, 11, 3, 5, 20, 8, -1}, {13, 14, 15, 16, kDisplayMenu, kKeysMenu, 17, -1},
    {13, 14, 15, 16, kDisplayMenu, kItemsMenu, kKeysMenu, 17},
};
constexpr std::array<int, kButtonSlots> kAbort[7] = {
    {8, 8, 8, 0, 8, -1, 8, -1}, {10, 10, 10, -1, 10, 10, -1, -1}, {10, 10, 10, 10, 10, 10, -1, 10},
    {17, 17, 17, 17, -1, -1, -1, -1}, {10, 10, 10, 10, 10, 10, -1, 10}, {17, 17, 17, 17, 17, 17, -1, -1},
    {17, 17, 17, 17, 17, 17, 17, -1},
};
} // namespace

const MenuInfo& menu_info(int menu) { return kMenus[menu < 0 || menu >= kMenuCount ? 0 : menu]; }
const std::array<int, kButtonSlots>& button_set(int set) { return kSets[set < 0 || set > 6 ? 0 : set]; }
const std::array<int, kButtonSlots>& abort_targets(int set) { return kAbort[set < 0 || set > 6 ? 0 : set]; }

MainMenu::MainMenu(int set, int start) : set_(set < 0 || set > 6 ? 0 : set), current_(start < 0 ? 0 : start) {
    for (int i = 0; i < kMenuCount; ++i) enabled_[size_t(i)] = kMenus[i].enabled;
    enter();
}

// menu 5 (settings, init 0x449670): puts button field 3 (0x5c4c90, keys 13–17) on the stack (0x44aff0) and jumps into menu 13
// (0x44b370). Menu 17 (back, init 0x4496d0): removes the field again (0x44b330); its handler 0x4496e0 then changes to menu 0.
void MainMenu::enter() {
    while (entered_ != current_) {
        entered_ = current_;
        if (current_ == 5) { set_stack_.push_back(set_); set_ = options_set(); current_ = 13; }
        else if (current_ == 6) net_enter();
        else if (current_ == 9) { credits_active_ = true; credits_abort_ = false; }
        else if (current_ == 17 && !set_stack_.empty()) { set_ = set_stack_.back(); set_stack_.pop_back(); }
    }
}

int MainMenu::slot_at(int x, int y) const {
    for (int i = 0; i < kButtonSlots; ++i) {
        if (button_set(set_)[size_t(i)] == -1) continue;
        const MenuRect r = button_rect(i);
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

int MainMenu::button_count() const {
    int n = 0;
    for (int e : button_set(set_)) if (e != -1) ++n;
    return n;
}

bool MainMenu::slot_active(int slot) const {
    return slot >= 0 && slot < kButtonSlots && button_set(set_)[size_t(slot)] == current_;
}

std::string MainMenu::click(int item) {
    if (!running()) return {};
    if (item == 20) { result_ = 4; return {}; }                               // REPLAY (button field 4): result 4 like CONTINUE (0x44b4d0)
    if (item < 1 || item >= kMenuCount) return "No button code for " + std::to_string(item);
    if (!enabled(item)) return {};                                  // flag +0xc = 0: the click is ignored (menu 19)
    // byte table 0x44b554 (E-1) -> jump table 0x44b53c
    if (item == 1) { slot_ = -1; result_ = 3; return {}; }                    // loading without a slot
    if (item == 10) { result_ = 4; return {}; }
    current_ = item;                                                          // 2-9 and 11-18: submenu
    enter();
    return {};
}

void MainMenu::net_enter() {
    net_state_ = 0;
    net_edit_ = 0;
    net_lobby_request_ = 0;
    net_message_ = 0;
}

void MainMenu::net_lobby_done(bool start, const std::string& script, int message) {
    if (current_ != 6 || net_state_ != 2) return;
    if (start) { name_ = script; result_ = 6; return; }
    net_state_ = 0;
    net_message_ = message;
}

// close the input window (0x457cc0). In the original the line editor writes directly into the setting (buffer 0x601448 at 0x5409b0);
// the port takes it over on closing. A port outside 1 … 65535 keeps the old value.
void MainMenu::net_close_edit() {
    if (net_edit_ == 0) return;
    if (opts_) {
        if (net_edit_ == 3 && opts_->net_address != text_) { opts_->net_address = text_; net_changed_ = true; }
        if (net_edit_ == 4) {
            const int v = std::atoi(text_.c_str());
            if (v >= 1 && v <= 65535 && v != opts_->net_port) { opts_->net_port = v; net_changed_ = true; }
        }
    }
    net_edit_ = 0;
}

void MainMenu::net_button(int id) {   // dispatcher 0x45b7e0
    if (current_ != 6 || !running() || !net_button_visible(id)) return;
    net_message_ = 0;
    switch (id) {
    case 0: case 1: net_state_ = 2; net_lobby_request_ = id + 1; break;   // 0x45b819: start protocol, state 2 (lobby)
    case 2: net_state_ = 1; break;                       // 0x45b8c4: state 1 (SETUP)
    case 3: case 4:                                      // 0x45b8ee → 0x45c370: close other windows, then open (open: nothing)
        if (net_edit_ == id) break;
        net_close_edit();
        net_edit_ = id;
        text_ = opts_ ? (id == 3 ? opts_->net_address : std::to_string(opts_->net_port)) : std::string();
        if (int(text_.size()) > kNetMaxText) text_.resize(size_t(kNetMaxText));
        cursor_ = int(text_.size());
        break;
    case 7:                                              // 0x45b9e8: default, close the window
        net_edit_ = 0;
        if (opts_ && (!opts_->net_address.empty() || opts_->net_port != kNetDefaultPort)) {
            opts_->net_address.clear(); opts_->net_port = kNetDefaultPort; net_changed_ = true;
        }
        break;
    case 8: net_close_edit(); net_state_ = 0; break;     // 0x45baaa: leave state 1 (0x4581f0), state 0
    default: break;
    }
}

void MainMenu::set_list(std::vector<ListEntry> entries, int rows) {
    list_ = std::move(entries);
    rows_ = rows < 1 ? 1 : rows;
    sel_ = -1;
    first_ = 0;
    list_bar_ = {};
}

void MainMenu::list_select(int index) {
    if (index < 0 || index >= int(list_.size())) return;
    sel_ = index;
    if (current_ == kDisplayMenu) poll_page_ = -1;   // the slider belongs to the chosen line
    if (const DisplayItem* it = display_item()) item_first_ = std::clamp(it->choice - item_rows() + 1, 0, std::max(0, int(it->choices.size()) - item_rows()));
    if (sel_ < first_) first_ = sel_;
    if (sel_ >= first_ + rows_) first_ = sel_ - rows_ + 1;
}

void MainMenu::list_key(int key) {
    const int n = int(list_.size());
    if (n == 0) return;
    const int cur = sel_ < 0 ? 0 : sel_;
    switch (key) {
    case 0x147: list_select(0); break;
    case 0x14f: list_select(n - 1); break;
    case 0x148: list_select(sel_ < 0 ? 0 : std::max(0, cur - 1)); break;
    case 0x150: list_select(sel_ < 0 ? 0 : std::min(n - 1, cur + 1)); break;
    case 0x149: list_select(std::max(0, cur - rows_)); break;
    case 0x151: list_select(std::min(n - 1, cur + rows_)); break;
    default: break;
    }
}

void MainMenu::list_load() {
    if (sel_ < 0 || sel_ >= int(list_.size()) || !running()) return;
    slot_ = list_[size_t(sel_)].slot;
    if (current_ == 11) {
        std::string f = list_[size_t(sel_)].file;
        for (char& c : f) c = char(std::tolower(static_cast<unsigned char>(c)));
        // 0x44a9f0: if the file is in the table 0x5c4ce0 ("m30x.int" → 19, strcmpi), LOAD leads into this menu instead of starting the mission
        if (f == "m30x.int") { current_ = 19; enter(); return; }
        name_ = list_[size_t(sel_)].file; result_ = 2; return;   // 0x44af80: result 2 with the script name (0x44af00)
    }
    result_ = 1;
}

void MainMenu::cm_init(std::vector<ListEntry> pool, const std::array<int, 3>& rows) {
    for (int i = 0; i < 3; ++i) cm_[size_t(i)].rows = std::max(1, rows[size_t(i)]);
    cm_fill(0, {});
    cm_fill(1, {});
    cm_pool_ = std::move(pool);
    cm_fill(2, cm_pool_);
    cm_step_ = 0; cm_total_ = 0;
    cm_result_ = {};
    cm_set(2, 0);                                   // 0x50e760(stock, 0)
    cm_back_ = false;                               // 0x447ad0(2): CONTINUE only
    cm_add_mode_ = 1;                               // 0x448310(1): ADD
    cm_status_ = 0x111;                             // "Please select teams."
}

void MainMenu::cm_fill(int i, std::vector<ListEntry> items) {
    CmList& l = cm_[size_t(i)];
    l.items = std::move(items);
    l.sel = -1;
    l.first = 0;
    l.bar = {};
}

void MainMenu::cm_set(int i, int index) {   // 0x50e760: valid entries only, the first line follows the selection
    CmList& l = cm_[size_t(i)];
    l.first = 0;
    if (index < 0 || index >= int(l.items.size())) return;
    l.sel = index;
    if (l.sel >= l.first + l.rows) l.first = l.sel - l.rows + 1;
}

MenuRect MainMenu::cm_track(int i) {
    const MenuRect r = kCmList[i];
    return {r.x + r.w + 3, r.y + 20, 14, r.h - 40};
}

// vertical scroll bar 0x50ca90: at most every 33 ms, nothing to scroll (maximum < 1) → no query.
// zones 0x50d420: arrow up 1 (x, y, 14, 17), arrow down 2 (x, y + h − 17), track above the handle 3, below it 4, handle (14 px) 5.
void MainMenu::poll_bar(ListBar& l, int& first, int count, int rows, const MenuRect& r, const MenuRect& t, int x, int y, bool held, uint32_t now) {
    const int max = count - rows;
    if (max < 1) return;
    if (now - l.poll < 0x21) return;
    l.poll = now;
    const int span = t.h - 14;
    const int ty = first * span / max;   // 0x50d6d0, truncated
    auto in = [&](int rx, int ry, int rw, int rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; };
    const int zone = in(t.x, t.y, t.w, t.h) ? (y < t.y + ty ? 3 : y >= t.y + ty + 14 ? 4 : 5)
                   : in(t.x, r.y, 14, 17) ? 1 : in(t.x, r.y + r.h - 17, 14, 17) ? 2 : 0;
    auto set = [&](int v) { first = std::clamp(v, 0, max); };   // 0x50d7d0 → callback (0x50e090: first line)
    if (!held) { l.down = false; l.pressed = 0; return; }       // 0x50d140: arrow image back
    if (!l.down) {                                               // 0x50cf80
        l.down = true; l.zone = zone; l.press = now;
        if (zone == 1 || zone == 2) { l.pressed = zone; set(first + (zone == 1 ? -1 : 1)); }
        else if (zone == 3 || zone == 4) set(first + (zone == 3 ? -rows : rows));
        else if (zone == 5) l.grab = y - t.y - ty;               // 0x50d170
        return;
    }
    if (l.zone == 5) {                                           // 0x50d1a0: the handle follows the mouse
        if (t.y + ty + l.grab == y) return;
        if (t.y + l.grab > y) set(0);
        else if (t.y + l.grab + span <= y) set(max);
        else set((y - l.grab - t.y) * max / span);             // 0x50d6a0
        return;
    }
    // 0x50d020: at the earliest 500 ms after the press; in the zone one step per poll, arrow outside → image back
    if (l.zone == 0 || now - l.press < 0x1f4) return;
    if (zone != l.zone) { if (l.zone <= 2) l.pressed = 0; return; }
    if (l.zone <= 2) l.pressed = l.zone;
    set(first + (l.zone == 1 ? -1 : l.zone == 2 ? 1 : l.zone == 3 ? -rows : rows));
}

void MainMenu::cm_poll(int x, int y, bool held, uint32_t now) {   // Handler 0x4487d0
    if (current_ != 19) return;
    for (int i = 0; i < 3; ++i) {
        CmList& l = cm_[size_t(i)];
        poll_bar(l.bar, l.first, int(l.items.size()), l.rows, kCmList[i], cm_track(i), x, y, held, now);
    }
}

void MainMenu::list_poll(int x, int y, bool held, uint32_t now) {
    if (!(current_ == 2 || current_ == 11 || current_ == kDisplayMenu || current_ == kItemsMenu || current_ == kKeysMenu || (current_ == 3 && !editing()))) return;
    const MenuRect r = list_rect();
    poll_bar(list_bar_, first_, int(list_.size()), rows_, r, {r.x + r.w + 3, r.y + 20, 14, r.h - 40}, x, y, held, now);
    if (const DisplayItem* it = display_item()) {
        const MenuRect c = kItemChoices;
        poll_bar(item_bar_, item_first_, int(it->choices.size()), item_rows(), c, {c.x + c.w + 3, c.y + 20, 14, c.h - 40}, x, y, held, now);
    }
}

void MainMenu::wheel(int x, int y, int notches) {
    auto roll = [&](int& first, int count, int rows, const MenuRect& r) {   // area of the list including the scroll bar (x + width + 3, 14 wide)
        if (x < r.x || x >= r.x + r.w + 3 + 14 || y < r.y || y >= r.y + r.h) return;
        first = std::clamp(first - notches * kWheelRows, 0, std::max(0, count - rows));
    };
    if (current_ == 2 || current_ == 11 || current_ == kDisplayMenu || current_ == kItemsMenu || current_ == kKeysMenu || (current_ == 3 && !editing())) roll(first_, int(list_.size()), rows_, list_rect());
    if (const DisplayItem* it = display_item()) roll(item_first_, int(it->choices.size()), item_rows(), kItemChoices);
    if (current_ == 19)
        for (int i = 0; i < 3; ++i) { CmList& l = cm_[size_t(i)]; roll(l.first, int(l.items.size()), l.rows, kCmList[i]); }
}

void MainMenu::cm_click(int list, int index) {
    if (current_ != 19 || list < 0 || list > 2) return;
    CmList& l = cm_[size_t(list)];
    if (index < 0 || index >= int(l.items.size())) return;
    l.sel = index;
    // callbacks: the two other lists lose their selection (0x50e2c0); in the first step message 0x111 and the matching buttons
    for (int o = 0; o < 3; ++o) if (o != list) cm_[size_t(o)].sel = -1;
    if (cm_step_ != 0) return;
    cm_status_ = 0x111;
    if (list == 2) { cm_add_mode_ = 1; return; }    // 0x448760 → 0x448310(1)
    cm_add_mode_ = 2;                               // 0x448600 / 0x4486b0 → 0x448310(2), only DELETE of the own team active (0x545580)
    cm_del_active_ = list;
}

bool MainMenu::cm_button_visible(int id) const {
    if (id == 1 || id == 2) return cm_add_mode_ == 1;
    if (id == 3 || id == 4) return cm_add_mode_ == 2;
    if (id == 5) return cm_back_;
    return id == 6;
}

bool MainMenu::cm_button_active(int id) const {
    if (!cm_button_visible(id)) return false;
    if (id == 3 || id == 4) return cm_del_active_ == id - 3;
    if (id == 6) return !cm_[0].items.empty() && !cm_[1].items.empty();   // handler 0x4487d0: CONTINUE only with two occupied teams
    return true;
}

void MainMenu::cm_button(int id) {
    if (current_ != 19 || !running() || !cm_button_active(id)) return;
    if (id == 1 || id == 2) {                       // ADD: append the chosen pool ship to the team
        if (cm_total_ >= kCmMaxShips) { cm_status_ = 0x11a; return; }   // "Maximum of 8 ships reached!"
        const CmList& p = cm_[2];
        if (p.sel < 0 || p.sel >= int(p.items.size())) return;
        auto items = cm_[size_t(id - 1)].items;
        items.push_back(p.items[size_t(p.sel)]);
        cm_fill(id - 1, std::move(items));
        ++cm_total_;
        return;
    }
    if (id == 3 || id == 4) {                       // DELETE: remove the chosen team entry
        const int t = id - 3;
        CmList& l = cm_[size_t(t)];
        if (cm_step_ != 0 || l.items.empty() || l.sel < 0 || l.sel >= int(l.items.size())) return;
        auto items = l.items;
        items.erase(items.begin() + l.sel);
        cm_fill(t, std::move(items));
        if (cm_[size_t(t)].items.empty()) { cm_set(2, 0); cm_add_mode_ = 1; }
        else cm_set(t, 0);
        --cm_total_;
        return;
    }
    if (id == 5) {                                  // PREVIOUS: back to the team choice
        cm_step_ = 0;
        cm_fill(2, cm_pool_);
        cm_status_ = 0x111;
        cm_back_ = false;
        cm_[0].sel = cm_[1].sel = -1;
        cm_set(2, 0);
        cm_add_mode_ = 1;
        return;
    }
    if (cm_step_ == 0) {                            // CONTINUE, step 1 → 2: choose the own ship
        cm_[2].sel = -1;
        cm_set(0, 0);
        cm_fill(2, {});
        cm_status_ = 0x110;                         // "Please select your ship."
        cm_back_ = true;
        cm_add_mode_ = 0;
        cm_step_ = 1;
        return;
    }
    for (int t = 0; t < 2; ++t) {                   // CONTINUE, step 2: team fields (arrayNew/arrayAdd) and start m30x.int
        auto& r = cm_result_[size_t(t)];
        r.clear();
        for (const auto& e : cm_[size_t(t)].items) r.push_back(e.file);
        r.push_back(std::to_string(cm_[size_t(t)].sel));
    }
    name_ = "m30x.int";
    result_ = 2;
}

// FUN_00540c50: line editor. Insert characters 0x20..0x7f (while shorter than the buffer), 8 backspace, 0x147 Home, 0x14b/0x14d left/right,
// 0x14f End, 0x153 Del (assignment of the keys derived from the jump table 0x540eec)
void MainMenu::edit_key(int key) {
    const int len = int(text_.size());
    if (key > 0x1f && key <= 0x7f) {
        if (len < (current_ == 6 ? kNetMaxText : kMaxName)) { text_.insert(size_t(cursor_), 1, char(key)); ++cursor_; }
    } else if (key == 8) {
        if (len > 0 && cursor_ > 0) { text_.erase(size_t(cursor_ - 1), 1); --cursor_; }
    } else if (key == 0x147) cursor_ = 0;
    else if (key == 0x14b) cursor_ = std::max(0, cursor_ - 1);
    else if (key == 0x14d) cursor_ = std::min(len, cursor_ + 1);
    else if (key == 0x14f) cursor_ = len;
    else if (key == 0x153) { if (cursor_ < len) text_.erase(size_t(cursor_), 1); }
}

void MainMenu::begin_edit(int index) {
    if (index < 0 || index >= int(list_.size())) return;
    msg_ = MsgNone;
    text_ = list_[size_t(index)].exists ? list_[size_t(index)].name : std::string();   // "-------empty-------" is not taken over
    cursor_ = int(text_.size());
    edit_ = index + 1;
    sel_ = index;
}

void MainMenu::confirm_overwrite() { if (edit_ > 0 && mode_ == 1) { mode_ = 2; commit_save(); } }

void MainMenu::commit_save() {   // sequence from 0x448e95 on
    const size_t i = size_t(edit_ - 1);
    list_[i].name = text_;
    list_[i].exists = true;
    list_[i].has_file = true;
    pending_save_ = list_[i].slot;
    slot_ = list_[i].slot;
    edit_ = 0; mode_ = 0; msg_ = MsgSaved;
}

bool MainMenu::save_handler(int key) {
    const int up = key >= 'a' && key <= 'z' ? key - 32 : key;   // toupper (0x596f70)
    if (edit_ == 0) {
        if (key == 0x0d) begin_edit(sel_);
        else if (key >= 0x147) list_key(key);
        return key == 0x0d;
    }
    if (key == 0x1b || (mode_ == 1 && up == 'N')) {   // abort: discard the input, message "SAVE ABORTED"
        edit_ = 0; mode_ = 0; msg_ = MsgAborted;
        return true;
    }
    if (key == 0x0d || (mode_ == 1 && (up == 'J' || up == 'B')) || mode_ == 2) {
        if (mode_ == 0 && list_[size_t(edit_ - 1)].has_file) { mode_ = 1; msg_ = MsgOverwrite; return true; }   // saveg%02d.sav (line [0x5fa308]-1) exists → query
        commit_save();
        return true;
    }
    if (mode_ == 0) edit_key(key);
    return true;
}

void MainMenu::set_display(std::vector<DisplayOption>* options) {
    display_ = options && !options->empty() ? options : nullptr;
    refresh_options_set();
    poll_page_ = -1;
}

void MainMenu::refresh_options_set() {
    if (set_ != 3 && set_ != 5 && set_ != 6) return;
    set_ = options_set();
    if (((current_ == kDisplayMenu || current_ == kKeysMenu) && set_ == 3) || (current_ == kItemsMenu && set_ != 6)) { current_ = 13; enter(); }
}

void MainMenu::set_items(std::vector<DisplayItem>* items) {
    items_ = items && !items->empty() ? items : nullptr;
    refresh_options_set();
    const DisplayItem* it = display_item();
    item_first_ = std::clamp(item_first_, 0, std::max(0, it ? int(it->choices.size()) - item_rows() : 0));
}

DisplayItem* MainMenu::display_item() const {
    return current_ == kItemsMenu && items_ && sel_ >= 0 && sel_ < int(items_->size()) ? &(*items_)[size_t(sel_)] : nullptr;
}

void MainMenu::item_choose(int choice) {
    DisplayItem* it = display_item();
    if (!it || choice < 0 || choice >= int(it->choices.size())) return;
    it->choice = choice;
    if (choice < item_first_) item_first_ = choice;
    if (choice >= item_first_ + item_rows()) item_first_ = choice - item_rows() + 1;
}

bool MainMenu::item_key(int key) {   // up/down choose the entry, left/right the choice, Enter the next one
    if (DisplayItem* it = display_item()) {
        if (key == 0x0d) { item_choose((it->choice + 1) % int(it->choices.size())); return true; }
        if (key == 0x14b || key == 0x14d) { item_choose(it->choice + (key == 0x14d ? 1 : -1)); return true; }
    }
    if (key >= 0x147) list_key(key);
    return false;
}

DisplayOption* MainMenu::display_option() const {
    return current_ == kDisplayMenu && display_ && sel_ >= 0 && sel_ < int(display_->size()) ? &(*display_)[size_t(sel_)] : nullptr;
}

void MainMenu::display_choose(int choice) {
    DisplayOption* o = display_option();
    if (!o || choice < 0 || choice >= int(o->choices.size())) return;
    o->choice = choice;
    poll_page_ = -1;
}

bool MainMenu::display_key(int key) {   // up/down choose the line, Enter the next choice, left/right strength or choice
    DisplayOption* o = display_option();
    if (o && key == 0x0d) { display_choose((o->choice + 1) % int(o->choices.size())); return true; }
    if (o && (key == 0x14b || key == 0x14d)) {
        const int d = key == 0x14d ? 1 : -1;
        if (display_slider()) { o->amount = std::clamp(o->amount + 10 * d, 0, 200); poll_page_ = -1; }
        else display_choose(o->choice + d);
        return true;
    }
    if (key >= 0x147) list_key(key);
    return false;
}

int MainMenu::toggle_at(int x, int y) const {
    if (current_ != 13 && current_ != 14) return -1;
    for (int i = 0; i < toggle_count(); ++i) {
        const MenuRect r = video_toggle_rect(i);
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

int MainMenu::radio_at(int x, int y) const {
    if (current_ != 13) return -1;
    for (int i = 0; i < 3; ++i)
        if (x >= 51 && x < 51 + 172 && y >= radio_top_ + 18 * i && y < radio_top_ + 18 * i + 14) return i;
    return -1;
}

int MainMenu::difficulty() const {
    if (!opts_) return -1;
    for (int i = 0; i < 3; ++i) if (opts_->flags & kDifficultyFlags[i]) return i;
    return -1;
}

bool MainMenu::toggle_on(int i) const {
    if (!opts_) return false;
    if (current_ == 14) {   // 0x46ba50: bit 4 / bit 2 of [0x5ba464] are inverted (set = speech or subtitles off)
        if (i == 1) return !(opts_->sound_flags & 4);
        if (i == 2) return !(opts_->sound_flags & 2);
        return (opts_->flags & kAudioFlags[i]) != 0;
    }
    // VIDEO: OBJECT TEXTURES and DENSE STAR FIELD show the opposite of bits 0x2 / 0x4 — whose sfa.cfg keys are called
    // "texture_off" and "few_stars" (reader 0x445880, strings 0x5c4634 / 0x5c4608); the original shows both switched on with the default 0x7341.
    const bool bit = (opts_->flags & kToggleFlags[i]) != 0;
    return (i == 1 || i == 2) ? !bit : bit;
}

int MainMenu::slider_value(int j) const {   // page VIDEO 0x46c470: (value * 100 + 0.5) − 50 or (seconds * 10 + 0.5); page AUDIO: volume * 99 / 32767; each limited to 0..99
    if (current_ == kDisplayMenu) { const DisplayOption* o = display_option(); return o ? std::clamp(o->amount / 2, 0, 99) : 0; }   // centre 50 = 100 %
    if (!opts_) return 0;
    int v;
    if (current_ == 15) v = int(opts_->joy_speed * 99.0);   // 0x46ad30: speed * 99
    else if (current_ == 14) v = (j == 0 ? opts_->sound_volume : opts_->music_volume) * 99 / 0x7fff;
    else v = j == 0 ? int(opts_->gamma * 100.0 + 0.5) - 50 : int(opts_->info_seconds * 10.0 + 0.5);
    return std::clamp(v, 0, 99);
}

// slider = scroll bar widget 0x50c050, polled per frame (AUDIO 0x46bd40 → 0x50ca90). Position: track video_slider_rect / joy_slider_rect,
// handle 9 px at x + value · (width − 9) / 99 (0x50d6d0, truncated 0x596b58), arrows 8 px each to the left/right of it (original picture under Wine 2026-11-17).
int MainMenu::slider_pos(int j) const {
    return poll_page_ == current_ ? sliders_[size_t(j)].value : slider_value(j);
}

void MainMenu::slider_poll(int x, int y, bool held, uint32_t now) {
    if (poll_page_ != current_) {   // new page: widgets created, time [+0x84] = now (0x50c07e), value from the settings (0x46c470 / 0x46bacc / 0x46adee)
        poll_page_ = current_;
        for (int j = 0; j < 2; ++j) sliders_[size_t(j)] = {opts_ || display_ ? slider_value(j) : 0, now, 0, false, 0, 0};
    }
    if (current_ == kDisplayMenu ? !display_slider() : !opts_ || (current_ != 13 && current_ != 14 && current_ != 15)) return;
    for (int j = 0; j < (current_ == 15 || current_ == kDisplayMenu ? 1 : 2); ++j) {
        SliderWidget& s = sliders_[size_t(j)];
        if (now - s.poll < 0x21) continue;   // 0x50cace–0x50cae0: at most every 33 ms
        s.poll = now;
        const MenuRect r = current_ == kDisplayMenu ? kDisplaySlider : current_ == 15 ? joy_slider_rect() : video_slider_rect(j);
        const int range = 99, span = r.w - 9;
        const int tx = s.value * span / range;
        const int zone = y < r.y || y >= r.y + r.h ? 0                        // 0x50d420
                       : x >= r.x && x < r.x + r.w ? (x < r.x + tx ? 3 : x < r.x + tx + 9 ? 5 : 4)
                       : x >= r.x - 8 && x < r.x ? 1 : x >= r.x + r.w && x < r.x + r.w + 8 ? 2 : 0;
        auto set = [&](int v) {   // 0x50d7d0 or dragging: callback only with a changed value
            v = std::clamp(v, 0, range);
            if (v == s.value) return;
            s.value = v;
            set_slider_value(j, v);
        };
        if (!held) { s.down = false; continue; }   // 0x50d140: arrow images only
        if (!s.down) {                             // 0x50cf80: press
            s.down = true; s.zone = zone; s.press = now;
            if (zone == 1 || zone == 3) set(s.value - 1);   // track step [+0x68] = 1 (0x50c920, PUSH 1 at 0x50bd0c)
            else if (zone == 2 || zone == 4) set(s.value + 1);
            else if (zone == 5) s.grab = x - tx - r.x;       // 0x50d170
            continue;
        }
        if (s.zone == 5) {                         // 0x50d1a0: the grab offset stays, the handle follows the mouse
            if (r.x + tx + s.grab == x) continue;
            if (r.x + s.grab > x) set(0);
            else if (r.x + s.grab + span <= x) set(range);
            else set((x - s.grab - r.x) * range / span);
            continue;
        }
        // 0x50d020: held in the same zone, at the earliest 500 ms after the press, then one step on every poll
        if (s.zone != 0 && zone == s.zone && now - s.press >= 0x1f4) set(s.value + (zone == 1 || zone == 3 ? -1 : 1));
    }
}

void MainMenu::set_slider_value(int j, int v) {
    v = std::clamp(v, 0, 99);
    if (current_ == kDisplayMenu) { if (DisplayOption* o = display_option()) o->amount = v == 99 ? 200 : v * 2; return; }
    if (current_ == 15) opts_->joy_speed = v / 99.0;   // 0x46b0a0: value * (1/99)
    else if (current_ == 14) {                           // 0x46bc20 / 0x46bcf0: value * 32767 / 99
        (j == 0 ? opts_->sound_volume : opts_->music_volume) = v * 0x7fff / 99;
    } else if (j == 0) opts_->gamma = double(float(double(v + 50) * double(0.01f)));   // 0x46c633–0x46c64e: (value + 50) · 0.01f, stored as float
    else {                                                // 0x46c720: value · 0.1f, below 0.5 → 0.5; 0x416650: ms = seconds · 1000 truncated
        const double f = double(v) * double(0.1f);
        opts_->info_seconds = int(double(f < 0.5 ? 0.5f : float(f)) * 1000.0) / 1000.0;
    }
    last_slider_ = j;
}

int MainMenu::joy_button_at(int x, int y) const {
    if (current_ != 15) return -1;
    for (int i = 0; i < 2; ++i) {
        const MenuRect r = video_toggle_rect(i);   // 0x46acf0: both through 0x46af50 at (240, 100) and (240, 124)
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

bool MainMenu::pointer(int x, int y, bool pressed) {
    if (!opts_ || (current_ != 13 && current_ != 14 && current_ != 15)) return false;
    auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
    if (!pressed) return false;
    if (current_ == 15) {
        // USE JOYSTICK and RECALIBRATE are carried out by the engine (Engine::joy_menu_button), it needs the device state
        return false;
    }
    for (int i = 0; i < toggle_count(); ++i)
        if (in(video_toggle_rect(i))) {
            if (current_ == 13) opts_->flags ^= kToggleFlags[i];                              // 0x46e180: toggle the flag
            else {   // 0x46bec0: EDX = new state (0 on, 1 off); when switching off (0x46bfab ff.) coupling: without sound/speech subtitles on, without subtitles speech on
                const bool was_on = i == 1 ? !(opts_->sound_flags & 4) : i == 2 ? !(opts_->sound_flags & 2) : (opts_->flags & kAudioFlags[i]) != 0;
                if (i == 1) opts_->sound_flags ^= 4;                                           // 0x46bf38 / 0x46c053: 0x40c2d0 switches the bit
                else if (i == 2) opts_->sound_flags ^= 2;                                      // 0x46bf44 / 0x46c092
                else opts_->flags ^= kAudioFlags[i];                                           // 0x46beea / 0x46bfc4, 0x46bf50 / 0x46c0ca
                if (was_on && (i == 0 || i == 1) && (opts_->sound_flags & 2)) opts_->sound_flags ^= 2;   // 0x46c01e–0x46c049, 0x46c05d–0x46c088
                if (was_on && i == 2 && (opts_->sound_flags & 4)) opts_->sound_flags ^= 4;               // 0x46c09c–0x46c0c3
            }
            return true;
        }
    if (current_ == 13)
        for (int i = 0; i < 3; ++i) {
            const MenuRect r{51, radio_top_ + 18 * i, 172, 14};                                 // 0x46c1a0: x 51, width 172, height 14, step 18
            if (in(r)) { opts_->flags = (opts_->flags & ~(0x200u | 0x400u | 0x800u)) | kDifficultyFlags[i]; return true; }
        }
    return false;
}

bool MainMenu::handler(int key) {
    switch (current_) {
    case 0:                                  // FUN_00447050: ESC → field 1: menu 10 (continue), otherwise menu 8 (quit)
        if (key == 0x1b) current_ = set_ == 1 ? 10 : 8;
        return false;
    case 2: if (key == 0x0d) list_load(); else if (key >= 0x147) list_key(key); return false;   // FUN_00448950 passes keys on to the list
    case 11: if (key == 0x0d) list_load(); else if (key >= 0x147) list_key(key); return false;   // FUN_0044aa40
    case kDisplayMenu: return display_key(key);
    case kItemsMenu: return item_key(key);
    case kKeysMenu: {                        // only to read: the keys scroll, there is no selection
        const int last = std::max(0, int(list_.size()) - rows_);
        const int to = key == 0x147 ? 0 : key == 0x14f ? last : key == 0x148 ? first_ - 1 : key == 0x150 ? first_ + 1 : key == 0x149 ? first_ - rows_ : key == 0x151 ? first_ + rows_ : first_;
        first_ = std::clamp(to, 0, last);
        return false;
    }
    case 3: return save_handler(key);       // FUN_00448d30
    case 16: {                               // FUN_0046d540 (keys 0x148 up, 0x150 down, 0x14b/0x14d half a list, Enter = assign, ESC → menu 13 through 0x449630)
        if (key_wait_) return true;          // the engine takes the next key press as the assignment
        const int n = key_count_;
        if (key == 0x1b) { current_ = 13; return true; }
        if (n == 0) return false;
        if (key == 0x148) key_sel_ = std::max(0, key_sel_ - 1);
        else if (key == 0x150) key_sel_ = std::min(n - 1, key_sel_ + 1);
        else if (key == 0x14b) key_sel_ = std::max(0, key_sel_ - (n + 1) / 2);
        else if (key == 0x14d) key_sel_ = std::min(n - 1, key_sel_ + (n + 1) / 2);
        else if (key == 0x0d) key_wait_ = true;
        else return false;
        return true;
    }
    case 6:                                  // 0x449710 → step 0x458160: keys to the open input window, Enter closes it (0x4581b0)
        if (net_edit_ == 0 || key < 0 || key == 0x1b) return false;   // ESC: default handler, leaves the page (cancel target 8, original picture)
        if (key == 0x0d) net_close_edit(); else edit_key(key);
        return true;
    case 17: current_ = 0; return false;     // FUN_004496e0
    case 19: return true;                    // FUN_004487d0 returns the key; ESC would have no effect anyway (menu 19 is in no button field)
    case 7: if (intro_active_) return true; intro_started_ = false; current_ = 0; return false;      // FUN_0044a0d0 (after the opening)
    case 8: if (key == 'c' || key == 'C') { result_ = 0; return true; } return false;   // FUN_0044a0f0
    case 9:                                  // FUN_0044a930 (after the end credits)
        if (credits_active_) { if (key == 0x1b) credits_abort_ = true; return true; }   // Escape: fade out (0x405b81 → 0x405d2c), the engine reports the end (end_credits)
        current_ = 0; return false;
    case 10: result_ = 4; return false;      // FUN_0044a900
    case 12: if (key == 'c' || key == 'C') { result_ = 5; return true; } return false;  // FUN_0044a3b0
    default: return false;                   // other handlers not yet read
    }
}

void MainMenu::standard_handler(int key) {
    if (key != 0x1b) return;
    const auto& b = button_set(set_);
    const auto& a = abort_targets(set_);
    for (size_t i = 0; i < size_t(kButtonSlots); ++i)
        if (b[i] == current_ && a[i] != -1) { current_ = a[i]; return; }
}

void MainMenu::step(int key) {
    if (!running()) return;
    if (!handler(key) && running()) standard_handler(key);
    enter();
}

} // namespace sfa::engine
