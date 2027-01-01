// Controls: keys, mouse and actions of the original (hail, scan, probe, throttle …)
#include <sstream>
#include "engine/engine.hpp"
#include "render/text.hpp"
#include "engine/engine_internal.hpp"

namespace sfa::engine {

using script::Cell;

// ------------------------------------------------------------------ actions
namespace {
// 0x43aeb0…0x43afd0 (forward) and 0x43aff0…0x43b110 (backward, sign −): +0x2e4 = +0x2f4 · factor (floats 0x5a6170 ff.);
// the manual names 10 % to 100 % in steps of ten, the exe has these steps
constexpr float kThrottleSteps[10] = {0.1f, 0.2f, 0.25f, 0.3333333432674408f, 0.5f, 0.6666666865348816f, 0.75f, 0.8f, 0.9f, 1.0f};
}

// scan: use handler "Sensors" (pre-check with target), then the scan handler of the player's ship (shipsetscan) with the target
void Engine::scan_target() {
    auto& me = ships_[size_t(player_)];
    const int t = me.combat.target;
    if (t < 0 || size_t(t) >= ships_.size() || ships_[size_t(t)].system != me.system) { log_line("scan: no target"); return; }
    if (const auto r = me.res.find("sensors"); r != me.res.end() && (!r->second.enabled || r->second.health <= 0)) { log_line("scan: sensors down"); return; }
    if (!use_allowed("sensors", t)) return;
    // shipsetunscannable (bit 0x10000000 in +0x1cc, setter 0x52b6c0) is read by the original (search for masks with bit 28 on +0x1cc) only in 0x51e270 (mask 0x12400005, 0x51e2b1): such a
    // target is dropped in the ship tick (space/combat.cpp), the scan itself does not test the bit
    log_line("target scanned: " + ships_[size_t(t)].name);
    if (auto it = scan_handlers_.find(player_); it != scan_handlers_.end() && it->second.s && it->second.proc >= 0)
        it->second.s->invoke(uint32_t(it->second.proc), {Cell::integer(to_handle(t))});
}

// probe: useProbe 0x51c780 → use handler 0x51c270 (success = 0) sets ship+0x1cc |= 0x10000 (0x51c8ac), the ship tick
// then starts 0x51e960 (0x51ef27): without torpedoes (ship+0x182 == 0, 0x51e977) message kind 17 (0x51e9d7, M_PROBE_EMPTY), otherwise
// probe object (0x515010) and one torpedo less (0x51eb78, the same counter as the photon shot 0x51f08c; manual p. 60).
// limit: probe list (probe resource +0xb0) with ≥ 5 entries (0x51ea68) → window "Computer" / "Too many probes launched"
// (SDB 0x221/0x222 → 0x40b6b0) and sound beeper (0x44cd60). An entry is only dropped when the probe is deleted (0x526d50, 0x526dd1).
// probe = ship from the file "prob" (0x5cef34; 0x5108e0 searches the file names 0x6035f0 of the ships/*/*.shp, 0x527500) at the own
// position (0x51eac7), orientation matrix from the ship (0x51eba7), friendly (0x52b5b0, 0x200000), identified (0x52b550, 0x100000).
// With a target (ship+0x438): goto (0x482f70) to the point target + normalised(own − target position) · 3.0 ([0x5a7db8]) · target radius
// (ship: [[+0x3e8]]+0x30 = ship+0x3b0, 0x513271/0x514f61; object: [+0xa4]+0x30).
// Without a target: 0x480af0(probe, forward axis of the player node+0x70/+0x7c/+0x88, probe+0x2f4 = MaxVelocity · 20) → plan "FlyInDirectionPlan".
// Then 0x465120 (0x51ece0) reports the probe in the net game (net_probe). Owner probe+0x100 (0x51eb72) excludes
// the collision between probe and owner in 0x52b7dc/0x52b7ea and is cleared in 0x526dcb when the owner is deleted.
void Engine::launch_probe() {
    if (!use_allowed("probe", ships_[size_t(player_)].combat.target)) return;
    fire_probe(player_);
}

// 0x51e960 for the ship a (player or, in the net game, another player's ship from 0x462a20/0x462aa0)
void Engine::fire_probe(int a) {
    const int t = ships_[size_t(a)].combat.target;
    if (ships_[size_t(a)].combat.torpedoes <= 0) { res_event(ships_[size_t(a)], "probe", 17); log_line("probe: no torpedoes (0x51e977)"); return; }
    int running = 0;
    for (int p : ships_[size_t(a)].probes) if (!ships_[size_t(p)].deleted) ++running;
    if (running >= 5) {
        say_message(nullptr, strings("sfa_").get(0x221), strings("sfa_").get(0x222), "empty");   // voice "empty" (0x5ba494)
        ui_beep(1, (opts_.flags & 0x1000) != 0);
        return;
    }
    index_ships();
    std::string key;
    for (const auto& [k, path] : shipdef_files_) if (lower(fs::path(path).stem().string()) == "prob") key = k;
    const int h = key.empty() ? -1 : load_ship(key);
    if (h < 0) { say_message(nullptr, "Game", "Couldn't load probe object", "empty"); log_line("Couldn't load probe"); return; }   // 0x51ead2–0x51eaed
    ShipInst& me = ships_[size_t(a)];
    ShipInst& pr = ships_[size_t(h)];
    me.probes.push_back(h);
    pr.probe_owner = a;   // 0x51eb72: probe+0x100 = owner (no collision with the own ship, 0x52b7dc/0x52b7ea)
    --me.combat.torpedoes;
    pr.friendly = true;
    pr.identified = true;
    pr.system = me.system;
    pr.flight.pos = me.flight.pos;
    pr.flight.rot = me.flight.rot;
    if (t < 0 || size_t(t) >= ships_.size()) {   // 0x51ebb1–0x51ebde: column 2 of the own rotation (player node), float probe+0x2f4
        start_fly_in_direction(h, {double(float(me.flight.rot[2])), double(float(me.flight.rot[5])), double(float(me.flight.rot[8]))},
                               float(pr.def.max_velocity * game::kShpVelScale));
        return;
    }
    const ShipInst& tg = ships_[size_t(t)];
    const double r = tg.radius > 0 ? tg.radius : tg.body_radius;
    game::Vec3 d{float(me.flight.pos[0] - tg.flight.pos[0]), float(me.flight.pos[1] - tg.flight.pos[1]), float(me.flight.pos[2] - tg.flight.pos[2])};
    const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len > 0) for (auto& c : d) c /= len;   // 0x57ae10
    const double k = double(float(r) * 3.0f);
    pr.ai_goto.on = true;
    pr.ai_goto.last_dir = {0, 0, 0};
    pr.ai_goto.target = {double(float(tg.flight.pos[0] + d[0] * k)), double(float(tg.flight.pos[1] + d[1] * k)), double(float(tg.flight.pos[2] + d[2] * k))};
    log_line("probe launched: " + tg.name);
    net_probe(a, t);   // 0x51ece0 → 0x465120
}

// transporter (action 36 → 0x437590 → 0x52b210): resource "Transporter" (0x5baa44) missing → nothing; off → switch on (0x510fc0) with
// callback 0x52b240 (use, then off again), on → use at once through +0x70 = useTransporter 0x51c8c0 (name table 0x5cdb40).
void Engine::use_transporter() {
    auto& me = ships_[size_t(player_)];
    const int r = me.power.find("Transporter");
    if (r < 0) return;
    if (!me.power.res[size_t(r)].online) { power_engage(me, r, 2); return; }
    transporter_use(me);
}

// 0x51c8c0: without a target (+0x438) message 0x13 M_TRANSPORT_NO_TARGET; target ship with shields (0x51cde0: "Shields" on and all
// subresources on) message 0x12 M_TRANSPORT_TARGET_SHIELDS; distance > 2000 (0x5a7dec, 0x51cb11) message 0x14 M_TRANSPORT_OUT_OF_RANGE;
// each with callback 0x51c1c0. Otherwise own shields (+0x358) on → off (0x510e60), use handler 0x51c270 with the target
// (0x4312e0), then shields on again (0x511a60; manual p. 41: "lowers and raises the shields automatically").
// object as target (type ≠ 1): no shield check, range 4 (0x5a7dbc) · radius of the object node (+0x30, 0x51cc98), handle 0x431350.
int Engine::transporter_use(ShipInst& me) {
    const int t = me.combat.target;
    if (t < 0 || size_t(t) >= ships_.size()) {
        res_event(me, "transporter", 0x13); res_fail_callback(me, "transporter", 0x13); log_line("transporter: no target"); return 1;
    }
    auto& tg = ships_[size_t(t)];
    const bool obj = tg.def.id.empty();
    if (const int s = tg.power.find("Shields"); !obj && s >= 0 && tg.power.res[size_t(s)].online) {
        bool all = true;
        for (const auto& c : tg.power.res) if (c.parent == s && !c.online) all = false;
        if (all) { res_event(me, "transporter", 0x12); res_fail_callback(me, "transporter", 0x12); log_line("transporter: target has shields"); return 1; }
    }
    double d2 = 0;
    for (int k = 0; k < 3; ++k) { const double x = tg.flight.pos[size_t(k)] - me.flight.pos[size_t(k)]; d2 += x * x; }
    if (std::sqrt(d2) > (obj ? 4.0 * tg.radius : 2000.0)) {
        res_event(me, "transporter", 0x14); res_fail_callback(me, "transporter", 0x14); log_line("transporter: out of range"); return 1;
    }
    const int s = me.power.find("Shields");
    const bool lowered = s >= 0 && me.power.res[size_t(s)].online;
    if (lowered) power_disengage(me, s);
    const bool ok = use_allowed("transporter", t);   // 0x51c270: 0 on success, 1 on refusal (0x51c43f)
    if (ok) log_line("transporter: " + tg.name);
    if (lowered) power_engage(me, s);
    return ok ? 0 : 1;
}

// 0x437470 → 0x528720: choice and filter as with the reselection in 0x51e270 (space/combat.cpp), measured from the player
void Engine::nearest_enemy() {
    if (player_ < 0) return;
    auto& me = ships_[size_t(player_)];
    std::vector<game::EnemySlot> enemies(ships_.size());
    for (size_t i = 0; i < ships_.size(); ++i) {
        const auto& c = ships_[i];
        enemies[i].eligible = int(i) != player_ && !c.camera && !c.def.id.empty() && !c.friendly && !c.deleted && !c.hidden
            && c.combat.alive && !(c.cloak & 4) && !c.unscannable && c.system == me.system;   // 0x528751: & 0x12600005 (only fully cloaked bit 4)
        enemies[i].pos = c.flight.pos;
    }
    set_target(me, game::nearest_enemy_pick(enemies, me.flight.pos));
}

// 0x439330/0x434ae0/0x439350: new key level with the entries in display order; only if the screen has the widget submenu
// (0x520030 bit 8). Expires after the info display time [0x5f6fb0] ms (0x416630 · 1000, timer 0x4107d0 → 0x439460 = close).
bool Engine::has_submenu_widget() const {
    const data::ScreenDef* sd = active_screen_def();
    if (!sd) return false;
    for (const auto& w : sd->widgets) if (lower(w.type) == "submenu") return true;
    return false;
}

void Engine::open_submenu(int title_sdb, std::vector<std::pair<int, int>> keys, std::map<int, std::string> labels) {
    if (!has_submenu_widget()) return;
    submenu_ = SubMenu{strings("sfa_").get(size_t(title_sdb)), std::move(keys), std::move(labels), now_ + uint32_t(opts_.info_seconds * 1000.0 + 0.5), {}, {}, false, 0, {}};
}

// 0x44f150/0x44f170: name of a ship system (case-insensitive comparison, 0x598a60) → SFA_GE.SDB 499 + index (table 0x5fa5e0,
// filled in 0x44ed30); unknown names stay as they are
std::string Engine::resource_display_name(const std::string& name) {
    static const char* const kNames[] = {"Shields", "Warp", "Impulse", "Sensors", "Communications", "Life Support", "Probe", "Tractor Beam", "Photons",
                                         "Phasers", "Disruptors", "Plasma", "Hull", "Cloak", "Engineering", "Navigation", "Helm", "Science", "Communications"};
    int idx = -1;
    for (int i = 0; i < int(std::size(kNames)) && idx < 0; ++i) if (lower(name) == lower(kNames[i])) idx = i;
    if (idx < 0 && lower(name) == "comm") idx = 18;
    return idx < 0 ? name : strings("sfa_").get(size_t(499 + idx));
}

// subsystem table (Ship.c 0x5270cb–0x52722f): 8 entries, names 0x603a14, kind 0x603ca0 (1 = resource through 0x512630,
// 2 = system through 0x5125e0; only Engineering has kind 2, 0x527213). ships/suborder.txt (0x5cf2cc) would replace it,
// but is on none of the CDs.
namespace { const std::pair<const char*, int> kSubTable[8] = {{"Phasers", 1}, {"Photons", 1}, {"Impulse", 1}, {"Warp", 1},
                                                              {"Engineering", 2}, {"Tractor Beam", 1}, {"Sensors", 1}, {"Cloak", 1}}; }

// weapon_names: selection and choice (0x439840/0x439710) replace "Phasers"/"Photons" (0x5bae3c/0x5bae34) with the name of the primary/
// secondary weapon of the target (ship+0x118/+0x14c); stepping on 0x528ef0 searches the table names unchanged.
int Engine::subtable_lookup(const ShipInst& t, int i, bool weapon_names) const {
    std::string nm = kSubTable[i].first;
    if (weapon_names && nm == "Phasers") nm = t.def.primary_name;
    else if (weapon_names && nm == "Photons") nm = t.def.secondary_name;
    return kSubTable[i].second == 1 ? t.power.find(nm) : t.power.find_system(nm);
}

// 0x5290e0: first release a hidden subtarget +0x444 (0x5290f5), then: same kind and same entry → nothing; without a target
// (+0x438) → delete; otherwise set. 0x512e50 only sets the redraw flag 0x512e80(2) (the port draws every frame).
void Engine::set_subtarget(ShipInst& me, int type, int idx) {
    me.hidden_subtarget = {};
    if (me.subtarget.type == type && me.subtarget.idx == idx && me.subtarget.owner == me.combat.target) return;
    if (me.combat.target < 0 || type == 0) { me.subtarget = {}; return; }
    me.subtarget = {type, idx, me.combat.target};
}

// target = ship (+0x438 kind 1) or object (kind 2). In the port objects (loadobject) are entries without a ship type.
namespace { bool is_object(const ShipInst& t) { return t.def.id.empty(); } }

// 0x439840: only with a target and widget submenu (0x520030 bit 8, checked by open_submenu); title SFA_ 0x1e9, key '1'+i → action 92+i (0x434ae0).
// ship: name of the resource or system (0x44f150), if missing: " ------" (0x5c350c); appears only if at least one is there.
// object: one entry per named area (obj+0x78/+0x7c); from the ninth on the key would run to action 100 ff. as in the original.
void Engine::open_subtarget_menu() {
    const auto& me = ships_[size_t(player_)];
    const int t = me.combat.target;
    if (t < 0 || size_t(t) >= ships_.size()) return;
    const ShipInst& tg = ships_[size_t(t)];
    std::vector<std::pair<int, int>> keys; std::map<int, std::string> labels;
    bool any = false;
    if (!is_object(tg)) {
        for (int i = 0; i < 8; ++i) {
            keys.push_back({'1' + i, 92 + i});
            const bool found = subtable_lookup(tg, i, true) >= 0;
            std::string nm = kSubTable[i].first;
            if (nm == "Phasers") nm = tg.def.primary_name; else if (nm == "Photons") nm = tg.def.secondary_name;
            labels[92 + i] = found ? resource_display_name(nm) : " ------";
            any = any || found;
        }
    } else {
        for (size_t i = 0; i < tg.subtargets.size(); ++i) { keys.push_back({'1' + int(i), 92 + int(i)}); labels[92 + int(i)] = resource_display_name(tg.subtargets[i].name); }
        any = !tg.subtargets.empty();
    }
    if (any) open_submenu(0x1e9, std::move(keys), std::move(labels));
}

// 0x439710: ship → search entry n of the table (with weapon names) and set it; object → area n, if obj+0x7c > n.
void Engine::pick_subtarget(int n) {
    auto& me = ships_[size_t(player_)];
    const int t = me.combat.target;
    if (t < 0 || size_t(t) >= ships_.size()) return;
    const ShipInst& tg = ships_[size_t(t)];
    if (!is_object(tg)) { const int r = subtable_lookup(tg, n, true); if (r >= 0) set_subtarget(me, kSubTable[n].second, r); }
    else if (int(tg.subtargets.size()) > n) set_subtarget(me, 3, n);
}

// 0x528ef0: ship → without a subtarget the first existing table entry; otherwise the next existing one after the chosen
// (found by kind and entry); no further one or the chosen one not in the table → delete and start over (recursion 0x529071).
// object → area +1, at the end 0 again (0x529094–0x5290a5).
void Engine::next_subtarget(ShipInst& me) {
    const int t = me.combat.target;
    if (t < 0 || size_t(t) >= ships_.size()) return;
    const ShipInst& tg = ships_[size_t(t)];
    if (is_object(tg)) {
        const int cnt = int(tg.subtargets.size());
        if (cnt == 0) return;
        set_subtarget(me, 3, me.subtarget.type == 0 ? 0 : (me.subtarget.idx + 1 < cnt ? me.subtarget.idx + 1 : 0));
        return;
    }
    int from = 0;
    if (me.subtarget.type != 0) {
        int cur = 0;
        while (cur < 8 && !(kSubTable[cur].second == me.subtarget.type && me.subtarget.owner == t && subtable_lookup(tg, cur, false) == me.subtarget.idx)) ++cur;
        from = cur + 1;
        if (cur == 8) from = 9;
    }
    for (int i = from; i < 8; ++i) {
        const int r = subtable_lookup(tg, i, false);
        if (r >= 0) { set_subtarget(me, kSubTable[i].second, r); return; }
    }
    if (me.subtarget.type == 0) return;   // nothing present (0x528f7c)
    me.subtarget = {};
    next_subtarget(me);
}

// 0x528d00(ship, target, kind): release a hidden target +0x43c. No target → delete target and subtarget (0x528ea0). Ship (kind 1) → always
// delete the subtarget, even with the same target (0x528db5). Object (kind 2) → delete with a new target, then always 0x528ef0 (0x528e81): a new object
// thus gets its first named area as subtarget, the same object the next one.
void Engine::set_target(ShipInst& me, int t) {
    me.hidden_target = -1;
    const bool same = t == me.combat.target;
    me.combat.target = t;
    const bool object = t >= 0 && size_t(t) < ships_.size() && !ships_[size_t(t)].camera && is_object(ships_[size_t(t)]);
    if (!object || !same) set_subtarget(me, 0, -1);
    if (object) next_subtarget(me);
}

void Engine::close_submenu() { submenu_.reset(); }   // 0x433f30: remove the level, restore the previous display of the interface (0x5225b0)

// menu 43 "Hail" (0x43a730): only with widget submenu and communication (ship+0x350); title SFA 0x1d1. Without a list (res+0xb0 = 0) the line
// SFA 0x19f "Nothing to hail" instead of the keys (0x51ff20). Otherwise per entry (at most 10) key '1'+i, tenth '0' → action 122+i (0x5c3200);
// name and colour into the global tables 0x5f8a4c/0x5f83b0: kind 1 ship blue (0x1f) with flag 0x200000, otherwise red (0x7c00), "External
// Camera" SFA 0x3d blue, name according to 0x100000 (like comm_label); kind 2 object with a name green (0x3e0); others SFA 0x3e, colour stays.
// Then (0x43aa41) arrow down 0x150 → 154, arrow up 0x148 → 155 (scrolling, 0x43a690/0x43a6e0).
void Engine::open_hail_menu() {
    if (!has_submenu_widget()) return;
    const ShipInst& me = ships_[size_t(player_)];
    bool has_comm = false;
    for (const auto& r : me.def.resources) if (lower_name(r.name) == "comm") has_comm = true;
    if (!has_comm) return;
    hail_at_ = 0;                                                  // abort 0x5f9d48 (0x410850)
    const std::vector<int> list = comm_list();
    if (!me.hail_list) {   // 0x43a7ef: without a hail list (emptied list: title with the arrow keys, 0x43a860) level with title and ESC (0x439350 with edx = 0: expiry 0x439460 yes, redraw every second 0x439480 no), then SFA 0x19f centred (0x51ff20)
        open_submenu(0x1d1, {});
        if (submenu_) submenu_->message = strings("sfa_").get(0x19f);
        return;
    }
    std::vector<std::pair<int, int>> keys;
    std::map<int, std::string> labels;
    for (size_t i = 0; i < list.size() && i < 10; ++i) {
        const int act = 122 + int(i);
        const ShipInst& t = ships_[size_t(list[i])];
        if (!t.camera && t.def.id.empty()) action_color_[act] = 0x3e0;                                // kind 2 (object, assignment as in comm_label)
        else action_color_[act] = lower_name(t.name) == "external camera" || t.friendly ? 0x1f : 0x7c00;
        keys.push_back({i == 9 ? '0' : '1' + int(i), act});
        labels[act] = comm_label(list[i]);
    }
    keys.push_back({0x150, 154});
    keys.push_back({0x148, 155});
    open_submenu(0x1d1, std::move(keys), std::move(labels));
}

// actions 122–131 (0x43a550): entry n becomes the chosen target of communication (0x529510 → res+0xb0 +0xc), close the level (0x433e10),
// cancel the running hail timer [0x5f8a3c] and restart after 2015 ms (0x7df) → 0x43a5d0 → [res+0x70] = HAIL of the station (0x403f90)
void Engine::hail_select(int n) {
    const std::vector<int> list = comm_list();
    if (n < 0 || size_t(n) >= list.size()) return;                 // the original checks n <= count (0x43a577) and reads past the list on equality
    comm_ui_.sel = n;
    close_submenu();
    hail_at_ = now_ + 0x7df;
}

// menu 41 "Damage control" (0x439e10): resources in file order (ship+0x328, also subresources) without flag 0x20 with the
// damage filter 0x40e590, at most 10; key '1'+i (tenth entry '0') → action 71+i, name 0x44f150, raw name to 0x5f8638.
// Without entries no key level. 0x40e370 (create the DC list) is not needed: the port computes the list on demand (eng_rows).
void Engine::open_dc_menu() {
    const ShipInst& sh = ships_[size_t(player_)];
    std::vector<std::pair<int, int>> keys;
    std::map<int, std::string> labels;
    std::vector<std::string> names;
    for (const auto& r : eng_rows(sh, true, true)) {
        if (names.size() == 10) break;
        const int i = int(names.size());
        keys.push_back({i == 9 ? '0' : '1' + i, 71 + i});
        labels[71 + i] = resource_display_name(r.label);
        names.push_back(r.key);
    }
    open_submenu(0x1eb, std::move(keys), std::move(labels));
    if (!submenu_) return;
    log_line("Damage control menu");
    if (names.empty()) { submenu_.reset(); return; }
    submenu_->names = std::move(names);
}

// 0x439be0 → 0x40da80: position 0x40db80 and limits 0x40dca0/0x40dbe0 (over the unlocked entries of the DC list except the resource
// itself) each · 1e7 (0x5a6048) with _ftol (truncate); value limited to the maximum. Subresources are not in the list.
Engine::DcValue Engine::dc_value(const std::string& key) const {
    const ShipInst& sh = ships_[size_t(player_)];
    auto rows = eng_rows(sh, true);
    DcValue d;
    while (d.row < rows.size() && rows[d.row].key != key) ++d.row;
    d.listed = d.row < rows.size();
    if (!d.listed) rows.push_back({key, key});
    const auto v = eng_slots(sh, rows);
    d.locked = v[d.row].locked;
    d.min = int(game::dc_min_position(v, d.row) * 1e7);
    d.max = int(game::dc_max_position(v, d.row) * 1e7);
    d.val = std::min(int(game::dc_position(v[d.row]) * 1e7), d.max);
    return d;
}

// action 71+n (0x439ae0): value level [0x5f9d3c] = 1 for the stored resource, step 500000 (= 0.05), no 't' ([0x5f83a4] = 0);
// 0x4392b0: keys by language (tables 0x5c31c8/0x5c31e0, German = 2: '+' → 49, '*' → 50), 0x439350: ESC → 48, new expiry time
void Engine::dc_value_level(size_t n) {
    if (!submenu_ || n >= submenu_->names.size()) return;
    submenu_->res = submenu_->names[n];
    submenu_->keys = {{'+', 49}, {'*', 50}};
    submenu_->labels.clear();
    submenu_->until = now_ + uint32_t(opts_.info_seconds * 1000.0 + 0.5);
}

// 0x4387d0 (+, limited to the maximum) / 0x439010 (−, without limit) → callback 0x439d10 = 0x40df10 with position = value · 1e-7;
// locked resource: nothing. Then new expiry time (0x5f9d48).
void Engine::dc_step(int delta) {
    if (!submenu_ || submenu_->res.empty()) return;
    const DcValue d = dc_value(submenu_->res);
    const int nv = delta > 0 ? std::min(d.val + delta, d.max) : d.val + delta;
    dc_set(submenu_->res, nv * 1e-7);   // 0x40df10 checks locked itself; subresources outside the list through 0x40dff0
    submenu_->until = now_ + uint32_t(opts_.info_seconds * 1000.0 + 0.5);
}

// menu 42 "Power allocation" (0x43a2e0): resources in file order (ship+0x328, also subresources) with the power filter
// 0x40c350 (without flag 0x20, .SHP demand ≠ 0 or a subresource has one; unlike the station without the hull exception), at most 10;
// key '1'+i (tenth entry '0') → action 61+i, name 0x44f150, raw name to 0x5f8638. Title SFA 0x1ec; the key level is created
// even without entries (0x439350). Callbacks of the value level 0x50b900/0x50b9d0/0x50b980/0x439270, step 50, 't' on (0x5f83a4 = 1).
void Engine::open_power_menu() {
    const ShipInst& sh = ships_[size_t(player_)];
    std::vector<std::pair<int, int>> keys;
    std::map<int, std::string> labels;
    std::vector<std::string> names;
    for (const auto& r : eng_rows(sh, false, true)) {
        if (names.size() == 10) break;
        const int i = int(names.size());
        keys.push_back({i == 9 ? '0' : '1' + i, 61 + i});
        labels[61 + i] = resource_display_name(r.label);
        names.push_back(r.key);
    }
    open_submenu(0x1ec, std::move(keys), std::move(labels));
    if (submenu_) submenu_->names = std::move(names);
}

// action 61+n (0x43a120): resource by name (0x512630, also subresources), otherwise log "Didn't find resource %s" (0x5c3514).
// labels of 110/111 = SFA 0x1a7/0x1a8, then the value level with the raw name as title
void Engine::power_value_level(size_t n) {
    if (!submenu_ || n >= submenu_->names.size()) return;
    const std::string key = submenu_->names[n];
    const auto& pn = ships_[size_t(player_)].power;
    const int r = pn.find(key);
    if (r < 0) { log_line("Didn't find resource " + key); return; }
    auto& sdb = strings("sfa_");
    submenu_->labels = {{110, sdb.get(0x1a7)}, {111, sdb.get(0x1a8)}};
    power_level(key, pn.res[size_t(r)].name);
}

// value level with the callbacks 0x50b900/0x50b9d0/0x50b980/0x439270 (step 50, 't' on): [0x5f8a40] = resource, level 1, title
// (name 0x439270 = "%s: %s" with 0x44f150(title)); 0x4392b0: '+' → 49, '*' → 50 (German), 't' → 110 (off) or 111 (on, res+0x40 & 2),
// then 0x439350 (ESC → 48, new expiry time). The labels of 110/111 stay as the menu set them.
void Engine::power_level(const std::string& key, const std::string& title) {
    const ShipInst& sh = ships_[size_t(player_)];
    submenu_->res = key;
    submenu_->title = title;
    submenu_->power = true;
    submenu_->keys = {{'+', 49}, {'*', 50}, {'t', sh.power.res[size_t(sh.power.find(key))].online ? 111 : 110}};
    submenu_->until = now_ + uint32_t(opts_.info_seconds * 1000.0 + 0.5);
}

// menu 40 "Shield power allocation" (0x439520): player without shields (ship+0x358) → log "No %s" (0x5c34fc) with "shields"; only with
// widget submenu. Title = name of the shield resource (drawn through 0x44f150), level 0; labels 110/111 = SFA 0x1a5/0x1a6 (the
// keys however go to 53/54). Keys 'u' → 53, 'd' → 54, '1'…'6' → 55…60, then 0x439350 (ESC → 48).
void Engine::open_shield_menu() {
    const ShipInst& sh = ships_[size_t(player_)];
    const int r = sh.power.find("shields");
    if (r < 0) { log_line("No shields"); return; }
    auto& sdb = strings("sfa_");
    open_submenu(0x1ec, {{'u', 53}, {'d', 54}, {'1', 55}, {'2', 56}, {'3', 57}, {'4', 58}, {'5', 59}, {'6', 60}},
                 {{110, sdb.get(0x1a5)}, {111, sdb.get(0x1a6)}});
    if (submenu_) submenu_->title = resource_display_name(sh.power.res[size_t(r)].name);
}

// 55–60 (0x439180/0x4394d0/0x4394e0/0x4394f0/0x439500/0x439510 → 0x439190): segment by name (0x512630), title "Fore" … "Bottom";
// if missing: log "Couldn't find resource %s" (0x5c3470) and close (0x433e10). Without player or shields nothing.
void Engine::shield_segment_level(int n) {
    static const char* const kSeg[6][2] = {{"ShieldFore", "Fore"}, {"ShieldAft", "Aft"}, {"ShieldStarboard", "Starboard"},
                                           {"ShieldPort", "Port"}, {"ShieldTop", "Top"}, {"ShieldBottom", "Bottom"}};
    const ShipInst& sh = ships_[size_t(player_)];
    if (!submenu_ || sh.power.find("shields") < 0) return;
    if (sh.power.find(lower(kSeg[n][0])) < 0) { log_line(std::string("Couldn't find resource ") + kSeg[n][0]); close_submenu(); return; }
    power_level(lower(kSeg[n][0]), kSeg[n][1]);
}

// 0x4387d0 / 0x439010 with the callbacks of menu 42: value 0x50b9d0 (allocation), + 50 at most up to the reachable power,
// − 50 without limit (0x510b30 limits to 0 … maximum allocation), set through 0x50b980; keys stay, new expiry time
void Engine::power_step(int delta) {
    ShipInst& me = ships_[size_t(player_)];
    const int r = me.power.find(submenu_->res);
    if (r < 0) return;
    const game::PowerSlider s = game::power_slider(me.power, r);
    game::power_set_alloc(me.power, r, delta > 0 ? std::min(s.alloc + delta, s.obt) : s.alloc + delta);
    submenu_->until = now_ + uint32_t(opts_.info_seconds * 1000.0 + 0.5);
}

// 110 = 0x439090: switch on (0x511a60), 111 = 0x4390f0: switch off (0x510e60); then the level closes (0x433e10).
// Without the resource of the value level ([0x5f8a40] = 0) nothing.
void Engine::power_menu_switch(bool on) {
    if (!submenu_ || !submenu_->power || submenu_->res.empty()) return;
    power_switch(ships_[size_t(player_)], submenu_->res, on);
    close_submenu();
}

// 0x511a60 switch on / 0x510e60 switch off (menus 40 and 42, script command modifyresource 0x4326d0)
void Engine::power_switch(ShipInst& me, const std::string& key, bool on) {
    const int pr = me.power.find(key);
    if (pr >= 0 && on) {   // like the button EngageSystem (eng_toggle), but without querying the state: 0x511a60 is always called
        if (!(me.alert_set && game::alert_lock(me.power, pr, game::alert_flag(static_cast<game::Alert>(me.alert))))) me.res[key].enabled = true;
        power_engage(me, pr);
    } else if (pr >= 0) {
        me.res[key].enabled = false;
        power_disengage(me, pr);
        me.power.res[size_t(pr)].held = false;
        for (int ch : me.power.res[size_t(pr)].children) me.power.res[size_t(ch)].held = false;
    }
}

// action 39 "View objectives" (0x439db0): first interface with bit 0x400 (billboard) in the mask (0x520030), debug line "Objectives Menu"
// (0x5c3538); if it shows the billboard (+0x3c = 0x400), it changes to the lowest other bit of the mask, otherwise to the billboard. Bits from the
// SDF reader: radar 1 (0x5197b9), targetDamage 2, playerDamage 4, submenu 8, billboard 0x400 (0x5198c5). The port keeps the display of a
// shared interface in radar_display_ in bit order; interfaces with only a billboard (FULLSCR bbInterface) always show it.
void Engine::objectives_toggle() {
    const data::ScreenDef* sd = active_screen_def();
    if (!sd) return;
    for (const auto& i : sd->interfaces) {
        std::vector<std::string> m;
        for (const std::string want : {"radar", "targetdamage", "playerdamage", "billboard"})
            for (const auto& w : sd->widgets) if (w.iface == i.name && lower(w.type) == want) { m.push_back(want); break; }
        if (std::find(m.begin(), m.end(), "billboard") == m.end()) continue;
        log_line("Objectives Menu");
        if (m.size() > 1) radar_display_ = m[size_t(radar_display_) % m.size()] == "billboard" ? 0 : int(m.size()) - 1;
        return;
    }
}

// action 47 "Emergency drive" (0x43a510): only with widget submenu (0x520030 bit 8) 0x4103a0 = emergency power on (no toggling like the button
// 0x40fe77): connect the secondary lines of the resources under repair (game::emergency_on); if something was switched, 0x5d9034 = 1 and
// for the player's ship the ship sound "emerpowr" (0x50f720 → 0x50f6e0 "%s.sfx")
void Engine::emergency_action() {
    if (has_submenu_widget()) emergency_action_on();
}

void Engine::emergency_action_on() {   // 0x4103a0
    if (!game::emergency_on(ships_[size_t(player_)].power)) return;
    eng_ui_.emergency = true;
    play_sound("emerpowr.sfx");
}

void Engine::trigger_action(int id) {
    const std::string name = bindings_.action_name(id);
    const bool flying = space_view_ && !dialog_.active && player_ >= 0 && size_t(player_) < ships_.size();
    bool handled = true;
    switch (id) {
    // zoom 0x437110 / 0x437180 / 0x437160 on the view [0x660548] +0x18 (0x582a10): ·0.75 down to π/8, ·4/3 up to 3π/4, back to π/3
    case 0: if (space_view_ && view_fov_ > 0.39269909f) view_fov_ = std::max(view_fov_ * 0.75f, 0.39269909f); break;
    case 1: if (space_view_ && view_fov_ < 2.3561945f) view_fov_ = std::min(view_fov_ * 1.3333334f, 2.3561945f); break;
    case 2: if (space_view_) view_fov_ = 1.0471976f; break;
    case 121:   // cloak 0x43ae70: player +0x1cc & 6 → decloak (0x51e810), otherwise & 0x18 → cloak (0x51e710)
        if (player_ >= 0 && size_t(player_) < ships_.size()) {
            ShipInst& sh = ships_[size_t(player_)];
            if (sh.cloak & 6u) uncloak_ship(sh);
            else if (sh.cloak & 0x18u) cloak_ship(sh);
        }
        break;
    case 136: case 137: case 138: case 139: case 140: case 141: case 142: case 143: break;   // only in the net game (not needed in the port)
    case 3: case 4: case 7: case 8: case 9: case 10:   // accelerate 0x4371d0 (z +), decelerate 0x437290 (z −), glide 0x437340…0x437370
        if (player_ >= 0 && size_t(player_) < ships_.size()) {   // → 0x4371e0: axis y (7 +, 8 −) or x (10 +, 9 −)
            ShipInst& sh = ships_[size_t(player_)];
            const int imp = sh.power.find("Impulse");   // 0x437202: with an impulse drive (+0x344) only if it is engaged (+0x40 & 2)
            if (imp >= 0 && !sh.power.res[size_t(imp)].online) break;
            const int axis = id <= 4 ? 2 : id <= 8 ? 1 : 0;
            float a = float(sh.def.max_acceleration[size_t(axis)] * game::kShpAccScale);   // +0x2f8/+0x2fc/+0x300
            if (id == 4 || id == 8 || id == 9) a = -a;
            if (id == 4) a = a * 0.5f;   // 0x437225: backwards on z only half ([0x5a615c] = 0.5)
            std::array<float, 3> d{};
            d[size_t(axis)] = a;
            game::add_target_velocity(sh.flight, d, ai_max_speed(sh));   // 0x51e550, limit 0x52ae80
        }
        break;
    case 5: case 6: case 11: case 12: case 13: case 14:   // roll 0x4372a0/0x437330, pitch 0x437380/0x437390, turn 0x4373a0/0x4373b0
        if (player_ >= 0 && size_t(player_) < ships_.size()) {   // → 0x4372b0: axis 2 (5 +, 6 −), 0 (11 +, 12 −), 1 (13 −, 14 +)
            ShipInst& sh = ships_[size_t(player_)];
            const int axis = id <= 6 ? 2 : id <= 12 ? 0 : 1;
            game::rotation_key_step(sh.flight, sh.def, axis, id == 6 || id == 12 || id == 13);
            rot_key_step_ = true;   // 0x43731b: [0x5f9d00] = 1, no decay in this call of 0x4341f0
        }
        break;
    case 15:   // stop 0x437410: desired speed +0x2dc…+0x2e4 = 0
        if (player_ >= 0 && size_t(player_) < ships_.size()) ships_[size_t(player_)].flight.target_vel = {0, 0, 0};
        break;
    case 16: case 117: if (flying) cycle_target(1); break;                // Next ship / Next
    case 17: case 118: if (flying) cycle_target(-1); break;               // Previous ship / Previous
    case 119: if (flying) nearest_enemy(); break;                         // Nearest enemy
    case 33: call_exit_mission(); break;                                  // Cancel (ESC): handler 0x4387c0 → callback of the mission (FUN_004340a0)
    case 19: if (flying) fire_photon(player_); break;                     // secondary fire (0x437430; otherwise the held key in world.cpp)
    case 20: if (flying) fire_phasers(player_); break;                    // primary fire (0x437460)
    case 21: if (flying) toggle_tractor(player_); break;                  // tractor beam target
    case 22: if (flying) player_warp(); break;                            // Warp
    case 43: if (flying) open_hail_menu(); break;                         // hail (0x43a730)
    case 34: if (flying) { help_page_ = true; menu_mouse_down_ = false; leave_outside_view(); /* 0x46dce7 */ } break;   // view help (0x4375d0 → 0x46dca0)
    case 18: if (flying) next_subtarget(ships_[size_t(player_)]); break;                         // next subsystem (0x437490 → 0x528ef0)
    case 46: if (flying) open_subtarget_menu(); break;                    // target a subsystem (0x439840): selection 1–8
    case 92: case 93: case 94: case 95: case 96: case 97: case 98: case 99:   // entries of the selection (0x439700, 0x4397d0 … 0x439830 → 0x439710)
        if (flying) pick_subtarget(id - 92);
        close_submenu();   // 0x4397c1: 0x433e10
        break;
    case 35: if (flying) scan_target(); break;                            // scan target (43ade0: sensors of the player, +0x34c)
    case 36: if (flying) use_transporter(); break;                        // transporter (key I): handler 0x437590 → 0x52b210
    case 115: if (flying) launch_probe(); break;                          // launch probe (43ae10: probe of the player, +0x364)
    case 120:   // step through the radar display: 0x43ae50 → 0x522700(interface "main", forward, mask 7)
        if (flying) {
            // 0x522700: next higher bit from SDF mask & 7 (radar 1, target damage 2, player damage 4), otherwise from bit 1 upwards;
            // bit 2 is skipped while the player has no target (+0x438 = 0, 0x52279b/0x5227bd). Billboard (0x400) is not part of it.
            const data::ScreenDef* sd = active_screen_def();
            if (!sd) break;
            std::vector<std::string> m;
            for (const std::string want : {"radar", "targetdamage", "playerdamage", "billboard"})
                for (const auto& w : sd->widgets) if (w.iface == "main" && lower(w.type) == want) { m.push_back(want); break; }
            if (m.size() < 2) break;
            const bool has_target = ships_[size_t(player_)].combat.target >= 0;
            auto ok = [&](size_t k) { return m[k] != "billboard" && (m[k] != "targetdamage" || has_target); };
            const size_t cur = size_t(radar_display_) % m.size();
            for (size_t n = 1; n <= m.size(); ++n) {
                const size_t k = cur + n < m.size() ? cur + n : cur + n - m.size();   // m is in bit order: higher, then from the start
                if (ok(k)) { radar_display_ = int(k); break; }
            }
        }
        break;
    case 116: if (flying) radar_long_ = !radar_long_; break;              // switch radar range
    case 24:   // switch cockpit (handler 0x438500): Fullview → Mainview, Mainview → Fullview, other screens stay (0x43852c–0x438583, _stricmp)
        if (flying) {
            const std::string cur = active_screen();
            const bool to_full = cur == "mainview";
            if (cur == "fullview") select_screen("Mainview");
            else if (to_full) select_screen("FullView");
            if (to_full) opts_.flags |= 0x80u; else opts_.flags &= ~0x80u;   // flag 0x80 remembers the choice for the next ship start (0x4385a3–0x4385c1)
            cfg_update(to_full ? "fullscreen = 1\n" : "fullscreen = 0\n");     // and is stored in options.cfg (0x4385c6–0x4385e2, 0x4437f0)
            chase_view_ = false;
        }
        break;
    case 160:   // external camera 0x437400 → 0x52d180: mode [0x5cd774] + 1 mod 6, then 0x52d1b0(player, mode)
        if (flying) {
            camera_mode_ = (camera_mode_ + 1) % 6;
            if (!warp_running()) {   // ship flags & 0x9800000 (warping out/in): 0x52d1b0 does nothing, the counter still moves on
                chase_view_ = camera_mode_ != 0;   // 0: camera to the player (0x525680); 1–5: external camera [0x61a9f8] with an offset (render_space)
                if (chase_view_) chase_mode_ = camera_mode_;
                if (chase_view_) chase_cam_.steps = 0;   // new command 0x482c10 → new plan CameraFollowPlan2, counter +0x2c = 0
                if (chase_view_) prox_.stage = 0;   // modes 1–5: 0x52d2bc → 0x5257b0(player); same player → only ship+0x2b0 = 0 (0x5257bd, 0x5257d6)
                radar_facing_ = 3;   // attaching 0x525680 → 0x50a7c0 → 0x46fce0 resets the view direction (0x52d310)
            }
        }
        break;
    case 156: case 157: case 158: case 159:   // view 0x4373c0…0x4373f0 → 0x52d350(2, 0, 1, 3): camera rotation in scene.cpp
        // only if the camera sits on the ship (0x46fc90 ≠ view node): in the port the cockpit; the outside view is open.
        if (flying && !chase_view_) {
            const int r = id == 156 ? 2 : id == 157 ? 0 : id == 158 ? 1 : 3;
            radar_facing_ = r;   // [0x5cd778]
            ShipInst& sh = ships_[size_t(player_)];
            if (sh.tailgun_look) {   // +0x1d0 & 1 and camera on the player's ship (+0xfc): 0x486ff0(player, r = 1 ? "off" : "tailgunner")
                if (r == 1) sh.ai_off();   // like shipAction "off" (0x4ac4ad)
                else {   // like shipAction "tailgunner" (0x4822d0)
                    log_line(sh.name + " ordered to do tailgunning");
                    sh.ai_action = "tailgunner"; sh.ai_follow.on = false; sh.ai_stop.on = false;
                    if (auto it = plan_agents_.find(player_); it != plan_agents_.end() && it->second) it->second->set_plan(nullptr);
                }
            }
        }
        break;
    case 112: case 113: case 114:   // alert level green/yellow/red; shipalerthandler gets 1 red, 2 yellow, 3 green (genericAlertHandler of the missions)
        if (flying) {
            request_alert(player_, id == 112 ? 2 : id == 113 ? 1 : 0);   // the handler decides (0x432820)
        }
        close_submenu();   // 0x43aa80–0x43aac0 end with jmp 0x433e10
        break;
    case 134: if (flying) { auto& m = ships_[size_t(player_)].combat; set_aim(player_, false, !m.aim_phaser); log_line(m.aim_phaser ? "phasers: targeting mode (crosshairs)" : "phasers: targeting mode off"); } close_submenu(); break;   // switch the phaser targeting mode (handler 43abe0 -> FUN_0052cad0, then 0x433e10)
    case 135: if (flying) { auto& m = ships_[size_t(player_)].combat; set_aim(player_, true, !m.aim_photon); log_line(m.aim_photon ? "photons: targeting mode (crosshairs)" : "photons: targeting mode off"); } close_submenu(); break;   // switch the photon targeting mode (43ac00 -> FUN_0052caf0, then 0x433e10)
    case 44: if (flying) open_submenu(0x1e8, {{'r', 114}, {'y', 113}, {'g', 112}}); break;   // change the alert level (0x43aae0): display r, y, g (0x5f9460)
    case 45: if (flying) open_submenu(0x1f0, {{'1', 30}, {'2', 31}, {'3', 26}, {'4', 28}, {'5', 27}, {'6', 29}, {'7', 25}}); break;   // ship stations (0x43a000)
    case 133:   // targeting mode (0x43ac20): entries "<weapon>: manual/auto" (0x5c348c, flag 0x10 in ship+0x137 or +0x16b), language 2 → "manuell"
        if (flying) {
            const ShipInst& me = ships_[size_t(player_)];
            const char* manual = "manuell";   // 0x55b560 == 2 (German version) → 0x5c3574, otherwise "manual" 0x5c356c
            // 0x43ad6e–0x43ad9b: the texts permanently replace the names of 134/135 in the action table (0x5f92ac/0x5f92bc); menu,
            // keyboard page (0x43b878) and help then read these names. Store the font texts (CP1252) as UTF-8 like the other names.
            auto utf8 = [](const std::string& b) { std::string o; for (unsigned char c : b) { if (c < 0x80) o += char(c); else { o += char(0xc0 | (c >> 6)); o += char(0x80 | (c & 0x3f)); } } return o; };
            bindings_.set_action_name(134, utf8(resource_display_name(me.def.primary_name) + ": " + (me.combat.aim_phaser ? manual : "auto")));
            bindings_.set_action_name(135, utf8(resource_display_name(me.def.secondary_name) + ": " + (me.combat.aim_photon ? manual : "auto")));
            open_submenu(0x1e7, {{'1', 134}, {'2', 135}});
        }
        break;
    case 48: close_submenu(); break;   // ESC in the submenu (0x439350 assigns 0x1b → 48 = 0x433e10)
    case 41: if (flying) open_dc_menu(); break;                           // damage control (0x439e10)
    case 32: quit_ = true; break;                                         // quit the game (0x4387b0 → 0x440cc0: [0x5c3e68] = 1, main loop 0x444e73)
    case 39: if (flying) objectives_toggle(); break;                      // view objectives (0x439db0)
    case 47: if (flying) emergency_action(); break;                       // emergency power (0x43a510 → 0x4103a0)
    case 40: if (flying) open_shield_menu(); break;                       // shield power allocation (0x439520)
    case 42: if (flying) open_power_menu(); break;                        // power allocation (0x43a2e0)
    case 53: case 54:   // shields on 0x439140 (0x511a60) / off 0x439160 (0x510e60), then 0x433e10
        if (flying && ships_[size_t(player_)].power.find("shields") >= 0) { power_switch(ships_[size_t(player_)], "shields", id == 53); close_submenu(); }
        break;
    case 55: case 56: case 57: case 58: case 59: case 60: if (flying) shield_segment_level(id - 55); break;   // 0x439190
    case 49: case 50:   // increase 0x4387d0 / decrease 0x439010, step [0x5f9dd8]: menu 41 500000 (0x439ae0), menu 42 50 (0x43a2e0)
        if (flying && submenu_ && submenu_->power) power_step(id == 49 ? 50 : -50);
        else if (flying) dc_step(id == 49 ? 500000 : -500000);
        break;
    case 110: case 111: if (flying) power_menu_switch(id == 110); break;    // on 0x439090 / off 0x4390f0 (key 't' in menu 42)
    // stations (0x4385f0–0x438770): close the submenu (0x433e10), then open the system of the ship by that name (0x5125e0)
    case 25: close_submenu(); if (flying) start_navigation(); break;                                  // "Navigation" → doNav 0x53d880
    case 26: close_submenu(); if (flying) start_station(Station::Helm); break;                        // "Helm" → doHelm 0x53da80
    case 27: close_submenu(); if (flying) start_station(Station::Science); break;                     // "Science" → doScience 0x53d6f0
    case 28: close_submenu(); if (flying) start_station(Station::Comm); break;                        // "Communications" → doComm 0x53d980
    case 29: close_submenu(); if (flying) start_station(Station::Library); break;                     // "Science" with 0x5d0784 = 1 (0x53d6e0) = archive
    case 30: close_submenu(); if (flying && start_station(Station::Engineering)) eng_set_view(true); break;   // "Engineering" with 0x5d077c = 1 (0x53dc90)
    case 31: close_submenu(); if (flying) start_station(Station::Engineering); break;                 // "Engineering" → doEng 0x53db80
    case 154: case 155:   // 0x43a690 [0x5f945c]++ / 0x43a6e0 [0x5f945c]−− (not below 0); new expiry time (0x5f9d48), redraw (0x439480)
        if (submenu_) { submenu_->scroll = id == 154 ? submenu_->scroll + 1 : std::max(submenu_->scroll - 1, 0); submenu_->until = now_ + uint32_t(opts_.info_seconds * 1000.0 + 0.5); }
        break;
    case 91: if (flying) ships_[size_t(player_)].flight.target_vel[2] = 0; break;   // 0x43b130: desired speed +0x2e4 = 0 (full stop, key left of the 1)
    case 132: if (flying) set_disable_mode(player_, !ships_[size_t(player_)].combat.disable_mode); break;   // neutralise 0x43ae90 → 0x52cab0: toggle ship+0x137 bit 8 (0x52ca50, like the phaser button of the tactical station)
    default:
        if (id >= 81 && id <= 90 && flying) { auto& sh = ships_[size_t(player_)]; sh.flight.target_vel[2] = float(sh.def.max_velocity * game::kShpVelScale) * kThrottleSteps[id - 81]; break; }
        if (id >= 71 && id <= 80 && flying) { dc_value_level(size_t(id - 71)); break; }   // entries of menu 41 (0x439ae0)
        if (id >= 61 && id <= 70 && flying) { power_value_level(size_t(id - 61)); break; }   // entries of menu 42 (0x43a120)
        if (id >= 122 && id <= 131 && flying) { hail_select(id - 122); break; }   // entries of menu 43 (0x43a550)
        if (id >= 100 && id <= 109 && flying) { auto& sh = ships_[size_t(player_)]; sh.flight.target_vel[2] = float(sh.def.max_velocity * game::kShpVelScale) * -kThrottleSteps[id - 100]; break; }
        handled = false; break;
    }
    log_line("action " + std::to_string(id) + " " + name + (handled ? "" : " (not implemented yet)"));
}

void Engine::log_held_actions() {
    std::set<int> now_held;
    for (int id : bindings_.all_actions()) if (bindings_.action_type(id) >= 2 && action_held(id)) now_held.insert(id);
    for (int id : now_held) if (!active_actions_.count(id)) log_line("key held: " + std::to_string(id) + " " + bindings_.action_name(id));
    active_actions_ = now_held;
}

// ------------------------------------------------------------------ keyboard
bool Engine::hud_active() const { return keys_to_ship() && active_screen() == "fullview"; }
bool Engine::bridge_active() const { return keys_to_ship() && active_screen() == "mainview"; }
void Engine::enter_hud() { if (bridge_active()) select_screen("FullView"); }

bool Engine::keys_to_ship() const {
    return space_view_ && !console_ && !menu_ && !nav_ && !help_page_ && station_ == Station::None && !chase_view_ && !dialog_.active && !credits_on_ &&
           !key_waiter_ && !net_sync_waiter_ && !submenu_ && logbook_.cam < 0;
}

bool Engine::key_unused(const InputEvent& e) const {
    const int dik = direct_code(e.scancode), c = ascii_code(e, bindings_.layout());
    return bindings_.event_actions(e).empty() && (!dik || bindings_.actions_for(e.shift ? KeyList::Shift : KeyList::Direct, dik).empty()) &&
           (c <= 0 || c >= 256 || !keys_[c].s);
}

void Engine::key_event(const InputEvent& in, bool down) {
    // caps lock of the game (0x55b6e0–0x55b7e9): caps lock without Ctrl switches it on; off only in layout 0, otherwise the shift key switches it off
    if (down && in.scancode == 57 && !in.ctrl) caps_lock_ = caps_lock_ ? bindings_.layout() != 0 : true;
    if (down && (in.scancode == 225 || in.scancode == 229) && caps_lock_ && bindings_.layout() != 0) caps_lock_ = false;
    InputEvent e = in;
    e.caps = caps_lock_;
    if (down && credits_on_) { if (e.scancode == 41) credits_abort_ = true; return; }   // end credits: only Escape (0x4067b0 = 0x1b), other keys consumed
    if (down && logbook_.cam >= 0 && (e.scancode == 41 || e.scancode == 44)) { logbook_.abort = true; return; }   // log scene 0x432d12/0x432d1b: end with ESC/space
    if (down && key_waiter_) { key_waiter_->block(false); key_waiter_ = nullptr; return; }   // waitevent consumes the event
    if (down && net_sync_waiter_) { if (e.scancode == 41) net_escape_ = true; return; }   // synchronisation 0x4654e0 reads the keys itself (0x550cc0)
    const int dik = direct_code(e.scancode);
    if (!down) {
        held_.erase(e.scancode);
        if (dik) held_dik_.erase(dik);
        poll_repeat_.erase(e.scancode);
        return;
    }
    if (e.scancode == 69 && e.shift && !e.ctrl && !e.alt && !e.altgr) {   // Shift+F12: console (port; code 0x188 is free in the original assignment)
        console_ = !console_;
        console_scroll_ = 0;
        return;
    }
    if (console_) { console_key(e); return; }
    // dead keys (0x55bc00 layout 1, 0x55c000 layout 2): wait for the next key; vowel → accented character, otherwise first the character of the
    // dead key (0x55d1a0), then the key itself. Shift keys in between stay in the queue and allow capital letters
    if (const int layout = bindings_.layout(); dead_key_ && !e.code) {
        if (e.scancode == 225 || e.scancode == 229) dead_shift_between_ = true;
        else {
            InputEvent d = *dead_key_;
            dead_key_.reset();
            if (const int c = dead_compose(layout, dead_key(d, layout), e, dead_shift_between_)) e.code = c;
            else { d.code = ascii_code(d, layout); if (d.code) key_event(d, true); }
        }
    }
    if (const int layout = bindings_.layout(); !dead_key_ && dead_key(e, layout)) {   // even directly after a dead key sent afterwards
        dead_key_ = e;
        dead_shift_between_ = false;
        held_.insert(e.scancode);   // key state 0x61b5c0 applies at once (0x55b6b9), only the character waits
        if (dik) held_dik_.insert(dik);
        return;
    }
    // while a dialog or message window is running, the loop of the station or navigation stands still (the script started it from within,
    // e.g. HAIL 0x403f90 → 0x51c590 → sayrun 0x4079b0): input then belongs to the dialog only.
    if (station_ != Station::None && !dialog_.active) { station_key(e, down); return; }
    // navigation loop 0x454a83–0x454cd3: ends only with [0x5d0778] (0x454a83) or [0x61a9e4] (0x454ac1/0x454c1f/0x454ccc);
    // 0x53d670 (0x454c0f) sets 0x5d0780 = 0x5d0778 = 1 for ascii 0x1b
    if (nav_ && !dialog_.active) { if (down && e.scancode == 41) { nav_.reset(); station_palette_pop(); nav_button_down_ = -1; screen_setup_pointer(); } return; }
    if (menu_ && !dialog_.active) { if (down) menu_key(e); return; }   // while the opening runs (menu 7), the key belongs to the film
    if (help_page_) { if (e.scancode == 41) help_page_ = false; return; }   // help page: loop 0x46e08c ends on ascii 0x1b, other keys consumed
    if (e.scancode) held_.insert(e.scancode);   // joystick events (0x211…) have no scan code
    if (dik) held_dik_.insert(dik);
    // query 0x44daa0 (number pad, Alt, Ctrl): code on press, held again every 500 ms (0x44da12/0x44da4f: deadline +0x1f4)
    if ((e.scancode >= 84 && e.scancode <= 99) || e.scancode == 224 || e.scancode == 226 || e.scancode == 228 || e.scancode == 230)
        poll_repeat_[e.scancode] = {e, now_ + 500};
    // film/message without a choice: wait loop 0x4086ce–0x4086f6 breaks on a key only for space/ESC (0x407600), otherwise at the end (0x409d00)
    if (dialog_.active && down && dialog_.opts.empty()) {
        if (e.scancode == 44 || e.scancode == 41) { movie_.reset(); cut_speech(); dialog_auto(); }   // 0x409e10: end the sound or film
        return;
    }
    if (dialog_.active && down && dialog_options_pending()) { if (e.scancode == 44 || e.scancode == 41) dialog_skip_film(); return; }   // only space/ESC (0x407600)
    if (dialog_.active) return;   // choice window: keys do not choose, only the mouse click (0x408e46 only evaluates 0x100/0x200/0x400; Wine: 1, 2, Enter, arrows without effect)
    log_line("key " + std::to_string(e.scancode) + (e.keycode > 0x20 && e.keycode < 0x7f ? std::string(" '") + char(e.keycode) + "'" : "") + (e.shift ? " +Umschalt" : ""));
    bool bound = false;
    if (submenu_ && space_view_) {   // top key level: only the menu keys, ESC (0x1b) → 48; all other characters are −1 (0x433de0)
        const int c = e.scancode == 41 ? 0x1b : ascii_code(e, bindings_.layout());
        if (c == 0x1b) { trigger_action(48); return; }
        for (const auto& [code, act] : submenu_->keys) if (code == c) { trigger_action(act); break; }
        return;
    }
    if (space_view_) {
        // 0x434379/0x43448d: if the key is in the direct table (or with Shift in the shift table), the key path ends (0x4345ab);
        // its action then runs only through the query of held keys (world.cpp)
        if (dik && !bindings_.actions_for(shift_held() ? KeyList::Shift : KeyList::Direct, dik).empty()) return;
        // quirk 0x434548: only the return value of the last button call (button 8, 0x10b/0x21c) counts. 0x434750 returns 1 if the button is
        // held, the 100 ms deadline is up (esi, 0x434231), the direct code has a handler (0x434773, 0x4341c0) and the event is its
        // own (0x4347a0). Then the key path ends; the events of buttons 1–7 always go on into the ascii table.
        if (e.code == kJoyButtons[7].event && joy_state_[7] && now_ >= held_poll_next_ms_)
            for (int a : bindings_.actions_for(KeyList::Direct, kJoyButtons[7].direct))
                if (const auto* o = original_action(a); o && o->handler) return;
        // 0x434555 → 0x4341c0: the ascii table calls the handler of every action, regardless of its type (so NUM+ 119, NUM* 117, NUM/ 118)
        for (int a : bindings_.event_actions(e)) { trigger_action(a); bound = true; }
    }
    if (bound) return;
    const int c = ascii_code(e, bindings_.layout());
    // addkey of the scripts, 0x4294d0: only character codes 0..255; the default key (addkey −1, 0x5f7c48) takes precedence over the table 0x5f7140
    if (c > 0 && c < 256) fire(default_key_.s ? default_key_ : keys_[c]);
}

// mouse event to the settings pages; switches write at once (VIDEO 0x46ca00: "key = bit"; AUDIO 0x46bec0: soundenable/music,
// afterwards always 0x46bdb0)
void Engine::menu_pointer(int x, int y, bool down) {
    const GameOptions before = opts_;
    if (!menu_->pointer(x, y, down)) return;
    const int page = menu_->current();
    static const char* const kVideoKeys[6] = {"specular", "texture_off", "few_stars", "lensflare", "moviesprite", "anims"};   // 0x46ccc8: case i ↔ flag 0x5c93d0[i]
    char b[64];
    if (page == 13)
        for (int i = 0; i < 6; ++i)
            if ((before.flags ^ opts_.flags) & kToggleFlags[i]) { std::snprintf(b, sizeof b, "%s = %d\n", kVideoKeys[i], (opts_.flags & kToggleFlags[i]) ? 1 : 0); cfg_update(b); }
    if (page == 14 && (before.flags != opts_.flags || before.sound_flags != opts_.sound_flags)) {
        if ((before.flags ^ opts_.flags) & 0x1000) { std::snprintf(b, sizeof b, "soundenable = %d\n", (opts_.flags & 0x1000) ? 1 : 0); cfg_update(b); }
        if ((before.flags ^ opts_.flags) & 0x2000) { std::snprintf(b, sizeof b, "music = %d\n", (opts_.flags & 0x2000) ? 1 : 0); cfg_update(b); }
        options_write_audio();
    }
}

void Engine::fire(const KeyBinding& k) {
    if (k.s && k.proc != 0) k.s->invoke(k.proc);   // 0x4294f4/0x429517: procedure 0 is not called
}

// short form for tests/scripts: SDL scancode -> InputEvent with US characters
static InputEvent input_us(int sc) {
    InputEvent e; e.scancode = sc;
    if (sc >= 4 && sc <= 29) e.keycode = 'a' + (sc - 4);
    else if (sc >= 30 && sc <= 38) e.keycode = '1' + (sc - 30);
    else if (sc == 39) e.keycode = '0';
    return e;
}
// 0x44d9e0, index 18–29: button bits of 0x433660 → state (0x44daa0: set and 0 → 1, set otherwise → −1, else 0); newly pressed queues
// the code (table 0x5c5348) and sets the deadline to now + 500 ms (0x44da12), held again after the deadline has passed (0x44da3a)
void Engine::poll_joystick() {
    const uint32_t bits = joy_bits(joy_);
    for (size_t i = 0; i < 12; ++i) {
        int& st = joy_state_[i];
        st = (bits & kJoyButtons[i].bit) ? (st ? -1 : 1) : 0;
        bool fire = false;
        if (st == 1) { st = -1; joy_repeat_[i] = now_ + 500; fire = true; }
        else if (st == -1 && joy_repeat_[i] < now_) { joy_repeat_[i] = now_ + 500; fire = true; }
        if (fire) { InputEvent ev; ev.code = kJoyButtons[i].event; key_event(ev, true); }
    }
}

bool Engine::joy_action_held(int id) const {
    for (size_t i = 0; i < 8; ++i)   // 0x4344ac–0x434543: buttons 1–8, not the d-pad
        if (joy_state_[i]) for (int a : bindings_.actions_for(KeyList::Direct, kJoyButtons[i].direct)) if (a == id) return true;
    return false;
}

// page CONTROLS (init 0x46acf0). USE JOYSTICK 0x46b2b0: without a device (0x433bf0) "No joystick detected." (SDB 0xdb, [0x6332d0]),
// otherwise click 0x44ccb0 and 0x443150: invert flag [0x5c3e74]; when switching on without a calibration (0x433d90) first 0x46b480,
// if that fails it stays off. RECALIBRATE 0x46b350 (id 0): 0x46b480, then click 0x44ccb0.
void Engine::joy_menu_button(int i) {
    const bool audio = (opts_.flags & 0x1000) != 0;
    if (i == 1) { joy_calib_start(false); return; }
    if (!joy_.present) { menu_->show_notice(0xdb, false); return; }
    ui_beep(0, audio);
    if (!joy_on_ && !joy_cal_) joy_calib_start(true);
    else joy_on_ = !joy_on_;
}

// 0x46b480: create joy001.flc (0x46b890, start value / 64 for the window), remove the message (0x46b3a0); without a device 0xdb and end with success
// (0x46b4d0–0x46b4f5 → 0x46b860), otherwise text 0xdd and wait
void Engine::joy_calib_start(bool toggle) {
    menu_->clear_notice();
    if (!joy_.present) {
        menu_->show_notice(0xdb, false);
        log_line("calibrateJoystick Done");   // 0x46b860: 0x5c95a8
        joy_calib_ = JoyCalib{}; joy_calib_.toggle = toggle;
        joy_calib_end(true);
        return;
    }
    joy_calib_ = JoyCalib{};
    joy_calib_.toggle = toggle;
    joy_calib_.x0 = joy_.x / 64;   // 0x46b903–0x46b924 (cdq/and 0x3f/sar 6 = division with truncation)
    joy_calib_.y0 = joy_.y / 64;
    joy_calib_.step = 1;
}

// one pass of the wait loops 0x46b55f/0x46b673/0x46b766 (button 1–8 = mask 0xf0f, position from 0x433920 without mask) and the
// release loops 0x46b5cb/0x46b6df/0x46b7d2; plus the window callback 0x46b930: x = 150 · (x/64) / (2 · x0) + 46 within 46…196,
// y = 141 · (y/64) / (2 · y0) + 97 in 97…238 (0x46b986–0x46b9e6)
void Engine::joy_calib_poll() {
    JoyCalib& c = joy_calib_;
    if (!c.step) return;
    const bool pressed = (joy_bits(joy_) & 0xf0f) != 0;
    const int px = joy_.present ? joy_.x : 0, py = joy_.present ? joy_.y : 0;   // 0x433934: without a device 0
    if (joy_.present && c.x0 && c.y0) {   // the original divides here without a check (idiv with x0 = 0 aborts)
        c.cx = std::clamp(150 * (px / 64) / (2 * c.x0) + 46, 46, 196);
        c.cy = std::clamp(141 * (py / 64) / (2 * c.y0) + 97, 97, 238);
    }
    if (!c.release) {
        if (pressed) { c.p[size_t(2 * (c.step - 1))] = px; c.p[size_t(2 * (c.step - 1) + 1)] = py; c.release = true; }
        return;
    }
    if (pressed) return;   // step 1 gives up after 100 000 queries ("Button still pressed!"), steps 2 and 3 wait without limit
    c.release = false;
    if (c.step < 3) { ++c.step; return; }
    // 0x46b7f9–0x46b85b: 0x433c90(device, xmin, ymin, xmax, ymax, xCentre, yCentre, 0x40, 0x40), write the line with 0x5c95c0 through 0x4437f0
    joy_cal_ = joy_calibrate(c.p[0], c.p[1], c.p[2], c.p[3], c.p[4], c.p[5], 0x40, 0x40);
    char b[96];
    std::snprintf(b, sizeof b, "joystick = %d %d %d %d %d %d %d\n", 0, c.p[0], c.p[1], c.p[2], c.p[3], c.p[4], c.p[5]);
    cfg_update(b);
    log_line("calibrateJoystick Done");
    joy_calib_end(true);
}

void Engine::joy_calib_end(bool ok) {
    const bool toggle = joy_calib_.toggle;
    joy_calib_.step = 0;
    if (toggle) joy_on_ = ok;                                   // 0x443188: result 0 → [0x5c3e74] stays 0
    else ui_beep(0, (opts_.flags & 0x1000) != 0);              // 0x46b378 → 0x44ccb0
}

void Engine::key(int code) { InputEvent e = input_us(code); key_event(e, true); held_.erase(code); poll_repeat_.erase(code); if (int d = direct_code(code)) held_dik_.erase(d); }
void Engine::key_hold(int code) { InputEvent e = input_us(code); held_.insert(code); if (int d = direct_code(code)) held_dik_.insert(d); (void)e; }
void Engine::key_up(int code) { held_.erase(code); poll_repeat_.erase(code); if (int d = direct_code(code)) held_dik_.erase(d); }

void Engine::dialog_hover_update() {
    const int h = dialog_options_pending() ? -1 : dialog_hit(mx_, my_);
    // 0x408c98…0x408cf4: when the pointer reaches a new option, the original plays its sound track (+4) if it is a sound
    // (media kind 1 from 0x407e10: not "empty", not a film), through 0x409040. The click itself plays no sound.
    if (h >= 0 && h != dialog_.hover && size_t(h) < dialog_.opts.size()) {
        const std::string& m = dialog_.opts[size_t(h)].media;
        if (!m.empty() && lower(m) != "empty" && movie_files(m).path.empty()) play_voice(m);
    }
    dialog_.hover = h;
}

void Engine::mouse_move(int x, int y) {
    mx_ = x; my_ = y;
    mouse_seen_ = true;
    if (menu_ && !dialog_.active) { if (menu_mouse_down_) menu_pointer(x, y, true); return; }
    if (station_ != Station::None && !dialog_.active) { station_move(x, y); return; }
    if (nav_ && !dialog_.active) { leave_region_move(x, y); if (nav_slider_drag_ || nav_map_drag_) nav_mouse(x, y, true); return; }
    if (!dialog_.active && !console_) screen_mouse_move(x, y);
    if (dialog_.active) {
        dialog_hover_update();
        return;
    }
    for (auto& r : regions_) {
        bool in = point_in(r.pts, x, y);
        if (in != r.inside) {
            r.inside = in;
            int p = r.proc[in ? 0 : 1];
            if (p && r.owner) r.owner->invoke(uint32_t(p));
        }
    }
}

// mouse wheel: port addition (the original queries no wheel), lists of the main menu (MainMenu::wheel) and of the stations (station_wheel)
void Engine::mouse_wheel(int notches) {
    if (console_) return;
    if (station_ != Station::None && !dialog_.active) { station_wheel(notches); return; }
    if (menu_ && !dialog_.active && !joy_calib_.step) menu_->wheel(mx_, my_, notches);
}

void Engine::mouse_button(int x, int y, bool down, int button) {
    // The mouse buttons are in no key list: 0x100/0x101 of the direct list are JOY1/JOY2 (0x434750 → 0x44d8b0 → [0x5fa530],
    // only writer 0x433660 = joyGetPosEx). So a click on the bridge does not fire.
    // Port addition (2026-12-28): in the full screen HUD left fires primary, right secondary, when the window marks the click with kMouseFire.
    // Without the mark (older mission states, tests) everything stays as in the original. At the edges left still switches the screens.
    const bool may_fire = (button & kMouseFire) != 0;
    button &= ~kMouseFire;
    MouseFire& trigger = mouse_fire_[button == 2];
    if (!down && trigger.held) { trigger.held = false; mouse_move(x, y); return; }   // belongs to the shot, switches and selects nothing
    if (down && credits_on_) return;   // end credits: the mouse is not queried (0x405780)
    if (down && key_waiter_) { key_waiter_->block(false); key_waiter_ = nullptr; return; }   // waitevent
    if (console_) return;
    if (station_ != Station::None && !dialog_.active) { station_mouse(x, y, down, button); return; }
    if (nav_ && !dialog_.active) { mx_ = x; my_ = y; mouse_seen_ = true; if (button != 2) nav_mouse(x, y, down); return; }   // no leaving with the right button (loop 0x4541f0)
    if (menu_ && !dialog_.active) {
        mx_ = x; my_ = y; mouse_seen_ = true;
        if (joy_calib_.step) return;   // 0x46b480 blocks: only the joystick query and Escape (0x550cc0) run
        menu_mouse_down_ = down;
        menu_press_x_ = down ? x : -1; menu_press_y_ = down ? y : -1;
        menu_beep(x, y, down, false);
        menu_pointer(x, y, down);
        if (down) if (const int j = menu_->joy_button_at(x, y); j >= 0) joy_menu_button(j);
        if (!down) { menu_click(x, y); if (menu_) menu_beep(x, y, false, true); }
        return;
    }
    // help page: button PREVIOUS (0x545850, flag 0x20) beeps on press (default 0x446800); callback 0x46ce20 on release with id 0x63:
    // [0x603068] = 1 ends the loop, click 0x44ccb0
    if (help_page_) {
        const MenuRect& r = kHelpPrevious;
        const bool in = x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
        const bool audio = (opts_.flags & 0x1000) != 0;
        mx_ = x; my_ = y; mouse_seen_ = true;
        if (button != 1) return;
        if (down) { menu_mouse_down_ = true; menu_press_x_ = x; menu_press_y_ = y; if (in) ui_beep(0, audio); return; }
        const bool hit = in && menu_pressed(r);
        menu_mouse_down_ = false; menu_press_x_ = menu_press_y_ = -1;
        if (hit) { help_page_ = false; ui_beep(0, audio); }
        return;
    }
    // dialog: the choice is made on release of the left button (event 0x100, Wine: only after mouseup; the right button gives none).
    // A film without a choice does not query the mouse (0x409d00, type 2 → 0x451a20).
    if (dialog_.active) {
        if (!down) {
            if (dialog_.opts.empty()) {
                bool hit = !dialog_.node_sound;   // text window of a node: only a click inside the window ends the waiting (0x409da7–0x409de0, window [0x5d8e54])
                if (dialog_.node_text || dialog_.reply) hit = text_window_hit(x, y);   // sayreply: 0x4075bb compares the window under the mouse   // sound without a window: the mouse is not queried (0x409d22 → 0x409d6d)
                if (!dialog_waiting_for_film() && hit) { movie_.reset(); cut_speech(); dialog_auto(); }
            } else if (button == 1) dialog_pick(dialog_hit(x, y));
        }
        return;
    }
    mouse_move(x, y);
    if (may_fire && down && mouse_fire_view() && (button == 2 || !over_screen_edge())) { trigger = {true, true}; return; }
    screen_mouse_button(down);
    for (auto& r : regions_)
        if (r.inside) {
            int p = r.proc[down ? 2 : 3];
            if (p && r.owner) r.owner->invoke(uint32_t(p));
        }
}

} // namespace sfa::engine
