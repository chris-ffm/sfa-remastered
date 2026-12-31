// Script commands game flow: main menu, saved games, missions, points, time, end credits, net, debug output
#include "engine/engine.hpp"
#include "game/orbit.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"

namespace sfa::engine {

bool Engine::ops_game(Script& s, const OpInfo& /*o*/, const std::string& n) {
    if (n == "mainmenu") {   // FUN_00420070: six integers (last pushed first): field, procedure new, name, special, save, load
        // The fourth value goes as second argument to 0x44c480 into [0x5fa28c] (save callback); the start menu is fixed -1 → 0 (0x4201f6)
        const int set = popi(s), p_other = popi(s), p_new = popi(s), p_save = popi(s), p_name = popi(s), p_load = popi(s);
        start_menu(s, set, 0, p_load, p_name, p_new, p_other, p_save);
        return true;
    }
    if (n == "saveexports" || n == "read") {   // FUN_00421500 / FUN_00421600
        const int slot = popi(s);
        if (save_dir_.empty()) { log_line(n + "(" + std::to_string(slot) + "): no save directory set"); return true; }
        if (n == "saveexports") { if (!save_exports(slot)) log_line("Couldn't open savegame for write"); }
        else if (!load_exports(slot)) log_line("Couldn't open savegame " + std::to_string(slot) + " for read");   // original: message, the script keeps running
        return true;
    }
    if (n == "setexitmissioncallback") { exit_cb_proc_ = popi(s); exit_cb_script_ = &s; return true; }
    if (n == "setmissionavalible") {   // FUN_0044aaa0: script name and flag; the mission list (menu 11) shows released missions only
        const bool on = popi(s) != 0;
        mission_avail_[lower(pops(s))] = on;
        return true;
    }
    if (n == "quitgame") { quit_ = true; return true; }   // sets the quit mark 0x5c3e68 that the main loop polls
    if (n == "mainmenubutton") {   // FUN_00420220: like mainmenu, but with a start menu; seven integers (last pushed first)
        // the fifth value goes as second argument to 0x44c480 into [0x5fa28c] (save callback, in G01X 55 = myGroundDoSave)
        const int start = popi(s), set = popi(s), p_other = popi(s), p_new = popi(s), p_save = popi(s), p_name = popi(s), p_load = popi(s);
        start_menu(s, set, start, p_load, p_name, p_new, p_other, p_save);
        return true;
    }
    if (n == "setspacemissionnum") {   // 0x422a60 → 0x44cda0: name "M%02d" (n ≥ 0) or "G%02d" (n < 0), check 0x444560: film directory on the inserted CD (0x4444e0),
        // otherwise search the CD according to CDLIST.LST (0x443f40); if the name is on no CD (−1, e.g. M30) it counts as present; otherwise wait for the CD.
        // In the port all CDs count as inserted, hence always 1.
        const int num = popi(s);
        log_line("Setting current mission to " + std::to_string(num));
        space_mission_num_ = num;
        use_expansion(is_expansion_mission(num));
        s.push(Cell::integer(1));
        return true;
    }
    if (n == "keyboardignore") { lock_keys(popi(s) != 0); return true; }   // game version 1.20, 0x4247f0 → 0x43c8b0: the key lock 0x43c000 of version 1.15
    if (n == "checkcd") { s.push(Cell::integer(cd_list_has(pops(s)) ? 1 : 0)); return true; }   // 0x423f60 → 0x4444e0: 1 if the name is in CDLIST.LST (all CDs count as inserted); main.int thereby plays the opening films "g00"
    if (n == "timerstart") { timer_start_ms_ = now_; return true; }                                       // 0x41d2a0: remember time()
    if (n == "timerelapsed") { s.push(Cell::integer(uint32_t((now_ - timer_start_ms_) / 1000))); return true; }   // 0x41d2b0: seconds since timerstart
    if (n == "simstart") { sim_start(); space_view_ = true; view_fov_ = 1.0471976f; radar_facing_ = 3; return true; }   // new view: +0x18 = π/3 (gdb, 0x432f88)
    if (n == "simstop") { sim_stop(); space_view_ = false; return true; }   // 0x41e4a0 → 0x443650 sets no palette (call tree: the only setter 0x50a7c0 is skipped for palette 0, 0x50ac43); a standing colour or fade stays until the next setter, in the debriefing the film of the message (0x40926e, end 0x40b922)
    // rating (DAT_0061b1a4): the mission starts with setscore(100), deductions by incrementscore(-n)
    if (n == "setscore") { score_ = popi(s); return true; }
    if (n == "incrementscore") { score_ += popi(s); return true; }
    if (n == "getscore") { s.push(Cell::integer(uint32_t(score_))); return true; }
    if (n == "waitevent") { key_waiter_ = &s; s.block(true); return true; }   // 0x41c550: waits (flag 0x20) until a key or mouse event arrives (0x550cc0); the event is consumed
    if (n == "iogetint") {   // (question) 0x41ce30: modal input field 0x557570 (question, "Done"/"Cancel", 0x18 characters), result atoi (0x596ee0)
        // of the buffer, which starts empty (0x41ce7d). Only N13X uses the command (multiplayer, deliberately left out); the field is missing in the port.
        // Without input the original also returns 0 (atoi("")), likewise without a user interface ([0x5d11e8] = 0 → 0x557589).
        const Cell q = s.pop();
        if ((q.t & 0xF7FF) != script::T_STR) s.fail("Invalid arg 1 given to iogetint");   // 0x5bd630
        log_line("not implemented: iogetint input field (0x557570), result as for empty input: " + s.to_string(q));
        s.push(Cell::integer(0));
        return true;
    }
    if (n == "doexports") return true;                                        // 0x421850 "doediexports": developers' tool (export list), in MAINMENU only in a stub
    if (n == "unk_818b") {   // 0x423f40 → 0x44e140 → 0x405780(credits.txt, credits.lst): plays the end credits, the script waits (flag 0x20); Escape fades out (0x405b81)
        if (!credits_loaded_) load_credits();
        credits_t0_ = now_ ? now_ : 1; credits_screen_ = {}; credits_end_ = 0; credits_abort_ = false; credits_on_ = true; credits_script_ = &s; s.block(true);
        log_line("credits: " + std::to_string(credit_lines_.size()) + " lines, " + std::to_string(credit_pics_.size()) + " pictures");
        return true;
    }
    if (n == "getstardate") { s.push(Cell::integer(game::stardate(now_))); return true; }   // 0x418c70 → 0x5312e0
    if (n == "debug") { log_line("SCRIPT DEBUG: " + pops(s)); return true; }   // 0x41aa50: "SCRIPT DEBUG: %s\n" through the output hook 0x5d0d3c (port: log); no text: error message
    if (n == "op_history") { history_ = popi(s); log_line(s.name + ":" + s.current_proc() + " op_history(" + std::to_string(history_) + ")"); dialogs_enabled_ = history_ != -1; if (!dialogs_enabled_) msg_queue_.clear(); return true; }   // 0x41d0f0 → 0x40abc0 → 0x40c2b0
    if (n == "unk_8188") {   // 0x420420 → 0x46e1a0: difficulty from the flags 0x200 novice → 1, 0x400 cadet → 2, 0x800 graduate → 3, none → 0 (word 0x5c93c8 = options)
        const uint32_t f = opts_.flags;
        s.push(Cell::integer((f & 0x200u) ? 1u : (f & 0x400u) ? 2u : (f & 0x800u) ? 3u : 0u));
        return true;
    }
    if (n == "queryengine") {   // (command, no) 0x423590: only "createHandles"; 0/1 returns the team lists from menu 19 (0x447520/0x447530 → [5c4920]/[5c4924], −1 at first), otherwise −1
        const int which = popi(s); const std::string cmd = lower(pops(s));
        if (cmd != "createhandles") return true;   // original: no result on the stack
        s.push(Cell::integer(which == 0 || which == 1 ? team_handles_[size_t(which)] : -1));
        return true;
    }
    // net game (Net*.c): slots from the lobby (NetGame); in a single player game there are no other players
    const bool net = net_game_.active();
    auto push_name = [&](const std::string& v) { if (v.empty()) s.push(Cell::integer(0)); else s.push(s.new_string(v)); };
    if (n == "netmyname") { push_name(net_game_.enum_players()); return true; }   // 0x41bba0 → netEnumShip 0x465650: own slot, then the others, then 0
    if (n == "netgetteam") { const std::string nm = pops(s); const int i = net_game_.slot_of(nm); s.push(Cell::integer(i == NetGame::kNoSlot ? 0 : net_game_.slots()[size_t(i)].team)); return true; }   // 0x41c410: flag 0x1000 → 1, 0x2000 → 2, otherwise 0
    if (n == "netgetslot") { const std::string nm = pops(s); const int i = net_game_.slot_of(nm); if (i == NetGame::kNoSlot) log_line("netGetSlot: player " + nm + " not found in slot list"); s.push(Cell::integer(i)); return true; }   // 0x41c4a0: 0x11 = no slot
    if (n == "netenabled") {   // 0x41bb00: net game on (0x463cd0)? then synchronisation 0x4654e0 (script waits, flag 0x20), result 1 or 0 on abort
        if (!net) { log_line("network not enabled..."); s.push(Cell::integer(0)); return true; }
        log_line("network enabled, sync...");
        net_game_.sync_begin(now_);
        if (net_game_.synced()) { s.push(Cell::integer(1)); return true; }
        net_escape_ = false;
        net_sync_waiter_ = &s;
        s.block(true);
        return true;
    }
    if (n == "netmaster") { s.push(Cell::integer(net && net_game_.master() ? 1 : 0)); return true; }        // 0x41bb60: Flag 8 in 0x601a74
    if (n == "netnumplayers") { s.push(Cell::integer(net_game_.num_players())); return true; }       // 0x41c530: number of players (0x601d64)
    if (n == "netmastername") { if (!net) log_line("ERROR: netMasterName found no master"); push_name(net_game_.master_name()); return true; }   // 0x41c290: no master → 0
    if (n == "netenumships") { push_name(net_game_.enum_ship(pops(s))); return true; }                     // 0x41bbf0 → 0x465760: loading name of the ship in the slot, unknown 0
    if (n == "netaddship") { const int h = poph(s); net_add_ship(pops(s), h); return true; }                // 0x41bc90 → 0x4657b0
    if (n == "netregisterrobot" || n == "netregisterball") {   // 0x41c080 / 0x41c150: (name, ship)
        const std::string ship = pops(s), name = pops(s);
        s.push(Cell::integer(net_register_robot(name, ship, n == "netregisterball")));
        return true;
    }
    // 0x465b80: store the procedure in the callback directory (0x602418 script, 0x60242c procedure); callbacks come from the net game (0x465b30)
    if (n == "registernetjoincallback") { net_callbacks_[0] = {&s, popi(s)}; return true; }   // 0x41bdb0
    if (n == "nettossinfohandler") { net_callbacks_[1] = {&s, popi(s)}; return true; }        // 0x41be00
    if (n == "netmasterhandler") { net_callbacks_[2] = {&s, popi(s)}; return true; }          // 0x41c2f0
    if (n == "netdisconnecthandler") { net_callbacks_[3] = {&s, popi(s)}; return true; }      // 0x41bfc0
    if (n == "netshutdownhandler") { net_callbacks_[4] = {&s, popi(s)}; return true; }        // 0x41c020
    if (n == "teama") {   // 0x41be60: (target, text); target call sign, 0 = all, 1/2 = team A/B; otherwise script error
        const std::string text = pops(s);
        const Cell to = s.pop();
        if ((to.t & 0xF7FF) == script::T_STR) net_script_data(s.to_string(to), 0, text);
        else if (to.v <= 2) net_script_data({}, int(to.v), text);
        else log_line("Pass a name or zero (for all) to netTossInfo");
        return true;
    }
    if (n == "filewrite") {   // (file, value) 0x41d300: appends "%d" or "%s" to the file
        const Cell v = s.pop(); const std::string f = pops(s);
        if (!save_dir_.empty()) { std::ofstream out(save_dir_ + "/" + f, std::ios::app); if ((v.t & 0xF7FF) == script::T_STR) out << s.to_string(v); else out << int32_t(v.v); }
        return true;
    }
    return false;
}

} // namespace sfa::engine
