// Combat: AI, targets, weapons, damage, tractor beam
#include <optional>
#include "engine/engine.hpp"
#include "game/ai_steer.hpp"
#include "engine/engine_internal.hpp"
#include "game/damage.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"

namespace sfa::engine {

namespace {
constexpr uint32_t kLogbookFadeOutMs = 250;   // 0x432f1a: push 0x437a0000 (250.0f) → 0x424250
constexpr uint32_t kLogbookFadeInMs = 700;    // 0x432f8d: push 0x442f0000 (700.0f) → 0x424290
// 0x4f5850: object node +0x38 (float, added to position +0xbc); gdb in the original (mission 1, 2026-11-24): for all 5 ship nodes
// and 18 nodes from 0x57d090 (0, 0, 0). Port targets are ships.
constexpr game::Vec3 kObjectCenter{0, 0, 0};
constexpr int kTorpedoFrames = 10;   // 0x446c90 counts the images present: PHOTON01…10 and PLASMA01…10 (GFX)
// node +0xbc is float
game::Vec3 object_node_pos(const ShipInst& s) {
    return {double(float(s.flight.pos[0])), double(float(s.flight.pos[1])), double(float(s.flight.pos[2]))};
}
}  // namespace

std::string Engine::combat_report() const {
    std::string o;
    char b[200];
    for (size_t i = 0; i < ships_.size(); ++i) {
        const auto& c = ships_[i].combat;
        std::snprintf(b, sizeof b, "  ship %zu %s: %s hull %.0f%% shields %.0f/%.0f/%.0f/%.0f/%.0f/%.0f torpedoes %d target %d\n", i, ships_[i].name.c_str(), c.alive ? "alive" : "destroyed", c.hull * 100,
                      c.shield[0] * 100, c.shield[1] * 100, c.shield[2] * 100, c.shield[3] * 100, c.shield[4] * 100, c.shield[5] * 100, c.torpedoes, c.target);
        o += b;
        std::snprintf(b, sizeof b, "      system %s pos %.0f %.0f %.0f%s\n", ships_[i].system.c_str(), ships_[i].flight.pos[0], ships_[i].flight.pos[1], ships_[i].flight.pos[2], c.disabled ? " disabled" : "");
        o += b;
        const auto& r = ships_[i].flight.rot;
        std::snprintf(b, sizeof b, "      pos %.4f %.4f %.4f / %.4f %.4f %.4f / %.4f %.4f %.4f\n", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8]);
        o += b;
    }
    return o;
}

double Engine::ai_max_speed(const ShipInst& sh) const {
    const int imp = sh.power.find("Impulse");
    return (imp >= 0 ? game::impulse_max_speed(sh.power, imp, sh.def.max_velocity) : sh.def.max_velocity) * game::kShpVelScale;
}

void Engine::start_follow(int ship, int target) {
    ShipInst& sh = ships_[size_t(ship)];
    const ShipInst* tg = target >= 0 && size_t(target) < ships_.size() ? &ships_[size_t(target)] : nullptr;
    log_line(sh.name + " ordered to follow " + (tg ? tg->name : std::string("(null)")));   // 0x480ec0
    if (!tg || target == ship) return;                                                   // 0x480ed7: following itself → 0
    // 0x49d500: D = max(500, R_target·2 + R_own·2) ([0x5a6ac4] = 2, [0x5a69f8] = 500), v1/v2 = 0x4c31b0 · 0.02 / 0.04 ([0x5a6ac8], [0x5a6ad0])
    const double vmax = ai_max_speed(sh);
    sh.ai_follow = {true, target, std::max(500.0, tg->radius * 2.0 + sh.radius * 2.0), sh.radius, vmax * 0.02, vmax * 0.04};
}

bool Engine::step_ai_follow(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (!sh.ai_follow.on || sh.ai_action != "follow") return false;
    // 0x4a9390(RFlyToPointBehind, 0x4a9390(RUpdateShipCoords, FollowMonitorTarget)): all three per tick in this order
    const double dt = 1.0 / game::kTicksPerSecond;
    const double vmax = ai_max_speed(sh);
    const double acc = double(float(sh.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;   // +0x300 · [0x5a6e28] = 0,5
    const auto& f = sh.ai_follow;
    const ShipInst& tg = ships_[size_t(f.target)];
    if (!tg.deleted) {
        const game::FollowStep g = game::fly_to_point_behind(sh.flight.pos, tg.flight.pos, tg.flight.vel, tg.flight.rot, f.d, f.r_own, f.v1,
                                                             f.v2, dt, vmax, acc);
        game::steer_to(sh.flight, sh.def, g.pos, g.dir, dt, vmax, true, true, &tg.flight.rot);   // mode 2, reference = node of the target
        if (tg.system != sh.system) {   // 0x4fe690: 0x4c31e0 compares the sector names +0x27c/+0x288/+0x294 → plan "Stop" (0x49cac0)
            log_line("FollowMonitorTarget triggered - stopping");
            sh.ai_follow.on = false;
            start_stop(ship);
        }
    }
    game::FlightFlags fl = flight_flags(ship);
    fl.controlled = true;   // ship+0x40c = 3 (0x480f02)
    game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
    update_path(ship);
    return true;
}

void Engine::start_stop(int ship, bool then_off) {
    ShipInst& sh = ships_[size_t(ship)];
    log_line(sh.name + (then_off ? " ordered to stop then turn AI off" : " ordered to stop"));   // 0x482190 / 0x4821e0
    // 0x49c710: node a = +0x300 · [0x5a69a8] = 0.5, position (0,0,0), direction (0,0,1), mode 3.
    // 0x49cb50 (StopThenAIOff): likewise, but a = +0x300 · [0x5a6a50] = 0.1 and in addition RSequential(SucceedWhenStopped, TurnShipAIOff);
    // rules start with state 4 (0x4a85a5), the sequence with 4/4 (0x49ce68).
    sh.ai_stop = {true, double(float(sh.def.max_acceleration[2] * game::kShpAccScale)) * (then_off ? 0.1 : 0.5), {0, 0, 0}, {0, 0, 1},
                  then_off ? 4 : 0};
    sh.ai_follow.on = false;
    sh.ai_action = "stop";
    sh.ai_target = -1;
}

bool Engine::step_ai_stop(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (!sh.ai_stop.on || sh.ai_action != "stop") return false;
    const double dt = 1.0 / game::kTicksPerSecond;
    // 0x4b9137/0x4b914d: position and rotation unchanged at the last update → outputs stay
    if (!(sh.hist_pos[1] == sh.hist_pos[2] && sh.hist_rot[0] == sh.hist_rot[1])) {
        const game::FollowStep g = game::slow_to_stop(sh.flight.pos, sh.flight.vel, sh.flight.rot, sh.ai_stop.a, dt);
        sh.ai_stop.pos = g.pos;
        sh.ai_stop.dir = g.dir;
    }
    // 0x4ca8b9: mode 3 → evasion on copies of the desired values (ebp−0x10c/−0xac), the plan keeps its outputs
    game::Vec3 pos = sh.ai_stop.pos, dir = sh.ai_stop.dir;
    avoid_obstacles(ship, -1, pos, dir);
    game::steer_to(sh.flight, sh.def, pos, dir, dt, ai_max_speed(sh), true, true, nullptr);
    game::FlightFlags fl = flight_flags(ship);
    fl.controlled = true;   // ship+0x40c = 3 (0x4821b4)
    // StopThenAIOff: group 0x4a9390(RSlowToStop, RUpdateShipCoords, sequence) – the sequence runs after the steering.
    // 0x4a8da0: SucceedWhenStopped as long as it reports 3/4; after that TurnShipAIOff in the same tick.
    // 0x4c4d8c: in the first call (own state 4) SucceedWhenStopped reports 3 without a check.
    if (sh.ai_stop.seq == 4) sh.ai_stop.seq = 3;
    else if (sh.ai_stop.seq == 3 && game::ship_stopped(sh.hist_pos[2], sh.hist_pos[1], sh.hist_rot[1], sh.hist_rot[0])) {
        // 0x4c5380 TurnShipAIOff: ship+0x40c = 0 – the plan no longer runs (0x47ffc3), the movement step is unsteered
        sh.ai_stop.on = false;
        sh.ai_stop.seq = 0;
        sh.ai_off_prev = sh.ai_action;
        sh.ai_action = "off";
        fl.controlled = false;
    }
    game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
    update_path(ship);
    return true;
}

bool Engine::step_ai_coast(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (!sh.ai_coast.on || sh.ai_action != "coastthenstop") return false;
    const double dt = 1.0 / game::kTicksPerSecond;
    // setup 0x4a6180: group 0x4a9650(CoastThenStop 0x4eb570, RUpdateShipCoords 0x4cac20 with reference 0, mode 3); both always report 3.
    // CoastThenStop 0x4eb000: clock 0x5520a0 = timeGetTime, in the port the engine clock.
    if (sh.ai_coast.fresh) {                        // 0x4eb25d: own status 4 → glide, remember the start (+0x30 = 1, +0x2c)
        sh.ai_coast.fresh = false;
        sh.ai_coast.coasting = true;
        sh.ai_coast.start = now_;
    } else if (sh.ai_coast.coasting && double(now_ - sh.ai_coast.start) * 0.001 > sh.ai_coast.t) {   // 0x4eb2ae–0x4eb2bc
        sh.ai_coast.coasting = false;
        log_line(sh.name + " stopped coasting and will now slow to a stop.");   // 0x5ccb68
    }
    const game::FollowStep g = game::coast_then_stop(sh.flight.pos, sh.flight.vel, sh.flight.rot, sh.ai_coast.coasting, dt);
    game::Vec3 pos = g.pos, dir = g.dir;           // 0x4ca8b9: mode 3 → evasion on copies
    avoid_obstacles(ship, -1, pos, dir);
    game::steer_to(sh.flight, sh.def, pos, dir, dt, ai_max_speed(sh), true, true, nullptr);
    game::FlightFlags fl = flight_flags(ship);
    fl.controlled = true;   // ship+0x40c = 3 (0x4806fd)
    game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
    update_path(ship);
    return true;
}

void Engine::start_fly_in_direction(int ship, const game::Vec3& v, float speed) {
    ShipInst& sh = ships_[size_t(ship)];
    // 0x480af0: direction (float → double); if it is (0,0,0), column 2 of the own rotation applies (node+0x68, 0x470be0(…, 2)). Normalised 0x478280.
    game::Vec3 d = v;
    if (d[0] == 0 && d[1] == 0 && d[2] == 0) d = {double(float(sh.flight.rot[2])), double(float(sh.flight.rot[5])), double(float(sh.flight.rot[8]))};
    const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len != 0) for (auto& c : d) c /= len;
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s ordered to fly in direction (%7.3f %7.3f %7.3f) at speed %7.1f", sh.name.c_str(), d[0], d[1], d[2], double(speed));   // 0x5ca75c
    log_line(buf);
    // 0x480ce0: controller flag 2 off, plan 0x48c290 (0x476af0), ship+0x40c = 3
    sh.ai_fly = {true, d, double(speed)};
    sh.ai_action = "flyindirection";
    sh.ai_goto.on = false; sh.ai_follow.on = false; sh.ai_stop.on = false; sh.ai_coast.on = false;
}

bool Engine::step_ai_fly(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (!sh.ai_fly.on || sh.ai_action != "flyindirection") return false;
    const double dt = 1.0 / game::kTicksPerSecond;
    // setup 0x48bd90: group (vtable 0x5a6b28) of RFlyInDirection 0x4ec310 and RUpdateShipCoords 0x4cac20 with reference 0, mode 3
    const game::FollowStep g = game::fly_in_direction(sh.flight.pos, sh.ai_fly.dir, sh.ai_fly.speed, ai_max_speed(sh), dt);
    game::Vec3 pos = g.pos, dir = g.dir;           // 0x4ca8b9: mode 3 → evasion on copies
    avoid_obstacles(ship, -1, pos, dir);
    game::steer_to(sh.flight, sh.def, pos, dir, dt, ai_max_speed(sh), true, true, nullptr);
    game::FlightFlags fl = flight_flags(ship);
    fl.controlled = true;   // ship+0x40c = 3 (0x480d95)
    game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
    update_path(ship);
    return true;
}

bool Engine::step_ai_xstop(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    const bool xfollow = sh.ai_action == "xfollow", xsame = sh.ai_action == "xsameplace";
    if (sh.ai_action != "xstop" && !xfollow && !xsame) return false;
    const double dt = 1.0 / game::kTicksPerSecond;
    if (xfollow || xsame) {
        // XFollowPlan 0x4a0b00 (setup 0x4a06d0): RDisabling(RFlyToPointBehindX 0x4b23b0, RUpdateShipCoordsX 0x4ca3e0); inputs own,
        // target (agent+0x54), B0 = zero vector, B1 = (0, 0, 1). d1 < 0 (XFollow) → d1 = max(500 [0x5a69f8], (r_target + r_own)·2 [0x5a6ac4]),
        // d2 = r_own·0.5 [0x5a69a8] (radii +0x3b0 float, read at the setup); otherwise the command values (XSamePlace 0, 0).
        const game::TrackRecord* t = plan_track(ship);
        const int ti = sh.ai_target;
        if (!t || ti < 0 || size_t(ti) >= ships_.size()) return false;
        const ShipInst& tg = ships_[size_t(ti)];
        double d1 = 0.0, d2 = 0.0;
        if (xfollow) {
            d1 = std::max(500.0, (double(float(tg.radius)) + double(float(sh.radius))) * 2.0);
            d2 = double(float(sh.radius)) * 0.5;
        }
        const game::PointBehind pb = game::point_behind_x(sh.flight.pos, t->pos, t->rot, d1, d2);
        game::place_camera(sh.flight, &tg.flight, pb.pos, pb.dir, dt);   // 0x4ca200 → 0x4c95e0(own, target, B0, B1)
        game::FlightFlags fl = flight_flags(ship);
        fl.controlled = true;   // +0x40c = 3 (0x48262a)
        game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
        update_path(ship);
        return true;
    }
    // XStop 0x4a0c30: group of RStopX (0x4b9650) and RUpdateShipCoordsX (0x4ca200), reference 0.
    // RStopX: desired position = own position (node+0xbc, float), desired direction = column 2 of the own rotation (node+0x68, float).
    game::Vec3 pos, dir;
    for (size_t i = 0; i < 3; ++i) { pos[i] = double(float(sh.flight.pos[i])); dir[i] = double(float(sh.flight.rot[3 * i + 2])); }
    // RUpdateShipCoordsX → 0x4c95e0: set position, desired v (+0x2dc), ω (+0x2c4) and desired ω (+0x2b8) = 0, rotation to the desired direction
    game::place_camera(sh.flight, nullptr, pos, dir, dt);
    // the movement step runs for every ship (0x51f206 → 0x4c7d50 → 0x4ab0f8); +0x40c = 3 (0x482675) → steered, brakes to desired v 0
    game::FlightFlags fl = flight_flags(ship);
    fl.controlled = true;
    game::movement_step(sh.flight, sh.def, dt, &sh.power, fl);
    update_path(ship);
    return true;
}

void Engine::update_path(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    // 0x4a9c20: vmax = ship+0x2f4 (camera: own value), disabled = +0x1cc & 0x400; the port does not have controller bit 0x20000
    const double vmax = sh.camera ? double(sh.cam_max_speed) : double(float(sh.def.max_velocity * game::kShpVelScale));
    game::predict_path(sh.path, sh.flight, vmax, sh.combat.disabled, false, 1.0 / game::kTicksPerSecond);
    sh.path_fresh = true;
}

void Engine::avoid_obstacles(int ship, int ref, game::Vec3& pos, game::Vec3& dir) {
    const ShipInst& sh = ships_[size_t(ship)];
    if (sh.avoid_ctl.off) return;   // 0x4c08ba: controller +0x12c & 0x2000
    const double dt = 1.0 / game::kTicksPerSecond;
    const double look = ai_max_speed(sh);   // 0x4c31b0 (controller +0x148 = 0 → 0x52ae80)
    if (look == 0.0) return;                // 0x4c09e5
    const int n = game::path_steps(game::kPathSteps, dt);   // 0x4c08e2: controller +0x144
    const double box = double(n) * look * 2.0;              // 0x4c0c89, [0x5a6e30]
    constexpr int kFrameMs = 50;   // +0x270/+0x274 in the fixed tick
    auto motion = [&](const ShipInst& s) {   // 0x4f0bb0
        return game::estimate_motion(s.flight.pos, s.flight.rot, s.flight.vel, s.hist_pos[0], s.hist_pos[1], s.hist_rot[0], kFrameMs, kFrameMs);
    };
    const game::Vec3 vw_own = game::mat_vec(sh.flight.rot, motion(sh).vel);   // 0x4c0cab
    for (size_t j = 0; j < ships_.size(); ++j) {   // ship list 0x510440
        const ShipInst& o = ships_[j];
        // 0x4c0ce5–0x4c0d5e: self, reference, flags 0x4400004 (port: hidden, deleted; bit 0x4 not read), "external camera",
        // controller+0x134, different sector (0x4c31e0), tractor target +0x4b8
        if (int(j) == ship || int(j) == ref || o.hidden || o.deleted || o.camera || o.name == "external camera") continue;
        if (int(j) == sh.avoid_ctl.ignore) continue;   // 0x4c0d34: controller +0x134
        if (o.system != sh.system || sh.combat.tractor_target == int(j)) continue;
        game::Vec3 d{o.flight.pos[0] - sh.flight.pos[0], o.flight.pos[1] - sh.flight.pos[1], o.flight.pos[2] - sh.flight.pos[2]};
        if (!(std::fabs(d[0]) <= box && std::fabs(d[1]) <= box && std::fabs(d[2]) <= box)) continue;   // 0x4c0dbe
        const double l = std::sqrt(d[0] * d[0] + d[2] * d[2] + d[1] * d[1]);                          // 0x478280
        if (l != 0.0) for (auto& c : d) c /= l;
        const game::Vec3 vw_o = game::mat_vec(o.flight.rot, motion(o).vel);   // 0x4c0e8a
        const game::Vec3 rel{vw_own[0] - vw_o[0], vw_own[1] - vw_o[1], vw_own[2] - vw_o[2]};
        const double closing = rel[0] * d[0] + (rel[1] * d[1] + rel[2] * d[2]);   // 0x4c0f13
        if (!(closing * double(n) <= box)) continue;                              // 0x4c0f45
        // 0x4bfca0: R = (r_other + r_own) · 1.8 ([0x5a6ed8]); smallest distance of the predictions (0x4bf630), then 0x4bbdf0
        const double r = (o.radius + sh.radius) * 1.8;
        const game::ClosestApproach c = game::closest_approach(sh.path, o.path, n);
        if (!(r > c.dmin)) continue;
        game::deflect(pos, dir, {sh.flight.rot[2], sh.flight.rot[5], sh.flight.rot[8]}, r, c);
    }
    // 0x4c0f78: object list [0x602764] with kind 1–4 (planet, moon, asteroid, sun). The list holds the bodies of the loaded system
    // (port: system of the player); no sector comparison. Exempt: node = reference node, controller+0x78 (0x4c0fc9: object through 0x4aa690;
    // a body from object commands (set_agent_object) or the hide leaf, PlanAgent::object_body, index in the system of the ship).
    const data::StarSystem* sy = player_ >= 0 ? system(ships_[size_t(player_)].system) : nullptr;
    int except = -1;
    if (auto it = plan_agents_.find(ship); it != plan_agents_.end() && it->second && sy == system(sh.system)) except = it->second->object_body;
    if (sy) for (size_t k = 0; k < sy->bodies.size(); ++k) {
        const auto& b = sy->bodies[k];
        if (b.kind == data::BodyKind::Belt || int(k) == except) continue;
        const game::Vec3 q{double(b.pos[0]), double(b.pos[1]), double(b.pos[2])};
        // 0x4c0fd8: radius = body radius (node+0x30) · 2.5 ([0x5a6ee0], float) + own radius
        const double r = double(float(body_model_radius(b)) * 2.5f) + double(float(sh.radius));
        game::Vec3 d{q[0] - sh.flight.pos[0], q[1] - sh.flight.pos[1], q[2] - sh.flight.pos[2]};
        if (!(std::fabs(d[0]) <= box && std::fabs(d[1]) <= box && std::fabs(d[2]) <= box)) continue;   // 0x4c109d
        const double l = std::sqrt(d[0] * d[0] + d[2] * d[2] + d[1] * d[1]);
        if (l != 0.0) for (auto& c : d) c /= l;
        // motion of the body = node+0x68 · node+0xb0 (0x4c1168); the port keeps bodies at rest → 0
        const game::Vec3 vb{0, 0, 0};
        const game::Vec3 rel{vw_own[0] - vb[0], vw_own[1] - vb[1], vw_own[2] - vb[2]};
        const double closing = rel[0] * d[0] + (rel[1] * d[1] + rel[2] * d[2]);   // 0x4c11f1
        if (!(closing * double(n) <= box)) continue;                              // 0x4c121d
        // 0x4bffb0: smallest distance to the body moving on in a straight line; deflection with the predicted axis from step 0
        const game::ClosestApproach c = game::closest_approach_linear(sh.path, q, vb, dt, n);
        if (!(r > c.dmin)) continue;   // 0x4c0668
        game::deflect(pos, dir, sh.path.fwd[0], r, c);
    }
    if (sh.avoid_ctl.shots_off) return;   // 0x4c1273: controller +0x12c & 0x4000 blocks beams and torpedoes
    // 0x4c134a: phaser beams [0x6030dc] (0x46ea60); the own owner +0x2c is exempt. No sector comparison.
    const double cos_cone = std::cos(3.141592653589793 * (1.0 / 3.0));   // [0x5a6e20]·[0x5a6ee8], fcos
    const double r_own = double(float(sh.radius));                        // +0x3b0
    for (const Beam& bm : beams_) {
        if (bm.owner == ship) continue;
        const double r = bm.len + r_own;              // 0x4c138d: +0x8c + own radius
        const double bbox = bm.len * double(n);       // 0x4c13cf: +0x8c · N
        game::Vec3 d{bm.start[0] - sh.flight.pos[0], bm.start[1] - sh.flight.pos[1], bm.start[2] - sh.flight.pos[2]};
        if (!(std::fabs(d[0]) <= bbox && std::fabs(d[1]) <= bbox && std::fabs(d[2]) <= bbox)) continue;   // 0x4c1457
        const double l = std::sqrt(d[0] * d[0] + d[2] * d[2] + d[1] * d[1]);
        if (l != 0.0) for (auto& c : d) c /= l;
        // 0x4c14ac: beam direction +0x40 against (own − beam) normalised; only beams pointing at most 60° past me
        const double towards = bm.dir[2] * -d[2] + (bm.dir[1] * -d[1] + bm.dir[0] * -d[0]);
        if (towards < cos_cone) continue;
        const game::Vec3 v{bm.dir[0] * bm.speed, bm.dir[1] * bm.speed, bm.dir[2] * bm.speed};   // +0x34
        game::avoid_beam(pos, dir, sh.path, bm.start, v, dt, r, n);   // 0x4bcc40
    }
    // 0x4c1556: torpedoes [0x603d0c] (0x52e510, removed by 0x52e480); the own owner +0 is exempt. No sector comparison.
    // Port torpedoes calculate per tick; original values per second: motion/speed · 20, acceleration · 400 (0x51b0b0, physics.md "torpedo flight").
    const double r_own50 = double(float(sh.radius)) + 50.0;   // 0x4c155b: +0x3b0 + [0x5a6ef0] = 50 (x87, without rounding to float)
    for (const Torpedo& tp : torpedoes_) {
        if (tp.owner == ship) continue;
        const double step = std::sqrt(tp.vel[0] * tp.vel[0] + tp.vel[1] * tp.vel[1] + tp.vel[2] * tp.vel[2]);   // +0x94 = |v|·dt
        const double r = step + r_own50;            // 0x4c1588
        const double tbox = step * double(n);       // 0x4c15cb: +0x94 · N
        game::Vec3 d{tp.pos[0] - sh.flight.pos[0], tp.pos[1] - sh.flight.pos[1], tp.pos[2] - sh.flight.pos[2]};
        if (!(std::fabs(d[0]) <= tbox && std::fabs(d[1]) <= tbox && std::fabs(d[2]) <= tbox)) continue;   // 0x4c1653
        const double l = std::sqrt(d[0] * d[0] + d[2] * d[2] + d[1] * d[1]);
        if (l != 0.0) for (auto& c : d) c /= l;
        // 0x4c16a8: flight direction +0x88 (normalised motion) against (own − torpedo) normalised, 60° cone as with the beam
        const double towards = step > 0.0 ? (tp.vel[1] * -d[1] + tp.vel[2] * -d[2] + tp.vel[0] * -d[0]) / step : 0.0;
        if (towards < cos_cone) continue;
        // 0x4c171f: with homing (+0x78) only if the target of the plan (+0x40) is this ship (0x4be6e0), otherwise skipped
        if (tp.guide >= 0 && tp.guide != ship) continue;
        game::TorpedoState ts;
        ts.pos = tp.pos;
        ts.vel = {tp.vel[0] * 20.0, tp.vel[1] * 20.0, tp.vel[2] * 20.0};
        ts.dir = tp.dir;
        ts.speed = tp.speed * 20.0; ts.vmax = tp.vmax * 20.0; ts.acc = tp.acc * 400.0;
        if (tp.guide >= 0) game::avoid_guided_torpedo(pos, dir, sh.path, ts, tp.rot, dt, r, n);   // 0x4be6e0
        else game::avoid_torpedo(pos, dir, sh.path, ts, dt, r, n);                               // 0x4bd900
    }
}

bool Engine::step_ai_goto(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (!sh.ai_goto.on) return false;
    // GoToPlan 0x49e860: sequence of RGoTo (0x4d9eb0) and RUpdateShipCoords (0x4ca510), then the movement step 0x4c67c0.
    // top speed 0x4c31b0: AI value +0x148 is null after 0x4ac570 → attainable impulse speed 0x52ae80 (· 20 like +0x2f4);
    // deceleration = MaxAcceleration z (+0x300) · 0.5 ([0x5a7370]); mode 2 (not "external camera", 0x49ea95) → turn limiter 0x4c87c0;
    // controller bit 0x20000 not set → motion limited (0x4ca999).
    const double dt = 1.0 / game::kTicksPerSecond;
    const double vmax = ai_max_speed(sh);
    const double acc = double(float(sh.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
    const game::GotoStep g = game::goto_step(sh.flight, sh.ai_goto.target, dt, vmax, acc, sh.ai_goto.last_dir);
    if (g.done) {   // 0x4da4b2: ship+0x40c = 0, AI off
        sh.ai_goto.on = false;
        log_line(sh.name + " reached goto point");
    } else {
        game::steer_to(sh.flight, sh.def, g.pos, g.dir, dt, vmax, true, true);
    }
    game::FlightFlags f = flight_flags(ship);
    f.controlled = sh.ai_goto.on || ship == player_;   // 0x4c4570: player ship or AI bit +0x40c & 2
    game::movement_step(sh.flight, sh.def, dt, &sh.power, f);
    update_path(ship);
    return true;
}

bool Engine::step_camera_follow(int ship) {
    ShipInst& cam = ships_[size_t(ship)];
    const int ti = cam.cam_follow.target;
    if (!cam.cam_follow.on || ti < 0 || size_t(ti) >= ships_.size()) return false;
    // Port: the plan of the command camerafollow (0x480480) ends with the next command; the log flight keeps it until the end of the scene
    const auto wc = warp_seqs_.find(player_);
    if (logbook_.cam != ship && (wc == warp_seqs_.end() || wc->second.cam != ship) && cam.ai_action != "camerafollow") { cam.cam_follow.on = false; return false; }
    const ShipInst& tg = ships_[size_t(ti)];
    const double dt = 1.0 / game::kTicksPerSecond;
    // vmax 0x4c31b0 → 0x52ae80: camera without drive (+0x344 = 0) → +0x2f4; deceleration +0x300 · 0.5; arc speed from +0x2d0/+0x2d4 (raw, gdb).
    // A ship (command camerafollow) takes the same fields from its values: vmax 0x4c31b0, MaxAcceleration z, MaxAngularVelocity x/y.
    const bool own = !cam.camera;
    const double vmax = own ? ai_max_speed(cam) : double(cam.cam_max_speed);
    const double acc = own ? double(float(cam.def.max_acceleration[2] * game::kShpAccScale)) * 0.5 : 60.0 * 0.5;
    const float wx = own ? float(cam.def.max_angular_velocity[0] * game::kShpVelScale) : 3.f;
    const float wy = own ? float(cam.def.max_angular_velocity[1] * game::kShpVelScale) : 6.f;
    game::CamFollowStep st;
    game::camera_follow_step(cam.flight.pos, tg.flight.pos, tg.flight.rot, dt, cam.cam_follow.radius, cam.cam_follow.cone, vmax, acc, wx, wy, st);
    game::place_camera(cam.flight, &tg.flight, st.pos, st.dir, dt);   // RUpdateShipCoordsX 0x4ca200 → 0x4c95e0(camera, target, …)
    return true;
}

void Engine::step_chase_cam() {
    // external camera [0x61a9f8] with CameraFollowPlan2 (0x494d90): RCameraFollow2 0x4e43a0, then RUpdateShipCoordsX 0x4ca200 → 0x4c95e0 with
    // the player as reference. Port: tick only while the external view is attached, before all ships (head of the list through 0x527dd0, see step_flight_ticks).
    if (!chase_view_ || player_ < 0 || size_t(player_) >= ships_.size()) return;
    ChaseCam& c = chase_cam_;
    const ShipInst& sh = ships_[size_t(player_)];
    c.hist[0] = c.hist[1]; c.hist[1] = c.hist[2]; c.hist[2] = c.flight.pos;   // 0x51f760 as for every ship
    const double dt = 1.0 / game::kTicksPerSecond;
    const game::Vec3 off = game::camera_mode_offset(chase_mode_, float(sh.radius));
    game::CamFollowStep st;
    if (c.steps < 3) {   // 0x4e47fa: plan+0x2c < 3 → target point directly
        ++c.steps;
        st = game::camera_follow2_target(sh.flight.pos, sh.flight.rot, off);
    } else {             // 0x4e49f2: tracking 0x4e3640; frame time +0x274 in the fixed tick of 50 ms
        const data::ShipDef& d = sh.def;
        const game::Vec3 w{double(float(d.max_angular_velocity[0] * game::kShpVelScale)), double(float(d.max_angular_velocity[1] * game::kShpVelScale)),
                           double(float(d.max_angular_velocity[2] * game::kShpVelScale))};   // +0x2d0/+0x2d4/+0x2d8
        st = game::camera_follow2_track(c.flight.pos, c.hist[1], c.hist[0], 50 * 0.001, c.flight.rot, sh.flight.pos, sh.flight.rot, sh.flight.vel,
                                        off, dt, ai_max_speed(sh), double(float(d.max_acceleration[2] * game::kShpAccScale)), w,
                                        double(float(d.max_angular_acceleration[0] * game::kShpAccScale)));   // 0x4c31b0, +0x300, +0x2e8
    }
    game::place_camera(c.flight, &sh.flight, st.pos, st.dir, dt);
}

void Engine::halt_ship(int ship) {
    if (ship < 0 || size_t(ship) >= ships_.size()) return;
    auto& f = ships_[size_t(ship)].flight;
    // 0x5286b0: 0x51e520(0,0,0) desired ω, +0x2dc… desired v, 0x57b230 on +0x308 and +0x314; the port does not have node+0x8c/+0x98/+0xa4 (0x57cee0/0x57d210)
    f.target_ang = {}; f.target_vel = {}; f.last_dv = {}; f.impulse = {};
}

void Engine::step_logbook_scene() {
    LogbookScene& sc = logbook_;
    // port guard: world dismantled (simstop) → release at once without a fade. In the original docaptainslog blocks, so this cannot
    // happen there; a late release would here lift the lock of a script that is meanwhile blocked differently (debriefing).
    if (ships_.empty() || (sc.phase < 2 && (sc.ship < 0 || size_t(sc.ship) >= ships_.size() || size_t(sc.cam) >= ships_.size()))) {
        script::Script* w = sc.waiter;
        logbook_ = {};
        if (w) w->block(false);
        return;
    }
    if (sc.phase == 3) {                 // 0x424290 returns after 700 ms, then docaptainslog releases the script
        if (now_ - sc.fade_t >= kLogbookFadeInMs) { script::Script* w = sc.waiter; logbook_ = {}; if (w) w->block(false); }
        return;
    }
    if (sc.phase == 2) {                 // 0x424250 returns after 250 ms
        if (now_ - sc.fade_t >= kLogbookFadeOutMs) end_logbook_scene();
        return;
    }
    const auto distance = [&] {          // 0x432d48–0x432d94 or 0x432e4e–0x432e9a: distance ship – camera (0x57add0)
        const auto& a = ships_[size_t(sc.ship)].flight.pos;
        const auto& c = ships_[size_t(sc.cam)].flight.pos;
        const float dx = float(a[0]) - float(c[0]), dy = float(a[1]) - float(c[1]), dz = float(a[2]) - float(c[2]);
        return float(std::sqrt(double(dx) * dx + double(dy) * dy + double(dz) * dz));
    };
    if (sc.phase == 1) {                 // 0x432e37–0x432ed5: medium still running; per frame ESC/space, distance, end of the media
        if (sc.abort) { log_line("Got escape"); fade_out_logbook_scene(); return; }   // 0x432e3c–0x432f12
        const float d = distance();
        if (sc.iter > 2 && d > sc.d1) {  // 0x432ea3–0x432efb: if the ship moves away → halt, end without further waiting for the medium
            halt_ship(sc.ship);
            char buf[64];
            std::snprintf(buf, sizeof buf, "ship moving away 2 %f %f", double(d), double(sc.d1));   // 0x5c2fb4
            log_line(buf);
            fade_out_logbook_scene();
            return;
        }
        sc.d1 = sc.d2; sc.d2 = d; ++sc.iter;                         // 0x432eb7–0x432ec4
        if (now_ >= sc.media_until) fade_out_logbook_scene();         // 0x432ec8: 0x40b690
        return;
    }
    if (sc.abort) { fade_out_logbook_scene(); return; }   // 0x432e0a: ESC/space, no waiting for the medium
    // 0x432d26 → 0x40b610: state of the message ≠ 0 (window closed, medium ended) → "got a keypress 1", then wait for the medium
    if (sc.window ? !dialog_.active : now_ >= sc.media_until) {
        log_line("got a keypress 1");
        sc.phase = 1;
        if (!sc.media || now_ >= sc.media_until) fade_out_logbook_scene();
        return;
    }
    if (sc.limit && now_ - sc.t0 > sc.limit) {      // 0x432d33–0x432d42
        log_line("timeout 1");
        sc.phase = 1;
        if (!sc.media || now_ >= sc.media_until) fade_out_logbook_scene();
        return;
    }
    const float d = distance();
    if (sc.iter > 2 && d > sc.d1) {      // 0x432d9d–0x432db5: if the ship moves away → halt
        halt_ship(sc.ship);
        // 0x432dba–0x432dc9: end without waiting only without a window ([0x5d8e54] = −1); with a window (log without sound) the scene runs
        // on (0x432dbd → 0x432de6) until the message is closed, the time runs out or ESC/space arrives
        if (!sc.media && !sc.window) {
            log_line("ship moving away 1");
            fade_out_logbook_scene();
            return;
        }
    } else { sc.d1 = sc.d2; sc.d2 = d; }
    ++sc.iter;
}

void Engine::fade_out_logbook_scene() {
    logbook_.phase = 2;
    logbook_.fade_t = now_;
    fade_from_ = brightness(now_); fade_to_ = 0.f; fade_start_ = now_; fade_len_ = kLogbookFadeOutMs;
}

void Engine::end_logbook_scene() {
    const LogbookScene sc = logbook_;
    logbook_ = {};                                                            // 0x525680(ship): view back
    if (sc.abort) cut_speech();                                               // 0x432f24–0x432f54 → 0x40b670(1) → 0x409e10: on ESC/space abort the speech
    if (dialog_.active && dialog_.message && !dialog_.waiter) dialog_auto();  // 0x432f54 → 0x40b670: close the window
    if (sc.ship >= 0 && size_t(sc.ship) < ships_.size()) ships_[size_t(sc.ship)].ai_goto.on = false;   // 0x486ff0(ship, "off")
    if (sc.cam >= 0 && size_t(sc.cam) < ships_.size()) ships_[size_t(sc.cam)].cam_follow.on = false;   // 0x486ff0(camera, "off")
    halt_ship(sc.ship);                                                       // 0x432f88
    // 0x432f8d: 0x424290(700 ms) from black 0x5f7940 to the picture palette 0x5d0d98; only then docaptainslog returns. The fades
    // block in the original (0x424160), the port keeps computing the world in these 950 ms.
    logbook_.phase = 3;
    logbook_.fade_t = now_;
    logbook_.waiter = sc.waiter;
    fade_from_ = 0.f; fade_to_ = 1.f; fade_start_ = now_; fade_len_ = kLogbookFadeInMs;
}

WeaponOverride& weapon_override() {
    static WeaponOverride w;
    return w;
}

void Engine::step_ai() {
    auto push_hist = [](ShipInst& sh) {   // 0x51f760: history after the own movement step (so that node.pos − hist_pos[1] = 1 tick)
        sh.hist_pos[0] = sh.hist_pos[1]; sh.hist_pos[1] = sh.hist_pos[2]; sh.hist_pos[2] = sh.flight.pos;
        sh.oldest_rot = sh.hist_rot[0];
        sh.hist_rot[0] = sh.hist_rot[1]; sh.hist_rot[1] = sh.flight.rot;
    };
    for (auto& sh : ships_) sh.path_fresh = false;
    if (player_ >= 0 && size_t(player_) < ships_.size()) push_hist(ships_[size_t(player_)]);   // the player moved in world.cpp before step_ai()
    ++ai_frame_;   // 0x444f8c/0x445277: [0x5c3e64] + 1 per frame
    for (size_t i = 0; i < ships_.size(); ++i) {
        ShipInst& sh = ships_[i];
        auto step_one = [&] {
            // 0x4aafc0: net controller +0x178 (foreign player ship, from the first status report on) → 0x4ad3d0 instead of the movement step
            if (int(i) != player_ && sh.net_track && !sh.deleted && (sh.combat.alive || sh.combat.dying)) { net_track_step(int(i)); return; }
            if (!sh.deleted && step_camera_follow(int(i))) return;
            // the warp sequence (TurnToClear, RWarpOut, WarpInPlan) replaces the plan +0x40c; script commands warp/warp2 also for non-players
            if (int(i) != player_ && !sh.deleted && (step_warp_turn(int(i)) || step_warp_out(int(i)) || step_warp_in(int(i)))) return;
            if (int(i) != player_ && !sh.deleted && step_ai_goto(int(i))) return;
            // shipAction "off"/TurnShipAIOff: +0x40c = 0 → 0x47ffc9 does not tick the plan +0x408, it stays for "on"
            const bool off = sh.ai_action == "off";
            if (int(i) != player_ && !sh.deleted && sh.combat.alive && !sh.combat.disabled && !off && step_ai_follow(int(i))) return;
            if (int(i) != player_ && !sh.deleted && sh.combat.alive && !sh.combat.disabled && !off && step_ai_stop(int(i))) return;
            if (int(i) != player_ && !sh.deleted && sh.combat.alive && !sh.combat.disabled && !off && step_ai_xstop(int(i))) return;
            if (int(i) != player_ && !sh.deleted && sh.combat.alive && !sh.combat.disabled && !off && step_ai_coast(int(i))) return;
            if (int(i) != player_ && !sh.deleted && sh.combat.alive && !sh.combat.disabled && !off && step_ai_fly(int(i))) return;
            if (int(i) == player_ || (!sh.combat.alive && !sh.combat.dying) || sh.deleted) return;   // 0x51ed1f: only 0x2000000 (finished dying) skips the tick
            // ship tick 0x51ed10: every remaining ship (also in the 1500 ms dying phase flag 1, 0x51f206 before 0x51f21d) gets the
            // movement step (0x51f206 → 0x4c7d50 → 0x4aafc0 → 0x4c67c0); controller +0x178
            // is only created by the network part (0x461a72 → 0x4c4440 → 0x4ab1a0), in single player it stays 0. Without a plan +0x40c = 0 (0x482750,
            // TurnShipAIOff 0x4c5380, end of plan 0x4da4b2) → 0x4c4570 false → desired v = v (disabled/immobile is handled by the step itself).
            // open: cameras (sh.camera) and bit 0x8000 (attached to a node, 0x51ed2a → 0x411de0) stay without a step.
            auto coast = [&] {
                if (sh.camera) return;
                game::FlightFlags f = flight_flags(int(i));
                f.controlled = false;
                game::movement_step(sh.flight, sh.def, 1.0 / game::kTicksPerSecond, &sh.power, f);
                update_path(int(i));
            };
            if (!sh.combat.alive || sh.combat.disabled || sh.immovable) { coast(); return; }
            if (step_ai_plan(int(i))) return;
            // Without a plan (no command, off, plans not rebuilt): +0x40c = 0 (0x482750, 0x51063a) → movement step with desired v = v.
            coast();
        };
        step_one();
        if (int(i) != player_) push_hist(ships_[i]);
    }
    // ship tick 0x51ed10: first movement/AI (0x51f206 → 0x4c7d50 → 0x4aafc0), then 0x51f75b → 0x51e000 → 0x51e270, then history 0x51f760
    // (in the original per frame ≥ 10 ms before orbits/torpedoes/phasers/collision 0x444f3c–0x444f64; in the port deterministic in the 50 ms flight tick, frame K56).
    if (player_ >= 0) step_target_loss(player_);
    // 0x51e270 per ship and tick (0x51f75b → 0x51e000 → 0x51e247): ship target outside the displayed sector
    // (0x5370c0, in the port the system of the player) or with flags & 0x12400005, object target outside the sector → next enemy
    // 0x528720 as seen from the player. Deleted targets fall under this as well (original: 0x526d50/0x526ef0 choose anew likewise).
    {
        const std::string shown = player_ >= 0 ? ships_[size_t(player_)].system : std::string();
        const auto sel = [&](const ShipInst& c) { return !c.deleted && !c.hidden && c.combat.alive && !(c.cloak & 4) && !c.unscannable && c.system == shown; };
        std::vector<game::EnemySlot> enemies(ships_.size());
        for (size_t i = 0; i < ships_.size(); ++i) {
            const auto& c = ships_[i];
            enemies[i].eligible = int(i) != player_ && !c.camera && !c.def.id.empty() && !c.friendly && sel(c);
            enemies[i].pos = c.flight.pos;
        }
        for (auto& sh : ships_) {
            if (sh.combat.target >= 0) sh.hidden_target = -1;   // 0x528d00 releases +0x43c on every set (port: setter without callback)
            // 0x51e254: the same check for the hidden target +0x43c; the new choice 0x528720 sets +0x438 through 0x528d00, which releases +0x43c
            if (const int ht = sh.hidden_target; ht >= 0 && !sh.deleted) {
                const ShipInst* tg = size_t(ht) < ships_.size() ? &ships_[size_t(ht)] : nullptr;
                if (!(tg && (!tg->camera && tg->def.id.empty() ? !tg->deleted && tg->system == shown : sel(*tg)))) {
                    sh.hidden_target = -1;
                    set_target(sh, player_ < 0 ? -1 : game::nearest_enemy_pick(enemies, ships_[size_t(player_)].flight.pos));
                    continue;
                }
            }
            const int t = sh.combat.target;
            if (sh.deleted || t < 0) continue;
            const bool gone = size_t(t) >= ships_.size();
            const ShipInst* tg = gone ? nullptr : &ships_[size_t(t)];
            const bool ok = tg && (!tg->camera && tg->def.id.empty() ? !tg->deleted && tg->system == shown : sel(*tg));
            if (!ok) set_target(sh, player_ < 0 ? -1 : game::nearest_enemy_pick(enemies, ships_[size_t(player_)].flight.pos));
        }
    }
    // 0x4c7d1c: in the original the prediction follows every movement step, so for every ship; here for those the port did not move
    for (size_t i = 0; i < ships_.size(); ++i)
        if (!ships_[i].path_fresh && !ships_[i].deleted) update_path(int(i));
}

// reason 0x528410: own ship towed (+0x4bc) 0x14; target towed 0x15; target is towing itself (+0x4b8) 0x14; otherwise 0x528470 = 0x4e0fd0
static int tractor_reason(ShipList& ships, int own, int t, int player, const std::function<void(const std::string&)>& log) {
    if (ships[size_t(own)].combat.tractored_by >= 0) return game::kTractorBusy;
    if (ships[size_t(t)].combat.tractored_by >= 0) return game::kTractorTaken;
    if (ships[size_t(t)].combat.tractor_target >= 0) return game::kTractorBusy;
    int reason = 0;
    tractor_check(ships, t, own, player, log, reason);
    return reason;
}

// 0x52cff0: a running beam is released (0x528640); if none was on and the target (+0x438) is a ship, 0x5284a0 starts.
// The preconditions alive/sector/hidden/cloaked come from the port (not in 0x52cff0).
// 0x5284a0: without "Tractor Beam" (+0x360) nothing; reason ≠ 0 → message of the kind of reason through the ancestors (res_event, 0x5284fb–0x528606);
// otherwise 0x528040: beam off first if on (0x510e60); demand +0x34 = +0x38 if 0; switch on 0x510fc0 with callback 0x5281b0
// (PowerTimer cb 3); sound "tbm" into the handle +0x1bc.
void Engine::toggle_tractor(int a) {
    auto& me = ships_[size_t(a)];
    if (me.combat.tractor_target >= 0) { tractor_release(a); return; }
    const int t = me.combat.target;
    if (t < 0 || size_t(t) >= ships_.size() || !ships_[size_t(t)].combat.alive || ships_[size_t(t)].system != me.system || ships_[size_t(t)].hidden || (ships_[size_t(t)].cloak & 4)) return;
    const int beam = me.power.find("Tractor Beam");
    if (beam < 0) return;   // 0x5284bb
    const auto log = [this](const std::string& l) { log_line(l); };
    if (const int reason = tractor_reason(ships_, a, t, player_, log)) { res_event(me, "tractor beam", reason); return; }
    tractor_engage(a, t);
}

// 0x528040 (callers 0x52d026–0x52d043 and the net receiver 0x462283–0x46229f with the same holding point (0; −70; (r_target + r_own) · 2),
// stored in +0x4a0): beam off first if on (0x52806d); demand +0x34 = +0x38 if 0 (0x528078–0x528082); switch on with callback
// 0x5281b0 (PowerTimer cb 3); sound "tbm" (0x5280b8: 0x5280e0(&+0x1bc, 0x16, 8, 1))
void Engine::tractor_engage(int a, int t) {
    auto& me = ships_[size_t(a)];
    const int beam = me.power.find("Tractor Beam");
    if (beam < 0) return;
    if (me.power.res[size_t(beam)].online) power_disengage(me, beam);
    auto& br = me.power.res[size_t(beam)];
    if (br.need == 0) br.need = br.need_base;
    me.combat.tractor_hold = {0.f, game::kTowHoldY, (float(ships_[size_t(t)].radius) + float(me.radius)) * game::kTowHoldScale};
    power_engage(me, beam, 3);
    me.tractor_snd = play_sound("tbm");
}

// 0x528640: only with a tractor target +0x4b8: beam off (0x510e60), 0x528670 (clear both pointers, 0x53e8f0, 0x4647b0, sound 0x528170), clear the holding point
void Engine::tractor_release(int a) {
    auto& me = ships_[size_t(a)];
    if (me.combat.tractor_target < 0) return;
    if (const int beam = me.power.find("Tractor Beam"); beam >= 0) power_disengage(me, beam);
    ships_[size_t(me.combat.tractor_target)].combat.tractored_by = -1;
    me.combat.tractor_target = -1;
    me.combat.tractor_hold = {0, 0, 0};
    tractor_beam_remove(a);   // 0x52868d → 0x53e8f0
    net_tractor(a, -1);       // 0x528696 → 0x4647b0
    if (me.tractor_snd) { me.tractor_snd = false; play_sound("tbmoff"); }   // 0x528170: clear handle +0x1bc, "tbmoff" (0x5280e0(…, 6, 8, 1)); end the old sound 0x530bd0/0x530230
    log_line("tractor beam released");
}

// 0x5281c0 (ECX = beam, ship = +0xac). Target +0x438 a ship: reason 0x528410 ≠ 0 → message as in 0x5284a0, sound off (0x528170), beam
// off (0x510e60); reason 0 → 0x528110: release the running beam (0x528640), useTractor (+0x70 = 0x51c640) ≠ 0 → sound and beam off, otherwise
// attach (0x53e510). Without a ship target: sound and beam off, then message 0x17 (M_TRACTOR_NO_TARGET, 0x52832d–0x5283f7).
void Engine::tractor_activated(int a) {
    auto& me = ships_[size_t(a)];
    const int beam = me.power.find("Tractor Beam");
    if (beam < 0) return;
    const auto off = [this, a, beam] {
        auto& s = ships_[size_t(a)];
        if (s.tractor_snd) { s.tractor_snd = false; play_sound("tbmoff"); }   // 0x528170
        power_disengage(s, beam);
    };
    const int t = me.combat.target;
    const bool ship = t >= 0 && size_t(t) < ships_.size() && !ships_[size_t(t)].camera && !ships_[size_t(t)].def.id.empty();
    if (!ship) { off(); res_event(me, "tractor beam", game::kTractorNoTarget); return; }
    if (const int reason = tractor_reason(ships_, a, t, player_, [this](const std::string& l) { log_line(l); })) {
        res_event(me, "tractor beam", reason);
        off();
        return;
    }
    tractor_release(a);   // 0x52811f
    // useTractor 0x51c640: player (0x603ab8) with cloak resource (+0x368) and cloaked (+0x1cc & 4) → 1, without message; otherwise gate 0x51c270
    // (state > 0: message, at 1/5 failure callback; state 0: use handler with the target)
    bool refused = player_ >= 0 && ships_[size_t(player_)].power.find("Cloak") >= 0 && (ships_[size_t(player_)].cloak & 4);
    if (!refused) {
        const int st = res_gate_state(me, "tractor beam");
        if (st) res_gate_reject(me, "tractor beam", st);
        refused = st != 0 || !use_allowed("tractor beam", t, a);
    }
    if (refused) { off(); return; }
    net_tractor(a, t);              // 0x53e806 → 0x4647b0
    me.combat.tractor_target = t;   // 0x53e800 in 0x53e510: +0x4b8 = target, target +0x4bc = tower
    ships_[size_t(t)].combat.tractored_by = a;
    tractor_beam_create(a, t);
    log_line("tractor beam on " + ships_[size_t(t)].name);
}

// 0x53e510: copy of TRACTOR.LWO (0x57ca70); length = |own − target| − r_target (+0x3b0, 0x53e5ad), width from r_target (0x53e5c2),
// mesh 0x53e660 with the disable colour +0x141, then position 0x53e820; to the front of the list [0x607140], own +0x49c = beam.
// Not implemented: +0x10 = 0x5520a0() (value without a reader in the beam code).
void Engine::tractor_beam_create(int own, int target) {
    if (!tractor_base_loaded_) return;
    const auto& me = ships_[size_t(own)];
    const auto& tg = ships_[size_t(target)];
    const game::Vec3 d{me.flight.pos[0] - tg.flight.pos[0], me.flight.pos[1] - tg.flight.pos[1], me.flight.pos[2] - tg.flight.pos[2]};
    const float len = float(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])) - float(tg.radius);
    auto rnd = [this] { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    TractorBeam b;
    b.own = own; b.target = target;
    b.fx = game::tractor_beam_init(tractor_base_.points, game::tractor_beam_width(float(tg.radius)), len, rnd);
    tractor_beam_place(b);
    tractor_beams_.insert(tractor_beams_.begin(), std::move(b));
}

// 0x53e8f0 → 0x53e910: beam of the tower out of the list
void Engine::tractor_beam_remove(int own) {
    std::erase_if(tractor_beams_, [own](const TractorBeam& b) { return b.own == own; });
}

// 0x53e820 / 0x53e9d0: origin = camera on the own node (0x46fcb0: parent chain +0xc from [[0x660548]] contains ship->node)
// → position − 2 · local y axis (column 1, +0x6c/+0x78/+0x84), otherwise position + R · TractorStart (+0x4ac, 0x57aed0);
// alignment 0x57d400(node, target, 2, 1, 0, −1) like shipsetaim; "camera on the own node" = player ship without external view.
void Engine::tractor_beam_place(TractorBeam& b) {
    const auto& me = ships_[size_t(b.own)];
    const game::Mat3& r = me.flight.rot;
    if (b.own == player_ && !chase_view_) {
        for (int k = 0; k < 3; ++k) b.pos[size_t(k)] = me.flight.pos[size_t(k)] - 2.0 * r[size_t(k * 3 + 1)];
    } else {
        const auto& v = me.combat.tractor_start;
        for (int k = 0; k < 3; ++k)
            b.pos[size_t(k)] = me.flight.pos[size_t(k)] + r[size_t(k * 3)] * v[0] + r[size_t(k * 3 + 1)] * v[1] + r[size_t(k * 3 + 2)] * v[2];
    }
    game::point_axes(b.rot, b.pos, ships_[size_t(b.target)].flight.pos, 2, 1, 0, -1);
}

// 0x53e9b0 → 0x53e9d0 per beam: origin, length = |target − origin| (without radius), mesh 0x53eb30, alignment
void Engine::step_tractor_beams() {
    auto rnd = [this] { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    for (auto& b : tractor_beams_) {
        tractor_beam_place(b);   // the alignment does not depend on the mesh, hence before the mesh step
        const auto& tp = ships_[size_t(b.target)].flight.pos;
        const game::Vec3 d{tp[0] - b.pos[0], tp[1] - b.pos[1], tp[2] - b.pos[2]};
        game::tractor_beam_step(b.fx, tractor_base_.points, float(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])), rnd);
    }
}

// 0x528830 / 0x5289a0 (actions 16/17): selection in game::cycle_target_pick. In the port objects (kind 2) are entries without a ship type
// (loadobject, celestial bodies; like is_object in controls.cpp), both always "hidden" in the port because their display is missing.
// Sector and subtargets (+0x78) are checked. All objects of the port meet object kind ≠ 0/5 and flags +0x4c & 0xc = 0: bodies have kind 1, 3, 4,
// loadobject objects kind 2 (OBJ files "Type: asteroid", 0x469173); flag 4/8 is only carried by helper objects (background 0x5377a2, corona 0x53522f,
// haze 0x535318/0x535612, preview 0x46ed82), which the port does not keep as objects.

// Order of the lists as index into ships_: ships are appended at the back (0x510800, end [0x603abc]), objects are inserted at the front (0x468f60, start
// [0x602764]), so they stand from youngest to oldest. The system setup creates the bodies in .SYS order (0x534e92–0x534fce), loadobject only
// afterwards from the ssBegin handlers. Memory dump 2026-12-23 (M02): sun PL5 before the older background GA13, GA12, GA14.
std::vector<int> Engine::target_list_order() {
    std::vector<int> ships, objects, bodies;
    std::vector<std::ptrdiff_t> place(ships_.size(), 0);
    for (size_t i = 0; i < ships_.size(); ++i) {
        const auto& c = ships_[i];
        if (c.camera || !c.def.id.empty()) ships.push_back(int(i));
        else if (const data::Body* b = object_body(c)) { place[i] = b - system(c.system)->bodies.data(); bodies.push_back(int(i)); }
        else objects.push_back(int(i));
    }
    std::stable_sort(bodies.begin(), bodies.end(), [&](int a, int b) { return place[size_t(a)] > place[size_t(b)]; });
    ships.insert(ships.end(), objects.rbegin(), objects.rend());
    ships.insert(ships.end(), bodies.begin(), bodies.end());
    return ships;
}

// selection over the lists in original order; slots, target and result as index into ships_
int Engine::pick_target(int (*pick)(const std::vector<game::TargetSlot>&, int, int), const std::vector<game::TargetSlot>& slots, int current, int dir) {
    const std::vector<int> order = target_list_order();
    std::vector<game::TargetSlot> sorted;
    int cur = -1;
    for (int i : order) { if (i == current) cur = int(sorted.size()); sorted.push_back(slots[size_t(i)]); }
    const int r = pick(sorted, cur, dir);
    return r < 0 ? -1 : order[size_t(r)];
}

void Engine::cycle_target(int richtung) {
    if (player_ < 0) return;
    auto& me = ships_[size_t(player_)];
    std::vector<game::TargetSlot> slots(ships_.size());
    for (size_t i = 0; i < ships_.size(); ++i) {
        const auto& c = ships_[i];
        slots[i].ship = c.camera || !c.def.id.empty();
        if (c.deleted || c.system != me.system) continue;   // 0x5370c0
        slots[i].eligible = slots[i].ship ? !c.camera && int(i) != player_ && c.combat.alive && !c.hidden && !(c.cloak & 4) && !c.unscannable   // & 0x12400005
                                          : !c.subtargets.empty();
    }
    set_target(me, pick_target(game::cycle_target_pick, slots, me.combat.target, richtung));
}

// 0x51e000 target loss (ship tick 0x51f75b; damResSensors 0x51dff5 when the sensors fail): only with space colour [0x5cd770], only
// the player ship [0x603ab8] and only with Sensors (+0x34c); otherwise everything stays, also a hidden target. State [0x603ca4]:
// - hidden, target +0x438 set (newly chosen) → release +0x43c/+0x444, move target and subtarget there (0x51e03e–0x51e0ba);
// - hidden, clock 0x5520a0 > [0x603ac0] → draw, state 0, [0x603ac0] = 500 + draw · 1000/32767 (not read afterwards), target back,
//   subtarget only if one was hidden; without a hidden target release the hidden subtarget (0x51e0bf–0x51e165);
// - otherwise effectiveness 0x510930, draw; draw · effectiveness · 1/32767 < 0.05 and target set → hide as above, second draw,
//   [0x603ac0] = clock + 500 + draw · 500/32767, state 1 (0x51e16a–0x51e241).
void Engine::step_target_loss(int ship) {
    ShipInst& sh = ships_[size_t(ship)];
    if (!space_switch_ || ship != player_ || sh.deleted) return;
    const int sr = sh.power.find("sensors");
    if (sr < 0) return;
    auto rnd = [this] { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    auto hide = [&] {
        sh.hidden_target = sh.combat.target;
        sh.hidden_subtarget = sh.subtarget;
        sh.combat.target = -1;
        sh.subtarget = {};
    };
    if (target_hidden_) {
        if (sh.combat.target >= 0) { hide(); return; }
        if (now_ <= target_hide_until_) return;   // jbe
        target_hide_until_ = uint32_t(rnd() * 1000 / 0x7fff + 500);
        target_hidden_ = false;
        if (sh.hidden_target >= 0) {
            sh.combat.target = sh.hidden_target;
            sh.hidden_target = -1;
            if (sh.hidden_subtarget.type != 0) { sh.subtarget = sh.hidden_subtarget; sh.hidden_subtarget = {}; }
        } else {
            sh.hidden_subtarget = {};
        }
        return;
    }
    float eff = 0.f;   // 0x510930: destroyed or not online 0, space colour · 0.5
    if (!sh.power.res[size_t(sr)].destroyed && sh.power.res[size_t(sr)].online) {
        const double e = game::power_efficiency(sh.power, sr);
        if (e > 0.0) eff = float(e * 0.5);
    }
    const int r = rnd();
    if (!(double(r) * double(eff) * double(1.0f / 32767.0f) < 0.05) || sh.combat.target < 0) return;   // 0x5a7e18, 0x5a7e20
    hide();
    const int r2 = rnd();
    target_hidden_ = true;
    target_hide_until_ = uint32_t(r2 * 500 / 0x7fff) + now_ + 500u;
}

// 0x528b10 / 0x528c00 (NEXT/PREV in science and helm): selection in game::station_target_pick. Objects (0x4683d0): kind ≠ 0/5,
// in the sector (0x5370c0), flags +0x4c & 0xc = 0 (see cycle_target); they do not check subtargets, so asteroids from loadobject can be selected.
// The port only creates celestial bodies (sun, planets, moons) as objects here, target_list_order establishes the order.
// Belts (body kind 6) occur in no .SYS file of the game.
void Engine::station_cycle_target(int richtung) {
    if (player_ < 0) return;
    const std::string sys = ships_[size_t(player_)].system;
    if (const data::StarSystem* sy = system(sys))
        for (const auto& b : sy->bodies) {
            if (b.kind == data::BodyKind::Belt) continue;
            bool have = false;
            for (const auto& o : ships_) if (o.body_radius > 0 && o.system == sys && lower(o.name) == lower(b.name)) have = true;
            if (have) continue;
            ShipInst o;   // like planet_object
            o.name = b.name; o.system = sys; o.hidden = true; o.combat.alive = false;
            o.body_radius = std::max(1.0, body_model_radius(b));
            o.flight.pos = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2])};
            ships_.push_back(std::move(o));
        }
    auto& me = ships_[size_t(player_)];
    std::vector<game::TargetSlot> slots(ships_.size());
    for (size_t i = 0; i < ships_.size(); ++i) {
        const auto& c = ships_[i];
        slots[i].ship = c.camera || !c.def.id.empty();
        if (c.deleted || c.system != me.system) continue;
        slots[i].eligible = slots[i].ship ? !c.camera && int(i) != player_ && c.combat.alive && !c.hidden && !(c.cloak & 4) && !c.unscannable
                                          : true;
    }
    set_target(me, pick_target(game::station_target_pick, slots, me.combat.target, richtung));
}

// event handler of a ship, otherwise the general one (ship 0 when registering, key −1; 0x419640: "DAT_005f6fd0" as default)
template <class M> static auto handler_for(M& m, int id) { auto it = m.find(id); return it != m.end() ? it : m.find(-1); }

bool Engine::weapon_bank_online(const ShipInst& s, bool secondary, int bank) const {
    const int w = s.power.find(secondary ? s.def.secondary_name : s.def.primary_name);
    if (w < 0) return true;   // ship without a weapon resource on the grid
    const auto& ch = s.power.res[size_t(w)].children;
    const int r = ch.empty() ? w : (bank >= 0 && size_t(bank) < ch.size() ? ch[size_t(bank)] : -1);
    return r >= 0 && s.power.res[size_t(r)].online;
}

// readiness 0x4fd970 / 0x4fda50: resource of the bank through 0x4fd910 / 0x4fd940 (ship+0x33c / +0x340, child i; without children the
// weapon itself), flag 0x400 (severed, 0x4fd98d / 0x4fda6d) → not ready, before the power check (flag 2). The part pointer
// bank+0x34 (Bank::destroyed) is not read here.
bool bank_res_detached(const ShipInst& s, bool secondary, int bank) {
    const int w = s.power.find(secondary ? s.def.secondary_name : s.def.primary_name);
    if (w < 0) return false;
    const auto& ch = s.power.res[size_t(w)].children;
    const int r = ch.empty() ? w : (bank >= 0 && size_t(bank) < ch.size() ? ch[size_t(bank)] : -1);
    return r >= 0 && s.power.res[size_t(r)].detached;
}

double Engine::weapon_efficiency(const ShipInst& s, bool secondary, int bank) const {
    const int w = s.power.find(secondary ? s.def.secondary_name : s.def.primary_name);   // ship+0x340 / +0x33c (names ship+0x14c / +0x118, 0x517a3b)
    if (w < 0) return 1.0;
    const auto& ch = s.power.res[size_t(w)].children;
    const int r = ch.empty() ? w : (bank >= 0 && size_t(bank) < ch.size() ? ch[size_t(bank)] : -1);   // without subresources the weapon itself
    return r < 0 ? 1.0 : game::power_efficiency(s.power, r);
}

void Engine::hit_events(int victim, int /*attacker*/, int damage, OutcomeFlags h, bool dis) {
    auto& v = ships_[size_t(victim)];
    log_line("hit: " + v.name + " -" + std::to_string(damage) + (h.destroyed ? " (destroyed)" : "") + (h.newly_disabled ? " (disabled)" : "") + (dis ? " [disable]" : ""));
    if (h.newly_disabled && v.disabled_msg) msg_queue_.push_back({v.disabled_msg->speaker, v.disabled_msg->text, v.disabled_msg->voice});   // shipsetdisabledmsg
    if (h.newly_disabled) notify_disable(victim, true);
    // death message (ship+0x450) and death handler (hook 0x510260 → 0x4193d0) only run in 0x5260d0 (finish_ship)
}

void Engine::notify_disable(int ship, bool disabled) {
    if (ship < 0 || size_t(ship) >= ships_.size()) return;
    if (auto it = handler_for(disable_handlers_, ship); it != disable_handlers_.end() && it->second.s && it->second.proc >= 0)
        it->second.s->call_proc(uint32_t(it->second.proc), {Cell::integer(to_handle(ship)), Cell::integer(disabled ? 1 : 0)});
}

// 0x419450: arguments (handle of the victim, damage, weapon kind, handle of the attacker), all type 3 (number); called through 0x42f0c0 with 4 values.
// Callers: 0x51b740 before the zone hit (only through 0x51b8b0), 0x52ea13 after the area damage, 0x46f168 after the phaser shield hit.
void Engine::notify_damage(int victim, int damage, game::WeaponKind kind, int attacker) {
    if (damage_notices_) damage_notices_->push_back({victim, damage, int(kind), attacker});
    if (auto it = handler_for(damage_handlers_, victim); it != damage_handlers_.end() && it->second.s && it->second.proc >= 0)
        it->second.s->call_proc(uint32_t(it->second.proc), {Cell::integer(to_handle(victim)), Cell::integer(uint32_t(damage)),
                                                            Cell::integer(uint32_t(kind)), Cell::integer(to_handle(attacker))});
}

// area damage (0x52ebd0 → 0x52e530 → 0x52e840): all ships of the system without flags 0x400081 (port: alive, not hidden),
// except `exclude` (0x52ebd0 arg 9 = 10th arg of 0x52e530, unused there), with distance(ship, point) < ship radius + radius.
// `no_shield` = ship whose shield does not count (direct torpedo hit on the hull).
// shield path (0x52e5e8…): shield hull loaded, Shields online, ray from the point to the ship centre hits the hull with t < radius,
// segment of the face online → hit_area_shield; otherwise hull path with the full damage.
void Engine::area_damage(const std::string& sys, const game::Vec3& point, double radius, int damage, int eff_bonus, double weapon_eff, int attacker,
                         int no_shield, int exclude, game::WeaponKind kind, game::HitMode mode) {
    for (size_t k = 0; k < ships_.size(); ++k) {
        auto& v = ships_[k];
        if (int(k) == exclude || !v.combat.alive || v.deleted || v.hidden || v.system != sys || v.body_radius > 0) continue;
        area_damage_ship(int(k), point, radius, damage, eff_bonus, weapon_eff, attacker, no_shield, kind, mode);
    }
}

void Engine::area_damage_ship(int ki, const game::Vec3& point, double radius, int damage, int eff_bonus, double weapon_eff, int attacker,
                              int no_shield, game::WeaponKind kind, game::HitMode mode) {
    if (kind == game::WeaponKind::Photon && spared(ki, attacker)) return;
    {
        const size_t k = size_t(ki);
        auto& v = ships_[k];
        const float wx = float(v.flight.pos[0]) - float(point[0]), wy = float(v.flight.pos[1]) - float(point[1]), wz = float(v.flight.pos[2]) - float(point[2]);
        const float len = float(std::sqrt(double(wx) * wx + double(wy) * wy + double(wz) * wz));   // 0x57ae10
        if (!(double(len) < double(float(v.radius)) + double(float(radius)))) return;
        const auto& r = v.flight.rot;
        const double dx = -double(wx), dy = -double(wy), dz = -double(wz);   // point − ship centre
        const game::Vec3 lp{dx * r[0] + dy * r[3] + dz * r[6], dx * r[1] + dy * r[4] + dz * r[7], dx * r[2] + dy * r[5] + dz * r[8]};
        game::DamageOutcome out;
        out.off = [this, &v](int rr) { power_disengage(v, rr); };
        out.net = net_hit_mode(int(k));
        out.net_attacker = attacker;
        bool done = false;
        int pierce = -1;                                               // damage with which 0x52e840 ran (−1: not reached)
        const int sh = v.power.find("Shields");
        if (int(k) != no_shield && !v.shield_seg.empty() && sh >= 0 && v.power.res[size_t(sh)].online && len > 0.f) {
            // shield hull in ship space (0x5154f0: node with the matrix of the ship model); direction = normalised way to the centre
            const std::array<float, 3> o{float(lp[0]), float(lp[1]), float(lp[2])};
            const float ln = float(std::sqrt(lp[0] * lp[0] + lp[1] * lp[1] + lp[2] * lp[2]));
            const std::array<float, 3> d{-o[0] / ln, -o[1] / ln, -o[2] / ln};
            const game::RayHit rh = game::ray_hit_polys(v.shield_model, o, d);
            if (rh.poly >= 0 && float(rh.t) < float(radius)) {
                const int seg = v.shield_seg[size_t(rh.poly)];
                if (seg >= 0 && v.power.res[size_t(seg)].online) {
                    if (v.shield_flash) {   // 0x52e69c: before the damage, sound kind 2
                        game::shield_flash_add(*v.shield_flash, rh.poly);
                        play_explosion_sound(2, {float(v.flight.pos[0]), float(v.flight.pos[1]), float(v.flight.pos[2])}, v.system);
                    }
                    pierce = game::hit_area_shield(v.power, armor_of(v), v.model, v.zones, seg, float(rh.t), lp, radius, damage,
                                                   weapon_eff, eff_bonus, mode, kind, v.combat.disabled, out);
                    done = true;
                }
            }
        }
        if (!done) { game::hit_area_hull(v.power, armor_of(v), v.model, v.zones, lp, radius, damage, mode, kind, v.combat.disabled, out); pierce = damage; }
        if (pierce >= 0) v.combat.blowup_deferred = true;   // 0x52e934: ship+0x1cc |= 0x1000 before the zone loop; only the ship tick clears it
        const OutcomeFlags h = apply_outcome(int(k), out);
        if (h.destroyed) destroy_ship(int(k));   // 0x526020
        hit_events(int(k), attacker, damage, h, mode == game::HitMode::Disable);
        if (pierce >= 0) notify_damage(int(k), pierce, kind, attacker);   // 0x52ea13: after 0x52e840, with its damage
    }
}

Engine::OutcomeFlags Engine::apply_outcome(int victim, const game::DamageOutcome& out) {
    if (out.net == game::NetHit::Report) net_report_hits(victim, out);
    auto& v = ships_[size_t(victim)];
    sync_combat(v);
    for (const auto& m : out.msgs) res_event(v, lower(v.power.res[size_t(m.res)].name), m.kind);
    for (int r : out.repair) {   // 0x51db80: create a repair event (flag 4 = repairing, also at once for emergency power 0x4103a0 and science)
        if (r < 0 || size_t(r) >= v.power.res.size() || size_t(r) >= v.def.resources.size()) continue;
        const std::string ln = lower(v.power.res[size_t(r)].name);
        if (ln == "hull" || ln == "shields" || !res_repairable(v, v.def.resources[size_t(r)])) continue;
        auto& pr = v.power.res[size_t(r)];
        if (pr.detached || pr.health >= 1.f) continue;
        if (!pr.repairing) {
            pr.repairing = true;
            auto& st = v.res[ln];
            if (!st.repairing) { st.repairing = true; st.repair_last = double(now_); }
        }
    }
    for (int y : out.system_repair) {   // 0x51cef0: register the repair if repairable and not yet registered
        auto& sy = v.power.systems[size_t(y)];
        if (sy.repairable && !sy.repairing) { sy.repairing = true; sy.repair_start = double(now_); }
    }
    v.repair_rate *= out.repair_rate_factor;
    if (out.repair_rate_disabled) { v.repair_rate = 0.1; v.repair_disabled_applied = true; }
    OutcomeFlags h;
    for (size_t bi = 0; bi <= out.blowups.size(); ++bi) {   // 0x529560
        if (int(bi) == out.sensors_lost) step_target_loss(victim);   // damResSensors 0x51dff5 after the blowups before it (0x51d720)
        if (bi == out.blowups.size()) break;
        const int b = out.blowups[bi];
        auto& r = v.power.res[size_t(b)];
        if (v.combat.blowup_deferred) { r.dflags |= game::kResBlowupPending; continue; }   // 0x5295a3: in area damage only note it
        log_line("Resource " + r.name + " blowing up");   // 0x5cf45c
        if (game::blowup_hits_main_body(v.res_areas[size_t(b)], v.model)) {   // 0x5295ef → 0x529951: 0x526020, then the message
            h.destroyed = true;
            log_line("Found main body, blowing up ship");   // 0x5cf438
        } else if (net_may_blowup(victim, r.name)) {   // 0x5295f3 → 0x4645e0
            game::DamageOutcome det;   // 0x529601: sever the part (game::blowup_detach), report and apply consequences like a hit
            det.off = out.off;
            std::vector<int> walked;
            const auto removed = game::blowup_detach(b, v.power, v.res_areas, v.model, v.combat.disabled || out.ship_disabled, det, &walked);
            game::clear_bank_parts(v.combat, walked);
            blowup_parts(victim, removed);
            const OutcomeFlags d = apply_outcome(victim, det);
            h.destroyed = h.destroyed || d.destroyed;
            h.newly_disabled = h.newly_disabled || d.newly_disabled;
        }
    }
    if (out.ship_disabled && !v.combat.disabled) { v.combat.disabled = true; h.newly_disabled = true; }
    if (out.ship_destroyed) h.destroyed = true;
    return h;
}

void Engine::collision_hull_hit(int ship, int damage) {
    auto& v = ships_[size_t(ship)];
    if (!v.combat.alive) return;
    const int r = v.power.find("Hull Body");   // 0x512630(ship, 0x5ccd50), callback +0x68 (0x51d720) with mode 4
    if (r < 0) return;
    game::DamageOutcome out;
    out.off = [this, &v](int rr) { power_disengage(v, rr); };
    game::hit_resource(v.power, armor_of(v), r, damage, game::HitMode::Collision, v.combat.disabled, out);
    const OutcomeFlags h = apply_outcome(ship, out);
    if (h.newly_disabled) ship_disabled_events(ship);
    if (h.destroyed) destroy_ship(ship);   // not possible in mode 4 (DeathCondition disables), for completeness
}

void Engine::ship_disabled_events(int ship) {
    auto& v = ships_[size_t(ship)];
    log_line("Ship " + v.name + " is disabled");
    if (v.disabled_msg) msg_queue_.push_back({v.disabled_msg->speaker, v.disabled_msg->text, v.disabled_msg->voice});
    notify_disable(ship, true);
}

// 0x526020: not for the external camera (0x598a60 against "external camera"; never alive in the port) and not if the ship is already dying
// (flag 1); net game check 0x464510 returns 1 in single player. Flag 1, +0x1d8 = 1500, +0x1d4 = +0x1dc = 0. The port does not have the three objects
// +0x38c/+0x388/+0x384 (release 0x410850). Explosion, message and handler follow in the ship tick (finish_ship).
void Engine::destroy_ship(int v) {
    if (v < 0 || size_t(v) >= ships_.size() || !ships_[size_t(v)].combat.alive) return;
    if (!net_may_destroy(v)) return;   // 0x526049 → 0x464510: in a net game the computer of the ship decides
    ShipInst& sh = ships_[size_t(v)];
    sh.combat.alive = false; sh.combat.hull = 0;
    sh.combat.dying = true; sh.combat.dying_ms = 0; sh.combat.dying_fx_ms = 0;
}

// death hook 0x510260 (list 0x603b28): 0x526d50 → 0x5148e0 removes the ship from the hail list of every other ship (0x529400, type 1;
// the removal 0x5133c0 calls 0x5148e0 once more, 0x5133cb); 0x53d660 closes the view of the player ship ([0x5d0780] = 1, 0x53d640)
void Engine::death_hooks(int v) {
    for (size_t k = 0; k < ships_.size(); ++k)
        if (int(k) != v) { auto& l = ships_[k].hails; l.erase(std::remove(l.begin(), l.end(), v), l.end()); }
    if (v == player_) close_view();
}

// 0x5260d0 (from the ship tick 0x51f238/0x51f398 after the dying phase, with bit 0x8000 from 0x51ed73)
void Engine::finish_ship(int v) {
    if (!ships_[size_t(v)].combat.dying) return;
    // 0x526104–0x526132: view on the player ship open (bit 0x4000) → only the hooks (once), bit 0x8000, return
    if (v == player_ && player_view_open()) {
        if (!ships_[size_t(v)].combat.death_waiting) { ships_[size_t(v)].combat.death_waiting = true; death_hooks(v); }
        return;
    }
    // 0x526133 → 0x526960 before 0x2000000 (0x52614b) and the message; only for the player (0x510840 = [0x603ab8], 0x52696f).
    // After that player_ is the camera (same system, 0x536ff0), camera_index() can enlarge ships_: take the reference only here.
    if (v == player_) player_death_camera(v);
    ShipInst& sh = ships_[size_t(v)];
    sh.combat.dying = false;   // 0x5260f1: clear flag 1, then 0x2000000 (0x52614b)
    sh.combat.torn_down = true;
    sh.combat.death_waiting = false;   // 0x5268c3
    death_hooks(v);
    log_line("destroyed: " + sh.name);
    if (sh.death_msg) msg_queue_.push_back({sh.death_msg->speaker, sh.death_msg->text, sh.death_msg->voice});
    if (auto it = handler_for(death_handlers_, v); it != death_handlers_.end() && it->second.s && it->second.proc >= 0)
        it->second.s->call_proc(uint32_t(it->second.proc), {Cell::integer(to_handle(v))});
    // 0x5268ce–0x526946: with main generator (ship+0x330) and without a net game (0x463cd0) area damage 0x52ebd0 at the ship's place
    // (model +0xbc), damage = maximum output / 10 (IDIV), radius = maximum output · 1/15 (0x5a7ed4), Efficiency 2, effectiveness 1.0,
    // attacker = the ship, no shield exempt, the ship itself excluded, weapon kind 3, mode 0
    if (!sh.power.gens.empty() && !net_game_.active()) {
        const int pw = sh.power.gens[0].max;
        area_damage(sh.system, sh.flight.pos, double(float(pw) * float(1.0 / 15.0)), pw / 10, 2, 1.0, v, -1, v,
                    game::WeaponKind::Collision, game::HitMode::Normal);
    }
    release_hit_lights(v);   // 0x2000000 set → removal 0x5133c0 in the same ship tick (0x5228e6) → 0x412130
    if (rumble_ship_ == v) { cut_sound("rumble" + std::to_string(v)); rumble_ship_ = -1; }   // 0x5138e9–0x5138fc: release the sound slot +0x1c0
    // removal 0x5133c0 → hook 0x526c90 → 0x430020: handle entry zeroed, only after the death hook 0x52615b → 0x510260 (script death handler
    // 0x4193d0 still sees the ship, but validshiphandle already 0)
    ships_[size_t(v)].combat.handle_gone = true;
}

// 0x526960 (gdb 2026-11-29, M01 ramming death): uses [0x61a9f8] if present (0x4435a0 → 0x527dd0),
// otherwise new at the end of the list (0x5104e0 → 0x510800). Neither 0x526960 nor 0x5257b0/0x525680 end camerafollow (+0x408/+0x40c,
// 0x5228a0 → 0x51ed10 → 0x4c7d50 → 0x4aafc0 keeps running).
// position = player + (1, 1, 1) · radius +0x3b0 · 3.0 (0x57b1c0, [0x5a7db8], 0x57b210, 0x57ae70, float), rotation turned from the previous one
// 0x57d4a0 → 0x57d400(2, 1, 0, 1) towards the player. 0x5257b0 + 0x525680: the camera becomes player and view (full screen 640 × 480 without cockpit,
// 0x50a7c0 → 0x46fce0 radar view back), [0x603c9c] = 1 (0x526a7e), 0x43c020(1): [0x5c31f8] = 1, empty the key table (0x55b3f0).
// Not built: freeze the backup 0x40da40, pause 0x440cf0 (only encloses this call), listener position 0x5370c0, old player 0x524280.
void Engine::player_death_camera(int v) {
    const int c = camera_index();
    ShipInst& cam = ships_[size_t(c)];
    const ShipInst& me = ships_[size_t(v)];
    const float d = float(me.radius) * 3.0f;
    for (size_t k = 0; k < 3; ++k) cam.flight.pos[k] = double(float(me.flight.pos[k]) + d);
    cam.system = me.system;
    game::point_axes(cam.flight.rot, cam.flight.pos, me.flight.pos, 2, 1, 0, 1);
    player_ = c;
    view_open_ = true;
    prox_.stage = 0;
    radar_facing_ = 3;
    death_state_ = 1;
    lock_keys(false);
}

std::array<uint8_t, 3> Engine::beam_color(const std::string& name, bool disabling) const {
    // disable mode (+0x137 & 8, 0x46f883): colour +0x141, default of the constructor RGB555 (8, 8, 31) (0x510546 ← [0x62d7ef],
    // table 0x62b6d0); no .SHP sets a disable colour of its own
    if (disabling) return {uint8_t(8 * 255 / 31), uint8_t(8 * 255 / 31), 255};
    const std::string n = lower(name);
    if (n == "red") return {255, 0, 0};
    if (n == "blue") return {0, 0, 255};
    if (n == "green") return {0, 255, 0};
    // without PhaserColor/PhotonColor or with an unreadable value (0x51a040 only reports, 0x51a158) the default of the constructor stays
    // +0x140/+0x180 = RGB555 (30, 24, 6) (0x510524–0x510534 ← [0x6331d6], table 0x62b6d0)
    const std::array<uint8_t, 3> fallback{uint8_t(30 * 255 / 31), uint8_t(24 * 255 / 31), uint8_t(6 * 255 / 31)};
    if (n.empty()) return fallback;
    float c[3] = {0, 1, 0};
    if (std::sscanf(n.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) == 3)
        return {uint8_t(std::clamp(c[0], 0.f, 1.f) * 255), uint8_t(std::clamp(c[1], 0.f, 1.f) * 255), uint8_t(std::clamp(c[2], 0.f, 1.f) * 255)};
    return fallback;
}

void Engine::combat_music_fired(int a) {
    if (player_ < 0 || size_t(a) >= ships_.size()) return;
    const int t = ships_[size_t(a)].combat.target;
    int who = -1;
    if (a == player_) who = t;                                // the player fires: its target joins the fight
    else if (t == player_) who = a;                           // someone is aiming at the player
    if (who < 0 || size_t(who) >= ships_.size() || who == player_ || ships_[size_t(who)].friendly) return;   // 0x525a00
    combat_music_.fired(who, now_, music_);
}

// health of a ship for the battle music (0x525d50): mean of the resources with feature 0x200 = "DeathCondition" of the .SHP
// (for 68 of 70 ships "Hull Body", otherwise Hull Head/Saucer/Neck; without a statement the resource "Hull", 0x51a871 / 0x517b7f) → hull, no shields
double Engine::ship_health(int ship) const {
    if (ship < 0 || size_t(ship) >= ships_.size()) return 0;
    return ships_[size_t(ship)].combat.hull;
}

// use handler (setusehandler, resource +0x58/+0x60; call 0x51c407): one argument (target), if it returns the number 0 the use does not happen
bool Engine::use_allowed(const std::string& resource, int target, int ship) {
    const auto it = use_handlers_.find(std::to_string(ship < 0 ? player_ : ship) + ":" + resource);
    if (it == use_handlers_.end() || !it->second.s || it->second.proc < 0) return true;
    const Cell r = it->second.s->call_proc(uint32_t(it->second.proc), {Cell::integer(to_handle(target))});
    return !((r.t & 0xF7FF) == script::T_INT && r.v == 0);
}

// 0x4e0ea0 (ECX = target, EDX = own): pulling power; writes impulse +0x30/+0x34 of the target (so in the original)
double tractor_pull_now(ShipList& ships, int target, int own, int player) {
    ShipInst& t = ships[size_t(target)];
    const ShipInst& o = ships[size_t(own)];
    const int beam = o.power.find("Tractor Beam");
    if (beam < 0) return 1.0;
    const double r_t = double(float(t.radius)), r_o = double(float(o.radius));   // +0x3b0
    // 0x4e0ea0: without impulse (+0x344) or impulse not online (flag 2) → 1.0
    double pull = 1.0;
    if (const int imp = t.power.find("Impulse"); imp >= 0 && t.power.res[size_t(imp)].online) {
        // target+0x40c & 2 (steered) → 0x52ae10, otherwise 0x4e0e10(desired v z +0x2e4). The port does not keep +0x40c; steered here means: not a
        // player ship and a command plan, follow or stop is running (the commands set +0x40c = 3, "off" and TurnShipAIOff clear it).
        const bool steered = target != player && ((!t.ai_action.empty() && t.ai_action != "off") || t.ai_follow.on || t.ai_stop.on);
        auto& ir = t.power.res[size_t(imp)];
        const int p_t = steered ? game::impulse_cap(t.power, imp)
                                : game::impulse_need(t.power, imp, double(float(t.def.max_velocity * game::kShpVelScale)), double(t.flight.target_vel[2]));
        ir.alloc = p_t;   // 0x4e0f29: target impulse +0x30 = +0x34 = P (side effect of the check, so in the original)
        ir.need = p_t;    // 0x4e0f3e
        const auto& br = o.power.res[size_t(beam)];
        pull = game::tractor_pull(r_t, r_o, p_t, ir.health, br.alloc, br.health);
    }
    return pull;
}

bool tractor_check(ShipList& ships, int target, int own, int player, const std::function<void(const std::string&)>& log, int& reason) {
    ShipInst& t = ships[size_t(target)];
    const ShipInst& o = ships[size_t(own)];
    const int beam = o.power.find("Tractor Beam");   // own+0x360 (0x517ad8, name 0x5c58b8)
    if (beam < 0) { reason = game::kTractorNoBeam; return false; }   // 0x4e1051
    // 0x4e03e0: reference frame; 0x4f3940 = 1 only if both are in the sequence and the target comes first
    const bool target_first = processed_before(ships, target, own);
    const game::TractorFrame fr = game::tractor_frame(o.flight, target_first, 1.0 / game::kTicksPerSecond);   // dt 0x4a9b60
    if (game::tractor_factor(t.flight.pos, fr.rot, fr.pos, double(float(o.radius))) < game::kTractorMinFactor) {   // 0x4e08b2, 0x4e10b3
        reason = game::kTractorFar;
        log(t.name + " too far to be tractored by " + o.name);   // 0x5ccac0
        return false;
    }
    const double r_t = double(float(t.radius)), r_o = double(float(o.radius));   // +0x3b0
    if (game::tractor_mass_ratio(r_t, r_o) > game::kTractorMassRatio) {
        reason = game::kTractorMassive;
        log(t.name + " too massive to be tractored by " + o.name + " (mass ratio too big)");   // 0x5cca84
        return false;
    }
    const double pull = tractor_pull_now(ships, target, own, player);
    if (pull < game::kTractorMinFactor) {   // 0x4e1141
        if (float(t.flight.vel[2]) < game::kTractorFastSpeed) {   // target node+0xb8
            reason = game::kTractorMassive;
            log("(!) " + t.name + " too massive to be tractored by " + o.name + " (too little power)");   // 0x5cca44
        } else {
            reason = game::kTractorFast;
            log("(!) " + t.name + " too fast to be tractored by " + o.name);   // 0x5cca1c
        }
        return false;
    }
    // 0x4e119d–0x4e12c2: path preview of the target (controller 0x482750 → pointer/count 0x4a9be0 = +0x138/+0x144, in the port ShipInst::path)
    if (!game::tractor_path_ok(t.path, fr, r_o, 1.0 / game::kTicksPerSecond)) {
        reason = game::kTractorFast;   // 0x4e1304
        log("(*) " + t.name + " too fast to be tractored by " + o.name);   // 0x5cc9f4
        return false;
    }
    reason = 0;   // 0x4e12cf
    return true;
}

bool processed_before(const ShipList& ships, int a, int b) {
    const int pb = process_order(ships, b);
    return pb < int(ships.size()) && process_order(ships, a) < pb;   // 0x4f3971–0x4f3996: end of the sequence without b → 0
}

// 0x4f3940: place in the processing sequence – per list entry its tractor target (+0x4b8), otherwise itself if not towed (+0x4bc)
int process_order(const ShipList& ships, int k) {
    for (size_t j = 0; j < ships.size(); ++j) {
        const auto& c = ships[j];
        const int e = c.combat.tractor_target >= 0 ? c.combat.tractor_target : (c.combat.tractored_by < 0 ? int(j) : -1);
        if (e == k) return int(j);
    }
    return int(ships.size());
}

bool Engine::player_shot_blind(const ShipInst& me, int t, int max_stage) const {
    if (t < 0) return true;
    const ShipInst& z = ships_[size_t(t)];
    return (z.cloak & 4) || game::range_stage(game::surface_gap_sq(me.flight.pos, z.flight.pos, me.radius, z.radius)) > max_stage;
}

game::Lead Engine::aim_lead_for_bank(const ShipInst& sh, int bank_idx, const ShipInst& tg, bool photon, const game::Vec3* aim_at) const {
    const game::Vec3& point = aim_at ? *aim_at : tg.flight.pos;
    int a = -1, t = -1;
    for (size_t i = 0; i < ships_.size(); ++i) {
        if (&ships_[i] == &sh) a = int(i);
        if (&ships_[i] == &tg) t = int(i);
    }
    const bool before = a >= 0 && t >= 0 && processed_before(ships_, a, t);
    const auto& bank = (photon ? sh.combat.photon_banks : sh.combat.phaser_banks)[size_t(bank_idx)];
    const game::Vec3 bank_pos = game::bank_world_start(sh.flight, bank);
    const game::MotionEstimate m = game::estimate_motion(tg.flight.pos, tg.flight.rot, tg.flight.vel, tg.hist_pos[0], tg.hist_pos[1],
                                                         tg.hist_rot[0], 50, 50);
    if (!photon) {
        const auto pv = sh.def.other.find("primaryvelocity");
        const double speed = (pv != sh.def.other.end() ? std::atof(pv->second.c_str()) : 400.0) * 20.0;
        return game::phaser_lead(bank_pos, point, tg.flight.pos, tg.flight.rot, m.vel, m.acc, m.ang,
                                 ai_max_speed(tg), 1.0 / game::kTicksPerSecond, before, speed);
    }
    double sv = 200.0;
    if (auto it = sh.def.other.find("secondaryvelocity"); it != sh.def.other.end()) sv = std::atof(it->second.c_str());
    if (sv < 1.0) sv = 200.0;
    double sa = game::kSecondaryAccelerationDefault;
    if (auto it = sh.def.other.find("secondaryacceleration"); it != sh.def.other.end()) sa = std::atof(it->second.c_str());
    return game::torpedo_lead(bank_pos, point, tg.flight.pos, tg.flight.rot, m.vel,
                              1.0 / game::kTicksPerSecond, before, game::mat_vec(sh.flight.rot, sh.flight.vel),
                              double(float(sv * 20.0)), double(float(sa * 400.0)));
}

std::optional<game::Vec3> Engine::weapon_lead_point(const ShipInst& sh, const ShipInst& tg, bool photon) const {
    const auto& banks = photon ? sh.combat.photon_banks : sh.combat.phaser_banks;
    std::vector<bool> online(banks.size());
    for (size_t k = 0; k < online.size(); ++k) online[k] = weapon_bank_online(sh, photon, int(k)) && !bank_res_detached(sh, photon, int(k));
    const int bi = game::first_ready_bank(banks, double(now_), true, online);
    if (bi < 0) return std::nullopt;
    return aim_lead_for_bank(sh, bi, tg, photon).point;
}

namespace { constexpr double kAnyCharge = 1e299; }   // loading time does not count, only "never loads" (1e300)

int Engine::aim_mode_locked(int a, bool photon, const std::vector<bool>& online) const {
    const ShipInst& me = ships_[size_t(a)];
    const ShipInst& tg = ships_[size_t(me.combat.target)];
    const auto& banks = photon ? me.combat.photon_banks : me.combat.phaser_banks;
    int bi = game::first_ready_bank(banks, double(now_), true, online);
    if (bi < 0) bi = game::first_ready_bank(banks, kAnyCharge, true, online);
    if (bi < 0) return 0;
    const auto& bank = banks[size_t(bi)];
    const auto& f = me.flight;
    const game::Vec3 start = game::bank_world_start(f, bank);
    const game::Lead l = aim_lead_for_bank(me, bi, tg, photon);
    const game::Vec3 d = game::aim_mode_dir(start, game::bank_world_dir(f, bank), bank.arc, object_node_pos(me), {f.rot[2], f.rot[5], f.rot[8]}, l.reach);
    // ray as in beam_hit_ship, against the target where the shot would meet it; starting point without the drift of a torpedo
    const double way = std::hypot(l.point[0] - start[0], l.point[1] - start[1], l.point[2] - start[2]);
    const auto& r = tg.flight.rot;
    std::array<float, 3> o{}, dir{};
    for (size_t k = 0; k < 3; ++k)
        for (size_t c = 0; c < 3; ++c) { o[k] -= float(l.dir[c] * way * r[3 * c + k]); dir[k] += float(d[c] * r[3 * c + k]); }
    const int shields = tg.power.find("Shields");
    const bool on_shield = !tg.shield_model.polys.empty() && shields >= 0 && tg.power.res[size_t(shields)].online;
    return game::ray_hit_polys(on_shield ? tg.shield_model : tg.model, o, dir).poly >= 0 ? 1 : 0;
}

int Engine::weapon_locked(int a, bool photon) const {
    if (a < 0 || size_t(a) >= ships_.size()) return 0;
    const ShipInst& me = ships_[size_t(a)];
    const int t = me.combat.target;
    if (!me.combat.alive || me.combat.disabled || !(me.cloak & 0x10) || t < 0 || t == a || size_t(t) >= ships_.size()) return 0;
    const ShipInst& tg = ships_[size_t(t)];
    if (!tg.combat.alive || tg.system != me.system || (photon && me.combat.torpedoes <= 0) || player_shot_blind(me, t, photon ? 2 : 3)) return 0;
    const auto& banks = photon ? me.combat.photon_banks : me.combat.phaser_banks;
    std::vector<bool> online(banks.size());
    for (size_t k = 0; k < online.size(); ++k) online[k] = !banks[k].destroyed && weapon_bank_online(me, photon, int(k)) && !bank_res_detached(me, photon, int(k));
    if (a == player_ && (photon ? me.combat.aim_photon : me.combat.aim_phaser)) return aim_mode_locked(a, photon, online);
    const bool fore = radar_facing_ != 1;
    // as long as one bank is loaded, the next shot comes from the loaded ones, blind if none of them covers the target; otherwise all count
    const double when = game::first_ready_bank(banks, double(now_), fore, online) >= 0 ? double(now_) : kAnyCharge;
    const std::vector<game::Vec3> pts = subtarget_points(a, t);
    const game::BankAim ba = game::pick_bank_centered(banks, me.flight, pts, when, fore, online);
    const game::Vec3 at = ba.bank >= 0 ? pts[size_t(ba.point)] : attack_point_world(t, me.flight.pos);
    const int bi = ba.bank >= 0 ? ba.bank : game::pick_bank(banks, me.flight, at, when, fore, online);
    if (!photon && a == player_ && std::find(online.begin(), online.end(), true) != online.end() && side_mount(a, at, fore)) return ba.bank >= 0 ? 2 : 1;
    if (bi < 0) return 0;
    const auto& bank = banks[size_t(bi)];
    const game::Vec3 l = aim_lead_for_bank(me, bi, tg, photon, &at).dir, d = game::bank_world_dir(me.flight, bank);
    if (d[0] * l[0] + d[1] * l[1] + d[2] * l[2] < std::cos(bank.arc)) return 0;
    return ba.bank >= 0 ? 2 : 1;
}

std::optional<game::Bank> Engine::side_mount(int a, const game::Vec3& at, bool fore) const {
    if (phaser_mounts_.empty() || a != player_ || net_game_.active()) return std::nullopt;
    const ShipInst& me = ships_[size_t(a)];
    const auto set = phaser_mounts_.find(lower(me.def.id));
    if (set == phaser_mounts_.end() || me.model.points.empty()) return std::nullopt;
    const auto& r = me.flight.rot;
    auto local = [&](const game::Vec3& p) {   // world direction into ship space, normalised
        game::Vec3 l{p[0] * r[0] + p[1] * r[3] + p[2] * r[6], p[0] * r[1] + p[1] * r[4] + p[2] * r[7], p[0] * r[2] + p[1] * r[5] + p[2] * r[8]};
        const double n = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        if (n > 0) for (auto& c : l) c /= n;
        return l;
    };
    const auto& p = me.flight.pos;
    const int i = game::pick_mount(set->second, local({at[0] - p[0], at[1] - p[1], at[2] - p[2]}), fore ? mount_limit_ : 30.0, fore, mount_turn_);
    if (i < 0) return std::nullopt;
    // size (longest side) and centre of the hull as with the original model, that is also how the remaster draws it
    game::Vec3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30}, len{}, own{};
    for (const auto& q : me.model.points) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], double(q[k])); hi[k] = std::max(hi[k], double(q[k])); }
    for (size_t k = 0; k < 3; ++k) { len[k] = hi[k] - lo[k]; own[k] = set->second.hi[k] - set->second.lo[k]; }
    const double k = std::max({len[0], len[1], len[2]}) / std::max({own[0], own[1], own[2], 1e-6});
    game::Bank b;
    for (size_t c = 0; c < 3; ++c) b.start[c] = (lo[c] + hi[c]) / 2 + k * (set->second.mounts[size_t(i)].pos[c] - (set->second.lo[c] + set->second.hi[c]) / 2);
    const game::Vec3 s = game::bank_world_start(me.flight, b);
    b.dir = local({at[0] - s[0], at[1] - s[1], at[2] - s[2]});
    b.arc = 0.52359877559829887;   // 30° leeway for the lead
    b.fore = fore;
    return b;
}

void Engine::fire_phasers(int a, const game::Vec3* aim_at) {
    auto& me = ships_[size_t(a)];
    if (!me.combat.alive || me.combat.disabled) return;
    // AI shot 0x4f39b0/0x4f5850 starts with ship+0x1cc & 0x10 (fully decloaked); otherwise controller+0x12c |= 1, return 0 (0x4f39e2, 0x4f587c).
    // Port: all AI paths except blindlyshoot (direct) go through here, the player does not (keys through usePhasers/usePhotons).
    if (a != player_ && !weapon_override().direct && !(me.cloak & 0x10)) {
        if (auto it = plan_agents_.find(a); it != plan_agents_.end() && it->second) it->second->flags |= game::agent_flag::kShotWhileCloaked;
        return;
    }
    const int t = me.combat.target;
    const bool has_t = t >= 0 && size_t(t) < ships_.size() && ships_[size_t(t)].combat.alive && ships_[size_t(t)].system == me.system;
    const auto& f = me.flight;
    // aim point: in targeting mode along the view direction (crosshair), otherwise the target; without a target straight ahead
    const game::Vec3 ahead{f.pos[0] + f.rot[2] * game::kPhaserRange, f.pos[1] + f.rot[5] * game::kPhaserRange, f.pos[2] + f.rot[8] * game::kPhaserRange};
    const bool aim = me.combat.aim_phaser;
    const WeaponOverride wo = weapon_override();
    const bool fore = !((a == player_ && radar_facing_ == 1) || wo.rear);   // mask 9 (rear) if the radar view direction is 1
    std::vector<bool> online(me.combat.phaser_banks.size());   // bank off: drops out of the choice (0x4fd9e0/0x4fdac0, effect 0x46f52e / 0x52dd94)
    for (size_t k = 0; k < online.size(); ++k) online[k] = weapon_bank_online(me, false, int(k)) && !bank_res_detached(me, false, int(k));
    // player shot 0x502490: without a ship target (ship+0x438), with a fully cloaked target (+0x1cc & 4, 0x5025c5) or distance level > 3
    // (0x5103f0(…, 0x20), 0x5025e3) → 0x501740: first ready bank of the mask, fire along the bank direction (0x525940, bit 1)
    bool blind = a == player_ && !aim && !wo.point && wo.bank < 0 && player_shot_blind(me, has_t ? t : -1, 3);
    // targeting mode 0x501920: bank through 0x4f0800 = first ready forward bank (0x4f05b0, 0x4fd970), independent of the radar view direction
    const bool aim_mode = a == player_ && aim && !wo.point && wo.bank < 0;
    // player shot at a ship (0x502871): subtarget path 0x5014d0 → 0x4f39b0 with the bank whose arc hits a subtarget point most
    // centrally; otherwise attack point 0x4fe810/0x4faec0 → 0x4f2860 with bank −1 (bank choice by the point). Line of sight off
    // (argument +0x28 = 0, 0x50288c, 0x502819 → 0x4f2a61); return 0 → blind fire 0x501740 (0x5028d1, 0x50290a).
    const bool player_ship = a == player_ && has_t && !aim && !blind && !wo.point && wo.bank < 0;
    game::Vec3 player_pt{};
    int player_bank = -1;
    if (player_ship) {
        const std::vector<game::Vec3> pts = subtarget_points(a, t);
        const game::BankAim ba = game::pick_bank_centered(me.combat.phaser_banks, f, pts, double(now_), fore, online);
        if (ba.bank >= 0) { player_pt = pts[size_t(ba.point)]; player_bank = ba.bank; }
        else player_pt = attack_point_world(t, f.pos);
        aim_at = &player_pt;
    }
    const game::Vec3 aimpt = wo.point ? *wo.point : (has_t && !aim) ? (aim_at ? *aim_at : ships_[size_t(t)].flight.pos) : ahead;
    int bi = wo.bank >= 0 ? wo.bank : player_bank >= 0 ? player_bank
           : (blind || aim_mode) ? game::first_ready_bank(me.combat.phaser_banks, double(now_), fore || aim_mode, online)
                                 : game::pick_bank(me.combat.phaser_banks, f, aimpt, double(now_), fore, online);
    std::optional<game::Bank> mount;   // port addition set_phaser_mounts
    if (player_ship && (mount = side_mount(a, aimpt, fore))) {
        bi = game::first_ready_bank(me.combat.phaser_banks, double(now_), fore, online);
        if (bi < 0) bi = game::first_ready_bank(me.combat.phaser_banks, double(now_), !fore, online);
        if (bi < 0) mount.reset();
    }
    auto go_blind = [&] { blind = true; mount.reset(); bi = game::first_ready_bank(me.combat.phaser_banks, double(now_), fore, online); };
    if (bi < 0 && player_ship) go_blind();
    if (bi < 0) { if (a == player_) log_line("phasers: no ready bank with the target in its arc"); return; }
    if (double(now_) <= me.combat.phaser_lock_until) return;   // lock 0x1000000 after the last shot (0x51c270)
    // launch setters 0x525e40/0x525f10 call the use function for every ship, also the AI (0x4f530c/0x4f532d) → script handler with target
    if ((a == player_ && !res_usable(me, "phasers")) || !use_allowed("phasers", has_t ? t : -1, a)) return;
    // PrimaryVelocity (+0x13c, default 400 from 0x61a9fc) · 20 (loader 0x51b0b0); decay time 8400000 / (v · 20) ms (0x5105b3)
    const auto pv = me.def.other.find("primaryvelocity");
    const double speed = (pv != me.def.other.end() ? std::atof(pv->second.c_str()) : 400.0) * 20.0;
    // AI (RShootAtEnemies 0x4ffa30 → 0x4f2860 → 0x4f39b0): lead onto the aim point, then arc of the bank against the lead direction
    // (0x4f4e2d: bank direction · dir < cos(arc) → no shot), scatter 0x4f5281 with the accuracy 0x4f5760 = effectiveness Sensors
    // (ship+0x34c, 0x510930): without Sensors, off or not online 0, ≤ 0 → 0, with space colour (0x52d100) · 0.5 ([0x5a79f0]).
    // Direction as float to the shot (0x4f52d3).
    // Object shot 0x4f5850 (wo.object, RShootPhaser1xAtObject): lead game::object_lead, then line of sight 0x4fc200 with target 0
    // (0x4f691c: the object itself is not exempt), arc (0x4f6bc8, banks +0x128) and scatter 0x4f6ce5 as below.
    std::optional<game::Vec3> lead_dir;
    if (aim_mode) {
        // 0x4f7020 (EDX = 0): without a target radius 7000; ship target (kind 1) lead loop as 0x4f39b0 onto the target position itself,
        // radius = range +0x13c · t of the last step (0x4f8168). Sphere intersection and arc 0x501920, direction as float to 0x525e40.
        const auto& bank = me.combat.phaser_banks[size_t(bi)];
        const double r = has_t ? aim_lead_for_bank(me, bi, ships_[size_t(t)], false).reach : 7000.0;
        game::Vec3 d = game::aim_mode_dir(game::bank_world_start(f, bank), game::bank_world_dir(f, bank), bank.arc, object_node_pos(me),
                                          {f.rot[2], f.rot[5], f.rot[8]}, r);
        for (auto& c : d) c = double(float(c));
        lead_dir = d;
    }
    const bool obj = wo.object >= 0 && size_t(wo.object) < ships_.size() && a != player_;
    if (player_ship && !(me.cloak & 0x10)) go_blind();   // cloak lock 0x4f39b0 → 0 → 0x501740
    if (bi < 0) return;
    if ((aim_at && has_t && !aim && !blind) || obj) {
        const int tt = obj ? wo.object : t;
        const ShipInst& tg = ships_[size_t(tt)];
        const game::Bank bank = mount ? *mount : me.combat.phaser_banks[size_t(bi)];
        game::Lead l;
        if (obj) {
            l = game::object_lead(game::bank_world_start(f, bank), object_node_pos(tg), tg.flight.rot, tg.flight.vel, kObjectCenter,
                                  1.0 / game::kTicksPerSecond, false, game::mat_vec(f.rot, f.vel), double(float(speed)), 0, 0);
        } else {
            const game::MotionEstimate m = game::estimate_motion(tg.flight.pos, tg.flight.rot, tg.flight.vel, tg.hist_pos[0], tg.hist_pos[1],
                                                                 tg.hist_rot[0], 50, 50);   // 0x4f0bb0, frame times in the fixed tick
            l = game::phaser_lead(game::bank_world_start(f, bank), *aim_at, tg.flight.pos, tg.flight.rot, m.vel, m.acc, m.ang,
                                  ai_max_speed(tg), 1.0 / game::kTicksPerSecond, processed_before(ships_, a, t), speed);
        }
        const game::Vec3 bd = game::bank_world_dir(f, bank);
        if (bd[0] * l.dir[0] + bd[1] * l.dir[1] + bd[2] * l.dir[2] < std::cos(bank.arc)) {   // 0x4f5028–0x4f5053 (banks +0x128)
            if (!player_ship) return;
            go_blind();
            if (bi < 0) return;
        } else {
            // line of sight 0x4fc200 (RShootAtEnemies 0x4ffb21 passes argument +0x28 = 1): all ships except shooter, target, fully cloaked
            // (+0x1cc & 4) and "external camera"; if one blocks (0x4fb1d0), no shot is fired (0x4f518c).
            const game::Vec3 bank_pos = game::bank_world_start(f, bank);
            const double dt = 1.0 / game::kTicksPerSecond;
            for (size_t j = 0; !player_ship && j < ships_.size(); ++j) {
                const ShipInst& o = ships_[j];
                if (int(j) == a || (!obj && int(j) == t) || o.deleted || (o.cloak & 4) || o.name == "external camera") continue;
                const game::Vec3 op{double(float(o.flight.pos[0])), double(float(o.flight.pos[1])), double(float(o.flight.pos[2]))};   // node +0xbc (float)
                if (game::phaser_path_blocked(bank_pos, l.dir, float(speed), dt, l.t, op, float(o.radius), o.path.pos.data(), game::kPathSteps,
                                              processed_before(ships_, a, int(j))))
                    return;
            }
            double acc = 0.0;
            if (const int r = me.power.find("sensors"); r >= 0 && !me.power.res[size_t(r)].destroyed && me.power.res[size_t(r)].online) {
                const double e = game::power_efficiency(me.power, r);
                if (e > 0.0) acc = space_switch_ ? e * 0.5 : e;
            }
            game::Vec3 d = l.dir;
            game::ai_scatter(d, acc, ai_rng_);
            for (auto& c : d) c = double(float(c));
            lead_dir = d;
        }
    }
    // bank without part (+0x34 = 0): 0x46f4f0 returns at 0x46f51c before loading time (0x46f577) and beam; the fire loop 0x51f12f
    // nevertheless clears the request and sets the lock 0x1000000.
    if (me.combat.phaser_banks[size_t(bi)].destroyed) { me.combat.phaser_lock_until = double(now_) + game::kWeaponLockMs; return; }
    me.combat.phaser_lock_until = double(now_) + game::kWeaponLockMs;
    // 0x46f830: direction to the aim point (target or view direction in targeting mode), otherwise the bank direction (blind fire 0x525940)
    std::optional<game::Vec3> dir = lead_dir;
    if (!dir && !blind && (has_t || aim || wo.point)) {
        const game::Vec3 s = game::bank_world_start(f, me.combat.phaser_banks[size_t(bi)]);
        const game::Vec3 v{aimpt[0] - s[0], aimpt[1] - s[1], aimpt[2] - s[2]};
        const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-6) dir = game::Vec3{v[0] / l, v[1] / l, v[2] / l};
    }
    spawn_phaser(a, bi, dir, mount ? &*mount : nullptr);
    if (mount) ++mount_turn_;
    net_fired(a, false, bi, dir);   // 0x525940 → 0x464310 (0x0d) or 0x525e40 → 0x4644e0 (0x0f)
    log_line("phasers fired");
    combat_music_fired(a);
}

// create a beam (0x46f4f0 along the bank, 0x46f560 in direction dir): loading time of the bank, beam, sound. Also for shots from the net
// (0x461b70 → 0x46fb30, 0x461bb0 → 0x46fb10).
void Engine::spawn_phaser(int a, int bi, const std::optional<game::Vec3>& dir, const game::Bank* mount) {
    auto& me = ships_[size_t(a)];
    const auto& f = me.flight;
    const auto pv = me.def.other.find("primaryvelocity");
    const double speed = (pv != me.def.other.end() ? std::atof(pv->second.c_str()) : 400.0) * 20.0;
    const double reload = game::weapon_reload_ms(me.def, false);   // flag 0x10 until it expires (0x51bc60)
    me.combat.phaser_banks[size_t(bi)].ready_ms = reload < 0 ? 1e300 : double(now_) + reload;
    if (beams_.size() >= 17) beams_.erase(beams_.begin());   // pool of 17 beams
    {
        Beam b;
        b.owner = a; b.bank = bi; b.system = me.system;
        b.color = beam_color(me.def.phaser_color, me.combat.disable_mode);
        const game::Bank& from = mount ? *mount : me.combat.phaser_banks[size_t(bi)];
        b.start = game::bank_world_start(f, from);
        b.dir = dir ? *dir : game::bank_world_dir(f, from);
        b.speed = speed;
        b.life = b.speed > 0 ? 8400000.0 / b.speed : 0.0;
        b.tip = {b.start[0] + b.dir[0] * b.len, b.start[1] + b.dir[1] * b.len, b.start[2] + b.dir[2] * b.len};   // 0x46f97d
        b.prev = b.start;                                                                                       // 0x46f98c
        b.eff = weapon_efficiency(me, false, bi);
        b.light_serial = ++light_serial_;
        const auto& r = f.rot;
        if (shots_.size() >= 32) shots_.erase(shots_.begin());
        shots_.push_back({b.light_serial, a, -1, b.system, {float(from.start[0]), float(from.start[1]), float(from.start[2])},
                          {float(b.dir[0] * r[0] + b.dir[1] * r[3] + b.dir[2] * r[6]), float(b.dir[0] * r[1] + b.dir[1] * r[4] + b.dir[2] * r[7]), float(b.dir[0] * r[2] + b.dir[1] * r[5] + b.dir[2] * r[8])},
                          {}, b.tip, double(now_), -1, b.color});
        beams_.push_back(std::move(b));
    }
    if (player_ >= 0 && me.system == ships_[size_t(player_)].system) {
        auto sn = me.def.other.find("phasersound");
        if (play_sound(sn != me.def.other.end() ? sn->second : "phaser", a == player_ ? 1.f : 0.6f)) sound_queue_.back().ship = a;
    }
}

// 0x46ea80: remove expired (age ≥ life time) or hitting (flag 2) beams; otherwise from the second frame on
// remember the previous tip (+0x18) and move start and tip by velocity · dt · 0.001 ([0x5a6448]), then age += dt.
// After that 0x445460 → 0x525fd0 → 0x46f1f0 per ship: hit test of all beams (frame sequence 0x444f4b → 0x444f50).
void Engine::step_beams(double dt_ms) {
    beams_.erase(std::remove_if(beams_.begin(), beams_.end(), [](const Beam& b) { return b.age >= b.life || b.hit; }), beams_.end());
    for (auto& b : beams_) {
        if (b.age > 0) b.start_light = false;   // 0x46eac1–0x46ead8: 0x5828a0(beam+0x28)
        if (b.age > 0) {
            b.prev = b.tip;
            const double k = b.speed * dt_ms * 0.001;
            for (int i = 0; i < 3; ++i) { b.start[size_t(i)] += b.dir[size_t(i)] * k; b.tip[size_t(i)] += b.dir[size_t(i)] * k; }
        }
        b.age += dt_ms;
    }
    for (size_t k = 0; k < ships_.size(); ++k) {
        const ShipInst& v = ships_[k];
        if (!v.combat.alive) continue;
        const std::array<float, 3> c{float(v.flight.pos[0]), float(v.flight.pos[1]), float(v.flight.pos[2])};
        // 0x46f20a: node chosen once per ship (shield hull with "Shields" on, otherwise model). 0x46f267 switches it to the model for a
        // beam with beam+0x30 = ship and does not reset it: all further beams of this ship then
        // check only the model as well.
        bool model_only = false;
        for (auto& b : beams_) {
            if (b.hit || b.system != v.system) continue;           // 0x46f247, 0x46f253 (System)
            if (b.passed == int(k)) model_only = true;              // 0x46f260
            if (b.owner == int(k)) continue;                        // 0x46f26d (shooter)
            const std::array<float, 3> d{float(b.dir[0]), float(b.dir[1]), float(b.dir[2])};
            const std::array<float, 3> s0{float(b.start[0]), float(b.start[1]), float(b.start[2])};
            // 0x46f278: segment start + direction · length against the sphere with the ship radius (+0x3b0)
            if (game::segment_touches_sphere(s0, d, float(b.len), c, float(v.radius))) { beam_hit_ship(b, int(k), b.start, b.len, model_only); continue; }
            // 0x46f2b7: otherwise from the previous tip to the start if this distance is > 0 ([0x5a644c] = 0)
            const double dx = b.prev[0] - b.start[0], dy = b.prev[1] - b.start[1], dz = b.prev[2] - b.start[2];
            const double gap = std::sqrt(dx * dx + dy * dy + dz * dz);
            const std::array<float, 3> p0{float(b.prev[0]), float(b.prev[1]), float(b.prev[2])};
            if (gap > 0 && game::segment_touches_sphere(p0, d, float(gap), c, float(v.radius))) beam_hit_ship(b, int(k), b.prev, gap, model_only);
            else if (b.passed == int(k)) b.passed = -1;            // 0x46f32a: ship missed → beam+0x30 = 0
        }
    }
    for (const Beam& b : beams_)
        for (Shot& s : shots_) if (s.id == b.light_serial && !b.hit) s.tip = b.tip;
}

std::array<float, 3> Engine::ship_to_world(const ShipInst& s, const std::array<float, 3>& p) const {
    const auto& fl = s.flight;
    std::array<float, 3> w{};
    for (size_t i = 0; i < 3; ++i)
        w[i] = float(fl.pos[i] + fl.rot[3 * i] * double(p[0]) + fl.rot[3 * i + 1] * double(p[1]) + fl.rot[3 * i + 2] * double(p[2]));
    return w;
}

const game::ExplosionTable& Engine::explosion_table() {
    if (!explosions_loaded_) {
        explosions_loaded_ = true;
        const auto raw = read_rel("gfx/explos/explos.cfg");
        explosions_ = game::parse_explosions(std::string(raw.begin(), raw.end()), [this](const std::string& name, int n) {
            char nr[16];
            std::snprintf(nr, sizeof nr, "%02d", n);
            return !find("gfx/explos/" + name + nr + ".pcx").empty();
        });
    }
    return explosions_;
}

const render::SpriteTexture* Engine::explosion_texture(const HitLight& hl) const {
    if (hl.set < 0) return nullptr;
    const game::ExplosionSet& set = explosions_[size_t(hl.type)][size_t(hl.set)];
    char nr[16];
    std::snprintf(nr, sizeof nr, "%02d", hl.anim.frame + 1);   // file 01 = frame 0
    const std::string name = set.name + nr, key = name + "#" + std::to_string(pal_gen_);
    auto it = explosion_textures_.find(key);
    if (it == explosion_textures_.end()) {
        const std::string path = find("gfx/explos/" + name + ".pcx");
        if (path.empty()) return nullptr;
        const formats::Indexed img = formats::read_pcx(formats::read_file(path));
        // "transparent" keeps the picture values (0x4068c0), otherwise conversion into game colours (0x406960)
        it = explosion_textures_.emplace(key, set.tinted ? render::sprite_texture_tinted(img, hud_rgb(set.color[0], set.color[1], set.color[2]))
                                                         : render::sprite_texture_opaque(img, formats::palette_remap(img.palette, pal_tables_), pal_)).first;
    }
    return &it->second;
}

// 0x529aa0–0x529ee8 per severed root o (in this order): remember the subtree (0x57e6f0, before the removal), remove the part,
// attach the replacement part pieces1 (0x529b13) with particle source 0x52a6c0 (light 2.5, one draw), then per remembered node the debris flights
// 0x52a340: scene object → one flight per file in pieces2, replacement part (−1) → the part itself. Parents = node +0xc up to the ship.
void Engine::blowup_parts(int ship, const std::vector<int>& removed) {
    ShipInst& s = ships_[size_t(ship)];
    if (!s.whole && !removed.empty()) s.whole = std::make_shared<const formats::Lwo>(s.model);
    const game::FileReader read = [this](const std::string& f) { return read_rel(f); };
    const game::FileLister list_dir = [this](const std::string& d) {   // 0x50e890: files directly in the folder
        std::vector<std::string> files;
        const std::string pre = lower(d) + "/";
        for (auto it = files_.lower_bound(pre); it != files_.end() && it->first.compare(0, pre.size(), pre) == 0; ++it)
            if (it->first.find('/', pre.size()) == std::string::npos) files.push_back(it->first);
        return files;
    };
    auto rnd = [this]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    const auto nodes = game::ship_part_nodes(s.def, float(s.def.scale), read);   // scene node with scale (0x57ce10: position and pivot)
    game::PartNode ship_node;   // ship node: rotation +0x68, position +0xbc, pivot 0 (gdb 2026-11-30 at 0x52a58b)
    ship_node.rot = s.flight.rot;
    ship_node.pos = s.flight.pos;
    std::array<double, 3> ship_vel{};   // R_ship · v (+0xb0); ship+0xa4 = 0 (gdb 2026-11-30 at 0x52a58b)
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j) ship_vel[i] += s.flight.rot[i * 3 + j] * s.flight.vel[j];
    auto node_chain = [&](int n) {   // object node first, then parents, scene node M, ship node
        std::vector<game::PartNode> c;
        const int src = size_t(n) < s.model.part_source.size() ? s.model.part_source[size_t(n)] : n;
        c.push_back(size_t(src) < nodes.size() ? nodes[size_t(src)] : game::PartNode{});
        for (int p = s.model.part_parent[size_t(n)]; p >= 0; p = s.model.part_parent[size_t(p)]) {
            const int ps = size_t(p) < s.model.part_source.size() ? s.model.part_source[size_t(p)] : p;
            c.push_back(size_t(ps) < nodes.size() ? nodes[size_t(ps)] : game::PartNode{});
        }
        c.push_back(game::PartNode{});   // scene node M (proven: 0x440852 → 0x57baa0 → 0x57ba40 identity matrix, position/pivot 0)
        c.push_back(ship_node);
        return c;
    };
    for (const int o : removed) {
        // 0x5296ab: before severing in LOD 0 search the matching parts in detail levels ship+0x3f4[i≥1] (0x529f80)
        std::vector<int> lod_parts(s.lods.size(), -1);
        for (size_t li = 0; li < s.lods.size(); ++li) lod_parts[li] = game::find_matching_part(s.model, o, s.lods[li].model);
        const std::vector<int> list = game::debris_nodes(s.model, o);
        std::vector<std::vector<game::PartNode>> chains;   // per node: object node first, then parents up to the ship
        std::vector<int> sources;
        for (const int n : list) {
            const int src = size_t(n) < s.model.part_source.size() ? s.model.part_source[size_t(n)] : n;
            chains.push_back(node_chain(n));
            sources.push_back(n == src ? src : -1);   // −1: replacement part (0x529c55)
        }
        for (const int n : list) game::remove_emitters(particles_, ship, n);   // 0x529fd0 → 0x52a0f0 → 0x46ff40 per node of the subtree
        game::remove_model_subtree(s.model, o);
        const size_t surf_base = s.model.surface_names.size(), poly_base = s.model.polys.size();
        game::append_piece_model(s.model, s.def, o, read);   // 0x529b13: replacement part pieces1
        for (size_t li = 0; li < s.lods.size(); ++li) {
            const int lo = lod_parts[li];
            if (lo < 0) continue;
            auto& lod = s.lods[li];
            const int lsrc = size_t(lo) < lod.model.part_source.size() ? lod.model.part_source[size_t(lo)] : lo;
            game::remove_model_subtree(lod.model, lo);
            game::append_piece_model(lod.model, s.def, lsrc, read, lod.kind);
        }
        if (const auto pp = game::piece_particle_points(s.model, surf_base, poly_base)) {   // 0x529c60 → 0x52a6c0
            // source 0x411540 on the replacement part node: points in object space (+0x1c, with scale 0x57ce10), chain up to before the ship node
            const int part = int(s.model.part_parent.size()) - 1;
            const float sc = float(s.def.scale);
            auto obj = [&](uint32_t i) {
                std::array<float, 3> q = s.model.uv_points[i];
                if (sc != 0.f && sc != 1.f) for (auto& c : q) c *= sc;
                return q;
            };
            std::vector<game::PartNode> c = node_chain(part);
            c.pop_back();   // without ship node (0x4706bf)
            particles_.emitters.insert(particles_.emitters.begin(), game::make_piece_emitter(obj((*pp)[0]), obj((*pp)[1]), std::move(c), ship, part));
            add_hit_light(-1, ship_to_world(s, s.model.points[(*pp)[0]]), 2.5f, game::kExplosionFire1, 6, s.system);   // light 2.5 in world position (0x52a90e)
        }
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& c = chains[i];
            const std::vector<game::PartNode> parents(c.begin() + 1, c.end());
            std::vector<formats::Lwo> meshes;
            if (sources[i] >= 0) meshes = game::debris_piece_models(s.def, sources[i], list_dir, read);   // 0x529ca2
            else {
                const int src = s.model.part_source[size_t(list[i])];
                meshes.push_back(game::piece_model(s.def, src, read));   // 0x529eb5: the replacement part itself
            }
            for (auto& m : meshes) {
                if (m.points.empty()) continue;
                debris_.insert(debris_.begin(), Debris{game::launch_debris(std::move(m), c.front(), parents, ship_vel, rnd), s.system, "ships/" + lower(s.def.id)});
            }
        }
    }
}

// 0x468880 (frame sequence 0x444f41, before the explosion lights): life time and flight with frame time; 0x468720 (draw pass 0x445066): expired bodies
// draw once, below 0xfff explosion in world position (size 1, kind 0, 0x468859), then gone.
void Engine::step_debris(int frame_ms) {
    for (auto& d : debris_) game::debris_step(d.piece, frame_ms);
    for (auto it = debris_.begin(); it != debris_.end();) {
        if (it->piece.life_ms != 0) { ++it; continue; }
        script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u;   // 0x468766: 0x454090
        if (int((script_rand_ & 0x7fff0000u) >> 16) < game::kDebrisExplodeBelow)
            add_hit_light(-1, {float(it->piece.pos[0]), float(it->piece.pos[1]), float(it->piece.pos[2])}, 1.0f, game::kExplosionFire1, 6, it->system);
        it = debris_.erase(it);
    }
}

void Engine::add_hit_light(int ship, const std::array<float, 3>& p, float size, game::ExplosionType type, int tone, const std::string& system,
                           int part) {
    HitLight hl;
    hl.ship = ship;
    hl.local = p;
    hl.part_local = (ship >= 0 && part >= 0 && size_t(ship) < ships_.size())
                        ? game::model_ship_to_part_local(ships_[size_t(ship)].model, part, p)
                        : p;
    hl.size = size;
    hl.type = type;
    if (const size_t n = explosion_table()[size_t(type)].size(); n > 0) {   // 0x411e37/0x411e3c: one draw, even with only one set (gdb: count 1)
        script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u;                // 0x454090
        hl.set = int((script_rand_ & 0x7fff0000u) >> 16) % int(n);
    }
    hl.light_serial = ++light_serial_;
    hit_lights_.insert(hit_lights_.begin(), hl);   // list [0x5eed6c], new ones in front (0x411f10)
    play_explosion_sound(tone, ship >= 0 ? ship_to_world(ships_[size_t(ship)], p) : p, system);   // 0x411ef2
}

// 0x4120a0 (frame sequence 0x444f5a, after ship tick 0x5228a0, torpedoes 0x52ec60, beams 0x46ea80 and collisions 0x445460): let explosion lights fade.
// An object is only removed at the end of its animation (0x57ede0 = 1 → 0x411cd0, including light and without a light step); if the light is at 0 before,
// the picture stays and the light is off (0x582814).
void Engine::step_hit_lights() {
    for (auto it = hit_lights_.begin(); it != hit_lights_.end();) {
        const bool done = it->set >= 0 && game::explosion_step(it->anim, explosions_[size_t(it->type)][size_t(it->set)].frames, int64_t(now_));
        it = done ? hit_lights_.erase(it) : it + 1;
    }
    for (auto& hl : hit_lights_) {
        hl.strength = std::min(1.0f, hl.strength + -0.00375f);   // 0x582820 (0xbb75c290) → 0x5827c0
        if (hl.strength < 0.0f) hl.strength = 0.0f;               // 0x4120e1–0x4120f3
        hl.counter = (hl.counter + 1) % 8;                        // 0x4120f8–0x412104
    }
}

// only the rotation and position of the ship node, without that of the part (unlike 0x411f50)
void Engine::release_hit_lights(int ship) {
    for (auto& hl : hit_lights_)
        if (hl.ship == ship) { hl.local = ship_to_world(ships_[size_t(ship)], hl.part_local); hl.ship = -1; }
    game::remove_emitters(particles_, ship, -1);   // 0x412177 → 0x46ff40(ship node)
}

void Engine::set_ship_hidden(ShipInst& s, int ship, bool on) {
    s.hidden = on;
    game::set_ship_emitters(particles_, ship, on);   // 0x52b6a8 → 0x411580 → 0x4702c0(ship+0xfc, Bit 0x400000)
}

// 0x4703d0 per frame in frame time (0x444f5f). Motion = ship node +0xb0 (ship space).
void Engine::step_particles(int frame_ms) {
    auto rnd = [this]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    game::particles_step(particles_, frame_ms, [this](int k) { return ships_[size_t(k)].flight.vel; },
                         [this](int k) { return ships_[size_t(k)].system; }, rnd);
}

// 0x46f350 → 0x46ef40: ray from origin in beam direction (beam+0x40), at most max_len, weapon kind 2, mode from beam+0x7c bit 4.
// Hit (≥ 0): tip = start + direction · t, length = t, flag 2 (0x46f3a8–0x46f3d8). −2 (flew through the shield, missed the model):
// beam+0x30 = ship (0x46f3f5).
bool Engine::beam_hit_ship(Beam& b, int k, const game::Vec3& origin, double max_len, bool model_only) {
    const ShipInst& v = ships_[size_t(k)];
    const auto& r = v.flight.rot;
    auto local = [&](double x, double y, double z) {
        return std::array<float, 3>{float(x * r[0] + y * r[3] + z * r[6]), float(x * r[1] + y * r[4] + z * r[7]), float(x * r[2] + y * r[5] + z * r[8])};
    };
    const auto o = local(origin[0] - v.flight.pos[0], origin[1] - v.flight.pos[1], origin[2] - v.flight.pos[2]);
    const auto d = local(b.dir[0], b.dir[1], b.dir[2]);
    const auto& att = ships_[size_t(b.owner)];
    const auto eb = att.def.other.find("primaryefficiency");   // ship+0x136, read unsigned (−1 → 255)
    const uint8_t bonus = uint8_t(eb != att.def.other.end() ? std::atoi(eb->second.c_str()) : 0);
    const bool dis = att.combat.disable_mode;
    const CollisionHit h = ship_ray_hit(k, b.owner, o, d, float(max_len), model_only, int(att.def.primary_damage), b.eff, bonus,
                                        game::WeaponKind::Phaser, dis ? game::HitMode::Disable : game::HitMode::Normal);
    if (h.result == -2) b.passed = k;
    if (h.result < 0) return false;
    const double t = double(h.t);
    b.tip = {b.start[0] + b.dir[0] * t, b.start[1] + b.dir[1] * t, b.start[2] + b.dir[2] * t};
    b.len = t;
    b.hit = true;
    for (Shot& s : shots_)
        if (s.id == b.light_serial) { s.burns = h.result == 1 && !dis; s.into = d; s.hit_ship = k; s.hit_ms = double(now_); s.hit = local(b.tip[0] - v.flight.pos[0], b.tip[1] - v.flight.pos[1], b.tip[2] - v.flight.pos[2]); }
    return true;
}

void Engine::fire_photon(int a, const game::Vec3* aim_at) {
    auto& me = ships_[size_t(a)];
    if (!me.combat.alive || me.combat.torpedoes <= 0) return;
    // AI shot 0x4f39b0/0x4f5850 starts with ship+0x1cc & 0x10 (fully decloaked); otherwise controller+0x12c |= 1, return 0 (0x4f39e2, 0x4f587c).
    // Port: all AI paths except blindlyshoot (direct) go through here, the player does not (keys through usePhasers/usePhotons).
    if (a != player_ && !weapon_override().direct && !(me.cloak & 0x10)) {
        if (auto it = plan_agents_.find(a); it != plan_agents_.end() && it->second) it->second->flags |= game::agent_flag::kShotWhileCloaked;
        return;
    }
    const int t = me.combat.target;
    const bool has_t = t >= 0 && size_t(t) < ships_.size() && ships_[size_t(t)].combat.alive && ships_[size_t(t)].system == me.system;
    const auto& f = me.flight;
    const game::Vec3 ahead{f.pos[0] + f.rot[2] * game::kPhaserRange, f.pos[1] + f.rot[5] * game::kPhaserRange, f.pos[2] + f.rot[8] * game::kPhaserRange};
    const bool aim = me.combat.aim_photon;
    const WeaponOverride wo = weapon_override();
    const bool fore = !((a == player_ && radar_facing_ == 1) || wo.rear);   // mask 10 (aft)
    std::vector<bool> online(me.combat.photon_banks.size());   // bank off: drops out of the choice (0x4fd9e0/0x4fdac0, effect 0x46f52e / 0x52dd94)
    for (size_t k = 0; k < online.size(); ++k) online[k] = weapon_bank_online(me, true, int(k)) && !bank_res_detached(me, true, int(k));
    // player shot 0x502490 as with the phaser, torpedo already from level > 2 (0x5025fe) → 0x5017c0/0x501830: first ready tube,
    // direction of the tube (0x4f1820)
    bool blind = a == player_ && !aim && !wo.point && wo.bank < 0 && player_shot_blind(me, has_t ? t : -1, 2);
    // targeting mode 0x501ed0: tube through 0x4f0880 = first ready forward tube (0x4f0360, 0x4fda50)
    const bool aim_mode = a == player_ && aim && !wo.point && wo.bank < 0;
    // player shot at a ship (0x502676) as with the phaser: subtarget path 0x5014d0 → 0x4f39b0 (0x5026b5), otherwise attack point
    // 0x4faec0 → 0x4f25c0 with tube −1 (0x502843); line of sight off (0x502699, 0x502819 → 0x4f27bc); return 0 → 0x5017c0 (0x502861).
    const bool player_ship = a == player_ && has_t && !aim && !blind && !wo.point && wo.bank < 0;
    game::Vec3 player_pt{};
    int player_bank = -1;
    if (player_ship) {
        const std::vector<game::Vec3> pts = subtarget_points(a, t);
        const game::BankAim ba = game::pick_bank_centered(me.combat.photon_banks, f, pts, double(now_), fore, online);
        if (ba.bank >= 0) { player_pt = pts[size_t(ba.point)]; player_bank = ba.bank; }
        else player_pt = attack_point_world(t, f.pos);
        aim_at = &player_pt;
    }
    const game::Vec3 aimpt = wo.point ? *wo.point : (has_t && !aim) ? (aim_at ? *aim_at : ships_[size_t(t)].flight.pos) : ahead;
    int bi = wo.bank >= 0 ? wo.bank : player_bank >= 0 ? player_bank
           : (blind || aim_mode) ? game::first_ready_bank(me.combat.photon_banks, double(now_), fore || aim_mode, online)
                                 : game::pick_bank(me.combat.photon_banks, f, aimpt, double(now_), fore, online);
    auto go_blind = [&] { blind = true; bi = game::first_ready_bank(me.combat.photon_banks, double(now_), fore, online); };
    if (bi < 0 && player_ship) go_blind();
    if (bi < 0) { if (a == player_) log_line("photons: no ready tube with the target in its arc"); return; }
    if (double(now_) <= me.combat.photon_lock_until) return;   // lock 0x1000000 after the last shot (0x51c270)
    if ((a == player_ && !res_usable(me, "photons")) || !use_allowed("photons", has_t ? t : -1, a)) return;
    double sv = 200;
    if (auto it = me.def.other.find("secondaryvelocity"); it != me.def.other.end()) sv = std::atof(it->second.c_str());
    if (sv < 1) sv = 200;
    double sa = game::kSecondaryAccelerationDefault;
    if (auto it = me.def.other.find("secondaryacceleration"); it != me.def.other.end()) sa = std::atof(it->second.c_str());
    // AI (0x4f25c0 → 0x4f39b0 with torpedo flag): lead with bank drift and accelerated torpedo, refinement 0x4f2f80,
    // arc of the bank (+0x164, 0x4f4e2d–0x4f4e5b), scatter 0x4f5281 as with the phaser, direction as float (0x4f52d3).
    // Line of sight as with the phaser through 0x4fc200, per ship 0x4fb7b0 (torpedo flag +0x24 set).
    // 0x525f10 stores the run time ftol(best_iter · dt · 1000) ms in tube+0x18; 0x52e067 shortens the life time with it (below).
    // Object shot 0x4f5850 with flag 1 (wo.object, RShootPhoton1xAtObject): game::object_lead with refinement, line of sight with target 0
    // (0x4f691c), arc (0x4f6aab, tubes +0x164), scatter 0x4f6ce5, run time (counter − 1) · dt · 1000 to 0x525f10 (0x4f6d3f).
    std::optional<game::Vec3> lead_dir;
    if (aim_mode) {
        // 0x4f7020 (EDX = 1): without a target radius 7000 and counter 0; ship target (kind 1) lead loop as torpedo_lead onto the target position
        // (speed/acceleration +0x16c/+0x170 as float), radius = range of the last step, counter = best step − 1 (0x4f82db,
        // initially 1000). Sphere intersection and arc as with the phaser; run time ftol(counter · dt · 1000) to 0x525f10 (0x502364–0x502385).
        const auto& bank = me.combat.photon_banks[size_t(bi)];
        double r = 7000.0;
        int iter = 0;
        if (has_t) {
            const game::Lead l = aim_lead_for_bank(me, bi, ships_[size_t(t)], true);
            r = l.reach;
            iter = l.iter == 1000 ? 1000 : l.iter - 1;
        }
        game::Vec3 d = game::aim_mode_dir(game::bank_world_start(f, bank), game::bank_world_dir(f, bank), bank.arc, object_node_pos(me),
                                          {f.rot[2], f.rot[5], f.rot[8]}, r);
        for (auto& c : d) c = double(float(c));
        lead_dir = d;
        me.combat.photon_banks[size_t(bi)].lead_ms = game::torpedo_lead_ms(iter, 1.0 / game::kTicksPerSecond);
    }
    const bool obj = wo.object >= 0 && size_t(wo.object) < ships_.size() && a != player_;
    if (player_ship && !(me.cloak & 0x10)) go_blind();   // cloak lock 0x4f39b0 → 0 → 0x5017c0
    if (bi < 0) return;
    if ((aim_at && has_t && !aim && !blind) || obj) {
        const int tt = obj ? wo.object : t;
        const ShipInst& tg = ships_[size_t(tt)];
        const auto& bank = me.combat.photon_banks[size_t(bi)];
        // bank drift: node +0x68 · +0xb0 (0x474120, 0x4f0040) = world velocity of the shooter; +0x16c = SecondaryVelocity · 20,
        // +0x170 = SecondaryAcceleration · 400 (loader 0x51b0b0)
        game::Lead l;
        if (obj) {
            l = game::object_lead(game::bank_world_start(f, bank), object_node_pos(tg), tg.flight.rot, tg.flight.vel, kObjectCenter,
                                  1.0 / game::kTicksPerSecond, true, game::mat_vec(f.rot, f.vel), 0, double(float(sv * 20.0)),
                                  double(float(sa * 400.0)));
        } else {
            const game::MotionEstimate m = game::estimate_motion(tg.flight.pos, tg.flight.rot, tg.flight.vel, tg.hist_pos[0], tg.hist_pos[1],
                                                                 tg.hist_rot[0], 50, 50);   // 0x4f0bb0, frame times in the fixed tick
            l = game::torpedo_lead(game::bank_world_start(f, bank), *aim_at, tg.flight.pos, tg.flight.rot, m.vel,
                                   1.0 / game::kTicksPerSecond, processed_before(ships_, a, t),
                                   game::mat_vec(f.rot, f.vel), sv * 20.0, sa * 400.0);
        }
        const game::Vec3 bd = game::bank_world_dir(f, bank);
        if (bd[0] * l.dir[0] + bd[1] * l.dir[1] + bd[2] * l.dir[2] < std::cos(bank.arc)) {   // 0x4f4e5b
            if (!player_ship) return;
            go_blind();
            if (bi < 0) return;
        } else {
            const game::Vec3 bank_pos = game::bank_world_start(f, bank);   // [ebp-0x2ac], without drift
            const game::Vec3 own_vel = game::mat_vec(f.rot, f.vel);        // 0x4fb9fb–0x4fba2e
            for (size_t j = 0; !player_ship && j < ships_.size(); ++j) {
                const ShipInst& o = ships_[j];
                if (int(j) == a || (!obj && int(j) == t) || o.deleted || (o.cloak & 4) || o.name == "external camera") continue;
                const game::Vec3 op{double(float(o.flight.pos[0])), double(float(o.flight.pos[1])), double(float(o.flight.pos[2]))};   // node +0xbc (float)
                if (game::torpedo_path_blocked(bank_pos, l.dir, own_vel, float(sv * 20.0), float(sa * 400.0), 1.0 / game::kTicksPerSecond, l.t, op,
                                               float(o.radius), o.path.pos.data(), game::kPathSteps,
                                               processed_before(ships_, a, int(j))))
                    return;
            }
            double acc = 0.0;
            if (const int r = me.power.find("sensors"); r >= 0 && !me.power.res[size_t(r)].destroyed && me.power.res[size_t(r)].online) {
                const double e = game::power_efficiency(me.power, r);
                if (e > 0.0) acc = space_switch_ ? e * 0.5 : e;
            }
            game::Vec3 d = l.dir;
            game::ai_scatter(d, acc, ai_rng_);
            for (auto& c : d) c = double(float(c));
            lead_dir = d;
            me.combat.photon_banks[size_t(bi)].lead_ms = game::torpedo_lead_ms(l.iter, 1.0 / game::kTicksPerSecond);   // 0x525fa3
        }
    }
    // tube without part (+0x34 = 0): 0x52dd50 returns at 0x52dd7c before loading time (0x52dded) and projectile; the fire loop 0x51f04d
    // nevertheless takes the torpedo off (dec ship+0x182, 0x51f08c) and sets the lock 0x1000000.
    if (me.combat.photon_banks[size_t(bi)].destroyed) {
        me.combat.photon_lock_until = double(now_) + game::kWeaponLockMs;
        --me.combat.torpedoes;
        return;
    }
    me.combat.photon_lock_until = double(now_) + game::kWeaponLockMs;
    --me.combat.torpedoes;
    const game::Vec3 s = game::bank_world_start(f, me.combat.photon_banks[size_t(bi)]);
    game::Vec3 d{aimpt[0] - s[0], aimpt[1] - s[1], aimpt[2] - s[2]};
    const double l = std::max(1e-9, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    for (auto& v : d) v /= l;
    if (blind) {
        d = game::bank_world_dir(f, me.combat.photon_banks[size_t(bi)]);
        me.combat.photon_banks[size_t(bi)].lead_ms = 0;   // 0x5018b2: blind shot uses the full life time ship+0x17c, no old lead
    }
    if (lead_dir) d = *lead_dir;
    spawn_photon(a, bi, d, has_t ? t : -1);
    net_fired(a, true, bi, d);   // 0x525f10 → 0x464330 (0x10, duration 0)
    log_line("photon torpedo fired");
    combat_music_fired(a);
}

// create a torpedo (0x52ddc0): loading time of the tube, projectile in direction d, homing on `target`, sound. Also for shots from the net
// (0x461be0 → 0x52e330).
void Engine::spawn_photon(int a, int bi, const game::Vec3& d, int target) {
    auto& me = ships_[size_t(a)];
    const auto& f = me.flight;
    double sv = 200;
    if (auto it = me.def.other.find("secondaryvelocity"); it != me.def.other.end()) sv = std::atof(it->second.c_str());
    if (sv < 1) sv = 200;
    double sa = game::kSecondaryAccelerationDefault;
    if (auto it = me.def.other.find("secondaryacceleration"); it != me.def.other.end()) sa = std::atof(it->second.c_str());
    const bool has_t = target >= 0;
    const int t = target;
    const double reload = game::weapon_reload_ms(me.def, true);   // flag 0x10 until it expires (0x51bc60)
    me.combat.photon_banks[size_t(bi)].ready_ms = reload < 0 ? 1e300 : double(now_) + reload;
    const game::Vec3 s = game::bank_world_start(f, me.combat.photon_banks[size_t(bi)]);
    // projectile (Shot.c, FUN_0052e0e0/52ddc0): velocity = SecondaryVelocity (default 200) * 0.25 per tick, life time ship+0x17c (0x52e041)
    const double speed = sv * 0.25;
    Torpedo tp;
    tp.pos = s;
    const game::Vec3 fv = game::world_velocity_tick(f);
    tp.vel = {fv[0] + d[0] * speed, fv[1] + d[1] * speed, fv[2] + d[2] * speed};
    tp.dir = d; tp.speed = speed; tp.vmax = sv; tp.acc = sa;   // per tick: · 20 per s or · 400 per s² (0x51b0b0)
    tp.eff = weapon_efficiency(me, true, bi);
    tp.owner = a;
    tp.born_ms = double(now_);
    if (auto it = me.def.other.find("secondarytype"); it != me.def.other.end()) tp.plasma = lower(it->second) == "plasma";
    // 0x52e201: disable bit (+0xa4 & 4) and colour +0x181 only with ship+0x16b bit 8; no code sets this bit (writers of +0x16b:
    // 0x4629d5/0x4629e0/0x52cb51 bit 0x10, 0x5180a7 bit 4, 0x518446 bits 6, 0x51a935 bit 1; 0x52ca50 only toggles +0x137 bit 8)
    tp.color5 = data::shp_color5(me.def.photon_color, {30, 24, 6});   // +0x180 → +0x98; default of the constructor (30, 24, 6)
    // 0x52e1d5: SecondaryTracking (ship+0x16b bit 1, 0x51a920: "yes" case-insensitive) → homing 0x488470 with the ship
    // as target (0x528cf0). Condition 0x4fee10: aim point 0x4feb50 from the tube within the arc (dot product > cos arc).
    if (auto it = me.def.other.find("secondarytracking"); it != me.def.other.end() && lower(it->second) == "yes" && has_t) {
        const game::Vec3 ap = attack_point_world(t, f.pos);
        const game::Vec3 bd = game::bank_world_dir(f, me.combat.photon_banks[size_t(bi)]);
        game::Vec3 u{ap[0] - s[0], ap[1] - s[1], ap[2] - s[2]};
        if (const double ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]); ul > 0) for (auto& c : u) c /= ul;
        if (u[0] * bd[0] + u[1] * bd[1] + u[2] * bd[2] > std::cos(me.combat.photon_banks[size_t(bi)].arc)) {
            auto num = [&](const char* k) { auto i = me.def.other.find(k); return i == me.def.other.end() ? 0.0 : std::atof(i->second.c_str()); };
            tp.guide = t;
            tp.av = num("secondaryangularvelocity") * 20.0;        // +0x70 = ship+0x174 (· 20, 0x51b0b0)
            tp.aa = num("secondaryangularacceleration") * 400.0;   // +0x74 = ship+0x178 (· 400)
        }
    }
    // life time only after the homing (0x488470 in the creation 0x52e0e0, before 0x52e04d)
    tp.life = double(game::torpedo_life_ms(game::torpedo_life_for(me.def), me.combat.photon_banks[size_t(bi)].lead_ms, tp.guide >= 0)) / 1000.0 *
              game::kTicksPerSecond;
    torpedoes_.push_back(tp);
    if (player_ >= 0 && me.system == ships_[size_t(player_)].system) {
        auto sn = me.def.other.find("photonsound");
        if (play_sound(sn != me.def.other.end() ? sn->second : "photon", a == player_ ? 1.f : 0.6f)) sound_queue_.back().ship = a;
    }
}

// 0x52d850 → 0x57ea80 → 0x52dc80 → 0x52d9a0 for one torpedo and one ship. Flight segment of the frame: from → t.pos (0x4876f0: +0x7c, +0x88, +0x94).
bool Engine::torpedo_hits_ship(size_t ti, int k, const game::Vec3& from) {
    Torpedo& t = torpedoes_[ti];
    auto& v = ships_[size_t(k)];
    const auto& r = v.flight.rot;
    auto local = [&](double x, double y, double z) {   // node space = ship space (0x57d500)
        return std::array<float, 3>{float(x * r[0] + y * r[3] + z * r[6]), float(x * r[1] + y * r[4] + z * r[7]), float(x * r[2] + y * r[5] + z * r[8])};
    };
    const std::array<float, 3> mv{float(t.pos[0] - from[0]), float(t.pos[1] - from[1]), float(t.pos[2] - from[2])};
    const float len = float(std::sqrt(double(mv[0]) * mv[0] + double(mv[1]) * mv[1] + double(mv[2]) * mv[2]));
    if (!(len > 0.f)) return false;
    const std::array<float, 3> dir{mv[0] / len, mv[1] / len, mv[2] / len};
    // 0x52d89c: shield hull if loaded and Shields online, with its radius; otherwise ship model with ship radius.
    // If the torpedo is already inside the shield (+0x4), the ship model with the radius of the hull.
    const int shr = v.power.find("Shields");
    const bool shield_up = !v.shield_model.polys.empty() && shr >= 0 && v.power.res[size_t(shr)].online;
    bool on_shield = shield_up && t.inside != k;
    const float rad = float(shield_up ? v.shield_radius : v.radius);
    const std::array<float, 3> c{float(v.flight.pos[0]), float(v.flight.pos[1]), float(v.flight.pos[2])};
    const std::array<float, 3> s0{float(from[0]), float(from[1]), float(from[2])};
    if (!game::segment_touches_sphere(s0, dir, len, c, rad)) {
        if (t.inside == k) t.inside = -1;                               // 0x52d92c
        return false;
    }
    // 0x52dc80: ray on the flight segment, hit at 0 ≤ t ≤ len
    const auto o = local(from[0] - v.flight.pos[0], from[1] - v.flight.pos[1], from[2] - v.flight.pos[2]);
    const auto d = local(dir[0], dir[1], dir[2]);
    float hit_t = 0;   // t of the last valid fine test (0x52dc80)
    auto ray = [&](const formats::Lwo& m) {
        const game::RayHit h = game::ray_hit_polys(m, o, d);
        if (h.poly >= 0 && float(h.t) <= len) { hit_t = float(h.t); return h.poly; }
        return -1;
    };
    int poly = ray(on_shield ? v.shield_model : v.model);
    if (poly < 0) return false;
    const auto& own = ships_[size_t(t.owner)];
    const int owner = t.owner;
    const double eff = t.eff, sd = own.def.secondary_damage;
    const int dmg = game::shot_damage(int(sd), eff);                    // ftol(+0xaa · +0xb0)
    const game::HitMode mode = game::HitMode::Normal;                  // +0xa4 bit 4 is never set (see fire_photon)
    auto seg_of = [&](int pl) { return v.shield_seg.empty() ? shr : v.shield_seg[size_t(pl)]; };   // without a table: Shields (0x52dab9)
    if (on_shield && !v.shield_seg.empty()) {
        const int sg = v.shield_seg[size_t(poly)];
        if (sg >= 0 && !v.power.res[size_t(sg)].online) {               // 0x52da18: segment off → ship model
            poly = ray(v.model);
            if (poly < 0) { t.inside = k; return false; }               // inside the shield, flies on
            on_shield = false;
        }
    }
    const game::Vec3 at = t.pos;
    game::DamageOutcome out;
    out.off = [this, &v](int rr) { power_disengage(v, rr); };
    out.net = net_hit_mode(k);
    out.net_attacker = owner;
    const bool dis = mode == game::HitMode::Disable;
    if (on_shield) {   // 0x52da6e: shield hit
        if (v.shield_flash) {   // 0x52da92: before the segment, sound kind 3
            game::shield_flash_add(*v.shield_flash, poly);
            play_explosion_sound(3, {float(v.flight.pos[0]), float(v.flight.pos[1]), float(v.flight.pos[2])}, v.system);
        }
        const int sg = seg_of(poly);
        if (sg < 0 || spared(k, owner)) return true;
        const auto eb = own.def.other.find("secondaryefficiency");      // ship+0x16a, unsigned
        const uint8_t bonus = uint8_t(eb != own.def.other.end() ? std::atoi(eb->second.c_str()) : 0);
        const data::DamageAreas::Zone* zone = nullptr;                  // 0x52db6a: ray from +0x34 along +0x88 against the ship model, t > 0
        const auto po = local(at[0] - v.flight.pos[0], at[1] - v.flight.pos[1], at[2] - v.flight.pos[2]);
        const game::RayHit h = game::ray_hit_polys(v.model, po, d);
        const bool hull_ray = h.poly >= 0 && h.t > 0.0;
        data::DamageAreas zones_copy;                                   // zone as a copy: the observer runs script code
        if (hull_ray) {
            const int z = v.zones.zone_of_model_poly(v.model.part_poly_base, size_t(h.poly));
            if (z > 0 && size_t(z) <= v.zones.zones.size()) { zones_copy.zones = {v.zones.zones[size_t(z - 1)]}; zone = &zones_copy.zones[0]; }
        }
        auto& vv = ships_[size_t(k)];
        game::torpedo_shield_hit(vv.power, armor_of(vv), sg, dmg, eff, bonus, mode, hull_ray, zone,
                                 [&](int pierce) { notify_damage(k, pierce, game::WeaponKind::Photon, owner); },
                                 vv.combat.disabled, out);
    } else {           // 0x52dbf4: explosion, area damage without the shield of the one hit, full hit on the zone of the polygon (0x51b8b0)
        const std::string vsys = v.system;
        // 0x52dc23: explosion with light at the output of the fine test, o + d · (t − 0.04 · segment) in ship space (0x52dd00, [0x5a7f48];
        // gdb 2026-11-29: (0 0 −135.7) for a segment of 40)
        const float back = hit_t + len * -0.04f;
        add_hit_light(k, {o[0] + d[0] * back, o[1] + d[1] * back, o[2] + d[2] * back}, 0.5f, game::kExplosionFire1, 1, vsys,
                      game::model_poly_part(v.model, poly));
        area_damage(vsys, at, 100.0, dmg, 0, eff, owner, k, -1, game::WeaponKind::Photon, mode);
        if (!ships_[size_t(k)].combat.alive || spared(k, owner)) return true;
        notify_damage(k, dmg, game::WeaponKind::Photon, owner);         // 0x51b740: before the zone hit
        auto& vv = ships_[size_t(k)];
        const int z = vv.zones.zone_of_model_poly(vv.model.part_poly_base, size_t(poly));
        if (z > 0 && size_t(z) <= vv.zones.zones.size())
            game::hit_zone(vv.power, armor_of(vv), vv.zones.zones[size_t(z - 1)], dmg, mode, game::WeaponKind::Photon, vv.combat.disabled, out);
    }
    const OutcomeFlags h = apply_outcome(k, out);
    if (h.destroyed) destroy_ship(k);   // 0x526020: dying phase, then message and death handler (finish_ship)
    hit_events(k, owner, int(sd), h, dis);
    return true;
}

void Engine::step_torpedoes() {
    step_beams(1000.0 / game::kTicksPerSecond);
    for (size_t i = 0; i < torpedoes_.size();) {
        Torpedo& t = torpedoes_[i];
        const game::Vec3 from = t.pos;
        // 0x4876f0: speed' = min(speed + acceleration · dt, top speed); velocity += start direction · (speed' − speed); position += velocity · dt
        // 0x4879c0: with homing a plan step (RGuidePhoton 0x488120 → 0x487a20) instead of the normal flight. Exception: target with
        // cloaking device (+0x368) and fully cloaked (+0x1cc flag 4) → normal flight, the plan stays. If the target disappears,
        // 0x4876a0 deletes the plans with this target.
        if (t.guide >= 0 && (size_t(t.guide) >= ships_.size() || ships_[size_t(t.guide)].deleted)) t.guide = -1;
        const bool hidden_target = t.guide >= 0 && (ships_[size_t(t.guide)].cloak & 4) && ships_[size_t(t.guide)].power.find("Cloak") >= 0;
        if (t.guide >= 0 && !hidden_target) {
            const game::Vec3 ap = attack_point_world(t.guide, t.pos);   // 0x4871c0 with the torpedo position, 0x4fade0
            game::Vec3 w{ap[0] - t.pos[0], ap[1] - t.pos[1], ap[2] - t.pos[2]};   // 0x470cd0, normalised 0x478280
            if (const double wl = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]); wl > 0) for (auto& c : w) c /= wl;
            game::GuidedTorpedo g;   // original units: motion/speed/maximum · 20, acceleration · 400, dt = tick
            g.pos = t.pos; g.vel = {t.vel[0] * 20.0, t.vel[1] * 20.0, t.vel[2] * 20.0}; g.rot = t.rot; g.dir = t.dir;
            g.speed = t.speed * 20.0; g.vmax = t.vmax * 20.0; g.acc = t.acc * 400.0; g.av = t.av; g.aa = t.aa;
            game::torpedo_guide_step(g, w, 1.0 / game::kTicksPerSecond);
            t.pos = g.pos; t.vel = {g.vel[0] / 20.0, g.vel[1] / 20.0, g.vel[2] / 20.0}; t.rot = g.rot; t.dir = g.dir; t.speed = g.speed / 20.0;
        } else {
            if (t.acc != 0.0) game::torpedo_speed_step(t.vel, t.dir, t.speed, t.vmax, t.acc);
            for (int k = 0; k < 3; ++k) t.pos[size_t(k)] += t.vel[size_t(k)];
        }
        // 0x52ece0 → 0x57ede0: animation with a default of 15 frames/s (0x57f5c9), steps = (now − last) · 15 / 1000 as integer,
        // the first time 1; "last" only for steps > 0. Flag 1 (0x52d775: 0x8001) = loop, after the last frame frame 0 again (0x57ee61).
        if (const int64_t steps = t.frame_ms < 0 ? 1 : (int64_t(now_) - t.frame_ms) * 15 / 1000; steps > 0) {
            t.frame_ms = int64_t(now_);
            t.frame = int((t.frame + steps) % kTorpedoFrames);
        }
        t.life -= 1;
        const std::string sys = ships_[size_t(t.owner)].system;
        bool gone = false;
        // frame sequence 0x444f46 → 0x444f50: first all torpedoes (0x52ec60: motion, life time 0x52ed60), then the collisions (0x445460)
        if (t.life <= 0) {   // 0x52ed60: life time over → explosion (0x52ebd0, radius 100, nobody exempt), before every hit test
            gone = true;
            add_hit_light(-1, {float(t.pos[0]), float(t.pos[1]), float(t.pos[2])}, 0.5f, game::kExplosionFire1, 6, sys);   // 0x52eda2: explosion without node at +0x34 (world)
            // 0x52eda7: raw damage +0xaa, Efficiency +0xae (not initialised in 0x52e0e0; the port deterministically uses 0 like 0x52dc33), mode 0
            area_damage(sys, t.pos, 100.0, int(ships_[size_t(t.owner)].def.secondary_damage), 0, t.eff, t.owner, -1, -1,
                        game::WeaponKind::Photon, game::HitMode::Normal);
        }
        // 0x445460 (switch [0x5c3e70] = 1, without a writer) → 0x525fd0: ships with a model, without flags 0x4400000;
        // 0x52d850: torpedoes of the same sector, not by the ship itself
        for (size_t k = 0; k < ships_.size() && !gone; ++k) {
            if (int(k) == torpedoes_[i].owner || !ships_[k].combat.alive || ships_[k].hidden || ships_[k].system != sys) continue;
            gone = torpedo_hits_ship(i, int(k), from);
        }
        if (gone) torpedoes_.erase(torpedoes_.begin() + long(i)); else ++i;
    }
}

// 0x4ffa30 after the target choice: 0x4ff9a0 takes the attack point of the target nearest to the shooter (0x4fe810), and in it the
// subtarget with the largest value 0x4fecd0. With a subtarget (branch 0x4ffb9f): 0x4f93b0 → 0x5290e0 sets it as subtarget of the shooter
// (ship+0x440), aim point = polygon centre through 0x4f20e0/0x4f2350 → 0x4f96c0 (without a hit zone entry no shot). Without a subtarget:
// with controller+0x12c bit 0x8000 no shot (0x4ffad6), otherwise the attack point (0x4faec0 = 0x4fade0 into target space, 0x4f2860 back
// through 0x4715e0, so its world position).
bool Engine::ai_aim_point(int a, int t, game::Vec3& out) {
    auto& me = ships_[size_t(a)];
    const auto& tg = ships_[size_t(t)];
    const auto& f = tg.flight;
    const bool exclusive = me.avoid_ctl.exclusive_target;
    // 0x4ffaa5: 0x528d00(ship, target, 1) before the choice releases ship+0x43c and clears the subtarget (0x528db5: 0x5290e0 with 0), also for
    // the same target. 0x528dd0 only resets the remembered colour of the sections in the damage picture
    // (target+0x338, reader 0x5220e3/0x522164: redraw); the port draws it every frame. Likewise 0x512e80 for the player ship.
    me.subtarget = {};
    const game::Vec3 rel = game::mat_tvec(f.rot, {me.flight.pos[0] - f.pos[0], me.flight.pos[1] - f.pos[1], me.flight.pos[2] - f.pos[2]});
    const int ip = game::nearest_attack_point(tg.attack_points, rel);
    int best = -1;
    if (ip >= 0) {
        std::vector<double> scores;
        for (const auto& st : tg.attack_points[size_t(ip)].subs) {
            // 0x4fecfa: shield segment ship+0x39c[+0x18] (resource for the surface of the shield hull, 0x512630), health +0x3c
            double seg = 0;
            if (st.shield_seg >= 0 && size_t(st.shield_seg) < tg.shield_model.surface_names.size() && tg.shield_model.surface_names.size() > 1)
                if (const int r = tg.power.find(tg.shield_model.surface_names[size_t(st.shield_seg)]); r >= 0) seg = tg.power.res[size_t(r)].health;
            // 0x4f9740: kind 1 resource +0x3c, kind 2 system_health, otherwise 0
            double health = 0;
            if (const int r = game::sub_target_resource(st, tg.power); r >= 0) health = tg.power.res[size_t(r)].health;
            else if (st.kind == 2 && st.index >= 0 && size_t(st.index) < tg.power.systems.size())
                health = game::system_health(tg.power.systems[size_t(st.index)].hit_points, tg.power.systems[size_t(st.index)].damage);
            const double slot = st.weight_slot >= 0 && size_t(st.weight_slot) < game::kSubTargetWeights.size() ? game::kSubTargetWeights[size_t(st.weight_slot)] : 0.0;
            // controller+0xcc (preferred subtarget) is always empty in the port: constructor 0x4ac774; the setter 0x4aa5b0 hangs on node+0x48 (open)
            scores.push_back(game::sub_target_score(slot, seg, false, exclusive, health));
        }
        best = game::best_sub_target(scores);
    }
    if (best >= 0) {
        const auto& st = tg.attack_points[size_t(ip)].subs[size_t(best)];
        const int idx = st.kind == 1 ? game::sub_target_resource(st, tg.power) : st.index;
        if (idx >= 0) set_subtarget(me, st.kind, idx);   // 0x5290e0 (kind 1 resource, kind 2 system as in the port)
        game::Vec3 l{};
        if (!game::sub_target_local(st, tg.power, tg.res_areas, tg.sys_areas, tg.model, l)) return false;   // 0x4f20e0: 0x4f96c0 = 0
        const game::Vec3 w = game::mat_vec(f.rot, l);
        out = {f.pos[0] + w[0], f.pos[1] + w[1], f.pos[2] + w[2]};
        return true;
    }
    if (exclusive) return false;   // 0x4ffad6
    out = attack_point_world(t, me.flight.pos);
    return true;
}

game::Vec3 Engine::attack_point_world(int t, const game::Vec3& from) const {
    const auto& tg = ships_[size_t(t)];
    const auto& f = tg.flight;
    // 0x4871c0/0x4fe810: (from − target position) into target space (0x478390), nearest point; 0x4fade0: polygon centre through the node chain 0x4f1380
    const game::Vec3 rel = game::mat_tvec(f.rot, {from[0] - f.pos[0], from[1] - f.pos[1], from[2] - f.pos[2]});
    const int i = game::nearest_attack_point(tg.attack_points, rel);
    game::Vec3 l{};
    if (i < 0 || !game::attack_point_local(tg.attack_points[size_t(i)], tg.power, tg.res_areas, tg.model, l)) return f.pos;   // 0x4fae3e
    const game::Vec3 w = game::mat_vec(f.rot, l);
    return {f.pos[0] + w[0], f.pos[1] + w[1], f.pos[2] + w[2]};
}

// subtarget path 0x5014d0: current subtarget (0x5290d0; ship+0x1cc bit 0x800 is set nowhere in sfad3d.exe, branch 0x501608 is dead code). Destroyed (kind 1 res+0x40 & 0x400,
// kind 2 sys+0x28 & 0x400, 0x5014c0) → no subtarget path. Points of the next attack point (0x4fe810) with the same subtarget
// (0x4f9440: kind 1 same resource, kind 2 same system, kind 3 never), position through 0x4f96c0.
std::vector<game::Vec3> Engine::subtarget_points(int shooter, int t) const {
    std::vector<game::Vec3> pts;
    const ShipInst& s = ships_[size_t(shooter)];
    const ShipInst& z = ships_[size_t(t)];
    const auto& st0 = s.subtarget;
    // the original compares pointers to resource/system (0x4f9440): a subtarget of another ship never matches
    bool sub_ok = (st0.type == 1 || st0.type == 2) && st0.owner == t;
    if (st0.type == 1) sub_ok = sub_ok && st0.idx >= 0 && size_t(st0.idx) < z.power.res.size() && !(z.power.res[size_t(st0.idx)].dflags & 0x400);
    if (st0.type == 2) sub_ok = sub_ok && st0.idx >= 0 && size_t(st0.idx) < z.power.systems.size() && !(z.power.systems[size_t(st0.idx)].flags & 0x400);
    if (!sub_ok) return pts;
    const auto& zf = z.flight;
    const game::Vec3 me = s.flight.pos;
    const game::Vec3 rel = game::mat_tvec(zf.rot, {me[0] - zf.pos[0], me[1] - zf.pos[1], me[2] - zf.pos[2]});
    const int ip = game::nearest_attack_point(z.attack_points, rel);
    if (ip < 0) return pts;
    for (const auto& st : z.attack_points[size_t(ip)].subs) {
        if (st.kind != st0.type) continue;
        if ((st.kind == 1 ? game::sub_target_resource(st, z.power) : st.index) != st0.idx) continue;
        game::Vec3 l{};
        if (!game::sub_target_local(st, z.power, z.res_areas, z.sys_areas, z.model, l)) continue;
        const game::Vec3 w = game::mat_vec(zf.rot, l);
        pts.push_back({zf.pos[0] + w[0], zf.pos[1] + w[1], zf.pos[2] + w[2]});
    }
    return pts;
}

game::FlightFlags Engine::flight_flags(int ship) const {
    game::FlightFlags f;
    const auto& sh = ships_[size_t(ship)];
    f.disabled = sh.combat.disabled;   // ship+0x1cc & 0x400
    f.immovable = sh.immovable;        // controller +0x12c & 0x100000
    for (size_t j = 0; j < ships_.size(); ++j) {
        if (ships_[j].combat.tractor_target != ship) continue;
        f.towed = true;   // ship+0x4bc
        Engine* self = const_cast<Engine*>(this);   // the hook writes controller+0x150 and releases the beam (0x528640)
        f.tow = [self, ship, own = int(j)](const game::Vec3& p) { return self->tow_position(ship, own, p); };
    }
    return f;
}

// 0x4df940 for the ship `ship`, towed by `own` (ship+0x4bc). Frame and factor from 0x4e03e0 (target position before the step), pulling power
// 0x4e0ea0 as in the grab check. Fixed tick: dt > 0.5 does not occur in the port; flags 0x9800000 of the tower ≈ warp sequence.
game::Vec3 Engine::tow_position(int ship, int own, const game::Vec3& proposed) {
    auto& t = ships_[size_t(ship)];
    auto& o = ships_[size_t(own)];
    const double dt = 1.0 / game::kTicksPerSecond;   // 0x4a9b60
    const game::TractorFrame fr = game::tractor_frame(o.flight, processed_before(ships_, ship, own), dt);
    const double factor = game::tractor_factor(t.flight.pos, fr.rot, fr.pos, double(float(o.radius)));   // 0x4e0950
    const bool rigid = dt > game::kTowRigidDt || warp_running(own);   // 0x4dfb1c, 0x4dfb36
    const auto pull = [&] { return tractor_pull_now(ships_, ship, own, player_); };
    const game::TowResult r = game::tow_step(proposed, t.flight.pos, fr, factor, pull, o.combat.tractor_hold, dt, rigid, o.combat.tow_local);
    if (r.release) tractor_release(own);   // 0x528640
    return r.pos;
}

void Engine::drag_tractored() {
    for (size_t i = 0; i < ships_.size(); ++i) {
        auto& me = ships_[i];
        if (me.combat.tractor_target < 0) continue;
        if (!me.combat.alive || me.system != ships_[size_t(me.combat.tractor_target)].system) { me.combat.tractor_target = -1; tractor_beam_remove(int(i)); continue; }
    }
}

} // namespace sfa::engine
