#include "engine/engine.hpp"
#include "formats/image.hpp"
#include "engine/debug_view.hpp"
#include "engine/engine_internal.hpp"
#include "game/ai_avoid.hpp"
#include "game/ai_steer.hpp"
#include "game/attack_points.hpp"
#include "game/combat.hpp"
#include "game/damage.hpp"
#include "game/shipmodel.hpp"
#include "test.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>

using namespace sfa::game;

static sfa::data::ShipDef def() {
    sfa::data::ShipDef d;
    d.num_torpedoes = 10;
    d.damage_modifier["Hull Body"] = 0.25;
    return d;
}

TEST("Combat: AI target choice RShootAtEnemies only up to distance² 64 000 000 (0x4ff8da)") {
    CHECK(ai_shoot_in_range({0, 0, 0}, {8000, 0, 0}));            // equality still counts (test ah,0x41)
    CHECK(!ai_shoot_in_range({0, 0, 0}, {8000.01, 0, 0}));
    CHECK(ai_shoot_in_range({100, 200, 300}, {100 + 4000, 200 + 4000, 300 + 4000}));   // 3·4000² = 48 000 000
    CHECK(!ai_shoot_in_range({0, 0, 0}, {5000, 5000, 5000}));      // 75 000 000
}

TEST("Combat: target choice 0x4ff6c0 – levels, disable bit, 64e6, nearest, best=0 as \"none\"") {
    auto cand = [](int idx, float gap, double d2, bool ph, bool tp, bool dm = false) {
        ShootCandidate c; c.idx = idx; c.gap_sq = gap; c.dist_sq = d2; c.phaser_ready = ph; c.torpedo_ready = tp; c.disable_mark = dm; return c;
    };
    // phasers up to level 3 (6.4e7), torpedo up to level 2 (3.6e7); note only for the weapon in the mask
    ShootChoice c = pick_shoot_target({cand(1, 6.4e7f, 1e6, true, true)}, 0xf, false);
    CHECK(c.idx == 1 && c.phaser && !c.torpedo);
    c = pick_shoot_target({cand(1, 3.6e7f, 1e6, true, true)}, 6, false);
    CHECK(c.idx == 1 && !c.phaser && c.torpedo);
    CHECK(pick_shoot_target({cand(1, 3.7e7f, 1e6, true, true)}, 6, false).idx == -1);   // level 3: no torpedo
    CHECK(pick_shoot_target({cand(1, 0, 1e6, false, true)}, 5, false).idx == -1);       // bank not in the arc
    // disable bit +0x24 requires ship+0x137 bit 8 (phasers) or +0x16b bit 8 (torpedo)
    CHECK(pick_shoot_target({cand(1, 0, 1e6, true, false, true)}, 5, false).idx == -1);
    CHECK(pick_shoot_target({cand(1, 0, 1e6, true, false, true)}, 5, true).idx == 1);
    CHECK(pick_shoot_target({cand(1, 0, 1e6, false, true, true)}, 6, true).idx == -1);
    // distance² ≤ 64e6 (equality counts), the nearest wins, a tie keeps the first
    CHECK(pick_shoot_target({cand(1, 0, 64000000.0, true, false)}, 5, false).idx == 1);
    CHECK(pick_shoot_target({cand(1, 0, 64000001.0, true, false)}, 5, false).idx == -1);
    CHECK(pick_shoot_target({cand(1, 0, 5e6, true, false), cand(2, 0, 2e6, true, false), cand(3, 0, 2e6, true, false)}, 5, false).idx == 2);
    // best = 0 counts as "none yet" (0x4ff8ed): a later candidate replaces the target at distance 0
    c = pick_shoot_target({cand(1, 0, 0.0, true, false), cand(2, 0, 9e6, true, true)}, 0xf, false);
    CHECK(c.idx == 2 && c.phaser && c.torpedo);
}

TEST("Combat: range level 0x502d70 and distance measure 0x5029e0") {
    CHECK(range_stage(0.0f) == 1 && range_stage(2.5e7f) == 1 && range_stage(2.5000002e7f) == 2);
    CHECK(range_stage(3.6e7f) == 2 && range_stage(3.7e7f) == 3 && range_stage(6.4e7f) == 3 && range_stage(6.5e7f) == 4);
    CHECK(range_stage(1e8f) == 4 && range_stage(2.25e8f) == 5 && range_stage(4e8f) == 6 && range_stage(2.5e9f) == 7);
    CHECK(range_stage(1e10f) == 8 && range_stage(2e10f) == 9);
    CHECK(surface_gap_sq({0, 0, 0}, {10, 0, 0}, 3, 4) == 51.0f);   // 100 − 7²
    CHECK(surface_gap_sq({0, 0, 0}, {5, 0, 0}, 3, 4) == 0.0f);     // overlapping → 0
    CHECK(surface_gap_sq({0, 0, 0}, {6300, 0, 0}, 100, 200) == 3.96e7f);   // d² − r², not (d − r)²: 6300² − 300²
    CHECK(range_stage(surface_gap_sq({0, 0, 0}, {6300, 0, 0}, 100, 200)) == 3);   // phaser yes, torpedo no
}

TEST("Target lock: quality 0x51e270 and frame colour 0x522d3f") {
    CHECK(target_quality(true, 1.0, 1) == 1 && target_quality(true, 0.0, 1) == 4 && target_quality(false, 0.3, 3) == 3);
    CHECK(target_quality(true, 0.5, 2) == 3 && target_quality(true, 0.7, 2) == 2);   // ftol truncates: 0.3f · 3 + 2 = 2.9
    TargetFrameStyle st = target_frame_style(true, 2);
    CHECK(st.r5 == 15 && st.g5 == 0 && st.b5 == 0 && st.ticks);
    st = target_frame_style(true, 3);
    CHECK(st.r5 == 15 && st.b5 == 0 && !st.ticks);
    st = target_frame_style(true, 4);
    CHECK(st.g5 == 15 && st.r5 == 0 && st.b5 == 0 && !st.ticks);
    st = target_frame_style(true, 5);
    CHECK(st.b5 == 15 && st.r5 == 0 && st.g5 == 0);
    st = target_frame_style(false, 1);   // without alert red always blue, quality counts as 9
    CHECK(st.b5 == 15 && st.r5 == 0 && !st.ticks && st.quality == 9);
}

TEST("Target lock: frame 0x522cf1, corners 0x522fd0, centre marks 0x523580") {
    auto r = target_frame_rect(10, 20, 30, 40, std::nullopt, 554, 192);
    CHECK(r && r->x0 == 8 && r->x1 == 22 && r->y0 == 28 && r->y1 == 42);
    CHECK(!target_frame_rect(-10, -3, 30, 40, std::nullopt, 554, 192));   // x1 = −1 < 0
    CHECK(!target_frame_rect(1, 0, 1, 0, std::nullopt, 554, 192));        // empty, centre outside
    r = target_frame_rect(1, 0, 1, 0, std::array<int, 2>{5, 6}, 554, 192);
    CHECK(r && r->x0 == 3 && r->x1 == 7 && r->y0 == 4 && r->y1 == 8);
    const auto has = [](const std::vector<PixelStroke>& v, PixelStroke p) {
        for (const auto& s : v) if (s.x0 == p.x0 && s.y0 == p.y0 && s.x1 == p.x1 && s.y1 == p.y1) return true;
        return false;
    };
    auto c = target_corner_strokes({100, 100, 200, 150}, 10, 554, 192);
    CHECK(c.size() == 8 && has(c, {100, 100, 110, 100}) && has(c, {100, 100, 100, 110}) && has(c, {100, 150, 110, 150}) && has(c, {100, 140, 100, 150}));
    CHECK(has(c, {190, 100, 200, 100}) && has(c, {200, 100, 200, 110}) && has(c, {190, 150, 200, 150}) && has(c, {200, 140, 200, 150}));
    // quirk bottom left: horizontal without check x0 < −a, top left drops out
    c = target_corner_strokes({-60, 40, -45, 50}, 10, 554, 192);
    CHECK(has(c, {0, 50, -50, 50}) && !has(c, {0, 40, -50, 40}) && has(c, {0, 40, -45, 40}));
    // quirk bottom right: vertical against height + a (a = 3) instead of + b (b = 10): bottom left draws, bottom right does not
    c = target_corner_strokes({100, 180, 103, 200}, 10, 554, 192);
    CHECK(has(c, {100, 190, 100, 191}) && !has(c, {103, 190, 103, 191}));
    FrameRect m{100, 100, 200, 150};
    auto t = target_mid_ticks(m, 5, 554, 192);
    CHECK(t.size() == 4 && has(t, {95, 125, 100, 125}) && has(t, {200, 125, 205, 125}) && has(t, {150, 95, 150, 100}) && has(t, {150, 150, 150, 155}));
    CHECK(m.x0 == 95 && m.y0 == 95 && m.x1 == 205 && m.y1 == 155);   // rectangle is written back extended
}

TEST("Combat: subsystem mark 0x523950: corners ±8, minimum size 8, visibility check, depth z − 10") {
    // focal length = half width: a point at z = 277 in front of the centre gives ±8 pixels
    auto m = subtarget_mark({0, 0, 277}, 277, 554, 192);
    CHECK(m && m->r.x0 == 269 && m->r.y0 == 88 && m->r.x1 == 285 && m->r.y1 == 104 && m->depth == 267);
    // far away: corners 276/277 and 95/96, pulled up to at least 8 (x0 += 0 − 4, x1 += (272 − 277)/2 + 4 = 279)
    m = subtarget_mark({0, 0, 2770}, 277, 554, 192);
    CHECK(m && m->r.x0 == 272 && m->r.x1 == 279 && m->r.y0 == 91 && m->r.y1 == 98);
    // cross check: behind or inside the camera no mark, also −0
    CHECK(!subtarget_mark({0, 0, 0}, 277, 554, 192) && !subtarget_mark({0, 0, -0.0}, 277, 554, 192) && !subtarget_mark({0, 0, -100}, 277, 554, 192));
    // visibility check: x1 < 0 drops out, x0 = −1 stays
    CHECK(!subtarget_mark({-400, 0, 277}, 277, 554, 192));
    m = subtarget_mark({-270, 0, 277}, 277, 554, 192);
    CHECK(m && m->r.x0 == -1 && m->r.x1 == 15);
}

TEST("Combat: hit side from the direction of the attacker") {
    Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    CHECK(hit_facing(id, {0, 0, 0}, {0, 0, 100}) == Facing::Fore);
    CHECK(hit_facing(id, {0, 0, 0}, {0, 0, -100}) == Facing::Aft);
    CHECK(hit_facing(id, {0, 0, 0}, {100, 0, 0}) == Facing::Starboard);
    CHECK(hit_facing(id, {0, 0, 0}, {-100, 0, 0}) == Facing::Port);
    CHECK(hit_facing(id, {0, 0, 0}, {0, 100, 0}) == Facing::Top);
    CHECK(hit_facing(id, {0, 0, 0}, {0, -100, 0}) == Facing::Bottom);
}

TEST("Combat: banks from the model faces, arc 30°/20°, choice of the nearest ready bank in the arc") {
    sfa::formats::Lwo m;
    m.surface_names = {"PhaserStart 1", "PhaserDir 1", "PhaserStart 2", "PhaserDir 2", "PhotonStart 1", "PhotonDir 1"};
    const float pts[][3] = {{-10, 0, 0}, {-10, 0, 5}, {10, 0, 0}, {10, 0, -5}, {0, 0, 0}, {0, 0, 9}};
    for (int i = 0; i < 6; ++i) {
        m.points.push_back({pts[i][0], pts[i][1], pts[i][2]});
        sfa::formats::LwoPoly p; p.verts = {uint16_t(i)}; p.surface = i;
        m.polys.push_back(p);
    }
    CombatState c = initial_combat(def(), m);
    CHECK(c.phaser_banks.size() == 2 && c.photon_banks.size() == 1);
    CHECK(c.phaser_banks[0].fore && !c.phaser_banks[1].fore);                       // direction z >= 0 = front
    CHECK(std::fabs(c.phaser_banks[0].arc - 3.14159265358979 / 6) < 1e-9);          // 30°
    CHECK(std::fabs(c.photon_banks[0].arc - 3.14159265358979 / 9) < 1e-9);          // 20°
    FlightState f;
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, 1000}, 0, true) == 0);               // target in front: bank 1
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, -1000}, 0, false) == 1);             // target behind: rear bank
    CHECK(pick_bank(c.phaser_banks, f, {1000, 0, 100}, 0, true) == -1);            // target to the side: outside the arc
    c.phaser_banks[0].ready_ms = 500;
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, 1000}, 100, true) == -1);            // still loading
    c.phaser_banks[0].ready_ms = 0;
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, 1000}, 0, true, {false, true}) == -1);   // only front bank off (0x4fd9e0 in the loop)
    c.phaser_banks[1] = c.phaser_banks[0];   // second front bank further back: the switched off nearer one drops out, the other gets its turn
    c.phaser_banks[1].start = {0, 0, -50};
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, 1000}, 0, true) == 0);
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, 1000}, 0, true, {false, true}) == 1);
    c.phaser_banks[0].destroyed = true;   // part pointer +0x34 = 0: 0x4f1b60 does not read it, the nearer bank stays chosen (the shot only fails in 0x46f51c)
    CHECK(pick_bank(c.phaser_banks, f, {0, 0, 1000}, 0, true) == 0);
}

TEST("Combat: RTailGunner bank choice 0x5012f0/0x501090: largest scalar product instead of nearest point, rear banks only") {
    std::vector<Bank> b(3);
    for (auto& x : b) { x.arc = 3.14159265358979 / 4; x.fore = false; x.dir = {0, 0, -1}; }
    b[0].dir = {0.6, 0, -0.8};   // obliquely backwards
    b[2].fore = true; b[2].dir = {0, 0, 1};
    FlightState f;
    // point 0 near but oblique; point 1 far, exactly behind: bank 1 on point 1 wins (cos 1)
    const std::vector<Vec3> pts{{200, 0, -400}, {0, 0, -5000}};   // bank 0 → point 0: cos ≈ 0.984
    BankAim a = pick_bank_centered(b, f, pts, 0, false);
    CHECK(a.bank == 1 && a.point == 1);
    // pick_bank (0x4f1b20) would take the nearest bank in the arc instead
    CHECK(pick_bank(b, f, pts[0], 0, false) == 0);
    // tie: the one found first stays (strictly greater, 0x5013e8)
    b[0].dir = {0, 0, -1};
    a = pick_bank_centered(b, f, {{0, 0, -100}}, 0, false);
    CHECK(a.bank == 0 && a.point == 0);
    // exactly on the arc edge does not count (0x4ff3dc: ≤ cos → outside); outside to the side → nothing
    CHECK(pick_bank_centered(b, f, {{1000, 0, 0}}, 0, false).bank == -1);
    // switched off, loading and front banks drop out
    b[1].ready_ms = 500;
    a = pick_bank_centered(b, f, {{0, 0, -100}}, 100, false, {false, true, true});
    CHECK(a.bank == -1);
}

TEST("Ray test against the model: nearest polygon, points do not count (0x57d4d0)") {
    sfa::formats::Lwo m;
    m.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {-1, -1, 5}, {1, -1, 5}, {1, 1, 5}, {-1, 1, 5}, {0, 0, 2}};
    m.polys.push_back({{8}, 0});                 // one point face (PhaserStart): never hit
    m.polys.push_back({{4, 5, 6, 7}, 0});        // quad at z = 5
    m.polys.push_back({{0, 1, 2, 3}, 0});        // quad at z = 0
    auto h = ray_hit_model(m, {0.5, 0.5, 10}, {0.5, 0.5, -10});
    CHECK(h.poly == 1 && std::fabs(h.t - 0.25) < 1e-9);
    h = ray_hit_model(m, {0.5, 0.5, -10}, {0.5, 0.5, 10});
    CHECK(h.poly == 2);
    CHECK(ray_hit_model(m, {3, 0, 10}, {3, 0, -10}).poly == -1);   // missed
    CHECK(ray_hit_model(m, {0, 0, 10}, {0, 0, 6}).poly == -1);     // segment ends before
}

TEST("Tractor beam range after 0x47d400/0x4e0950, manual p. 59: full strength up to 2000, refused beyond 2500") {
    // falling ramp (a > b) as for the distance factor
    CHECK(ramp(1500, kTractorZeroRange, kTractorFullRange) == 1.0);
    CHECK(ramp(2000, kTractorZeroRange, kTractorFullRange) == 1.0);   // manual: "within 2000 units"
    CHECK(std::fabs(ramp(2500, kTractorZeroRange, kTractorFullRange) - 0.5) < 1e-12);
    CHECK(ramp(2501, kTractorZeroRange, kTractorFullRange) < kTractorMinFactor);   // 0x4e10b3: "too far"
    CHECK(ramp(3000, kTractorZeroRange, kTractorFullRange) == 0.0);
    // rising ramp (a < b) as for the front factor (−r … 0.1r)
    CHECK(ramp(-2, -1, 0.1) == 0.0 && ramp(1, -1, 0.1) == 1.0);
    CHECK(std::fabs(ramp(-0.45, -1, 0.1) - 0.5) < 1e-12);
}

TEST("Grip factor 0x4e0950: cone 0.2π…0.25π, side distance 2r…3r, front −r…0.1r, distance 2000…3000") {
    const Mat3 I{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const Vec3 o{0, 0, 0};
    const double r = 10;
    CHECK(tractor_factor({0, 0, 1000}, I, o, r) == 1.0);
    CHECK(std::fabs(tractor_factor({0, 0, 2500}, I, o, r) - 0.5) < 1e-12);
    CHECK(tractor_factor({0, 0, -1000}, I, o, r) == 0.0);   // behind: angle π, front 0
    CHECK(tractor_factor({1000, 0, 0}, I, o, r) == 0.0);    // abeam: angle π/2, side > 3r
    const double th = 0.225 * 3.141592653589793;             // Kegelmitte
    CHECK(std::fabs(tractor_factor({1000 * std::sin(th), 0, 1000 * std::cos(th)}, I, o, r) - 0.5) < 1e-9);
    CHECK(std::fabs(tractor_factor({0, 25, -5}, I, o, r) - 0.5 * 5.0 / 11.0) < 1e-12);   // side 25 → 0.5; front (−5 + 10) / 11
    CHECK(std::fabs(tractor_factor({0, 0, 0}, I, o, r) - 10.0 / 11.0) < 1e-12);          // |d| = 0: angle π/2, side 0, front 10/11
    const Mat3 yaw{0, 0, 1, 0, 1, 0, -1, 0, 0};              // column 2 (forward) = world +x
    CHECK(std::fabs(tractor_factor({1000, 0, 0}, yaw, o, r) - 1.0) < 1e-12);
    CHECK(tractor_factor({0, 0, 1000}, yaw, o, r) == 0.0);
}

TEST("Reference frame 0x4e03e0: unchanged without precedence, advanced one tick with precedence (0x4f3940)") {
    FlightState s;
    s.pos = {1, 2, 3};
    s.vel = {0, 0, 100};
    s.accel = {0, 0, 20};
    s.ang = {0, 0.5, 0};
    const TractorFrame a = tractor_frame(s, false, 0.05);
    CHECK((a.pos == s.pos && a.rot == s.rot && a.world_vel == Vec3{0, 0, 100}));
    const TractorFrame b = tractor_frame(s, true, 0.05);
    const Mat3 R = mat_mul(s.rot, rotation_from_vector({0, 0.5 * 0.05, 0}));
    CHECK(b.rot == R);
    const Vec3 w = mat_vec(R, {0, 0, 101});
    CHECK(b.world_vel == w);
    CHECK(std::fabs(b.pos[0] - (1 + w[0] * 0.05)) < 1e-12 && std::fabs(b.pos[2] - (3 + w[2] * 0.05)) < 1e-12);
    CHECK(std::fabs(w[0] - 101 * std::sin(0.025)) < 1e-9);   // yaw towards +x (right handed around y)
}

TEST("Path preview of the tractor check 0x4e119d: at most 10 points (0x5a7480), factor 0x4e0950 ≥ 0.5, own position moves along") {
    TractorFrame fr{Mat3{1, 0, 0, 0, 1, 0, 0, 0, 1}, Vec3{0, 0, 0}, Vec3{0, 0, 0}};
    PathPrediction p;
    CHECK(p.count == 32);                      // construction 0x4ac78b, points 0x470b00 = origin: target at own position → factor 10/11
    CHECK(tractor_path_ok(p, fr, 10, 0.05));
    p.count = 0;
    CHECK(tractor_path_ok(p, fr, 10, 0.05));   // count 0 → passed (0x4e11f1)
    p.count = kPathSteps;
    for (auto& q : p.pos) q = {0, 0, 1000};
    CHECK(tractor_path_ok(p, fr, 10, 0.05));
    p.pos[9] = {0, 0, -1000};                  // last checked point behind the ship
    CHECK(!tractor_path_ok(p, fr, 10, 0.05));
    p.pos[9] = {0, 0, 1000};
    p.pos[10] = {0, 0, -1000};                 // point 11 is not looked at any more
    CHECK(tractor_path_ok(p, fr, 10, 0.05));
    // world speed 20000 · 0.05 = 1000 per point: point 0 against 0, point 1 against 1000, point 2 against 2000 (already past)
    fr.world_vel = {0, 0, 20000};
    for (auto& q : p.pos) q = {0, 0, 1500};
    p.count = 2;
    CHECK(tractor_path_ok(p, fr, 10, 0.05));
    p.count = 3;
    CHECK(!tractor_path_ok(p, fr, 10, 0.05));
}

TEST("Processing order 0x4f3940: a before b only if b is in the order; a tractoring ship (+0x4b8) is missing, its target stands in its place") {
    sfa::engine::ShipList ships(3);
    CHECK(sfa::engine::processed_before(ships, 0, 2) && !sfa::engine::processed_before(ships, 2, 0));
    ships[0].combat.tractor_target = 2;   // 0 tractors 2: entry 0 = ship 2, ship 0 missing
    ships[2].combat.tractored_by = 0;
    CHECK(sfa::engine::processed_before(ships, 2, 1));
    CHECK(!sfa::engine::processed_before(ships, 1, 0));   // b missing → 0 (port before: true)
    CHECK(!sfa::engine::processed_before(ships, 0, 1));   // a missing, b present → 0
}

TEST("Towing 0x4df940: speed profile to the holding point ahead of the tug (0; −70; 2(r₁+r₂)), blend with f, release at f = 0 or f · pull ≤ 0.0001, rigid with controller+0x150") {
    const Mat3 I{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const TractorFrame fr{I, {0, 0, 0}, {0, 0, 0}};
    const std::array<float, 3> hold{0.f, kTowHoldY, 100.f};
    const double dt = 0.05;
    int pulls = 0;
    const auto one = [&] { ++pulls; return 1.0; };
    // target 1000 behind the holding point: 0x47b610 puts it onto the profile (top speed 200) → 200 · dt = 10 closer
    Vec3 local{};
    double x = 0;
    profile_position(x, -1000, dt, 0, kTowSpeed, kTowAccel);
    TowResult r = tow_step({0, -70, 1100}, {0, -70, 1100}, fr, 1.0, one, hold, dt, false, local);
    CHECK(!r.release && pulls == 1);
    CHECK(std::fabs(r.pos[2] - (100 - x)) < 1e-9 && std::fabs(r.pos[2] - 1090) < 1e-9);
    CHECK(r.pos[0] == 0 && std::fabs(r.pos[1] + 70) < 1e-12);
    CHECK(std::fabs(local[2] - r.pos[2]) < 1e-12);   // controller+0x150 = Rᵀ · (position' − L)
    // cross check placeholder (900 behind the ship): the holding point lies ahead, z > 0
    r = tow_step({0, -70, 100}, {0, -70, 100}, fr, 1.0, one, hold, dt, false, local);
    CHECK(std::fabs(r.pos[2] - 100) < 1e-9 && r.pos[2] > 0);
    // f = 0.5: half profile target, half own step
    r = tow_step({0, -70, 1200}, {0, -70, 1100}, fr, 1.0, [] { return 0.5; }, hold, dt, false, local);
    profile_position(x, -1000, dt, 0, kTowSpeed, 0.5 * kTowAccel);
    CHECK(std::fabs(r.pos[2] - ((100 - x) * 0.5 + 1200 * 0.5)) < 1e-9);
    // world speed of the tug shifts D: H − W · dt − target
    const TractorFrame moving{I, {0, 0, 0}, {0, 0, 2000}};
    r = tow_step({0, -70, 1100}, {0, -70, 1100}, moving, 1.0, one, hold, dt, false, local);
    profile_position(x, -1100, dt, 0, kTowSpeed, kTowAccel);
    CHECK(std::fabs(r.pos[2] - (100 - x)) < 1e-9);
    // f = 0 → release, pull not asked; f · pull ≤ 0.0001 → release; position stays the proposed one
    pulls = 0;
    r = tow_step({5, 6, 7}, {0, 0, 0}, fr, 0.0, one, hold, dt, false, local);
    CHECK(r.release && pulls == 0 && r.pos == (Vec3{5, 6, 7}));
    r = tow_step({5, 6, 7}, {0, 0, 0}, fr, 0.5, [] { return 0.0002; }, hold, dt, false, local);
    CHECK(r.release && r.pos == (Vec3{5, 6, 7}));
    r = tow_step({5, 6, 7}, {0, 0, 0}, fr, 0.5, [] { return 0.0003; }, hold, dt, false, local);
    CHECK(!r.release);
    // rigid (warp): position = L + R · local, independent of f
    const Mat3 yaw{0, 0, 1, 0, 1, 0, -1, 0, 0};   // columns: x → −z, z → +x
    Vec3 keep{1, 2, 3};
    r = tow_step({9, 9, 9}, {0, 0, 0}, {yaw, {10, 0, 0}, {}}, 0.0, one, hold, dt, true, keep);
    const Vec3 w = mat_vec(yaw, {1, 2, 3});
    CHECK(!r.release && r.pos == (Vec3{10 + w[0], w[1], w[2]}) && keep == (Vec3{1, 2, 3}));
}

TEST("Tractor beam 0x4e0fd0/0x4e0ea0: mass ratio r³ > 64 (0x5a7558), pull B / (B + A) with B = r³ · P · h · 2 (0x5a7378)") {
    CHECK(tractor_mass_ratio(4, 1) == 64.0 && !(tractor_mass_ratio(4, 1) > kTractorMassRatio));   // exactly 64 still works
    CHECK(tractor_mass_ratio(5, 1) == 125.0 && tractor_mass_ratio(1, 5) == 1.0 / 125.0);
    CHECK(tractor_mass_ratio(8, 2) == 64.0);
    // A = 1 · 1000 · 1 = 1000, B = 1 · 1000 · 1 · 2 = 2000 → 2/3
    CHECK(std::fabs(tractor_pull(1, 1, 1000, 1.0f, 1000, 1.0f) - 2.0 / 3.0) < 1e-12);
    // A = 8 · 1000 · 0.5 = 4000, B = 1 · 1000 · 1 · 2 = 2000 → 1/3 < 0.5 (rejection)
    CHECK(std::fabs(tractor_pull(2, 1, 1000, 0.5f, 1000, 1.0f) - 1.0 / 3.0) < 1e-12);
    CHECK(tractor_pull(1, 1, 1000, 1.0f, 0, 1.0f) == 0.0);    // B = 0 (beam without allocation) → 0 (0x4e0f7b)
    CHECK(tractor_pull(1, 1, 1000, 1.0f, 500, 0.0f) == 0.0);  // broken beam
    CHECK(tractor_pull(1, 1, 0, 1.0f, 500, 1.0f) == 1.0);     // target without impulse power: A = 0
}

TEST("Probe 0x51e960: one torpedo (0x51eb78), ship \"prob\" at own position, friendly; target → goto target + 3 · r · direction; from 5 probes on message 0x221/0x222; without torpedoes 0x51e977 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {   // option of the choice window (0x408e46 does not evaluate keys)
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    auto* me = e.debug_player();
    me->combat.torpedoes = 10;
    me->combat.target = -1;
    const size_t n0 = e.debug_ship_count();
    e.trigger_action(115);
    CHECK(me->combat.torpedoes == 9);
    CHECK(e.debug_ship_count() == n0 + 1);
    const int pr = int(n0);
    if (e.debug_ship_count() <= n0) return;
    auto* s = e.debug_ship(pr);
    CHECK(s->def.id == "PROB" && s->name == "Probe");
    CHECK(s->friendly && s->identified && s->system == me->system);
    CHECK(s->flight.pos == me->flight.pos && s->flight.rot == me->flight.rot);
    CHECK(s->probe_owner == p);
    // 0x52b7dc/0x52b7ea: a probe at the start point inside the own ship must not collide with its owner (no collision/explosion sounds)
    (void)e.take_sounds();
    const size_t log_before = e.log().size();
    run(400);
    CHECK(!e.debug_ship_collision(p, pr));
    for (const auto& snd : e.take_sounds())
        CHECK(snd.name != "collide" && snd.name != "shldclld" && snd.name.find("explo") == std::string::npos);
    for (size_t li = log_before; li < e.log().size(); ++li)
        CHECK(e.log()[li].find("collided with Probe") == std::string::npos);
    // without target: 0x480af0 with column 2 of the player rotation, speed probe+0x2f4 = MaxVelocity · 20
    CHECK(!s->ai_goto.on && s->ai_fly.on && s->ai_action == "flyindirection");
    CHECK(std::fabs(s->ai_fly.speed - double(float(s->def.max_velocity * 20.0))) < 1e-3);
    {
        const double fx = double(float(me->flight.rot[2])), fy = double(float(me->flight.rot[5])), fz = double(float(me->flight.rot[8]));
        const double l = std::sqrt(fx * fx + fy * fy + fz * fz);
        CHECK(std::fabs(s->ai_fly.dir[0] - fx / l) < 1e-9 && std::fabs(s->ai_fly.dir[1] - fy / l) < 1e-9 && std::fabs(s->ai_fly.dir[2] - fz / l) < 1e-9);
    }
    // with target: goto to the point target + normalised(own − target position) · 3.0 · target radius
    int q = -1;
    for (int i = 0; i < int(n0); ++i) if (i != p && e.debug_ship(i)->radius > 0) { q = i; break; }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* tg = e.debug_ship(q);
    tg->flight.pos = {me->flight.pos[0] + 1000.0, me->flight.pos[1], me->flight.pos[2]};
    me->combat.target = q;
    e.trigger_action(115);
    auto* s2 = e.debug_ship(int(n0) + 1);
    CHECK(s2->ai_goto.on);
    const double k = double(float(tg->radius) * 3.0f);
    CHECK(std::fabs(s2->ai_goto.target[0] - (tg->flight.pos[0] - k)) < 0.01);
    CHECK(std::fabs(s2->ai_goto.target[1] - tg->flight.pos[1]) < 0.01 && std::fabs(s2->ai_goto.target[2] - tg->flight.pos[2]) < 0.01);
    // limit: 5 probes running → no launch, no torpedo less; a deleted one no longer counts
    me->combat.target = -1;
    for (int i = 0; i < 3; ++i) e.trigger_action(115);
    CHECK(me->combat.torpedoes == 5 && e.debug_ship_count() == n0 + 5);
    e.trigger_action(115);
    CHECK(me->combat.torpedoes == 5 && e.debug_ship_count() == n0 + 5);
    s = e.debug_ship(pr);
    s->deleted = true;
    e.trigger_action(115);
    CHECK(me->combat.torpedoes == 4 && e.debug_ship_count() == n0 + 6);
    me->combat.torpedoes = 0;
    e.trigger_action(115);
    CHECK(me->combat.torpedoes == 0 && e.debug_ship_count() == n0 + 6);
    bool empty = false;
    for (const auto& l : e.log()) if (l.find("probe: no torpedoes") != std::string::npos) empty = true;
    CHECK(empty);
}

TEST("Thrust steps 81–90/100–109 (0x43aeb0 ff., floats 0x5a6170/0x5a618c ff.) and full stop 91 (0x43b130) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    const double fwd[10] = {0.1f, 0.2f, 0.25f, 0.3333333432674408, 0.5f, 0.6666666865348816, 0.75f, 0.8f, 0.9f, 1.0};   // floats from the exe
    const auto& sh = e.ships()[size_t(p)];
    const double vmax = double(float(sh.def.max_velocity * 20.0));   // +0x2f4 (0x51b0b0)
    for (int k = 0; k < 10; ++k) {   // +0x2e4 = +0x2f4 · factor
        e.trigger_action(81 + k);
        CHECK(std::fabs(sh.flight.target_vel[2] - vmax * fwd[k]) < 1e-3);
        e.trigger_action(100 + k);
        CHECK(std::fabs(sh.flight.target_vel[2] + vmax * fwd[k]) < 1e-3);
    }
    e.trigger_action(87);
    e.trigger_action(91);   // manual: "~" = full stop (0x43b130: +0x2e4 = 0)
    CHECK(sh.flight.target_vel[2] == 0.0f);
}

TEST("Transporter 0x51c8c0: no target 0x13, target shields 0x12, range 2000 (0x5a7dec) 0x14, own shields off and on again (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {   // valid target, otherwise 0x51e270 chooses anew every tick
        const auto* c = e.debug_ship(i);
        if (i != pi && !c->camera && c->combat.alive && !c->hidden && !c->cloaked() && !c->unscannable && !c->def.id.empty() && c->system == p->system) { q = i; break; }
    }
    const int tr = p->power.find("Transporter");
    CHECK(q >= 0 && tr >= 0);
    if (q < 0 || tr < 0) return;
    p->power.res[size_t(tr)].online = true;
    const auto logged = [&](const char* s) { int n = 0; for (const auto& l : e.log()) if (l.find(s) != std::string::npos) ++n; return n; };
    p->combat.target = -1;
    e.trigger_action(36);
    CHECK(logged("transporter: no target") == 1);
    auto* o = e.debug_ship(q);
    p->combat.target = q;
    const int os = o->power.find("Shields");
    CHECK(os >= 0);
    if (os < 0) return;
    for (auto& c : o->power.res) if (c.parent == os) c.online = true;
    o->power.res[size_t(os)].online = true;
    e.trigger_action(36);
    CHECK(logged("transporter: target has shields") == 1);
    o->power.res[size_t(os)].online = false;
    o->flight.pos = {p->flight.pos[0] + 2000.5, p->flight.pos[1], p->flight.pos[2]};
    e.trigger_action(36);
    CHECK(logged("transporter: out of range") == 1);
    o->flight.pos = {p->flight.pos[0] + 1999.5, p->flight.pos[1], p->flight.pos[2]};
    const int ps = p->power.find("Shields");
    CHECK(ps >= 0);
    if (ps < 0) return;
    CHECK(e.debug_request_alert(0)); run(3000);   // red: shields up (at green 0x510fc0 blocks switching them on again)
    CHECK(p->power.res[size_t(ps)].online);
    o->flight.pos = {p->flight.pos[0] + 1999.5, p->flight.pos[1], p->flight.pos[2]};
    e.trigger_action(36);
    CHECK(logged("transporter: out of range") == 1);
    CHECK(logged("transporter: no target") + logged("transporter: target has shields") == 2);
    // 0x511a60: switch on again, with activation time through the timer
    const auto& sr = p->power.res[size_t(ps)];
    bool pending = false;
    for (const auto& pt : p->power_timers) if (pt.res == ps) pending = true;
    CHECK(sr.online || pending);
    if (sr.activate_ms > 0) CHECK(!sr.online && pending);   // lowered (0x510e60) and starting up again
    // object as target (type ≠ 1): no shield check, range 4 (0x5a7dbc) · object radius (+0x30, 0x51cc98)
    for (auto& c : o->power.res) if (c.parent == os) c.online = true;
    o->power.res[size_t(os)].online = true;
    o->def.id.clear(); o->radius = 100.0;
    o->flight.pos = {p->flight.pos[0] + 400.5, p->flight.pos[1], p->flight.pos[2]};
    e.trigger_action(36);
    CHECK(logged("transporter: out of range") == 2);
    o->flight.pos = {p->flight.pos[0] + 399.5, p->flight.pos[1], p->flight.pos[2]};
    e.trigger_action(36);
    CHECK(logged("transporter: out of range") == 2 && logged("transporter: target has shields") == 1);
}

TEST("Engineering station ActTrans 0x40ffc0: off → switch on with callback 0x410000, on → use and 0x410000 (second use); anim blocks, after it off (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        const auto* c = e.debug_ship(i);
        if (i != pi && !c->camera && c->combat.alive && !c->hidden && !c->cloaked() && !c->unscannable && !c->def.id.empty() && c->system == p->system) { q = i; break; }
    }
    const int tr = p->power.find("Transporter");
    CHECK(q >= 0 && tr >= 0);
    if (q < 0 || tr < 0) return;
    auto* o = e.debug_ship(q);
    if (const int os = o->power.find("Shields"); os >= 0) o->power.res[size_t(os)].online = false;
    const auto logged = [&](const std::string& s) { int n = 0; for (const auto& l : e.log()) if (l.find(s) != std::string::npos) ++n; return n; };
    const std::string hit = "transporter: " + o->name;
    CHECK(e.debug_open_station(2));
    p->combat.target = q;
    o->flight.pos = {p->flight.pos[0] + 1000.0, p->flight.pos[1], p->flight.pos[2]};
    p->power.res[size_t(tr)].online = false;
    e.debug_eng_click(20, 300);   // press and release: both switch on (0x40fe40 event 0 and 1)
    run(uint32_t(p->power.res[size_t(tr)].activate_ms) + 200);
    p->combat.target = q;
    o->flight.pos = {p->flight.pos[0] + 1000.0, p->flight.pos[1], p->flight.pos[2]};
    CHECK(logged(hit) == 1);                       // callback 0x410000 after switching on: one use, then anim
    CHECK(!p->power.res[size_t(tr)].online);       // 0x41014b: off after that
    // on → use, at 0 callback 0x410000 (use once more); during the anim (0x5ba6e0) without effect
    p->power.res[size_t(tr)].online = true;
    e.debug_eng_click(20, 300);
    CHECK(logged(hit) == 1);
    run(10000);
    p->combat.target = q;
    o->flight.pos = {p->flight.pos[0] + 1000.0, p->flight.pos[1], p->flight.pos[2]};
    p->power.res[size_t(tr)].online = true;
    e.debug_eng_click(20, 300);                    // press: use, use, anim, off; release: blocked
    CHECK(logged(hit) == 3);
    CHECK(!p->power.res[size_t(tr)].online);
}

TEST("Sub target: choice 0x439840, pick 0x439710 (action 92–99) and cycling 0x528ef0 through the table 0x5270cb (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (i != pi && !e.debug_ship(i)->def.id.empty()) { q = i; break; }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* o = e.debug_ship(q);
    // table from the exe: names 0x5bae3c, 0x5bae34, 0x5c58e8, 0x5c58f0, 0x5c3444, 0x5c58b8, 0x5c58e0, 0x5c589c; kind 2 only entry 4 (0x527213)
    const char* names[8] = {"Phasers", "Photons", "Impulse", "Warp", "Engineering", "Tractor Beam", "Sensors", "Cloak"};
    auto look = [&](int i, bool weapons) {
        std::string nm = names[i];
        if (weapons && i == 0) nm = o->def.primary_name;
        if (weapons && i == 1) nm = o->def.secondary_name;
        return i == 4 ? o->power.find_system(nm) : o->power.find(nm);
    };
    // without target: no choice, no sub target
    p->combat.target = -1;
    e.trigger_action(46);
    CHECK(e.debug_submenu() == nullptr);
    e.trigger_action(18);
    CHECK(p->subtarget.type == 0);
    p->combat.target = q;
    e.trigger_action(46);
    if (const auto* m = e.debug_submenu()) {   // only on screens with widget submenu (0x520030 bit 8)
        CHECK(m->keys.size() == 8);
        for (int i = 0; i < 8 && i < int(m->keys.size()); ++i) {
            CHECK(m->keys[size_t(i)].first == '1' + i && m->keys[size_t(i)].second == 92 + i);
            if (look(i, true) < 0) CHECK(m->labels.at(92 + i) == " ------");   // 0x5c350c
        }
    }
    // pick n: a found entry is set (kind 1/2), a missing one changes nothing; after that the choice is closed (0x433e10)
    for (int n = 0; n < 8; ++n) {
        const auto before = p->subtarget;
        e.trigger_action(92 + n);
        CHECK(e.debug_submenu() == nullptr);
        const int r = look(n, true);
        if (r >= 0) CHECK(p->subtarget.type == (n == 4 ? 2 : 1) && p->subtarget.idx == r && p->subtarget.owner == q);
        else CHECK(p->subtarget.type == before.type && p->subtarget.idx == before.idx);
    }
    // cycling: existing entries (table names without weapon substitute) one after the other, at the end the first again
    std::vector<int> order;
    for (int i = 0; i < 8; ++i) if (look(i, false) >= 0) order.push_back(i);
    CHECK(order.size() >= 2);   // otherwise the loop checks nothing
    p->subtarget = {};
    for (size_t k = 0; k < order.size() * 2 + 1; ++k) {
        e.trigger_action(18);
        if (order.empty()) { CHECK(p->subtarget.type == 0); break; }
        const int i = order[k % order.size()];
        CHECK(p->subtarget.type == (i == 4 ? 2 : 1) && p->subtarget.idx == look(i, false));
    }
    // object target (+0x438 kind 2): areas obj+0x78; pick n only with more than n areas, cycling with wrap around
    const std::string id = o->def.id;
    o->def.id.clear();
    o->subtargets.clear();
    o->subtargets.push_back({"Bruecke", {0, 0, 1}});
    o->subtargets.push_back({"Hangar", {0, 1, 0}});
    p->subtarget = {};
    e.trigger_action(95);
    CHECK(p->subtarget.type == 0);
    e.trigger_action(93);
    CHECK(p->subtarget.type == 3 && p->subtarget.idx == 1);
    e.trigger_action(18);
    CHECK(p->subtarget.type == 3 && p->subtarget.idx == 0);
    e.trigger_action(18);
    CHECK(p->subtarget.type == 3 && p->subtarget.idx == 1);
    o->def.id = id;
}

TEST("AI: shooting plan switches to red alert at its start (0x52b3c0 with 0x20000), not again during the plan (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    auto* me = e.debug_player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* s = e.debug_ship(i);
        if (i != p && s->system == me->system && s->combat.alive && !s->deleted && !s->immovable && !s->hidden) { q = i; break; }
    }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    // ship+0x6c (0x515102): name of the .SHP without extension, basis of the learning key 0x488ad0
    CHECK(!s->def.file.empty() && s->def.file.size() <= 4 && !me->def.file.empty());
    s->flight.pos = {me->flight.pos[0] + 30000.0, me->flight.pos[1], me->flight.pos[2]};   // out of range
    s->combat.disabled = false;
    s->alert = 2; s->alert_set = true;
    s->ai_action = "attack"; s->ai_target = p;
    run(100);
    CHECK(s->alert == 0);   // Wurzelaufbau 0x4886d0 → GoToRedAlertProcess
    s->alert = 2;   // for instance back to green by script: the running plan does not switch again
    run(100);
    CHECK(s->alert == 2);
}

TEST("AI aim point 0x4ff9a0: nearest attack point, best sub target, without sub target attack point, exclusive mode (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    auto* me = e.debug_player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* s = e.debug_ship(i);
        if (i != p && s->system == me->system && s->combat.alive && !s->deleted && !s->immovable && !s->hidden && !s->combat.photon_banks.empty()) { q = i; break; }
    }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->combat.disabled = false;
    auto place = [&](double gap_sq) {   // player in the direction of the first tube, distance measure gap_sq (0x5029e0) to the ship centre
        const double r = double(float(s->radius)) + double(float(me->radius));
        const double d = std::sqrt(gap_sq + r * r);
        const auto bd = sfa::game::bank_world_dir(s->flight, s->combat.photon_banks[0]);
        const auto& f = s->flight;
        me->flight.pos = {f.pos[0] + bd[0] * d, f.pos[1] + bd[1] * d, f.pos[2] + bd[2] * d};
        me->flight.vel = {0, 0, 0};
    };
    place(30000000.0);
    s->combat.target = p;   // RShootAtEnemies sets the target before 0x4ff9a0 (ai_plan.cpp, m.shoot)
    // 0x4ffa30 → 0x4ff9a0: nearest attack point of the target, best sub target, 0x5290e0 sets it at the shooter, aim point = polygon centre
    namespace g = sfa::game;
    const auto& f = me->flight;
    const g::Vec3 rel = g::mat_tvec(f.rot, {s->flight.pos[0] - f.pos[0], s->flight.pos[1] - f.pos[1], s->flight.pos[2] - f.pos[2]});
    const int ip = g::nearest_attack_point(me->attack_points, rel);
    CHECK(ip >= 0);
    if (ip < 0) return;
    auto& subs = me->attack_points[size_t(ip)].subs;
    CHECK(!subs.empty());
    std::vector<double> sc;
    for (const auto& st : subs) {
        double h = 0;
        if (const int r = g::sub_target_resource(st, me->power); r >= 0) h = me->power.res[size_t(r)].health;
        else h = g::system_health(me->power.systems[size_t(st.index)].hit_points, me->power.systems[size_t(st.index)].damage);
        double seg = 0;
        if (st.shield_seg >= 0) seg = me->power.res[size_t(me->power.find(me->shield_model.surface_names[size_t(st.shield_seg)]))].health;
        sc.push_back(g::sub_target_score(g::kSubTargetWeights[size_t(st.weight_slot)], seg, false, false, h));
    }
    const auto& best = subs[size_t(g::best_sub_target(sc))];
    g::Vec3 l{}, want{}, got{};
    CHECK(g::sub_target_local(best, me->power, me->res_areas, me->sys_areas, me->model, l));
    const g::Vec3 w = g::mat_vec(f.rot, l);
    want = {f.pos[0] + w[0], f.pos[1] + w[1], f.pos[2] + w[2]};
    CHECK(e.debug_ai_aim_point(q, p, got) && got == want);
    CHECK(s->subtarget.type == best.kind && s->subtarget.owner == p);
    // without sub target: attack point (0x4faec0/0x4f2860); in exclusive mode no shot (0x4ffad6)
    const auto keep = subs;
    subs.clear();
    CHECK(e.debug_ai_aim_point(q, p, got));
    CHECK(s->subtarget.type == 0);   // 0x528d00 has cleared the sub target, without sub target nobody sets a new one
    g::Vec3 ap{};
    CHECK(g::attack_point_local(me->attack_points[size_t(ip)], me->power, me->res_areas, me->model, ap));
    const g::Vec3 aw = g::mat_vec(f.rot, ap);
    CHECK(got[0] == f.pos[0] + aw[0] && got[1] == f.pos[1] + aw[1] && got[2] == f.pos[2] + aw[2]);
    s->avoid_ctl.exclusive_target = true;
    CHECK(!e.debug_ai_aim_point(q, p, got));
    subs = keep;   // with sub target exclusive mode shoots too: all values 0, the first entry counts (0x4ff9f5)
    CHECK(g::sub_target_local(subs[0], me->power, me->res_areas, me->sys_areas, me->model, l));
    const g::Vec3 w0 = g::mat_vec(f.rot, l);
    CHECK(e.debug_ai_aim_point(q, p, got) && got[0] == f.pos[0] + w0[0] && got[1] == f.pos[1] + w0[1] && got[2] == f.pos[2] + w0[2]);
}

TEST("AI lead 0x4f39b0: resting target directly, lead for speed, acceleration only from step 2 (without own_first) and limited to ±vmax") {
    namespace g = sfa::game;
    const g::Mat3 I{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const g::Vec3 o{0, 0, 0}, P{0, 0, 1000}, z{0, 0, 0};
    auto near = [](const g::Vec3& d, double x) {   // expected direction (x, 0, 1000)/|…|
        const double l = std::sqrt(x * x + 1e6);
        return std::fabs(d[0] - x / l) < 1e-12 && std::fabs(d[1]) < 1e-12 && std::fabs(d[2] - 1000 / l) < 1e-12;
    };
    // range 8000 · t: only at t = 0.15 (step 3) above 1000
    g::Lead l = g::phaser_lead(o, P, P, I, z, z, z, 1000, 0.05, false, 8000);
    CHECK(near(l.dir, 0) && l.iter == 3);
    CHECK(std::fabs(l.reach - 8000 * 0.15) < 1e-9);   // radius output 0x4f7020: range of the last step
    // speed 100 sideways: step 1 without own_first without position step (gate 0x4f4580), steps 2 and 3 5 each → 10
    l = g::phaser_lead(o, P, P, I, {100, 0, 0}, z, z, 1000, 0.05, false, 8000);
    CHECK(near(l.dir, 10) && l.iter == 3);
    // the same speed with own_first: all three steps → 15
    l = g::phaser_lead(o, P, P, I, {100, 0, 0}, z, z, 1000, 0.05, true, 8000);
    CHECK(near(l.dir, 15) && l.iter == 3);
    // range stays 0 in the first step (0x4f42a4, set only at t > dt): even a very fast beam ends only in step 2
    l = g::phaser_lead(o, P, P, I, z, z, z, 1000, 0.05, false, 1e9);
    CHECK(near(l.dir, 0) && l.iter == 2);
    // acceleration 1000, vmax 10: without own_first step 1 unchanged, then 10 · 0.05 per step → x = 1.0
    l = g::phaser_lead(o, P, P, I, z, {1000, 0, 0}, z, 10, 0.05, false, 8000);
    CHECK(near(l.dir, 1.0));
    // own_first: speed already in the first step → x = 1.5
    l = g::phaser_lead(o, P, P, I, z, {1000, 0, 0}, z, 10, 0.05, true, 8000);
    CHECK(near(l.dir, 1.5));
    // too slow for 64 s: the best approach step stays the last (distance − range keeps falling)
    l = g::phaser_lead(o, P, P, I, z, z, z, 1000, 0.05, false, 1);
    CHECK(near(l.dir, 0) && l.iter == 1280);
}

TEST("Torpedo lead 0x4f39b0 (flag +0x24), refinement 0x4f2f80 and quality 0x4f2b00") {
    namespace g = sfa::game;
    const g::Mat3 I{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const g::Vec3 o{0, 0, 0}, P{0, 0, 1000}, z{0, 0, 0};
    // quality: X1 = X0 → 1.0 (0x4f2c69); otherwise 1 / (1 + perpendicular distance): line (0,0,0)→(0,0,10), target (3,0,0) → 1/4
    CHECK(g::torpedo_score(P, o, o, 10, 10, {0, 0, 1}) == 1.0);
    CHECK(std::fabs(g::torpedo_score({3, 0, 0}, {0, 0, 10}, o, 0, 0, {0, 0, 1}) - 0.25) < 1e-12);
    // refinement: resting bank → u = 0, q = 0, α = 0 → direction to the target
    g::Vec3 out{};
    CHECK(g::torpedo_refine(P, o, o, 10, 5, out));
    CHECK(std::fabs(out[0]) < 1e-12 && std::fabs(out[1]) < 1e-12 && std::fabs(out[2] - 1) < 1e-12);
    // |q| ≥ 1 ([0x5a7a08]): u = (10,0,0), w = (0,0,100), v = (0,0,100), |w × u| = 1000 → q = 10 → false, out = 0
    out = {1, 1, 1};
    CHECK(!g::torpedo_refine({0, 0, 100}, {10, 0, 0}, o, 1, 0, out));
    CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0);
    // lead, everything at rest: s = 0.25 · 400 = 100 (acceleration 0), range only from step 2, 5 each → above 1000 in step 202
    g::Lead l = g::torpedo_lead(o, P, P, I, z, 0.05, false, z, 400, 0);
    CHECK(l.iter == 202 && std::fabs(l.dir[2] - 1) < 1e-12 && std::fabs(l.dir[0]) < 1e-12);
    // acceleration 1000: s = 150, 200, …, 400 (step 2–7, range 82.5), then 20 each → above 1000 in step 53
    l = g::torpedo_lead(o, P, P, I, z, 0.05, false, z, 400, 1000);
    CHECK(l.iter == 53);
    // target sideways (speed 100, without own_first only from step 2, 5 each), s = 1000 (50 each): 50m > √(25m² + 10⁶) from m = 21
    // → step 22 at x = 105; resting bank → refinement aims at the best aim point (α = 0)
    l = g::torpedo_lead(o, P, P, I, {100, 0, 0}, 0.05, false, z, 4000, 0);
    const double L = std::sqrt(105.0 * 105.0 + 1e6);
    CHECK(l.iter == 22 && std::fabs(l.dir[0] - 105 / L) < 1e-9 && std::fabs(l.dir[2] - 1000 / L) < 1e-9);
}

TEST("Object lead 0x4f5850: step rot·vel without dt, range from t > dt, counter − 1, refinement photon only") {
    namespace g = sfa::game;
    const g::Mat3 I{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const g::Vec3 o{0, 0, 0}, P{0, 0, 1000}, z{0, 0, 0};
    // phasers 4000, at rest: range 4000 · t, step 1 still 0; step 6 (t = 0.3): 1200 > 1000 → iter 5
    g::Lead l = g::object_lead(o, P, I, z, z, 0.05, false, z, 4000, 0, 0);
    CHECK(l.iter == 5 && std::fabs(l.t - 0.3) < 1e-12 && std::fabs(l.dir[2] - 1) < 1e-12);
    // speed (1,0,0) acts fully per step (no dt factor, 0x4f620f): step 6 at x = 6
    l = g::object_lead(o, P, I, {1, 0, 0}, z, 0.05, false, z, 4000, 0, 0);
    const double L6 = std::sqrt(36.0 + 1e6);
    CHECK(l.iter == 5 && std::fabs(l.dir[0] - 6 / L6) < 1e-12 && std::fabs(l.dir[2] - 1000 / L6) < 1e-12);
    // centre +0x38 through rot: x → y rotated, c = (5,0,0) → aim point (0,5,1000)
    const g::Mat3 R{0, -1, 0, 1, 0, 0, 0, 0, 1};
    l = g::object_lead(o, P, R, z, {5, 0, 0}, 0.05, false, z, 4000, 0, 0);
    const double L5 = std::sqrt(25.0 + 1e6);
    CHECK(std::fabs(l.dir[1] - 5 / L5) < 1e-12 && std::fabs(l.dir[0]) < 1e-12);
    // never better (range 0): iter stays 1000, t 0, direction to the start aim point
    l = g::object_lead(o, P, I, z, z, 0.05, false, z, 0, 0, 0);
    CHECK(l.iter == 1000 && l.t == 0 && std::fabs(l.dir[2] - 1) < 1e-12);
    // photon at rest: s = 0.25 · 400 = 100, from step 2 5 each → above 1000 in step 202 → iter 201; resting bank → refinement to the target
    l = g::object_lead(o, P, I, z, z, 0.05, true, z, 0, 400, 0);
    CHECK(l.iter == 201 && std::fabs(l.dir[2] - 1) < 1e-12 && std::fabs(l.dir[0]) < 1e-12);
    CHECK(g::torpedo_lead_ms(l.iter, 0.05) == 10050);
}

TEST("Random 0x47abe0 (ran2) against the original (gdb, first call from the start state) and scatter 0x4f57e0/0x4f5281") {
    namespace g = sfa::game;
    g::Ran2 r;
    const double v = r.next();
    CHECK(r.idum == 1454538876 && r.idum2 == 40692 && r.iy == 612850790);   // values from the original after the first call
    CHECK(v == 612850790 * 4.656613057391769e-10);
    // accuracy 1: no scatter, no random used up
    g::Ran2 a, b;
    g::Vec3 d{0, 0, 1};
    g::ai_scatter(d, 1.0, a);
    CHECK(d[0] == 0 && d[1] == 0 && d[2] == 1 && a.idum == -1);
    // accuracy 0: p = 0.05, per axis d − random · 0.1 + 0.05, then normalised
    g::ai_scatter(d, 0.0, a);
    const double x = 0.05 - b.next() * 0.1, y = 0.05 - b.next() * 0.1, z = 1.05 - b.next() * 0.1, l = std::sqrt(x * x + y * y + z * z);
    CHECK(std::fabs(d[0] - x / l) < 1e-15 && std::fabs(d[1] - y / l) < 1e-15 && std::fabs(d[2] - z / l) < 1e-15);
}

TEST("Random start 0x47ff80: ran2(−(frame counter & 0x40000000)) once, result discarded") {
    namespace g = sfa::game;
    g::Ran2 a, b;
    g::ran2_startup(a, 123);   // mask 0 → stored idum −1 → like the first call from the start state
    CHECK(a.idum == 1454538876 && a.idum2 == 40692 && a.iy == 612850790);
    g::ran2_startup(b, 0x40000001);   // bit 30 set → reshuffle with 0x40000000
    g::Ran2 c;
    c.next(-0x40000000);
    CHECK(b.idum == c.idum && b.idum2 == c.idum2 && b.iy == c.iy && b.idum != a.idum);
}

TEST("Torpedo lifetime 0x52e041: tube+0x18 + 100 ms without homing, running time ftol(best_iter · dt · 1000)") {
    namespace g = sfa::game;
    CHECK(g::torpedo_lead_ms(3, 0.05) == 150);
    CHECK(g::torpedo_lead_ms(0, 0.05) == 0);
    CHECK(g::torpedo_life_ms(1546, 150, false) == 250);
    CHECK(g::torpedo_life_ms(1546, 150, true) == 1546);    // homing (+0x78 ≠ 0): unchanged
    CHECK(g::torpedo_life_ms(1546, 0, false) == 1546);     // never set (tube zeroed)
    CHECK(g::torpedo_life_ms(1546, 1546, false) == 1546);  // not smaller than ship+0x17c
    CHECK(g::torpedo_life_ms(1546, 1545, false) == 1645);
}

TEST("Torpedo block 0x4fb7b0: radius · 1.2, path from index 0/1 without nodes, accelerated torpedo without dt") {
    namespace g = sfa::game;
    const g::Vec3 o{0, 0, 0}, ez{0, 0, 1}, still{0, 0, 0};
    std::array<g::Vec3, g::kPathSteps> path{};
    auto far = [&] { for (auto& p : path) p = {0, 0, -1e6}; };
    far();
    // speed 0.25 · 8000 = 2000 per step (without dt). Point 0 50 beside the first segment: 45 · 1.2 = 54 blocked, 40 · 1.2 = 48 free
    path[0] = {50, 0, 1000};
    CHECK(g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {50, 0, 500}, 45, path.data(), g::kPathSteps, false));
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {50, 0, 500}, 40, path.data(), g::kPathSteps, false));
    // the node position itself does not count (unlike 0x4fb1d0): path far away → free although the node lies on the line
    far();
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {0, 0, 500}, 100, path.data(), g::kPathSteps, false));
    // own_first: start at index 1, point 0 is skipped
    path[0] = {0, 0, 1000};
    CHECK(g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {0, 600, 600}, 100, path.data(), g::kPathSteps, false));
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {0, 600, 600}, 100, path.data(), g::kPathSteps, true));
    // acceleration 1000 per step: positions 3000, 7000, 12000; point 2 600 beside the third segment → blocked (720 > 600),
    // without acceleration the third segment ends at 6000 → free
    far();
    path[2] = {0, 600, 10000};
    CHECK(g::torpedo_path_blocked(o, ez, still, 8000, 1000, 0.05, 0.15, {0, 600, 600}, 600, path.data(), g::kPathSteps, false));
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {0, 600, 600}, 600, path.data(), g::kPathSteps, false));
    // time limit: t = 0.10 allows only two segments
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 1000, 0.05, 0.10, {0, 600, 600}, 600, path.data(), g::kPathSteps, false));
    // speed of the shooter 1000 is added: step 3000, point 1 600 beside 3000…6000 → blocked; without speed (2000…4000) free
    far();
    path[1] = {0, 600, 5000};
    CHECK(g::torpedo_path_blocked(o, ez, {0, 0, 1000}, 8000, 0, 0.05, 0.15, {0, 600, 600}, 600, path.data(), g::kPathSteps, false));
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.15, {0, 600, 600}, 600, path.data(), g::kPathSteps, false));
    // t = 0: t + 0.1 · dt < dt → free
    path[0] = {0, 0, 1000};
    CHECK(!g::torpedo_path_blocked(o, ez, still, 8000, 0, 0.05, 0.0, {0, 600, 600}, 100, path.data(), g::kPathSteps, false));
}

TEST("Line of sight: segment distance 0x47cb80 and phaser block 0x4fb1d0 (cone, radius · 1.1, path prediction, time limit t + 0.1 · dt)") {
    namespace g = sfa::game;
    const g::Vec3 o{0, 0, 0}, ez{0, 0, 1};
    auto eq = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    CHECK(eq(g::segment_point_distance(o, {0, 0, 10}, ez, 10, {3, 0, 5}), 3));     // sideways: |w × dir|
    CHECK(eq(g::segment_point_distance(o, {0, 0, 10}, ez, 10, {3, 0, -4}), 5));    // before the start: |x − a|
    CHECK(eq(g::segment_point_distance(o, {0, 0, 10}, ez, 10, {0, 4, 13}), 5));    // behind the end: |x − b|

    std::array<g::Vec3, g::kPathSteps> path{};
    for (auto& p : path) p = {0, 0, -1e6};   // far behind: hits no segment
    // ship 50 beside the line of fire: radius 100 · 1.1 = 110 > 50 → blocked, radius 40 · 1.1 = 44 → free
    CHECK(g::phaser_path_blocked(o, ez, 8000, 0.05, 0.15, {50, 0, 500}, 100, path.data(), g::kPathSteps, false));
    CHECK(!g::phaser_path_blocked(o, ez, 8000, 0.05, 0.15, {50, 0, 500}, 40, path.data(), g::kPathSteps, false));
    // behind the bank (cos < 0) and more than 1000 outside the 0.866 cone: never blocked
    CHECK(!g::phaser_path_blocked(o, ez, 8000, 0.05, 0.15, {0, 0, -500}, 1e5f, path.data(), g::kPathSteps, false));
    CHECK(!g::phaser_path_blocked(o, ez, 8000, 0.05, 0.15, {1000, 0, 1000}, 1e5f, path.data(), g::kPathSteps, false));
    // path prediction: point 1 lies on the third segment (16000…24000), checked only as long as τ ≤ t + 0.1 · dt
    path[1] = {0, 0, 20000};
    CHECK(g::phaser_path_blocked(o, ez, 8000, 0.05, 0.15, {0, 600, 600}, 100, path.data(), g::kPathSteps, false));
    CHECK(!g::phaser_path_blocked(o, ez, 8000, 0.05, 0.10, {0, 600, 600}, 100, path.data(), g::kPathSteps, false));
    // own_first: index starts at 0 instead of at the node, point 1 belongs to the second segment (8000…16000): 20000 free, 12000 blocked
    CHECK(!g::phaser_path_blocked(o, ez, 8000, 0.05, 0.10, {0, 600, 600}, 100, path.data(), g::kPathSteps, true));
    path[1] = {0, 0, 12000};
    CHECK(g::phaser_path_blocked(o, ez, 8000, 0.05, 0.10, {0, 600, 600}, 100, path.data(), g::kPathSteps, true));
    // t = 0 (no hit point found): t + 0.1 · dt < dt → free, even right on the line
    CHECK(!g::phaser_path_blocked(o, ez, 8000, 0.05, 0.0, {0, 0, 500}, 100, path.data(), g::kPathSteps, false));
}

TEST("AI phase D: plan tree AI for attack, agent with PRoot, red alert in the root construction 0x4886d0 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    auto* me = e.debug_player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* s = e.debug_ship(i);
        if (i != p && s->system == me->system && s->combat.alive && !s->deleted && !s->immovable && !s->hidden) { q = i; break; }
    }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->flight.pos = {me->flight.pos[0] + 30000.0, me->flight.pos[1], me->flight.pos[2]};
    s->combat.disabled = false;
    s->alert = 2; s->alert_set = true;
    s->ai_action = "attack"; s->ai_target = p;
    run(1000);
    const sfa::game::PlanAgent* a = e.plan_agent(q);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK(a->root() && a->root()->name == "PRoot");
    CHECK(s->alert == 0);
    const auto lines = sfa::engine::debug_plan_lines(*a, 10);
    CHECK(!lines.empty() && lines[0].rfind("PRoot", 0) == 0);
    bool loaded = false, gap = false;
    for (const auto& l : a->log) {
        loaded = loaded || l.rfind("  Loading ", 0) == 0;
        gap = gap || l.rfind("not implemented:", 0) == 0;
    }
    CHECK(loaded && !gap);   // one manoeuvre loaded under PRoot (random draw 0x475ce0), no gap in the agent log
    // sensor record 0x4aaa70: created by the leaf rules; target not cloaked → detected, position = target (at most one tick of dead reckoning)
    const sfa::game::TrackRecord* r = e.plan_track_of(q, p);
    CHECK(r != nullptr);
    if (r) {
        CHECK(r->seen && r->ticks == 0);
        double d = 0;
        for (size_t k = 0; k < 3; ++k) d += (r->pos[k] - me->flight.pos[k]) * (r->pos[k] - me->flight.pos[k]);
        CHECK(std::sqrt(d) < 200.0);
    }
}

TEST("Target change 0x528830/0x5289a0: ships in list order, then first object, then from the start again") {
    using sfa::game::TargetSlot;
    // 0 player (not selectable), 1 ship, 2 object with sub targets, 3 ship, 4 ship not selectable, 5 object with sub targets
    const std::vector<TargetSlot> s{{true, false}, {true, true}, {false, true}, {true, true}, {true, false}, {false, true}};
    CHECK(sfa::game::cycle_target_pick(s, -1, 1) == 1);   // no target: first ship
    CHECK(sfa::game::cycle_target_pick(s, 1, 1) == 3);
    CHECK(sfa::game::cycle_target_pick(s, 3, 1) == 2);    // behind the last ship: first object (0x528855)
    CHECK(sfa::game::cycle_target_pick(s, 2, 1) == 1);    // object is target: exit start of list (0x52884a), so first ship
    CHECK(sfa::game::cycle_target_pick(s, -1, -1) == 3);  // backwards: last ship (0x510460)
    CHECK(sfa::game::cycle_target_pick(s, 1, -1) == 5);   // before the first ship: last object (0x4683f0)
    CHECK(sfa::game::cycle_target_pick(s, 5, -1) == 3);
    const std::vector<TargetSlot> only_obj{{true, false}, {false, true}};
    CHECK(sfa::game::cycle_target_pick(only_obj, 1, 1) == 1 && sfa::game::cycle_target_pick(only_obj, -1, -1) == 1);
    const std::vector<TargetSlot> none{{true, false}, {false, false}};
    CHECK(sfa::game::cycle_target_pick(none, 0, 1) == -1);   // 0x52889b: clear target
    const std::vector<TargetSlot> one{{true, false}, {true, true}};
    CHECK(sfa::game::cycle_target_pick(one, 1, 1) == 1);     // only ship: wrap around (0x528874) lands on it again
}

TEST("Station target change 0x528b10/0x528c00: an object target runs through the objects first") {
    using sfa::game::TargetSlot;
    using sfa::game::station_target_pick;
    // 0 player, 1 ship, 2 body, 3 ship, 4 ship not selectable, 5 body
    const std::vector<TargetSlot> s{{true, false}, {true, true}, {false, true}, {true, true}, {true, false}, {false, true}};
    CHECK(station_target_pick(s, -1, 1) == 1);    // no target: first ship (0x5288c0(0))
    CHECK(station_target_pick(s, 1, 1) == 3);
    CHECK(station_target_pick(s, 3, 1) == 2);     // behind the last ship: first object
    CHECK(station_target_pick(s, 2, 1) == 5);     // object is target: next object (0x528930(cur))
    CHECK(station_target_pick(s, 5, 1) == 1);     // behind the last object: first ship
    CHECK(station_target_pick(s, 5, -1) == 2);    // backwards 0x528aa0
    CHECK(station_target_pick(s, 2, -1) == 3);    // before the first object: last ship (0x528a30(0))
    CHECK(station_target_pick(s, 1, -1) == 5);    // before the first ship: last object
    const std::vector<TargetSlot> only_obj{{true, false}, {false, true}};
    CHECK(station_target_pick(only_obj, 1, 1) == 1);   // only object: wrap around through "first object"
    const std::vector<TargetSlot> none{{true, false}, {false, false}};
    CHECK(station_target_pick(none, -1, 1) == -1);     // 0x528d00(…, 0)
}

TEST("Nearest enemy 0x528720: from the player, strictly smaller only, upper limit 2^46") {
    using sfa::game::EnemySlot;
    const sfa::game::Vec3 p{0, 0, 0};
    std::vector<EnemySlot> s{{false, {1, 0, 0}}, {true, {300, 0, 0}}, {true, {0, 200, 0}}, {true, {0, 0, -200}}, {true, {9e6, 0, 0}}};
    CHECK(sfa::game::nearest_enemy_pick(s, p) == 2);   // 3 is equally far: the first stays (fcom without equality)
    const std::vector<EnemySlot> far{{true, {9e6, 0, 0}}};
    CHECK(sfa::game::nearest_enemy_pick(far, p) == -1);  // 8.1e13 > 2^46 ≈ 7.04e13: never chosen
    CHECK(sfa::game::nearest_enemy_pick({}, p) == -1);
}

TEST("Target change with object (loadobject: without ship type, hidden, sub targets) and target check 0x51e270 (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* c = e.debug_ship(i);
        if (i == pi || c->camera) continue;
        if (q < 0 && c->combat.alive && !c->hidden && c->system == p->system) { q = i; continue; }
        c->hidden = true;   // all others not selectable
    }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* o = e.debug_ship(q);
    o->def.id.clear(); o->hidden = true; o->combat.alive = false;   // like loadobject
    p->combat.target = -1;
    e.trigger_action(16);
    CHECK(p->combat.target == -1);   // not selectable without sub targets (0x528862: +0x78 = 0)
    o->subtargets.push_back({"bridge", {0, 0, 0}});
    e.trigger_action(16);
    CHECK(p->combat.target == q);    // first object (0x52888d, kind 2)
    run(200);
    CHECK(p->combat.target == q);    // object target in the sector stays (0x51e2ba)
    o->system = "elsewhere";
    run(100);
    CHECK(p->combat.target == -1);   // outside the sector: 0x528720 finds no enemy → clear
}

TEST("Target keys trigger type 2 actions (0x434555 → 0x4341c0: ascii table without type filter), nearest enemy without friendlies (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    std::vector<int> cand;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* c = e.debug_ship(i);
        if (i == pi || c->camera) continue;
        if (cand.size() < 2 && !c->def.id.empty() && !c->deleted) {   // make two ships selectable
            c->hidden = false; c->combat.alive = true; c->unscannable = false; c->system = p->system; cand.push_back(i); continue;
        }
        c->hidden = true;
    }
    CHECK(cand.size() == 2);
    if (cand.size() != 2) return;
    auto* a = e.debug_ship(cand[0]); auto* b = e.debug_ship(cand[1]);
    a->friendly = false; b->friendly = false;
    a->flight.pos = p->flight.pos; a->flight.pos[0] += 1000;   // a closer than b
    b->flight.pos = p->flight.pos; b->flight.pos[0] += 5000;
    auto press = [&](int sc, int kc) { sfa::engine::InputEvent ev; ev.scancode = sc; ev.keycode = kc; e.key_event(ev, true); e.key_event(ev, false); };
    {   // binding file with event keys (list 1) for the actions of type 2: j, u, l
        const std::string kbf = (std::filesystem::temp_directory_path() / "sfa_test_target_keys.kbf").string();
        CHECK(e.keys().save(kbf));
        { std::ofstream f(kbf, std::ios::app | std::ios::binary); f << "1 106 119\r\n1 117 117\r\n1 108 118\r\n"; }
        CHECK(e.keys().load(kbf));
        std::remove(kbf.c_str());
    }
    if (e.keys().layout() == 0) e.key(57); else press(225, 0);   // key(57) above was caps lock: off again (0x55b6e0), otherwise j = 'J'
    p->combat.target = -1;
    press(13, 'j');                       // nearest enemy (119), key from the binding
    CHECK(p->combat.target == cand[0]);
    a->friendly = true;                   // 0x528720: friendly (0x200000) not selectable
    press(13, 'j');
    CHECK(p->combat.target == cand[1]);
    a->friendly = false;
    p->combat.target = -1;
    press(87, 0x40000057);                // NUM+ (original 0x20b → 119)
    CHECK(p->combat.target == cand[0]);
    const int before = p->combat.target;
    press(24, 'u');                       // next target (117)
    CHECK(p->combat.target == cand[1]);
    press(15, 'l');                       // previous target (118)
    CHECK(p->combat.target == before);
    // held query key (0x44d9e0): code on press, then again every 500 ms until it is released
    sfa::engine::InputEvent num; num.scancode = 87; num.keycode = 0x40000057;
    const uint32_t t0 = t;
    e.key_event(num, true);
    CHECK(p->combat.target == cand[0]);
    p->combat.target = -1;
    e.update(t0 + 400);
    CHECK(p->combat.target == -1);        // deadline (+0x1f4) not yet over
    e.update(t0 + 520);
    CHECK(p->combat.target == cand[0]);   // repetition
    p->combat.target = -1;
    e.update(t0 + 900);
    CHECK(p->combat.target == -1);
    e.update(t0 + 1040);
    CHECK(p->combat.target == cand[0]);
    e.key_event(num, false);
    p->combat.target = -1;
    e.update(t0 + 2000);
    CHECK(p->combat.target == -1);        // released: state 0, no repetition
}

TEST("A held direct key calls its handler every 100 ms (0x434299 → 0x4341c0), the key's event ends (0x434379) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* c = e.debug_ship(i);
        if (i == pi || c->camera) continue;
        if (q < 0 && !c->def.id.empty() && !c->deleted) { c->hidden = false; c->combat.alive = true; c->unscannable = false; c->friendly = false; c->system = p->system; q = i; continue; }
        c->hidden = true;
    }
    CHECK(q >= 0);
    if (q < 0) return;
    CHECK(e.keys().bind(119, "J"));   // Typ 2: Direktcode 0x24
    p->combat.target = -1;
    sfa::engine::InputEvent ev; ev.scancode = 13; ev.keycode = 'j';
    e.key_event(ev, true);            // the event alone selects nothing: the key is in the direct table
    CHECK(p->combat.target == -1);
    run(200);                         // held: query every 100 ms
    CHECK(p->combat.target == q);
    e.key_event(ev, false);
    p->combat.target = -1;
    run(300);                         // released: no more query
    CHECK(p->combat.target == -1);
    // fire key held 200 ms (queries at 0 and 100 ms): timer 0x410870 clears the lock only after the query at 100 ms → one
    // shot (comparison M26 with the original: torpedoes 200 → 198 after twice 200 ms), so two at 400 ms
    CHECK(e.debug_request_alert(0)); run(1500);
    const auto shots = [&] { int n = 0; for (const auto& l : e.log()) if (l.find("phasers fired") != std::string::npos) ++n; return n; };
    for (int k = 1; k <= 2; ++k) {
        p->combat.target = -1;        // without target: every ready bank
        const int n0 = shots();
        e.key_hold(226); run(uint32_t(200 * k)); e.key_up(226);
        CHECK(shots() == n0 + k);
        run(3000);
    }
}

TEST("Sliding 7–10 (0x4371e0) and zoom 0–2 (0x437110/0x437180/0x437160) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    const int imp = me->power.find("Impulse");
    CHECK(imp >= 0);
    if (imp < 0) return;
    me->power.res[size_t(imp)].online = true;
    const float ax = float(me->def.max_acceleration[0] * sfa::game::kShpAccScale), ay = float(me->def.max_acceleration[1] * sfa::game::kShpAccScale);
    CHECK(ax > 0 && ay > 0);
    me->flight.target_vel = {};
    e.trigger_action(10);   // right: +x
    CHECK(me->flight.target_vel[0] == ax && me->flight.target_vel[1] == 0.f);
    e.trigger_action(9);    // left: −x
    CHECK(me->flight.target_vel[0] == 0.f);
    e.trigger_action(7);    // up: +y
    e.trigger_action(8);    // down: −y
    e.trigger_action(8);
    CHECK(me->flight.target_vel[1] == -ay && me->flight.target_vel[2] == 0.f);
    me->power.res[size_t(imp)].online = false;   // 0x437208: impulse off → nothing
    e.trigger_action(10);
    CHECK(me->flight.target_vel[0] == 0.f);
    // zoom 0x437110/0x437180/0x437160: π/3 · 0.75 …, lower limit π/8 (0x3ec90fdb), upper limit 3π/4 (0x4016cbe4)
    CHECK(e.debug_view_fov() == 1.0471976f);
    e.trigger_action(0);
    CHECK(e.debug_view_fov() == 1.0471976f * 0.75f);
    for (int i = 0; i < 6; ++i) e.trigger_action(0);
    CHECK(e.debug_view_fov() == 0.39269909f);
    for (int i = 0; i < 10; ++i) e.trigger_action(1);
    CHECK(e.debug_view_fov() == 2.3561945f);
    e.trigger_action(2);
    CHECK(e.debug_view_fov() == 1.0471976f);
}

TEST("Outside view: station, navigation and help set the camera mode to 0, after that cockpit (0x5241e0 → 0x52d1b0(0, 0); only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M07X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m07x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int i = 0; i < 40 && (t < 9000 || e.dialog_active() || e.debug_player() == nullptr); ++i) {
        int x = 0, y = 0;
        if (e.dialog_option_point(0, x, y)) { e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); }
        else e.key(44);   // not ESC: opens the menu in flight
        run(500);
    }
    CHECK(e.debug_player() != nullptr);
    if (!e.debug_player()) return;
    run(8000);   // start message of the mission over
    for (const int action : {28, 26, 25, 34}) {   // communications, weapons control, navigation, help
        e.trigger_action(158);                    // look backwards: attaching the view resets it
        e.trigger_action(160); e.trigger_action(160);
        CHECK(e.debug_chase_mode() == 2);
        run(200);
        e.trigger_action(action); run(600);
        CHECK(int(e.station()) != 0 || e.nav_active() || action == 34);
        e.key(41); run(600);
        CHECK(int(e.station()) == 0 && !e.nav_active());
        CHECK(e.debug_chase_mode() == 0);
        CHECK(e.debug_camera_mode() == 0);        // the next F2 press starts again at mode 1
        CHECK(e.debug_radar_facing() == 3);
    }
}

TEST("View 156–159 (0x52d350): direction, outside view, tailgunner/off (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(1200);   // space bar ends the log scene, fades 250 + 700 ms (0x432f1a, 0x432f8d)
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    CHECK(e.debug_radar_facing() == 3);
    e.trigger_action(156); CHECK(e.debug_radar_facing() == 2);   // 0x4373c0 → r2
    e.trigger_action(157); CHECK(e.debug_radar_facing() == 0);   // 0x4373d0 → r0
    e.trigger_action(158); CHECK(e.debug_radar_facing() == 1);   // 0x4373e0 → r1
    e.trigger_action(159); CHECK(e.debug_radar_facing() == 3);   // 0x4373f0 → r3
    CHECK(me->ai_action.empty());   // without +0x1d0 bit 0 no command
    me->tailgun_look = true;
    me->flight.vel = {0, 0, 7}; me->flight.accel = {1, 2, 3};
    e.trigger_action(158); CHECK(me->ai_action == "off");
    CHECK(me->flight.vel[2] == 7.0 && me->flight.accel[0] == 0.0 && me->flight.accel[2] == 0.0);   // 0x4ac4ad: node+0xc8 = 0, speed stays
    e.trigger_action(157); CHECK(me->ai_action == "tailgunner");
    e.trigger_action(160);   // outside view: reset to front (0x46fce0 → 0x52d310), view keys without effect
    CHECK(e.debug_radar_facing() == 3);
    e.trigger_action(156); CHECK(e.debug_radar_facing() == 3);
    // 0x52d180: mode [0x5cd774] runs 1 → 2 → … → 5 → 0 (cockpit) → 1
    CHECK(e.debug_camera_mode() == 1); CHECK(e.debug_chase_mode() == 1);
    for (int m = 2; m <= 5; ++m) { e.trigger_action(160); CHECK(e.debug_chase_mode() == m); }
    e.trigger_action(160); CHECK(e.debug_camera_mode() == 0); CHECK(e.debug_chase_mode() == 0);
    e.trigger_action(160); CHECK(e.debug_chase_mode() == 1);
    // CameraFollow2: the first three steps set the desired point (0x4e47fa), after that 0x4e3640 follows with a speed limit. If the
    // ship jumps by 1000, the resting camera follows with u ≤ acc·1.2·dt per step only (v_old = 0) instead of to the new desired point.
    run(200);
    const sfa::game::Vec3 s = sfa::game::camera_follow2_target(me->flight.pos, me->flight.rot,
                                                               sfa::game::camera_mode_offset(1, float(me->radius))).pos;
    for (size_t i = 0; i < 3; ++i) CHECK(std::fabs(e.debug_chase_cam_pos()[i] - s[i]) < 0.01);
    const sfa::game::Vec3 c0 = e.debug_chase_cam_pos();
    me->flight.pos[0] += 1000.0;
    run(60);
    const double a = double(float(me->def.max_acceleration[2] * sfa::game::kShpAccScale)) * 1.2 * 0.05;
    const double dx = e.debug_chase_cam_pos()[0] - c0[0];
    CHECK(dx > 0.0 && dx <= 2.0 * a * 0.05 + 1e-6);   // at most two ticks
    // 0x5228a0: the outside camera stands at the start of the ship list (0x527dd0), so its plan (0x4c7d50) runs before the step of the player
    // and in the first three steps sets the desired point from the player position of the previous tick.
    for (int k = 0; k < 6; ++k) e.trigger_action(160);   // 1 → … → 0 → 1: new plan, counter 0
    CHECK(e.debug_chase_mode() == 1);
    me->flight.vel = {300.0, 0.0, 0.0};
    const sfa::game::Vec3 p0 = me->flight.pos;
    const sfa::game::Mat3 r0 = me->flight.rot;
    for (int k = 0; k < 20 && me->flight.pos == p0; ++k) e.update(t += 10);   // exactly one tick
    CHECK(!(me->flight.pos == p0));
    const sfa::game::Vec3 s0 = sfa::game::camera_follow2_target(p0, r0, sfa::game::camera_mode_offset(1, float(me->radius))).pos;
    for (size_t i = 0; i < 3; ++i) CHECK(std::fabs(e.debug_chase_cam_pos()[i] - double(float(s0[i]))) < 0.01);
}

TEST("Life support off: messages 17–21 after 180/60/30/30 s, then death of the crew without explosion (0x51dcb0, 0x51eebf, 0x51ed80; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) {
        int x = 0, y = 0;
        if (!e.dialog_option_point(index, x, y)) return;
        e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
    };
    run(400);
    e.key(44); run(300); click(0);
    run(1500);
    e.key(44); run(200);
    e.key(44); run(200);
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        auto* s = e.debug_ship(i);
        if (i != p && s->combat.alive && !s->deleted && s->power.find("life support") >= 0 && s->power.find("hull") >= 0) { q = i; break; }
    }
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->ai_action = "stop";
    s->repair_rate = 0;   // no repair during the five minutes
    const int ls = s->power.find("life support"), hull = s->power.find("hull");
    auto& x = s->power.res[size_t(ls)];
    x.online = false; x.destroyed = true; x.health = 0.f;
    run(100);   // tick 50 ms
    CHECK(s->ls_kind == 18);                                  // 0x51ef15: kind 17 reported, next step 18
    const uint32_t due = s->ls_due;
    CHECK(due >= e.debug_now() + 179800 && due <= e.debug_now() + 180000);   // 0x2bf20
    run(40000);   // mission dialog at 26.3–38.3 s is modal (0x4079b0): the pause 0x410920 pushes the deadline by its duration
    CHECK(s->ls_kind == 18 && s->ls_due > due + 10000);
    run(s->ls_due - e.debug_now() - 200);
    CHECK(s->ls_kind == 18);
    run(400);
    CHECK(s->ls_kind == 19 && s->ls_due - e.debug_now() <= 60000 && s->ls_due - e.debug_now() > 59500);
    run(60000);
    CHECK(s->ls_kind == 20);
    run(30000);
    CHECK(s->ls_kind == 21);
    run(30000);
    run(200);   // kind 21 sets bit 31, the following tick works off the death of the crew
    CHECK(s->crew_dead && !s->crew_dying);
    CHECK(e.debug_death_state() == 2);                        // [0x603c9c] = 2 (0x51eea0), also for other ships
    CHECK(s->combat.alive);                                   // no 0x5260d0: the ship stays as a wreck
    CHECK(s->combat.disabled);                                // 0x52b060
    CHECK(!s->power.res[size_t(hull)].destroyed);             // Hull (+0x35c) excepted
    for (const int c : s->power.res[size_t(hull)].children) CHECK(!s->power.res[size_t(c)].destroyed);
    for (int r = 0; r < int(s->power.res.size()); ++r) {
        if (s->power.res[size_t(r)].parent >= 0 || r == hull) continue;
        // health 0 (0x511da0); the repair tick may then already have caught up one step with the disable rate 0.1
        CHECK(s->power.res[size_t(r)].destroyed && s->power.res[size_t(r)].health <= 0.0101f);
        for (const int c : s->power.res[size_t(r)].children) CHECK(s->power.res[size_t(c)].destroyed);
    }
    CHECK(s->ls_kind == 18);                                  // 0x51eebf in the next tick: life support still off → the sequence starts anew
    // abort: life support online again → timer deleted (0x51eedb)
    s->power.res[size_t(ls)].online = true;
    run(100);
    CHECK(s->ls_kind == 0);
}

TEST("Combat: target mode 0x501920/0x501ed0: sphere intersection 0x47d2d0 and arc 0x479fe0") {
    namespace g = sfa::game;
    const g::Vec3 pos{0, 0, 0}, F{0, 0, 1}, bank{10, 0, 0};
    // r > d: point = pos + F·(√(r² − d²) + t), t = w·F = 0, d = 10
    const double s = std::sqrt(7000.0 * 7000.0 - 100.0);
    g::Vec3 d = g::aim_mode_dir(bank, {0, 0, 1}, 3.0, pos, F, 7000.0);
    const double l = std::sqrt(100.0 + s * s);
    CHECK(std::fabs(d[0] + 10 / l) < 1e-12);
    CHECK(std::fabs(d[1]) < 1e-12);
    CHECK(std::fabs(d[2] - s / l) < 1e-12);
    // r ≤ d: s = 0 (0x502122), point = pos + F·t = pos
    d = g::aim_mode_dir(bank, {-1, 0, 0}, 3.0, pos, F, 5.0);
    CHECK(std::fabs(d[0] + 1) < 1e-12);
    CHECK(std::fabs(d[2]) < 1e-12);
    // outside the arc 0.1 around the bank direction (1, 0, 0): turned onto the arc
    d = g::aim_mode_dir(bank, {1, 0, 0}, 0.1, pos, F, 7000.0);
    CHECK(std::fabs(d[0] - std::cos(0.1)) < 1e-12);
    CHECK(std::fabs(d[2] - std::sin(0.1)) < 1e-12);
    // collinear bank on a rotated axis (e.g. Grissom PhotonStart (0,0,40.8)): w·w − t² may be < 0 by rounding → no NaN
    const g::Vec3 rf{std::sin(1.1) * std::cos(0.4), -std::sin(0.4), std::cos(1.1) * std::cos(0.4)};
    const g::Vec3 rpos{50000.0, 10000.0, 20000.0};
    const g::Vec3 rbank{rpos[0] + rf[0] * 40.8, rpos[1] + rf[1] * 40.8, rpos[2] + rf[2] * 40.8};
    d = g::aim_mode_dir(rbank, rf, 0.34906585039886590, rpos, rf, 1000.0);
    CHECK(std::fabs(d[0] - rf[0]) < 1e-12 && std::fabs(d[1] - rf[1]) < 1e-12 && std::fabs(d[2] - rf[2]) < 1e-12);
}

TEST("Combat: shipsetunscannable (bit 0x10000000) acts only through the target check 0x51e270 (mask 0x12400005) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300); e.key(44); run(500); e.key(57); run(2000);
    auto* p = e.debug_player();
    CHECK(p != nullptr);
    if (!p) return;
    const int pi = e.player();
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) {
        const auto* c = e.debug_ship(i);
        if (i != pi && !c->camera && c->combat.alive && !c->hidden && !c->cloaked() && !c->unscannable && !c->def.id.empty() && c->system == p->system) { q = i; break; }
    }
    CHECK(q >= 0);
    if (q < 0) return;
    p->combat.target = q;
    run(200);
    CHECK(p->combat.target == q);
    e.debug_ship(q)->unscannable = true;
    run(200);
    CHECK(p->combat.target != q);   // 0x51e2b1 → 0x528720: new choice without the unscannable ship
}

TEST("Disabling M01: phasers in disable mode lower the disabler of the Mine Controller (2.0 · 0.25 · damage · 0.01), at 0 disabled instead of destroyed; normal mode: ImmuneNormal (0x51b740, 0x51d720, 0x511b40 → 0x52b060; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    for (const bool stun : {false, true}) {
        sfa::engine::Engine e("gamefiles/cd1-data");
        e.start("m01x.int");
        uint32_t t = 0;
        auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
        run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);
        auto* me = e.debug_player();
        CHECK(me != nullptr);
        if (!me) return;
        int q = -1;   // the second "Mine Controller" (MINC) carries the AI
        for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "Mine Controller") q = i;
        CHECK(q >= 0);
        if (q < 0) return;
        auto* s = e.debug_ship(q);
        CHECK(s->def.file == "MINC");
        s->system = me->system;
        e.debug_request_alert(0); run(3000);   // phasers belong to red
        for (int i = 0; i < 4 && e.dialog_active(); ++i) { e.key(44); run(200); }   // dismiss the M01 Ok2Go dialog if present
        if (stun) { e.key(9); run(100); }      // f: neutralise (0x52cab0)
        CHECK(me->combat.disable_mode == stun);
        const int dis = s->power.find("Disabler"), body = s->power.find("Hull Body");
        for (int k = 0; k < (stun ? 60 : 5) && !s->combat.disabled; ++k) {
            if (e.dialog_active()) { e.key(44); run(100); }
            const auto& g = me->flight;   // control ship every second 800 in front of the bow: hits on the hull (zones 3–5 carry the disabler)
            s->flight.pos = {g.pos[0] + g.rot[2] * 800, g.pos[1] + g.rot[5] * 800, g.pos[2] + g.rot[8] * 800};
            me->combat.target = q;
            e.debug_fire(false); run(1000);
        }
        CHECK(s->combat.alive);
        if (stun) {
            CHECK(s->combat.disabled);                                    // 0x52b060
            CHECK(s->power.res[size_t(dis)].destroyed);
            CHECK(!s->power.res[size_t(body)].destroyed);                 // Hull Body: ImmuneDisable
        } else {
            CHECK(!s->combat.disabled);
            CHECK(s->power.res[size_t(dis)].health == 1.f);               // ImmuneNormal
            CHECK(s->power.res[size_t(body)].health < 1.f);
        }
    }
}

TEST("Towing M01: t pulls the disabled Mine Controller to the holding point ahead of the bow (0x4df940 from 0x4c77a7; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "Mine Controller") q = i;
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->system = me->system;
    { DamageOutcome out; disable_ship(s->power, out); s->combat.disabled = true; }   // 0x52b060 as after disabling
    s->flight.vel = {0, 0, 0};
    const auto& g = me->flight;
    s->flight.pos = {g.pos[0] + g.rot[2] * 1000, g.pos[1] + g.rot[5] * 1000, g.pos[2] + g.rot[8] * 1000};
    me->combat.target = q;
    run(500); e.key(23); run(3000);   // first adjust the path preview (+0x138) to the new position
    CHECK(me->combat.tractor_target == q);
    const float hz = (float(s->radius) + float(me->radius)) * 2.f;
    CHECK(me->combat.tractor_hold == (std::array<float, 3>{0.f, -70.f, hz}));
    run(20000);
    CHECK(me->combat.tractor_target == q);
    const Vec3 d{s->flight.pos[0] - g.pos[0], s->flight.pos[1] - g.pos[1], s->flight.pos[2] - g.pos[2]};
    const Vec3 l = mat_tvec(g.rot, d);   // position in the frame of the tug
    CHECK(std::fabs(l[0]) < 1.0 && std::fabs(l[1] + 70) < 1.0 && std::fabs(l[2] - hz) < 1.0);
    CHECK(l[2] > 0);   // cross check placeholder: not 900 behind the stern
    // beam picture 0x53e510: one beam as long as towing; base +0x4ac from the face "TractorStart"
    CHECK(e.debug_tractor_beam_count() == 1);
    CHECK(me->combat.tractor_start[0] == 0.0 && std::fabs(me->combat.tractor_start[1] + 14.4) < 1e-3 && std::fabs(me->combat.tractor_start[2] + 7.2) < 1e-3);   // first point of the face "TractorStart" (player ship M01)
    if (const char* out = std::getenv("SFA_TEST_PNG")) {   // visual check: bridge, then outside view (F2)
        auto png = sfa::formats::write_png(e.frame());
        std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        e.key(59); run(40);   // short: later M01 opens a radio picture, then t takes no flight keys
        png = sfa::formats::write_png(e.frame());
        std::ofstream(std::string(out) + ".aussen.png", std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    }
    e.key(23); run(200);   // release (0x528640 → 0x53e8f0)
    CHECK(me->combat.tractor_target < 0 && e.debug_tractor_beam_count() == 0);
}

TEST("Subsystem marks M01: green corners (0,10,0) around the areas of the sub target only at red (0x522da0 → 0x523bd0; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "Mine Controller") q = i;
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->system = me->system;
    s->flight.vel = {0, 0, 0};
    const auto& g = me->flight;
    s->flight.pos = {g.pos[0] + g.rot[2] * 1500, g.pos[1] + g.rot[5] * 1500, g.pos[2] + g.rot[8] * 1500};
    me->combat.target = q;
    run(3000);   // bridge faded in
    s->flight.pos = {g.pos[0] + g.rot[2] * 1500, g.pos[1] + g.rot[5] * 1500, g.pos[2] + g.rot[8] * 1500};
    s->flight.vel = {0, 0, 0};
    int idx = -1;   // first resource with drawn entries
    for (size_t i = 0; i < s->res_areas.size() && idx < 0; ++i)
        for (const auto& en : s->res_areas[i]) if (en.object >= 0 && !en.polys.empty()) { idx = int(i); break; }
    CHECK(idx >= 0);
    if (idx < 0) return;
    e.debug_starfield() = {};
    // colour (0,10,0) through the palette: all new points equal and pure green
    auto count = [&](const sfa::formats::Rgba& a, const sfa::formats::Rgba& b) {
        size_t changed = 0, marks = 0;
        int c0 = -1;
        for (size_t i = 0; i < size_t(640 * 235 * 4); i += 4) {   // only the 3D window (44,42,554,192): the radar below names the sub target (0x521338)
            if (a.data[i] == b.data[i] && a.data[i + 1] == b.data[i + 1] && a.data[i + 2] == b.data[i + 2]) continue;
            ++changed;
            const int c = b.data[i] << 16 | b.data[i + 1] << 8 | b.data[i + 2];
            if (c0 < 0) c0 = c;
            if (c == c0 && b.data[i] == 0 && b.data[i + 2] == 0 && b.data[i + 1] > 0) ++marks;
        }
        return std::pair{changed, marks};
    };
    me->alert_set = true; me->alert = 0;   // red: quality counts
    me->subtarget = {};
    const auto a = e.frame();
    me->subtarget = {1, idx, q};
    const auto b = e.frame();
    // the mark point (mean of all hull corners) lies inside the body: depth test LESSEQUAL hides it
    CHECK(count(a, b).first == 0);
    // put in front of the hull (towards the player, 300 units) the mark appears
    AreaEntry* en = nullptr;
    for (auto& x : s->res_areas[size_t(idx)]) if (x.object >= 0 && !x.polys.empty()) { en = &x; break; }
    const Vec3 toward = mat_tvec(s->flight.rot, Vec3{-g.rot[2] * 300, -g.rot[5] * 300, -g.rot[8] * 300});
    en->mark = toward;
    const auto b2 = e.frame();
    if (const char* out = std::getenv("SFA_TEST_PNG")) {
        const auto png = sfa::formats::write_png(b2);
        std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    }
    const auto [changed, marks] = count(a, b2);
    CHECK(marks >= 8 * 4 && marks == changed);   // only the mark is added: four corners with legs of length 4
    // cross check: green (quality counts as 9) draws no marks; nor does the sub target of another ship
    me->alert = 2;
    me->subtarget = {};
    const auto c = e.frame();
    me->subtarget = {1, idx, q};
    CHECK(count(c, e.frame()).first == 0);
    me->alert = 0;
    me->subtarget = {1, idx, q == 0 ? 1 : 0};
    CHECK(count(a, e.frame()).first == 0);
}

TEST("Target damage M01: a disabled target (ship+0x1cc & 0x400) shows all sections red (0x522053 → [0x6332d0]; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "Mine Controller") q = i;
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->system = me->system;
    me->combat.target = q;
    run(100);
    e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() == 1);   // targetdamage
    e.debug_starfield() = {};              // twinkling and dust change every frame
    const auto a = e.frame();
    s->combat.disabled = true;
    const auto b = e.frame();
    size_t changed = 0, red = 0, green_before = 0;
    for (size_t i = 0; i + 3 < a.data.size(); i += 4) {
        if (a.data[i] == b.data[i] && a.data[i + 1] == b.data[i + 1] && a.data[i + 2] == b.data[i + 2]) continue;
        ++changed;
        if (b.data[i] > 2 * b.data[i + 1] && b.data[i] > 2 * b.data[i + 2]) ++red;              // now red
        if (a.data[i + 1] > 2 * a.data[i] && a.data[i + 1] > 2 * a.data[i + 2]) ++green_before;   // green before (healthy sections)
    }
    CHECK(changed > 500);                  // the section masks recolour
    CHECK(red == changed);
    CHECK(green_before > 500);
}

TEST("Target damage M01: the section with the sub target of the player blinks (level [0x5cdcec] ±0x1999 every ≥ 50 ms, 0x521fc6/0x5220b6), disabled does not (0x522063; only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M01X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m01x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto click = [&](int index) { int x = 0, y = 0; if (!e.dialog_option_point(index, x, y)) return; e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false); };
    run(400); e.key(44); run(300); click(0); run(1500); e.key(44); run(200); e.key(44); run(200);
    auto* me = e.debug_player();
    CHECK(me != nullptr);
    if (!me) return;
    int q = -1;
    for (int i = 0; i < int(e.debug_ship_count()); ++i) if (e.debug_ship(i)->name == "Mine Controller") q = i;
    CHECK(q >= 0);
    if (q < 0) return;
    auto* s = e.debug_ship(q);
    s->system = me->system;
    me->combat.target = q;
    run(100);
    e.trigger_action(120); run(20);
    CHECK(e.debug_radar_display() == 1);   // targetdamage
    e.debug_starfield() = {};              // twinkling and dust change every frame
    const int pho = s->power.find("Hull Body");
    CHECK(pho >= 0);
    auto diff = [](const sfa::formats::Rgba& x, const sfa::formats::Rgba& y) {
        std::vector<size_t> d;
        for (size_t i = 0; i + 3 < x.data.size(); i += 4) if (x.data[i] != y.data[i] || x.data[i + 1] != y.data[i + 1] || x.data[i + 2] != y.data[i + 2]) d.push_back(i);
        return d;
    };
    // sub target Hull Body: only section Minc_hul colours differently, and over time it changes its brightness
    me->subtarget = {0, -1, -1};
    const auto a1 = e.frame();
    me->subtarget = {1, pho, q};
    const auto b1 = e.frame();
    const auto d1 = diff(a1, b1);
    CHECK(d1.size() > 300);
    run(100);
    const auto b2 = e.frame();
    size_t changed = 0;
    for (size_t i : d1) if (b1.data[i] != b2.data[i] || b1.data[i + 1] != b2.data[i + 1] || b1.data[i + 2] != b2.data[i + 2]) ++changed;
    CHECK(changed > d1.size() / 2);
    // sub target of another ship (owner ≠ target): no blinking
    me->subtarget = {1, pho, q == 0 ? 1 : 0};
    CHECK(diff(e.frame(), [&] { me->subtarget = {0, -1, -1}; return e.frame(); }()).empty());
    // disabled: red without blinking (only the sub target text top right, mask & 4, appears on choosing)
    run(1000);   // wait out the fade in from the log
    s->combat.disabled = true;
    me->subtarget = {0, -1, -1};
    const auto c0 = e.frame();
    me->subtarget = {1, pho, q};
    const auto c1 = e.frame();
    const auto lbl_diff = diff(c0, c1);
    CHECK(!lbl_diff.empty());
    for (size_t i : lbl_diff) CHECK((i / 4) / 640 >= 358 && (i / 4) / 640 < 376 && (i / 4) % 640 >= 320);   // only the text line top right in main (216,358,208,111)
    run(100);
    const auto c2 = e.frame();
    size_t hud_blink = 0;
    for (int y = 376; y < 444; ++y)
        for (int x = 216; x < 424; ++x) {
            const size_t i = (size_t(y) * 640 + size_t(x)) * 4;
            if (c1.data[i] != c2.data[i] || c1.data[i + 1] != c2.data[i + 1] || c1.data[i + 2] != c2.data[i + 2]) ++hud_blink;
        }
    CHECK(hud_blink == 0);   // no blinking over time in the hull area of the target damage display
}

TEST("Sunlight 0x440670: direction = norm(sun − object); space base M01 (30000, 30000, 30000), sun at the origin → −(1,1,1)/√3 (gdb +0x24)") {
    const sfa::game::Vec3 d = sfa::engine::sun_light_dir({30000, 30000, 30000}, {0, 0, 0});
    for (double v : d) CHECK(std::fabs(v + 0.57735) < 1e-4);
    const sfa::game::Vec3 z = sfa::engine::sun_light_dir({0, 0, 0}, {0, 0, 0});   // mine at the origin: position 0 → direction 0 (gdb +0xc = −0)
    CHECK(z[0] == 0 && z[1] == 0 && z[2] == 0);
    const sfa::game::Vec3 p = sfa::engine::sun_light_dir({30000, 30000, 22196}, {0, 0, 0});   // player: gdb +0xc = (−0.6265, −0.6265, −0.4636)
    CHECK(std::fabs(p[0] + 0.6265) < 1e-3 && std::fabs(p[1] + 0.6265) < 1e-3 && std::fabs(p[2] + 0.4636) < 1e-3);
}

TEST("Bird of Prey: tick order (0x444f3c) + ArmorRating 2.7 (0x518730) → player phasers reliably hit a BoP flying across (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m12x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto skip_m12_intro = [&] {
        for (int k = 0; k < 12; ++k) {
            if (k % 2) e.key(57); else e.key(44);
            run(500);
        }
    };
    skip_m12_intro();
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    // initialise Beta Epsilon: there M12X.INT loads the Klingon Birds of Prey
    CHECK(e.debug_call("m12x.int", "ssBeginBeta_Epsilon"));
    run(400);
    int bop = -1;
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { bop = int(k); break; }
    CHECK(bop >= 0);
    if (bop < 0) return;
    auto* ps = e.debug_ship(p);
    auto* bs = e.debug_ship(bop);
    CHECK(ps && bs);
    if (!ps || !bs) return;
    CHECK(std::fabs(bs->def.armor_rating - 2.7) < 1e-6);
    // park all other hostile ships far away, so that the test checks cleanly 1:1
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (int(k) != p && int(k) != bop)
            if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { sh->ai_off(); sh->flight.pos = {9e6, 9e6, 9e6}; }
    bs->system = ps->system;
    bs->friendly = false;
    bs->cloak = 0x10;
    bs->cloak_alpha = 1.f;
    bs->ai_off();
    // player rests with red alert and nose along +Z; BoP flies at distance 1600 across (+X) at full speed (700 u/s)
    ps->flight.pos = {50000.0, 50000.0, 50000.0};
    ps->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    ps->flight.vel = {0.0, 0.0, 0.0};
    ps->flight.target_vel = {0.f, 0.f, 0.f};
    e.debug_request_alert(0);   // alert level red (weapons and shields online)
    run(4000);
    bs->flight.pos = {50000.0 - 650.0, 50000.0, 50000.0 + 1600.0};
    bs->flight.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};   // nose (+Z local = column 2) points to +X (across in front of the player)
    bs->flight.vel = {0.0, 0.0, 700.0};
    bs->flight.target_vel = {0.f, 0.f, 700.f};
    bs->hist_pos[0] = bs->hist_pos[1] = bs->hist_pos[2] = bs->flight.pos;
    bs->hist_rot[0] = bs->hist_rot[1] = bs->flight.rot;
    run(200);   // 4 flight ticks to settle, so that hist_pos/estimate_motion see real 700 u/s
    ps->combat.target = bop;
    ps->combat.aim_phaser = false;   // Auto-Aim (0x502871)
    const double shields_before = bs->combat.shield[0] + bs->combat.shield[1] + bs->combat.shield[2]
                                + bs->combat.shield[3] + bs->combat.shield[4] + bs->combat.shield[5];
    const double hull_before = bs->combat.hull;
    const int sh_res = bs->power.find("Shields");
    CHECK(sh_res >= 0);
    const float sh_hp_before = sh_res >= 0 ? bs->power.res[size_t(sh_res)].health : 1.f;
    // player fires several phaser shots (auto aim) at the BoP passing across at 700 u/s
    for (int i = 0; i < 80 && bs->combat.alive; ++i) {
        if (i % 5 == 0) e.debug_fire(false);
        run(20);
    }
    const double shields_after = bs->combat.shield[0] + bs->combat.shield[1] + bs->combat.shield[2]
                               + bs->combat.shield[3] + bs->combat.shield[4] + bs->combat.shield[5];
    const float sh_hp_after = sh_res >= 0 ? bs->power.res[size_t(sh_res)].health : 1.f;
    // with the corrected tick order (AI before phaser beams) and armor_rating 2.7 the phasers hit reliably
    CHECK(!bs->combat.alive || shields_after < shields_before - 0.6 || bs->combat.hull < hull_before - 0.15 || sh_hp_after < sh_hp_before - 0.15f);
}

TEST("Phaser hit at a low frame rate: the beam handed to the display ends on the ship (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m12x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    auto skip_m12_intro = [&] {
        for (int k = 0; k < 12; ++k) {
            if (k % 2) e.key(57); else e.key(44);
            run(500);
        }
    };
    skip_m12_intro();
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    // initialise Beta Epsilon: there M12X.INT loads the Klingon Birds of Prey
    CHECK(e.debug_call("m12x.int", "ssBeginBeta_Epsilon"));
    run(400);
    int bop = -1;
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { bop = int(k); break; }
    CHECK(bop >= 0);
    if (bop < 0) return;
    auto* ps = e.debug_ship(p);
    auto* bs = e.debug_ship(bop);
    CHECK(ps && bs);
    if (!ps || !bs) return;
    CHECK(std::fabs(bs->def.armor_rating - 2.7) < 1e-6);
    // park all other hostile ships far away, so that the test checks cleanly 1:1
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (int(k) != p && int(k) != bop)
            if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { sh->ai_off(); sh->flight.pos = {9e6, 9e6, 9e6}; }
    bs->system = ps->system;
    bs->friendly = false;
    bs->cloak = 0x10;
    bs->cloak_alpha = 1.f;
    bs->ai_off();
    // player rests with red alert and nose along +Z
    ps->flight.pos = {50000.0, 50000.0, 50000.0};
    ps->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    ps->flight.vel = {0.0, 0.0, 0.0};
    ps->flight.target_vel = {0.f, 0.f, 0.f};
    e.debug_request_alert(0);   // alert level red (weapons and shields online)
    run(4000);
    ps->combat.target = bop;
    ps->combat.aim_phaser = false;   // Auto-Aim (0x502871)
    // 100 ms per frame are two flight ticks
    int hits = 0;
    for (int d = 1000; d <= 1800; d += 100) {
        bs->flight.pos = {50000.0, 50000.0, 50000.0 + d};
        bs->flight.vel = {0.0, 0.0, 0.0};
        bs->flight.target_vel = {0.f, 0.f, 0.f};
        bs->hist_pos[0] = bs->hist_pos[1] = bs->hist_pos[2] = bs->flight.pos;
        run(4000);   // reload
        ps->flight.pos = {50000.0, 50000.0, 50000.0};
        ps->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        e.debug_fire(false);
        for (int i = 0; i < 6; ++i) { e.update(t); t += 100; }
        for (const auto& s : e.remaster_view().shots) {
            if (s.hit_ship != bop || double(t) - s.hit_ms > 700) continue;
            ++hits;
            double r = 0;
            for (size_t k = 0; k < 3; ++k) r += (s.tip[k] - bs->flight.pos[k]) * (s.tip[k] - bs->flight.pos[k]);
            CHECK(std::sqrt(r) < 1.5 * double(bs->radius));
        }
    }
    CHECK(hits >= 5);
}

TEST("Ramming a Bird of Prey (0x51ed1f/0x51f206): the dying BoP drifts away from the bounce impulse, the player survives the explosion (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m12x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 12; ++k) {
        if (k % 2) e.key(57); else e.key(44);
        run(500);
    }
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    CHECK(e.debug_call("m12x.int", "ssBeginBeta_Epsilon"));
    run(400);
    int bop = -1;
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { bop = int(k); break; }
    CHECK(bop >= 0);
    if (bop < 0) return;
    auto* ps = e.debug_ship(p);
    auto* bs = e.debug_ship(bop);
    CHECK(ps && bs);
    if (!ps || !bs) return;
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (int(k) != p && int(k) != bop)
            if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { sh->ai_off(); sh->flight.pos = {9e6, 9e6, 9e6}; }
    bs->system = ps->system;
    bs->friendly = false;
    bs->cloak = 0x10;
    bs->cloak_alpha = 1.f;
    bs->ai_off();
    e.debug_request_alert(0);   // alert level red (shields online)
    run(4000);
    // head on collision: player (ENT, 500 u/s towards +Z) rams BoP (on the flight path, 300 u/s towards −Z)
    ps->flight.pos = {50000.0, 50000.0, 50000.0};
    ps->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    ps->flight.vel = {0.0, 0.0, 500.0};
    ps->flight.target_vel = {0.f, 0.f, 500.f};
    bs->flight.pos = {50000.0, 50000.0, 50000.0 + 300.0};
    bs->flight.rot = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
    bs->flight.vel = {0.0, 0.0, 300.0};
    bs->flight.target_vel = {0.f, 0.f, 0.f};

    bool saw_dying = false;
    double dist_at_dying = 0.0;
    double dist_before_blast = 0.0;
    for (int i = 0; i < 160; ++i) {
        run(20);
        const double dx = bs->flight.pos[0] - ps->flight.pos[0];
        const double dy = bs->flight.pos[1] - ps->flight.pos[1];
        const double dz = bs->flight.pos[2] - ps->flight.pos[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!bs->combat.alive && bs->combat.dying) {
            if (!saw_dying) { saw_dying = true; dist_at_dying = d; }
            dist_before_blast = d;
        }
    }
    CHECK(saw_dying);
    CHECK(!bs->combat.alive && !bs->combat.dying);         // BoP has finished its 1500 ms death phase and exploded
    CHECK(dist_before_blast > dist_at_dying + 300.0);      // BoP drifted clearly away during the death phase (not frozen at the nose)
    CHECK(ps->combat.alive);                               // player survives ramming the Bird of Prey
}

TEST("Ramming a dying Bird of Prey away (0x44549a: flag 1 still collides): the bounce saves the warp drive (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M12X.INT")) SKIP("no game data");
    sfa::engine::Engine e("gamefiles/cd1-data");
    e.start("m12x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    for (int k = 0; k < 12; ++k) {
        if (k % 2) e.key(57); else e.key(44);
        run(500);
    }
    const int p = e.player();
    CHECK(p >= 0);
    if (p < 0) return;
    CHECK(e.debug_call("m12x.int", "ssBeginBeta_Epsilon"));
    run(400);
    int bop = -1;
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { bop = int(k); break; }
    CHECK(bop >= 0);
    if (bop < 0) return;
    for (size_t k = 0; k < e.debug_ship_count(); ++k)
        if (int(k) != p && int(k) != bop)
            if (auto* sh = e.debug_ship(int(k)); sh && (sh->def.id == "bop" || sh->def.id == "BOP")) { sh->ai_off(); sh->flight.pos = {9e6, 9e6, 9e6}; }
    auto* ps = e.debug_ship(p);
    auto* bs = e.debug_ship(bop);
    CHECK(ps && bs);
    if (!ps || !bs) return;
    bs->system = ps->system;
    bs->friendly = false;
    bs->cloak = 0x10;
    bs->cloak_alpha = 1.f;
    bs->ai_off();
    e.debug_request_alert(0);
    run(4000);

    // BoP is already in the 1500 ms death phase (e.g. shot down shortly before) and lies 260 units ahead;
    // player (USS Agincourt, 600 u/s) rams the dying wreck away.
    ps->flight.pos = {50000.0, 50000.0, 50000.0};
    ps->flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    ps->flight.vel = {0.0, 0.0, 600.0};
    ps->flight.target_vel = {0.f, 0.f, 600.f};
    ps->flight.ang = {0.0, 0.0, 0.0};
    ps->flight.target_ang = {0.f, 0.f, 0.f};
    ps->flight.impulse = {0.f, 0.f, 0.f};
    ps->flight.last_dv = {0.f, 0.f, 0.f};
    bs->flight.pos = {50000.0, 50000.0, 50260.0};
    bs->flight.rot = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
    bs->flight.vel = {0.0, 0.0, 0.0};
    bs->flight.target_vel = {0.f, 0.f, 0.f};
    bs->flight.ang = {0.0, 0.0, 0.0};
    bs->flight.target_ang = {0.f, 0.f, 0.f};
    bs->flight.impulse = {0.f, 0.f, 0.f};
    bs->flight.last_dv = {0.f, 0.f, 0.f};
    bs->combat.alive = false;
    bs->combat.dying = true;
    bs->combat.dying_ms = 0;
    bs->combat.dying_fx_ms = 0;

    bool got_impulse = false;
    double dist_before_blast = 0.0;
    for (int i = 0; i < 100; ++i) {
        const bool was_dying = bs->combat.dying;
        run(20);
        if (std::abs(bs->flight.impulse[2]) > 500.f) got_impulse = true;
        if (was_dying && bs->combat.dying) {
            const double dx = bs->flight.pos[0] - ps->flight.pos[0];
            const double dy = bs->flight.pos[1] - ps->flight.pos[1];
            const double dz = bs->flight.pos[2] - ps->flight.pos[2];
            dist_before_blast = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    }
    const int wrp = ps->power.find("Warp");
    CHECK(got_impulse);                                    // collision 0x445460 also covers flag 1 (dying)
    CHECK(!bs->combat.dying);                              // BoP exploded at the end of the death phase
    CHECK(dist_before_blast > 900.0);                      // rammed away wreck explodes clearly outside the hull blast radius (870)
    CHECK(wrp >= 0 && ps->power.res[size_t(wrp)].health > 0.99f);   // warp drive stays intact
}
