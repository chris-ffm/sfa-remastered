#include "game/particles.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace sfa::game {

namespace {
using F3 = std::array<float, 3>;
constexpr float kMs = 0.001f;                          // 0x5a64a0
constexpr float kRnd = 3.0518509447574615e-05f;        // 0x5a64a8 (1/32767)
constexpr float kMaxSize = std::bit_cast<float>(0x3fffff80u);

F3 mat_vec(const std::array<double, 9>& m, const F3& v) {   // 0x57aed0
    return {float(m[0] * v[0] + m[1] * v[1] + m[2] * v[2]), float(m[3] * v[0] + m[4] * v[1] + m[5] * v[2]),
            float(m[6] * v[0] + m[7] * v[1] + m[8] * v[2])};
}
// 0x57b6e0: v = R(axis, angle) · v, R from 0x57b600 (axis inserted unnormalised), matrix as float
F3 rotate(const F3& v, const F3& axis, float ang) {
    const double x = axis[0], y = axis[1], z = axis[2], c = std::cos(double(ang)), s = std::sin(double(ang)), t = 1 - c;
    std::array<double, 9> r{t * x * x + c, t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c, t * y * z - s * x,
                            t * x * z - s * y, t * y * z + s * x, t * z * z + c};
    for (auto& e : r) e = double(float(e));
    return mat_vec(r, v);
}
float clamp_size(float s) { return std::bit_cast<int32_t>(s) >= 0x40000000 ? kMaxSize : s; }   // 0x47025d, 0x470465
}

ParticleEmitter make_piece_emitter(const F3& start, const F3& dir_point, std::vector<PartNode> chain, int ship, int part) {
    ParticleEmitter e;
    e.pos = start;
    F3 d{dir_point[0] - start[0], dir_point[1] - start[1], dir_point[2] - start[2]};
    const double l = std::sqrt(double(d[0]) * d[0] + double(d[1]) * d[1] + double(d[2]) * d[2]);   // 0x57ae10 (0 stays 0)
    if (l > 0) for (auto& c : d) c = float(c / l);
    for (auto& c : d) c *= 5.0f;   // 0x57b210(5,0)
    e.dir = d;
    e.unit = d;   // 0x47035a: copy normalised (0x57ae10)
    const double lu = std::sqrt(double(d[0]) * d[0] + double(d[1]) * d[1] + double(d[2]) * d[2]);
    if (lu > 0) for (auto& c : e.unit) c = float(c / lu);
    e.rate = 10.0f;
    e.spread = std::bit_cast<float>(0x3f060a92u);
    e.size = 2.0f;
    e.size_rate = -0.375f;
    e.life_ms = 4000;
    e.colors = {109, 60, 148, 60, 163, 60, 175, 60};   // 0x5eed70
    e.ship = ship;
    e.part = part;
    e.chain = std::move(chain);
    return e;
}

void set_ship_emitters(ParticleSystem& ps, int ship, bool on) {
    for (auto& e : ps.emitters)
        if (e.ship == ship) e.on = on;
}

void remove_emitters(ParticleSystem& ps, int ship, int part) {
    std::erase_if(ps.emitters, [&](const ParticleEmitter& e) { return e.ship == ship && (part < 0 || e.part == part); });
}

void particles_step(ParticleSystem& ps, int dt_ms, const std::function<std::array<double, 3>(int)>& ship_vel,
                    const std::function<std::string(int)>& ship_system, const std::function<int()>& rnd) {
    // 0x4703d0: age += dt; lifetime < age → gone (0x470490); otherwise position += v · dt · 0.001, size += change · f
    const float f = float(double(dt_ms) * double(kMs));
    for (auto it = ps.particles.begin(); it != ps.particles.end();) {
        Particle& p = *it;
        p.age_ms += dt_ms;
        if (p.life_ms < p.age_ms) { it = ps.particles.erase(it); continue; }
        for (size_t k = 0; k < 3; ++k) p.pos[k] += float(p.vel[k] * f);
        if ((std::bit_cast<uint32_t>(p.size_rate) & 0x7fffffffu) != 0) {
            p.size = float(p.size_rate * f + p.size);
            if (std::bit_cast<uint32_t>(p.size) > 0x80000000u) p.size = p.size_rate = 0;   // negative (−0 stays)
            else if (std::bit_cast<int32_t>(p.size) >= 0x40000000) { p.size_rate = 0; p.size = kMaxSize; }
        }
        ++it;
    }
    // 0x4704e0: per switched on source
    std::vector<Particle> born;
    for (auto& e : ps.emitters) {
        if (!e.on) continue;
        const double ext = double(dt_ms) * double(e.rate) * double(kMs) + double(e.acc);   // fst: stored as float,
        e.acc = float(ext);
        int n = int(ext);   // ftol 0x596b58 on the extended value
        if (n == 0) continue;
        e.acc = float(double(e.acc) - n);
        for (; n > 0; --n) {
            const float a = float((double(rnd()) * double(kRnd) - 0.5) * double(e.spread));
            const float b = float((double(rnd()) * double(kRnd) - 0.5) * 6.2831854820251465);   // 0x5a64b8
            // perpendicular to u: z ≠ 0, otherwise y, otherwise x (bits & 0x7fffffff); all 0 → message 0x5c9a4c, no particle
            const auto nz = [](float v) { return (std::bit_cast<uint32_t>(v) & 0x7fffffffu) != 0; };
            const F3& u = e.unit;
            F3 perp;
            if (nz(u[2])) perp = {1, 0, -(u[0] / u[2])};
            else if (nz(u[1])) perp = {1, -(u[0] / u[1]), 0};
            else if (nz(u[0])) perp = {-(u[1] / u[0]), 1, 0};
            else continue;
            F3 v = rotate(e.dir, perp, a);
            v = rotate(v, u, b);
            // chain up to before the ship node: p = R · (p − pivot) + position, v = R · v. The ship node itself is not
            // applied (0x470661 → 0x4706bf → 0x470723): the position stays in ship space and counts as world position.
            F3 p = e.pos;
            for (const PartNode& nd : e.chain) {
                const F3 q{float(p[0] - nd.pivot[0]), float(p[1] - nd.pivot[1]), float(p[2] - nd.pivot[2])};
                p = mat_vec(nd.rot, q);
                for (size_t k = 0; k < 3; ++k) p[k] = float(p[k] + nd.pos[k]);
                v = mat_vec(nd.rot, v);
            }
            const auto sv = ship_vel(e.ship);   // + ship node +0xb0
            for (size_t k = 0; k < 3; ++k) v[k] = float(v[k] + sv[k]);
            Particle np;   // 0x470210 (node 0, 0)
            np.pos = p;
            np.vel = v;
            np.color = e.colors[size_t(rnd() % 8)];
            np.size = clamp_size(e.size);
            np.size_rate = e.size_rate;
            np.life_ms = e.life_ms;
            np.system = ship_system(e.ship);
            born.push_back(std::move(np));
        }
    }
    // head insertion: the particle created last is at the front
    for (auto& p : born) ps.particles.insert(ps.particles.begin(), std::move(p));
}

int particle_shade(const Particle& p) { return int(double(p.size) * 65536.0) >> 9; }

int particle_fog_level(double z, bool space_color) {
    if (space_color) return int((0.0 * 0.0 + 1.0) * 65536.0) >> 9;   // +0x30 = 1, t = 0
    const double a = 2, c = 80000, s = a + (c - a) * 0.5;
    const double t = z <= s ? 0.0 : std::min(1.0, (z - s) / (c - s));
    return int(((0.0 - t) * t + 1.0) * 65536.0) >> 9;
}

}  // namespace sfa::game
