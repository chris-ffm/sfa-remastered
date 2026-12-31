#include "game/combat.hpp"
#include "game/ai_avoid.hpp"
#include "game/ai_steer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace sfa::game {

namespace {
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
}

namespace {
std::string low(std::string s) { for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch))); return s; }

// Collects the banks "<prefix>Start n" / "<prefix>Dir n" (n from 1) from the one-point surfaces of the model
std::vector<Bank> read_banks(const formats::Lwo& m, const std::string& prefix, double arc) {
    std::vector<std::pair<bool, Vec3>> st, dr;   // set?, point
    std::vector<int> part;                       // object of the start surface (0x516b31)
    auto put = [](std::vector<std::pair<bool, Vec3>>& v, size_t n, const std::array<float, 3>& p) {
        if (v.size() < n) v.resize(n);
        v[n - 1] = {true, Vec3{p[0], p[1], p[2]}};
    };
    auto object_of = [&](size_t poly) {
        int o = -1;
        for (size_t k = 0; k < m.part_poly_base.size() && m.part_poly_base[k] <= poly; ++k) o = int(k);
        return o;
    };
    const std::string ps = low(prefix) + "start ", pd = low(prefix) + "dir ";
    for (size_t pi = 0; pi < m.polys.size(); ++pi) {
        const auto& pl = m.polys[pi];
        if (pl.verts.empty() || pl.surface < 0 || size_t(pl.surface) >= m.surface_names.size()) continue;
        const std::string nm = low(m.surface_names[size_t(pl.surface)]);
        const auto& p = m.points[pl.verts[0]];
        const bool is_start = nm.compare(0, ps.size(), ps) == 0, is_dir = nm.compare(0, pd.size(), pd) == 0;
        if (!is_start && !is_dir) continue;
        const int n = std::atoi(nm.c_str() + nm.rfind(' ') + 1);
        if (n < 1 || n > 64) continue;
        put(is_start ? st : dr, size_t(n), p);
        if (is_start) { if (part.size() < size_t(n)) part.resize(size_t(n), -1); part[size_t(n) - 1] = object_of(pi); }
    }
    std::vector<Bank> out;
    const size_t n = std::max(st.size(), dr.size());
    for (size_t i = 0; i < n; ++i) {
        Bank b;
        if (i < st.size() && st[i].first) b.start = st[i].second;
        if (i < dr.size() && dr[i].first) for (size_t k = 0; k < 3; ++k) b.dir[k] = dr[i].second[k] - b.start[k];
        const double l = std::sqrt(dot(b.dir, b.dir));
        if (l > 1e-9) for (auto& v : b.dir) v /= l; else b.dir = {0, 0, 1};
        b.arc = arc;
        b.fore = b.dir[2] >= 0;
        if (i < part.size()) b.part = part[i];
        out.push_back(b);
    }
    return out;
}
}

void clear_bank_parts(CombatState& c, const std::vector<int>& objects) {
    for (auto* v : {&c.photon_banks, &c.phaser_banks})   // 0x52a10d: first photons ship+0x164, then phasers ship+0x128
        for (auto& b : *v)
            for (const int o : objects) if (b.part >= 0 && b.part == o) b.destroyed = true;
}

CombatState initial_combat(const data::ShipDef& def, const formats::Lwo& model) {
    CombatState c;
    c.torpedoes = def.num_torpedoes;
    c.phaser_banks = read_banks(model, "Phaser", 0.52359877559829887);   // 30°
    c.photon_banks = read_banks(model, "Photon", 0.34906585039886590);   // 20°
    // 0x516f31–0x516f8b: per surface (step 0xa0) whose name starts with "TractorStart" (strncmp 12, case matters):
    // first point of its first polygon (list +0x9c); the last matching surface applies
    for (size_t sf = 0; sf < model.surface_names.size(); ++sf) {
        if (model.surface_names[sf].compare(0, 12, "TractorStart") != 0) continue;
        for (const auto& pl : model.polys)
            if (pl.surface == int(sf) && !pl.verts.empty()) {
                const auto& p = model.points[pl.verts[0]];
                c.tractor_start = {p[0], p[1], p[2]};
                break;
            }
    }
    if (c.phaser_banks.empty()) c.phaser_banks.push_back(Bank{{0, 0, 0}, {0, 0, 1}, 0.52359877559829887, true, 0, false});
    if (c.photon_banks.empty()) c.photon_banks.push_back(Bank{{0, 0, 0}, {0, 0, 1}, 0.34906585039886590, true, 0, false});
    return c;
}

namespace {
Vec3 to_world(const FlightState& f, const Vec3& v) {
    const auto& r = f.rot;
    return {r[0] * v[0] + r[1] * v[1] + r[2] * v[2], r[3] * v[0] + r[4] * v[1] + r[5] * v[2], r[6] * v[0] + r[7] * v[1] + r[8] * v[2]};
}
}

Vec3 bank_world_start(const FlightState& f, const Bank& b) {
    const Vec3 w = to_world(f, b.start);
    return {f.pos[0] + w[0], f.pos[1] + w[1], f.pos[2] + w[2]};
}
Vec3 bank_world_dir(const FlightState& f, const Bank& b) { return to_world(f, b.dir); }

bool mount_covers(const PhaserMount& m, const Vec3& dir) {
    constexpr double deg = 57.29577951308232;
    const Vec3 left{m.fwd[1] * m.up[2] - m.fwd[2] * m.up[1], m.fwd[2] * m.up[0] - m.fwd[0] * m.up[2], m.fwd[0] * m.up[1] - m.fwd[1] * m.up[0]};
    const double yaw = std::atan2(dot(dir, left), dot(dir, m.fwd)) * deg, pitch = std::asin(std::clamp(dot(dir, m.up), -1.0, 1.0)) * deg;
    constexpr double tol = 0.01;
    return yaw >= std::min(m.yaw0, m.yaw1) - tol && yaw <= std::max(m.yaw0, m.yaw1) + tol &&
           pitch >= std::min(m.pitch0, m.pitch1) - tol && pitch <= std::max(m.pitch0, m.pitch1) + tol;
}

int pick_mount(const MountSet& s, const Vec3& dir, double limit, bool fore, unsigned turn) {
    if ((fore ? dir[2] : -dir[2]) < std::cos(limit / 57.29577951308232)) return -1;
    std::vector<int> best;
    double best_dot = -2;
    for (size_t i = 0; i < s.mounts.size(); ++i) {
        if (!mount_covers(s.mounts[i], dir)) continue;
        const double d = dot(dir, s.mounts[i].fwd);
        if (d > best_dot + 1e-6) { best.clear(); best_dot = d; }
        if (d > best_dot - 1e-6) best.push_back(int(i));
    }
    return best.empty() ? -1 : best[turn % best.size()];
}

int pick_bank(const std::vector<Bank>& banks, const FlightState& f, const Vec3& aim, double now_ms, bool fore, const std::vector<bool>& online) {
    int best = -1;
    double best_d = 0;
    for (size_t i = 0; i < banks.size(); ++i) {
        const Bank& b = banks[i];
        if (b.fore != fore || now_ms < b.ready_ms || (i < online.size() && !online[i])) continue;   // +0x34 not read (0x4f1b60/0x4f1e20)
        const Vec3 s = bank_world_start(f, b), d = bank_world_dir(f, b);
        const Vec3 t{aim[0] - s[0], aim[1] - s[1], aim[2] - s[2]};
        const double dist = std::sqrt(dot(t, t));
        if (dist < 1e-9) continue;
        if (std::acos(std::clamp(dot(d, t) / dist, -1.0, 1.0)) > b.arc) continue;   // FUN_004f1b20: angle <= arc
        if (best < 0 || dist < best_d) { best = int(i); best_d = dist; }
    }
    return best;
}

int first_ready_bank(const std::vector<Bank>& banks, double now_ms, bool fore, const std::vector<bool>& online) {
    for (size_t i = 0; i < banks.size(); ++i) {
        const Bank& b = banks[i];
        if (b.fore == fore && now_ms >= b.ready_ms && (i >= online.size() || online[i])) return int(i);
    }
    return -1;
}

BankAim pick_bank_centered(const std::vector<Bank>& banks, const FlightState& f, const std::vector<Vec3>& points, double now_ms,
                           bool fore, const std::vector<bool>& online) {
    BankAim best;
    double best_dot = 0;
    for (size_t i = 0; i < banks.size(); ++i) {
        const Bank& b = banks[i];
        if (b.fore != fore || now_ms < b.ready_ms || (i < online.size() && !online[i])) continue;   // +0x34 not read (0x4f1b60/0x4f1e20)
        const Vec3 s = bank_world_start(f, b), d = bank_world_dir(f, b);
        const double cos_arc = std::cos(b.arc);   // 0x4ff345: fcos bank+0x38
        for (size_t k = 0; k < points.size(); ++k) {
            const Vec3 t{points[k][0] - s[0], points[k][1] - s[1], points[k][2] - s[2]};
            const double len = std::sqrt(dot(t, t));
            const double c = len > 0 ? dot(d, t) / len : 0.0;   // 0x478280: length 0 stays the zero vector
            if (!(c > cos_arc)) continue;                       // 0x4ff3dc: ah & 0x41 → outside
            if (best.bank < 0 || c > best_dot) { best = {int(i), int(k)}; best_dot = c; }
        }
    }
    return best;
}

bool ai_shoot_in_range(const Vec3& from, const Vec3& to) {
    const double dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    return dx * dx + dy * dy + dz * dz <= kAiShootRangeSq;   // 0x4ff8e5: continue only if ≤
}

ShootChoice pick_shoot_target(const std::vector<ShootCandidate>& cands, uint32_t mask, bool disable_mode, bool torpedo_disable_bit) {
    ShootChoice best;
    double best_d = 0.0;
    for (const ShootCandidate& c : cands) {
        const int stage = range_stage(c.gap_sq);
        const bool ph = (mask & 1) && stage <= 3 && (!c.disable_mark || disable_mode) && c.phaser_ready;
        const bool tp = (mask & 2) && stage <= 2 && (!c.disable_mark || torpedo_disable_bit) && c.torpedo_ready;
        if (!ph && !tp) continue;                         // 0x4ff87a
        if (!(c.dist_sq <= kAiShootRangeSq)) continue;    // 0x4ff8e5
        if (best_d != 0.0 && !(best_d > c.dist_sq)) continue;   // 0x4ff8f4/0x4ff901
        best = {c.idx, ph, tp};
        best_d = c.dist_sq;
    }
    return best;
}

void ran2_startup(Ran2& rng, int32_t frame_counter) { rng.next(-(frame_counter & 0x40000000)); }

double Ran2::next(int32_t seed) {
    constexpr int32_t IM1 = 2147483563, IM2 = 2147483399, IA1 = 40014, IA2 = 40692, IQ1 = 53668, IQ2 = 52774, IR1 = 12211, IR2 = 3791;
    constexpr int32_t IMM1 = IM1 - 1, NDIV = 1 + IMM1 / 32;   // 0x7fffffaa, 0x3fffffe
    int32_t x = seed != 0 ? seed : idum;
    if (x <= 0) {   // 0x47abf5: reshuffle
        x = x < -1 ? -x : 1;
        idum2 = x;
        for (int j = 39; j >= 0; --j) {
            const int32_t k = x / IQ1;
            x = IA1 * (x - k * IQ1) - k * IR1;
            if (x < 0) x += IM1;
            if (j < 32) iv[size_t(j)] = x;
        }
        iy = iv[0];
    }
    int32_t k = x / IQ1;
    x = IA1 * (x - k * IQ1) - k * IR1;
    if (x < 0) x += IM1;
    idum = x;
    k = idum2 / IQ2;
    idum2 = IA2 * (idum2 - k * IQ2) - k * IR2;
    if (idum2 < 0) idum2 += IM2;
    const size_t j = size_t(iy / NDIV);
    iy = iv[j] - idum2;
    iv[j] = idum;
    if (iy < 1) iy += IMM1;
    const double t = double(iy) * 4.656613057391769e-10;   // [0x5a6718]
    return t > 0.9999999999999999 ? 0.9999999999999999 : t;   // [0x5a6720]
}

void scatter(Vec3& dir, double p, Ran2& rng) {
    const double p2 = p * 2.0;
    for (auto& c : dir) c = c - rng.next() * p2 + p;
    const double l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l != 0.0) for (auto& c : dir) c /= l;
}

void ai_scatter(Vec3& dir, double accuracy, Ran2& rng) {
    if (accuracy < 1.0) scatter(dir, (1.0 - accuracy) * 0.05, rng);
}

Lead phaser_lead(const Vec3& bank, const Vec3& aim, Vec3 pos, Mat3 rot, Vec3 vel, const Vec3& acc, const Vec3& ang, double vmax, double dt,
                 bool own_first, double speed) {
    auto sub = [](const Vec3& x, const Vec3& y) { return Vec3{x[0] - y[0], x[1] - y[1], x[2] - y[2]}; };
    auto len = [](const Vec3& x) { return std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); };
    Lead r;
    const Vec3 offset = mat_tvec(rot, sub(aim, pos));
    const Mat3 R = rotation_from_vector({ang[0] * dt, ang[1] * dt, ang[2] * dt});
    Vec3 d0 = sub(aim, bank);
    double best = len(d0);
    if (best > 0) r.dir = {d0[0] / best, d0[1] / best, d0[2] / best};
    const double lim = std::fabs(vmax);
    int counter = 0;
    Vec3 cur = aim;     // aim point ebp+0xc..: stays unchanged in the first step without own_first
    r.point = aim;
    double reach = 0;   // [-0x24], 0 at 0x4f42a4, set only from t > dt on (0x4f4838)
    for (double t = dt; t < 64.0; t += dt) {
        ++counter;
        if (t > dt || own_first) {  // gate 0x4f4580; position/aim point 0x4f46db belong inside
            rot = mat_mul(rot, R);
            for (size_t k = 0; k < 3; ++k) vel[k] = std::clamp(vel[k] + acc[k] * dt, -lim, lim);
            const Vec3 step = mat_vec(rot, {vel[0] * dt, vel[1] * dt, vel[2] * dt});
            for (size_t k = 0; k < 3; ++k) pos[k] += step[k];
            const Vec3 off = mat_vec(rot, offset);
            cur = {pos[0] + off[0], pos[1] + off[1], pos[2] + off[2]};
        }
        if (t > dt) reach = speed * t;
        const Vec3 d = sub(cur, bank);
        const double L = len(d);
        if ((reach > L || L - reach < best) && L > 0) {
            r.dir = {d[0] / L, d[1] / L, d[2] / L};
            best = L - reach;
            r.iter = counter;
            r.t = t;
            r.point = cur;
        }
        if (reach > L) break;
    }
    r.reach = reach;
    return r;
}

namespace {
Vec3 v_sub(const Vec3& x, const Vec3& y) { return {x[0] - y[0], x[1] - y[1], x[2] - y[2]}; }
Vec3 v_add(const Vec3& x, const Vec3& y) { return {x[0] + y[0], x[1] + y[1], x[2] + y[2]}; }
Vec3 v_mul(const Vec3& x, double f) { return {x[0] * f, x[1] * f, x[2] * f}; }
double v_dot(const Vec3& x, const Vec3& y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; }
Vec3 v_cross(const Vec3& e, const Vec3& f) {   // 0x473650: EDX × Argument
    return {e[1] * f[2] - f[1] * e[2], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - f[0] * e[1]};
}
Vec3 v_unit(Vec3 x) {   // 0x478280: zero vector stays
    const double l = std::sqrt(v_dot(x, x));
    return l == 0.0 ? x : v_mul(x, 1.0 / l);
}
double asin_clamped(double x) {   // 0x47ab90: 1 < x → π·0.5, x < −1 → π·(−0.5) ([0x5a66c8], [0x5a66d0], [0x5a66f8], [0x5a6700])
    if (1.0 < x) return 3.141592653589793 * 0.5;
    if (x < -1.0) return 3.141592653589793 * -0.5;
    return std::asin(x);
}
}  // namespace

double torpedo_score(const Vec3& target, const Vec3& bank, const Vec3& prev_bank, double reach, double prev_reach, const Vec3& d) {
    const Vec3 x1 = v_add(bank, v_mul(d, reach)), x0 = v_add(prev_bank, v_mul(d, prev_reach));
    if (x0[0] == x1[0] && x0[1] == x1[1] && x0[2] == x1[2]) return 1.0;   // 0x4f2c69–0x4f2cda
    const Vec3 e = v_sub(target, x0);
    const Vec3 p = perp_unit(v_unit(v_sub(x1, x0)), e);   // 0x479110 → 0x478ed0
    return 1.0 / (v_dot(p, e) + 1.0);                     // 0x4f2e7f–0x4f2ea0, [0x5a7a08] = 1,0
}

bool torpedo_refine(const Vec3& target, const Vec3& bank, const Vec3& prev_bank, double reach, double prev_reach, Vec3& out) {
    const Vec3 u = v_sub(bank, prev_bank), w = v_sub(target, prev_bank);    // 0x470cd0
    const Vec3 c = v_cross(w, u);                                            // 0x4f30df
    const Vec3 v = v_add(v_mul(u, prev_reach), v_mul(w, reach - prev_reach));   // 0x4736f0, 0x4735d0
    double q = 0.0;
    if (v[0] != 0.0 || v[1] != 0.0 || v[2] != 0.0) q = std::sqrt(v_dot(c, c)) / std::sqrt(v_dot(v, v));   // 0x4f31ca–0x4f3255
    if (!(std::fabs(q) < 1.0)) {   // [0x5a7a08]
        out = {0, 0, 0};
        return false;
    }
    const double a = asin_clamped(q);
    const Vec3 uh = v_unit(u);
    const Vec3 axis = v_cross(uh, perp_unit(uh, w));   // 0x479110, 0x473650
    const Vec3 vh = v_unit(v);
    const Vec3 c1 = rotate_about(vh, axis, a), c2 = rotate_about(vh, axis, -a);   // 0x47a1e0
    const double f2 = torpedo_score(target, bank, prev_bank, reach, prev_reach, c2);
    const double f1 = torpedo_score(target, bank, prev_bank, reach, prev_reach, c1);
    out = f1 <= f2 ? c2 : c1;   // 0x4f36ea: test ah,0x41
    return true;
}

Lead torpedo_lead(const Vec3& bank0, const Vec3& aim, Vec3 pos, const Mat3& rot, const Vec3& vel, double dt, bool own_first,
                  const Vec3& shooter_vel, double speed_max, double accel) {
    auto len = [](const Vec3& x) { return std::sqrt(v_dot(x, x)); };
    Lead r;
    const Vec3 offset = mat_tvec(rot, v_sub(aim, pos));
    const Vec3 d0 = v_sub(aim, bank0);
    double best = len(d0);
    if (best > 0) r.dir = v_mul(d0, 1.0 / best);
    const Vec3 bank_step = v_mul(shooter_vel, dt);   // [ebp-0x174], 0x4f4037
    const Vec3 step = mat_vec(rot, v_mul(vel, dt));  // rotation and velocity stay fixed for the torpedo
    Vec3 bank = bank0, cur = aim, cur_bank = bank0, prev_bank{};
    r.point = aim;
    double s = 0.25 * speed_max, reach = 0, cur_reach = 0, prev_reach = 0;
    Vec3 best_aim{}, best_bank{}, best_prev_bank{};
    double best_reach = 0, best_prev_reach = 0;
    int counter = 0;
    for (double t = dt; t < 64.0; t += dt) {
        ++counter;
        if (t > dt || own_first) {   // 0x4f4580, 0x4f46db
            for (size_t k = 0; k < 3; ++k) pos[k] += step[k];
            cur = v_add(pos, mat_vec(rot, offset));
        }
        if (t > dt) {   // 0x4f4838
            bank = v_add(bank, bank_step);
            s = s + accel * dt;
            if (s > speed_max) s = speed_max;
            reach = s * dt + reach;
        }
        const Vec3 d = v_sub(cur, bank);
        const double L = len(d);
        prev_bank = cur_bank;   // [-0x1bc] ← [-0x7c] (0x4f49bd), then [-0x7c] ← bank (0x4f4a48)
        cur_bank = bank;
        prev_reach = cur_reach;   // [-0x84] ← [-0x10c] (0x4f4a59), then [-0x10c] ← range (0x4f4acb)
        cur_reach = reach;
        if ((reach > L || L - reach < best) && L > 0) {
            r.dir = v_mul(d, 1.0 / L);
            best = L - reach;
            r.iter = counter;
            r.t = t;
            r.point = cur;
            best_aim = cur;                // [-0x1a4]
            best_bank = cur_bank;          // [-0x1d4] (0x4f4bf2)
            best_prev_bank = prev_bank;    // [-0x1ec]
            best_reach = reach;            // [-0x20c]
            best_prev_reach = prev_reach;  // [-0x214]
        }
        if (reach > L) break;
    }
    r.reach = reach;
    Vec3 refined{};
    if (torpedo_refine(best_aim, best_bank, best_prev_bank, best_reach, best_prev_reach, refined)) r.dir = refined;   // 0x4f4d9d
    return r;
}

Lead object_lead(const Vec3& bank0, Vec3 pos, const Mat3& rot, const Vec3& vel, const Vec3& center, double dt, bool photon,
                 const Vec3& shooter_vel, double speed, double speed_max, double accel) {
    auto len = [](const Vec3& x) { return std::sqrt(v_dot(x, x)); };
    Lead r;
    const Vec3 step = mat_vec(rot, vel);      // [ebp-0x3c0] = node +0x68 · +0xb0 (0x4f5aed), without dt
    const Vec3 off = mat_vec(rot, center);    // node +0x38 (0x4f5b55–0x4f5b94)
    Vec3 aim = v_add(pos, off);               // [ebp-0x1cc] (0x4f5ba6)
    const Vec3 d0 = v_sub(aim, bank0);        // 0x4f5f8a
    double best = len(d0);                    // [ebp-0x214] (0x4f5ff2)
    r.dir = v_unit(d0);
    r.point = aim;
    const Vec3 bank_step = v_mul(shooter_vel, dt);   // [ebp-0x13c] (0x4f5e7c)
    Vec3 bank = bank0, cur_bank = bank0, prev_bank{}, best_aim{};
    double s = 0.25 * speed_max, reach = 0, cur_reach = 0, prev_reach = 0;   // [0x5a7a50]
    int counter = 0;
    for (double t = dt; t < 64.0; t += dt) {   // [0x5a7a58]
        ++counter;                             // [ebp-0x18] (0x4f6215)
        pos = v_add(pos, step);                // 0x4f6237–0x4f6279
        aim = v_add(pos, off);                 // 0x4f6284–0x4f62b3
        if (t > dt) {
            if (photon) {
                bank = v_add(bank, bank_step);
                s = s + accel * dt;
                if (s > speed_max) s = speed_max;
                reach = s * dt + reach;
            } else {
                reach = speed * t;
            }
        }
        const Vec3 d = v_sub(aim, bank);
        const double L = len(d);
        prev_bank = cur_bank;     // [-0x11c] ← [-0x7c] (0x4f64fb)
        cur_bank = bank;          // 0x4f6587
        prev_reach = cur_reach;   // [-0x1ec] ← [-0x5c] (0x4f6560)
        cur_reach = reach;        // 0x4f65d5
        if (reach > L || L - reach < best) {   // 0x4f65dd, 0x4f65eb
            r.dir = v_unit(d);
            best = L - reach;
            r.t = t;               // [ebp-0xb4]
            r.point = aim;
            best_aim = aim;        // [ebp-0x154]
            r.iter = counter - 1;  // [ebp-0x158] (0x4f6705)
            if (reach > L) break;  // 0x4f6805
        }
    }
    // 0x4f6886: photon only; aim point of the best step, but banks and ranges of the last step
    Vec3 refined{};
    if (photon && torpedo_refine(best_aim, cur_bank, prev_bank, cur_reach, prev_reach, refined)) r.dir = refined;
    return r;
}

double segment_point_distance(const Vec3& a, const Vec3& b, const Vec3& dir, double len, const Vec3& x) {
    const Vec3 w{x[0] - a[0], x[1] - a[1], x[2] - a[2]};
    const double proj = dir[0] * w[0] + dir[1] * w[1] + dir[2] * w[2];
    if (proj <= 0.0) return std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);   // 0x47cc9b
    if (len <= proj) {                                                              // 0x47ccee
        const Vec3 v{x[0] - b[0], x[1] - b[1], x[2] - b[2]};
        return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    }
    const Vec3 c{w[1] * dir[2] - w[2] * dir[1], w[2] * dir[0] - w[0] * dir[2], w[0] * dir[1] - w[1] * dir[0]};   // 0x473650
    return std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
}

bool phaser_path_blocked(const Vec3& bank, const Vec3& dir, float speed, double dt, double t, const Vec3& other_pos, float other_radius,
                         const Vec3* path, int path_count, bool own_first) {
    Vec3 rel{other_pos[0] - bank[0], other_pos[1] - bank[1], other_pos[2] - bank[2]};   // 0x470cd0
    const double L = std::sqrt(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);     // 0x478280
    if (L != 0.0) for (auto& c : rel) c /= L;
    const double cosang = dir[1] * rel[1] + dir[2] * rel[2] + dir[0] * rel[0];
    if (cosang < 0.0) return false;                                                       // [0x5a7a00]
    if (L > 1000.0 && cosang < 0.866) return false;                                       // [0x5a7a68], [0x5a7aa0]
    const int n = path_steps(path_count, dt);                                             // 0x4c54d0
    int idx = own_first ? 0 : -1;                                                         // 0x4fb469: cmp 1; sbb
    Vec3 p = bank;
    const double s = double(speed);
    const Vec3 step{dir[0] * s, dir[1] * s, dir[2] * s};                                  // 0x471560
    const double thr = double(other_radius) * 1.1;                                        // [0x5a7aa8]
    const double t_end = dt * 0.1 + t;                                                    // [0x5a7a38]
    if (t_end < dt) return false;                                                         // 0x4fb588
    double tau = dt;
    while (idx < n) {                                                                     // 0x4fb5a8
        const Vec3 q = p;
        for (size_t k = 0; k < 3; ++k) p[k] += step[k];
        const Vec3& x = idx < 0 ? other_pos : path[idx];
        if (thr > segment_point_distance(q, p, dir, s, x)) return true;                   // 0x4fb6c5
        tau += dt;
        ++idx;
        if (tau > t_end) return false;                                                    // 0x4fb6f0
    }
    return false;
}

int torpedo_life_ms(int life_ms, int lead_ms, bool guided) {
    if (!guided && lead_ms < life_ms && lead_ms > 0) return lead_ms + 100;   // 0x52e04d, 0x52e06b, 0x52e071, 0x52e073
    return life_ms;                                                         // 0x52e047
}

Vec3 aim_mode_dir(const Vec3& bank, const Vec3& bank_dir, double arc, const Vec3& pos, const Vec3& fwd, double r) {
    const Vec3 w = v_sub(bank, pos);
    const double t = v_dot(w, fwd);
    const double d2 = v_dot(w, w) - t * t;
    const double d = d2 > 0.0 ? std::sqrt(d2) : 0.0;   // a collinear bank (e.g. Grissom) can yield d² = −1e-13 through rounding
    const double s = r > d ? std::sqrt(r * r - d * d) : 0.0;
    const Vec3 dir = v_unit(v_sub(v_add(pos, v_mul(fwd, s + t)), bank));
    if (v_dot(dir, bank_dir) < std::cos(arc)) return rotate_toward(bank_dir, dir, arc);
    return dir;
}

int torpedo_lead_ms(int best_iter, double dt) { return int(double(best_iter) * dt * 1000.0); }

bool torpedo_path_blocked(const Vec3& bank, const Vec3& dir, const Vec3& shooter_vel, float speed_max, float accel, double dt, double t,
                          const Vec3& other_pos, float other_radius, const Vec3* path, int path_count, bool own_first) {
    Vec3 rel = v_sub(other_pos, bank);                                                    // 0x470cd0
    const double L = std::sqrt(v_dot(rel, rel));                                          // 0x478280
    if (L != 0.0) rel = v_mul(rel, 1.0 / L);
    const double cosang = dir[1] * rel[1] + dir[2] * rel[2] + dir[0] * rel[0];            // 0x4fba86
    if (cosang < 0.0) return false;                                                       // [0x5a7a00]
    if (L > 1000.0 && cosang < 0.866) return false;                                       // [0x5a7a68], [0x5a7aa0]
    const int n = path_steps(path_count, dt);                                             // 0x4c54d0
    int idx = own_first ? 1 : 0;                                                          // 0x4fbdd9–0x4fbdf2
    const double vmax = double(speed_max);
    const double acc = double(accel);
    double speed = vmax * 0.25;                                                           // [0x5a7a50]
    Vec3 v = v_add(shooter_vel, v_mul(dir, speed));                                       // 0x4736f0, 0x4735d0
    Vec3 p = bank;
    const double thr = double(other_radius) * 1.2;                                        // [0x5a7a20]
    const double t_end = dt * 0.1 + t;                                                    // [0x5a7a38]
    if (t_end < dt) return false;                                                         // 0x4fbe32
    double tau = dt;
    while (idx < n) {                                                                     // 0x4fbe4c
        const Vec3 q = p;
        double ns = speed;
        if (vmax > speed) {                                                               // 0x4fbec0
            ns = acc + speed;
            if (ns > vmax) ns = vmax;                                                     // 0x4fbee5
        }
        v = v_add(v, v_mul(dir, ns - speed));                                             // 0x4fbf28
        speed = ns;
        p = v_add(p, v);                                                                  // 0x4fbf8f: without dt
        Vec3 sd = v_sub(p, q);                                                            // 0x47d1b0
        const double len = std::sqrt(v_dot(sd, sd));
        if (len != 0.0) sd = v_mul(sd, 1.0 / len);
        if (segment_point_distance(q, p, sd, len, path[idx]) < thr) return true;          // 0x4fc014
        tau += dt;
        ++idx;
        if (tau > t_end) return false;                                                    // 0x4fc048
    }
    return false;
}

float surface_gap_sq(const Vec3& a, const Vec3& b, double ra, double rb) {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    const double r = double(float(ra)) + double(float(rb));                 // 0x502a7c: x87 from two floats
    const float v = float(dx * dx + dy * dy + dz * dz - r * r);             // 0x502a98 fstp DWORD
    return v < 0.0f ? 0.0f : v;                                            // 0x502aa4: sign bit → 0
}

int range_stage(float gap_sq) {
    static constexpr float kLimits[] = {1e10f, 2.5e9f, 4e8f, 2.25e8f, 1e8f, 6.4e7f, 3.6e7f, 2.5e7f};   // 0x502d74…0x502df9
    for (int i = 0; i < 8; ++i)
        if (gap_sq > kLimits[i]) return 9 - i;
    return 1;
}

int target_quality(bool has_sensors, double sensor_eff, int stage) {
    const float miss = has_sensors ? float(1.0 - sensor_eff) : 0.0f;   // 0x51e2f9–0x51e30b
    return int(miss * 3.0f + float(stage));                              // fmul [0x5a7db8], fiadd, ftol 0x51e321
}

TargetFrameStyle target_frame_style(bool red_alert, int quality) {
    TargetFrameStyle st;
    if (!red_alert) return st;   // 0x522d7e: blue, grade 9
    st.quality = quality;
    if (quality <= 3) { st.r5 = 15; st.b5 = 0; st.ticks = quality <= 2; }   // [0x62f2d0], 0x522d64
    else if (quality == 4) { st.g5 = 15; st.b5 = 0; }                       // [0x62b8b0]
    return st;
}

std::optional<FrameRect> target_frame_rect(int xmin, int xmax, int ymin, int ymax, std::optional<std::array<int, 2>> centre, int w, int h) {
    if (xmax < xmin || ymax < ymin) {   // 0x522c16–0x522c34: bounds empty → centre
        if (!centre) return std::nullopt;
        xmin = xmax = (*centre)[0];
        ymin = ymax = (*centre)[1];
    }
    const FrameRect r{xmin - 2, ymin - 2, xmax + 2, ymax + 2};
    if (r.x1 < 0 || w <= r.x0 || r.y1 < 0 || h <= r.y0) return std::nullopt;
    return r;
}

std::vector<PixelStroke> target_corner_strokes(const FrameRect& r, int len, int w, int h) {
    std::vector<PixelStroke> out;
    const int a = std::min(r.x1 - r.x0, len), b = std::min(r.y1 - r.y0, len);
    const auto hor = [&](int y, int xa, int xb) { out.push_back({xa, y, xb, y}); };
    const auto ver = [&](int x, int ya, int yb) { out.push_back({x, ya, x, yb}); };
    // top left
    if (r.x0 >= -a && r.y0 >= 0) {
        if (r.x0 < 0) hor(r.y0, 0, r.x0 + a);
        else if (w - a <= r.x0) hor(r.y0, r.x0, w - 1);
        else hor(r.y0, r.x0, r.x0 + a);
    }
    if (r.x0 >= 0 && r.y0 >= -b) {
        if (r.y0 < 0) ver(r.x0, 0, r.y0 + b);
        else if (h - b <= r.y0) ver(r.x0, r.y0, h - 1);
        else ver(r.x0, r.y0, r.y0 + b);
    }
    // bottom left (horizontally without the check x0 < −a, 0x52318e)
    if (r.y1 < h) {
        if (r.x0 < 0) hor(r.y1, 0, r.x0 + a);
        else if (w - a <= r.x0) hor(r.y1, r.x0, w - 1);
        else hor(r.y1, r.x0, r.x0 + a);
    }
    if (r.x0 >= 0 && r.y1 < h + b) {
        if (r.y1 >= h) ver(r.x0, r.y1 - b, h - 1);
        else if (r.y1 < b) ver(r.x0, 0, r.y1);
        else ver(r.x0, r.y1 - b, r.y1);
    }
    // top right
    if (r.x1 < w + a && r.y0 >= 0) {
        if (r.x1 >= w) hor(r.y0, r.x1 - a, w - 1);
        else if (r.x1 < a) hor(r.y0, 0, r.x1);
        else hor(r.y0, r.x1 - a, r.x1);
    }
    if (r.x1 < w && r.y0 >= -b) {
        if (r.y0 < 0) ver(r.x1, 0, r.y0 + b);
        else if (r.y0 >= h - b) ver(r.x1, r.y0, h - 1);
        else ver(r.x1, r.y0, r.y0 + b);
    }
    // bottom right (vertically checks height + a, 0x5234ae)
    if (r.y1 < h) {
        if (r.x1 >= w) hor(r.y1, r.x1 - a, w - 1);
        else if (r.x1 < a) hor(r.y1, 0, r.x1);
        else hor(r.y1, r.x1 - a, r.x1);
    }
    if (r.x1 < w && r.y1 < h + a) {
        if (r.y1 >= h) ver(r.x1, r.y1 - b, h - 1);
        else if (b > r.y1) ver(r.x1, 0, r.y1);
        else ver(r.x1, r.y1 - b, r.y1);
    }
    return out;
}

std::optional<SubtargetMark> subtarget_mark(const std::array<double, 3>& c, double focal, int w, int h, double bias) {
    if (!(float(c[2]) > 0.f)) return std::nullopt;   // 0x5239e8: int comparison of the bits, −0 and negative ones drop out
    const double iz = 1.0 / c[2];
    auto px = [&](double d) {   // 0x523b70 → 0x582e90
        const int x = int(focal * (c[0] - d) * iz * 65536.0) + ((w / 2) << 16);
        const int y = int(-focal * (c[1] + d) * iz * 65536.0) + ((h / 2) << 16);
        return std::array<int, 2>{x >> 16, y >> 16};
    };
    const auto a = px(8), b = px(-8);
    FrameRect r{a[0], a[1], b[0], b[1]};
    if (r.x1 < 0 || r.x0 >= w || r.y1 < 0 || r.y0 >= h) return std::nullopt;
    if (r.x1 - r.x0 < 8) { r.x0 += (r.x1 - r.x0) / 2 - 4; r.x1 += (r.x0 - r.x1) / 2 + 4; }
    if (r.y1 - r.y0 < 8) { r.y0 += (r.y1 - r.y0) / 2 - 4; r.y1 += (r.y0 - r.y1) / 2 + 4; }
    return SubtargetMark{r, c[2] - bias};
}

std::vector<PixelStroke> target_mid_ticks(FrameRect& r, int len, int w, int h) {
    std::vector<PixelStroke> out;
    const int dw = r.x1 - r.x0, dh = r.y1 - r.y0;
    const int cx = r.x0 + dw / 2, cy = r.y0 + dh / 2;   // cdq/sub/sar: towards zero
    const int a = std::min(dw, len), b = std::min(dh, len);
    const int x0 = r.x0, y0 = r.y0, x1 = r.x1, y1 = r.y1;
    r = {x0 - a, y0 - b, x1 + a, y1 + b};   // 0x5235e5–0x5235f7
    if (cy >= 0 && cy < h) {   // 0x5235f5–0x523608
        if (x0 >= 0) {
            if (r.x0 < 0) out.push_back({0, cy, x0, cy});
            else if (w <= x0) out.push_back({r.x0, cy, w - 1, cy});
            else out.push_back({r.x0, cy, x0, cy});
        }
        if (x1 < w) {
            if (x1 < 0) out.push_back({0, cy, r.x1, cy});
            else if (w <= r.x1) out.push_back({x1, cy, w - 1, cy});
            else out.push_back({x1, cy, r.x1, cy});
        }
    }
    if (cx >= 0 && cx < w) {   // 0x5237b6–0x5237c6
        if (y0 >= 0) {
            if (r.y0 < 0) out.push_back({cx, 0, cx, y0});
            else if (h <= y0) out.push_back({cx, r.y0, cx, h - 1});
            else out.push_back({cx, r.y0, cx, y0});
        }
        if (y1 < h) {
            if (y1 < 0) out.push_back({cx, r.y1, cx, 0});
            else if (r.y1 >= h) out.push_back({cx, y1, cx, h - 1});
            else out.push_back({cx, y1, cx, r.y1});
        }
    }
    return out;
}

double tractor_mass_ratio(double r_target, double r_own) {
    const double a2 = r_target * r_target, b2 = r_own * r_own;
    return (a2 * r_target) / (r_own * b2);
}

double tractor_pull(double r_target, double r_own, int p_target, float h_target, int p_own, float h_own) {
    const double a = r_target * r_target * double(p_target) * r_target * double(h_target);
    const double b = r_own * r_own * double(p_own) * r_own * double(h_own) * 2.0;
    if (b <= 0.0) return 0.0;   // 0x4e0f6a: test ah,0x41 (≤ 0)
    return b / (b + a);
}

TractorFrame tractor_frame(const FlightState& own, bool target_first, double dt) {
    TractorFrame f{own.rot, own.pos, {}};
    Vec3 v = own.vel;                                                                                  // 0x4e050e
    if (target_first) {                                                                                // 0x4e051f
        f.rot = mat_mul(f.rot, rotation_from_vector({own.ang[0] * dt, own.ang[1] * dt, own.ang[2] * dt}));   // 0x4e05d7–0x4e06b5
        for (std::size_t i = 0; i < 3; ++i) v[i] += own.accel[i] * dt;                                // 0x4e06c9–0x4e071c
        f.world_vel = mat_vec(f.rot, v);                                                               // 0x4e073b
        for (std::size_t i = 0; i < 3; ++i) f.pos[i] += f.world_vel[i] * dt;                          // 0x4e0775, 0x4e078c
    } else {
        f.world_vel = mat_vec(f.rot, v);                                                               // 0x4e0881
    }
    return f;
}

double tractor_factor(const Vec3& target, const Mat3& rot, const Vec3& own_pos, double r_own) {
    constexpr double pi = 3.141592653589793;                                                           // 0x5a7358
    const Vec3 d = mat_tvec(rot, {target[0] - own_pos[0], target[1] - own_pos[1], target[2] - own_pos[2]});   // 0x4e0ab5, 0x4e0af1
    const double side = std::sqrt(d[1] * d[1] + d[0] * d[0]);                                         // 0x4e0b58–0x4e0b72
    const double len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    const double len = len2 == 0.0 ? 0.0 : std::sqrt(len2);                                           // 0x478280 (normalises, returns the length)
    const double cz = len2 == 0.0 ? d[2] : d[2] / len;
    const double ang = cz > 1.0 ? 0.0 : (cz < -1.0 ? pi : std::acos(cz));                             // 0x47ab50
    const double f_ang = ramp(ang, pi * kTractorConeZero, pi * kTractorConeFull);                      // 0x4e0c95
    const double f_side = ramp(side, kTractorSideFull * r_own * kTractorSideZero, kTractorSideFull * r_own);   // 0x4e0cc1
    const double f_dist = ramp(len, kTractorZeroRange, kTractorFullRange);                             // 0x4e0ce5
    const double f_front = ramp(d[2], -r_own, kTractorFrontFull * r_own);                              // 0x4e0d14
    return (f_ang < f_side ? f_side : f_ang) * f_front * f_dist;                                       // 0x4e0d55–0x4e0d6b
}

bool tractor_path_ok(const PathPrediction& target_path, const TractorFrame& fr, double r_own, double dt) {
    const double n = std::min(double(target_path.count), kTractorPathPoints);   // 0x4e11cd–0x4e11e4 (fild, min with 10.0)
    Vec3 own = fr.pos;                                                           // [ebp-0x40] from 0x4e03e0
    for (int i = 0; double(i) < n; ++i) {                                        // 0x4e12b8: fild i, fcompp
        const double f = tractor_factor(target_path.pos[size_t(i)], fr.rot, own, r_own);   // 0x4e121e
        for (int k = 0; k < 3; ++k) own[k] += fr.world_vel[k] * dt;              // 0x4e1237, 0x4e124d–0x4e126d
        if (f < kTractorMinFactor) return false;                                 // 0x4e1285 (fcomp 0x5a7370)
    }
    return true;                                                                 // 0x4e12c8 (also n ≤ 0, 0x4e11f1)
}

double ramp(double x, double a, double b) {   // 0x47d400
    if (b <= a) {                               // falling: 1 up to b, 0 from a on
        if (x <= b) return 1.0;
        if (x >= a || b == a) return 0.0;
    } else {                                    // rising: 0 up to a, 1 from b on
        if (x <= a) return 0.0;
        if (x >= b) return 1.0;
    }
    return (x - a) / (b - a);
}

TowResult tow_step(const Vec3& proposed, const Vec3& target, const TractorFrame& fr, double factor, const std::function<double()>& pull,
                   const std::array<float, 3>& hold, double dt, bool rigid, Vec3& local) {
    if (rigid) {                                                                                       // 0x4e0233
        const Vec3 w = mat_vec(fr.rot, local);                                                         // 0x4e0244, 0x4e025c
        return {{fr.pos[0] + w[0], fr.pos[1] + w[1], fr.pos[2] + w[2]}};
    }
    if (factor == 0.0) return {proposed, true};                                                        // 0x4dfb4f, 0x4dfb5e
    const double f = factor * pull();                                                                  // 0x4dfc12
    if (!(f > kTowMinFactor)) return {proposed, true};                                                 // 0x4dfc28, 0x4dfc37
    const Vec3 h = mat_vec(fr.rot, {double(hold[0]), double(hold[1]), double(hold[2])});               // 0x4dfac3
    const Vec3 hw{fr.pos[0] + h[0], fr.pos[1] + h[1], fr.pos[2] + h[2]};                               // 0x4dfad8
    Vec3 d;
    for (std::size_t i = 0; i < 3; ++i) d[i] = hw[i] - fr.world_vel[i] * dt - target[i];               // 0x4dfdb7–0x4dfde6
    const double len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    const double len = len2 == 0.0 ? 0.0 : std::sqrt(len2);                                           // 0x478280: for 0, d stays
    if (len2 != 0.0) for (auto& c : d) c /= len;
    double x = 0.0;
    profile_position(x, -len, dt, 0.0, kTowSpeed, f * kTowAccel);                                      // 0x4dfe9a
    Vec3 out;
    for (std::size_t i = 0; i < 3; ++i) out[i] = (hw[i] + d[i] * x) * f + proposed[i] * (1.0 - f);    // 0x4dfebb–0x4dff94
    local = mat_tvec(fr.rot, {out[0] - fr.pos[0], out[1] - fr.pos[1], out[2] - fr.pos[2]});            // 0x4e006a, 0x4e0086, 0x4e0124
    return {out};
}

Facing hit_facing(const Mat3& r, const Vec3& pos, const Vec3& from) {
    const Vec3 d{from[0] - pos[0], from[1] - pos[1], from[2] - pos[2]};
    const double x = d[0] * r[0] + d[1] * r[3] + d[2] * r[6];   // right
    const double y = d[0] * r[1] + d[1] * r[4] + d[2] * r[7];   // up
    const double z = d[0] * r[2] + d[1] * r[5] + d[2] * r[8];   // forward
    const double ax = std::fabs(x), ay = std::fabs(y), az = std::fabs(z);
    if (ay >= ax && ay >= az) return y >= 0 ? Facing::Top : Facing::Bottom;
    if (az >= ax) return z >= 0 ? Facing::Fore : Facing::Aft;
    return x >= 0 ? Facing::Starboard : Facing::Port;
}

double weapon_reload_ms(const data::ShipDef& def, bool secondary, double rate) {
    const std::string w = low(secondary ? def.secondary_name : def.primary_name);
    double ms = 0;
    for (const auto& [name, v] : def.recharge) if (low(name) == w) ms = v;
    if (ms == 0) return 0;
    if (rate <= 0) return -1;
    return double(float(float(ms) / float(rate)));
}

int cycle_target_pick(const std::vector<TargetSlot>& slots, int current, int dir) {
    const int n = int(slots.size());
    const int step = dir < 0 ? -1 : 1;
    const int first = step > 0 ? 0 : n - 1;
    const auto scan = [&](int from, bool ship) {   // 0x5288c0(cur) or 0x528930 from the start; backwards 0x510460/0x4683f0
        for (int i = from; i >= 0 && i < n; i += step) if (slots[size_t(i)].ship == ship && slots[size_t(i)].eligible) return i;
        return -1;
    };
    const bool cur_ship = current >= 0 && current < n && slots[size_t(current)].ship;
    int r = scan(cur_ship ? current + step : first, true);
    if (r < 0) r = scan(first, false);
    if (r < 0) r = scan(first, true);
    return r;
}

int station_target_pick(const std::vector<TargetSlot>& slots, int current, int dir) {
    const int n = int(slots.size());
    const int step = dir < 0 ? -1 : 1;
    const int first = step > 0 ? 0 : n - 1;
    const auto scan = [&](int from, bool ship) {
        for (int i = from; i >= 0 && i < n; i += step) if (slots[size_t(i)].ship == ship && slots[size_t(i)].eligible) return i;
        return -1;
    };
    const bool valid = current >= 0 && current < n;
    const bool cur_obj = valid && !slots[size_t(current)].ship;
    int r = scan(valid ? current + step : first, !cur_obj);
    if (r < 0) r = scan(first, cur_obj);
    if (r < 0) r = scan(first, !cur_obj);
    return r;
}

int nearest_enemy_pick(const std::vector<EnemySlot>& slots, const Vec3& player_pos) {
    float best = 70368744177664.0f;   // 0x56800000 = 2^46
    int r = -1;
    for (size_t i = 0; i < slots.size(); ++i) {
        if (!slots[i].eligible) continue;
        double d2 = 0;
        for (int k = 0; k < 3; ++k) { const double x = double(float(player_pos[size_t(k)])) - double(float(slots[i].pos[size_t(k)])); d2 += x * x; }
        if (d2 < double(best)) { best = float(d2); r = int(i); }   // 0x5287db–0x5287f0: comparison extended, stored as float
    }
    return r;
}

} // namespace sfa::game
