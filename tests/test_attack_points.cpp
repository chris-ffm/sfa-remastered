#include "data/shipdef.hpp"
#include "formats/lwo.hpp"
#include "game/attack_points.hpp"
#include "game/combat.hpp"
#include "game/shipmodel.hpp"
#include "test.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <fstream>
#include <iterator>

using namespace sfa;
using namespace sfa::game;
namespace fs = std::filesystem;

namespace {
std::vector<uint8_t> bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
// file case insensitively below gamefiles/cd1-data
std::vector<uint8_t> read_ci(const std::string& rel) {
    fs::path cur = "gamefiles/cd1-data";
    std::string rest = rel;
    while (!rest.empty()) {
        const size_t s = rest.find('/');
        const std::string part = rest.substr(0, s);
        rest = s == std::string::npos ? "" : rest.substr(s + 1);
        bool found = false;
        if (fs::is_directory(cur))
            for (const auto& e : fs::directory_iterator(cur)) {
                std::string a = e.path().filename().string(), b = part;
                for (auto& c : a) c = char(std::tolower(uint8_t(c)));
                for (auto& c : b) c = char(std::tolower(uint8_t(c)));
                if (a == b) { cur = e.path(); found = true; break; }
            }
        if (!found) return {};
    }
    return bytes(cur);
}
} // namespace

TEST("Attack points 0x4fcf90: id 0x6e, big endian, lists are skipped") {
    const std::vector<uint8_t> f{0x00, 0x6e, 0x00, 0x01,
                                 0x44, 0x7a, 0x00, 0x00, 0xc4, 0x7a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,   // 1000, −1000, 0
                                 0x00, 0x03, 0x00, 0x01, 0xff, 0xff, 0x00, 0x07,
                                 0x00, 0x01, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                 0x00, 0x01, 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7};
    const auto p = parse_attack_points(f);
    CHECK(p.size() == 1);
    CHECK(p[0].p[0] == 1000.0 && p[0].p[1] == -1000.0 && p[0].p[2] == 0.0);
    CHECK(p[0].ref[0] == 3 && p[0].ref[1] == 1 && p[0].ref[2] == -1 && p[0].ref[3] == 7);
    auto bad = f; bad[1] = 0x6f;
    CHECK(parse_attack_points(bad).empty());
    bad = f; bad.pop_back();
    CHECK(parse_attack_points(bad).empty());
}

TEST("Attack points 0x4fd110/0x4fc2c0: every point inserted at the front (index 0 = last of the file), list lengths stay 0") {
    std::vector<uint8_t> f{0x00, 0x6e, 0x00, 0x02};
    for (uint8_t x : {uint8_t(0x3f), uint8_t(0x40)}) {   // x = 1.0 or 2.0
        const uint8_t pt[] = {x, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                              0, 2, 0, 1, 0, 2, 0, 0, 0, 0, 0, 1, 0, 9, 0, 0};
        f.insert(f.end(), pt, pt + sizeof pt);
    }
    const auto p = parse_attack_points(f);
    CHECK(p.size() == 2);
    if (p.size() != 2) return;
    CHECK(p[0].p[0] == 4.0 && p[1].p[0] == 1.0);   // 0x40800000 = 4.0 is at the front, 0x3f800000 = 1.0 at the back
    CHECK(p[0].list_len == (std::array<int, 4>{0, 0, 0, 0}) && p[1].list_len == (std::array<int, 4>{0, 0, 0, 0}));
}

TEST("Sub targets 0x4fd436/0x4fa900: 7 × int16 → +0,+4,+0xc,+0x10,+8,+0x14,+0x18, inserted at the front") {
    const std::vector<uint8_t> f{0x00, 0x6e, 0x00, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                 0x00, 0x02, 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7,
                                 0, 2, 0, 9, 0, 18, 0xff, 0xff, 0xff, 0xff, 0x01, 0x42, 0, 5};
    const auto p = parse_attack_points(f);
    CHECK(p.size() == 1 && p[0].subs.size() == 2);
    const SubTarget& a = p[0].subs[1];   // the first record of the file is at the back
    CHECK(a.kind == 1 && a.index == 2 && a.weight_slot == 3 && a.area == 4 && a.child == 5 && a.poly == 6 && a.shield_seg == 7);
    const SubTarget& b = p[0].subs[0];
    CHECK(b.kind == 2 && b.index == 9 && b.weight_slot == 18 && b.area == -1 && b.child == -1 && b.poly == 322 && b.shield_seg == 5);
}

TEST("Sub target value 0x4fecd0, state 0x4f9740, choice 0x4ff9a0") {
    CHECK(system_health(100, 25) == 0.75 && system_health(100, 150) == 0.0 && system_health(100, -10) == 1.0);
    CHECK(sub_target_score(1.0, 0.0, false, false, 1.0) == 2.0);
    CHECK(sub_target_score(1.0, 1.0, false, false, 0.0) == 1.0);          // segment full: · 0.5
    CHECK(sub_target_score(1.0, -0.3, false, false, 1.0) == 2.0);         // negative segment counts as 0
    CHECK(sub_target_score(1.0, 0.0, true, false, 1.0) == 20.0);
    CHECK(sub_target_score(1.0, 0.0, true, true, 0.5) == 1000.0);
    CHECK(sub_target_score(1.0, 0.0, false, true, 0.5) == 0.0);
    CHECK(std::fabs(sub_target_score(1.0, 0.0, false, false, 0.5) - 2.4) < 1e-12);   // centre: · 1.2
    CHECK(std::fabs(sub_target_score(1.0, 0.0, false, false, 0.25) - 2.2) < 1e-12);
    CHECK(kSubTargetWeights[6] == 2.1 && kSubTargetWeights[10] == 3.0 && kSubTargetWeights[13] == 0.1 && kSubTargetWeights[19] == 0.0);
    CHECK(best_sub_target({}) == -1);
    CHECK(best_sub_target({2.0, 3.0, 3.0, 1.0}) == 1);                    // tie: the earlier one stays
}

TEST("Attack points 0x4871c0: smallest squared distance, the first on a tie") {
    std::vector<AttackPoint> pts(3);
    pts[0].p = {100, 0, 0}; pts[1].p = {0, 100, 0}; pts[2].p = {-100, 0, 0};
    CHECK(nearest_attack_point(pts, {90, 10, 0}) == 0);
    CHECK(nearest_attack_point(pts, {-50, 1, 0}) == 2);
    CHECK(nearest_attack_point(pts, {0, 0, 0}) == 0);
    CHECK(nearest_attack_point({}, {0, 0, 0}) == -1);
}

TEST("Attack points: all .ATK of the CD readable without remainder; ENT aims at Hull Body (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) SKIP("no game data");
    int files = 0;
    for (const auto& dir : fs::directory_iterator(root))
        if (dir.is_directory())
            for (const auto& f : fs::directory_iterator(dir.path()))
                if (f.path().extension() == ".ATK") { ++files; CHECK(!parse_attack_points(bytes(f.path())).empty()); }
    CHECK(files == 70);
    const auto pts = parse_attack_points(read_ci("ships/ent/ent.atk"));
    CHECK(pts.size() == 14);
    if (pts.size() != 14) return;
    // first point of the file is at the back (0x4fc2c0)
    CHECK(std::fabs(pts[13].p[0] + 1154.70056) < 1e-3 && pts[13].ref[0] == 11 && pts[13].ref[1] == 2 && pts[13].ref[2] == 0 && pts[13].ref[3] == 184);
    // sub targets: 14 records, the last of the file at the front; record (1, 11, 6, 0, 2, 184, 5) agrees with the references of the point
    CHECK(pts[13].subs.size() == 14 && pts[13].subs[0].kind == 1 && pts[13].subs[0].poly == 394 && pts[13].subs[13].kind == 2);
    CHECK(pts[13].subs[12].index == 11 && pts[13].subs[12].child == 2 && pts[13].subs[12].area == 0 && pts[13].subs[12].poly == 184 &&
          pts[13].subs[12].weight_slot == 6 && pts[13].subs[12].shield_seg == 5);
    const auto shp = read_ci("ships/ent/ent.shp");
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "ENT");
    const PowerNet net = build_power_net(def);
    const auto dmgb = read_ci("ships/ent/ent.dmg");
    const auto dmg = data::parse_damage_areas(std::string(dmgb.begin(), dmgb.end()));
    const auto areas = resource_area_entries(dmg, net);
    const int body = net.find("Hull Body");
    CHECK(body >= 0 && !areas[size_t(body)].empty());
    const formats::Lwo model = build_ship_model(def, read_ci, "high");
    const double r = model_radius(model);
    int found = 0;
    for (const auto& a : pts) {
        Vec3 l{};
        if (!attack_point_local(a, net, areas, model, l)) continue;
        ++found;
        CHECK(std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]) <= r + 1e-3);
    }
    std::fprintf(stderr, "ENT: %d of %zu attack points with polygon, radius %.1f\n", found, pts.size(), r);
    CHECK(found == 14);
    // sub target (1, 11, 6, 0, 2, 184, 5) = references of the point → same polygon centre (0x4f92c0 → 0x4fb130 as 0x4fada0)
    const auto sys_areas = system_area_entries(dmg, net);
    Vec3 a0{}, s12{};
    CHECK(attack_point_local(pts[13], net, areas, model, a0) && sub_target_local(pts[13].subs[12], net, areas, sys_areas, model, s12));
    CHECK(a0 == s12);
    int sys_found = 0, sys_total = 0;
    for (const auto& a : pts)
        for (const auto& t : a.subs) {
            if (t.kind != 2) continue;
            ++sys_total;
            Vec3 l{};
            if (!sub_target_local(t, net, areas, sys_areas, model, l)) continue;
            ++sys_found;
            CHECK(std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]) <= r + 1e-3);
        }
    std::fprintf(stderr, "ENT: %d of %d system sub targets with polygon\n", sys_found, sys_total);
    CHECK(sys_total > 0 && sys_found > 0);
    SubTarget none = pts[13].subs[12];
    none.area = -1;                                  // 0x4f92c6
    CHECK(!sub_target_local(none, net, areas, sys_areas, model, s12));
    none = pts[13].subs[12]; none.kind = 3;           // neither resource nor system
    CHECK(!sub_target_local(none, net, areas, sys_areas, model, s12));
}

TEST("Torpedo steering 0x487a20: turn towards the desired direction, limited by angular acceleration and turn limit") {
    GuidedTorpedo t;
    t.vel = {0, 0, 900}; t.dir = {0, 0, 1}; t.speed = 900; t.vmax = 900; t.acc = 1200; t.av = 10; t.aa = 4;
    const Vec3 w{1, 0, 0};
    torpedo_guide_step(t, w, 0.05);   // angle = min(π/2, 0 + 4 · 0.05) = 0.2 around (0, 1, 0) = d × w
    CHECK(std::fabs(t.dir[0] - std::sin(0.2)) < 1e-12 && std::fabs(t.dir[2] - std::cos(0.2)) < 1e-12 && std::fabs(t.dir[1]) < 1e-12);
    CHECK(std::fabs(t.rot[1] - 0.2) < 1e-12);
    CHECK(t.speed == 900 && std::fabs(t.pos[0] - 45 * std::sin(0.2)) < 1e-9);   // speed limited to the maximum, pos += vel · dt
    torpedo_guide_step(t, w, 0.05);   // |rot| = 0.2 → at most 0.4
    CHECK(std::fabs(std::atan2(t.dir[0], t.dir[2]) - 0.6) < 1e-9);
    GuidedTorpedo u = t;
    u.av = 0.1;                       // turn limit without dt; angle 0.1 < |rot| − aa · dt = 0.2 → 0.2
    torpedo_guide_step(u, w, 0.05);
    CHECK(std::fabs(std::atan2(u.dir[0], u.dir[2]) - 0.8) < 1e-9);
    GuidedTorpedo v;                  // already on course: angle 0, speed grows by acceleration · dt
    v.vel = {0, 0, 100}; v.dir = {0, 0, 1}; v.speed = 100; v.vmax = 900; v.acc = 1200; v.av = 10; v.aa = 4;
    torpedo_guide_step(v, {0, 0, 1}, 0.05);
    CHECK(v.speed == 160 && v.dir[2] == 1.0 && v.pos[2] == 8.0);
}

TEST("Attack points 0x4fade0: polygon centres GRIS equal to the original (gdb 2026-11-19, M01) (only with game data)") {
    if (!fs::exists("gamefiles/cd1-data/SHIPS/GRIS")) SKIP("no game data");
    // original: ship+0x328[i0] → +0x4c[i1] → +0x24 + 28·i2 → +0x4 object → +0x18 + 72·i3, floats +0x4…+0xc
    const double orig[14][3] = {{-7.510044097900391, -22.462753295898438, 3.0282790660858154}, {-7.510044097900391, -22.462753295898438, 3.0282790660858154},
                                {-5.95650053024292, -21.880727767944336, -25.202180862426758}, {-8.163078308105469, -17.26749610900879, 30.404611587524414},
                                {2.7454051971435547, -25.827878952026367, 3.0282790660858154}, {7.514141082763672, -21.6899471282959, 20.844621658325195},
                                {5.95650053024292, -21.880727767944336, -25.202180862426758}, {8.163078308105469, -17.26749610900879, 30.404611587524414},
                                {-5.95650053024292, -21.880727767944336, -25.202180862426758}, {-3.0899159908294678, -13.020626068115234, 38.10989761352539},
                                {-7.514141082763672, -21.6899471282959, 20.844621658325195}, {0, 0, 0},
                                {-3.0899159908294678, -13.020626068115234, 5.92425012588501}, {3.0899159908294678, -13.020626068115234, 5.924251079559326}};
    const auto pts = parse_attack_points(read_ci("ships/gris/gris.atk"));
    CHECK(pts.size() == 14);
    const auto shp = read_ci("ships/gris/gris.shp");
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "GRIS");
    const PowerNet net = build_power_net(def);
    const auto dmgb = read_ci("ships/gris/gris.dmg");
    const auto areas = resource_area_entries(data::parse_damage_areas(std::string(dmgb.begin(), dmgb.end())), net);
    formats::Lwo model = build_ship_model(def, read_ci, "high");
    const float sc = float(def.scale);
    if (sc != 0.f && sc != 1.f) scale_model(model, sc);
    // orig[i] = i-th point of the file (references ref[0..3] resolved in the original); in the port it is at 13 − i (0x4fc2c0 inserts at the front)
    for (size_t i = 0; i < pts.size() && i < 14; ++i) {
        Vec3 l{};
        const bool ok = attack_point_local(pts[13 - i], net, areas, model, l);
        CHECK(ok == (i != 11));
        if (!ok) continue;
        for (int k = 0; k < 3; ++k) CHECK(std::fabs(l[size_t(k)] - orig[i][k]) < 1e-4);
        if (std::fabs(l[0] - orig[i][0]) >= 1e-4) std::fprintf(stderr, "GRIS %zu: %.5f %.5f %.5f\n", i, l[0], l[1], l[2]);
    }
}

namespace {
#include "attack_points_guide_rows.inc"
}

TEST("Torpedo steering 0x487a20: 60 cases against gdb values of the original (steering step called by gdb)") {
    // tolerance relative to the vector length: for d the port normalises the speed (+0x40, float) anew, the original reads +0x88 (float) – equal
    // up to float rounding (about 1e-7 in the direction, at speed 900 about 1e-4 in the velocity).
    auto close = [](const Vec3& a, const Vec3& b) {
        const double tol = 2e-6 * std::max(1.0, std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]));
        for (size_t k = 0; k < 3; ++k)
            if (std::fabs(double(float(a[k])) - b[k]) > tol) return false;
        return true;
    };
    int row = 0, turned = 0;
    for (const auto& r : kGuideRows) {
        bool ok = false;
        for (int ms = r.ms < 0 ? 1 : r.ms; ms <= (r.ms < 0 ? 200 : r.ms) && !ok; ++ms) {
            GuidedTorpedo t;
            t.pos = r.pos; t.vel = r.vel; t.rot = r.rot; t.dir = r.dir;
            t.speed = r.s0; t.vmax = r.vmax; t.acc = r.acc; t.av = r.av; t.aa = r.aa;
            torpedo_guide_step(t, r.w, ms * 0.001);
            ok = close(t.pos, r.pos_o) && close(t.vel, r.vel_o) && close(t.rot, r.rot_o) && close(t.dir, r.dir_o) &&
                 std::fabs(double(float(t.speed)) - r.sp_o) <= 1e-6 * std::max(1.0, r.sp_o);
            if (!ok && r.ms >= 0) {
                auto dd = [](const Vec3& a, const Vec3& b) { double m = 0; for (size_t k = 0; k < 3; ++k) m = std::max(m, std::fabs(a[k] - b[k])); return m; };
                std::fprintf(stderr, "row %d: deviation pos %.3g vel %.3g rot %.3g dir %.3g speed %.3g\n", row, dd(t.pos, r.pos_o),
                             dd(t.vel, r.vel_o), dd(t.rot, r.rot_o), dd(t.dir, r.dir_o), std::fabs(t.speed - r.sp_o));
            }
        }
        CHECK(ok);
        if (!(r.dir == r.dir_o)) ++turned;
        ++row;
    }
    std::fprintf(stderr, "steering: %d of 60 turned\n", turned);
    CHECK(turned > 30);
}

TEST("Attack points 0x4fa910/0x4f94c0: check rules for point and sub targets") {
    PowerNet net;
    net.res.resize(2);
    net.res[0].parent = -1;
    net.res[0].children = {1};
    net.res[1].parent = 0;
    net.systems.resize(1);
    formats::Lwo model;
    model.polys.resize(5);
    model.part_poly_base = {0, 3};   // object 0: 3 polygons, object 1: 2
    const std::vector<std::vector<AreaEntry>> res_areas{{{0, {}}}, {{1, {}}}};
    const std::vector<std::vector<AreaEntry>> sys_areas{{{1, {}}}};
    AttackPoint a;
    a.ref = {0, -1, 0, 2};
    CHECK(attack_point_valid(a, net, res_areas, sys_areas, model, 0));
    a.ref = {0, -1, 0, 3};   // polygon ≥ count (object+0x34)
    CHECK(!attack_point_valid(a, net, res_areas, sys_areas, model, 0));
    a.ref = {0, 0, 0, 1};    // child 0 → resource 1, object 1 with 2 polygons
    CHECK(attack_point_valid(a, net, res_areas, sys_areas, model, 0));
    a.ref = {0, 1, 0, 0};    // Kind ≥ +0x54
    CHECK(!attack_point_valid(a, net, res_areas, sys_areas, model, 0));
    a.ref = {-1, 7, 9, -5};  // without a resource only the sub targets count (0x4faa2d)
    CHECK(attack_point_valid(a, net, res_areas, sys_areas, model, 0));
    a.ref = {-2, -1, -1, -1};
    CHECK(!attack_point_valid(a, net, res_areas, sys_areas, model, 0));

    SubTarget t{1, 0, 19, 0, -1, 2, -1};
    CHECK(sub_target_valid(t, net, res_areas, sys_areas, model, 0));
    t.weight_slot = 20;
    CHECK(!sub_target_valid(t, net, res_areas, sys_areas, model, 0));
    t.weight_slot = 0;
    t.shield_seg = 0;        // Segment < ship+0x3a0
    CHECK(!sub_target_valid(t, net, res_areas, sys_areas, model, 0));
    CHECK(sub_target_valid(t, net, res_areas, sys_areas, model, 1));
    SubTarget s{2, 0, 0, 0, -1, 1, -1};
    CHECK(sub_target_valid(s, net, res_areas, sys_areas, model, 0));
    net.systems[0].flags = 0x20;   // 0x4f9666
    CHECK(!sub_target_valid(s, net, res_areas, sys_areas, model, 0));
    net.systems[0].flags = 0;
    s.child = -2;
    std::vector<std::string> log;
    CHECK(!sub_target_valid(s, net, res_areas, sys_areas, model, 0, &log));
    CHECK(log.size() == 1 && log[0] == "Bad system SubIndex (-2)!");
    s = {2, -1, 0, 0, 99, 0, -1};  // without a system the rest does not count (0x4f961d), the original does not check the upper limit of +8
    CHECK(sub_target_valid(s, net, res_areas, sys_areas, model, 0));
    s.kind = 3;
    CHECK(!sub_target_valid(s, net, res_areas, sys_areas, model, 0));
    a.ref = {0, -1, 0, 2};
    a.subs = {t};            // segment 0 with 0 segments → whole point invalid
    CHECK(!attack_point_valid(a, net, res_areas, sys_areas, model, 0));
}

TEST("Attack points 0x4fd7d0: check of all .ATK of the CD against their ship (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) return;
    int files = 0, bad_files = 0, kind1_without_index = 0;
    for (const auto& dir : fs::directory_iterator(root)) {
        if (!dir.is_directory()) continue;
        for (const auto& f : fs::directory_iterator(dir.path())) {
            std::string ext = f.path().extension().string();
            for (auto& c : ext) c = char(std::tolower(uint8_t(c)));
            if (ext != ".atk") continue;
            const std::string id = dir.path().filename().string(), stem = f.path().stem().string();
            const auto shp = read_ci("ships/" + id + "/" + stem + ".shp");
            if (shp.empty()) { std::fprintf(stderr, "  %s/%s: no .SHP\n", id.c_str(), stem.c_str()); continue; }
            ++files;
            const auto pts = parse_attack_points(bytes(f.path()));
            const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), id);
            const PowerNet net = build_power_net(def);
            const auto dmgb = read_ci("ships/" + id + "/" + stem + ".dmg");
            const auto dmg = data::parse_damage_areas(std::string(dmgb.begin(), dmgb.end()));
            const auto res_areas = resource_area_entries(dmg, net);
            const auto sys_areas = system_area_entries(dmg, net);
            const formats::Lwo model = build_ship_model(def, read_ci, "high");
            int segs = 0;   // ship+0x3a0 only with more than one surface (0x515538); otherwise default unused, here 0
            if (const auto sb = read_ci("ships/" + id + "/shield.lwb"); !sb.empty()) {
                const auto sm = formats::read_lwo(sb);
                if (sm.surface_names.size() > 1) segs = int(sm.surface_names.size());
            }
            int bad = 0;
            std::vector<std::string> log;
            for (const auto& a : pts) {
                for (const auto& t : a.subs) kind1_without_index += t.kind == 1 && t.index == -1;
                if (!attack_point_valid(a, net, res_areas, sys_areas, model, segs, &log)) ++bad;
            }
            if (bad) {
                ++bad_files;
                std::fprintf(stderr, "  %s/%s.ATK: %d of %zu points invalid (segments %d)\n", id.c_str(), stem.c_str(), bad, pts.size(), segs);
            }
        }
    }
    std::fprintf(stderr, "check 0x4fd7d0: %d of %d .ATK invalid, sub targets of kind 1 with index −1: %d\n", bad_files, files, kind1_without_index);
    CHECK(files == 70);
    CHECK(bad_files == 0);             // so with the data of the CD 0x4fa760 never creates anew
    CHECK(kind1_without_index == 0);   // 0x4f94f7 would otherwise read ship+0x328[−1]
}

TEST("Blowup 0x529560: main body = first child of the scene root node (last object without ParentObject)") {
    formats::Lwo m;
    m.part_parent = {-1, 0, 0, -1, 3};   // objects 0 and 3 without parents: 0x57e590 inserts at the front → first child = 3
    CHECK(blowup_hits_main_body({{3, {0}}}, m));
    CHECK(!blowup_hits_main_body({{0, {0}}, {4, {1}}}, m));
    CHECK(!blowup_hits_main_body({}, m));
    CHECK(!blowup_hits_main_body({{0, {0}}}, formats::Lwo{}));   // no scene objects
    PowerNet n;
    n.res.resize(4);
    n.res[1].parent = 0; n.res[0].children = {1};
    n.res[0].dflags = 0x4000 | 0x40; n.res[1].dflags = 0x4000; n.res[3].dflags = 0x4000;   // 0x51f669: top ones, then each their children
    const auto b = take_pending_blowups(n);
    CHECK(b == std::vector<int>({0, 1, 3}));
    CHECK(n.res[0].dflags == 0x40 && n.res[1].dflags == 0 && n.res[3].dflags == 0);
    CHECK(take_pending_blowups(n).empty());
}

TEST("Blowup 0x529601: split off a part (0x529fd0/0x511c90/0x52a0f0), sub tree from the model (0x57e540)") {
    formats::Lwo m;
    // objects: 0 hull (root), 1 and 2 on the hull, 3 on 1. chain of the hull: last linked first → {2, 1}; the sibling of 2 is 1.
    m.part_parent = {-1, 0, 0, 1};
    m.part_poly_base = {0, 1, 2, 3};
    m.points = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    for (int i = 0; i < 4; ++i) m.polys.push_back({{0, 1, 2}, 0});
    PowerNet n;
    n.res.resize(5);
    n.res[0].name = "Hull Body"; n.res[1].name = "Nacelle"; n.res[2].name = "Pylon"; n.res[3].name = "Tip"; n.res[4].name = "Wing";
    n.res[3].parent = 2; n.res[2].children = {3};
    n.res[2].destroyed = true;   // already destroyed: 0x511caa skips 0x511b40 (no message 3)
    std::vector<std::vector<AreaEntry>> areas(5);
    areas[0] = {{0, {0}}};
    areas[1] = {{1, {0}}, {1, {0}}};   // second entry on the same object: 0x529fd0 finds it → the resource itself goes through 0x511c90
    areas[2] = {{3, {0}}};             // sub tree of 1
    areas[3] = {{1, {0}}};             // child of a top resource
    areas[4] = {{2, {0}}};             // object 2 is the preceding sibling of 1, not affected
    DamageOutcome out;
    std::vector<int> walked;
    const auto removed = blowup_detach(1, n, areas, m, false, out, &walked);
    CHECK(removed == std::vector<int>({1}));
    CHECK(walked == std::vector<int>({1, 3}));   // 0x52a0f0 per node: object 1, then its child 3; sibling 2 is before it
    CombatState c;
    c.phaser_banks.resize(3); c.photon_banks.resize(1);
    c.phaser_banks[0].part = 3; c.phaser_banks[1].part = 2; c.photon_banks[0].part = 1;   // phaser_banks[2]: without part (−1)
    clear_bank_parts(c, walked);   // 0x52a10d
    CHECK(c.phaser_banks[0].destroyed && !c.phaser_banks[1].destroyed && !c.phaser_banks[2].destroyed && c.photon_banks[0].destroyed);   // second entry already emptied by 0x52a0f0 (0x52968e)
    CHECK(n.res[1].detached && n.res[1].destroyed && n.res[1].health == 0.f);
    CHECK(n.res[2].detached && n.res[2].health == 0.f);
    CHECK(n.res[3].detached);
    CHECK(!n.res[0].detached && !n.res[4].detached && n.res[4].health == 1.f);
    for (const int r : {1, 2, 3}) for (const auto& e : areas[size_t(r)]) CHECK(e.object == -1 && e.polys.empty());
    CHECK(areas[0][0].object == 0 && areas[4][0].object == 2);
    // messages: object 1 → Nacelle (destroyed 3, split off 5), Tip as a child of Pylon (3, 5); then object 3 → Pylon (5 only, already destroyed)
    std::vector<std::pair<int, int>> msgs;
    for (const auto& x : out.msgs) msgs.push_back({x.res, x.kind});
    CHECK(msgs == (std::vector<std::pair<int, int>>{{1, 3}, {1, 5}, {3, 3}, {3, 5}, {2, 5}}));
    CHECK(restore_resource(n, 1) == Restore::AlreadyIntact);   // 0x511a78: Flag 0x400
    remove_model_subtree(m, 1);
    CHECK(m.polys[1].verts.empty() && m.polys[3].verts.empty() && m.polys[0].verts.size() == 3 && m.polys[2].verts.size() == 3);
    DamageOutcome again;
    CHECK(blowup_detach(1, n, areas, m, false, again).empty() && again.msgs.empty());   // everything emptied: a second blowup splits off nothing more
}

TEST("Blowup 0x529560: wings of the VEN do not hit the hull, Hull Body does; overview of all ships (only with game data)") {
    if (!fs::exists("gamefiles/cd1-data/SHIPS/VEN")) SKIP("no game data");
    for (const auto& dir : fs::directory_iterator("gamefiles/cd1-data/SHIPS")) {
        if (!dir.is_directory()) continue;
        for (const auto& f : fs::directory_iterator(dir.path())) {
            std::string ext = f.path().extension().string();
            for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (ext != ".shp") continue;
            const std::string id = dir.path().filename().string(), file = f.path().stem().string();
            std::string lo = "ships/" + id + "/" + file;
            for (auto& c : lo) c = char(std::tolower(static_cast<unsigned char>(c)));
            const auto shp = read_ci(lo + ".shp");
            const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), id);
            if (def.blow_up.empty()) continue;
            const PowerNet net = build_power_net(def);
            const auto dmgb = read_ci(lo + ".dmg");
            if (dmgb.empty()) continue;
            const auto areas = resource_area_entries(data::parse_damage_areas(std::string(dmgb.begin(), dmgb.end())), net);
            const formats::Lwo model = build_ship_model(def, read_ci, "high");
            std::string kill;
            for (const auto& w : def.blow_up)
                if (const int r = net.find(w); r >= 0 && blowup_hits_main_body(areas[size_t(r)], model)) kill += " [" + w + "]";
            std::fprintf(stderr, "Blowup %s: %zu rows, destroy the ship:%s\n", file.c_str(), def.blow_up.size(), kill.empty() ? " none" : kill.c_str());
            if (file != "VEN") continue;
            CHECK(model.part_parent.size() == 7 && model.part_parent[0] == -1);   // VEN_DEF.LWS: body.lwo, wings with ParentObject 1
            CHECK(def.blow_up.size() == 6 && kill.empty());
            for (const auto& w : def.blow_up) { const int r = net.find(w); CHECK(r >= 0 && !areas[size_t(r)].empty()); }
            const int hull = net.find("Hull Body");
            CHECK(hull >= 0 && blowup_hits_main_body(areas[size_t(hull)], model));
            const CombatState c = initial_combat(def, model);   // 0x516b31: part pointer = object of the start face
            std::string parts;
            for (const auto& b : c.phaser_banks) { CHECK(b.part >= 0 && size_t(b.part) < model.part_parent.size()); parts += " " + std::to_string(b.part); }
            for (const auto& b : c.photon_banks) { CHECK(b.part >= 0 && size_t(b.part) < model.part_parent.size()); parts += " " + std::to_string(b.part); }
            std::fprintf(stderr, "VEN Bankteile:%s\n", parts.c_str());
        }
    }
}

TEST("Blowup pieces1 0x529b13: FSHU WARPL is replaced by HIGH/PIECES1/WARPL.LWO (position of the object, parent part)") {
    const auto shp = read_ci("ships/fshu/fshu.shp");
    if (shp.empty()) return;
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "FSHU");
    formats::Lwo model = build_ship_model(def, read_ci, "high");
    const auto piece = read_ci("ships/fshu/high/pieces1/warpl.lwo");
    CHECK(!piece.empty());
    const formats::Lwo pm = formats::read_lwo(piece);
    const size_t parts = model.part_poly_base.size(), polys = model.polys.size(), pts = model.points.size();
    remove_model_subtree(model, 1);   // object 1 (second of the scene) = warpl.lwo, parent part shtlmain
    CHECK(append_piece_model(model, def, 1, read_ci, "high"));
    CHECK(model.part_poly_base.size() == parts + 1 && model.part_poly_base.back() == polys);
    CHECK(model.part_parent.back() == model.part_parent[1] && model.part_parent[1] == 0);
    CHECK(model.polys.size() == polys + pm.polys.size() && model.points.size() == pts + pm.points.size());
    // FSHU_DEF.LWS: warpl and shtlmain are in the identity position (0 0 0 0 0 0 1 1 1) → points = file × Scale of the .SHP (0x4664ae)
    const float sc = float(def.scale) == 0.f ? 1.f : float(def.scale);
    for (size_t i = 0; i < pm.points.size(); ++i)
        for (size_t k = 0; k < 3; ++k) CHECK(std::fabs(model.points[pts + i][k] - pm.points[i][k] * sc) < 1e-4);
    CHECK(!append_piece_model(model, def, 0, read_ci, "high"));   // shtlmain has no pieces1
}

TEST("Blowup 0x52a6c0: particle start of the replacement part = first point of the first polygon of ParticleStart, only with ParticleDir (FSHU warpr yes, warpl no)") {
    const auto shp = read_ci("ships/fshu/fshu.shp");
    if (shp.empty()) return;
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "FSHU");
    formats::Lwo model = build_ship_model(def, read_ci, "high");
    const float sc = float(def.scale) == 0.f ? 1.f : float(def.scale);
    // warpl.lwo (object 1) has ParticleStart only → 0x52a783: one hit, no light
    size_t sb = model.surface_names.size(), pb = model.polys.size();
    remove_model_subtree(model, 1);
    CHECK(append_piece_model(model, def, 1, read_ci, "high"));
    CHECK(!piece_particle_points(model, sb, pb).has_value());
    // warpr.lwo (object 2): ParticleStart and ParticleDir; expected from the file, identity position → × Scale
    const formats::Lwo pm = formats::read_lwo(read_ci("ships/fshu/high/pieces1/warpr.lwo"));
    int si = -1;
    for (size_t i = 0; i < pm.surface_names.size(); ++i) if (pm.surface_names[i] == "ParticleStart") si = int(i);
    CHECK(si >= 0);
    std::array<float, 3> want{};
    for (const auto& pl : pm.polys) if (pl.surface == si) { want = pm.points[pl.verts[0]]; break; }
    sb = model.surface_names.size(); pb = model.polys.size();
    remove_model_subtree(model, 2);
    CHECK(append_piece_model(model, def, 2, read_ci, "high"));
    const auto got = piece_particle_points(model, sb, pb);
    CHECK(got.has_value());
    if (got) for (size_t k = 0; k < 3; ++k) CHECK(std::fabs(model.points[(*got)[0]][k] - want[k] * sc) < 1e-4);
    if (got) CHECK(model.uv_points[(*got)[0]] == want && (*got)[1] != (*got)[0]);   // object space without Scale; direction is a different point
}

TEST("Blowup pieces2 0x529ca2: FSHU debris per scene object, flights per sub tree (5 random draws per flight, 0x52a340)") {
    const auto shp = read_ci("ships/fshu/fshu.shp");
    if (shp.empty()) return;
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "FSHU");
    std::map<std::string, std::string> idx;   // as Engine::files_: lower case path relative to gamefiles/cd1-data
    for (const auto& e : fs::recursive_directory_iterator("gamefiles/cd1-data/SHIPS/FSHU")) {
        std::string k = fs::relative(e.path(), "gamefiles/cd1-data").generic_string();
        for (auto& c : k) c = char(std::tolower(uint8_t(c)));
        if (e.is_regular_file()) idx[k] = e.path().string();
    }
    const FileLister list = [&](const std::string& d) {
        std::vector<std::string> files;
        std::string pre = d + "/";
        for (auto& c : pre) c = char(std::tolower(uint8_t(c)));
        for (const auto& [k, v] : idx)
            if (k.compare(0, pre.size(), pre) == 0 && k.find('/', pre.size()) == std::string::npos) files.push_back(k);
        return files;
    };
    // HIGH/PIECES2/{SHTLMAIN,WARPL,WARPR} with three .LWO each (SHTMAIN1–3, WARPL1–3, WARPR1–3), no .LWB
    CHECK(debris_piece_count(def, 0, list, read_ci) == 3);
    CHECK(debris_piece_count(def, 1, list, read_ci) == 3);
    CHECK(debris_piece_count(def, 2, list, read_ci) == 3);
    CHECK(debris_piece_count(def, 3, list, read_ci) == -1);   // not a scene object (obj+0x114 = −1)
    formats::Lwo model = build_ship_model(def, read_ci, "high");
    const auto pieces = [&](int o) { return debris_piece_count(def, o, list, read_ci); };
    CHECK(debris_flights(model, 1, pieces) == 3);       // warpl without children
    CHECK(debris_flights(model, 0, pieces) == 9);       // shtlmain + warpl + warpr (ParentObject 1)
    remove_model_subtree(model, 1);
    CHECK(append_piece_model(model, def, 1, read_ci, "high"));   // spare part 3, parent part shtlmain
    CHECK(debris_flights(model, 1, pieces) == 0);       // already split off
    CHECK(debris_flights(model, 0, pieces) == 3 + 3 + 1);   // warpl is missing, the replacement part flies itself (0x529eb5)
    // a part without polygons counts as split off after remove_model_subtree all the same
    formats::Lwo empty_part = build_ship_model(def, read_ci, "high");
    empty_part.part_poly_base[1] = empty_part.part_poly_base[2];
    remove_model_subtree(empty_part, 1);
    CHECK(debris_nodes(empty_part, 1).empty());
    CHECK(kDebrisRandomDraws == 5);
}

TEST("Viewer: first camera key of ENT_WRP lies in start direction 0x466970 (+x, h = −90°), distance differs (only with game data)") {
    const auto shp = read_ci("ships/ent/ent.shp");
    const auto lws = read_ci("ships/ent/ent_wrp.lws");
    if (shp.empty() || lws.empty()) throw test::Skipped{"no game data"};
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "ENT");
    const double r = model_radius(build_ship_model(def, read_ci, "high"));
    const auto anim = formats::parse_lws(std::string(lws.begin(), lws.end()));
    const auto& k = anim.objects.at(0).frames.at(0);
    // start 0x466970: camera (1.75 · radius, 0, 0) (0x57d090, 0x5a636c), position Ry(−π/2) (0x57d130); state 3 adjusts the distance.
    std::printf("ENT: start %.4f, first camera key %.4f\n", r * 1.75, double(k.pos[0]));
    CHECK(k.pos[0] > 0 && k.pos[1] == 0 && k.pos[2] == 0 && k.hpb[0] == -90 && k.hpb[1] == 0 && k.hpb[2] == 0);
    CHECK(std::fabs(r * 1.75 - double(k.pos[0])) > 1);
}

TEST("Scene construction 0x57c3b0: point = M·(p − pivot +0x38) + position +0xbc over all parent levels, MIN2 (only with game data)") {
    const auto shp = read_ci("ships/min2/min2.shp");
    if (shp.empty()) throw test::Skipped{"no game data"};
    const auto def = data::parse_shipdef(std::string(shp.begin(), shp.end()), "MIN2");
    const formats::Lwo model = build_ship_model(def, read_ci, "high");
    const auto lwo = [&](const char* f) { return formats::read_lwo(read_ci(std::string("ships/min2/high/obj/") + f)); };
    const formats::Lwo main = lwo("main.lwo"), core = lwo("core.lwo"), top = lwo("toparm.lwo"), bot = lwo("botarm.lwo");
    const size_t top_base = main.points.size() + core.points.size(), bot_base = top_base + top.points.size();
    CHECK(model.points.size() == main.points.size() + core.points.size() + 3 * (top.points.size() + bot.points.size()));
    if (model.points.size() <= bot_base) return;
    // object 3 Toparm (parent Main, identity position): position (0, 47.48001, 17.07), pivot (0, 48.79, 17.54), no rotation
    const auto& t0 = top.points[0];
    CHECK(std::fabs(model.points[top_base][1] - (t0[1] - 48.79f + 47.48001f)) < 1e-3f);
    CHECK(std::fabs(model.points[top_base][2] - (t0[2] - 17.54f + 17.07f)) < 1e-3f);
    // object 4 Botarm (parent Toparm): two levels, both with pivot
    const auto& b0 = bot.points[0];
    CHECK(std::fabs(model.points[bot_base][1] - (b0[1] + 49.61001f - 48.24001f - 48.79f + 47.48001f)) < 1e-3f);
    CHECK(std::fabs(model.points[bot_base][2] - (b0[2] - 10.43f + 10.15f - 17.54f + 17.07f)) < 1e-3f);
}

TEST("Hit zones: mark point +8 with the mean of the previous entry (setupDamageAreas 0x5161ae), part position and Scale") {
    formats::Lwo m;
    m.points = m.uv_points = {{0, 0, 0}, {4, 0, 0}, {10, 0, 0}, {20, 0, 0}};
    formats::LwoPoly a, b;
    a.verts = {0, 1};
    b.verts = {2, 3};
    m.polys = {a, b};
    m.part_poly_base = {0};
    m.part_parent = {-1};
    m.part_xform = {{1, 0, 0, 0, 1, 0, 0, 0, 1, 100, 0, 0}};
    m.point_scale = 2;
    std::vector<std::vector<AreaEntry>> lists(2);
    lists[0] = {{0, {0}, {}}, {0, {1}, {}}};
    lists[1] = {{0, {1}, {}}};
    set_area_marks(lists, m);
    CHECK(std::abs(lists[0][0].mark[0] - 204) < 1e-4);   // (0 + 4)/2 = 2 → 2 · (2 + 100)
    CHECK(std::abs(lists[0][1].mark[0] - 232) < 1e-4);   // (2 + 10 + 20)/2 = 16 → 2 · 116
    // cross check: own list starts at 0, there the pure mean 15
    CHECK(std::abs(lists[1][0].mark[0] - 230) < 1e-4);
    CHECK(lists[0][1].mark[1] == 0 && lists[0][1].mark[2] == 0);
}
