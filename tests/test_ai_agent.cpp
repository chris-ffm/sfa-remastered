// Agent state of the enemy AI against the disassembly (0x4716c0, 0x471140, 0x4aaea0, 0x4aaf00, 0x48a2c0, 0x49a710, 0x4c46b0,
// 0x4fe310, 0x4722b0, Set…FlagProcess).
#include "game/ai_agent.hpp"
#include "test.hpp"

#include <numbers>
#include <cmath>

using namespace sfa::game;

namespace {
TrackView cloaked_view(double d) {
    TrackView v;
    v.cloaked = true;   // without shield flash (+0x278 → +8 = 0)
    v.distance = d;
    return v;
}
}  // namespace

TEST("AI agent activity flags: Set…FlagProcess clears 0x1f8, FaceAndShoot only 0x100/8") {
    uint32_t f = 0x400 | 0x10 | 0x40000;
    set_activity(f, agent_flag::kAttacking);
    CHECK(f == (0x400u | 0x8u | 0x40000u));
    std::vector<std::string> log;
    CHECK(face_and_shoot_flag(f, 0x100, log) && f == (0x400u | 0x100u | 0x40000u));
    CHECK(!face_and_shoot_flag(f, 0x20, log) && f == (0x400u | 0x100u | 0x40000u));
    CHECK(log.size() == 1 && log[0] == "Error in FaceAndShootProcess - unknown plan flag passed.");
    want_uncloak(f);
    CHECK((f & 0x80000) && !(f & 0x40000));
    want_cloak(f);
    CHECK((f & 0x40000) && !(f & 0x80000));
}

TEST("AI agent sub target 0x48a2c0: name ≤ 6 characters, missing system, preferred sub target case insensitive") {
    std::vector<std::string> log;
    std::string seen;
    auto has = [&seen](const std::string& s) { seen = s; return s == "Warp Drive" || s == "phasers"; };
    CHECK(target_node_check("Target", 0x400, "x", has, log) == 1);
    CHECK(log.size() == 1 && log[0] == "Bad plan name (Target) given to VMCTarget!");
    CHECK(target_node_check("TargetShields", 0x400, "", has, log) == 1 && seen == "Shields");
    CHECK(target_node_check("TargetWarp_Drive", 0, "warp drive", has, log) == 0 && seen == "Warp Drive");
    CHECK(target_node_check("TargetWarp_Drive", 0x400, "WARP DRIVE", has, log) == 2);
    CHECK(target_node_check("Targetphasers", 0x400, "Warp Drive", has, log) == 0);
    std::string pref;
    set_preferred_target(pref, "Engines", log);
    CHECK(pref == "Engines" && log.back() == "Setting preferred target to Engines");
    CHECK(root_subsystem_name("0123456789abcdefXYZ") == "0123456789abcde");
}

TEST("AI agent sensors 0x4716c0: visible resets, once per frame, durations from ramp and ran2") {
    TrackView v;
    v.pos = {1, 2, 3};
    TrackRecord r = track_record_create(v, 1, 0.05);
    CHECK(r.seen && r.pos[2] == 3 && r.frame == 1);
    Ran2 rng, ref;
    // cloaked at distance 500: detected duration lo 10, hi 15
    TrackView c = cloaked_view(500);
    track_record_update(r, c, 2, 0.05, rng);
    const int expect = static_cast<int>(ref.next(0) * 5.0 + 10.0);
    CHECK(r.seen_for == expect && r.ticks == 1 && r.seen);
    track_record_update(r, c, 2, 0.05, rng);   // same frame: nothing
    CHECK(r.ticks == 1);
    for (int f = 3; r.seen; ++f) track_record_update(r, c, f, 0.05, rng);
    // change to "lost" in the tick in which ticks == seen_for; counter keeps counting
    CHECK(r.ticks == expect + 1 && r.seen_for == 0 && r.lost_for == 0);
    track_record_update(r, cloaked_view(5000), 1000, 0.05, rng);   // lost duration at 5000: 200..400
    const int lost = static_cast<int>(ref.next(0) * 200.0 + 200.0);
    CHECK(r.lost_for == lost && r.ticks == 1);
    CHECK(track_lost_ticks(r, cloaked_view(5000), 1001, 0.05, rng) == 2);
    // shield flash on the cloaked target (0x4716fd) or external camera: detected at once, everything zero
    TrackView fl = cloaked_view(500);
    fl.shield_flash = true;
    r.seen = false; r.ticks = 7;
    track_record_update(r, fl, 1010, 0.05, rng);
    CHECK(r.seen && r.ticks == 0 && r.lost_for == 0);
    r.seen = false; r.ticks = 7;
    TrackView cam = cloaked_view(500);
    cam.observer_is_camera = true;
    track_record_update(r, cam, 1011, 0.05, rng);
    CHECK(r.seen && r.ticks == 0 && r.lost_for == 0);
    CHECK(track_lost_ticks(r, cam, 1012, 0.05, rng) == 0);
}

TEST("AI agent sensors 0x4716c0: ramp in between and return to \"detected\" after expiry") {
    TrackRecord r;
    r.seen = false;
    Ran2 rng, ref;
    track_record_update(r, cloaked_view(2750), 1, 0.05, rng);   // centre: lo 175, hi 350
    CHECK(r.lost_for == static_cast<int>(ref.next(0) * 175.0 + 175.0));
    const int t = r.lost_for;
    r.ticks = t;
    track_record_update(r, cloaked_view(2750), 2, 0.05, rng);
    CHECK(r.seen && r.seen_for == 0 && r.lost_for == 0 && r.ticks == t + 1);   // counter keeps running
}

TEST("KI-Agent Koppelnavigation 0x471140: M = M·R(ω·dt), v += a·dt, P += M·v·dt") {
    TrackRecord r;
    r.vel = {0, 0, 10};
    r.acc = {0, 0, 2};
    r.ang = {0, std::numbers::pi, 0};   // half a turn per second around y
    track_dead_reckon(r, 0.5);
    // R = 90° around y: forward axis (column 2) becomes ±x; v = 11, step 5.5 along the new forward axis
    CHECK(std::fabs(r.vel[2] - 11.0) < 1e-12);
    const Vec3 fwd{r.rot[2], r.rot[5], r.rot[8]};
    CHECK(std::fabs(std::fabs(fwd[0]) - 1.0) < 1e-12);
    CHECK(std::fabs(r.pos[0] - fwd[0] * 5.5) < 1e-9 && std::fabs(r.pos[2]) < 1e-9);
}

TEST("AI agent 0x4aaea0/0x4aaf00: foreign target through mask and sector, agent target through the record") {
    int calls = 0;
    auto lost = [&calls] { ++calls; return 7; };
    auto zero = [] { return 0; };
    CHECK(agent_lost_ticks(false, false, false, true, lost) == -1);
    CHECK(agent_lost_ticks(true, false, false, true, lost) == 0);
    CHECK(agent_lost_ticks(true, false, true, true, lost) == -1);
    CHECK(agent_lost_ticks(true, false, false, false, lost) == -1);
    CHECK(calls == 0);
    CHECK(agent_lost_ticks(true, true, true, false, lost) == 7 && calls == 1);
    CHECK(!agent_sees(false, true, false, true, zero));
    CHECK(agent_sees(true, true, false, true, zero));
    CHECK(!agent_sees(true, true, false, true, lost));
    CHECK(agent_sees(true, false, false, true, lost) && !agent_sees(true, false, true, true, lost));
}

TEST("AI agent 0x4c46b0: target approaches and points at S (cosine > 0.5)") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};   // forward +z
    CHECK(target_threatens({0, 0, 100}, {0, 0, 0}, {0, 0, 0}, {0, 0, 5}, id));
    CHECK(!target_threatens({0, 0, 100}, {0, 0, 0}, {0, 0, 0}, {0, 0, -5}, id));   // moves away
    CHECK(!target_threatens({0, 0, 100}, {0, 0, 10}, {0, 0, 0}, {0, 0, 5}, id));   // S faster
    CHECK(target_threatens({100, 0, 100}, {0, 0, 0}, {0, 0, 0}, {1, 0, 1}, id));   // 45°: cos 0,707
    CHECK(!target_threatens({100, 0, 0}, {0, 0, 0}, {0, 0, 0}, {1, 0, 0}, id));    // sideways: cos 0
}

TEST("AI agent 0x49a710: difficulty, flight from faster ones, nearness of death, distance band") {
    std::vector<std::string> log;
    ReplanInput in;
    in.difficulty = 2;
    in.max_velocity = 300;   // a = min(30, 20) = 20
    in.top_speed = 10;
    in.distance = 3000;
    in.radius_own = 50;
    in.radius_target = 50;
    in.ship_name = "Kling";
    bool thr = true, nd = false;
    int threat_calls = 0;
    in.threatened = [&] { ++threat_calls; return thr; };
    in.near_death = [&] { return nd; };
    in.phaser_ready = [] { return false; };
    in.torpedo_ready = [] { return true; };
    CHECK(replan_check(in, log) == 2);
    in.difficulty = 1;
    CHECK(replan_check(in, log) == 1);
    in.difficulty = 2;
    in.own_cloaked = true;
    CHECK(replan_check(in, log) == 1);
    in.own_cloaked = false;
    in.top_speed = 25;   // not slower
    CHECK(replan_check(in, log) == 0);   // 1100 < 3000 < 5100
    nd = true;
    CHECK(replan_check(in, log) == 2 && log.back() == "FaceAndShoot mandated for Kling since it's near death.");
    nd = false;
    in.distance = 1000;
    CHECK(replan_check(in, log) == 1);
    in.distance = 5200;
    CHECK(replan_check(in, log) == 1);
    CHECK(log.size() == 1);
}

TEST("AI agent MonitorTarget 0x4fe310: order of the decisions") {
    using R = MonitorTargetResult;
    uint32_t f = agent_flag::kAttacking | 0x400;
    bool pd = false;
    MonitorTargetInput in;
    int lost_calls = 0, near_calls = 0;
    int lost = 0, choice = 0, replan = 1;
    bool near = false;
    in.has_target = true;
    in.tow_choice = [&] { return choice; };
    in.lost_ticks = [&] { ++lost_calls; return lost; };
    in.other_ship_near = [&] { ++near_calls; return near; };
    in.replan = [&] { return replan; };

    MonitorTargetInput rst;
    rst.reset_message = true;
    CHECK(monitor_target_step(f, pd, rst) == R::None && f == 0x400);
    f |= agent_flag::kAttacking;

    in.target_marked = true;
    CHECK(monitor_target_step(f, pd, in) == R::None && pd);   // disable mode follows the marking
    in.target_marked = false;
    in.same_sector = false;
    CHECK(monitor_target_step(f, pd, in) == R::WaitAfar && !pd);
    in.same_sector = true;
    choice = 2;
    CHECK(monitor_target_step(f, pd, in) == R::AttackTow);
    choice = 0;
    uint32_t ft = agent_flag::kFightingTractoring;
    CHECK(monitor_target_step(ft, pd, in) == R::WaitAfar);   // no tow
    in.has_tow = true;
    CHECK(monitor_target_step(ft, pd, in) == R::AttackTow);
    in.tow_is_target = true;
    CHECK(monitor_target_step(ft, pd, in) == R::None);   // 0x80: no new plan

    // disabled, marked target
    in.target_disabled = in.target_marked = true;
    near = true;
    CHECK(monitor_target_step(f, pd, in) == R::WaitAfar && near_calls == 1);
    near = false;
    CHECK(monitor_target_step(f, pd, in) == R::Restart);   // Attacking
    uint32_t fl = agent_flag::kLoitering;
    CHECK(monitor_target_step(fl, pd, in) == R::None);
    in.target_disabled = in.target_marked = false;

    // cloaked target: 0x4aaea0 only with cloak, called twice
    lost_calls = 0;
    CHECK(monitor_target_step(f, pd, in) == R::None && lost_calls == 0);
    in.target_cloaked = true;
    lost = 60;
    CHECK(monitor_target_step(f, pd, in) == R::Restart && lost_calls == 2);
    lost = 600;
    near = true;
    near_calls = 0;
    CHECK(monitor_target_step(f, pd, in) == R::WaitAfar && near_calls == 1);
    in.target_cloaked = false;
    near = false;

    replan = 2;
    CHECK(monitor_target_step(f, pd, in) == R::Restart);
    uint32_t fs = agent_flag::kFacingAndShooting;
    CHECK(monitor_target_step(fs, pd, in) == R::None);
}

TEST("AI agent MonitorCloaking 0x4722b0: standing orders, maximum time, wish to cloak/decloak") {
    std::vector<std::string> log;
    MonitorCloakingInput in;
    uint32_t f = agent_flag::kStayCloaked;
    in.ship_flags = 0x8;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::None);   // no cloaking device
    in.has_cloak = true;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::Cloak);
    f = agent_flag::kStayUncloaked;
    in.ship_flags = 0x4;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::Uncloak);
    f = 0;
    in.ship_name = "Romulaner";
    in.max_cloaked = 30;
    in.time_cloaked = 30;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::Uncloak);
    CHECK(log.size() == 1 && log[0] == "Romulaner cloaked too long (  30.00 >   30.00) - cloaking turning off");
    in.time_cloaked = 10;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::None);
    want_cloak(f);
    in.ship_flags = 0x10;
    in.min_recloak = 5;
    in.time_uncloaked = 4;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::None && (f & agent_flag::kWantCloak));
    in.time_uncloaked = 5;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::Cloak && f == 0);
    f = agent_flag::kWantCloak | agent_flag::kWantUncloak;   // 0x40000 blocks 0x80000
    in.ship_flags = 0x2;
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::None);
    want_uncloak(f);
    CHECK(monitor_cloaking_step(f, in, log) == CloakAction::Uncloak && f == 0);
}
