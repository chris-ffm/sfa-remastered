// Ship systems: state, repair, alert levels
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"

namespace sfa::engine {

// state of a resource (Ship.c): shields, hull and disabler come from the combat model, everything else from ShipInst::res (default: undamaged, on, operational)
Engine::ResView Engine::res_view(const ShipInst& sh, const std::string& name) const {
    static const char* const sides[6] = {"shieldtop", "shieldfore", "shieldstarboard", "shieldaft", "shieldport", "shieldbottom"};   // order game::Facing
    ResView v;
    const auto it = sh.res.find(name);
    if (it != sh.res.end()) { v.health = it->second.health; v.on = it->second.enabled; v.destroyed = it->second.destroyed; }
    if (const int r = sh.power.find(name); r >= 0) {   // the power grid is the source of the health (game/damage.hpp)
        const auto& x = sh.power.res[size_t(r)];
        v.health = x.health; v.online = x.online; v.destroyed = x.destroyed;
        return v;
    }
    const auto& c = sh.combat;
    if (name == "hull body" || name == "hull") v.health = c.hull;
    else if (name == "disabler") v.health = c.disabler;
    else if (name == "shields") { double sum = 0; for (double x : c.shield) sum += x; v.health = sum / 6.0; }
    else for (int k = 0; k < 6; ++k) if (name == sides[k]) v.health = c.shield[size_t(k)];
    v.online = v.health > 0 && !v.destroyed;
    if (v.health <= 0 && (name == "hull body" || name == "hull")) v.destroyed = true;
    return v;
}

// derive combat values from the power grid (hull = "Hull Body", disabler, shield segments; if the resource is missing the value stays)
void Engine::sync_combat(ShipInst& sh) {
    static const char* const sides[6] = {"ShieldTop", "ShieldFore", "ShieldStarboard", "ShieldAft", "ShieldPort", "ShieldBottom"};
    auto& c = sh.combat;
    if (const int r = sh.power.find("Hull Body"); r >= 0) c.hull = sh.power.res[size_t(r)].health;
    if (const int r = sh.power.find("Disabler"); r >= 0) c.disabler = sh.power.res[size_t(r)].health;
    for (int k = 0; k < 6; ++k) if (const int r = sh.power.find(sides[k]); r >= 0) c.shield[size_t(k)] = sh.power.res[size_t(r)].health;
}

// resource event (Ship.c 0x510bc0): only for the player ship, friendly ships (flag 0x200000, 0x510bdf) and the target of the player
// (ship+0x438 type 1, 0x510beb–0x510c05). Message = a random one from the table of the ship, otherwise of ship default 0 (0x52a920 chooses by rand() % count, CRT sequence crt_rand);
// the standard texts M_DEFAULT_* are missing in the port. The message goes into the priority list 0x6035d4 (0x510c80), not into the mmqmessage list.
// Table choice (built in at all 34 report places, e.g. 0x510ee5, 0x51d380, 0x511708): from the resource through +0x50 to the first one with
// its own table +0x9c, otherwise to the root; the message applies to this resource. If it has a table only that one counts (if the kind is missing, no
// message, 0x52a920). Without a table the default 0x61aa04 under the name of the starting resource, but not if the owner +0xac is the
// player ship (0x510f28, 0x51d3c3 …). Checked 2026-11-25: 0x51c2cb, 0x51dcee (ship+0x354 Life Support), 0x528208/0x5284f4
// (+0x360 Tractor Beam), 0x540269/0x540563 (+0x348 Warp) and the timers 0x5115de/0x511708 also go through the ancestors; their start is the fixed resource.
// Event kinds from the callers: 1 not on, 2 repaired, 3 damaged, 5 destroyed, 6 online, 7 offline, 8 activated, 10 initial damage, 14–16 unusable (red/yellow/green), 17 empty.
static int msg_res(const ShipInst& sh, int r) {   // walk through +0x50 to the first resource with table +0x9c, otherwise the root
    while (sh.power.res[size_t(r)].parent >= 0 && !sh.res_msgs.contains(lower(sh.power.res[size_t(r)].name))) r = sh.power.res[size_t(r)].parent;
    return r;
}

void Engine::res_event(ShipInst& sh, const std::string& name, int kind) {
    if (res_quiet_) return;   // 0x510bc1: [0x61a9f4]
    if (player_ < 0 || !dialogs_enabled_) return;
    int idx = 0;
    while (size_t(idx) < ships_.size() && &ships_[size_t(idx)] != &sh) ++idx;   // deque: search by index
    if (size_t(idx) == ships_.size()) return;
    if (idx != player_ && !sh.friendly && ships_[size_t(player_)].combat.target != idx) return;
    const int r0 = sh.power.find(name);
    const int r = r0 >= 0 ? msg_res(sh, r0) : -1;
    const auto own = sh.res_msgs.find(r >= 0 ? lower(sh.power.res[size_t(r)].name) : name);
    const std::map<int, std::vector<ShipInst::Msg>>* tab = nullptr;
    if (own != sh.res_msgs.end()) tab = &own->second;
    else if (idx != player_) if (const auto d = res_msgs_.find(name); d != res_msgs_.end()) tab = &d->second;
    if (!tab) return;
    const auto k = tab->find(kind);
    if (k == tab->end() || k->second.empty()) return;
    ship_msg_add(idx, r, kind, k->second[size_t(crt_rand()) % k->second.size()]);   // 0x52a93a: rand() % count
}

// 0x510c80: already reported (0x510df0) → nothing. Duplicate is the same entry (resource and kind equal; without resource only the kind counts)
// or an entry of an ancestor (+0x50) if kind priority + ancestor+0xa0 is larger than its priority (0x510e20–0x510e34).
// Otherwise a new entry at the end (0x510d30): priority kind + res+0xa0 (without resource + 100), expiry now + 1000 ms (0x510d8d).
void Engine::ship_msg_add(int ship, int r, int kind, const ShipInst::Msg& m) {
    const ShipInst& sh = ships_[size_t(ship)];
    const std::vector<int> prios = r >= 0 ? game::res_msg_prios(sh.power, sh.def.primary_name, sh.def.secondary_name) : std::vector<int>{};
    const int kp = game::res_msg_kind_prio(kind);
    for (const ShipMsg& e : ship_msgs_) {
        if (e.res == r && (r < 0 || e.ship == ship) && e.kind == kind) return;   // 0x510e04
        if (r < 0) continue;                                                      // 0x510e0f: without a resource no ancestors
        for (int a = sh.power.res[size_t(r)].parent; a >= 0; a = sh.power.res[size_t(a)].parent)
            if (e.ship == ship && e.res == a && kp + prios[size_t(a)] > e.prio) return;
    }
    ship_msgs_.push_back({ship, r, kind, kp + (r >= 0 ? prios[size_t(r)] : 100), now_ + 1000u, m});
}

// 0x522940 (per frame at the end of the ship tick 0x5228a0): remove expired entries (expiry < now) (0x522980), among the rest choose the one with
// the smallest priority (equal: the earlier one, 0x522993). It is only spoken if no message is running or it is more urgent
// (0x5229b2). 0x522af0: text into the info lines (0x40b4e0), then the speech channel 0x53ecd0 with the priority; if that rejects, the entry is gone
// (0x522b3d), otherwise it runs as [0x6035dc] until its sound ends or another one displaces it (callback 0x522b50, status 1).
// Not implemented: the conditions 0x4433a0/[0x5d0800] in 0x53ecef; the emptying of the list when space is dismantled (0x527b60) — the port does not dismantle space.
// 0x53f490: per entry frame advance 0x57ede0: steps = (now − last)·frame rate/1000 (rate +0x4 = frame count 15 from 0x5820f0,
// time base 1000 from 0x444b54/0x57a820; integer, on the first call 1). Only for steps > 0 does last = now. If the frame reaches the
// frame count and bit 1 (loop) is not set (loader 0x446c90 with 0x8000), the entry is finished and is removed (0x53f4c6).
// fresh (+0x28) is reset by the painter 0x53f500 after the first frame; the port draws constantly, so here: only in the following tick.
void Engine::tick_warp_flashes() {
    for (size_t i = 0; i < warp_flashes_.size();) {
        WarpFlash& f = warp_flashes_[i];
        f.fresh = false;
        if (f.born_ms < 0) f.born_ms = int64_t(now_);
        const int64_t steps = f.last_ms < 0 ? 1 : (int64_t(now_) - f.last_ms) * 15 / 1000;
        if (steps > 0) { f.last_ms = int64_t(now_); f.frame += int(steps); }
        if (f.frame >= 15) warp_flashes_.erase(warp_flashes_.begin() + long(i)); else ++i;
    }
}

void Engine::tick_ship_msgs() {
    if (ship_msg_cur_.on && (ship_msg_cur_.gen != speech_gen_ || speech_over())) ship_msg_cur_.on = false;   // 0x522b6b
    int best = -1;
    for (int i = 0; i < int(ship_msgs_.size());) {
        if (ship_msgs_[size_t(i)].expire < now_) { ship_msgs_.erase(ship_msgs_.begin() + i); continue; }
        if (best < 0 || ship_msgs_[size_t(best)].prio > ship_msgs_[size_t(i)].prio) best = i;
        ++i;
    }
    if (best < 0 || (ship_msg_cur_.on && ship_msgs_[size_t(best)].prio >= ship_msg_cur_.prio)) return;
    const ShipMsg e = ship_msgs_[size_t(best)];
    ship_msgs_.erase(ship_msgs_.begin() + best);
    log_line("message (" + e.m.speaker + "): " + e.m.text);
    add_info(e.m.speaker, e.m.text);   // 0x522afe
    info_shown_ = true;                // 0x522b0c: window anew, without looking at the number of lines
    if (!speech_accepts(e.prio)) return;   // 0x53ece9: channel occupied with a more urgent sound
    uint32_t busy = 0;
    if (!play_speech(e.m.voice, busy, e.prio) && speech_on()) { speech_end_ = ev_due(2000u); speech_timer_ = true; }   // file missing: timer 2000 ms (0x53f024)
    ship_msg_cur_ = {true, e.prio, speech_gen_};
}

// state of the use gate 0x51c270 (0x51c470): severed (0x400) 5, not switched on (bit 2 missing) 8 while an activation is
// running (timer +0xa8), otherwise 1; usable 0. The port keeps the lock flags 0x10/0x1000000 per weapon (phaser_lock_until …).
int Engine::res_gate_state(const ShipInst& sh, const std::string& lname) const {
    const ResView v = res_view(sh, lname);
    const int r = sh.power.find(lname);
    if (r >= 0 ? sh.power.res[size_t(r)].detached : v.destroyed) return 5;   // ordinarily destroyed (flag 1 missing) is only "off"
    if (v.online) return 0;
    const bool timer = r >= 0 && std::any_of(sh.power_timers.begin(), sh.power_timers.end(), [r](const ShipInst::PowerTimer& t) { return t.res == r; });
    return timer ? 8 : 1;
}

// 0x51c270, state > 0: first the message (0x510bc0, 0x51c3b1), then at 1 and 5 the failure callback (0x51c3d9 / 0x51c3f3)
void Engine::res_gate_reject(ShipInst& sh, const std::string& lname, int st) {
    res_event(sh, lname, st);
    if (st == 1 || st == 5) res_fail_callback(sh, lname, st);
}

// 0x51c1c0: if the ship has a callback (shipresourcefail, ship+0x36c/+0x370), 0x42f0c0 calls the procedure with two arguments:
// type 1 = name of the resource (res+0, spelling of the .SHP, as string 0x9801) and type 3 = code (EDX, integer).
// after that log 0x5ced98. Callers: gate 0x51c270 (1, 5), doWarp 0x540510 (1, 4), warpThem 0x5401f0 (1), useTransporter 0x51c8c0 (0x12–0x14).
void Engine::res_fail_callback(ShipInst& sh, const std::string& lname, int code) {
    if (!sh.fail_cb_script || sh.fail_cb_proc == 0) return;
    const int r = sh.power.find(lname);
    const std::string name = r >= 0 ? sh.power.res[size_t(r)].name : lname;
    script::Script& s = *sh.fail_cb_script;
    s.call_proc(uint32_t(sh.fail_cb_proc), {s.new_string(name), script::Cell::integer(code)});
    log_line("Failure callback called for resource " + name);
}

void Engine::res_set_health(ShipInst& sh, const std::string& name, double health) {
    static const char* const sides[6] = {"shieldtop", "shieldfore", "shieldstarboard", "shieldaft", "shieldport", "shieldbottom"};
    health = std::clamp(health, 0.0, 1.0);
    auto& c = sh.combat;
    if (const int r = sh.power.find(name); r >= 0) {   // set and synchronise the grid (0x511da0), derive the combat values from it
        auto& x = sh.power.res[size_t(r)];
        game::res_change_health(sh.power, r, health - double(x.health));
        x.health = float(health);
        sync_combat(sh);
    }
    else if (name == "hull body" || name == "hull") c.hull = health;
    else if (name == "disabler") c.disabler = health;
    else if (name == "shields") for (auto& x : c.shield) x = health;
    else {
        bool side = false;
        for (int k = 0; k < 6; ++k) if (name == sides[k]) { c.shield[size_t(k)] = health; side = true; }
        if (!side) sh.res[name].health = health;
    }
    // No message here: 0x511da0 reports nothing. "Repaired" (2) comes from the repair step 0x51d200, damage from 0x51d720/0x511b40.
}

void Engine::res_restore(ShipInst& sh, int r) {
    const game::Restore st = game::restore_resource(sh.power, r);
    if (st == game::Restore::RateUp)   // 0x511afe: × 1.25 (0x5a7da0, float), at most the normal value (0x511b16)
        sh.repair_rate = std::min(double(float(sh.repair_rate) * 1.25f), sh.repair_rate_base);
    else if (st == game::Restore::Undisable) {   // 0x52b020
        log_line("Ship " + sh.name + " no longer disabled");
        sh.combat.disabled = false;                // ship+0x1cc &= ~0x400
        sh.repair_rate = sh.repair_rate_base;      // +0x110 = +0x108
        sh.repair_disabled_applied = false;
        notify_disable(handle_of(sh), false);      // 0x52b052 → 0x5101c0(ship, 0) → 0x419340
    }
    if (st != game::Restore::AlreadyIntact) sync_combat(sh);
}

// debug window (port addition, not in the original). Destroy: health 0 (0x511da0) and 0x511b40 like shipdisableresource,
// after that the normal repair runs. Repair: repair step 0x51d200 up to 100 % like shiprepairresource(…, 100).
void Engine::debug_resource(int ship, const std::string& name, bool destroy) {
    if (ship < 0 || size_t(ship) >= ships_.size()) return;
    ShipInst& sh = ships_[size_t(ship)];
    const int r = sh.power.find(name);
    if (r < 0) return;
    auto& x = sh.power.res[size_t(r)];
    if (!destroy) {
        if (x.destroyed) res_restore(sh, r);   // 0x511a70, otherwise 0x51d200 only switches on again with a power demand
        res_repair(sh, r, double(1.f - x.health));
        return;
    }
    game::DamageOutcome out;
    out.off = [this, &sh](int rr) { power_disengage(sh, rr); };
    game::res_change_health(sh.power, r, -double(x.health));
    if (!x.destroyed) game::destroy_resource(sh.power, r, sh.combat.disabled, out);
    if (apply_outcome(ship, out).newly_disabled) ship_disabled_events(ship);
}

void Engine::res_repair(ShipInst& sh, int r, double delta) {
    auto& x = sh.power.res[size_t(r)];
    const std::string lname = lower(x.name);
    // 0x51d210: before the change demand (+0x38) ≤ attainable (0x50b7e0) · health?
    // port correction: if flag 8 (x.held, dropped out by damage/lack of power) is still set, switch on again
    // nevertheless — otherwise e.g. a shield would stay offline up to 100 % despite free power (quirk of the original).
    const bool was_ok = double(x.need_base) <= double(game::power_obtainable(sh.power, r)) * double(x.health);
    game::res_change_health(sh.power, r, delta);   // 0x51d231: 0x511da0
    sync_combat(sh);
    if ((!was_ok || x.held) && !x.online && game::res_flag8_or_parent_online(sh.power, r)) {   // 0x51d238, 0x51d241, 0x51d24b
        if (x.destroyed) res_restore(sh, r);       // 0x51d261
        if (!x.destroyed) {
            res_quiet_ = true;                     // 0x51d275 … 0x51d284: 0x511a60 with [0x61a9f4] = 1, then 0
            power_engage(sh, r);
            res_quiet_ = false;
            if (x.online) { x.held = false; res_event(sh, lname, 6); }   // 0x51d295: flag 8 off, message 6 (0x510bc0)
            else x.held = true;                    // 0x51d353
        }
    }
    if (x.health == 1.f) res_event(sh, lname, 2);  // 0x51d359: exactly 1.0 → message 2 (the port does not keep 0x400)
}

// repair time of a resource: slider of damage control (res+0x7c) or field 5 of the .SHP line, at least 500 ms (load 0x518900)
double Engine::res_repair_ms(const ShipInst& sh, const std::string& lname) const {
    const auto it = sh.res.find(lname);
    if (it != sh.res.end() && it->second.repair_ms > 0) return it->second.repair_ms;
    for (const auto& r : sh.def.resources) if (lower(r.name) == lname) return std::max(game::kRepairMinMs, double(r.repair_ms));
    return game::kRepairMinMs;
}

// repair callback present? Shield segments (field empty) hang on the parent resource "Shields" (repairShields → 0x51d150 per segment)
bool Engine::res_repairable(const ShipInst& sh, const data::Resource& rd) const {
    if (!rd.repair.empty()) return true;
    if (rd.parent.empty()) return false;
    for (const auto& r : sh.def.resources) if (lower(r.name) == lower(rd.parent)) return !r.repair.empty();
    return false;
}

// repair tick: the original creates an event on damage (0x51db80) and works through the list every 500 ms (0x51ba10 → callback res+0x74).
// Per period (repair time / ship rate) +1 % health (0x51d150 → 0x51d200); grid resources also destroyed ones (only 0x400 skipped, 0x51d1d4). Ships unable to fight: rate 0.1 (0x52b060).
void Engine::tick_repairs() {
    if (now_ < repair_next_) return;
    repair_next_ = now_ + uint32_t(game::kRepairTickMs);
    for (auto& sh : ships_) {
        if (sh.deleted || !sh.combat.alive) continue;
        if (sh.combat.disabled && !sh.repair_disabled_applied) { sh.repair_rate = 0.1; sh.repair_disabled_applied = true; }
        bool had_repairs = false, any_repairs = false;
        for (auto& sy : sh.power.systems) {   // systems: 0x51d030 in the same event tick
            if (!sy.repairing) continue;
            had_repairs = true;
            if (game::system_repair_tick(double(now_), sy.repair_ms, sh.repair_rate, sy.repair_start, sy)) sy.repairing = false;
            else any_repairs = true;
        }
        for (const auto& rd : sh.def.resources) {
            if (!res_repairable(sh, rd)) continue;
            const std::string n = lower(rd.name);
            if (n == "hull" || n == "shields") continue;   // collective resources: in the port hull (Hull Body) or mean of the segments, do not heal twice
            const ResView v = res_view(sh, n);
            auto& st = sh.res[n];
            const int r = sh.power.find(n);
            if (st.repairing || (r >= 0 && sh.power.res[size_t(r)].repairing)) had_repairs = true;
            // grid resources: destroyed ones are repaired too (0x51d1d4 only checks 0x400), 0x51d200 restores them
            if ((r < 0 && v.destroyed) || (r >= 0 && sh.power.res[size_t(r)].detached) || v.health >= 1.0 - 1e-12) {
                st.repairing = false;
                if (r >= 0) {
                    auto& pr = sh.power.res[size_t(r)];
                    pr.repairing = false;
                    // After full repair switch a resource waiting because of a power shortage (flag 8) on again as soon as power is free.
                    const bool parent_ok = pr.parent < 0 || sh.power.res[size_t(pr.parent)].online;
                    if (!pr.detached && !pr.online && pr.held && parent_ok && !space_switch_) {
                        if (pr.destroyed) res_restore(sh, r);
                        if (!pr.destroyed) {
                            res_quiet_ = true;
                            power_engage(sh, r);
                            res_quiet_ = false;
                            if (pr.online) { pr.held = false; res_event(sh, n, 6); }
                        }
                    }
                }
                continue;
            }   // 0x51d1d4: 0x400
            if (!st.repairing) { st.repairing = true; st.repair_last = double(now_); }   // event created: start time (+0x80)
            if (r >= 0) {
                auto& pr = sh.power.res[size_t(r)];
                pr.repairing = true;
                double h = v.health;
                if (game::repair_step(double(now_), res_repair_ms(sh, n), sh.repair_rate, false, st.repair_last, h))
                    res_repair(sh, r, game::kRepairStep);   // 0x51d1e3: 0x51d200(0,01)
                if (pr.health >= 1.f) { st.repairing = false; pr.repairing = false; }
                else any_repairs = true;
                continue;
            }
            double h = v.health;
            if (game::repair_step(double(now_), res_repair_ms(sh, n), sh.repair_rate, v.destroyed, st.repair_last, h)) {
                res_set_health(sh, n, h);
                if (h >= 1.0) { st.repairing = false; res_event(sh, n, 2); continue; }   // 0x51d359: exactly 1.0 after the step → message 2 (0x51d420), once
            }
            any_repairs = true;
        }
        // 0x51b9cf–0x51b9d9: repair list emptied → switch off emergency power automatically (0x410460), powrdown.sfx only for the player ship
        if (had_repairs && !any_repairs) {
            const bool turned_off = game::emergency_off(sh.power);
            if (player_ >= 0 && &sh == &ships_[size_t(player_)]) {
                eng_ui_.emergency = false;
                if (turned_off) play_sound("powrdown.sfx");
            }
        }
    }
}

// alert change (0x52b3c0): remember the level, switch resources (0x52b4d0: listed at this level → on, only listed elsewhere → off)
void Engine::apply_alert(ShipInst& sh, int level) {
    level = std::clamp(level, 0, 2);
    if (sh.alert_set && sh.alert == level) return;   // 0x52b3cc–0x52b3ce: level already set → neither switching nor sound
    sh.alert_set = true;
    sh.alert = level;
    const game::Alert a = static_cast<game::Alert>(sh.alert);
    std::set<std::string> names;
    for (const auto& n : sh.def.red_alert) names.insert(lower(n));
    for (const auto& n : sh.def.yellow_alert) names.insert(lower(n));
    for (const auto& n : names) {
        game::AlertLists l;
        for (const auto& x : sh.def.red_alert) l.red = l.red || lower(x) == n;
        for (const auto& x : sh.def.yellow_alert) l.yellow = l.yellow || lower(x) == n;
        const int act = game::alert_switch(l, a);
        if (act != 0) sh.res[n].enabled = act > 0;
    }
    // power grid: the same switching on the resources and their direct subresources (list flags 0x51abd0)
    for (const auto& [r, on] : game::alert_plan(sh.power, game::alert_flag(a))) {
        if (on) power_engage(sh, r);
        else power_disengage(sh, r);
    }
    // bridge message only for the player ship (0x5280e0 with handle 0x603a20, name through 0x50f6e0 as "%s.sfx"; a new sound replaces the running one, 0x50f7d1); green ends it (0x530230)
    if (player_ >= 0 && &sh == &ships_[size_t(player_)]) {
        cut_sound("bridge");
        if (a != game::Alert::Green && play_sound(a == game::Alert::Red ? "redalrt1.sfx" : "yelalrt1.sfx")) sound_queue_.back().name = "bridge:" + sound_queue_.back().name;
    }
    // 0x512f30: model animation of the level ("red"/"yellow"/"green", e.g. BOP wings, HHC cannons); 0x464ab0 only runs in a net game ([0x601a7c] == 0x1f5)
    set_ship_animation(sh, a == game::Alert::Red ? "red" : a == game::Alert::Yellow ? "yellow" : "green");
    for (size_t i = 0; i < ships_.size(); ++i) if (&ships_[i] == &sh) net_alert_changed(int(i), level);   // 0x52b4c2 → 0x464ab0
}

// 0x510fc0(res, 0): online → nothing; lock of the alert level → message 14–16; parent resource offline → first that one;
// otherwise with activation time +0x98 message 8 (M_DEFAULT_ACTIVATE) and timer (a running one is replaced, 0x51140b), without at once (0x511464).
// flag 1 missing (destroyed) → 0x511a70 restore (0x51131a, return value ignored, without a message of its own), then act…(1).
bool Engine::power_engage(ShipInst& sh, int r, int cb) {
    auto& x = sh.power.res[size_t(r)];
    if (x.online) return true;
    const std::string lname = lower(x.name);
    if (sh.alert_set) {
        const int lock = game::alert_lock(sh.power, r, game::alert_flag(static_cast<game::Alert>(sh.alert)));
        if (lock) { res_event(sh, lname, lock); return true; }
    }
    if (x.parent >= 0 && !sh.power.res[size_t(x.parent)].online) return power_engage(sh, x.parent);
    if (x.destroyed) res_restore(sh, r);
    if (res_act(sh, r, true)) return false;   // callback act…(1) (0x511326) ≠ 0 aborts (0x5114d8, flag 8 stays)
    if (x.activate_ms <= 0 || res_quiet_) {   // 0x51133e: [0x61a9f4] forces the immediate path
        // subresources through 0x511a60 = full path 0x510fc0 (0x5114be): without the immediate switch with their own activation time
        const bool ok = game::res_activate(sh.power, r, act_fn(sh), [this, &sh](int c) { power_engage(sh, c); });
        if (ok && cb) power_callback(sh, cb);   // 0x5114d2: only after a successful switch on
        return ok;
    }
    res_event(sh, lname, 8);
    std::erase_if(sh.power_timers, [r](const ShipInst::PowerTimer& t) { return t.res == r; });
    sh.power_timers.push_back({r, ev_due(uint32_t(x.activate_ms)), cb});
    return false;
}

void Engine::power_callback(ShipInst& sh, int cb) {
    if (cb == 1) cloak_begin(sh);
    if (cb == 2) { transporter_use(sh); power_disengage(sh, sh.power.find("Transporter")); }   // 0x52b240: use (+0x70), then off (0x510e60)
    if (cb == 3) for (size_t i = 0; i < ships_.size(); ++i) if (&ships_[i] == &sh) tractor_activated(int(i));   // 0x5281b0 → 0x5281c0
    if (cb == 4 || cb == 5) eng_transporter_use(sh, cb == 5);   // engineering station 0x410000 / 0x410180
}

// 0x510e60: first the subresources; then only if online (otherwise a running timer also stays, 0x510ea0)
// the callback act…(0): ≠ 0 → stays on, without message (0x510ec0 → 0x510f96); otherwise off with message 7. Both paths discard the
// timer (0x510f96). Message 7 goes through the ancestor with a table (0x510ee5, res_event).
void Engine::power_disengage(ShipInst& sh, int r) {
    const game::Deact d = game::res_deactivate(sh.power, r, act_fn(sh));
    if (d == game::Deact::WasOffline) return;
    if (d == game::Deact::Off) res_event(sh, lower(sh.power.res[size_t(r)].name), 7);
    std::erase_if(sh.power_timers, [r](const ShipInst::PowerTimer& t) { return t.res == r; });
}

// callbacks act… (res+0x6c): 0x518df0 looks up the name from the .SHP (third field) case-insensitively (0x598a60) in the
// table 0x5cd8b8 (0x14 bytes each: function, name); no entry (e.g. actTrans, empty) → no callback. Return true = rejected.
// - handler 0x51bc00: without setactivatehandler (+0x5c) allowed; otherwise procedure +0x64 with (integer on/off), allowed only for
//   an integer ≠ 0 (0x51bc31). If the procedure is missing, the result cell (integer, on/off) stays (0x42ea4b).
// - actShields 0x51bb40: switch 0x5cd770 and on → off; cloaked (ship+0x1cc & 6) → off; without subresources (+0x54) allowed;
//   handler; then act… of all subresources, rejected if one rejects (0x51bbcc).
// - actPhotons 0x51bf30 / actPhasers 0x51bfd0: without subresources allowed; handler; cloaked → off; subresources as above.
// - actLife 0x51c0a0, actImpulse 0x51c0d0, actSensors 0x51c070, actComm 0x51c100, actTractor 0x51c130, actProbe 0x51c160,
//   actDisabler 0x51c190, actWarp 0x51bdd0: handler; on switching on 0x51bc60 (lock time +0x90; only from "Recharge:", which on the
//   CD only weapons with actPhasers/actPhotons have, so without effect here).
// - actCloak 0x51be50: handler; on → 0x51bc60, silently ([0x61a9f4]) primary and secondary weapon and shields off (0x510e70);
//   off → decloak 0x51e810, then primary and secondary weapon and shields on (0x510fc0(res, 0)).
bool Engine::res_act(ShipInst& sh, int r, bool on) {
    if (r < 0 || size_t(r) >= sh.def.resources.size() || size_t(r) >= sh.power.res.size()) return false;
    static const std::array<const char*, 12> kAct = {"actlife", "actshields", "actphotons", "actphasers", "actimpulse", "actsensors",
                                                     "actcomm", "actwarp", "acttractor", "actcloak", "actprobe", "actdisabler"};
    const std::string fn = lower(sh.def.resources[size_t(r)].activate);
    if (std::find(kAct.begin(), kAct.end(), fn) == kAct.end()) return false;
    const auto handler_ok = [&] {
        const auto it = activate_handlers_.find(std::to_string(handle_of(sh)) + ":" + lower(sh.power.res[size_t(r)].name));
        if (it == activate_handlers_.end() || !it->second.s) return true;
        const script::Cell arg = script::Cell::integer(on ? 1 : 0);   // result cell = argument cell (0x51bc1c)
        std::string msg;
        const script::Cell c = it->second.s->call_handler(uint32_t(it->second.proc), {arg}, msg).value_or(arg);
        if (!msg.empty()) log_line(msg);
        return (c.t & 0xF7FF) == script::T_INT && c.v != 0;
    };
    const std::vector<int> children = sh.power.res[size_t(r)].children;
    const auto children_refuse = [&] {
        bool refused = false;
        for (int ch : children) if (res_act(sh, ch, on)) refused = true;   // all subresources, without abort
        return refused;
    };
    if (fn == "actshields") {
        if (space_switch_ && on) return true;
        if (sh.cloaked()) return true;
        if (children.empty()) return false;
        if (!handler_ok()) return true;
        return children_refuse();
    }
    if (fn == "actphotons" || fn == "actphasers") {
        if (children.empty()) return false;
        if (!handler_ok()) return true;
        if (sh.cloaked()) return true;
        return children_refuse();
    }
    if (!handler_ok()) return true;
    if (fn == "actcloak") {
        const int weapons[3] = {sh.power.find(sh.def.primary_name), sh.power.find(sh.def.secondary_name), sh.power.find("Shields")};
        if (on) {
            res_quiet_ = true;
            for (int w : weapons) if (w >= 0) power_disengage(sh, w);
            res_quiet_ = false;
        } else {
            uncloak_ship(sh);
            for (int w : weapons) if (w >= 0) power_engage(sh, w);
        }
    }
    if (fn == "actwarp" && on) {   // 0x51bdd0: 0 → 1.0, otherwise min(wish, 0x53f670 = warp_factor)
        if (sh.warp_desired == 0.f) sh.warp_desired = 1.0f;
        else if (const float mf = float(game::warp_factor(sh.power, r)); mf < sh.warp_desired) sh.warp_desired = mf;
    }
    return false;
}

void Engine::set_space_color(int r, int g, int b) {
    const int idx = (r || g || b) ? hud_index(r, g, b) : 0;
    space_rgb5_ = uint16_t((r & 31) << 10 | (g & 31) << 5 | (b & 31));
    set_space_switch(idx != 0);
}

// 0x52d080: set the switch; for every ship (0x510440) the resource "Shields" (ship+0x358):
// on → switch off (0x510e60) and set flag 8 (even if it was already off), off → switch on (0x511a60 = 0x510fc0(res, 0))
// if 0x51d440 allows it (own flag 8 or an ancestor online or with flag 8).
void Engine::set_space_switch(bool on) {
    space_switch_ = on;
    if (!on) space_rgb5_ = 0;   // 0x5380d3: space colour back to black
    for (auto& sh : ships_) {
        const int r = sh.power.find("Shields");
        if (r < 0) continue;
        if (on) {
            power_disengage(sh, r);
            sh.power.res[size_t(r)].held = true;
        } else if (game::res_flag8_or_parent_online(sh.power, r)) {
            power_engage(sh, r);
        }
    }
}

// 0x5116d0: resource already online → nothing; otherwise immediate path as 0x511464 (subresources without activation time, 0x51182c); then the callback
// 0x51dcb0(ship ECX, kind EDX): timer +0x398 = 0; without Life Support (+0x354) or if it is online, done. Otherwise message of the kind through
// the ancestors (res_event; the child check there applies only to kind 1), then jump table 0x51de74: 17 → 180000 ms (0x2bf20), 18 → 60000,
// 19/20 → 30000 ms, each timer 0x4107d0 with callback 0x51de90 = 0x51dcb0(ship, kind + 1); 21 → +0x1cc |= 0x80000000, no timer.
void Engine::life_support_event(ShipInst& sh, int kind) {
    sh.ls_kind = 0;
    const int r = sh.power.find("life support");
    if (r < 0 || sh.power.res[size_t(r)].online) return;
    res_event(sh, "life support", kind);
    switch (kind) {
    case 17: sh.ls_kind = 18; sh.ls_due = ev_due(180000u); break;
    case 18: sh.ls_kind = 19; sh.ls_due = ev_due(60000u); break;
    case 19: sh.ls_kind = 20; sh.ls_due = ev_due(30000u); break;
    case 20: sh.ls_kind = 21; sh.ls_due = ev_due(30000u); break;
    case 21: sh.crew_dying = true; break;
    default: break;
    }
}

// ship tick 0x51ed10. Bit 31 set (0x51ed80): +0x110 (repair rate) and +0x114 = 0, [0x61a9f4] = 1, all top resources (+0x328)
// except Hull (+0x35c) including children to health 0 (0x511da0(−health)) and destroy (0x511b40), the children first; disable the ship
// (0x52b060), clear the bit, [0x61a9f4] = 0, death hook 0x510260 (among them the script death handler 0x4193d0), for the player 0x5257b0,
// [0x603c9c] = 2 and log 0x5cef74; return from the tick. The ship does not explode (no 0x5260d0).
// Otherwise 0x51eebf: the timer is running but Life Support is missing or online → delete ("updateShip: …"); none is running, Life Support is
// offline and no net game (0x463cd0) → 0x51dcb0(ship, 17).
// Not implemented: +0x114 (meaning open); hook 0x53d660 (control side), 0x526d50, 0x4370f0. The port checks the timer here in
// the ship tick; when the timer list 0x4107d0 runs in the frame of the original is open. The callbacks damResLife 0x51dc70 (starts at once
// on failure) and repairLife 0x51d480 (deletes on restart, "repair: …") are taken over in the port by the same tick one step later.
void Engine::step_life_support(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (sh.crew_dying) {
        sh.repair_rate = 0;
        res_quiet_ = true;
        game::DamageOutcome out;
        out.off = [this, &sh](int rr) { power_disengage(sh, rr); };
        const int hull = sh.power.find("hull");
        auto kill = [&](int r) {
            game::res_change_health(sh.power, r, -double(sh.power.res[size_t(r)].health));
            game::destroy_resource(sh.power, r, sh.combat.disabled || out.ship_disabled, out);
        };
        for (int r = 0; r < int(sh.power.res.size()); ++r) {
            if (sh.power.res[size_t(r)].parent >= 0 || r == hull) continue;
            for (const int c : sh.power.res[size_t(r)].children) kill(c);
            kill(r);
        }
        if (sh.combat.disabled || out.ship_disabled) log_line("Ship " + sh.name + " already disabled");   // 0x52b06e → 0x5cf4c4
        else game::disable_ship(sh.power, out);                                                       // 0x52b060
        const bool newly = apply_outcome(ship, out).newly_disabled;
        sh.crew_dying = false;
        res_quiet_ = false;
        if (newly) ship_disabled_events(ship);
        if (auto it = death_handlers_.find(ship); it != death_handlers_.end() && it->second.s && it->second.proc >= 0)   // 0x4193d0
            it->second.s->call_proc(uint32_t(it->second.proc), {Cell::integer(to_handle(ship))});
        else if (it = death_handlers_.find(-1); it != death_handlers_.end() && it->second.s && it->second.proc >= 0)
            it->second.s->call_proc(uint32_t(it->second.proc), {Cell::integer(to_handle(ship))});
        if (ship == player_) prox_.stage = 0;   // 0x51ee94 → 0x5257b0
        sh.crew_dead = true;
        death_state_ = 2;   // [0x603c9c] = 2 (0x51eea0), without a player check
        log_line("Ship's dead, life support ran out.");   // 0x5cef74
        return;
    }
    if (sh.ls_kind && now_ >= sh.ls_due) life_support_event(sh, sh.ls_kind);   // callback 0x51de90
    const int r = sh.power.find("life support");
    if (sh.ls_kind) {
        if (r < 0 || sh.power.res[size_t(r)].online) { sh.ls_kind = 0; log_line("updateShip: Life support event deleted"); }   // 0x5cef4c
    }
    else if (r >= 0 && !sh.power.res[size_t(r)].online) life_support_event(sh, 17);   // also after the death of the crew: the sequence starts anew
}

void Engine::tick_power_timers() {
    for (auto& sh : ships_) {
        if (sh.power_timers.empty()) continue;
        std::vector<ShipInst::PowerTimer> due;
        std::erase_if(sh.power_timers, [&](const ShipInst::PowerTimer& t) { if (now_ < t.due) return false; due.push_back(t); return true; });
        for (const auto& t : due) {
            const auto& x = sh.power.res[size_t(t.res)];
            if (!x.online && x.destroyed) {   // 0x5116f3: flag 1 missing → do not switch on, message 1 (M_DEFAULT_NOTON)
                // table through the ancestors (0x511708, res_event); with subresources only if no child of the ancestor found
                // is online (0x511729–0x511759). Without a table the default 0x61aa04 (0x511786), not for the player ship.
                bool child_on = false;
                if (x.parent >= 0) {
                    const int e = msg_res(sh, t.res);
                    for (const auto& c : sh.power.res) child_on = child_on || (c.parent == e && c.online);
                }
                if (!child_on) res_event(sh, lower(x.name), 1);
            } else if (!x.online) {   // no act… for the resource itself (0x5116d0)
                // subresources through 0x511a60 with immediate switch [0x61a9f4] = 1 (0x51182c … 0x51185f), then 0 (also in the error path 0x511880)
                const bool quiet = res_quiet_;
                game::res_activate(sh.power, t.res, act_fn(sh), [this, &sh](int c) { res_quiet_ = true; power_engage(sh, c); });
                res_quiet_ = quiet;
            }
            if (t.cb) power_callback(sh, t.cb);   // 0x511a3c: callback at the end in any case
        }
    }
}

// operation of the alert level (0x52b520): only on a real change; the script handler (shipalerthandler) decides (return ≠ 0 = allowed, 0x432820)
bool Engine::request_alert(int ship, int level) {
    if (ship < 0 || size_t(ship) >= ships_.size() || level < 0 || level > 2) return false;
    auto& sh = ships_[size_t(ship)];
    if (sh.alert == level && sh.alert_set) return false;
    if (alert_handler_.s && alert_handler_.proc >= 0) {
        // 0x432820: two arguments {ship handle (0x4312e0), level 1 red/2 yellow/3 green}, through 0x42e9f0 (e.g. genericAlertHandler,
        // 2 parameters); allowed only for an integer ≠ 0 (0x4328cf). The result cell (esp+0x18) is not preset there: if the
        // call fails, the original reads stack leftovers – open, the port then rejects
        std::string msg;
        const auto r = alert_handler_.s->call_handler(uint32_t(alert_handler_.proc),
                                                      {Cell::integer(to_handle(ship)), Cell::integer(uint32_t(level + 1))}, msg);
        if (!msg.empty()) log_line(msg);
        if (!r || !((r->t & 0xF7FF) == script::T_INT && r->v != 0)) return false;
    }
    sh.alert_set = true;
    apply_alert(sh, level);
    return true;
}

// switched on? A resource that the alert change has switched off cannot be used (message 14 red, 15 yellow, 16 green; 0x510fc0)
bool Engine::res_usable(ShipInst& sh, const std::string& lname) {
    const auto it = sh.res.find(lname);
    if (it == sh.res.end() || it->second.enabled) return true;
    res_event(sh, lname, 14 + sh.alert);
    return false;
}


// 0x51e710: without resource "Cloak" (ship+0x368, 0x517ade) nothing; switched on → 0x51e740 at once, otherwise switch on with callback 0x51e740
void Engine::cloak_ship(ShipInst& sh) {
    const int r = sh.power.find("Cloak");
    if (r < 0) return;
    if (sh.power.res[size_t(r)].online) cloak_begin(sh);
    else power_engage(sh, r, 1);
}

// 0x51e740: only without flags 2/4; useCloak (res+0x70 = 0x51c740, table 0x5cdac0) must allow the use. Then net message 0x18
// (0x4646f0), flags 8/0x10 off, 2 on and sound cloak.efx (0x51e7d0).
void Engine::cloak_begin(ShipInst& sh) {
    const int r = sh.power.find("Cloak");
    if (r < 0 || (sh.cloak & 6)) return;
    cloak_weapons(sh, false);   // useCloak 0x51c740 → 0x51c6a0
    // gate 0x51c270(res, 0, 1): state 0x51c470 – destroyed 5, off 1 (activation running: 8), otherwise 0. Lock flags 0x10/0x1000000 are only
    // set by a lock time (+0x90, "Recharge: Cloak") or the fire tick of the banks; no .SHP of the CD has one for Cloak.
    const int st = res_gate_state(sh, "cloak");
    bool blocked = st != 0;
    if (st) res_gate_reject(sh, "cloak", st);
    else if (auto it = use_handlers_.find(std::to_string(handle_of(sh)) + ":cloak"); it != use_handlers_.end() && it->second.s && it->second.proc >= 0) {
        // script handler (+0x58) with handle 0 through 0x42e9f0; result cell = argument cell (0x51c420), allowed only for an integer ≠ 0 (0x51c432)
        const script::Cell arg = script::Cell::integer(0);
        std::string msg;
        const script::Cell c = it->second.s->call_handler(uint32_t(it->second.proc), {arg}, msg).value_or(arg);
        if (!msg.empty()) log_line(msg);
        blocked = !((c.t & 0xF7FF) == script::T_INT && c.v != 0);
    }
    if (blocked) {   // 0x51c6f0: on again silently and without activation time
        cloak_weapons(sh, true);
        return;
    }
    net_own_event(handle_of(sh), 0x18, "1");   // 0x51e75f → 0x4646f0
    sh.cloak = (sh.cloak & ~0x18u) | 2u;
    play_cloak_sound(sh, "cloak");
}

// 0x51e7d0 → 0x50f7b0: release the old sound on handle ship+0x1b0 (0x530230), create a new one and store it there. Port: without spatial sound
// (0x530e10 position, 0x46fd40) like tbm/tbmoff; the handle is one channel per ship so that 0x51e8b0 can end the sound.
// 0x53f390: end the running sound in the ship sound slot +0x1b8 (0x530230), create a new one there (0x50f6e0: player ship "%s.sfx" stereo,
// otherwise "%s.efx" through 0x46fd40 in the displayed sector with distance attenuation). Only the warp functions use the slot.
void Engine::play_warp_sound(const ShipInst& sh, const char* name) {
    const int h = handle_of(sh);
    const std::string ch = "warp" + std::to_string(h);
    cut_sound(ch);
    if (h == player_) {
        if (play_sound(std::string(name) + ".sfx")) sound_queue_.back().name = ch + ":" + lower(name);
    } else {
        play_spatial_sound(name, {float(sh.flight.pos[0]), float(sh.flight.pos[1]), float(sh.flight.pos[2])}, sh.system, ch);
    }
}

void Engine::play_cloak_sound(const ShipInst& sh, const char* name) {
    const std::string ch = "cloak" + std::to_string(handle_of(sh));
    cut_sound(ch);
    if (play_sound(name)) sound_queue_.back().name = ch + ":" + sound_queue_.back().name;
}

// 0x51e810: without "Cloak" or with flag 8/0x10 nothing; flags 2/4 off, flag 8 on (node visible 0x57d3f0), sound decloak.efx,
// switch off resource "Cloak" (0x510e60). Its actCloak(0) switches weapons and shields on again (0x51bed0, res_act).
void Engine::uncloak_ship(ShipInst& sh) {
    const int r = sh.power.find("Cloak");
    if (r < 0 || (sh.cloak & 0x18)) return;
    net_own_event(handle_of(sh), 0x18, "0");   // 0x51e82d → 0x4646f0
    sh.cloak &= ~6u;
    sh.cloak |= 8u;
    play_cloak_sound(sh, "decloak");
    power_disengage(sh, r);
}

// 0x51c6a0 / 0x51c6f0: silently (0x61a9f4) primary and secondary weapon and shields (ship+0x33c, +0x340, +0x358) off or on without activation time
void Engine::cloak_weapons(ShipInst& sh, bool on) {
    const int weapons[3] = {sh.power.find(sh.def.primary_name), sh.power.find(sh.def.secondary_name), sh.power.find("Shields")};
    res_quiet_ = true;
    for (int w : weapons) if (w >= 0) { if (on) power_engage(sh, w); else power_disengage(sh, w); }
    res_quiet_ = false;
}

// 0x51e8b0: fully cloaked – opacity 0 (0x57d3c0), flags 2/8/0x10 off, 4 on, node hidden (0x57d3e0), stop the running cloak sound
// ship+0x1b0 (0x530230). Is also called by loadship2 with flag 4 (0x513053), there without switching on a resource or switching off weapons.
void Engine::cloak_complete(ShipInst& sh) {
    sh.cloak_alpha = 0.f;
    sh.cloak = (sh.cloak & ~0x1au) | 4u;
    cut_sound("cloak" + std::to_string(handle_of(sh)));
}

// 0x51f3f9 (in 0x51ed10 per ship and frame, without flag 1): flag 2 → below 0.05 fully cloaked (0x51e8b0: opacity 0, flags 2/8/0x10 off,
// 4 on, node hidden 0x57d3e0), otherwise −0.0125; flag 8 → from 0.95 on fully visible (0x51e900: opacity 1, flags 2/4/8 off, 0x10 on, end sound +0x1b0),
// otherwise +0.0125 (0x51f830 → 0x57d3a0, float). Display: SceneModel::opacity, flag 4 hides the node.
// After that (0x51f465, all branches): with "Cloak" (ship+0x368) cloaked (flag 4) → +0x430 = 0, +0x434 += dt; otherwise +0x430 += dt, +0x434 = 0
// (dt = 0x4a9b60, added as float).
void Engine::step_cloak(ShipInst& sh) {
    if (!sh.combat.alive) return;
    if (sh.cloak & 2) {
        if (double(sh.cloak_alpha) < 0.05) cloak_complete(sh);
        else sh.cloak_alpha += -0.0125f;
    } else if (sh.cloak & 8) {
        if (!(double(sh.cloak_alpha) < 0.95)) { sh.cloak_alpha = 1.f; sh.cloak = (sh.cloak & ~0xeu) | 0x10u; cut_sound("cloak" + std::to_string(handle_of(sh))); }
        else sh.cloak_alpha += 0.0125f;
    }
    if (sh.power.find("Cloak") < 0) return;
    constexpr double dt = 1.0 / game::kTicksPerSecond;
    if (sh.cloak & 4) { sh.time_uncloaked = 0; sh.time_cloaked = float(double(sh.time_cloaked) + dt); }
    else { sh.time_uncloaked = float(double(sh.time_uncloaked) + dt); sh.time_cloaked = 0; }
}

} // namespace sfa::engine
