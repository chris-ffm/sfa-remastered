#include "game/ai_learning.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace sfa::game {

namespace {
struct Reader {
    const std::string& d;
    size_t p = 0;
    bool s16(int& v) {
        if (p + 2 > d.size()) return false;
        v = int16_t(uint16_t(uint8_t(d[p]) << 8 | uint8_t(d[p + 1])));
        p += 2;
        return true;
    }
    bool f32(float& v) {
        if (p + 4 > d.size()) return false;
        const uint32_t u = uint32_t(uint8_t(d[p])) << 24 | uint32_t(uint8_t(d[p + 1])) << 16 | uint32_t(uint8_t(d[p + 2])) << 8 |
                           uint32_t(uint8_t(d[p + 3]));
        std::memcpy(&v, &u, 4);
        p += 4;
        return true;
    }
};

double clamp_weight(float v) {   // 0x477a9b ff.: unsigned bit comparison for negative, signed for positive values
    uint32_t u;
    std::memcpy(&u, &v, 4);
    if (u > 0xc47a0000u) v = -1000.f;
    if (int32_t(u) > 0x447a0000) v = 1000.f;
    return double(v);
}

bool read_list(Reader& r, std::vector<double>& out) {
    int n;
    if (!r.s16(n)) return false;
    out.clear();
    for (int i = 0; i < n; ++i) {
        float f;
        if (!r.f32(f)) return false;
        out.push_back(clamp_weight(f));
    }
    return true;
}
}

std::optional<LearnData> parse_lrn(const std::string& bytes) {
    Reader r{bytes};
    int magic;
    if (!r.s16(magic) || magic != 0x65) return std::nullopt;   // 0x5c9ca8
    LearnData d;
    int id;
    while (r.s16(id)) {
        std::vector<double> rw, hw;
        if (!read_list(r, rw) || !read_list(r, hw)) break;      // the original aborts (return 0)
        if (id < 0 || id > 255) continue;                       // "Invalid id %d in AI file": the record is not taken over
        d.reward[size_t(id)] = std::move(rw);
        d.harm[size_t(id)] = std::move(hw);
    }
    return d;
}

std::optional<std::string> lrn_key(const std::string& own_file, const std::string& enemy_file) {
    if (own_file.size() > 4) return std::nullopt;
    return own_file + enemy_file.substr(0, 5);
}

std::vector<double> lrn_weights(const LearnData* d, int id, bool harm, size_t n) {
    std::vector<double> w;
    if (d && id >= 0 && id < 256) w = (harm ? d->harm : d->reward)[size_t(id)];
    w.resize(n, 0.0);
    return w;
}

double personality_weight(double shp_value) {
    const double x = double(float(shp_value));
    if (x < 0.0) return 0.0;       // 0x474e12: only 0 > x → 0 (unordered continues)
    if (!(x <= 1.0)) return 1.0;   // 0x474e2e: 1 < x or unordered → 1
    return x;
}

double ai_plan_utility(int ai_level, double reward_est, double harm_est, double w_reward, double w_harm) {
    if (ai_level == 0) return 1.0;
    return reward_est * w_reward - harm_est * w_harm;
}

double ai_td_error(double observed, double old_est, double new_est) { return observed - old_est + new_est; }

double ai_weight_step(double w, double alpha, double error, double feature) {
    double d = alpha * error * feature;
    double lim = w * 0.2;
    if (lim <= 0.2) lim = 0.2;
    if (d > lim) d = lim;
    if (d < -lim) d = -lim;
    return w + d;
}

int ai_level_from_difficulty(uint32_t flags) {
    if (flags == 0x400) return 1;   // comparison for equality (0x46c164/0x46c16c)
    if (flags == 0x800) return 2;
    return 0;
}

std::array<double, 7> target_geometry_features(const Vec3& own, const Vec3& enemy, const Vec3& track_pos, const Mat3& track_rot) {
    // 0x478280: squared length == 0 → unchanged, otherwise divide by the length; returns the length
    auto normalize = [](Vec3& v) {
        const double q = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (q == 0.0) return 0.0;
        const double l = std::sqrt(q);
        for (double& c : v) c /= l;
        return l;
    };
    Vec3 u{own[0] - track_pos[0], own[1] - track_pos[1], own[2] - track_pos[2]};
    normalize(u);
    std::array<double, 7> f{};
    for (int k = 0; k < 3; ++k) {
        const Vec3 col{track_rot[size_t(k)], track_rot[size_t(3 + k)], track_rot[size_t(6 + k)]};   // 0x470be0(…, k)
        for (int sgn = 0; sgn < 2; ++sgn) {
            const double s = sgn ? -1.0 : 1.0;
            const double d = u[0] * (s * col[0]) + (u[1] * (s * col[1]) + u[2] * (s * col[2]));
            f[size_t((2 - k) * 2 + sgn)] = !(d >= 0.0) ? 0.0 : d;   // fcom/C0: smaller or unordered → 0
        }
    }
    Vec3 w{own[0] - enemy[0], own[1] - enemy[1], own[2] - enemy[2]};
    const double l = normalize(w);
    f[6] = l == 0.0 ? -1e30 : std::log(l);   // test ah,0x40 (equal to 0), otherwise fldln2 · log2
    return f;
}

double health_feature(bool present, float health) {
    if (!present) return 0.0;
    uint32_t bits;
    std::memcpy(&bits, &health, 4);
    if (bits > 0x80000000u) return 0.0;      // 0x488b5c: unsigned greater → negative
    if (double(health) > 1.5) return 1.5;     // [0x5a69c8], 0x3ff8000000000000
    return double(health);
}

int bank_wait(const std::vector<int>& rest) {
    int best = 1000;                          // ebx = 0x3e8
    bool found = false;                       // ebp
    for (int t : rest) {
        if (t == 0) return 0;                 // 0x4fd84d: bank ready
        if (t > 0 && (!found || t < best)) { best = t; found = true; }
    }
    return best;
}

std::array<double, 19> fnc_target_features(const FncTargetInput& in) {
    std::array<double, 19> f{};
    for (size_t k = 0; k < 10; ++k) f[k] = in.health[k];
    for (size_t k = 0; k < 7; ++k) f[10 + k] = in.geometry[k];
    f[17] = std::log(double(in.phaser_wait) * in.dt + 1.0);    // fild · dt + 1,0 ([0x5a69b8]), fldln2/fyl2x
    f[18] = std::log(double(in.torpedo_wait) * in.dt + 1.0);
    return f;
}

double fnc_target_sum(const std::vector<double>& weights, const std::array<double, 19>& f, std::vector<std::string>* log) {
    double sum = 0.0;
    for (size_t k = 0; k < 19; ++k) sum += (k < weights.size() ? weights[k] : 0.0) * f[k];
    if (weights.size() < 19 && log) log->push_back("Wrong # params for FncTarget (" + std::to_string(weights.size()) + ")");
    return sum;
}

double attack_appr_sum(const std::vector<double>& w, const std::array<double, 19>& f, const std::array<double, 4>& a, int site,
                       const std::string& target_name, std::vector<std::string>* log) {
    if (w.size() != 23) {   // 0x48905d
        if (log) log->push_back("Invalid #parameters for AttackApprFnc " + std::to_string(site));
        return 0.0;
    }
    double s = fnc_target_sum(w, f, log);
    static const char* const kNames[4] = {"shields", "phasers", "photons", "targets"};
    for (size_t k = 0; k < 4; ++k)
        if (a[k] > 1000.0 && log) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%s high (%f) on ", kNames[k], a[k]);
            log->push_back(buf + target_name);
        }
    for (size_t k = 0; k < 4; ++k) s += w[17 + k] * a[k];
    return s;
}

double attack_shield_feature(const std::vector<float>& seg_health) {
    if (seg_health.empty()) return 0.0;
    double sum = 0.0;
    for (const float h : seg_health) sum += double(h);   // fadd DWORD
    return sum / double(int(seg_health.size()));       // fild/fdivr
}

double attack_weapon_feature(int n_a, int n_b, int damage) {
    return std::log(double(n_b) * double(n_a) * 0.5 + 1.0) * double(damage);
}

double attack_subtarget_feature(const std::vector<AttackSubInput>& subs) {
    double best = 0.0, second = 0.0;
    for (const auto& t : subs) {
        double w = t.slot_weight;
        if (t.preferred) w *= 2.0;
        if (t.health > 0.0 && 1.0 > t.health) w *= (std::fabs(t.health - 0.5) * -2.0 + 1.0) * 0.2 + 1.0;
        if (best < w) { second = best; best = w; }
        else if (second < w) second = w;
    }
    return second * 0.6 + best;
}

} // namespace sfa::game
