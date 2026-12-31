// Script commands ships: loading, handles, state, targets, handlers, resources, rates
#include <cstdio>
#include <set>
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"
#include "game/ai_agent.hpp"
#include "game/ai_attack_plan.hpp"
#include "game/ai_steer.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"

namespace sfa::engine {

// ship rates (0x431d90 / 0x431a10): named fields of the ship object; here directly in the ship description that flight physics and combat read
static double* rate_ref(ShipInst& sh, const std::string& nm) {
    auto& d = sh.def;
    if (nm == "maxangaccelx") return &d.max_angular_acceleration[0];
    if (nm == "maxangaccely") return &d.max_angular_acceleration[1];
    if (nm == "maxangaccelz") return &d.max_angular_acceleration[2];
    if (nm == "maxangvelx") return &d.max_angular_velocity[0];
    if (nm == "maxangvely") return &d.max_angular_velocity[1];
    if (nm == "maxangvelz") return &d.max_angular_velocity[2];
    if (nm == "maxvelocity") return &d.max_velocity;
    if (nm == "maxaccelx") return &d.max_acceleration[0];
    if (nm == "maxaccely") return &d.max_acceleration[1];
    if (nm == "maxaccelz") return &d.max_acceleration[2];
    if (nm == "phaser damage") return &d.primary_damage;
    if (nm == "photon damage") return &d.secondary_damage;
    if (nm == "armor rating") return &d.armor_rating;
    if (nm == "repair rate") return &sh.repair_rate;
    return nullptr;   // Phaser/Photon Recharge, Shield Repair Rate: not modelled as single values
}

// The original reads and writes the flight fields raw (0x431a10 / 0x431d90: MOV, no conversion), so in the scaled measure after
// 0x51b0b0: MaxAngVel +0x2d0… and MaxVelocity +0x2f4 per second (.SHP · 20), MaxAccel +0x2f8… and MaxAngAccel +0x2e8… per s² (.SHP · 400).
// The port keeps the .SHP values (per tick); script values are therefore converted (M21 PumpUpSpeed: MaxVelocity 15000 = 750 per tick).
static double rate_scale(const std::string& nm) {
    if (nm == "maxvelocity" || nm.starts_with("maxangvel")) return 20.0;      // 0x5a7d50
    if (nm.starts_with("maxaccel") || nm.starts_with("maxangaccel")) return 400.0;   // 0x5a7de4
    return 1.0;
}

// command "crashintoobject" 0x480730 (from 0x486ff0, also shipsetcourse 0x41a1be): log 0x5ca680, controller+0x12c &= ~2, 0x4aa690,
// plan 0x497e60 (FollowObjectPlan with distance 0), 0x476af0, +0x40c = 3; the target +0x54 stays.
void Engine::order_crash_into(int h, int tg) {
    ShipInst& sh = ships_[size_t(h)];
    log_line(sh.name + " ordered to crash into " + ships_[size_t(tg)].name + " ");
    sh.ai_action = "crashintoobject"; sh.ai_follow.on = false; sh.ai_stop.on = false;
    auto& ag = plan_agents_[h];
    if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
    ag->flags &= ~2u;
    set_agent_object(*ag, tg);
    ag->set_plan(nullptr);
}

bool Engine::ops_ships(Script& s, const OpInfo& /*o*/, const std::string& n) {
    if (n == "loadship") { std::string nm = pops(s); int h = load_ship(nm); if (h < 0) log_line("loadship: unknown type " + nm); s.push(Cell::integer(to_handle(h))); return true; }
    if (n == "loadship2") {   // 0x417f40 → 0x430150/0x513010: (type, flags) – 0x400000 = hidden (0x52b680), 4 = load cloaked (only with a cloaking device)
        const int flags = popi(s); std::string nm = pops(s); int h = load_ship(nm);
        if (h < 0) log_line("loadship2: unknown type " + nm);
        else {
            if (flags & 0x400000) ships_[size_t(h)].hidden = true;
            // 0x51303f: flag 4 only with a cloaking device (ship+0x368 = resource "Cloak") → fully cloaked at once (0x51e8b0), otherwise message 0x5cdef4
            if (flags & 4) {
                ShipInst& sh = ships_[size_t(h)];
                if (sh.power.find("Cloak") >= 0) cloak_complete(sh);
                else log_line("loadShipState: " + sh.name + " asked to load cloaked, no cloaking device");
            }
        }
        s.push(Cell::integer(to_handle(h)));
        return true;
    }
    // mission objectives (0x41efd0 … 0x41f450): list per ship (ship+0x4c0), entry 0xc: +0 id, +4 text, +8 state, +0xa visible.
    // state: display 0x405240 colours 1 grey, 2 green, 3 red.
    if (n == "shipaddobjective") {   // (ship, id, text, visible)
        const bool vis = popi(s) != 0; std::string text = pops(s); std::string id = pops(s); const int h = poph(s);
        fail_if_gone(s, h, "Invalid ship passed to shipaddobjective");   // K79
        if (h >= 0 && size_t(h) < ships_.size()) {
            // 0x404920: the same id (stricmp 0x598a60, search 0x404ae0) is reused (0x404b30 empties, state 1), otherwise
            // appended; new state 1 (0x40499f/0x404ab2)
            auto& ob = ships_[size_t(h)].objectives;
            auto it = std::find_if(ob.begin(), ob.end(), [&](const auto& o) { return lower(o.id) == lower(id); });
            if (it != ob.end()) { it->text = text; it->visible = vis; it->state = 1; }
            else ob.push_back({id, text, vis, 1});
        }
        return true;
    }
    if (n == "shipdeleteobjective" || n == "setobjectivestate" || n == "setobjectivevisible") {
        const int val = n == "shipdeleteobjective" ? 0 : popi(s); std::string id = pops(s); const int h = poph(s);
        fail_if_gone(s, h, n == "shipdeleteobjective" ? "Invalid ship passed to shipdeleteobjective"
                           : n == "setobjectivestate" ? "Invalid ship passed to shipsetobjectivestate" : "Invalid ship passed to shipsetobjectivevisible");   // K79
        if (h < 0 || size_t(h) >= ships_.size()) return true;
        auto& ob = ships_[size_t(h)].objectives;
        for (size_t i = 0; i < ob.size(); ++i) if (lower(ob[i].id) == lower(id)) {
            if (n == "shipdeleteobjective") ob.erase(ob.begin() + std::ptrdiff_t(i));
            else if (n == "setobjectivestate") { ob[i].state = val; log_line("objective " + id + ": state " + std::to_string(val)); }
            else {
                ob[i].visible = val != 0;
                if (val) log_line("objective visible: " + ob[i].text);
                // On a direct jump the call of UDBillBoard from the radio message
                // ContinueVLD2 is missing. At the destination make up for the same original procedure for the bridge display.
                if (val && lower(s.name) == "m07x.int" && s.ip() == 0xbdd2 && ships_[size_t(h)].system == "omega123" &&
                    std::none_of(billboards_.begin(), billboards_.end(), [](const Billboard& b) { return b.name == "Line2"; })) {
                    const auto& procs = s.file().procs;
                    for (size_t k = 0; k < procs.size(); ++k)
                        if (procs[k].name == "UDBillBoard") { s.call_sync(uint32_t(k)); break; }
                }
            }
            break;
        }
        return true;
    }
    if (n == "shipdeleteobjectives") {
        const int h = poph(s);
        fail_if_gone(s, h, "Invalid ship passed to shipdeleteobjectives");   // K79
        if (h < 0 || size_t(h) >= ships_.size()) return true;
        // M07 creates the three objectives in start/addObjectives. The later call in the
        // log follow-up deletes exactly this list, which UpdateObjectiv and the scan keep using.
        // Deliberate deviation: the original deletes it and shows no objectives here (comparison 2026-12-24);
        // project decision 2026-12-24: the list stays visible in the port (K87).
        if (lower(s.name) == "m07x.int" && s.ip() == 0x5a8e) return true;
        ships_[size_t(h)].objectives.clear();
        return true;
    }
    if (n == "shipsethidden") { const bool on = popi(s) != 0; const int h = poph(s); if (auto* sh = live_ship(h)) set_ship_hidden(*sh, h, on); return true; }   // 0x41f4c0 → 0x52b680
    if (n == "validshiphandle") {   // 0x41a610 → 0x42fbe0: entry type 1 and +0x1cc & 0x2000081 = 0 (bit 1 = dying phase 0x526020, 0x2000000 = dismantled 0x5260d0;
                                    // 0x80 is only set by 0x5268b8 on the same path after 0x52614b, so never without 0x2000000)
        const int h = poph(s);
        const ShipInst* sh = live_ship(h);   // objects (type 2) are invalid here (0x42fc0e)
        s.push(Cell::integer(sh && !sh->deleted && !sh->combat.dying && !sh->combat.torn_down));
        return true;
    }
    if (n == "shipname") { std::string nm = pops(s); int h = poph(s); if (h >= 0 && size_t(h) < ships_.size()) ships_[size_t(h)].name = nm; return true; }
    // hail list (0x41a200 → 0x529280): addhail(ship, target), removehail(ship, target), addstarfleethail() = external camera (0x432520) at the player
    if (n == "addhail" || n == "removehail") {
        const int tg = poph(s); const int h = poph(s);
        fail_if_gone(s, h, n == "addhail" ? "Can't find ship pointer in addhail." : "Can't find ship pointer in removehail.");   // 0x41a296 (K79)
        if (h < 0 || size_t(h) >= ships_.size()) return true;
        // target already dismantled (0x526c90 → 0x430020 zeroes the entry): 0x431290 returns 0, the object search 0x431480 (0x41a2c3 / 0x41a414) rejects
        // a ship handle at once → abort through 0x429720 (0x5bc190 / 0x5bc284)
        fail_if_gone(s, tg, n == "addhail" ? "Couldn't make out what targ was in addhail." : "Couldn't make out what targ was in removehail.", true);
        auto& l = ships_[size_t(h)].hails;
        if (n == "addhail") ships_[size_t(h)].hail_list = true;   // 0x5292af: create the list before the search
        if (n == "removehail") l.erase(std::remove(l.begin(), l.end(), tg), l.end());
        else if (tg >= 0 && std::find(l.begin(), l.end(), tg) == l.end()) l.push_back(tg);   // 0x529280: what exists stays in its place
        return true;
    }
    if (n == "addstarfleethail") {
        if (player_ < 0) s.fail("Can't find player ship pointer in addstarfleethail.");   // 0x41a301 through 0x429720
        const int cam = camera_index();
        auto& l = ships_[size_t(player_)].hails;
        ships_[size_t(player_)].hail_list = true;
        if (std::find(l.begin(), l.end(), cam) == l.end()) l.push_back(cam);
        return true;
    }
    if (n == "shipsetscan") {   // (ship, procedure): scan handler; dismantled ship: only message 0x5be338 (0x41f626, K79)
        const int proc = popi(s); const int h = poph(s);
        if (!live_ship(h)) { log_line("Ship is invalid to shipsetscan."); return true; }
        scan_handlers_[h] = {&s, proc}; return true;
    }   // (ship, procedure): scan handler
    if (n == "shipsetidentified") { const bool on = popi(s) != 0; const int h = poph(s); fail_if_gone(s, h, "shipSetIdentified: Couldn't find ship\n"); if (h >= 0 && size_t(h) < ships_.size()) ships_[size_t(h)].identified = on; return true; }   // 0x41ecc0
    // ArmorRating (factor in the damage loss ArmorRating * DamageModifier * damage * 0.01; 0 = invulnerable)
    if (n == "shipsetarmorrating") {
        const Cell v = s.pop(); const int h = poph(s);
        const double r = (v.t & 0xF7FF) == script::T_FLOAT ? double(v.f()) : double(int32_t(v.v));
        if (auto* sh = live_ship(h)) sh->def.armor_rating = r;
        return true;
    }
    if (n == "shipgetarmorrating") { const int h = poph(s); s.push(Cell::real(float(live_ship(h) ? live_ship(h)->def.armor_rating : 0.0))); return true; }
    if (n == "getshipstat") {   // (ship, resource) 0x418ce0 → 0x430e40: state of the resource (+0x3c, 0..1) × 100 as integer
        const std::string res = lower(pops(s)); const int h = poph(s);
        int v = -2;   // original: 0xfffe invalid ship
        if (h >= 0 && size_t(h) < ships_.size()) v = int(res_view(ships_[size_t(h)], res).health * 100.0);
        s.push(Cell::integer(uint32_t(v)));
        return true;
    }
    if (n == "blowshitup") {   // 0x41a9d0 → 0x4320d0: destroy the ship through the normal death path (0x526020) unless it is already dying (flag 0x2000000)
        const int h = poph(s);
        fail_if_gone(s, h, "Invalid ship handle passed to blowShipUp. (%d)");   // K79
        destroy_ship(h);
        return true;
    }
    if (n == "validshiphandle2") { const int h = poph(s); s.push(Cell::integer(live_any(h) != nullptr)); return true; }   // 0x41a6a0 → 0x42fc30: any object, valid until the removal zeroes the entry (0x526c90)
    if (n == "deleteobject") {   // 0x418540: remove an object – port: invisible and dead (indices stay stable)
        const int h = poph(s);
        fail_if_gone(s, h, "Error deleting object", true);   // 0x418584 → 0x430220 = 0 → 0x418592
        if (h != player_) {
            // ship (0x512ec0): only 0x2000000, the entry is zeroed only in the next ship tick (0x5228e6, world.cpp); object (0x469d90): at once
            if (live_object(h)) ships_[size_t(h)].combat.handle_gone = true;
            release_hit_lights(h);
            ships_[size_t(h)].combat.alive = false; ships_[size_t(h)].hidden = true; ships_[size_t(h)].deleted = true; ships_[size_t(h)].system.clear();
            for (auto& o : ships_) if (o.probe_owner == h) o.probe_owner = -1;   // 0x526dc1–0x526dcb
        }
        return true;
    }
    if (n == "findobj") {   // 0x419880: object by name (ships; "external camera" does not exist in the port → 0)
        const std::string nm = lower(pops(s));
        int r = 0;
        for (size_t i = 0; i < ships_.size(); ++i) if (lower(ships_[i].name) == nm) { r = int(i) + 1; break; }
        if (r == 0 && nm == "external camera") r = camera_index() + 1;   // external camera (object without a model); becomes the view with shipsetplayer
        if (r == 0) r = planet_object(nm) + 1;   // planets, moons, sun of the registered systems are objects in the original as well
        s.push(Cell::integer(r > 0 ? to_handle(r - 1) : 0u));
        return true;
    }
    if (n == "shipsetplayer") { player_ = poph(s); prox_.stage = 0; return true; }   // 0x418720 → 0x5257b0 (sets ship+0x2b0 = 0); 0 = no player
    if (n == "showview") {   // 0x418810 → 0x430c80: invalid handle → abort "Error showing view" (0x5bb768 through 0x429720)
        const int h = poph(s);
        if (h < 0 || size_t(h) >= ships_.size()) s.fail("Error showing view");
        // 0x525680 → 0x525690: close the open station/navigation (0x53e470 → 0x53d640; in the original then a 50 ms repetition
        // 0x4107d0 → 0x525770 until the modal loop returns; at once in the port), then set player (0x5257b0) and camera
        close_view();
        view_open_ = true;
        if (player_ != h) { player_ = h; prox_.stage = 0; }
        radar_facing_ = 3;
        screen_setup_pointer();   // 0x525737 → 0x50a7c0
        return true;
    }
    if (n == "getprimaryname" || n == "getsecondaryname") {
        int h = poph(s);
        const ShipInst* sh = live_ship(h);   // K79; without a ship the integer 0 (0x41ddd3: 0x4299c0(0), type 0xc001)
        if (sh) s.push(s.new_string(n == "getprimaryname" ? sh->def.primary_name : sh->def.secondary_name)); else s.push(Cell::integer(0));
        return true;
    }
    if (n == "shipdisablehandler") { int proc = popi(s); int h = poph(s); disable_handlers_[h] = {&s, proc}; return true; }
    if (n == "istractoring") { int h = poph(s); fail_if_gone(s, h, "Invalid ship handle (%d) passed to istractoring"); s.push(Cell::integer(h >= 0 && size_t(h) < ships_.size() ? to_handle(ships_[size_t(h)].combat.tractor_target) : 0u)); return true; }
    if (n == "istractored") { int h = poph(s); fail_if_gone(s, h, "Invalid ship handle (%d) passed to istractored"); s.push(Cell::integer(h >= 0 && size_t(h) < ships_.size() ? to_handle(ships_[size_t(h)].combat.tractored_by) : 0u)); return true; }
    if (n == "shipdeathhandler" || n == "shipdamagehandler") {   // (ship, procedure)
        int proc = popi(s); int h = poph(s);
        (n == "shipdeathhandler" ? death_handlers_ : damage_handlers_)[h] = {&s, proc};
        return true;
    }
    if (n == "setactivatehandler") {   // 0x4190d0 → 0x527fc0 (resource +0x5c/+0x64): call when the resource is switched on/off (0x51bc00, Engine::res_act)
        int proc = popi(s); std::string nm = lower(pops(s)); const int h = poph(s);
        // 0x527fc0: resource through 0x512630, if missing → nothing; procedure 0 → script 0 (no handler); the same values also into the
        // direct subresources (+0x4c/+0x54, 0x527fff)
        if (h < 0 || size_t(h) >= ships_.size()) return true;
        const auto& net = ships_[size_t(h)].power;
        const int r = net.find(nm);
        if (r < 0) return true;
        std::vector<int> targets{r};
        targets.insert(targets.end(), net.res[size_t(r)].children.begin(), net.res[size_t(r)].children.end());
        for (int t : targets) {
            const std::string key = std::to_string(h) + ":" + lower(net.res[size_t(t)].name);
            if (proc == 0) activate_handlers_.erase(key);
            else activate_handlers_[key] = {&s, proc};
        }
        return true;
    }
    if (n == "setusehandler") {   // (ship, system/function, procedure): handler for the use of a ship function
        int proc = popi(s); std::string nm = lower(pops(s)); const int h = poph(s);
        use_handlers_[std::to_string(h) + ":" + nm] = {&s, proc};   // per ship (resource of the ship, +0x58/+0x60)
        return true;
    }
    if (n == "shipsetfriendly") {   // (ship, value)
        int v = popi(s); int h = poph(s);
        fail_if_gone(s, h, "Invalid Ship passed to shipsetfriendly");   // K79
        if (h >= 0 && size_t(h) < ships_.size()) ships_[size_t(h)].friendly = v != 0;
        return true;
    }
    if (n == "shipgetalertstatus") {   // (ship) 0x41ed80: flags 0x20000 → 1 (red), 0x40000 → 2 (yellow), 0x80000 → 3 (green); internally 0 red, 1 yellow, 2 green
        int h = poph(s);
        fail_if_gone(s, h, "shipGetAlertStatus: couldn't find ship\n");   // K79
        s.push(Cell::integer(h >= 0 && size_t(h) < ships_.size() ? ships_[size_t(h)].alert + 1 : 0));
        return true;
    }
    if (n == "shipsetalertstatus") {   // (ship, level 1..3) 0x41ebb0 → 0x52b3c0; other values: script error "Invalid alert status"
        int lvl = popi(s); int h = poph(s);
        if (lvl < 1 || lvl > 3) s.fail("Invalid alert status " + std::to_string(lvl) + " given to shipSetAlertStatus\n");   // 0x41ec5b
        fail_if_gone(s, h, "shipSetAlertStatus: Couldn't find ship\n");   // K79 (order relative to the level check not read)
        if (h >= 0 && size_t(h) < ships_.size()) apply_alert(ships_[size_t(h)], lvl - 1);
        return true;
    }
    if (n == "shipaction") {   // (ship, command, target|name, 0) 0x4180d0 → 0x4305d0 → AI command table from 0x4ab6a0
        const Cell tc = s.pop(); (void)tc; Cell c3 = s.pop(); const std::string act0 = pops(s); const int h = poph(s);
        const std::string act = lower(act0);
        ShipInst* sh = live_ship(h);   // K79
        if (!sh) { log_line("shipAction: Invalid actor given to shipAction"); return true; }
        // 0x430627–0x43071e: target 0 = without target. Otherwise the handle entry must be occupied (type 1 ship, 2 object), otherwise only the message
        // (0x5c2144; without bit 0x40000000 0x5c20f4) and no effect. M18X FirstWave hits this when the player has just been destroyed.
        if ((c3.t & 0xF7FF) != script::T_STR && c3.v != 0 && !live_any(from_handle(c3.v))) {
            log_line("shipAction error: Invalid target given to shipAction " + std::string(c3.v & 0x40000000u ? "1" : "3"));
            return true;
        }
        if (act == "tailgunner") sh->tailgun_look = true;   // 0x430668/0x4306d2/0x430729: _stricmp → 0x52d530(ship, 1), before the command
        // target: ship handle (integer) or name (string)
        int tg = -1;
        if ((c3.t & 0xF7FF) == script::T_STR) { const std::string nm = lower(s.to_string(c3)); for (size_t k = 0; k < ships_.size(); ++k) if (lower(ships_[k].name) == nm) { tg = int(k); break; } }
        else tg = from_handle(c3.v);
        // target type of the dispatcher 0x4ab6a0 (ebp+0xc from the handle: 0x430699 ship = 0, 0x430701 object = 1): if it does not fit, nothing happens
        // (0x4ac554). M15 has two ships fly "orbit" around the Klingon Base (a ship); in the original they stay put.
        if (tg >= 0 && size_t(tg) < ships_.size()) {
            static const std::set<std::string> object_only{"fleeobject", "orbit", "waitinorbit"};
            static const std::set<std::string> ship_only{
                "attack", "attackeng", "attackimpulse", "attackwarp", "avoidship", "buzzaroundship", "camerafollow", "caofffor", "disable",
                "enemytodisable", "dumbattack", "enemy", "enemytokill", "faceandshoot", "follow", "followandshoot", "hidebehindplanet", "notenemy",
                "orbitship", "ramattack", "shootat", "shootphaser1xat", "shootphoton1xat", "spinandshoot", "stickto", "stopandface", "tractor",
                "tractorfight1", "wait", "waitafar", "xfollow", "xsameplace"};
            const ShipInst& target = ships_[size_t(tg)];
            const bool object = !target.camera && target.def.id.empty();
            if ((object ? ship_only : object_only).count(act)) return true;
        }
        auto set_plan = [&](const char* p) { sh->ai_action = p; sh->ai_target = tg; sh->ai_follow.on = false; sh->ai_stop.on = false; };
        // 0x482370/0x482310 build a new node on every command and set it through 0x476af0, even if the same plan is running.
        // Port: empty the plan of the agent; step_ai_plan rebuilds it in the next tick.
        const auto renew_plan = [&] { if (auto it = plan_agents_.find(h); it != plan_agents_.end() && it->second) it->second->set_plan(nullptr); };
        // controller+0x12c bit 2 (agent_flag::kWaitAfterEnemyDrop). Setting it creates the controller; without a controller the bit is off.
        const auto wait_bit = [&](bool on) {
            auto it = plan_agents_.find(h);
            if ((it == plan_agents_.end() || !it->second) && !on) return;
            auto& ag = plan_agents_[h];
            if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
            if (on) ag->flags |= game::agent_flag::kWaitAfterEnemyDrop; else ag->flags &= ~game::agent_flag::kWaitAfterEnemyDrop;
        };
        // 0x4aa950 / 0x4aa9c0: bit 2 set → message 7 with plan WaitMid 0x4a1530 ("WaitMid %s", setup 0x4a1450 = 0x4a0fd0(10000, 50000)).
        // Port: plan through ai_action "waitmid", step_ai_plan sets it in the next tick; the agent's target +0x54 stays.
        const auto wait_mid_if_flagged = [&] {
            auto it = plan_agents_.find(h);
            if (it == plan_agents_.end() || !it->second || !(it->second->flags & game::agent_flag::kWaitAfterEnemyDrop)) return;
            sh->ai_action = "waitmid"; sh->ai_follow.on = false; sh->ai_stop.on = false;
        };
        // enemy entry (0x4aa7d0 / 0x4aa890): create it if missing; clear or set entry bit 1 ("disable").
        const auto mark_enemy = [&](bool disable) {
            if (tg < 0) return;
            if (std::find(sh->enemies.begin(), sh->enemies.end(), tg) == sh->enemies.end()) sh->enemies.push_back(tg);
            auto& m = sh->disable_marks;
            m.erase(std::remove(m.begin(), m.end(), tg), m.end());
            if (disable) m.push_back(tg);
        };
        const auto drop_enemy = [&](int t) {
            sh->enemies.erase(std::remove(sh->enemies.begin(), sh->enemies.end(), t), sh->enemies.end());
            sh->disable_marks.erase(std::remove(sh->disable_marks.begin(), sh->disable_marks.end(), t), sh->disable_marks.end());
        };
        // Attack 0x480080, AttackEng 0x4800f0, AttackImpulse 0x480160, AttackWarp 0x480230, FollowAndShoot 0x480f10, ShootAt 0x481bf0:
        // target ≠ self → set target (0x4aa540) and enemy entry without disable bit (0x4aa7d0); AttackObject 0x4801d0 does not call it.
        const bool self_target = tg >= 0 && &ships_[size_t(tg)] == sh;
        if (!self_target && (act == "attack" || act == "attackeng" || act == "attackimpulse" || act == "attackwarp" || act == "followandshoot"))
            mark_enemy(false);
        if (act == "attack" || act == "attackeng" || act == "attackimpulse" || act == "attackwarp") {
            // 0x4ab723/0x4ab75a/0x4ab791/0x4ab7f4: only with a ship target. Log 0x5ca42c/0x5ca448/0x5ca470/0x5ca4b0, target = self → 0.
            // Otherwise controller+0x12c |= 2 (wait_bit), 0x4aa540, 0x4aa7d0, PRoot 0x4a5380 with EDX = 0/"Engineering" 0x5c3444/"Impulse"
            // 0x5c58e8/"Warp" 0x5c58f0, plan change 0x476af0, +0x40c = 3.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                const std::string& tn = ships_[size_t(tg)].name;
                const char* sub = act == "attackeng" ? "Engineering" : act == "attackimpulse" ? "Impulse" : act == "attackwarp" ? "Warp" : "";
                log_line(act == "attackeng" ? sh->name + " ordered to attack engineering on " + tn
                         : act == "attackimpulse" ? sh->name + " ordered to attack impulse on " + tn
                         : act == "attackwarp" ? sh->name + " ordered to attack warp cells on " + tn
                         : sh->name + " ordered to attack " + tn);
                if (!self_target) {
                    wait_bit(true);
                    set_plan("attack");
                    // Port: otherwise the agent is only created in step_ai_plan; build PRoot here so that the subsystem name arrives.
                    {
                        auto& ag = plan_agents_[h];
                        if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                        ag->set_plan(game::build_attack_root(attack_hooks(h), sub));
                    }
                }
            }
        }
        else if (act == "shootat") {   // 0x4ac02f → 0x481bf0: only with a ship target; log 0x5caa84, target = self → 0
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to shoot at " + ships_[size_t(tg)].name);
                // 0x4aa540, 0x4aa7d0, leaf plan "JustShoot" 0x4991a0 (setup 0x4990c0), plan change 0x476af0, +0x40c = 1
                if (!self_target) { mark_enemy(false); set_plan("shootat"); renew_plan(); }
            }
        }
        else if (act == "shootphoton1xat") {   // 0x4ac07f → 0x481d00: only with a ship target; log 0x5caacc, target = self → 0
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to shoot photon 1 time at " + ships_[size_t(tg)].name);
                // plan ShootPhoton1xPlan 0x496370 (target → plan+0x48), change of plan 0x476af0, +0x40c = 1; not controller flag 2 and 0x4aa600
                if (!self_target) { set_plan("shootphoton1xat"); renew_plan(); }
            }
        }
        else if (act == "shootphaser1xat") {   // 0x4ac04e → 0x481c50: only with a ship target (0x4ac060); log 0x5caaa0, target = self → 0
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to shoot phaser 1 time at " + ships_[size_t(tg)].name);
                // plan ShootPhaser1xPlan 0x495750 (target → plan+0x48), change of plan 0x476af0, +0x40c = 1
                if (!self_target) { set_plan("shootphaser1xat"); renew_plan(); }
            }
        }
        else if (act == "shootphaser1xatobject") {   // 0x4ac0b0 → 0x481db0: any object; log 0x5caaa0, without self target check
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to shoot phaser 1 time at " + ships_[size_t(tg)].name);
                // plan ShootPhaser1xAtObjectPlan 0x495d50 (target → plan+0x48), change of plan 0x476af0, +0x40c = 1; no 0x4aa540/0x4aa7d0
                set_plan("shootphaser1xatobject"); renew_plan();
            }
        }
        else if (act == "shootphoton1xatobject") {   // 0x4ac0d9 → 0x481e60: any object; log 0x5caacc, without self target check
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to shoot photon 1 time at " + ships_[size_t(tg)].name);
                // plan ShootPhoton1xAtObjectPlan 0x496970 (target → plan+0x48), change of plan 0x476af0, +0x40c = 1; no 0x4aa540/0x4aa7d0
                set_plan("shootphoton1xatobject"); renew_plan();
            }
        }
        else if (act == "blindlyshoot") {   // 0x4ab893 → 0x4802a0: without target; plan BlindlyShootPlan 0x493ca0, change of plan 0x476af0, +0x40c = 1
            set_plan("blindlyshoot"); renew_plan();
            log_line(sh->name + " ordered to blindly shoot");   // 0x5ca4d8, only after the change of plan
        }
        else if (act == "waitafar") {   // 0x4ac350 → 0x482490: target type ship, the target may be missing
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to wait to attack " + ships_[size_t(tg)].name + " (from afar)");   // 0x5cacdc
                if (!self_target) { mark_enemy(false); log_line(sh->name + " now considers " + ships_[size_t(tg)].name + " to be an enemy"); }   // 0x481950
            } else log_line(sh->name + " ordered to wait to attack (from afar)");   // 0x5cacb0
            // also with target = self: plan WaitAfar 0x4a15d0 (EDX = 0), change of plan 0x476af0, controller+0x12c |= 2, +0x40c = 3
            wait_bit(true); set_plan("waitafar"); renew_plan();
        }
        else if (act == "wait") {   // 0x4ac315 → 0x482420: target type ship, the target may be missing
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to wait to attack " + ships_[size_t(tg)].name);   // 0x5cac8c
                if (!self_target) { mark_enemy(false); log_line(sh->name + " now considers " + ships_[size_t(tg)].name + " to be an enemy"); }   // 0x481950
            } else log_line(sh->name + " ordered to wait to attack");   // 0x5cac6c
            // also with target = self: plan WaitClose 0x4a1490 (EDX = 0), change of plan 0x476af0, controller+0x12c |= 2, +0x40c = 3
            wait_bit(true); set_plan("wait"); renew_plan();
        }
        else if (act == "attackobject") {   // 0x4ab7d8: target ≠ 0 → 0x4801d0 (no self test)
            // The dispatcher does not check the target type here; every valid target counts as an object.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to attack " + ships_[size_t(tg)].name + " ");   // 0x5ca494
                sh->ai_action = "attackobject"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), PRoot 0x4a5f80 (change of plan 0x476af0), +0x40c = 3; the target stays.
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                set_agent_object(*ag, tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "camerafollow") {   // 0x4ab98c: ship = 0, object ≠ 0 → 0x480480 (no log, no check for the own ship)
            // CameraFollowPlan 0x494c60(agent, object, 500 [0x407f4000], π·0.25 [0x5a6770]·[0x5a6788]), setup 0x494880, 0x476af0, +0x40c = 3
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                sh->ai_action = "camerafollow"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                sh->cam_follow = {};
                sh->cam_follow.on = true;
                sh->cam_follow.target = tg;
                sh->cam_follow.radius = 500.0;
                sh->cam_follow.cone = 3.141592653589793 * 0.25;
            }
        }
        else if (act == "buzzaroundship") {   // 0x4ab955: ship = 0, object ≠ 0 → 0x4803c0
            // log 0x5ca530 stands before the checks (0x4803ec); the CRT writes %s of a null pointer as "(null)"
            log_line(sh->name + " ordered to buzz around " + (tg >= 0 && size_t(tg) < ships_.size() ? ships_[size_t(tg)].name : std::string("(null)")));
            if (tg >= 0 && size_t(tg) < ships_.size() && tg != h) {   // 0x4803f4/0x48040b: Z ≠ own ship, Z ≠ 0
                sh->ai_action = "buzzaroundship"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // controller+0x12c &= ~2, plan 0x494790 (BuzzAroundShipPlan, +0x48 = Z), 0x476af0, +0x40c = 3
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                ag->set_object(tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "hidebehindplanet") {   // 0x4abd8c: ship = 0, object ≠ 0 → 0x481710
            if (tg >= 0 && size_t(tg) < ships_.size() && tg != h) {   // 0x481735/0x481739: object ≠ 0 and ≠ own ship
                log_line(sh->name + " ordered to hide from " + ships_[size_t(tg)].name + " behind nearest planet");   // 0x5ca8ec
                sh->ai_action = "hidebehindplanet"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // plan 0x498f50 (HideBehindPlanetPlan, +0x48 = object), 0x476af0, +0x40c = 3; no 0x4aa690, no controller+0x12c.
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->set_object(tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "hitobject") {   // 0x4abdb1: object ≠ 0 → 0x4817c0(agent, object, 30.0)
            // without a check of the target type, like attackobject.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to hit " + ships_[size_t(tg)].name + " in 30.000000 sec");   // 0x5ca920 ("%f")
                sh->ai_action = "hitobject"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), plan 0x498380 (change of plan 0x476af0), +0x40c = 3; the target stays.
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                set_agent_object(*ag, tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "dumbattack") {
            // 0x480820 (dispatcher 0x5cb09c, only with a ship target): log 0x5ca6c0 before the self test, target = self → 0. Otherwise plan
            // 0x49f9d0(agent, target), change of plan 0x476af0, +0x40c = 3. Target and enemy entry are only set by the plan setup 0x49f8d0.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to (dumb) attack " + ships_[size_t(tg)].name);
                if (!self_target) { set_plan("dumbattack"); renew_plan(); }   // controller+0x12c |= 2 only in the setup (0x49f907)
            }
        }
        else if (act == "faceandshoot") {
            // 0x480930 (only with a ship target): log 0x5ca70c before the self test, target = self → 0. Otherwise plan 0x49b710(agent, 0x100, target),
            // change of plan 0x476af0, +0x40c = 3. No 0x4aa540/0x4aa7d0; enemy and alert are set by the setup 0x49a960.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to face and shoot " + ships_[size_t(tg)].name);
                if (!self_target) { set_plan("faceandshoot"); renew_plan(); }
            }
        }
        else if (act == "spinandshoot") {
            // 0x481f70 (dispatcher 0x4ac140, only with a ship target): log 0x5cab50 before the self test, target = self → 0. Otherwise plan
            // 0x49c620(agent, target), change of plan 0x476af0, +0x40c = 3. No 0x4aa540/0x4aa7d0; enemy and alert are set by the setup 0x49c310.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to spin and shoot " + ships_[size_t(tg)].name);
                if (!self_target) { set_plan("spinandshoot"); renew_plan(); }
            }
        }
        else if (act == "stopandface") {
            // 0x4ac230 → 0x482220 (only with a ship target): log 0x5cabec before the self test, target = self → 0. Otherwise plan 0x49a610
            // (target in plan+0x48), change of plan 0x476af0, +0x40c = 3; no enemy entry, controller+0x12c stays.
            // Port: the target is in ai_target (the original leaves agent+0x54 unchanged).
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to stop and face " + ships_[size_t(tg)].name);
                if (!self_target) { set_plan("stopandface"); renew_plan(); }
            }
        }
        else if (act == "followandshoot") {
            // 0x480f10 (dispatcher 0x4abc7b, only with a ship target): log 0x5ca7e8 before the self test, target = self → 0. Otherwise
            // controller+0x12c |= 2 (wait_bit), 0x4aa600 (controller target), 0x4aa540, 0x4aa7d0 (above), plan 0x49e7d0, change of plan 0x476af0, +0x40c = 3.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to follow and shoot " + ships_[size_t(tg)].name);
                if (!self_target) { wait_bit(true); set_plan("followandshoot"); renew_plan(); }
            }
        }
        else if (act == "enemy" || act == "enemytokill") {   // 0x4ac4f5 → 0x481950: only with a ship target; 0x4aa7d0, log 0x5ca9c8
            if (tg >= 0 && size_t(tg) < ships_.size()) { mark_enemy(false); log_line(sh->name + " now considers " + ships_[size_t(tg)].name + " to be an enemy"); }
        }
        else if (act == "enemytodisable" || act == "disable") mark_enemy(true);   // 0x4ac50f → 0x4807f0 → 0x4aa890 ("%s now wants to disable %s")
        else if (act == "notenemy") {   // dispatcher 0x4abee4: only with a ship target → 0x4819b0 → 0x4aa9c0
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                const std::string tn = ships_[size_t(tg)].name;
                log_line(tn + " not an enemy of " + sh->name);   // 0x5cbee4
                drop_enemy(tg);
                if (sh->ai_target == tg) wait_mid_if_flagged();   // agent+0x54 = target and bit 2 → WaitMid; agent+0x54 stays
                log_line(sh->name + " removing " + tn + " from list of enemies");   // 0x5ca9ec
            }
        }
        else if (act == "noenemies") {   // 0x480600 → 0x4aa950: list +0x128 freed, bit 2 → WaitMid; then log 0x5ca620
            sh->enemies.clear(); sh->disable_marks.clear();
            wait_mid_if_flagged();
            log_line(sh->name + " clearing list of enemies");
        }
        else if (act == "off") { sh->ai_off(); }   // 0x4ac4ad
        else if (act == "on") { if (sh->ai_action == "off") sh->ai_action = sh->ai_off_prev; }   // 0x4abf2b: +0x40c |= 1 | 2, plan and target unchanged
        else if (act == "caoff") { sh->avoid_ctl.off = true; log_line(sh->name + "'s collision avoidance turned off"); }   // 0x480540
        else if (act == "caon") { sh->avoid_ctl.off = sh->avoid_ctl.shots_off = false; log_line(sh->name + "'s collision avoidance turned on"); }   // 0x480570
        else if (act == "shotcaon") { sh->avoid_ctl.shots_off = false; log_line(sh->name + "'s shot collision avoidance turned on"); }   // 0x481f40: +0x12c &= ~0x4000, 0x5cab24
        else if (act == "shotcaoff") { sh->avoid_ctl.shots_off = true; log_line(sh->name + "'s shot collision avoidance turned off"); }   // 0x481f10
        else if (act == "caofffor") {   // 0x4aba01 → 0x4805b0: only with a target ship
            if (tg >= 0 && size_t(tg) < ships_.size()) { sh->avoid_ctl.ignore = tg; log_line(sh->name + " ignoring collisions with " + ships_[size_t(tg)].name); }
        }
        else if (act == "xtargeton") { log_line("Exclusive target mode for " + sh->name + " turned ON"); sh->avoid_ctl.exclusive_target = true; }   // 0x4ac47c → 0x4826c0: controller +0x12c |= 0x8000
        else if (act == "xtargetoff") { log_line("Exclusive target mode for " + sh->name + " turned OFF"); sh->avoid_ctl.exclusive_target = false; }   // 0x4ac459 → 0x482690: controller +0x12c &= ~0x8000
        else if (act == "clearcaofffor") { sh->avoid_ctl.ignore = -1; log_line(sh->name + " clearing '''ignore collisions''' ship"); }   // 0x4805d0
        else if (act == "tractorfight1") {   // 0x4ac2f5 → 0x482370: only with a target; log 0x5cac48, target = self → nothing
            if (tg >= 0) {
                log_line(sh->name + " ordered to tractor fight1 " + ships_[size_t(tg)].name);
                // original: no 0x4aa600, agent+0x54 is only set by MakeEnemy 0x4bbb90 with plan+0x48; port: target right here (ai_target)
                if (!self_target) { set_plan("tractorfight1"); renew_plan(); }
            }
        }
        else if (act == "ramattack") {   // 0x4abfe1 → 0x481ac0: only with a target; log 0x5caa2c, target = self → nothing
            if (tg >= 0) {
                log_line(sh->name + " ordered to RamAttack " + ships_[size_t(tg)].name);
                // original: no 0x4aa600, agent+0x54 is only set by MakeEnemy 0x4bbb90 with plan+0x48; port: target right here (ai_target)
                if (!self_target) { set_plan("ramattack"); renew_plan(); }
            }
        }
        else if (act == "tractor") {   // 0x4ac26e: ship as target → 0x482310; string "off" (0x5c2fb0) → 0x528640 (release the beam)
            if (tg >= 0) {
                log_line(sh->name + " ordered to tractor " + ships_[size_t(tg)].name);   // 0x5cac2c
                if (!self_target) { wait_bit(false); set_plan("tractor"); renew_plan(); }   // controller flag 2 off, 0x4aa600, plan 0x49c280, +0x40c = 3
            } else if ((c3.t & 0xF7FF) == script::T_STR && lower(s.to_string(c3)) == "off" && sh->combat.tractor_target >= 0) {
                toggle_tractor(h);   // 0x528640: ends the running beam
            }
        }
        else if (act == "stop") { wait_bit(false); start_stop(h); }   // 0x482180: Plan "Stop" 0x49cac0
        else if (act == "stopthenoff") { wait_bit(false); start_stop(h, true); }   // 0x4821d0: Plan "StopThenAIOff" 0x49d010
        else if (act == "xstop") {   // 0x482640: log, controller flag 2 off, plan "XStop" 0x4a0f40, +0x40c = 3; the target stays (no 0x4aa600)
            log_line(sh->name + " ordered to immediate stop");
            wait_bit(false);
            sh->ai_action = "xstop"; sh->ai_follow.on = false; sh->ai_stop.on = false;
        }
        else if (act == "coastthenstop") {   // 0x480670: log, controller flag 2 off, plan 0x4a6550(T = 3.0), +0x40c = 3; the target stays
            log_line(sh->name + " ordered to coast and then stop");
            wait_bit(false);
            sh->ai_action = "coastthenstop"; sh->ai_follow.on = false; sh->ai_stop.on = false;
            sh->ai_coast = {true, true, true, 3.0, 0};
        }
        else if (act == "follow") { if (!self_target) wait_bit(false); set_plan("follow"); start_follow(h, tg); }   // 0x480eb0: FollowPlan; target ≠ self → controller+0x12c &= ~2 (0x480ed3)
        else if (act == "xfollow" || act == "xsameplace") {   // 0x4ac3b0 / 0x4ac3ef: ship target only → 0x4825a0(d1, d2) with (−1, −1) or (0, 0)
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                const std::string& tn = ships_[size_t(tg)].name;
                log_line(sh->name + (act == "xfollow" ? " ordered to xfollow " : " ordered to be at same place as ") + tn);   // 0x5cad6c / 0x5cad88
                // target ≠ self: controller+0x12c &= ~2 (0x4825f0), 0x4aa600 (agent+0x54 = target), plan XFollowPlan 0x4a0b00, 0x476af0, +0x40c = 3
                if (!self_target) { wait_bit(false); sh->ai_action = act; sh->ai_target = tg; sh->ai_follow.on = false; sh->ai_stop.on = false; }
            }
        }
        else if (act == "followobject") {   // 0x4abcde: target ≠ 0 → 0x480f80 (no self test)
            // The dispatcher does not check the target type here; every valid target counts as an object.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to follow " + ships_[size_t(tg)].name + " ");   // 0x5ca80c
                sh->ai_action = "followobject"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), plan FollowObjectPlan 0x497d60 (0x476af0), +0x40c = 3; the target stays.
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                set_agent_object(*ag, tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "crashintoobject") {   // 0x4abad1: object ≠ 0 → 0x480730
            if (tg >= 0 && size_t(tg) < ships_.size()) order_crash_into(h, tg);   // without a check of the target type, like followobject
        }
        else if (act == "flytoobjectthenaioff") {   // 0x4abcc4: object ≠ 0 → 0x480df0
            if (tg >= 0 && size_t(tg) < ships_.size()) {   // without a check of the target type, like followobject
                log_line(sh->name + " ordered to fly to " + ships_[size_t(tg)].name + " then turn AI off");   // 0x5ca7a0
                sh->ai_action = "flytoobjectthenaioff"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // controller+0x12c &= ~2, 0x4aa690, plan 0x4976d0 (FlyToObjectThenAIOffPlan), 0x476af0, +0x40c = 3; the target stays.
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                set_agent_object(*ag, tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "stickto") {   // 0x4ac1af: ship target only → 0x4820c0
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to stick to " + ships_[size_t(tg)].name);   // 0x5cab94, before the self test
                // target = self → 0. Otherwise 0x4aa540 (target), 0x4aa7d0 (enemy entry without disable bit), plan 0x48bc20 (0x476af0), +0x40c = 3;
                // controller+0x12c stays untouched.
                if (!self_target) { mark_enemy(false); set_plan("stickto"); renew_plan(); }
            }
        }
        else if (act == "orbitship") {   // 0x4abf89: ship target only → 0x481a20; log 0x5caa14, target = self → nothing
            if (tg >= 0) {
                log_line(sh->name + " ordered to orbit " + ships_[size_t(tg)].name);
                if (!self_target) { wait_bit(false); set_plan("orbitship"); renew_plan(); }   // controller flag 2 off, 0x4aa600, plan 0x499880, +0x40c = 3
            }
        }
        else if (act == "orbit") {   // 0x4abf57: object target ≠ 0 → 0x481a80, no log, no self test
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                sh->ai_action = "orbitobject"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                // controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), plan OrbitObject 0x499f60 (change of plan 0x476af0), +0x40c = 3; the target stays.
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                set_agent_object(*ag, tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "waitinorbit") {   // 0x4ac367: object target → 0x482500 (no self test)
            // log 0x5cad0c with the object position (node+0xbc…0xc4, float), controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object),
            // plan 0x4a1db0 (0x476af0), +0x40c = 3; the target stays.
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                const ShipInst& o = ships_[size_t(tg)];
                char buf[96];
                std::snprintf(buf, sizeof buf, " @(%10.2e %10.2e %10.2e)", double(float(o.flight.pos[0])), double(float(o.flight.pos[1])),
                              double(float(o.flight.pos[2])));
                log_line(sh->name + " ordered to wait in orbit around " + o.name + buf);
                sh->ai_action = "waitinorbit"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->flags &= ~2u;
                set_agent_object(*ag, tg);
                ag->set_plan(nullptr);
            }
        }
        else if (act == "flee") {   // 0x4809e0: every target type; log 0x5ca730, plan 0x49d470, +0x40c = 3; the target stays (no 0x4aa600)
            log_line(sh->name + " ordered to flee");
            sh->ai_action = "flee"; sh->ai_follow.on = false; sh->ai_stop.on = false;
            renew_plan();
        }
        else if (act == "tailgunner") {   // 0x4822d0: log 0x5cac0c, plan 0x49fc80, +0x40c = 1; target and controller flag stay
            log_line(sh->name + " ordered to do tailgunning");
            sh->ai_action = "tailgunner"; sh->ai_follow.on = false; sh->ai_stop.on = false;
            renew_plan();
        }
        else if (act == "fleeobject") {   // 0x4abc05: target type object, target ≠ 0 → 0x480a20(object, D = 20000.0); no self test
            if (tg >= 0 && size_t(tg) < ships_.size()) {
                log_line(sh->name + " ordered to flee " + ships_[size_t(tg)].name + " ");   // 0x5ca744
                sh->ai_action = "fleeobject"; sh->ai_follow.on = false; sh->ai_stop.on = false;
                {
                    // controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), plan FleeObjectPlan 0x496f20 (plan change 0x476af0), +0x40c = 3.
                    // The command target (controller+0x54, 0x4aa600) stays; FollowMonitorTarget keeps checking it.
                    auto& ag = plan_agents_[h];
                    if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                    ag->flags &= ~2u;
                    set_agent_object(*ag, tg);
                    ag->set_plan(nullptr);
                }
            }
        }
        else if (act == "warp") log_line("AI for " + sh->name + " ordered to warp out");   // 0x4ac391 → 0x482580: only log 0x5cad4c, result 1
        else if (act == "goto" || act == "goaroundenemiesto" || act == "buzzaroundpoint" || act == "save" || act == "learn") {
            // dispatcher 0x4abd1f/0x4abd57: "goto" → 0x4815c0 and "goaroundenemiesto" → 0x481600 only with target type 2 (point), 0x4ab8c7:
            // "BuzzAroundPoint" → 0x4802e0 only with target type 7, "Save" 0x4abffd → 0x481b70 and "Learn" 0x4abe2f → 0x4818c0 only with
            // target type 3 (number). No caller of 0x486ff0 (17 places) passes 2, 3 or 7: shipAction
            // 0x4305d0 only 0 and 6, net listenAI_ACTION 0x4627f0 only 0, 1 and 6. Result 0 (0x4ac554), no effect.
        }
        else if (act == "learnon" || act == "learnoff") {
            // dispatcher 0x4abe4f/0x4abe73, without a check of the target type: "LearnOn" → 0x4818c0(1), "LearnOff" → (0).
            // 0x4818c0: agent+0x54 = 0 → log 0x5ca998, result 1. Otherwise key 0x488ad0, entry 0x478020 (searches, otherwise creation 0x4777f0), then
            // 0x478190 (entry+0x40 bit 2) and 0x478170 (bit 1), each set for a value ≠ 0, otherwise cleared; log 0x5ca970/0x5ca954.
            // not implemented: store and evaluate entry+0x40 bits 1/2 (learning step, learning file 0x477db0)
            if (sh->ai_target < 0 || size_t(sh->ai_target) >= ships_.size())
                log_line("Learn command for " + sh->name + " ignored (no target ship).");
            else if (game::lrn_key(sh->def.file, ships_[size_t(sh->ai_target)].def.file)) {
                lrn_entry(*sh, ships_[size_t(sh->ai_target)], nullptr);
                log_line("AI for " + sh->name + (act == "learnon" ? " will learn (and be saved)." : " will NOT learn."));
            } else log_line("not implemented: learning key for ship names over 4 characters (0x488ad0, unset buffer bytes)");
        }
        else if (act == "immovable") sh->immovable = true;    // 0x481890: Controller-Flag 0x100000
        else if (act == "movable") sh->immovable = false;     // 0x481980
        else if (const char* loc = game::follow_pattern_location(act); loc && tg >= 0 && size_t(tg) < ships_.size()) {
            // sub-dispatcher 0x4ab2e0 (from 0x4abe10): only ship target ≠ 0, name by stricmp → 0x481040(controller, target, short form).
            const ShipInst& t = ships_[size_t(tg)];
            log_line(sh->name + " ordered to follow " + t.name + " at location " + loc);   // 0x5ca880, before the self test
            if (!self_target) {   // target = own → 0 (nothing changed)
                // D = (own+0x3b0 + target+0x3b0) · 2 ([0x5a6780], x87), offset to controller+0xe0 (0x470b20)
                const double d = (double(float(sh->radius)) + double(float(t.radius))) * 2.0;
                set_plan("followpattern");   // 0x4aa600: agent+0x54 = target
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->pattern_offset = game::follow_pattern_offset(loc, d);
                ag->set_plan(nullptr);   // plan 0x49e090, 0x476af0, +0x40c = 3; controller+0x12c bit 2 stays (unlike FollowObject)
            }
        }
        else if (act == "cloak") {            // 0x4ac529: only with resource "Cloak" (0x512630) → 0x51e710
            log_line(sh->name + " ordered to cloak");
            if (sh->power.find("Cloak") >= 0) cloak_ship(*sh);
        }
        else if (act == "uncloak") { log_line(sh->name + " ordered to uncloak"); uncloak_ship(*sh); }   // 0x4ac489 → 0x51e810
        else if (act == "stayuncloaked" || act == "stayuncloak") {   // 0x482070: only with "Cloak": flag 0x1000 on, 0x800 off, 0x51e810
            log_line(sh->name + " ordered to stay uncloaked");
            if (sh->power.find("Cloak") >= 0) { sh->stay_cloak = -1; uncloak_ship(*sh); }
        }
        else if (act == "staycloaked") {      // 0x482020: only with "Cloak": flag 0x800 on, 0x1000 off, 0x51e710
            log_line(sh->name + " ordered to stay cloaked");
            if (sh->power.find("Cloak") >= 0) { sh->stay_cloak = 1; cloak_ship(*sh); }
        }
        else if (act == "cloakatwill") sh->stay_cloak = 0;    // 0x480620: clear both flags
        else if (act == "avoidship" || act == "clearavoidship") {
            // 0x4ab82b: AvoidShip only target type 0 and target ≠ 0; 0x4aba38: ClearAvoidShip without a check. Both → 0x4aa640(controller, object):
            // +0x9c = object, name to +0xa0 (0x1f characters), or +0x9c = 0. No log, no change of plan. Reader: warp approach 0x4dbcc0.
            const bool set = act == "avoidship";
            if (!set || (tg >= 0 && size_t(tg) < ships_.size())) {
                auto& ag = plan_agents_[h];
                if (!ag) { ag = std::make_unique<game::PlanAgent>(); ag->rng = &ai_rng_; }
                ag->avoid_object = set ? tg : -1;
            }
        }
        else if (act == "avoidshipdist") {
            // 0x4ab866: only target type 5 (double) → controller+0xc0/+0xc4 = value. shipAction 0x4305d0 only passes 0 and 6: result 0, no effect.
        }
        else if (act == "currentplan") {   // 0x4abafd → [eax+0xc] (0x476660 → 0x476600): log the active plan path
            if (auto it = plan_agents_.find(h); it != plan_agents_.end() && it->second && it->second->root()) {
                log_line("Active part of plan");   // 0x5ca03c
                for (const game::PlanNode* p = it->second->root(); p; p = p->running) {
                    std::string line = "  plan node " + p->name;   // 0x5ca028
                    if (p->action) line += " | MainProcess " + p->action->name;   // 0x5ca010
                    if (p->learning && p->learning->side) line += " | Monitor " + p->learning->side->name;   // 0x5c9ffc
                    log_line(line);
                }
            }
        }
        else if (act == "+" || act == "-") {
            // 0x4ab6c2/0x4ab6eb → 0x4808d0(controller, ±1.0): controller+0x24 += value, log "rewarded" (> 0, 0x5ca6f4) or "spanked" (< 0, 0x5ca6e0).
            // The agent tick 0x476a90 resets +0x24 to 0; only read by RRewardAndHarmMonitor 0x4cc740 (→ LearningInfo+0x48, observed
            // reward), which only the learning step 0x477370 evaluates – it never runs in the shipped game (ai.md, learning). Hence only the log.
            log_line("AI for " + sh->name + (act == "+" ? " rewarded." : " spanked."));
        }
        // otherwise 0x4ac476: name not in the table → returns 0, nothing changes.
        return true;
    }
    if (n == "clearhandlers") { info_lines_.clear(); return true; }   // 0x41d140 → 0x4166d0: empties the info lines (timers, list, [0x5f6fa8] = 0), no handlers
    if (n == "shipalerthandler") { alert_handler_ = {&s, popi(s)}; return true; }
    if (n == "setshiprate") {   // (ship, name, value) 0x431d90
        const double v = numd(s.pop()); const std::string nm = lower(pops(s)); const int h = poph(s);
        fail_if_gone(s, h, "Error: invalid ship in interpretSetShipRate.");   // K79
        if (auto* sh = ship_at(h)) {
            if (nm == "generator") { if (!sh->power.gens.empty()) sh->power.gens[0].max = int(v); }   // 0x43207b: main generator [ship+0x330]+0x28 = _ftol(v)
            else if (nm == "phaser damage" || nm == "photon damage") {   // 0x43203b/0x432064: _ftol, word +0x134/+0x168 (read unsigned, 0x431bc1)
                if (double* r = rate_ref(*sh, nm)) {   // _ftol 0x596b58: FISTP qword (truncated), outside ±2^63 the indefinite value 0x8000…0
                    const float f = float(v);
                    const int64_t q = std::fabs(f) < 9.2233720368547758e18f ? int64_t(f) : INT64_MIN;
                    *r = double(uint16_t(uint64_t(q)));
                }
            }
            else if (double* r = rate_ref(*sh, nm)) *r = double(float(v)) / rate_scale(nm);   // the field is float
            else log_line("setshiprate: " + nm + " not modelled");
        }
        return true;
    }
    if (n == "getshiprate") {
        const std::string nm = lower(pops(s)); const int h = poph(s);
        fail_if_gone(s, h, "Error: invalid ship in interpretGetShipRate.");   // K79
        auto* sh = ship_at(h); double v = 0;
        if (sh) { if (double* r = rate_ref(*sh, nm)) v = *r * rate_scale(nm); else log_line("getshiprate: " + nm + " not modelled"); }
        s.push(Cell::real(float(v)));
        return true;
    }
    if (n == "shipsetunscannable") { const bool on = popi(s) != 0; const int h = poph(s); fail_if_gone(s, h, "shipsetunscannable: couldn't get ship"); if (auto* sh = ship_at(h)) sh->unscannable = on; return true; }
    // resources (Ship.c): state +0x3c (0..1), flags +0x40: 1 on, 2 operational, 0x400 destroyed. Power supply (+0x38) is not modelled.
    if (n == "shiprepairresource") {   // (ship, name, percent) 0x52d130: repair step 0x51d200 by percent·0.01 − state (percent unsigned ≤ 100)
        const uint32_t pct = std::min(uint32_t(popi(s)), 100u); const std::string nm = lower(pops(s));
        if (auto* sh = live_ship(poph(s))) {
            // "%s is destroyed, can't repair" (0x5cf600) only with flag 0x400, which the port does not keep
            if (const int r = sh->power.find(nm); r >= 0)
                res_repair(*sh, r, double(float(float(pct) * 0.01f - sh->power.res[size_t(r)].health)));   // 0x52d163 … 0x52d170 (float)
            else if (res_view(*sh, nm).destroyed) log_line(nm + " is destroyed, can't repair");
            else res_set_health(*sh, nm, pct / 100.0);
        }
        return true;
    }
    if (n == "damagesys") {   // (ship, name, amount) 0x41aef0
        const script::Cell ca = s.pop(), cn = s.pop(), cs = s.pop();
        if ((ca.t & 0xF7FF) != script::T_INT) s.fail("Invalid arg 3 type given to damage ship");   // 0x41af80 through 0x429720: abort
        if ((cn.t & 0xF7FF) != script::T_STR) s.fail("Invalid arg 2 type given to damage ship");
        if ((cs.t & 0xF7FF) != script::T_INT) s.fail("Invalid arg 1 type given to damage ship");
        const std::string nm = s.to_string(cn); const int h = from_handle(cs.v);
        ShipInst* sh = ship_at(h);
        const int r = sh ? sh->power.find(nm) : -1;   // 0x512630: resource by name (also subresources)
        if (r < 0) s.fail("Invalid resource " + nm + " passed to damageShipSys");   // 0x41b033
        // 0x41afe6–0x41b016: points = ftol(amount (fild QWORD, upper half 0) / (ArmorRating ship+0x104 · DamageModifier res+0x78)),
        // then callback +0x68 (0x51d720) in mode 0. There loss = ArmorRating · modifier · points → the state drops by about amount/100.
        const float am = float(sh->def.armor_rating) * sh->power.res[size_t(r)].damage_mod;
        const int pts = int(double(uint32_t(ca.v)) / double(am));   // _ftol 0x596b58: truncate
        game::DamageOutcome out;
        out.off = [this, sh](int rr) { power_disengage(*sh, rr); };
        game::hit_resource(sh->power, float(sh->def.armor_rating), r, pts, game::HitMode::Normal, sh->combat.disabled, out);
        const OutcomeFlags f = apply_outcome(h, out);
        if (f.newly_disabled) ship_disabled_events(h);
        if (f.destroyed) destroy_ship(h);
        return true;
    }
    if (n == "modifyresource") { const bool on = popi(s) != 0; const std::string nm = lower(pops(s)); if (auto* sh = ship_at(poph(s))) { if (sh->power.find(nm) >= 0) power_switch(*sh, nm, on); else { sh->res[nm].enabled = on; res_event(*sh, nm, on ? 8 : 7); } } return true; }   // 0x4326d0: 0 → switch off (0x510e60), otherwise switch on (0x511a60)
    if (n == "shipenableresource" || n == "shipdisableresource") {   // (ship, name) 0x420920 → 0x511a70 restore / 0x420840 → 0x511b40 destroy
        const bool en = n == "shipenableresource"; const std::string nm = lower(pops(s)); const int h = poph(s);
        fail_if_gone(s, h, en ? "shipEnableResource: couldn't find ship" : "shipDisableResource: couldn't find ship");   // K79
        if (auto* sh = ship_at(h)) {
            if (const int r = sh->power.find(nm); r < 0) { sh->res[nm].enabled = en; res_event(*sh, nm, en ? 8 : 7); }   // outside the net: only the switch
            else if (en) res_restore(*sh, r);
            else {
                game::DamageOutcome out;
                out.off = [this, sh](int rr) { power_disengage(*sh, rr); };
                game::destroy_resource(sh->power, r, sh->combat.disabled, out);
                if (apply_outcome(h, out).newly_disabled) ship_disabled_events(h);
            }
        }
        return true;
    }
    if (n == "shipgetresflags") {   // (ship, name) 0x423800: flag word +0x40 unchanged (0x4238ad); ship or resource unknown: 0
        const std::string nm = lower(pops(s)); const ShipInst* sh = live_ship(poph(s));
        const int r = sh ? sh->power.find(nm) : -1;   // 0x512630
        s.push(Cell::integer(r >= 0 ? game::resource_flags(sh->power.res[size_t(r)]) : 0u));
        return true;
    }
    if (n == "getshipreseff" || n == "shipgetreseffect") {   // (ship, name) 0x41e9d0 → 0x432780 / 0x420ad0 → 0x432950
        // effectiveness: ftol(0x510930 · 100.0f [0x5a610c]); resource by name 0x512630. Type checks abort (0x429720);
        // shipgetreseffect swaps the numbers in the messages (name → "arg 1"). Result without ship/resource: −1 or 0.
        const bool get = n == "getshipreseff";
        const script::Cell cn = s.pop(), cs = s.pop();
        if ((cn.t & 0xF7FF) != script::T_STR) s.fail(get ? "Invalid arg 2 given to getShipResEff" : "shipgetresefeff: invalid arg 1");
        if ((cs.t & 0xF7FF) != script::T_INT) s.fail(get ? "Invalid arg 1 given to getShipResEff" : "shipgetresefeff: invalid arg 2");
        int v = get ? -1 : 0;
        const int hc = from_handle(cs.v);
        const ShipInst* sh = live_ship(hc);   // K79: dismantled = not found
        if (!sh) { if (!get) s.fail("shipgetresefeff: couldn't find ship.");   // 0x420b97 aborts, getshipreseff only reports (0x54d790)
            log_line("Ship not valid passed to getShipResEff."); }
        else {
            const std::string nm = s.to_string(cn);
            const int r = sh->power.find(nm);
            if (r >= 0) v = int(game::power_efficiency(sh->power, r) * 100.0);   // _ftol 0x596b58
            else log_line(get ? "interpretGetShipResEff: no such resource " + nm : "interpretGetResEfEff: invalid resource " + nm);
        }
        s.push(Cell::integer(uint32_t(v)));
        return true;
    }
    if (n == "getshipsysdamage") {   // (ship, system) 0x41eac0 → 0x4327c0: system by name case-insensitive (0x5125e0, 0x598a60), result damage +0x20 · 100 / hit points +0x24 (idiv)
        const std::string nm = pops(s); const ShipInst* sh = live_ship(poph(s)); int v = 0;   // without a ship 0 stays (0x41eac3) with message 0x41eb77
        if (!sh) log_line("Ship not valid passed to getShipSysDamage");
        else {
            v = -1;
            for (const auto& sy : sh->power.systems) if (lower(sy.name) == lower(nm)) { v = sy.damage * 100 / sy.hit_points; break; }
            if (v == -1) log_line("interpretGetShipSysDamage: no such system " + nm);   // 0x4327e0: −1
        }
        s.push(Cell::integer(uint32_t(v)));
        return true;
    }
    if (n == "shipsetdbaseindexmsg") {   // (ship|0, resource, kind, speaker, text file, index, sound) 0x422ad0 → 0x52aca0: store a message of the kind for the resource; ship 0 = default for all
        ShipInst::Msg m; m.voice = pops(s); const int idx = popi(s); const std::string db = pops(s); m.speaker = pops(s);
        m.text = strings(db).get(size_t(std::max(0, idx)));
        const int kind = popi(s); const std::string nm = lower(pops(s)); const int h = poph(s);
        if (h < 0) res_msgs_[nm][kind].push_back(m);   // poph(s) returns handle−1, ship 0 → −1
        else if (auto* sh = ship_at(h)) {   // 0x52aaf0: "Phasers"/"Photons" = primary/secondary weapon (ship+0x118/+0x14c); without the resource no table (0x512630)
            const std::string rn = nm == "phasers" ? lower(sh->def.primary_name) : nm == "photons" ? lower(sh->def.secondary_name) : nm;
            if (const int r = sh->power.find(rn); r >= 0) sh->res_msgs[lower(sh->power.res[size_t(r)].name)][kind].push_back(m);
        }
        return true;
    }
    if (n == "shipsetstrings") {   // (speaker1, text1, sound1, speaker2, text2, sound2) 0x423d00 → 0x52cb70: messages for "Getting too close" (level 1) and "Too close to planet" (level 2) of the player ship
        ShipInst::Msg b; b.voice = pops(s); b.text = pops(s); b.speaker = pops(s);
        ShipInst::Msg a; a.voice = pops(s); a.text = pops(s); a.speaker = pops(s);
        planet_warn_[0] = a; planet_warn_[1] = b;
        return true;
    }
    // 0x41e930 → 0x42fee0 → 0x52b380 (ship, procedure): set the failure callback of the resources (ship+0x36c = script, +0x370 = procedure), procedure 0 deletes
    if (n == "shipresourcefail") {
        const int proc = popi(s);
        if (auto* sh = ship_at(poph(s))) { sh->fail_cb_script = proc ? &s : nullptr; sh->fail_cb_proc = proc; }
        return true;
    }
    if (n == "shipsetdeathmsg" || n == "shipsetdisabledmsg") {   // (ship, speaker, text, sound): message when the ship is destroyed or unable to fight
        ShipInst::Msg m; m.voice = pops(s); m.text = pops(s); m.speaker = pops(s);
        const int h = poph(s);
        fail_if_gone(s, h, n == "shipsetdeathmsg" ? "Error: ship not valid (shipsetdeathmsg)" : "Error: ship not valid (shipsetdisabledmsg)");   // K79
        if (auto* sh = ship_at(h)) (n == "shipsetdeathmsg" ? sh->death_msg : sh->disabled_msg) = m;
        return true;
    }
    if (n == "unk_817e") {   // [0x603c9c] = 2 is also set by the death of the crew of any ship (0x51eea0, without a player check)
        s.push(Cell::integer(uint32_t(death_state_))); return true;
    }   // 0x4237e0 → 0x52d120: reads [0x603c9c]; 0 at mission start (0x526c78), 1 player death (0x526a7e), 2 crew death (0x51eea0)
    if (n == "shipgettarget") { const int h = poph(s); fail_if_gone(s, h, "Error: invalid ship %d passed to shipGetTarget."); const ShipInst* sh = ship_at(h); s.push(Cell::integer(sh && sh->combat.target >= 0 ? to_handle(sh->combat.target) : 0u)); return true; }
    if (n == "shipsettarget") {   // 0x420fa0: ship, then target (0x431290, otherwise object 0x431480) – each dismantled → abort (K79)
        const int t = poph(s); const int h = poph(s);
        fail_if_gone(s, h, "Error: invalid ship %d passed to shipSetTarget.");
        fail_if_gone(s, t, "Error: invalid target %d passed to shipSetTarget.", true);
        if (auto* sh = ship_at(h)) set_target(*sh, t);
        return true;
    }
    if (n == "shipgetname" || n == "objectgetname") {   // shipgetname only ships (0x431290), objectgetname only objects (0x431480); otherwise integer 0 (0x41a77f / 0x4226df: 0x4299c0(0), type 0xc001)
        const int h = poph(s); const ShipInst* sh = n == "shipgetname" ? live_ship(h) : live_object(h);
        if (sh) s.push(s.new_string(sh->name)); else s.push(Cell::integer(0));
        return true;
    }
    if (n == "manualtractoroff") { const int h = poph(s); fail_if_gone(s, h, "Invalid ship handle (%d) passed to manual tractor off"); if (auto* sh = ship_at(h)) if (sh->combat.tractor_target >= 0) toggle_tractor(h); return true; }   // release the tractor beam of the ship
    // (name) 0x418030 → 0x4301c0: object definition by name (0x4682f0, "Name:" of objects/*/*.obj case-insensitive),
    // unknown → handle 0; otherwise instance 0x468b20(def, 0, 0, 0) at (0,0,0) (0x468db7 → 0x57d090), radius of the object node +0x30 =
    // radius of the model root (0x468ca5 → 0x57be70, copied 0x468d7e). Port: in the system of the player; as an object
    // (hidden/!alive) left out of all ship lists, drawn through object_dir (scene.cpp).
    if (n == "loadobject") {
        ShipInst obj; obj.name = pops(s); obj.hidden = true; obj.combat.alive = false;
        obj.model = object_model(obj.name, &obj.object_dir, &obj.def.object_type, &obj.anims);
        obj.radius = game::model_radius(obj.model);
        if (obj.radius <= 0) { log_line("loadobject: unknown object " + obj.name); s.push(Cell::integer(0)); return true; }
        if (player_ >= 0 && size_t(player_) < ships_.size()) obj.system = ships_[size_t(player_)].system;
        obj.flight.pos = {0, 0, 0};
        set_ship_animation(obj, "default");   // 0x468c98 → 0x468a90: runs through once in the tick 0x468880 and stays on the last frame
        ships_.push_back(std::move(obj));
        s.push(Cell::integer(to_handle(int(ships_.size()) - 1)));
        return true;
    }
    if (n == "shipgetnumphotons2" || n == "shipgetnumphotons") {   // (ship) 0x416af0: supply ship+0x182 / 0x416b70: initial supply +0x184 (int16)
        const script::Cell ch = s.pop();
        if ((ch.t & 0xF7FF) != script::T_INT) s.fail("shipgetnumphotons: invalid arg 1");   // 0x5bb06c (both) through 0x429720: abort
        const ShipInst* sh = live_ship(from_handle(ch.v));   // without a ship 0, without a message
        s.push(Cell::integer(sh ? uint32_t(n == "shipgetnumphotons2" ? sh->combat.torpedoes : int(int16_t(sh->def.num_torpedoes))) : 0u));
        return true;
    }
    if (n == "shipsetnumphotons") {   // (ship, count) 0x416a30: ship+0x182 = WORD count, without limit; +0x184 stays
        const script::Cell cc = s.pop(), ch = s.pop();
        if ((cc.t & 0xF7FF) != script::T_INT) s.fail("shipsetnumphotons: invalid arg 2");
        if ((ch.t & 0xF7FF) != script::T_INT) s.fail("shipsetnumphotons: invalid arg 1");
        if (auto* sh = live_ship(from_handle(ch.v))) sh->combat.torpedoes = int16_t(cc.v);
        else log_line("Error unknown ship passed to shipsetnumphotons");   // 0x5baff4
        return true;
    }
    if (n == "objsettarget") {   // (object, name, x, y, z) 0x420d20 → 0x46a910: ray from 3·r·û inwards; if the object is missing: error "Couldn't find object"
        const double z = numd(s.pop()), y = numd(s.pop()), x = numd(s.pop()); const std::string nm = pops(s); auto* ob = live_object(poph(s));   // 0x431480: objects only
        if (!ob) s.fail("Couldn't find object\n");   // 0x420e8c
        ShipInst::Named nmd; nmd.name = nm; nmd.p[0] = x; nmd.p[1] = y; nmd.p[2] = z;
        const double l = std::sqrt(x * x + y * y + z * z);
        const data::Body* body = object_body(*ob);   // celestial bodies: mesh and radius are on the body of the system
        const formats::Lwo& mesh = body ? body_mesh(*body) : ob->model;
        const double radius = body ? ob->body_radius : ob->radius;
        if (l > 0.0 && radius > 0.0 && !mesh.polys.empty()) {
            const float ux = float(x / l), uy = float(y / l), uz = float(z / l);
            const float k = float(radius) * 3.0f;   // 0x420ea8: [0x5a60ec] = 3,0f
            const game::RayHit h = game::ray_hit_polys(mesh, {ux * k, uy * k, uz * k}, {-ux, -uy, -uz});
            if (h.poly >= 0 && size_t(h.poly) < mesh.polys.size()) {
                const auto& vs = mesh.polys[size_t(h.poly)].verts;
                if (!vs.empty()) {
                    double sx = 0, sy = 0, sz = 0;
                    for (uint16_t vi : vs) { sx += mesh.points[vi][0]; sy += mesh.points[vi][1]; sz += mesh.points[vi][2]; }
                    const double inv = 1.0 / double(vs.size());
                    nmd.mark[0] = sx * inv; nmd.mark[1] = sy * inv; nmd.mark[2] = sz * inv;
                    nmd.has_mark = true;
                }
            }
        }
        ob->subtargets.push_back(nmd);
        return true;
    }
    if (n == "shipgetsubtargetstr") {   // (ship) 0x421450 → 0x4329e0: name of the subtarget (resource/system: name at the start of the structure; area: list of the target)
        const ShipInst* sh = live_ship(poph(s)); std::string nm, err;
        if (!sh) err = "Error: invalid ship passed to shipgetsubtargetstr";   // 0x5bf01c
        else if (sh->subtarget.type == 0) err = "No subTarget Selected: interpretShipGetSubTargetStr";   // 0x5c2dfc
        else if (sh->subtarget.type == 1 || sh->subtarget.type == 2) {
            const ShipInst* ow = ship_at(sh->subtarget.owner); const size_t k = size_t(sh->subtarget.idx);
            if (ow && sh->subtarget.type == 1 && k < ow->power.res.size()) nm = ow->power.res[k].name;
            if (ow && sh->subtarget.type == 2 && k < ow->power.systems.size()) nm = ow->power.systems[k].name;
        } else {   // kind 3 (0x432a2d): the target must be an object with named areas
            const ShipInst* tg = ship_at(sh->combat.target);
            if (!tg) err = "No valid union field in Target: interpretShipGetSubTarget";                       // 0x5c2e70
            else if (!tg->def.id.empty()) err = "Case should have been handled earlier: interpretShipGetSubTarget";   // 0x5c2f6c
            else if (tg->subtargets.empty()) err = "No named SubTargets: interpretShipGetSubTarget";          // 0x5c2ee8
            else if (size_t(sh->subtarget.idx) >= tg->subtargets.size()) err = "Error whichTarget is greater than possible sub Targets: interpretShipGetSubTarget";   // 0x5c2f18
            else nm = tg->subtargets[size_t(sh->subtarget.idx)].name;
        }
        if (!err.empty()) log_line(err);
        if (nm.empty()) s.push(Cell::integer(0)); else s.push(s.new_string(nm));
        return true;
    }
    if (n == "shipsetbridgeview") {   // (ship, name) 0x423e80: choose a screen of the bridge (Screen of the .SHP, e.g. GuruScreen), only for the view ship
        const std::string nm = pops(s); const int h = poph(s);
        if (h == player_ && h >= 0) select_screen(nm);
        return true;
    }
    if (n == "shipcheckresource") {   // (ship, name) 0x416bf0 → 0x433020: resource with the name present (0/1)
        const std::string nm = lower(pops(s)); const ShipInst* sh = ship_at(poph(s)); bool has = false;
        if (sh) {
            static const char* const builtin[] = {"hull body", "hull", "disabler", "shields", "shieldtop", "shieldfore", "shieldstarboard", "shieldaft", "shieldport", "shieldbottom"};
            for (const char* b : builtin) if (nm == b) has = true;
            for (const auto& sy : sh->def.systems) for (const auto& rn : sy.resources) if (lower(rn) == nm) has = true;
            if (sh->res.count(nm)) has = true;
        }
        s.push(Cell::integer(has ? 1 : 0));
        return true;
    }
    return false;
}

} // namespace sfa::engine
