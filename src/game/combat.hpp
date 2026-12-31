#pragma once
// Combat model: shields (6 sides), hull, phasers (beam, cone) and photon torpedoes. Numbers from the .SHP file
// (PrimaryDamage, SecondaryDamage, DamageModifier, Recharge). Capacities (hull, disabler, shield segments) come from the resources
// of the power net (ship_resources.cpp); kPhaserRange has no effect on any reachable path.
#include "data/shipdef.hpp"
#include "formats/lwo.hpp"
#include "game/flight.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <array>

namespace sfa::game {

enum class Facing { Top = 0, Fore, Starboard, Aft, Port, Bottom };   // order like the shield resources of the .SHP

// A weapon bank (phaser bank or photon tube). Position and direction come from the one-point surfaces "PhaserStart n"/"PhaserDir n"
// (or Photon…) of the hull model (FUN_005169c0); direction = Dir − Start, normalised (FUN_005152c0 loop at 0x5153c9);
// opening angle fixed at 30° (phaser, 0x3f060a92) or 20° (photons, 0x3eb2b8c2).
struct Bank {
    Vec3 start{0, 0, 0}, dir{0, 0, 1};   // in ship space
    double arc = 0;                      // opening angle (radians): the target must be at most this far away from the bank direction
    bool fore = true;                    // direction z >= 0 (FUN_004f05b0/06b0)
    double ready_ms = 0;                 // time from which the bank is ready again (loading time "Recharge")
    bool destroyed = false;              // part pointer +0x34 = 0: part detached (0x52a10d); stays selectable, a shot has no effect (0x46f51c, 0x52dd7c)
    int lead_ms = 0;                     // photon tube +0x18: run time of the AI lead (0x525f10), 0 on creation (rep stos 0x516ab1)
    int part = -1;                       // +0x34: model object with the start surface (0x516b31); −1 without a model point
};

struct CombatState {
    double hull = 1.0;                         // 1 = undamaged (resource "Hull Body")
    std::array<double, 6> shield{1, 1, 1, 1, 1, 1};   // 0..1 per side
    int torpedoes = 0;
    std::vector<Bank> phaser_banks, photon_banks;     // banks from the model; without model points one bank in front instead
    bool alive = true;
    // Dying phase (0x526020): ship+0x1cc bit 1, +0x1d4 elapsed ms, +0x1dc ms since the last small explosion (−1: the big explosion
    // has run, 0x5260d0 in the next tick). alive is already false in the phase (area damage 0x52e840 skips flag 1, mask 0x400081).
    bool dying = false;
    int dying_ms = 0, dying_fx_ms = 0;
    bool death_waiting = false;   // ship+0x1cc & 0x8000: destruction postponed as long as a view is open (0x526121)
    bool handle_gone = false;                  // removal 0x5133c0: handle entry zeroed (0x526c90), after the death handler
    bool torn_down = false;                    // after 0x5260d0: ship+0x1cc 0x2000000, removal 0x5133c0 frees the ship in the original
    int target = -1;
    double disabler = 1.0;                     // resource "Disabler": at 0 the ship is unable to fight
    bool disabled = false;
    bool blowup_deferred = false;              // ship+0x1cc 0x1000: area damage ran (0x52e934); only note blowups, the ship tick deletes (0x51f646)
    bool disable_mode = false;                 // phasers in disabling mode (hit the Disabler resource instead of the hull)
    bool aim_phaser = false, aim_photon = false;   // aim mode of the weapons (action 134/135, ship+0x137/+0x16b bit 0x10): crosshair in the window centre
    int tractor_target = -1, tractored_by = -1;
    std::array<float, 3> tractor_hold{0, 0, 0};   // holding point +0x4a0 in the own frame (0x528040), cleared on release (0x528640)
    std::array<double, 3> tow_local{0, 0, 0};
    Vec3 tractor_start{0, 0, 0};                    // +0x4ac: first point of the surface "TractorStart" (0x516f2a, strncmp 12), 0 without it      // controller+0x150: position of the towed ship in the own frame (0x4e0124), never reset
    // After every shot the frame tick locks all banks of the weapon (flag 0x1000000, 0x51f188/0x51f0ad) for 100 ms (timer 0x4107d0,
    // callback 0x51f950 clears the flag); the next fire request fails at the utility function of the bank (0x525e40/0x525f10 → 0x51c270).
    // The lock includes its end: key polling (0x4341f0, before the frame body) and AI (0x46ea80) run in the frame before the
    // timer (0x410870, 0x444f55), the shot itself (0x5228a0, 0x444f3c) only after the poll. A poll after exactly 100 ms is
    // therefore still rejected; held fire shoots at every second poll.
    double phaser_lock_until = -1, photon_lock_until = -1;
};
constexpr double kWeaponLockMs = 100.0;        // 0x51f1e1 / 0x51f106 (push 0x64)

// Tractor beam range (player: 0x528410 → 0x528470 → 0x4e0fd0): 0x4e0950 returns max(angle, side distance) · front ·
// distance, 0x4e10b3 rejects below 0.5 with "too far". Distance factor = ramp(distance, 3000, 2000) (0x4e0cc9, constants
// 0x40a77000/0x409f4000). Because the other factors are ≤ 1, distance ≤ 2500 necessarily applies (manual p. 59: "2000 units" =
// full strength). For the other factors see tractor_factor.
constexpr double kTractorFullRange = 2000.0;   // 0x4e0cc9 (push 0x409f4000)
constexpr double kTractorZeroRange = 3000.0;   // 0x4e0cdc (push 0x40a77000)
constexpr double kTractorMinFactor = 0.5;      // 0x4e10b3 (fcomp 0x5a7370)
// reasons of 0x4e0fd0 (*reason): 0 = without a "Tractor Beam" resource (+0x360), 0x11 too heavy, 0x12 too far, 0x13 too fast
enum TractorReason { kTractorNoBeam = 0, kTractorMassive = 0x11, kTractorFar = 0x12, kTractorFast = 0x13,
                     kTractorBusy = 0x14, kTractorTaken = 0x15, kTractorNoTarget = 0x17 };   // 0x528410
constexpr double kTractorMassRatio = 64.0;     // 0x4e1107: r_target³ / r_own³ > 64 (0x5a7558) → 0x11 "mass ratio too big"
constexpr float kTractorFastSpeed = 40.0f;     // 0x4e1160: node+0xb8 (v z) ≥ 40 (0x42200000) → 0x13, otherwise 0x11 "too little power"
// 0x4e1105: r_target³ / r_own³ (fdivrp DE F1: st1 = st0 / st1)
double tractor_mass_ratio(double r_target, double r_own);
// 0x4e0f13–0x4e0f97 (pulling force, without the pre-check for impulse/online): A = r_target³ · P_target · h_target (impulse), B = r_own³ · P_own ·
// h_own (beam) · 2 (0x5a7378); B ≤ 0 → 0, otherwise B / (B + A). Below 0.5, 0x4e1141 rejects.
double tractor_pull(double r_target, double r_own, int p_target, float h_target, int p_own, float h_own);
// Reference frame 0x4e03e0 of the grabbing ship: rotation node+0x68 (0x474120), position node+0xbc, velocity node+0xb0. If the
// target comes before the own ship in the processing order (0x4f3940 = 1), one tick dt (0x4a9b60) is advanced: rotation ·
// R(angular velocity +0x2c4 · dt) (0x4788c0, 0x4782e0; the second product with R(0) is the identity), v += acceleration
// node+0xc8 · dt, position += rotation' · v · dt. world_vel = rotation' · v (output [ebp+0x18], needed by the path preview 0x4e119d).
struct TractorFrame { Mat3 rot; Vec3 pos; Vec3 world_vel; };
TractorFrame tractor_frame(const FlightState& own, bool target_first, double dt);
// Grab factor 0x4e0950(target point, frame, own radius r as float): d = rotationᵀ · (target − position) (0x470cd0, 0x478390);
// angle = acos(d.z / |d|) (0x47ab50, |d| = 0 → d.z stays), side distance = √(d.x² + d.y²).
// Result = max(ramp(angle, 0.25π, 0.2π), ramp(side, 3r, 2r)) · ramp(d.z, −r, 0.1r) · ramp(|d|, 3000, 2000).
constexpr double kTractorConeFull = 0.2;    // · π (0x5a73a0)
constexpr double kTractorConeZero = 0.25;   // · π (0x5a73a8)
constexpr double kTractorSideFull = 2.0;    // · r (0x5a7378)
constexpr double kTractorSideZero = 1.5;    // · 2r (0x5a74b0)
constexpr double kTractorFrontFull = 0.1;   // · r (0x5a73f0); zero at −r (fchs)
double tractor_factor(const Vec3& target, const Mat3& rot, const Vec3& own_pos, double r_own);
// Path preview 0x4e119d–0x4e12c2: n = min(count +0x144, 10) (0x5a7480); n ≤ 0 → passed. For i < n: factor 0x4e0950 of point i
// (+0x138, step 0x18) against the own position, then position += world velocity · dt (0x471560). Factor < 0.5 → 0x13 "too fast" (0x5cc9f4).
// The frame (rotation, world velocity) stays fixed over all points, only the own position moves along in a straight line.
constexpr double kTractorPathPoints = 10.0;   // 0x5a7480
struct PathPrediction;
bool tractor_path_ok(const PathPrediction& target_path, const TractorFrame& fr, double r_own, double dt);
// Ramp 0x47d400(x, a, b): 1 for x beyond b, 0 beyond a, in between (x − a) / (b − a); valid for a < b and a > b.
double ramp(double x, double a, double b);
// Towing 0x4df940 (from the movement step 0x4c77a7, only with ship+0x4bc): proposed = position after the own step, target = position
// before it (node+0xbc), fr/factor from 0x4e03e0 (frame of the tug, grab factor 0x4e0950), pull = pulling force 0x4e0ea0, asked only after f ≠ 0
// (it writes impulse values of the target). rigid = dt > 0.5 (0x5a7370) or tug +0x1cc & 0x9800000 (warp): position = frame position
// + rotation · local (controller+0x150, 0x4e0370). f = 0 → release (0x528640), position stays; f · pull ≤ 0.0001 (0x5a7550) likewise. Otherwise
// H = position + rotation · holding point (+0x4a0), D = H − world velocity · dt − target, x = 0x47b610(−|D|, dt, 0, 200, f · 200), Q = H + D̂ · x,
// position' = Q · f + proposed · (1 − f) (0x5a73c8), local = rotationᵀ · (position' − frame position) (→ controller+0x150).
constexpr double kTowSpeed = 200.0;          // 0x5a7368
constexpr double kTowAccel = 200.0;          // 0x5a7360
constexpr double kTowMinFactor = 0.0001;     // 0x5a7550
constexpr double kTowRigidDt = 0.5;          // 0x5a7370
constexpr float kTowHoldY = -70.0f;          // 0x52d026 (0xc28c0000)
constexpr float kTowHoldScale = 2.0f;        // 0x5a7e64: z = (r_target + r_own) · 2
struct TowResult { Vec3 pos; bool release = false; };
TowResult tow_step(const Vec3& proposed, const Vec3& target, const TractorFrame& fr, double factor, const std::function<double()>& pull,
                   const std::array<float, 3>& hold, double dt, bool rigid, Vec3& local);
// Length of the port's direction point (bank start + direction · length, blindlyshoot): only the direction counts there, the value has no effect.
// The aim mode of the player no longer uses it (aim_mode_dir, 0x501920/0x501ed0). What is left: the port's straight-ahead aim point for shots
// without a target outside the player path (AI), there only for bank choice and direction.
constexpr double kPhaserRange = 25000.0;
// Target choice of the AI rule RShootAtEnemies (step 0x4ffa30 → 0x4ff6c0): an opponent is only considered if the
// squared distance (double from the float positions, 0x4ff8b5…0x4ff8cf) is ≤ 64 000 000 (0x4ff8da fcomp 0x5a7ae0, so 8000).
constexpr double kAiShootRangeSq = 64000000.0;   // 0x5a7ae0
bool ai_shoot_in_range(const Vec3& from, const Vec3& to);
// Distance measure 0x5029e0 (kind 0x20, ship–ship): float(|a − b|² − (ra + rb)²), negative → 0. The radii are the root nodes +0x30
// (= ship+0x3b0, copied at 0x51337f/0x515351).
float surface_gap_sq(const Vec3& a, const Vec3& b, double ra, double rb);
// Distance stage 0x502d70 (through 0x5103f0): 1 to 9, thresholds 5000², 6000², 8000², 10000², 15000², 20000², 50000², 100000²
// (value larger than the threshold → next stage). RShootAtEnemies (0x4ff7db/0x4ff827): phasers only up to stage 3, torpedoes up to 2.
int range_stage(float gap_sq);

// ---- Target acquisition of the player (target ship+0x438: kind, +4 grade, +8 Q, +0xc pointer) -----------------------------------------
// Grade 0x51e270: ftol((1 − effectiveness Sensors) · 3 + stage), stage = range_stage(Q) through 0x510410 (ship flag 0x20, object
// 0x80, both distance² − (r1 + r2)²). (1 − effectiveness) as float (0x51e2ff), · 3.0f (0x5a7db8); without a Sensors resource
// (ship+0x34c = 0, 0x51e305) the part is 0. Smaller = better (1 … 9 + 3).
int target_quality(bool has_sensors, double sensor_eff, int stage);
// Frame colour 0x522d3f (RGB555 of colour table 0): red alert (+0x1cc & 0x20000): grade ≤ 3 red (15,0,0) [0x62f2d0], 4 green (0,15,0)
// [0x62b8b0], otherwise blue (0,0,15) [0x62b6df]; grade ≤ 2 additionally centre marks (0x522d64). Without red always blue, grade counts as 9.
struct TargetFrameStyle { int r5 = 0, g5 = 0, b5 = 15; bool ticks = false; int quality = 9; };
TargetFrameStyle target_frame_style(bool red_alert, int quality);
struct FrameRect { int x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
// Rectangle 0x522cf1: screen bounds of the target (ship +0x2a0 min x, +0x2a4 max x, +0x2a8 min y, +0x2ac max y; already ±1, 0x586150)
// enlarged by 2. Empty bounds (max < min) → screen point of the centre (`centre`, empty = outside, 0x582cd0) for both corners.
// No frame if x1 < 0, x0 ≥ width, y1 < 0 or y0 ≥ height (0x522d09–0x522d37).
std::optional<FrameRect> target_frame_rect(int xmin, int xmax, int ymin, int ymax, std::optional<std::array<int, 2>> centre, int w, int h);
// Axis-parallel stroke, both ends included, as the original passes it to the line routine 0x58a160.
struct PixelStroke { int x0, y0, x1, y1; };
// Corners 0x522fd0 (length 10): per corner horizontally min(10, x1 − x0), vertically min(10, y1 − y0), clamped to the screen edge. Quirks of the
// original remain: bottom left horizontally lacks the check x0 < −a (0x52318e), bottom right vertically checks y1 against height + a instead of + b (0x5234ae).
std::vector<PixelStroke> target_corner_strokes(const FrameRect& r, int len, int w, int h);
// Centre marks 0x523580 (length 5): a = min(x1 − x0, 5), b = min(y1 − y0, 5); rectangle enlarged by a, b (written back), then outwards
// one stroke each at the edge centre cx = x0 + (x1 − x0)/2, cy = y0 + (y1 − y0)/2 (integer, towards zero).
std::vector<PixelStroke> target_mid_ticks(FrameRect& r, int len, int w, int h);
// Subsystem mark 0x523950 for a point in camera coordinates c (x right, y up, z forward; the caller computes the way through the node chain and
// the camera 0x523b30). No mark for z ≤ 0 (comparison of the float bits as int). Corners 0x523b70 from
// (x − d, y + d, z) with d = 8 (top left) and −8 (bottom right), projection 0x582e90: ftol(±f · v / z · 65536) + (centre << 16), >> 16.
// No mark if x1 < 0, x0 ≥ width, y1 < 0, y0 ≥ height. Narrower than 8: x0 += (x1 − x0)/2 − 4, then x1 += (x0 − x1)/2 + 4
// (integer towards zero, with the new x0), y likewise (0x523a67–0x523ad1). depth = z − 10 (size 10.0f, 0x523ad9), so that
// 0x522fd0 draws the corners (length 4) with a depth test against the scene.
struct SubtargetMark { FrameRect r; double depth = 0; };
std::optional<SubtargetMark> subtarget_mark(const std::array<double, 3>& c, double focal, int w, int h, double bias = 10.0);
// Target choice 0x4ff6c0(controller, mask): one candidate per enemy with an entry in the enemy list (0x4aa790). Mask bit 1 phaser (stage ≤ 3,
// 0x4ff7db), bit 2 torpedo (stage ≤ 2, 0x4ff827); an entry with the disable bit (+0x24 bit 1) requires ship+0x137 bit 8 (phaser, 0x4ff7ea)
// or ship+0x16b bit 8 (torpedo, 0x4ff836; no code sets it). The caller supplies bank or tube ready in the arc (0x4ff570/0x4ff120).
// At least one weapon, distance² ≤ 64e6 (0x4ff8da), then the nearest: replaced only if best distance² > d² or best = 0
// (0x4ff8ed: ±0 counts as "none yet"). Result: index (−1 = none) and the two weapon flags of the chosen one (0x4ff938).
struct ShootCandidate {
    int idx = -1;
    float gap_sq = 0;          // 0x5103f0(…, 0x20) → surface_gap_sq
    double dist_sq = 0;        // 0x470cd0: |target − own|², double from float positions
    bool disable_mark = false; // entry +0x24 bit 1
    bool phaser_ready = false; // 0x4ff570: ready bank with the target in its arc
    bool torpedo_ready = false;// 0x4ff120: stock and a ready tube with the target in its arc
};
struct ShootChoice { int idx = -1; bool phaser = false; bool torpedo = false; };
ShootChoice pick_shoot_target(const std::vector<ShootCandidate>& cands, uint32_t mask, bool disable_mode, bool torpedo_disable_bit = false);

Facing hit_facing(const Mat3& target_rot, const Vec3& target_pos, const Vec3& from);
// 0x52a0f0 (0x52a10d–0x52a17b): banks whose part pointer points to one of the objects lose it (Bank::destroyed)
void clear_bank_parts(CombatState& c, const std::vector<int>& objects);
CombatState initial_combat(const data::ShipDef& def, const formats::Lwo& model);
// world position of the bank
Vec3 bank_world_start(const FlightState& f, const Bank& b);

// Port addition (not in the original, off by default): phaser points around the ship from a third party model, each with its own firing arc.
// Axes as in ship space (x right, y up, z forward), position in units of the third party model with the box lo–hi. Angles in degrees around the
// viewing direction: yaw > 0 to the left (about up), pitch > 0 towards up.
struct PhaserMount {
    Vec3 pos{}, fwd{0, 0, 1}, up{0, 1, 0};
    double yaw0 = 0, yaw1 = 0, pitch0 = 0, pitch1 = 0;
    bool operator==(const PhaserMount&) const = default;
};
struct MountSet {
    std::vector<PhaserMount> mounts;
    Vec3 lo{}, hi{};
    bool operator==(const MountSet&) const = default;
};
bool mount_covers(const PhaserMount& m, const Vec3& dir);   // dir normalised, in ship space
// point for the direction dir: at most limit degrees from the longitudinal axis (front or rear), target in its firing arc, the most central. Equally good
// points (pairs) take turns with turn. −1 = none
int pick_mount(const MountSet& s, const Vec3& dir, double limit, bool fore, unsigned turn);
Vec3 bank_world_dir(const FlightState& f, const Bank& b);
// Choice as in FUN_004f1b60/1e20: among the ready banks (front or rear) with the target in their arc the nearest one; -1 = none.
// online[i] = false: bank resource off; the original checks this inside the loop (0x4f1c19 → 0x4fd9e0, 0x4f1ed6 → 0x4fdac0), so a
// switched off bank drops out and the next one gets its turn. Empty = all switched on.
int pick_bank(const std::vector<Bank>& banks, const FlightState& f, const Vec3& aim, double now_ms, bool fore,
              const std::vector<bool>& online = {});
// 0x501740/0x5017c0: first bank or first tube of the mask (front/rear) whose utility function (gate 0x51c270) releases it
int first_ready_bank(const std::vector<Bank>& banks, double now_ms, bool fore, const std::vector<bool>& online);
// Subtarget path of RTailGunner (0x5014d0 → 0x5012f0 per bank → 0x501090 per subtarget point): among the banks with the same filters as
// pick_bank (side 0x4f0560/0x4f07b0, readiness 0x4fdac0/0x4fd9e0) and the points in the arc (0x4fee10/0x4ff270: d̂ · bank direction
// > cos arc, strictly) the largest dot product wins, not the shortest distance; tie → found first
// (0x501150 or 0x5013e8, both strictly greater). bank/point = −1: nothing found.
struct BankAim { int bank = -1, point = -1; };
BankAim pick_bank_centered(const std::vector<Bank>& banks, const FlightState& f, const std::vector<Vec3>& points, double now_ms,
                           bool fore, const std::vector<bool>& online = {});

// 0x4f39b0 (phaser branch): lead of the AI. Target after its frame (+0x48 P, +0xa8 M, +0x60 v in ship space, +0x90 a, +0x78 ω;
// 0x4f0bb0) step by step, dt = 0x4a9b60 (s). offset = Mᵀ(aim − P), R = rotation_from_vector(ω·dt) once.
// Start: dir = (aim − bank)/|…|, best = |aim − bank|, best_iter = 1000, t = dt; dt ≥ 64 → no loop.
// Per step: counter++; t > dt or own_first (0x4f3940: shooter before target): M = M·R, v += a·dt, v per axis to ±|vmax| (0x4c31b0 of the target).
// Always P += M·(v·dt), aim = P + M·offset. range = speed·t (speed = +0x13c = PrimaryVelocity·20).
// L = |aim − bank|; reach > L or L − reach < best → take over dir, best, best_iter; reach > L → end; otherwise t += dt while t < 64.
// 0x47abe0: ran2 (L'Ecuyer with Bays-Durham shuffle, Numerical Recipes). State [0x5ca310] idum (start −1), [0x5ca314] idum2
// (start 123456789), [0x5ca318] iy (start 0), table [0x603138] (32 values). Argument (ECX): 0 → stored idum; if that is ≤ 0
// or the argument < 0, reshuffle with idum = max(−idum, 1); argument > 0 → idum = argument without reshuffling. Result
// min(iy · 1/2147483563 [0x5a6718], 1 − ε [0x5a6720]).
struct Ran2 {
    int32_t idum = -1, idum2 = 123456789, iy = 0;
    std::array<int32_t, 32> iv{};
    double next(int32_t seed = 0);
};
// 0x47ff80 (once at program start, 0x444b72 → 0x444cc0 → 0x526ff0 → 0x527027, flag [0x5cdcfc]):
// ran2(−([0x5c3e64] & 0x40000000)), result discarded (0x47ffa7 fstp). [0x5c3e64] counts frames from 0 (0x444f8c/0x445277)
void ran2_startup(Ran2& rng, int32_t frame_counter);
// 0x4f57e0: scatter, per axis x, y, z: d −= random · 2p (2.0 [0x5a79f8]), d += p; then normalised (0x478280)
void scatter(Vec3& dir, double p, Ran2& rng);
// 0x4f5281: accuracy acc (0x4f5760) < 1.0 ([0x5a7a08]) → scatter with p = (1 − acc) · 0.05 ([0x5a7a60])
void ai_scatter(Vec3& dir, double accuracy, Ran2& rng);

struct Lead {
    Vec3 dir{0, 0, 1};
    int iter = 1000;   // step of the best hit point (photons: run time best_iter·dt·1000 ms)
    double t = 0;      // time of the best hit point ([ebp-0x104], initially 0, 0x4f432e/0x4f4b7a), for the line of sight
    double reach = 0;  // range of the last step (0x4f7020: radius output [ebp+0xc], initially 0 at 0x4f7d36)
    Vec3 point{0, 0, 0};   // world position at the best hit point ([ebp-0x110], return 0x4f6ff0)
};
Lead phaser_lead(const Vec3& bank, const Vec3& aim, Vec3 pos, Mat3 rot, Vec3 vel, const Vec3& acc, const Vec3& ang, double vmax, double dt,
                 bool own_first, double speed);

// Aim mode of the player 0x501920 (phaser) / 0x501ed0 (photon): radius r from 0x4f7020 (no target 7000 [0x40bb5800] at 0x4f708d,
// ship target: range of the last step of the lead loop onto the target position, Lead::reach). Intersect the sphere around the own position pos
// (node +0xbc) with the ray pos + F·u (0x47d2d0): w = bank − pos, t = w·F, d = √(|w|² − t²); s = √(r² − d²) if
// r > d (0x502120), otherwise 0; point = pos + F·(s + t). Direction = normalised(point − bank) (0x478280); dot product with the
// bank direction < cos(arc) (+0x38) → rotate_toward(bank direction, direction, arc) (0x479fe0).
Vec3 aim_mode_dir(const Vec3& bank, const Vec3& bank_dir, double arc, const Vec3& pos, const Vec3& fwd, double r);

// 0x4f2b00: grade of a torpedo direction d. X1 = bank + d·range, X0 = previous bank + d·previous range; X1 = X0 → 1.0,
// otherwise 1 / (1 + distance of the target from the line X0→X1) (perpendicular through 0x479110). Larger is better.
double torpedo_score(const Vec3& target, const Vec3& bank, const Vec3& prev_bank, double reach, double prev_reach, const Vec3& d);
// 0x4f2f80: refinement of the torpedo lead. u = bank − previous bank, w = target − previous bank, v = u·previous range
// + w·(range − previous range), q = |w × u| / |v| (v = 0 → 0). |q| ≥ 1 → out = 0, false. Otherwise α = asin(q) (0x47ab90),
// axis = û × (w ⟂ û), v̂ rotated by +α and −α (0x47a1e0); the candidate with the higher grade (tie: −α) → out, true.
bool torpedo_refine(const Vec3& target, const Vec3& bank, const Vec3& prev_bank, double reach, double prev_reach, Vec3& out);
// 0x4f39b0 with the torpedo flag (argument +0x24 = 1, from 0x4f25c0): like phaser_lead, but without rotation/speed change of the target
// (0x4f459b); from t > dt on the bank moves by shooter_vel · dt (node +0x68 · +0xb0, 0x4f0040), the speed s starts at
// 0.25 · speed_max ([0x5a7a50], +0x16c), s = min(s + accel · dt, speed_max) (+0x170), range += s · dt (0x4f4854–0x4f4908).
// Then the refinement 0x4f2f80 with the values of the best step; on success it replaces dir (0x4f4d5e–0x4f4e05).
Lead torpedo_lead(const Vec3& bank, const Vec3& aim, Vec3 pos, const Mat3& rot, const Vec3& vel, double dt, bool own_first,
                  const Vec3& shooter_vel, double speed_max, double accel);
// 0x4f5850 (shot at an object, from 0x4f2210/0x4f2480): target = object node (0x46a0a0): pos +0xbc, rot +0x68, vel +0xb0,
// center +0x38 (float). Aim point = pos + rot·center; per step t = dt, 2dt, … < 64 pos += rot·vel (without dt, as in the original).
// From t > dt on: photon like torpedo_lead (bank += shooter_vel·dt, s from 0.25·speed_max, range += s·dt), phaser range =
// speed·t (+0x13c). No own_first, no condition L > 0. Best step if range > L or L − range < the best value
// so far; iter = counter − 1 (initially 1000). Photon: refinement 0x4f2f80 with the best aim point but the banks and
// ranges of the last step (0x4f6859–0x4f6886).
Lead object_lead(const Vec3& bank, Vec3 pos, const Mat3& rot, const Vec3& vel, const Vec3& center, double dt, bool photon,
                 const Vec3& shooter_vel, double speed, double speed_max, double accel);

// 0x47cb80: distance of point x from the segment a→b (direction dir, length len): foot point before a → |x − a|,
// behind len → |x − b|, otherwise |(x − a) × dir|
double segment_point_distance(const Vec3& a, const Vec3& b, const Vec3& dir, double len, const Vec3& x);

// 0x52e041–0x52e076 (creating a torpedo 0x52ddc0): lifetime +0x9c = ship+0x17c; without homing (+0x78 = 0, set only by 0x488470)
// and 0 < tube+0x18 < ship+0x17c → tube+0x18 + 100 ms. tube+0x18 = ftol(best_iter · dt · 1000) (0x4f52e1–0x4f52f9, 0x525fa3).
int torpedo_life_ms(int life_ms, int lead_ms, bool guided);
int torpedo_lead_ms(int best_iter, double dt);   // 0x4f52ea: fild best_iter, · dt, · [0x5a7a68] = 1000, ftol 0x596b58

// 0x4fb1d0: does another ship block the phaser shot? bank = bank point, dir = lead direction before the scatter,
// speed = shooter +0x13c (float), t = best time of the lead, other_pos = node +0xbc, other_radius = +0x3b0,
// path = path prediction of the other (controller +0x138, count +0x144), own_first = 0x4f3940(shooter, other).
bool phaser_path_blocked(const Vec3& bank, const Vec3& dir, float speed, double dt, double t, const Vec3& other_pos, float other_radius,
                         const Vec3* path, int path_count, bool own_first);
// 0x4fb7b0: does another ship block the torpedo shot? Like 0x4fb1d0, but threshold radius · 1.2 ([0x5a7a20]), start at
// index own_first ? 1 : 0 (twice cmp/sbb/neg, 0x4fbdde), and the torpedo accelerates: velocity V = world velocity of the shooter
// (0x4715e0) + dir · 0.25 · vmax ([0x5a7a50]); per step speed' = speed ≥ vmax ? speed : min(speed + accel, vmax),
// V += dir · (speed' − speed), position += V – both without dt, as in the original; distance to the segment old…new (0x47d1b0).
// vmax = shooter +0x16c, accel = +0x170 (both float), bank = tube without movement ([ebp-0x2ac]), t = [ebp-0x104].
bool torpedo_path_blocked(const Vec3& bank, const Vec3& dir, const Vec3& shooter_vel, float speed_max, float accel, double dt, double t,
                          const Vec3& other_pos, float other_radius, const Vec3* path, int path_count, bool own_first);

// Reload time of a bank in ms: `Recharge: <weapon>: ms` sets +0x90 of the weapon (0x5187b0, the last line applies), the banks
// inherit it (0x517cce/0x517e3d); without a line 0 = no lock. The bank stays locked until the elapsed time is
// ≥ +0x90 / ship+0x114 (0x51bd25; ship+0x114 initially 1.0, 0x51073f). rate ≤ 0 → never done (0x51bd19), here −1.
double weapon_reload_ms(const data::ShipDef& def, bool secondary, double rate = 1.0);

// Target change "next" 0x528830 (dir > 0) / "previous" 0x5289a0 (dir < 0). Per entry: ship (kind 1) or object (kind 2)
// and whether it is selectable. Ship selectable (0x5288c0/0x528a30): not "external camera", not the player, in the shown sector
// (0x5370c0), flags +0x1cc & 0x12400005 = 0 (dead, cloaked, hidden, dying, not scannable). Object selectable (0x528930/0x528aa0
// plus 0x528862): kind ≠ 0/5, in the sector, +0x4c & 0xc = 0 and named subtargets (+0x78 ≠ 0).
// Flow: the starting point is the target only if it is a ship, otherwise the head of the list; the next selectable ship after it;
// otherwise the first selectable object; otherwise again from the head of the list the first ship; otherwise no target (−1).
struct TargetSlot { bool ship = true; bool eligible = false; };
int cycle_target_pick(const std::vector<TargetSlot>& slots, int current, int dir);
// Target change of the stations (science/helm NEXT/PREV, 0x528b10 / 0x528c00): if an object is the target, first the next object
// from the current one (0x528930, backwards 0x528aa0), otherwise the first ship, otherwise the first object; otherwise the next ship from the
// current one or from the start (0x5288c0/0x528a30), otherwise the first object, otherwise the first ship; −1 = clear the target (0x528d00(…, 0)).
int station_target_pick(const std::vector<TargetSlot>& slots, int current, int dir);

// Nearest enemy 0x528720 (action 119; chosen anew in 0x51e270 and on deletion 0x526d50/0x526ef0): always measured from the
// player ship ([0x603ab8], node +0xbc…+0xc4), no matter for which ship is chosen. Selectable: not the player, not
// the external camera [0x61a9f8], in the shown sector (0x5370c0), flags & 0x12600005 = 0 (as for the target change, plus friendly
// 0x200000). Best distance² initially 2^46 ([esp] = 0x56800000), only strictly smaller takes over (fcom, C0); −1 = no target (0x52881c).
struct EnemySlot { bool eligible = false; Vec3 pos{0, 0, 0}; };
int nearest_enemy_pick(const std::vector<EnemySlot>& slots, const Vec3& player_pos);

} // namespace sfa::game
