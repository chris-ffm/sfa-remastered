#include "game/ai_agent.hpp"

#include "game/warp_plan.hpp"   // ramp_y (0x47c830)

#include <cctype>
#include <cmath>
#include <cstdio>

namespace sfa::game {

namespace {
void logf1(std::vector<std::string>& log, const char* fmt, const std::string& s) {
    char buf[200];
    std::snprintf(buf, sizeof buf, fmt, s.c_str());
    log.emplace_back(buf);
}
}  // namespace

bool face_and_shoot_flag(uint32_t& flags, uint32_t plan_flag, std::vector<std::string>& log) {
    if (plan_flag == agent_flag::kFacingAndShooting || plan_flag == agent_flag::kAttacking) {   // 0x49a9a9 / 0x49a9ce
        set_activity(flags, plan_flag);
        return true;
    }
    log.emplace_back("Error in FaceAndShootProcess - unknown plan flag passed.");   // 0x5cb72c, then it continues
    return false;
}

bool name_equal(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

void set_preferred_target(std::string& preferred, const std::string& name, std::vector<std::string>& log) {
    preferred = name;
    logf1(log, "Setting preferred target to %s", name);   // 0x5cbec4
}

std::string root_subsystem_name(const std::string& name) { return name.substr(0, 15); }

int target_node_check(const std::string& node_name, uint32_t flags, const std::string& preferred,
                      const std::function<bool(const std::string&)>& target_has, std::vector<std::string>& log) {
    if (node_name.size() <= 6) {   // 0x48a2fc
        logf1(log, "Bad plan name (%s) given to VMCTarget!", node_name);   // 0x5cb2dc
        return 1;
    }
    std::string buf = node_name;
    for (char& c : buf)
        if (c == '_') c = ' ';     // 0x482730
    const std::string sub = buf.substr(6);   // after "Target"; comparisons with phasers/photons 0x48a31b/0x48a331 have no effect
    if (!target_has(sub)) return 1;          // 0x512630, 0x5125e0
    if ((flags & agent_flag::kPreferredTarget) && name_equal(preferred, sub)) return 2;   // 0x48a36b
    return 0;
}

// ---- Detection record ----

void track_dead_reckon(TrackRecord& r, double dt) {
    const Mat3 R = rotation_from_vector({r.ang[0] * dt, r.ang[1] * dt, r.ang[2] * dt});   // 0x471560, 0x4788c0
    r.rot = mat_mul(r.rot, R);                                                              // 0x4782e0
    for (int i = 0; i < 3; ++i) r.vel[static_cast<std::size_t>(i)] += r.acc[static_cast<std::size_t>(i)] * dt;   // 0x47138c–0x4713c5
    const Vec3 w = mat_vec(r.rot, {r.vel[0] * dt, r.vel[1] * dt, r.vel[2] * dt});           // 0x471560, 0x4715e0
    for (int i = 0; i < 3; ++i) r.pos[static_cast<std::size_t>(i)] += w[static_cast<std::size_t>(i)];   // 0x4714e0
}

namespace {
void take_view(TrackRecord& r, const TrackView& v) {   // 0x4718ff–0x471986 or 0x470ef1–0x470f5f
    r.pos = v.pos;
    r.rot = v.rot;
    r.vel = v.motion.vel;
    r.acc = v.motion.acc;
    r.ang = v.motion.ang;
}
// Duration of the phase: lo/hi from 0x47c830 over the distance, lo + ran2(0)·(hi − lo), truncated (0x596b58).
int draw_duration(const TrackRecord& r, double d, int lo_near, int lo_far, int hi_near, int hi_far, Ran2& rng) {
    const double lo = ramp_y(r.near, lo_near, r.far, lo_far, d);
    const double hi = ramp_y(r.near, hi_near, r.far, hi_far, d);
    const double x = rng.next(0) * (hi - lo) + lo;
    return static_cast<int>(static_cast<int64_t>(x));
}
}  // namespace

TrackRecord track_record_create(const TrackView& v, int frame, double dt) {
    TrackRecord r;
    take_view(r, v);
    if (v.observer_first) track_dead_reckon(r, dt);   // 0x470f6d
    r.frame = frame;                                   // 0x470f88
    r.seen = !v.cloaked;                               // 0x470f9a
    return r;
}

void track_record_update(TrackRecord& r, const TrackView& v, int frame, double dt, Ran2& rng) {
    if (frame == r.frame) return;   // 0x4716ce
    r.frame = frame;
    // 0x4716f4: not cloaked → visible; 0x4716fd: shield hull with flash list ≠ 0 → visible (jne 0x47171e); otherwise only "external camera"
    const bool visible = !v.cloaked || v.shield_flash || v.observer_is_camera;
    if (visible) {                  // 0x4718e2
        r.seen = true;
        r.seen_for = r.lost_for = r.ticks = 0;
    } else if (r.seen) {
        if (r.seen_for == 0) {      // 0x471752
            r.ticks = 0;
            r.seen_for = draw_duration(r, v.distance, r.seen_lo_near, r.seen_lo_far, r.seen_hi_near, r.seen_hi_far, rng);
        } else if (r.ticks >= r.seen_for) {   // 0x4717f9: detection lost
            r.seen = false;
            r.seen_for = r.lost_for = 0;
        }
        ++r.ticks;
    } else {
        if (r.lost_for == 0) {      // 0x471826
            r.ticks = 0;
            r.lost_for = draw_duration(r, v.distance, r.lost_lo_near, r.lost_lo_far, r.lost_hi_near, r.lost_hi_far, rng);
        } else if (r.ticks >= r.lost_for) {   // 0x4718c6: detected again
            r.seen_for = r.lost_for = 0;
            r.seen = true;
        }
        ++r.ticks;
    }
    if (r.seen) {
        take_view(r, v);
        if (v.observer_first) track_dead_reckon(r, dt);   // 0x471991
    } else {
        track_dead_reckon(r, dt);                        // 0x4719a9
    }
}

int track_lost_ticks(TrackRecord& r, const TrackView& v, int frame, double dt, Ran2& rng) {
    track_record_update(r, v, frame, dt, rng);
    return r.seen ? 0 : r.ticks;
}

int agent_lost_ticks(bool has_z, bool is_agent_target, bool hidden, bool same_sector, const std::function<int()>& lost) {
    if (!has_z) return -1;
    if (is_agent_target) return lost();
    return (!hidden && same_sector) ? 0 : -1;
}

bool agent_sees(bool has_z, bool is_agent_target, bool hidden, bool same_sector, const std::function<int()>& lost) {
    if (!has_z) return false;
    if (is_agent_target) return lost() == 0;   // 0x4aaf53: cmp 1, sbb, neg
    return !hidden && same_sector;
}

// ---- Helpers of MonitorTarget ----

bool target_threatens(const Vec3& ps, const Vec3& vs_world, const Vec3& pz, const Vec3& vz_world, const Mat3& rot_z) {
    Vec3 u{ps[0] - pz[0], ps[1] - pz[1], ps[2] - pz[2]};   // 0x470cd0
    const double len = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (double& c : u) c /= len;                           // 0x478280
    double closing = 0;
    for (std::size_t i = 0; i < 3; ++i) closing += (vz_world[i] - vs_world[i]) * u[i];
    if (!(0.0 < closing)) return false;                     // 0x4c4aad
    const Vec3 fwd{rot_z[2], rot_z[5], rot_z[8]};           // 0x470be0(…, 2): column 2
    const double facing = fwd[0] * u[0] + fwd[1] * u[1] + fwd[2] * u[2];
    return facing > 0.5;                                    // [0x5a6e28]
}

int replan_check(const ReplanInput& in, std::vector<std::string>& log) {
    if (in.difficulty < 2 || in.own_cloaked) return 1;      // 0x49a718, 0x49a737
    const double x = static_cast<double>(in.max_velocity) * 0.1;   // [0x5a6a50]
    const double a = 20.0 > x ? x : 20.0;                   // [0x5a69d0], 0x49a763
    const double d = in.distance;
    if (a > in.top_speed && d < 5000.0 && in.threatened()) return 2;   // [0x5a6a60]
    if (d < 6000.0 && in.near_death() && in.threatened() && (in.phaser_ready() || in.torpedo_ready())) {   // [0x5a6af0]
        logf1(log, "FaceAndShoot mandated for %s since it's near death.", in.ship_name);   // 0x5cb6b0
        return 2;
    }
    const double r = static_cast<double>(in.radius_target) + static_cast<double>(in.radius_own);
    if (r + 1000.0 < d && r + 5000.0 > d) return 0;         // [0x5a69d8], [0x5a6a60]
    return 1;
}

MonitorTargetResult monitor_target_step(uint32_t& flags, bool& phaser_disable, const MonitorTargetInput& in) {
    using R = MonitorTargetResult;
    if (in.reset_message) {                                  // 0x4fe331
        flags &= ~agent_flag::kActivityMask;
        return R::None;
    }
    if (!in.has_target) return R::None;
    if (in.target_marked != phaser_disable) phaser_disable = !phaser_disable;   // 0x52cab0
    if (!in.same_sector) return R::WaitAfar;                 // 0x4fe38c
    if (flags & agent_flag::kFightingTractoring) {           // 0x4fe3c1
        if (!in.has_tow) return R::WaitAfar;
        if (!in.tow_is_target) return R::AttackTow;
    } else if (in.tow_choice() == 2) {                       // 0x49fd10
        return R::AttackTow;
    }
    const bool x = in.target_disabled && in.target_marked;                       // 0x4fe43b
    const bool y = in.target_cloaked && in.lost_ticks() > 500;                   // 0x4fe451
    if (x && in.other_ship_near()) return R::WaitAfar;                           // 0x4fe46f
    if (y && in.other_ship_near()) return R::WaitAfar;                           // 0x4fe49e
    if (flags & agent_flag::kLoitering) return R::None;                          // 0x4fe4cf
    if (x && (flags & (agent_flag::kAttacking | agent_flag::kFaking))) return R::Restart;   // 0x4fe4e2
    if (in.target_cloaked && in.lost_ticks() > 50) return R::Restart;            // 0x4fe504
    if (!(flags & (agent_flag::kFightingTractoring | agent_flag::kFacingAndShooting)) && in.replan() == 2) return R::Restart;   // 0x4fe533
    return R::None;
}

CloakAction monitor_cloaking_step(uint32_t& flags, const MonitorCloakingInput& in, std::vector<std::string>& log) {
    using namespace agent_flag;
    if (!in.has_cloak) return CloakAction::None;             // 0x4722c8
    const uint32_t sf = in.ship_flags;
    if (flags & kStayCloaked) return (sf & 0x18) ? CloakAction::Cloak : CloakAction::None;     // 0x4722e1
    if (flags & kStayUncloaked) return (sf & 6) ? CloakAction::Uncloak : CloakAction::None;    // 0x472300
    if ((sf & 4) && !(in.max_cloaked > in.time_cloaked)) {   // 0x472340
        char buf[200];
        std::snprintf(buf, sizeof buf, "%s cloaked too long (%7.2f > %7.2f) - cloaking turning off", in.ship_name.c_str(),
                      static_cast<double>(in.time_cloaked), static_cast<double>(in.max_cloaked));   // 0x5c9b48
        log.emplace_back(buf);
        return CloakAction::Uncloak;
    }
    if (flags & kWantCloak) {                                // 0x4723a1
        if ((sf & 0x18) && !(in.min_recloak > in.time_uncloaked)) {
            flags &= ~kWantCloak;
            return CloakAction::Cloak;
        }
        return CloakAction::None;
    }
    if ((flags & kWantUncloak) && (sf & 6)) {                // 0x4723dd
        flags &= ~kWantUncloak;
        return CloakAction::Uncloak;
    }
    return CloakAction::None;
}

}  // namespace sfa::game
