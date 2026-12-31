#include "data/shipdef.hpp"
#include "game/collision.hpp"
#include "game/damage.hpp"
#include "game/shipmodel.hpp"
#include "test.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>

using namespace sfa;
using namespace sfa::game;

// Expected values by hand after the original (0x52c430, 0x52c550, 0x57c430, 0x51dc40/0x51db1d).

TEST("Collision: sphere test 0x52c430 touches at distance ≤ ra + rb, per axis and as a sphere") {
    CHECK(spheres_touch({0, 0, 0}, {30, 0, 0}, 10, 20));          // exactly on the limit (not "greater")
    CHECK(!spheres_touch({0, 0, 0}, {30.01, 0, 0}, 10, 20));
    CHECK(!spheres_touch({0, 0, 0}, {0, -31, 0}, 10, 20));         // axis test with negative distance
    CHECK(!spheres_touch({0, 0, 0}, {20, 20, 20}, 10, 20));        // inside per axis, outside as a sphere (34.6 > 30)
    CHECK(spheres_touch({5, 5, 5}, {15, 15, 15}, 10, 10));         // 17,3 < 20
}

TEST("Collision: ship radius = largest distance of a vertex from the origin (0x57c430)") {
    formats::Lwo m;
    m.points = {{1, 2, 2}, {-6, 0, 8}, {0, 0, 0}};
    CHECK(model_radius(m) == 10.0);
    CHECK(model_radius(formats::Lwo{}) == 0.0);
}

TEST("Collision: nearness of planets – levels 1/2 only on entry, heat damage every 100 ms, leaving resets (0x52c66a…0x52c8da)") {
    BodyProximity s;
    ProximityStep p = proximity_step(s, 3, false, false, 1000);
    CHECK(p.warn == 0 && !p.heat && s.stage == 0);
    p = proximity_step(s, 3, true, false, 1000);                  // in 2,5·r
    CHECK(p.warn == 1 && s.stage == 1 && s.body == 3 && p.heat && s.next_heat_ms == 1100);
    p = proximity_step(s, 3, true, false, 1100);                  // not after "<": only from 1101
    CHECK(p.warn == 0 && !p.heat);
    p = proximity_step(s, 3, true, true, 1101);                   // within 2·r: level 2
    CHECK(p.warn == 2 && s.stage == 2 && p.heat && s.next_heat_ms == 1201);
    p = proximity_step(s, 3, true, false, 1300);                  // back between 2·r and 2.5·r: level stays 2
    CHECK(p.warn == 0 && s.stage == 2 && p.heat);
    p = proximity_step(s, 3, true, true, 1310);                   // within 2·r again: no second message
    CHECK(p.warn == 0 && !p.heat);
    p = proximity_step(s, 5, false, false, 1500);                 // another body far away: nothing
    CHECK(s.stage == 2 && s.body == 3 && !p.left);
    p = proximity_step(s, 3, false, false, 1600);                 // leave the zone
    CHECK(p.left && s.stage == 0 && s.body == -1 && !p.heat);
}

TEST("Collision: mode 4 (planet) without immunity, DeathCondition disables instead of destroying (0x51dc40, 0x51db1d)") {
    const auto def = data::parse_shipdef(
        "Generator: Main Power:10000:40:damageGenerator\n"
        "Resource: Hull Body:a:u:d:r:5000:0:on\n"
        "ImmuneNormal: Hull Body\nImmuneDisable: Hull Body\nBlowup: Hull Body\n"
        "DeathCondition:(Hull Body)\n", "T");
    PowerNet n = build_power_net(def);
    const int hb = n.find("Hull Body");
    DamageOutcome o;
    hit_resource(n, 1.f, hb, 2, HitMode::Collision, false, o);
    CHECK(std::fabs(n.res[size_t(hb)].health - 0.98f) < 1e-6);   // 1 · 1 · 2 · 0,01
    hit_resource(n, 1.f, hb, 100, HitMode::Collision, false, o);
    CHECK(n.res[size_t(hb)].health == 0.f && o.ship_disabled && !o.ship_destroyed && o.blowups.empty());
}

namespace {
// two squares in the plane z = 0 (normal +z), and z = 0 with reversed vertex order (normal −z), each its own zone.
formats::Lwo two_quads() {
    formats::Lwo m;
    m.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {9, -1, 0}, {11, -1, 0}, {11, 1, 0}, {9, 1, 0}};
    m.polys = {{{0, 1, 2, 3}, 0}, {{7, 6, 5, 4}, 0}};
    m.part_poly_base = {0};
    return m;
}
}

TEST("Area damage: polygon normal as 0x57bad0/0x57b240, collinear leading vertices skipped") {
    formats::Lwo m = two_quads();
    auto n0 = poly_normal(m, 0), n1 = poly_normal(m, 1);
    CHECK(n0[2] == 1.f && n0[0] == 0.f && n1[2] == -1.f);
    m.points.push_back({0, -1, 0});                               // vertex 8 between 0 and 1: first three vertices collinear
    m.polys.push_back({{0, 8, 1, 2}, 0});
    CHECK(poly_normal(m, 2)[2] == 1.f);
    m.polys.push_back({{0, 8, 1}, 0});                            // collinear only → no normal
    const auto z = poly_normal(m, 3);
    CHECK(z[0] == 0.f && z[1] == 0.f && z[2] == 0.f);
}

TEST("Area damage (0x52ea30): only polygons in front of the point and with d² < r², damage · (1 − d²/r²), every resource once") {
    const auto def = data::parse_shipdef(
        "Generator: Main Power:10000:40:damageGenerator\n"
        "Resource: Hull Body:a:u:d:r:5000:0:on\n"
        "Resource: Sensors:a:u:d:r:5000:0:on\n", "T");
    PowerNet n = build_power_net(def);
    data::DamageAreas z;
    z.zones = {{{"hull body"}, {}}, {{"sensors", "hull body"}, {}}};
    z.poly_zone = {{1, 2}};
    const formats::Lwo m = two_quads();
    DamageOutcome o;
    hit_area_hull(n, 1.f, m, z, {0, 0, 5}, 10.0, 40, HitMode::Normal, WeaponKind::Photon, false, o);
    // square 0: in front of the point, d² = 25 → ftol(40 · 0.75) = 30 → Hull Body −0.30. square 1: normal −z, point behind → nothing.
    CHECK(std::fabs(n.res[size_t(n.find("Hull Body"))].health - 0.7f) < 1e-6);
    CHECK(n.res[size_t(n.find("Sensors"))].health == 1.f);
    PowerNet q = build_power_net(def);
    DamageOutcome o2;
    hit_area_hull(q, 1.f, m, z, {5, 0, -3}, 10.0, 40, HitMode::Normal, WeaponKind::Photon, false, o2);
    // square 1 only (normal −z, point at z = −3): d² = 25 + 9 = 34 → ftol(40 · 0.66) = 26 to Sensors and Hull Body
    CHECK(std::fabs(q.res[size_t(q.find("Sensors"))].health - 0.74f) < 1e-6);
    CHECK(std::fabs(q.res[size_t(q.find("Hull Body"))].health - 0.74f) < 1e-6);
    PowerNet w = build_power_net(def);
    DamageOutcome o3;
    data::DamageAreas z2 = z;
    z2.zones = {{{"hull body"}, {}}, {{"hull body"}, {}}};
    formats::Lwo m2 = m;                                          // both squares with normal +z: Hull Body from the first polygon only
    m2.polys[1].verts = {4, 5, 6, 7};
    hit_area_hull(w, 1.f, m2, z2, {5, 0, 3}, 10.0, 40, HitMode::Normal, WeaponKind::Photon, false, o3);
    // polygon 0: d² = 25 + 9 = 34 → 26; polygon 1 (d² = 34 → 26) no longer counts (flag 0x80)
    CHECK(std::fabs(w.res[size_t(w.find("Hull Body"))].health - 0.74f) < 1e-6);
}

TEST("Ray test of the shield hull (0x57e050/0x57e1e0/0x57e2a0): two sided, nearest face, point in polygon by quadrants") {
    formats::Lwo m;
    m.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {-1, -1, -2}, {-1, 1, -2}, {1, 1, -2}, {1, -1, -2}};
    m.polys = {{{4, 5, 6, 7}, 0}, {{0, 1, 2, 3}, 0}};   // rear face first; front z = 0 (normal +z), rear z = −2 (normal −z)
    RayHit h = ray_hit_polys(m, {0.2f, 0.3f, 5.f}, {0.f, 0.f, -1.f});
    CHECK(h.poly == 1 && h.t == 5.0);                    // the nearest face wins, whichever way round
    h = ray_hit_polys(m, {0.2f, 0.3f, -1.f}, {0.f, 0.f, -1.f});
    CHECK(h.poly == 0 && h.t == 1.0);                    // origin between the faces: the front one lies behind the ray (t < 0)
    CHECK(ray_hit_polys(m, {1.5f, 0.f, 5.f}, {0.f, 0.f, -1.f}).poly == -1);   // beside the square
    CHECK(ray_hit_polys(m, {0.f, 0.f, 5.f}, {1.f, 0.f, 0.f}).poly == -1);     // parallel: |n·d| < 2^-16
    m.points.push_back({0, 2, 0});                        // triangle 0, 1, 8 (tip at y = 2): point in the tip, outside beside it
    m.polys = {{{0, 1, 8}, 0}};
    CHECK(ray_hit_polys(m, {0.f, 1.5f, 3.f}, {0.f, 0.f, -1.f}).poly == 0);
    CHECK(ray_hit_polys(m, {0.6f, 1.5f, 3.f}, {0.f, 0.f, -1.f}).poly == -1);
}

TEST("Area damage through the shield (0x52e682…0x52e78d): segment takes damage − ftol(damage/r · t), penetration without upper limit") {
    const auto def = data::parse_shipdef(
        "Generator: Main Power:10000:40:damageGenerator\n"
        "Resource: Hull Body:a:u:d:r:5000:0:on\n"
        "Resource: Shields:a:u:d:r:500:0:on\n"
        "Resource: ShieldFore(Shields):a:u:d:r:0:500:on\n", "T");
    data::DamageAreas z;
    z.zones = {{{"hull body"}, {}}};
    z.poly_zone = {{1}};
    formats::Lwo m;
    m.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
    m.polys = {{{0, 1, 2, 3}, 0}};
    m.part_poly_base = {0};
    PowerNet n = build_power_net(def);
    const int seg = n.find("ShieldFore"), hb = n.find("Hull Body");
    const int e = int(power_efficiency(n, seg) * 100.0);
    DamageOutcome o;
    CHECK(hit_area_shield(n, 1.f, m, z, seg, 25.f, {0, 0, 5}, 100.0, 40, 1.0, 0, HitMode::Normal, WeaponKind::Photon, false, o) == 58);
    // segment: 40 − ftol(40/100·25) = 30; k = (100 − e)/10 + 2; penetration ftol(30·(k+1)·k·0.0125) to the hull with d² = 25
    const int k = (100 - e) / 10 + 2;
    const int pierce = k > 0 ? int(30.0 * (k + 1) * k * 0.0125) : 0;
    const int hull = int(double(pierce) * (1.0 - 25.0 / 10000.0));
    CHECK(std::fabs(n.res[size_t(seg)].health - 0.70f) < 1e-6);
    CHECK(std::fabs(n.res[size_t(hb)].health - (1.f - float(hull) * 0.01f)) < 1e-5);
    CHECK(e == 0 && pierce == 58 && hull == 57);   // grid without power: segment efficiency 0 → k = 12 (penetration larger than 30, no upper limit)
    PowerNet q = build_power_net(def);
    DamageOutcome o2;
    CHECK(hit_area_shield(q, 1.f, m, z, seg, 25.f, {0, 0, 5}, 100.0, 40, 1.0, -1, HitMode::Normal, WeaponKind::Photon, false, o2) == -2);
    CHECK(std::fabs(q.res[size_t(seg)].health - 0.70f) < 1e-6 && q.res[size_t(hb)].health == 1.f);   // efficiency unknown: segment only
}

TEST("Segment against sphere (0x57ea80): sphere entirely on the segment, start or end inside the sphere; past, before, behind not") {
    const std::array<float, 3> d{1, 0, 0};
    CHECK(segment_touches_sphere({0, 0, 0}, d, 100.f, {50, 0, 0}, 10.f));     // f1 = 40 > 0, f4 = 60 < 100
    CHECK(!segment_touches_sphere({0, 0, 0}, d, 100.f, {50, 20, 0}, 10.f));   // past the side
    CHECK(segment_touches_sphere({0, 0, 0}, d, 100.f, {5, 0, 0}, 10.f));      // start inside the sphere (f1 < 0 < f4)
    CHECK(segment_touches_sphere({0, 0, 0}, d, 100.f, {105, 0, 0}, 10.f));    // end inside the sphere (f1 < len < f4)
    CHECK(!segment_touches_sphere({0, 0, 0}, d, 100.f, {150, 0, 0}, 10.f));   // behind it
    CHECK(!segment_touches_sphere({0, 0, 0}, d, 100.f, {-50, 0, 0}, 10.f));   // in front of it
    CHECK(!segment_touches_sphere({0, 0, 0}, d, 100.f, {0, 0, 0}, 0.f));      // f1 = f4 = 0: ±0 does not count, 0 < len < 0 false
}

TEST("Torpedo on the shield hull (0x52da6e…0x52dbf2): penetration to Shields and zone (at most the damage), segment full damage") {
    const auto def = data::parse_shipdef(
        "Generator: Main Power:10000:40:damageGenerator\n"
        "Resource: Hull Body:a:u:d:r:5000:0:on\n"
        "Resource: Shields:a:u:d:r:500:0:on\n"
        "Resource: ShieldFore(Shields):a:u:d:r:0:500:on\n", "T");
    data::DamageAreas::Zone hull{{"hull body"}, {}};
    PowerNet n = build_power_net(def);
    const int seg = n.find("ShieldFore"), sh = n.find("Shields"), hb = n.find("Hull Body");
    CHECK(int(power_efficiency(n, seg) * 100.0) == 0);
    DamageOutcome o;
    // k = (100 − 0)/10 + 2 + 0 = 12 → ftol(13 · 30 · 12 · 0.0125) = 58 → at most 30
    std::vector<int> seen;   // hit observer before the zone hit (0x51b740) with the penetration
    torpedo_shield_hit(n, 1.f, seg, 30, 1.0, 0, HitMode::Normal, true, &hull, [&](int d) { seen.push_back(d); }, false, o);
    CHECK((seen == std::vector<int>{30}));
    CHECK(std::fabs(n.res[size_t(seg)].health - 0.70f) < 1e-6);
    CHECK(std::fabs(n.res[size_t(sh)].health - 0.70f) < 1e-6);
    CHECK(std::fabs(n.res[size_t(hb)].health - 0.70f) < 1e-6);
    PowerNet q = build_power_net(def);
    DamageOutcome o2;
    // efficiency 0 → k = (0 − 0)/10 + 2 = 2 → ftol(3 · 30 · 2 · 0.0125) = 2; without hull hit (beam misses) Shields only
    torpedo_shield_hit(q, 1.f, seg, 30, 0.0, 0, HitMode::Normal, false, nullptr, [&](int d) { seen.push_back(d); }, false, o2);
    CHECK(seen.size() == 1);
    CHECK(std::fabs(q.res[size_t(sh)].health - 0.98f) < 1e-6 && q.res[size_t(hb)].health == 1.f);
}

TEST("Area damage: polygon order in the node tree (0x512e00/0x57e590/0x52ea30) – last appended first, nodes before siblings before children") {
    formats::Lwo m;
    m.polys.resize(5);
    m.part_poly_base = {0, 2, 3};   // object 0: polygons 0, 1; object 1: 2; object 2: 3, 4
    m.part_parent = {-1, 0, -1};    // object 1 hangs on object 0
    // root chain: 2, 0; chain of 0: 1 → order object 2, 0, 1
    CHECK((area_poly_order(m) == std::vector<size_t>{3, 4, 0, 1, 2}));
    m.part_parent = {-1, -1, -1};   // flat: reversed index order
    CHECK((area_poly_order(m) == std::vector<size_t>{3, 4, 2, 0, 1}));
    m.part_poly_base.clear(); m.part_parent.clear();
    CHECK((area_poly_order(m) == std::vector<size_t>{0, 1, 2, 3, 4}));
}

TEST("Hull test 0x52c3b0/0x52c030: position code, rough acceptance at (c1 & c2) = 0, planes only for a common outside") {
    const Box b{{-1, -1, -1}, {1, 1, 1}};
    CHECK(box_outcode(b, {-2, 2, 0}) == (4 | 2));
    CHECK(box_outcode(b, {2, -2, -2}) == (8 | 1 | 0x20));
    CHECK(box_outcode(b, {1, 1, 2}) == 0x10);                       // on the limit does not count
    CHECK(edge_hits_box(b, {0, 0, 0}, {0.5f, 0, 0}));               // both inside
    CHECK(edge_hits_box(b, {-5, 0, 0}, {5, 0, 0}));                 // 4 and 8: no common bit → hit without computing
    CHECK(edge_hits_box(b, {-5, 9, 0}, {5, 0, 9}));                 // 4|2 and 8|0x10: likewise, although past
    CHECK(!edge_hits_box(b, {-5, 5, 0}, {5, 5, 0}));                // jointly 2: planes missed
    CHECK(edge_hits_box(b, {0, 2, 0}, {0, 3, 0}));                  // line instead of segment: intersection at t = −3 counts
    CHECK(!edge_hits_box(b, {0, -2, 0}, {0.5f, -3, 0}));            // bit 1 cuts max.y (x = −1.5), not min.y (x = −0.5)
    const Box tall{{-1, -5, -1}, {1, 5, 1}};
    CHECK(edge_hits_box(tall, {0, 6, 0}, {0, 7, -0.3f}));           // the z plane checks the z of the y intersection (3.3) against the y limits
}

TEST("Hull test 0x52bd00: corners min/max of a into the space of b, 12 edges") {
    const Box u{{-1, -1, -1}, {1, 1, 1}};
    const std::array<double, 9> id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    CHECK(box_edges_hit(u, id, {0, 0, 0}, u, id, {1.5, 0, 0}));
    CHECK(!box_edges_hit(u, id, {0, 0, 0}, u, id, {5, 5, 0}));
    const Box rod{{-3, -0.5f, -0.5f}, {3, 0.5f, 0.5f}};
    const std::array<double, 9> rz{0, -1, 0, 1, 0, 0, 0, 0, 1};    // b by 90° around z: local x → world y
    CHECK(box_edges_hit(rod, id, {0, 0, 0}, rod, rz, {0, 2.5, 0})); // edge (−3, 3, −0.5)–(−3, −3, −0.5): codes 2 and 1
    CHECK(box_edges_hit(rod, id, {0, 0, 0}, rod, id, {0, 2.5, 0}));  // separate, but the y edge as a line hits (t = 3.5)
}

TEST("Push 0x473810/0x4725a0: centre of mass system, mirroring at the plane ⟂ n, energy · (1 − θ/π), Δv in ship space") {
    const auto near = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    ImpulseBody a, b;
    a.radius = b.radius = 10.f;
    b.pos = {0, 0, 100};
    a.vel_local = {0, 0, 10};
    b.vel_local = {0, 0, -10};
    auto r = collision_impulse(a, b);                                   // head on, equal masses: θ = 0, full reversal
    CHECK(near(r.da[2], -20) && near(r.db[2], 20) && near(r.da[0], 0) && near(r.mag_a, 20) && near(r.mag_b, 20));
    a.vel_local = {0, 0, -10};
    b.vel_local = {0, 0, 10};
    r = collision_impulse(a, b);                                        // moving apart: no push
    CHECK(r.mag_a == 0 && r.mag_b == 0);
    a.vel_local = {6, 0, 8};
    b.vel_local = {0, 0, 0};
    r = collision_impulse(a, b);                                        // oblique, B at rest: V = (3, 0, 4), θ = acos 0.8
    const double k = std::sqrt(1.0 - std::acos(0.8) / 3.141592653589793);
    CHECK(near(r.da[0], 3 * k - 3) && near(r.da[1], 0) && near(r.da[2], -4 - 4 * k));
    CHECK(near(r.db[0], 3 - 3 * k) && near(r.db[2], 4 + 4 * k));
    a.vel_local = {0, 10, 0};
    a.rot = {1, 0, 0, 0, 0, -1, 0, 1, 0};                               // A by 90° around x: local y = world z
    b.vel_local = {0, 0, -10};
    r = collision_impulse(a, b);
    CHECK(near(r.da[0], 0) && near(r.da[1], -20) && near(r.da[2], 0)); // Rotᵀ · (0, 0, −20)
    a.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    a.vel_local = {1, 2, 3};
    b.immovable = true;
    r = collision_impulse(a, b);                                        // 0x474180: −2 · v of the moving one
    CHECK(r.da == (std::array<double, 3>{-2, -4, -6}) && r.mag_b == 0);
    a.immovable = true;
    b.vel_local = {0, 0, 5};
    r = collision_impulse(a, b);                                        // A immovable takes precedence
    CHECK(r.db == (std::array<double, 3>{0, 0, -10}) && r.mag_a == 0);
}

TEST("LWS keys: position = Rz(b) · Ry(h) · Rx(p) as 0x43f6b5–0x43f778") {
    const auto m = sfa::game::lws_key_matrix({90, 90, 0});
    const double want[9] = {0, 1, 0, 0, 0, -1, -1, 0, 0};
    for (int i = 0; i < 9; ++i) CHECK(std::fabs(m[size_t(i)] - want[i]) < 1e-6);
    const auto z = sfa::game::lws_key_matrix({0, 0, 90});   // Rz: row 0 = (cos, −sin, 0)
    CHECK(std::fabs(z[1] + 1) < 1e-6 && std::fabs(z[3] - 1) < 1e-6);
}

TEST("Camera flight turning step as 0x47ad70: align to d, roll θ/n around z") {
    using sfa::game::camera_turn_step;
    const std::array<double, 9> id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    auto near = [](const std::array<double, 9>& a, const std::array<double, 9>& b) {
        for (int i = 0; i < 9; ++i) if (std::fabs(a[size_t(i)] - b[size_t(i)]) > 1e-9) return false;
        return true;
    };
    CHECK(near(camera_turn_step(id, id, {0, 0, 5}, 4), id));                      // already aligned: no change
    const double h = std::sqrt(0.75);                                              // Rz(90°) as target, n = 3 → Rz(30°)
    CHECK(near(camera_turn_step(id, {0, -1, 0, 1, 0, 0, 0, 0, 1}, {0, 0, 1}, 3), {h, -0.5, 0, 0.5, h, 0, 0, 0, 1}));
    CHECK(near(camera_turn_step(id, id, {2, 0, 0}, 1), {0, 0, 1, 0, 1, 0, -1, 0, 0}));   // z onto x: turn around y by 90°
}

TEST("Viewer arc flight states 3/4 (0x4679bf, 0x467c88): angle, step count, distance increase, look at the target") {
    using namespace sfa::game;
    CameraFlight f;
    CHECK(!camera_flight_begin(f, {243.9f, 0, 0}, {225.25f, 0, 0}));   // same direction: angle 0 → state 0
    CHECK(camera_flight_begin(f, {10, 0, 0}, {0, 20, 0}));
    CHECK(std::fabs(f.angle - 1.5707964f) < 1e-6f && std::fabs(f.p[1] - 1) < 1e-6f && f.steps >= 14 && f.steps <= 15);
    CHECK(std::fabs(f.inc - 10.0f / (f.angle / f.step)) < 1e-5f);
    std::array<float, 3> cam{10, 0, 0};
    std::array<float, 9> rot{0, 0, -1, 0, 1, 0, 1, 0, 0};   // Ry(−π/2): column 2 = (−1, 0, 0), look at the origin
    const std::array<double, 9> target{1, 0, 0, 0, 1, 0, 0, 0, 1};
    int ticks = 0;
    CHECK(camera_flight_frame(f, false, cam, rot, target, {0, 0, 0}) && cam[0] == 10);   // no movement without a tick
    while (camera_flight_frame(f, true, cam, rot, target, {0, 0, 0})) {
        ++ticks;
        const float l = std::sqrt(cam[0] * cam[0] + cam[1] * cam[1] + cam[2] * cam[2]);
        CHECK(std::fabs(l - f.dist) < 1e-3f);
        CHECK(std::fabs(rot[2] + cam[0] / l) < 1e-5f && std::fabs(rot[5] + cam[1] / l) < 1e-5f);   // column 2 points to the look target
    }
    CHECK(ticks == 15 && f.dist > 19 && f.dist <= 20.01f);
    CameraFlight g;
    CHECK(camera_flight_begin(g, {10, 0, 0}, {-20, 0, 0}) && std::fabs(g.angle - 3.1415927f) < 1e-5f);   // opposite: P from 0x57b600
    CHECK(std::fabs(g.p[0] - 0.5f) < 1e-5f && std::fabs(g.p[1] - 0.5f) < 1e-5f && std::fabs(g.p[2] + 0.70710677f) < 1e-5f);
}

TEST("Part animation of the viewer: frame step without time flag (0x518cc0 → 0x440c20, 0x440740)") {
    using namespace sfa::game;
    ViewerClip c;
    c.pos = {{0, 0, 10}, {0, 0, 9}, {0, 0, 8}};
    c.rot.assign(3, {1, 0, 0, 0, 1, 0, 0, 0, 1});
    CHECK(!clip_step(c, 0) && c.frame == 0);                     // dir = 0 → false (0x440765)
    CHECK(!clip_step(c, 1) && c.frame == 1);                     // one frame per call
    CHECK(!clip_step(c, 1) && c.frame == 2);
    CHECK(clip_step(c, 1) && c.frame == 2);                      // ≥ frame count → last frame, end
    CHECK(!clip_step(c, -1) && !clip_step(c, -1) && c.frame == 0);
    CHECK(clip_step(c, -1) && c.frame == 0);                     // < 0 → 0, end
    ViewerClip e;
    CHECK(clip_step(e, 1) == false);
    const std::filesystem::path p = "gamefiles/cd1-data/SHIPS/ENT/ENT_COM.LWS";   // Comm: ent_com
    if (!std::filesystem::exists(p)) throw test::Skipped{"no game data"};
    std::ifstream in(p, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const ViewerClip k = viewer_clip(sfa::formats::parse_lws(text));
    CHECK(k.pos.size() == 15 && k.rot.size() == 15);           // FirstFrame 1, LastFrame 15
    CHECK(std::fabs(k.pos[0][2] - 225.2511f) < 1e-3f);
}

TEST("Viewer state machine 0x467120: states 0 → 9 → 1 → 8 → 7 → 2 → 3 → 4 → 0") {
    using namespace sfa::game;
    const std::array<double, 9> id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    ViewerClip a, b;
    a.pos = {{0, 0, 10}, {0, 0, 9}, {0, 0, 8}};
    a.rot.assign(3, id);
    b.pos = {{10, 0, 0}};
    b.rot = {{0, 0, -1, 0, 1, 0, 1, 0, 0}};
    std::vector<ViewerClip*> list{&a, &b, nullptr};
    ViewerAnim v;
    std::array<double, 9> rot = id;
    double dist = 5;
    int rx = 3, ry = 4;
    CHECK(viewer_anim_step(v, 0, &list, true, rot, dist, rx, ry) == 0);   // no selection
    v.sel = 0;
    CHECK(viewer_anim_step(v, 0, &list, true, rot, dist, rx, ry) == 9);
    CHECK(rx == 0 && ry == 0 && v.res == 0 && v.sel == -1 && v.cam_clip == &a && v.own_pos && dist == 10);
    CHECK(viewer_anim_step(v, 9, &list, true, rot, dist, rx, ry) == 1);
    CHECK(viewer_anim_step(v, 1, &list, false, rot, dist, rx, ry) == 1 && a.frame == 0);   // no frame without a tick
    CHECK(viewer_anim_step(v, 1, &list, true, rot, dist, rx, ry) == 1 && v.pos[2] == 9);
    CHECK(viewer_anim_step(v, 1, &list, true, rot, dist, rx, ry) == 1 && v.pos[2] == 8);
    CHECK(viewer_anim_step(v, 1, &list, true, rot, dist, rx, ry) == 8);
    CHECK(viewer_anim_step(v, 8, &list, true, rot, dist, rx, ry) == 7);
    CHECK(viewer_anim_step(v, 7, &list, true, rot, dist, rx, ry) == 7);
    v.sel = 1;
    CHECK(viewer_anim_step(v, 7, &list, true, rot, dist, rx, ry) == 2);
    CHECK(viewer_anim_step(v, 2, &list, true, rot, dist, rx, ry) == 2 && v.pos[2] == 9);   // backwards
    CHECK(viewer_anim_step(v, 2, &list, true, rot, dist, rx, ry) == 2 && v.pos[2] == 10);
    CHECK(viewer_anim_step(v, 2, &list, true, rot, dist, rx, ry) == 3);
    CHECK(viewer_anim_step(v, 3, &list, true, rot, dist, rx, ry) == 4 && v.target == b.rot[0]);
    int ticks = 0, s = 4;
    while ((s = viewer_anim_step(v, 4, &list, true, rot, dist, rx, ry)) == 4) ++ticks;
    CHECK(s == 0 && ticks == 15 && std::fabs(dist - 10) < 1e-3);                     // quarter circle: 15 steps of π/30
    CHECK(viewer_anim_step(v, 0, &list, true, rot, dist, rx, ry) == 9);
    CHECK(v.cam_clip == &b && v.res == 1 && v.pos[0] == 10 && rot == b.rot[0]);
    v.sel = 1;                                                                        // the same resource: free camera, no flight
    CHECK(viewer_anim_step(v, 1, &list, true, rot, dist, rx, ry) == 2 && v.res == -1);
    CHECK(viewer_anim_step(v, 2, &list, true, rot, dist, rx, ry) == 3);
    CHECK(viewer_anim_step(v, 3, &list, true, rot, dist, rx, ry) == 0 && v.cam_clip == nullptr && v.own_pos && v.pos[0] == 10);
    v.sel = 2;                                                                        // resource without part animation (res+0x20 = 0)
    CHECK(viewer_anim_step(v, 3, &list, true, rot, dist, rx, ry) == 8 && v.sel == -1);
    v.clip = &a; a.frame = 2; v.cam_clip = &a;
    CHECK(viewer_anim_rewind(v, rot) && a.frame == 1 && v.pos[2] == 9);              // state 5 in the tick: rewind first
    CHECK(viewer_anim_rewind(v, rot) && !viewer_anim_rewind(v, rot) && a.frame == 0);
}

TEST("Viewer state machine: 0x468050 notes the approached resource for recolouring (states 1, 7, 8) and 7 releases it (0x467f61)") {
    using namespace sfa::game;
    ViewerAnim a;
    std::array<double, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
    double dist = 1; int rx = 0, ry = 0;
    a.res = 2;
    CHECK(viewer_anim_step(a, 8, nullptr, false, rot, dist, rx, ry) == 7 && a.recolor == 2 && a.res == 2);
    a.recolor = -1;
    CHECK(viewer_anim_step(a, 7, nullptr, false, rot, dist, rx, ry) == 7 && a.recolor == -1);
    a.sel = 0;
    CHECK(viewer_anim_step(a, 7, nullptr, false, rot, dist, rx, ry) == 2 && a.recolor == 2 && a.res == -1);
    a.recolor = -1; a.res = 1;
    CHECK(viewer_anim_step(a, 1, nullptr, false, rot, dist, rx, ry) == 2 && a.recolor == 1 && a.res == -1);
}
