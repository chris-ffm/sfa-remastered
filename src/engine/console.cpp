// Console and debug commands (debug_cmd, console commands)
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include <sstream>
#include "render/text.hpp"

namespace sfa::engine {

void Engine::debug_cmd(const std::string& c) {
    // loading screen with status bar (only for screenshots/tests): "statusbar <fraction>"
    if (c == "credits") { if (!credits_loaded_) load_credits(); credits_t0_ = now_ ? now_ : 1; credits_screen_ = {}; credits_end_ = 0; credits_abort_ = false; credits_on_ = true; return; }   // screenshots/tests: end credits without a script
    if (c.rfind("statusbar ", 0) == 0) {
        load_palette_table("logo");
        show_gfx("logo.gfx", false, Window{0, 0, 640, 480});
        status_bar_ = StatusBar{};
        status_bar_.bar = formats::read_pcx(load_asset("gfx", "logobar", ".pcx"));
        status_bar_.back = formats::read_pcx(load_asset("gfx", "logoback", ".pcx"));
        status_bar_.x = 166; status_bar_.y = 384; status_bar_.on = true;
        draw_status_bar(std::atof(c.c_str() + 10));
        return;
    }
    if (int r = 0, g = 0, b = 0; std::sscanf(c.c_str(), "spacecolor %d %d %d", &r, &g, &b) == 3) {   // comparison with the original: nebula without a script, 0–31 per channel
        set_space_color(r, g, b);
        const formats::Rgb q = hud_rgb(r, g, b);
        log_line("space colour: palette index " + std::to_string(hud_index(r, g, b)) + " = " + std::to_string(q.r) + "," + std::to_string(q.g) + "," + std::to_string(q.b));
        return;
    }
    // handler smoke test (mission analysis): calls every registered handler once with the player's ship or its target; errors are logged
    if (c == "handlers") {
        int ok = 0, bad = 0;
        const int me = player_, tgt = player_ >= 0 && size_t(player_) < ships_.size() ? std::max(ships_[size_t(player_)].combat.target, 0) : 0;
        auto call = [&](script::Script* sc, int proc, const char* what, std::vector<Cell> args) {
            if (!sc || proc < 0) return;
            try { sc->call_proc(uint32_t(proc), args); ++ok; }
            catch (const std::exception& ex) { ++bad; log_line(std::string("handler error (") + what + "): " + ex.what()); }
        };
        const Cell self = Cell::integer(to_handle(me)), other = Cell::integer(to_handle(tgt));
        for (auto& [k, h] : use_handlers_) call(h.s, h.proc, ("use " + k).c_str(), {other});
        for (auto& [k, h] : activate_handlers_) call(h.s, h.proc, ("activate " + k).c_str(), {other});
        for (auto& [k, h] : scan_handlers_) call(h.s, h.proc, "scan", {other});
        for (auto& [k, h] : damage_handlers_) call(h.s, h.proc, "damage", {Cell::integer(to_handle(k)), self, Cell::integer(10u), Cell::integer(0u)});
        for (auto& [k, h] : disable_handlers_) call(h.s, h.proc, "disable", {Cell::integer(to_handle(k)), Cell::integer(1)});
        for (auto& [k, h] : death_handlers_) call(h.s, h.proc, "death", {Cell::integer(to_handle(k))});
        log_line("handler test: " + std::to_string(ok) + " ok, " + std::to_string(bad) + " errors");
        return;
    }
    // open and operate a menu without a script (only for screenshots): "menu <field> <start>", "menukey <code>" (key codes of the original), "menutext <text>"
    if (c.rfind("menu ", 0) == 0) {
        int set = 0, start = 0;
        if (std::sscanf(c.c_str() + 5, "%d %d", &set, &start) == 2) {
            menu_ = std::make_unique<MainMenu>(set, start);
            menu_owner_ = nullptr; menu_list_for_ = -1;
            menu_->set_options(&opts_);
            menu_->set_radio_top(284 + font_height(102));
            menu_->set_display(&display_options_);
            menu_->set_items(&display_items_);
            for (int i = 0; i < kMenuCount; ++i) menu_->set_enabled(i, i != 19);
            if (set == 0) {   // like start_menu: console main.gfx in the standard palette
                load_palette_table("color");
                show_gfx("main", true, Window{0, 0, 640, 480});
                fade_from_ = fade_to_ = 1.f; fade_start_ = now_; fade_len_ = 0;
            }
        }
        return;
    }
    if (c.rfind("film ", 0) == 0) { say_message(nullptr, "", "", c.substr(5)); return; }   // screenshots: mission film as a film message
    if (c.rfind("say ", 0) == 0) { say_message(nullptr, "Chekov", c.substr(4), "DLGCH000"); return; }   // screenshots: message window
    if (c.rfind("setvar ", 0) == 0) { char n[64]; int v = 0; if (std::sscanf(c.c_str() + 7, "%63s %d", n, &v) == 2) host_.extvars[n] = script::Cell::integer(v); return; }   // screenshots: set an external variable
    if (c.rfind("setstr ", 0) == 0) { char n[64]; if (std::sscanf(c.c_str() + 7, "%63s", n) == 1) { host_.extvars[n] = script::Cell{0, script::T_DSTR}; host_.extstrings[n] = c.substr(8 + std::string(n).size()); } return; }
    if (c.rfind("setglobal ", 0) == 0) {   // test: "setglobal <script.int> <number> <value>" sets a global of the script
        char nm[64]; unsigned idx = 0; int v = 0;
        if (std::sscanf(c.c_str() + 10, "%63s %u %d", nm, &idx, &v) == 3)
            for (size_t i = 0; i < host_.count(); ++i) if (lower(host_.at(i)->name) == lower(nm)) host_.at(i)->debug_set_global(idx, v);
        return;
    }
    if (c.rfind("scan ", 0) == 0) { InputEvent e; e.scancode = std::atoi(c.c_str() + 5); key_event(e, true); key_event(e, false); return; }   // test: press an SDL scancode (40 = Enter, 81 down)
    if (c.rfind("music ", 0) == 0) { music_.set_song(std::atoi(c.c_str() + 6)); return; }        // test: musicsetsong
    if (c.rfind("musictrans ", 0) == 0) { music_.trans_song(std::atoi(c.c_str() + 11)); return; }   // test: musictransong
    if (c.rfind("avail ", 0) == 0) { mission_avail_[c.substr(6)] = true; return; }   // screenshots: unlock a mission
    if (c == "nav") { start_navigation(); return; }
    if (c == "comm") { start_station(Station::Comm); return; }
    if (c == "lib") { start_station(Station::Library); return; }
    if (c == "hist") { start_station(Station::History); return; }
    if (c == "sci") { start_station(Station::Science); return; }
    if (c == "helm") { start_station(Station::Helm); return; }
    if (c == "eng") { start_station(Station::Engineering); return; }
    if (station_ != Station::None && c == "click") { station_mouse(mx_, my_, true, 1); station_mouse(mx_, my_, false, 1); return; }
    if (station_ != Station::None && c.rfind("mouse ", 0) == 0) { int x = 0, y = 0; if (std::sscanf(c.c_str() + 6, "%d %d", &x, &y) == 2) mouse_move(x, y); return; }
    if (nav_ && c == "click") { nav_mouse(mx_, my_, true); nav_mouse(mx_, my_, false); return; }
    if (nav_ && c.rfind("mouse ", 0) == 0) { int x = 0, y = 0; if (std::sscanf(c.c_str() + 6, "%d %d", &x, &y) == 2) mouse_move(x, y); return; }
    if (menu_ && c.rfind("menukey ", 0) == 0) { menu_sync_list(); menu_->step(std::atoi(c.c_str() + 8)); finish_save(); return; }
    if (menu_ && c.rfind("menutext ", 0) == 0) { for (char ch : c.substr(9)) menu_->step(ch); return; }
    if (menu_ && c.rfind("mouse ", 0) == 0) { int x = 0, y = 0; if (std::sscanf(c.c_str() + 6, "%d %d", &x, &y) == 2) mouse_move(x, y); return; }
    if (menu_ && c == "click") { mouse_button(mx_, my_, true); mouse_button(mx_, my_, false); return; }
    if (c == "exts") {   // all external variables (strings in quotes)
        for (const auto& [k, v] : host_.extvars) { const auto it = host_.extstrings.find(k); log_line("ext '" + k + "' = " + (it != host_.extstrings.end() ? "\"" + it->second + "\"" : std::to_string(int32_t(v.v)))); }
        return;
    }
    if (c.rfind("getext ", 0) == 0) { const auto it = host_.extvars.find(c.substr(7)); log_line(c.substr(7) + " = " + (it == host_.extvars.end() ? std::string("(missing)") : std::to_string(int32_t(it->second.v)))); return; }
    if (c.rfind("con ", 0) == 0) { console_command(c.substr(4)); return; }   // console command (scenarios)
    if (player_ < 0) return;
    if (c.rfind("k:", 0) == 0) { log_line("> " + c.substr(2)); console_command(c.substr(2)); return; }   // console command from a scenario
    if (c.rfind("pick", 0) == 0) { if (dialog_.active) dialog_pick(c.size() > 5 ? std::atoi(c.c_str() + 5) : 0); return; }   // pick [Nr]
    if (c.rfind("mouse ", 0) == 0) { int x = 0, y = 0; if (std::sscanf(c.c_str() + 6, "%d %d", &x, &y) == 2) mouse_move(x, y); return; }   // scenarios: set the pointer
    if (c == "click") { mouse_button(mx_, my_, true); mouse_button(mx_, my_, false); return; }
    log_line("debug command " + c);
    if (c.rfind("target:", 0) == 0) {   // pick a target by part of its name (same system)
        for (size_t i = 0; i < ships_.size(); ++i)
            if (int(i) != player_ && ships_[i].system == ships_[size_t(player_)].system && ships_[i].combat.alive && ships_[i].name.find(c.substr(7)) != std::string::npos) { ships_[size_t(player_)].combat.target = int(i); break; }
        return;
    }
    if (c.rfind("near", 0) != 0) return;
    const double dist = c.size() > 5 ? std::atof(c.c_str() + 5) : 3000.0;   // "near <distance>"
    auto& me = ships_[size_t(player_)];
    if (me.combat.target < 0) return;
    auto& tg = ships_[size_t(me.combat.target)];
    double d[3], len = 0;
    for (int k = 0; k < 3; ++k) { d[k] = tg.flight.pos[size_t(k)] - me.flight.pos[size_t(k)]; len += d[k] * d[k]; }
    len = std::sqrt(len);
    if (len < 1) return;
    for (int k = 0; k < 3; ++k) d[k] /= len;
    for (int k = 0; k < 3; ++k) me.flight.pos[size_t(k)] = tg.flight.pos[size_t(k)] - d[k] * dist;
    // point the view ("forward" column = r[2],r[5],r[8]) at the target, up ≈ world axis y
    double up[3] = {0, 1, 0};
    double rt[3] = {up[1] * d[2] - up[2] * d[1], up[2] * d[0] - up[0] * d[2], up[0] * d[1] - up[1] * d[0]};
    double rl = std::sqrt(rt[0] * rt[0] + rt[1] * rt[1] + rt[2] * rt[2]); if (rl < 1e-6) { rt[0] = 1; rt[1] = rt[2] = 0; rl = 1; }
    for (auto& x : rt) x /= rl;
    double u2[3] = {d[1] * rt[2] - d[2] * rt[1], d[2] * rt[0] - d[0] * rt[2], d[0] * rt[1] - d[1] * rt[0]};
    for (int k = 0; k < 3; ++k) { me.flight.rot[size_t(3 * k)] = rt[k]; me.flight.rot[size_t(3 * k + 1)] = u2[k]; me.flight.rot[size_t(3 * k + 2)] = d[k]; }
}

// ------------------------------------------------------------------ console
void Engine::text_input(const std::string& utf8) {
    if (!console_) return;
    for (size_t i = 0; i < utf8.size();) {
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        int cp = c, len = 1;
        if (c >= 0xc0 && c < 0xe0 && i + 1 < utf8.size()) { cp = ((c & 0x1f) << 6) | (utf8[i + 1] & 0x3f); len = 2; }
        else if (c >= 0xe0) { cp = '?'; len = c >= 0xf0 ? 4 : 3; }
        if (cp >= 0x20 && cp <= 0xff && cp != 0x7f) console_input_.push_back(char(cp));
        i += size_t(len);
    }
}

void Engine::console_key(const InputEvent& e) {
    switch (e.scancode) {
    case 40: case 88: {   // Enter
        const std::string z = console_input_;
        console_input_.clear();
        console_history_pos_ = -1;
        if (!z.empty()) { console_history_.push_back(z); log_line("> " + z); console_command(z); }
        break; }
    case 42: if (!console_input_.empty()) console_input_.pop_back(); break;   // backspace
    case 41: console_ = false; break;                                           // Esc
    case 82:   // up: history
        if (!console_history_.empty()) {
            console_history_pos_ = console_history_pos_ < 0 ? int(console_history_.size()) - 1 : std::max(0, console_history_pos_ - 1);
            console_input_ = console_history_[size_t(console_history_pos_)];
        }
        break;
    case 81:
        if (console_history_pos_ >= 0) {
            ++console_history_pos_;
            if (console_history_pos_ >= int(console_history_.size())) { console_history_pos_ = -1; console_input_.clear(); }
            else console_input_ = console_history_[size_t(console_history_pos_)];
        }
        break;
    case 75: console_scroll_ = std::min(console_scroll_ + 8, int(log_.size())); break;   // page up
    case 78: console_scroll_ = std::max(console_scroll_ - 8, 0); break;
    default: break;
    }
}

void Engine::draw_console(formats::Rgba& f) const {
    if (!font_loaded_) return;
    const int h = 262;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < 640; ++x) {
            uint8_t* d = &f.data[(size_t(y) * 640 + size_t(x)) * 4];
            d[0] = uint8_t(d[0] / 4); d[1] = uint8_t(d[1] / 4); d[2] = uint8_t(d[2] / 4 + 24);
        }
    auto line = [&](int y, const std::string& t, formats::Rgb c) {   // font_dialog_ = font3.aaf = font 103
        if (!note_text(f, 103, 8, y, t, c)) render::draw_aaf_rgba(f, font_dialog_, 8, y, t, c);
    };
    const int lines = 13, dy = 18;
    const int ende = int(log_.size()) - console_scroll_;
    for (int i = 0; i < lines; ++i) {
        const int idx = ende - lines + i;
        if (idx < 0 || idx >= int(log_.size())) continue;
        std::string t = log_[size_t(idx)];
        while (t.size() > 3 && render::text_width_aaf(font_dialog_, t) > 624) t.pop_back();
        const bool eingabe = t.rfind("> ", 0) == 0;
        line(6 + i * dy, t, eingabe ? formats::Rgb{255, 220, 120} : formats::Rgb{190, 230, 190});
    }
    const std::string cur = ((now_ / 400) % 2) ? "_" : " ";
    line(h - 22, "> " + console_input_ + cur, {255, 255, 255});
}

namespace {
std::vector<std::string> split_words(const std::string& z) {
    std::vector<std::string> w; std::stringstream ss(z); std::string t;
    while (ss >> t) w.push_back(t);
    return w;
}
}

void Engine::console_command(const std::string& line) {
    const auto w = split_words(line);
    if (w.empty()) return;
    const std::string c = lower_(w[0]);
    auto rest = [&](size_t ab) { std::string r; for (size_t i = ab; i < w.size(); ++i) r += (i > ab ? " " : "") + w[i]; return r; };
    auto player_ship = [&]() -> ShipInst* { return player_ >= 0 && size_t(player_) < ships_.size() ? &ships_[size_t(player_)] : nullptr; };

    if (c == "help" || c == "hilfe" || c == "?") {
        log_line("commands: help, cmdlist, ships, power [no], pos, tp x y z | tp <ship> | tp <system>, target <no|name>, near [distance], view main|full|outside, radar <0-3>, chase [name value|reset], ring off|fade|stay, shot [name [second]] | shot warp on|off, god [on|off], bench [seconds] [gpu], fps, warp [system], call <script> <procedure>,");
        log_line("  score [value], action <no>, keys [action], bind <action> <key>, unbind <action>, keys_save [file], keys_load [file],");
        log_line("  keys_default, layout <0-4>, triggers, objectives, scripts, sidebanks [degrees], clear, quit.  Shift+F12 opens and closes the console, Page Up/Down scrolls.");
    } else if (c == "cmdlist") {
        std::string names;
        for (const HelpLine& l : help_lines())
            if (l.command)
                if (const std::string name = std::string(l.key).substr(0, std::string(l.key).find(' ')); (names + " ").find(" " + name + " ") == std::string::npos) names += " " + name;
        log_line(names.substr(1));
    } else if (c == "clear") {
        log_.clear(); console_scroll_ = 0;
    } else if (c == "quit" || c == "exit") {
        quit_ = true;
    } else if (c == "ships") {
        for (size_t i = 0; i < ships_.size(); ++i) {
            const auto& s = ships_[i];
            std::ostringstream o;
            o << i << (int(i) == player_ ? "*" : " ") << ' ' << s.name << " [" << s.system << "] pos " << int(s.flight.pos[0]) << ' ' << int(s.flight.pos[1]) << ' ' << int(s.flight.pos[2])
              << (s.combat.alive ? "" : " destroyed") << (s.combat.disabled ? " disabled" : "");
            log_line(o.str());
        }
    } else if (c == "power") {   // power grid: power [ship no.]
        const ShipInst* s = w.size() > 1 ? (std::atoi(w[1].c_str()) >= 0 && size_t(std::atoi(w[1].c_str())) < ships_.size() ? &ships_[size_t(std::atoi(w[1].c_str()))] : nullptr) : player_ship();
        if (!s) { log_line("power: no ship"); return; }
        const auto& n = s->power;
        log_line("power " + s->name + ":");
        for (const auto& g : n.gens) {
            std::ostringstream o;
            o << "  Generator " << g.name << ": " << g.used << "/" << g.max << " efficiency " << g.eff;
            log_line(o.str());
        }
        for (size_t r = 0; r < n.res.size(); ++r) {
            const auto& x = n.res[r];
            std::ostringstream o;
            o << "  " << x.name << (x.online ? " on" : " off") << " condition " << int(x.health * 100.f) << "% demand " << x.need_base
              << " delivered " << game::power_delivered(n, int(r)) << " efficiency " << int(game::power_efficiency(n, int(r)) * 100.0) << "%";
            for (int k : x.conns) {
                const auto& cn = n.conns[size_t(k)];
                o << (cn.secondary ? " [N " : " [") << cn.cur << "/" << cn.max << (cn.active ? "]" : " off]");
            }
            log_line(o.str());
        }
    } else if (c == "pos") {
        if (auto* s = player_ship()) {
            std::ostringstream o;
            o << s->name << " in " << s->system << " (" << system_display_name(s->system) << ") pos " << s->flight.pos[0] << ' ' << s->flight.pos[1] << ' ' << s->flight.pos[2]
              << " set speed " << s->flight.target_vel[2] << " speed " << game::speed(s->flight) << " target " << s->combat.target << " warp target '" << s->warp_name << "'";
            log_line(o.str());
        } else log_line("no player ship");
    } else if (c == "tp") {
        auto* s = player_ship();
        if (!s) { log_line("no player ship"); return; }
        if (w.size() == 4) { s->flight.pos = {std::atof(w[1].c_str()), std::atof(w[2].c_str()), std::atof(w[3].c_str())}; log_line("teleported"); }
        else if (w.size() == 2 && system(w[1])) { debug_move_player(w[1]); log_line("teleported to system " + w[1]); }
        else if (w.size() == 2) {
            int n = std::atoi(w[1].c_str());
            if (n >= 0 && size_t(n) < ships_.size()) { for (int k = 0; k < 3; ++k) s->flight.pos[size_t(k)] = ships_[size_t(n)].flight.pos[size_t(k)] - (k == 2 ? 3000 : 0); s->combat.target = n; debug_cmd("near"); log_line("teleported in front of " + ships_[size_t(n)].name); }
            else log_line("no such ship");
        } else log_line("tp x y z  or  tp <ship number>  or  tp <system>");
    } else if (c == "target") {
        auto* s = player_ship();
        if (!s || w.size() < 2) { log_line("target <no|name>"); return; }
        int n = std::isdigit(static_cast<unsigned char>(w[1][0])) ? std::atoi(w[1].c_str()) : -1;
        if (n < 0) for (size_t i = 0; i < ships_.size(); ++i) if (ships_[i].name.find(rest(1)) != std::string::npos) { n = int(i); break; }
        if (n >= 0 && size_t(n) < ships_.size()) { set_target(*s, n); log_line("target: " + ships_[size_t(n)].name); } else log_line("target not found");
    } else if (c == "near") {
        debug_cmd(w.size() >= 2 ? "near " + w[1] : "near");
    } else if (c == "warp") {
        auto* s = player_ship();
        if (!s) { log_line("no player ship"); return; }
        if (w.size() >= 2) s->warp_name = rest(1);
        player_warp();
    } else if (c == "call") {
        if (w.size() < 3) { log_line("call <script> <procedure>"); return; }
        log_line(debug_call(w[1], w[2]) ? "call queued" : "script or procedure not found");
    } else if (c == "view") {   // view main|full|outside: choose the view (development aid)
        const std::string v = w.size() >= 2 ? w[1] : "";
        if (v == "full") { select_screen("FullView"); chase_view_ = false; }
        else if (v == "main") { select_screen("Mainview"); chase_view_ = false; }
        else if (w.size() >= 2 && v != "outside" && active_screen_def()) { select_screen(w[1]); chase_view_ = false; }
        else if (v == "outside") { chase_view_ = true; chase_cam_.steps = 0; }
        else log_line("view main|full|outside");
    } else if (c == "sidebanks") {   // sidebanks [degrees]: how far beside the bow the phaser points of the BC model fire (set_phaser_mounts)
        if (w.size() >= 2) mount_limit_ = std::clamp(std::atof(w[1].c_str()), 0.0, 180.0);
        log_line("side banks up to " + std::to_string(int(mount_limit_)) + "° (" + (phaser_mounts_.empty() ? "off" : "on") + ")");
    } else if (c == "chase") {   // chase [name value|reset]: calibrate chase view and target zoom of the remaster (chase_view.hpp)
        for (const ChaseTuning& t : kChaseTuning) {
            const std::string name = t.name;
            if (w.size() >= 2 && w[1] == "reset") save_display_value("chase_" + name, {1, int(std::lround(t.value * 10))});
            else if (w.size() >= 3 && w[1] == name) save_display_value("chase_" + name, {1, int(std::lround(std::clamp(std::atof(w[2].c_str()), t.lo, t.hi) * 10))});
            char b[160];
            std::snprintf(b, sizeof b, "chase %s %g (default %g): %s", t.name, chase_tuning(name), t.value, t.what);
            log_line(b);
        }
    } else if (c == "ring") {   // ring [off|fade|stay]: rings of the target marking in the remaster once a weapon has locked
        constexpr const char* kModes[3] = {"off", "fade", "stay"};
        for (int i = 0; i < 3; ++i) if (w.size() >= 2 && w[1] == kModes[i]) save_display_value("ring", {i, 0});
        log_line(std::string("ring ") + kModes[target_ring()] + "  (off|fade|stay)");
    } else if (c == "shot") {   // shot [name [second]]: camera moves of the remaster (Remaster/game/camera_shots.hpp)
        std::string names;
        bool known = false;
        for (const char* n : kShotNames) { names += std::string(" ") + n; known = known || (w.size() >= 2 && w[1] == n); }
        if (w.size() >= 2 && w[1] == "warp") {
            if (w.size() >= 3) save_display_value("warp_shots", {w[2] != "off", 0});
            log_line(std::string("camera of the remaster during warp: ") + (warp_shots() ? "on" : "off"));
        } else if (known) shot_request_ = ShotRequest{w[1], w.size() >= 3 ? std::max(0.0, std::atof(w[2].c_str())) : -1};
        else {
            log_line("shot NAME [second to hold]:" + names + ";  shot warp on|off");
            for (const RadarZone& z : radar_zones_) {
                char b[120];
                std::snprintf(b, sizeof b, "zone at %.0f %.0f %.0f, radius %.0f%s", z.pos[0], z.pos[1], z.pos[2], z.radius, z.inside ? " (here)" : "");
                log_line(b);
            }
        }
    } else if (c == "bench") {   // bench [seconds] [gpu]: measure frame rate and times per section (Remaster/game/frame_bench.hpp)
        bench_request_ = std::clamp(w.size() >= 2 ? std::atoi(w[1].c_str()) : 10, 1, 600);
        bench_sync_ = w.size() >= 3 && w[2] == "gpu";
        log_line("measurement over " + std::to_string(bench_request_) + (bench_sync_ ? " s with waiting for the graphics card" : " s") + " starts as soon as the console is closed; result here and in the log file");
    } else if (c == "god") {   // god [on|off]: the player ship takes no damage
        god_ = w.size() >= 2 ? w[1] == "on" : !god_;
        if (net_game_.active()) god_ = false;
        log_line(std::string("god ") + (god_ ? "on: the own ship takes no damage" : net_game_.active() ? "off: not in a network game" : "off"));
        if (god_) log_line("\"What does God need with a starship?\"");   // Kirk, Star Trek V
    } else if (c == "movie") {   // movie [on|off]: for filming, deliberately not in the overview (help_lines)
        movie_mode_ = w.size() >= 2 ? w[1] == "on" : !movie_mode_;
        if (net_game_.active()) movie_mode_ = false;
        if (!movie_mode_) for (ShipInst& s : ships_) s.power.limping = false;
        log_line(std::string("movie ") + (movie_mode_ ? "on: the own ship takes damage, but nothing on it fails" : net_game_.active() ? "off: not in a network game" : "off"));
    } else if (c == "fps") {   // the window shows it, the picture of the game stays as it is
        fps_request_ = !fps_request_;
        log_line("frame rate at the bottom right of the window switched on or off");
    } else if (c == "radar") {   // radar <0-3>: display mode (radar, target damage, player damage), radar facing <0-3>
        if (w.size() >= 2) radar_display_ = std::atoi(w[1].c_str()) % 4;
        log_line("radar display " + std::to_string(radar_display_));
    } else if (c == "score") {
        if (w.size() >= 2) score_ = std::atoi(w[1].c_str());
        log_line("score " + std::to_string(score_));
    } else if (c == "action") {
        int id = w.size() >= 2 ? bindings_.find_action(rest(1)) : -1;
        if (id < 0) log_line("action <no|name>"); else trigger_action(id);
    } else if (c == "keys") {
        auto show = [&](int id) {
            std::string r = std::to_string(id) + " " + bindings_.action_name(id) + " (Typ " + std::to_string(bindings_.action_type(id)) + "):";
            bool erste = true;
            for (const auto& t : bindings_.keys_of(id)) { r += (erste ? " " : ", ") + bindings_.key_name(t); erste = false; }
            log_line(r);
        };
        if (w.size() >= 2) { int id = bindings_.find_action(rest(1)); if (id < 0) log_line("unknown action"); else show(id); }
        else for (int id : bindings_.all_actions()) if (!bindings_.keys_of(id).empty()) show(id);
    } else if (c == "bind") {
        if (w.size() < 3) { log_line("bind <action> <key>   (e.g. bind 20 SP)"); return; }
        int id = bindings_.find_action(w[1]);
        std::string error;
        if (id < 0) log_line("unknown action");
        else if (!bindings_.bind(id, rest(2), &error)) log_line("error: " + error);
        else log_line("bound: " + std::to_string(id) + " " + bindings_.action_name(id));
    } else if (c == "unbind") {
        int id = w.size() >= 2 ? bindings_.find_action(rest(1)) : -1;
        if (id < 0) log_line("unbind <action>"); else { bindings_.unbind(id); log_line("unbound: " + bindings_.action_name(id)); }
    } else if (c == "keys_save") {
        const std::string p = w.size() >= 2 ? w[1] : "keys.cfg";
        log_line(bindings_.save(p) ? "saved: " + p : "error writing: " + p);
    } else if (c == "keys_load") {
        const std::string p = w.size() >= 2 ? w[1] : "keys.cfg";
        std::string error;
        log_line(bindings_.load(p, &error) ? "loaded: " + p : "error: " + error);
    } else if (c == "keys_default") {
        bindings_.set_defaults(); log_line("default bindings restored");
    } else if (c == "layout") {
        if (w.size() >= 2) bindings_.set_layout(std::atoi(w[1].c_str()));
        log_line("Layout " + std::to_string(bindings_.layout()) + " (0 US, 1 FR, 2 DE, 3 UK, 4 IT/ES)");
    } else if (c == "triggers") {
        std::string t = describe_triggers();
        std::stringstream ss(t); std::string l;
        int n = 0;
        while (std::getline(ss, l) && n++ < 40) log_line(l);
    } else if (c == "objectives") {   // mission objectives of the player ship
        if (player_ >= 0 && size_t(player_) < ships_.size())
            for (const auto& o : ships_[size_t(player_)].objectives)
                log_line(o.id + (o.visible ? "" : " (hidden)") + " [" + std::to_string(o.state) + "] " + o.text);
    } else if (c == "scripts") {
        for (size_t i = 0; i < host_.count(); ++i) log_line(std::to_string(i) + " " + host_.at(i)->name + (host_.at(i)->done() ? " (finished)" : ""));
    } else {
        log_line("unknown command: " + c + "  (help)");
    }
}


} // namespace sfa::engine
