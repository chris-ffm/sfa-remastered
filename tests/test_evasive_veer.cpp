#include "game/ai_steer.hpp"
#include "game/combat.hpp"
#include "test.hpp"

#include <cmath>
#include <numbers>
#include <algorithm>

using namespace sfa::game;

namespace {
bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) <= eps; }
// target rotation with forward axis (column 2) = +x; the backward axis −x gives U = (−1, 0, 0)
const Mat3 kTargetRot{0, 0, 1, 0, 1, 0, -1, 0, 0};
} // namespace

TEST("Arc profile 0x47b930: brake to u, arc at u, accelerate to vmax") {
    double x = 0;
    // u = 10, vmax = 20, a1 = a2 = 10, arc 100: braking distance −15 (time 1), run up 15 (time 1), arc time 10
    CHECK(!profile_position_arc(x, 50, 1, 100, 10, 20, 10, 10) && x == 60.0);          // on the arc: u·τ'
    CHECK(!profile_position_arc(x, -15, 1, 100, 10, 20, 10, 10) && x == 0.0);          // τ = −1, τ' = 0
    CHECK(profile_position_arc(x, -35, 0.5, 100, 10, 20, 10, 10) && x == -25.0);       // before braking: τ = −2, τ' = −1.5
    CHECK(profile_position_arc(x, -15, 0.5, 100, 10, 20, 10, 10) && x == -6.25);       // braking: (u − 0.5·a1·τ')·τ'
    CHECK(!profile_position_arc(x, 100, 0.5, 100, 10, 20, 10, 10) && x == 106.25);     // run up after the arc
    CHECK(!profile_position_arc(x, 115, 1, 100, 10, 20, 10, 10) && x == 135.0);        // after that at vmax
    CHECK(profile_position_arc(x, -3, 1, 100, 10, 0, 10, 10) && x == -3.0);            // vmax ≤ 0
    CHECK(!profile_position_arc(x, 3, 2, 100, 10, 20, 0, 10) && x == 43.0);            // a1 = 0: x0 + vmax·t
    double y = 0;
    profile_position(y, -50, 1, 10, 20, 10);
    profile_position_arc(x, -50, 1, 100, 10, 20, 10, 0);                               // a2 ≤ 0 → 0x47b610
    CHECK(x == y);
}

TEST("REvasiveVeer 0x4cd800: arc directly, straight on with a flag, end beyond 4000/6000") {
    const double th = std::numbers::pi * 0.5;
    EvasiveVeerState st;
    // first step: Ê = (0,0,1), U = (−1,0,0); p = 0, q = 500 − 1000 < 0 → arc directly, φ0 = 0, arc profile from 0: 100 far
    auto r = evasive_veer_step(st, {0, 0, 0}, {0, 0, 1000}, kTargetRot, 1000, th, 100, 500, 1, 200, 50, false);
    CHECK(!st.first && st.e == (Vec3{0, 0, 1}) && near(st.u[0], -1));
    CHECK(near(r.pos[0], -1000 * (1 - std::cos(0.1))) && near(r.pos[2], 1000 * std::sin(0.1)) && near(r.pos[1], 0));
    CHECK(near(r.dir[0], -std::sin(0.1)) && near(r.dir[2], std::cos(0.1)));
    CHECK(r.status == 3 && !st.straight && near(r.side[0], -1));
    // far out to the side: p = 3000 ≥ (1 − cos θ)·d → straight on, x0 = 2000, run up profile: 2000 → 2200
    r = evasive_veer_step(st, {-3000, 0, 1000}, {0, 0, 1000}, kTargetRot, 1000, th, 100, 500, 1, 200, 50, false);
    CHECK(st.straight && near(r.pos[0], -3200, 1e-6) && near(r.pos[2], 1000, 1e-6) && near(r.dir[0], -1));
    // the flag stays: straight on even back at the starting point; distance 5000 > 4000 → done, with cloak (6000) not
    r = evasive_veer_step(st, {0, 0, -4000}, {0, 0, 1000}, kTargetRot, 1000, th, 100, 500, 1, 200, 50, false);
    CHECK(near(r.dir[0], -1) && r.status == 1);
    r = evasive_veer_step(st, {0, 0, -4000}, {0, 0, 1000}, kTargetRot, 1000, th, 100, 500, 1, 200, 50, true);
    CHECK(r.status == 3);
}

TEST("REvasiveVeer 0x4cdf6b: outside the turning circle first on the tangent") {
    const double th = std::numbers::pi * 0.5;
    EvasiveVeerState st;
    evasive_veer_step(st, {0, 0, 0}, {0, 0, 1000}, kTargetRot, 1000, th, 100, 500, 1, 200, 50, false);
    // p = −500 < 0, |C − P| = |(−1500, 0, 3500)| > d → tangent; run up profile from x0 < 0: u·dt = 100 far
    const Vec3 p{500, 0, -3000};
    const auto r = evasive_veer_step(st, p, {0, 0, 1000}, kTargetRot, 1000, th, 100, 500, 1, 200, 50, false);
    const Vec3 m{r.pos[0] - p[0], r.pos[1] - p[1], r.pos[2] - p[2]};
    CHECK(near(std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), 100, 1e-6));
    // the flight direction touches the circle around C = (−1000, 0, 500) with radius d
    const Vec3 cp{-1000 - p[0], 0 - p[1], 500 - p[2]};
    const double along = cp[0] * r.dir[0] + cp[1] * r.dir[1] + cp[2] * r.dir[2];
    const Vec3 perp{cp[0] - r.dir[0] * along, cp[1] - r.dir[1] * along, cp[2] - r.dir[2] * along};
    CHECK(near(std::sqrt(perp[0] * perp[0] + perp[1] * perp[1] + perp[2] * perp[2]), 1000, 1e-6) && along > 0);
}

TEST("RCantGetAwayFrom 0x4b9d80: ring of 10 distances, flight failed at top speed without gaining distance") {
    const Vec3 own{0, 0, 0}, target{1000, 0, 0}, away{-1, 0, 0}, toward{1, 0, 0};
    CantGetAwayState st;
    int r = 0;
    for (int i = 0; i < 9; ++i) r = cant_get_away_step(st, own, away, target, 0.1, 500, 500);
    CHECK(r == 3);                                                 // entry 9 still 0: span 1000 per 0.8 s
    CHECK(cant_get_away_step(st, own, away, target, 0.1, 500, 500) == 2);   // ring full, span 0, stern to the target
    CHECK(st.index == 0);
    CHECK(cant_get_away_step(st, own, toward, target, 0.1, 500, 500) == 3); // bow to the target
    CHECK(cant_get_away_step(st, own, away, target, 0.1, 500, 499) == 3);   // Knotentempo ≠ vmax

    CantGetAwayState run;                                          // distance grows 100 per 0.1 s: 1000/s ≥ 50
    for (int i = 0; i < 12; ++i) r = cant_get_away_step(run, own, away, {1000.0 + 100.0 * i, 0, 0}, 0.1, 500, 500);
    CHECK(r == 3);
    CantGetAwayState slow;                                         // 4 per 0.1 s: 40/s < 50
    for (int i = 0; i < 12; ++i) r = cant_get_away_step(slow, own, away, {1000.0 + 4.0 * i, 0, 0}, 0.1, 500, 500);
    CHECK(r == 2);
}

TEST("RWithinRange 0x4b9a60: 1 only strictly inside the distance, otherwise 3") {
    const Vec3 own{100, 0, 0};
    CHECK(within_range_step(own, {100, 1500, 2000}, 2500.0) == 3);   // exactly 2500: not inside
    CHECK(within_range_step(own, {100, 1500, 1999}, 2500.0) == 1);
    CHECK(within_range_step(own, {3000, 0, 0}, 2500.0) == 3);
}

TEST("RSpinAt 0x4ecae0: desired v 0, desired ω.y = π/6, correction around P̂ × Δ̂ with the profile step, w = smaller angular acceleration") {
    sfa::data::ShipDef d;
    d.max_angular_acceleration = {3.0, 2.0, 9.0};
    const double w = double(float(2.0 * kShpAccScale));   // min(+0x2e8, +0x2ec)
    FlightState s;
    s.target_vel = {5.0f, 6.0f, 7.0f};
    s.target_ang = {1.0f, 1.0f, 1.0f};
    const double dt = 0.05;
    spin_at_step(s, d, {300.0, 0.0, 400.0}, dt);   // target in the x-z plane: no correction
    CHECK(s.target_vel[0] == 0.0f && s.target_vel[1] == 0.0f && s.target_vel[2] == 0.0f);
    CHECK(s.target_ang[0] == 0.0f && s.target_ang[2] == 0.0f);
    CHECK(s.target_ang[1] == float(3.141592653589793 * 0.16666666666666666));
    const double a = 0.6;   // target 0.6 rad above the nose: axis (−1, 0, 0)
    spin_at_step(s, d, {0.0, 1000.0 * std::sin(a), 1000.0 * std::cos(a)}, dt);
    double x = 0.0;
    profile_position(x, -a, dt, 0.0, w, w);
    const double th = x + a;
    CHECK(th > 0.01);
    CHECK(near(double(s.target_ang[0]), -th / dt, 1e-4) && s.target_ang[2] == 0.0f);
    // yawed by 90° (column 0 = (0,0,−1), column 2 = (1,0,0)), target above the new nose: axis (0,0,1) in world coordinates,
    // in ship space again (−1,0,0) (axis·column 0, axis·column 2)
    s.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};
    spin_at_step(s, d, {1000.0 * std::cos(a), 1000.0 * std::sin(a), 0.0}, dt);
    CHECK(near(double(s.target_ang[0]), -th / dt, 1e-4) && std::fabs(double(s.target_ang[2])) < 1e-6);
}

TEST("View check 0x470800: |view · direction to the target| < 0.3") {
    const Vec3 f{0, 0, 1}, own{0, 0, 0};
    CHECK(!sideways_to(f, own, {0, 0, 500}));        // ahead
    CHECK(!sideways_to(f, own, {0, 0, -500}));       // behind (fabs)
    CHECK(sideways_to(f, own, {500, 0, 0}));         // across
    CHECK(sideways_to(f, own, {1000, 0, 290}));      // cos ≈ 0,2788
    CHECK(!sideways_to(f, own, {1000, 0, 320}));     // cos ≈ 0,3048
    CHECK(sideways_to(f, own, own));                 // length 0 → zero vector → 0
}

TEST("FindRootViaNewtonRaphson 0x47a810 and spiral distance 0x4b63c0") {
    using namespace sfa::game;
    auto sq = [](double x, double& f, double& df) { f = x * x; df = 2 * x; };
    double r = -1;
    CHECK(find_root_newton(sq, 2.0, 0.0, 2.0, 1e-12, r) && std::abs(r - std::sqrt(2.0)) < 1e-9);
    CHECK(find_root_newton(sq, 2.0, 2.0, 0.0, 1e-12, r) && std::abs(r - std::sqrt(2.0)) < 1e-9);   // fl > fh: sides swapped
    r = -1;
    CHECK(!find_root_newton(sq, 2.0, 2.0, 3.0, 1e-12, r) && r == -1);   // both > 0: warning, out stays
    SpiralCurve c;
    c.sa = std::sin(std::numbers::pi / 7); c.sb = std::sin(std::numbers::pi / 9); c.k = 2 * std::numbers::pi / 1000;
    c.p0 = {10, -20, 300};
    double f0, d0, f1, d1;
    c.dist2(400, f0, d0);
    c.dist2(400 + 1e-4, f1, d1);
    CHECK(std::abs((f1 - f0) / 1e-4 - d0) < 1e-2 * std::max(1.0, std::abs(d0)));   // derivative exact
    const Vec3 p = c.point(400, c.k);
    CHECK(std::abs(std::hypot(p[0], p[1], p[2]) - 400) < 1e-9);   // |point(s)| = s
}

TEST("RFlySpiralFrom 0x4b64c0: step by dt·vmax along the spiral, axis carried forward") {
    using namespace sfa::game;
    const double a = std::numbers::pi / 7, b = std::numbers::pi / 9;
    const Vec3 po{0, 0, 0}, pt{0, 0, 1000}, ax{1, 0, 0};
    Vec3 st{0, 0, 0};
    // dt·vmax = 0: s = L, the path point falls onto the own ship
    const auto z = fly_spiral_step(st, ax, po, pt, 0.05, 0, a, b, 1000);
    CHECK(std::hypot(z.pos[0], z.pos[1], z.pos[2]) < 1e-9);
    CHECK(std::hypot(st[0], st[1], st[2]) > 0.5);   // axis set
    // dt·vmax = 15: distance to the own ship 15, further from the target than before
    Vec3 s2{0, 0, 0};
    const auto o = fly_spiral_step(s2, ax, po, pt, 0.05, 300, a, b, 1000);
    CHECK(std::abs(std::hypot(o.pos[0], o.pos[1], o.pos[2]) - 15) < 1e-6);
    CHECK(std::hypot(o.pos[0] - pt[0], o.pos[1] - pt[1], o.pos[2] - pt[2]) > 1000);
    CHECK(std::abs(std::hypot(o.dir[0], o.dir[1], o.dir[2]) - 1) < 1e-12);
    // stored axis ≠ 0 → the parameter is not read any more
    Vec3 s3 = s2;
    const auto p1 = fly_spiral_step(s3, ax, po, pt, 0.05, 300, a, b, 1000);
    Vec3 s4 = s2;
    const auto p2 = fly_spiral_step(s4, Vec3{0, 1, 0}, po, pt, 0.05, 300, a, b, 1000);
    CHECK(p1.pos == p2.pos);
}

TEST("Ring 0x471fd0/0x472040 and RPrepareFlybyApproachC 0x4b77f0") {
    ClosingRing ring;
    double eta = 0;
    ring.push(10, 1);
    CHECK(!ring.eta(eta) && eta == 1e30);                       // one entry: S = 0
    ring.push(8, 1);
    CHECK(ring.eta(eta) && std::fabs(eta - 4.0) < 1e-12);       // Rate (10 − 8)/1 = 2, 8/2
    for (double v : {6.0, 4.0, 2.0, 0.0}) ring.push(v, 1);      // sixth entry: head 1, slot 0
    CHECK(ring.head == 1 && ring.count == 5 && ring.val[0] == 0.0);
    CHECK(ring.eta(eta) && eta == 0.0);                         // (8 − 0)/4 = 2, 0/2
    ring.push(7, 1);                                            // remaining distance grows (6 → 7): rate ≤ 0 → 1e30
    CHECK(ring.head == 2 && ring.val[1] == 7.0);
    CHECK(!ring.eta(eta) && eta == 1e30);

    auto arc = [](double d) { return d * 0.5; };
    const Vec3 tp{100, 200, 300};
    // α < β (β = π/2): first arc on the circle of radius L around the target, direction tangential
    {
        ClosingRing r;
        const PrepareFlybyStep st = prepare_flyby_step(r, {0, 0, 5}, {1100, 200, 300}, tp, 0.05, 200, 50, arc);
        const Vec3 q{st.pos[0] - tp[0], st.pos[1] - tp[1], st.pos[2] - tp[2]};
        CHECK(st.status == 3 && r.count == 1);
        CHECK(std::fabs(std::hypot(q[0], q[1], q[2]) - 1000.0) < 1e-6);
        CHECK(std::fabs(q[0] * st.dir[0] + q[1] * st.dir[1] + q[2] * st.dir[2]) < 1e-6);
        const double al = std::numbers::pi * 0.1, sa = std::sin(al), rr = sa / (1 + sa) * 1000.0;
        CHECK(std::fabs(r.val[0] - ((std::numbers::pi / 2 - al) * 1000.0 + (std::numbers::pi / 2 + al) * rr)) < 1e-9);   // G + A
        CHECK(std::isfinite(st.eta));
    }
    // α ≥ β (β ≈ 0.0997): arc around K = P_t + C·ρ with radius ℓ, remaining way ℓγ (recalculated independently)
    {
        ClosingRing r;
        const PrepareFlybyStep st = prepare_flyby_step(r, {0, 0, 2}, {150, 200, 800}, tp, 0.05, 200, 50, arc);
        const Vec3 k{229.27985788310738, 200.0, 697.882490295196};
        CHECK(st.status == 3 && std::fabs(r.val[0] - 117.72711392812052) < 1e-9);
        CHECK(std::fabs(std::hypot(st.pos[0] - k[0], st.pos[1] - k[1], st.pos[2] - k[2]) - 129.27985788310738) < 1e-6);
        CHECK(std::fabs(std::hypot(st.dir[0], st.dir[1], st.dir[2]) - 1.0) < 1e-9);
    }
    // carried along (own position ← Q per step): both start positions end on the line along −P̂ with result 1
    for (const Vec3& start : {Vec3{150, 200, 800}, Vec3{1100, 200, 300}}) {
        ClosingRing r;
        Vec3 own = start;
        PrepareFlybyStep st;
        int n = 0;
        for (; n < 20000 && st.status != 1; ++n) { st = prepare_flyby_step(r, {0, 0, 2}, own, tp, 0.05, 200, 50, arc); own = st.pos; }
        CHECK(st.status == 1 && n < 1000);
        CHECK(std::fabs(st.pos[0] - 100) < 1e-9 && std::fabs(st.pos[1] - 200) < 1e-9 && st.pos[2] > 300);
        CHECK(std::fabs(st.dir[0]) < 1e-12 && std::fabs(st.dir[1]) < 1e-12 && st.dir[2] == -1.0);
        CHECK(st.eta > 0 && st.eta < 1);
    }
}

TEST("RFlyToAttackSite 0x4cfa30: tangent, arc around S, straight exit along U, inner case over the semicircle") {
    auto arc = [](double d) { return d * 0.5; };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    auto dot = [](const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    auto len = [&](const Vec3& a) { return std::sqrt(dot(a, a)); };
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const Vec3 tp{0, 0, 0}, s{200, 0, 1000};   // Q̂ = (0, 0, 1), U = (1, 0, 0), S = T + Q̂·1000 + U·200
    // r ≤ d, dt = 0: profile stays at −g → position E, direction to the tangent point K (|K − S| = r, (K − S)·(K − E) = 0)
    {
        ClosingRing r;
        const Vec3 e{500, 0, -3000};
        const FlyToAttackSiteStep st = fly_to_attack_site_step(r, {0, 0, 2}, id, e, tp, 1000, 200, 0.0, 300, 50, arc);
        CHECK(len(sub(st.pos, e)) < 1e-9 && st.status == 3);
        const Vec3 h = sub(e, s);
        const double g = std::sqrt(dot(h, h) - 200.0 * 200.0);          // tangent length
        const Vec3 k{e[0] + st.dir[0] * g, e[1] + st.dir[1] * g, e[2] + st.dir[2] * g};
        CHECK(std::fabs(len(sub(k, s)) - 200.0) < 1e-6 && std::fabs(dot(sub(k, s), sub(k, e))) < 1e-6);
        CHECK(std::fabs(len(st.dir) - 1.0) < 1e-12);
        CHECK(r.count == 1 && r.val[0] > g);                             // Rest = (π − θ)·r + g
    }
    // carried along: result 1 only after the arc, then the position leaves along U (x axis) from S − Q̂·r = (200, 0, 800)
    {
        ClosingRing r;
        Vec3 own{500, 0, -3000};
        FlyToAttackSiteStep st;
        int n = 0;
        for (; n < 20000 && st.status != 1; ++n) { st = fly_to_attack_site_step(r, {0, 0, 2}, id, own, tp, 1000, 200, 0.05, 300, 50, arc); own = st.pos; }
        CHECK(st.status == 1 && n > 10 && n < 2000);
        CHECK(std::fabs(st.pos[1]) < 1e-9 && std::isfinite(st.eta));
        CHECK(std::fabs(len(sub(st.pos, s)) - 200.0) < 20.0);           // ends at the circle (angle around S falls below its own)
    }
    // d < r: dt·vr < 2hψ → position on the semicircle with radius h = r/2 around K2 (E itself lies on it)
    {
        ClosingRing r;
        const Vec3 e{250, 0, 1050};                                     // d ≈ 70,7 < 200
        const FlyToAttackSiteStep st = fly_to_attack_site_step(r, {0, 0, 1}, id, e, tp, 1000, 200, 0.05, 300, 50, arc);
        const Vec3 h = sub(e, s);
        const double d = len(h), psi = std::acos(d / 200.0);
        CHECK(0.05 * arc(200.0) < 100.0 * psi * 2.0);                   // condition of the branch
        // centre K2 lies on the perpendicular bisector of S and E at distance h from both
        CHECK(std::fabs(len(sub(st.pos, e)) - 0.05 * arc(200.0)) < 0.1);  // chord length ≈ arc length dt·vr
        CHECK(std::fabs(len(st.dir) - 1.0) < 1e-9);
        CHECK(r.count == 1 && r.val[0] >= 0.0);
    }
    // attack direction in target space: rotation M acts like a previously rotated P
    {
        const Mat3 m{0, 0, -1, 0, 1, 0, 1, 0, 0};
        ClosingRing r1, r2;
        const Vec3 e{-3000, 100, 400};
        const FlyToAttackSiteStep a = fly_to_attack_site_step(r1, {0, 0, 1}, m, e, tp, 1000, 200, 0.05, 300, 50, arc);
        const FlyToAttackSiteStep b = fly_to_attack_site_step(r2, mat_vec(m, {0, 0, 1}), id, e, tp, 1000, 200, 0.05, 300, 50, arc);
        CHECK(len(sub(a.pos, b.pos)) < 1e-9 && len(sub(a.dir, b.dir)) < 1e-12 && a.status == b.status);
    }
}

TEST("RStickToAttackSite 0x4d16b0: tangent, arc up to π, attack point, then straight at the target, wish to decloak") {
    auto arc = [](double d) { return d * 0.5; };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    auto dot = [](const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    auto len = [&](const Vec3& a) { return std::sqrt(dot(a, a)); };
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const Vec3 tp{0, 0, 0}, s{200, 0, 1000};   // Q̂ = (0, 0, 1), U = (1, 0, 0), S = T + Q̂·1000 + U·200, attack point (0, 0, 1000)
    // r ≤ d, dt = 0: position E, direction to the tangent point; rest > 3500 → no wish to decloak despite cloaking device
    {
        const Vec3 e{500, 0, -3000};
        const StickToAttackSiteStep st = stick_to_attack_site_step({0, 0, 2}, id, e, tp, 1000, 200, 0.0, 300, 50, true, arc);
        CHECK(len(sub(st.pos, e)) < 1e-9 && st.status == 3 && !st.uncloak);
        const double g = std::sqrt(dot(sub(e, s), sub(e, s)) - 200.0 * 200.0);
        const Vec3 k{e[0] + st.dir[0] * g, e[1] + st.dir[1] * g, e[2] + st.dir[2] * g};
        CHECK(std::fabs(len(sub(k, s)) - 200.0) < 1e-6 && std::fabs(dot(sub(k, s), sub(k, e))) < 1e-6);
    }
    // rest ≤ 3500 ([0x5a7460]): wish to decloak only with a cloaking device (+0x368)
    {
        const Vec3 e{500, 0, -1000};
        CHECK(stick_to_attack_site_step({0, 0, 1}, id, e, tp, 1000, 200, 0.05, 300, 50, true, arc).uncloak);
        CHECK(!stick_to_attack_site_step({0, 0, 1}, id, e, tp, 1000, 200, 0.05, 300, 50, false, arc).uncloak);
    }
    // carried along: result 1 only behind the attack point, position on the axis T + Q̂·t, direction −Q̂
    {
        Vec3 own{500, 0, -3000};
        StickToAttackSiteStep st;
        int n = 0;
        for (; n < 20000 && st.status != 1; ++n) { st = stick_to_attack_site_step({0, 0, 2}, id, own, tp, 1000, 200, 0.05, 300, 50, false, arc); own = st.pos; }
        CHECK(st.status == 1 && n > 10 && n < 5000);
        CHECK(std::fabs(st.pos[0]) < 1e-6 && std::fabs(st.pos[1]) < 1e-9 && st.pos[2] <= 1000.0 && st.pos[2] > 900.0);
        CHECK(len(sub(st.dir, Vec3{0, 0, -1})) < 1e-12);
    }
    // d < r: wish to decloak always with a cloaking device; short step on the semicircle (radius r/2), chord ≈ dt·vr
    {
        const Vec3 e{250, 0, 1050};
        const StickToAttackSiteStep st = stick_to_attack_site_step({0, 0, 1}, id, e, tp, 1000, 200, 0.05, 300, 50, true, arc);
        CHECK(st.uncloak && st.status == 3);
        CHECK(std::fabs(len(sub(st.pos, e)) - 0.05 * arc(200.0)) < 0.1);
        CHECK(std::fabs(len(st.dir) - 1.0) < 1e-9);
    }
    // attack direction in target space
    {
        const Mat3 m{0, 0, -1, 0, 1, 0, 1, 0, 0};
        const Vec3 e{-3000, 100, 400};
        const StickToAttackSiteStep a = stick_to_attack_site_step({0, 0, 1}, m, e, tp, 1000, 200, 0.05, 300, 50, false, arc);
        const StickToAttackSiteStep b = stick_to_attack_site_step(mat_vec(m, {0, 0, 1}), id, e, tp, 1000, 200, 0.05, 300, 50, false, arc);
        CHECK(len(sub(a.pos, b.pos)) < 1e-9 && len(sub(a.dir, b.dir)) < 1e-12 && a.status == b.status);
    }
}

TEST("Turning time 0x47e4e0 and firepower 0x4c3320") {
    using namespace sfa::game;
    const double pi = std::acos(-1.0);
    CHECK(std::abs(turn_profile_time(pi, 1, 2, 2) - (pi + 0.5)) < 1e-12);           // trapezium: (θ − 0.5)/1 + 0.5 + 0.5
    CHECK(std::abs(turn_profile_time(0.1, 1, 2, 2) - 2 * std::sqrt(0.05)) < 1e-12);  // triangle: 2·√(θ/a)
    CHECK(turn_profile_time(1, 0, 2, 2) == 1e30);
    const std::vector<ArcBank> ph{{true, 0}, {true, 4}, {false, 0}, {true, -1}, {true, 20}};
    CHECK(std::abs(arc_firepower(ph, {}, 10, 25, 0, 4) - 16) < 1e-12);   // (10 + 6 + 0) · 10 · 0,1
    CHECK(std::abs(arc_firepower(ph, {}, 10, 25, 0, 8) - 10) < 1e-12);
    CHECK(std::abs(arc_firepower(ph, {}, 10, 25, 0, 0) - 26) < 1e-12);
    const std::vector<ArcBank> tb{{true, 0}, {true, 0}};
    CHECK(std::abs(arc_firepower({}, tb, 10, 25, 0, 4) - 25) < 1e-12);   // stock 0: first tube still counts
    CHECK(std::abs(arc_firepower({}, tb, 10, 25, 2, 4) - 50) < 1e-12);
    CHECK(arc_firepower({}, tb, 10, 25, 2, 8) == 0);
}

TEST("RTractorFight1 0x4c34c0: kind by firepower, reassessment after a limit") {
    using namespace sfa::game;
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const Vec3 o{0, 0, 0};
    TractorFight1State st;
    // stronger in front (26 > E = 8.75, rear 10): kind 1, towards the target; θ = 0 → limit max(2, 0) + 10
    auto a = tractor_fight1_step(st, o, id, {0, 0, 1000}, id, 0.05, 300, 26, 10, 35, 4, 2);
    CHECK(st.mode == 1 && st.limit == 12 && st.counter == 0);
    CHECK(std::abs(a.dir[2] - 1) < 1e-12 && std::abs(a.pos[2] - 15) < 1e-9);
    for (int k = 0; k < 12; ++k) tractor_fight1_step(st, o, id, {0, 0, 1000}, id, 0.05, 300, 0, 50, 35, 4, 2);
    CHECK(st.mode == 1 && st.counter == 12);   // counter runs, kind stays despite different firepower
    // stronger at the rear: kind 2, away from the target; cos θ < 0 → desired direction directly
    auto b = tractor_fight1_step(st, o, id, {0, 0, 1000}, id, 0.05, 300, 0, 50, 35, 4, 2);
    CHECK(st.mode == 2 && st.counter == 0 && b.dir[2] == -1);
    // both weak (E ≥ front and rear): kind 3, across the nose of the target; θ = π/2, trapezoid (π/2 − 0.06125)/0.35 + 0.35 → 4 + 10
    TractorFight1State s3;
    auto c = tractor_fight1_step(s3, o, id, {1000, 0, 0}, id, 0.05, 300, 0, 0, 35, 1, 2);
    CHECK(s3.mode == 3 && s3.limit == 14);
    CHECK(std::abs(c.dir[0] + 1) < 1e-9 && std::abs(c.dir[2]) < 1e-9);
    // without rotation values 1e30 → ftol 0x80000000 + 10: every step assesses anew
    TractorFight1State s4;
    tractor_fight1_step(s4, o, id, {0, 0, 1000}, id, 0.05, 300, 26, 10, 35, 0, 0);
    CHECK(s4.limit == INT32_MIN + 10);
}

TEST("REvasiveDive 0x4ccdd0: approach at vmax, cloak waiting time throttles, end near the stop distance") {
    using namespace sfa::game;
    const Vec3 o{0, 0, 0}, t{10000, 0, 0}, still{0, 0, 0};
    // without cloak (w = 0): cruise at vmax, 300 · 0.05 = 15 further, running
    auto a = evasive_dive_step(o, t, still, 2000, 100, 0.05, 300, 50, 0, true);
    CHECK(std::abs(a.pos[0] - 15) < 1e-9 && a.dir[0] == 1 && a.status == 3);
    // w = 100: g = 8000 / 100,4 < vmax → vmax = g
    auto b = evasive_dive_step(o, t, still, 2000, 0, 0.05, 300, 50, 100, false);
    CHECK(std::abs(b.pos[0] - 8000.0 / 100.4 * 0.05) < 1e-9 && b.status == 3);
    // target comes fast towards: g ≤ 0 → flag, done
    auto c = evasive_dive_step(o, t, Vec3{-4000, 0, 0}, 2000, 0, 0.05, 300, 50, 2, false);
    CHECK(c.status == 1);
    // first step closer than R + 1000 → done at once; later the same distance keeps running
    CHECK(evasive_dive_step(o, Vec3{2900, 0, 0}, still, 2000, 0, 0.05, 300, 50, 0, true).status == 1);
    CHECK(evasive_dive_step(o, Vec3{2900, 0, 0}, still, 2000, 0, 0.05, 300, 50, 0, false).status == 3);
    // within R → done
    CHECK(evasive_dive_step(o, Vec3{1500, 0, 0}, still, 2000, 0, 0.05, 300, 50, 0, false).status == 1);
}

TEST("REvasiveDive waiting time 0x471e70: frame count 0x471e30 · dt, surcharge until recloaking at flag 2/4") {
    const double dt = 0.05;
    CHECK(evasive_dive_wait(false, 0, 0.f, 10.f, 0.f, dt) == 0.0);              // without "Cloak" (+0x368) → 0 frames, no surcharge without flag 2/4
    CHECK(evasive_dive_wait(true, 0x10, 0.f, 10.f, 0.f, dt) == 0.0);            // flag 0x10 (fully visible) → 0 frames
    CHECK(evasive_dive_wait(true, 0x10, 1.f, 10.f, 0.f, dt) == 0.0);
    CHECK(near(evasive_dive_wait(true, 4, 0.f, 10.f, 12.f, dt), 76 * dt));      // trunc((0.95 − 0) · 80) = 76; minimum time reached
    CHECK(near(evasive_dive_wait(true, 4, 0.f, 10.f, 3.f, dt), 76 * dt + 7.0)); // + (10 − 3)
    CHECK(near(evasive_dive_wait(true, 8, 0.5f, 10.f, 3.f, dt), 36 * dt));      // trunc(0.45 · 80) = 36; flag 8 without surcharge
    CHECK(evasive_dive_wait(true, 8, 0.99f, 10.f, 3.f, dt) == 0.0);             // negative → 0 (max at 0x471e30)
}

TEST("FindEnemyTarget 0x4fdb30: without a near ship −1 without random, otherwise position of the first hit for all, random decides") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};   // forward (column 2) = +z
    Ran2 rng, ref;
    rng.next(-1); ref.next(-1);
    // pass 1: no axis below 50000 for all → −1, no draw from 0x47abe0
    CHECK(find_enemy_target({0, 0, 0}, id, {{60000, 0, 0}, {0, 0, 900000}}, 1e6, 50000, rng) == -1);
    CHECK(rng.next(0) == ref.next(0));
    // A lies far away (900000 in z), B near (z = 40000). pass 2 computes for A and B with B's position (0x4fdf28): the same
    // factor (d·f + 4) · r_near/|d| = 5 · 1.25; one draw per ship, the larger wins (tie → first).
    const double r1 = ref.next(0), r2 = ref.next(0);
    const int b = find_enemy_target({0, 0, 0}, id, {{0, 0, 900000}, {0, 0, 40000}}, 1e6, 50000, rng);
    CHECK(b == (r2 > r1 ? 1 : 0));
    CHECK(rng.next(0) == ref.next(0));   // exactly two draws
    // a ship outside r_far on all axes would drop out – with the position from pass 1 (< r_near) never: C is drawn too
    const double q1 = ref.next(0), q2 = ref.next(0), q3 = ref.next(0);
    const int c = find_enemy_target({0, 0, 0}, id, {{0, 0, 40000}, {2e6, 2e6, 2e6}, {3e6, 3e6, 3e6}}, 1e6, 50000, rng);
    const int want = q3 > std::max(q1, q2) ? 2 : (q2 > q1 ? 1 : 0);
    CHECK(c == want);
}

TEST("Collision check 0x47f8f0: contact, hit, moving apart, fly by, same speed") {
    const Vec3 o{0, 0, 0};
    SphereSweep c = sphere_sweep(o, {0, 0, 10}, 10, {0, 0, 15}, {0, 0, 0}, 10);   // D ≤ R
    CHECK(c.hit && c.set && c.gap == 0.0 && c.time == 0.0);
    c = sphere_sweep(o, {0, 0, 10}, 10, {0, 0, 100}, {0, 0, 0}, 10);   // frontal: (100 − √400)/10
    CHECK(c.hit && c.gap == 0.0 && near(c.time, 8.0));
    c = sphere_sweep(o, {0, 0, -10}, 10, {0, 0, 100}, {0, 0, 0}, 10);  // moving apart: gap D − R
    CHECK(!c.hit && c.set && near(c.gap, 80.0) && c.time == 0.0);
    c = sphere_sweep(o, {0, 0, 10}, 10, {50, 0, 100}, {0, 0, 0}, 10);  // past: smallest distance 50 − 20, time 100/10
    CHECK(!c.hit && near(c.gap, 30.0) && near(c.time, 10.0));
    c = sphere_sweep(o, {1, 0, 0}, 10, {0, 0, 100}, {1, 0, 0}, 10);    // |V_a − V_b| = 0: nothing set
    CHECK(!c.hit && !c.set);
}

TEST("Evasion direction 0x4ec480: weight 1 turns fully to the flight direction, otherwise Δ̂") {
    const Vec3 o{0, 0, 0}, dh{0, 0, 1}, fwd{1, 0, 0};
    // |V_a| = 20 (g = 1), hit after 0.589 s (h2 = 1), gap 0 (h1 = 1); n = (0, −√½, √½), F = −n at large turn limits
    Vec3 u = evade_direction(o, {0, 0, 20}, 10, {0, 0, 25}, {0, 10, 10}, 10, 0.05, 1e6, 1e6, fwd, dh);
    CHECK(near(u[0], 0.0, 1e-9) && near(u[1], std::sqrt(0.5), 1e-9) && near(u[2], -std::sqrt(0.5), 1e-9));
    u = evade_direction(o, {0, 0, 0.5}, 10, {0, 0, 25}, {0, 10, 10}, 10, 0.05, 1e6, 1e6, fwd, dh);   // |V_a| ≤ 1 → g = 0
    CHECK(u == dh);
    u = evade_direction(o, {0, 0, -20}, 10, {0, 0, 1000}, {0, 0, 0}, 10, 0.05, 1e6, 1e6, fwd, dh);   // gap 980 ≥ 2.5·R → h1 = 0
    CHECK(u == dh);
    bool unset = false;
    u = evade_direction(o, {0, 0, 20}, 10, {0, 0, 1000}, {0, 0, 20}, 10, 0.05, 1e6, 1e6, fwd, dh, &unset);   // same speed
    CHECK(unset && u == dh);
}

TEST("RStopAndFace 0x4ea600: too close → fall back after profile 0x47b610, otherwise stay") {
    const Vec3 o{0, 0, 0}, z{0, 0, 0}, fwd{0, 0, 1};
    StopAndFaceStep st = stop_and_face_step(o, z, 10, {0, 0, 1000}, z, 10, fwd, 500, 0.05, 100, 50, 1, 1);
    CHECK(st.pos == o && st.dir == (Vec3{0, 0, 1}) && !st.unset);
    // D = 100 < d = 500: x0 = −400, cruise speed 100 outside the braking distance 100 → x = −395, s = 5, desired = P_e − û·5
    st = stop_and_face_step(o, z, 10, {0, 0, 100}, z, 10, fwd, 500, 0.05, 100, 50, 1, 1);
    CHECK(near(st.pos[0], 0.0) && near(st.pos[1], 0.0) && near(st.pos[2], -5.0, 1e-9) && st.dir == (Vec3{0, 0, 1}));
}

TEST("Minimum lead 0x4ec9e0: desired point at least dt·w ahead of the ship in direction û") {
    Vec3 soll{0, 0, 1};
    min_lead({0, 0, 0}, soll, {0, 0, 1}, 0.05, 100);   // dt·w = 5 > p = 1 → 4 forward
    CHECK(near(soll[2], 5.0) && soll[0] == 0.0 && soll[1] == 0.0);
    soll = {0, 0, 10};
    min_lead({0, 0, 0}, soll, {0, 0, 1}, 0.05, 100);   // p = 10 ≥ 5 → unchanged
    CHECK(soll[2] == 10.0);
}

TEST("RStickToTargetShip 0x4d3200: too far → closer, too close → back, vmax' ≥ 10, done only on level 0 at D < 0.65·R") {
    const Vec3 o{0, 0, 0}, z{0, 0, 0}, fwd{0, 0, 1};
    // D = 10000 > R = 2000: x0 = −8000, Reisetempo 100 → x = −7995, s = 5
    StickToTargetStep st = stick_to_target_step(o, z, 10, {0, 0, 10000}, z, 10, fwd, 2000, 0.05, 100, 50, 1, 1, 0);
    CHECK(near(st.pos[2], 5.0) && st.pos[0] == 0.0 && st.dir == (Vec3{0, 0, 1}) && !st.done);
    // D = 1000 < R = 2000: x0 = −1000, x = −995, s = x0 − x = −5; the minimum lead 0x4ec9e0 (dt·0 = 0 > p = −5) pushes the desired point
    // back to p = 0: with a resting target the ship does not give way. D < 1300 → done on level 0, not on level 1
    st = stick_to_target_step(o, z, 10, {0, 0, 1000}, z, 10, fwd, 2000, 0.05, 100, 50, 1, 1, 0);
    CHECK(near(st.pos[2], 0.0) && st.done);
    st = stick_to_target_step(o, z, 10, {0, 0, 1000}, z, 10, fwd, 2000, 0.05, 100, 50, 1, 1, 1);
    CHECK(near(st.pos[2], 0.0) && !st.done);
    // target flees at 200: vmax' = max(10, 100 − 200) = 10, base = 200·dt = 10, s = 10·dt = 0.5 → 10.5; lead 0.55·200·dt = 5.5 < 10.5
    st = stick_to_target_step(o, z, 10, {0, 0, 10000}, {0, 0, 200}, 10, fwd, 2000, 0.05, 100, 50, 1, 1, 0);
    CHECK(near(st.pos[2], 10.5, 1e-9));
}

TEST("REvasiveEscape 0x4d52d0: nose away from the target → escape vector perpendicular, dir = normalised(d̂ + esc), interval in [a, b)") {
    const Mat3 back{-1, 0, 0, 0, 1, 0, 0, 0, -1};   // forward (column 2) = −z, target lies at +z
    const Vec3 zero{0, 0, 0}, acc{1, 1, 1};
    Ran2 rng;
    EvasiveEscapeState s;
    const auto st = evasive_escape_step(s, 40, 80, 50.0, zero, back, zero, zero, {0, 0, 100}, kTargetRot, zero, 0.05, 200.0, acc, acc, rng);
    CHECK(s.count == 0 && s.interval >= 40 && s.interval < 80);
    CHECK(near(s.esc[2], 0.0));                                               // w1, w2 ⟂ d̂ = −z
    const double k = std::tan(std::numbers::pi * 0.25);
    CHECK(std::fabs(s.esc[0]) <= k + 1e-12 && std::fabs(s.esc[1]) <= k + 1e-12);
    Vec3 want{s.esc[0], s.esc[1], -1.0};
    const double l = std::sqrt(want[0] * want[0] + want[1] * want[1] + 1.0);
    for (double& x : want) x /= l;
    CHECK(near(st.dir[0], want[0]) && near(st.dir[1], want[1]) && near(st.dir[2], want[2]));
    CHECK(near(st.pos[0], want[0] * 10.0) && near(st.pos[2], want[2] * 10.0));   // vmax · dt = 10
    CHECK(st.status == 1);                                                     // 100 > 50
    // second tick: counter 0 < interval → same escape vector
    const Vec3 esc = s.esc;
    const auto st2 = evasive_escape_step(s, 40, 80, 500.0, zero, back, zero, zero, {0, 0, 100}, kTargetRot, zero, 0.05, 200.0, acc, acc, rng);
    CHECK(s.count == 1 && s.esc == esc && st2.status == 3);
}

TEST("REvasiveEscape → 0x4d3fa0: nose to the target → turn away from the target by θmax, speed z until no approach") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const Vec3 zero{0, 0, 0}, p_t{10, 0, 100};
    const double dt = 0.05;
    const Vec3 aacc{1, 1, 0}, lacc{2, 2, 4};
    const auto t = turn_away_step(zero, id, zero, zero, p_t, zero, dt, aacc, lacc);
    const double tmax = (1.0 + 1.0) * dt * dt * 0.5;
    CHECK(near(std::acos(t.dir[2]), tmax, 1e-9));                             // θ* = θmax (speed 0: condition always met)
    const double l = std::sqrt(10.0 * 10.0 + 100.0 * 100.0);
    const double before = 100.0 / l, after = (t.dir[0] * 10.0 + t.dir[2] * 100.0) / l;
    CHECK(after < before);                                                     // away from the target
    // speed: x/y by ±2·dt, z the first step from 0.2 downwards with (V − V_t)·d̂ ≤ 0
    const double rel = (t.pos[0] * 10.0 + t.pos[2] * 100.0) / l;
    CHECK(rel <= 0.0);
    CHECK(std::fabs(t.pos[1]) > 0.0);
    // without acceleration z: no search run, V = M*·v
    const auto t0 = turn_away_step(zero, id, zero, zero, p_t, zero, dt, aacc, {0, 0, 0});
    CHECK(near(t0.pos[0], 0) && near(t0.pos[1], 0) && near(t0.pos[2], 0));
    // through evasive_escape_step: own nose +z, target ahead → F_e·d̂ = −cos < cos 0.6π → auxiliary step
    Ran2 rng;
    EvasiveEscapeState s;
    const auto st = evasive_escape_step(s, 40, 80, 5000.0, zero, id, zero, zero, p_t, kTargetRot, zero, dt, 200.0, aacc, lacc, rng);
    CHECK(st.dir == t.dir && st.pos == t.pos && st.status == 3);
}

TEST("RDiveToSide 0x4d6130: side from target column 2, tangent point P_t + E·r, within r side directly and result 1") {
    const Mat3 m_t{0, 0, 1, 0, 1, 0, -1, 0, 0};   // column 2 = (1, 0, 0)
    Vec3 side{0, 0, 0};
    const auto a = dive_to_side_step(side, 600.0, {0, 0, 0}, {0, 0, 1000}, m_t, 0.1, 100.0);
    CHECK(side[0] == -1.0 && side[1] == 0.0 && side[2] == 0.0);   // −perp_unit(d̂, column 2) → rule+0x2c
    // E = b rotated by d̂ × b by asin(0.6) = (−0.8, 0, −0.6); target (−480, 0, 640), distance 800
    CHECK(std::fabs(a.dir[0] + 0.6) < 1e-12 && std::fabs(a.dir[1]) < 1e-12 && std::fabs(a.dir[2] - 0.8) < 1e-12);
    CHECK(std::fabs(a.pos[0] + 6.0) < 1e-9 && std::fabs(a.pos[2] - 8.0) < 1e-9 && a.status == 3);
    // stored side keeps applying; within r: dir = side, rest 0 < vmax·dt → 1
    side = {0, 1, 0};
    const auto b = dive_to_side_step(side, 600.0, {0, 0, 0}, {0, 0, 500}, m_t, 0.1, 100.0);
    CHECK(side[1] == 1.0 && b.dir[1] == 1.0 && std::fabs(b.pos[1] - 10.0) < 1e-12 && b.status == 1);
}

TEST("RDiveToHit 0x4ed4e0: approach to the target, turn away 0x4ede40 with target behind/push below 1000 and below 100, departure up to distance or time") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};   // nose F_e = column 2 = +z
    const Vec3 zero{0, 0, 0};
    const double dt = 0.1, vmax = 200.0;
    auto delay = [](Ran2 r) { return uint32_t(int((r.next(0) * 3.0 + 2.5) * 1000.0)); };
    Ran2 rng;
    {   // far ahead: dir = d̂, phase 0, no random used up
        DiveToHitState st;
        const Ran2 before = rng;
        const auto a = dive_to_hit_step(st, 1000, rng, zero, id, zero, {0, 0, 5000}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 0 && a.dir == (Vec3{0, 0, 1}) && a.pos == (Vec3{0, 0, 20}) && a.status == 3);
        Ran2 b = before, c = rng;
        CHECK(b.next(0) == c.next(0));
    }
    {   // 800 behind the nose: F_e·d̂ < 0 → phase 1, end = clock + ftol((ran2·3 + 2.5)·1000); dir stays d̂ in this tick
        DiveToHitState st;
        const uint32_t want = 1000 + delay(rng);
        const auto a = dive_to_hit_step(st, 1000, rng, zero, id, zero, {0, 0, -800}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 1 && st.t0 == 1000 && st.until == want && a.dir == (Vec3{0, 0, -1}));
    }
    {   // ahead below 1000: only with push memory ≠ 0; −0 counts as zero
        DiveToHitState st;
        dive_to_hit_step(st, 1000, rng, zero, id, {-0.0, 0, 0}, {0, 0, 800}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 0);
        dive_to_hit_step(st, 1000, rng, zero, id, {0, 0.5, 0}, {0, 0, 800}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 1);
    }
    {   // below 100 and behind: 0x4ede40 twice, the second end counts
        DiveToHitState st;
        Ran2 r2 = rng;
        r2.next(0);
        const uint32_t want = 1000 + delay(r2);
        dive_to_hit_step(st, 1000, rng, zero, id, zero, {0, 0, -50}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 1 && st.until == want);
    }
    {   // departure: dir = −d̂; distance ≤ 3110 ≤ threshold and time open → stays 1; time over → 0; distance > 5110 → 0
        DiveToHitState st{1, 1000, 5000};
        const auto a = dive_to_hit_step(st, 2000, rng, zero, id, zero, {0, 0, 3000}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 1 && a.dir == (Vec3{0, 0, -1}) && a.pos == (Vec3{0, 0, -20}));
        dive_to_hit_step(st, 5001, rng, zero, id, zero, {0, 0, 3000}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 0);
        st = {1, 1000, 5000};
        const auto b = dive_to_hit_step(st, 2000, rng, zero, id, zero, {0, 0, 5200}, 50.f, 60.f, dt, vmax);
        CHECK(st.phase == 0 && b.dir == (Vec3{0, 0, -1}));
    }
}

namespace {
double len3(const Vec3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
} // namespace

TEST("Circling 0x4b2520: far outside straight to the tangent point") {
    // P_t = 0, P_e = (10000,0,0), d = 1000, w = +y → h = +x, u = +y, k = (0,1; √0,99), G = k·1000
    const double dt = 0.1, arc = 50, vmax = 100, acc = 10;
    const OrbitStep r = orbit_step({10000, 0, 0}, {0, 1, 0}, {0, 0, 0}, 1000, arc, dt, vmax, acc);
    const Vec3 g{100, 1000 * std::sqrt(0.99), 0};
    Vec3 dl{g[0] - 10000, g[1], 0};
    const double l = len3(dl);
    for (auto& x : dl) x /= l;
    double s = 0;
    profile_position(s, -l, dt, arc, vmax, acc);
    CHECK(s < 0 && near(s + l, vmax * dt, 1e-9));   // cruise speed, no braking yet
    CHECK(near(r.dir[0], dl[0]) && near(r.dir[1], dl[1]) && near(r.dir[2], 0));
    CHECK(near(r.pos[0], 10000 + dl[0] * (s + l), 1e-7) && near(r.pos[1], dl[1] * (s + l), 1e-7) && near(r.pos[2], 0));
}

TEST("Circling 0x4b2520: on the sphere further on the circle, direction tangential") {
    const double dt = 0.1, arc = 50, vmax = 100, acc = 10, d = 1000;
    const OrbitStep r = orbit_step({d, 0, 0}, {0, 1, 0}, {0, 0, 0}, d, arc, dt, vmax, acc);
    double s = 0;
    profile_position(s, -0.0, dt, arc, vmax, acc);
    CHECK(s > 0);
    CHECK(near(len3(r.pos), d, 1e-7) && near(r.pos[2], 0));
    CHECK(near(std::acos(r.pos[0] / d), s / d, 1e-9));                          // arc s on the circle d
    CHECK(near(len3(r.dir), 1, 1e-12) && near(r.dir[0] * r.pos[0] + r.dir[1] * r.pos[1], 0, 1e-7));   // perpendicular to the radius
    CHECK(r.dir[1] * r.pos[1] >= 0 || r.pos[1] == 0);                           // on in the direction of turning
}

TEST("Circling 0x4b2520: inside Thales circle d/2, a long step ends on the circle d") {
    // D = 500 < d = 1000: Q lies d/2 from the target and d/2 from P_e (Thales), step 5 ≪ arc π/3·1000
    const OrbitStep a = orbit_step({500, 0, 0}, {0, 1, 0}, {0, 0, 0}, 1000, 50, 0.1, 100, 10);
    const double chord = 2 * 500 * std::sin(5.0 / 500 / 2);
    CHECK(near(len3(Vec3{a.pos[0] - 500, a.pos[1], a.pos[2]}), chord, 1e-7) && near(a.pos[2], 0));
    CHECK(len3(a.pos) > 500 && near(len3(a.dir), 1, 1e-12));
    // step 2000 > arc 1047.2: rest on the circle d
    const OrbitStep b = orbit_step({500, 0, 0}, {0, 1, 0}, {0, 0, 0}, 1000, 2000, 1.0, 100, 10);
    CHECK(near(len3(b.pos), 1000, 1e-7) && near(b.pos[2], 0));
    CHECK(near(b.dir[0] * b.pos[0] + b.dir[1] * b.pos[1], 0, 1e-7));
}

TEST("RFlyToOrbit 0x4b35b0: orbit_step with axis w, output 2 (desired direction) becomes the axis of the next step") {
    Vec3 axis{0, 1, 0};
    const OrbitStep ref = orbit_step({10000, 0, 0}, {0, 1, 0}, {0, 0, 0}, 1000, 50, 0.1, 100, 10);
    const OrbitStep a = fly_to_orbit_step(axis, {10000, 0, 0}, {0, 0, 0}, 1000, 50, 0.1, 100, 10);
    CHECK(a.pos == ref.pos && a.dir == ref.dir && axis == ref.dir);
    // axis now the direction to the tangent point: the second step computes with it
    const OrbitStep ref2 = orbit_step(a.pos, a.dir, {0, 0, 0}, 1000, 50, 0.1, 100, 10);
    const OrbitStep b = fly_to_orbit_step(axis, a.pos, {0, 0, 0}, 1000, 50, 0.1, 100, 10);
    CHECK(b.pos == ref2.pos && b.dir == ref2.dir && axis == ref2.dir);
    CHECK(b.pos[1] > 0 && near(b.pos[2], 0));   // stays in the plane of h and w, sense of rotation towards +y
    // axis z instead of y: circle plane x/z
    Vec3 az{0, 0, 1};
    const OrbitStep c = fly_to_orbit_step(az, {10000, 0, 0}, {0, 0, 0}, 1000, 50, 0.1, 100, 10);
    CHECK(c.pos[2] > 0 && near(c.pos[1], 0) && az == c.dir);
}

TEST("RFleeEnemies 0x4d70c0: away from the enemies, weight 1/L, speed by the nearest enemy (25000/30000)") {
    const double dt = 0.05, vmax = 200;
    const Vec3 fwd{0, 0, 1};
    // no enemy, or enemy on the own position (L = 0 skipped): position stays, direction = forward (0x4d753c)
    for (const auto& q : {std::vector<Vec3>{}, std::vector<Vec3>{{5, 6, 7}}}) {
        const OrbitStep a = flee_enemies_step({5, 6, 7}, fwd, q, dt, vmax);
        CHECK(a.pos == (Vec3{5, 6, 7}) && a.dir == fwd);
    }
    // one enemy 1000 away: full speed away
    const OrbitStep b = flee_enemies_step({1000, 0, 0}, fwd, {{0, 0, 0}}, dt, vmax);
    CHECK(near(b.dir[0], 1) && near(b.dir[1], 0) && near(b.pos[0], 1000 + dt * vmax, 1e-9));
    // 27500: f = (30000 − 27500) · 0.0002 = 0.5; 40000: f = 0, direction away all the same
    const OrbitStep c = flee_enemies_step({27500, 0, 0}, fwd, {{0, 0, 0}}, dt, vmax);
    CHECK(near(c.pos[0], 27500 + dt * 0.5 * vmax, 1e-9));
    const OrbitStep d = flee_enemies_step({40000, 0, 0}, fwd, {{0, 0, 0}}, dt, vmax);
    CHECK(d.pos == (Vec3{40000, 0, 0}) && near(d.dir[0], 1));
    // two enemies: 100 in −x, 1000 in −y → S = (1/100, 1/1000, 0), direction (10, 1, 0)/√101 (weighted quadratically by nearness)
    const OrbitStep e = flee_enemies_step({0, 0, 0}, fwd, {{-100, 0, 0}, {0, -1000, 0}}, dt, vmax);
    CHECK(near(e.dir[0], 10 / std::sqrt(101.0)) && near(e.dir[1], 1 / std::sqrt(101.0)) && near(e.dir[2], 0));
    CHECK(near(len3(e.pos), dt * vmax, 1e-9));   // L_min = 100 < 25000
}

TEST("RFleeObject 0x4b0f30: away from the object, distance radius + D, profile with x0 = −R (quirk), object position advanced by one tick") {
    const double dt = 0.05, vmax = 200, acc = 10, d = 20000;
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // object 1000 in −x, radius 100: R = 20100 > L = 1000 → position = P_e + Δ · (out + R), out from 0x47b610(−R, dt, 0, vmax, acc)
    const OrbitStep a = flee_object_step({0, 0, 0}, {-1000, 0, 0}, id, {0, 0, 0}, 100, d, dt, vmax, acc);
    double x = 0;
    profile_position(x, -20100, dt, 0.0, vmax, acc);
    CHECK(near(a.dir[0], 1) && near(a.dir[1], 0) && near(a.dir[2], 0));
    CHECK(near(a.pos[0], x + 20100, 1e-9) && near(a.pos[1], 0) && near(a.pos[2], 0));
    CHECK(a.pos[0] > 0);   // away from the object
    // x0 does not depend on the distance (−R instead of L − R): 5000 away the same step
    const OrbitStep b = flee_object_step({4000, 0, 0}, {-1000, 0, 0}, id, {0, 0, 0}, 100, d, dt, vmax, acc);
    CHECK(near(b.pos[0] - 4000, a.pos[0], 1e-9));
    // outside R + D: position stays, direction away all the same (0x4b14fb)
    const OrbitStep c = flee_object_step({0, 30000, 0}, {0, 0, 0}, id, {0, 0, 0}, 100, d, dt, vmax, acc);
    CHECK(c.pos == (Vec3{0, 30000, 0}) && near(c.dir[1], 1));
    // object on the own position: direction (1, 0, 0) ([0x5a6e40])
    const OrbitStep e = flee_object_step({5, 6, 7}, {5, 6, 7}, id, {0, 0, 0}, 100, d, dt, vmax, acc);
    CHECK(e.dir == (Vec3{1, 0, 0}) && e.pos[0] > 5);
    // object velocity in the object frame (mat_vec 0x4715e0), advanced by dt: q = (0, 0, 0) + M · (0, 0, 2000) · dt
    const Vec3 mv = mat_vec(kTargetRot, {0, 0, 2000});
    const OrbitStep f = flee_object_step({0, 0, 0}, {0, 0, 0}, kTargetRot, {0, 0, 2000}, 100, d, dt, vmax, acc);
    const double l = len3(mv) * dt;
    CHECK(near(f.dir[0], -mv[0] * dt / l) && near(f.dir[1], -mv[1] * dt / l) && near(f.dir[2], -mv[2] * dt / l));
}

TEST("RDiveAtObject 0x484640: approach to dist with profile 0x47b610 or vmax, object travel by one tick, done at L ≤ dist") {
    const double dt = 0.05, vmax = 500, acc = 10;
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // v < vmax: x0 = dist − L = −7000, x = out − x0
    const ObjectStep a = dive_at_object_step({0, 0, 0}, {10000, 0, 0}, id, {0, 0, 0}, 3000, 100, dt, vmax, acc);
    double out = 0;
    profile_position(out, -7000, dt, 100, vmax, acc);
    CHECK(near(a.pos[0], out + 7000) && near(a.pos[1], 0) && near(a.pos[2], 0));
    CHECK(a.dir == (Vec3{1, 0, 0}) && a.status == 3);
    // v ≥ vmax: x = dt · vmax without profile
    const ObjectStep b = dive_at_object_step({0, 0, 0}, {10000, 0, 0}, id, {0, 0, 0}, 3000, 500, dt, vmax, acc);
    CHECK(near(b.pos[0], dt * vmax));
    // L ≤ dist → 1; object travel M_o · v_o · dt is added to the position
    const ObjectStep c = dive_at_object_step({0, 0, 0}, {0, 2000, 0}, kTargetRot, {0, 0, 100}, 2000, 500, dt, vmax, acc);
    const Vec3 mv = mat_vec(kTargetRot, {0, 0, 100});
    CHECK(c.status == 1);
    CHECK(near(c.pos[0], mv[0] * dt) && near(c.pos[1], dt * vmax + mv[1] * dt) && near(c.pos[2], mv[2] * dt));
}

TEST("RVeerAwayFromObject 0x484ee0: tangent without factor d (quirk), arc at q = Δ̂·e·L − dist ≤ 0, done after object radius") {
    const double dt = 0.05, vmax = 500, acc = 10, d = 2000, theta = std::numbers::pi / 2, v = 100;
    // object 5000 in +z, column 2 of M_o = +x → u = (−1, 0, 0); dist 4000: q = 1000 > 0, p = 0, m = |(2000, 0, −1000)| > d → tangent
    VeerObjectState st;
    const ObjectStep a = veer_away_from_object_step(st, {0, 0, 0}, {0, 0, 5000}, kTargetRot, {0, 0, 0}, 0, d, theta, v, 4000, dt, vmax, acc);
    CHECK(!st.first && st.e == (Vec3{0, 0, 1}) && near(st.u[0], -1) && near(st.u[1], 0) && near(st.u[2], 0));
    const double m = std::sqrt(2000.0 * 2000.0 + 1000.0 * 1000.0);
    const double ang = std::acos(-1000.0 / m) + std::acos(d / m) - std::numbers::pi / 2;
    const Vec3 tp{-2000.0 + std::cos(ang), 0, 1000.0 + std::sin(ang)};   // ctr + e·sin − u·cos, without · d
    const double l = len3(tp);
    CHECK(near(a.dir[0], tp[0] / l, 1e-12) && near(a.dir[1], 0) && near(a.dir[2], tp[2] / l, 1e-12));
    const double b = (theta - ang) * d, x0 = -(l + b);
    double x = 0;
    profile_position_accel(x, x0, dt, v, vmax, acc);
    CHECK(x < -b && near(len3(a.pos), x - x0, 1e-9));
    CHECK(a.side == st.u && a.status == 3);   // max(2.5·0 + 5000, 0) = 5000 < 5000 not met
    // object travel: the same position plus M_o · v_o · dt
    VeerObjectState st2;
    const ObjectStep a2 = veer_away_from_object_step(st2, {0, 0, 0}, {0, 0, 5000}, kTargetRot, {0, 100, 0}, 0, d, theta, v, 4000, dt, vmax, acc);
    const Vec3 mv = mat_vec(kTargetRot, {0, 100, 0});
    CHECK(near(a2.pos[0] - a.pos[0], mv[0] * dt) && near(a2.pos[1] - a.pos[1], mv[1] * dt) && near(a2.pos[2] - a.pos[2], mv[2] * dt));
    // object 3000 away, dist 4000: q = −1000 ≤ 0, p = 0 → arc directly from φ0 = 0
    VeerObjectState st3;
    const ObjectStep c = veer_away_from_object_step(st3, {0, 0, 0}, {0, 0, 3000}, kTargetRot, {0, 0, 0}, 0, d, theta, v, 4000, dt, vmax, acc);
    double xa = 0;
    profile_position_arc(xa, 0, dt, theta * d, v, vmax, acc * 0.5, acc);
    const double psi = xa / d;
    CHECK(near(c.pos[2], d * std::sin(psi)) && near(c.pos[0], -(1 - std::cos(psi)) * d) && near(c.dir[2], std::cos(psi)) && near(c.dir[0], -std::sin(psi)));
    // done: max(2.5f·r + 5000f, r·3.75) < L; r = 2000 → max(10000, 7500)
    VeerObjectState st4;
    CHECK(veer_away_from_object_step(st4, {0, 0, 0}, {0, 0, 10001}, kTargetRot, {0, 0, 0}, 2000, d, theta, v, 4000, dt, vmax, acc).status == 1);
    VeerObjectState st5;
    CHECK(veer_away_from_object_step(st5, {0, 0, 0}, {0, 0, 9999}, kTargetRot, {0, 0, 0}, 2000, d, theta, v, 4000, dt, vmax, acc).status == 3);
}

TEST("RBuzzAroundShip 0x4b42f0: fresh, new direction by ran2, fraction 1 because of integer division") {
    Ran2 rng, ref;
    BuzzAroundState st;
    const Vec3 pe{3000, 0, 0}, pt{0, 0, 0};
    const OrbitStep r = buzz_around_ship_step(st, true, 5000, rng, pe, pt, 4000, 50, 0.1, 100, 10);
    const double r0 = ref.next(0);
    CHECK(st.t_prev == 5000 && st.t_next == 5000u + uint32_t(int(r0 * 2 + 1000)));
    CHECK(st.dir_old == (Vec3{0, 1, 0}));                                        // any_perp_unit(+x), then old ← new
    Vec3 v{0, 1, 0};
    for (auto& x : v) x = (0.5 - ref.next(0)) + x;
    const double l = len3(v);
    for (auto& x : v) x /= l;
    CHECK(near(st.dir_new[0], v[0]) && near(st.dir_new[1], v[1]) && near(st.dir_new[2], v[2]));
    // (clock − T1)/(T0 − T1) unsigned = 1 → direction = new
    const Vec3 u = perp_unit({1, 0, 0}, st.dir_new);
    const Vec3 w{0, u[2], -u[1]};   // u × (1,0,0), factor 0x473650: (u1·0 − u2·0, u2·1 − u0·0, u0·0 − u1·1)
    const OrbitStep e = orbit_step(pe, w, pt, 4000, 50, 0.1, 100, 10);
    CHECK(near(r.pos[0], e.pos[0]) && near(r.pos[1], e.pos[1]) && near(r.pos[2], e.pos[2]));
    CHECK(near(r.dir[0], e.dir[0]) && near(r.dir[1], e.dir[1]) && near(r.dir[2], e.dir[2]));
    // no renewal before expiry, no random
    const Vec3 keep = st.dir_new;
    buzz_around_ship_step(st, false, 5500, rng, pe, pt, 4000, 50, 0.1, 100, 10);
    CHECK(st.dir_new == keep && st.t_prev == 5000);
}

TEST("RBuzzAroundPoint 0x4b5310: step counter, length ftol(ran2·40 + 40), fraction (n + 1)/T") {
    Ran2 rng, ref;
    BuzzAroundState st;
    const Vec3 pe{3000, 0, 0}, p{0, 0, 0};
    buzz_around_point_step(st, true, rng, pe, p, 4000, 50, 0.1, 100, 10);
    const uint32_t len = uint32_t(int(ref.next(0) * 40 + 40));
    CHECK(st.t_prev == 0 && st.t_next == len && len >= 40 && len <= 80);
    CHECK(st.dir_old == (Vec3{0, 1, 0}));
    for (int k = 0; k < 3; ++k) ref.next(0);
    // second step: n = 1, t = 2/T, no random
    const Vec3 dn = st.dir_new, dold = st.dir_old;
    const OrbitStep r = buzz_around_point_step(st, false, rng, pe, p, 4000, 50, 0.1, 100, 10);
    CHECK(st.t_prev == 1 && st.dir_new == dn);
    const Vec3 di = slerp_toward(dold, dn, 2.0 / len);
    const Vec3 u = perp_unit({1, 0, 0}, di);
    const OrbitStep e = orbit_step(pe, Vec3{0, u[2], -u[1]}, p, 4000, 50, 0.1, 100, 10);
    CHECK(near(r.pos[0], e.pos[0]) && near(r.pos[1], e.pos[1]) && near(r.pos[2], e.pos[2]));
    CHECK(near(r.dir[0], e.dir[0]) && near(r.dir[1], e.dir[1]) && near(r.dir[2], e.dir[2]));
    // n runs up to T, then renewal with the next random value
    while (st.t_prev < len) buzz_around_point_step(st, false, rng, pe, p, 4000, 50, 0.1, 100, 10);
    buzz_around_point_step(st, false, rng, pe, p, 4000, 50, 0.1, 100, 10);
    CHECK(st.t_prev == 0 && st.t_next == uint32_t(int(ref.next(0) * 40 + 40)) && st.dir_old == dn);
}

TEST("RCruise 0x4ea180: point = own + column 2 · vmax · dt, direction = column 2") {
    const OrbitStep st = cruise_step({10, 20, 30}, {0, 0.6, 0.8}, 100.0, 0.05);
    CHECK(st.pos[0] == 10.0 && st.pos[1] == 20.0 + 0.6 * 5.0 && st.pos[2] == 30.0 + 0.8 * 5.0);
    CHECK(st.dir[0] == 0.0 && st.dir[1] == 0.6 && st.dir[2] == 0.8);
}

TEST("0x4e9d50: first body with d ≤ r, after that only strictly closer; outside r never") {
    const Vec3 p{0, 0, 0};
    CHECK(closest_body(p, {}, 100.0) == -1);
    CHECK(closest_body(p, {{150, 0, 0}}, 100.0) == -1);                  // d > r
    CHECK(closest_body(p, {{100, 0, 0}}, 100.0) == 0);                   // d = r counts (test ah,0x41)
    CHECK(closest_body(p, {{150, 0, 0}, {0, 90, 0}, {0, 0, 50}}, 100.0) == 2);
    CHECK(closest_body(p, {{0, 50, 0}, {50, 0, 0}}, 100.0) == 0);        // tie: the first stays
}

TEST("RHideFromShipBehindObject 0x4e52a0: Rb, D, hiding point and positions 1–7") {
    // target at the origin, body at x = 1000, radius 100, own+0x3b0 = 0: D = 200 + 100 = 300, Rb = 150 + 200 = 350
    const Vec3 t{0, 0, 0}, b{1000, 0, 0};
    auto st = [&](Vec3 e) { return hide_geometry(e, t, b, 100.f, 0.f).state; };
    const HideGeometry g = hide_geometry({2000, 0, 0}, t, b, 100.f, 0.f);
    CHECK(g.d == 300.0 && g.rb == 350.0 && g.hide[0] == 1300.0 && g.hide[1] == 0.0);
    CHECK(g.state == 1);                       // already behind the body
    CHECK(st({1150, 10, 0}) == 2);             // near B + u·D/2
    CHECK(st({1000, 250, 0}) == 3);            // D ≥ Leb
    CHECK(st({0, 2000, 0}) == 4);              // (c2·w)·Let ≥ Rb
    CHECK(st({0, 100, 0}) == 5);               // near T + c2·Rb/2
    CHECK(st({-300, 100, 0}) == 6);            // Rb ≥ Let
    CHECK(st({-500, 100, 0}) == 7);
    CHECK(hide_geometry({0, 100, 0}, t, b, 100.f, 10.f).d == 320.0);   // s·2 enters D and Rb
    CHECK(hide_geometry({0, 100, 0}, t, b, 8000.f, 0.f).d == 400.0 + 8000.0);   // max(200, r·0,05)
}

TEST("RHideFromShipBehindObject 0x4e5cdb: weight W from fade downs, cross products and target speed") {
    // T = 0, B = (600,0,0), r = 100 → D = 300: f(Lbt = 600) = (600 − 900)/(450 − 900); E = (0,400,0): Leb = √(600² + 400²)
    const HideGeometry g = hide_geometry({0, 400, 0}, {0, 0, 0}, {600, 0, 0}, 100.f, 0.f);
    const double leb = std::sqrt(600.0 * 600.0 + 400.0 * 400.0);
    const double want = (leb - 900.0) / (450.0 - 900.0) * ((600.0 - 900.0) / (450.0 - 900.0)) * 10.0;
    CHECK(near(hide_weight(g, {0, 10, 0}, {1, 0, 0}), want, 1e-9));   // k1 = k2 = k3 = k4 = 1
    CHECK(hide_weight(g, {0, 10, 0}, {0, 0, 1}) == 0.0);              // ce ⟂ ct → k3 = 0
    CHECK(hide_weight(g, {0, -10, 0}, {1, 0, 0}) == 0.0);             // target moves away from E → k4 = 0
    CHECK(hide_weight(hide_geometry({0, 400, 0}, {0, 0, 0}, {1000, 0, 0}, 100.f, 0.f), {0, 10, 0}, {1, 0, 0}) == 0.0);   // 3D < Lbt
}

TEST("RHideFromShipBehindObject position 1 (0x4e6116): speed profile to the hiding point, direction depending on m") {
    HideInputs in;
    in.p_t = {0, 0, 0}, in.p_b = {1000, 0, 0}, in.body_r = 100.f, in.own_300 = 20.f;   // H = (1300,0,0), braking 10
    in.fwd = {0, 0, 1}, in.dt = 0.1, in.vmax = 100;
    in.p_e = {0, 100, 0};
    CHECK(hide_step(in).has_value());   // position 5: implemented since 0x4e7687
    in.p_e = {2000, 0, 0};
    double x = 0;
    profile_position(x, -700.0, 0.1, 0.0, 100.0, 10.0);
    auto st = hide_step(in);
    CHECK(st && st->pos[0] == 1300.0 - x && st->dir[0] == -1.0 && st->dir[2] == 0.0);   // m ≥ 1 → d̂
    in.p_e = {1301, 0, 0};
    st = hide_step(in);
    CHECK(st && st->dir == in.fwd);                                     // m < 0.5 → forward axis
    in.p_e = {1340, 0, 0};
    st = hide_step(in);
    CHECK(st.has_value());
    if (st) {
        const double m = std::max(std::fabs(st->pos[0] - 1300.0) * 0.005, std::fabs(st->pos[0] - 1340.0) * 0.2);
        CHECK(m >= 0.5 && m < 1.0);
        const Vec3 want = slerp_toward(in.fwd, {-1, 0, 0}, (m - 0.5) * 2.0);
        CHECK(st->dir == want);
    }
}

TEST("RHideFromShipBehindObject position 2 (0x4e65c4): circular arc through B, E and H") {
    // T = 0, B = (1000,0,0), r = 100 → D = 300, M = (1150,0,0), H = (1300,0,0). E = (1150,100,0): a = 0, b = 100,
    // q = (150² − 100²)/200 = 62,5, C = (1150, −62,5), R = √(62,5² + 150²) = 162,5
    HideInputs in;
    in.p_t = {0, 0, 0}, in.p_b = {1000, 0, 0}, in.body_r = 100.f, in.own_300 = 20.f, in.fwd = {0, 0, 1}, in.vmax = 100;
    in.p_e = {1150, 100, 0};
    CHECK(hide_geometry(in.p_e, in.p_t, in.p_b, 100.f, 0.f).state == 2);
    in.arc_speed = [](double) { return 0.0; };   // arc_speed ≤ W → x = s + dt·W; dt = 0 → P = E
    auto st = hide_step(in);
    CHECK(st && near(st->pos[0], 1150.0, 1e-9) && near(st->pos[1], 100.0, 1e-9) && near(st->pos[2], 0.0, 1e-9));
    // direction: r̂E = (0, 1)·… rotated around X by −π/2, stands perpendicular to r̂E (tangent)
    if (st) {
        const double m = std::max(std::hypot(150.0, 100.0) * 0.005, 0.0);   // 0.9 → blend
        const Vec3 re{0.0, 1.0, 0.0};
        const Vec3 tan = rotate_about(re, hide_geometry(in.p_e, in.p_t, in.p_b, 100.f, 0.f).x, -std::numbers::pi * 0.5);
        const Vec3 want = slerp_toward(in.fwd, tan, (m - 0.5) * 2.0);
        CHECK(near(st->dir[0], want[0], 1e-9) && near(st->dir[1], want[1], 1e-9) && near(st->dir[2], want[2], 1e-9));
        CHECK(near(tan[1], 0.0, 1e-12));
    }
    // with speed profile: point stays on the circle, arc shorter than at the start
    in.dt = 0.5, in.arc_speed = [](double) { return 50.0; };
    st = hide_step(in);
    CHECK(st.has_value());
    if (st) {
        CHECK(near(std::hypot(st->pos[0] - 1150.0, st->pos[1] + 62.5), 162.5, 1e-9) && near(st->pos[2], 0.0, 1e-9));
        CHECK(st->pos[0] > 1150.0);   // moved towards H
    }
    // E on the axis (b = 0 < 1e-10): as position 1
    in.p_e = {1100, 0, 0};
    st = hide_step(in);
    double x = 0;
    profile_position(x, -200.0, 0.5, 0.0, 100.0, 10.0);
    CHECK(st && st->pos[0] == 1300.0 + x && st->pos[1] == 0.0);   // d̂ = (1,0,0)
}

TEST("Speed profile 0x47bbd0: cruise section, triangle, special cases and edge cases") {
    double o = 0;
    // len 100, v1 0, vmax 10, u 0, acc = dec = 2: Sa = Sb = 25, Ta = 5, T1 = 10, Ttot = 15
    CHECK(!profile_position_run(o, 0, 5, 100, 0, 10, 0, 2, 2) && near(o, 25));
    profile_position_run(o, 0, 7, 100, 0, 10, 0, 2, 2);
    CHECK(near(o, 45));
    profile_position_run(o, 0, 12, 100, 0, 10, 0, 2, 2);
    CHECK(near(o, 75 + (10 - 2) * 2));                       // braking: (−dec·d/2 + vmax)·d + start of Sb
    profile_position_run(o, 0, 20, 100, 0, 10, 0, 2, 2);
    CHECK(near(o, 100));
    profile_position_run(o, 45, 3, 100, 0, 10, 0, 2, 2);     // position 45 → τ = 7, τ' = 10 → 75
    CHECK(near(o, 75));
    // before the start: v1 = 0 keeps the position, otherwise uniformly at v1
    CHECK(!profile_position_run(o, -10, 1, 100, 0, 10, 0, 2, 2) && o == -10);
    CHECK(profile_position_run(o, -10, 1, 100, 2, 10, 0, 2, 2) && near(o, -8));
    // triangle: len 10 → Ttot = √320/4, Ta = Ttot/2, peak at way 5
    const double tt = std::sqrt(320.0) / 4;
    profile_position_run(o, 0, tt / 2, 10, 0, 10, 0, 2, 2);
    CHECK(near(o, 5));
    profile_position_run(o, 0, tt, 10, 0, 10, 0, 2, 2);
    CHECK(near(o, 10));
    // special case u > v1, segment too short to accelerate → 0x47b790 (v1 → u)
    double r = 0;
    profile_position_run(o, 1, 0.5, 5, 0, 10, 10, 2, 2);
    profile_position_accel(r, 1, 0.5, 0, 10, 2);
    CHECK(o == r);
    // special case u ≤ v1, segment too short to brake → 0x47b610(x0 − len) + len
    profile_position_run(o, 1, 0.5, 5, 10, 10, 0, 2, 2);
    profile_position(r, 1 - 5, 0.5, 0, 10, 2);
    CHECK(o == r + 5);
    // edge cases: vmax ≤ 0 holds, acc ≤ 0 multiplied (so in the original), dec ≤ 0 → 0x47b790
    CHECK(profile_position_run(o, -3, 1, 10, 2, 0, 0, 2, 2) && o == -3);
    profile_position_run(o, 3, 2, 10, 4, 10, 0, 2, 0);
    CHECK(o == 4 * 2 * 3);
    profile_position_run(o, 1, 0.5, 10, 0, 10, 0, 0, 2);
    profile_position_accel(r, 1, 0.5, 0, 10, 2);
    CHECK(o == r);
}

TEST("RHideFromShipBehindObject position 3 (0x4e6ebf): Thales circle around Q, then arc around T (as in the original)") {
    // T = 0, B = (250,0,0), r = 0 → D = 200, H = (450,0,0). E = (150,100,0): Leb = √2·100 < D, φ = π/4, circle around Q with radius 100 through E
    HideInputs in;
    in.p_t = {0, 0, 0}, in.p_b = {250, 0, 0}, in.own_300 = 20.f, in.fwd = {0, 0, 1}, in.vmax = 100;
    in.p_e = {150, 100, 0};
    in.v_t = {0, 50, 0}, in.v_e = {1, 0, 0};
    const auto g = hide_geometry(in.p_e, in.p_t, in.p_b, 0.f, 0.f);
    CHECK(g.state == 3);
    const double w = hide_weight(g, in.v_t, in.v_e);
    CHECK(near(w, 50.0));
    in.arc_speed = [](double) { return 0.0; };   // ≤ W → x = dt·W − D·φ; dt = 0 → P = E
    auto st = hide_step(in);
    CHECK(st && near(st->pos[0], 150.0, 1e-9) && near(st->pos[1], 100.0, 1e-9) && near(st->pos[2], 0.0, 1e-9));
    // small step: point stays on the circle around Q (Q = B + g·100 with g ⟂ …: distance to B and to E 100 each)
    in.dt = 0.5;
    st = hide_step(in);
    CHECK(st.has_value());
    if (st) {
        const Vec3 gv = rotate_about(g.v, g.x, -std::numbers::pi / 4);
        const Vec3 q{250 + gv[0] * 100, gv[1] * 100, gv[2] * 100};
        CHECK(near(std::hypot(q[0] - 250.0, q[1]), 100.0, 1e-9) && near(std::hypot(q[0] - 150.0, q[1] - 100.0), 100.0, 1e-9));
        CHECK(near(std::hypot(st->pos[0] - q[0], st->pos[1] - q[1]), 100.0, 1e-9));
        // arc length dt·W = 25 on radius 100 → angle 0.25 between E − Q and P − Q
        const double c = ((150 - q[0]) * (st->pos[0] - q[0]) + (100 - q[1]) * (st->pos[1] - q[1])) / 1e4;
        CHECK(near(c, std::cos(0.25), 1e-9));
    }
    // x ≥ 0: arc around T with radius D (the original takes [ebp-0x2a8] = T); x = dt·W − 50π = 20 → r = g by −0.1
    in.dt = (50 * std::numbers::pi + 20) / w;
    st = hide_step(in);
    CHECK(st.has_value());
    if (st) {
        const Vec3 gv = rotate_about(g.v, g.x, -std::numbers::pi / 4);
        const Vec3 r = rotate_about(gv, g.x, -0.1);
        CHECK(near(st->pos[0], r[0] * 200, 1e-6) && near(st->pos[1], r[1] * 200, 1e-6) && near(st->pos[2], 0.0, 1e-9));
    }
    // speed profile if arc_speed(D) > W: position from 0x47bbd0
    in.dt = 0.5, in.arc_speed = [](double r) { return r; };   // arc_speed(100) = 100, arc_speed(200) = 200 > 50
    st = hide_step(in);
    double x = 0;
    profile_position_run(x, -50 * std::numbers::pi, 0.5, 100 * std::numbers::pi, 100, 200, w, 10, 20);
    CHECK(st.has_value() && x < 0);
    if (st) {
        const Vec3 gv = rotate_about(g.v, g.x, -std::numbers::pi / 4);
        const Vec3 r = rotate_about(gv, g.x, -(x / 100));
        CHECK(near(st->pos[0], 250 + gv[0] * 100 + r[0] * 100, 1e-9) && near(st->pos[1], gv[1] * 100 + r[1] * 100, 1e-9));
    }
}

TEST("RHideFromShipBehindObject positions 4/5 (0x4e7687): straight to the tangent point, then arc around B up to H") {
    // T = 0, B = (250,0,0), D = 200, H = (450,0,0). E = (250,400,0): Leb = 400, γ = acos(1/2) = π/3, k = (cos 30°, sin 30°, 0),
    // K = (250 + 100√3, 100, 0), L = √120000, arc π/6 · 200
    HideInputs in;
    in.p_t = {0, 0, 0}, in.p_b = {250, 0, 0}, in.own_300 = 20.f, in.fwd = {0, 0, 1}, in.vmax = 100;
    in.p_e = {250, 400, 0};
    in.v_t = {0, 50, 0}, in.v_e = {1, 0, 0};
    const auto g = hide_geometry(in.p_e, in.p_t, in.p_b, 0.f, 0.f);
    CHECK(g.state == 4);
    CHECK(near(g.x[2], 1.0, 1e-12));   // X = u × p = z: rotation by −γ takes v to the near tangent
    const double w = hide_weight(g, in.v_t, in.v_e);
    CHECK(near(w, 50.0 * 2.0 / 3.0, 1e-9));   // f(Leb) = (400 − 600)/(300 − 600)
    const double ll = std::sqrt(120000.0), arc = std::numbers::pi / 6 * 200;
    in.arc_speed = [](double) { return 0.0; };   // ≤ W → 0x47b610
    auto st = hide_step(in);   // dt = 0: P = E, direction = L̂ (m = 0.005·|E − H| > 1)
    CHECK(st && near(st->pos[0], 250.0, 1e-9) && near(st->pos[1], 400.0, 1e-9));
    if (st) CHECK(near(st->dir[0], 0.5, 1e-12) && near(st->dir[1], -std::sqrt(0.75), 1e-12));
    in.dt = 2.0;   // on the straight
    st = hide_step(in);
    double x = 0;
    profile_position(x, -(arc + ll), 2.0, w, 100.0, 10.0);
    const double s = x + arc + ll;
    CHECK(s > 0 && s < ll);
    CHECK(st && near(st->pos[0], 250 + 0.5 * s, 1e-9) && near(st->pos[1], 400 - std::sqrt(0.75) * s, 1e-9));
    in.dt = 5.0;   // on the arc around B
    st = hide_step(in);
    profile_position(x, -(arc + ll), 5.0, w, 100.0, 10.0);
    CHECK(x + arc + ll > ll && x < 0);
    if (st) {
        CHECK(near(st->pos[0], 250 + 200 * std::cos(-x / 200), 1e-9) && near(st->pos[1], 200 * std::sin(-x / 200), 1e-9));
        // tangent: r = (cos α, sin α) by −π/2 → (sin α, −cos α), blend at m = 0.005·|P − H| < 1
        const double al = -x / 200, m = std::max(200 * 2 * std::sin(al / 2) * 0.005, 0.2 * std::hypot(st->pos[0] - 250, st->pos[1] - 400));
        if (m >= 1.0) CHECK(near(st->dir[0], std::sin(al), 1e-9) && near(st->dir[1], -std::cos(al), 1e-9));
    }
    // arc_speed(D) > W → 0x47c210 with intermediate point −arc and arc speed arc_speed(D)
    in.dt = 2.0, in.arc_speed = [](double r) { return r * 0.25; };   // 50 > W
    st = hide_step(in);
    profile_position2(x, -(arc + ll), 2.0, -arc, w, 50.0, 100.0, 10.0);
    const double s2 = x + arc + ll;
    CHECK(st && s2 < ll && near(st->pos[0], 250 + 0.5 * s2, 1e-9) && near(st->pos[1], 400 - std::sqrt(0.75) * s2, 1e-9));
}

TEST("Speed profile 0x47c580: uniform v1 up to 0, then to v2, travel up to len, then to vmax") {
    // v1 = 10, v2 = 20, vmax = 40, acc = 5, len = 100: sa = 30, ta = 2, t1 = 5,5, t2 = 9,5, s2 = 220
    double x = 0;
    CHECK(profile_position_two_speed(x, -50, 3, 100, 10, 20, 40, 5) && near(x, -20.0, 1e-12));
    CHECK(!profile_position_two_speed(x, -50, 6, 100, 10, 20, 40, 5) && near(x, 12.5, 1e-12));
    profile_position_two_speed(x, 0, 4, 100, 10, 20, 40, 5);
    CHECK(near(x, 70.0, 1e-12));
    profile_position_two_speed(x, 0, 7, 100, 10, 20, 40, 5);
    CHECK(near(x, 135.625, 1e-12));
    profile_position_two_speed(x, 0, 11, 100, 10, 20, 40, 5);
    CHECK(near(x, 280.0, 1e-12));
    for (double p : {50.0, 150.0, 250.0}) {   // profile time and position are inverses
        profile_position_two_speed(x, p, 0, 100, 10, 20, 40, 5);
        CHECK(near(x, p, 1e-9));
    }
    // edge cases
    CHECK(profile_position_two_speed(x, -7, 3, 100, 0, 20, 40, 5) && x == -7);
    CHECK(!profile_position_two_speed(x, -7, 3, 100, 10, 20, 40, 0) && x == 23);
    double y = 0;
    profile_position_two_speed(x, -50, 8, 20, 10, 20, 40, 5);   // sa = 30 > 20 → 0x47b790
    profile_position_accel(y, -50, 8, 10, 40, 5);
    CHECK(x == y);
}

TEST("RHideFromShipBehindObject position 6 (0x4e7e6b): circle through T and E, arc around T, tangent, arc around B") {
    // T = 0, B = (1000,0,0), rb = D = 200 (body 0, own+0x3b0 = 0) → a = 0, c1 = u, c2 = p = (0,−1,0), straight = Lbt = 1000.
    // E = (−100,−50,0): Let ≈ 111.8 < rb. own+0x300 = 0 → 0x47c580 computes x = v1·dt − rb·γ (v1 = 10).
    HideInputs in;
    in.p_t = {0, 0, 0}, in.p_b = {1000, 0, 0}, in.own_300 = 0.f, in.fwd = {0, 0, 1}, in.vmax = 100;
    in.p_e = {-100, -50, 0};
    in.arc_speed = [](double) { return 10.0; };
    const auto g = hide_geometry(in.p_e, in.p_t, in.p_b, 0.f, 0.f);
    CHECK(g.state == 6);
    CHECK(near(g.c2[1], -1.0, 1e-12) && near(g.c1[0], 1.0, 1e-12));
    const double gam = std::acos(std::sqrt(12500.0) / 200), arc1 = 200 * gam;
    auto at = [&](double s) { in.dt = s / 10; return hide_step(in); };
    auto st = at(0);   // start: P = E
    CHECK(st && near(st->pos[0], -100, 1e-9) && near(st->pos[1], -50, 1e-9));
    st = at(arc1 * 0.5);   // on the circle around Q = T + k·100 (|P − Q| = 100) with |Q| = 100
    if (st) {
        const auto k = rotate_about(g.w, g.x, -gam);
        CHECK(near(std::hypot(st->pos[0] - k[0] * 100, st->pos[1] - k[1] * 100), 100.0, 1e-9));
    }
    st = at(arc1);   // end of circle 1: P = T + k·rb
    if (st) CHECK(near(std::hypot(st->pos[0], st->pos[1]), 200.0, 1e-9));
    const auto k2 = rotate_about(g.w, g.x, -gam);
    const double arc2 = acos_clamped(k2[0] * g.c2[0] + k2[1] * g.c2[1] + k2[2] * g.c2[2]) * 200;
    st = at(arc1 + arc2 * 0.5);   // arc around T with rb
    if (st) CHECK(near(std::hypot(st->pos[0], st->pos[1]), 200.0, 1e-9));
    // end of arc 2 = tangent point T + c2·rb = (0,−200,0)
    st = at(arc1 + arc2 - 1e-7);
    CHECK(st && near(st->pos[0], 0, 1e-5) && near(st->pos[1], -200, 1e-5));
    st = at(arc1 + arc2 + 500);   // straight along c1
    CHECK(st && near(st->pos[0], 500, 1e-6) && near(st->pos[1], -200, 1e-6));
    if (st) CHECK(near(st->dir[0], 1.0, 1e-9));
    st = at(arc1 + arc2 + 1000 + 100);   // circle around B with D, from c2 0.5 further
    CHECK(st && near(std::hypot(st->pos[0] - 1000, st->pos[1]), 200.0, 1e-6) && st->pos[0] > 1000);
    if (st) CHECK(near(st->pos[0], 1000 + 200 * std::sin(0.5), 1e-6) && near(st->pos[1], -200 * std::cos(0.5), 1e-6));
}

TEST("Speed profile 0x47b930: approach at vmax, braked to v1 at 0, slow segment len, then to vmax again") {
    // v1 = 10, vmax = 40, dec = 5, acc = 10, len = 100: xb = −150, tb = −6, tl = 10, end of acceleration 13 at 175
    double x = 0;
    profile_position_slow_zone(x, -300, 0, 100, 10, 40, 5, 10);
    CHECK(near(x, -300.0, 1e-9));
    profile_position_slow_zone(x, -150, 6, 100, 10, 40, 5, 10);
    CHECK(near(x, 0.0, 1e-9));
    CHECK(profile_position_slow_zone(x, -150, 2, 100, 10, 40, 5, 10) && near(x, -80.0, 1e-9));   // speed 30 at −4, way 40 + 40
    profile_position_slow_zone(x, 0, 12, 100, 10, 40, 5, 10);
    CHECK(near(x, 140.0, 1e-9));
    profile_position_slow_zone(x, 0, 20, 100, 10, 40, 5, 10);
    CHECK(near(x, 455.0, 1e-9));
    for (double p : {-200.0, -80.0, 50.0, 140.0, 300.0}) {
        profile_position_slow_zone(x, p, 0, 100, 10, 40, 5, 10);
        CHECK(near(x, p, 1e-9));
    }
    CHECK(profile_position_slow_zone(x, -7, 3, 100, 10, 0, 5, 10) && x == -7);
    CHECK(!profile_position_slow_zone(x, -7, 3, 100, 10, 40, 0, 10) && x == 113);
    double y = 0;
    profile_position_slow_zone(x, -50, 3, 100, 10, 40, 5, 0);
    profile_position(y, -50, 3, 10, 40, 5);
    CHECK(x == y);
}

TEST("RHideFromShipBehindObject position 7 (0x4e8ac2): straight to the tangent at rb, arc around T, tangent, arc around B") {
    // T = 0, B = (1000,0,0), rb = D = 200, E = (−300,−50,0): Let ≈ 304 > rb. own+0x300 = 0 → 0x47b930: x = vmax·dt − Le.
    HideInputs in;
    in.p_t = {0, 0, 0}, in.p_b = {1000, 0, 0}, in.own_300 = 0.f, in.fwd = {0, 0, 1}, in.vmax = 100;
    in.p_e = {-300, -50, 0};
    in.arc_speed = [](double) { return 10.0; };
    const auto g = hide_geometry(in.p_e, in.p_t, in.p_b, 0.f, 0.f);
    CHECK(g.state == 7);
    const double let = std::hypot(300.0, 50.0), gam = std::acos(200 / let);
    const auto k = rotate_about(g.w, g.x, -gam);
    const double le = std::sqrt(let * let - 200.0 * 200.0);   // tangent length
    const double arc2 = acos_clamped(k[0] * g.c2[0] + k[1] * g.c2[1] + k[2] * g.c2[2]) * 200;
    auto at = [&](double s) { in.dt = s / 100; return hide_step(in); };
    auto st = at(0);
    CHECK(st && near(st->pos[0], -300, 1e-9) && near(st->pos[1], -50, 1e-9));
    st = at(le - 1e-7);   // end of the straight: tangent point K = T + k·rb
    CHECK(st && near(st->pos[0], k[0] * 200, 1e-5) && near(st->pos[1], k[1] * 200, 1e-5));
    st = at(le + arc2 * 0.5);   // arc around T
    if (st) CHECK(near(std::hypot(st->pos[0], st->pos[1]), 200.0, 1e-9));
    st = at(le + arc2 + 400);   // straight along c1 = u
    CHECK(st && near(st->pos[0], 400, 1e-6) && near(st->pos[1], -200, 1e-6));
    if (st) CHECK(near(st->dir[0], 1.0, 1e-9));
    st = at(le + arc2 + 1000 + 100);   // arc around B
    CHECK(st && near(st->pos[0], 1000 + 200 * std::sin(0.5), 1e-6) && near(st->pos[1], -200 * std::cos(0.5), 1e-6));
}

TEST("RFlyToPointBehindX 0x4b1820: point behind the target (d1) and to the side of the own side (d2), direction = target forward") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // own sideways: u = (−1, 0, 0), B = (0, 0, −1), c = 0 → W = normalised(−u) = (1, 0, 0); D = (d2, 0, −d1)/L, position = D·L
    PointBehind pb = point_behind_x({1000, 0, 0}, {0, 0, 0}, id, 600.0, 80.0);
    CHECK(std::fabs(pb.pos[0] - 80.0) < 1e-9 && std::fabs(pb.pos[1]) < 1e-12 && std::fabs(pb.pos[2] + 600.0) < 1e-9);
    CHECK(pb.dir[0] == 0.0 && pb.dir[1] == 0.0 && pb.dir[2] == 1.0);
    // own exactly behind the target: |c| = 1 → W = 0x478d10(B) = (1, 0, 0) (smallest |B_i| first)
    pb = point_behind_x({0, 0, 0}, {0, 0, 1000}, id, 600.0, 80.0);
    CHECK(std::fabs(pb.pos[0] - 80.0) < 1e-9 && std::fabs(pb.pos[2] - 400.0) < 1e-9);
    // XSamePlace (0, 0): exactly the target position
    pb = point_behind_x({500, 20, 0}, {10, 20, 30}, id, 0.0, 0.0);
    CHECK(pb.pos[0] == 10.0 && pb.pos[1] == 20.0 && pb.pos[2] == 30.0);
}

TEST("RTurnToShip 0x4ba840: position stays, direction to the target; at the same position forward axis of the target") {
    const Mat3 rx{1, 0, 0, 0, 0, -1, 0, 1, 0};   // column 2 = (0, −1, 0)
    PointBehind r = turn_to_ship({10, 20, 30}, {10, 20, 130}, rx);
    CHECK(r.pos[0] == 10.0 && r.pos[1] == 20.0 && r.pos[2] == 30.0);
    CHECK(r.dir[0] == 0.0 && r.dir[1] == 0.0 && r.dir[2] == 1.0);
    r = turn_to_ship({5, 5, 5}, {5, 5, 5}, rx);
    CHECK(r.dir[0] == 0.0 && r.dir[1] == -1.0 && r.dir[2] == 0.0);
}

TEST("HitObjectAtSpecifiedTime 0x4eb6e0: speed (L − r_o)/rest + W_o·D̂, capped at vmax, rest ≤ 0.0001 → vmax") {
    const double dt = 0.05, vmax = 500;
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // L = 10000, r_o = 1000, T = 30: s = 9000/30 = 300; elapsed afterwards 0.05
    HitAtTimeState st;
    const ObjectStep a = hit_object_at_time_step(st, {0, 0, 0}, id, {10000, 0, 0}, id, {0, 0, 0}, 1000, 30, dt, vmax);
    CHECK(near(a.pos[0], 300 * dt) && near(a.pos[1], 0) && near(a.pos[2], 0));
    CHECK(a.dir == (Vec3{1, 0, 0}) && a.status == 3 && near(st.elapsed, dt));
    // second tick: rest = 30 − 0.05
    const ObjectStep b = hit_object_at_time_step(st, {0, 0, 0}, id, {10000, 0, 0}, id, {0, 0, 0}, 1000, 30, dt, vmax);
    CHECK(near(b.pos[0], 9000.0 / (30 - dt) * dt));
    // object travel in world axes (M_o · v_o) is added through D̂; r_o ≥ L → distance part 0
    HitAtTimeState s2;
    const ObjectStep c = hit_object_at_time_step(s2, {0, 0, 0}, id, {0, 0, 5000}, kTargetRot, {100, 0, 0}, 6000, 30, dt, vmax);
    const Vec3 w = mat_vec(kTargetRot, {100, 0, 0});
    CHECK(near(c.pos[2], w[2] * dt) && near(c.dir[2], 1));
    // above vmax → vmax; time over → vmax
    HitAtTimeState s3;
    const ObjectStep d = hit_object_at_time_step(s3, {0, 0, 0}, id, {100000, 0, 0}, id, {0, 0, 0}, 0, 30, dt, vmax);
    CHECK(near(d.pos[0], vmax * dt));
    HitAtTimeState s4; s4.elapsed = 30;
    const ObjectStep e = hit_object_at_time_step(s4, {0, 0, 0}, id, {10, 0, 0}, id, {0, 0, 0}, 0, 30, dt, vmax);
    CHECK(near(e.pos[0], vmax * dt));
    // L ≤ 0.001 → direction = forward of the own ship (column 2)
    HitAtTimeState s5;
    const ObjectStep f = hit_object_at_time_step(s5, {0, 0, 0}, kTargetRot, {0, 0, 0}, id, {0, 0, 0}, 0, 30, dt, vmax);
    CHECK(near(f.dir[0], 1) && near(f.dir[1], 0) && near(f.dir[2], 0));
}
