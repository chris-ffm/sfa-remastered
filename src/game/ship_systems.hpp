#pragma once
// Ship systems (Ship.c): effectiveness of a resource, repair tick, alert level locks and the time distribution of
// damage control ("DC"). All pure calculation functions without engine state.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "game/power.hpp"

namespace sfa::game {

// ---- Effectiveness (FUN_00510930) -------------------------------------------------------------------------------------
// e <= 1: e; above (sqrt(1600 e − 1500) + 190) · 0.005 (constants −4, 94, −400, 36100, 190, 0.005 at 0x5a7d70…0x5a7d98), continuous 1.0 at e = 1.
double efficiency_curve(double e);
// health · delivered power / demand; demand 0: only "online" · health. delivered: sum of the active connections (0x5109d0).
double resource_efficiency(double health, double need, double delivered, bool online);

// ---- Repair (0x51d150, 0x51d500, 0x51d200) -------------------------------------------------------------------------
constexpr double kRepairStep = 0.01;          // health per period (constant 0x3c23d70a)
constexpr double kShieldParentStep = 4e-6;    // shields (0x51d500): parent resource + repair time · 4e-6 per period (0x5a7e08)
constexpr double kRepairMinMs = 500.0;        // lower limit of the repair time (0x43fa0000 on loading and in the DC slider)
constexpr double kRepairMaxFactor = 3.0;      // upper limit of the DC slider: 3 · target value (0x5a604c)
constexpr double kRepairTickMs = 500.0;       // event list tick of the ship (timer 500 ms, 0x51baf0)

// period in ms = repair time / repair rate of the ship (ship+0x110); without a rate no repair (returns < 0).
double repair_period_ms(double repair_ms, double rate);
// One repair step if the period since `last_ms` has passed (0x51d150): sets last_ms = now and raises health by kRepairStep (≤ 1).
// Destroyed resources (flag 0x400) are not repaired. Returns: true if a step was made.
bool repair_step(double now_ms, double repair_ms, double rate, bool destroyed, double& last_ms, double& health);

// ---- Alert levels (0x510fc0, 0x52b4d0) -------------------------------------------------------------------------------
enum class Alert { Red = 0, Yellow = 1, Green = 2 };   // port counting (flags ship+0x1cc: 0x20000 / 0x40000 / 0x80000)
constexpr unsigned alert_flag(Alert a) { return a == Alert::Red ? 0x20000u : a == Alert::Yellow ? 0x40000u : 0x80000u; }
// In which alert lists (RedAlert:/YellowAlert:/GreenAlert:) is the resource?
struct AlertLists { bool red = false, yellow = false, green = false; };
// May the resource be switched on at this level? Locked if it is listed only for other levels (0x510fc0).
bool alert_allows(const AlertLists& l, Alert a);
// Effect of a level change (0x52b4d0): +1 switch on (listed at this level), −1 switch off (listed only elsewhere), 0 unchanged.
int alert_switch(const AlertLists& l, Alert a);

// ---- Damage control: time distribution (0x40df10, 0x40dda0, 0x40dbe0, 0x40dca0, 0x40e410) -------------------------------------
// Every resource has a repair time `time` ∈ [500, 3·base] (ms). The sum of the times stays the same: whoever pulls the slider up
// (shorter time = higher priority) takes time away from the other unlocked resources.
struct DcSlot {
    double time = 5000, base = 5000;
    bool locked = false;       // lock array 0x61b230[i]: does not take part in the balancing
    bool destroyed = false;    // flag 0x400: 0x40df10 sets with position 0
    double child_time = -1;    // set by dc_set_position: time that the subresources (without flag 0x20) take over (0x40e0d9), otherwise −1
};
double dc_max_time(const DcSlot& s);                           // 3 · base
double dc_position(const DcSlot& s);                           // 0..1; 1 = shortest time (0x40db80); destroyed: 0
double dc_time_at(const DcSlot& s, double position);           // 500 + (3 base − 500) (1 − p)
// Reachable range of the slider position, given the leeway of the other unlocked resources (0x40dca0 = min, 0x40dbe0 = max).
double dc_min_position(const std::vector<DcSlot>& v, size_t i);
double dc_max_position(const std::vector<DcSlot>& v, size_t i);
// 0x40df10: set the resource to `position`. v = DC list, i = index in it; if `ext` is set, the target is this subresource
// outside the list (i is ignored). Locked (only in the list): nothing. Destroyed: position 0. target = dc_time_at;
// equal to the time: nothing. Otherwise d = time − target to 0x40dff0: n = unlocked list entries − 1 (the target counted, even if it
// is not in the list); n = 0 or |d| ≥ leeway of the others (0x40e1e0) → the target stays. Otherwise every other unlocked
// entry gets d/n (0x40e140, limited to [500, 3·base]; if limited it reports d/n back, otherwise 0), its subresources take over
// its time (child_time), and the target becomes target − sum of the reports. Finally 0x40dda0: target minus actual sum of the list
// to the first entry with the smallest (rest > 0) or largest time among the unlocked ones. Returns: false if nothing ran.
bool dc_set_position(std::vector<DcSlot>& v, size_t i, double position, DcSlot* ext = nullptr);
// Unlock all and reset to the target value (0x40e410).
void dc_reset(std::vector<DcSlot>& v);
double dc_total(const std::vector<DcSlot>& v);                 // sum of the times (stays constant when shifting)

// ---- Sensor detection (0x502c40) ----------------------------------------------------
// level 1 (everything visible) … 9 (out of range); 10 = sensors off/effectiveness 0, 11 = sensors missing/disturbed. q = Q / eff², Q = distance² − (r1 + r2)² (≥ 0).
int detection_level(bool has_sensors, bool online, double eff, double q_dist2);
// heading of the science station (0x5036e0) from the orientation matrix node+0x68 (row by row): "%03d-mark-%d" (0x5cd190)
std::string science_course(const std::array<double, 9>& rot);
// mass "%du" = int(r³ · 0.0751665) (0x5a7c60) and diameter int(r · 2) (0x5a7c64) from the ship radius ship+0x3b0
inline int science_mass(double r) { return int(r * r * r * double(0.07516651f)); }   // float [0x5a7c60] = 0x3d99f0e6 (0x50300a–0x503022)
inline int science_diameter(double r) { return int(r * 2.0); }

// Celestial bodies in science (data block 0x503ad0, row order 0x5039c0): mass, diameter, then three rows in the buffers
// 0x603360 (type), 0x603388 (composition or spectral class), 0x603338 (atmosphere or temperature). A row is "%s: %s"
// (0x5c348c) with value value_sdb or text; if both are empty, only "%s: " (0x5cd1a8).
struct BodyLine { int label = 0; int value_sdb = -1; std::string text; };
struct BodyScan {
    int mass = 0; std::string unit;   // "%s: %d" + unit: u (·1e-6), Ku (·1e-9), Mu (·1e-12), Gu (·1e-15), thresholds 1e12/1e15/1e18
    int diameter = 0;                 // "%s: %dk" (0x5cd188) with ftol(radius of the size class)
    BodyLine type, second, third;
};
// kind = body+0x54: 1 planet, 3 moon, 4 sun (2 asteroid needs the model radius and is missing in the port); packed = user data
// 0x46a180 (bits 0–7 class, 8–11 size class k with radius/density from 0x6068b0 + 36·k).
BodyScan body_scan(int kind, uint32_t packed);
// 0x505d00 (science, level ≤ 5): additional rows of a body. Planet/moon from the upper 16 bits of packed (record +0x2c through
// user data +0xec, 0x5351a4; decomposition 0x534af0/0x502970): tech level (SDB 97) = packed >> 24, friendly with (98) = bits 20–23,
// life forms (78) = bits 16–19; each row only for a value ≠ 0. Sun/asteroid: none; other kinds: all three "Unknown" (72).
std::vector<BodyLine> body_civ(int kind, uint32_t packed);
// 0x508dc0 (science, body kind 0x80/0x100): typewriter description in the target image. Start 0x509f30: stage [0x603428] = 0,
// time [0x6033cc]. Per tick at the earliest after 125 ms (0x7d, 0x508df3; time then = now): stage 0 fills the rows (0x503ad0) → stage 1;
// stage s = 1…5 types row s − 1 (mass, diameter, type, composition, atmosphere) one character further ([0x6033e4]),
// once it is done (strlen ≤ counter), stage + 1 and counter 0 without a character; from stage 6 on the end (0x508dd6).
struct Typewriter { int stage = 6; size_t count = 0; uint32_t last = 0; };
void typewriter_start(Typewriter& t, uint32_t now);
void typewriter_step(Typewriter& t, uint32_t now, const size_t (&len)[5]);
// visible characters of row i (0…4): finished rows completely, the running one up to the counter, later ones none
size_t typewriter_shown(const Typewriter& t, int i, size_t len);

// Resource details of the science station (level ≤ 1): handler by name (strcmpi 0x503204–0x5033f3), rows " %s" (0x5ba5a0) or
// " %s: %d%%" (0x5cd1d4, percent). lname in lower case; flags: 1 and 2 of the resource (+0x40), repairing = flag 4.
//   Phasers/Photons/Disruptors (0x504470/0x504630/0x5056a0): flag 1 missing → 79, flag 2 missing → 80, otherwise 81, 82 %, flag 4 → 83.
//   Warp/Impulse/Life Support/Comm/Sensors/Cloak/Tractor Beam/Transporter (0x5047f0 …): likewise with 420/419. Shields (0x505170): 86/87, 88 %.
//   Hull (0x505330): flag 1 missing → 89, otherwise 90 %, flag 4 → 83. Otherwise (0x505be0): flag 1 missing → 79, otherwise 88 %, flag 4 → 83.
struct ScienceLine { int sdb; bool percent; };
std::vector<ScienceLine> science_detail(const std::string& lname, unsigned flags, bool repairing);
// Value of the percent row: system value 0x50b900 of the resource (all handlers except impulse and hull). Impulse (0x5049e2–0x504a18, 0x504b74):
// health +0x3c, exactly 1 for demand +0x34 = 0. Hull (0x505330): mean of 0x50b900 over the subresources with DeathCondition
// (+0x40 & 0x200), sum as float; none such → 0x50b900 of the resource itself.
double science_percent_value(const PowerNet& n, int r, const std::string& lname);

// Probe choice of science: 0x52b260 (next) or 0x52b2f0 over the probe list. cur < 0: first or last; otherwise the following or
// preceding one, cyclically; cur not in the list or the list empty → −1.
int probe_step(const std::vector<int>& list, int cur, bool next);

}  // namespace sfa::game
