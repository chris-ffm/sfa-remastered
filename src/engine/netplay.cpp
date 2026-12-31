// Course of a game in the net (stage 3): connection of NetGame to engine and scripts

#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"

#include <cstdio>

namespace sfa::engine {

namespace {
constexpr int kMsgShipState = 0x0c;   // "NC", receiver 0x461a00, sender 0x45fd20
constexpr int kMsgDied = 0x11;        // "i died", receiver 0x461cc0, sender 0x464510
constexpr int kMsgAlert = 0x13;       // alert level, receiver 0x461d90, sender 0x464ab0
constexpr int kMsgScriptData = 0x1c;  // script data, receiver 0x462730, sender 0x465970/0x465a80
constexpr int kMsgPhaserBank = 0x0d;  // phaser along the bank, receiver 0x461b70 → 0x46fb30, sender 0x464310
constexpr int kMsgPhaserDir = 0x0f;   // phaser in a direction, receiver 0x461bb0 → 0x46fb10, sender 0x4644e0
constexpr int kMsgPhotonDir = 0x10;   // torpedo in a direction, receiver 0x461be0 → 0x52e330, sender 0x464330
constexpr int kMsgPartLost = 0x16;    // part blown off ("GEOMETRY_LOSS"), receiver 0x4620f0, sender 0x4645e0
constexpr int kMsgDamageShip = 0x1b;  // zone hit, receiver 0x462640 → 0x51b710, sender 0x464c70
constexpr int kMsgDamageRes = 0x22;   // damage to a resource, receiver 0x4625a0, sender 0x464d50
constexpr int kMsgTractor = 0x17;     // tractor beam on a player ship / released, receiver 0x462180 → 0x462190, sender 0x4647b0
constexpr int kMsgWarpDone = 0x19;    // warp finished with sector ("WARP_GFX"), receiver 0x462340, sender 0x464890
constexpr int kMsgSystem = 0x1a;      // new sector ("WARP_QSS"), receiver 0x462480, sender 0x4649d0
constexpr int kMsgProbe = 0x24;       // probe at a player ship, receiver 0x462a20, sender 0x465120
constexpr int kMsgProbeNamed = 0x25;  // probe at a named ship/object, receiver 0x462aa0, sender 0x465120
constexpr int kMsgPlayer = 0x06;      // player entry (slot, call sign, ship, team), receiver 0x461620, sender 0x461090
constexpr int kMsgLeave = 0x0a;       // player leaves, receiver 0x4618d0, sender 0x463e30
constexpr int kMsgForced = 0x0b;      // player forced out ("FORCED"), receiver 0x4619e0 → 0x4618d0
constexpr int kMsgCloak = 0x18;       // cloak on/off, receiver 0x4622b0, sender 0x4646f0
constexpr int kMsgDisable = 0x1f;     // disable mode on/off, receiver 0x462930, sender 0x464b40
constexpr int kMsgSyncPing = 0x08;    // T_SYNC to the host (receiver 0x4617a0; otherwise in NetGame::receive)
constexpr int kMsgJipUpdate = 0x27;   // update packets of slots 0–7 to a late joiner, receiver 0x462b90, sender 0x4617a0
constexpr int kMsgUpdate = 0x28;      // update packet of a local slot, every 60th status report, receiver 0x462dd0, sender 0x460330
constexpr int kMsgStateList = 0x29;   // states of all 17 slots from the host, receiver 0x462de0, sender 0x4617a0
constexpr int kUpdateFields = 7;      // slot, alert, tractor beam target, cloak, disabling, warp flag, sector (0x463ad0, 0x20 bytes)
constexpr int kMsgAim = 0x23;         // targeting mode of a weapon on/off, receiver 0x462980, sender 0x464bd0

std::vector<std::string> split_tab(const std::string& line) {
    std::vector<std::string> r(1);
    for (const char c : line) {
        if (c == '\t') r.emplace_back();
        else r.back() += c;
    }
    return r;
}
std::string num(double v) { char b[32]; std::snprintf(b, sizeof b, "%.9g", double(float(v))); return b; }   // float as in the packet, lossless
double fnum(const std::string& s) { return double(float(std::strtod(s.c_str(), nullptr))); }

void set_res_flags(game::PowerNet::Res& r, uint32_t f) {
    r.destroyed = !(f & 0x1); r.online = f & 0x2; r.repairing = f & 0x4; r.held = f & 0x8; r.detached = f & 0x400;
    r.alert = f & 0x70000;
    r.dflags = f & ~game::kResStateBits;
}
// line 6 (slot entry 0x5c bytes in the original): slot, call sign, ship, team, host flag 0x400, robot (without 0x100)
std::string player_line(const NetGame& g, int k) {
    const auto& s = g.slots()[size_t(k)];
    return std::to_string(kMsgPlayer) + "\t" + std::to_string(k) + "\t" + s.callsign + "\t" + s.ship + "\t" + std::to_string(s.team) + "\t" +
           (k == g.master_slot() ? "1" : "0") + "\t" + (s.robot ? "1" : "0");
}
} // namespace

// 0x4657b0: assign a ship to a slot and place it far out. Random reseeded with the clock (0x454080(timeGetTime), port: engine clock),
// position x = slot·1000 + 100000, y = (rand % 21)·1000 − 10000 + slot·1000 (second draw), z = the same with the first draw (0x465814–0x465895).
void Engine::net_add_ship(const std::string& callsign, int h) {
    const int slot = net_game_.slot_of(callsign);
    if (slot == NetGame::kNoSlot) { log_line("netAddShip: Error adding " + callsign); return; }   // 0x465760 → 0x11: no slot, return value 0
    if (h < 0 || size_t(h) >= ships_.size()) { net_game_.add_ship(callsign, -1); log_line("NULL ship passed to networkAddShip"); return; }
    net_game_.add_ship(callsign, h);
    script_rand_ = now_;
    auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    const float base = float(slot) * 1000.f;
    const float z = float(rnd() % 21) * 1000.f - 10000.f + base;
    const float y = float(rnd() % 21) * 1000.f - 10000.f + base;
    ShipInst& sh = ships_[size_t(h)];
    sh.flight.pos = {double(base + 100000.f), double(y), double(z)};
    // open (M4): team game (0x463d30 & 1) sets friend/enemy per team (0x463dc0, 0x52b5b0)
    if (lower(sh.def.name) == "advanced cruiser") { sh.def.primary_damage = 8; sh.def.secondary_damage = 50; }   // 0x465904: +0x134 = 8, +0x168 = 50
    sh.net = true;   // +0x1d0 |= 1
    sh.net_remote = !net_game_.local(slot);   // foreign ship: without AI, placed from message 0x0c (0x4c4430, from M2)
}

// 0x45fe50: slot, turn vector (0x478b80 from node+0x68), position (+0xbc), motion (+0xb0), node+0x8c (measured on the original for the
// player ship in flight always 0; the port sends 0),
// then one resource in turn: the subresources in order, then itself, then the next one (values +0x30, +0x34, +0x40, +0x3c)
std::string Engine::net_state_line(int slot) {
    const ShipInst& sh = ships_[size_t(net_game_.slots()[size_t(slot)].handle)];
    int& rr = net_res_rr_[size_t(slot)];
    game::Mat3 rf;
    for (size_t i = 0; i < 9; ++i) rf[i] = double(float(sh.flight.rot[i]));
    const game::Vec3 rv = game::rotation_log(rf);
    std::string l = std::to_string(kMsgShipState) + "\t" + std::to_string(slot);
    for (const game::Vec3& v : {rv, sh.flight.pos, sh.flight.vel, game::Vec3{0, 0, 0}})
        for (double c : v) l += "\t" + num(c);
    const auto& res = sh.power.res;
    if (res.empty()) return l + "\t-1\t0\t0\t0\t0\t0";
    if (int(res.size()) == (rr & 0xff)) rr = 0;   // 0x45fea7
    const int i = rr & 0xff, j = (rr >> 8) & 0xffff;
    const int nsub = int(res[size_t(i)].children.size());
    int r = i;
    if (nsub == 0 || j == nsub) rr = i + 1;
    else { r = res[size_t(i)].children[size_t(j)]; rr = ((j + 1) << 8) | i; }
    const auto& x = res[size_t(r)];
    return l + "\t" + std::to_string(i) + "\t" + std::to_string(nsub == 0 ? 0 : j) + "\t" + std::to_string(x.alloc) + "\t" + std::to_string(x.need) + "\t" +
           std::to_string(game::resource_flags(x)) + "\t" + num(x.health);
}

// 0x461a00: only in a running game ([0x601a78] == 0x138b) and with a ship in the slot; position through the net controller (0x4c4440 → 0x4aaf60 → 0x4ad180),
// resource values overwritten raw (no comparison)
void Engine::net_state_apply(const std::vector<std::string>& f) {
    if (f.size() != 20 || !net_game_.synced()) return;
    const int slot = std::atoi(f[1].c_str());
    if (slot < 0 || slot >= int(net_game_.slots().size()) || net_game_.local(slot)) return;
    const int h = net_game_.slots()[size_t(slot)].handle;
    if (h < 0 || size_t(h) >= ships_.size() || !ships_[size_t(h)].net_remote) return;
    net_silent_[size_t(slot)] = 0;   // 0x461b28: on every path after the ship check
    ShipInst& sh = ships_[size_t(h)];
    auto vec = [&](size_t k) { return game::Vec3{fnum(f[k]), fnum(f[k + 1]), fnum(f[k + 2])}; };
    if (!sh.net_track) sh.net_track.emplace();   // 0x4ab1a0
    game::net_track_set(*sh.net_track, vec(5), vec(8), vec(2), vec(11), game::net_blend_steps(int(1000.0 / game::kTicksPerSecond)));
    const int i = std::atoi(f[14].c_str()), j = std::atoi(f[15].c_str());
    auto& res = sh.power.res;
    if (i < 0 || size_t(i) >= res.size()) return;
    const auto& kids = res[size_t(i)].children;
    const int r = kids.empty() || j >= int(kids.size()) ? i : kids[size_t(j)];
    auto& x = res[size_t(r)];
    x.alloc = std::atoi(f[16].c_str());
    x.need = std::atoi(f[17].c_str());
    set_res_flags(x, uint32_t(std::strtoul(f[18].c_str(), nullptr, 10)));
    x.health = float(fnum(f[19]));
}

// 0x4ad3d0: advance the net state, own movement step (controller +0x178 → steered, 0x4c4570), blend
void Engine::net_track_step(int h) {
    ShipInst& sh = ships_[size_t(h)];
    const double dt = 1.0 / game::kTicksPerSecond;
    game::Vec3 wmax;
    for (size_t i = 0; i < 3; ++i) wmax[i] = double(float(sh.def.max_angular_velocity[i] * game::kShpVelScale));   // ship+0x2d0
    game::net_track_predict(*sh.net_track, wmax, dt);
    game::FlightFlags fl = flight_flags(h);
    fl.controlled = true;
    game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
    game::net_track_blend(*sh.net_track, sh.flight);
    update_path(h);
}

int Engine::net_slot_of_ship(int h) const {
    if (h < 0) return NetGame::kNoSlot;
    for (size_t i = 0; i < net_game_.slots().size(); ++i) if (net_game_.slots()[i].handle == h) return int(i);
    return NetGame::kNoSlot;
}

bool Engine::net_may_destroy(int h) {
    if (!net_game_.active() || !net_game_.synced()) return true;   // 0x463cd0, [0x601a78] < 0x138b
    const int slot = net_slot_of_ship(h);
    if (slot == NetGame::kNoSlot) return true;
    if (!net_game_.local(slot)) {   // foreign player ship: only with its "i died" (flag 2 in 0x601dfc)
        if (!net_died_[size_t(slot)]) return false;
        net_died_[size_t(slot)] = false;
        return true;
    }
    net_lobby_.send_game(std::to_string(kMsgDied) + "\t" + std::to_string(slot));
    return true;
}

bool Engine::net_may_blowup(int h, const std::string& res) {
    if (!net_game_.active() || !net_game_.synced()) return true;   // 0x463cd0, [0x601a78] < 0x138b
    const int slot = net_slot_of_ship(h);
    if (slot == NetGame::kNoSlot) return true;
    if (!net_game_.local(slot)) {   // foreign player ship: only with its report (flag 4 in 0x601dfc)
        if (!net_part_lost_[size_t(slot)]) return false;
        net_part_lost_[size_t(slot)] = false;
        return true;
    }
    net_lobby_.send_game(std::to_string(kMsgPartLost) + "\t" + std::to_string(slot) + "\t" + res);
    return true;
}

void Engine::net_alert_changed(int h, int level) {
    if (!net_game_.active() || !net_game_.synced()) return;   // [0x601a7c] == 0x1f5, [0x601a78] > 0x138a
    const int slot = net_slot_of_ship(h);
    if (slot != NetGame::kNoSlot && net_game_.local(slot)) net_lobby_.send_game(std::to_string(kMsgAlert) + "\t" + std::to_string(slot) + "\t" + std::to_string(level));
}

// cloak 0x4646f0 (0x463cd0), disabling 0x464b40 and targeting mode 0x464bd0 ([0x601a7c] = 0x1f5): only in the synchronised game
// ([0x601a78] = 0x138b), only for a player ship (0x464130 ≠ 0x11) and only from the own slot (flag 0x200). A foreign ship reports
// nothing; 0x4646f0 then clears bit 0x10 in [0x601dfc + slot], which no receiver sets (without effect).
void Engine::net_own_event(int h, int type, const std::string& fields) {
    if (!net_game_.active() || !net_game_.synced()) return;
    const int slot = net_slot_of_ship(h);
    if (slot != NetGame::kNoSlot && net_game_.local(slot)) net_lobby_.send_game(std::to_string(type) + "\t" + std::to_string(slot) + "\t" + fields);
}

// 0x52ca50 then also calls 0x42f0c0 with script [0x603a10] and procedure [0x603ab0]; both are only ever zeroed (0x526fd3, 0x527ad5),
// so the call never happens.
// 0x4647b0 (condition as 0x4646f0): the target must be a player ship, otherwise a warning and nothing; released (EDX = 0) reports the own
// slot as target. Fields: slot, target slot. A foreign ship again only clears bit 8 in [0x601dfc + slot] (without a setter).
void Engine::net_tractor(int h, int target) {
    if (!net_game_.active() || !net_game_.synced()) return;
    const int slot = net_slot_of_ship(h);
    if (slot == NetGame::kNoSlot) return;
    int to = slot;
    if (target >= 0 && (to = net_slot_of_ship(target)) == NetGame::kNoSlot) {
        log_line("networkTractorShip:  WARNING!  " + ships_[size_t(target)].name + " isn't a player or robot!");
        return;
    }
    if (net_game_.local(slot)) net_lobby_.send_game(std::to_string(kMsgTractor) + "\t" + std::to_string(slot) + "\t" + std::to_string(to));
}

// 0x464890 / 0x4649d0 (condition 0x463cd0, 0x464890 additionally [0x601a78] = 0x138b): fields slot, (0x19: flag, 1 at the start of the jump from
// 0x5404f0 (EDX = 1, after +0x1cc |= 0x8000000), 0 at the end from 0x540036) and sector. The original sends the sector address ship+0x288…+0x29c (each & 0xf); the port has systems only as file names and sends
// the name (same assignment, K69). For a foreign ship 0x464890 clears bit 1 in [0x601dfc + slot] (without a reader in the message).
void Engine::net_warp_done(int h, bool jumping) {
    if (!net_game_.active() || !net_game_.synced()) return;
    const int slot = net_slot_of_ship(h);
    if (slot != NetGame::kNoSlot && net_game_.local(slot))
        net_lobby_.send_game(std::to_string(kMsgWarpDone) + "\t" + std::to_string(slot) + "\t" + (jumping ? "1" : "0") + "\t" + ships_[size_t(h)].system);
}

void Engine::net_system_changed(int h) {
    if (!net_game_.active()) return;
    const int slot = net_slot_of_ship(h);
    if (slot != NetGame::kNoSlot && net_game_.local(slot))
        net_lobby_.send_game(std::to_string(kMsgSystem) + "\t" + std::to_string(slot) + "\t" + ships_[size_t(h)].system);
}

// 0x465120 (only with target +0x438, after the launch): the ship must be a player ship, otherwise "networkFireProbe: …". Target a player ship
// → 0x24 (slot, target slot), otherwise 0x25 (slot, kind 1 ship / 2 object, name). The receiving loop only checks slot flags (not the
// own slot); but foreign ships launch no probes on this computer, so only local ones (own, robots) are sent.
void Engine::net_probe(int h, int t) {
    if (!net_game_.active()) return;
    const int slot = net_slot_of_ship(h);
    if (slot == NetGame::kNoSlot) { log_line("networkFireProbe:  Captain, the anomolous [" + ships_[size_t(h)].name + "] has fired a PROBE!"); return; }
    if (!net_game_.local(slot)) return;
    const ShipInst& tg = ships_[size_t(t)];
    const bool ship = !tg.def.id.empty();
    if (const int ts = ship ? net_slot_of_ship(t) : NetGame::kNoSlot; ts != NetGame::kNoSlot)
        net_lobby_.send_game(std::to_string(kMsgProbe) + "\t" + std::to_string(slot) + "\t" + std::to_string(ts));
    else net_lobby_.send_game(std::to_string(kMsgProbeNamed) + "\t" + std::to_string(slot) + "\t" + (ship ? "1" : "2") + "\t" + tg.name);
}

// 0x463e30: the host hands over first (0x463f90: the slots in the game except the own one in order, message 0x14, wait 2000 ms each for 0x15;
// the first one accepts), then from [0x601a78] > 5000 the sign-off 0x0a with the own slot to all slots over 0x33, then the net is closed.
// Port (K76): the first slot in the game becomes successor without asking; 0x0a goes out before HOST because the players disconnect after it.
void Engine::net_close() {
    if (!net_game_.active()) return;
    log_line("network closing...");
    std::string heir;
    if (net_game_.master()) {
        log_line("Abdicating...");
        for (int k = 0; k < int(net_game_.slots().size()) && heir.empty(); ++k)
            if (k != net_game_.me() && !net_game_.slots()[size_t(k)].left && !net_game_.slots()[size_t(k)].robot) heir = net_game_.slots()[size_t(k)].callsign;
        if (heir.empty()) log_line("No player found to accept the mantle...");
        else log_line("Offering " + heir + "...");
    }
    if (net_game_.synced() || net_sync_waiter_) net_lobby_.send_game(std::to_string(kMsgLeave) + "\t" + std::to_string(net_game_.me()));
    if (!heir.empty() && net_lobby_.hand_over(heir)) log_line("Your throne is accepted by " + heir + ".");
    (void)net_lobby_.pump_game();
    net_game_.end();
    net_lobby_.end();
    log_line("network closed.");
}

// 0x4618d0: already signed off (state 0x32) → log only; during the synchronisation ([0x601a78] = 0x138a) deferred (log only, the
// message is lost); otherwise remove the ship (0x512ec0: plan from 0x47ff20, flag 0x2000000 → removal in the ship tick), free the slot,
// state 0x32, callback 3 (netdisconnecthandler) with the call sign. The lobby part after that (0x45b7a0) applies only outside the game.
void Engine::net_leave(int slot, bool forced) {
    if (slot < 0 || slot >= int(net_game_.slots().size())) return;
    if (forced) log_line("FORCED ");   // 0x4619e0
    const auto& sl = net_game_.slots()[size_t(slot)];
    const std::string cs = sl.callsign;
    if (sl.left) { log_line("listenDISCONNECT: player " + std::to_string(slot) + " (" + cs + ") already disconnected"); return; }
    log_line("Recieving disconnect sig from " + cs + " (" + std::to_string(slot) + ")");
    if (!net_game_.synced() && net_sync_waiter_) { log_line("listenDISCONNECT: postponing disconnect of " + cs + " (" + std::to_string(slot) + ")"); return; }
    if (const int h = sl.handle; h >= 0 && size_t(h) < ships_.size() && h != player_) {
        release_hit_lights(h);
        ShipInst& v = ships_[size_t(h)];
        v.combat.alive = false; v.hidden = true; v.deleted = true; v.system.clear();
        for (auto& o : ships_) if (o.probe_owner == h) o.probe_owner = -1;
    }
    net_game_.leave(slot);
    net_callback(3, cs);
}

// change of host in the game on the player's side (K76). Successor: 0x461de0 → 0x460380 (flags 0x400 and 8), 0x15 to all in the game, callback 2
// with the own call sign. The others: 0x462070 "The great %s assumes the throne!", flag 0x400 for that slot, callback 2 with
// that call sign. Port: the successor opens the lobby (same port), the others reconnect there (NetLobby::handover).
void Engine::net_handover() {
    std::string who;
    const auto h = net_lobby_.handover(now_, who);
    if (h == NetLobby::Handover::None) return;
    if (h == NetLobby::Handover::Master) {
        std::vector<std::string> back;
        for (int k = 0; k < int(net_game_.slots().size()); ++k)
            if (const auto& sl = net_game_.slots()[size_t(k)]; k != net_game_.me() && k != net_game_.master_slot() && !sl.left && !sl.robot) back.push_back(sl.callsign);
        if (!net_lobby_.become_host(back)) log_line("network: cannot open the lobby as successor");
        net_game_.set_master(net_game_.me());
        log_line("networkSetMaster");
        log_line("Master has chosen me to assume the throne!");
    } else {
        net_game_.set_master(net_game_.slot_of(who));
        log_line("The great " + who + " assumes the throne!");
    }
    net_callback(2, who);
}

// 0x465bb0 (netregisterrobot, only for the host, otherwise 0): first free slot, 0x465ca0 (state 0x38, without 0x100, with 0x200,
// call sign and ship), 6 to all humans except itself. 0x465d40 (netregisterball, on every computer, without a message): slot 16;
// if it is occupied only the names are replaced, otherwise 0x465ca0 and flag 0x800, local (0x200) only for the host. Returns 1 then.
int Engine::net_register_robot(const std::string& name, const std::string& ship, bool ball) {
    if (ball) {
        if (!net_game_.active()) return 1;
        const auto& sl = net_game_.slots();
        const std::string old = int(sl.size()) > NetGame::kBallSlot ? sl[size_t(NetGame::kBallSlot)].callsign + " (" + sl[size_t(NetGame::kBallSlot)].ship + ")" : "";
        if (net_game_.register_ball({name, ship, 0})) log_line("Robot BALL slot in use by " + old + ".  Replacing with " + name + " (" + ship + ").");
        else log_line("networkRegisterRobot:  ng.num_players=" + std::to_string(net_game_.num_players()) + ". id assigned 16.");
        return 1;
    }
    if (!net_game_.active() || !net_game_.master()) return 0;
    log_line("Master received ROBOT " + name + "'s connect request.");
    const int slot = net_game_.register_robot({name, ship, 0});
    if (slot == NetGame::kNoSlot) { log_line("No game slots available for robot " + name + "."); return 0; }
    log_line("networkRegisterRobot:  ng.num_players=" + std::to_string(net_game_.num_players()) + ". id assigned " + std::to_string(slot) + ".");
    net_lobby_.send_game(player_line(net_game_, slot));
    return 1;
}

// 0x460060 after every send cycle: 0x4602f0 counts up per foreign slot in the game (0x38, 17 slots). The host signs off a
// human (0x100) without bit 0x20 after more than 0x15e cycles (≈ 17.5 s) with 0x45fc90. A late joiner is not on 0x38 until the 9 (0x463ca0 case
// 9 sets 0x38), so does not count: in the port through the jip flag. The branch of the players (host silent: "PANIC",
// takeover or "treasonous abdication") does not exist in the port, all paths run through the host (K76).
void Engine::net_ticker_check() {
    const auto& sl = net_game_.slots();
    for (size_t k = 0; k < sl.size() && k < net_silent_.size(); ++k)
        if (!sl[k].left && !sl[k].callsign.empty() && !sl[k].jip && !net_game_.local(int(k))) ++net_silent_[k];
    if (!net_game_.master()) return;
    for (size_t k = 0; k < sl.size() && k < size_t(NetGame::kBallSlot); ++k) {
        if (sl[k].left || sl[k].callsign.empty() || sl[k].jip || sl[k].robot || net_game_.local(int(k)) || net_silent_[k] <= 0x15e) continue;
        log_line("checkTickerTimeout:  Master invokes EXTREME SANCTION on player " + sl[k].callsign + "(" + std::to_string(k) + ")!  ");
        net_lobby_.send_game(std::to_string(kMsgForced) + "\t" + std::to_string(k));
        net_leave(int(k), true);
    }
}

// 0x462190(slot, target): target = slot means release
void Engine::net_heard_tractor(int slot, int to) {
    const auto& sl = net_game_.slots();
    auto ship = [&](int k) { return k >= 0 && k < int(sl.size()) ? sl[size_t(k)].handle : -1; };
    auto name = [&](int k) { return k >= 0 && k < int(sl.size()) ? sl[size_t(k)].callsign : std::string(); };
    const int h = ship(slot), t = ship(to);
    if (h < 0) { log_line("Warning: " + name(slot) + " isn't flying a ship so he can't tractor " + name(to) + "!"); return; }
    if (slot != to) {
        log_line("Heard tractor sig from " + name(slot) + ", for " + name(to) + ".");
        if (t < 0) return;   // [0x6023cc + target slot] = 0: the original reaches into nothing (not read)
        set_target(ships_[size_t(h)], t);   // 0x528d00(ship, target, 1)
        tractor_engage(h, t);                   // 0x528040 with (0; −70; (r_target + r_own) · 2)
    } else {
        if (ships_[size_t(h)].combat.tractor_target >= 0) tractor_release(h);   // 0x528030 → 0x528640
        else log_line("He's not tractoring, but...");
        log_line("Heard stop tractor sig from " + name(slot) + ".");
    }
}

// 0x463ad0: packet zeroed, slot; with a ship: alert (0x40000 → 1, otherwise 0x20000 → 2, otherwise 0), tractor beam target (+0x4b8: slot of the
// target through 0x45fc40, not a player 0x11; without a beam 0x12), cloak (+0x1cc & 6), disabling (+0x137 & 8), warp flag (+0x1cc & 0x8000000,
// warp_jumping) and sector +0x288…+0x29c (port: system name, K69).
std::string Engine::net_update_packet(int slot) {
    const int h = slot < int(net_game_.slots().size()) ? net_game_.slots()[size_t(slot)].handle : -1;
    std::string l = std::to_string(slot);
    if (h < 0 || size_t(h) >= ships_.size()) return l + "\t0\t0\t0\t0\t0\t";
    const ShipInst& v = ships_[size_t(h)];
    const int alert = !v.alert_set ? 0 : v.alert == 1 ? 1 : v.alert == 0 ? 2 : 0;
    int tractor = 0x12;
    if (const int t = v.combat.tractor_target; t >= 0) { const int ts = net_slot_of_ship(t); tractor = ts == NetGame::kNoSlot ? 0x11 : ts; }
    return l + "\t" + std::to_string(alert) + "\t" + std::to_string(tractor) + "\t" + ((v.cloak & 6) ? "1" : "0") + "\t" +
           (v.combat.disable_mode ? "1" : "0") + "\t" + (warp_jumping(h) ? "1" : "0") + "\t" + v.system;
}

// 0x462bb0: only for a slot in the game with a ship ("interpretUpdatePacket:  processing [%d:%s]."). Sector differs → 0x527e10;
// 0x462430 with the warp flag; tractor beam: target a slot with a ship → 0x462190(slot, target), no beam (0x12)
// with a running beam → 0x462190(slot, slot) = release; cloak 0 with flag 4 → 0x51e810 + 0x51c6f0, otherwise with flag 0x10 → 0x51c6a0 +
// 0x51e710; disabling ≠ 0 → 0x52ca50(1); alert level without its flag → 0x52b3c0 (0 green, 1 yellow, 2 red).
void Engine::net_apply_update(const std::vector<std::string>& f, size_t at) {
    const int slot = std::atoi(f[at].c_str());
    if (slot < 0 || slot >= int(net_game_.slots().size())) return;
    const auto& sl = net_game_.slots()[size_t(slot)];
    const int h = sl.handle;
    if (sl.left || h < 0 || size_t(h) >= ships_.size()) return;
    log_line("interpretUpdatePacket:  processing [" + std::to_string(slot) + ":" + sl.callsign + "].");
    const std::string& sys = f[at + 6];
    if (ships_[size_t(h)].system != sys) {
        log_line("interpretUpdatePacket:  " + sl.callsign + " not in expected QSS.  Transfering.");
        enter_system(h, sys);
    }
    if (!net_game_.local(slot)) net_set_warp_flag(h, f[at + 5] != "0");   // 0x462430
    const int tr = std::atoi(f[at + 2].c_str());
    if (tr < NetGame::kNoSlot && tr < int(net_game_.slots().size()) && net_game_.slots()[size_t(tr)].handle >= 0) net_heard_tractor(slot, tr);
    else if (tr > NetGame::kNoSlot && ships_[size_t(h)].combat.tractor_target >= 0) net_heard_tractor(slot, slot);
    auto& v = ships_[size_t(h)];
    if (f[at + 3] == "0") { if (v.cloak & 4) { uncloak_ship(v); cloak_weapons(v, true); } }
    else if (v.cloak & 0x10) { cloak_weapons(v, false); cloak_ship(v); }
    if (f[at + 4] != "0") set_disable_mode(h, true);
    const int a = std::atoi(f[at + 1].c_str());
    if (a < 0 || a > 2) { log_line("interpretUpdatePacket:  ERROR!!! no valid alert (" + f[at + 1] + ") sent for [" + std::to_string(slot) + ":" + sl.callsign + "]!"); return; }
    apply_alert(v, 2 - a);   // without effect if the level already applies (0x52b3cc)
}

void Engine::net_callback(int type, const std::string& cs) {
    const auto& [s, proc] = net_callbacks_[size_t(type)];
    if (!s || proc <= 0) { log_line("note: no networkCallback has been registered by script for type " + std::to_string(type) + "."); return; }   // 0x465b65
    s->invoke(uint32_t(proc), {s->new_string(cs)});
}

// 0x461090 on the host's side when it is already playing (own slot ≥ 0x38): choose a slot (0x461430: first free one, at most 16, otherwise
// "No game slots available" and refusal reason 0), 6 with the new entry to all others, to the newcomer 6 for every occupied slot and 7
// (START), slot state 0x38, callback 0 (registernetjoincallback) with the call sign. The newcomer then plays its script as after START.
// Port: the lobby reports the join only with the ship (SHIP); the newcomer gets START before the lines 6 (the player only accepts
// game lines after START), after that it synchronises like every player (0x4654e0).
void Engine::net_late_joins() {
    for (const auto& p : net_lobby_.take_late()) {
        log_line("Master received connect request");
        const int slot = net_game_.join(p);
        if (slot == NetGame::kNoSlot) { log_line("No game slots available (for players[])"); continue; }
        log_line("listenCONNECT:  id assigned " + std::to_string(slot) + ".");
        net_lobby_.send_game(player_line(net_game_, slot));
        std::vector<std::string> table;
        for (int k = 0; k < int(net_game_.slots().size()); ++k)
            if (!net_game_.slots()[size_t(k)].left) table.push_back(player_line(net_game_, k));
        net_lobby_.start_late(p.callsign, table);
        net_callback(0, p.callsign);
        log_line("allowing jip'r [" + std::to_string(slot) + ":" + p.callsign + "] to start his script.");
    }
}

void Engine::set_disable_mode(int h, bool on) {
    ships_[size_t(h)].combat.disable_mode = on;
    net_own_event(h, kMsgDisable, on ? "1" : "0");   // 0x52ca6e → 0x464b40
}

void Engine::set_aim(int h, bool photon, bool on) {
    auto& c = ships_[size_t(h)].combat;
    (photon ? c.aim_photon : c.aim_phaser) = on;
    net_own_event(h, kMsgAim, std::string(photon ? "1" : "0") + "\t" + (on ? "1" : "0"));   // 0x52cb25/0x52cb36/0x52cb5c → 0x464bd0
}

// Sending happens only in the synchronised game ([0x601a78] = 0x138b) and for player ships (0x464130 ≠ 0x11); torpedoes only with supply
// (ship+0x182 ≠ 0, 0x46433e). The values +0x10/+0x14 of the phaser tube (0x525e40) are the beam speed of the shooter as double
// (all callers 0x4f532d/0x4f6d8a/0x501dcd load float ship+0x13c); +0x13c does not change after loading (writers only 0x5105b8,
// 0x5183ec, 0x51b0d9). The receiver therefore takes the speed of the same ship from its own ship data (spawn_phaser).
void Engine::net_fired(int ship, bool photon, int bank, const std::optional<game::Vec3>& dir) {
    if (!net_game_.active() || !net_game_.synced()) return;
    const int slot = net_slot_of_ship(ship);
    if (slot == NetGame::kNoSlot) return;
    if (photon && ships_[size_t(ship)].combat.torpedoes < 0) return;
    std::string l = std::to_string(photon ? kMsgPhotonDir : dir ? kMsgPhaserDir : kMsgPhaserBank) + "\t" + std::to_string(slot) + "\t" + std::to_string(bank);
    if (dir) for (const double c : *dir) l += "\t" + num(c);
    net_lobby_.send_game(l);
}

game::NetHit Engine::net_hit_mode(int victim) const {
    if (!net_game_.active()) return game::NetHit::None;   // 0x463cd0
    const int slot = net_slot_of_ship(victim);
    if (slot == NetGame::kNoSlot) return game::NetHit::None;
    return net_game_.local(slot) ? game::NetHit::Report : game::NetHit::Skip;
}

void Engine::net_report_hits(int victim, const game::DamageOutcome& out) {
    const ShipInst& v = ships_[size_t(victim)];
    const std::string slot = std::to_string(net_slot_of_ship(victim));
    const std::string by = std::to_string(net_slot_of_ship(out.net_attacker));
    for (const auto& z : out.net_zone_hits) {
        const auto zone = z.zone - v.zones.zones.data() + 1;   // zone number as +0x374 (zone · 3 − 3)
        net_lobby_.send_game(std::to_string(kMsgDamageShip) + "\t" + slot + "\t" + by + "\t" + std::to_string(zone) + "\t" + std::to_string(z.damage) +
                             "\t" + std::to_string(int(z.weapon)) + "\t" + std::to_string(int(z.mode)));
    }
    for (const auto& r : out.net_res_hits)
        net_lobby_.send_game(std::to_string(kMsgDamageRes) + "\t" + slot + "\t" + std::to_string(r.damage) + "\t" + std::to_string(int(r.mode)) + "\t" +
                             v.power.res[size_t(r.res)].name);
}

void Engine::net_toss(const std::string& text) { net_callback(1, text); }

// teama: target call sign or 0 = all (0x465970), 1/2 = team A/B (0x465a80, flags 0x1000/0x2000). Per slot in the game: own slot →
// callback at once (0x465b30), otherwise message 0x1c. The port sends one line to all with the target; TCP does not need the
// sequence numbers against double delivery (0x60251d, ring 0x602484).
void Engine::net_script_data(const std::string& to, int team, const std::string& text) {
    if (!net_game_.active()) return;
    std::string clean = text;
    for (char& c : clean) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    const auto& sl = net_game_.slots();
    std::vector<int> targets;
    if (!to.empty()) { const int i = net_game_.slot_of(to); if (i != NetGame::kNoSlot) targets.push_back(i); }
    else for (size_t i = 0; i < sl.size(); ++i) if (team == 0 || sl[i].team == team) targets.push_back(int(i));
    for (const int i : targets) {
        if (i == net_game_.me()) net_toss(clean);
        else net_lobby_.send_game(std::to_string(kMsgScriptData) + "\t" + std::to_string(net_game_.me()) + "\t" + std::to_string(i) + "\t" + clean);
    }
}

void Engine::net_game_tick() {
    if (!net_game_.active()) return;
    const auto lines = net_lobby_.pump_game();
    net_handover();   // before the lines: in the original 0x15 (callback 2) comes before the sign-off 0x0a of the old host
    for (const auto& line : lines) {
        const auto f = split_tab(line);
        const int type = std::atoi(f[0].c_str());
        auto callsign_of = [&](size_t k) {   // &0x601db0 + slot · 0x5c
            const int slot = f.size() > k ? std::atoi(f[k].c_str()) : -1;
            return slot >= 0 && slot < int(net_game_.slots().size()) ? net_game_.slots()[size_t(slot)].callsign : std::string();
        };
        auto ship_of = [&](size_t k) {
            const int slot = f.size() > k ? std::atoi(f[k].c_str()) : -1;
            return slot >= 0 && slot < int(net_game_.slots().size()) ? net_game_.slots()[size_t(slot)].handle : -1;
        };
        if (type == kMsgShipState) net_state_apply(f);
        else if (type == kMsgDied && f.size() == 2) {   // 0x461cc0
            const int slot = std::atoi(f[1].c_str());
            if (slot >= 0 && slot < int(net_died_.size())) net_died_[size_t(slot)] = true;
            log_line("Received i died packet from player " + f[1]);
            if (const int h = ship_of(1); h >= 0) destroy_ship(h);
        } else if (type == kMsgAlert && f.size() == 3) {   // 0x461d90
            if (const int h = ship_of(1); h >= 0) apply_alert(ships_[size_t(h)], std::atoi(f[2].c_str()));
            else log_line("listenALERT_CHANGE: Warning: That player has no ship");
        } else if (type == kMsgPhaserBank || type == kMsgPhaserDir || type == kMsgPhotonDir) {   // 0x461b70 / 0x461bb0 / 0x461be0
            const int h = ship_of(1);
            const int bank = f.size() > 2 ? std::atoi(f[2].c_str()) : -1;
            const bool with_dir = type != kMsgPhaserBank;
            if (h < 0 || bank < 0 || (with_dir && f.size() != 6) || (!with_dir && f.size() != 3)) continue;
            auto& v = ships_[size_t(h)];
            const size_t banks = type == kMsgPhotonDir ? v.combat.photon_banks.size() : v.combat.phaser_banks.size();
            if (size_t(bank) >= banks) continue;
            std::optional<game::Vec3> dir;
            if (with_dir) dir = game::Vec3{fnum(f[3]), fnum(f[4]), fnum(f[5])};
            if (type == kMsgPhotonDir) spawn_photon(h, bank, *dir, -1);
            else spawn_phaser(h, bank, dir);
        } else if (type == kMsgPartLost && f.size() == 3) {   // 0x4620f0: resource by name (0x512630), flag 4, then 0x529560
            const int slot = std::atoi(f[1].c_str());
            const int h = ship_of(1);
            const int r = h >= 0 ? ships_[size_t(h)].power.find(f[2]) : -1;
            if (h < 0 || r < 0 || !net_game_.synced()) { log_line("Net Warning: GEOMETRY_LOSS for " + line); continue; }
            net_part_lost_[size_t(slot)] = true;
            auto& v = ships_[size_t(h)];
            game::DamageOutcome out;
            out.off = [this, &v](int rr) { power_disengage(v, rr); };
            out.blowups.push_back(r);
            if (apply_outcome(h, out).destroyed) destroy_ship(h);
            log_line("Received GEOMETRY_LOSS packet from player " + f[1] + " (" + f[2] + ")");
        } else if (type == kMsgDamageShip && f.size() == 7) {   // 0x462640 → 0x51b710 → 0x51b740 without net check and observer
            const int h = ship_of(1);
            const int zone = std::atoi(f[3].c_str());
            if (h < 0) log_line("listenDAMAGE_SHIP: no ship for player " + f[1]);
            else if (auto& v = ships_[size_t(h)]; zone >= 1 && size_t(zone) <= v.zones.zones.size()) {
                game::DamageOutcome out;
                out.off = [this, &v](int rr) { power_disengage(v, rr); };
                game::hit_zone(v.power, float(v.def.armor_rating), v.zones.zones[size_t(zone - 1)], std::atoi(f[4].c_str()),
                               static_cast<game::HitMode>(std::atoi(f[6].c_str())), static_cast<game::WeaponKind>(std::atoi(f[5].c_str())),
                               v.combat.disabled, out);
                if (apply_outcome(h, out).destroyed) destroy_ship(h);
            }
        } else if (type == kMsgDamageRes && f.size() == 5) {   // 0x4625a0: resource by name (0x512630) → 0x51e3d0 → damResShields
            // The callback checks 0x464d50 again: for the foreign ship "do not apply" holds, the message stays without effect (quirk
            // of the original); the values arrive with the status report 0x0c.
            const int h = ship_of(1);
            if (h < 0) log_line("listenDAMAGE_RESOURCE: no ship for player " + f[1]);
            else if (ships_[size_t(h)].power.find(f[4]) < 0) log_line("ERROR: listenDAMAGE_RESOURCE: no resource " + f[4]);
            else log_line("listenDAMAGE_RESOURCE: damage " + f[2]);
        } else if (type == kMsgTractor && f.size() == 3) {   // 0x462180 → 0x462190
            net_heard_tractor(std::atoi(f[1].c_str()), std::atoi(f[2].c_str()));
        } else if (type == kMsgWarpDone && f.size() == 4) {   // 0x462340: slot in the game with a ship, then 0x462430 (flag 1: +0x1cc
            // bit 0x8000000 and [0x601dfc] bit 0 on, 0: off), sector differs → warning and 0x527e10
            const int h = ship_of(1);
            if (h < 0 || !net_game_.synced()) { log_line("Net Warning:  WARP_GFX on " + callsign_of(1) + "'s ship."); continue; }
            net_set_warp_flag(h, f[2] != "0");
            if (ships_[size_t(h)].system != f[3]) {
                log_line("WARNING:  " + callsign_of(1) + " not in expected QSS.  Transfering.");
                enter_system(h, f[3]);
            }
        } else if (type == kMsgSystem && f.size() == 3) {   // 0x462480
            const int h = ship_of(1);
            if (h < 0 || !net_game_.synced()) { log_line("Net Warning:  WARP_QSS on " + callsign_of(1) + "'s ship."); continue; }
            const int mine = net_game_.slots()[size_t(net_game_.me())].handle;
            auto& v = ships_[size_t(h)];
            if (mine >= 0 && ships_[size_t(mine)].system == f[2]) {   // the target is the own sector: 0x53f280(ship, 1), 0x527e10, 0x53f280(ship, 0)
                warp_flashes_.push_back({v.system, v.flight.pos});
                cut_sound("warp" + std::to_string(h));   // end the ship sound slot +0x1b8 (0x53f36e)
                enter_system(h, f[2]);
                warp_flashes_.push_back({.system = v.system, .pos = v.flight.pos, .arrival = true});
                play_warp_sound(v, "warpexp");           // 0x53f390(ship, &+0x1b8, "warpexp")
            } else enter_system(h, f[2]);
        } else if (type == kMsgProbe && f.size() == 3) {   // 0x462a20: 0x528d00(prober, target, 1), 0x51e960
            const int h = ship_of(1), t = ship_of(2);
            if (h < 0 || t < 0) { log_line("listenPROBE: prober [" + callsign_of(1) + "] to probee [" + callsign_of(2) + "]"); continue; }
            set_target(ships_[size_t(h)], t);
            fire_probe(h);
        } else if (type == kMsgProbeNamed && f.size() == 4) {   // 0x462aa0: kind 1 ship by name (0x461c50), otherwise object (0x4683d0)
            const int h = ship_of(1);
            if (h < 0) { log_line("listenNAMED_PROBE: prober [" + callsign_of(1) + "] has no ship!"); continue; }
            int t = -1;
            for (size_t i = 0; i < ships_.size() && t < 0; ++i) {
                const ShipInst& o = ships_[i];
                if (o.deleted || o.camera) continue;
                if (!o.def.id.empty() == (f[2] == "1") && lower(o.name) == lower(f[3])) t = int(i);   // both case-insensitive (_stricmp 0x598a60, __strcmpi)
            }
            if (t < 0) { if (f[2] == "1") log_line("listenNAMED_PROBE: Couldn't find " + f[3] + " as TARGET_SHIP!"); continue; }
            set_target(ships_[size_t(h)], t);
            fire_probe(h);
        } else if (type == kMsgPlayer && f.size() == 7) {   // 0x461620: take over the entry; if this computer is already playing, callback 0
            const int slot = std::atoi(f[1].c_str());
            net_game_.set_slot(slot, {f[2], f[3], std::atoi(f[4].c_str())}, f[5] == "1", f[6] == "1");
            log_line("listenDIRECT_CONNECT: adding " + f[2] + " (slot=" + std::to_string(slot) + ")");
            if (net_game_.synced() && slot != net_game_.me()) net_callback(0, f[2]);
        } else if ((type == kMsgLeave || type == kMsgForced) && f.size() == 2) {   // 0x4618d0 / 0x4619e0
            net_leave(std::atoi(f[1].c_str()), type == kMsgForced);
        } else if (type == kMsgCloak && f.size() == 3) {   // 0x4622b0: slot in the game (≥ 0x38) with a ship
            const int h = ship_of(1);
            if (h < 0 || !net_game_.synced()) { log_line("Net Warning:  CLOAK_USED on " + callsign_of(1) + "'s ship."); continue; }
            auto& v = ships_[size_t(h)];
            if (f[2] == "0") { uncloak_ship(v); cloak_weapons(v, true); }   // 0x51e810, 0x51c6f0
            else { cloak_weapons(v, false); cloak_ship(v); }                 // 0x51c6a0, 0x51e710
        } else if (type == kMsgDisable && f.size() == 3) {   // 0x462930
            log_line("Received DISABLING change (" + f[2] + ") from player " + callsign_of(1) + "(" + f[1] + ")");
            if (const int h = ship_of(1); h >= 0) set_disable_mode(h, f[2] != "0");
            else log_line("OPPS!  No ship ready to receive the DISABLING sig!");
        } else if (type == kMsgAim && f.size() == 4) {   // 0x462980: weapon 0 → +0x137, otherwise +0x16b, bit 0x10
            log_line("Received TARGETING change (wpn:" + f[2] + ",state:" + f[3] + ") from player " + callsign_of(1) + "(" + f[1] + ")");
            if (const int h = ship_of(1); h >= 0) (f[2] == "0" ? ships_[size_t(h)].combat.aim_phaser : ships_[size_t(h)].combat.aim_photon) = f[3] != "0";
            else log_line("OPPS!  No ship ready to receive the TARGETING sig!");
        } else if (type == kMsgUpdate && f.size() == 1 + kUpdateFields) {   // 0x462dd0
            net_apply_update(f, 1);
        } else if (type == kMsgJipUpdate && f.size() == 1 + 8 * kUpdateFields) {   // 0x462b90: eight packets
            for (size_t k = 0; k < 8; ++k) net_apply_update(f, 1 + k * kUpdateFields);
        } else if (type == kMsgSyncPing && f.size() == 2 && net_game_.master() && net_game_.synced() && net_game_.take_jip(std::atoi(f[1].c_str()))) {
            // 0x4617a0: T_SYNC of a late joiner (bit 0x20), host is playing, game not closed → 0x27, 9 and 0x29 only to that one
            const int slot = std::atoi(f[1].c_str());
            const std::string& cs = net_game_.slots()[size_t(slot)].callsign;
            net_silent_[size_t(slot)] = 0;   // 0x46141a at the join; not counted up to here
            log_line("listenSYNC:  sending [" + std::to_string(slot) + ":" + cs + "] a JIP_UPDATE packet.");
            std::string upd = std::to_string(kMsgJipUpdate);
            for (int k = 0; k < 8; ++k) upd += "\t" + net_update_packet(k);
            net_lobby_.send_game_to(cs, upd);
            net_lobby_.send_game_to(cs, "9");
            net_lobby_.send_game_to(cs, std::to_string(kMsgStateList) + "\t" + net_game_.state_list());
        } else if (type == kMsgStateList && f.size() == 2 && f[1].size() == size_t(NetGame::kBallSlot) + 1) {   // 0x462de0
            const std::string mine = net_game_.state_list();
            for (int k = 0; k <= NetGame::kBallSlot; ++k) {
                if (f[1][size_t(k)] == mine[size_t(k)]) continue;
                log_line("listenSTATE_LIST:  warning player [%s] state doesn't match master's expectation.");   // original without an argument
                if (f[1][size_t(k)] == '2' && mine[size_t(k)] == '8') {   // free on the host's side, in the game here → 0x45fc90
                    net_lobby_.send_game(std::to_string(kMsgForced) + "\t" + std::to_string(k));
                    net_leave(k, true);
                }
            }
        } else if (type == kMsgScriptData && f.size() == 4) {   // 0x462730: only in a running game (slot 0x38)
            if (net_game_.synced() && std::atoi(f[2].c_str()) == net_game_.me()) net_toss(f[3]);
        }
        else net_game_.receive(line);
    }
    // host: broken connection of a player (IPX/DirectPlay reported that as a system message; the host sends 0x0b
    // to the others and signs that player off itself)
    for (const auto& cs : net_lobby_.take_lost()) {
        const int slot = net_game_.slot_of(cs);
        if (slot == NetGame::kNoSlot) continue;
        net_lobby_.send_game(std::to_string(kMsgForced) + "\t" + std::to_string(slot));
        net_leave(slot, true);
    }
    if (net_game_.active() && net_game_.master()) net_late_joins();
    if (!net_game_.active()) return;
    // 0x45fd20: in a running game every 50 ms (GetTickCount) per local slot with a ship (flag 0x200: own, for the host also
    // robots and ball, 17 slots) a status report to all
    if (net_game_.synced() && now_ - net_state_sent_ >= 50) {
        net_state_sent_ = now_;
        for (int k = 0; k < int(net_game_.slots().size()); ++k) {
            const int h = net_game_.slots()[size_t(k)].handle;
            if (!net_game_.local(k) || h < 0 || size_t(h) >= ships_.size() || ships_[size_t(h)].deleted) continue;
            net_lobby_.send_game(net_state_line(k));
            if (++net_update_count_ > 0x3b) {   // 0x460330: every 60th report an update packet for this slot
                net_update_count_ = 0;
                log_line("update packet for " + net_game_.slots()[size_t(k)].callsign + " now ");
                net_lobby_.send_game(std::to_string(kMsgUpdate) + "\t" + net_update_packet(k));
            }
        }
        net_ticker_check();   // 0x45fe2c
    }
    if (!net_sync_waiter_) return;
    // 0x550cc0 fetches the oldest buffered key when sending: ESC stays noted until the next round
    const int before = net_game_.sync_tries();
    const bool esc = net_escape_;
    const NetGame::Sync r = net_game_.sync_step(now_, esc);
    if (net_game_.sync_tries() != before) net_escape_ = false;
    if (r == NetGame::Sync::Waiting) return;
    if (r == NetGame::Sync::Failed) log_line(esc && net_game_.sync_tries() <= 0x5a ? "NOTE: Sync aborted by user." : "NOTE: Sync aborted by timeout.");
    script::Script* s = std::exchange(net_sync_waiter_, nullptr);
    s->push(script::Cell::integer(r == NetGame::Sync::Done ? 1 : 0));
    s->block(false);
}

} // namespace sfa::engine
