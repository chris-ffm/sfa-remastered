#include "game/ai_avoid.hpp"
#include "test.hpp"

#include <array>
#include <cmath>
#include <cstdio>

using namespace sfa::game;

namespace {
#include "ai_avoid_rows.inc"
#include "ai_avoid_obj_rows.inc"
#include "ai_avoid_beam_rows.inc"
#include "ai_avoid_torp_rows.inc"
#include "ai_avoid_guided_rows.inc"

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol * std::max(1.0, std::fabs(b)); }
bool near3(const Vec3& a, const Vec3& b, double tol) { return near(a[0], b[0], tol) && near(a[1], b[1], tol) && near(a[2], b[2], tol); }
void show(const char* what, int row, const Vec3& got, const Vec3& want) {
    std::fprintf(stderr, "%s row %d: %.12g %.12g %.12g / original %.12g %.12g %.12g\n", what, row, got[0], got[1], got[2], want[0], want[1], want[2]);
}
} // namespace

TEST("Path prediction 0x4a9c20: 61 predictions of 32 steps against gdb values of the original (also disabled, controller bit 0x20000, limit vmax)") {
    int row = 0;
    for (const auto& r : kPredRows) {
        FlightState s;
        s.pos = r.p; s.vel = r.v; s.accel = r.a; s.rot = r.m; s.ang = r.w;
        PathPrediction p;
        predict_path(p, s, r.vmax, (r.sflags & 0x400) != 0, (r.cflags & 0x20000) != 0, r.dt);
        CHECK(p.count == 32);
        for (size_t i = 0; i < 32; ++i) {
            const bool ok = near3(p.pos[i], r.pos[i], 1e-9) && near3(p.fwd[i], r.fwd[i], 1e-9) && near(p.dist[i], r.dist[i], 1e-9);
            if (!ok) { show("prediction position", row, p.pos[i], r.pos[i]); show("prediction ahead", row, p.fwd[i], r.fwd[i]); }
            CHECK(ok);
        }
        ++row;
    }
}

TEST("Speed estimate 0x4f0bb0: 40 cases against gdb values of the original") {
    int row = 0;
    for (const auto& r : kEstRows) {
        const MotionEstimate e = estimate_motion(r.p, r.m, r.vnode, r.h0, r.h1, r.r1, r.t0, r.t1);
        const bool ok = near3(e.vel, r.vel, 1e-9) && near3(e.acc, r.acc, 1e-9) && near3(e.ang, r.ang, 1e-9);
        if (!ok) { show("v", row, e.vel, r.vel); show("a", row, e.acc, r.acc); show("w", row, e.ang, r.ang); }
        CHECK(ok);
        ++row;
    }
}

TEST("Step count 0x4c54d0: limits 1/dt and 16") {
    CHECK(path_steps(32, 0.08) == 16);   // gdb: dt 0,08 → 16
    CHECK(path_steps(32, 0.05) == 20);
    CHECK(path_steps(10, 0.01) == 16);
    CHECK(path_steps(32, 0.01) == 32);
}

TEST("Smallest distance 0x4bf630: 12 cases against gdb values of the original") {
    int row = 0;
    for (const auto& r : kCloseRows) {
        PathPrediction a, b;
        a.count = b.count = 32;
        a.pos = r.apos; a.fwd = r.afwd; a.dist = r.adist; b.pos = r.bpos;
        const ClosestApproach c = closest_approach(a, b, 16);   // dt 0.08 → 16 steps
        const bool ok = near(c.dmin, r.dmin, 1e-12) && near3(c.dir, r.a, 1e-12) && near3(c.own, r.b, 1e-12) && near3(c.other, r.c, 1e-12) &&
                        near3(c.own_fwd, r.d, 1e-12) && c.step == r.step && near(c.dist, r.L, 1e-12);
        if (!ok) std::fprintf(stderr, "distance row %d: %.12g step %d / original %.12g step %d\n", row, c.dmin, c.step, r.dmin, r.step);
        CHECK(ok);
        ++row;
    }
}

TEST("Deflection 0x4bbdf0: 24 cases against gdb values of the original") {
    int row = 0, moved = 0;
    for (const auto& r : kDeflRows) {
        ClosestApproach c;
        c.dmin = r.dmin; c.dir = r.a; c.own = r.b; c.other = r.c; c.own_fwd = r.d; c.step = r.step; c.dist = r.L;
        Vec3 pos = r.pos_i, dir = r.dir_i;
        deflect(pos, dir, r.fwd, r.r, c);
        const bool ok = near3(pos, r.pos_o, 1e-9) && near3(dir, r.dir_o, 1e-9);
        if (!ok) { show("deflection position", row, pos, r.pos_o); show("deflection direction", row, dir, r.dir_o); }
        CHECK(ok);
        if (!(r.pos_i == r.pos_o)) ++moved;
        ++row;
    }
    CHECK(moved > 0);
}

TEST("Evading celestial bodies 0x4bffb0: 40 cases against gdb values of the original (sun, dt 0.01–0.034)") {
    int row = 0, moved = 0;
    for (const auto& r : kObjRows) {
        PathPrediction a;
        a.count = 32;
        a.pos = r.apos; a.fwd = r.afwd; a.dist = r.adist;
        const ClosestApproach c = closest_approach_linear(a, r.q, r.v, r.dt, path_steps(32, r.dt));
        Vec3 pos = r.pos_i, dir = r.dir_i;
        if (r.r > c.dmin) deflect(pos, dir, a.fwd[0], r.r, c);   // 0x4c0668
        const bool ok = near3(pos, r.pos_o, 1e-9) && near3(dir, r.dir_o, 1e-9);
        if (!ok) { show("body position", row, pos, r.pos_o); show("body direction", row, dir, r.dir_o); }
        CHECK(ok);
        if (!(r.pos_i == r.pos_o)) ++moved;
        ++row;
    }
    CHECK(moved > 0);
}

TEST("Evading phaser beams 0x4bcc40: 60 cases against gdb values of the original (beam slipped in by gdb)") {
    int row = 0, moved = 0;
    for (const auto& r : kBeamRows) {
        CHECK(r.r == r.len + r.r_own);   // 0x4c138d: +0x8c + own radius
        PathPrediction a;
        a.count = 32;
        a.pos = r.apos; a.fwd = r.afwd; a.dist = r.adist;
        Vec3 pos = r.pos_i, dir = r.dir_i;
        avoid_beam(pos, dir, a, r.q, r.v, r.dt, r.r, path_steps(32, r.dt));
        const bool ok = near3(pos, r.pos_o, 1e-9) && near3(dir, r.dir_o, 1e-9);
        if (!ok) { show("beam position", row, pos, r.pos_o); show("beam direction", row, dir, r.dir_o); }
        CHECK(ok);
        if (!(r.pos_i == r.pos_o)) ++moved;
        ++row;
    }
    std::fprintf(stderr, "beam: %d of 60 deflected\n", moved);
    CHECK(moved > 0);
}

TEST("Distance point–segment 0x47cb80: before, beside and behind the segment") {
    const Vec3 a{0, 0, 0}, b{0, 0, 10}, u{0, 0, 1};
    CHECK(segment_distance(a, b, u, 10, {0, 3, -4}) == 5.0);   // t ≤ 0 → distance to the start
    CHECK(segment_distance(a, b, u, 10, {3, 0, 5}) == 3.0);    // in between → perpendicular
    CHECK(segment_distance(a, b, u, 10, {0, 4, 13}) == 5.0);   // t ≥ length → distance to the end
}

TEST("Evading torpedoes without target 0x4bd900: 60 cases against gdb values of the original (torpedo slipped in by gdb)") {
    int row = 0, moved = 0;
    for (const auto& r : kTorpRows) {
        PathPrediction a;
        a.count = 32;
        a.pos = r.apos; a.fwd = r.afwd; a.dist = r.adist;
        TorpedoState t;
        t.pos = r.q; t.vel = r.vel; t.dir = r.dir; t.speed = r.speed; t.vmax = r.vmax; t.acc = r.acc;
        Vec3 pos = r.pos_i, dir = r.dir_i;
        avoid_torpedo(pos, dir, a, t, r.dt, r.r, path_steps(32, r.dt));
        const bool ok = near3(pos, r.pos_o, 1e-9) && near3(dir, r.dir_o, 1e-9);
        if (!ok) { show("torpedo position", row, pos, r.pos_o); show("torpedo direction", row, dir, r.dir_o); }
        CHECK(ok);
        if (!(r.pos_i == r.pos_o)) ++moved;
        ++row;
    }
    std::fprintf(stderr, "torpedo: %d of 60 deflected\n", moved);
    CHECK(moved > 0);
}

TEST("Evading homing torpedoes 0x4be6e0: 60 cases against gdb values of the original (torpedo with a plan slipped in by gdb)") {
    int row = 0, moved = 0;
    for (const auto& r : kGuidedRows) {
        PathPrediction a;
        a.count = 32;
        a.pos = r.apos; a.fwd = r.afwd; a.dist = r.adist;
        TorpedoState t;
        t.pos = r.q; t.vel = r.vel; t.dir = r.dir; t.speed = r.speed; t.vmax = r.vmax; t.acc = r.acc;
        Vec3 pos = r.pos_i, dir = r.dir_i;
        avoid_guided_torpedo(pos, dir, a, t, r.rot, r.dt, r.r, path_steps(32, r.dt));
        const bool ok = near3(pos, r.pos_o, 1e-9) && near3(dir, r.dir_o, 1e-9);
        if (!ok) { show("homing position", row, pos, r.pos_o); show("homing direction", row, dir, r.dir_o); }
        CHECK(ok);
        if (!(r.pos_i == r.pos_o)) ++moved;
        ++row;
    }
    std::fprintf(stderr, "homing: %d of 60 deflected\n", moved);
    CHECK(moved > 0);
}

TEST("Point–segment 0x47ce30: before a, behind b, in between") {
    const Vec3 a{0, 0, 0}, b{10, 0, 0}, u{1, 0, 0};
    Vec3 o;
    CHECK(point_segment(a, b, u, 10, {-3, 4, 0}, o) == 5.0 && o == a);
    CHECK(point_segment(a, b, u, 10, {13, 4, 0}, o) == 5.0 && o == b);
    CHECK(point_segment(a, b, u, 10, {5, 2, 0}, o) == 2.0 && o == (Vec3{5, 0, 0}));
    CHECK(point_segment(a, b, u, 10, {0, 2, 0}, o) == 2.0 && o == a);    // t = 0: not > 0 → a
    CHECK(point_segment(a, b, u, 10, {10, 2, 0}, o) == 2.0 && o == b);   // t = len: not < len → b
}

TEST("Segment–segment 0x47ea20: crossing, parallel, swapped outputs, length 0") {
    Vec3 o1, o2;
    // crossing inside: line solution s = t = 5
    CHECK(segment_segment({0, 0, 0}, {10, 0, 0}, {5, -5, 3}, {5, 5, 3}, o1, o2) == 3.0);
    CHECK(o1 == (Vec3{5, 0, 0}) && o2 == (Vec3{5, 0, 3}));
    // parallel: d2 = d3 = √5, d2 wins (≤) → out1 = p1, out2 = q0
    CHECK(near(segment_segment({0, 0, 0}, {10, 0, 0}, {12, 1, 0}, {20, 1, 0}, o1, o2), std::sqrt(5.0), 1e-15));
    CHECK(o1 == (Vec3{10, 0, 0}) && o2 == (Vec3{12, 1, 0}));
    // not parallel, solution outside (s = −1): q0 closest to p → out1 = q0 (swapped as in the original), out2 on p
    CHECK(segment_segment({0, 0, 0}, {10, 0, 0}, {5, 1, 0}, {5, 10, 0}, o1, o2) == 1.0);
    CHECK(o1 == (Vec3{5, 1, 0}) && o2 == (Vec3{5, 0, 0}));
    // own segment of length 0 → point against q
    CHECK(segment_segment({0, 0, 3}, {0, 0, 3}, {-5, 0, 0}, {5, 0, 0}, o1, o2) == 3.0);
    CHECK(o1 == (Vec3{0, 0, 3}) && o2 == (Vec3{0, 0, 0}));
    // both of length 0
    CHECK(segment_segment({0, 0, 3}, {0, 0, 3}, {0, 4, 0}, {0, 4, 0}, o1, o2) == 5.0);
    // other segment of length 0 → q0 against p
    CHECK(segment_segment({0, 0, 0}, {10, 0, 0}, {4, 0, 2}, {4, 0, 2}, o1, o2) == 2.0);
    CHECK(o1 == (Vec3{4, 0, 0}) && o2 == (Vec3{4, 0, 2}));
}

TEST("Warp evasion choice 0x4c2890: axis limit speed·40, approach only, |d|/approach ≤ 1.75") {
    CHECK(warp_avoid_candidate({100, 0, 0}, 200, {100, 0, 0}));
    CHECK(!warp_avoid_candidate({100, 0, 0}, 200, {50, 0, 0}));     // 2 > 1,75
    CHECK(warp_avoid_candidate({175, 0, 0}, 200, {100, 0, 0}));     // exactly 1.75
    CHECK(!warp_avoid_candidate({100, 0, 0}, 200, {-100, 0, 0}));   // moves away
    CHECK(!warp_avoid_candidate({100, 0, 0}, 200, {0, 100, 0}));    // approach 0
    CHECK(warp_avoid_candidate({200, 0, 0}, 200, {200, 0, 0}));     // |d| = lim counts
    CHECK(!warp_avoid_candidate({201, 0, 0}, 200, {500, 0, 0}));
    CHECK(!warp_avoid_candidate({0, 0, 1}, -40, {500, 0, 0}));      // backwards: lim < 0, nothing
}

TEST("Warp evasion 0x4c1950: smallest segment distance chooses segment, point, axis, way, step; R = min(2r, r+2000)") {
    PathPrediction own, oth;
    own.count = oth.count = 32;
    for (int i = 0; i < kPathSteps; ++i) {
        own.pos[size_t(i)] = {0, 0, 10.0 * (i + 1)};
        own.fwd[size_t(i)] = {0, std::sin(0.01 * i), std::cos(0.01 * i)};
        own.dist[size_t(i)] = 10.0 * (i + 1);
        oth.pos[size_t(i)] = {-30 + 10.0 * (i + 1), 5, 30};
    }
    // j = 2: own (0,0,20)…(0,0,30), other (−10,5,30)…(0,5,30) → distance 5, out1 = (0,0,30); j = 3 is equal, does not count
    Vec3 pos{1, 2, 3}, dir{0, 0, 1};
    avoid_ship_warp(pos, dir, own, oth, {0, 0, 0}, {-30, 5, 30}, true, 10, 10, 0.05);
    Vec3 epos{1, 2, 3}, edir{0, 0, 1};
    deflect_beam(epos, edir, beam_side({-10, 5, 30}, {0, 5, 30}, 40, {0, 0, 30}, own.fwd[2]), own.fwd[2], own.dist[2], 3);
    CHECK(pos == epos && dir == edir);
    CHECK(!(pos == (Vec3{1, 2, 3})));
    // loop limit k0 + 2j + 1 < N: nearness only on segment j = 8. N = 20 (dt 0.05) reaches it, N = 16 (dt 1/16) does not.
    for (int i = 0; i < kPathSteps; ++i) oth.pos[size_t(i)] = {1000, 0, 10.0 * (i + 1)};
    oth.pos[8] = {5, 0, 90};
    pos = {1, 2, 3}; dir = {0, 0, 1};
    avoid_ship_warp(pos, dir, own, oth, {0, 0, 0}, {1000, 0, 0}, true, 10, 10, 1.0 / 16);
    CHECK(pos == (Vec3{1, 2, 3}) && dir == (Vec3{0, 0, 1}));
    avoid_ship_warp(pos, dir, own, oth, {0, 0, 0}, {1000, 0, 0}, true, 10, 10, 0.05);
    CHECK(!(pos == (Vec3{1, 2, 3})));
    // own_first = 0: k0 = 1, j ≤ 8 at N = 20 → j = 8 still (1 + 17 < 20); own segment starts at pos[0], end pos[k0 + j]
    pos = {1, 2, 3}; dir = {0, 0, 1};
    avoid_ship_warp(pos, dir, own, oth, {0, 0, 0}, {1000, 0, 0}, false, 10, 10, 1.0 / 16);
    CHECK(pos == (Vec3{1, 2, 3}));
}
