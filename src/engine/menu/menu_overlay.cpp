// Main menu as an overlay (original: opcode mainmenu 0x8131 → FUN_00420070 → FUN_0044c480/FUN_0044b570/FUN_0044bed0).
// The logic is in mainmenu.cpp; here display, input and callback into the script.
#include "engine/engine.hpp"
#include "engine/textlayout.hpp"
#include "render/text.hpp"

#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cctype>

namespace sfa::engine {

using script::Cell;

void Engine::start_menu(script::Script& s, int set, int start, int p_load, int p_name, int p_new, int p_other, int p_save) {
    menu_ = std::make_unique<MainMenu>(set, start);
    menu_->set_options(&opts_);
    menu_->set_radio_top(284 + (font_loaded_ ? font_height(102) : 12));
    menu_->set_display(&display_options_);
    menu_->set_items(&display_items_);
    menu_owner_ = &s;
    menu_proc_ = {p_new, p_load, p_name, p_other, p_save};
    // FUN_0044c480: menus 1/2 depend on the load, 18 on the new, 6 on the special and 11 on the name procedure
    menu_->set_enabled(1, p_load != 0);
    menu_->set_enabled(2, p_load != 0);
    menu_->set_enabled(18, p_new != 0);
    menu_->set_enabled(6, p_other != 0);
    menu_->set_enabled(11, p_name != 0);
    menu_->set_enabled(3, true);
    menu_list_for_ = -1;
    menu_flc_page_ = -1;
    menu_sync_list();   // load the list of the start menu (e.g. save 3 / load 2) at once, also when the same menu is opened again
    // menu loop 0x44bed0: branch by [0x5c3ec8] (0x4433a0; set by simstart 0x443600 → 0x4433b0, cleared by simstop 0x443650 → 0x4432e0),
    // not by the menu number.
    if (!space_view_) {   // outside space flight (0x44bfe4): window "fullscreen", show main.gfx (0x544ad0), then recompute the colour system from the
        // palette of main.gfx (0x54f430 with 0x5d8b38, 0x44c006). Proven by gdb dump of the original: palette = main.gfx >> 2,
        // tables 0 and 1 completely equal to derive_palette_tables. The picture therefore stands there with its own indices.
        load_palette_table("color");   // now only the source of tables 2/3, which the port does not recompute
        const formats::Indexed main_img = formats::read_pcx(load_asset("gfx", "main", ".pcx"));
        formats::GamePalette base; base.palette = pal_; base.tables = pal_tables_;
        formats::GamePalette g = formats::derive_palette_tables(main_img.palette, &base);
        pal_ = g.palette;
        pal_tables_ = std::move(g.tables);
        pal_valid_ = g.valid;
        ++pal_gen_;
        show_gfx("main", false, Window{0, 0, 640, 480});
        fade_from_ = fade_to_ = 1.f; fade_start_ = now_; fade_len_ = 0;   // the script fades out before the menu; the menu loop shows the picture at once
    } else {   // space branch (0x44bf64): palette onto the stack (0x54fec0 at 0x44bfd3), then main.gfx in the window "fullscreen" (0x44bfdd) without a new colour system
        if (pal_stack_.size() < 16) pal_stack_.push_back({pal_, pal_tables_, pal_valid_});
        show_gfx("main", false, Window{0, 0, 640, 480});
        fade_from_ = fade_to_ = 1.f; fade_start_ = now_; fade_len_ = 0;   // as in the ground branch: the menu loop shows the picture without a fade
        menu_in_flight_ = true;
        leave_outside_view();   // 0x44bf7e
    }
    set_pointer("default.mdf", 0);   // 0x44bf4b: pointer 0x5ba1d4 "default.mdf" (0x4500c0), a standing region pointer of the bridge is not taken over
    s.block(true);
    log_line("mainmenu(set " + std::to_string(set) + ")");
}

// result → script procedure (jump table 0x44c2e0, FUN_00449040): parameter type 1 = string, 3 = integer
void Engine::finish_menu() {
    const int r = menu_->result();
    const int slot = menu_->save_slot();
    const std::string name = menu_->result_name();
    script::Script* s = menu_owner_;
    const auto [p_new, p_load, p_name, p_other, p_save] = menu_proc_;
    (void)p_save;
    if (r == 2 && menu_->current() == 19) {   // CONTINUE in menu 19 (0x447c70): one list per team (0x52f040) with the loading names and finally the chosen line ("%d")
        for (int t = 0; t < 2; ++t) {
            arrays_.push_back(menu_->cm_team_result(t));
            team_handles_[size_t(t)] = int(arrays_.size() - 1);
        }
        log_line("Team1Handle " + std::to_string(team_handles_[0]) + " Team2Handle " + std::to_string(team_handles_[1]));
    }
    if (!net_game_.active()) net_lobby_.end();   // in the net game the connections stay open (stage 3)
    menu_.reset();
    menu_owner_ = nullptr;
    menu_list_for_ = -1;
    set_pointer("startrek.mdf", 0);   // 0x44c1fb: common exit of both branches (0x44c1aa → 0x44c1ef), pointer 0x5ba894 "startrek.mdf"
    if (menu_in_flight_) {   // end of the space branch: palette from the stack (0x54ff40 at 0x44c135), then the cockpit again
        menu_in_flight_ = false;
        if (!pal_stack_.empty()) { pal_ = pal_stack_.back().pal; pal_tables_ = std::move(pal_stack_.back().tables); pal_valid_ = pal_stack_.back().valid; pal_stack_.pop_back(); ++pal_gen_; }
    }
    if (!s) return;   // debug menu without a script
    s->block(false);
    auto call = [&](int proc, Cell arg) { if (proc > 0) s->invoke(uint32_t(proc), {arg}); };
    switch (r) {
    case 0: call(p_new, Cell::integer(1)); break;
    case 1: case 3: log_line("Loading saved game"); call(p_load, Cell::integer(slot)); break;
    case 2: call(p_name, s->new_string(name)); break;
    case 4: call(p_new, Cell::integer(0)); break;
    case 5: call(p_new, Cell::integer(-1)); break;
    case 6: call(p_other, s->new_string(name)); break;   // 0x44c26e: script of the scenario ([0x601ac0])
    default: break;
    }
}

void Engine::menu_key(const InputEvent& e) {
    if (joy_calib_.step) {   // 0x46b57a/0x46b68e/0x46b781: Escape (0x1b) only while waiting for the button; abort with 0xdc in [0x62bab0]
        if (e.scancode == 41 && !joy_calib_.release) { joy_calib_.step = 0; menu_->show_notice(0xdc, true); joy_calib_end(false); }
        return;
    }
    // SDL scancodes → key codes of the original (DOS codes): 74 Home, 82 up, 75 page up, 77 End, 81 down, 78 page down
    int key = e.keycode > 0 && e.keycode < 0x80 ? e.keycode : -1;
    switch (e.scancode) {
    case 41: key = 0x1b; break;
    case 40: key = 0x0d; break;
    case 74: key = 0x147; break;
    case 82: key = 0x148; break;
    case 75: key = 0x149; break;
    case 77: key = 0x14f; break;
    case 81: key = 0x150; break;
    case 78: key = 0x151; break;
    case 80: key = 0x14b; break;   // left
    case 79: key = 0x14d; break;   // right
    case 76: key = 0x153; break;   // Del
    default: break;
    }
    // character keys through the table 0x611990 of the layout (ascii_code; DE e.g. ⇧3 = 0xa7, ⇧7 = 0xa6, ⇧. = ":", ⇧ß = "?", Z/Y swapped);
    // the line editor 0x540c50 only takes 0x20..0x7f (0x540dad). Original under Wine (2026-11-17, SAVE GAME): a ⇧a ⇧3 ⇧- 3 ⇧7 ⇧1 ⇧. → "aA?3!:"
    if ((e.scancode >= 4 && e.scancode <= 39) || (e.scancode >= 45 && e.scancode <= 56) || e.scancode == 100) key = ascii_code(e, bindings_.layout());
    menu_sync_list();
    if (menu_->current() == 16 && menu_->key_waiting()) {   // 0x46d980: "waiting for key..." – ESC aborts, otherwise the key is assigned
        if (e.scancode == 41) { menu_->key_wait(false); return; }
        // ESC: the original assigns the old key again (0x46db1b), so no change. Codes from 0x46cce0 are passed over (0x46dacb),
        // otherwise 0x43b390 decides by the old list of the line, with the direct code of the key (0x5069a0) and the held Shift (DIK 0x2a/0x36, 0x46daf1)
        const int code = ascii_code(e, bindings_.layout());
        if (code != 0 && !bindings_.key_page_hidden(code)) {
            const auto rows = bindings_.page_rows();
            if (size_t(menu_->key_selected()) < rows.size()) {
                const auto& row = rows[size_t(menu_->key_selected())];
                bindings_.rebind_page(row.action, row.key, code, direct_code(e.scancode), e.shift);
                save_keys();   // at once, so that closing the window on this page loses nothing
            }
            menu_->key_wait(false);
        }
        return;
    }
    // lobby: state 3 types the call sign (0x540c50), 6/7 the chat (0x45a960); ESC leaves the page unless it closes the chat input
    if (menu_->current() == 6 && menu_->net_state() == 2 && (key != 0x1b || net_lobby_.chat_active())) {
        if (e.scancode == 42) key = 8;
        if (key >= 0) net_lobby_.key(key);
        return;
    }
    menu_->step(key);
    net_options_write();
    menu_sync_list();
    finish_save();
    if (!menu_->running()) finish_menu();
}


// alias list (0x45ccc0 → 0x45cd40/0x45c9e0): lines "alias=loading name:class name", keys by strcmpi, at most 40 entries (0x45cd52).
// The original opens "alias.saf"; the path resolution 0x440d90 turns the suffix saf into "ships/<name>.txt" (0x440f10), so SHIPS/ALIAS.TXT.
std::vector<std::pair<std::string, std::string>> Engine::ship_aliases() const {
    auto same = [](const std::string& a, const std::string& b) {   // strcmpi
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
            return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
    };
    std::vector<std::string> lines;
    std::string cur_line;
    for (const uint8_t b : read_rel("ships/alias.txt")) {
        if (b == '\n') { lines.push_back(cur_line); cur_line.clear(); }
        else if (b != '\r') cur_line += char(b);
    }
    if (!cur_line.empty()) lines.push_back(cur_line);
    std::vector<std::pair<std::string, std::string>> alias;
    for (const auto& l : lines) {
        if (alias.size() >= 40) break;
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        const size_t eq = l.find('=', a);
        if (eq == std::string::npos || !same(l.substr(a, eq - a), "alias")) continue;
        const std::string v = l.substr(eq + 1, l.find('=', eq + 1) == std::string::npos ? std::string::npos : l.find('=', eq + 1) - eq - 1);
        const size_t c = v.find(':');
        if (c == std::string::npos) continue;
        alias.emplace_back(v.substr(0, c), v.substr(c + 1, v.find(':', c + 1) == std::string::npos ? std::string::npos : v.find(':', c + 1) - c - 1));
    }
    return alias;
}

// 0x45f060: loading name → class name (compare the first field, return the second; otherwise the name itself)
std::string Engine::ship_class_name(const std::string& load_name) {
    if (!ship_alias_loaded_) { ship_alias_ = ship_aliases(); ship_alias_loaded_ = true; }
    for (const auto& [l, c] : ship_alias_) if (net::same_name(l, load_name)) return c;
    return load_name;
}

// list of the load menus: entries of the index savegame.sav without empty slots (init 0x4489b0 through 0x448b70); visible lines = 254 / line height
void Engine::menu_sync_list() {
    const int cur = menu_->current();
    if (cur == menu_list_for_) return;
    if (menu_list_for_ == 16) { save_keys(); keys_before_.reset(); }   // leave 0x46db80 saves the assignment
    if (menu_list_for_ == 3) menu_->exit_save();   // leave 0x4495d0 (ExitSaveMenu): discard input line and query
    menu_list_for_ = cur;
    video_on_ = false;
    if (cur == 13) video_preview_init();
    if (cur == 16) {   // init 0x46ce60: remember the state, list of the actions
        keys_before_ = std::make_unique<KeyBindings>(bindings_);
        window_created();   // 0x46cef2: window of the menu symbol (0x543d00)
        menu_->set_key_count(int(bindings_.page_rows().size()));
        return;
    }
    if (cur == kDisplayMenu) {
        std::vector<MainMenu::ListEntry> items;
        for (const DisplayOption& o : display_options_) items.push_back({int(items.size()), KeyBindings::to_font_bytes(port_text(o.name, port_language()))});
        menu_->set_list(std::move(items), kDisplayList.h / kDisplayRow);
        menu_->list_select(0);
        return;
    }
    if (cur == kKeysMenu) {
        std::vector<MainMenu::ListEntry> items;
        for (const HelpLine& l : help_lines()) items.push_back({int(items.size()), l.key});
        menu_->set_list(std::move(items), kKeysList.h / kKeysRow);
        return;
    }
    if (cur == kItemsMenu) {
        std::vector<MainMenu::ListEntry> items;
        for (const DisplayItem& it : display_items_) items.push_back({int(items.size()), KeyBindings::to_font_bytes(it.name)});
        menu_->set_list(std::move(items), kNetList.h / kDisplayRow);
        menu_->list_select(0);
        return;
    }
    if (cur == 11) {   // mission list (init 0x44ab60): MISS_GE.TXT, lines "script.int:name"; kept if released (setmissionavalible) and the script exists
        std::vector<MainMenu::ListEntry> items;
        const std::string text = mission_list("miss_ge.txt");
        size_t pos = 0;
        while (pos < text.size()) {
            size_t nl = text.find_first_of("\r\n", pos);
            if (nl == std::string::npos) nl = text.size();
            const std::string line = text.substr(pos, nl - pos);
            pos = nl + 1;
            const size_t c = line.find(':');
            if (c == std::string::npos) continue;
            const std::string file = line.substr(0, c);
            std::string key = file;
            for (char& ch : key) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            const auto it = mission_avail_.find(key);
            if (it == mission_avail_.end() || !it->second || find("scripts/" + file).empty()) continue;
            items.push_back({int(items.size()), line.substr(c + 1), true, file});
        }
        menu_->set_list(std::move(items), 254 / (font_height(101) + 1));
        return;
    }
    if (cur == 19) {   // create mission (init 0x447540): pool from CSHIP.INT, per loading name the class name from the alias list
        auto lines = [&](const std::string& rel) {
            const auto raw = read_rel(rel);
            std::vector<std::string> out;
            std::string cur_line;
            for (const uint8_t b : raw) {
                if (b == '\n') { out.push_back(cur_line); cur_line.clear(); }
                else if (b != '\r') cur_line += char(b);
            }
            if (!cur_line.empty()) out.push_back(cur_line);
            return out;
        };
        auto same = [](const std::string& a, const std::string& b) {   // strcmpi
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
        };
        const auto alias = ship_aliases();
        auto to_class = [&](const std::string& load) {   // 0x45f060: compare the first field, return the second; otherwise the name itself
            for (const auto& [l, c] : alias) if (same(l, load)) return c;
            return load;
        };
        auto to_load = [&](const std::string& cls) {     // 0x45f1b0: compare the second field, return the first
            for (const auto& [l, c] : alias) if (same(c, cls)) return l;
            return cls;
        };
        std::vector<MainMenu::ListEntry> pool;
        for (const auto& l : lines("scripts/cship.int")) {   // 0x4477f0: "N:loading name", text after the colon
            const size_t c = l.find(':');
            if (c == std::string::npos) { log_line("bad line in mission file (" + l + ")"); continue; }
            const std::string cls = to_class(l.substr(c + 1));
            pool.push_back({int(pool.size()), cls, true, to_load(cls)});
        }
        const int lh = font_height(100) + 1;
        std::array<int, 3> rows{};
        // renderer 0x50e186 ff.: draw a line as long as the font height fits into the remaining height, advance height + 1 → (h + 1) / (height + 1) lines
        for (int i = 0; i < 3; ++i) rows[size_t(i)] = (MainMenu::kCmList[i].h + 1) / lh;
        menu_->cm_init(std::move(pool), rows);
        return;
    }
    if (cur != 2 && cur != 3) return;
    std::vector<MainMenu::ListEntry> items;
    SlotNames names;
    if (!save_dir_.empty()) names = SaveStore(save_dir_).load_index();
    const std::string empty = const_cast<Engine*>(this)->strings("sfa_").get(0x103);   // "-------empty-------"
    for (int i = 0; i < kSaveSlots; ++i) {
        const bool used = !names[size_t(i)].empty();
        if (cur == 2 && !used) continue;                       // load: occupied slots only
        if (cur == 3 && !used) items.push_back({i, empty, false});   // save: always 48 lines (0x44946b ff.)
        else items.push_back({i, names[size_t(i)], true});
        if (cur == 3) items.back().has_file = !save_dir_.empty() && std::filesystem::exists(SaveStore(save_dir_).slot_path(i));   // 0x448e36: the file, not the index
    }
    menu_->set_list(std::move(items), 254 / (font_height(101) + 1));
}

// completed save (0x448ee2 ff.): if a save callback [0x5fa28c] is set, it runs at once with the slot as integer
// (0x448f02: 0x449040 type 3 → 0x42ee60, which starts the interpreter 0x42e660 directly). The script (myGroundDoSave) writes savegNN.sav
// itself through saveexports; the engine saves nothing. After that write the index savegame.sav anew (0x448f17 → FUN_00449190).
void Engine::finish_save() {
    if (!menu_) return;
    const int slot = menu_->take_save();
    if (slot < 0) return;
    if (save_dir_.empty()) { log_line("saveexports(" + std::to_string(slot) + "): no save directory set"); return; }
    if (menu_owner_ && menu_proc_[4] > 0) menu_owner_->call_proc(uint32_t(menu_proc_[4]), {Cell::integer(slot)});
    SlotNames names;
    for (const auto& en : menu_->list()) if (en.exists) names[size_t(en.slot)] = en.name;
    if (!SaveStore(save_dir_).save_index(names)) log_line("Couldn't open savegame for write");
}

// page VIDEO, init 0x46c1a0: without a running sim the options create a ship of class "USS Reliant" (0x46ab85: 0x510870, 0x513080 → [0x6030b0]);
// viewer 0x466db0(ship, x 50, y 100, 176 x 166, callback 0x46e370) → 0x466970: model at the origin, camera at (1.75 · radius [+0x30], 0, 0)
// (0x466aab, constant 0x5a636c = 1.75), turned around y −π/2 (0x466acb) = looking towards −x; light 0.75 at the camera (0x466b17, direction per frame from the
// camera position, 0x467134). Projection 0x5432f0: centre (W/2, H/2), opening π/2. Stars 0x46e1d0: 100 entries from the script random (0x454090):
// x = r % 176, y = r % 166, step = |r| & 1 + 1 (x and y equal), colour = r % 13 − 0x3d; moved once afterwards (0x46e273). Rotation values 0x466fa0(12, 12).
void Engine::video_preview_init() {
    if (!video_ship_) {
        const int i = load_ship("USS Reliant", false);   // without scale as gdb on the original (see load_ship)
        if (i < 0) { log_line("VIDEO: ship USS Reliant not found"); return; }
        video_ship_ = std::make_unique<ShipInst>(std::move(ships_[size_t(i)]));
        ships_.pop_back();
    }
    double r = 1;   // radius [+0x30] of the model: largest point distance; gdb on the original (0x466ab0) 162.7994 = same value
    for (const auto& p : video_ship_->model.points) r = std::max(r, std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2]));
    video_dist_ = r * 1.75;
    video_rot_ = {0, 0, -1, 0, 1, 0, 1, 0, 0};   // Ry(−π/2): columns right (0, 0, 1), up (0, 1, 0), forward (−1, 0, 0)
    video_cam_ = {video_dist_, 0, 0};
    video_tick_ = now_;
    auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    for (VideoStar& s : video_stars_) {
        s.x = rnd() % 176;
        s.y = rnd() % 166;
        s.vx = s.vy = (rnd() & 1) + 1;
        s.color = uint8_t(rnd() % 13 - 0x3d);
    }
    for (VideoStar& s : video_stars_) {   // 0x46e280(100)
        s.x += s.vx; s.y += s.vy;
        if (s.x < 0) s.x = 176;
        if (s.x > 176) s.x = 0;
        if (s.y < 0) s.y = 166;
        if (s.y > 166) s.y = 0;
    }
    video_on_ = true;
}

// one picture of the viewer (0x467120): more than 32 ms since the last tick → rotation 0x466eb0(12, 12): angle = length of (12/640 · 2, 12/480 · 2)
// (0x5a6390 = 2), axis (0.05; 0.0375; 0) normalised = (0.8; 0.6; 0) in the camera system; M = M · R(axis, angle) (0x57b600, 0x57b090), camera = M · (0, 0, −distance)
// (0x57aed0); tick = now (not + 33). The callback 0x46e370 moves the stars per frame: 50 with bit 4 set (few stars), otherwise 100 (0x46e45b).
void Engine::video_preview_frame() {
    if (!video_on_) return;
    if (now_ - video_tick_ > 0x20) {
        viewer_turn(video_rot_, 12, 12);
        const render::Mat3& N = video_rot_;
        video_cam_ = {-video_dist_ * N[2], -video_dist_ * N[5], -video_dist_ * N[8]};
        video_tick_ = now_;
    }
    const int n = (opts_.flags & 4) ? 50 : 100;
    for (int k = 0; k < n; ++k) {
        VideoStar& s = video_stars_[size_t(k)];
        s.x += s.vx; s.y += s.vy;
        if (s.x < 0) s.x = 176;
        if (s.x > 176) s.x = 0;
        if (s.y < 0) s.y = 166;
        if (s.y > 166) s.y = 0;
    }
}

render::TextureLookup Engine::preview_textures(const std::string& id) const {
    return [this, id](const std::string& name) -> const formats::Indexed* {
        const std::string key = id + "/" + lower_name(name);
        auto it = const_cast<Engine*>(this)->textures_.find(key);
        if (it != textures_.end()) return &it->second;
        const std::string p = find("ships/" + id + "/texture/" + name);
        if (p.empty()) return nullptr;
        try { return &const_cast<Engine*>(this)->textures_.emplace(key, formats::read_pcx(formats::read_file(p))).first->second; } catch (...) { return nullptr; }
    };
}

render::TextureLookup Engine::ship_textures(const ShipInst& s) const { return preview_textures(lower_name(s.def.id)); }

formats::Lwo Engine::undamaged_model(const ShipInst& s) const {
    std::vector<data::Ranged> ranges = s.def.ranges;   // like load_ship: level of detail 0 = smallest minimum distance
    std::stable_sort(ranges.begin(), ranges.end(), [](const data::Ranged& a, const data::Ranged& b) { return a.value < b.value; });
    formats::Lwo m = game::build_ship_model(s.def, [this](const std::string& r) { return read_rel(r); }, ranges.empty() ? "high" : ranges[0].kind);
    if (s.model.point_scale != 1.f) game::scale_model(m, s.model.point_scale);
    return m;
}

// assignment page (menu 22): load the ship of the chosen entry for the preview
void Engine::item_preview_frame() {
    const DisplayItem* it = menu_->display_item();
    if (!it || it->key == item_ship_name_) return;
    item_ship_name_ = it->key;
    item_ship_.reset();
    const int i = load_ship(it->key, false);
    if (i < 0) return;
    item_ship_ = std::make_unique<ShipInst>(std::move(ships_[size_t(i)]));
    ships_.pop_back();
}

std::optional<render::SceneModel> Engine::display_item_model() const {
    const DisplayItem* it = menu_ ? menu_->display_item() : nullptr;
    if (!it || !item_ship_ || it->key != item_ship_name_) return std::nullopt;
    render::SceneModel m;
    m.mesh = &item_ship_->model;
    m.tex = preview_textures(lower_name(item_ship_->def.id));
    return m;
}

std::vector<Engine::ShipType> Engine::ship_types() {
    index_ships();
    std::vector<ShipType> out;
    for (const auto& [name, path] : shipdef_files_) {
        const std::filesystem::path p(path);
        const std::string id = lower_name(p.parent_path().filename().string());
        if (lower_name(p.stem().string()) != id) continue;   // variants in the same directory share the model
        const auto text = formats::read_file(path);
        const data::ShipDef d = data::parse_shipdef(std::string(text.begin(), text.end()), id);
        out.push_back({id, d.name, d.klass});
    }
    return out;
}

void Engine::set_display_items(std::vector<DisplayItem> items, std::vector<std::string> notes) {
    const bool same = items.size() == display_items_.size();
    display_items_ = std::move(items);
    display_notes_ = std::move(notes);
    if (!menu_) return;
    menu_->set_items(&display_items_);
    if (!same && menu_->current() == kItemsMenu) menu_list_for_ = -1;
    menu_sync_list();
}

bool Engine::note_ship_preview(formats::Rgba& img, const ShipInst& s, const render::Mat3& rot, int x, int y, int w, int h) const {
    if (!external_on_) return false;
    fill_rect(img, x, y, w, h, {0, 0, 0});
    ShipPreview v;
    v.id = lower_name(s.def.id);
    v.model.mesh = &s.model;
    v.model.tex = preview_textures(v.id);
    v.rot = rot; v.x = x; v.y = y; v.w = w; v.h = h;
    ship_preview_ = std::move(v);
    return true;
}

bool Engine::note_planet_preview(formats::Rgba& img, const std::string& key, int texture, int picture, int x, int y, int w, int h) const {
    if (!external_on_) return false;
    fill_rect(img, x, y, w, h, {0, 0, 0});
    ShipPreview v;
    v.planet = key; v.texture = texture; v.picture = picture;
    v.x = x; v.y = y; v.w = w; v.h = h;
    ship_preview_ = std::move(v);
    return true;
}

// window (50, 100): callback 0x46e370 clears 167 lines of 177 pixels (16 bit value 0) and sets one pixel per star (colour table 0x61b3b0[index]);
// the ship on top (0x586270). The display of the model (light, textures, flags OBJECT TEXTURES/HIGHLIGHTS) is that of the port renderer.
void Engine::draw_video_preview(formats::Rgba& img) const {
    if (!video_on_ || !video_ship_) return;
    if (note_ship_preview(img, *video_ship_, video_rot_, kVideoPreview.x, kVideoPreview.y, kVideoPreview.w, kVideoPreview.h)) {
        const size_t n = (opts_.flags & 4) ? 50 : 100;
        for (size_t k = 0; k < n; ++k) ship_preview_->dots.push_back({video_stars_[k].x, video_stars_[k].y, pal_color(video_stars_[k].color)});
        return;
    }
    formats::Rgba v;
    v.width = 177; v.height = 167;
    v.data.assign(size_t(v.width) * size_t(v.height) * 4, 0);
    for (size_t i = 3; i < v.data.size(); i += 4) v.data[i] = 255;
    const int n = (opts_.flags & 4) ? 50 : 100;
    for (int k = 0; k < n; ++k) {
        const VideoStar& s = video_stars_[size_t(k)];
        if (s.x < 0 || s.x >= v.width || s.y < 0 || s.y >= v.height) continue;
        const formats::Rgb c = pal_color(s.color);
        uint8_t* p = &v.data[(size_t(s.y) * size_t(v.width) + size_t(s.x)) * 4];
        p[0] = c.r; p[1] = c.g; p[2] = c.b;
    }
    formats::Rgba ship;
    ship.width = 176; ship.height = 166;
    ship.data.resize(size_t(ship.width) * size_t(ship.height) * 4);
    for (int y = 0; y < ship.height; ++y)
        std::copy_n(&v.data[size_t(y) * size_t(v.width) * 4], size_t(ship.width) * 4, &ship.data[size_t(y) * size_t(ship.width) * 4]);
    render::Camera cam;
    cam.width = 176; cam.height = 166; cam.fov_deg = 90;
    cam.pos = video_cam_; cam.rot = video_rot_;
    const std::string id = lower_name(video_ship_->def.id);
    render::SceneModel mdl;
    mdl.mesh = &video_ship_->model;
    mdl.tex = preview_textures(id);
    render::render_scene(ship, cam, {mdl});
    for (int y = 0; y < ship.height; ++y)
        std::copy_n(&ship.data[size_t(y) * size_t(ship.width) * 4], size_t(ship.width) * 4, &v.data[size_t(y) * size_t(v.width) * 4]);
    blit_rgba(img, &v, 0, 0, v.width, v.height, 50, 100);
}

// scenarios of the network lobby (0x4582f0): all SCRIPTS/*.ndf; name and text from the string table of the scenario (no. 0/1, e.g. N04GE.SDB
// "Angriff"), if it is missing, from the NDF (N05X "Galactic War", original picture 2026-12-11)
std::vector<NetScenario> Engine::net_scenarios() {
    std::vector<NetScenario> out;
    for (const auto& [rel, path] : files_) {
        if (rel.rfind("scripts/", 0) != 0 || rel.size() < 12 || rel.compare(rel.size() - 4, 4, ".ndf") != 0) continue;
        std::string file = rel.substr(8, rel.size() - 12);
        for (char& c : file) c = char(std::toupper(static_cast<unsigned char>(c)));
        const auto raw = read_rel(rel);
        NetScenario sc = parse_ndf(file, std::string(raw.begin(), raw.end()));
        if (files_.count("strings/" + lower_(file) + language_sdb_suffix(language_) + ".sdb")) {
            const auto& db = strings(lower_(file));
            if (!db.get(0).empty()) sc.name = db.get(0);
            if (!db.get(1).empty()) sc.text = db.get(1);
        }
        out.push_back(std::move(sc));
    }
    return out;
}

void Engine::net_lobby_tick() {
    if (menu_->current() != 6) return;
    if (const int req = menu_->take_net_lobby_request()) {
        std::optional<net::Endpoint> extra;
        if (!opts_.net_address.empty())
            if (const auto ip = net::resolve_ipv4(opts_.net_address)) extra = net::Endpoint{*ip, uint16_t(opts_.net_port)};
        NetLobby::Env env{[this](int id) { return strings("sfa_").get(size_t(id)); }, [this](const std::string& n) { return ship_class_name(n); }};
        net_game_.end();   // a previous net game is over
        net_lobby_.begin(req == 2, net_scenarios(), std::move(env), uint16_t(opts_.net_port), extra, opts_.callsign);
        log_line(req == 2 ? "network: searching for games (port " + std::to_string(opts_.net_port) + ")" : "network: create game");
    }
    if (menu_->net_state() != 2 || net_game_.active()) return;   // after START the connection belongs to the net game
    net_lobby_.poll(now_);
    for (const auto& c : net_lobby_.take_chat()) {   // 0x45d080/0x45d0e0 → 0x40b6b0: message window "call sign: text", medium "empty"
        log_line("Chat " + c.from + ": " + c.text);
        say_message(nullptr, c.from, c.text, "empty");
    }
    if (net_lobby_.take_callsign_changed()) { opts_.callsign = net_lobby_.callsign(); cfg_update("callsign = " + opts_.callsign + "\n"); }   // 0x45be08
    if (net_lobby_.result() == NetLobby::Result::Start) {
        const std::string script = net_lobby_.scenario() ? net_lobby_.scenario()->script : std::string();
        log_line("networkStartgame " + script);
        // stage 3: connections stay open, slots = player list of the lobby
        net_died_ = {}; net_part_lost_ = {}; net_silent_ = {};
        net_game_.begin(net_lobby_.roster(), net_lobby_.my_slot(), [this](const std::string& l) { net_lobby_.send_game(l); });
        log_line("net game: slot " + std::to_string(net_game_.me()) + " of " + std::to_string(net_game_.slots().size()));
        menu_->net_lobby_done(true, script, 0);
    } else if (net_lobby_.result() == NetLobby::Result::Back) {
        log_line("Scrubbing game...");
        const int msg = net_lobby_.back_message();
        net_lobby_.end();
        menu_->net_lobby_done(false, {}, msg);
    }
}

void Engine::menu_tick() {
    if (joy_calib_.step) { joy_calib_poll(); return; }   // 0x46b480 blocks the menu loop
    options_page_track();
    apply_display_language();
    menu_->slider_poll(mx_, my_, menu_mouse_down_, now_);   // poll the slider per frame (0x46bd40 → 0x50ca90)
    menu_->cm_poll(mx_, my_, menu_mouse_down_, now_);       // menu 19: scroll bars of the three lists (0x4487d0)
    menu_->list_poll(mx_, my_, menu_mouse_down_, now_);     // menus 2, 3, 11: scroll bar of the list (0x448950 / 0x448d30 / 0x44aa40)
    if (menu_->current() == kItemsMenu) item_preview_frame();
    if (menu_->current() == 13) video_preview_frame();       // 0x46c870 → 0x467120
    if (menu_->intro_wanted() && !dialog_.active) {   // init 0x449fc0: if the film exists (0x444610), say_message("", "", "G00KI002") plays it full screen
        if (!movie_files("G00KI002").path.empty()) {
            // 0x44a025–0x44a063: dialog system off (0x40c2f0) → switch on for the film (0x40c2b0(1)), off again afterwards (0x40c2b0(0), empties the queue)
            history_ = 0;   // 0x449fdf: 0x40abc0(0) sets the history [0x5d8e6c] to 0 and does not restore it (scripts set it anew, CONTROL.int op_history)
            const bool was = dialogs_enabled_;
            dialogs_enabled_ = true;
            menu_->intro_begin();
            window_created();  // 0x44a002 → 0x543d00
            intro_fb_ = fb_;   // 0x449fe4–0x44a020: film in a window of its own 0x5c4f48 (0x543d00, 640 x 480) over the menu picture
            say_message(nullptr, "", "", "G00KI002");
            if (!was) { dialogs_enabled_ = false; msg_queue_.clear(); }
        }
    } else if (menu_->intro_active() && !dialog_.active) {
        menu_->intro_end();
        if (intro_fb_.size() == fb_.size()) fb_ = intro_fb_;   // 0x44a079: window removed (0x543320), the menu picture below is visible again (original under Wine 2026-11-17)
        intro_fb_.clear();
    }
    if (menu_->credits_active()) {
        if (!credits_loaded_) load_credits();
        if (credits_t0_ == 0) { credits_t0_ = now_ ? now_ : 1; credits_screen_ = {}; }
        if (credits_finished()) menu_->end_credits();
        else credits_frame(menu_->credits_abort());
    } else { credits_t0_ = 0; credits_end_ = 0; }
    menu_sync_list();
    if (menu_->notice_seq() != notice_seen_) { notice_seen_ = menu_->notice_seq(); notice_since_ = now_; }
    net_lobby_tick();
    menu_->step(-1);                              // handlers run in every pass of the loop (e.g. menu 10: result 4)
    if (!menu_->running()) finish_menu();
}

// 0x44ccd0: only with AUDIO ON (0x46e1a0(0x1000)) and a free slot; then entry rand() % count, slot occupied until the end of the sound (callback 0x44cca0)
void Engine::ui_beep(int kind, bool audio_on) {
    static const char* const kBeepC[12] = {"beepc1", "beepc2", "beepc3", "beepc3b", "beepc4", "beepc5", "beepc6", "beepc7", "beepc8", "beepc8b", "beepc9", "beepc10"};   // 0x5c52b8
    static const char* const kBeepEr[8] = {"beeper1", "beeper1b", "beeper2", "beeper2b", "beeper3", "beeper4", "beeper5", "beeper5b"};                       // 0x5c52e8
    const int slot = kind == 2 ? 1 : 0;
    if (!audio_on || now_ < beep_busy_[slot]) return;
    const int r = crt_rand();
    const std::string name = kind == 0 ? kBeepC[r % 12] : kind == 1 ? kBeepEr[r % 8] : "beepre" + std::to_string(r % 16 + 1);   // 0x5c5308: beepre1..16
    if (!play_sound(name)) return;
    const auto it = sound_cache_.find(name);
    const formats::Pcm& p = *it->second;
    beep_busy_[slot] = now_ + uint32_t(uint64_t(p.samples.size() / size_t(std::max(1, p.channels))) * 1000u / uint32_t(std::max(1, p.rate)));
}

// button widgets (0x55b0a0): when the picture of a button changes to "pressed" ([+0x34]) or "normal" ([+0x30]), they call the defaults from 0x545830
// (program start 0x444947: 0x446800 / 0x446810 → beepc, locked button 0x446820 → beeper). Measured under Wine/gdb (2026-11-17):
// button: beepc on press and on release, locked (0x545580: +0x68 = 0x446820, +0x6c = 0) only beeper on press (gdb 2026-12-23 in the
// battle editor, plus MISSIONS and LOAD: return address 0x55b0e2 or 0x55b101); the release comes before the callback of the button.
// switches: on → sound on press, off → on release, then the sound of the callback (VIDEO 0x46ca14, AUDIO 0x46bf9d/0x46c122 after toggling);
// difficulty: new line on press, old one on release, then callback 0x46c857.
std::optional<Engine::MenuButton> Engine::menu_button_at(int x, int y) const {
    const MainMenu& m = *menu_;
    auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
    if (m.has_confirm() && in(kConfirmButton)) return MenuButton{kConfirmButton, true};
    const int page = m.current();
    if (((page == 2 || page == 11) && !m.list().empty()) || (page == 3 && m.confirm_mode() == 1))
        if (in(MainMenu::kLoadButton)) return MenuButton{MainMenu::kLoadButton, true};
    if (const DisplayOption* o = m.display_option())
        for (int i = 0, n = int(o->choices.size()); i < n; ++i)
            if (in(display_choice_rect(i, n))) return MenuButton{display_choice_rect(i, n), true};
    if (page == 19)
        for (int id = 1; id <= 6; ++id)
            if (m.cm_button_visible(id) && in(MainMenu::kCmButton[id - 1])) return MenuButton{MainMenu::kCmButton[id - 1], m.cm_button_active(id)};
    if (page == 6) {
        for (int id : {0, 1, 2, 3, 4, 7, 8})
            if (m.net_button_visible(id) && in(MainMenu::net_button_rect(id))) return MenuButton{MainMenu::net_button_rect(id), true};
        if (m.net_state() == 2)
            for (int id = 9; id <= 21; ++id)
                if (const MenuRect r{259, NetLobby::button_y(id), 150, 20}; net_lobby_.button_visible(id) && in(r)) return MenuButton{r, true};
    }
    if (page == 16) {
        if (in(MainMenu::kKeyPrevious)) return MenuButton{MainMenu::kKeyPrevious, true};
        if (in(MainMenu::kKeyDefault)) return MenuButton{MainMenu::kKeyDefault, true};
        return std::nullopt;
    }
    if (const int s = m.slot_at(x, y); s >= 0) return MenuButton{button_rect(s), m.enabled(button_set(m.set())[size_t(s)])};
    return std::nullopt;
}

void Engine::menu_beep(int x, int y, bool down, bool after_click) {
    const bool audio = (opts_.flags & 0x1000) != 0;
    BeepPress& b = beep_press_;
    if (down) {
        b = BeepPress{};
        b.audio = audio;
        if (const auto mb = menu_button_at(x, y)) {
            if (mb->enabled) { b.kind = 1; b.rect = mb->rect; }
            ui_beep(mb->enabled ? 0 : 1, audio);
        } else if (const int t = menu_->toggle_at(x, y); t >= 0) {
            b.kind = 2; b.index = t; b.before = menu_->toggle_on(t);
            if (!b.before) ui_beep(0, audio);
        } else if (const int r = menu_->radio_at(x, y); r >= 0) {
            b.kind = 3; b.index = r; b.before = menu_->difficulty() != r;
            if (b.before) ui_beep(0, audio);
        }
        return;
    }
    if (!after_click && b.kind == 1 && x >= b.rect.x && x < b.rect.x + b.rect.w && y >= b.rect.y && y < b.rect.y + b.rect.h) ui_beep(0, audio);
    if (!after_click && b.kind == 2) { if (b.before) ui_beep(0, b.audio); ui_beep(0, audio); }
    if (!after_click && b.kind == 3) { if (b.before) ui_beep(0, audio); ui_beep(0, audio); }
    if (after_click) b = BeepPress{};
}

void Engine::menu_click(int x, int y) {
    if (menu_->has_confirm()) {
        const MenuRect c = kConfirmButton;
        if (x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h) { menu_->confirm(); if (!menu_->running()) finish_menu(); return; }
    }
    if (menu_->current() == 2 || menu_->current() == 11) {
        const MenuRect b = MainMenu::kLoadButton;
        if (!menu_->list().empty() && x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) { menu_->list_load(); if (!menu_->running()) finish_menu(); return; }
        if (x >= 50 && x < 50 + 178 && y >= 99 && y < 99 + 254) menu_->list_select(menu_->list_first() + (y - 99) / (font_height(101) + 1));
    }
    if (const DisplayOption* o = menu_->display_option()) {
        auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
        for (int i = 0, n = int(o->choices.size()); i < n; ++i)
            if (in(display_choice_rect(i, n))) { menu_->display_choose(i); return; }
        if (in(kDisplayList)) { menu_->list_select(menu_->list_first() + (y - kDisplayList.y) / kDisplayRow); return; }
    }
    if (menu_->current() == kItemsMenu) {
        auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
        if (in(kNetList)) { menu_->list_select(menu_->list_first() + (y - kNetList.y) / kDisplayRow); return; }
        if (in(kItemChoices)) { menu_->item_choose(menu_->item_first() + (y - kItemChoices.y) / kDisplayRow); return; }
    }
    if (menu_->current() == 19) {   // buttons 1–6 (dispatcher 0x447c70), then the three lists (callbacks 0x448600 / 0x4486b0 / 0x448760)
        auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
        for (int id = 1; id <= 6; ++id)
            if (menu_->cm_button_visible(id) && in(MainMenu::kCmButton[id - 1])) {
                menu_->cm_button(id);
                if (!menu_->running()) finish_menu();
                return;
            }
        for (int i = 0; i < 3; ++i)
            if (in(MainMenu::kCmList[i])) {
                menu_->cm_click(i, menu_->cm_list(i).first + (y - MainMenu::kCmList[i].y) / (font_height(100) + 1));
                return;
            }
    }
    if (menu_->current() == 6) {   // network page: buttons of the substate (dispatcher 0x45b7e0)
        auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
        for (int id : {0, 1, 2, 3, 4, 7, 8})
            if (menu_->net_button_visible(id) && in(MainMenu::net_button_rect(id))) { menu_->net_button(id); net_options_write(); net_lobby_tick(); return; }
        if (menu_->net_state() == 2) {   // lobby: buttons 9–21 (150 x 20 at x 259, 0x4573b0), lists 0x4474d0 or 0x45de00
            for (int id = 9; id <= 21; ++id)
                if (net_lobby_.button_visible(id) && in({259, NetLobby::button_y(id), 150, 20})) { net_lobby_.button(id); net_lobby_tick(); return; }
            const int st = net_lobby_.state();
            if (st == 4 || st == 6) {
                for (int l = 0; l < 2; ++l)
                    if (in(kNetTeamList[l])) net_lobby_.select(l, (y - kNetTeamList[l].y) / (font_height(100) + 1));
            } else if (in(kNetList)) net_lobby_.select(0, (y - kNetList.y) / (font_height(101) + 1));
        }
    }
    if (menu_->current() == 16) {
        auto in = [&](const MenuRect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
        if (menu_->key_waiting()) return;
        if (in(MainMenu::kKeyPrevious)) {   // callback 0x46ce20 (ECX 0x64): PREVIOUS restores the state on entering, then back (0x449630)
            if (keys_before_) bindings_ = *keys_before_;
            menu_->step(0x1b);
            return;
        }
        if (in(MainMenu::kKeyDefault)) { bindings_.set_defaults(); save_keys(); return; }   // ECX 0x63: all assignments to the default
        const int n = menu_->key_count(), rows = (n + 1) / 2;
        if (x >= 0x3a && x < 0x21a && y >= 102) {   // 0x46d900: column from steps of 240 pixels, line (y − 102) / 11
            const int col = (x - 0x3a) / 240, row = (y - 102) / 11, i = col * rows + row;
            if (row < rows && i < n) { menu_->key_select(i); menu_->key_wait(true); }
        }
        return;
    }
    if (menu_->current() == 3) {
        const MenuRect b = MainMenu::kLoadButton;
        if (menu_->confirm_mode() == 1 && x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) { ui_beep(2, (opts_.flags & 0x1000) != 0); menu_->confirm_overwrite(); finish_save(); return; }   // 0x4493d0 → 0x44cd80
        // a click only selects the line (original under Wine 2026-11-17: neither one click nor two clicks 0.5 s apart open the input);
        // Enter starts the input through 0x448fd3 → 0x449090. When the list itself calls 0x449090 (4th callback from 0x448bd0) is open.
        if (x >= 50 && x < 50 + 178 && y >= 99 && y < 99 + 254 && menu_->confirm_mode() == 0) {
            const int i = menu_->list_first() + (y - 99) / (font_height(101) + 1);
            if (i < int(menu_->list().size())) menu_->list_select(i);
        }
    }
    const int slot = menu_->slot_at(x, y);
    if (slot < 0) return;
    const std::string msg = menu_->click(button_set(menu_->set())[size_t(slot)]);
    if (!msg.empty()) log_line(msg);
    if (!menu_->running()) finish_menu();
}

void Engine::draw_menu(formats::Rgba& img) const {
    const MainMenu& m = *menu_;
    if (m.current() == 9 && m.credits_active()) { draw_credits(img); return; }
    if (m.current() == 16) { draw_key_page(img); return; }
    const MenuInfo& mi = menu_info(m.current());
    auto caption = [&](int menu, int id) { return menu >= kDisplayMenu ? KeyBindings::to_font_bytes(port_text(menu == kItemsMenu ? PortText::ItemsPage : menu == kKeysMenu ? PortText::KeysPage : PortText::DisplayPage, port_language())) : const_cast<Engine*>(this)->strings("sfa_").get(size_t(id)); };
    auto fill = [&](int x0, int y0, int w, int h, formats::Rgb c, int alpha) {
        for (int y = std::max(0, y0); y < std::min(480, y0 + h); ++y)
            for (int x = std::max(0, x0); x < std::min(640, x0 + w); ++x) {
                uint8_t* p = &img.data[(size_t(y) * 640 + size_t(x)) * 4];
                p[0] = uint8_t((p[0] * (255 - alpha) + c.r * alpha) / 255);
                p[1] = uint8_t((p[1] * (255 - alpha) + c.g * alpha) / 255);
                p[2] = uint8_t((p[2] * (255 - alpha) + c.b * alpha) / 255);
            }
    };
    // background picture of the menu (or rectangle) at (0x2b, 0x5e)
    // network lobby: background per substate (0x446f20 in the inits): 2 net_pro, 3 net_sel, 4/6 net_team, 5 net_ship, 7 net_wait
    const char* bg_name = mi.bg;
    if (m.current() == 6 && m.net_state() == 2) {
        static const char* const kLobbyBg[8] = {"net_pro.gfx", "net_pro.gfx", "net_pro.gfx", "net_sel.gfx", "net_team.gfx", "net_ship.gfx", "net_team.gfx", "net_wait.gfx"};
        bg_name = kLobbyBg[std::clamp(net_lobby_.state(), 0, 7)];
    }
    if (bg_name) {
        if (const formats::Rgba* bg = gfx_remapped(bg_name, false, false))   // 0x44b3d5 → 0x446f20: loaded raw, indices in the menu palette
            for (int y = 0; y < bg->height; ++y)
                for (int x = 0; x < bg->width; ++x) {
                    const int px = kMenuBackground.x + x, py = kMenuBackground.y + y;
                    if (px < 0 || px >= 640 || py < 0 || py >= 480) continue;
                    const uint8_t* sp = &bg->data[(size_t(y) * size_t(bg->width) + size_t(x)) * 4];
                    uint8_t* dp = &img.data[(size_t(py) * 640 + size_t(px)) * 4];
                    dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
                }
        note_image(img, bg_name, nullptr, kMenuBackground.x, kMenuBackground.y, kMenuBackground.w, kMenuBackground.h, {kMenuBackground.x, kMenuBackground.y, kMenuBackground.w, kMenuBackground.h});
    } else if (m.current() >= kDisplayMenu) {   // the alternative display draws the frame around list and control panel
        fill(kMenuBackground.x, kMenuBackground.y, kMenuBackground.w, kMenuBackground.h, {0, 0, 0}, 255);
        note_image(img, m.current() == kItemsMenu ? "items_page" : m.current() == kKeysMenu ? "keys_page" : "display_page", nullptr, kMenuBackground.x, kMenuBackground.y, kMenuBackground.w, kMenuBackground.h, {kMenuBackground.x, kMenuBackground.y, kMenuBackground.w, kMenuBackground.h});
    } else {
        fill(kMenuBackground.x, kMenuBackground.y, kMenuBackground.w, kMenuBackground.h, {0, 24, 24}, 255);
    }
    if (!font_loaded_) return;
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    if (menu_flc_page_ != m.current()) { flc_clocks_.clear(); menu_flc_page_ = m.current(); }   // page rebuilt: widget clocks anew (0x4121d0)
    auto blit_anim = [&](const char* name, int x0, int y0) {
        blit_widget(img, name, 640, 480, x0, y0);   // widget 0x50aff0: its own clock (0x412510), colours converted
    };
    // text field like FUN_005447a0: x, y, width, alignment (0 left, 1 right, 2 centred) with the font font
    // text line like FUN_00544130: without flag 0x2000000 the text image is copied opaquely (0x54e150 instead of 0x54e180), so a black
    // rectangle of text width × font height. If the text is wider than the field, the original cuts the text image to the field width:
    // alignment 0 keeps the beginning, 1 the end, 2 the middle (0x5441e9–0x544245); if narrower, the line is indented according to the alignment.
    // Proven with gdb (2026-11-16): list lines flag 0x4b/0x7e, VIDEO "Difficulty" and value displays flag 0x59 (opaque).
    auto text_line = [&](int font, int x, int y, int w, int align, const std::string& txt, formats::Rgb c, bool opaque) {
        const int tw = text_width(font, txt);
        if (!opaque) { draw_text(img, font, x + align_offset(w, tw, align), y, txt, c); return; }
        const int th = font_height(font);
        const int cw = std::min(tw, w);
        const int src = tw <= w ? 0 : align == 1 ? tw - w : align == 2 ? (tw - w) / 2 : 0;   // cut-off beginning in the text image
        const int dx = tw >= w ? x : align == 1 ? x + w - tw : align == 2 ? x + (w - tw) / 2 : x;
        std::vector<uint8_t> keep(size_t(th) * 640 * 4);   // save the lines; outside the window dx..dx+cw the background stays
        for (int yy = 0; yy < th; ++yy)
            std::copy_n(img.data.begin() + long(size_t(y + yy) * 640 * 4), 640 * 4, keep.begin() + long(size_t(yy) * 640 * 4));
        fill(dx, y, cw, th, formats::Rgb{0, 0, 0}, 255);
        draw_text(img, font, dx - src, y, txt, c);
        for (int yy = 0; yy < th; ++yy)
            for (int xx = 0; xx < 640; ++xx)
                if (xx < dx || xx >= dx + cw)
                    std::copy_n(keep.begin() + long((size_t(yy) * 640 + size_t(xx)) * 4), 4, img.data.begin() + long((size_t(y + yy) * 640 + size_t(xx)) * 4));
    };
    auto text_box = [&](int font, int x, int y, int w, int align, const std::string& txt, formats::Rgb c, bool shrink = true, bool opaque = false) {
        // FUN_00544560: if automatic shrinking is on (flag 0x60b8cc, default), the font is reduced step by step down to 100
        // (limit 0x6072f0) until the text fits into one line; otherwise or below that it is wrapped (FUN_00544340).
        // If the text then fits into one line, it moves down by half the height difference (0x544635: y += (old height − new height) / 2);
        // if it does not fit even in the smallest font, the initial font with wrapping applies again (0x54460d). Line step = font height + 0
        // (0x544666–0x54467d, extra spacing 0 from 0x5446de).
        auto lines_for = [&](int f) { return wrap_text(txt, w, [&](const std::string& t) { return text_width(f, t); }); };
        const int font0 = font;
        auto lines = lines_for(font);
        while (shrink && lines.size() != 1 && font > 100) lines = lines_for(--font);
        int ly = y;
        if (lines.size() == 1) ly += (font_height(font0) - font_height(font)) / 2;
        else if (font != font0) lines = lines_for(font = font0);
        for (const auto& line : lines) {
            text_line(font, x, ly, w, align, line, c, opaque);
            ly += font_height(font);
        }
    };
    // list line (routine 0x50dea0, single line → 0x544130): colour = palette index from the flags, normal [list+0x4c] = table 0 at
    // RGB555 0x7fff (white, byte 0x6336cf), selected [list+0x50] = table 0 at 0x7c00 (red, byte 0x6332d0), set in 0x44d510 through
    // 0x50da10 (0x44d685–0x44d6a1). Flags without 0x2000000: opaque (see text_line). No selection bar (original picture, gdb run 2026-11-16:
    // flags 0x4b/0x7e, x 50, y 99).
    auto list_row = [&](int x, int y, int w, const std::string& txt, bool selected) {
        text_line(101, x, y, w, 0, txt, pal_color(selected ? hud_index(31, 0, 0) : hud_index(31, 31, 31)), true);
    };
    // button images like FUN_0044b0c0: fill colour from the palette table (index through RGB555), rounded corners (FUN_00446f80): the four corner pixels
    // become index 0 (transparent when copied, 0x567ac5), their two neighbours each table 1 at level 0x40 (0x633710 = 0x6336d0 + 0x40).
    // image A light (5, 24, 5), B dark (3, 16, 3); locked C = rounded B, every pixel through table 1 at level 0x40 (0x44b175–0x44b1a4).
    const int bright = hud_index(5, 24, 5), dark = hud_index(3, 16, 3);
    auto button = [&](const MenuRect& r, int idx, bool disabled) { draw_round_button(img, r, idx, disabled); };
    // button with label through 0x446ed0 → 0x446d90 (switches 0x46af50, difficulty 0x46c307 ff., LOAD 0x448b..): fill the image, round the corners,
    // text black into the image (edge pixels blended with the button colour)
    auto label_button = [&](const MenuRect& r, int idx, int font, const std::string& txt, bool opaque = false) {
        draw_round_button(img, r, idx, false, opaque);
        draw_label(img, font, r, txt, formats::Rgb{0, 0, 0});
    };
    // common setup of all menus (FUN_0044c300): title of the right column (SDB 0xe3, green, font 104, field x 458, y 62, width 124,
    // centred) and the widgets mainicon.flc (24x24 at 52/60) and mainnern.flc (141x52 at 450/369)
    text_box(104, 458, 62, 124, 2, sdb.get(0xe3), hud_rgb(6, 31, 6));
    blit_anim("mainicon.flc", 52, 60);
    blit_anim("mainnern.flc", 450, 369);
    // colours (FUN_005424f0: r, g, b as fractions of 31 → table 0): title (0.36 / 1 / 1), red (1 / 0 / 0), blue (0.22 / 0.22 / 1) // 0.22 · 31 = 6.82 → 6: 0x596b58 (_ftol) truncates (rounding control 0x0C)
    const formats::Rgb cyan = hud_rgb(11, 31, 31), red = hud_rgb(31, 0, 0), blue = hud_rgb(6, 6, 31);
    // title (FUN_0044b370 and 0x447070): font 104, field x 81, y 62, width 318, centred
    text_box(104, 81, 62, 318, 2, caption(m.current(), mi.title_str), cyan);
    if (m.current() == 0) {   // main menu (FUN_00447070)
        const std::string ver = std::string("MMX(tm) ") + sdb.get(0x100) + " v1.15";   // "%s%s v%s", prefix depending on the MMX flag 0x5d12bc
        text_box(101, 53, 106, 351, 1, ver, red);
        text_box(104, 42, 369, 367, 2, sdb.get(0xe5), red);
        text_box(104, 48, 408, 195, 0, sdb.get(0xf3), blue);
        text_box(104, 43, 408, 362, 1, sdb.get(0x105), blue);
        blit_anim("biglogo.flc", 118, 167);   // Widget "bigLogo.flc", 218 x 174
    }
    if (m.has_confirm()) {   // query menus (FUN_0044a110 / 0x44a3d0 / 0x44a650): menus 8 and 18 font 103 red, menu 12 font 102 green (colours from 0x5424f0), id at the bottom at (43, 408)
        if (m.current() == 12) {   // two lines: y = 200 − font height and y = 202 (0x44a512–0x44a566); shrinking stays on (0x44a3d0 does not call 0x5485c0)
            text_box(102, 48, 200 - font_height(102), 362, 2, sdb.get(0x10d), hud_rgb(0, 31, 0));
            text_box(102, 48, 202, 362, 2, sdb.get(0x10e), hud_rgb(0, 31, 0));
        } else {   // menus 8/18: shrinking off around the text (0x5485c0(0) at 0x44a25d / 0x44a79d, on again afterwards)
            text_box(103, 50, 194, 353, 2, sdb.get(0x10c), red, false);
        }
        blit_anim(m.current() == 12 ? "glinl001.flc" : "linel001.flc", 46, 317);   // 90 x 38 each
        blit_anim(m.current() == 12 ? "glinr001.flc" : "liner001.flc", 317, 317);
        text_box(104, 43, 408, 362, 1, sdb.get(m.current() == 8 ? 0x104 : m.current() == 12 ? 0x108 : 0x10b), blue);   // font 0x68 (0x44a29b / 0x44a577 / 0x44a7db)
        // CONFIRM (0x545850: x 0x8f, y 0x140, 0xa7 x 0x20): two full areas without rounding from table 0, A = [0x6332d0] red (31, 0, 0) or
        // [0x62bab0] green (0, 31, 0) for menu 12, B = [0x62fed0] (18, 0, 0) or [0x62b910] (0, 18, 0) (0x44a188–0x44a1d4, 0x44a44b/0x44a46b).
        // original picture t09: B in the normal state. Text SDB 0x101, font 0x68, colour (0, 0, 0), blended into the button image (widget 0x546210).
        // pressed image A (menu_pressed, 0x55a67d).
        const MenuRect c = kConfirmButton;
        const bool down = menu_pressed(c);
        fill(c.x, c.y, c.w, c.h, pal_color(m.current() == 12 ? hud_index(0, down ? 31 : 18, 0) : hud_index(down ? 31 : 18, 0, 0)), 255);
        draw_label(img, 104, c, sdb.get(0x101), formats::Rgb{0, 0, 0});
    }
    // sliders (0x46e4e0, callers VIDEO 0x46c4b0/0x46c4f7, AUDIO 0x46bacc/0x46bb08, CONTROLS 0x46adee): label font 101 centred at (x, y − 12, 152 x 23),
    // colour [0x62d3cf] = table 0 + RGB555 (7, 7, 31); track (x, y, 152 x 23), arrows normal op_ldn at x − 8 and op_rdn at x + 152 (first picture in 0x50c4d0 = pressed: op_lup/op_rup; the original shows blue = op_ldn), handle opthmbdn 9 x 23.
    // handle position x + value · (152 − 9) / 99 (value 0..99, derived; gamma 1.00 and info 5.0 s thus sit in the middle as in the original).
    const formats::Rgb opt_label = hud_rgb(6, 6, 31);
    auto opt_slider = [&](const MenuRect& r, const std::string& label, int j) {
        const int value = m.slider_pos(j), zone = m.slider_zone(j);
        const auto part = [&](const char* name, int z, const formats::Rgba* pic, int w, int x) { blit_part(img, std::string(name) + (zone == z ? "+" : ""), pic, 0, 0, w, r.h, x, r.y); };
        text_box(101, r.x, r.y - 12, r.w, 2, label, opt_label);
        note_image(img, "slider#track", nullptr, r.x, r.y, r.w, r.h, {r.x, r.y, r.w, r.h});   // alternative display: replaces opt_fill or the track in the background picture
        part("slider#left", 1, gfx_remapped("op_ldn", true), 8, r.x - 8);
        part("slider#right", 2, gfx_remapped("op_rdn", true), 8, r.x + r.w);
        part("slider#thumb", 5, gfx_remapped("opthmbdn", true), 9, r.x + value * (r.w - 9) / 99);
    };
    if (m.current() == 13) {   // page VIDEO (init 0x46c1a0)
        draw_video_preview(img);
        // switches and radio buttons: on = image A (5, 24, 5), off = image B (3, 16, 3), text black (button images 0x44b0c0; original screenshot: lines switched off are dark green)
        const formats::Rgb green = hud_rgb(0, 31, 0);   // [0x62bab0] = table 0 + RGB555 (0, 31, 0)
        for (int i = 0; i < 6; ++i) {   // switches (0x46af50): text at (240, 100 + 24 i), 166 x 20, font 101; labels SDB 0xc2 0xc5 0xe2 0xc7 0xe1 0x247
            static const int ids[6] = {0xc2, 0xc5, 0xe2, 0xc7, 0xe1, 0x247};
            const MenuRect r = video_toggle_rect(i);
            label_button(r, menu_->toggle_on(i) ? bright : dark, 101, sdb.get(size_t(ids[i])));
        }
        text_box(102, 51, 284, 172, 2, sdb.get(0x206), green, true, true);   // heading "Difficulty" (y 0x11c, width 0xac, centred, opaque: flag 0x59)
        for (int i = 0; i < 3; ++i) {   // radio buttons novice, cadet, graduate (SDB 0x207–0x209)
            const MenuRect r{51, 284 + font_height(102) + 18 * i, 172, 14};
            label_button(r, (opts_.flags & kDifficultyFlags[i]) != 0 ? bright : dark, 101, sdb.get(size_t(0x207 + i)), true);   // flag 5 without 0x20 (0x46c2c2): opaque
        }
        for (int j = 0; j < 2; ++j) {   // callback 0x46c630 / 0x46c720 ≠ 0 → 0x46e4e0 registers 0x46e5e0 as track routine (0x46e58f): opt_fill.gfx opaque (0x54e150)
            const MenuRect r = video_slider_rect(j);
            blit_rgba(img, gfx_remapped("opt_fill", false), 0, 0, r.w, r.h, r.x, r.y);   // loaded through 0x406960 (0x46e60b): table 0
            opt_slider(r, sdb.get(j == 0 ? 0xce : 0xcf), j);
        }
        // value displays 0x46c630 (gamma) and 0x46c720 (info display): both are always there, font 100, left aligned, colour [0x62bab0];
        // gamma at (235, 370), info at (235, 372 + font height) — height through the font pointer [0x5d1128], set in 0x550840
        char b[96];
        std::snprintf(b, sizeof b, "%s %3.2f.", sdb.get(0x24e).c_str(), opts_.gamma);
        text_box(100, 235, 370, 172, 0, b, green, false, true);   // opaque: flag 0x59 (gdb)
        std::snprintf(b, sizeof b, "%s %1.1f %s.", sdb.get(0xcb).c_str(), opts_.info_seconds, sdb.get(0xcd).c_str());
        text_box(100, 235, 372 + font_height(100), 172, 0, b, green, false, true);
    }
    auto display_bar = [&](const MenuRect& l, const MainMenu::ListBar& bar, int first, int max) {   // scroll bar as in the load menus
        const formats::Rgba* sb = gfx_remapped("mainbtns", false);
        if (!sb) return;
        const int x = l.x + l.w + 3;
        blit_part(img, bar.pressed == 1 ? "mainbtns.gfx#up+" : "mainbtns.gfx#up", sb, 0, bar.pressed == 1 ? 0 : 17, 14, 17, x, l.y);
        blit_part(img, bar.pressed == 2 ? "mainbtns.gfx#down+" : "mainbtns.gfx#down", sb, 14, bar.pressed == 2 ? 0 : 17, 14, 17, x, l.y + l.h - 17);
        blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, x, l.y + 20 + (max > 0 ? (l.h - 54) * first / max : 0));
    };
    if (m.current() == kItemsMenu) {   // port addition: ships on the left, models on the right; the alternative display draws the preview
        const int off = (kDisplayRow - font_height(101)) / 2;
        auto row = [&](const MenuRect& l, int k, const std::string& t, bool on) { text_line(101, l.x + 4, l.y + k * kDisplayRow + off, l.w - 6, 0, t, on ? red : hud_rgb(31, 31, 31), false); };
        for (int k = 0; k < m.list_rows() && m.list_first() + k < int(m.list().size()); ++k)
            row(kNetList, k, m.list()[size_t(m.list_first() + k)].name, m.list_first() + k == m.list_selected());
        display_bar(kNetList, m.list_bar(), m.list_first(), int(m.list().size()) - m.list_rows());
        if (const DisplayItem* it = m.display_item()) {
            for (int k = 0; k < m.item_rows() && m.item_first() + k < int(it->choices.size()); ++k)
                row(kItemChoices, k, KeyBindings::to_font_bytes(it->choices[size_t(m.item_first() + k)]), m.item_first() + k == it->choice);
            display_bar(kItemChoices, m.item_bar(), m.item_first(), int(it->choices.size()) - m.item_rows());
        }
        for (size_t i = 0; i < display_notes_.size() && i < 3; ++i)
            text_line(100, 50, 364 + int(i) * (font_height(100) + 2), 355, 0, KeyBindings::to_font_bytes(display_notes_[i]), hud_rgb(0, 31, 0), false);
    }
    if (m.current() == kKeysMenu) {   // port addition: overview of keys and console commands, only to read
        const MenuRect l = kKeysList;
        for (int k = 0; k < m.list_rows() && m.list_first() + k < int(m.list().size()); ++k) {
            const HelpLine& h = help_lines()[size_t(m.list_first() + k)];
            const int y = l.y + k * kKeysRow + (kKeysRow - font_height(100)) / 2;
            const std::string text = KeyBindings::to_font_bytes(h.text[size_t(port_language())]);
            if (!*h.key) { text_line(100, l.x + 4, y, l.w - 6, 0, text, hud_rgb(0, 31, 0), false); continue; }
            text_line(100, l.x + 4, y, kKeysText - 8, 0, KeyBindings::to_font_bytes(help_key(h, port_language())), hud_rgb(31, 31, 31), false);
            text_line(100, l.x + kKeysText, y, l.w - kKeysText - 2, 0, text, hud_rgb(31, 31, 31), false);
        }
        display_bar(l, m.list_bar(), m.list_first(), int(m.list().size()) - m.list_rows());
    }
    if (m.current() == kDisplayMenu) {   // port addition: the list at the top, below it buttons and slider of the chosen line
        auto text = [&](PortText t) { return KeyBindings::to_font_bytes(port_text(t, port_language())); };
        const MenuRect l = kDisplayList;
        for (int k = 0; k < m.list_rows() && m.list_first() + k < int(m.list().size()); ++k) {
            const int i = m.list_first() + k, y = l.y + k * kDisplayRow + (kDisplayRow - font_height(101)) / 2;
            const DisplayOption& o = display_options_[size_t(i)];
            const formats::Rgb c = i == m.list_selected() ? red : hud_rgb(31, 31, 31);
            std::string value = text(o.choices[size_t(o.choice)]);
            if (o.amount >= 0 && o.choice > 0) value = std::to_string(o.amount) + " %";
            text_line(101, l.x + 6, y, 220, 0, text(o.name), c, false);
            text_line(101, l.x + 226, y, l.w - 232, 1, value, c, false);
        }
        display_bar(l, m.list_bar(), m.list_first(), int(m.list().size()) - m.list_rows());
        if (const DisplayOption* o = m.display_option()) {
            for (int i = 0, n = int(o->choices.size()); i < n; ++i) {
                const MenuRect r = display_choice_rect(i, n);
                label_button(r, i == o->choice || menu_pressed(r) ? bright : dark, 101, text(o->choices[size_t(i)]));
            }
            if (m.display_slider()) {
                const MenuRect r = kDisplaySlider;
                blit_rgba(img, gfx_remapped("opt_fill", false), 0, 0, r.w, r.h, r.x, r.y);
                opt_slider(r, text(PortText::DisplayAmount), 0);
                text_box(101, r.x + r.w + 20, r.y + (r.h - font_height(101)) / 2, 70, 0, std::to_string(o->amount) + " %", hud_rgb(0, 31, 0));
            }
        }
    }
    if (m.current() == 14) {   // page AUDIO (init 0x46ba50)
        blit_anim("opt_sndw.flc", 46, 97);    // 182 x 173
        blit_anim("opt_wave.flc", 239, 196);  // 168 x 74
        static const int ids[4] = {0x245, 0xd2, 0xd3, 0x246};   // AUDIO ON, SPEECH, SUBTITLES, MUSIC AUDIO ON
        for (int i = 0; i < 4; ++i) {   // as VIDEO: on image A, off image B, text black
            const MenuRect r = video_toggle_rect(i);
            label_button(r, menu_->toggle_on(i) ? bright : dark, 101, sdb.get(size_t(ids[i])));
        }
        for (int j = 0; j < 2; ++j) opt_slider(video_slider_rect(j), sdb.get(j == 0 ? 0xd0 : 0xd1), j);   // SOUND/MUSIC VOLUME (0x46bacc/0x46bb08)
    }
    if (m.current() == 15) {   // page CONTROLS (init 0x46acf0)
        blit_anim("opt_inpt.flc", 46, 97);    // 182 x 173
        blit_anim("opt_blnk.flc", 239, 196);  // 168 x 74
        static const int ids[2] = {0xd5, 0xd6};   // USE JOYSTICK, RECALIBRATE
        for (int i = 0; i < 2; ++i) {   // without a joystick both off: image B, text black (original picture t03_steuerung)
            const MenuRect r = video_toggle_rect(i);   // USE JOYSTICK shows [0x5c3e74] (init 0x46aec9, callback 0x46b2fa → 0x55ab70)
            label_button(r, i == 0 && joy_on_ ? bright : dark, 101, sdb.get(size_t(ids[i])));
        }
        const MenuRect r = joy_slider_rect();   // slider SPEED (SDB 0x25b), below it min / value (%3.2f, speed * 10) / max (SDB 0x25c, 0x25d)
        // track fill: 0x46adbd passes ftol(speed · 99) (constant 0x5a6430) as 4th argument to 0x46e4e0; if it is ≠ 0, the
        // callback 0x46e5e0 draws opt_fill.gfx (152 x 23) as the track
        if (int(opts_.joy_speed * 99.0) != 0) blit_rgba(img, gfx_remapped("opt_fill", false), 0, 0, r.w, r.h, r.x, r.y);   // loaded through 0x406960 (0x46e60b): table 0
        opt_slider(r, sdb.get(0x25b), 0);   // 0x46adee
        char b[32];
        std::snprintf(b, sizeof b, "%3.2f", opts_.joy_speed * 10.0);
        const formats::Rgb green = hud_rgb(0, 31, 0);   // [0x62bab0] = table 0 at (0, 31, 0) (0x46adfa, 0x46ae38, value 0x46b0f0); original picture light green
        text_box(100, 247, 182, 156, 0, sdb.get(0x25c), green, false);
        text_box(100, 247, 182, 156, 2, b, green, false);
        text_box(100, 247, 182, 156, 1, sdb.get(0x25d), green, false);
        if (joy_calib_.step) {   // 0x46b4fa ff.: band without a deadline with 0xdd/0xde/0xdf in [0x6332d0]; joy001.flc (32 x 32) follows the stick (0x46b930)
            text_box(101, 43, 388, 367, 2, sdb.get(size_t(0xdc + joy_calib_.step)), hud_rgb(31, 0, 0));
            blit_anim("joy001.flc", joy_calib_.cx, joy_calib_.cy);
        } else if (menu_->notice() != 0 && now_ - notice_since_ < 3000)   // message bar (43, 388, 367 x 36), font 101
            text_box(101, 43, 388, 367, 2, sdb.get(size_t(menu_->notice())), menu_->notice_green() ? green : hud_rgb(31, 0, 0));
    }
    if (m.current() == 4) {   // crew menu (init 0x449790): six lines of name (x 51) and value (x 291), font 102; the values come from external script variables (0x410970)
        struct Row { int label; const char* name_key; const char* score_key; const char* none; int y; int r, g, b; };
        static const Row rows[6] = {
            {0x29c, "captain", "captinScore", "No Captain", 126, 7, 31, 7},
            {0x29d, "scienceofficer", "scienceofficerScore", "No Science Officer", 168, 31, 7, 7},
            {0x29e, "engineer", "engineerScore", "No Engineer", 210, 20, 7, 7},
            {0x29f, "weaponsofficer", "weaponsOfficerScore", "No Weap Officer", 252, 20, 31, 20},
            {0x2a0, "helmsman", "helmsmanScore", "No Helmsman", 294, 31, 7, 31},
            {0x2a1, "commofficer", "commofficerScore", "No Comm Officer", 336, 31, 20, 7},
        };
        auto find_var = [&](const std::string& key) -> const std::pair<const std::string, script::Cell>* {
            auto low = [](std::string t) { for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c))); return t; };
            const std::string k = low(key);
            for (const auto& kv : host_.extvars) if (low(kv.first) == k) return &kv;
            return nullptr;
        };
        for (const Row& r : rows) {
            const formats::Rgb c = hud_rgb(r.r, r.g, r.b);
            std::string left = r.none, right = "Not Found!";
            if (const auto* nm = find_var(r.name_key)) {
                const auto it = host_.extstrings.find(nm->first);
                if (nm->second.t == script::T_DSTR && it != host_.extstrings.end()) left = sdb.get(size_t(r.label)) + " " + it->second;   // "%s %s"
            }
            if (const auto* sc = find_var(r.score_key)) right = std::to_string(int(sc->second.v) & 0xffff) + "%";   // "%d" (value & 0xffff), then "%" appended (0x4499be–0x449a0a)
            text_box(102, 51, r.y, 362, 0, left, c, false);
            text_box(102, 291, r.y, 362, 0, right, c, false);
        }
        text_box(104, 43, 408, 362, 1, sdb.get(0x106), blue);   // id at the bottom right
    }
    if (m.current() == 2 || m.current() == 3 || m.current() == 11) {   // load/save/mission menu (init 0x4489b0 / 0x4493f0 / 0x44ab60, all through 0x448bd0 → 0x44d510): list at (50, 99), 178 x 254, font 101
        const bool save = m.current() == 3;
        const formats::Rgb white = hud_rgb(31, 31, 31);
        if (!save && m.list().empty()) {
            text_box(102, 48, 99, 180, 2, sdb.get(m.current() == 11 ? 0xfd : 0xfa), white);   // "NO GAMES SAVED" / "NO MISSIONS" (font 0x66)
        } else {
            const int lh = font_height(101) + 1;   // line spacing = height + 1 (0x449164)
            for (int r = 0; r < m.list_rows(); ++r) {
                const int i = m.list_first() + r;
                if (i >= int(m.list().size())) break;
                const bool sel = i == m.list_selected();
                const bool edit = m.editing() && i == m.edit_index();
                if (edit) {   // input field 0x449090 → 0x548500 (x 0x32, y 0x63 + line · (height + 1), width 0xb2, font 0x65): text [0x6332d0] =
                              // table 0 at RGB555 (31, 0, 0), background [0x62cad0] = table 0 + 0x1400 = RGB555 (5, 0, 0) (0x44912f–0x44913e)
                    const formats::Rgb tc = pal_color(hud_index(31, 0, 0));
                    // position and dimensions according to the original picture (Wine 2026-11-17, "aA?3!:"): field of font height (without the line spacing), text at x 50,
                    // cursor 1 x 9 px in text colour directly at the last character (x 50 + width − 1). Blinking 0x540f79–0x540f9f: while drawing, if ≥ 500 ms
                    // have passed since the last change, remember the time and switch the phase [0x607260] (both 0 from program start, never reset);
                    // phase ≠ 0 draws in text colour [+0x1c], phase 0 in background colour [+0x20] (0x541057–0x5410ab).
                    fill(50, 99 + r * lh, 178, lh - 1, pal_color(hud_index(5, 0, 0)), 255);
                    const std::string& t = m.edit_text();
                    draw_text(img, 101, 50, 99 + r * lh, t, tc);
                    if (caret_last_ + 500 <= now_) { caret_last_ = now_; caret_phase_ = !caret_phase_; }
                    if (caret_phase_) fill(std::max(50, 49 + text_width(101, t.substr(0, size_t(m.edit_cursor())))), 99 + r * lh, 1, 9, tc, 255);
                } else {
                    list_row(50, 99 + r * lh, 178, m.list()[size_t(i)].name, sel);
                }
            }
            // scroll bar (0x44d510, list 0x448bd0: x 50, y 99, 178 x 254): x = 50 + 178 + 3 = 231; cells from mainbtns.gfx (0x5ba60c, cell 0x53dfd0).
            // arrow up (231, 99), down (231, 99 + 254 − 17), 14 x 17 each; normal cell of the second row (EDX at 0x50c330/0x50c3d0: (0, 17) / (14, 17),
            // confirmed by original picture t12). Track y 119, length 254 − 40; handle 14 x 14 cell (0, 34) at 119 + (214 − 14) · value / max (0x50d6d0, truncated),
            // max = entries − visible lines (0x44d6c1–0x44d6cb), value = first visible line (the list calls callback +0x3c = 0x448b90 with ECX = [+0x20], 0x50e310/0x50e313). Max ≤ 0 → at the top (original picture t12).
            // empty list: neither list nor scroll bar (0x448a24 → 0x448ac5), hence only in this branch.
            if (const formats::Rgba* sb = gfx_remapped("mainbtns", false)) {
                blit_part(img, m.list_bar().pressed == 1 ? "mainbtns.gfx#up+" : "mainbtns.gfx#up", sb, 0, m.list_bar().pressed == 1 ? 0 : 17, 14, 17, 231, 99);   // pressed cell y 0 as in menu 19
                blit_part(img, m.list_bar().pressed == 2 ? "mainbtns.gfx#down+" : "mainbtns.gfx#down", sb, 14, m.list_bar().pressed == 2 ? 0 : 17, 14, 17, 231, 99 + 254 - 17);
                const int max = int(m.list().size()) - m.list_rows();
                const int pos = max > 0 ? (214 - 14) * m.list_first() / max : 0;
                blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, 231, 119 + pos);
            }
            if (!save || m.confirm_mode() == 1) {
                const MenuRect b = MainMenu::kLoadButton;
                label_button(b, menu_pressed(b) ? bright : dark, 104, sdb.get(save ? 0x101 : 0xfe));   // 0x446ed0 with font 0x68; image B (dark) = normal, A only pressed (original picture t08)
            }
        }
        if (save) {   // message band (0x4492c0): font 102, x 43, y 363, 367 x 32, centred; colours: saved green, aborted and query red
            if (m.message() == MainMenu::MsgSaved) text_box(102, 43, 363, 367, 2, sdb.get(0xfb), hud_rgb(0, 31, 0), false);
            else if (m.message() == MainMenu::MsgAborted) text_box(102, 43, 363, 367, 2, sdb.get(0xfc), hud_rgb(31, 0, 0), false);
            else if (m.message() == MainMenu::MsgOverwrite) text_box(102, 43, 363, 367, 2, sdb.get(0x102) + " (" + sdb.get(0x257).substr(0, 1) + "/" + sdb.get(0x258).substr(0, 1) + ")", hud_rgb(31, 0, 0), false);   // "%s (%c/%c)" (0x5c4de0)
        }
        text_box(104, 43, 408, 362, 1, sdb.get(save ? 0x109 : m.current() == 11 ? 0x10a : 0x107), blue);   // id at the bottom right, font 0x68 (0x448b1c / 0x449448 / 0x44ae65)
        blit_anim("mainsqrs.flc", 257, 290);
        blit_anim("logo.flc", 256, 166);
        if (m.current() == 11 && m.list_selected() >= 0) blit_anim("mainopti.flc", 256, 97);   // created on the first selection (0x44af3f), 150 x 65
    }
    if (m.current() == 6) {   // network page (0x456980; port stage 1: TCP/IP), background net_pro.gfx at (0x2b, 0x5e)
        const formats::Rgb green = pal_color(hud_index(0, 31, 0));   // [0x62bab0]
        // text fields 0x44d3b0/0x44d3e0 (text through 0x544560 with shrinking): protocol line 0x61aac0 at
        // (48, 364), 360 x 50, font 0x65; version 0x61ab50 at (293, 418), 100 x 14, "v%s n%2.2f" (0x5c78e0) with "1.15" and 1.15
        // the field is not cleared: only the text is opaque (black rectangle of text width × font height; original picture 2026-12-11,
        // outside the text the background (0, 4, 0) stays)
        auto field = [&](int x, int y, int w, int /*h*/, const std::string& t) { text_box(101, x, y, w, 0, t, green, true, true); };
        // protocol line as 0x457da0 (IPX: SDB 0x253 "Current protocol IPX:  socket SUBSPACE%d"); text of the port
        auto tx = [&](PortText t) { return port_text(t, language_); };   // the port's own texts per language (language.hpp)
        std::string proto = tx(PortText::NetStatus);
        if (!opts_.net_address.empty()) proto += "  " + tx(PortText::NetStatusAddress) + " " + opts_.net_address;
        proto += "  " + tx(PortText::NetStatusPort) + " " + std::to_string(opts_.net_port);
        field(293, 418, 100, 14, "v1.15 n1.15");
        if (m.net_state() == 2) {   // lobby (substates 2–7)
            const NetLobby& L = net_lobby_;
            const int st = L.state();
            // message field 0x44d3e0 → field (48, 364), 360 x 50, font 0x65, green [0x62bab0] or red [0x6332d0]
            text_box(101, 48, 364, 360, 0, L.status_text(), L.status_red() ? pal_color(hud_index(31, 0, 0)) : green, true, true);
            if (L.chat_active()) {   // chat input (0x45d020/0x45cf50): window "chat input" (5, 466), 630 x 14, frame 0x44c8d0; text font 100 white at (2, 2)
                draw_window_frame(img, 5, 466, 630, 14);
                text_line(100, 7, 468, 626, 0, L.chat_line(), {255, 255, 255}, false);
            }
            const auto* sb = gfx_remapped("mainbtns", false);
            if (st == 4 || st == 6) {   // team lists 0x45de00 (font 100); team titles SDB 0x155/0x156
                const int lh = font_height(100) + 1;
                for (int l = 0; l < 2; ++l) {
                    const MenuRect r = kNetTeamList[l];
                    const auto rows = L.rows(l);
                    for (int i = 0; i < int(rows.size()) && (i + 1) * lh <= r.h + 1; ++i)
                        text_line(100, r.x, r.y + i * lh, r.w, 0, rows[size_t(i)], pal_color(i == L.selected(l) ? hud_index(31, 0, 0) : hud_index(31, 31, 31)), true);
                    // title "%s %s" (0x5c4f20) from SDB 0x155/0x156 and the team name of the NDF
                    const NetScenario* sc = L.scenario();
                    // opaque in font 103 at (47, 94) or (47, 227) (original picture: black field of text width × 19)
                    const std::string t = sdb.get(l == 0 ? 0x155 : 0x156) + " " + (sc ? (l == 0 ? sc->team_a : sc->team_b) : std::string());
                    text_line(103, 47, l == 0 ? 94 : 227, 360, 0, t, green, true);
                    if (sb) {   // scroll bar as with the large list: arrows up/down, handle at y + 20 (original picture)
                        blit_part(img, "mainbtns.gfx#up", sb, 0, 17, 14, 17, 231, r.y);
                        blit_part(img, "mainbtns.gfx#down", sb, 14, 17, 14, 17, 231, r.y + r.h - 17);
                        blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, 231, r.y + 20);
                    }
                }
            } else {   // list 0x4474d0 like the load list (lines from (50, 99), font 0x65, scroll bar at x 231)
                const auto rows = L.rows(0);
                const int lh = font_height(101) + 1;
                for (int i = 0; i < int(rows.size()) && (i + 1) * lh <= kNetList.h; ++i)
                    list_row(kNetList.x, kNetList.y + i * lh, kNetList.w, rows[size_t(i)], i == L.selected(0) || st == 3);
                if (sb) {
                    blit_part(img, "mainbtns.gfx#up", sb, 0, 17, 14, 17, 231, 99);
                    blit_part(img, "mainbtns.gfx#down", sb, 14, 17, 14, 17, 231, 99 + 254 - 17);
                    blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, 231, 119);
                }
            }
            if (st != 5) blit_anim("netflic.flc", 259, 166);   // 0x543300(0x103, 0xa6, 0x96, 0x77) + 0x50aff0
            if (st == 3) {   // call sign: title 0x544920 at (0x103, 0x5e), width 0x66; line editor 0x548500 (width 0x93, font 0x65, (25, 25, 25))
                draw_text(img, 102, 259, 94, sdb.get(0x13b), green);   // 0x544920(x, y, colour, font 0x66)
                const formats::Rgb tc = pal_color(hud_index(25, 25, 25));
                fill(259, 115, 148, 13, pal_color(hud_index(0, 0, 0)), 255);   // background of the line editor [0x62b6d0] (original picture: x 259–406, y 115–127)
                draw_text(img, 101, 261, 115, L.callsign(), tc);
                if (caret_last_ + 500 <= now_) { caret_last_ = now_; caret_phase_ = !caret_phase_; }
                if (caret_phase_) fill(261 + std::max(0, text_width(101, L.callsign()) - 1), 115, 1, 9, tc, 255);
            }
            if (st == 5) {   // ship picture 0x45de50: ships/<id>/damage/<id>.pcx at (263, 180) in 140 x 84, per value p table 1 at (green, p >> 1)
                const int gi = hud_index(0, 31, 0);
                const formats::Indexed* pic = nullptr;
                const std::string ship = L.picture_ship();
                if (!ship.empty()) {
                    const_cast<Engine*>(this)->index_ships();
                    if (const auto it = shipdef_files_.find(lower_(ship)); it != shipdef_files_.end()) {
                        const std::string id = lower_(std::filesystem::path(it->second).parent_path().filename().string());
                        pic = mask_image("ships/" + id + "/damage/" + id);
                    }
                }
                // 0x54de60 stretches the picture to 140 x 84: source pixel (sx, sy) fills target [sx·fx >> 16, (sx + 1)·fx >> 16) times [sy·fy >> 16, …), fx = (140 << 16) / width
                std::vector<uint8_t> buf(140 * 84, 0);
                if (pic && pic->width > 0 && pic->height > 0) {
                    const uint32_t pw = uint32_t(pic->width), ph = uint32_t(pic->height);
                    const uint32_t fx = (140u << 16) / pw, fy = (84u << 16) / ph;
                    for (uint32_t sy = 0; sy < ph; ++sy)
                        for (uint32_t yy = (sy * fy) >> 16; yy < ((sy + 1) * fy) >> 16 && yy < 84; ++yy)
                            for (uint32_t sx = 0; sx < pw; ++sx)
                                for (uint32_t xx = (sx * fx) >> 16; xx < ((sx + 1) * fx) >> 16 && xx < 140; ++xx)
                                    buf[yy * 140 + xx] = pic->pixels[size_t(sy) * pw + sx];
                }
                for (int y = 0; y < 84; ++y)
                    for (int x = 0; x < 140; ++x) {
                        const formats::Rgb c = pal_color(shade_index(gi, buf[size_t(y) * 140 + size_t(x)] >> 1));
                        uint8_t* dp = &img.data[(size_t(180 + y) * 640 + size_t(263 + x)) * 4];
                        dp[0] = c.r; dp[1] = c.g; dp[2] = c.b; dp[3] = 255;
                    }
            }
            for (int id = 9; id <= 21; ++id) {   // buttons 0x4573b0 (150 x 20 at x 259, font 0x66)
                if (!L.button_visible(id)) continue;
                static const int kLabel[13] = {0x14e, 0x14f, 0x150, 0x151, 0x154, 0x157, 0x152, 0x153, 0x140, 0x141, 0x158, 0x140, 0x141};
                const MenuRect b{259, NetLobby::button_y(id), 150, 20};
                label_button(b, menu_pressed(b) ? bright : dark, 102, sdb.get(size_t(kLabel[id - 9])));
            }
        } else {
        field(48, 364, 360, 50, m.net_message() ? sdb.get(size_t(m.net_message())) : proto);
        // protocol list 0x4474d0 → 0x44d510 like the load list (lines at (50, 99), font 0x65, scroll bar at x 231); empty in SETUP
        // (modem/direct connection: 0x45812a with 0 entries). Only entry TCP/IP, selected (red).
        if (m.net_state() == 0) list_row(50, 99, 178, tx(PortText::NetProtocol), true);
        if (const formats::Rgba* sb = gfx_remapped("mainbtns", false)) {
            blit_part(img, "mainbtns.gfx#up", sb, 0, 17, 14, 17, 231, 99);
            blit_part(img, "mainbtns.gfx#down", sb, 14, 17, 14, 17, 231, 99 + 254 - 17);
            blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, 231, 119);
        }
        if (m.net_state() == 0) blit_anim("netflic.flc", 259, 166);   // 0x543300(0x103, 0xa6, 0x96, 0x77) + 0x50aff0
        // buttons 0x4573b0 (0x545850, label 0x446ed0 with font 0x66): protocol page START GAME 0x13c, JOIN GAME 0x13d,
        // SETUP 0x18d; SETUP ADDRESS and PORT (slots of PHONE NO 0x18f and COMM PORT 0x190, texts of the port), DEFAULT 0x193, ACTION 0x13f
        for (int id : {0, 1, 2, 3, 4, 7, 8}) {
            if (!m.net_button_visible(id)) continue;
            const MenuRect b = MainMenu::net_button_rect(id);
            const std::string t = id == 0 ? sdb.get(0x13c) : id == 1 ? sdb.get(0x13d) : id == 2 ? sdb.get(0x18d) : id == 3 ? tx(PortText::NetAddress)
                                : id == 4 ? tx(PortText::NetPort) : id == 7 ? sdb.get(0x193) : sdb.get(0x13f);
            label_button(b, menu_pressed(b) ? bright : dark, 102, t);
        }
        if (m.net_edit() != 0) {
            // input window 0x45c370: window 0x543d00 at (259, 166), 150 x 140, frame 0x44c8d0; title (2, 2) font 0x66 [0x62bab0],
            // width 0x92; input line 0x548500 at (8, 24), width 0x86, font 0x65, text [0x631e09] (25, 25, 25) on [0x62b6d0];
            // hint 0x544920 at (14, 42), width 0x86, font 0x64 [0x62b910] (0, 18, 0), single line (original: "Number to be dialled" without the rest)
            const MenuRect w = MainMenu::kNetPopup;
            draw_window_frame(img, w.x, w.y, w.w, w.h);
            const bool addr = m.net_edit() == 3;
            draw_text(img, 102, w.x + 2, w.y + 2, tx(addr ? PortText::NetAddress : PortText::NetPort), green);
            const formats::Rgb tc = pal_color(hud_index(25, 25, 25));
            const std::string& t = m.edit_text();
            draw_text(img, 101, w.x + 8, w.y + 24, t, tc);
            if (caret_last_ + 500 <= now_) { caret_last_ = now_; caret_phase_ = !caret_phase_; }   // blinking as 0x540f79 (save menu)
            if (caret_phase_) fill(w.x + 8 + std::max(0, text_width(101, t.substr(0, size_t(m.edit_cursor()))) - 1), w.y + 24, 1, 9, tc, 255);
            std::string h = tx(addr ? PortText::NetAddressHint : PortText::NetPortHint);   // shortened to 0x86 pixels
            while (!h.empty() && text_width(100, h) > 0x86) h.pop_back();
            draw_text(img, 100, w.x + 14, w.y + 42, h, pal_color(hud_index(0, 18, 0)));
        }
        }
    }
    if (m.current() == 19) {   // create mission (init 0x447540)
        const formats::Rgb green = hud_rgb(0, 31, 0);   // [0x62bab0]
        // text fields 0x44d3b0/0x44d3e0: clear the field black (0x5466d0), text through 0x5446d0 → 0x544560 (alignment 0)
        auto field = [&](int x, int y, int w, int h, int str) {
            fill(x, y, w, h, formats::Rgb{0, 0, 0}, 255);
            text_box(102, x, y, w, 0, sdb.get(size_t(str)), green);
        };
        for (int t = 0; t < 2; ++t) {
            const size_t first = text_[0].runs.size();
            field(54, 97 + 122 * t, 66, 17, 0x112 + t);   // "Team 1", "Team 2"
            center_text(first, {47, 97 + 121 * t, 77, 18});   // tabs above the list
        }
        field(59, 367, 212, 55, m.cm_status());   // 0x447a80
        // lists 0x44d510 (font 100, line spacing height + 1) with a scroll bar to the right (x + width + 3), cells as in the load menus
        const int lh = font_height(100) + 1;
        const formats::Rgba* sb = gfx_remapped("mainbtns", false);
        for (int li = 0; li < 3; ++li) {
            const MenuRect r = MainMenu::kCmList[li];
            const auto& l = m.cm_list(li);
            for (int row = 0; row < l.rows; ++row) {
                const int i = l.first + row;
                if (i >= int(l.items.size())) break;
                text_line(100, r.x, r.y + row * lh, r.w, 0, l.items[size_t(i)].name,
                          pal_color(i == l.sel ? hud_index(31, 0, 0) : hud_index(31, 31, 31)), true);
            }
            if (sb) {
                const int sx = r.x + r.w + 3;
                // arrows: normal cell y 17, pressed y 0 (0x44d562–0x44d5d7, image [+0x38]/[+0x3c] through 0x50d520/0x50d580)
                blit_part(img, l.bar.pressed == 1 ? "mainbtns.gfx#up+" : "mainbtns.gfx#up", sb, 0, l.bar.pressed == 1 ? 0 : 17, 14, 17, sx, r.y);
                blit_part(img, l.bar.pressed == 2 ? "mainbtns.gfx#down+" : "mainbtns.gfx#down", sb, 14, l.bar.pressed == 2 ? 0 : 17, 14, 17, sx, r.y + r.h - 17);
                const int max = int(l.items.size()) - l.rows;
                const int pos = max > 0 ? (r.h - 40 - 14) * l.first / max : 0;   // 0x50d6d0
                blit_part(img, "mainbtns.gfx#thumb", sb, 0, 34, 14, 14, sx, r.y + 20 + pos);
            }
        }
        // buttons (0x545850 with flag 0x20, label 0x446ed0): ADD/DELETE font 100, PREVIOUS/CONTINUE font 101.
        // locked buttons (0x545580(…, 0)) look like active ones, also pressed (Wine 2026-12-23: CONTINUE without teams).
        static constexpr int kText[6] = {0x114, 0x115, 0x116, 0x117, 0x119, 0x118};
        for (int id = 1; id <= 6; ++id) {
            if (!m.cm_button_visible(id)) continue;
            const MenuRect b = MainMenu::kCmButton[id - 1];
            label_button(b, menu_pressed(b) ? bright : dark, id <= 4 ? 100 : 101, sdb.get(size_t(kText[id - 1])));
        }
    }
    for (int i = 0; i < kButtonSlots; ++i) {
        const int e = button_set(m.set())[size_t(i)];
        if (e == -1) continue;
        const MenuRect r = button_rect(i);
        const bool on = m.enabled(e);
        // image A (light) = latched, so the active menu (menu change 0x44b370 latches on/off through 0x55ab70), image B (dark) = normal, C = locked.
        // the mouse over it changes nothing (original under Wine, 2026-11-15: a button under the pointer stays (25, 134, 33)). Pressed A (Wine 2026-11-17:
        // SETTINGS held (25, 134, 33) → (49, 186, 66), menu change only on release).
        button(r, on && (m.slot_active(i) || menu_pressed(r)) ? bright : dark, !on);
        draw_label(img, 103, r, caption(e, menu_info(e).button_str), formats::Rgb{0, 0, 0});   // font 103 (FUN_0044b0c0), shrinking as in the original
    }
}

// keyboard page (menu 16): customiz.gfx replaces the whole console (the button column is omitted)
// button image like FUN_0044b0c0: fill colour from the palette table (index), rounded corners (FUN_00446f80): the four corner pixels become index 0
// (transparent when copied, 0x567ac5), their two neighbours each table 1 at level 0x40 (0x633710 = 0x6336d0 + 0x40).
// locked C = rounded B, every pixel through table 1 at level 0x40 (0x44b175–0x44b1a4).
// opaque: a button without flag 0x20 (0x545850) is copied opaquely (0x54e150 instead of 0x54e180, switch 0x55b00c), the corner pixels (index 0) then
// appear in palette colour 0
void Engine::draw_round_button(formats::Rgba& img, const MenuRect& r, int idx, bool disabled, bool opaque) const {
    const auto px = [&](int i) { return disabled ? shade_index(i, 0x40) : i; };
    if (note_image(img, disabled ? "round@off" : idx == hud_index(5, 24, 5) ? "round#key+" : "round#key", nullptr, r.x, r.y, r.w, r.h, {r.x, r.y, r.w, r.h}, pal_color(px(idx)))) return;
    const auto put = [&](int x, int y, formats::Rgb c) {
        if (x < 0 || x >= 640 || y < 0 || y >= 480) return;
        uint8_t* d = &img.data[(size_t(y) * 640 + size_t(x)) * 4];
        d[0] = c.r; d[1] = c.g; d[2] = c.b; d[3] = 255;
    };
    const formats::Rgb body = pal_color(px(idx)), edge = pal_color(px(shade_index(idx, 0x40)));
    const std::array<std::array<int, 4>, 4> corners{{{r.x, r.y, 1, 1}, {r.x + r.w - 1, r.y, -1, 1}, {r.x, r.y + r.h - 1, 1, -1}, {r.x + r.w - 1, r.y + r.h - 1, -1, -1}}};
    for (int y = r.y; y < r.y + r.h; ++y)
        for (int x = r.x; x < r.x + r.w; ++x) {
            const bool corner = (x == r.x || x == r.x + r.w - 1) && (y == r.y || y == r.y + r.h - 1);
            if (!corner) put(x, y, body);
            else if (disabled) put(x, y, pal_color(shade_index(0, 0x40)));   // index 0 through table 1: no longer transparent in C
            else if (opaque) put(x, y, pal_color(0));
        }
    for (const auto& [cx, cy, dx, dy] : corners) {
        put(cx + dx, cy, edge);
        put(cx, cy + dy, edge);
    }
}

void Engine::draw_key_page(formats::Rgba& img) const {
    const MainMenu& m = *menu_;
    if (const formats::Rgba* bg = gfx_rgba("customiz", false))
        for (int y = 0; y < std::min(480, bg->height); ++y)
            for (int x = 0; x < std::min(640, bg->width); ++x) {
                const uint8_t* sp = &bg->data[(size_t(y) * size_t(bg->width) + size_t(x)) * 4];
                uint8_t* dp = &img.data[(size_t(y) * 640 + size_t(x)) * 4];
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
            }
    note_image(img, "customiz.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});
    if (!font_loaded_) return;
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    if (const formats::Rgba* f = anim_frame("mainicon.flc", now_))   // 24 x 24 at (52, 60)
        blit_named(img, "mainicon.flc", f, 0, 0, 24, 24, 52, 60, anim_phase("mainicon.flc", now_));
    // colours through table 0 + RGB555: text [0x6336cf] white, key [0x62bab0] green, "???" [0x6332d0] red
    const formats::Rgb green = hud_rgb(0, 31, 0), white = hud_rgb(31, 31, 31), red = hud_rgb(31, 0, 0);
    // title SDB 0xd through 0x544840 (0x46cf44–0x46cfca): font 0x68, single line left aligned at (108, 62), width 300 (coordinates converted to
    // 640 x 480 through the window size 0x544d60/0x544d70, rounded up), colour [0x62d6b7] = table 0 + RGB555 (7, 31, 7), flag 0x4000000.
    // shrinking as 0x544840 (flag 0x60b8cc): the font drops down to 100 as long as the text is wider than 300.
    {
        const std::string t = sdb.get(0xd);
        int f = 104;
        while (text_width(f, t) > 300 && f > 100) --f;
        draw_text(img, f, 108, 62, t, hud_rgb(7, 31, 7));
    }
    const auto list = bindings_.page_rows();
    const int n = int(list.size()), rows = n / 2 + n % 2;   // first column: half rounded up (0x46d3a0)
    for (int i = 0; i < n; ++i) {   // 0x46d3a0: column 1 text x 80, key x 238; column 2 x 320 / 478; from y 102, spacing 11; font 100 (from init 0x46d1e6)
        const int col = i < rows ? 0 : 1, row = col ? i - rows : i;
        const int y = 102 + 11 * row;
        draw_text(img, 100, col ? 320 : 80, y, KeyBindings::to_font_bytes(bindings_.action_name(list[size_t(i)].action)) + ":", white);   // Format "%s:" (0x5c3450)
        const bool sel = i == m.key_selected();
        const std::string k = sel && m.key_waiting() ? "waiting for key..." : bindings_.page_key_name(list[size_t(i)].key);   // 0x5c9958
        draw_text(img, 100, col ? 478 : 238, y, k, k == "???" || (sel && m.key_waiting()) ? red : green);
        if (sel) blit_named(img, "optselct.gfx", gfx_remapped("optselct", true), 0, 0, 240, 11, 58 + 240 * col, y);   // selection picture 240 x 11 (0x46d2d0, loaded 0x46cf29)
    }
    auto button = [&](const MenuRect& r, int id) {   // 0x545850 + 0x446ed0 (font 0x65): image B (3, 16, 3) rounded, text black blended into the image
        draw_round_button(img, r, menu_pressed(r) ? hud_index(5, 24, 5) : hud_index(3, 16, 3), false);   // pressed A
        draw_label(img, 101, r, sdb.get(size_t(id)), formats::Rgb{0, 0, 0});
    };
    button(MainMenu::kKeyPrevious, 0xda);
    button(MainMenu::kKeyDefault, 0xd9);
}

// help page (action 34 → 0x4375d0 → 0x46dca0). Groups and actions as the keyboard page (table 0x5f9cd4, setup 0x436c60), title SDB 0, 2, 3,
// 1, 4, 5; per action key text and name through 0x4378c0 (KeyBindings::help_key_text), lines without both are omitted.
void Engine::draw_help_page(formats::Rgba& img) const {
    if (const formats::Rgba* bg = gfx_rgba("helpsrcn", false))   // 0x544ad0("helpsrcn.gfx")
        for (int y = 0; y < std::min(480, bg->height); ++y)
            for (int x = 0; x < std::min(640, bg->width); ++x) {
                const uint8_t* sp = &bg->data[(size_t(y) * size_t(bg->width) + size_t(x)) * 4];
                uint8_t* dp = &img.data[(size_t(y) * 640 + size_t(x)) * 4];
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
            }
    note_image(img, "helpsrcn.gfx", nullptr, 0, 0, 640, 480, {0, 0, 640, 480});
    if (const formats::Rgba* f = anim_frame("mainicon.flc", now_))   // 24 x 24 at (35, 49)
        blit_named(img, "mainicon.flc", f, 0, 0, 24, 24, 35, 49, anim_phase("mainicon.flc", now_));
    if (!font_loaded_) return;
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    // 0x5447f0 with flag 0x2000000: text transparent, alignment 0 left, 1 right, 2 centred
    auto text = [&](int font, int x, int y, int w, int align, const std::string& t, formats::Rgb c) {
        draw_text(img, font, x + align_offset(w, text_width(font, t), align), y, t, c);
    };
    // title SDB 0x1c6 in font 0x68 (64, 52, 538, 28) centred, colour [0x62d6b7] = (7, 31, 7)
    text(104, 0x40, 0x34, 0x21a, 2, sdb.get(0x1c6), hud_rgb(7, 31, 7));
    // colours through table 0 + RGB555: group [0x6332d0] red, key [0x62bab0] green, name [0x6336cf] white
    const formats::Rgb red = hud_rgb(31, 0, 0), green = hud_rgb(0, 31, 0), white = hud_rgb(31, 31, 31);
    static const int kTitles[6] = {0, 2, 3, 1, 4, 5};   // 0x436c60–0x4370e1
    const int h = font_height(100);   // font 0x64, height [0x5d1128]
    int x = 0x23, y = 0x5f;   // loop 0x46deda–0x46e05a
    auto next = [&] { if (y + h > 0x198) { x += 0xbd; y = 0x5f; } return x < 0x237; };
    const auto groups = KeyBindings::help_groups();
    for (size_t g = 0; g < groups.size() && g < 6; ++g) {
        const auto& acts = groups[g];
        if ((int(acts.size()) + 1) * h + y > 0x198) { x += 0xbd; y = 0x5f; if (x >= 0x237) break; }   // 0x46dee8: the group does not fit any more
        text(100, x, y, 0xbd, 2, sdb.get(size_t(kTitles[g])), red);
        y += h;
        if (!next()) break;
        bool stop = false;
        for (int a : acts) {
            const std::string k = bindings_.help_key_text(a);
            if (k.empty()) continue;
            text(100, x, y, 0x3f, 1, k, green);
            text(100, x + 0x3f, y, 0xfa, 0, KeyBindings::to_font_bytes(bindings_.action_name(a)), white);
            y += h;
            if (!next()) { stop = true; break; }
        }
        if (stop) break;
        if (y != 0x5f) { y += h; if (!next()) break; }   // 0x46dffb: blank line after the group
    }
    // button PREVIOUS SDB 0xda as on the keyboard page (0x545850 + 0x446ed0, font 0x65; 0x446d90 takes only w, h of the label field)
    const MenuRect& r = kHelpPrevious;
    draw_round_button(img, r, menu_pressed(r) ? hud_index(5, 24, 5) : hud_index(3, 16, 3), false);
    draw_label(img, 101, r, sdb.get(0xda), formats::Rgb{0, 0, 0});
}

} // namespace sfa::engine
