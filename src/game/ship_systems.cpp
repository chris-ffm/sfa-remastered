#include "game/ship_systems.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sfa::game {

double efficiency_curve(double e) {
    if (e <= 1.0) return e;
    return (std::sqrt(1600.0 * e - 1500.0) + 190.0) * 0.005;   // ((−4 e + 94) · −400 + 36100 = 1600 e − 1500)
}

double resource_efficiency(double health, double need, double delivered, bool online) {
    if (need == 0) return online ? health : 0.0;
    return efficiency_curve(health / need * delivered);
}

double repair_period_ms(double repair_ms, double rate) {
    if (!(rate > 0)) return -1;
    return repair_ms / rate;
}

bool repair_step(double now_ms, double repair_ms, double rate, bool destroyed, double& last_ms, double& health) {
    const double period = repair_period_ms(repair_ms, rate);
    if (period < 0) return false;
    if (now_ms - last_ms < period) return false;
    last_ms = now_ms;
    if (destroyed) return false;
    health = std::min(1.0, health + kRepairStep);
    return true;
}

bool alert_allows(const AlertLists& l, Alert a) {
    const bool any_other = a == Alert::Red ? (l.yellow || l.green) : a == Alert::Yellow ? (l.red || l.green) : (l.red || l.yellow);
    const bool mine = a == Alert::Red ? l.red : a == Alert::Yellow ? l.yellow : l.green;
    return mine || !any_other;
}

int alert_switch(const AlertLists& l, Alert a) {
    const bool mine = a == Alert::Red ? l.red : a == Alert::Yellow ? l.yellow : l.green;
    if (mine) return 1;
    return (l.red || l.yellow || l.green) ? -1 : 0;
}

double dc_max_time(const DcSlot& s) { return kRepairMaxFactor * s.base; }

static double span(const DcSlot& s) { return std::max(1.0, dc_max_time(s) - kRepairMinMs); }

double dc_position(const DcSlot& s) {
    if (s.destroyed) return 0.0;
    return std::clamp(1.0 - (s.time - kRepairMinMs) / span(s), 0.0, 1.0);
}

double dc_time_at(const DcSlot& s, double position) {
    return span(s) * (1.0 - std::clamp(position, 0.0, 1.0)) + kRepairMinMs;
}

double dc_min_position(const std::vector<DcSlot>& v, size_t i) {
    double room = 0;   // how much time the others can give up at most
    for (size_t k = 0; k < v.size(); ++k) if (k != i && !v[k].locked) room += v[k].time - kRepairMinMs;
    return std::clamp(1.0 - ((v[i].time + room) - kRepairMinMs) / span(v[i]), 0.0, 1.0);
}

double dc_max_position(const std::vector<DcSlot>& v, size_t i) {
    double room = 0;   // how much time the others can take up at most
    for (size_t k = 0; k < v.size(); ++k) if (k != i && !v[k].locked) room += dc_max_time(v[k]) - v[k].time;
    return std::clamp(1.0 - ((v[i].time - room) - kRepairMinMs) / span(v[i]), 0.0, 1.0);
}

double dc_total(const std::vector<DcSlot>& v) {
    double t = 0;
    for (const auto& s : v) t += s.time;
    return t;
}

bool dc_set_position(std::vector<DcSlot>& v, size_t i, double position, DcSlot* ext) {
    for (auto& e : v) e.child_time = -1;
    if (!ext && i >= v.size()) return false;
    DcSlot& r = ext ? *ext : v[i];
    if (!ext && r.locked) return false;                               // 0x40df5f
    const double target = dc_time_at(r, r.destroyed ? 0.0 : position);   // 0x40df76: (3·base − 500)(1 − s) + 500
    if (target == r.time) return false;                              // 0x40dfa8
    const double d = r.time - target;
    int n = -1;                                                      // 0x40dff0
    for (const auto& e : v) if (!e.locked) ++n;
    double room = 0;                                                 // 0x40e1e0
    for (const auto& e : v) if (!e.locked && &e != &r) room += d > 0 ? dc_max_time(e) - e.time : -(e.time - kRepairMinMs);
    if (n != 0 && (d > 0 ? d < room : d > room)) {
        const double share = d / n;
        double back = 0;
        for (auto& e : v) {
            if (e.locked || &e == &r) continue;
            const double t = e.time + share;                         // 0x40e140
            if (t < kRepairMinMs) { e.time = kRepairMinMs; back += share; }
            else if (dc_max_time(e) < t) { e.time = dc_max_time(e); back += share; }
            else e.time = t;
            e.child_time = e.time;                                   // 0x40e0d9: subresources without flag 0x20
        }
        r.time = target - back;                                      // 0x40dfce
    }
    double soll = 0, ist = 0;                                        // 0x40dda0
    DcSlot *lo = nullptr, *hi = nullptr;
    for (auto& e : v) {
        soll += e.base; ist += e.time;
        if (e.locked) continue;
        if (!lo || e.time < lo->time) lo = &e;
        if (!hi || hi->time < e.time) hi = &e;
    }
    if (lo && hi) (soll - ist > 0 ? lo : hi)->time += soll - ist;
    return true;
}

void dc_reset(std::vector<DcSlot>& v) {
    for (auto& s : v) { s.locked = false; s.time = s.base; }
}

int detection_level(bool has_sensors, bool online, double eff, double q_dist2) {
    if (!has_sensors) return 11;
    if (!online || eff <= 0) return 10;
    const double q = std::max(0.0, q_dist2) / (eff * eff);
    static const double th[8] = {2.5e7, 3.6e7, 6.4e7, 1.0e8, 2.25e8, 4.0e8, 2.5e9, 1.0e10};   // levels 2…9 (thresholds from 0x502c40)
    int level = 1;
    for (double t : th) if (q > t) ++level;
    return level;
}

// 0x5036e0: bearing h = atan2(+0x88, +0x70) · 57.29578 − 90 (negative → +360, as integer ≠ 0 → 360 − h),
// inclination m = asin(+0x7c) · 57.29578 (negative as integer → +360); both truncated (0x596b58)
std::string science_course(const std::array<double, 9>& rot) {
    constexpr double deg = 57.29578;
    double h = std::atan2(rot[8], rot[2]) * deg - 90.0;
    if (h < 0) h += 360.0;
    if (int(h) != 0) h = 360.0 - h;
    double m = std::asin(std::clamp(rot[5], -1.0, 1.0)) * deg;
    if (int(m) < 0) m += 360.0;
    char b[32];
    std::snprintf(b, sizeof b, "%03d-mark-%d", int(h), int(m));
    return b;
}

namespace {
// size classes 0x6068b0 + 36·k (setup 0x5336df–0x5340e2): +0x18 radius (0x533060), +0x20 density (0x533080); k = 15 never set.
// density 11/12 = edi 0x3fc00000 (0x533f2d), 13/14 = ebp 0x3f800000 (0x534036).
constexpr float kSizeRadius[16] = {5e8f, 2e8f, 1e8f, 5e6f, 1.5e6f, 200000, 5000, 2000, 2000, 3000, 13000, 40000, 80000, 125000, 250000, 0};
constexpr float kSizeDensity[16] = {100, 75, 60, 50, 40, 1000, 1000, 2, 2, 3, 5, 1.5f, 1.5f, 1, 1, 0};
// SDB indices of the text tables, filled in 0x506130
constexpr int kStarType[7] = {111, 112, 113, 114, 115, 116, 117};               // 0x5ccf58
constexpr int kPlanetType[8] = {118, 118, 119, 120, 121, 122, 123, 124};        // 0x5ccf78
constexpr int kGasComp[18] = {125, 125, 126, 126, 128, 126, 126, 126, 126, 127, 128, 126, 126, 128, 126, 126, 126, 126};   // 0x5ccf98
constexpr int kGasAtmo[18] = {129, 130, 130, 130, 131, 130, 130, 130, 130, 132, 130, 130, 130, 133, 130, 130, 130, 130};   // 0x5ccfe0
constexpr int kRockComp[18] = {135, 134, 137, 134, 134, 135, 136, 135, 138, 134, 134, 135, 134, 134, 135, 135, 134, 135};  // 0x5cd028
constexpr int kRockAtmo[18] = {139, 142, 140, 144, 142, 141, 142, 141, 144, 141, 141, 141, 144, 142, 139, 141, 144, 141};  // 0x5cd070
constexpr const char* kSpectral[7] = {"O", "B", "A", "K", "M", "F", "G"};       // 0x5cd0b8
constexpr int kStarTemp[8] = {40000, 20000, 12000, 4500, 3500, 7000, 5500, 30000};   // 0x5cd0d8
// _ftol (0x596b58): truncate to 64 bit, eax is what is needed
int ftol32(double v) { return int(int32_t(uint32_t(uint64_t(int64_t(v))))); }
}  // namespace

BodyScan body_scan(int kind, uint32_t packed) {
    BodyScan o;
    const int k = int((packed >> 8) & 0xf);
    const float r = kSizeRadius[k];
    // m = (r · 0.5)³ · ρ · 4.18879 (0x503bbc–0x503bdc; order of calculation a, a², ·ρ, ·a, ·4π/3), stored as float
    const double a = double(r) * 0.5;
    const float m = float(a * a * double(kSizeDensity[k]) * a * double(4.18879032135f));
    if (m < 1e12f) { o.mass = ftol32(double(m) * double(1e-6f)); o.unit = "u"; }
    else if (m < 1e15f) { o.mass = ftol32(double(m) * double(1e-9f)); o.unit = "Ku"; }       // 0x58635fa9
    else if (m < 1e18f) { o.mass = ftol32(double(m) * double(1e-12f)); o.unit = "Mu"; }      // 0x5d5e0b6b
    else { o.mass = ftol32(double(m) * double(1e-15f)); o.unit = "Gu"; }
    o.diameter = ftol32(double(r));
    o.type.label = 91; o.second.label = kind == 4 ? 95 : 92; o.third.label = kind == 4 ? 96 : 94;
    if (kind == 1 || kind == 3) {
        const int c = int(packed & 0xff) - 8;          // 0x503b05–0x503b0e
        int s = k;
        if (kind == 1 && s == 7) s = 0;                 // planet: size class 7 falls through (0x503ce8)
        const int base = kind == 1 ? 8 : 7;             // ecx (0x503cef / 0x503ccf)
        if (c < 0 || c >= 18 || s < 7 || s > 14) return o;   // fallback 0x50437d: only captions
        o.type.value_sdb = kPlanetType[s - base];
        o.second.value_sdb = s <= 10 ? kRockComp[c] : kGasComp[c];   // jump table 0x50444c
        o.third.value_sdb = s <= 10 ? kRockAtmo[c] : kGasAtmo[c];
    } else if (kind == 4) {
        const int c = int(packed & 0xff);
        if (k <= 6) o.type.value_sdb = kStarType[k];
        if (c < 7) { o.second.text = kSpectral[c]; o.third.text = std::to_string(kStarTemp[c]) + "K"; }
        else if (c == 7) { o.second.value_sdb = 144; o.third.text = std::to_string(kStarTemp[7]) + "K"; }
    }
    return o;
}

std::vector<BodyLine> body_civ(int kind, uint32_t packed) {
    if (kind == 2 || kind == 4) return {};   // jump table 0x5060b8
    if (kind != 1 && kind != 3) return {{97, 72, {}}, {98, 72, {}}, {78, 72, {}}};
    // text tables from 0x506130 (0x506980 returns the index): value ≥ limit → entry 0 (0x5060d0/0x5060f0/0x506110)
    static constexpr int kTech[5] = {144, 149, 150, 151, 152}, kLife[5] = {144, 145, 146, 147, 148};
    static constexpr int kAlly[9] = {144, 153, 154, 155, 156, 157, 158, 159, 160};
    const int civ = int32_t(packed) >> 16, tech = civ >> 8, ally = (civ & 0xf0) >> 4, life = civ & 0xf;
    std::vector<BodyLine> out;
    // negative tech value: signed comparison (jl 0x5060f5) reads before the table; occurs in no .SYS (open)
    if (tech != 0) out.push_back({97, tech < 0 ? -1 : kTech[tech < 5 ? tech : 0], {}});
    if (ally != 0) out.push_back({98, kAlly[ally < 9 ? ally : 0], {}});
    if (life != 0) out.push_back({78, kLife[life < 5 ? life : 0], {}});
    return out;
}

void typewriter_start(Typewriter& t, uint32_t now) { t.stage = 0; t.last = now; }   // 0x509fa4/0x509fb4; the counter stays (0x509f30 does not set it)

void typewriter_step(Typewriter& t, uint32_t now, const size_t (&len)[5]) {
    if (t.stage > 5 || now - t.last < 125) return;
    t.last = now;
    if (t.stage == 0) { t.stage = 1; t.count = 0; return; }                    // 0x508e78/0x508f8f
    if (len[t.stage - 1] > t.count) ++t.count;                                 // 0x508f80
    else { ++t.stage; t.count = 0; }                                           // 0x508f88
}

size_t typewriter_shown(const Typewriter& t, int i, size_t len) {
    if (i < t.stage - 1) return len;
    return i == t.stage - 1 ? std::min(t.count, len) : 0;
}

std::vector<ScienceLine> science_detail(const std::string& n, unsigned flags, bool repairing) {
    const bool phaser = n == "phasers" || n == "photons" || n == "disruptors";
    const bool warp = n == "warp" || n == "impulse" || n == "life support" || n == "comm" || n == "sensors" || n == "cloak" || n == "tractor beam"
                   || n == "transporter";
    std::vector<ScienceLine> out;
    if (phaser || warp || n == "shields") {
        if (!(flags & 1)) return {{79, false}};
        if (!(flags & 2)) return {{phaser ? 80 : warp ? 420 : 86, false}};
        out = {{phaser ? 81 : warp ? 419 : 87, false}, {n == "shields" ? 88 : 82, true}};
    } else {
        if (!(flags & 1)) return {{n == "hull" ? 89 : 79, false}};
        out = {{n == "hull" ? 90 : 88, true}};
    }
    if (repairing) out.push_back({83, false});
    return out;
}

double science_percent_value(const PowerNet& n, int r, const std::string& lname) {
    const auto& x = n.res[size_t(r)];
    if (lname == "impulse") return x.need == 0 ? 1.0 : double(x.health);
    if (lname == "hull") {
        float sum = 0.f;
        int k = 0;
        for (int ch : x.children)
            if (n.res[size_t(ch)].dflags & 0x200u) { ++k; sum = float(double(sum) + power_system_value(n, ch)); }   // 0x505365: TEST DH,0x2
        if (k) return double(float(double(sum) / double(k)));
    }
    return power_system_value(n, r);
}

int probe_step(const std::vector<int>& list, int cur, bool next) {
    const int n = int(list.size());
    if (n == 0) return -1;                                   // 0x52b27d / 0x52b30d
    if (cur < 0) return next ? list.front() : list.back();   // 0x52b2cb / 0x52b35a
    const int i = int(std::find(list.begin(), list.end(), cur) - list.begin());
    if (i == n) return -1;                                   // 0x52b29b / 0x52b32b (message 0x5cf4e0)
    return next ? list[size_t((i + 1) % n)] : list[size_t((i + n - 1) % n)];   // 0x52b2b4 / 0x52b344
}

}  // namespace sfa::game
