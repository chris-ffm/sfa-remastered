#pragma once
// Agent state of the enemy AI:
// detection record per target, activity flags agent+0x12c, preferred subtarget agent+0xcc and the watcher rules of the root plan
// ("MonitorTarget" 0x4fe310, "MonitorCloaking" 0x4722b0). Everything without world access: queries come in as values or callbacks,
// so that the call order (and with it the random number consumption) of the original is preserved.
#include "game/ai_avoid.hpp"
#include "game/combat.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

// ---- Activity flags agent+0x12c ----
namespace agent_flag {
// 0x4f39b0/0x4f5850 (AI shot at a ship or an object): without ship+0x1cc & 0x10 (fully decloaked) → controller+0x12c |= 1, no shot
// (0x4f39f8, 0x4f5897). No reader found in the program (searched: test/and …,1 on +0x12c, also through registers).
constexpr uint32_t kShotWhileCloaked = 0x1;
// Set by Attack/AttackEng/AttackImpulse/AttackWarp, FollowAndShoot, Wait, WaitAfar (0x4800a3 … 0x4824db) and in the setup of
// DumbAttack (0x49f907); cleared by the other movement commands (0x4801e9 … 0x482655). Readers 0x4aa950 (noenemies) and 0x4aa9c0
// (notenemy, only if agent+0x54 is the removed enemy): set → message 7 with plan WaitMid 0x4a1530.
constexpr uint32_t kWaitAfterEnemyDrop = 0x2;
constexpr uint32_t kAttacking = 0x8;            // SetAttackingFlagProcess 0x4bb202
constexpr uint32_t kFleeing = 0x10;             // 0x4bb362
constexpr uint32_t kFaking = 0x20;              // 0x4bb4c4
constexpr uint32_t kLoitering = 0x40;           // 0x4bb622
constexpr uint32_t kFightingTractoring = 0x80;  // 0x4bb787
constexpr uint32_t kFacingAndShooting = 0x100;  // 0x4bb8f4
constexpr uint32_t kActivityMask = 0x1f8;       // clear mask 0xfffffe07
constexpr uint32_t kPreferredTarget = 0x400;    // 0x48888f, never cleared
constexpr uint32_t kStayCloaked = 0x800;        // MonitorCloaking
constexpr uint32_t kStayUncloaked = 0x1000;
constexpr uint32_t kWantCloak = 0x40000;        // 0x472250
constexpr uint32_t kWantUncloak = 0x80000;      // 0x472270
}  // namespace agent_flag

// Set…FlagProcess (0x4bb1e0 ff.): set the exclusive activity; the rule returns 1.
inline void set_activity(uint32_t& flags, uint32_t bit) { flags = (flags & ~agent_flag::kActivityMask) | bit; }
// 0x49a960: take over the FaceAndShoot flag +0x4c (0x100 or 8); otherwise log, false.
bool face_and_shoot_flag(uint32_t& flags, uint32_t plan_flag, std::vector<std::string>& log);
// 0x472250 / 0x472270 (wish to cloak/decloak, mutually exclusive). 0x472270 also sets agent+0x168 = 0.0 and +0x170 = 1e30
// (fields without a known reader, not kept in the port).
inline void want_cloak(uint32_t& f) { f = (f | agent_flag::kWantCloak) & ~agent_flag::kWantUncloak; }
inline void want_uncloak(uint32_t& f) { f = (f | agent_flag::kWantUncloak) & ~agent_flag::kWantCloak; }

// name comparison ignoring case (0x598a60, _stricmp).
bool name_equal(const std::string& a, const std::string& b);

// 0x4aa5b0: agent+0xcc = name (log "Setting preferred target to %s").
void set_preferred_target(std::string& preferred, const std::string& name, std::vector<std::string>& log);
// 0x4a6160: the root node +0x48 gets at most 15 characters.
std::string root_subsystem_name(const std::string& name);

// 0x48a2c0: check of the Target nodes (VMCTarget). Part name = node name from character 6 on with '_' → ' ' (0x482730).
// target_has(part name) = resource (0x512630) or system (0x5125e0) of the agent target. 1 excluded, 2 forced, otherwise 0.
int target_node_check(const std::string& node_name, uint32_t flags, const std::string& preferred,
                      const std::function<bool(const std::string&)>& target_has, std::vector<std::string>& log);

// ---- Detection record per target (0x470db0 constructor, 0x4716c0 tick, 0x471140 dead reckoning) ----
struct TrackView {                 // what the record sees of the target in this tick
    Vec3 pos{0, 0, 0};             // target node+0xbc
    Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};   // node+0x68
    MotionEstimate motion;         // 0x4f0bb0: v → +0x60, a → +0x90, ω → +0x78
    bool cloaked = false;          // target +0x1cc & 4
    // target +0x278 (shield hull, 0x51527b) ≠ 0 and its +8 ≠ 0: list of running shield flashes (one entry per hit 0x50f0a0, tick 0x50e910,
    // initial value 0 in 0x50f3cb). A cloaked target stays visible as long as its shield lights up.
    bool shield_flash = false;
    bool observer_is_camera = false;   // name of the observer (+0x40) = "external camera" (0x5ba914)
    bool observer_first = false;   // 0x4f3940(observer, target): the observer comes before the target in the ship list
    double distance = 0;           // 0x4bbd20(observer, target)
};
struct TrackRecord {
    bool seen = true;              // +0
    int seen_lo_near = 10, seen_hi_near = 15, seen_lo_far = 5, seen_hi_far = 15;     // +4, +8, +0xc, +0x10
    int lost_lo_near = 150, lost_hi_near = 300, lost_lo_far = 200, lost_hi_far = 400; // +0x14, +0x18, +0x1c, +0x20
    double near = 500, far = 5000; // +0x24, +0x2c
    int seen_for = 0, lost_for = 0, ticks = 0;   // +0x34, +0x38 (drawn durations), +0x3c (ticks of the running phase)
    Vec3 pos{0, 0, 0};             // +0x48
    Vec3 vel{0, 0, 0};             // +0x60 (ship space)
    Vec3 ang{0, 0, 0};             // +0x78
    Vec3 acc{0, 0, 0};             // +0x90
    Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};   // +0xa8
    int frame = 0;                 // +0xf0
};
// 0x470db0: take over position, rotation, estimate, advance once if observer_first, +0xf0 = frame, +0 = not cloaked.
TrackRecord track_record_create(const TrackView& v, int frame, double dt);
// 0x4716c0: once per frame (frame = 0x440cb0).
void track_record_update(TrackRecord& r, const TrackView& v, int frame, double dt, Ran2& rng);
// 0x471140: dead reckoning by dt.
void track_dead_reckon(TrackRecord& r, double dt);
// 0x4716a0: update, then 0 if detected, otherwise ticks since loss.
int track_lost_ticks(TrackRecord& r, const TrackView& v, int frame, double dt, Ran2& rng);

// 0x4aaea0 / 0x4aaf00 for a target Z. is_agent_target: Z = agent+0x54. hidden: Z+0x1cc & 0x400004. same_sector: 0x4c31e0(Z, agent+0x54)
// (the original compares with the agent target, not with the own ship). lost(): 0x4aaa70 + 0x4716a0, called only for the agent target.
int agent_lost_ticks(bool has_z, bool is_agent_target, bool hidden, bool same_sector, const std::function<int()>& lost);   // 0x4aaea0
bool agent_sees(bool has_z, bool is_agent_target, bool hidden, bool same_sector, const std::function<int()>& lost);        // 0x4aaf00

// ---- Helpers of MonitorTarget ----
// 0x4c46b0: target is heading towards S. u = normalised(Ps − Pz); (Vz − Vs)·u > 0 and forward axis Z · u > 0.5 ([0x5a6e28]).
// Pz, Vz (world) and rotation Z from the detection record of S for Z.
bool target_threatens(const Vec3& ps, const Vec3& vs_world, const Vec3& pz, const Vec3& vz_world, const Mat3& rot_z);
struct ReplanInput {
    int difficulty = 0;            // [0x5c9cbc]
    bool own_cloaked = false;      // S+0x1cc & 4
    double top_speed = 0;          // 0x4c31b0(S)
    double max_velocity = 0;       // S+0x2f4 (float)
    double distance = 0;           // 0x4c45b0(S, Z)
    float radius_own = 0, radius_target = 0;   // +0x3b0
    std::function<bool()> threatened;  // 0x4c46b0(S, Z)
    std::function<bool()> near_death;  // 0x4c4c60(S)
    std::function<bool()> phaser_ready, torpedo_ready;   // 0x4fda00, 0x4fdae0
    std::string ship_name;         // for the log line
};
// 0x49a710: 2 = choose the attack plan anew, 1 / 0 otherwise.
int replan_check(const ReplanInput& in, std::vector<std::string>& log);

// ---- Watcher MonitorTarget 0x4fe310 ----
enum class MonitorTargetResult { None, WaitAfar, AttackTow, Restart };   // nothing / message 7 "WaitAfar" / 7 with 0x4a5380(B) / 8
struct MonitorTargetInput {
    bool reset_message = false;    // message type +8 = 4
    bool has_target = false;       // Agent+0x54
    bool target_marked = false;    // 0x4aa6d0: target in the agent list +0x128 with entry bit 1
    bool same_sector = true;       // 0x4c31e0(S, Z)
    bool has_tow = false;          // S+0x4bc
    bool tow_is_target = false;    // S+0x4bc = Z
    std::function<int()> tow_choice;   // 0x49fd10
    bool target_disabled = false;  // Z+0x1cc & 0x400
    bool target_cloaked = false;   // Z+0x1cc & 4
    std::function<int()> lost_ticks;   // 0x4aaea0(Agent, Z)
    std::function<bool()> other_ship_near;   // 0x4aa700
    std::function<int()> replan;   // 0x49a710
};
// The rule always returns 3. phaser_disable = S+0x137 & 8 (disabling mode, toggled by 0x52cab0).
MonitorTargetResult monitor_target_step(uint32_t& flags, bool& phaser_disable, const MonitorTargetInput& in);

// ---- Watcher MonitorCloaking 0x4722b0 ----
enum class CloakAction { None, Cloak, Uncloak };   // 0x51e710 / 0x51e810 + primary and secondary weapon on (0x511a60)
struct MonitorCloakingInput {
    bool has_cloak = false;        // S+0x368
    uint32_t ship_flags = 0;       // S+0x1cc (4 cloaked; 0x18 or 6 as the condition for cloaking or decloaking)
    float min_recloak = 0;         // +0x428 MinTimeInSecToRecloak
    float max_cloaked = 0;         // +0x42c MaxAITimeInSecCloaked
    float time_uncloaked = 0;      // +0x430
    float time_cloaked = 0;        // +0x434
    std::string ship_name;
};
CloakAction monitor_cloaking_step(uint32_t& flags, const MonitorCloakingInput& in, std::vector<std::string>& log);

}  // namespace sfa::game
