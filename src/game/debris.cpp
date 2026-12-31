#include "game/debris.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace sfa::game {

namespace {
using V = std::array<double, 3>;
using M = std::array<double, 9>;
M mul(const M& a, const M& b) {   // 0x57b090: out = EDX · ECX
    M r{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j) r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    return r;
}
V mat_vec(const M& m, const V& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
V to_parent(const PartNode& e, const V& p) {   // 0x52a610: R_e · (p − Drehpunkt_e) + Lage_e
    const V q = mat_vec(e.rot, {p[0] - e.pivot[0], p[1] - e.pivot[1], p[2] - e.pivot[2]});
    return {q[0] + e.pos[0], q[1] + e.pos[1], q[2] + e.pos[2]};
}
double f32(double x) { return double(float(x)); }
}

DebrisPiece launch_debris(formats::Lwo mesh, const PartNode& obj, const std::vector<PartNode>& parents, const V& ship_vel,
                          const std::function<int()>& rnd) {
    DebrisPiece d;
    d.mesh = std::move(mesh);
    // 0x57be70: mean of the points (float sum / count, 0x57c240), radius = largest distance from the origin (0x57c430)
    float sum[3] = {0, 0, 0};
    float r = 0;
    for (const auto& p : d.mesh.points) {
        for (size_t k = 0; k < 3; ++k) sum[k] += p[k];
        r = std::max(r, float(std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2])));
    }
    const float n = float(d.mesh.points.size());
    for (size_t k = 0; k < 3; ++k) d.centre[k] = double(sum[k] / n);
    d.radius = r;
    // 0x57d110: position and rotation of the object; 0x52a680: position += centre, pivot = centre
    for (size_t k = 0; k < 3; ++k) d.pos[k] = f32(obj.pos[k] + d.centre[k]);
    d.rot = obj.rot;
    // 0x52a610: through all parents into the world
    for (const auto& e : parents) {
        d.pos = to_parent(e, d.pos);
        d.rot = mul(e.rot, d.rot);
    }
    // 0x52a389–0x52a3fb: position of the parent node, starting with the node itself (so it enters twice), through the same chain
    V tmp = parents.empty() ? V{0, 0, 0} : parents.front().pos;
    for (const auto& e : parents) tmp = to_parent(e, tmp);
    V dir{float(d.pos[0] - tmp[0]), float(d.pos[1] - tmp[1]), float(d.pos[2] - tmp[2])};
    if (dir[0] == 0 && dir[1] == 0 && dir[2] == 0 && !d.mesh.points.empty())   // all bits & 0x7fffffff zero → first point
        dir = {d.mesh.points[0][0], d.mesh.points[0][1], d.mesh.points[0][2]};
    const double len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);   // 0x57ae10
    if (len > 0) for (auto& c : dir) c = f32(c / len);
    const float speed = float(rnd() * 4.577776421399579e-05 + 2.5);   // 0x52a43e: 0x5a7ef0, 0x5a7ef8
    for (auto& c : dir) c = f32(c * speed);                            // 0x57b210
    // 0x52a468: sign from the bits of x: ±0 → 0, positive → −1, otherwise +1
    uint32_t xb;
    const float fx = float(dir[0]);
    std::memcpy(&xb, &fx, 4);
    const float sign = (xb & 0x7fffffffu) == 0 ? 0.f : (int32_t(xb) > 0 ? -1.f : 1.f);
    const double k = double(std::bit_cast<float>(0x38000100u));        // 0x5a7e18 = 3.0518509e-05 (1/32767)
    const float az = float(double(rnd()) * sign * k * 0.06981317202250163);              // 0x52a495 → +0xa0
    const float ay = float((double(rnd()) - 16383.0) * k * 0.034906586011250816);         // 0x52a4b8 → +0x9c
    const float ax = float((double(rnd()) - 16383.0) * k * 0.034906586011250816);         // 0x52a4dd → +0x98
    // 0x57cf40 in the first node tick: angle = steps, +0x44 = R · Rz(z) · Ry(y) · Rx(x) (0x57b2a0, 0x57b310, 0x57b380)
    const double cx = std::cos(ax), sx = std::sin(ax), cy = std::cos(ay), sy = std::sin(ay), cz = std::cos(az), sz = std::sin(az);
    const M rx{1, 0, 0, 0, cx, -sx, 0, sx, cx}, ry{cy, 0, sy, 0, 1, 0, -sy, 0, cy}, rz{cz, -sz, 0, sz, cz, 0, 0, 0, 1};
    d.spin = mul(rz, mul(ry, rx));
    // 0x52a509–0x52a54b: v = direction + R_ship · v_ship + ship+0xa4 → +0xa4 (0x57d240)
    for (size_t c = 0; c < 3; ++c) d.vel[c] = f32(f32(dir[c] + ship_vel[c]));
    // 0x52a550: lifetime = ftol(draw · k · radius · 0.01 · 1000) + 1500 ms
    d.life_ms = int(double(rnd()) * k * double(d.radius) * double(std::bit_cast<float>(0x3c23d70au)) * 1000.0) + 1500;
    return d;
}

void debris_step(DebrisPiece& d, int frame_ms) {
    if (d.life_ms > 0) {
        d.life_ms -= frame_ms;
        if (d.life_ms < 0) d.life_ms = 0;
    }
    const double f = frame_ms / 1000.0;   // [0x61507c]() / [0x615078]
    for (size_t k = 0; k < 3; ++k) d.pos[k] = f32(d.pos[k] + d.vel[k] * f);
}

std::array<double, 9> debris_draw_rot(const DebrisPiece& d) { return mul(d.rot, d.spin); }

std::array<double, 3> debris_draw_pos(const DebrisPiece& d) {
    const V c = mat_vec(debris_draw_rot(d), d.centre);
    return {d.pos[0] - c[0], d.pos[1] - c[1], d.pos[2] - c[2]};
}

}  // namespace sfa::game
