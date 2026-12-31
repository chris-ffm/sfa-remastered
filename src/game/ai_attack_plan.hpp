#pragma once
// Attack plan "PRoot" of the enemy AI (0x4a5380).
// The tree is built with its names, types, plan ids and repeat limits. Checks, utilities and the rules of the
// root setup come in as callbacks (world access is in the engine). Setup functions of leaves that have not been
// read yet log "not implemented: …" and start no rule.
#include "game/flight.hpp"
#include "game/plan_tree.hpp"

#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

// Check WaitToSeeEnemy 0x4a1e40: target cloaked (Z+0x1cc & 4) and 0x4aaea0 ≥ 40 → 2; otherwise 0x4aaf00 → 1; otherwise 0.
int wait_to_see_enemy_check(bool target_cloaked, const std::function<int()>& lost_ticks, const std::function<bool()>& sees);
// Check LoiterAroundShip 0x489880: no target → 0; 0x4aaea0 < 0 or ≥ 50 → 2; target disabled (Z+0x1cc & 0x400) and marked
// (0x4aa6d0) → log "Mandating loitering since %s disabled", 2; otherwise 0.
int loiter_check(bool has_target, const std::function<int()>& lost_ticks, bool target_disabled,
                 const std::function<bool()>& target_marked, const std::string& target_name, std::vector<std::string>& log);
// Check TractorFightTarget 0x49fd10: difficulty < 2 → 1; tug S+0x4bc and 0x4aa790 → 2; otherwise 1.
int tractor_fight_target_check(int difficulty, bool has_tow, const std::function<bool()>& tow_condition);

// Common outputs of the manoeuvre rules (list elements B0/B1/B2 in the setup): desired position, desired direction, side. The flight rules
// write them, RUpdateShipCoords reads them.
struct SteerOutputs {
    Vec3 pos{0, 0, 0};
    Vec3 dir{0, 0, 0};
    Vec3 side{0, 0, 0};
};
using SteerOut = std::shared_ptr<SteerOutputs>;

// Leaf rules with world access that the engine builds for the own ship (own = agent+0x50, target = agent+0x54).
struct ManeuverRules {
    std::string ship_name;                          // for "Loading …"
    std::function<double()> radius_sum;             // target+0x3b0 + own+0x3b0 (float)
    std::function<double(double)> arc_speed;        // 0x4c3130(ship, d)
    std::function<RulePtr(double r, double u, SteerOut)> evasive_dive;   // REvasiveDive 0x4cd520 (own, target, R, u | B0, B1)
    std::function<RulePtr(double d, double theta, double v, double dist, SteerOut)> evasive_veer;   // REvasiveVeer 0x4cf5d0
    std::function<RulePtr()> cant_get_away;         // RCantGetAwayFrom 0x4ba250(own, target)
    std::function<RulePtr(SteerOut)> update_coords; // RUpdateShipCoords 0x4cac20(own, target node +0xfc, B0, B1, mode 3)
    std::function<RulePtr()> shoot;                 // RShootAtEnemies 0x4ffc00(Agent)
    std::function<RulePtr()> cloak;                 // RCloakShip 0x4719f0
    std::function<RulePtr()> uncloak;               // RUncloakShip 0x471d10
    std::function<RulePtr(double s)> wait_seconds;  // RWaitNSeconds 0x4cf910(seconds)
    std::function<RulePtr(double r)> within_range;  // RWithinRange 0x4b9c50(own, target, r)
    std::function<Vec3()> attack_site;              // agent+0xc8 (0x48e650) rotated with the orientation of the target node +0x68 (0x4715e0)
    std::function<RulePtr(const Vec3& p, SteerOut)> prepare_flyby;   // RPrepareFlybyApproachC 0x4b8d80(own, target, P, B0, B1, 0)
    std::function<RulePtr()> time_to_decloak;       // TimeToDecloak 0x472120(own, 0), always reports 3
    std::function<double()> target_radius;          // target+0x3b0 (float)
    std::function<Vec3()> attack_site_local;        // 0x48e650(agent+0xc8), not rotated
    std::function<RulePtr(double far, double near, const Vec3& p, SteerOut)> fly_to_attack_site;   // RFlyToAttackSite 0x4d14e0(own, target, far, near, P, B0, B1, 0)
    std::function<RulePtr(int a, int b, double c, SteerOut)> evasive_escape;   // REvasiveEscape 0x4d5f80(own, target, a, b, c, B0, B1)
    std::function<RulePtr(double r, SteerOut)> dive_to_side;                    // RDiveToSide 0x4d6f00(own, target, r, B0, B1)
    std::function<double()> top_speed;                                          // 0x4c31b0(own)
    std::function<RulePtr(double r, double v, int a, int b, SteerOut)> stick_to_target;   // RStickToTargetShip 0x4d3df0(own, target, r, v, a, b, B0, B1)
    int difficulty = 0;                                                         // [0x5c9cbc]
    std::function<RulePtr()> cloak_when_not_facing;                             // RCloakShipWhenNotFacing 0x471bb0(own, target)
    std::function<RulePtr(double r, double near, const Vec3& p, SteerOut)> stick_to_attack_site;   // RStickToAttackSite 0x4d3060(own, target, r, near, P, B0, B1)
    std::function<double()> node_radius_sum;                                    // target+0xfc → +0x30 + own+0xfc → +0x30 (float, node radii)
    std::function<RulePtr(double d, SteerOut)> buzz_around_ship;                // RBuzzAroundShip 0x4b5130(own, target, d, B0, B1)
    std::function<RulePtr()> set_loitering_flag;                                // SetLoiteringFlagProcess 0x4bb640(agent)
    std::function<RulePtr()> set_attacking_flag;                                // SetAttackingFlagProcess 0x4bb220(Agent)
    std::function<RulePtr()> set_fleeing_flag;                                  // SetFleeingFlagProcess 0x4bb380(Agent)
    std::function<RulePtr()> set_fighting_tractoring_flag;                      // SetFightingTractoringFlagProcess 0x4bb7b0(Agent)
    std::string target_name;                                                    // agent+0x54 (log TractorFight)
    bool tow_is_target = true;                                                  // own+0x4bc = agent+0x54 (0x49ff6a)
    std::function<RulePtr(SteerOut)> tractor_fight1;                            // RTractorFight1 0x4c42b0(own, target, B0, B1)
    std::function<RulePtr(SteerOut)> dive_to_hit;                               // RDiveToHit 0x4ede80(own, target, B0, B1)
    std::function<RulePtr()> make_enemy;                                        // MakeEnemyProcess 0x4bbbf0(agent, target)
    std::function<RulePtr()> red_alert;                                         // GoToRedAlertProcess 0x4bba70(agent)
    std::function<Vec3()> own_pos;                                              // own+0xfc → +0xbc (float)
    std::function<Vec3()> target_pos;                                           // target+0xfc → +0xbc (float)
    std::function<RulePtr(const Vec3& axis, double a, double b, double r, SteerOut)> fly_spiral_from;   // RFlySpiralFrom 0x4b7640(own, target, w, a, b, r, B0, B1)
    // Plan start HideBehindPlanet 0x4984a8–0x4984db: set agent target 0x4aa540(agent, Z), enemy list 0x4aa7d0(agent, Z) (look up the entry and
    // clear bit 1, otherwise add it at the front with flags 0), red alert 0x52b3c0(own, 0x20000). Z = plan+0x48, if it is 0 (as in the Evade setup 0x499040): agent+0x54.
    std::function<void()> engage_target;
    std::function<RulePtr(SteerOut)> cruise;                                    // RCruise 0x4ea490(own, B0, B1)
    // Body node K (type 3, initially 0, 0x4985b0): RFindClosestNearbyPlanet writes the found body into it (0x4a8080), RHideFromShipBehindObject
    // reads it. Port: index into StarSystem::bodies, −1 = none.
    std::function<RulePtr(SteerOut, std::shared_ptr<int> body)> hide_behind_object;   // RHideFromShipBehindObject 0x4e9bb0(own, Z, K, B0, B1)
    std::function<RulePtr(double d, double r, double v1, double v2, SteerOut)> fly_to_point_behind;   // RFlyToPointBehind 0x4af890(own, target, D, R, v1, v2, B0, B1)
    std::function<RulePtr(double a, SteerOut)> slow_to_stop;                    // RSlowToStop 0x4b94e0(own, a, B0, B1)
    std::function<RulePtr(double r)> tractor_ship;                              // RTractorShip 0x4ba590(own, target, r)
    std::function<double()> max_acceleration;                                   // own+0x300 (float, MaxAcceleration z)
    std::function<RulePtr(double r, std::shared_ptr<int> body)> find_closest_planet;  // RFindClosestNearbyPlanet 0x4ea010(own, r, K)
    std::function<Vec3()> tracked_target_pos;   // detection record of the agent for the target 0x4aaa70(agent, target) → 0x4a2620: +0x48 (0x4716c0 first, if the frame is new)
    std::function<RulePtr(const Vec3& p, double d, SteerOut)> buzz_around_point;   // RBuzzAroundPoint 0x4b61e0(own, P, d, B0, B1)
    std::function<RulePtr()> can_see;                                           // RCanSee 0x4ba710(own, target)
    std::function<RulePtr(double d, SteerOut)> stop_and_face;                   // RStopAndFace 0x4eae90(agent, target, d, B0, B1)
    std::function<RulePtr()> set_facing_and_shooting_flag;                      // SetFacingAndShootingFlagProcess 0x4bb910(agent)
    std::function<RulePtr()> spin_at;                                           // RSpinAt 0x4ed340(agent, target), step 0x4ecae0
};

// Setup DiveNow 0x48c3d0 (plan+0x48 = dist_param, 2000/2500). d = ran2(0)·500 + 1250 (0x48c50c), v = arc_speed(d),
// distance = radius_sum + dist_param; log "  Loading DiveNow%.0f for %s" (0x5cb394). Tree:
//   Verbund(Verbund(Folge3(C_dive, C_veer, X), RUpdateShipCoords), RShootAtEnemies)
//   C_dive = Parallel(REvasiveDive(distance, v), RUncloakShip); C_veer = Parallel(RCloakShip, Compound(REvasiveVeer(d, π/2, v, distance),
//   RCantGetAwayFrom)); X = Compound(RUpdateShipCoords, RSucceed). If a factory is missing: log "not implemented", no rule.
RulePtr dive_now_rules(const ManeuverRules& m, double dist_param, Ran2& rng, std::vector<std::string>& log);

// Setup DiveAndVeer 0x48d150 (plan+0x48 = dist_param, 1500/2000/2500). Draws: d = ran2·500 + 1250 (0x48d184), v = arc_speed(d),
// P = attack_site(), w1 = ran2·5 + 12 (0x48d861), w2 = ran2·20 + 40 (0x48d8b1); log "  Loading DiveAndVeer%.0f for %s" (0x5cb3b4).
//   root = Compound3(F, RUpdateShipCoords, A); A = Compound(RWaitNSeconds(w2), RShootAtEnemies)
//   F = Folge(W, Folge3(C_dive, C_veer, X))
//   W = Verbund(Verbund(RWithinRange(2500), RWaitNSeconds(w1)), Parallel(RPrepareFlybyApproachC(P), TimeToDecloak))
//   C_dive = Parallel(REvasiveDive(dist_param, v), RUncloakShip); C_veer = Verbund(Parallel(RCloakShip, REvasiveVeer(d, π/2, v, dist_param)),
//   RCantGetAwayFrom); X = Compound(RUpdateShipCoords, RSucceed). distance = dist_param itself (list value [ebp-0x64] from plan+0x48).
RulePtr dive_and_veer_rules(const ManeuverRules& m, double dist_param, Ran2& rng, std::vector<std::string>& log);

// Setup DiveAttackSiteAndVeer 0x48e7e0 (without plan parameter). v = arc_speed(1000) (0x48e980), draws: distance = ran2·500 + R + 1200
// (0x48ea64, R = target+0x3b0), w1 = ran2·5 + 10 (0x48eb80), w2 = ran2·20 + 40 (0x48ebd0); P = attack_site_local() (0x48ed7f);
// log "  Loading DiveAttackSiteAndVeer for %s (%7.1f %7.1f %7.1f)" with P (0x5cb3d8).
//   root = Compound3(F, RUpdateShipCoords, A); A = Compound(RWaitNSeconds(w2), RShootAtEnemies)
//   F = Folge4(W, C_dive, C_veer, X)
//   W = Verbund(Parallel3(RCloakShip, RFlyToAttackSite(R + 3500, 2000, P), TimeToDecloak), RWaitNSeconds(w1))
//   C_dive = Parallel(RUncloakShip, REvasiveDive(distance, v)); C_veer = Compound(Parallel(RCloakShip, REvasiveVeer(1000, π/2, v, distance)),
//   RCantGetAwayFrom); X = Verbund(RUpdateShipCoords, RSucceed).
RulePtr dive_attack_site_and_veer_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup DiveAttackSiteAndVeerB 0x48f9c0 (leaf in DumbAttackPlan, without plan parameter, without log line). v = arc_speed(1000)
// (0x48fb63), draws: distance = ran2·500 + R + 1200 (0x48fc3b), w = ran2·20 + 40 (0x48fd4b); P = attack_site_local() (0x48ff09).
//   root = Compound3(F, RUpdateShipCoords, RWaitNSeconds(w))                                        (0x4908d2)
//   F = Folge4(W, C_dive, C_veer, X)                                                                 (0x49085f)
//   W = Parallel3(RCloakShip, RFlyToAttackSite(R + 3500, 2000, P), TimeToDecloak)                    (0x4907fd)
//   C_dive = Compound(Sequence(RUncloakShip, REvasiveDive(distance, v)), RShootAtEnemies)                 (0x4905cd–0x49066b)
//   C_veer = Sequence(Parallel(RCloakShip, REvasiveVeer(1000, π/2, v, distance)), RCantGetAwayFrom)      (0x49037c–0x49041d)
//   X = Verbund(RUpdateShipCoords, RSucceed)                                                         (0x490135–0x4901bc)
RulePtr dive_attack_site_and_veer_b_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup DiveToSide 0x490a20 (without plan parameter). Draws: w1 = ran2·5 + 15 (0x490dc6, [0x5a6a98] = 15), w2 = ran2·20 + 40 (0x490e16);
// r = radius_sum + 500 (0x490b5f, float [0x5a6a90]); log "  Loading DiveToSide for %s" (0x5cb414).
//   root = Compound3(Compound(F, RCantGetAwayFrom), RUpdateShipCoords, A); A = Compound(RWaitNSeconds(w2), RShootAtEnemies)
//   F = Folge3(D, C_esc, X); D = Verbund(Parallel(RUncloakShip, RDiveToSide(r)), RWaitNSeconds(w1))
//   C_esc = Parallel(RCloakShip, REvasiveEscape(40, 80, 5000)); X = Verbund(RUpdateShipCoords, RSucceed).
RulePtr dive_to_side_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup StickToTargetShip 0x48a4d0 (plan "StickToTargetShipPlan"). Four draws: the first one is discarded (0x48a616, fstp st(0)),
// R = ran2·500 + radius_sum + 1400 (0x48a639, [0x5a6a48]), w_a = ran2·4 + 20 (0x48a76d), w_b = ran2·4 + 20 (0x48a7bd);
// v = top_speed · 0.1 (0x48a681, [0x5a6a50]); log "  Loading StickToTargetShip for %s" (0x5cb304).
//   root = Compound(Compound(Sequence3(S, E, X), RCantGetAwayFrom), RShootAtEnemies) (0x48b110, 0x48b19f)
//   S = Verbund3(Parallel(RUncloakShip, RStickToTargetShip(R, v, 40, 80)), RWaitNSeconds(w_a), RUpdateShipCoords)
//   E = Verbund3(Parallel(RCloakShip, REvasiveEscape(40, 80, 5000)), RWaitNSeconds(w_b), RUpdateShipCoords)
//   X = Verbund(RUpdateShipCoords, RSucceed).
RulePtr stick_to_target_ship_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);
// Command "stickto": setup 0x48b490 ("StickToTargetShip2", without evading/waiting/CantGetAway)
RulePtr stick_to_target_ship2_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup StickToAttackSiteAndVeer 0x491770 (plan node 171). v = arc_speed(1000) (0x491913), R = radius_sum + 1200 for difficulty < 2,
// otherwise + 1700 (0x491990, [0x5a6a80] / [0x5a6aa0]), draws: w1 = ran2·8 + 8 (0x491aef, [0x5a6aa8]), w2 = ran2·20 + 40 (0x491b3f);
// P = attack_site_local() (0x491cfd); log "  Loading StickToAttackSiteAndVeer for %s" (0x5cb434).
//   root = Compound3(Compound(F, RCantGetAwayFrom), RUpdateShipCoords, A) (0x492590, 0x492635); A = Compound(RWaitNSeconds(w2), RShootAtEnemies)
//   F = Folge3(S, V, X) (0x492537); S = Verbund(Parallel(RCloakShip, RStickToAttackSite(R, 2000, P)), RWaitNSeconds(w1))
//   V = Parallel(RCloakShipWhenNotFacing, REvasiveVeer(1000, π/2, v, R)); X = Verbund3(RCloakShip, RUpdateShipCoords, RSucceed).
RulePtr stick_to_attack_site_and_veer_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup LoiterAroundShip 0x4899d0 (plan node 21), without log line. d = max(1.5 · node_radius_sum, 4000) (0x489b10–0x489b35,
// [0x5a69c8] = 1.5, [0x5a69e8] = 4000); w = ran2·5 + 2 (0x489cdf); B1 starts with direction (0, 0, 1) (0x489c50).
//   root = Sequence(SetLoiteringFlagProcess, Compound3(RBuzzAroundShip(d), RUpdateShipCoords, RWaitNSeconds(w))) (0x489e34, 0x489ec1).
RulePtr loiter_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup SpiralAway 0x492780 (without log). n = normalised(P_own − P_target) (0x470cd0, 0x478280), w = any_perp_unit(n) (0x478d10),
// waiting time 2·ran2(0) + 5 (0x492d12, [0x5a69b0] = 2, [0x5a69f0] = 5), B1 = (0,0,1). Tree:
//   Verbund3(Parallel(RCloakShip, RFlySpiralFrom(w, π/7, π/9, 1000)), RUpdateShipCoords, Verbund(RWaitNSeconds(t), RShootAtEnemies))
RulePtr spiral_away_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup EvasiveRun 0x493170 (without log). Waiting time 20·ran2(0) + 40 (0x4934bf, [0x5a69d0], [0x5a6a70]); B0 = B1 = (0,0,0). Tree:
//   Verbund3(Verbund(Folge(Parallel(RCloakShip, REvasiveEscape(40, 80, 5000)), Verbund(RUpdateShipCoords, RSucceed)), RCantGetAwayFrom),
//            RUpdateShipCoords, Verbund(RWaitNSeconds(t), RShootAtEnemies))
RulePtr evasive_run_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup HideBehindPlanet 0x498480 (without log). First engage_target, then waiting time t = 8·ran2(0) + 12 (0x498676, [0x5a6aa8], [0x5a6a68]);
// B0 = (0,0,0), B1 = (0,0,1). Tree (build order RFail, RUpdateShipCoords, RCruise, RWaitNSeconds, RUpdateShipCoords, RHide…, RFind…, RShoot…):
//   Verbund(RShootAtEnemies, RIfThenElse(RFindClosestNearbyPlanet(20000),
//            Verbund3(RHideFromShipBehindObject, RUpdateShipCoords, RWaitNSeconds(t)), Verbund3(RCruise, RUpdateShipCoords, RFail)))
RulePtr hide_behind_planet_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup WaitToSeeEnemy 0x4a1f70 (without log, without random numbers). P = detected position of the target (0x4a1fe6), d = max(1.5·node radii, 2000)
// (0x4a21bb–0x4a21da, [0x5a69c8], [0x5a6a30]); B0 = (0,0,0), B1 = (0,0,1). Build order RCanSee, RUpdateShipCoords, RBuzzAroundPoint, SetLoitering. Tree:
//   Sequence(SetLoiteringFlagProcess, Compound3(RBuzzAroundPoint(P, d), RUpdateShipCoords, RCanSee))
RulePtr wait_to_see_enemy_rules(const ManeuverRules& m, std::vector<std::string>& log);

// Setup FaceAndShootPlan 0x49af40 (node 0x49b800, target = agent+0x54, since node+0x48 is 0 there; flag +0x4c is not read).
// Log "  Loading FaceAndShootProcess2" (0x49b0df), then t = ran2(0)·4 + 3 (0x49b244, [0x5a6a58], [0x5a6af8]),
// d = 1.5·(radii +0x3b0) + 1000 (0x49b05b, [0x5a69c8], [0x5a69d8]); B0 = (0,0,0), B1 = (0,0,1). Tree:
//   Sequence3(GoToRedAlert, MakeEnemy, Sequence(SetFacingAndShootingFlag, Compound3(RStopAndFace(d), RUpdateShipCoords, Compound(RShootAtEnemies, RWaitNSeconds(t)))))
RulePtr face_and_shoot_rules(const ManeuverRules& m, Ran2& rng, std::vector<std::string>& log);

// Setup FaceAndShootProcess 0x49a960 (leaf plan "FaceAndShootPlan" 0x5cb788 from 0x49b710, command "faceandshoot" 0x480930,
// plan+0x48 = target, plan+0x4c = flag). First controller+0x12c: flag 0x100 or 8 as activity, otherwise error line 0x5cb72c (0x49a9a6–0x49a9f4).
// d = 1.5·(radii +0x3b0) + 1000 (0x49aad3, [0x5a69c8], [0x5a69d8]); log "  Loading FaceAndShootProcess" (0x49ab5a);
// B0 = (0,0,0), B1 = (0,0,1); RUpdateShipCoords with target node (+0xfc), mode 3. No random draw, no waiting time. Tree:
//   Folge3(GoToRedAlert, MakeEnemy, Verbund3(RStopAndFace(d), RUpdateShipCoords, RShootAtEnemies))   (0x49ad96–0x49ae6d)
RulePtr face_and_shoot_process_rules(const ManeuverRules& m, uint32_t& agent_flags, uint32_t plan_flag, std::vector<std::string>& log);

// Setup SpinAndShootProcess 0x49c310 (leaf plan "SpinAndShootPlan" 0x5cb7e8 from 0x49c620, command "spinandshoot" 0x481f70,
// plan+0x48 = target, otherwise agent+0x54). No activity flag, no waiting time, no RUpdateShipCoords (RSpinAt writes desired v/ω itself).
// Log "  Loading SpinAndShootProcess" (0x5cb7c8). Order RShootAtEnemies, RSpinAt, MakeEnemy, GoToRedAlert. Tree:
//   Folge3(GoToRedAlert, MakeEnemy, Verbund(RSpinAt, RShootAtEnemies))   (0x49c42e–0x49c585)
RulePtr spin_and_shoot_rules(const ManeuverRules& m, std::vector<std::string>& log);
// Setup FollowAndShoot 0x49e160 (plan 0x49e7d0 "FollowAndShoot" 0x5cb834, target = agent+0x54), without log line and without MakeEnemy.
// D = (target+0x3b0 + own+0x3b0) · 2 ([0x5a6ac4] float), R = target+0x3b0 · 0.25 ([0x5a6b10]), v1/v2 = vmax · 0.02/0.04 ([0x5a6ac8],
// [0x5a6ad0], vmax = 0x4c31b0); B0 = (0,0,0), B1 = (0,0,1), mode 3. Tree:
//   RSequential(GoToRedAlert, Verbund3(RFlyToPointBehind, RUpdateShipCoords, RShootAtEnemies))
RulePtr follow_and_shoot_rules(const ManeuverRules& m, std::vector<std::string>& log);

// Setup TractorFight1Process 0x49ff20, also for TractorFight2Plan (0x4a05d0 = jmp 0x49ff20). target = plan+0x48, for 0 agent+0x54
// (the nodes 0x4a0550/0x4a0650 set +0x48 = 0); then warning 0x5cb9d4 if the own ship is not towed by it.
// Log 0x5cb994 (own, target) and "AI difficulty %d" (0x5cb980). B0 = (0,0,0), B1 = (0,0,1). Tree:
//   Folge3(GoToRedAlert, MakeEnemy, Verbund3(RTractorFight1, RUpdateShipCoords, RShootAtEnemies))
RulePtr tractor_fight_rules(const ManeuverRules& m, std::vector<std::string>& log);
// RamAttackProcess 0x49f2b0 (plan "RamAttackPlan" 0x49f7e0): Sequence3(GoToRedAlert, MakeEnemy, Compound3(RDiveToHit, RUpdateShipCoords,
// RShootAtEnemies)); like TractorFight1 without the line "AI difficulty".
RulePtr ram_attack_rules(const ManeuverRules& m, std::vector<std::string>& log);

// Setup Tractor 0x49b880 (command "Tractor" 0x482310, leaf plan 0x49c280 "Tractor" 0x5cb7c0 without id). target = agent+0x54.
// D = radii +0x3b0 (own + target) + 1000 ([0x5a69d8]), R = 0, v1/v2 = vmax·0.05/0.1 ([0x5a6b00], [0x5a6a50], vmax = 0x4c31b0),
// a = +0x300 · (float)⅓ ([0x5a6b08]), range 2000 (0x409f4000); B0 = (0,0,0), B1 = (0,0,1), mode 3. Log 0x5cb79c at the end. Tree:
//   Folge(Verbund(Verbund(RFlyToPointBehind, RUpdateShipCoords), Folge(RWithinRange(2000), RTractorShip)),
//         Verbund(RSlowToStop, RUpdateShipCoords))
RulePtr tractor_rules(const ManeuverRules& m, std::vector<std::string>& log);

struct AttackPlanHooks {
    // Checks (+0x3c of the LearningInfo); if a callback is missing, 0 (free) applies.
    std::function<int()> face_and_shoot;      // 0x49a710 (replan_check)
    std::function<int()> target;              // 0x489fd0: AttackWhen met → 2, otherwise 0
    std::function<int()> evade;               // 0x4894a0: FleeWhen met → 1, otherwise 0
    std::function<int()> hide_behind_planet;  // 0x489690: no planet, moon, sun within 10000 → 1, otherwise 0
    std::function<int()> wait_to_see_enemy;   // 0x4a1e40
    std::function<int()> loiter;              // 0x489880
    std::function<int()> tractor_fight_target;   // 0x49fd10
    std::function<int(const std::string&)> vmc_target;   // 0x48a2c0 (target_node_check) with the node name
    std::function<double(int)> utility;       // utility per plan id (0x4772e0, ai_plan_utility)
    // attack point nodes A0–A13 (0x4a3f80, factory 0x489160): utility 0x489050 ("AttackApprFnc", 0x17 parameters) through
    // plan id and point index node+0x48. Without the callback the utility stays empty (0).
    std::function<double(int id, int site)> attack_site_utility;
    // setups of the weapon chains (return 0, no rule). The meaning "distance" is derived from the node names D1000 ….
    // Neither field has a reader in the original (no QWORD access apart from the writers); the engine therefore does not fill them.
    std::function<void(double)> set_photon_distance;   // Agent+0xf8: PhotonDa/Db 0x48a1c0/0x48a1e0/0x48a200
    std::function<void(double)> set_phaser_distance;   // Agent+0x100: PhaserDa/Db 0x48a220 … 0x48a2a0
    std::function<void(int)> select_attack_site;       // 0x48a4c0 → 0x4aa520: agent+0xc8 = point i of the target (0x4aa4e0)
    // Setup VMCTarget 0x48a4b0 → 0x4aa5b0(agent, node+0x48): agent+0xcc = constructor name of the node (0x4a4920 copies it
    // unchanged to +0x48, so "Photons" under Target, "TFPhotons" under TractorFightTarget). Returns 0, no rule.
    std::function<void(const std::string&)> set_preferred_target;
    // Root setup 0x4886d0: red alert, 0x4aa690, preferred subtarget; then RDisabling(MonitorTarget, MonitorCloaking).
    std::function<void()> root_start;
    std::function<RulePtr()> monitor_target;     // 0x4fe310
    std::function<RulePtr()> monitor_cloaking;   // 0x4722b0
    // Manoeuvre rules for the leaf setups (DiveNow …); without the callback the setup stays a gap.
    std::function<ManeuverRules()> maneuvers;
};

// 0x4a5380: PRoot (selection) with the children LoiterAroundShip, Fake, TractorFightTarget, FaceAndShootPlan, Target, Evade,
// WaitToSeeEnemy. Shared subtrees (SlugOrStrafe under all Target nodes, TractorFight under the TF nodes, WhichFake
// under Do1x/Do2x/Do3x) are one node with several parents, as in the original. chosen = EDX of 0x4a5380 (subsystem name of the
// attack commands or ship name of the tug from MonitorTarget); 0x4a6160 puts at most 15 characters into PRoot+0x48.
PlanPtr build_attack_root(const AttackPlanHooks& hooks, const std::string& chosen = {});

// Command "dumbattack" 0x480820 → plan 0x49f9d0 "DumbAttackPlan": sequence (0x475040, type 1, setup 0x49f8d0) over the leaf
// LoiterAroundShip (0x474f40 without id/check, setup 0x4899d0) and A4 (0x4a4080 → 0x475120: sequence, point index 4, setup 0x48a4c0)
// with the leaf DiveAttackSiteAndVeerB (setup 0x48f9c0). Setup 0x49f8d0: red alert, agent+0x12c |= 2, 0x4aa540/0x4aa7d0 (target,
// enemy entry), rule MonitorTarget 0x4fe570 → 0x4fe310.
PlanPtr build_dumb_attack_plan(const AttackPlanHooks& hooks);

}  // namespace sfa::game
