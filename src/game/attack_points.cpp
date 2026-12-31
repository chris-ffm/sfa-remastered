#include "game/attack_points.hpp"

#include <cmath>
#include <cstring>
#include <functional>
#include <string>

namespace sfa::game {

std::vector<AttackPoint> parse_attack_points(const std::vector<uint8_t>& b) {
    size_t p = 0;
    bool ok = true;
    auto h = [&]() -> int {
        if (p + 2 > b.size()) { ok = false; return 0; }
        const int v = int16_t(uint16_t(b[p] << 8 | b[p + 1]));
        p += 2;
        return v;
    };
    auto f = [&]() -> double {
        if (p + 4 > b.size()) { ok = false; return 0; }
        const uint32_t u = uint32_t(b[p]) << 24 | uint32_t(b[p + 1]) << 16 | uint32_t(b[p + 2]) << 8 | b[p + 3];
        p += 4;
        float x;
        std::memcpy(&x, &u, 4);
        return double(x);
    };
    std::vector<AttackPoint> out;
    if (h() != 0x6e || !ok) return {};
    const int n = h();
    for (int i = 0; i < n && ok; ++i) {
        AttackPoint a;
        for (auto& c : a.p) c = f();
        for (auto& r : a.ref) r = h();
        for (int l = 0; l < 4; ++l) for (int m = h(), j = 0; j < m && ok; ++j) h();
        for (int k = h(), j = 0; j < k && ok; ++j) {
            SubTarget t;
            t.kind = h(); t.index = h(); t.weight_slot = h(); t.area = h(); t.child = h(); t.poly = h(); t.shield_seg = h();
            a.subs.insert(a.subs.begin(), t);   // 0x4fa900: insert at the front
        }
        out.insert(out.begin(), a);   // 0x4fc2c0: insert at the front
    }
    return ok ? out : std::vector<AttackPoint>{};
}

namespace {
template <class Find>
std::vector<std::vector<AreaEntry>> area_entries(const data::DamageAreas& dmg, size_t count, bool systems, Find find) {
    std::vector<std::vector<AreaEntry>> out(count);
    for (const auto& grp : dmg.groups) {   // per group while reading (0x515fdc/0x51601c), with the zones of this group
        const int obj = grp.object;
        const auto& zones = grp.zones;
        for (size_t poly = 0; poly < zones.size(); ++poly) {
            const int z = zones[poly];
            if (z <= 0 || size_t(z) > dmg.zones.size()) continue;
            const auto& zone = dmg.zones[size_t(z) - 1];
            for (const auto& name : systems ? zone.systems : zone.resources) {
                const int r = find(name);
                if (r < 0) continue;
                auto& list = out[size_t(r)];
                size_t e = 0;
                while (e < list.size() && list[e].object != obj) ++e;
                if (e == list.size()) list.push_back({obj, {}});
                list[e].polys.push_back(int(poly));
            }
        }
    }
    return out;
}

// 0x4fb130: mean of the corners of polygon poly in object obj (0x57c300: sum as float, then / number of corners)
bool poly_centre(int obj, int poly, const formats::Lwo& model, Vec3& out) {
    if (obj < 0 || size_t(obj) >= model.part_poly_base.size()) return false;
    const size_t pi = model.part_poly_base[size_t(obj)] + size_t(poly);
    const size_t end = size_t(obj) + 1 < model.part_poly_base.size() ? model.part_poly_base[size_t(obj) + 1] : model.polys.size();
    if (poly < 0 || pi >= end) return false;
    const auto& vs = model.polys[pi].verts;
    if (vs.empty()) return false;
    float s[3] = {0, 0, 0};
    for (uint16_t v : vs) for (int k = 0; k < 3; ++k) s[k] += model.points[v][size_t(k)];
    for (int k = 0; k < 3; ++k) out[size_t(k)] = double(s[k] / float(vs.size()));
    return true;
}

// 0x4fad70 / 0x4f9340: top resource ship+0x328[top] (without parents, order of the .SHP), for child ≥ 0 its child +0x4c[child]
int top_resource(const PowerNet& net, int top, int child) {
    if (top < 0) return -1;
    int r = -1;
    for (size_t i = 0, k = 0; i < net.res.size(); ++i) {
        if (net.res[i].parent >= 0) continue;
        if (int(k++) == top) { r = int(i); break; }
    }
    if (r < 0 || child < 0) return r;
    const auto& ch = net.res[size_t(r)].children;
    return size_t(child) < ch.size() ? ch[size_t(child)] : -1;
}
} // namespace

std::vector<std::vector<AreaEntry>> resource_area_entries(const data::DamageAreas& dmg, const PowerNet& net) {
    return area_entries(dmg, net.res.size(), false, [&](const std::string& n) { return net.find(n); });
}

std::vector<std::vector<AreaEntry>> system_area_entries(const data::DamageAreas& dmg, const PowerNet& net) {
    return area_entries(dmg, net.systems.size(), true, [&](const std::string& n) { return net.find_system(n); });
}

void set_area_marks(std::vector<std::vector<AreaEntry>>& lists, const formats::Lwo& model) {
    const auto& src = model.uv_points.size() == model.points.size() ? model.uv_points : model.points;
    for (auto& list : lists) {
        float m[3] = {0, 0, 0};
        for (auto& e : list) {
            int n = 0;
            const bool known = e.object >= 0 && size_t(e.object) < model.part_poly_base.size();
            if (known) {
                const size_t base = model.part_poly_base[size_t(e.object)];
                const size_t end = size_t(e.object) + 1 < model.part_poly_base.size() ? model.part_poly_base[size_t(e.object) + 1] : model.polys.size();
                for (const int p : e.polys) {
                    if (p < 0 || base + size_t(p) >= end) continue;
                    for (const uint16_t v : model.polys[base + size_t(p)].verts) {
                        for (size_t k = 0; k < 3; ++k) m[k] += src[v][k];
                        ++n;
                    }
                }
            }
            for (auto& c : m) c /= float(n);   // fild number of corners, fdiv (0x5161ae–0x5161d8)
            if (!known || size_t(e.object) >= model.part_xform.size()) continue;
            const auto& x = model.part_xform[size_t(e.object)];
            for (size_t r = 0; r < 3; ++r)
                e.mark[r] = double((x[r * 3] * m[0] + x[r * 3 + 1] * m[1] + x[r * 3 + 2] * m[2] + x[9 + r]) * model.point_scale);
        }
    }
}

bool blowup_hits_main_body(const std::vector<AreaEntry>& entries, const formats::Lwo& model) {
    int body = -1;
    for (size_t i = 0; i < model.part_parent.size(); ++i)
        if (model.part_parent[i] < 0) body = int(i);
    if (body < 0) return false;
    for (const auto& e : entries)
        if (e.object == body) return true;
    return false;
}

std::vector<int> take_pending_blowups(PowerNet& n) {
    constexpr uint32_t kPending = 0x4000;   // game::kResBlowupPending (damage.hpp)
    std::vector<int> out;
    auto take = [&](int r) {
        auto& x = n.res[size_t(r)];
        if (!(x.dflags & kPending)) return;
        x.dflags &= ~kPending;   // 0x51f67e / 0x51f6c2
        out.push_back(r);
    };
    for (size_t i = 0; i < n.res.size(); ++i) {
        if (n.res[i].parent >= 0) continue;   // ship+0x328 contains only the top ones
        take(int(i));
        for (const int c : n.res[i].children) take(c);
    }
    return out;
}

namespace {
// child chains of the model tree: root = index n; 0x57e590 inserts at the front → the object linked last comes first (like area_poly_order)
std::vector<std::vector<int>> model_kids(const formats::Lwo& m) {
    const size_t n = m.part_parent.size();
    std::vector<std::vector<int>> kids(n + 1);
    for (size_t i = 0; i < n; ++i) {
        const int p = m.part_parent[i];
        auto& k = kids[p >= 0 && size_t(p) < n ? size_t(p) : n];
        k.insert(k.begin(), int(i));
    }
    return kids;
}
} // namespace

std::vector<int> blowup_detach(int r, PowerNet& net, std::vector<std::vector<AreaEntry>>& areas, const formats::Lwo& model,
                               bool ship_disabled_already, DamageOutcome& out, std::vector<int>* walked) {
    std::vector<int> removed;
    const size_t n = model.part_parent.size();
    if (n == 0 || size_t(r) >= areas.size()) return removed;
    const auto kids = model_kids(model);
    auto has = [&](int res, int o) {
        for (const auto& e : areas[size_t(res)]) if (e.object == o) return true;
        return false;
    };
    auto detach_res = [&](int res) {   // 0x511c90
        auto& x = net.res[size_t(res)];
        if (x.detached) return;                                                  // 0x511c99
        if (!x.destroyed) destroy_resource(net, res, ship_disabled_already || out.ship_disabled, out);   // 0x511caa: Flag 1 → 0x511b40
        x.detached = true;                                                       // 0x511cc0
        res_change_health(net, res, -double(x.health));                          // 0x511ccb: +0x3c = 0, 0x511da0(0)
        x.health = 0.f;
        out.msgs.push_back({res, 5});                                            // 0x511d1c: 0x510bc0(5)
    };
    std::function<void(int)> walk = [&](int o) {   // 0x529fd0
        const int par = model.part_parent[size_t(o)];
        const auto& chain = kids[par >= 0 && size_t(par) < n ? size_t(par) : n];
        size_t at = 0;
        while (at < chain.size() && chain[at] != o) ++at;
        for (; at < chain.size(); ++at) {
            const int cur = chain[at];
            for (size_t i = 0; i < net.res.size(); ++i) {   // 0x529ff9: ship+0x328, then children +0x4c
                if (net.res[i].parent >= 0) continue;
                if (has(int(i), cur)) detach_res(int(i));
                for (const int c : net.res[i].children) if (has(c, cur)) detach_res(c);
            }
            for (auto& es : areas) for (auto& e : es) if (e.object == cur) { e.object = -1; e.polys.clear(); }   // 0x52a0f0
            if (walked) walked->push_back(cur);
            if (!kids[size_t(cur)].empty()) walk(kids[size_t(cur)].front());   // 0x52a0c1: +0x10
        }
    };
    for (auto& e0 : areas[size_t(r)]) {   // 0x52966a: res+0x28 entries
        const int o = e0.object;
        if (o < 0 || size_t(o) >= n) continue;   // 0x52968e
        e0.object = -1; e0.polys.clear();       // 0x529a60–0x529a86
        walk(o);                                // 0x529a96
        removed.push_back(o);                   // 0x529aaa: 0x57e6f0 → 0x57e540
    }
    return removed;
}

void remove_model_subtree(formats::Lwo& model, int obj) {
    const size_t n = model.part_poly_base.size();
    if (obj < 0 || size_t(obj) >= n || model.part_parent.size() != n) return;
    if (model.part_detached.size() < n) model.part_detached.resize(n, 0);
    const auto kids = model_kids(model);
    std::function<void(int)> clear = [&](int o) {
        model.part_detached[size_t(o)] = 1;
        const size_t a = model.part_poly_base[size_t(o)], b = size_t(o) + 1 < n ? model.part_poly_base[size_t(o) + 1] : model.polys.size();
        for (size_t i = a; i < b && i < model.polys.size(); ++i) model.polys[i].verts.clear();
        for (const int c : kids[size_t(o)]) clear(c);
    };
    clear(obj);
}

std::vector<int> debris_nodes(const formats::Lwo& model, int obj) {
    std::vector<int> out;
    const size_t n = model.part_poly_base.size();
    if (obj < 0 || size_t(obj) >= n || model.part_parent.size() != n) return out;
    const auto kids = model_kids(model);
    auto gone = [&](size_t o) {   // already detached earlier (remove_model_subtree): no longer in the tree in the original (0x57e540)
        if (o < model.part_detached.size() && model.part_detached[o]) return true;
        const size_t a = model.part_poly_base[o], e = o + 1 < n ? model.part_poly_base[o + 1] : model.polys.size();
        if (a >= e) return false;
        for (size_t i = a; i < e && i < model.polys.size(); ++i) if (!model.polys[i].verts.empty()) return false;
        return true;
    };
    std::function<void(int)> walk = [&](int o) {
        if (gone(size_t(o))) return;
        out.push_back(o);
        for (const int c : kids[size_t(o)]) walk(c);
    };
    walk(obj);
    return out;
}

int debris_flights(const formats::Lwo& model, int obj, const std::function<int(int)>& pieces) {
    int flights = 0;
    for (const int o : debris_nodes(model, obj)) {
        const int k = pieces(o);
        flights += k < 0 ? 1 : k;
    }
    return flights;
}

int sub_target_resource(const SubTarget& t, const PowerNet& net) {
    return t.kind == 1 ? top_resource(net, t.index, t.child) : -1;
}

bool sub_target_local(const SubTarget& t, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& res_areas,
                      const std::vector<std::vector<AreaEntry>>& sys_areas, const formats::Lwo& model, Vec3& out) {
    if (t.area < 0) return false;   // 0x4f92c6
    const std::vector<AreaEntry>* list = nullptr;
    if (t.kind == 1) {
        const int r = sub_target_resource(t, net);
        if (r < 0) return false;
        list = &res_areas[size_t(r)];
    } else if (t.kind == 2) {
        if (t.index < 0 || size_t(t.index) >= net.systems.size()) return false;
        list = &sys_areas[size_t(t.index)];
    } else {
        return false;
    }
    if (size_t(t.area) >= list->size()) return false;
    return poly_centre((*list)[size_t(t.area)].object, t.poly, model, out);
}

namespace {
// ship+0x32c: number of top resources (ship+0x328)
int top_count(const PowerNet& net) {
    int n = 0;
    for (const auto& r : net.res) n += r.parent < 0;
    return n;
}
// polygon count (object+0x34) of the object of a hit zone entry; −1 = no object (pointer +4 null)
int object_poly_count(int obj, const formats::Lwo& model) {
    if (obj < 0 || size_t(obj) >= model.part_poly_base.size()) return -1;
    const size_t end = size_t(obj) + 1 < model.part_poly_base.size() ? model.part_poly_base[size_t(obj) + 1] : model.polys.size();
    return int(end - model.part_poly_base[size_t(obj)]);
}
// entry area of the list with polygon poly present (0x4f953d…0x4f9577 / 0x4faa5b…0x4faac8)
bool area_poly_ok(const std::vector<AreaEntry>& list, int area, int poly, const formats::Lwo& model) {
    if (area < 0 || size_t(area) >= list.size()) return false;
    const int n = object_poly_count(list[size_t(area)].object, model);
    return n >= 0 && poly >= 0 && poly < n;
}
} // namespace

bool sub_target_valid(const SubTarget& t, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& res_areas,
                      const std::vector<std::vector<AreaEntry>>& sys_areas, const formats::Lwo& model, int shield_segments,
                      std::vector<std::string>* log) {
    if (t.kind == 1) {
        if (t.index < -1 || t.index >= top_count(net)) return false;   // 0x4f94d2, 0x4f94df
        // 0x4f94f7 reads ship+0x328[index] already before the check index < 0 (so before the array for −1); no file of the CD has that
        if (t.child < -1) return false;
        if (t.index >= 0 && t.child >= int(net.res[size_t(top_resource(net, t.index, -1))].children.size())) return false;   // +0x54
        if (t.shield_seg < -1 || t.shield_seg >= shield_segments) return false;   // 0x4f950c, ship+0x3a0
        if (t.weight_slot < 0 || t.weight_slot >= 20) return false;               // 0x4f9522
        if (t.index < 0) return true;                                             // 0x4f952d
        return area_poly_ok(res_areas[size_t(top_resource(net, t.index, t.child))], t.area, t.poly, model);
    }
    if (t.kind == 2) {
        if (t.index < -1 || t.index >= int(net.systems.size())) return false;   // 0x4f95bf, +0x324
        if (t.child < -1) {                                                      // 0x4f95db
            if (log) log->push_back("Bad system SubIndex (" + std::to_string(t.child) + ")!");
            return false;
        }
        if (t.shield_seg < -1 || t.shield_seg >= shield_segments) return false;
        if (t.weight_slot < 0 || t.weight_slot >= 20) return false;
        if (t.index < 0) return true;
        if (!area_poly_ok(sys_areas[size_t(t.index)], t.area, t.poly, model)) return false;
        return (net.systems[size_t(t.index)].flags & 0x20) == 0;                // 0x4f9666; bit 0x20 sets nothing (constructor 0x519230 zeroes)
    }
    return false;   // 0x4f96af
}

bool attack_point_valid(const AttackPoint& a, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& res_areas,
                        const std::vector<std::vector<AreaEntry>>& sys_areas, const formats::Lwo& model, int shield_segments,
                        std::vector<std::string>* log) {
    const int top = a.ref[0];
    if (top < -1 || top >= top_count(net)) return false;   // 0x4faa14, ship+0x32c
    if (top >= 0) {
        const int child = a.ref[1];
        if (child < -1 || child >= int(net.res[size_t(top_resource(net, top, -1))].children.size())) return false;   // 0x4faa36
        if (!area_poly_ok(res_areas[size_t(top_resource(net, top, child))], a.ref[2], a.ref[3], model)) return false;
    }
    for (const auto& t : a.subs)   // 0x4faaee: subtargets in list order, the first invalid one aborts
        if (!sub_target_valid(t, net, res_areas, sys_areas, model, shield_segments, log)) return false;
    return true;
}

double system_health(int hit_points, int damage) {
    const double v = double(hit_points - damage) / double(hit_points);
    return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
}

double sub_target_score(double slot_weight, double seg_health, bool name_match, bool exclusive, double health) {
    if (seg_health < 0) seg_health = 0;
    double w = (1.0 + slot_weight) * (seg_health * -0.5 + 1.0);
    if (name_match) {
        w *= 10.0;
        if (exclusive) return 1000.0;
    } else if (exclusive) {
        return 0.0;
    }
    if (health > 0.0 && health < 1.0) w *= (std::fabs(health - 0.5) * -2.0 + 1.0) * 0.2 + 1.0;
    return w;
}

int best_sub_target(const std::vector<double>& scores) {
    int best = -1;
    for (size_t i = 0; i < scores.size(); ++i)
        if (best < 0 || scores[size_t(best)] < scores[i]) best = int(i);
    return best;
}

int nearest_attack_point(const std::vector<AttackPoint>& pts, const Vec3& rel) {
    int best = -1;
    double bd = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const Vec3 d{rel[0] - pts[i].p[0], rel[1] - pts[i].p[1], rel[2] - pts[i].p[2]};   // 0x470cd0
        const double q = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (best < 0 || q < bd) { best = int(i); bd = q; }
    }
    return best;
}

bool attack_point_local(const AttackPoint& a, const PowerNet& net, const std::vector<std::vector<AreaEntry>>& areas,
                        const formats::Lwo& model, Vec3& out) {
    // 0x4fad70: top resource ship+0x328[i0], for i1 ≥ 0 its child +0x4c[i1]
    const int r = top_resource(net, a.ref[0], a.ref[1]);
    if (r < 0) return false;
    if (a.ref[2] < 0 || size_t(a.ref[2]) >= areas[size_t(r)].size()) return false;   // 0x4fadb1
    return poly_centre(areas[size_t(r)][size_t(a.ref[2])].object, a.ref[3], model, out);
}

void torpedo_guide_step(GuidedTorpedo& t, const Vec3& w, double dt) {
    auto len = [](const Vec3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
    Vec3 d = t.vel;   // +0x88
    if (const double l = len(d); l > 0) for (auto& c : d) c /= l; else d = t.dir;
    Vec3 axis{d[1] * w[2] - w[1] * d[2], d[2] * w[0] - d[0] * w[2], d[0] * w[1] - w[0] * d[1]};   // 0x473650: d × w
    if (const double l = len(axis); l > 0) for (auto& c : axis) c /= l;                      // 0x478280 (length 0: unchanged)
    const double c = d[0] * w[0] + d[1] * w[1] + d[2] * w[2];
    double ang = c > 1.0 ? 0.0 : c < -1.0 ? 3.141592653589793 : std::acos(c);                  // 0x47ab50
    if (t.av < ang) ang = t.av;                                                                // 0x487bd6
    const double last = len(t.rot), step = t.aa * dt;                                          // 0x487c3f, 0x487c4a
    if (ang >= last) { if (last + step < ang) ang = last + step; }
    else if (last - step > ang) ang = last - step;
    t.rot = {axis[0] * ang, axis[1] * ang, axis[2] * ang};                                     // 0x471560 → +0x4c
    t.dir = mat_vec(rotation_from_vector(t.rot), t.dir);                                       // 0x47a1e0 (axis normalised · angle)
    double s = t.speed + t.acc * dt;                                                           // 0x487e6e
    if (t.vmax < s) s = t.vmax;
    t.speed = s;
    t.vel = {t.dir[0] * s, t.dir[1] * s, t.dir[2] * s};                                         // +0x40
    for (int k = 0; k < 3; ++k) t.pos[size_t(k)] += t.vel[size_t(k)] * dt;                     // 0x4714e0 → +0x34
}

} // namespace sfa::game
