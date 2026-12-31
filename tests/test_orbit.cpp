#include "game/orbit.hpp"
#include "data/starsystem.hpp"
#include "formats/image.hpp"
#include "test.hpp"

#include <cctype>
#include <cmath>
#include <filesystem>
#include <numbers>

using namespace sfa::game;
namespace fs = std::filesystem;

TEST("Path section 0x47ca50/0x47c8e0: support values, uniform acceleration, power form, mirroring, abort") {
    double o = -7;
    CHECK(orbit_segment_angle(o, 0, 0, 1, 2, 3, 2, 2) && o == 3.0);                       // ½·(2−1)·2 + 0 + 2 = 3: uniform, s = 1 → θ1
    CHECK(orbit_segment_angle(o, 0, 0, 1, 2, 3, 2, 1) && o == 1.25);                      // (½·2·½ + 2)·½ = 1,25
    CHECK(orbit_segment_angle(o, 0, 0, 1, 1, 2, 4, 1) && std::abs(o - 2.0) < 1e-12);      // Potenzform (1,5 + 1 ≠ 2): s = 1 → θ0 + ω0Δt + D = θ1
    CHECK(orbit_segment_angle(o, 0, 0, 1, 1, 2, 4, 0) && o == 0.0);                       // s = 0 → θ0
    CHECK(orbit_segment_angle(o, 0, 0, 1, 1, 2, 4, 0.5) && std::abs(o - (0.5 + std::pow(0.5, 3.0))) < 1e-12);   // D = 1, k = 3
    CHECK(orbit_segment_angle(o, 0, 0, 1, 2, 4, 1, 1) && o == 2.0);                       // ω1 = ω0, not a uniform case → linear
    CHECK(orbit_segment_angle(o, 0, 0, -1, 1, -2, -3, 0.5) && std::abs(o + 0.75) < 1e-12);   // mirrored, uniform: −((½·2·½ + 1)·½)
    o = 9;
    CHECK(!orbit_segment_angle(o, 1, 0, 1, 1, 2, 3, 1) && o == 9.0);                      // t0 = t1
    CHECK(!orbit_segment_angle(o, 0, 0, -1, 1, 2, 3, 1) && o == 9.0);                     // rate against the direction
}

TEST("Orbit angle 0x483e90: circle uniform, ellipse φ at t1, π at T/2, 2π − φ at T − t1, fmod over T") {
    constexpr double pi = std::numbers::pi;
    CHECK(std::abs(orbit_angle(100, 100, 400, 100) - pi / 2) < 1e-12);
    CHECK(std::abs(orbit_angle(100, 100, 400, 500) - pi / 2) < 1e-12);
    const double a = 268159.28125, b = 245066.46875, T = 48218356.0;      // AETAURI I
    const double c = std::sqrt(a * a - b * b), phi = std::atan2(b, c), t1 = (c / (pi * a) * 0.5 + 0.25) * T;
    CHECK(orbit_angle(a, b, T, 0) == 0.0);
    CHECK(std::abs(orbit_angle(a, b, T, t1) - phi) < 1e-9);
    CHECK(std::abs(orbit_angle(a, b, T, T / 2) - pi) < 1e-9);
    CHECK(std::abs(orbit_angle(a, b, T, T - t1) - (2 * pi - phi)) < 1e-9);
    double prev = -1;
    bool rising = true;
    for (int i = 0; i < 200; ++i) { const double th = orbit_angle(a, b, T, T * i / 200.0); rising = rising && th > prev; prev = th; }
    CHECK(rising);
    CHECK(orbit_angle(a, b, T, T * 3) == 0.0);
}

TEST("Orbit position 0x535c30/0x483e90: farthest point a + c along N, nearest a − c, sense of rotation from +0x28") {
    const float a = 1000, b = 800;   // c = 600
    auto p = orbit_position({10, 20, 30}, a, b, 0, 0, 600, 1000, 0);
    CHECK(std::abs(p[0] - 10) < 1e-3 && std::abs(p[1] - 20) < 1e-3 && std::abs(p[2] - (30 + 1600)) < 1e-2);
    p = orbit_position({0, 0, 0}, a, b, 0, 0, 600, 1000, 500);
    CHECK(std::abs(p[2] + 400) < 1e-2 && std::abs(p[0]) < 1e-2);
    p = orbit_position({0, 0, 0}, a, b, 0, 0, -600, 1000, 0);   // N = (0, 0, −1)
    CHECK(std::abs(p[2] + 1600) < 1e-2);
    p = orbit_position({0, 0, 0}, a, a, 0, 0, 0, 1000, 250);    // circle, quarter: W = U = (1, 0, 0)
    CHECK(std::abs(p[0] - 1000) < 1e-2 && std::abs(p[2]) < 1e-2);
}

TEST("Orbit plane against the system files: the file position lies in the computed plane (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SYSTEMS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int n = 0, in_plane = 0;
    for (auto& e : fs::directory_iterator(root)) {
        std::string ext = e.path().extension().string();
        for (auto& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (ext != ".sys") continue;
        const auto s = sfa::data::parse_starsystem(sfa::formats::read_file(e.path().string()));
        for (const auto& bd : s.bodies) {
            if (bd.kind != sfa::data::BodyKind::Planet && bd.kind != sfa::data::BodyKind::Moon) continue;
            const auto& c = s.bodies[size_t(bd.parent)].pos;
            const auto q0 = orbit_position(c, bd.semi_major, bd.semi_minor, bd.angle_a, bd.angle_b, bd.focal_distance, bd.period_ms, 0);
            const auto q1 = orbit_position(c, bd.semi_major, bd.semi_minor, bd.angle_a, bd.angle_b, bd.focal_distance, bd.period_ms,
                                           uint32_t(bd.period_ms / 4));
            const double u[3] = {q0[0] - c[0], q0[1] - c[1], q0[2] - c[2]}, v[3] = {q1[0] - c[0], q1[1] - c[1], q1[2] - c[2]};
            const double nn[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const double p[3] = {bd.pos[0] - c[0], bd.pos[1] - c[1], bd.pos[2] - c[2]};
            const double ln = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]), lp = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            ++n;
            if (std::abs(nn[0] * p[0] + nn[1] * p[1] + nn[2] * p[2]) / (ln * lp) < 1e-4) ++in_plane;
        }
    }
    CHECK(n == 281);
    CHECK(in_plane >= 275);   // deviating: DEBERON, NARAYAN, SXXXX (file position outside the plane; the original computes them anew on loading)
}

TEST("Sternzeit 0x5312e0: Uhr·20 mod 2³² / 1000 − 86400000 (u32)") {
    CHECK(sfa::game::stardate(0) == uint32_t(0) - 86400000u);
    CHECK(sfa::game::stardate(1000) == 20u - 86400000u);                          // 50 ms ticks
    CHECK(sfa::game::stardate(0xffffffffu) == (0xffffffffu * 20u) / 1000u - 86400000u);   // overflow of clock·20 as shl/lea
}

TEST("Bodies onto the orbit on loading (0x535c30): sun stays, belt (0x536036) circles the sun, moon around the new planet position") {
    using sfa::data::Body; using sfa::data::BodyKind;
    std::vector<Body> v(4);
    v[0].kind = BodyKind::Sun; v[0].pos = {5, 6, 7};
    v[1].kind = BodyKind::Moon; v[1].parent = 2; v[1].semi_major = v[1].semi_minor = 100; v[1].period_ms = 1000;   // moon before the planet
    v[2].kind = BodyKind::Planet; v[2].parent = 0; v[2].semi_major = v[2].semi_minor = 1000; v[2].period_ms = 1000;
    v[3].kind = BodyKind::Belt; v[3].parent = 0; v[3].pos = {1, 2, 3}; v[3].semi_major = v[3].semi_minor = 3000; v[3].period_ms = 1000;
    sfa::game::place_bodies(v, 0);
    CHECK(v[0].pos == (std::array<float, 3>{5, 6, 7}));
    CHECK(v[3].pos == orbit_position(v[0].pos, 3000, 3000, 0, 0, 0, 1000, 0));
    const auto pl = orbit_position(v[0].pos, 1000, 1000, 0, 0, 0, 1000, 0);
    CHECK(v[2].pos == pl);
    CHECK(v[1].pos == orbit_position(pl, 100, 100, 0, 0, 0, 1000, 0));
}

TEST("System view 0x537150/0x5395c5: distance = max(a + √(a² − b²) + radius[class]) + 50000, extent 0 → 4194304") {
    using sfa::data::Body;
    CHECK(system_map_size({}) == 4194304.0f);
    Body z;
    z.packed = 0xf00;   // class 15: radius never set (0), without orbit → extent 0
    CHECK(system_map_size({z}) == 4194304.0f);
    Body p;
    p.semi_major = 5000; p.semi_minor = 3000; p.packed = 0x608;   // class 6: 5000 (0x533c40)
    CHECK(system_map_size({z, p}) == 5000.0f + 4000.0f + 5000.0f + 50000.0f);
    Body s;
    s.packed = 0x000;   // sun without orbit, class 0: 20000
    CHECK(system_map_size({p, s}) == 20000.0f + 50000.0f);
    // position without orbit: origin; with orbit around the stored position of the parent entry
    s.pos = {7, 8, 9};
    CHECK(map_body_position({s}, 0, 1000) == (std::array<float, 3>{0, 0, 0}));
    p.parent = 0; p.period_ms = 1000;
    const auto q = map_body_position({s, p}, 1, 250);
    const auto r = orbit_position(s.pos, p.semi_major, p.semi_minor, p.angle_a, p.angle_b, p.focal_distance, p.period_ms, 250.0);
    CHECK(q == r);
}

TEST("Own rotation 0x483a2d: Ry(2π·fmod(t, 10000)/10000), row by row (cos, 0, sin / 0, 1, 0 / −sin, 0, cos)") {
    const auto r0 = body_spin(0);
    CHECK(r0[0] == 1 && r0[2] == 0 && r0[4] == 1 && r0[8] == 1);
    const auto q = body_spin(12500);   // fmod → 2500 = Viertelumlauf
    CHECK(std::fabs(q[0]) < 1e-12 && std::fabs(q[2] - 1) < 1e-12 && std::fabs(q[6] + 1) < 1e-12 && q[4] == 1);
}
