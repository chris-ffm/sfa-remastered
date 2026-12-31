#include "game/warp_plan.hpp"
#include "formats/image.hpp"
#include <cctype>
#include <filesystem>
#include <cstdio>
#include "game/ai_steer.hpp"
#include "test.hpp"

#include <cmath>
#include <numbers>

using namespace sfa::game;

TEST("Free flight 0x4da7f0: only ahead of the beam, R = min(2r, r+1000), hit at R² > cross distance²") {
    const Vec3 a{0, 0, 0}, b{0, 0, 1};
    CHECK(ray_blocked(a, b, {0, 0, 500}, 100));          // exactly ahead of the bow
    CHECK(!ray_blocked(a, b, {0, 0, -500}, 100));        // d < 0
    CHECK(!ray_blocked(a, b, {50, 0, 0}, 100));          // d = 0 does not count (0x4da8c3)
    CHECK(ray_blocked(a, b, {199, 0, 500}, 100));        // R = 2r = 200
    CHECK(!ray_blocked(a, b, {200, 0, 500}, 100));       // limit: R² = cross distance² is no hit
    CHECK(ray_blocked(a, b, {2999, 0, 9000}, 2000));     // R = r + 1000 = 3000 (2r = 4000 would be larger)
    CHECK(!ray_blocked(a, b, {3001, 0, 9000}, 2000));
    CHECK(ray_blocked({10, 10, 10}, {1, 0, 0}, {1000, 10, 15}, 3));   // v = q − a
}

TEST("TurnToClear 0x4dada0: warp after expiry if free or disabled; at the latest after 10·duration") {
    CHECK(turn_to_clear_step(0, 2250, true, false) == TurnStep::Wait);
    CHECK(turn_to_clear_step(2250, 2250, true, false) == TurnStep::Wait);   // not expired: elapsed = duration
    CHECK(turn_to_clear_step(2251, 2250, true, false) == TurnStep::Warp);
    CHECK(turn_to_clear_step(100, 2250, false, false) == TurnStep::Turn);
    CHECK(turn_to_clear_step(2251, 2250, false, false) == TurnStep::Turn);
    CHECK(turn_to_clear_step(2251, 2250, false, true) == TurnStep::Warp);  // disabled (+0x1cd & 4)
    CHECK(turn_to_clear_step(22500, 2250, false, false) == TurnStep::Turn);
    CHECK(turn_to_clear_step(22501, 2250, false, false) == TurnStep::Warp);
}

TEST("Sphere direction 0x47e170: C·cos θ + A·sin θ, rotated around C by φ") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};   // A = x, C = z
    auto near = [](const Vec3& a, const Vec3& b) { return std::abs(a[0] - b[0]) < 1e-12 && std::abs(a[1] - b[1]) < 1e-12 && std::abs(a[2] - b[2]) < 1e-12; };
    CHECK(near(sphere_direction(id, 0, 0), {0, 0, 1}));
    CHECK(near(sphere_direction(id, std::numbers::pi / 2, 0), {1, 0, 0}));
    CHECK(near(sphere_direction(id, std::numbers::pi / 2, std::numbers::pi / 2), {0, 1, 0}));   // x around z by 90° → y
    const Mat3 m{0, 0, 1, 0, 1, 0, -1, 0, 0};   // A = (0,0,−1), C = (1,0,0)
    CHECK(near(sphere_direction(m, std::numbers::pi / 2, 0), {0, 0, -1}));
}

TEST("Evasion search 0x4da980: order θ, φ; first free direction; nothing free → the input stays") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const double s = std::numbers::pi * 0.0625;
    int calls = 0;
    Vec3 dir{0, 0, 1};
    CHECK(find_clear_direction(id, dir, [&](const Vec3&) { ++calls; return true; }));
    CHECK(calls == 1 && dir[2] == 1.0);
    // first free: ring θ = s, φ = 0 → (sin s, 0, cos s); before that the input and θ = 0
    calls = 0;
    CHECK(find_clear_direction(id, dir, [&](const Vec3& d) { ++calls; return d[2] < 0.99; }));
    CHECK(calls == 3 && std::abs(dir[0] - std::sin(s)) < 1e-12 && std::abs(dir[2] - std::cos(s)) < 1e-12);
    // nothing free: number of checks = 1 + 1 + Σ_{k=1..15} ⌈2π/(s/sin ks)⌉
    calls = 0;
    int expect = 2;
    for (int k = 1; k < 16; ++k) {
        const double step = s / std::sin(s * k);
        double phi = 0; int n = 0;
        do { ++n; phi += step; } while (phi < std::numbers::pi * 2.0);
        expect += n;
    }
    dir = {0, 0, 1};
    CHECK(!find_clear_direction(id, dir, [&](const Vec3&) { ++calls; return false; }));
    CHECK(calls == expect && dir[2] == 1.0);
}

TEST("TurnToClear movement 0x4db07e: speed at least 200, position + direction · speed · dt") {
    CHECK(turn_to_clear_target({1, 2, 3}, {0, 0, 1}, 50, 0.05)[2] == 3 + 200 * 0.05);
    CHECK(turn_to_clear_target({1, 2, 3}, {1, 0, 0}, 400, 0.05)[0] == 1 + 400 * 0.05);
    CHECK(turn_to_clear_target({0, 0, 0}, {0, 1, 0}, 200, 0.1)[1] == 200 * 0.1);   // = 200 → 200 (not larger)
}

TEST("Approach profile 0x47b790: way from the profile time, accelerating up to vmax, then uniform") {
    double x = 0;
    CHECK(!profile_position_accel(x, 0, 0.05, 0, kWarpOutVmax, kWarpOutAcc) && x == 5.0);     // (0,05·4000·0,5)·0,05
    CHECK(!profile_position_accel(x, 5, 0.05, 0, kWarpOutVmax, kWarpOutAcc) && x == 20.0);    // τ = √(5·8000)/4000 = 0,05
    CHECK(!profile_position_accel(x, 0, 1, 100, 110, 10) && x == 105.0);                     // S = 105, T = 1: τ' = T → (τ' − T)·vmax + S
    CHECK(!profile_position_accel(x, 200, 1, 100, 110, 10) && x == 310.0);                   // x0 ≥ S: uniform with vmax
    CHECK(profile_position_accel(x, -10, 0, 0, 110, 10) && x == -10.0);                      // x0 < 0, u = 0: position stays
    CHECK(profile_position_accel(x, -10, 1, 5, 110, 10) && x == -5.0);                       // τ = −2, τ' = −1 → u·τ'
    CHECK(!profile_position_accel(x, 3, 1, 5, 0, 10) && x == 3.0);                           // vmax ≤ 0
    CHECK(!profile_position_accel(x, 3, 2, 5, 110, 0) && x == 13.0);                         // acc = 0: u·t + x0
}

TEST("RWarpOut 0x4db440: desired position = position + forward · (profile way − covered way)") {
    const Vec3 w = warp_out_target({1, 2, 3}, {1, 2, 3}, {0, 1, 0}, 0, 0.05);
    CHECK(w[0] == 1.0 && w[1] == 2.0 + 5.0 && w[2] == 3.0);
    const Vec3 v = warp_out_target({0, 0, 5}, {0, 0, 0}, {0, 0, 1}, 0, 0.05);   // x0 = 5 → 20, step 15
    CHECK(v[2] == 20.0);
}

TEST("System reader 0x535dc0: suns first, then planets, the rest stays in swap order") {
    // file: planet, moon, sun, belt, planet
    const auto o = system_record_order({1, 3, 4, 6, 1});
    // pass 1: sun (2) ↔ 0 → [S2, M1, P0, B3, P4]; pass 2: place 1 moon ↔ P0 → [S2, P0, M1, B3, P4]; place 2 ↔ P4 → [S2, P0, P4, B3, M1]
    CHECK((o == std::vector<int>{2, 0, 4, 3, 1}));
    CHECK((system_record_order({4, 1, 1, 3}) == std::vector<int>{0, 1, 2, 3}));
    CHECK((system_record_order({1, 4, 4}) == std::vector<int>{1, 2, 0}));   // two suns: 1 ↔ 0, then 2 ↔ 1
    CHECK(system_record_order({}).empty());
}

TEST("Warp arrival 0x53fbc0: distance 5 · table 0x6068b0[subtype].+0x1c") {
    CHECK(warp_arrival_distance(0x000) == 100000.0);
    CHECK(warp_arrival_distance(0x50a) == 45000.0);
    CHECK(warp_arrival_distance(0x7ff) == 10000.0);
    CHECK(warp_arrival_distance(0x9ff) == 15000.0);
    CHECK(warp_arrival_distance(0xe00) == 100000.0);
    CHECK(warp_arrival_distance(0xf00) == -1.0);
}

TEST("Warp arrival position 0x53fbc0/0x5372d0/0x537450: id = entry index after reordering, z − 5 · table[subtype]") {
    using sfa::data::Body; using sfa::data::BodyKind;
    std::vector<Body> v(4);   // file order: moon, planet, sun, planet → entries: sun 0, planet 1 (file 1), planet 2 (file 3), moon 3
    v[0].kind = BodyKind::Moon;   v[0].pos = {9, 9, 9};
    v[1].kind = BodyKind::Planet; v[1].pos = {100, 200, 300}; v[1].packed = 0x0300;   // Untertyp 3: 10000 → 50000
    v[2].kind = BodyKind::Sun;    v[2].pos = {1, 2, 3};       v[2].packed = 0x0e00;   // Untertyp 14: 20000 → 100000
    v[3].kind = BodyKind::Planet; v[3].pos = {7, 8, 1000};    v[3].packed = 0x0700;   // Untertyp 7: 2000 → 10000
    std::array<float, 3> p{};
    CHECK(sfa::game::warp_arrival_position(v, 0, p) && p == (std::array<float, 3>{1, 2, 3 - 100000.0f}));
    CHECK(sfa::game::warp_arrival_position(v, -1, p) && p == (std::array<float, 3>{1, 2, 3 - 100000.0f}));   // −1 → sun
    CHECK(sfa::game::warp_arrival_position(v, 1, p) && p == (std::array<float, 3>{100, 200, 300 - 50000.0f}));
    CHECK(sfa::game::warp_arrival_position(v, 2, p) && p == (std::array<float, 3>{7, 8, 1000 - 10000.0f}));
    CHECK(!sfa::game::warp_arrival_position(v, 3, p));   // entry 3 is a moon: only kind 1 is searched
    CHECK(!sfa::game::warp_arrival_position(v, 9, p));
    // getplanet 0x41fa90 searches without the conversion −1 → 0 (only 0x53fbc0 has it): a negative id finds nothing
    CHECK(sfa::game::body_by_id(v, 0) == &v[2]);
    CHECK(sfa::game::body_by_id(v, 2) == &v[3]);
    CHECK(sfa::game::body_by_id(v, -1) == nullptr);
    CHECK(sfa::game::body_by_id(v, 3) == nullptr);
}

TEST("Warp arrival: the subtype of all suns and planets is in table 0x6068b0 (only with game data)") {
    const std::filesystem::path root = "gamefiles/cd1-data/SYSTEMS";
    if (!std::filesystem::exists(root)) throw test::Skipped{"no game data"};
    int n = 0, in_table = 0;
    for (auto& e : std::filesystem::directory_iterator(root)) {
        std::string ext = e.path().extension().string();
        for (auto& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (ext != ".sys") continue;
        const auto s = sfa::data::parse_starsystem(sfa::formats::read_file(e.path().string()));
        for (const auto& b : s.bodies) {
            if (b.kind != sfa::data::BodyKind::Sun && b.kind != sfa::data::BodyKind::Planet) continue;
            ++n;
            if (sfa::game::warp_arrival_distance(b.packed) > 0) ++in_table;
        }
    }
    std::printf("Subtypes in the table: %d of %d\n", in_table, n);
    CHECK(n > 0 && in_table == n);
}

TEST("GetYOnRamp 0x47c830: edges and linear in between") {
    CHECK(ramp_y(0.6, 0.1, 1.0, 1.0, 0.0) == 0.1);
    CHECK(ramp_y(0.6, 0.1, 1.0, 1.0, 0.6) == 0.1);
    CHECK(ramp_y(0.6, 0.1, 1.0, 1.0, 1.0) == 1.0);
    CHECK(std::abs(ramp_y(0.6, 0.1, 1.0, 1.0, 0.8) - 0.55) < 1e-12);
    CHECK(std::abs(ramp_y(2000, 0.1, 5000, 1.0, 3500) - 0.55) < 1e-12);
}

TEST("warp arrival 0x53fdf4: z − 400000, bit pattern ≥ 0xca800000 → −4194303") {
    CHECK(warp_in_start_z(0.0f) == -400000.0f);
    CHECK(warp_in_start_z(1000000.0f) == 600000.0f);
    CHECK(warp_in_start_z(-3794303.0f) == -4194303.0f);   // just above: stays
    CHECK(warp_in_start_z(-3794304.0f) == -4194303.0f);   // = −4194304 → limited
    CHECK(warp_in_start_z(-9000000.0f) == -4194303.0f);
}

TEST("RWarpIn2 0x4dc4d0/0x4dc860: push the target out of the sphere (R + 10 − dist)") {
    Vec3 t{0, 0, 100};
    CHECK(warp_in_push_target(t, {0, 0, -5000}, {0, 0, 0}, 300));
    CHECK(std::abs(t[2] - 310.0) < 1e-9 && t[0] == 0 && t[1] == 0);
    t = {0, 0, 400};
    CHECK(!warp_in_push_target(t, {0, 0, -5000}, {0, 0, 0}, 300));   // axis |n_z| > R
    t = {250, 250, 0};
    CHECK(!warp_in_push_target(t, {0, 0, -5000}, {0, 0, 0}, 300));   // box yes, dist ≈ 353 > R
    t = {0, 0, 0};                                                     // dist = 0 → n = P − T
    CHECK(warp_in_push_target(t, {0, 0, -5000}, {0, 0, 0}, 300));
    CHECK(std::abs(t[2] + 310.0) < 1e-9);
}

TEST("RWarpIn2 0x4ded76: straight approach after braking profile, halt after arrival and callback after counter > 3") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};   // forward = z
    const double dt = 0.05;
    WarpInState st;
    const Vec3 T{0, 0, 0};
    Vec3 p{0, 0, -400000};
    WarpInStep r = warp_in_step(st, p, id, T, T, dt);
    double ref = 0;
    profile_position(ref, -400000, dt, 0, 600000, 20000);
    CHECK(std::abs(r.want[2] - (p[2] + (ref + 400000))) < 1e-6);   // F·D = 1 → c = 1, s > 5000 → factor 1
    CHECK(r.dir[2] == 1.0 && !st.arrived);
    // looking sideways (F·D = 0 → c = 0.1) and small step s < 2000: factor 0.1
    WarpInState st2;
    const Mat3 side{0, 0, 1, 0, 1, 0, -1, 0, 0};   // column 2 = (1, 0, 0)
    const Vec3 p2{0, 0, -10};
    double ref2 = 0;
    profile_position(ref2, -10, dt, 0, 600000, 20000);
    r = warp_in_step(st2, p2, side, T, T, dt);
    CHECK(std::abs(r.want[2] - (p2[2] + (ref2 + 10) * 0.1)) < 1e-9);
    // arrival: second step very close → profile reaches 0 → arrived, halt direction = forward
    r = warp_in_step(st2, {0, 0, -1e-4}, side, T, T, dt);
    CHECK(st2.arrived && st2.hold_dir[0] == 1.0);
    int calls = 0, steps = 0;
    while (!st2.done && steps < 10) { r = warp_in_step(st2, {0, 0, -1e-4}, side, T, T, dt); calls += r.callback; ++steps; CHECK(r.want[2] == -1e-4 && r.dir[0] == 1.0); }
    CHECK(calls == 1 && steps == 5);   // counter 0…3 without, at 4 callback
}

namespace {
double dist3(const Vec3& a, const Vec3& b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
// sample the way over the time step: dt = 0 → s = 0 (start), large dt → profile at the target (end); continuous in between
std::vector<Vec3> sweep_arc(const Vec3& p, const Vec3& t, const WarpSphere& o, std::vector<Vec3>* dirs = nullptr) {
    Vec3 d{t[0] - p[0], t[1] - p[1], t[2] - p[2]};
    const double len = dist3(p, t);
    d = {d[0] / len, d[1] / len, d[2] / len};
    std::vector<Vec3> out;
    for (int i = 0; i <= 4000; ++i) {
        Vec3 w, dir;
        double prof = 0;
        warp_in_arc(p, t, d, len, o, i * 0.001, w, dir, prof);
        out.push_back(w);
        if (dirs) dirs->push_back(dir);
    }
    return out;
}
} // namespace

TEST("RWarpIn2 0x4dbcc0: nearest sphere in the tube 0 < z ≤ L, x² + y² ≤ R², strictly smaller z wins") {
    const Vec3 p{0, 0, 0}, d{0, 0, 1};
    WarpSphere hit;
    CHECK(!warp_in_obstacle({{{0, 0, -100}, 50}}, p, d, 1000, hit));    // behind the ship
    CHECK(!warp_in_obstacle({{{0, 0, 1001}, 50}}, p, d, 1000, hit));    // behind the target
    CHECK(warp_in_obstacle({{{0, 0, 1000}, 50}}, p, d, 1000, hit));     // z = L counts
    CHECK(warp_in_obstacle({{{30, 40, 500}, 50}}, p, d, 1000, hit));    // cross distance = R counts
    CHECK(!warp_in_obstacle({{{30, 41, 500}, 50}}, p, d, 1000, hit));
    CHECK(warp_in_obstacle({{{0, 0, 700}, 10}, {{0, 0, 300}, 20}, {{0, 0, 300}, 30}}, p, d, 1000, hit));
    CHECK(hit.center[2] == 300 && hit.r == 20);                          // tie: the first stays
}

TEST("RWarpIn2 0x4dbf30: evasion object controller+0x9c with radius +0xc0 – alone, merged (0x4dc1a4) or smaller sphere (0x4dc362)") {
    const Vec3 p{0, 0, 0}, d{0, 0, 1};
    WarpSphere hit;
    const WarpSphere a0{{0, 0, 500}, 100};
    CHECK(warp_in_obstacle({}, p, d, 1000, hit, &a0) && hit.center[2] == 500 && hit.r == 100);   // without body: alone (0x4dc07d)
    const WarpSphere zero{{0, 0, 500}, 0};
    CHECK(!warp_in_obstacle({}, p, d, 1000, hit, &zero));                // radius 0 → skipped (0x4dbf56)
    const WarpSphere back{{0, 0, -10}, 100};
    CHECK(!warp_in_obstacle({}, p, d, 1000, hit, &back));                // z ≤ 0
    const WarpSphere edge{{30, 40, 500}, 50}, edge_out{{30, 40, 500}, 49};
    CHECK(warp_in_obstacle({}, p, d, 1000, hit, &edge));                 // x² + y² = R² counts
    CHECK(!warp_in_obstacle({}, p, d, 1000, hit, &edge_out));
    const std::vector<WarpSphere> body{{{0, 0, 300}, 50}};
    const WarpSphere over{{0, 0, 400}, 100};                             // |a − b| = 100 < 150 → R = 125 around 300 + 75
    CHECK(warp_in_obstacle(body, p, d, 1000, hit, &over) && hit.center[2] == 375 && hit.r == 125 && hit.center[0] == 0);
    const WarpSphere small{{0, 0, 600}, 20};                             // separate, r_b = 50 > 20 → object to avoid
    CHECK(warp_in_obstacle(body, p, d, 1000, hit, &small) && hit.center[2] == 600 && hit.r == 20);
    const WarpSphere big{{0, 0, 600}, 100};                              // separate, r_b ≤ 100 → body stays
    CHECK(warp_in_obstacle(body, p, d, 1000, hit, &big) && hit.center[2] == 300 && hit.r == 50);
    const WarpSphere touch{{0, 0, 400}, 50};                             // r_b + r_a = |a − b| counts as separate, r_b = r_a → body
    CHECK(warp_in_obstacle(body, p, d, 1000, hit, &touch) && hit.center[2] == 300 && hit.r == 50);
}

TEST("RWarpIn2 0x4ddef7: ship outside → straight line, arc on r, straight line; start P, end T, continuous, never inside the obstacle") {
    const Vec3 p{0, 0, 0}, t{0, 0, 20000};
    const WarpSphere o{{300, 0, 10000}, 2000};
    std::vector<Vec3> dirs;
    const auto w = sweep_arc(p, t, o, &dirs);
    CHECK(dist3(w.front(), p) < 1e-9);
    CHECK(dist3(w.back(), t) < 1e-6);
    double min_r = 1e30, max_step = 0, min_x = 0;
    for (size_t i = 0; i < w.size(); ++i) {
        min_r = std::min(min_r, dist3(w[i], o.center));
        min_x = std::min(min_x, w[i][0]);
        if (i) max_step = std::max(max_step, dist3(w[i], w[i - 1]));
        CHECK(std::abs(dist3(dirs[i], {0, 0, 0}) - 1.0) < 1e-9);
    }
    CHECK(min_r > o.r - 1e-6);              // tangential, not through the sphere
    CHECK(min_x < -1600);                   // evades to the side turned away (C is at x = +300)
    CHECK(max_step < 100);                  // no jumps at the section boundaries
    // direction on the arc = tangent in running direction
    for (size_t i = 1; i + 1 < w.size(); ++i) {
        const Vec3 v{w[i + 1][0] - w[i - 1][0], w[i + 1][1] - w[i - 1][1], w[i + 1][2] - w[i - 1][2]};
        const double l = dist3(v, {0, 0, 0});
        if (l < 1.0) continue;
        CHECK((v[0] * dirs[i][0] + v[1] * dirs[i][1] + v[2] * dirs[i][2]) / l > 0.99);
    }
}

TEST("RWarpIn2 0x4dd47a: ship inside r → small circle r/2, arc on r, straight line; start P, end T, continuous") {
    const Vec3 c{0, 0, 3000};
    const WarpSphere o{c, 2000};
    const Vec3 p{-600, 0, 1500}, t{-200, 0, 20000};   // a ≈ 1616 ≤ r
    const auto w = sweep_arc(p, t, o);
    CHECK(dist3(w.front(), p) < 1e-6);
    CHECK(dist3(w.back(), t) < 1e-6);
    double max_step = 0, min_r = 1e30;
    for (size_t i = 1; i < w.size(); ++i) {
        max_step = std::max(max_step, dist3(w[i], w[i - 1]));
        min_r = std::min(min_r, dist3(w[i], c));
    }
    CHECK(max_step < 100);
    CHECK(min_r > dist3(p, c) - 1e-6);   // not the replacement way: the straight line would come close to C at ≈ 580
}

TEST("RWarpIn2 0x4deb13: replacement way straight without ramp if the target lies inside the sphere (r ≥ b)") {
    const Vec3 p{0, 0, 0}, t{0, 0, 10000}, d{0, 0, 1};
    Vec3 w, dir;
    double prof = 0;
    warp_in_arc(p, t, d, 10000, {{0, 0, 9000}, 1500}, 0.05, w, dir, prof);
    double ref = 0;
    profile_position(ref, -10000, 0.05, 0, 600000, 20000);
    CHECK(prof == ref && w[0] == 0 && w[1] == 0 && std::abs(w[2] - (ref + 10000)) < 1e-9 && dir[2] == 1.0);
}

TEST("RWarpIn2 0x4dd04d: warp_in_step takes the arc only on a hit in the tube") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    WarpInState a, b;
    const Vec3 p{0, 0, 0}, t{0, 0, 20000};
    const WarpInStep straight = warp_in_step(a, p, id, t, t, 0.5, {{{5000, 0, 10000}, 2000}});
    const WarpInStep arc = warp_in_step(b, p, id, t, t, 0.5, {{{300, 0, 10000}, 2000}});
    CHECK(straight.want[0] == 0 && straight.want[1] == 0);
    CHECK(arc.want[0] < 0);
}

TEST("Frame 0x57af30/0x57aed0: Mᵀ·v and M·v (row form), there and back equal") {
    const Mat3 m{0, 0, 1, 0, 1, 0, -1, 0, 0};   // column 2 = (1, 0, 0)
    const auto o = frame_offset(m, {1, 2, 3});
    CHECK(o[0] == -3 && o[1] == 2 && o[2] == 1);   // x' = m0·1 + m3·2 + m6·3
    const auto w = frame_apply(m, {1, 2, 3});
    CHECK(w[0] == 3 && w[1] == 2 && w[2] == -1);   // x' = m0·1 + m1·2 + m2·3
    const auto b = frame_apply(m, o);
    CHECK(b[0] == 1 && b[1] == 2 && b[2] == 3);
    // warp 0x53fbc0 → 0x53fee0: new rotation = unit → the offset stays preserved in world space as Mᵀ·(target − own)
    const auto id = frame_apply({1, 0, 0, 0, 1, 0, 0, 0, 1}, o);
    CHECK(id == o);
}

TEST("0x57b4f0/0x57d400(2, 1, 0, 1): forward to the target, up in the vertical plane (world y), rotation matrices 0x57b2a0/0x57b310/0x57b380") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // single step around y (i = 1, j = 2): target right front → yaw by +45°, M·R_y
    Mat3 m = id;
    turn_axis_toward(m, {0, 0, 0}, {5, 0, 5}, 1, 2);
    const float c45 = float(std::cos(double(float(std::atan2(5.0, 5.0)))));
    CHECK(m[0] == double(c45) && m[8] == double(c45) && m[2] > 0.7 && m[6] < -0.7);
    // i = j and target on axis i: unchanged
    m = id;
    turn_axis_toward(m, {0, 0, 0}, {5, 0, 5}, 2, 2);
    CHECK(m == id);
    turn_axis_toward(m, {0, 0, 0}, {0, 7, 0}, 1, 2);   // l[2] = l[0] = 0
    CHECK(m == id);
    // warp approach: target exactly ahead → unit stays
    m = id;
    point_axes(m, {0, 0, -400000}, {0, 0, 0}, 2, 1, 0, 1);
    CHECK(m == id);
    // target behind (start clamp −4194303 behind an end position further back) → rotated around y by π
    m = id;
    point_axes(m, {0, 0, -4194303}, {0, 0, -9000000}, 2, 1, 0, 1);
    CHECK(std::abs(m[8] + 1.0) < 1e-6 && std::abs(m[4] - 1.0) < 1e-6);
    // slanted target: column 2 points there, column 0 level, column 1 with positive y
    m = id;
    const Vec3 p{100, 200, 300}, t{-3000, 5000, 9000};
    point_axes(m, p, t, 2, 1, 0, 1);
    Vec3 d{t[0] - p[0], t[1] - p[1], t[2] - p[2]};
    const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    CHECK(std::abs(m[2] - d[0] / l) < 1e-5 && std::abs(m[5] - d[1] / l) < 1e-5 && std::abs(m[8] - d[2] / l) < 1e-5);
    CHECK(std::abs(m[3]) < 1e-5 && m[4] > 0.0);
}

TEST("Entry order of the bodies (0x535f1a/0x535fb0): suns first, then planets, the rest behind") {
    std::vector<sfa::data::Body> b(4);
    b[0].kind = sfa::data::BodyKind::Planet; b[1].kind = sfa::data::BodyKind::Sun;
    b[2].kind = sfa::data::BodyKind::Moon; b[3].kind = sfa::data::BodyKind::Planet;
    CHECK(sfa::game::body_record_order(b) == std::vector<int>({1, 0, 3, 2}));
}
