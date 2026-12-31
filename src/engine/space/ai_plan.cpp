// Plan tree AI for the command "attack": one game::PlanAgent per AI ship, root PRoot
// (0x4a5380), leaf rules from the existing steps in game/ai_steer. The earlier simplified
// steering (assumption K01) has been removed since 2026-11-25. Missing rule factories stay empty; the setup then writes "not implemented" into the agent log.
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "game/ai_steer.hpp"
#include "game/ai_conditions.hpp"
#include "game/ai_learning.hpp"
#include <numbers>

namespace sfa::engine {

namespace {
constexpr double kDt = 1.0 / game::kTicksPerSecond;   // dt of the rule steps (0x4a9b60)
constexpr size_t kLogKeep = 200;                      // log lines per agent in the debug window
// candidates of target choice 0x4ff6c0 (description at shoot_choice in step_ai_plan); online = 0x525900/0x525920 per bank
template <class Online>
game::ShootChoice pick_shoot_choice(const ShipList& ships, int i, uint32_t mask, double now, Online online) {
    const ShipInst& s = ships[size_t(i)];
    std::vector<game::ShootCandidate> cands;
    for (size_t k = 0; k < ships.size(); ++k) {
        const ShipInst& tg = ships[k];
        if (int(k) == i || game::name_equal(tg.name, "external camera")) continue;
        if (std::find(s.enemies.begin(), s.enemies.end(), int(k)) == s.enemies.end()) continue;
        if (tg.deleted || !tg.combat.alive || tg.system != s.system) continue;
        const game::Vec3 me{double(float(s.flight.pos[0])), double(float(s.flight.pos[1])), double(float(s.flight.pos[2]))};
        const game::Vec3 pt{double(float(tg.flight.pos[0])), double(float(tg.flight.pos[1])), double(float(tg.flight.pos[2]))};
        game::ShootCandidate c;
        c.idx = int(k);
        c.gap_sq = game::surface_gap_sq(s.flight.pos, tg.flight.pos, s.radius, tg.radius);
        c.dist_sq = (pt[0] - me[0]) * (pt[0] - me[0]) + (pt[1] - me[1]) * (pt[1] - me[1]) + (pt[2] - me[2]) * (pt[2] - me[2]);
        c.disable_mark = std::find(s.disable_marks.begin(), s.disable_marks.end(), int(k)) != s.disable_marks.end();
        if (mask & 1) {
            std::vector<bool> on(s.combat.phaser_banks.size());
            for (size_t b = 0; b < on.size(); ++b) on[b] = online(s, false, int(b));
            // 0x4ff470: bit 4 bow list (+0x118/+0x11c) first, bit 8 rear list (+0x108/+0x10c); the first ready bank in the arc is enough
            c.phaser_ready = ((mask & 4) && game::pick_bank(s.combat.phaser_banks, s.flight, pt, now, true, on) >= 0) ||
                             ((mask & 8) && game::pick_bank(s.combat.phaser_banks, s.flight, pt, now, false, on) >= 0);
        }
        if ((mask & 2) && s.combat.torpedoes > 0) {
            std::vector<bool> on(s.combat.photon_banks.size());
            for (size_t b = 0; b < on.size(); ++b) on[b] = online(s, true, int(b));
            // 0x4ff010: bit 4 forward tubes (+0x120/+0x124), bit 8 aft tubes (+0x110/+0x114)
            c.torpedo_ready = ((mask & 4) && game::pick_bank(s.combat.photon_banks, s.flight, pt, now, true, on) >= 0) ||
                              ((mask & 8) && game::pick_bank(s.combat.photon_banks, s.flight, pt, now, false, on) >= 0);
        }
        cands.push_back(c);
    }
    return game::pick_shoot_target(cands, mask, s.combat.disable_mode);
}
}  // namespace

game::TrackView Engine::track_view(int observer, int target) const {
    const ShipInst& o = ships_[size_t(observer)];
    const ShipInst& t = ships_[size_t(target)];
    game::TrackView v;
    v.pos = t.flight.pos;   // node+0xbc
    v.rot = t.flight.rot;   // node+0x68
    v.motion = game::estimate_motion(t.flight.pos, t.flight.rot, t.flight.vel, t.hist_pos[0], t.hist_pos[1], t.hist_rot[0], 50, 50);   // 0x4f0bb0
    v.cloaked = (t.cloak & 4) != 0;   // 0x4716f4
    v.shield_flash = t.shield_flash && !t.shield_flash->flashes.empty();   // 0x4716fd: hull +0x278 and list +8
    v.observer_is_camera = o.camera;  // 0x471704: stricmp(name, "external camera"), in the port the camera object
    v.observer_first = processed_before(ships_, observer, target);   // 0x4f3940
    double d2 = 0;   // 0x4bbd20: node positions as float, computation in double
    for (size_t k = 0; k < 3; ++k) {
        const double dk = double(float(t.flight.pos[k])) - double(float(o.flight.pos[k]));
        d2 += dk * dk;
    }
    v.distance = std::sqrt(d2);
    return v;
}

const game::TrackRecord* Engine::plan_track(int ship) {
    const int t = ships_[size_t(ship)].ai_target;
    if (t < 0 || size_t(t) >= ships_.size()) return nullptr;
    auto& list = plan_tracks_[ship];
    auto it = list.find(t);
    if (it == list.end())   // 0x4aaaac: create anew (0x470db0)
        it = list.emplace(t, game::track_record_create(track_view(ship, t), ai_frame_, kDt)).first;
    else if (it->second.frame != ai_frame_)   // 0x4a2647: only once per frame
        game::track_record_update(it->second, track_view(ship, t), ai_frame_, kDt, ai_rng_);
    return &it->second;
}

const game::TrackRecord* Engine::plan_track_of(int ship, int target) const {
    const auto it = plan_tracks_.find(ship);
    if (it == plan_tracks_.end()) return nullptr;
    const auto jt = it->second.find(target);
    return jt == it->second.end() ? nullptr : &jt->second;
}

const game::PlanAgent* Engine::plan_agent(int ship) const {
    const auto it = plan_agents_.find(ship);
    return it == plan_agents_.end() ? nullptr : it->second.get();
}

game::ManeuverRules Engine::maneuver_rules(int i) {
    game::ManeuverRules m;
    const ShipInst& sh = ships_[size_t(i)];
    // target = agent+0x54 (ai_target), read anew on every step. Position/rotation/motion of the target come from the detection record of the agent
    // (0x4aaa70 → 0x4a2620 position +0x48, 0x4af800 rotation +0xa8, 0x4af770 motion +0x60 in ship space).
    auto trk = [this, i]() { return plan_track(i); };
    auto tgt = [this, i]() -> const ShipInst* {
        const int t = ships_[size_t(i)].ai_target;
        return t >= 0 && size_t(t) < ships_.size() ? &ships_[size_t(t)] : nullptr;
    };
    m.ship_name = sh.name;
    m.difficulty = ai_difficulty();   // [0x5c9cbc]
    m.radius_sum = [this, i, tgt] { const ShipInst* t = tgt(); return double(float(ships_[size_t(i)].radius + (t ? t->radius : 0.0))); };
    m.target_radius = [tgt] { const ShipInst* t = tgt(); return t ? double(float(t->radius)) : 0.0; };
    m.top_speed = [this, i] { return ai_max_speed(ships_[size_t(i)]); };
    // 0x4c3130: arc speed min(vmax 0x4c31b0, sin(+0x2d0)·d·2, sin(+0x2d4)·d·2) ([0x5a6e30] = 2), +0x2d0/+0x2d4 float
    m.arc_speed = [this, i](double d) {
        const ShipInst& s = ships_[size_t(i)];
        double v = ai_max_speed(s);
        for (int k = 0; k < 2; ++k)
            v = std::min(v, std::sin(double(float(s.def.max_angular_velocity[size_t(k)] * game::kShpVelScale))) * d * 2.0);
        return v;
    };
    m.target_name = [&] { const ShipInst* t = tgt(); return t ? t->name : std::string(); }();
    m.own_pos = [this, i] { return ships_[size_t(i)].flight.pos; };
    m.target_pos = [tgt] { const ShipInst* t = tgt(); return t ? t->flight.pos : game::Vec3{0, 0, 0}; };

    // REvasiveDive 0x4cd520, step 0x4ccdd0. Waiting time w = 0x471e70 per step (0x4cd13a): game::evasive_dive_wait.
    m.evasive_dive = [this, i, trk](double r, double u, game::SteerOut out) {
        return game::rule_leaf("REvasiveDive", [this, i, trk, r, u, out](game::RuleNode& n) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kDone1;
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;   // +0x300 · 0,5 (0x5a7370)
            const double wait = game::evasive_dive_wait(s.power.find("Cloak") >= 0, s.cloak, s.cloak_alpha, s.def.min_recloak,
                                                        s.time_uncloaked, kDt);
            const game::EvasiveDiveStep st = game::evasive_dive_step(s.flight.pos, t->pos, game::mat_vec(t->rot, t->vel),   // V_t = M_t·v_t (0x4715e0)
                                                                     r, u, kDt, ai_max_speed(s), acc, wait, n.status == game::rule::kFresh);
            out->pos = st.pos; out->dir = st.dir;
            return st.status;
        });
    };
    // REvasiveVeer 0x4cf5d0, step 0x4cd800: acc = +0x300 (without factor), vmax = 0x4c31b0, cloak = cloaking device +0x368
    m.evasive_veer = [this, i, trk](double d, double theta, double v, double dist, game::SteerOut out) {
        auto state = std::make_shared<game::EvasiveVeerState>();
        return game::rule_leaf("REvasiveVeer", [this, i, trk, d, theta, v, dist, out, state](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kDone1;
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale));
            const game::EvasiveVeerStep st = game::evasive_veer_step(*state, s.flight.pos, t->pos, t->rot, d, theta, v, dist, kDt,
                                                                     ai_max_speed(s), acc, s.power.find("Cloak") >= 0);
            out->pos = st.pos; out->dir = st.dir; out->side = st.side;
            return st.status;
        });
    };
    // RStopAndFace 0x4eae90, step 0x4ea600: a = +0x300 · 0.5 (0x5a7370), vmax = 0x4c31b0, V_e = M_e·v_e (0x4715e0), forward = column 2
    // (0x470be0), radii +0x3b0 (target through A1 raw), turn limits 0.5·(+0x2d0 + +0x2d4) and +0x2e8 (0x4ec850–0x4ec86c). Result always 3.
    m.stop_and_face = [this, i, trk, tgt](double d, game::SteerOut out) {
        return game::rule_leaf("RStopAndFace", [this, i, trk, tgt, d, out](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            const ShipInst* ts = tgt();
            if (!t || !ts) return game::rule::kRunning;   // Port: without a target no output (the original then reads null, open)
            const ShipInst& s = ships_[size_t(i)];
            const auto& f = s.flight;
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
            const double wmax = (double(float(s.def.max_angular_velocity[0] * game::kShpVelScale)) +
                                 double(float(s.def.max_angular_velocity[1] * game::kShpVelScale))) * 0.5;
            const double wacc = double(float(s.def.max_angular_acceleration[0] * game::kShpAccScale));
            const game::StopAndFaceStep st = game::stop_and_face_step(
                f.pos, game::mat_vec(f.rot, f.vel), double(float(s.radius)), t->pos, game::mat_vec(t->rot, t->vel), double(float(ts->radius)),
                {f.rot[2], f.rot[5], f.rot[8]}, d, kDt, ai_max_speed(s), acc, wmax, wacc);
            if (st.unset)
                if (auto it = plan_agents_.find(i); it != plan_agents_.end())
                    it->second->log.push_back("not implemented: 0x4ec480 at equal speed (0x47f8f0 leaves gap/time unset)");
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;
        });
    };
    // RSpinAt 0x4ed340, step 0x4ecae0: target through the detection record (0x4aaa70 → 0x4a2620), writes desired v/desired ω, result always 3.
    m.spin_at = [this, i, trk] {
        return game::rule_leaf("RSpinAt", [this, i, trk](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (the original then reads null, open)
            ShipInst& s = ships_[size_t(i)];
            game::spin_at_step(s.flight, s.def, t->pos, kDt);
            return game::rule::kRunning;   // 0x4ed22a
        });
    };
    // RStickToTargetShip 0x4d3df0, step 0x4d3200: inputs like RStopAndFace (0x4d33ba–0x4d346e, target through 0x482750 → 0x4aaa70).
    // The step only reads A0–A2 (0x4d3229–0x4d3244); v, a, b from the plan stay without effect. Result 1 only at level 0.
    m.stick_to_target = [this, i, trk, tgt](double r, double, int, int, game::SteerOut out) {
        return game::rule_leaf("RStickToTargetShip", [this, i, trk, tgt, r, out](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            const ShipInst* ts = tgt();
            if (!t || !ts) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const auto& f = s.flight;
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
            const double wmax = (double(float(s.def.max_angular_velocity[0] * game::kShpVelScale)) +
                                 double(float(s.def.max_angular_velocity[1] * game::kShpVelScale))) * 0.5;
            const double wacc = double(float(s.def.max_angular_acceleration[0] * game::kShpAccScale));
            const game::StickToTargetStep st = game::stick_to_target_step(
                f.pos, game::mat_vec(f.rot, f.vel), double(float(s.radius)), t->pos, game::mat_vec(t->rot, t->vel), double(float(ts->radius)),
                {f.rot[2], f.rot[5], f.rot[8]}, r, kDt, ai_max_speed(s), acc, wmax, wacc, ai_difficulty());
            if (st.unset)
                if (auto it = plan_agents_.find(i); it != plan_agents_.end())
                    it->second->log.push_back("not implemented: 0x4ec480 at equal speed (0x47f8f0 leaves gap/time unset)");
            out->pos = st.pos; out->dir = st.dir;
            return st.done ? game::rule::kDone1 : game::rule::kRunning;
        });
    };
    // REvasiveEscape 0x4d5f80, step 0x4d52d0 (helper step 0x4d3fa0): target through 0x4aaa70, vmax = 0x4c31b0, ω = +0x2c4… (float),
    // angular acceleration +0x2e8/+0x2ec and acceleration +0x2f8…+0x300 (.SHP · 400, float). Rule state +0x2c/+0x44/+0x48.
    m.evasive_escape = [this, i, trk](int a, int b, double c, game::SteerOut out) {
        auto state = std::make_shared<game::EvasiveEscapeState>();
        return game::rule_leaf("REvasiveEscape", [this, i, trk, a, b, c, out, state](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const auto& f = s.flight;
            game::Vec3 aa{}, la{}, w{};
            for (size_t k = 0; k < 3; ++k) {
                aa[k] = double(float(s.def.max_angular_acceleration[k] * game::kShpAccScale));
                la[k] = double(float(s.def.max_acceleration[k] * game::kShpAccScale));
                w[k] = double(float(f.ang[k]));
            }
            const game::EvasiveEscapeStep st = game::evasive_escape_step(*state, a, b, c, f.pos, f.rot, f.vel, w, t->pos, t->rot,
                                                                         game::mat_vec(t->rot, t->vel), kDt, ai_max_speed(s), aa, la,
                                                                         ai_rng_);
            out->pos = st.pos; out->dir = st.dir;
            return st.status;
        });
    };
    // RFlySpiralFrom 0x4b7640, step 0x4b64c0: target through 0x4aaa70 (position 0x4a2620), vmax = 0x4c31b0, axis rule+0x2c.
    // The original reads motion 0x4af770 and rotation 0x4af800 of the target but does not use them ([ebp-0x304]).
    m.fly_spiral_from = [this, i, trk](const game::Vec3& axis, double a, double b, double r, game::SteerOut out) {
        auto state = std::make_shared<game::Vec3>(game::Vec3{0, 0, 0});
        return game::rule_leaf("RFlySpiralFrom", [this, i, trk, axis, a, b, r, out, state](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const game::FlySpiralStep st = game::fly_spiral_step(*state, axis, s.flight.pos, t->pos, kDt, ai_max_speed(s), a, b, r);
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;
        });
    };
    // RPrepareFlybyApproachC 0x4b8d80, step 0x4b77f0: target through 0x4aaa70 (position 0x4a2620), vmax = 0x4c31b0, acc = +0x300 (float),
    // arc speed 0x4c3130, ring 0x471ef0 (rule+0x2c). The original shares output 2 (estimated time of arrival) with TimeToDecloak,
    // which discards it; the engine therefore does not pass it on.
    m.prepare_flyby = [this, i, trk, arc = m.arc_speed](const game::Vec3& p, game::SteerOut out) {
        auto ring = std::make_shared<game::ClosingRing>();
        return game::rule_leaf("RPrepareFlybyApproachC", [this, i, trk, arc, p, out, ring](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale));
            const game::PrepareFlybyStep st = game::prepare_flyby_step(*ring, p, s.flight.pos, t->pos, kDt, ai_max_speed(s), acc, arc);
            out->pos = st.pos; out->dir = st.dir;
            return st.status;
        });
    };
    // RFlyToAttackSite 0x4d14e0, step 0x4cfa30: target through 0x4aaa70 (position 0x4a2620, matrix 0x4af800), vmax = 0x4c31b0,
    // acc = +0x300 (float), arc speed 0x4c3130, ring 0x471ef0 (rule+0x2c, created in the constructor). Output 2 (arrival time) as with
    // RPrepareFlybyApproachC not passed on.
    m.fly_to_attack_site = [this, i, trk, arc = m.arc_speed](double far, double near, const game::Vec3& p, game::SteerOut out) {
        auto ring = std::make_shared<game::ClosingRing>();
        return game::rule_leaf("RFlyToAttackSite", [this, i, trk, arc, far, near, p, out, ring](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale));
            const game::FlyToAttackSiteStep st = game::fly_to_attack_site_step(*ring, p, t->rot, s.flight.pos, t->pos, far, near, kDt,
                                                                               ai_max_speed(s), acc, arc);
            out->pos = st.pos; out->dir = st.dir;
            return st.status;
        });
    };
    // RDiveToSide 0x4d6f00, step 0x4d6130: target through 0x4aaa70 (position 0x4a2620, matrix 0x4af800), vmax = 0x4c31b0, rule state +0x2c
    m.dive_to_side = [this, i, trk](double r, game::SteerOut out) {
        auto side = std::make_shared<game::Vec3>(game::Vec3{0, 0, 0});
        return game::rule_leaf("RDiveToSide", [this, i, trk, r, out, side](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const game::DiveToSideStep st = game::dive_to_side_step(*side, r, s.flight.pos, t->pos, t->rot, kDt, ai_max_speed(s));
            out->pos = st.pos; out->dir = st.dir;
            return st.status;
        });
    };
    // 0x489b07–0x489b1c: node radii target+0xfc → +0x30 and own (ship+0x3b0 = node+0x30, 0x51337f), each float, sum double
    m.node_radius_sum = [this, i, tgt] {
        const ShipInst* t = tgt();
        return (t ? double(float(t->radius)) : 0.0) + double(float(ships_[size_t(i)].radius));   // Port: without a target only the own one
    };
    // RBuzzAroundShip 0x4b5130, step 0x4b42f0: target through 0x4aaa70 (position 0x4a2620), arc speed 0x4c3130(d), vmax 0x4c31b0,
    // acc = +0x300 · 0.5 ([0x5a6e28]), clock timeGetTime (0x5520a0), random ran2 0x47abe0
    m.buzz_around_ship = [this, i, trk, arc = m.arc_speed](double d, game::SteerOut out) {
        auto state = std::make_shared<game::BuzzAroundState>();
        return game::rule_leaf("RBuzzAroundShip", [this, i, trk, arc, d, out, state](game::RuleNode& n) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
            const game::OrbitStep st = game::buzz_around_ship_step(*state, n.status == game::rule::kFresh, now_, ai_rng_, s.flight.pos,
                                                                   t->pos, d, arc(d), kDt, ai_max_speed(s), acc);
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;   // 0x4b4ef5: always 3
        });
    };
    // RBuzzAroundPoint 0x4b61e0, step 0x4b5310: like RBuzzAroundShip around the fixed point P, step counter instead of clock
    m.buzz_around_point = [this, i, arc = m.arc_speed](const game::Vec3& p, double d, game::SteerOut out) {
        auto state = std::make_shared<game::BuzzAroundState>();
        return game::rule_leaf("RBuzzAroundPoint", [this, i, arc, p, d, out, state](game::RuleNode& n) {
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;   // +0x300 · [0x5a6e28]
            const game::OrbitStep st = game::buzz_around_point_step(*state, n.status == game::rule::kFresh, ai_rng_, s.flight.pos, p, d,
                                                                    arc(d), kDt, ai_max_speed(s), acc);
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;   // 0x4b5e64: always 3
        });
    };
    // 0x4a1fe6/0x4a1ff4: position from the detection record of the agent for the target (0x4aaa70 → 0x4a2620, +0x48), once at the setup
    m.tracked_target_pos = [trk] {
        const game::TrackRecord* t = trk();
        return t ? t->pos : game::Vec3{0, 0, 0};   // Port: without a target (0,0,0) (open; plan node 20 does not choose without a target)
    };
    // RCanSee 0x4ba710, step 0x4ba6c0: controller 0x482750(own) → 0x4aaf00(target); visible → 1, otherwise 3 (cmp 1, sbb, and 2, inc)
    m.can_see = [tgt, trk] {
        return game::rule_leaf("RCanSee", [tgt, trk](game::RuleNode&) {
            const game::TrackRecord* r = trk();
            const bool sees = game::agent_sees(tgt() != nullptr, true, false, false, [r] { return r && !r->seen ? r->ticks : 0; });
            return sees ? game::rule::kDone1 : game::rule::kRunning;
        });
    };
    // RCruise 0x4ea490, step 0x4ea180: straight ahead with vmax (0x4c31b0); log "RCruise RUNNING" (0x54d790) omitted
    m.cruise = [this, i](game::SteerOut out) {
        return game::rule_leaf("RCruise", [this, i, out](game::RuleNode&) {
            const ShipInst& s = ships_[size_t(i)];
            const game::OrbitStep st = game::cruise_step(s.flight.pos, {s.flight.rot[2], s.flight.rot[5], s.flight.rot[8]}, ai_max_speed(s), kDt);
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;
        });
    };
    // RFindClosestNearbyPlanet 0x4ea010, step 0x4e9f80 → 0x4e9d50: bodies (kind 1/3/4 = PLAN/MOON/SUN, belts excluded) of the own system,
    // position node+0xbc (float); result into the body node (0x4a8080), found → 1, otherwise 2
    m.find_closest_planet = [this, i](double r, std::shared_ptr<int> body) {
        return game::rule_leaf("RFindClosestNearbyPlanet", [this, i, r, body](game::RuleNode&) {
            const ShipInst& s = ships_[size_t(i)];
            std::vector<game::Vec3> pos;
            std::vector<int> idx;
            if (const data::StarSystem* sy = system(s.system))
                for (size_t k = 0; k < sy->bodies.size(); ++k) {
                    const auto& b = sy->bodies[k];
                    if (b.kind == data::BodyKind::Belt) continue;
                    pos.push_back({double(b.pos[0]), double(b.pos[1]), double(b.pos[2])});
                    idx.push_back(int(k));
                }
            const int f = game::closest_body(s.flight.pos, pos, r);
            *body = f < 0 ? -1 : idx[size_t(f)];
            return f < 0 ? game::rule::kDone2 : game::rule::kDone1;
        });
    };
    // RHideFromShipBehindObject 0x4e9bb0(own, Z, K, B0, B1), step 0x4e52a0: E = own, T = track of Z (0x4aaa70 → 0x4a2620),
    // B = body K (+0x6c → +0xbc), r = body+0x30, s = own+0x3b0; Vt = track rotation · track motion (0x4af800 · 0x4af770), Ve = own+0x68 ·
    // +0xb0; result always 3. State 4 sets 0x4aa690(controller, K) (0x4e5302–0x4e530f): controller+0x78/+0x7c exempts the body from
    // evasion (0x4c0fc9); port: PlanAgent::object_body, checked in avoid_obstacles.
    m.hide_behind_object = [this, i, trk, arc = m.arc_speed](game::SteerOut out, std::shared_ptr<int> body) {
        return game::rule_leaf("RHideFromShipBehindObject", [this, i, trk, arc, out, body](game::RuleNode& n) {
            const ShipInst& s = ships_[size_t(i)];
            if (n.status == game::rule::kFresh)
                if (auto it = plan_agents_.find(i); it != plan_agents_.end()) it->second->set_object_body(*body);   // 0x4e530f
            const game::TrackRecord* t = trk();
            const data::StarSystem* sy = system(s.system);
            if (!t || !sy || *body < 0 || size_t(*body) >= sy->bodies.size()) return game::rule::kRunning;   // Port: without target/body no output
            const data::Body& b = sy->bodies[size_t(*body)];
            auto mul = [](const auto& m3, const auto& v) {
                return game::Vec3{double(m3[0]) * double(v[0]) + double(m3[1]) * double(v[1]) + double(m3[2]) * double(v[2]),
                                  double(m3[3]) * double(v[0]) + double(m3[4]) * double(v[1]) + double(m3[5]) * double(v[2]),
                                  double(m3[6]) * double(v[0]) + double(m3[7]) * double(v[1]) + double(m3[8]) * double(v[2])};
            };
            game::HideInputs in;
            in.p_e = s.flight.pos;
            in.p_t = t->pos;
            in.p_b = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2])};
            in.v_t = mul(t->rot, t->vel);
            in.v_e = mul(s.flight.rot, s.flight.vel);
            in.fwd = {s.flight.rot[2], s.flight.rot[5], s.flight.rot[8]};
            in.body_r = float(body_model_radius(b));
            in.own_3b0 = float(s.radius);
            in.own_300 = float(s.def.max_acceleration[2] * game::kShpAccScale);
            in.dt = kDt;
            in.vmax = ai_max_speed(s);
            in.arc_speed = arc;
            if (const auto st = game::hide_step(in)) { out->pos = st->pos; out->dir = st->dir; }
            return game::rule::kRunning;
        });
    };
    // RCantGetAwayFrom 0x4ba250, step 0x4b9d80: node speed +0xb8 = motion z (node+0xb0 + 8, float)
    m.cant_get_away = [this, i, trk] {
        auto state = std::make_shared<game::CantGetAwayState>();
        return game::rule_leaf("RCantGetAwayFrom", [this, i, trk, state](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;
            const ShipInst& s = ships_[size_t(i)];
            const game::Vec3 fwd{s.flight.rot[2], s.flight.rot[5], s.flight.rot[8]};
            return game::cant_get_away_step(*state, s.flight.pos, fwd, t->pos, kDt, ai_max_speed(s), double(float(s.flight.vel[2])));
        });
    };
    // RUpdateShipCoords 0x4cac20 (mode 3: turn limiter + evasion 0x4c0870, reference = node of the target), step 0x4ca510; controller bit 0x20000 off → limited
    m.update_coords = [this, i, tgt](game::SteerOut out) {
        return game::rule_leaf("RUpdateShipCoords", [this, i, tgt, out](game::RuleNode&) {
            ShipInst& s = ships_[size_t(i)];
            const ShipInst* t = tgt();
            game::Vec3 pos = out->pos, dir = out->dir;
            if (!s.camera && !game::name_equal(s.name, "external camera"))
                avoid_obstacles(i, t ? s.ai_target : -1, pos, dir);   // 0x4ca8b1–0x4ca8cd: mode bit 1 also with reference ≠ 0
            game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, t ? &t->flight.rot : nullptr);
            return game::rule::kRunning;
        });
    };
    m.max_acceleration = [this, i] { return double(float(ships_[size_t(i)].def.max_acceleration[2] * game::kShpAccScale)); };   // +0x300
    // RFlyToPointBehind 0x4af890, step 0x4ae2a0 (as in the FollowPlan): vmax = 0x4c31b0, a = +0x300 · 0.5; result always 3 (0x4af55d)
    m.fly_to_point_behind = [this, i, tgt](double d, double r, double v1, double v2, game::SteerOut out) {
        return game::rule_leaf("RFlyToPointBehind", [this, i, tgt, d, r, v1, v2, out](game::RuleNode&) {
            const ShipInst& s = ships_[size_t(i)];
            if (const ShipInst* t = tgt()) {
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
                const game::FollowStep g = game::fly_to_point_behind(s.flight.pos, t->flight.pos, t->flight.vel, t->flight.rot, d, r, v1, v2,
                                                                     kDt, ai_max_speed(s), acc);
                out->pos = g.pos;
                out->dir = g.dir;
            }
            return game::rule::kRunning;
        });
    };
    // RSlowToStop 0x4b94e0, step 0x4b8f40 as in wait_rules; result always 3 (0x4b9198)
    m.slow_to_stop = [this, i](double a, game::SteerOut out) {
        return game::rule_leaf("RSlowToStop", [this, i, a, out](game::RuleNode&) {
            const ShipInst& s = ships_[size_t(i)];
            if (!(s.hist_pos[1] == s.hist_pos[2] && s.hist_rot[0] == s.hist_rot[1])) {
                const game::FollowStep g = game::slow_to_stop(s.flight.pos, s.flight.vel, s.flight.rot, a, kDt);
                out->pos = g.pos;
                out->dir = g.dir;
            }
            return game::rule::kRunning;
        });
    };
    // RTractorShip 0x4ba590, step 0x4ba420: log 0x5cc2d8, check 0x4e0fd0(target, own). Success → 0x528d00(own, target, 1) and
    // 0x4324a0 → 0x52cff0 (toggle the tractor beam like the player key; a beam already running is released by this, as in the original).
    // The start in 0x52cff0 checks once more through 0x528470 with 0x4e0fd0 (double log lines as in the original).
    // Failure: 0x11 "TOO MASSIVE" 0x5cc294, 0x12 "TOO FAR" 0x5cc2b8, 0x13 "TOO FAST" 0x5cc274 (target, own), otherwise 0x5cc24c.
    // Result always 1 (0x4ba565). The vector (1, 0, −½) normalised · r (0x4ba499–0x4ba4e1) is computed but not used.
    m.tractor_ship = [this, i](double) {
        return game::rule_leaf("RTractorShip", [this, i](game::RuleNode&) {
            log_line("shipSetTractor called by AI.");
            ShipInst& s = ships_[size_t(i)];
            const int t = s.ai_target;
            if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kDone1;
            int reason = 0;
            if (!tractor_check(ships_, t, i, player_, [this](const std::string& l) { log_line(l); }, reason)) {   // 0x4e0fd0(target, own)
                const std::string tn = ships_[size_t(t)].name, on = s.name;
                if (reason == game::kTractorMassive) log_line(tn + " TOO MASSIVE for " + on + " to tractor.");      // 0x5cc294
                else if (reason == game::kTractorFar) log_line(tn + " TOO FAR for " + on + " to tractor.");         // 0x5cc2b8
                else if (reason == game::kTractorFast) log_line(tn + " TOO FAST for " + on + " to tractor.");       // 0x5cc274
                else log_line("UNRECOGNISED tractor result message");                                               // 0x5cc24c
                return game::rule::kDone1;
            }
            s.combat.target = t;   // 0x528d00(own, target, 1)
            toggle_tractor(i);     // 0x4324a0 → 0x52cff0
            return game::rule::kDone1;
        });
    };
    // RShootAtEnemies 0x4ffc00, step 0x4ffa30: target choice 0x4ff6c0 with mask 0xf over the enemy list (not agent+0x54); without both
    // flags nothing (0x4ffa88). With a target 0x528d00(own, target, 1), then 0x4ff9a0 (subtarget/attack point, ai_aim_point) and per flag
    // phaser (0x4f2860 or 0x4f20e0) and torpedo (0x4f25c0 or 0x4f2350). Result always 3 (0x4ffbea).
    m.shoot = [this, i] {
        return game::rule_leaf("RShootAtEnemies", [this, i](game::RuleNode&) {
            const game::ShootChoice c = pick_shoot_choice(ships_, i, 0xf, double(now_),
                                                          [this](const ShipInst& o, bool sec, int b) { return weapon_bank_online(o, sec, b) && !bank_res_detached(o, sec, b); });
            if ((!c.phaser && !c.torpedo) || c.idx < 0) return game::rule::kRunning;
            ships_[size_t(i)].combat.target = c.idx;
            game::Vec3 aim{};
            if (!ai_aim_point(i, c.idx, aim)) return game::rule::kRunning;
            if (c.phaser) fire_phasers(i, &aim);
            if (c.torpedo) fire_photon(i, &aim);
            return game::rule::kRunning;
        });
    };
    // RWaitNSeconds 0x4cf910, step 0x4cf8a0: ftol(s · 1000) ms clock (0x5520a0 = engine clock), start at state 4; 3 while shorter, otherwise 1
    m.wait_seconds = [this](double sec) {
        auto t0 = std::make_shared<uint32_t>(0);
        const uint32_t ms = uint32_t(int(sec * 1000.0));
        return game::rule_leaf("RWaitNSeconds", [this, t0, ms](game::RuleNode& n) {
            if (n.status == game::rule::kFresh) *t0 = now_;
            return now_ - *t0 < ms ? game::rule::kRunning : game::rule::kDone1;
        });
    };
    // RWithinRange 0x4b9c50, step 0x4b9a60
    m.within_range = [this, i, trk](double r) {
        return game::rule_leaf("RWithinRange", [this, i, trk, r](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            return t ? game::within_range_step(ships_[size_t(i)].flight.pos, t->pos, r) : game::rule::kRunning;
        });
    };
    // RCloakShip 0x4719f0 / RUncloakShip 0x471d10 (steps 0x4719c0 / 0x471ce0): only set the cloak wish on the agent (+0x12c bits
    // 0x40000/0x80000, 0x472250/0x472270) and report 1. It is carried out by MonitorCloaking 0x4722b0 (root setup).
    auto agent_flags = [this, i]() -> uint32_t* {
        const auto it = plan_agents_.find(i);
        return it == plan_agents_.end() ? nullptr : &it->second->flags;
    };
    m.cloak = [agent_flags] {
        return game::rule_leaf("RCloakShip", [agent_flags](game::RuleNode&) {
            if (uint32_t* f = agent_flags()) game::want_cloak(*f);
            return game::rule::kDone1;
        });
    };
    m.uncloak = [agent_flags] {
        return game::rule_leaf("RUncloakShip", [agent_flags](game::RuleNode&) {
            if (uint32_t* f = agent_flags()) game::want_uncloak(*f);
            return game::rule::kDone1;
        });
    };
    // RStickToAttackSite 0x4d3060, step 0x4d16b0: target through 0x4aaa70 (position 0x4a2620, matrix 0x4af800), acc = +0x300 (float),
    // vmax = 0x4c31b0, arc speed 0x4c3130(r), cloaking device +0x368, decloak wish 0x472270 on the agent (+0x408)
    m.stick_to_attack_site = [this, i, trk, agent_flags, arc = m.arc_speed](double far, double r, const game::Vec3& p, game::SteerOut out) {
        return game::rule_leaf("RStickToAttackSite", [this, i, trk, agent_flags, arc, far, r, p, out](game::RuleNode&) {
            const game::TrackRecord* t = trk();
            if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
            const ShipInst& s = ships_[size_t(i)];
            const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale));
            const game::StickToAttackSiteStep st = game::stick_to_attack_site_step(p, t->rot, s.flight.pos, t->pos, far, r, kDt,
                                                                                   ai_max_speed(s), acc, s.power.find("Cloak") >= 0, arc);
            if (st.uncloak)
                if (uint32_t* f = agent_flags()) game::want_uncloak(*f);
            out->pos = st.pos; out->dir = st.dir;
            return st.status;
        });
    };
    // RCloakShipWhenNotFacing 0x471bb0(own, target), step 0x471b50: if the target is sideways (0x470800, game::sideways_to; target position
    // directly +0xfc → +0xbc, not the track), cloak wish 0x472250, log "Cloak - CloseToSideways SUCCEEDED" (0x5c9acc), 1; otherwise 3.
    // The target is the agent's target at the setup.
    m.cloak_when_not_facing = [this, i, agent_flags] {
        const int t = ships_[size_t(i)].ai_target;
        return game::rule_leaf("RCloakShipWhenNotFacing", [this, i, t, agent_flags](game::RuleNode&) {
            if (t < 0) return game::rule::kRunning;   // Port: without a target no check
            const ShipInst& s = ships_[size_t(i)];
            const game::Vec3 fwd{s.flight.rot[2], s.flight.rot[5], s.flight.rot[8]};
            if (!game::sideways_to(fwd, s.flight.pos, ships_[size_t(t)].flight.pos)) return game::rule::kRunning;
            if (uint32_t* f = agent_flags()) game::want_cloak(*f);
            if (auto it = plan_agents_.find(i); it != plan_agents_.end()) it->second->log.emplace_back("Cloak - CloseToSideways SUCCEEDED");
            return game::rule::kDone1;
        });
    };
    // attack point agent+0xc8: 0x48e650 copies its position (point +0, ship space); attack_site turns it with the orientation of the target
    // (0x48d6d4–0x48d729: target node+0x68 as double, 0x4715e0 = rows · point). Without a point the original would read from address 0.
    auto site_local = [this, i]() -> std::optional<game::Vec3> {
        auto it = plan_agents_.find(i);
        if (it == plan_agents_.end() || it->second->attack_site < 0) return std::nullopt;
        const ShipInst& z = ships_[size_t(it->second->attack_site_ship)];
        if (size_t(it->second->attack_site) >= z.attack_points.size()) return std::nullopt;
        return z.attack_points[size_t(it->second->attack_site)].p;
    };
    auto site_missing = [this, i] {
        if (auto it = plan_agents_.find(i); it != plan_agents_.end())
            it->second->log.emplace_back("not implemented: attack point agent+0xc8 missing (original reads address 0, 0x48e650)");
        return game::Vec3{0, 0, 0};
    };
    m.attack_site_local = [site_local, site_missing] { const auto p = site_local(); return p ? *p : site_missing(); };
    m.attack_site = [this, i, site_local, site_missing] {
        const auto p = site_local();
        const int z = ships_[size_t(i)].ai_target;
        if (!p || z < 0) return site_missing();
        const auto& r = ships_[size_t(z)].flight.rot;
        const game::Vec3& v = *p;
        return game::Vec3{double(r[1]) * v[1] + double(r[0]) * v[0] + double(r[2]) * v[2],    // 0x4715fb–0x47165b
                          double(r[4]) * v[1] + double(r[3]) * v[0] + double(r[5]) * v[2],
                          double(r[7]) * v[1] + double(r[6]) * v[0] + double(r[8]) * v[2]};
    };
    // TimeToDecloak 0x472120(own, 0), step 0x4720f0: computes the cloak waiting time 0x471e70 and discards it (fstp st(0)); always 3.
    m.time_to_decloak = [] {
        return game::rule_leaf("TimeToDecloak", [](game::RuleNode&) { return game::rule::kRunning; });
    };
    // RTractorFight1 0x4c42b0, step 0x4c34c0: target = argument (agent+0x54), without a target the tractor target ship+0x4b8; without both result 1.
    // Target through 0x4aaa70 (position 0x4a2620, rotation 0x4af800), vmax 0x4c31b0, dt 0x4a9b60, firepower 0x4c3320(own, 4/8),
    // turn values +0x2d0 + +0x2d4 (MaxAngularVelocity x+y · 20) and +0x2e8 + +0x2ec (MaxAngularAcceleration x+y · 400), each float.
    // 0x482750(own) is called but its result is not used (0x4c359d).
    m.tractor_fight1 = [this, i](game::SteerOut out) {
        auto state = std::make_shared<game::TractorFight1State>();
        return game::rule_leaf("RTractorFight1", [this, i, out, state](game::RuleNode&) {
            const ShipInst& s = ships_[size_t(i)];
            int z = s.ai_target;
            if (z < 0 || size_t(z) >= ships_.size()) z = s.combat.tractor_target;   // 0x4c3853: ship+0x4b8
            if (z < 0 || size_t(z) >= ships_.size()) return game::rule::kDone1;    // 0x4c38c9
            const game::TrackRecord* t = nullptr;
            if (z == s.ai_target) {
                t = plan_track(i);
            } else {   // 0x4aaa70 with the tractor target: record like plan_track, only for this target
                auto& list = plan_tracks_[i];
                auto it = list.find(z);
                if (it == list.end()) it = list.emplace(z, game::track_record_create(track_view(i, z), ai_frame_, kDt)).first;
                else if (it->second.frame != ai_frame_) game::track_record_update(it->second, track_view(i, z), ai_frame_, kDt, ai_rng_);
                t = &it->second;
            }
            auto arc = [this, &s](bool secondary) {   // 0x4fd970 / 0x4fda50 as in fnc_target_input
                std::vector<game::ArcBank> v;
                const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
                for (size_t k = 0; k < banks.size(); ++k) {
                    game::ArcBank b;
                    b.fore = banks[k].fore;
                    if (bank_res_detached(s, secondary, int(k)) || !weapon_bank_online(s, secondary, int(k))) b.rest = -1;
                    else b.rest = double(now_) >= banks[k].ready_ms ? 0 : int(std::ceil(banks[k].ready_ms - double(now_)));
                    v.push_back(b);
                }
                return v;
            };
            const auto ph = arc(false), tb = arc(true);
            const int pd = int(uint16_t(int(s.def.primary_damage))), sd = int(uint16_t(int(s.def.secondary_damage)));
            const double front = game::arc_firepower(ph, tb, pd, sd, s.combat.torpedoes, 4);
            const double rear = game::arc_firepower(ph, tb, pd, sd, s.combat.torpedoes, 8);
            const double w = double(float(s.def.max_angular_velocity[0] * game::kShpVelScale)) +
                             double(float(s.def.max_angular_velocity[1] * game::kShpVelScale));
            const double a = double(float(s.def.max_angular_acceleration[0] * game::kShpAccScale)) +
                             double(float(s.def.max_angular_acceleration[1] * game::kShpAccScale));
            const game::TractorFight1Step st = game::tractor_fight1_step(*state, s.flight.pos, s.flight.rot, t->pos, t->rot, kDt,
                                                                         ai_max_speed(s), front, rear, pd + sd, w, a);
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;
        });
    };
    // RDiveToHit 0x4ede80, step 0x4ed4e0: target = A1 (plan target), position through 0x4aaa70 (0x4a2620), radii +0x3b0 (float), vmax 0x4c31b0,
    // dt 0x4a9b60, clock timeGetTime 0x5520a0 (in the port the engine clock), random 0x47abe0, impulse store +0x314 (flight.impulse).
    m.dive_to_hit = [this, i](game::SteerOut out) {
        auto state = std::make_shared<game::DiveToHitState>();
        return game::rule_leaf("RDiveToHit", [this, i, out, state](game::RuleNode&) {
            const game::TrackRecord* t = plan_track(i);
            if (!t) return game::rule::kRunning;   // Port: without a target no output (the original then reads through a null pointer)
            const ShipInst& s = ships_[size_t(i)];
            const ShipInst& z = ships_[size_t(s.ai_target)];
            const game::Vec3 imp{s.flight.impulse[0], s.flight.impulse[1], s.flight.impulse[2]};
            const game::DiveToHitStep st = game::dive_to_hit_step(*state, uint32_t(now_), ai_rng_, s.flight.pos, s.flight.rot, imp, t->pos,
                                                                  float(s.radius), float(z.radius), kDt, ai_max_speed(s));
            out->pos = st.pos; out->dir = st.dir;
            return game::rule::kRunning;   // 0x4edd2e: always 3
        });
    };
    // Set…FlagProcess (steps 0x4bb1e0 ff.): set the activity on the agent exclusively (mask 0xfffffe07), result 1.
    auto set_flag = [agent_flags](const char* name, uint32_t bit) {
        return [agent_flags, name, bit] {
            return game::rule_leaf(name, [agent_flags, bit](game::RuleNode&) {
                if (uint32_t* f = agent_flags()) game::set_activity(*f, bit);
                return game::rule::kDone1;
            });
        };
    };
    m.set_attacking_flag = set_flag("SetAttackingFlagProcess", game::agent_flag::kAttacking);                     // 0x4bb220
    m.set_fleeing_flag = set_flag("SetFleeingFlagProcess", game::agent_flag::kFleeing);                           // 0x4bb380
    m.set_loitering_flag = set_flag("SetLoiteringFlagProcess", game::agent_flag::kLoitering);                     // 0x4bb640
    m.set_fighting_tractoring_flag = set_flag("SetFightingTractoringFlagProcess", game::agent_flag::kFightingTractoring);   // 0x4bb7b0
    m.set_facing_and_shooting_flag = set_flag("SetFacingAndShootingFlagProcess", game::agent_flag::kFacingAndShooting);   // 0x4bb910
    // GoToRedAlertProcess 0x4bba70, step 0x4bba30: 0x52b3c0(ship, 0x20000), log "%s put at red alert" (0x5cc3f0), result 1
    m.red_alert = [this, i] {
        return game::rule_leaf("GoToRedAlertProcess", [this, i](game::RuleNode&) {
            ShipInst& s = ships_[size_t(i)];
            apply_alert(s, 0);
            s.alert_set = true;
            if (auto it = plan_agents_.find(i); it != plan_agents_.end()) it->second->log.push_back(s.name + " put at red alert");
            return game::rule::kDone1;
        });
    };
    // MakeEnemyProcess 0x4bbbf0: target at the setup (agent+0x54, 0x49af7b); step 0x4bbb90 sets it as controller target (0x4aa540),
    // enters it without disable bit into the enemy list (0x4aa7d0), reports "%s made an enemy of %s" (0x5cc41c: target, own ship) and ends with 1.
    m.make_enemy = [this, i] {
        const int t = ships_[size_t(i)].ai_target;
        return game::rule_leaf("MakeEnemyProcess", [this, i, t](game::RuleNode&) {
            ShipInst& s = ships_[size_t(i)];
            if (t >= 0) {
                s.ai_target = t;
                if (std::find(s.enemies.begin(), s.enemies.end(), t) == s.enemies.end()) s.enemies.push_back(t);
                s.disable_marks.erase(std::remove(s.disable_marks.begin(), s.disable_marks.end(), t), s.disable_marks.end());
            }
            if (auto it = plan_agents_.find(i); it != plan_agents_.end())
                it->second->log.push_back((t >= 0 ? ships_[size_t(t)].name : std::string("(null)")) + " made an enemy of " + s.name);
            return game::rule::kDone1;
        });
    };
    // Plan start HideBehindPlanet 0x4984a8–0x4984db: Z = agent+0x54 (plan+0x48 is always 0 in the evade setup 0x499040). 0x4aa540 sets the
    // controller target, 0x4aa7d0 enters Z without disable bit into the enemy list (like MakeEnemy above), 0x52b3c0(own, 0x20000) red alert (like root_start).
    m.engage_target = [this, i] {
        ShipInst& s = ships_[size_t(i)];
        const int t = s.ai_target;
        if (t >= 0) {
            if (std::find(s.enemies.begin(), s.enemies.end(), t) == s.enemies.end()) s.enemies.push_back(t);
            s.disable_marks.erase(std::remove(s.disable_marks.begin(), s.disable_marks.end(), t), s.disable_marks.end());
        }
        apply_alert(s, 0);
        s.alert_set = true;
    };
    return m;
}

int Engine::ai_difficulty() const { return game::ai_level_from_difficulty(opts_.flags & 0xe00u); }

game::ReplanInput Engine::replan_input(int i) {
    const ShipInst& s = ships_[size_t(i)];
    const ShipInst& z = ships_[size_t(s.ai_target)];
    game::ReplanInput in;
    in.difficulty = ai_difficulty();
    in.own_cloaked = (s.cloak & 4) != 0;                    // S+0x1cc & 4 (0x49a737)
    in.top_speed = ai_max_speed(s);                         // 0x4c31b0
    in.max_velocity = s.camera ? double(s.cam_max_speed) : double(float(s.def.max_velocity * game::kShpVelScale));   // S+0x2f4 (float)
    const game::Vec3 d{z.flight.pos[0] - s.flight.pos[0], z.flight.pos[1] - s.flight.pos[1], z.flight.pos[2] - s.flight.pos[2]};
    in.distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);   // 0x4c45b0: node positions +0xbc
    in.radius_own = float(s.radius);                        // +0x3b0
    in.radius_target = float(z.radius);
    // 0x4c46b0: position/motion/rotation of Z from the detection record of S, motion turned into the world (0x4715e0)
    in.threatened = [this, i] {
        const game::TrackRecord* r = plan_track(i);
        if (!r) return false;
        const ShipInst& me = ships_[size_t(i)];
        return game::target_threatens(me.flight.pos, game::mat_vec(me.flight.rot, me.flight.vel), r->pos, game::mat_vec(r->rot, r->vel), r->rot);
    };
    in.near_death = [this, i] { return game::near_death(ships_[size_t(i)].power); };   // 0x4c4c60
    // 0x4fda00 / 0x4fdae0: a bank with direction forward (0x4f05b0 / 0x4f0360: z of the bank direction after 0x4f15a0 ≥ 0 = Bank::fore)
    // and ready (0x4fd9e0 / 0x4fdac0: not severed (0x400), powered, lock time expired; part pointer +0x34 not read).
    auto ready = [this, i](bool secondary) {
        const ShipInst& me = ships_[size_t(i)];
        const auto& banks = secondary ? me.combat.photon_banks : me.combat.phaser_banks;
        for (size_t k = 0; k < banks.size(); ++k)
            if (banks[k].fore && !bank_res_detached(me, secondary, int(k)) && double(now_) >= banks[k].ready_ms && weapon_bank_online(me, secondary, int(k))) return true;
        return false;
    };
    in.phaser_ready = [ready] { return ready(false); };
    in.torpedo_ready = [ready] { return ready(true); };
    in.ship_name = s.name;
    return in;
}

// 0x488ad0 → 0x4780c0 → 0x478020: search the entry for the key, otherwise 0x4777f0 (loads ships\<folder>\<key>.lrn, 0x477a00).
const game::LearnData* Engine::lrn_entry(const ShipInst& own, const ShipInst& enemy, std::vector<std::string>* log) {
    const auto key = game::lrn_key(own.def.file, enemy.def.file);
    if (!key) {
        if (log) log->push_back("not implemented: learning key for ship names above 4 characters (0x488ad0, unset buffer bytes)");
        return nullptr;
    }
    std::string k = *key;
    for (auto& c : k) c = char(std::tolower(static_cast<unsigned char>(c)));
    auto it = lrn_cache_.find(k);
    if (it == lrn_cache_.end()) {
        std::string dir = own.def.id;
        for (auto& c : dir) c = char(std::tolower(static_cast<unsigned char>(c)));
        const auto bytes = read_rel("ships/" + dir + "/" + k + ".lrn");
        std::optional<game::LearnData> d;
        if (!bytes.empty()) d = game::parse_lrn(std::string(bytes.begin(), bytes.end()));
        it = lrn_cache_.emplace(k, std::move(d)).first;
    }
    return it->second ? &*it->second : nullptr;
}

// Feature sources of FncTarget 0x488c70: health (0x488b20 through 0x512630), position (0x4aaa70), bank waiting times (0x4fd810/0x4fd890).
// Deviation: the remaining lock time is the exact time until ready_ms; the original updates +0x94 in the 62 ms timer 0x51bcf0.
game::FncTargetInput Engine::fnc_target_input(int i) {
    const ShipInst& s = ships_[size_t(i)];
    const ShipInst& z = ships_[size_t(s.ai_target)];
    game::FncTargetInput in;
    const ShipInst* who[2] = {&s, &z};
    for (size_t k = 0; k < 2; ++k) {
        const ShipInst& t = *who[k];
        const std::string names[5] = {t.def.primary_name, t.def.secondary_name, "Shields", "Impulse", "Life Support"};
        for (size_t j = 0; j < 5; ++j) {
            const int r = t.power.find(names[j]);
            in.health[k * 5 + j] = game::health_feature(r >= 0, r >= 0 ? t.power.res[size_t(r)].health : 0.f);
        }
    }
    if (const game::TrackRecord* r = plan_track(i)) in.geometry = game::target_geometry_features(s.flight.pos, z.flight.pos, r->pos, r->rot);
    auto rest = [this, &s](bool secondary) {   // 0x4fd970 / 0x4fda50
        std::vector<int> out;
        const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
        for (size_t k = 0; k < banks.size(); ++k) {
            if (bank_res_detached(s, secondary, int(k)) || !weapon_bank_online(s, secondary, int(k))) out.push_back(-1);
            else if (double(now_) >= banks[k].ready_ms) out.push_back(0);
            else out.push_back(int(std::ceil(banks[k].ready_ms - double(now_))));
        }
        return out;
    };
    in.phaser_wait = game::bank_wait(rest(false));
    in.torpedo_wait = game::bank_wait(rest(true));
    in.dt = kDt;
    return in;
}

game::AttackPlanHooks Engine::attack_hooks(int i) {
    game::AttackPlanHooks h;
    // Root setup 0x4886d0: red alert (0x488701 → 0x52b3c0(ship, 0x20000)). 0x4aa690(agent, 0) empties the object of the
    // object plans (controller+0x78/+0x7c). Preferred subtarget: build_attack_root.
    h.root_start = [this, i] {
        apply_alert(ships_[size_t(i)], 0);
        ships_[size_t(i)].alert_set = true;
        if (auto it = plan_agents_.find(i); it != plan_agents_.end()) it->second->set_object(-1);
    };
    h.maneuvers = [this, i] { return maneuver_rules(i); };
    h.select_attack_site = [this, i](int k) {   // 0x48a4c0 → 0x4aa520: point k of the target agent+0x54 (0x4aa4e0; end of the list → 0)
        auto it = plan_agents_.find(i);
        if (it == plan_agents_.end()) return;
        const int z = ships_[size_t(i)].ai_target;
        const bool ok = k >= 0 && z >= 0 && size_t(z) < ships_.size() && size_t(k) < ships_[size_t(z)].attack_points.size();
        it->second->attack_site_ship = ok ? z : -1;
        it->second->attack_site = ok ? k : -1;
    };
    h.set_preferred_target = [this, i](const std::string& name) {   // VMCTarget 0x48a4b0 → 0x4aa5b0
        if (auto it = plan_agents_.find(i); it != plan_agents_.end()) game::set_preferred_target(it->second->preferred, name, it->second->log);
    };
    // Node check VMCTarget 0x48a2c0: part name as resource (0x512630, with direct subresources) or system (0x5125e0)
    // of the target agent+0x54 (0x48a30e), comparison case-insensitive (0x598a60). Without a target the original would read from
    // address 0 (0x512638); the port then excludes the node.
    h.vmc_target = [this, i](const std::string& node_name) {
        auto it = plan_agents_.find(i);
        if (it == plan_agents_.end()) return 1;
        const int z = ships_[size_t(i)].ai_target;
        const ShipInst* t = z >= 0 && size_t(z) < ships_.size() ? &ships_[size_t(z)] : nullptr;
        auto has = [t](const std::string& sub) { return t && (t->power.find(sub) >= 0 || t->power.find_system(sub) >= 0); };
        return game::target_node_check(node_name, it->second->flags, it->second->preferred, has, it->second->log);
    };
    // Utility 0x4761d0 → 0x4772e0: level 0 ([0x5c9cbc] = 0) → 1.0 ([0x5a6610]) without estimate (0x4772ec). Otherwise reward · agent+0xc
    // − damage · agent+0x14 (Personality, 0x4acb02), both estimated with FncTarget 0x488c70. The factory 0x4893b0 binds the weights
    // to the pair of ships (agent+0x50/+0x54, 0x488ad0 → 0x4780c0) when the plan is built; 0x488c70 reads the features on the call.
    const ShipInst& agent_ship = ships_[size_t(i)];
    const bool built_with_target = agent_ship.ai_target >= 0 && size_t(agent_ship.ai_target) < ships_.size();
    const game::LearnData* lrn = nullptr;
    if (built_with_target) {
        auto it = plan_agents_.find(i);
        lrn = lrn_entry(agent_ship, ships_[size_t(agent_ship.ai_target)], it != plan_agents_.end() ? &it->second->log : nullptr);
    }
    h.utility = [this, i, built_with_target, lrn](int id) {
        if (ai_difficulty() == 0) return 1.0;
        auto it = plan_agents_.find(i);
        std::vector<std::string>* log = it != plan_agents_.end() ? &it->second->log : nullptr;
        const int z = ships_[size_t(i)].ai_target;
        if (!built_with_target || z < 0 || size_t(z) >= ships_.size()) {   // The original would read agent+0x54 = 0 (0x488ad6 or 0x488c70)
            if (log) log->push_back("not implemented: utility 0x4772e0 without a target (original reads agent+0x54 = 0)");
            return 0.0;
        }
        const auto f = game::fnc_target_features(fnc_target_input(i));
        const double r = game::fnc_target_sum(game::lrn_weights(lrn, id, false, 19), f, log);
        const double hm = game::fnc_target_sum(game::lrn_weights(lrn, id, true, 19), f, log);
        const auto& p = ships_[size_t(i)].def.personality;
        return game::ai_plan_utility(ai_difficulty(), r, hm, game::personality_weight(p[0]), game::personality_weight(p[1]));
    };
    // Utility of the attack points A0–A13: 0x4772e0 as above, estimated with AttackApprFnc 0x489050 (23 weights, factory 0x489160).
    // Features 0x488f60 at point i of the target (0x4aa4e0), agent+0xcc = preferred name, agent+0xdc = subtarget weights.
    h.attack_site_utility = [this, i, built_with_target, lrn](int id, int site) {
        if (ai_difficulty() == 0) return 1.0;
        auto it = plan_agents_.find(i);
        std::vector<std::string>* log = it != plan_agents_.end() ? &it->second->log : nullptr;
        const int z = ships_[size_t(i)].ai_target;
        if (!built_with_target || z < 0 || size_t(z) >= ships_.size()) {
            if (log) log->push_back("not implemented: utility 0x4772e0 without a target (original reads agent+0x54 = 0)");
            return 0.0;
        }
        const ShipInst& tg = ships_[size_t(z)];
        if (site < 0 || size_t(site) >= tg.attack_points.size()) {   // 0x4aa4e0 → 0; 0x4fab50 would then read point+0x28 from address 0
            if (log) log->push_back("not implemented: attack point " + std::to_string(site) + " missing on the target (original reads address 0)");
            return 0.0;
        }
        const game::AttackPoint& ap = tg.attack_points[size_t(site)];
        const std::string preferred = it != plan_agents_.end() ? it->second->preferred : std::string{};
        std::vector<float> segs;
        std::vector<game::AttackSubInput> subs;
        for (const auto& st : ap.subs) {
            // 0x4fab50: shield segment as 0x4fecfa (ship+0x39c[+0x18], resource for the surface of the shield hull)
            if (st.shield_seg >= 0 && size_t(st.shield_seg) < tg.shield_model.surface_names.size() && tg.shield_model.surface_names.size() > 1)
                if (const int r = tg.power.find(tg.shield_model.surface_names[size_t(st.shield_seg)]); r >= 0) segs.push_back(tg.power.res[size_t(r)].health);
            // 0x4fac40: name 0x4f9710 (kind 1 resource 0x4f9340, kind 2 system 0x4f9380, otherwise 0), state 0x4f9740
            game::AttackSubInput in;
            in.slot_weight = st.weight_slot >= 0 && size_t(st.weight_slot) < game::kSubTargetWeights.size() ? game::kSubTargetWeights[size_t(st.weight_slot)] : 0.0;
            const std::string* name = nullptr;
            if (const int r = game::sub_target_resource(st, tg.power); r >= 0) {
                name = &tg.power.res[size_t(r)].name;
                in.health = tg.power.res[size_t(r)].health;
            } else if (st.kind == 2 && st.index >= 0 && size_t(st.index) < tg.power.systems.size()) {
                name = &tg.power.systems[size_t(st.index)].name;
                in.health = game::system_health(tg.power.systems[size_t(st.index)].hit_points, tg.power.systems[size_t(st.index)].damage);
            }
            in.preferred = name && game::name_equal(*name, preferred);
            subs.push_back(in);
        }
        const auto& d = ships_[size_t(i)].def;
        const std::array<double, 4> a{game::attack_shield_feature(segs),
                                      game::attack_weapon_feature(ap.list_len[2], ap.list_len[0], int(uint16_t(int(d.primary_damage)))),
                                      game::attack_weapon_feature(ap.list_len[3], ap.list_len[1], int(uint16_t(int(d.secondary_damage)))),
                                      game::attack_subtarget_feature(subs)};
        const auto f = game::fnc_target_features(fnc_target_input(i));
        const double r = game::attack_appr_sum(game::lrn_weights(lrn, id, false, 23), f, a, site, tg.name, log);
        const double hm = game::attack_appr_sum(game::lrn_weights(lrn, id, true, 23), f, a, site, tg.name, log);
        const auto& p = d.personality;
        return game::ai_plan_utility(ai_difficulty(), r, hm, game::personality_weight(p[0]), game::personality_weight(p[1]));
    };
    // Node check FaceAndShoot 0x49a710. Without a target the original would read Z = 0 from level 2 on (0x49a778); the port then returns 1.
    h.face_and_shoot = [this, i] {
        auto it = plan_agents_.find(i);
        const int z = ships_[size_t(i)].ai_target;
        if (it == plan_agents_.end() || ai_difficulty() < 2) return 1;   // 0x49a718
        if (z < 0 || size_t(z) >= ships_.size()) return 1;
        return game::replan_check(replan_input(i), it->second->log);
    };
    // Node checks Target 0x489fd0 (AttackWhen ship+0x424 met → 2) and Evade 0x4894a0 (FleeWhen ship+0x420 → 1). The
    // leaves hold the resource or system of the own ship found when reading (0x4c6040); value 0x4c56b0/0x4c5880.
    auto condition = [this, i](const std::vector<std::string>& lines) {
        const ShipInst& s = ships_[size_t(i)];
        auto kind = [&s](const std::string& n) -> std::optional<bool> {
            if (s.power.find(n) >= 0) return false;
            if (s.power.find_system(n) >= 0) return true;
            return std::nullopt;
        };
        return std::make_shared<game::AiCondition>(game::parse_ai_condition(lines, kind));
    };
    auto check = [this, i](const game::AiCondition& c) {
        const ShipInst& s = ships_[size_t(i)];
        return game::eval_ai_condition(c, [&s](const game::AiCondition::Node& leaf) -> std::optional<double> {
            if (!leaf.system) {
                const int r = s.power.find(leaf.name);
                return r >= 0 ? std::optional<double>(double(s.power.res[size_t(r)].health)) : std::nullopt;
            }
            const int y = s.power.find_system(leaf.name);
            if (y < 0) return std::nullopt;
            const auto& sy = s.power.systems[size_t(y)];
            return sy.hit_points <= 0 ? 0.0 : 1.0 - double(sy.damage) / double(sy.hit_points);
        });
    };
    h.target = [check, c = condition(ships_[size_t(i)].def.attack_when)] { return check(*c) ? 2 : 0; };
    h.evade = [check, c = condition(ships_[size_t(i)].def.flee_when)] { return check(*c) ? 1 : 0; };
    // Node check HideBehindPlanet 0x489690: 0x4e9d50 looks for a planet, moon or sun (kind 1/3/4) with centre distance² ≤ 10000².
    h.hide_behind_planet = [this, i] {
        const ShipInst& s = ships_[size_t(i)];
        const data::StarSystem* sy = system(s.system);
        if (sy)
            for (const auto& b : sy->bodies) {
                if (b.kind == data::BodyKind::Belt) continue;
                const double dx = double(b.pos[0]) - s.flight.pos[0], dy = double(b.pos[1]) - s.flight.pos[1], dz = double(b.pos[2]) - s.flight.pos[2];
                if (dx * dx + dy * dy + dz * dz <= 1e8) return 0;
            }
        return 1;
    };
    // Node checks WaitToSeeEnemy 0x4a1e40 and LoiterAroundShip 0x489880 through target agent+0x54 and 0x4aaea0/0x4aaf00.
    auto lost = [this, i] {
        const int z = ships_[size_t(i)].ai_target;
        if (z < 0 || size_t(z) >= ships_.size()) return -1;   // 0x4aaea0 without a target
        const game::TrackRecord* r = plan_track(i);
        return r && !r->seen ? r->ticks : 0;
    };
    h.wait_to_see_enemy = [this, i, lost] {
        const int z = ships_[size_t(i)].ai_target;
        const bool has_z = z >= 0 && size_t(z) < ships_.size();
        const bool cloaked = has_z && (ships_[size_t(z)].cloak & 4);   // Z+0x1cc & 4
        return game::wait_to_see_enemy_check(cloaked, lost, [lost] { return lost() == 0; });   // 0x4aaf00 with Z = agent+0x54
    };
    h.loiter = [this, i, lost] {
        auto it = plan_agents_.find(i);
        if (it == plan_agents_.end()) return 0;
        const ShipInst& s = ships_[size_t(i)];
        const int z = s.ai_target;
        const bool has_z = z >= 0 && size_t(z) < ships_.size();
        auto marked = [&s, z] { return std::find(s.disable_marks.begin(), s.disable_marks.end(), z) != s.disable_marks.end(); };   // 0x4aa6d0
        return game::loiter_check(has_z, lost, has_z && ships_[size_t(z)].combat.disabled, marked, has_z ? ships_[size_t(z)].name : "",
                                  it->second->log);
    };
    // Node check TractorFightTarget 0x49fd10: tower S+0x4bc and its enemy entry (0x4aa790).
    h.tractor_fight_target = [this, i] {
        const ShipInst& s = ships_[size_t(i)];
        const int b = s.combat.tractored_by;
        return game::tractor_fight_target_check(ai_difficulty(), b >= 0,
                                                [&s, b] { return std::find(s.enemies.begin(), s.enemies.end(), b) != s.enemies.end(); });
    };
    // MonitorTarget 0x4fe310, result always 3. Ship S = agent+0x50, target Z = agent+0x54 (ai_target).
    h.monitor_target = [this, i] {
        return game::rule_leaf("MonitorTarget", [this, i](game::RuleNode& n) {
            const auto it = plan_agents_.find(i);
            if (it == plan_agents_.end()) return game::rule::kRunning;
            game::PlanAgent& ag = *it->second;
            ShipInst& s = ships_[size_t(i)];
            const int z = s.ai_target;
            const bool has_z = z >= 0 && size_t(z) < ships_.size();
            game::MonitorTargetInput in;
            in.reset_message = n.status == game::rule::kFresh;   // message type +8 = 4
            in.has_target = has_z;
            if (has_z) {
                const ShipInst& t = ships_[size_t(z)];
                const auto marked = [&s](int k) {   // 0x4aa6d0: enemy entry with entry bit 1
                    return std::find(s.disable_marks.begin(), s.disable_marks.end(), k) != s.disable_marks.end();
                };
                in.target_marked = marked(z);
                in.same_sector = t.system == s.system;   // 0x4c31e0
                in.has_tow = s.combat.tractored_by >= 0;   // S+0x4bc
                in.tow_is_target = s.combat.tractored_by == z;
                in.tow_choice = [this, &s] {   // 0x49fd10 like h.tractor_fight_target
                    const int b = s.combat.tractored_by;
                    return game::tractor_fight_target_check(ai_difficulty(), b >= 0,
                                                            [&s, b] { return std::find(s.enemies.begin(), s.enemies.end(), b) != s.enemies.end(); });
                };
                in.target_disabled = t.combat.disabled;   // Z+0x1cc & 0x400
                in.target_cloaked = (t.cloak & 4) != 0;   // Z+0x1cc & 4
                in.lost_ticks = [this, i] {   // 0x4aaea0 for the agent's target: 0 detected, otherwise ticks since loss (0x4716a0)
                    const game::TrackRecord* r = plan_track(i);
                    return r && !r->seen ? r->ticks : 0;
                };
                // 0x4aa700: first ship of the list ≠ Z, ≠ S, not "external camera", same sector, without 0x400004 (hidden,
                // cloaked), with an enemy entry (0x4aa790) and not (entry bit 1 and disabled 0x400).
                in.other_ship_near = [this, i, z, marked] {
                    const ShipInst& me = ships_[size_t(i)];
                    for (size_t k = 0; k < ships_.size(); ++k) {
                        const ShipInst& o = ships_[k];
                        if (int(k) == z || int(k) == i || o.deleted || o.camera || game::name_equal(o.name, "external camera")) continue;
                        if (o.system != me.system || o.hidden || (o.cloak & 4)) continue;
                        if (std::find(me.enemies.begin(), me.enemies.end(), int(k)) == me.enemies.end()) continue;
                        if (marked(int(k)) && o.combat.disabled) continue;
                        return true;
                    }
                    return false;
                };
                in.replan = [this, i, &ag] { return game::replan_check(replan_input(i), ag.log); };   // 0x49a710
            }
            switch (game::monitor_target_step(ag.flags, s.combat.disable_mode, in)) {   // disable mode S+0x137 bit 8 (0x52cab0)
            case game::MonitorTargetResult::Restart: ag.post(8); break;
            case game::MonitorTargetResult::AttackTow:   // message 7 with 0x4a5380(agent, B): EDX = ship B, 0x4a6160 reads B+0 (name)
                ag.post(7, game::build_attack_root(attack_hooks(i), ships_[size_t(s.combat.tractored_by)].name));
                break;
            case game::MonitorTargetResult::WaitAfar: ag.post(7, wait_afar_plan(i)); break;   // 0x4fe3a0 ff.: message 7 with 0x4a15d0
            case game::MonitorTargetResult::None: break;
            }
            return game::rule::kRunning;
        });
    };
    // MonitorCloaking 0x4722b0, result always 3. Stay flags 0x800/0x1000 from stay_cloak, wish bits on the agent.
    h.monitor_cloaking = [this, i] {
        return game::rule_leaf("MonitorCloaking", [this, i](game::RuleNode&) {
            const auto it = plan_agents_.find(i);
            if (it == plan_agents_.end()) return game::rule::kRunning;
            game::PlanAgent& ag = *it->second;
            ShipInst& s = ships_[size_t(i)];
            using namespace game::agent_flag;
            uint32_t f = ag.flags | (s.stay_cloak > 0 ? kStayCloaked : 0u) | (s.stay_cloak < 0 ? kStayUncloaked : 0u);
            game::MonitorCloakingInput in;
            in.has_cloak = s.power.find("Cloak") >= 0;   // S+0x368
            in.ship_flags = s.cloak;
            in.min_recloak = s.def.min_recloak;
            in.max_cloaked = s.def.max_ai_cloaked;
            in.time_uncloaked = s.time_uncloaked;
            in.time_cloaked = s.time_cloaked;
            in.ship_name = s.name;
            const game::CloakAction a = game::monitor_cloaking_step(f, in, ag.log);
            ag.flags = f & ~(kStayCloaked | kStayUncloaked);
            if (a == game::CloakAction::Cloak) cloak_ship(s);   // 0x51e710
            else if (a == game::CloakAction::Uncloak) {          // 0x51e810, then primary and secondary weapon on (0x511a60 = 0x510fc0(res, 0))
                uncloak_ship(s);
                for (const std::string* nm : {&s.def.primary_name, &s.def.secondary_name})
                    if (const int r = s.power.find(*nm); r >= 0) power_engage(s, r);
            }
            return game::rule::kRunning;
        });
    };
    return h;
}

// WaitAfar 0x4a15d0: leaf plan "WaitAfar <ship>" (0x5cba80, 0x474f40 without id and callback), setup 0x4a1470 = 0x4a0fd0(50000, 1000000)
// ([0x40e86a00…] = 50000.0, [0x412e8480…] = 1000000.0). WaitClose 0x4a1490 (5000/10000) and WaitMid 0x4a1530 (10000/50000) are
// lambdas in step_ai_plan.
game::PlanPtr Engine::wait_afar_plan(int i) {
    game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "WaitAfar " + ships_[size_t(i)].name);
    p->build = [this, i](game::PlanAgent&, game::PlanNode&) { return wait_rules(i, 50000.0, 1000000.0); };
    return p;
}

// 0x4a0fd0: node ship, output B (reference 0), a = +0x300 · 0.1 ([0x5a6a50]), r_near, r_far, position (0,0,0), direction (0,0,1), mode 3;
// group 0x4a9390(RSlowToStop 0x4b94e0, RUpdateShipCoords 0x4cac20, FindEnemyTarget 0x4fe1a0(ship, r_far, r_near, B)).
game::RulePtr Engine::wait_rules(int i, double r_near, double r_far) {
    auto out = std::make_shared<game::SteerOutputs>();
    out->dir = {0, 0, 1};
    const ShipInst& s0 = ships_[size_t(i)];
    const double a = double(float(s0.def.max_acceleration[2] * game::kShpAccScale)) * 0.1;
    // RSlowToStop, step 0x4b8f40 as in the plan "Stop" (step_ai_stop), result always 3 (0x4b9198)
    auto slow = game::rule_leaf("RSlowToStop", [this, i, a, out](game::RuleNode&) {
        const ShipInst& s = ships_[size_t(i)];
        if (!(s.hist_pos[1] == s.hist_pos[2] && s.hist_rot[0] == s.hist_rot[1])) {
            const game::FollowStep g = game::slow_to_stop(s.flight.pos, s.flight.vel, s.flight.rot, a, kDt);
            out->pos = g.pos;
            out->dir = g.dir;
        }
        return game::rule::kRunning;
    });
    // RUpdateShipCoords mode 3, reference B = 0 (FindEnemyTarget never writes B): evasion on copies of the desired values (0x4ca8b9)
    auto update = game::rule_leaf("RUpdateShipCoords", [this, i, out](game::RuleNode&) {
        ShipInst& s = ships_[size_t(i)];
        game::Vec3 pos = out->pos, dir = out->dir;
        avoid_obstacles(i, -1, pos, dir);
        game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, nullptr);
        return game::rule::kRunning;
    });
    // FindEnemyTarget 0x4fdb30: hit → 0x4aa540 (controller target; 0x528d00 empties the subtarget, which ai_aim_point empties before every choice
    // anyway; 0x4f0950 writes the same weights), message 7 with 0x4a5380(agent, 0) and result 1 (0x4fe0b9); otherwise 3 (0x4fe15f).
    auto find = game::rule_leaf("FindEnemyTarget", [this, i, r_near, r_far](game::RuleNode&) {
        const ShipInst& me = ships_[size_t(i)];
        std::vector<int> idx;
        std::vector<game::Vec3> pos;
        for (size_t k = 0; k < ships_.size(); ++k) {
            const ShipInst& o = ships_[k];
            if (int(k) == i || o.deleted || o.camera || o.hidden || (o.cloak & 4)) continue;   // 0x4fdec9–0x4fdee3 (bit 0x4000000 without a counterpart)
            if (o.system != me.system || game::name_equal(o.name, "external camera")) continue;   // 0x4c31e0, 0x598a60
            if (std::find(me.enemies.begin(), me.enemies.end(), int(k)) == me.enemies.end()) continue;   // 0x4aa790
            idx.push_back(int(k));
            pos.push_back(o.flight.pos);
        }
        const int b = game::find_enemy_target(me.flight.pos, me.flight.rot, pos, r_far, r_near, ai_rng_);
        if (b < 0) return game::rule::kRunning;
        ships_[size_t(i)].ai_target = idx[size_t(b)];
        // Port: the command plan WaitAfar is hereby replaced by PRoot; ai_action follows, otherwise step_ai_plan would build WaitAfar anew
        if (ships_[size_t(i)].ai_action == "waitafar" || ships_[size_t(i)].ai_action == "wait" || ships_[size_t(i)].ai_action == "waitinorbit" ||
            ships_[size_t(i)].ai_action == "waitmid")
            ships_[size_t(i)].ai_action = "attack";
        if (auto it = plan_agents_.find(i); it != plan_agents_.end()) it->second->post(7, game::build_attack_root(attack_hooks(i)));
        return game::rule::kDone1;
    });
    return game::rule_disabling3(std::move(slow), std::move(update), std::move(find));
}

bool Engine::step_ai_plan(int i) {
    ShipInst& sh = ships_[size_t(i)];
    const bool tractor_fight = sh.ai_action == "tractorfight1";
    const bool tractor = sh.ai_action == "tractor";
    const bool orbit = sh.ai_action == "orbitship";
    const bool flee = sh.ai_action == "flee";
    const bool tail = sh.ai_action == "tailgunner";
    const bool ram = sh.ai_action == "ramattack";
    const bool shoot_at = sh.ai_action == "shootat";
    const bool wait_afar = sh.ai_action == "waitafar";
    const bool wait_close = sh.ai_action == "wait";
    const bool wait_mid = sh.ai_action == "waitmid";   // only from notenemy/noenemies (0x4aa9c0/0x4aa950, controller+0x12c & 2)
    const bool stop_face = sh.ai_action == "stopandface";
    const bool photon1x = sh.ai_action == "shootphoton1xat";
    const bool phaser1x = sh.ai_action == "shootphaser1xatobject";
    const bool phaser1x_at = sh.ai_action == "shootphaser1xat";
    const bool photon1x_obj = sh.ai_action == "shootphoton1xatobject";
    const bool blind = sh.ai_action == "blindlyshoot";
    const bool flee_obj = sh.ai_action == "fleeobject";
    const bool attack_obj = sh.ai_action == "attackobject";
    const bool hit_obj = sh.ai_action == "hitobject";
    const bool orbit_obj = sh.ai_action == "orbitobject";
    const bool wait_orbit = sh.ai_action == "waitinorbit";
    const bool follow_obj = sh.ai_action == "followobject";
    const bool crash_obj = sh.ai_action == "crashintoobject";
    const bool fly_off = sh.ai_action == "flytoobjectthenaioff";
    const bool hide_planet = sh.ai_action == "hidebehindplanet";
    const bool buzz_ship = sh.ai_action == "buzzaroundship";
    const bool follow_pat = sh.ai_action == "followpattern";
    const bool stick_to = sh.ai_action == "stickto";
    const bool dumb = sh.ai_action == "dumbattack";
    const bool face_shoot = sh.ai_action == "faceandshoot";
    const bool spin_shoot = sh.ai_action == "spinandshoot";
    const bool follow_shoot = sh.ai_action == "followandshoot";
    if (sh.ai_action == "off") return false;   // +0x40c = 0: agent +0x408 stays with its plan, only no tick (0x47ffc9)
    if ((sh.ai_action != "attack" && !tractor_fight && !tractor && !orbit && !flee && !tail && !ram && !shoot_at && !wait_afar && !wait_close && !wait_mid && !stop_face && !photon1x && !phaser1x && !phaser1x_at && !photon1x_obj && !blind && !flee_obj && !attack_obj && !hit_obj && !orbit_obj && !wait_orbit && !follow_obj && !crash_obj && !fly_off && !hide_planet && !buzz_ship && !follow_pat && !stick_to && !dumb && !face_shoot && !spin_shoot && !follow_shoot)) {
        // The controller stays in the original: Stop 0x482190, CoastThenStop 0x480670 and FlyInDirection 0x480af0 only change the
        // plan (0x476af0); controller+0x78 (0x4aa690), flags +0x12c and so on stay and keep acting (evasion exception 0x4c0fc9).
        if (auto it = plan_agents_.find(i); it != plan_agents_.end() && it->second) it->second->set_plan(nullptr);
        plan_tracks_.erase(i);
        return false;
    }
    // command "TractorFight1" 0x482370: leaf plan 0x4a0460 ("TractorFight1Plan" 0x5cba28, 0x474f40 without id, setup 0x49ff20) with the
    // command target in plan+0x48; so the tower check 0x49ff57 is omitted (only for +0x48 = 0). Change of plan 0x476af0, +0x40c = 3.
    auto tractor_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "TractorFight1Plan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) {
            game::ManeuverRules m = maneuver_rules(i);
            m.tow_is_target = true;
            return game::tractor_fight_rules(m, a.log);
        };
        return p;
    };
    // command "RamAttack" 0x481ac0: leaf plan 0x49f7e0 ("RamAttackPlan" 0x5cb900, 0x474f40 without id, setup 0x49f2b0) with the command target in
    // plan+0x48; the tower check 0x49f2f4 is omitted as with TractorFight1. Change of plan 0x476af0, +0x40c = 3.
    auto ram_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "RamAttackPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) {
            game::ManeuverRules m = maneuver_rules(i);
            m.tow_is_target = true;
            return game::ram_attack_rules(m, a.log);
        };
        return p;
    };
    // command "ShootAt" 0x481bf0: leaf plan 0x4991a0 ("JustShoot" 0x5cb650, 0x474f40 with estimate function 0x4892c0, setup 0x4990c0).
    // Setup: 0x474da0(0), input [0] = 3 / +4 = agent (0x4a6750), red alert 0x52b3c0(own, 0x20000), RShootAtEnemies 0x4ffc00,
    // 0x474da0(1) → +0x20 (statistics, not kept in the port). No steering: +0x40c = 1.
    auto just_shoot_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "JustShoot");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            apply_alert(ships_[size_t(i)], 0);
            game::ManeuverRules m = maneuver_rules(i);
            if (!m.shoot) { a.log.push_back("not implemented: setup JustShoot 0x4990c0 (rule factory missing)"); return {}; }
            return m.shoot();
        };
        return p;
    };
    // Target choice 0x4ff6c0(controller, mask) if agent+0x54 = 0 (port: ai_target < 0): all objects in list order (0x510440), skipped
    // are the own ship, "external camera" (0x598a60 against 0x5ba914) and ships without an enemy entry (0x4aa790). Player branch
    // (0x510840, Z+0x1cc & 0x200000) omitted, plans only run for AI ships. Bank in arc: 0x4ff570/0x4ff120 → 0x4ff470/0x4ff010 with
    // the target node (float) and mask bit 4 = bow list (+0x11c or +0x124), bit 8 rear list. Port guard: only living targets in the
    // own system. The chosen bank numbers stay local (0x4ff6c0 only returns target and flags).
    auto shoot_choice = [this, i](uint32_t mask) {
        return pick_shoot_choice(ships_, i, mask, double(now_), [this](const ShipInst& o, bool sec, int b) { return weapon_bank_online(o, sec, b) && !bank_res_detached(o, sec, b); });
    };
    // command "shootphoton1xat" 0x481d00: leaf plan 0x496370 ("ShootPhoton1xPlan" 0x5cb534, 0x474f40 without id, setup 0x495e40).
    // Setup: target = plan+0x48 → 0x4aa540 (agent+0x54, 0x528d00) and 0x4aa7d0 (enemy entry without disable bit); log "Loading
    // ShootPhoton1xProcess" (0x5cb514); B0 = null vector, B1 = (0, 0, 1). Root RSequential(GoToRedAlertProcess 0x4bba70,
    // 0x4a9390(RTurnToShip 0x4babb0(own, target), RUpdateShipCoords 0x4cac20(own, target node, mode 3), RShootPhoton1x 0x500170)).
    auto photon1x_plan = [this, i, shoot_choice] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "ShootPhoton1xPlan");
        p->build = [this, i, shoot_choice](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            ShipInst& s0 = ships_[size_t(i)];
            const int t0 = s0.ai_target;
            if (t0 >= 0 && size_t(t0) < ships_.size()) {
                s0.combat.target = t0;   // 0x4aa540 → 0x528d00
                if (std::find(s0.enemies.begin(), s0.enemies.end(), t0) == s0.enemies.end()) s0.enemies.push_back(t0);   // 0x4aa7d0
                s0.disable_marks.erase(std::remove(s0.disable_marks.begin(), s0.disable_marks.end(), t0), s0.disable_marks.end());
            }
            log_line("Loading ShootPhoton1xProcess");
            game::ManeuverRules m = maneuver_rules(i);
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            // 0x4babb0(own, target): the target is the one of plan+0x48 at the setup, not agent+0x54 in the step
            auto turn = game::rule_leaf("RTurnToShip", [this, i, out, t0](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const int t = t0;
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;   // Port: without a target no output (the original reads null+0xfc)
                const game::PointBehind r = game::turn_to_ship(s.flight.pos, ships_[size_t(t)].flight.pos, ships_[size_t(t)].flight.rot);
                out->pos = r.pos; out->dir = r.dir;
                return game::rule::kRunning;   // 0x4bab2d
            });
            // RShootPhoton1x, step 0x4fffa0 (always reports 3): without a ship or with node+0x2c ≠ 0 (already hit) nothing. Target = agent+0x54;
            // 0x528d00(own, target, 1), 0x4ff9a0 (attack point, subtarget). With a subtarget: 0x5290e0, torpedo 0x4f2350(…, 4), log
            // "%s shooting at %s on %s" (0x5cce6c: own, subtarget name 0x4f9710, target); without: attack point 0x4faec0(…, 1, 4), torpedo
            // 0x4f25c0 with bank −1, log "%s shooting at %s " (0x5cce58), unlike 0x4ffa30 without a check of controller bit 0x8000. Neither
            // log for the ship name "Meclanti" (0x598a60). Shot fired → node+0x2c = 1 (0x50014d).
            auto fired = std::make_shared<bool>(false);
            auto shoot = game::rule_leaf("RShootPhoton1x", [this, i, fired, shoot_choice](game::RuleNode&) {
                if (*fired) return game::rule::kRunning;
                ShipInst& s = ships_[size_t(i)];
                int t = s.ai_target;
                if (t < 0) {   // agent+0x54 = 0 → 0x4ff6c0 with mask 6 (0x4ffffd); without the torpedo flag nothing (0x500012)
                    const game::ShootChoice c = shoot_choice(6);
                    if (!c.torpedo) return game::rule::kRunning;
                    t = c.idx;
                }
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;
                const ShipInst& tg = ships_[size_t(t)];
                if (!tg.combat.alive || tg.system != s.system) return game::rule::kRunning;   // port guard like RShootAtEnemies
                s.combat.target = t;   // 0x528d00
                game::Vec3 aim{};
                bool ok = ai_aim_point(i, t, aim);
                const bool sub = s.subtarget.type != 0;
                if (!ok && !sub) { aim = attack_point_world(t, s.flight.pos); ok = true; }   // without a subtarget always the attack point
                const size_t n0 = torpedoes_.size();
                if (ok) fire_photon(i, &aim);
                if (!game::name_equal(s.name, "Meclanti")) {
                    std::string sn;
                    if (s.subtarget.type == 1 && s.subtarget.idx >= 0 && size_t(s.subtarget.idx) < tg.power.res.size()) sn = tg.power.res[size_t(s.subtarget.idx)].name;
                    else if (s.subtarget.type == 2 && s.subtarget.idx >= 0 && size_t(s.subtarget.idx) < tg.power.systems.size()) sn = tg.power.systems[size_t(s.subtarget.idx)].name;
                    log_line(sub ? s.name + " shooting at " + sn + " on " + tg.name : s.name + " shooting at " + tg.name + " ");
                }
                if (torpedoes_.size() > n0) *fired = true;   // return of 0x4f39b0 ≠ 0: a torpedo has been created
                return game::rule::kRunning;
            });
            if (!m.red_alert || !m.update_coords) return {};
            return game::rule_sequential(m.red_alert(), game::rule_disabling3(std::move(turn), m.update_coords(out), std::move(shoot)));
        };
        return p;
    };
    // command "shootphaser1xat" 0x481c50: leaf plan 0x495750 ("ShootPhaser1xPlan" 0x5cb4e4, 0x474f40 without id, setup 0x495320).
    // Setup: target = plan+0x48 → 0x4aa540 and 0x4aa7d0 (like 0x495e40), but then directly red alert 0x52b3c0(own, 0x20000) instead of the
    // rule GoToRedAlertProcess; log "Loading ShootPhaser1xProcess" (0x5cb4c4); B0 = zero vector, B1 = (0, 0, 1). Root without a sequence:
    // 0x4a9390(RTurnToShip 0x4babb0(own, target), RUpdateShipCoords 0x4cac20(own, target node, mode 3), RShootPhaser1x 0x4ffe70(agent)).
    auto phaser1x_at_plan = [this, i, shoot_choice] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "ShootPhaser1xPlan");
        p->build = [this, i, shoot_choice](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            ShipInst& s0 = ships_[size_t(i)];
            const int t0 = s0.ai_target;
            if (t0 >= 0 && size_t(t0) < ships_.size()) {
                s0.combat.target = t0;   // 0x4aa540 → 0x528d00
                if (std::find(s0.enemies.begin(), s0.enemies.end(), t0) == s0.enemies.end()) s0.enemies.push_back(t0);   // 0x4aa7d0
                s0.disable_marks.erase(std::remove(s0.disable_marks.begin(), s0.disable_marks.end(), t0), s0.disable_marks.end());
            }
            apply_alert(s0, 0);   // 0x495371: 0x52b3c0(own, 0x20000)
            log_line("Loading ShootPhaser1xProcess");
            game::ManeuverRules m = maneuver_rules(i);
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            // 0x4babb0(own, target): the target is the one of plan+0x48 at the setup, not agent+0x54 in the step
            auto turn = game::rule_leaf("RTurnToShip", [this, i, out, t0](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const int t = t0;
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;   // Port: without a target no output (the original reads null+0xfc)
                const game::PointBehind r = game::turn_to_ship(s.flight.pos, ships_[size_t(t)].flight.pos, ships_[size_t(t)].flight.rot);
                out->pos = r.pos; out->dir = r.dir;
                return game::rule::kRunning;   // 0x4bab2d
            });
            // RShootPhaser1x, step 0x4ffd20 (always reports 3): without a ship or with node+0x2c ≠ 0 nothing. Target = agent+0x54; 0x528d00(own,
            // target, 1), 0x4ff9a0 (attack point, subtarget). With a subtarget: 0x4f93b0 → 0x5290e0, phaser 0x4f20e0(…, 4); without: attack point
            // 0x4faec0(…, 1, 4), phaser 0x4f2860 with bank −1. Unlike 0x4fffa0 no log, unlike 0x4ffa30 no check of
            // controller bit 0x8000. Return of the shot ≠ 0 → node+0x2c = 1 (0x4ffe52).
            auto fired = std::make_shared<bool>(false);
            auto shoot = game::rule_leaf("RShootPhaser1x", [this, i, fired, shoot_choice](game::RuleNode&) {
                if (*fired) return game::rule::kRunning;
                ShipInst& s = ships_[size_t(i)];
                int t = s.ai_target;
                if (t < 0) {   // agent+0x54 = 0 → 0x4ff6c0 with mask 5 (0x4ffd7b); without the phaser flag nothing (0x4ffd8f)
                    const game::ShootChoice c = shoot_choice(5);
                    if (!c.phaser) return game::rule::kRunning;
                    t = c.idx;
                }
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;
                const ShipInst& tg = ships_[size_t(t)];
                if (!tg.combat.alive || tg.system != s.system) return game::rule::kRunning;   // port guard like RShootAtEnemies
                s.combat.target = t;   // 0x528d00
                game::Vec3 aim{};
                bool ok = ai_aim_point(i, t, aim);
                if (!ok && s.subtarget.type == 0) { aim = attack_point_world(t, s.flight.pos); ok = true; }   // without a subtarget always the attack point
                if (!ok) return game::rule::kRunning;
                const double lock0 = s.combat.phaser_lock_until;
                fire_phasers(i, &aim);
                if (s.combat.phaser_lock_until != lock0) *fired = true;   // port substitute for the return value: a shot has set the lock
                return game::rule::kRunning;
            });
            if (!m.update_coords) return {};
            return game::rule_disabling3(std::move(turn), m.update_coords(out), std::move(shoot));
        };
        return p;
    };
    // command "shootphaser1xatobject" 0x481db0: leaf plan 0x495d50 ("ShootPhaser1xAtObjectPlan" 0x5cb4f8, setup 0x495840). Unlike
    // 0x495e40 neither agent target nor enemy entry nor loading log. Root RSequential(GoToRedAlertProcess 0x4bba70,
    // 0x4a9390(RTurnToObject 0x4bb070(own, object, B0, B1), RUpdateShipCoords 0x4cac20(own, object node 0x46a0a0, B0, B1, mode 3),
    // RShootPhaser1xAtObject 0x5003d0(agent, object))); B0 = null vector, B1 = (0, 0, 1).
    auto phaser1x_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "ShootPhaser1xAtObjectPlan");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            game::ManeuverRules m = maneuver_rules(i);
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            // RTurnToObject, step 0x4bad20: built like 0x4ba840 (object node 0x46a0a0 instead of ship node), always reports 3
            auto turn = game::rule_leaf("RTurnToObject", [this, i, out](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const int t = s.ai_target;
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;
                const game::PointBehind r = game::turn_to_ship(s.flight.pos, ships_[size_t(t)].flight.pos, ships_[size_t(t)].flight.rot);
                out->pos = r.pos; out->dir = r.dir;
                return game::rule::kRunning;
            });
            // RShootPhaser1xAtObject, step 0x5002a0 (always reports 3): nothing without ship, object, object node or with node+0x2c ≠ 0.
            // P = object node position (float); 0x4ff470(own, P, mask 5): first ready bank of list +0x11c with P in the arc (0x4fd9e0,
            // 0x4ff270). Found → 0x528d00(own, object, 2), shot 0x4f2210(own, object, 5) and always the log "%s shooting
            // phaser 1x at %s" (0x5ccea4, without the Meclanti exception). Return of the shot ≠ 0 → node+0x2c = 1 (0x500388).
            auto fired = std::make_shared<bool>(false);
            auto shoot = game::rule_leaf("RShootPhaser1xAtObject", [this, i, fired](game::RuleNode&) {
                if (*fired) return game::rule::kRunning;
                ShipInst& s = ships_[size_t(i)];
                const int t = s.ai_target;
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;
                const ShipInst& tg = ships_[size_t(t)];
                // The target is any object (M29X: planet "Kurat I" through findobj), so no alive test; port guard: deleted or another system
                if (tg.deleted || tg.system != s.system) return game::rule::kRunning;
                const game::Vec3 pt{double(float(tg.flight.pos[0])), double(float(tg.flight.pos[1])), double(float(tg.flight.pos[2]))};
                std::vector<bool> online(s.combat.phaser_banks.size());
                for (size_t k = 0; k < online.size(); ++k) online[k] = weapon_bank_online(s, false, int(k)) && !bank_res_detached(s, false, int(k));
                const int bi = game::pick_bank(s.combat.phaser_banks, s.flight, pt, double(now_), true, online);
                if (bi < 0) return game::rule::kRunning;   // 0x4ff470
                s.combat.target = t;   // 0x528d00(…, 2)
                // 0x4f2210: aim point = object node position without lead, bank 0x4f1b60 (the same choice as above), log "Trying to shoot
                // phaser %d on %s" (0x5ccc48: bank, own ship), shot 0x4f5850(own, bank, object, 0, 1). Port: fire_phasers with a fixed
                // aim point (WeaponOverride::point) and the object (WeaponOverride::object): cloak lock, lead game::object_lead,
                // line of sight, arc and scatter of 0x4f5850 run there.
                log_line("Trying to shoot phaser " + std::to_string(bi) + " on " + s.name);
                const double lock0 = s.combat.phaser_lock_until;
                WeaponOverride& wo = weapon_override();
                wo.point = &pt;
                wo.object = t;
                fire_phasers(i, nullptr);
                wo.point = nullptr;
                wo.object = -1;
                log_line(s.name + " shooting phaser 1x at " + tg.name);
                if (s.combat.phaser_lock_until != lock0) *fired = true;   // port substitute for the return value: a shot has set the lock
                return game::rule::kRunning;
            });
            if (!m.red_alert || !m.update_coords) return {};
            return game::rule_sequential(m.red_alert(), game::rule_disabling3(std::move(turn), m.update_coords(out), std::move(shoot)));
        };
        return p;
    };
    // command "shootphoton1xatobject" 0x481e60: leaf plan 0x496970 ("ShootPhoton1xAtObjectPlan" 0x5cb548, 0x474f40 without id, setup 0x496460).
    // The setup is instruction for instruction the same as 0x495840 (Shootphaser1xAtObject), only the fire rule is RShootPhoton1xAtObject 0x500630
    // (name 0x5ccefc) instead of 0x5003d0: RSequential(GoToRedAlertProcess, 0x4a9390(RTurnToObject, RUpdateShipCoords mode 3, shot)).
    auto photon1x_obj_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "ShootPhoton1xAtObjectPlan");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            game::ManeuverRules m = maneuver_rules(i);
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto turn = game::rule_leaf("RTurnToObject", [this, i, out](game::RuleNode&) {   // 0x4bb070, step 0x4bad20
                const ShipInst& s = ships_[size_t(i)];
                const int t = s.ai_target;
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;
                const game::PointBehind r = game::turn_to_ship(s.flight.pos, ships_[size_t(t)].flight.pos, ships_[size_t(t)].flight.rot);
                out->pos = r.pos; out->dir = r.dir;
                return game::rule::kRunning;
            });
            // RShootPhoton1xAtObject, step 0x500500 (always reports 3): nothing without ship, object, object node or with node+0x2c ≠ 0.
            // P = object node position (float); 0x4ff010(own, P, mask 6): like 0x4ff470, but first ship+0x182 > 0 (torpedoes), then list +0x124
            // (tubes). Found → 0x528d00(own, object, 2), shot 0x4f2480(own, object, 6) and always "%s shooting photon 1x at %s"
            // (0x5ccedc). 0x4f2480 is like 0x4f2210: tube 0x4f1e20, "Trying to shoot photon %d on %s" (0x5ccc6c: tube, own ship),
            // 0x4f5850(own, tube, object, 1, 1). Return ≠ 0 → node+0x2c = 1 (0x5005e8).
            auto fired = std::make_shared<bool>(false);
            auto shoot = game::rule_leaf("RShootPhoton1xAtObject", [this, i, fired](game::RuleNode&) {
                if (*fired) return game::rule::kRunning;
                ShipInst& s = ships_[size_t(i)];
                const int t = s.ai_target;
                if (t < 0 || size_t(t) >= ships_.size()) return game::rule::kRunning;
                const ShipInst& tg = ships_[size_t(t)];
                if (tg.deleted || tg.system != s.system) return game::rule::kRunning;   // port guard as with 0x5002a0
                if (s.combat.torpedoes <= 0) return game::rule::kRunning;   // 0x4ff013: ship+0x182
                const game::Vec3 pt{double(float(tg.flight.pos[0])), double(float(tg.flight.pos[1])), double(float(tg.flight.pos[2]))};
                std::vector<bool> online(s.combat.photon_banks.size());
                for (size_t k = 0; k < online.size(); ++k) online[k] = weapon_bank_online(s, true, int(k)) && !bank_res_detached(s, true, int(k));
                const int bi = game::pick_bank(s.combat.photon_banks, s.flight, pt, double(now_), true, online);
                if (bi < 0) return game::rule::kRunning;   // 0x4ff010
                s.combat.target = t;   // 0x528d00(…, 2)
                // 0x4f5850 with flag 1 = photon in fire_photon (WeaponOverride::point and ::object): cloak lock, lead game::object_lead
                // with refinement, line of sight, arc, scatter, run time.
                log_line("Trying to shoot photon " + std::to_string(bi) + " on " + s.name);
                const size_t n0 = torpedoes_.size();
                WeaponOverride& wo = weapon_override();
                wo.point = &pt;
                wo.object = t;
                fire_photon(i, nullptr);
                wo.point = nullptr;
                wo.object = -1;
                log_line(s.name + " shooting photon 1x at " + tg.name);
                if (torpedoes_.size() > n0) *fired = true;   // port substitute for the return value: a torpedo has been created
                return game::rule::kRunning;
            });
            if (!m.red_alert || !m.update_coords) return {};
            return game::rule_sequential(m.red_alert(), game::rule_disabling3(std::move(turn), m.update_coords(out), std::move(shoot)));
        };
        return p;
    };
    // command "blindlyshoot" 0x4802a0: leaf plan 0x493ca0 ("BlindlyShootPlan" 0x5cb460, 0x474f40 without id, setup 0x493bd0), change of plan
    // 0x476af0, +0x40c = 1. Setup: only RBlindlyShoot 0x5007c0(agent) (name 0x5ccf14), no alert, no turning towards, no sequence.
    auto blind_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "BlindlyShootPlan");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            // step 0x500760 (always reports 3, without a ship nothing): torpedo waiting time 0x4fd890 = 0 → 0x5017c0(own, mask 7), then
            // phaser waiting time 0x4fd810 = 0 → 0x501740(own, 7). Mask 7: bit 4 = forward banks only (0x4f0360 / 0x4f05b0), bit 8 is missing.
            // Both loops take the first forward bank (index ascending) whose use function (resource 0x525920/0x525900 +0x70 =
            // usePhotons/usePhasers → gate 0x51c270) returns 0: lock 0x1000000, loading (0x10), destroyed (0x400), not switched on → rejected.
            // Port: bank not destroyed, online, ready_ms reached; the lock is checked by fire_phasers/fire_photon. Without target and lead.
            return game::rule_leaf("RBlindlyShoot", [this, i](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                if (s.deleted || !s.combat.alive) return game::rule::kRunning;
                auto rest = [this, &s](bool secondary) {   // 0x4fd970 / 0x4fda50
                    std::vector<int> r;
                    const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
                    for (size_t k = 0; k < banks.size(); ++k) {
                        if (bank_res_detached(s, secondary, int(k)) || !weapon_bank_online(s, secondary, int(k))) r.push_back(-1);
                        else if (double(now_) >= banks[k].ready_ms) r.push_back(0);
                        else r.push_back(int(std::ceil(banks[k].ready_ms - double(now_))));
                    }
                    return r;
                };
                auto first_fore = [this, &s](bool secondary) {
                    const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
                    for (size_t k = 0; k < banks.size(); ++k)
                        if (banks[k].fore && !bank_res_detached(s, secondary, int(k)) && weapon_bank_online(s, secondary, int(k)) && double(now_) >= banks[k].ready_ms)
                            return int(k);
                    return -1;
                };
                // aim point along the bank direction: 0x501830 passes 0x525f10 the tube direction from 0x4f1820 (as float); 0x525940 sets bit 1 on the
                // phaser bank entry (fire along the bank direction, frame tick 0x51f020) and ship+0x1cc |= 0x40, then 0x464310 and
                // battle music 0x5259c0 (port: in fire_phasers). 0x464310: only in a net game ([0x601a78] = 0x138b, "synchronised" 0x461899)
                // message type 0xd to all players (0x4642a0 → 0x463ca0); the network is left out (menu-luecken #25). Without cloak lock (direct).
                auto along = [&s](const game::Bank& b) {
                    const game::Vec3 st = game::bank_world_start(s.flight, b), d = game::bank_world_dir(s.flight, b);
                    return game::Vec3{st[0] + d[0] * game::kPhaserRange, st[1] + d[1] * game::kPhaserRange, st[2] + d[2] * game::kPhaserRange};
                };
                WeaponOverride& wo = weapon_override();
                if (game::bank_wait(rest(true)) == 0) {
                    const int b = first_fore(true);
                    if (b >= 0) {
                        const game::Vec3 pt = along(s.combat.photon_banks[size_t(b)]);
                        wo = {b, false, &pt, true}; fire_photon(i, nullptr); wo = {};
                    }
                }
                if (game::bank_wait(rest(false)) == 0) {
                    const int b = first_fore(false);
                    if (b >= 0) {
                        const game::Vec3 pt = along(s.combat.phaser_banks[size_t(b)]);
                        wo = {b, false, &pt, true}; fire_phasers(i, nullptr); wo = {};
                    }
                }
                return game::rule::kRunning;
            });
        };
        return p;
    };
    // command "hitobject" 0x4817c0: leaf plan 0x498380 ("HitObjectAtSpecifiedTimePlan" 0x5cb604, size 0x54, 0x474f40 without id, setup
    // 0x497ef0), plan+0x48 = object, +0x4c = time (double; the dispatcher 0x4abdb1 always passes 30.0). Setup: lists own, object,
    // time, B0 = (0,0,0), B1 = (0,0,1), mode 2 for the ship name "external camera" (0x598a60, 0x5ba914), otherwise 3. Root RDisabling 0x4a8460
    // (+0x2c = HitObjectAtSpecifiedTime 0x4ebe60(own, object, time, B0, B1), +0x30 = RUpdateShipCoords 0x4cac20(own, object node,
    // B0, B1, mode)). No alert, no enemy entry, no sequence: the step always reports 3.
    // command "hidebehindplanet" 0x481710: leaf plan 0x498f50 ("HideBehindPlanetPlan" 0x5cb638, size 0x4c, table 0x5a6cd8,
    // setup 0x498480), plan+0x48 = object. The same setup as on the evade leaf (hide_behind_planet_rules), only here Z is plan+0x48 ≠ 0
    // instead of agent+0x54 (0x4984b4–0x4984bf); 0x4aa540(agent, Z) makes Z the agent's target, in the port ai_target.
    // command "buzzaroundship" 0x4803c0: leaf plan 0x494790 ("BuzzAroundShipPlan" 0x5cb488, size 0x4c, table 0x5a6be8, setup
    // 0x494320), plan+0x48 = ship Z. Setup: 0x474da0(0), agent+0x12c activity = 0x40 (mask 0xfffffe07, 0x49435a–0x49436a),
    // 0x4aa600(Z) (agent+0x54 = Z, name to +0x58; port: ai_target), d = max((Z+0xfc→+0x30 + own+0xfc→+0x30) · 1.5 [0x5a69c8],
    // 4000 [0x5a69e8]) (0x494437–0x494465), B0 = (0,0,0), B1 = (0,0,1), mode 3. Root RDisabling 0x4a8460 (+0x2c = RBuzzAroundShip
    // 0x4b5130(own, Z, d, B0, B1), +0x30 = RUpdateShipCoords 0x4cac20(own, target node, B0, B1, 3)), 0x474da0(1) → +0x20. No log.
    auto buzz_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "BuzzAroundShipPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            if (a.object < 0 || size_t(a.object) >= ships_.size()) return {};   // port guard; the command checks Z ≠ 0 (0x48040b)
            game::set_activity(a.flags, game::agent_flag::kLoitering);           // 0x49436a
            ships_[size_t(i)].ai_target = a.object;                              // 0x4aa600
            game::ManeuverRules m = maneuver_rules(i);
            const double d = std::max(m.node_radius_sum() * 1.5, 4000.0);       // 0x494458: the larger value stays
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            game::RulePtr upd = m.update_coords(out);                            // 0x494635
            game::RulePtr buzz = m.buzz_around_ship(d, out);                     // 0x494678
            return game::rule_disabling(std::move(buzz), std::move(upd));        // 0x494691
        };
        return p;
    };
    auto hide_planet_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "HideBehindPlanetPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            if (a.object < 0 || size_t(a.object) >= ships_.size()) return {};   // port guard; the command checks object ≠ 0 (0x481735)
            ships_[size_t(i)].ai_target = a.object;                              // 0x4aa540
            return game::hide_behind_planet_rules(maneuver_rules(i), *a.rng, a.log);
        };
        return p;
    };
    auto hit_object_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "HitObjectAtSpecifiedTimePlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = a.object;
            if (obj < 0 || size_t(obj) >= ships_.size()) return {};   // port guard; the command always sets the object (0x4aa690)
            constexpr double kTime = 30.0;                            // 0x4abdb1: 0x403e0000:0
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto fpos = [](const game::Vec3& q) { return game::Vec3{double(float(q[0])), double(float(q[1])), double(float(q[2]))}; };
            auto state = std::make_shared<game::HitAtTimeState>();
            auto hit = game::rule_leaf("HitObjectAtSpecifiedTime", [this, i, obj, out, state, fpos](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const ShipInst& o = ships_[size_t(obj)];
                const double ro = double(float(o.body_radius > 0 ? o.body_radius : o.radius));   // node +0x30
                const game::ObjectStep st = game::hit_object_at_time_step(*state, fpos(s.flight.pos), s.flight.rot, fpos(o.flight.pos), o.flight.rot,
                                                                          fpos(o.flight.vel), ro, kTime, kDt, ai_max_speed(s));
                out->pos = st.pos; out->dir = st.dir;
                return st.status;
            });
            // RUpdateShipCoords, reference = object node; mode bit 1 (evasion) is missing for "external camera" (like AttackObjectPlan)
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                if (!s.camera && !game::name_equal(s.name, "external camera")) avoid_obstacles(i, obj, pos, dir);
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, &ships_[size_t(obj)].flight.rot);
                return game::rule::kRunning;
            });
            return game::rule_disabling(std::move(hit), std::move(update));
        };
        return p;
    };
    // command "attackobject" 0x4801d0: PRoot 0x4a5f80 (0x475120, type 1 = sequence, setup 0x4a5eb0: GoToRedAlertProcess 0x4bba70) with the
    // leaf plan "AttackObjectPlan" (0x474f40, setup 0x4a5570). Setup: dist = object node+0x30 · 2.5f ([0x5a6ac0]) + ship+0x3b0 + 2000
    // ([0x5a6a30]), v = arc speed 0x4c3130(2000), θ = π/2 ([0x6031e8]). Root RDisabling(RDisabling(sequence3(RDiveAtObject 0x484640,
    // RVeerAwayFromObject 0x486a90(d = 2000, θ, v, dist), RDisabling(U2, RSucceed)), U1), RShootAtObject 0x486e70(Agent)); U1/U2 =
    // RUpdateShipCoords 0x4cac20(own, object node, B0, B1, mode 3).
    auto attack_object_plan = [this, i] {
        game::PlanPtr root = game::plan_node(game::PlanNode::Type::Sequence, "PRoot");
        root->build = [this, i](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            game::ManeuverRules m = maneuver_rules(i);
            return m.red_alert ? m.red_alert() : game::RulePtr{};
        };
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "AttackObjectPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = a.object;
            if (obj < 0 || size_t(obj) >= ships_.size()) return {};   // port guard; the command always sets the object (0x4aa690)
            const ShipInst& s0 = ships_[size_t(i)];
            const ShipInst& o0 = ships_[size_t(obj)];
            game::ManeuverRules m = maneuver_rules(i);
            const double ro0 = double(float(o0.body_radius > 0 ? o0.body_radius : o0.radius));   // node +0x30
            const double dist = ro0 * 2.5 + double(float(s0.radius)) + 2000.0;   // 0x4a5755–0x4a5774 (x87, product not rounded to float)
            const double d = 2000.0, theta = std::numbers::pi * 0.5;
            const double v = m.arc_speed ? m.arc_speed(d) : 0.0;                                   // 0x4a570d: 0x4c3130(ship, 2000)
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto fpos = [](const game::Vec3& q) { return game::Vec3{double(float(q[0])), double(float(q[1])), double(float(q[2]))}; };
            auto obj_state = [this, obj, fpos](game::Vec3& po, game::Vec3& vo, double& ro) {
                const ShipInst& o = ships_[size_t(obj)];
                po = fpos(o.flight.pos);
                vo = fpos(o.flight.vel);
                ro = double(float(o.body_radius > 0 ? o.body_radius : o.radius));
            };
            // RDiveAtObject, step 0x484640 (acc = +0x300 · 0.5)
            auto dive = game::rule_leaf("RDiveAtObject", [this, i, obj, out, dist, v, fpos, obj_state](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                game::Vec3 po, vo; double ro;
                obj_state(po, vo, ro);
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
                const game::ObjectStep st = game::dive_at_object_step(fpos(s.flight.pos), po, ships_[size_t(obj)].flight.rot, vo, dist, v, kDt,
                                                                      ai_max_speed(s), acc);
                out->pos = st.pos; out->dir = st.dir;
                return st.status;
            });
            // RVeerAwayFromObject, step 0x484ee0 (acc = +0x300 raw)
            auto state = std::make_shared<game::VeerObjectState>();
            auto veer = game::rule_leaf("RVeerAwayFromObject", [this, i, obj, out, dist, d, theta, v, state, fpos, obj_state](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                game::Vec3 po, vo; double ro;
                obj_state(po, vo, ro);
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale));
                const game::ObjectStep st = game::veer_away_from_object_step(*state, fpos(s.flight.pos), po, ships_[size_t(obj)].flight.rot, vo, ro,
                                                                             d, theta, v, dist, kDt, ai_max_speed(s), acc);
                out->pos = st.pos; out->dir = st.dir; out->side = st.side;
                return st.status;
            });
            // RUpdateShipCoords, reference = object node, mode 3 (like FleeObjectPlan)
            auto update = [this, i, obj, out] {
                return game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                    ShipInst& s = ships_[size_t(i)];
                    game::Vec3 pos = out->pos, dir = out->dir;
                    if (!s.camera && !game::name_equal(s.name, "external camera")) avoid_obstacles(i, obj, pos, dir);
                    game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, &ships_[size_t(obj)].flight.rot);
                    return game::rule::kRunning;
                });
            };
            // RShootAtObject, step 0x486ca0 (always reports 3): ship = agent+0x50, object = agent+0x78. Continue only if torpedoes
            // (0x4fd890) or phasers (0x4fd810) have no waiting time. P = object node position (float). Torpedoes ready: bank 0x4f1e20(mask
            // 0xf) and on a hit shot 0x4f5850(own, bank, object, 1, 1); after that always phaser bank 0x4f1b60(mask 0xf) and shot
            // 0x4f5850(own, bank, object, 0, 1). Mask 0xf: forward (bit 4) and rear (bit 8) banks; the nearest ready bank with P
            // in the arc wins (0x4f1b60 = 0x4f1e20 except for list +0x12c/+0x130). Port: fire_photon/fire_phasers with a fixed bank,
            // fixed aim point and the object (WeaponOverride); inside of 0x4f5850 there (game::object_lead).
            auto shoot = game::rule_leaf("RShootAtObject", [this, i, obj, fpos](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                if (s.deleted || !s.combat.alive) return game::rule::kRunning;
                auto rest = [this, &s](bool secondary) {   // 0x4fd970 / 0x4fda50
                    std::vector<int> r;
                    const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
                    for (size_t k = 0; k < banks.size(); ++k) {
                        if (bank_res_detached(s, secondary, int(k)) || !weapon_bank_online(s, secondary, int(k))) r.push_back(-1);
                        else if (double(now_) >= banks[k].ready_ms) r.push_back(0);
                        else r.push_back(int(std::ceil(banks[k].ready_ms - double(now_))));
                    }
                    return r;
                };
                const bool torp_ready = game::bank_wait(rest(true)) == 0;
                if (!torp_ready && game::bank_wait(rest(false)) != 0) return game::rule::kRunning;
                const game::Vec3 pt = fpos(ships_[size_t(obj)].flight.pos);
                auto pick = [this, &s, &pt](bool secondary) {   // mask 0xf: both sides, the nearer one wins, tie → smaller index
                    const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
                    std::vector<bool> online(banks.size());
                    for (size_t k = 0; k < online.size(); ++k) online[k] = weapon_bank_online(s, secondary, int(k)) && !bank_res_detached(s, secondary, int(k));
                    int best = -1;
                    double best_d = 0;
                    for (bool fore : {true, false}) {
                        const int b = game::pick_bank(banks, s.flight, pt, double(now_), fore, online);
                        if (b < 0) continue;
                        const game::Vec3 st = game::bank_world_start(s.flight, banks[size_t(b)]);
                        const double dd = std::hypot(pt[0] - st[0], pt[1] - st[1], pt[2] - st[2]);
                        if (best < 0 || dd < best_d || (dd == best_d && b < best)) { best = b; best_d = dd; }
                    }
                    return best;
                };
                WeaponOverride& wo = weapon_override();
                if (torp_ready) {
                    const int tb = pick(true);
                    if (tb >= 0) { wo = {tb, false, &pt, false, obj}; fire_photon(i, nullptr); wo = {}; }
                }
                const int pb = pick(false);
                if (pb >= 0) { wo = {pb, false, &pt, false, obj}; fire_phasers(i, nullptr); wo = {}; }
                return game::rule::kRunning;
            });
            auto inner = game::rule_disabling(update(), game::rule_succeed());
            auto seq = game::rule_sequential3(std::move(dive), std::move(veer), std::move(inner));
            return game::rule_disabling(game::rule_disabling(std::move(seq), update()), std::move(shoot));
        };
        root->add(std::move(p));
        return root;
    };
    // command "Tractor" 0x482310: leaf plan 0x49c280 ("Tractor" 0x5cb7c0, 0x474f40 without id, setup 0x49b880), target 0x4aa600, +0x40c = 3.
    auto grab_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "Tractor");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) { return game::tractor_rules(maneuver_rules(i), a.log); };
        return p;
    };
    // command "OrbitShip" 0x481a20: leaf plan 0x499880 ("Orbit" 0x5cb65c, 0x474f40 without id and callback, setup 0x499230), target 0x4aa600,
    // change of plan 0x476af0, +0x40c = 3. Setup: RDisabling 0x4a8460(RFlyToOrbit 0x4b3b20, RUpdateShipCoords 0x4cac20 mode 3, reference = node
    // of the target). Values: d = (node radius own + target, +0x30) · 1.5 ([0x5a69c8]), arc_v = 0x4c31b0(own) · 0.2 ([0x5a6ae8]), axis =
    // column 2 of the target rotation (node+0x68, 0x470be0), position (0,0,0), direction (0,0,1). d and arc_v apply from the setup on.
    auto orbit_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "Orbit");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) {
            game::ManeuverRules m = maneuver_rules(i);
            const int ti = ships_[size_t(i)].ai_target;
            const ShipInst* t0 = ti >= 0 && size_t(ti) < ships_.size() ? &ships_[size_t(ti)] : nullptr;
            const double d = m.node_radius_sum() * 1.5;
            const double arc_v = ai_max_speed(ships_[size_t(i)]) * 0.2;
            // Port: without a target (0,0,0); the original then reads null+0xfc (0x499230, crash)
            auto axis = std::make_shared<game::Vec3>(t0 ? game::Vec3{t0->flight.rot[2], t0->flight.rot[5], t0->flight.rot[8]} : game::Vec3{0, 0, 0});
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto fly = game::rule_leaf("RFlyToOrbit", [this, i, d, arc_v, axis, out](game::RuleNode&) {
                const game::TrackRecord* t = plan_track(i);
                if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
                const ShipInst& s = ships_[size_t(i)];
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;   // +0x300 · [0x5a6e28]
                const game::OrbitStep st = game::fly_to_orbit_step(*axis, s.flight.pos, t->pos, d, arc_v, kDt, ai_max_speed(s), acc);
                out->pos = st.pos; out->dir = st.dir;
                return game::rule::kRunning;   // 0x4b39c5: always 3
            });
            return game::rule_disabling(std::move(fly), m.update_coords(out));
        };
        return p;
    };
    // command "FollowObject" 0x480f80: log 0x5ca80c, controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), leaf plan 0x497d60
    // ("FollowObjectPlan" 0x5cb5f0, without id and callback, setup 0x4977d0, plan+0x48 = object, plan+0x4c = −1.0), 0x476af0, +0x40c = 3.
    // Setup: d = plan+0x4c if > 0 or = 0; otherwise (always, −1) own radius +0x3b0 · 2 ([0x5a6ac4]) + object node+0x30 · 2.5
    // ([0x5a6ac0], x87); second distance 0; v1 = 0x4c31b0 · 0.02 ([0x5a6ac8]), v2 = · 0.04 ([0x5a6ad0]); position (0,0,0), direction (0,0,1).
    // Root RDisabling 0x4a8460(RFlyToPointBehindObject 0x4b0db0 ("RFlyToPointBehindObject" 0x5cc170, step 0x4afa10),
    // RUpdateShipCoords 0x4cac20 with object node, mode 2 for "external camera", otherwise 3 (0x497b0b)).
    // command "crashintoobject" 0x480730: log 0x5ca680, otherwise like FollowObject, but leaf plan 0x497e60 (same name 0x5cb5f0,
    // same setup 0x4977d0) with plan+0x4c = 0.0 (arguments 0, 0 as double) → d = 0 (0x4978e2: fcomp 0 against d, d ≥ 0 stays).
    // command "flytoobjectthenaioff" 0x480df0: log 0x5ca7a0, controller+0x12c &= ~2, 0x4aa690, leaf plan 0x4976d0
    // ("FlyToObjectThenAIOffPlan" 0x5cb5d4, table 0x5a6c68, plan+0x4c = −1.0, setup 0x497020), 0x476af0, +0x40c = 3. Setup 0x497020 like
    // 0x4977d0 (same distance calculation 0x497132, v1/v2 0x5a6ac8/0x5a6ad0, mode 0x49736b), but root 0x4a9390(RFlyToPointBehindObject,
    // RUpdateShipCoords, RSequential 0x4a8460(SucceedWhenStopped 0x4c5260, TurnShipAIOff 0x4c53b0)) and log
    // "  Loading FlyToObjectThenAIOffProcess for ship %s object %s" (0x5cb594).
    auto follow_object_plan = [this, i](double dist, bool then_off) {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, then_off ? "FlyToObjectThenAIOffPlan" : "FollowObjectPlan");
        p->build = [this, i, dist, then_off](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = a.object;
            if (obj < 0 || size_t(obj) >= ships_.size()) return {};   // port guard; the command always sets the object
            const ShipInst& s0 = ships_[size_t(i)];
            const ShipInst& o0 = ships_[size_t(obj)];
            const double d = dist >= 0.0 ? dist : double(float(s0.radius)) * 2.0 + double(float(o0.body_radius > 0 ? o0.body_radius : o0.radius)) * 2.5;
            const double vm = ai_max_speed(s0);
            const double v1 = vm * 0.02, v2 = vm * 0.04;
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto fpos = [](const game::Vec3& q) { return game::Vec3{double(float(q[0])), double(float(q[1])), double(float(q[2]))}; };
            // step 0x4afa10: like 0x4ae2a0, but target from the object node: position +0xbc, rotation +0x68, motion +0xb0 (0x4afbab–0x4afc1b);
            // vmax 0x4c31b0, acc = +0x300 · 0.5 ([0x5a6e28]); always 3.
            auto fly = game::rule_leaf("RFlyToPointBehindObject", [this, i, obj, d, v1, v2, out, fpos](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const ShipInst& o = ships_[size_t(obj)];
                game::Mat3 m;
                for (size_t k = 0; k < 9; ++k) m[k] = double(float(o.flight.rot[k]));
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
                const game::FollowStep g = game::fly_to_point_behind(fpos(s.flight.pos), fpos(o.flight.pos), fpos(o.flight.vel), m, d, 0.0, v1, v2,
                                                                     kDt, ai_max_speed(s), acc, true);
                out->pos = g.pos; out->dir = g.dir;
                return game::rule::kRunning;
            });
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                if (!s.camera && !game::name_equal(s.name, "external camera")) avoid_obstacles(i, obj, pos, dir);   // mode 3
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, &ships_[size_t(obj)].flight.rot);
                return game::rule::kRunning;
            });
            if (!then_off) return game::rule_disabling(std::move(fly), std::move(update));
            // SucceedWhenStopped 0x4c4d60: first call (own state 4) → 3, then 1 at standstill (game::ship_stopped), otherwise 3
            auto fresh = std::make_shared<bool>(true);
            auto stopped = game::rule_leaf("SucceedWhenStopped", [this, i, fresh](game::RuleNode&) {
                if (*fresh) { *fresh = false; return game::rule::kRunning; }
                const ShipInst& s = ships_[size_t(i)];
                return game::ship_stopped(s.hist_pos[2], s.hist_pos[1], s.hist_rot[1], s.hist_rot[0]) ? game::rule::kDone1 : game::rule::kRunning;
            });
            // TurnShipAIOff 0x4c5380: ship+0x40c = 0, state 1 (as with stopThenOff: "off")
            auto off = game::rule_leaf("TurnShipAIOff", [this, i](game::RuleNode&) {
                ships_[size_t(i)].ai_off_prev = ships_[size_t(i)].ai_action;
                ships_[size_t(i)].ai_action = "off";
                return game::rule::kDone1;
            });
            log_line("  Loading FlyToObjectThenAIOffProcess for ship " + s0.name + " object " + o0.name);
            return game::rule_disabling3(std::move(fly), std::move(update), game::rule_sequential(std::move(stopped), std::move(off)));
        };
        return p;
    };
    // formation commands fp* 0x481040: plan 0x49e090 = sequence "FollowPattern" (0x475120, type 1, without setup) with the leaf "FollowPattern"
    // (0x474f40, without id and callback, setup 0x49db50). Setup: root RDisabling 0x4a8460(RFollowPattern 0x4d9d40(own, target, offset
    // controller+0xe0 through 0x49e020, B0, B1), RUpdateShipCoords 0x4cac20(…, mode 2 for "external camera", otherwise 3)).
    // Step RFollowPattern 0x4d7920 = game::follow_pattern_step: target position/rotation from the detection record (0x4a2620, 0x4af800),
    // own position +0xfc → +0xbc, radius +0x3b0, acc = +0x300, vmax 0x4c31b0, arc speed 0x4c3130.
    auto follow_pattern_plan = [this, i] {
        game::PlanPtr root = game::plan_node(game::PlanNode::Type::Sequence, "FollowPattern");
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "FollowPattern");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = ships_[size_t(i)].ai_target;
            const game::Vec3 offset = a.pattern_offset;   // controller+0xe0 (0x49e020)
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto arc = maneuver_rules(i).arc_speed;
            auto fp = game::rule_leaf("RFollowPattern", [this, i, offset, out, arc](game::RuleNode&) {
                const game::TrackRecord* t = plan_track(i);
                if (!t) return game::rule::kRunning;   // Port: without a target no output (open)
                const ShipInst& s = ships_[size_t(i)];
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale));
                const game::FollowPatternStep st = game::follow_pattern_step(s.flight.pos, double(float(s.radius)), t->pos, t->rot, offset, kDt,
                                                                             ai_max_speed(s), acc, arc);
                out->pos = st.pos; out->dir = st.dir;
                return st.status;
            });
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                const bool has_obj = obj >= 0 && size_t(obj) < ships_.size();
                if (!s.camera && !game::name_equal(s.name, "external camera")) avoid_obstacles(i, obj, pos, dir);   // mode 3
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, has_obj ? &ships_[size_t(obj)].flight.rot : nullptr);
                return game::rule::kRunning;
            });
            return game::rule_disabling(std::move(fp), std::move(update));
        };
        root->add(std::move(p));
        return root;
    };
    // command "stickto" 0x4820c0: leaf plan 0x48bc20 ("StickToTargetShipPlan" 0x5cb368, 0x474f40 without id and callback, setup 0x48b490,
    // plan+0x48 = target). The command sets the target beforehand through 0x4aa540 (agent+0x54), the rules read it there (0x482750 → 0x4aaa70).
    auto stick_to_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "StickToTargetShipPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            return game::stick_to_target_ship2_rules(maneuver_rules(i), *a.rng, a.log);
        };
        return p;
    };
    // command "faceandshoot" 0x480930: leaf plan 0x49b710 ("FaceAndShootPlan" 0x5cb788, 0x474f40 without id and callback, setup 0x49a960,
    // plan+0x48 = target, plan+0x4c = 0x100). Port: plan+0x48 is in ai_target as with the other command plans.
    auto face_shoot_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "FaceAndShootPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            return game::face_and_shoot_process_rules(maneuver_rules(i), a.flags, game::agent_flag::kFacingAndShooting, a.log);
        };
        return p;
    };
    // command "spinandshoot" 0x481f70: leaf plan 0x49c620 ("SpinAndShootPlan" 0x5cb7e8, 0x474f40 without id and callback, setup 0x49c310,
    // plan+0x48 = target). Port: plan+0x48 is in ai_target.
    auto spin_shoot_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "SpinAndShootPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            return game::spin_and_shoot_rules(maneuver_rules(i), a.log);
        };
        return p;
    };
    // command "followandshoot" 0x480f10: leaf plan 0x49e7d0 ("FollowAndShoot" 0x5cb834, 0x474f40 without id and callback, setup 0x49e160,
    // EDX = 0: no plan+0x48, target = agent+0x54 from 0x4aa600). Port: the target is in ai_target.
    // WaitClose 0x4a1490: leaf plan "WaitClose <ship>" (0x5cba64, 0x474f40 without id and callback), setup 0x4a1430 = 0x4a0fd0(5000, 10000)
    // ([0x40b38800…] = 5000,0, [0x40c38800…] = 10000,0)
    auto wait_close_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "WaitClose " + ships_[size_t(i)].name);
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) { return wait_rules(i, 5000.0, 10000.0); };
        return p;
    };
    // WaitMid 0x4a1530: leaf plan "WaitMid <ship>" (0x5cba74, 0x474f40 without id and callback), setup 0x4a1450 = 0x4a0fd0(10000, 50000)
    // ([0x40c38800…] = 10000.0, [0x40e86a00…] = 50000.0). Only caller: 0x4aa950/0x4aa9c0 through message 7.
    auto wait_mid_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "WaitMid " + ships_[size_t(i)].name);
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) { return wait_rules(i, 10000.0, 50000.0); };
        return p;
    };
    // command "StopAndFace" 0x482220: leaf plan 0x49a610 ("StopAndFacePlan" 0x5cb6a0, 0x474f40 without id, setup 0x49a1a0, target = plan+0x48).
    // Root RDisabling 0x4a8460(RStopAndFace 0x4eae90(agent, target, d, B, 0) → +0x2c, RUpdateShipCoords 0x4cac20(own, target+0xfc, B, 0,
    // mode 3) → +0x30). d = (target+0x3b0 + own+0x3b0) · 1.5 ([0x5a69c8], x87 without float rounding of the sum), B: position (0,0,0), direction (0,0,1).
    auto stop_face_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "StopAndFacePlan");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) -> game::RulePtr {
            const ShipInst& s0 = ships_[size_t(i)];
            const int tg = s0.ai_target;
            if (tg < 0 || size_t(tg) >= ships_.size()) return {};   // port guard; the command always sets the target
            const double d = (double(float(ships_[size_t(tg)].radius)) + double(float(s0.radius))) * 1.5;
            game::ManeuverRules m = maneuver_rules(i);
            if (!m.stop_and_face || !m.update_coords) return {};
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            return game::rule_disabling(m.stop_and_face(d, out), m.update_coords(out));
        };
        return p;
    };
    auto follow_shoot_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "FollowAndShoot");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            return game::follow_and_shoot_rules(maneuver_rules(i), a.log);
        };
        return p;
    };
    // command "Orbit" 0x481a80 (object target, no log): controller+0x12c &= ~2, 0x4aa690 (controller+0x78 = object), leaf plan 0x499f60
    // ("OrbitObject" 0x5cb664, 0x474f40 without id and callback, setup 0x499910), change of plan 0x476af0, +0x40c = 3. Setup: RDisabling
    // 0x4a8460(RFlyToOrbitObject 0x4b4170, RUpdateShipCoords 0x4cac20 mode 3, reference = object node). Values: d = node radius own · 1.5
    // ([0x5a69c8]) + object node+0x30 · 2.5 ([0x5a6ac0], x87 without float rounding), arc_v = 0x4c31b0(own) · 0.2 ([0x5a6ae8]), axis =
    // column 2 of the object rotation (node+0x68, 0x470be0), position (0,0,0), direction (0,0,1).
    auto orbit_object_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "OrbitObject");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = a.object;
            if (obj < 0 || size_t(obj) >= ships_.size()) return {};   // port guard; the command always sets the object (0x4aa690)
            const ShipInst& s0 = ships_[size_t(i)];
            const ShipInst& o0 = ships_[size_t(obj)];
            const double d = double(float(s0.radius)) * 1.5 + double(float(o0.body_radius > 0 ? o0.body_radius : o0.radius)) * 2.5;
            const double arc_v = ai_max_speed(s0) * 0.2;
            auto axis = std::make_shared<game::Vec3>(game::Vec3{o0.flight.rot[2], o0.flight.rot[5], o0.flight.rot[8]});
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto fpos = [](const game::Vec3& q) { return game::Vec3{double(float(q[0])), double(float(q[1])), double(float(q[2]))}; };
            // Step 0x4b3ca0: like RFlyToOrbit 0x4b35b0, only target position = object node+0xbc (float) instead of the track record; call 0x4b2520 with
            // the same arguments (vmax 0x4c31b0, acc = +0x300 · 0.5 [0x5a6e28]); third output back into the axis; always 3 (0x4b40d1).
            auto fly = game::rule_leaf("RFlyToOrbitObject", [this, i, obj, d, arc_v, axis, out, fpos](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
                const game::OrbitStep st = game::fly_to_orbit_step(*axis, fpos(s.flight.pos), fpos(ships_[size_t(obj)].flight.pos), d, arc_v, kDt,
                                                                   ai_max_speed(s), acc);
                out->pos = st.pos; out->dir = st.dir;
                return game::rule::kRunning;
            });
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                avoid_obstacles(i, obj, pos, dir);
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, &ships_[size_t(obj)].flight.rot);
                return game::rule::kRunning;
            });
            return game::rule_disabling(std::move(fly), std::move(update));
        };
        return p;
    };
    // command "WaitInOrbit" 0x482500: leaf plan 0x4a1db0 ("WaitInOrbit" 0x5cba8c, 0x474f40 without id, setup 0x4a1670), object = controller+0x78.
    // Node: d = (own+0xfc → +0x30 + object node+0x30) · 1.5 ([0x5a69c8], x87 fld/fadd float), arc_v = 0x4c31b0(own) · 0.2
    // ([0x5a6ae8]), axis = column 2 of the object rotation (node+0x68, 0x470be0(…, 2)), position (0,0,0), direction (0,0,1), mode 3,
    // r_far = 10000 (0x40c38800), r_near = 5000 (0x40b38800), B = 0. Root 0x4a9390(RFlyToOrbitObject 0x4b4170(own, object, d, arc_v,
    // axis → position, direction, axis), RUpdateShipCoords 0x4cac20(own, object node, position, direction, mode 3), FindEnemyTarget
    // 0x4fe1a0(own, 10000, 5000, B)).
    auto wait_orbit_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "WaitInOrbit");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = a.object;
            if (obj < 0 || size_t(obj) >= ships_.size()) return {};   // port guard; the command always sets the object (0x4aa690)
            const ShipInst& s0 = ships_[size_t(i)];
            const ShipInst& o0 = ships_[size_t(obj)];
            const double d = (double(float(s0.radius)) + double(float(o0.body_radius > 0 ? o0.body_radius : o0.radius))) * 1.5;
            const double arc_v = ai_max_speed(s0) * 0.2;
            auto axis = std::make_shared<game::Vec3>(game::Vec3{o0.flight.rot[2], o0.flight.rot[5], o0.flight.rot[8]});
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto fpos = [](const game::Vec3& q) { return game::Vec3{double(float(q[0])), double(float(q[1])), double(float(q[2]))}; };
            // step 0x4b3ca0 as in the plan OrbitObject
            auto fly = game::rule_leaf("RFlyToOrbitObject", [this, i, obj, d, arc_v, axis, out, fpos](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;
                const game::OrbitStep st = game::fly_to_orbit_step(*axis, fpos(s.flight.pos), fpos(ships_[size_t(obj)].flight.pos), d, arc_v, kDt,
                                                                   ai_max_speed(s), acc);
                out->pos = st.pos; out->dir = st.dir;
                return game::rule::kRunning;
            });
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                avoid_obstacles(i, obj, pos, dir);
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, &ships_[size_t(obj)].flight.rot);
                return game::rule::kRunning;
            });
            // FindEnemyTarget 0x4fe1a0 as in wait_rules (described there); engine.hpp stays unchanged, hence rebuilt here.
            auto find = game::rule_leaf("FindEnemyTarget", [this, i](game::RuleNode&) {
                const ShipInst& me = ships_[size_t(i)];
                std::vector<int> idx;
                std::vector<game::Vec3> pos;
                for (size_t k = 0; k < ships_.size(); ++k) {
                    const ShipInst& o = ships_[k];
                    if (int(k) == i || o.deleted || o.camera || o.hidden || (o.cloak & 4)) continue;
                    if (o.system != me.system || game::name_equal(o.name, "external camera")) continue;
                    if (std::find(me.enemies.begin(), me.enemies.end(), int(k)) == me.enemies.end()) continue;
                    idx.push_back(int(k));
                    pos.push_back(o.flight.pos);
                }
                const int b = game::find_enemy_target(me.flight.pos, me.flight.rot, pos, 10000.0, 5000.0, ai_rng_);
                if (b < 0) return game::rule::kRunning;
                ships_[size_t(i)].ai_target = idx[size_t(b)];
                if (ships_[size_t(i)].ai_action == "waitinorbit") ships_[size_t(i)].ai_action = "attack";   // Port: as in wait_rules
                if (auto it = plan_agents_.find(i); it != plan_agents_.end()) it->second->post(7, game::build_attack_root(attack_hooks(i)));
                return game::rule::kDone1;
            });
            return game::rule_disabling3(std::move(fly), std::move(update), std::move(find));
        };
        return p;
    };
    // command "flee" 0x4809e0: log, leaf plan 0x49d470 ("Flee" 0x5cb814, 0x474f40 without id and callback, setup 0x49d0a0), change of plan
    // 0x476af0, +0x40c = 3; neither controller flag 2 nor target are touched. Setup: position (0,0,0), direction (0,0,1) (0x49d231), reference 0;
    // mode 2 for "external camera", otherwise 3 (0x49d263). Root RDisabling 0x4a8460(RFleeEnemies 0x4d77b0 → +0x2c, RUpdateShipCoords → +0x30).
    auto flee_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "Flee");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) {
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            // 0x4d70c0: enemies = all ships of the sequence 0x510440 except the own one and "external camera", with an enemy entry (0x4aa790);
            // unlike FindEnemyTarget without sector and cloak check
            auto run = game::rule_leaf("RFleeEnemies", [this, i, out](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                std::vector<game::Vec3> q;
                for (size_t k = 0; k < ships_.size(); ++k) {
                    const ShipInst& o = ships_[k];
                    if (int(k) == i || o.deleted || o.camera || game::name_equal(o.name, "external camera")) continue;
                    if (std::find(s.enemies.begin(), s.enemies.end(), int(k)) == s.enemies.end()) continue;
                    q.push_back(o.flight.pos);
                }
                const game::OrbitStep st = game::flee_enemies_step(s.flight.pos, {s.flight.rot[2], s.flight.rot[5], s.flight.rot[8]}, q, kDt,
                                                                   ai_max_speed(s));
                out->pos = st.pos; out->dir = st.dir;
                return game::rule::kRunning;   // 0x4d7711: always 3
            });
            // RUpdateShipCoords mode 3, reference 0: evasion on copies of the desired values (0x4ca8b9), turn limiter
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                avoid_obstacles(i, -1, pos, dir);
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, nullptr);
                return game::rule::kRunning;
            });
            return game::rule_disabling(std::move(run), std::move(update));
        };
        return p;
    };
    // command "fleeobject" 0x480a20: leaf plan 0x496f20 ("FleeObjectPlan" 0x5cb584, size 0x54, 0x474f40 without id, setup 0x496a60) with
    // plan+0x48 = object, +0x4c = D (double, from the dispatcher 0x4abc2e: 20000.0). Setup: inputs object node (0x46a0a0), controller, ship,
    // object, D, position (0,0,0), direction (0,0,1), mode 2 for "external camera", otherwise 3 (0x496ce0). Root 0x4a9390(RFleeObject
    // 0x4b16b0(ship, object, D, B0, B1), RUpdateShipCoords 0x4cac20(ship, object node, B0, B1, mode), FollowMonitorTarget
    // 0x4fe6f0(controller)); log "  Loading FleeObject for %s" (0x5cb564).
    auto flee_object_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "FleeObjectPlan");
        p->build = [this, i](game::PlanAgent& a, game::PlanNode&) -> game::RulePtr {
            const int obj = a.object;
            if (obj < 0 || size_t(obj) >= ships_.size()) return {};   // port guard; the command always sets the object (0x4aa690)
            const double d = 20000.0;
            log_line("  Loading FleeObject for " + ships_[size_t(obj)].name);
            auto out = std::make_shared<game::SteerOutputs>();
            out->dir = {0, 0, 1};
            auto run = game::rule_leaf("RFleeObject", [this, i, obj, d, out](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const ShipInst& o = ships_[size_t(obj)];
                const game::Vec3 pe{double(float(s.flight.pos[0])), double(float(s.flight.pos[1])), double(float(s.flight.pos[2]))};
                const game::Vec3 po{double(float(o.flight.pos[0])), double(float(o.flight.pos[1])), double(float(o.flight.pos[2]))};
                const game::Vec3 vo{double(float(o.flight.vel[0])), double(float(o.flight.vel[1])), double(float(o.flight.vel[2]))};
                // node radius +0x30: in the port planets keep it in body_radius, ships in radius
                const double ro = double(float(o.body_radius > 0 ? o.body_radius : o.radius));
                const double acc = double(float(s.def.max_acceleration[2] * game::kShpAccScale)) * 0.5;   // +0x300 · [0x5a6e28]
                const game::OrbitStep st = game::flee_object_step(pe, po, o.flight.rot, vo, ro, d, kDt, ai_max_speed(s), acc);
                out->pos = st.pos; out->dir = st.dir;
                return game::rule::kRunning;
            });
            // RUpdateShipCoords, reference = object node: mode 3 evades (0x4c0870, object exempt as reference and controller+0x78)
            auto update = game::rule_leaf("RUpdateShipCoords", [this, i, obj, out](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                game::Vec3 pos = out->pos, dir = out->dir;
                if (!s.camera && !game::name_equal(s.name, "external camera")) avoid_obstacles(i, obj, pos, dir);   // mode 2 ("external camera") without evasion
                game::steer_to(s.flight, s.def, pos, dir, kDt, ai_max_speed(s), true, true, &ships_[size_t(obj)].flight.rot);
                return game::rule::kRunning;
            });
            // FollowMonitorTarget 0x4fe690: command target controller+0x54 set and in another sector (0x4c31e0) → log 0x5ccdf8 and
            // message 7 with plan "Stop" 0x49cac0 (0x476ab0); always 3. Port: Stop through start_stop (its command log and
            // target reset are additions of the port, as in step_ai_follow).
            auto monitor = game::rule_leaf("FollowMonitorTarget", [this, i](game::RuleNode&) {
                const ShipInst& s = ships_[size_t(i)];
                const int t = s.ai_target;
                if (t >= 0 && size_t(t) < ships_.size() && ships_[size_t(t)].system != s.system) {
                    log_line("FollowMonitorTarget triggered - stopping.");
                    start_stop(i);
                }
                return game::rule::kRunning;
            });
            return game::rule_disabling3(std::move(run), std::move(update), std::move(monitor));
        };
        return p;
    };
    // command "tailgunner" 0x4822d0: leaf plan 0x49fc80 ("TailGunnerPlan" 0x5cb950, setup 0x49fbb0), root only RTailGunner 0x500f70
    // (step 0x5008e0) without a steering rule; +0x40c = 1 (plan running, not steered). Result 3 in every branch.
    auto tail_plan = [this, i] {
        game::PlanPtr p = game::plan_node(game::PlanNode::Type::Leaf, "TailGunnerPlan");
        p->build = [this, i](game::PlanAgent&, game::PlanNode&) {
            return game::rule_leaf("RTailGunner", [this, i](game::RuleNode&) {
                ShipInst& s = ships_[size_t(i)];
                // mask: 0xb (phaser, torpedo, rear); PhaserDisable (ship+0x137 bit 8) → 9 (phaser only, quirk of the original).
                // The original sets the torpedo disable ship+0x16b bit 8 (→ 0xb or 0xa) nowhere.
                unsigned mask = s.combat.disable_mode ? 9u : 0xbu;
                if (s.combat.torpedoes <= 0) mask &= ~2u;   // ship+0x182 ≤ 0
                int rear = 0;
                for (const auto& b : s.combat.phaser_banks) rear += b.fore ? 0 : 1;
                if (rear == 0) mask &= ~1u;   // ship+0x12c == ship+0x12e: no rear phaser bank
                if (!(mask & 3u)) return game::rule::kRunning;
                const int t = s.combat.target;   // 0x528cf0
                if (t < 0 || size_t(t) >= ships_.size() || t == i || ships_[size_t(t)].deleted) return game::rule::kRunning;
                const ShipInst& z = ships_[size_t(t)];
                // port targets are always ships (kind 1); the branch for other objects (0x500d68, 0x4f5850) is omitted
                if ((z.cloak & 4) || z.combat.disabled) return game::rule::kRunning;   // Z+0x1cc & 4 or & 0x400
                // player ship (0x510840): instead of the enemy entry Z+0x1cc & 0x200000 – in the port plans run for AI ships only
                if (std::find(s.enemies.begin(), s.enemies.end(), t) == s.enemies.end()) return game::rule::kRunning;   // 0x4aa790
                const game::Vec3 me = s.flight.pos, him = z.flight.pos;
                const double dx = him[0] - me[0], dy = him[1] - me[1], dz = him[2] - me[2], d2 = dx * dx + dy * dy + dz * dz;
                const int stage = game::range_stage(game::surface_gap_sq(me, him, s.radius, z.radius));   // 0x5103f0(…, 0x20)
                // subtarget path 0x5014d0: current subtarget (0x5290d0; ship+0x1cc bit 0x800 is set nowhere in sfad3d.exe). Destroyed (kind 1
                // res+0x40 & 0x400, kind 2 sys+0x28 & 0x400, 0x5014c0) → no subtarget path. Points of the next attack point (0x4fe810)
                // with the same subtarget (0x4f9440: kind 1 same resource, kind 2 same system, kind 3 never), position through 0x4f96c0.
                const std::vector<game::Vec3> pts = subtarget_points(i, t);
                auto online = [this, &s](bool secondary) {
                    std::vector<bool> o(secondary ? s.combat.photon_banks.size() : s.combat.phaser_banks.size());
                    for (size_t k = 0; k < o.size(); ++k) o[k] = weapon_bank_online(s, secondary, int(k)) && !bank_res_detached(s, secondary, int(k));
                    return o;
                };
                auto rest = [this, &s](bool secondary) {   // 0x4fd970 / 0x4fda50
                    std::vector<int> out;
                    const auto& banks = secondary ? s.combat.photon_banks : s.combat.phaser_banks;
                    for (size_t k = 0; k < banks.size(); ++k) {
                        if (bank_res_detached(s, secondary, int(k)) || !weapon_bank_online(s, secondary, int(k))) out.push_back(-1);
                        else if (double(now_) >= banks[k].ready_ms) out.push_back(0);
                        else out.push_back(int(std::ceil(banks[k].ready_ms - double(now_))));
                    }
                    return out;
                };
                const game::BankAim ta = (mask & 2u) ? game::pick_bank_centered(s.combat.photon_banks, s.flight, pts, double(now_), false, online(true))
                                                     : game::BankAim{};
                const game::BankAim pa = (mask & 1u) ? game::pick_bank_centered(s.combat.phaser_banks, s.flight, pts, double(now_), false, online(false))
                                                     : game::BankAim{};
                WeaponOverride& wo = weapon_override();
                auto shoot = [&](bool torpedo, const game::BankAim& a) {
                    game::Vec3 aim;
                    if (a.bank >= 0) { aim = pts[size_t(a.point)]; wo = {a.bank, true}; }   // 0x4f39b0 with bank
                    else { aim = attack_point_world(t, me); wo = {-1, true}; }              // 0x4faec0, then 0x4f25c0/0x4f2860 with −1
                    if (torpedo) fire_photon(i, &aim); else fire_phasers(i, &aim);
                    wo = {};
                };
                // torpedo: level ≤ 2, d² ≤ 9 000 000 ([0x5a7ae8], test ah,0x41), no waiting time (0x4fd890)
                if ((mask & 2u) && game::bank_wait(rest(true)) == 0 && stage <= 2 && d2 <= 9000000.0) shoot(true, ta);
                if ((mask & 1u) && stage <= 3) shoot(false, pa);   // phaser: level ≤ 3, without a waiting time check
                return game::rule::kRunning;
            });
        };
        return p;
    };
    const std::string want = tractor_fight ? "TractorFight1Plan" : tractor ? "Tractor" : orbit ? "Orbit" : flee ? "Flee" : tail ? "TailGunnerPlan" : ram ? "RamAttackPlan" : shoot_at ? "JustShoot" : wait_afar ? "WaitAfar " + sh.name : wait_close ? "WaitClose " + sh.name : wait_mid ? "WaitMid " + sh.name : stop_face ? "StopAndFacePlan" : photon1x ? "ShootPhoton1xPlan" : phaser1x_at ? "ShootPhaser1xPlan" : photon1x_obj ? "ShootPhoton1xAtObjectPlan" : blind ? "BlindlyShootPlan" : phaser1x ? "ShootPhaser1xAtObjectPlan" : flee_obj ? "FleeObjectPlan" : attack_obj ? "AttackObjectPlan" : hit_obj ? "HitObjectAtSpecifiedTimePlan" : orbit_obj ? "OrbitObject" : wait_orbit ? "WaitInOrbit" : follow_obj || crash_obj ? "FollowObjectPlan" : fly_off ? "FlyToObjectThenAIOffPlan" : hide_planet ? "HideBehindPlanetPlan" : buzz_ship ? "BuzzAroundShipPlan" : follow_pat ? "FollowPattern" : stick_to ? "StickToTargetShipPlan" : dumb ? "DumbAttackPlan" : face_shoot ? "FaceAndShootPlan" : spin_shoot ? "SpinAndShootPlan" : follow_shoot ? "FollowAndShoot" : std::string();
    auto make = [&] {
        return tractor_fight ? tractor_plan() : tractor ? grab_plan() : orbit ? orbit_plan() : flee ? flee_plan() : tail ? tail_plan() : ram ? ram_plan() : shoot_at ? just_shoot_plan() : wait_afar ? wait_afar_plan(i) : wait_close ? wait_close_plan() : wait_mid ? wait_mid_plan() : stop_face ? stop_face_plan() : photon1x ? photon1x_plan() : phaser1x_at ? phaser1x_at_plan() : photon1x_obj ? photon1x_obj_plan() : blind ? blind_plan() : phaser1x ? phaser1x_plan() : flee_obj ? flee_object_plan() : attack_obj ? attack_object_plan() : hit_obj ? hit_object_plan() : orbit_obj ? orbit_object_plan() : wait_orbit ? wait_orbit_plan() : follow_obj ? follow_object_plan(-1.0, false) : crash_obj ? follow_object_plan(0.0, false) : fly_off ? follow_object_plan(-1.0, true) : hide_planet ? hide_planet_plan() : buzz_ship ? buzz_plan() : follow_pat ? follow_pattern_plan() : stick_to ? stick_to_plan() : dumb ? game::build_dumb_attack_plan(attack_hooks(i)) : face_shoot ? face_shoot_plan() : spin_shoot ? spin_shoot_plan() : follow_shoot ? follow_shoot_plan()
                                                                                          : game::build_attack_root(attack_hooks(i));
    };
    auto& ag = plan_agents_[i];
    if (!ag) {
        ag = std::make_unique<game::PlanAgent>();
        ag->rng = &ai_rng_;
        ag->set_plan(make());
    } else {
        std::string cur = ag->root() ? ag->root()->name : std::string();
        if (cur == "PRoot" && !ag->root()->children.empty() && ag->root()->children[0]->name == "AttackObjectPlan") cur = "AttackObjectPlan";
        const bool cur_order = cur == "TractorFight1Plan" || cur == "Tractor" || cur == "Orbit" || cur == "Flee" || cur == "TailGunnerPlan" || cur == "RamAttackPlan" || cur == "JustShoot" || cur == "ShootPhoton1xPlan" || cur == "ShootPhaser1xPlan" || cur == "ShootPhoton1xAtObjectPlan" || cur == "ShootPhaser1xAtObjectPlan" || cur == "FleeObjectPlan" || cur == "AttackObjectPlan" || cur == "OrbitObject" || cur == "WaitInOrbit" || cur == "FollowObjectPlan" || cur == "HitObjectAtSpecifiedTimePlan" || cur == "FlyToObjectThenAIOffPlan" || cur == "HideBehindPlanetPlan" || cur == "BuzzAroundShipPlan" || cur == "FollowPattern" || cur == "StickToTargetShipPlan" || cur == "DumbAttackPlan" || cur == "FaceAndShootPlan" || cur == "SpinAndShootPlan" || cur == "FollowAndShoot" || cur == "StopAndFacePlan" ||
                               (wait_afar && cur == "WaitAfar " + sh.name) || (wait_close && cur == "WaitClose " + sh.name) || (wait_mid && cur == "WaitMid " + sh.name);   // WaitAfar also arrives as message 7 from MonitorTarget
        if ((cur_order ? cur : std::string()) != want) ag->set_plan(make());   // Befehlswechsel: 0x476af0
    }
    ag->tick();
    if (ag->log.size() > kLogKeep) ag->log.erase(ag->log.begin(), ag->log.end() - long(kLogKeep));
    game::FlightFlags fl = flight_flags(i);
    fl.controlled = !tail && !shoot_at && !photon1x && !phaser1x && !phaser1x_at && !photon1x_obj && !blind && sh.ai_action != "off";   // TurnShipAIOff in the same tick   // AI bit +0x40c (3 = plan running and steered; tailgunner 1 = plan running only)
    game::movement_step(sh.flight, sh.def, kDt, &sh.power, fl);
    update_path(i);
    return true;
}

}  // namespace sfa::engine
