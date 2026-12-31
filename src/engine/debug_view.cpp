#include "engine/debug_view.hpp"

#include "game/combat.hpp"
#include "game/flight.hpp"
#include "game/power.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace sfa::engine {

namespace {

std::string fmt(const char* f, double a) { char b[64]; std::snprintf(b, sizeof b, f, a); return b; }
std::string pct(double v) { return fmt("%.1f %%", v * 100.0); }
std::string yes(bool b) { return b ? "yes" : "no"; }

std::string ship_ref(const ShipList& ships, int i) {
    if (i < 0) return "-";
    if (size_t(i) >= ships.size()) return std::to_string(i) + " (invalid)";
    return std::to_string(i) + " " + ships[size_t(i)].name;
}

DebugShip describe(const ShipList& ships, int i, int player) {
    const ShipInst& s = ships[size_t(i)];
    DebugShip d;
    d.index = i;
    d.title = (i == player ? "Own: " : "") + (s.name.empty() ? s.def.id : s.name) + (s.deleted ? " (deleted)" : "");
    auto add = [&](const char* g, std::string l, std::string v, bool a = false) { d.rows.push_back({g, std::move(l), std::move(v), a}); };

    add("General", "Index", std::to_string(i));
    add("General", "Name", s.name);
    add("General", "Ship file", s.def.id + (s.def.klass.empty() ? "" : " (" + s.def.klass + ")"));
    add("General", "System", s.system);
    add("General", "Friend", yes(s.friendly));
    add("General", "Hidden / deleted", yes(s.hidden) + " / " + yes(s.deleted));
    add("General", "Cloaked", yes(s.cloaked()));
    add("General", "Cloak", std::to_string(s.cloak) + " / " + std::to_string(s.cloak_alpha));
    add("General", "Alert level", s.alert_set ? std::string(s.alert == 0 ? "red" : s.alert == 1 ? "yellow" : "green") : "not set");

    const auto& f = s.flight;
    char b[160];
    std::snprintf(b, sizeof b, "%.0f  %.0f  %.0f", f.pos[0], f.pos[1], f.pos[2]);
    add("Flight", "Position", b);
    add("Flight", "Speed", fmt("%.2f", game::speed(f)) + " / " + fmt("%.0f", s.def.max_velocity));
    add("Flight", "Desired speed z", fmt("%.1f", double(f.target_vel[2])));
    std::snprintf(b, sizeof b, "%.4f  %.4f  %.4f", f.ang[0], f.ang[1], f.ang[2]);
    add("Flight", "Rotation (pitch, yaw, roll)", b);

    const auto& c = s.combat;
    add("Combat", "State", !c.alive ? "destroyed" : c.disabled ? "disabled" : "operational");
    add("Combat", "Hull", pct(c.hull));
    std::snprintf(b, sizeof b, "%.0f  %.0f  %.0f  %.0f  %.0f  %.0f", c.shield[0] * 100, c.shield[1] * 100, c.shield[2] * 100, c.shield[3] * 100, c.shield[4] * 100, c.shield[5] * 100);
    add("Combat", "Shields per side (%)", b);
    add("Combat", "Disabler", pct(c.disabler));
    add("Combat", "Disable mode", yes(c.disable_mode));
    add("Combat", "Torpedos", std::to_string(c.torpedoes) + " / " + std::to_string(s.def.num_torpedoes));
    auto banks = [](const std::vector<game::Bank>& v) { int z = 0; for (const auto& k : v) z += k.destroyed; return std::to_string(v.size()) + " (" + std::to_string(z) + " destroyed)"; };
    add("Combat", "Phaser banks", banks(c.phaser_banks));
    add("Combat", "Torpedo tubes", banks(c.photon_banks));
    add("Combat", "Target", ship_ref(ships, c.target));
    {   // ship+0x440: kind 1 resource, 2 system, 3 named area
        std::string st = "-"; const auto& t = s.subtarget; const int o = t.type == 3 ? c.target : t.owner;
        if (t.type != 0 && o >= 0 && size_t(o) < ships.size()) {
            const auto& w = ships[size_t(o)]; const size_t k = size_t(t.idx);
            if (t.type == 1 && k < w.power.res.size()) st = "resource " + w.power.res[k].name;
            if (t.type == 2 && k < w.power.systems.size()) st = "system " + w.power.systems[k].name;
            if (t.type == 3 && k < w.subtargets.size()) st = "section " + w.subtargets[k].name;
        }
        add("Combat", "Sub target", st);
    }
    add("Combat", "Tractor holds / held by", ship_ref(ships, c.tractor_target) + " / " + ship_ref(ships, c.tractored_by));

    const auto& n = s.power;
    for (const auto& g : n.gens)
        add("Power", "Generator " + g.name, std::to_string(g.used) + " / " + std::to_string(g.max) + ", efficiency " + pct(g.eff));
    for (size_t r = 0; r < n.res.size(); ++r) {
        const auto& pr = n.res[r];
        if (pr.conns.empty() && pr.need_base == 0) continue;
        bool pending = false;
        for (const auto& t : s.power_timers) pending = pending || t.res == int(r);
        std::string lists;
        if (pr.alert & 0x10000) lists += "R";
        if (pr.alert & 0x20000) lists += "G";
        if (pr.alert & 0x40000) lists += "Gr";
        std::snprintf(b, sizeof b, "demand %d, allocation %d, delivered %d, health %.1f %%%s%s%s%s", pr.need, pr.alloc, game::power_delivered(n, int(r)),
                      pr.health * 100.0, pr.online ? "" : ", off", pending ? ", activating" : "", pr.repairing ? ", repair" : "",
                      lists.empty() ? "" : (", alert " + lists).c_str());
        add("Power", pr.name, b);
    }

    add("Resources", "Repair rate", fmt("%.2f", s.repair_rate));
    for (const auto& [name, r] : s.res) {
        std::string v = pct(r.health);
        if (!r.enabled) v += ", off";
        if (r.destroyed) v += ", destroyed";
        if (r.repairing) v += ", repair";
        add("Resources", name, v);
    }

    for (const auto& y : s.power.systems)   // system damage +0x20 / hit points +0x24
        add("Systems", y.name, fmt("%d", y.damage) + " / " + fmt("%d", y.hit_points) + (y.flags & 0x400 ? ", fully damaged" : ""));
    add("General", "Hit zones (.dmg)", fmt("%d", int(s.zones.zones.size())));
    add("AI", "Personality R / H / N", fmt("%.2f", s.def.personality[0]) + " / " + fmt("%.2f", s.def.personality[1]) + " / " + fmt("%.2f", s.def.personality[2]));
    add("AI", "Command (shipaction)", s.ai_action.empty() ? "-" : s.ai_action);
    add("AI", "Command target", ship_ref(ships, s.ai_target));
    std::string en;
    for (int e : s.enemies) en += (en.empty() ? "" : ", ") + ship_ref(ships, e);
    add("AI", "Enemy list", en.empty() ? "-" : en);
    add("AI", "Immovable", yes(s.immovable));
    add("AI", "Behaviour in the port", i == player ? "player" : s.ai_action == "off" ? "paused (Off)" : "plan tree AI", false);
    return d;
}

} // namespace

std::vector<DebugShip> debug_ships(const ShipList& ships, int player) {
    std::vector<DebugShip> out;
    if (player >= 0 && size_t(player) < ships.size()) out.push_back(describe(ships, player, player));
    for (size_t i = 0; i < ships.size(); ++i)
        if (int(i) != player) out.push_back(describe(ships, int(i), player));
    return out;
}

std::vector<DebugAi> debug_ai(const ShipList& ships, int player, bool plan_ai) {
    std::vector<DebugAi> out;
    for (size_t k = 0; k < ships.size(); ++k) {
        const int i = int(k);
        const ShipInst& s = ships[k];
        if (i == player || s.deleted) continue;
        DebugAi a;
        a.index = i;
        a.ship = std::to_string(i) + " " + (s.name.empty() ? s.def.id : s.name);
        a.system = s.system;
        a.command = s.ai_action.empty() ? "-" : s.ai_action;
        const bool active = s.combat.alive && !s.combat.disabled;
        // order as Engine::step_ai
        if (s.cam_follow.on) a.plan = "camera follows";
        else if (s.ai_goto.on) a.plan = "GoToPlan";
        else if (!active) a.plan = "-";
        else if (s.ai_action == "off") a.plan = "off (paused)";
        else if (s.ai_follow.on) a.plan = "FollowPlan";
        else if (s.ai_stop.on) a.plan = "Stop";
        else if (s.ai_action == "xstop") a.plan = "XStop";
        else if (s.ai_action == "xfollow" || s.ai_action == "xsameplace") a.plan = "XFollowPlan";
        else if (s.ai_action == "shootphoton1xat") a.plan = "ShootPhoton1xPlan";
        else if (s.ai_action == "shootphaser1xat") a.plan = "ShootPhaser1xPlan";
        else if (s.ai_action == "shootphaser1xatobject") a.plan = "ShootPhaser1xAtObjectPlan";
        else if (s.ai_action == "shootphoton1xatobject") a.plan = "ShootPhoton1xAtObjectPlan";
        else if (s.ai_action == "blindlyshoot") a.plan = "BlindlyShootPlan";
        else if (s.ai_coast.on) a.plan = "CoastThenStop";
        else if (s.ai_fly.on) a.plan = "FlyInDirectionPlan";
        else if (s.immovable) a.plan = "immovable";
        else if (s.ai_action.empty()) a.plan = "no plan (+0x40c = 0)";
        else if (plan_ai && s.ai_action == "attack") a.plan = "plan tree PRoot";
        else if (plan_ai && s.ai_action == "orbitship") a.plan = "plan tree Orbit";
        else if (plan_ai && s.ai_action == "flee") a.plan = "plan tree Flee";
        else if (plan_ai && s.ai_action == "tailgunner") a.plan = "plan tree TailGunnerPlan";
        else if (plan_ai && s.ai_action == "ramattack") a.plan = "plan tree RamAttackPlan";
        else if (plan_ai && s.ai_action == "shootat") a.plan = "plan tree JustShoot";
        else if (plan_ai && s.ai_action == "waitafar") a.plan = "plan tree WaitAfar";
        else if (plan_ai && s.ai_action == "wait") a.plan = "plan tree WaitClose";
        else if (plan_ai && s.ai_action == "waitmid") a.plan = "plan tree WaitMid";
        else if (plan_ai && s.ai_action == "stopandface") a.plan = "plan tree StopAndFace";
        else if (plan_ai && s.ai_action == "fleeobject") a.plan = "plan tree FleeObjectPlan";
        else if (plan_ai && s.ai_action == "attackobject") a.plan = "plan tree AttackObjectPlan";
        else if (plan_ai && s.ai_action == "buzzaroundship") a.plan = "plan tree BuzzAroundShipPlan";
        else if (plan_ai && s.ai_action == "followpattern") a.plan = "plan tree FollowPattern";
        else if (plan_ai && s.ai_action == "hidebehindplanet") a.plan = "plan tree HideBehindPlanetPlan";
        else if (plan_ai && s.ai_action == "flytoobjectthenaioff") a.plan = "plan tree FlyToObjectThenAIOffPlan";
        else if (plan_ai && s.ai_action == "hitobject") a.plan = "plan tree HitObjectAtSpecifiedTimePlan";
        else if (plan_ai && s.ai_action == "orbitobject") a.plan = "plan tree OrbitObject";
        else if (plan_ai && s.ai_action == "waitinorbit") a.plan = "plan tree WaitInOrbit";
        else if (plan_ai && (s.ai_action == "followobject" || s.ai_action == "crashintoobject")) a.plan = "plan tree FollowObjectPlan";
        else if (plan_ai && s.ai_action == "stickto") a.plan = "plan tree StickToTargetShipPlan";
        else if (plan_ai && s.ai_action == "dumbattack") a.plan = "plan tree DumbAttackPlan";
        else if (plan_ai && s.ai_action == "faceandshoot") a.plan = "plan tree FaceAndShootPlan";
        else if (plan_ai && s.ai_action == "spinandshoot") a.plan = "plan tree SpinAndShootPlan";
        else if (plan_ai && s.ai_action == "followandshoot") a.plan = "plan tree FollowAndShoot";
        else if (s.ai_action == "attack" || s.ai_action == "follow" || s.ai_action == "orbit" || s.ai_action == "orbitship" || s.ai_action == "flee" || s.ai_action == "fleeobject") {
            a.plan = s.ai_action + ", simplified"; a.plan_assumed = true;
        } else { a.plan = s.ai_action + ", not rebuilt"; a.plan_assumed = true; }
        const int t = s.combat.target >= 0 ? s.combat.target : s.ai_target;
        a.target = ship_ref(ships, t);
        a.distance = a.stage = "-";
        if (t >= 0 && size_t(t) < ships.size() && ships[size_t(t)].system == s.system) {
            const auto& p = s.flight.pos;
            const auto& q = ships[size_t(t)].flight.pos;
            const game::Vec3 me{p[0], p[1], p[2]}, him{q[0], q[1], q[2]};
            a.distance = fmt("%.0f", std::hypot(q[0] - p[0], q[1] - p[1], q[2] - p[2]));
            a.stage = std::to_string(game::range_stage(game::surface_gap_sq(me, him, s.radius, ships[size_t(t)].radius)));
        }
        a.alert = s.alert_set ? std::string(s.alert == 0 ? "red" : s.alert == 1 ? "yellow" : "green") : "-";
        a.speed = fmt("%.1f", game::speed(s.flight));
        a.state = !s.combat.alive ? "destroyed" : s.combat.disabled ? "disabled" : s.cloaked() ? "cloaked" : "ready";
        out.push_back(std::move(a));
    }
    return out;
}

std::vector<std::string> debug_plan_lines(const game::PlanAgent& a, size_t n) {
    std::vector<std::string> out;
    std::string path;
    for (const game::PlanNode* p = a.root(); p; p = p->running) path += (path.empty() ? "" : " > ") + p->name;
    out.push_back(path.empty() ? "no plan" : path);
    for (size_t i = a.log.size() > n ? a.log.size() - n : 0; i < a.log.size(); ++i) out.push_back(a.log[i]);
    return out;
}

std::vector<DebugScript> debug_scripts(const script::ScriptHost& host) {
    std::vector<DebugScript> out;
    for (size_t k = 0; k < host.count(); ++k) {
        const script::Script& sc = *host.at(k);
        DebugScript d;
        d.name = sc.name;
        const uint16_t f = sc.flags();
        std::string st = sc.done() ? "finished" : "running";
        if (f & script::Script::F_WAIT) st = "waiting (time)";
        if (f & script::Script::F_CHILD) st = "halted (dialog/child)";
        if (f & script::Script::F_SPAWN) st = "waiting for spawn";
        if (f & script::Script::F_PAUSE) st += ", pause";
        char b[48];
        std::snprintf(b, sizeof b, " (Flags 0x%x)", unsigned(f));
        d.state = st + b;
        d.proc = sc.current_proc();
        std::snprintf(b, sizeof b, "%06x", unsigned(sc.ip()));
        d.ip = b;
        d.stack = std::to_string(sc.stack_size());
        d.links = std::string("parent ") + (sc.parent ? sc.parent->name : "-") + ", child " + (sc.child ? sc.child->name : "-");
        std::string t = sc.describe_triggers();
        for (size_t a = 0, e; a < t.size(); a = e + 1) {
            e = t.find('\n', a);
            if (e == std::string::npos) e = t.size();
            if (e > a) d.triggers.push_back(t.substr(a, e - a));
        }
        if (sc.pending()) d.triggers.push_back("  queued calls: " + std::to_string(sc.pending()));
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<std::string> debug_timer_lines(const std::vector<Engine::DebugTimer>& timers, uint32_t now) {
    std::vector<std::string> out;
    for (const auto& t : timers) {
        std::string proc = "?";
        if (t.s && t.proc < t.s->file().procs.size()) proc = t.s->file().procs[t.proc].name;
        char b[64];
        std::snprintf(b, sizeof b, "in %.2f s: ", (double(t.due) - double(now)) / 1000.0);
        out.push_back(b + (t.s ? t.s->name : std::string("?")) + " " + proc);
    }
    return out;
}

std::vector<std::string> debug_extvar_lines(const script::ScriptHost& host) {
    std::vector<std::string> out;
    for (const auto& [name, c] : host.extvars) {
        std::string v;
        const auto s = host.extstrings.find(name);
        if (c.t == script::T_DSTR) v = "\"" + (s != host.extstrings.end() ? s->second : std::string()) + "\"";
        else if (c.t == script::Cell::real(0).t) v = fmt("%.3f", double(c.f()));
        else v = std::to_string(int32_t(c.v));
        out.push_back(name + " = " + v);
    }
    return out;
}

uint32_t DebugClock::advance(uint32_t real_ms) {
    if (!started_) { started_ = true; last_real_ = real_ms; game_ = real_ms; return game_; }
    const uint32_t dt = real_ms - last_real_;
    last_real_ = real_ms;
    if (!paused_) game_ += dt;
    else { game_ += uint32_t(steps_) * kStepMs; steps_ = 0; }
    return game_;
}

} // namespace sfa::engine

// ---- tab "Mission" ----

namespace sfa::engine {

std::vector<Engine::DebugHandler> Engine::debug_handlers() const {
    std::vector<DebugHandler> v;
    auto add = [&](const char* k, std::string key, const script::Script* s, int p) { if (s) v.push_back({k, std::move(key), s, p}); };
    auto ship = [&](int h) { return h < 0 ? std::string("all") : size_t(h) < ships_.size() ? ships_[size_t(h)].name + " (" + std::to_string(h) + ")" : std::to_string(h); };
    for (const auto& [h, x] : death_handlers_) add("Death", ship(h), x.s, x.proc);
    for (const auto& [h, x] : damage_handlers_) add("Damage", ship(h), x.s, x.proc);
    for (const auto& [h, x] : disable_handlers_) add("Disabled", ship(h), x.s, x.proc);
    for (const auto& [h, x] : scan_handlers_) add("Scan", ship(h), x.s, x.proc);
    for (const auto& [k, x] : use_handlers_) add("Use", k, x.s, x.proc);
    for (const auto& [k, x] : activate_handlers_) add("Activate", k, x.s, x.proc);
    for (const auto& [k, x] : sys_handlers_) { add("System entry", k, x.s, x.begin); add("System exit", k, x.s, x.exit); }
    add("Before warp", "", warp_pre_.s, warp_pre_.proc);
    add("Warp success", "", warp_success_.s, warp_success_.proc);
    add("Warp complete", "", warp_complete_.s, warp_complete_.proc);
    add("Entry (default)", "", default_enter_.s, default_enter_.proc);
    add("Exit (default)", "", default_exit_.s, default_exit_.proc);
    add("Alert level", "", alert_handler_.s, alert_handler_.proc);
    add("End of medium", "", media_cb_.s, media_cb_.proc);
    add("Leave mission", "", exit_cb_script_, exit_cb_proc_);
    for (int k = 0; k < 256; ++k) add("Key", k >= 32 && k < 127 ? std::string(1, char(k)) : std::to_string(k), keys_[k].s, int(keys_[k].proc));
    add("Key", "default", default_key_.s, int(default_key_.proc));
    v.erase(std::remove_if(v.begin(), v.end(), [](const DebugHandler& h) { return h.proc < 0; }), v.end());
    return v;
}

std::vector<Engine::DebugBillboard> Engine::debug_billboards() const {
    std::vector<DebugBillboard> v;
    for (const auto& b : billboards_) v.push_back({b.name, b.text, b.color});
    return v;
}

std::string debug_goal_state(int state) {
    return std::to_string(state) + (state == 1 ? " grey" : state == 2 ? " green" : state == 3 ? " red" : "");
}

std::vector<DebugGoal> debug_goals(const ShipList& ships) {
    std::vector<DebugGoal> v;
    for (const auto& s : ships)
        for (const auto& o : s.objectives) v.push_back({s.name, o.id, o.text, debug_goal_state(o.state), o.visible});
    return v;
}

std::vector<std::string> debug_handler_lines(const std::vector<Engine::DebugHandler>& hs, const ShipList&) {
    std::vector<std::string> v;
    for (const auto& h : hs) {
        const auto& procs = h.s->file().procs;
        const std::string p = size_t(h.proc) < procs.size() ? procs[size_t(h.proc)].name : "#" + std::to_string(h.proc);
        v.push_back(h.kind + (h.key.empty() ? "" : " " + h.key) + " → " + p + "  [" + h.s->name + "]");
    }
    return v;
}

std::vector<std::string> debug_billboard_lines(const std::vector<Engine::DebugBillboard>& bs) {
    std::vector<std::string> v;
    for (const auto& b : bs) v.push_back(b.name + " (colour " + std::to_string(b.color) + "): " + b.text);
    return v;
}

DebugLookup debug_lookup(const script::Script& s, const script::ScriptHost& host) {
    return [&s, &host](const std::string& t) -> std::string {
        if (t.size() > 1 && t[0] == 'g') return s.debug_global_text(uint32_t(std::stoul(t.substr(1))));
        if (t.size() > 1 && t[0] == '$') {
            const auto it = host.extvars.find(t.substr(1));
            if (it == host.extvars.end()) return {};
            if (it->second.t == script::T_DSTR) { const auto x = host.extstrings.find(it->first); return "\"" + (x != host.extstrings.end() ? x->second : "") + "\""; }
            return std::to_string(int32_t(it->second.v));
        }
        return {};
    };
}

std::string debug_annotate(const std::string& text, const DebugLookup& live) {
    if (!live) return text;
    std::vector<std::string> seen;
    for (size_t i = 0; i < text.size(); ++i) {
        const bool word_start = i == 0 || !(std::isalnum((unsigned char)text[i - 1]) || text[i - 1] == '_');
        size_t j = i + 1;
        if (text[i] == 'g' && word_start && j < text.size() && std::isdigit((unsigned char)text[j])) {
            while (j < text.size() && std::isdigit((unsigned char)text[j])) ++j;
            if (j < text.size() && (std::isalpha((unsigned char)text[j]) || text[j] == '_')) continue;
        } else if (text[i] == '$') {
            while (j < text.size() && (std::isalnum((unsigned char)text[j]) || text[j] == '_')) ++j;
            if (j == i + 1) continue;
        } else continue;
        const std::string t = text.substr(i, j - i);
        if (std::find(seen.begin(), seen.end(), t) == seen.end()) seen.push_back(t);
        i = j - 1;
    }
    std::string extra;
    for (const auto& t : seen) {
        const std::string v = live(t);
        if (!v.empty()) extra += (extra.empty() ? "" : ", ") + t + "=" + v;
    }
    return extra.empty() ? text : text + "   [" + extra + "]";
}

namespace {

std::string conds_text(const std::vector<std::string>& c) {
    std::string s;
    for (const auto& x : c) s += (s.empty() ? "  if " : " and ") + x;
    return s;
}

void add_callers(const script::ScriptAnalysis& a, const std::string& proc, const DebugLookup& live, int depth, int max_depth,
                 std::vector<std::string>& seen, std::vector<std::string>& out) {
    if (depth > max_depth) return;
    seen.push_back(proc);
    bool any = false;
    std::vector<std::string> done;   // run identical triggers (e.g. 15 mine death handlers) only once
    for (size_t i = 0; i < a.refs.size(); ++i) {
        const auto& r = a.refs[i];
        if (r.to != proc) continue;
        any = true;
        const std::string what = r.stmt + conds_text(r.conds);
        if (std::find(done.begin(), done.end(), what) != done.end()) continue;
        done.push_back(what);
        std::string same;
        int n = 0;
        for (size_t k = i + 1; k < a.refs.size(); ++k)
            if (a.refs[k].to == proc && a.refs[k].stmt + conds_text(a.refs[k].conds) == what) { ++n; if (n <= 3) same += ", " + a.refs[k].from; }
        if (n > 3) same += ", …";
        const bool loop = std::find(seen.begin(), seen.end(), r.from) != seen.end();
        out.push_back(std::string(size_t(2 * depth), ' ') + "← " + r.from + ": " + debug_annotate(what, live) + (loop ? "  (cycle)" : "")
                      + (n ? "  (likewise " + std::to_string(n) + " more" + same + ")" : ""));
        if (!loop) add_callers(a, r.from, live, depth + 1, max_depth, seen, out);
    }
    if (!any) out.push_back(std::string(size_t(2 * depth), ' ') + "← (engine calls " + proc + " by name)");
    seen.pop_back();
}

} // namespace

std::vector<std::string> debug_callers(const script::ScriptAnalysis& a, const std::string& proc, const DebugLookup& live) {
    std::vector<std::string> out, seen;
    add_callers(a, proc, live, 0, 0, seen, out);
    return out;
}

std::vector<DebugGoalChain> debug_goal_chains(const script::ScriptAnalysis& a, const DebugLookup& live, int depth) {
    std::vector<DebugGoalChain> v;
    auto unq = [](std::string s) { return s.size() >= 2 && s.front() == '\'' && s.back() == '\'' ? s.substr(1, s.size() - 2) : s; };
    for (const auto& u : a.objectives) {
        const std::string id = u.op == "shipdeleteobjectives" ? "(all)" : u.args.size() > 1 ? unq(u.args[1]) : "?";
        auto it = std::find_if(v.begin(), v.end(), [&](const DebugGoalChain& c) { return c.id == id; });
        if (it == v.end()) { v.push_back({id, {}}); it = v.end() - 1; }
        std::string what;
        const std::string val = u.args.size() > 2 ? u.args.back() : "";
        if (u.op == "shipaddobjective") what = "create, visible " + val;
        else if (u.op == "setobjectivestate") what = "state " + (val.size() == 1 && std::isdigit((unsigned char)val[0]) ? debug_goal_state(val[0] - '0') : val);
        else if (u.op == "setobjectivevisible") what = "visible " + val;
        else what = "delete";
        it->lines.push_back(what + " in " + u.proc + (u.via.empty() ? "" : " (via " + u.via + ")") + debug_annotate(conds_text(u.conds), live));
        std::vector<std::string> seen;
        add_callers(a, u.proc, live, 1, depth, seen, it->lines);
    }
    return v;
}

} // namespace sfa::engine
