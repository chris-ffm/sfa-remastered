#include "game/ai_attack_plan.hpp"
#include "game/ai_agent.hpp"

#include "game/ai_steer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace sfa::game {

int wait_to_see_enemy_check(bool target_cloaked, const std::function<int()>& lost_ticks, const std::function<bool()>& sees) {
    if (target_cloaked && lost_ticks() >= 40) return 2;   // 0x4a1e40
    return sees() ? 1 : 0;
}

int loiter_check(bool has_target, const std::function<int()>& lost_ticks, bool target_disabled,
                 const std::function<bool()>& target_marked, const std::string& target_name, std::vector<std::string>& log) {
    if (!has_target) return 0;                            // 0x489880
    const int lost = lost_ticks();
    if (lost < 0 || lost >= 50) return 2;
    if (target_disabled && target_marked()) {
        char buf[200];
        std::snprintf(buf, sizeof buf, "Mandating loitering since %s disabled", target_name.c_str());   // 0x5cb2a4
        log.emplace_back(buf);
        return 2;
    }
    return 0;
}

int tractor_fight_target_check(int difficulty, bool has_tow, const std::function<bool()>& tow_condition) {
    if (difficulty < 2) return 1;                         // 0x49fd10
    return (has_tow && tow_condition()) ? 2 : 1;
}

RulePtr dive_now_rules(const ManeuverRules& m, double dist_param, Ran2& rng, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.arc_speed || !m.evasive_dive || !m.evasive_veer || !m.cant_get_away || !m.update_coords || !m.shoot ||
        !m.cloak || !m.uncloak) {
        log.emplace_back("not implemented: setup DiveNow 0x48c3d0 (rule factory missing)");
        return {};
    }
    const double d = rng.next(0) * 500.0 + 1250.0;           // 0x48c50c: [0x5a69f8] = 500, [0x5a6a08] = 1250
    const double v = m.arc_speed(d);                         // 0x48c58b
    const double dist = m.radius_sum() + dist_param;         // 0x48c5e5–0x48c5fe
    const double theta = 3.141592653589793 * 0.5;            // 0x603218 = [0x5a69a0]·[0x5a69a8] (0x488680)
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading DiveNow%.0f for %s", dist_param, m.ship_name.c_str());   // 0x48c814
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr c_dive = rule_concurrent(m.evasive_dive(dist, v, out), m.uncloak());
    RulePtr c_veer = rule_concurrent(m.cloak(), rule_disabling(m.evasive_veer(d, theta, v, dist, out), m.cant_get_away()));
    RulePtr x = rule_disabling(m.update_coords(out), rule_succeed());
    RulePtr n2 = rule_sequential3(std::move(c_dive), std::move(c_veer), std::move(x));
    RulePtr n1 = rule_disabling(std::move(n2), m.update_coords(out));
    return rule_disabling(std::move(n1), m.shoot());
}

RulePtr dive_and_veer_rules(const ManeuverRules& m, double dist_param, Ran2& rng, std::vector<std::string>& log) {
    if (!m.arc_speed || !m.evasive_dive || !m.evasive_veer || !m.cant_get_away || !m.update_coords || !m.shoot || !m.cloak ||
        !m.uncloak || !m.wait_seconds || !m.within_range || !m.attack_site || !m.prepare_flyby || !m.time_to_decloak) {
        log.emplace_back("not implemented: setup DiveAndVeer 0x48d150 (rule factory missing)");
        return {};
    }
    const double d = rng.next(0) * 500.0 + 1250.0;           // 0x48d184
    const double v = m.arc_speed(d);                         // 0x48d322
    const Vec3 p = m.attack_site();                          // 0x48d7e3: 0x4715e0(target node+0x68, 0x48e650(agent+0xc8))
    const double w1 = rng.next(0) * 5.0 + 12.0;              // 0x48d861: [0x5a69f0] = 5, [0x5a6a68] = 12
    const double w2 = rng.next(0) * 20.0 + 40.0;             // 0x48d8b1: [0x5a69d0] = 20, [0x5a6a70] = 40
    const double theta = 3.141592653589793 * 0.5;            // 0x603218
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading DiveAndVeer%.0f for %s", dist_param, m.ship_name.c_str());   // 0x48d92b
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr a = rule_disabling(m.wait_seconds(w2), m.shoot());                                       // 0x48d9a7–0x48da22
    RulePtr x = rule_disabling(m.update_coords(out), rule_succeed());
    RulePtr c_veer = rule_disabling(rule_concurrent(m.cloak(), m.evasive_veer(d, theta, v, dist_param, out)), m.cant_get_away());
    RulePtr c_dive = rule_concurrent(m.evasive_dive(dist_param, v, out), m.uncloak());                // 0x48df97, 0x48df43
    RulePtr f2 = rule_sequential3(std::move(c_dive), std::move(c_veer), std::move(x));                // 0x48e040
    RulePtr w = rule_disabling(rule_disabling(m.within_range(2500.0), m.wait_seconds(w1)),           // 0x48e2cc, 0x48e277
                               rule_concurrent(m.prepare_flyby(p, out), m.time_to_decloak()));        // 0x48e178, 0x48e117
    RulePtr f = rule_sequential(std::move(w), std::move(f2));                                         // 0x48e402
    return rule_disabling3(std::move(f), m.update_coords(out), std::move(a));                         // 0x48e4b3
}

RulePtr dive_attack_site_and_veer_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.arc_speed || !m.evasive_dive || !m.evasive_veer || !m.cant_get_away || !m.update_coords || !m.shoot || !m.cloak ||
        !m.uncloak || !m.wait_seconds || !m.time_to_decloak || !m.target_radius || !m.attack_site_local || !m.fly_to_attack_site) {
        log.emplace_back("not implemented: setup DiveAttackSiteAndVeer 0x48e7e0 (rule factory missing)");
        return {};
    }
    const double d = 1000.0;                                 // [ebp-0x64]: Double 0x408f4000
    const double v = m.arc_speed(d);                         // 0x48e980
    const double far = m.target_radius() + 3500.0;           // 0x48ea13: [0x5a6a78] = 3500
    const double dist = rng.next(0) * 500.0 + m.target_radius() + 1200.0;   // 0x48ea64: [0x5a69f8] = 500, [0x5a6a80] = 1200
    const double w1 = rng.next(0) * 5.0 + 10.0;              // 0x48eb80: [0x5a69f0] = 5, [0x5a6a88] = 10
    const double w2 = rng.next(0) * 20.0 + 40.0;             // 0x48ebd0: [0x5a69d0] = 20, [0x5a6a70] = 40
    const double theta = 3.141592653589793 * 0.5;            // 0x603218
    const Vec3 p = m.attack_site_local();                    // 0x48ed7f, without rotation (0x48f910/0x48f918 are only destructors)
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading DiveAttackSiteAndVeer for %s (%7.1f %7.1f %7.1f)", m.ship_name.c_str(), p[0], p[1], p[2]);   // 0x48eea0
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr a = rule_disabling(m.wait_seconds(w2), m.shoot());                                        // 0x48ef1c–0x48ef87
    RulePtr x = rule_disabling(m.update_coords(out), rule_succeed());                                 // 0x48f0bc–0x48f157
    RulePtr c_veer = rule_disabling(rule_concurrent(m.cloak(), m.evasive_veer(d, theta, v, dist, out)), m.cant_get_away());   // 0x48f21e–0x48f3c6
    RulePtr c_dive = rule_concurrent(m.uncloak(), m.evasive_dive(dist, v, out));                      // 0x48f4a1–0x48f50e
    RulePtr w = rule_disabling(rule_concurrent3(m.cloak(), m.fly_to_attack_site(far, 2000.0, p, out), m.time_to_decloak()),
                               m.wait_seconds(w1));                                                   // 0x48f5d3–0x48f778
    RulePtr f = rule_sequential4(std::move(w), std::move(c_dive), std::move(c_veer), std::move(x));  // 0x48f7f8
    return rule_disabling3(std::move(f), m.update_coords(out), std::move(a));                         // 0x48f86c
}

RulePtr dive_attack_site_and_veer_b_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.arc_speed || !m.evasive_dive || !m.evasive_veer || !m.cant_get_away || !m.update_coords || !m.shoot || !m.cloak ||
        !m.uncloak || !m.wait_seconds || !m.time_to_decloak || !m.target_radius || !m.attack_site_local || !m.fly_to_attack_site) {
        log.emplace_back("not implemented: setup DiveAttackSiteAndVeerB 0x48f9c0 (rule factory missing)");
        return {};
    }
    const double d = 1000.0;                                 // [ebp-0x5c]: Double 0x408f4000
    const double v = m.arc_speed(d);                         // 0x48fb63: 0x4c3130(own, 1000)
    const double theta = 3.141592653589793 * 0.5;            // [ebp-0x78] from 0x603218
    const double far = m.target_radius() + 3500.0;           // 0x48fbf0: target+0x3b0 + [0x5a6a78]
    const double near = 2000.0;                              // [ebp-0x70]: Double 0x409f4000
    const double dist = rng.next(0) * 500.0 + m.target_radius() + 1200.0;   // 0x48fc3b: [0x5a69f8] = 500, [0x5a6a80] = 1200
    const double w = rng.next(0) * 20.0 + 40.0;              // 0x48fd4b: [0x5a69d0] = 20, [0x5a6a70] = 40
    const Vec3 p = m.attack_site_local();                    // 0x48ff09: 0x48e650(agent+0xc8), not rotated
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr wait = m.wait_seconds(w);                                                                 // 0x490060
    RulePtr upd = m.update_coords(out);                                                               // 0x4900ae
    RulePtr x = rule_disabling(m.update_coords(out), rule_succeed());                                 // 0x4901a7–0x4901bc
    RulePtr cant = m.cant_get_away();                                                                 // 0x49029c
    RulePtr veer = m.evasive_veer(d, theta, v, dist, out);                                            // 0x49032e
    RulePtr c_veer = rule_sequential(rule_concurrent(m.cloak(), std::move(veer)), std::move(cant));   // 0x490375–0x49041d
    RulePtr shoot = m.shoot();                                                                        // 0x4904ff
    RulePtr dive = m.evasive_dive(dist, v, out);                                                      // 0x49057f
    RulePtr c_dive = rule_disabling(rule_sequential(m.uncloak(), std::move(dive)), std::move(shoot)); // 0x4905c6–0x49066b
    RulePtr dec = m.time_to_decloak();                                                                // 0x490752
    RulePtr fly = m.fly_to_attack_site(far, near, p, out);                                            // 0x4907ae
    RulePtr wv = rule_concurrent3(m.cloak(), std::move(fly), std::move(dec));                         // 0x4907eb–0x4907fd
    RulePtr f = rule_sequential4(std::move(wv), std::move(c_dive), std::move(c_veer), std::move(x));  // 0x49085f
    return rule_disabling3(std::move(f), std::move(upd), std::move(wait));                            // 0x4908d2
}

RulePtr dive_to_side_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.cant_get_away || !m.update_coords || !m.shoot || !m.cloak || !m.uncloak || !m.wait_seconds ||
        !m.evasive_escape || !m.dive_to_side) {
        log.emplace_back("not implemented: setup DiveToSide 0x490a20 (rule factory missing)");
        return {};
    }
    const double r = m.radius_sum() + 500.0;                 // 0x490b5f–0x490b71
    const double w1 = rng.next(0) * 5.0 + 15.0;              // 0x490dc6
    const double w2 = rng.next(0) * 20.0 + 40.0;             // 0x490e16: [0x5a69d0] = 20, [0x5a6a70] = 40
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading DiveToSide for %s", m.ship_name.c_str());   // 0x490e53
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr shoot = m.shoot();                                                                         // 0x490ec9
    RulePtr a = rule_disabling(m.wait_seconds(w2), std::move(shoot));                                 // 0x490f04–0x490f31
    RulePtr u1 = m.update_coords(out);                                                                 // 0x490fd9
    RulePtr cant = m.cant_get_away();                                                                  // 0x491043
    RulePtr succeed = rule_succeed();                                                                  // 0x4910da
    RulePtr x = rule_disabling(m.update_coords(out), std::move(succeed));                             // 0x491145–0x491172
    RulePtr esc = m.evasive_escape(40, 80, 5000.0, out);                                               // 0x491257
    RulePtr c_esc = rule_concurrent(m.cloak(), std::move(esc));                                       // 0x491294–0x4912c1
    RulePtr wait1 = m.wait_seconds(w1);                                                                // 0x491389
    RulePtr dive = m.dive_to_side(r, out);                                                             // 0x491405
    RulePtr d = rule_disabling(rule_concurrent(m.uncloak(), std::move(dive)), std::move(wait1));      // 0x49144c–0x491511
    RulePtr f = rule_sequential3(std::move(d), std::move(c_esc), std::move(x));                       // 0x49158a
    return rule_disabling3(rule_disabling(std::move(f), std::move(cant)), std::move(u1), std::move(a));   // 0x4915e3, 0x491676
}

RulePtr stick_to_target_ship_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.top_speed || !m.cant_get_away || !m.update_coords || !m.shoot || !m.cloak || !m.uncloak ||
        !m.wait_seconds || !m.evasive_escape || !m.stick_to_target) {
        log.emplace_back("not implemented: setup StickToTargetShip 0x48a4d0 (rule factory missing)");
        return {};
    }
    rng.next(0);                                                       // 0x48a616: draw without use
    const double r = rng.next(0) * 500.0 + m.radius_sum() + 1400.0;    // 0x48a639–0x48a66b
    const double v = m.top_speed() * 0.1;                              // 0x48a681–0x48a6bc
    const double wa = rng.next(0) * 4.0 + 20.0;                        // 0x48a76d: [0x5a6a58] = 4, [0x5a69d0] = 20
    const double wb = rng.next(0) * 4.0 + 20.0;                        // 0x48a7bd
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading StickToTargetShip for %s", m.ship_name.c_str());   // 0x48a967
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr shoot = m.shoot();                                                                         // 0x48a9b1
    RulePtr cant = m.cant_get_away();                                                                  // 0x48aa1a
    RulePtr succeed = rule_succeed();                                                                  // 0x48aaaa
    RulePtr x = rule_disabling(m.update_coords(out), std::move(succeed));                             // 0x48ab17–0x48ab53
    RulePtr ue = m.update_coords(out);                                                                 // 0x48ac28
    RulePtr wait_b = m.wait_seconds(wb);                                                               // 0x48ac6a
    RulePtr esc = m.evasive_escape(40, 80, 5000.0, out);                                               // 0x48aced
    RulePtr c_esc = rule_concurrent(m.cloak(), std::move(esc));                                       // 0x48ad2f–0x48ad6d
    RulePtr e = rule_disabling3(std::move(c_esc), std::move(wait_b), std::move(ue));                  // 0x48ade6
    RulePtr us = m.update_coords(out);                                                                 // 0x48ae9f
    RulePtr wait_a = m.wait_seconds(wa);                                                               // 0x48aee1
    RulePtr stick = m.stick_to_target(r, v, 40, 80, out);                                              // 0x48af68
    RulePtr c_stick = rule_concurrent(m.uncloak(), std::move(stick));                                 // 0x48afaf–0x48afe0
    RulePtr st = rule_disabling3(std::move(c_stick), std::move(wait_a), std::move(us));               // 0x48b05d
    RulePtr f = rule_sequential3(std::move(st), std::move(e), std::move(x));                          // 0x48b0ba
    return rule_disabling(rule_disabling(std::move(f), std::move(cant)), std::move(shoot));           // 0x48b110, 0x48b19f
}

// 0x48b490 (leaf plan "StickToTargetShipPlan" 0x5cb368 from 0x48bc20, command "stickto" 0x4820c0): target = plan+0x48, otherwise agent+0x54.
// Inputs: B0/B1 zero vectors, mode 3. Root RDisabling(RDisabling(RConcurrent(RUncloakShip 0x471d10, RStickToTargetShip 0x4d3df0),
// RUpdateShipCoords 0x4cac20), RShootAtEnemies 0x4ffc00) (0x48b9d2–0x48bb2d).
RulePtr stick_to_target_ship2_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.top_speed || !m.update_coords || !m.shoot || !m.uncloak || !m.stick_to_target) {
        log.emplace_back("not implemented: setup StickToTargetShip2 0x48b490 (rule factory missing)");
        return {};
    }
    rng.next(0);                                                       // 0x48b5d6: draw without use (fstp st(0))
    const double r = rng.next(0) * 500.0 + m.radius_sum() + 1400.0;    // 0x48b5f9–0x48b625: [0x5a69f8] = 500, [0x5a6a48] = 1400
    const double v = m.top_speed() * 0.1;                              // 0x48b641–0x48b666: [0x5a6a50] = 0,1
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading StickToTargetShip2 for %s", m.ship_name.c_str());   // 0x48b845 ("…%s\n" 0x5cb340)
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr shoot = m.shoot();                                         // 0x48b88f
    RulePtr upd = m.update_coords(out);                                // 0x48b903
    RulePtr stick = m.stick_to_target(r, v, 40, 80, out);              // 0x48b986: a = 0x28, b = 0x50
    RulePtr c = rule_concurrent(m.uncloak(), std::move(stick));        // 0x48b9cb–0x48ba10
    return rule_disabling(rule_disabling(std::move(c), std::move(upd)), std::move(shoot));   // 0x48ba60, 0x48baf3
}

RulePtr loiter_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.node_radius_sum || !m.buzz_around_ship || !m.update_coords || !m.wait_seconds || !m.set_loitering_flag) {
        log.emplace_back("not implemented: setup LoiterAroundShip 0x4899d0 (rule factory missing)");
        return {};
    }
    const double x = m.node_radius_sum() * 1.5;                              // 0x489b10–0x489b1c
    const double d = x > 4000.0 ? x : 4000.0;                                // 0x489b22–0x489b33: fcom, the larger value stays
    const double w = rng.next(0) * 5.0 + 2.0;                                // 0x489cdf
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // 0x489c2e–0x489c50
    RulePtr wait = m.wait_seconds(w);                                        // 0x489d7f
    RulePtr upd = m.update_coords(out);                                      // 0x489dd4
    RulePtr buzz = m.buzz_around_ship(d, out);                               // 0x489e1f
    RulePtr v = rule_disabling3(std::move(buzz), std::move(upd), std::move(wait));   // 0x489e34
    return rule_sequential(m.set_loitering_flag(), std::move(v));           // 0x489eac, 0x489ec1 (sequence "RSequential")
}

RulePtr spiral_away_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.own_pos || !m.target_pos || !m.fly_spiral_from || !m.update_coords || !m.wait_seconds || !m.shoot || !m.cloak) {
        log.emplace_back("not implemented: setup SpiralAway 0x492780 (rule factory missing)");
        return {};
    }
    const Vec3 po = m.own_pos(), pt = m.target_pos();                        // 0x4929b0–0x492a0e (float → double)
    Vec3 n{po[0] - pt[0], po[1] - pt[1], po[2] - pt[2]};                     // 0x470cd0
    const double q = n[0] * n[0] + n[2] * n[2] + n[1] * n[1];                // 0x478280, length 0 stays 0
    if (q != 0.0) {
        const double l = std::sqrt(q);
        for (auto& c : n) c /= l;
    }
    const Vec3 w = any_perp_unit(n);                                         // 0x492a82
    const double a = 3.141592653589793 * (1.0 / 7.0);                               // 0x492b14: [0x5a69a0]·[0x5a6ab0] = π·(1/7)
    const double b = 3.141592653589793 * (1.0 / 9.0);                               // 0x492b57: π·(1/9)
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // 0x492c66–0x492c88
    const double t = rng.next(0) * 2.0 + 5.0;                                // 0x492d12–0x492d2a
    RulePtr shoot = m.shoot();                                               // 0x492d9f
    RulePtr wait = m.wait_seconds(t);                                        // 0x492ddc
    RulePtr d = rule_disabling(std::move(wait), std::move(shoot));           // 0x492df5
    RulePtr upd = m.update_coords(out);                                      // 0x492eb1
    RulePtr spiral = m.fly_spiral_from(w, a, b, 1000.0, out);                // 0x492f31
    RulePtr c = rule_concurrent(m.cloak(), std::move(spiral));               // 0x492f6b, 0x492f8a
    return rule_disabling3(std::move(c), std::move(upd), std::move(d));      // 0x49301a
}

RulePtr evasive_run_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.evasive_escape || !m.cant_get_away || !m.update_coords || !m.wait_seconds || !m.shoot || !m.cloak) {
        log.emplace_back("not implemented: setup EvasiveRun 0x493170 (rule factory missing)");
        return {};
    }
    SteerOut out = std::make_shared<SteerOutputs>();                         // B0, B1 = (0,0,0) (0x4932e3, 0x49335b)
    const double t = rng.next(0) * 20.0 + 40.0;                              // 0x4934bf–0x4934d7
    RulePtr shoot = m.shoot();                                               // 0x493554
    RulePtr wait = m.wait_seconds(t);                                        // 0x493587
    RulePtr a = rule_disabling(std::move(wait), std::move(shoot));           // 0x4935a0
    RulePtr upd = m.update_coords(out);                                      // 0x493660
    RulePtr cant = m.cant_get_away();                                        // 0x4936ca
    RulePtr succeed = rule_succeed();                                        // 0x49375e
    RulePtr x = rule_disabling(m.update_coords(out), std::move(succeed));    // 0x4937d1, 0x4937e6
    RulePtr esc = m.evasive_escape(40, 80, 5000.0, out);                     // 0x4938e1
    RulePtr c = rule_concurrent(m.cloak(), std::move(esc));                  // 0x493928, 0x49393d
    RulePtr f = rule_sequential(std::move(c), std::move(x));                 // 0x4939cd
    RulePtr d = rule_disabling(std::move(f), std::move(cant));               // 0x493a5d
    return rule_disabling3(std::move(d), std::move(upd), std::move(a));      // 0x493af1
}

RulePtr hide_behind_planet_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.engage_target || !m.update_coords || !m.cruise || !m.wait_seconds || !m.hide_behind_object || !m.find_closest_planet || !m.shoot) {
        log.emplace_back("not implemented: setup HideBehindPlanet 0x498480 (rule factory missing)");
        return {};
    }
    m.engage_target();                                                       // 0x4984a8–0x4984db
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // B1 = (0,0,1), B0 = (0,0,0)
    auto body = std::make_shared<int>(-1);                                   // body node K 0x4985b0
    const double t = rng.next(0) * 8.0 + 12.0;                               // 0x498676: [0x5a6aa8] = 8, [0x5a6a68] = 12
    RulePtr fail = rule_fail();                                              // 0x49886c
    RulePtr upd1 = m.update_coords(out);                                     // 0x4988d9
    RulePtr cruise = m.cruise(out);                                          // 0x498926
    RulePtr x = rule_disabling3(std::move(cruise), std::move(upd1), std::move(fail));   // 0x49893e
    RulePtr wait = m.wait_seconds(t);                                        // 0x4989e2
    RulePtr upd2 = m.update_coords(out);                                     // 0x498a34
    RulePtr hide = m.hide_behind_object(out, body);                          // 0x498a8b
    RulePtr y = rule_disabling3(std::move(hide), std::move(upd2), std::move(wait));     // 0x498aa3
    RulePtr find = m.find_closest_planet(20000.0, body);                     // 0x498b32: r = 20000 (0x4985fa, 0x40d38800)
    RulePtr ite = rule_if_then_else(std::move(find), std::move(y), std::move(x));       // 0x498b47
    RulePtr shoot = m.shoot();                                               // 0x498c28
    return rule_disabling(std::move(shoot), std::move(ite));                 // 0x498c3d: +0x2c shooting, +0x30 choice
}

RulePtr wait_to_see_enemy_rules(const ManeuverRules& m, std::vector<std::string>& log) {
    if (!m.tracked_target_pos || !m.node_radius_sum || !m.can_see || !m.update_coords || !m.buzz_around_point || !m.set_loitering_flag) {
        log.emplace_back("not implemented: setup WaitToSeeEnemy 0x4a1f70 (rule factory missing)");
        return {};
    }
    const Vec3 p = m.tracked_target_pos();                                   // 0x4a1fe6, 0x4a1ff4
    const double d = std::max(m.node_radius_sum() * 1.5, 2000.0);            // 0x4a21bb–0x4a21da: the larger value stays
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // B1 = (0,0,1) (0x4a22d4), B0 = (0,0,0)
    RulePtr see = m.can_see();                                               // 0x4a23a8
    RulePtr upd = m.update_coords(out);                                      // 0x4a23fd
    RulePtr buzz = m.buzz_around_point(p, d, out);                           // 0x4a2448
    RulePtr v = rule_disabling3(std::move(buzz), std::move(upd), std::move(see));   // 0x4a245d
    return rule_sequential(m.set_loitering_flag(), std::move(v));            // 0x4a24d8, 0x4a24ed
}

RulePtr face_and_shoot_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.wait_seconds || !m.shoot || !m.update_coords || !m.stop_and_face || !m.set_facing_and_shooting_flag ||
        !m.make_enemy || !m.red_alert) {
        log.emplace_back("not implemented: setup FaceAndShootPlan 0x49af40 (rule factory missing)");
        return {};
    }
    const double d = m.radius_sum() * 1.5 + 1000.0;                          // 0x49b05b–0x49b083
    log.emplace_back("  Loading FaceAndShootProcess2");                      // 0x49b0df
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // B1 = (0,0,1) (0x49b1ae), B0 = (0,0,0)
    const double t = rng.next(0) * 4.0 + 3.0;                                // 0x49b244–0x49b25c
    RulePtr wait = m.wait_seconds(t);                                        // 0x49b320
    RulePtr shoot = m.shoot();                                               // 0x49b365
    RulePtr x = rule_disabling(std::move(shoot), std::move(wait));           // 0x49b37a: +0x2c shooting, +0x30 waiting
    RulePtr upd = m.update_coords(out);                                      // 0x49b441
    RulePtr face = m.stop_and_face(d, out);                                  // 0x49b48f
    RulePtr v = rule_disabling3(std::move(face), std::move(upd), std::move(x));   // 0x49b4a1
    RulePtr seq = rule_sequential(m.set_facing_and_shooting_flag(), std::move(v));   // 0x49b51e, 0x49b533
    RulePtr enemy = m.make_enemy();                                          // 0x49b5ea
    RulePtr alert = m.red_alert();                                           // 0x49b625
    return rule_sequential3(std::move(alert), std::move(enemy), std::move(seq));   // 0x49b637
}

RulePtr face_and_shoot_process_rules(const ManeuverRules& m, uint32_t& agent_flags, uint32_t plan_flag, std::vector<std::string>& log) {
    face_and_shoot_flag(agent_flags, plan_flag, log);                        // 0x49a9a6–0x49a9f4, continues with an unknown flag
    if (!m.radius_sum || !m.shoot || !m.update_coords || !m.stop_and_face || !m.make_enemy || !m.red_alert) {
        log.emplace_back("not implemented: setup FaceAndShootProcess 0x49a960 (rule factory missing)");
        return {};
    }
    const double d = m.radius_sum() * 1.5 + 1000.0;                          // 0x49aad3–0x49aafb
    log.emplace_back("  Loading FaceAndShootProcess");                       // 0x49ab5a
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // B1 = (0,0,1) (0x49ac29), B0 = (0,0,0)
    RulePtr shoot = m.shoot();                                               // 0x49acff
    RulePtr upd = m.update_coords(out);                                      // 0x49ad42, mode 3
    RulePtr face = m.stop_and_face(d, out);                                  // 0x49ad91
    RulePtr v = rule_disabling3(std::move(face), std::move(upd), std::move(shoot));   // 0x49ada3
    RulePtr enemy = m.make_enemy();                                          // 0x49ae22
    RulePtr alert = m.red_alert();                                           // 0x49ae5b
    return rule_sequential3(std::move(alert), std::move(enemy), std::move(v));   // 0x49ae6d
}

RulePtr spin_and_shoot_rules(const ManeuverRules& m, std::vector<std::string>& log) {
    if (!m.shoot || !m.spin_at || !m.make_enemy || !m.red_alert) {
        log.emplace_back("not implemented: setup SpinAndShootProcess 0x49c310 (rule factory missing)");
        return {};
    }
    log.emplace_back("  Loading SpinAndShootProcess");                       // 0x49c3bd
    RulePtr shoot = m.shoot();                                               // 0x49c42e
    RulePtr spin = m.spin_at();                                              // 0x49c474
    RulePtr v = rule_disabling(std::move(spin), std::move(shoot));           // 0x49c489: +0x2c = RSpinAt, +0x30 = RShootAtEnemies
    RulePtr enemy = m.make_enemy();                                          // 0x49c536
    RulePtr alert = m.red_alert();                                           // 0x49c573
    return rule_sequential3(std::move(alert), std::move(enemy), std::move(v));   // 0x49c585
}

RulePtr tractor_fight_rules(const ManeuverRules& m, std::vector<std::string>& log) {
    if (!m.tractor_fight1 || !m.update_coords || !m.shoot || !m.make_enemy || !m.red_alert) {
        log.emplace_back("not implemented: setup TractorFight1Process 0x49ff20 (rule factory missing)");
        return {};
    }
    char buf[200];
    if (!m.tow_is_target) {                                                  // 0x49ff57–0x49ff6c
        std::snprintf(buf, sizeof buf, "Warning - TargetShip differs from tractoring ship in TractorFight1 process for %s!",
                      m.ship_name.c_str());                                  // 0x49ff74
        log.emplace_back(buf);
    }
    std::snprintf(buf, sizeof buf, "  Loading TractorFight1Process (%s fights tractoring ship %s)", m.ship_name.c_str(),
                  m.target_name.c_str());                                    // 0x4a0086
    log.emplace_back(buf);
    std::snprintf(buf, sizeof buf, "AI difficulty %d", m.difficulty);       // 0x4a0099
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // 0x4a0155–0x4a0163
    RulePtr shoot = m.shoot();                                               // 0x4a0239
    RulePtr upd = m.update_coords(out);                                      // 0x4a027c
    RulePtr tf = m.tractor_fight1(out);                                      // 0x4a02c7
    RulePtr v = rule_disabling3(std::move(tf), std::move(upd), std::move(shoot));   // 0x4a02d9
    RulePtr enemy = m.make_enemy();                                          // 0x4a0358
    RulePtr alert = m.red_alert();                                           // 0x4a0391
    return rule_sequential3(std::move(alert), std::move(enemy), std::move(v));   // 0x4a03a3
}

RulePtr ram_attack_rules(const ManeuverRules& m, std::vector<std::string>& log) {
    if (!m.dive_to_hit || !m.update_coords || !m.shoot || !m.make_enemy || !m.red_alert) {
        log.emplace_back("not implemented: setup RamAttackProcess 0x49f2b0 (rule factory missing)");
        return {};
    }
    char buf[200];
    if (!m.tow_is_target) {                                                  // 0x49f2e7–0x49f2fc (only for plan+0x48 = 0)
        std::snprintf(buf, sizeof buf, "Warning - TargetShip differs from tractoring ship in RamAttackProcess process for %s!",
                      m.ship_name.c_str());                                  // 0x5cb8a8
        log.emplace_back(buf);
    }
    std::snprintf(buf, sizeof buf, "  Loading RamAttackProcess (%s fights tractoring ship %s)", m.ship_name.c_str(),
                  m.target_name.c_str());                                    // 0x49f416 (0x5cb86c)
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // 0x49f4e0: B1 = (0,0,1), B0 = (0,0,0)
    RulePtr shoot = m.shoot();                                               // 0x49f5b6
    RulePtr upd = m.update_coords(out);                                      // 0x49f5f9 (reference target+0xfc, mode 3)
    RulePtr dive = m.dive_to_hit(out);                                       // 0x49f644
    RulePtr v = rule_disabling3(std::move(dive), std::move(upd), std::move(shoot));   // 0x49f656
    RulePtr enemy = m.make_enemy();                                          // 0x49f6d5
    RulePtr alert = m.red_alert();                                           // 0x49f70e
    return rule_sequential3(std::move(alert), std::move(enemy), std::move(v));   // 0x49f720
}

RulePtr follow_and_shoot_rules(const ManeuverRules& m, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.target_radius || !m.top_speed || !m.update_coords || !m.shoot || !m.red_alert || !m.fly_to_point_behind) {
        log.emplace_back("not implemented: setup FollowAndShoot 0x49e160 (rule factory missing)");
        return {};
    }
    const double d = m.radius_sum() * double(2.0f);                          // 0x49e271–0x49e296
    const double r = m.target_radius() * 0.25;                               // 0x49e2c3–0x49e2df
    const double vmax = m.top_speed();                                       // 0x49e2f5
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // 0x49e41d–0x49e44b
    RulePtr shoot = m.shoot();                                               // 0x49e562
    RulePtr upd = m.update_coords(out);                                      // 0x49e5ba (reference target+0xfc, mode 3)
    RulePtr fly = m.fly_to_point_behind(d, r, vmax * 0.02, vmax * 0.04, out);   // 0x49e614
    RulePtr v = rule_disabling3(std::move(fly), std::move(upd), std::move(shoot));   // 0x49e629
    RulePtr alert = m.red_alert();                                           // 0x49e699
    return rule_sequential(std::move(alert), std::move(v));                  // 0x49e6b2
}

RulePtr tractor_rules(const ManeuverRules& m, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.top_speed || !m.max_acceleration || !m.update_coords || !m.slow_to_stop || !m.tractor_ship ||
        !m.within_range || !m.fly_to_point_behind) {
        log.emplace_back("not implemented: setup Tractor 0x49b880 (rule factory missing)");
        return {};
    }
    const double d = m.radius_sum() + 1000.0;                               // 0x49b97b–0x49b987
    const double vmax = m.top_speed();                                       // 0x49ba11
    const double a = m.max_acceleration() * double(1.0f / 3.0f);             // 0x49bc56: fmul DWORD [0x5a6b08]
    SteerOut out = std::make_shared<SteerOutputs>();
    out->dir = {0, 0, 1};                                                    // 0x49bb5b–0x49bb7d
    RulePtr upd1 = m.update_coords(out);                                     // 0x49bcf9
    RulePtr slow = m.slow_to_stop(a, out);                                   // 0x49bd3b
    RulePtr stop = rule_disabling(std::move(slow), std::move(upd1));         // 0x49bd54
    RulePtr tractor = m.tractor_ship(2000.0);                                // 0x49be5a
    RulePtr within = m.within_range(2000.0);                                 // 0x49beaa
    RulePtr grab = rule_sequential(std::move(within), std::move(tractor));   // 0x49bebf
    RulePtr upd2 = m.update_coords(out);                                     // 0x49bfb0
    RulePtr fly = m.fly_to_point_behind(d, 0.0, vmax * 0.05, vmax * 0.1, out);   // 0x49c016
    RulePtr approach = rule_disabling(std::move(fly), std::move(upd2));      // 0x49c02b
    RulePtr go = rule_disabling(std::move(approach), std::move(grab));       // 0x49c0bb
    RulePtr root = rule_sequential(std::move(go), std::move(stop));          // 0x49c14a
    log.emplace_back("  Loading TractorProcess for " + m.ship_name);         // 0x49c1da
    return root;
}

RulePtr stick_to_attack_site_and_veer_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log) {
    if (!m.radius_sum || !m.arc_speed || !m.evasive_veer || !m.cant_get_away || !m.update_coords || !m.shoot || !m.cloak ||
        !m.wait_seconds || !m.attack_site_local || !m.cloak_when_not_facing || !m.stick_to_attack_site) {
        log.emplace_back("not implemented: setup StickToAttackSiteAndVeer 0x491770 (rule factory missing)");
        return {};
    }
    const double d = 1000.0;                                                 // [ebp-0x3c]: Double 0x408f4000
    const double v = m.arc_speed(d);                                         // 0x491913
    const double theta = 3.141592653589793 * 0.5;                            // 0x603218
    const double r = m.radius_sum() + (m.difficulty < 2 ? 1200.0 : 1700.0);  // 0x491990–0x4919f7
    const double w1 = rng.next(0) * 8.0 + 8.0;                               // 0x491aef: [0x5a6aa8] = 8
    const double w2 = rng.next(0) * 20.0 + 40.0;                             // 0x491b3f: [0x5a69d0] = 20, [0x5a6a70] = 40
    const Vec3 p = m.attack_site_local();                                    // 0x491cfd, without rotation
    char buf[200];
    std::snprintf(buf, sizeof buf, "  Loading StickToAttackSiteAndVeer for %s", m.ship_name.c_str());   // 0x491dd7
    log.emplace_back(buf);
    SteerOut out = std::make_shared<SteerOutputs>();
    RulePtr shoot = m.shoot();                                                                      // 0x491e53
    RulePtr a = rule_disabling(m.wait_seconds(w2), std::move(shoot));                               // 0x491e8e–0x491eb4
    RulePtr u = m.update_coords(out);                                                               // 0x491f63
    RulePtr cant = m.cant_get_away();                                                               // 0x491fcd
    RulePtr succeed = rule_succeed();                                                               // 0x492066
    RulePtr ux = m.update_coords(out);                                                              // 0x4920d0
    RulePtr x = rule_disabling3(m.cloak(), std::move(ux), std::move(succeed));                      // 0x49210e, 0x492120
    RulePtr veer = m.evasive_veer(d, theta, v, r, out);                                             // 0x4921f3
    RulePtr vv = rule_concurrent(m.cloak_when_not_facing(), std::move(veer));                      // 0x492237–0x492264
    RulePtr wait1 = m.wait_seconds(w1);                                                             // 0x49232c
    RulePtr stick = m.stick_to_attack_site(r, 2000.0, p, out);                                      // 0x4923b0: [ebp-0x68] = 2000
    RulePtr st = rule_disabling(rule_concurrent(m.cloak(), std::move(stick)), std::move(wait1));   // 0x4923f7–0x4924bc
    RulePtr f = rule_sequential3(std::move(st), std::move(vv), std::move(x));                       // 0x492537
    return rule_disabling3(rule_disabling(std::move(f), std::move(cant)), std::move(u), std::move(a));   // 0x492590, 0x492635
}

namespace {
using T = PlanNode::Type;
using Ptr = std::shared_ptr<PlanNode>;

// Nodes with LearningInfo (factory ≠ 0): check and utility through the plan id.
Ptr node(const AttackPlanHooks& h, T type, const char* name, int id, std::function<int()> check, int repeat_limit = 1) {
    Ptr n = plan_node(type, name, repeat_limit);
    n->learning = std::make_unique<PlanLearning>();
    n->learning->check = std::move(check);
    if (h.utility) n->learning->utility = [u = h.utility, id] { return u(id); };
    return n;
}
// Nodes without LearningInfo (factory 0: WhichFake, SlugOrStrafe, TractorFight, DiveNow…).
Ptr bare(T type, const char* name) { return plan_node(type, name); }

// Setup not read yet: visible gap, no rule.
void gap(PlanNode& n, const char* where) {
    n.build = [where](PlanAgent& a, PlanNode& self) {
        a.log.emplace_back("not implemented: setup " + self.name + " " + where);
        return RulePtr{};
    };
}
Ptr leaf(const AttackPlanHooks& h, const char* name, int id, std::function<int()> check, const char* where) {
    Ptr n = node(h, T::Leaf, name, id, std::move(check));
    gap(*n, where);
    return n;
}

// Setup through the manoeuvre factories of the engine; without a callback the gap from leaf()/gap() remains.
void maneuver(const AttackPlanHooks& h, PlanNode& n, std::function<RulePtr(const ManeuverRules&, PlanAgent&)> f) {
    if (!h.maneuvers) return;
    n.build = [mk = h.maneuvers, f = std::move(f)](PlanAgent& a, PlanNode&) {
        if (!a.rng) return RulePtr{};   // ran2 is always present in the game
        return f(mk(), a);
    };
}

// 0x4a45f0: name(id) = selection over Do1x (id+1), Do2x (id+2), Do3x (id+3), each a sequence with limit 1/2/3 over the same child.
Ptr repeat_node(const AttackPlanHooks& h, const char* name, int id, const Ptr& child) {
    Ptr n = node(h, T::Select, name, id, nullptr);
    const char* names[3] = {"Do1x", "Do2x", "Do3x"};
    for (int k = 0; k < 3; ++k) {
        Ptr d = node(h, T::Sequence, names[k], id + 1 + k, nullptr, k + 1);
        d->add(child);
        n->add(std::move(d));
    }
    return n;
}

// 0x49b800 FaceAndShootPlan: LearningInfo 0x49a860, setup 0x49af40, flag +0x4c (0x100 under PRoot, 8 under SlugOrStrafe; not read by the setup).
Ptr face_and_shoot(const AttackPlanHooks& h, uint32_t flag) {
    Ptr n = leaf(h, "FaceAndShootPlan", 22, h.face_and_shoot, flag == 8 ? "0x49af40 (Flag 8)" : "0x49af40 (Flag 0x100)");
    maneuver(h, *n, [](const ManeuverRules& m, PlanAgent& a) { return face_and_shoot_rules(m, *a.rng, a.log); });
    return n;
}

// 0x4a4920 VMCTarget(arg): name = "Target" + arg (without a leading "TF", 0x4a499d), node+0x48 = arg (0x4a49da, 0x20 characters).
// Sequence with one child, check 0x48a2c0 through the node name, setup 0x48a4b0 (preferred subtarget = arg, no rule).
Ptr vmc_target(const AttackPlanHooks& h, const char* name, int id, const Ptr& child, bool tf = false) {
    std::function<int()> check;
    if (h.vmc_target) check = [f = h.vmc_target, s = std::string(name)] { return f(s); };
    Ptr n = node(h, T::Sequence, name, id, std::move(check));
    gap(*n, "0x48a4b0");
    if (h.set_preferred_target) {
        n->build = [f = h.set_preferred_target, arg = (tf ? "TF" : "") + std::string(name).substr(6)](PlanAgent&, PlanNode&) {
            f(arg);
            return RulePtr{};
        };
    }
    n->add(child);
    return n;
}

// 0x4a3b90 PhotonDa/PhotonDb: selection (0x475340, type 0, without LearningInfo) over three sequences D1000/D1500/D2000
// (0x475120, type 1, factory 0x4893b0, ids id … id+2) over the same child. Setup 0x48a1c0/0x48a1e0/0x48a200:
// Agent+0xf8 = ran2(0) · 500 [0x5a69f8] + 750/1250/1750 [0x5a6a00/0x5a6a08/0x5a6a10].
Ptr photon_distance(const AttackPlanHooks& h, const char* name, int id, const Ptr& child) {
    Ptr n = bare(T::Select, name);
    const std::pair<const char*, double> d[] = {{"D1000", 750.0}, {"D1500", 1250.0}, {"D2000", 1750.0}};
    for (int k = 0; k < 3; ++k) {
        Ptr s = node(h, T::Sequence, d[k].first, id + k, nullptr);
        s->build = [set = h.set_photon_distance, base = d[k].second](PlanAgent& a, PlanNode&) {
            const double r = a.rng ? a.rng->next(0) : 0.0;   // 0x47abe0 with ECX = 0
            if (set) set(r * 500.0 + base);
            return RulePtr{};
        };
        s->add(child);
        n->add(std::move(s));
    }
    return n;
}

// 0x4a3d30 PhaserDa/PhaserDb: selection (0x475590, type 0, without LearningInfo) over five sequences D1000 … D3000 (ids id … id+4).
// Setup 0x48a220 … 0x48a2a0: agent+0x100 = 1000/1500/2000/2500/3000 (doubles 0x408f4000 … 0x40a77000).
Ptr phaser_distance(const AttackPlanHooks& h, const char* name, int id, const Ptr& child) {
    Ptr n = bare(T::Select, name);
    const std::pair<const char*, double> d[] = {{"D1000", 1000.0}, {"D1500", 1500.0}, {"D2000", 2000.0},
                                                {"D2500", 2500.0}, {"D3000", 3000.0}};
    for (int k = 0; k < 5; ++k) {
        Ptr s = node(h, T::Sequence, d[k].first, id + k, nullptr);
        s->build = [set = h.set_phaser_distance, v = d[k].second](PlanAgent&, PlanNode&) {
            if (set) set(v);
            return RulePtr{};
        };
        s->add(child);
        n->add(std::move(s));
    }
    return n;
}

// 0x4a4100 PStrafeAp/PSlugAp: selection (0x475980, type 0, without LearningInfo) over A0 … A13. Every A node (0x4a3f80) is a
// sequence (0x475120, type 1) over the same child with point index +0x48 = i, id id+i, LearningInfo from 0x489160 (utility 0x489050,
// check 0 = free) and setup 0x48a4c0 (agent+0xc8 = point i of the target).
Ptr attack_sites(const AttackPlanHooks& h, const char* name, int id, const Ptr& child) {
    Ptr n = bare(T::Select, name);
    for (int i = 0; i < 14; ++i) {
        const std::string an = "A" + std::to_string(i);
        Ptr s = plan_node(T::Sequence, an);
        s->learning = std::make_unique<PlanLearning>();
        if (h.attack_site_utility) s->learning->utility = [u = h.attack_site_utility, sid = id + i, i] { return u(sid, i); };
        s->build = [sel = h.select_attack_site, i](PlanAgent&, PlanNode&) {
            if (sel) sel(i);
            return RulePtr{};
        };
        s->add(child);
        n->add(std::move(s));
    }
    return n;
}

// 0x4a3850 Strafe: selection (0x475590, type 0) over DiveToSide (190, 0x490a20), DiveAndVeer1500/2000/2500 (0x48e6e0: setup
// 0x48d150, distance +0x48 as double, ids 191/192/193) and DiveAttackSiteAndVeer (194, 0x48e7e0). All with factory 0x4893b0.
Ptr strafe(const AttackPlanHooks& h) {
    Ptr n = bare(T::Select, "Strafe");
    Ptr dts = leaf(h, "DiveToSide", 190, nullptr, "0x490a20");
    maneuver(h, *dts, [](const ManeuverRules& m, PlanAgent& a) { return dive_to_side_rules(m, *a.rng, a.log); });
    n->add(std::move(dts));
    const std::pair<const char*, double> dav[3] = {{"DiveAndVeer1500", 1500.0}, {"DiveAndVeer2000", 2000.0}, {"DiveAndVeer2500", 2500.0}};
    for (int k = 0; k < 3; ++k) {
        Ptr d = leaf(h, dav[k].first, 191 + k, nullptr, "0x48d150");
        maneuver(h, *d, [p = dav[k].second](const ManeuverRules& m, PlanAgent& a) { return dive_and_veer_rules(m, p, *a.rng, a.log); });
        n->add(std::move(d));
    }
    Ptr dasv = leaf(h, "DiveAttackSiteAndVeer", 194, nullptr, "0x48e7e0");
    maneuver(h, *dasv, [](const ManeuverRules& m, PlanAgent& a) { return dive_attack_site_and_veer_rules(m, *a.rng, a.log); });
    n->add(std::move(dasv));
    return n;
}

// 0x4a3a70 Slug: selection (0x475230, type 0) over StickToTargetShipPlan (0x48bd10, id 170, setup 0x48a4d0) and
// StickToAttackSiteAndVeer (171, 0x491770).
Ptr slug(const AttackPlanHooks& h) {
    Ptr n = bare(T::Select, "Slug");
    Ptr stick = leaf(h, "StickToTargetShipPlan", 170, nullptr, "0x48a4d0");
    maneuver(h, *stick, [](const ManeuverRules& m, PlanAgent& a) { return stick_to_target_ship_rules(m, *a.rng, a.log); });
    n->add(std::move(stick));
    Ptr sav = leaf(h, "StickToAttackSiteAndVeer", 171, nullptr, "0x491770");
    maneuver(h, *sav, [](const ManeuverRules& m, PlanAgent& a) { return stick_to_attack_site_and_veer_rules(m, *a.rng, a.log); });
    n->add(std::move(sav));
    return n;
}

// 0x4a47a0 SlugOrStrafe (0x475340, type 0, without LearningInfo): RepeatStrafe (id 70), RepeatSlug (id 60), FaceAndShootPlan (flag 8).
// RepeatStrafe = 0x4a45f0(PStrafeAp 100 (PhaserDa 140 (PhotonDa 150 (Strafe)))), RepeatSlug likewise with 80/120/130 and Slug.
Ptr slug_or_strafe(const AttackPlanHooks& h) {
    Ptr pstrafe = attack_sites(h, "PStrafeAp", 100, phaser_distance(h, "PhaserDa", 140, photon_distance(h, "PhotonDa", 150, strafe(h))));
    Ptr pslug = attack_sites(h, "PSlugAp", 80, phaser_distance(h, "PhaserDb", 120, photon_distance(h, "PhotonDb", 130, slug(h))));
    Ptr n = bare(T::Select, "SlugOrStrafe");
    n->add(repeat_node(h, "RepeatStrafe", 70, pstrafe));
    n->add(repeat_node(h, "RepeatSlug", 60, pslug));
    n->add(face_and_shoot(h, 8));
    return n;
}
}  // namespace

PlanPtr build_attack_root(const AttackPlanHooks& h, const std::string& chosen) {
    // Fake 0x4a4f60: WhichFake = selection(DiveNow2500 id 15, DiveNow2000 id 16) without LearningInfo; Fake = 0x4a45f0(id 5).
    // DiveNow (0x48d050) calls 0x474f40 with factory 0: the ids 15/16 are only in the node, not in a LearningInfo.
    Ptr which = bare(T::Select, "WhichFake");
    const std::pair<const char*, double> dives[2] = {{"DiveNow2500", 2500.0}, {"DiveNow2000", 2000.0}};   // 0x4a4ff0 / 0x4a4fb4
    for (const auto& [dn, dist_param] : dives) {
        Ptr d = bare(T::Leaf, dn);
        if (h.maneuvers)
            d->build = [mk = h.maneuvers, dist_param = dist_param](PlanAgent& a, PlanNode&) {
                if (!a.rng) return RulePtr{};   // ran2 is always present in the game
                return dive_now_rules(mk(), dist_param, *a.rng, a.log);
            };
        else
            gap(*d, "0x48c3d0");
        which->add(std::move(d));
    }
    Ptr fake = repeat_node(h, "Fake", 5, which);

    // TractorFightTarget 0x4a51b0 (0x475460, id 25); TractorFight 0x4a50a0 = selection without LearningInfo over
    // TractorFight1Plan (0x4a0550, id 25, setup 0x49ff20) and TractorFight2Plan (0x4a0650, id 26, setup 0x4a05d0).
    Ptr tf = bare(T::Select, "TractorFight");
    for (auto [name, id, where] : {std::tuple{"TractorFight1Plan", 25, "0x49ff20"}, std::tuple{"TractorFight2Plan", 26, "0x4a05d0"}}) {
        Ptr t = leaf(h, name, id, nullptr, where);
        maneuver(h, *t, [](const ManeuverRules& m, PlanAgent& a) { return tractor_fight_rules(m, a.log); });
        tf->add(std::move(t));
    }
    Ptr tft = node(h, T::Select, "TractorFightTarget", 25, h.tractor_fight_target);
    gap(*tft, "0x49fe40");
    // 0x49fe40: SetFightingTractoringFlagProcess(agent) (0x4bb7b0) is the rule, then log "  loading TractorFightProcess"
    // (0x5cb960). Before/after that 0x474da0(0/1) → node+0x20 (statistics, not kept in the port).
    maneuver(h, *tft, [](const ManeuverRules& m, PlanAgent& a) {
        if (!m.set_fighting_tractoring_flag) { a.log.emplace_back("not implemented: setup TractorFightTarget 0x49fe40 (rule factory missing)"); return RulePtr{}; }
        RulePtr r = m.set_fighting_tractoring_flag();
        a.log.emplace_back("  loading TractorFightProcess");
        return r;
    });
    // Child order from the arguments of 0x475460; ids from the construction (TFPhasers 26, TFPhotons 27, TFTractor 28, TFHull 29).
    tft->add(vmc_target(h, "TargetPhotons", 27, tf, true));
    tft->add(vmc_target(h, "TargetPhasers", 26, tf, true));
    tft->add(vmc_target(h, "TargetTractor", 28, tf, true));
    tft->add(vmc_target(h, "TargetHull", 29, tf, true));

    // Target 0x4a4a90 (0x475810, id 50, setup 0x48a0f0): nine VMCTarget nodes over the shared SlugOrStrafe.
    Ptr sos = slug_or_strafe(h);
    Ptr target = node(h, T::Select, "Target", 50, h.target);
    gap(*target, "0x48a0f0");
    // 0x48a0f0: only SetAttackingFlagProcess(agent) (0x4bb220), without a log.
    maneuver(h, *target, [](const ManeuverRules& m, PlanAgent& a) {
        if (!m.set_attacking_flag) { a.log.emplace_back("not implemented: setup Target 0x48a0f0 (rule factory missing)"); return RulePtr{}; }
        return m.set_attacking_flag();
    });
    const std::pair<const char*, int> parts[] = {{"TargetPhotons", 57}, {"TargetPhasers", 58}, {"TargetWarp", 52},
                                                 {"TargetImpulse", 53}, {"TargetSensors", 54}, {"TargetEngineering", 55},
                                                 {"TargetTractor", 56}, {"TargetHull", 51}, {"TargetCloak", 59}};
    for (const auto& [name, id] : parts) target->add(vmc_target(h, name, id, sos));

    // Evade 0x4a4de0 (0x475340, id 30, setup 0x4895c0).
    Ptr evade = node(h, T::Select, "Evade", 30, h.evade);
    gap(*evade, "0x4895c0");
    // 0x4895c0: only SetFleeingFlagProcess(agent) (0x4bb380), without a log.
    maneuver(h, *evade, [](const ManeuverRules& m, PlanAgent& a) {
        if (!m.set_fleeing_flag) { a.log.emplace_back("not implemented: setup Evade 0x4895c0 (rule factory missing)"); return RulePtr{}; }
        return m.set_fleeing_flag();
    });
    Ptr spiral = leaf(h, "SpiralAway", 31, nullptr, "0x492780");
    maneuver(h, *spiral, [](const ManeuverRules& m, PlanAgent& a) { return spiral_away_rules(m, *a.rng, a.log); });
    evade->add(std::move(spiral));
    Ptr run = leaf(h, "EvasiveRun", 32, nullptr, "0x493170");
    maneuver(h, *run, [](const ManeuverRules& m, PlanAgent& a) { return evasive_run_rules(m, *a.rng, a.log); });
    evade->add(std::move(run));
    Ptr hide = leaf(h, "HideBehindPlanetPlan", 33, h.hide_behind_planet, "0x498480");
    maneuver(h, *hide, [](const ManeuverRules& m, PlanAgent& a) { return hide_behind_planet_rules(m, *a.rng, a.log); });
    evade->add(std::move(hide));

    // PRoot 0x4a60c0 → 0x4756c0, type 0, without LearningInfo, setup 0x4886d0.
    PlanPtr root = plan_node(T::Select, "PRoot");
    // 0x4886d0: red alert and 0x4aa690 (root_start), rule RDisabling(MonitorTarget, MonitorCloaking); then, if not empty,
    // PRoot+0x48 (0x488883): agent+0x12c |= 0x400 (0x48888f), 0x4aa5b0 (preferred subtarget), log 0x5cb170.
    root->build = [h, chosen = root_subsystem_name(chosen)](PlanAgent& a, PlanNode&) -> RulePtr {
        if (h.root_start) h.root_start();
        RulePtr r = h.monitor_target && h.monitor_cloaking ? rule_disabling(h.monitor_target(), h.monitor_cloaking()) : RulePtr{};
        if (!chosen.empty()) {
            a.flags |= agent_flag::kPreferredTarget;
            set_preferred_target(a.preferred, chosen, a.log);
            a.log.push_back("node->GetChosenTarget() " + chosen);
        }
        return r;
    };
    Ptr loiter = leaf(h, "LoiterAroundShip", 21, h.loiter, "0x4899d0");
    maneuver(h, *loiter, [](const ManeuverRules& m, PlanAgent& a) { return loiter_rules(m, *a.rng, a.log); });
    root->add(std::move(loiter));
    root->add(std::move(fake));
    root->add(std::move(tft));
    root->add(face_and_shoot(h, 0x100));
    root->add(std::move(target));
    root->add(std::move(evade));
    Ptr wait_see = leaf(h, "WaitToSeeEnemy", 20, h.wait_to_see_enemy, "0x4a1f70");
    maneuver(h, *wait_see, [](const ManeuverRules& m, PlanAgent& a) { return wait_to_see_enemy_rules(m, a.log); });
    root->add(std::move(wait_see));
    return root;
}


PlanPtr build_dumb_attack_plan(const AttackPlanHooks& h) {
    // 0x49f9d0: 0x475040("DumbAttackPlan" 0x5cb940, type 1, agent, 0, 0, setup 0x49f8d0); plan+0x48 = target (in the port agent target ai_target).
    PlanPtr root = plan_node(T::Sequence, "DumbAttackPlan");
    root->build = [h](PlanAgent& a, PlanNode&) -> RulePtr {
        // 0x49f8d0: 0x52b3c0(own, 0x20000) red alert, agent+0x12c |= 2 (reader open), 0x4aa540(target), 0x4aa7d0(target);
        // engage_target does exactly these three steps (the target is already in ai_target in the port). Rule 0x4fe570 = MonitorTarget 0x4fe310.
        if (h.maneuvers) {
            const ManeuverRules m = h.maneuvers();
            if (m.engage_target) m.engage_target();
        }
        a.flags |= 2u;
        return h.monitor_target ? h.monitor_target() : RulePtr{};
    };
    // 0x49fa4a: leaf "LoiterAroundShip" 0x5cb92c without id and check, setup 0x4899d0.
    Ptr loiter = bare(T::Leaf, "LoiterAroundShip");
    gap(*loiter, "0x4899d0");
    maneuver(h, *loiter, [](const ManeuverRules& m, PlanAgent& a) { return loiter_rules(m, *a.rng, a.log); });
    root->add(std::move(loiter));
    // 0x49fa7b: leaf "DiveAttackSiteAndVeerB" 0x5cb914, setup 0x48f9c0; above it 0x4a4080("A4" 0x5cb910, 4, agent, leaf):
    // sequence 0x475120, point index +0x48 = 4, setup 0x48a4c0 (choose attack point 4 of the target), without LearningInfo.
    Ptr veer = bare(T::Leaf, "DiveAttackSiteAndVeerB");
    gap(*veer, "0x48f9c0");
    maneuver(h, *veer, [](const ManeuverRules& m, PlanAgent& a) { return dive_attack_site_and_veer_b_rules(m, *a.rng, a.log); });
    Ptr a4 = bare(T::Sequence, "A4");
    a4->build = [sel = h.select_attack_site](PlanAgent&, PlanNode&) {
        if (sel) sel(4);
        return RulePtr{};
    };
    a4->add(std::move(veer));
    root->add(std::move(a4));
    return root;
}

}  // namespace sfa::game
