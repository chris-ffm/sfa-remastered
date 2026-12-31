#include "game/shipmodel.hpp"

#include "game/damage.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::game {

namespace {
using V = std::array<float, 3>;
V rot(V p, const std::array<float, 3>& hpb) {
    const float d = 3.14159265f / 180;
    const float h = hpb[0] * d, pi = hpb[1] * d, b = hpb[2] * d;
    // LightWave: bank about Z, then pitch about X, then heading about Y
    V q = {p[0] * std::cos(b) - p[1] * std::sin(b), p[0] * std::sin(b) + p[1] * std::cos(b), p[2]};
    q = {q[0], q[1] * std::cos(pi) - q[2] * std::sin(pi), q[1] * std::sin(pi) + q[2] * std::cos(pi)};
    q = {q[0] * std::cos(h) + q[2] * std::sin(h), q[1], -q[0] * std::sin(h) + q[2] * std::cos(h)};
    return q;
}
// Apply the orientation of a scene object with all parent objects (0x57c3b0): per level p − pivot +0x38, matrix +0x68, + position +0xbc
V place_pose(V p, size_t idx, const formats::Lws& lws, int frame) {
    const formats::LwsObject* n = idx < lws.objects.size() ? &lws.objects[idx] : nullptr;
    for (size_t depth = 0; n && depth <= lws.objects.size(); ++depth) {
        const bool has_key = frame >= 0 && size_t(frame) < n->frames.size();
        const auto& pos = has_key ? n->frames[size_t(frame)].pos : n->pos;
        const auto& hpb = has_key ? n->frames[size_t(frame)].hpb : n->hpb;
        V q = {(p[0] - n->pivot[0]) * n->scale[0], (p[1] - n->pivot[1]) * n->scale[1], (p[2] - n->pivot[2]) * n->scale[2]};
        q = rot(q, hpb);
        for (int k = 0; k < 3; ++k) p[size_t(k)] = q[size_t(k)] + pos[size_t(k)];
        n = n->parent > 0 && size_t(n->parent) <= lws.objects.size() ? &lws.objects[size_t(n->parent) - 1] : nullptr;
    }
    return p;
}
std::array<float, 12> compute_part_xform(size_t idx, const formats::Lws& lws, int frame) {
    const V t = place_pose({0, 0, 0}, idx, lws, frame);
    std::array<float, 12> x{};
    for (size_t c = 0; c < 3; ++c) {
        V e{0, 0, 0};
        e[c] = 1;
        const V q = place_pose(e, idx, lws, frame);
        for (size_t r = 0; r < 3; ++r) x[r * 3 + c] = q[r] - t[r];
    }
    for (size_t r = 0; r < 3; ++r) x[9 + r] = t[r];
    return x;
}
// attach a part LWO to the assembled model (points already in ship space)
void append_part(formats::Lwo& out, const formats::Lwo& m, size_t idx, const formats::Lws& lws, float scale) {
    const size_t pbase = out.points.size(), sbase = out.surface_names.size();
    for (auto p : m.points) {
        V q = place_pose(p, idx, lws, -1);
        if (scale != 0.f) for (auto& c : q) c *= scale;
        out.points.push_back(q);
    }
    out.uv_points.insert(out.uv_points.end(), m.points.begin(), m.points.end());   // u/v from the file points (loader 0x590660)
    out.surface_names.insert(out.surface_names.end(), m.surface_names.begin(), m.surface_names.end());
    out.surfaces.insert(out.surfaces.end(), m.surfaces.begin(), m.surfaces.end());
    for (auto pl : m.polys) {
        for (auto& v : pl.verts) v = uint16_t(v + pbase);
        if (pl.surface >= 0) pl.surface += int(sbase);
        out.polys.push_back(std::move(pl));
    }
}
std::string upper(std::string t) {
    for (auto& c : t) c = char(std::toupper(static_cast<unsigned char>(c)));
    return t;
}
}

formats::Lwo build_ship_model(const data::ShipDef& def, const FileReader& read, const std::string& lod) {
    const std::string scene = def.animations.count("default") ? def.animations.at("default") : def.id + "_def";
    return build_scene_model("ships/" + def.id, scene, read, lod);
}

formats::Lwo build_scene_model(const std::string& dir, const std::string& scene, const FileReader& read, const std::string& lod) {
    std::string lodu = lod;
    for (auto& c : lodu) c = char(std::toupper(static_cast<unsigned char>(c)));
    auto sb = read(dir + "/" + lodu + "/" + scene + ".lws");
    if (sb.empty() && lodu != "HIGH") sb = read(dir + "/HIGH/" + scene + ".lws");
    // objects without a detail folder (OBJECTS/CRNA: CRNA_DEF.LWS and OBJ/CORONA.LWO directly in the folder): scene and parts from the folder itself
    // (derived from the data; the original does not report "couldn't find sun corona" 0x5d027c, so it finds the file)
    std::string flat;
    if (sb.empty()) { sb = read(dir + "/" + scene + ".lws"); flat = dir + "/obj/"; }
    formats::Lwo out;
    if (sb.empty()) return out;
    formats::Lws lws = formats::parse_lws(std::string(sb.begin(), sb.end()));
    for (size_t i = 0; i < lws.objects.size(); ++i) {
        const auto& o = lws.objects[i];
        auto mb = read(flat.empty() ? dir + "/" + lodu + "/obj/" + o.file() : flat + o.file());
        if (mb.empty() && flat.empty()) mb = read(dir + "/HIGH/obj/" + o.file());
        out.part_poly_base.push_back(out.polys.size());   // even for a missing file: the object numbers of the .dmg stay valid
        out.part_point_base.push_back(out.points.size());
        out.part_parent.push_back(o.parent > 0 && size_t(o.parent) <= lws.objects.size() ? o.parent - 1 : -1);
        out.part_source.push_back(int(i));
        out.part_xform.push_back(compute_part_xform(i, lws, -1));
        if (mb.empty()) continue;
        append_part(out, formats::read_lwo(mb), i, lws, 0.f);
    }
    out.part_point_base.push_back(out.points.size());
    return out;
}

namespace {
// scene `Animation:default:` of the ship (like build_ship_model); empty = not found
formats::Lws ship_scene(const data::ShipDef& def, const FileReader& read, const std::string& lodu) {
    const std::string scene = def.animations.count("default") ? def.animations.at("default") : def.id + "_def";
    const std::string dir = "ships/" + def.id;
    auto sb = read(dir + "/" + lodu + "/" + scene + ".lws");
    if (sb.empty() && lodu != "HIGH") sb = read(dir + "/HIGH/" + scene + ".lws");
    return sb.empty() ? formats::Lws{} : formats::parse_lws(std::string(sb.begin(), sb.end()));
}
}

std::optional<std::array<uint32_t, 2>> piece_particle_points(const formats::Lwo& model, size_t surf_base, size_t poly_base) {
    int found = 0;
    std::array<uint32_t, 2> idx{};
    for (size_t s = surf_base; s < model.surface_names.size() && found < 2; ++s) {   // 0x52a6ee: at most two hits
        const std::string& n = model.surface_names[s];
        const bool is_start = n.compare(0, 13, "ParticleStart") == 0, is_dir = !is_start && n.compare(0, 11, "ParticleDir") == 0;
        if (!is_start && !is_dir) continue;
        ++found;   // 0x52a765
        // 0x52a70f/0x52a749: [surface+0x9c] first polygon, its first corner (in the data almost every particle surface has exactly one polygon)
        for (size_t p = poly_base; p < model.polys.size(); ++p)
            if (model.polys[p].surface == int(s) && !model.polys[p].verts.empty()) { idx[is_start ? 0 : 1] = model.polys[p].verts[0]; break; }
    }
    return found == 2 ? std::optional(idx) : std::nullopt;   // 0x52a783
}

bool append_piece_model(formats::Lwo& model, const data::ShipDef& def, int obj, const FileReader& read, const std::string& lod) {
    const std::string dir = "ships/" + def.id, lodu = upper(lod);
    const formats::Lws lws = ship_scene(def, read, lodu);
    if (obj < 0 || size_t(obj) >= lws.objects.size()) return false;
    const auto& o = lws.objects[size_t(obj)];
    // 0x529b48: %s/%s/%s/%s/%s (0x5cf29c) = ships, ship+0x60, level of detail, "pieces1" (0x5c9190), object file (0x526a90)
    const auto mb = read(dir + "/" + lodu + "/PIECES1/" + o.file());
    if (mb.empty()) return false;   // 0x57c8c0 without a file → empty object 0x57baa0 (0x4664a3)
    // 0x4664ae: Scale of the .SHP (+0x3a8, 0x529b94), only if ≠ 0 and ≠ 1 (0x57ce10)
    const float sc = float(def.scale);
    model.part_poly_base.push_back(model.polys.size());
    model.part_parent.push_back(obj < int(model.part_parent.size()) ? model.part_parent[size_t(obj)] : -1);   // 0x529bd2: parent obj+0xc
    model.part_source.push_back(obj);
    append_part(model, formats::read_lwo(mb), size_t(obj), lws, sc != 1.f ? sc : 0.f);
    return true;
}

RayHit ray_hit_model(const formats::Lwo& m, const std::array<double, 3>& from, const std::array<double, 3>& to) {
    using D = std::array<double, 3>;
    auto sub = [](const D& a, const D& b) { return D{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    auto cross = [](const D& a, const D& b) { return D{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    auto dot = [](const D& a, const D& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    auto pt = [&](uint16_t i) { const auto& p = m.points[i]; return D{p[0], p[1], p[2]}; };
    const D dir = sub(to, from);
    RayHit best;
    for (size_t pi = 0; pi < m.polys.size(); ++pi) {
        const auto& v = m.polys[pi].verts;
        if (v.size() < 3) continue;
        const D a = pt(v[0]);
        for (size_t k = 1; k + 1 < v.size(); ++k) {
            const D e1 = sub(pt(v[k]), a), e2 = sub(pt(v[k + 1]), a);
            const D p = cross(dir, e2);
            const double det = dot(e1, p);
            if (std::fabs(det) < 1e-12) continue;
            const double inv = 1.0 / det;
            const D s = sub(from, a);
            const double u = dot(s, p) * inv;
            if (u < 0 || u > 1) continue;
            const D q = cross(s, e1);
            const double w = dot(dir, q) * inv;
            if (w < 0 || u + w > 1) continue;
            const double t = dot(e2, q) * inv;
            if (t < 0 || t > 1) continue;
            if (best.poly < 0 || t < best.t) { best.poly = int(pi); best.t = t; }
        }
    }
    return best;
}

namespace {
// 0x57e2a0: quadrant of the corner (x, y) relative to the point (px, py)
unsigned quadrant(float x, float y, float px, float py) {
    if (x <= px) return y <= py ? 2u : 1u;
    return py < y ? 0u : 3u;
}
// 0x57e2a0: contribution of an edge (predecessor a, corner b)
int winding_step(unsigned qa, unsigned qb, float ax, float ay, float bx, float by, float px, float py) {
    int d = int(qb) - int(qa);
    if (d == 3) d = -1;
    else if (d == -3) d = 1;
    else if (d == 2 || d == -2) {
        if (px < bx - (by - py) * ((ax - bx) / (ay - by))) d = -d;
    }
    return d;
}
bool point_in_poly(const formats::Lwo& m, const formats::LwoPoly& pl, int u, int v, float px, float py) {
    const size_t n = pl.verts.size();
    if (n < 3) return false;
    auto P = [&](size_t i) { return m.points[pl.verts[i]]; };
    const float x0 = P(0)[size_t(u)], y0 = P(0)[size_t(v)];
    float ax = x0, ay = y0;
    unsigned qa = quadrant(ax, ay, px, py);
    int sum = 0;
    for (size_t i = 1; i < n; ++i) {
        const float bx = P(i)[size_t(u)], by = P(i)[size_t(v)];
        const unsigned qb = quadrant(bx, by, px, py);
        sum += winding_step(qa, qb, ax, ay, bx, by, px, py);
        qa = qb; ax = bx; ay = by;
    }
    sum += winding_step(qa, quadrant(x0, y0, px, py), ax, ay, x0, y0, px, py);   // closing edge to the first corner
    return sum == 4 || sum == -4;
}
}

RayHit ray_hit_polys(const formats::Lwo& m, const std::array<float, 3>& o, const std::array<float, 3>& d) {
    static const int kAxes[3][2] = {{1, 2}, {0, 2}, {0, 1}};   // 0x5d3f9c
    float best = 1e8f;                                          // 0x4cbebc20
    RayHit hit;
    for (size_t i = 0; i < m.polys.size(); ++i) {
        const auto& pl = m.polys[i];
        if (pl.verts.empty()) continue;
        const auto n = poly_normal(m, i);
        const auto& v0 = m.points[pl.verts[0]];
        // x87: sums in extended precision, stored as float
        const float e = float(-(double(v0[1]) * n[1] + double(v0[2]) * n[2] + double(v0[0]) * n[0]));   // 0x57bd49…0x57bd70
        const float den = float(double(d[1]) * n[1] + double(d[2]) * n[2] + double(d[0]) * n[0]);
        if (den < 1.52587890625e-05f && double(den) > -1.52587890625e-05) continue;   // 0x37800000, 0x5a8368
        const float t = float(-((double(o[1]) * n[1] + double(o[2]) * n[2] + double(o[0]) * n[0] + double(e)) / double(den)));
        if (!(t >= 0.f) || !(t < best)) continue;
        // component with the largest magnitude (0x57e0ce…0x57e126): y only if |x| < |y|; z only if larger
        int c = std::fabs(n[0]) < std::fabs(n[1]) ? 1 : 0;
        if (std::fabs(n[2]) > std::fabs(n[size_t(c)])) c = 2;
        const int u = kAxes[c][0], v = kAxes[c][1];
        const float px = float(double(d[size_t(u)]) * t + o[size_t(u)]), py = float(double(d[size_t(v)]) * t + o[size_t(v)]);
        if (point_in_poly(m, pl, u, v, px, py)) { hit.poly = int(i); hit.t = double(t); best = t; }
    }
    return hit;
}

int model_poly_part(const formats::Lwo& m, int poly) {
    if (poly < 0 || size_t(poly) >= m.polys.size() || m.part_poly_base.empty()) return -1;
    const auto it = std::upper_bound(m.part_poly_base.begin(), m.part_poly_base.end(), size_t(poly));
    if (it == m.part_poly_base.begin()) return -1;
    const size_t slot = size_t(it - m.part_poly_base.begin() - 1);
    return slot < m.part_source.size() ? m.part_source[slot] : int(slot);
}

int find_matching_part(const formats::Lwo& src_model, int src_part, const formats::Lwo& dst_model) {
    const size_t sn = src_model.part_parent.size(), dn = dst_model.part_parent.size();
    if (src_part < 0 || size_t(src_part) >= sn || dn == 0) return -1;
    // count child folders in the parent node (0x529f80 compares FirstChild/NextSibling in step over both trees)
    std::vector<int> path;
    int cur = src_part;
    for (size_t depth = 0; cur >= 0 && size_t(cur) < sn && depth <= sn; ++depth) {
        const int par = src_model.part_parent[size_t(cur)];
        int ord = 0;
        for (int i = 0; i < cur; ++i)
            if (src_model.part_parent[size_t(i)] == par) ++ord;
        path.push_back(ord);
        cur = par;
    }
    int dcur = -1;
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        int seen = 0, next = -1;
        for (size_t i = 0; i < dn; ++i) {
            if (dst_model.part_parent[i] != dcur) continue;
            if (seen == *it) { next = int(i); break; }
            ++seen;
        }
        if (next < 0) return -1;
        dcur = next;
    }
    return dcur;
}

void apply_lws_frame(formats::Lwo& model, const formats::Lws& lws, int frame) {
    const size_t n = std::min(lws.objects.size(), model.part_point_base.size() > 0 ? model.part_point_base.size() - 1 : size_t(0));
    if (n == 0 || model.uv_points.size() < model.points.size()) return;
    const float sc = model.point_scale != 0.f ? model.point_scale : 1.f;
    for (size_t i = 0; i < n; ++i) {
        if (i < model.part_detached.size() && model.part_detached[i]) continue;
        if (i < model.part_xform.size()) model.part_xform[i] = compute_part_xform(i, lws, frame);
        const size_t lo = model.part_point_base[i], hi = std::min(model.part_point_base[i + 1], model.points.size());
        for (size_t vi = lo; vi < hi; ++vi) {
            V q = place_pose(model.uv_points[vi], i, lws, frame);
            if (sc != 1.f) for (auto& c : q) c *= sc;
            model.points[vi] = q;
        }
    }
}

std::array<float, 3> model_ship_to_part_local(const formats::Lwo& m, int part, const std::array<float, 3>& p) {
    if (part < 0 || size_t(part) >= m.part_xform.size()) return p;
    const auto& x = m.part_xform[size_t(part)];
    const double v[3] = {double(p[0]) - double(x[9]) * m.point_scale, double(p[1]) - double(x[10]) * m.point_scale,
                         double(p[2]) - double(x[11]) * m.point_scale};
    const double c00 = double(x[4]) * x[8] - double(x[5]) * x[7], c01 = double(x[5]) * x[6] - double(x[3]) * x[8], c02 = double(x[3]) * x[7] - double(x[4]) * x[6];
    const double det = double(x[0]) * c00 + double(x[1]) * c01 + double(x[2]) * c02;
    if (std::fabs(det) <= 1e-12) return p;
    const double inv = 1.0 / det;
    const double c10 = double(x[2]) * x[7] - double(x[1]) * x[8], c11 = double(x[0]) * x[8] - double(x[2]) * x[6], c12 = double(x[1]) * x[6] - double(x[0]) * x[7];
    const double c20 = double(x[1]) * x[5] - double(x[2]) * x[4], c21 = double(x[2]) * x[3] - double(x[0]) * x[5], c22 = double(x[0]) * x[4] - double(x[1]) * x[3];
    return {float((c00 * v[0] + c10 * v[1] + c20 * v[2]) * inv), float((c01 * v[0] + c11 * v[1] + c21 * v[2]) * inv),
            float((c02 * v[0] + c12 * v[1] + c22 * v[2]) * inv)};
}

void scale_model(formats::Lwo& m, float s) {
    if (s == 0.f) return;   // 0x57ce10: an axis with factor 0 stays unchanged
    for (auto& p : m.points)
        for (auto& c : p) c *= s;
    m.point_scale *= s;
}

double model_radius(const formats::Lwo& m) {
    float r = 0.f;   // 0x57c430: start value 0, comparison "greater", stored as float
    for (const auto& p : m.points) r = std::max(r, float(std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2])));
    return double(r);
}

Box model_box(const formats::Lwo& m) {
    Box b;
    b.min = {1e6f, 1e6f, 1e6f};
    b.max = {-1e6f, -1e6f, -1e6f};
    for (const auto& p : m.points)
        for (std::size_t i = 0; i < 3; ++i) {
            if (p[i] < b.min[i]) b.min[i] = p[i];
            if (p[i] > b.max[i]) b.max[i] = p[i];
        }
    return b;
}

std::vector<formats::Lwo> debris_piece_models(const data::ShipDef& def, int obj, const FileLister& list, const FileReader& read, const std::string& lod) {
    const std::string lodu = upper(lod);
    const formats::Lws lws = ship_scene(def, read, lodu);
    std::vector<formats::Lwo> out;
    if (obj < 0 || size_t(obj) >= lws.objects.size()) return out;
    // 0x526a90 with flag 1: object file up to the dot (0x526ad5) → folder pieces2/<name> (0x5c9184)
    std::string stem = lws.objects[size_t(obj)].file();
    if (const auto dot = stem.find('.'); dot != std::string::npos) stem.resize(dot);
    const std::string dir = "ships/" + def.id + "/" + lodu + "/PIECES2/" + stem;
    for (const char ext : {'o', 'b'}) {   // 0x529d2a–0x529d39: pass 0 'o' (sbb −1 → 0xd + 0x62), pass 1 'b' (0x62)
        for (const auto& f : list(dir)) {
            if (f.size() < 4 || std::tolower(static_cast<unsigned char>(f[f.size() - 1])) != ext) continue;
            const std::string e = upper(f.substr(f.size() - 4, 3));
            if (e != ".LW") continue;
            const auto b = read(f);
            if (b.empty()) continue;
            formats::Lwo m = formats::read_lwo(b);
            if (m.polys.empty()) continue;   // 0x529de9: only with polygons (obj+0x34 ≠ 0)
            m.uv_points = m.points;
            if (def.scale != 1.0) scale_model(m, float(def.scale));   // 0x466410 with Scale of the .SHP (0x529dc7)
            out.push_back(std::move(m));
        }
    }
    return out;
}

int debris_piece_count(const data::ShipDef& def, int obj, const FileLister& list, const FileReader& read, const std::string& lod) {
    if (obj < 0 || size_t(obj) >= ship_scene(def, read, upper(lod)).objects.size()) return -1;   // obj+0x114 = −1 (0x529cb6)
    return int(debris_piece_models(def, obj, list, read, lod).size());
}

formats::Lwo piece_model(const data::ShipDef& def, int obj, const FileReader& read, const std::string& lod) {
    const std::string lodu = upper(lod);
    const formats::Lws lws = ship_scene(def, read, lodu);
    if (obj < 0 || size_t(obj) >= lws.objects.size()) return {};
    const auto mb = read("ships/" + def.id + "/" + lodu + "/PIECES1/" + lws.objects[size_t(obj)].file());
    if (mb.empty()) return {};
    formats::Lwo m = formats::read_lwo(mb);
    m.uv_points = m.points;
    if (def.scale != 1.0) scale_model(m, float(def.scale));   // 0x4664ae
    return m;
}

std::vector<PartNode> ship_part_nodes(const data::ShipDef& def, float scale, const FileReader& read, const std::string& lod) {
    const formats::Lws lws = ship_scene(def, read, upper(lod));
    const double s = scale != 0.f ? scale : 1.0;
    std::vector<PartNode> out;
    for (const auto& o : lws.objects) {
        PartNode n;
        n.rot = lws_key_matrix(o.hpb);
        for (size_t k = 0; k < 3; ++k) { n.pos[k] = double(float(s * o.pos[k])); n.pivot[k] = double(float(s * o.pivot[k])); }
        out.push_back(n);
    }
    return out;
}

std::array<double, 9> lws_key_matrix(const std::array<float, 3>& hpb) {
    const double k = 0.017453293005625408;   // 0x5a61d0
    const double h = double(hpb[0]) * k, p = double(hpb[1]) * k, b = double(hpb[2]) * k;
    using M = std::array<double, 9>;
    const M rx{1, 0, 0, 0, std::cos(p), -std::sin(p), 0, std::sin(p), std::cos(p)};
    const M ry{std::cos(h), 0, std::sin(h), 0, 1, 0, -std::sin(h), 0, std::cos(h)};
    const M rz{std::cos(b), -std::sin(b), 0, std::sin(b), std::cos(b), 0, 0, 0, 1};
    auto mul = [](const M& a, const M& c) {
        M r{};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) r[size_t(i * 3 + j)] = a[size_t(i * 3)] * c[size_t(j)] + a[size_t(i * 3 + 1)] * c[size_t(3 + j)] + a[size_t(i * 3 + 2)] * c[size_t(6 + j)];
        return r;
    };
    return mul(rz, mul(ry, rx));
}

namespace {
using Mat9 = std::array<double, 9>;
using Vec3 = std::array<double, 3>;

Mat9 mat_mul(const Mat9& a, const Mat9& b) {   // 0x478620: output = A · B
    Mat9 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[size_t(i * 3 + j)] = a[size_t(i * 3)] * b[size_t(j)] + a[size_t(i * 3 + 1)] * b[size_t(3 + j)] + a[size_t(i * 3 + 2)] * b[size_t(6 + j)];
    return r;
}
Vec3 column(const Mat9& m, int k) { return {m[size_t(k)], m[size_t(3 + k)], m[size_t(6 + k)]}; }   // 0x470be0
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double normalize(Vec3& v) {   // 0x478280: returns the length, unchanged for 0
    const double l = std::sqrt(dot(v, v));
    if (l != 0) for (double& x : v) x /= l;
    return l;
}
Mat9 axis_angle(Vec3 v) {   // 0x4788c0: axis = normalised vector, angle = |vector| (Rodrigues)
    const double a = normalize(v);
    const double cs = std::cos(a), sn = std::sin(a), t = 1 - cs;
    const double x = v[0], y = v[1], z = v[2];
    return {t * x * x + cs, t * x * y - sn * z, t * x * z + sn * y,
            t * x * y + sn * z, t * y * y + cs, t * y * z - sn * x,
            t * x * z - sn * y, t * y * z + sn * x, t * z * z + cs};
}
Mat9 align_column(const Mat9& m, Vec3 v, int idx) {   // 0x479620
    if (normalize(v) == 0) return {1, 0, 0, 0, 1, 0, 0, 0, 1};   // 0x479a80
    const Vec3 u = column(m, idx);
    Vec3 w{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};   // 0x473650
    const double l = normalize(w), uv = dot(u, v);
    if (l == 0) {
        if (uv > 0) return {1, 0, 0, 0, 1, 0, 0, 0, 1};   // 0x4799f0
        Mat9 r{-1, 0, 0, 0, -1, 0, 0, 0, -1};
        if (idx == 1) r[0] = 1; else r[4] = 1;
        return r;
    }
    const double ang = std::atan2(l, uv);
    Vec3 ax{};   // 0x478390: Mᵀ · w
    for (int j = 0; j < 3; ++j) ax[size_t(j)] = m[size_t(j)] * w[0] + m[size_t(3 + j)] * w[1] + m[size_t(6 + j)] * w[2];
    for (double& x : ax) x *= ang;   // 0x471560
    return axis_angle(ax);
}
} // namespace

Mat9 camera_turn_step(const Mat9& c, const Mat9& t, const Vec3& d, int n) {
    Vec3 dn = d;
    normalize(dn);
    const Mat9 a = align_column(c, dn, 2);
    const Mat9 nm = mat_mul(c, align_column(c, column(t, 2), 2));
    const Vec3 tc = column(t, 0);
    const double theta = std::atan2(dot(tc, column(nm, 1)), dot(tc, column(nm, 0)));
    return mat_mul(mat_mul(c, a), axis_angle({0, 0, theta / n}));
}

namespace {
using Vec3f = std::array<float, 3>;
float dotf(const Vec3f& a, const Vec3f& b) { return float(double(a[0]) * b[0] + double(a[1]) * b[1] + double(a[2]) * b[2]); }
float lengthf(const Vec3f& v) { return float(std::sqrt(double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2])); }   // 0x57add0
void normalizef(Vec3f& v) {   // 0x57ae10: unchanged for length 0
    const float l = lengthf(v);
    if (l == 0) return;
    for (float& x : v) x /= l;
}
} // namespace

bool camera_flight_begin(CameraFlight& f, const Vec3f& cam, const Vec3f& tp) {
    f.s = cam;
    normalizef(f.s);
    const float proj = dotf(f.s, tp);
    for (int k = 0; k < 3; ++k) f.p[size_t(k)] = tp[size_t(k)] - f.s[size_t(k)] * proj;
    normalizef(f.p);
    if (f.p[0] == 0 && f.p[1] == 0 && f.p[2] == 0) {   // bit test 0x7fffffff: ±0
        f.p = tp;
        normalizef(f.p);
    }
    if (double(f.p[0]) * f.s[0] + double(f.p[1]) * f.s[1] + double(f.p[2]) * f.s[2] == -1.0) {   // 0x467ae2, comparison in x87
        Vec3f ax{1, 1, 0};
        normalizef(ax);
        const double a = double(1.57079637f), cs = std::cos(a), sn = std::sin(a), t = 1 - cs;   // 0x57b600, 1.0 from 0x5a8320
        const double x = ax[0], y = ax[1], z = ax[2];
        const std::array<float, 9> m{float(t * x * x + cs), float(t * x * y - sn * z), float(t * x * z + sn * y),
                                     float(t * x * y + sn * z), float(t * y * y + cs), float(t * y * z - sn * x),
                                     float(t * x * z - sn * y), float(t * y * z + sn * x), float(t * z * z + cs)};
        for (int r = 0; r < 3; ++r)   // 0x57aed0: P = M · Ŝ
            f.p[size_t(r)] = float(double(m[size_t(r * 3)]) * f.s[0] + double(m[size_t(r * 3 + 1)]) * f.s[1] + double(m[size_t(r * 3 + 2)]) * f.s[2]);
    }
    Vec3f tn = tp;
    normalizef(tn);
    float c = dotf(f.s, tn);
    if (c > 1.0f) c = 1.0f;
    else if (c < -1.0f) c = -1.0f;
    f.angle = float(std::acos(double(c)));
    f.step = 0.10471975803375244f;
    f.steps = int(double(f.angle) * double(9.549296379089355f));   // 0x596b58 (ftol, truncate)
    f.t = 0;
    f.dist = lengthf(cam);
    f.inc = float((double(lengthf(tp)) - f.dist) / (double(f.angle) / f.step));
    return !(double(f.angle) < 1e-6 && double(f.angle) > -1e-6);
}

bool camera_flight_frame(CameraFlight& f, bool tick, Vec3f& cam, std::array<float, 9>& rot, const Mat9& target, const Vec3f& look) {
    if (double(f.t) + f.step > double(f.angle)) return false;
    if (!tick) return true;
    const float cs = float(std::cos(double(f.t))), sn = float(std::sin(double(f.t)));
    for (int k = 0; k < 3; ++k) cam[size_t(k)] = f.s[size_t(k)] * cs + f.p[size_t(k)] * sn;
    f.dist = float(double(f.inc) + f.dist);
    for (float& x : cam) x *= f.dist;
    if (f.steps < 1) f.steps = 1;
    Mat9 c{};   // 0x47b310: float → double, result back to float
    for (size_t k = 0; k < 9; ++k) c[k] = rot[k];
    const Mat9 r = camera_turn_step(c, target, {double(look[0]) - cam[0], double(look[1]) - cam[1], double(look[2]) - cam[2]}, f.steps);
    for (size_t k = 0; k < 9; ++k) rot[k] = float(r[k]);
    f.t = float(double(f.t) + f.step);
    --f.steps;
    return true;
}

ViewerClip viewer_clip(const formats::Lws& l) {
    ViewerClip c;
    if (l.objects.empty()) return c;
    for (const auto& k : l.objects[0].frames) {
        c.pos.push_back(k.pos);
        c.rot.push_back(lws_key_matrix(k.hpb));
    }
    return c;
}

bool clip_step(ViewerClip& c, int dir) {
    if (dir == 0 || c.pos.empty()) return false;
    c.frame += dir;
    if (c.frame >= int(c.pos.size())) { c.frame = int(c.pos.size()) - 1; return true; }
    if (c.frame < 0) { c.frame = 0; return true; }
    return false;
}

namespace {
// apply frame 0x4404d0: visible only if object 0 of the animation is the active camera
void apply_clip(ViewerAnim& a, ViewerClip* c, std::array<double, 9>& rot) {
    if (!c || c != a.cam_clip || c->pos.empty()) return;
    rot = c->rot[size_t(c->frame)];
    a.pos = c->pos[size_t(c->frame)];
    a.own_pos = true;
}
Vec3f camera_pos(const ViewerAnim& a, const std::array<double, 9>& rot, double dist) {   // without an own position: M · (0, 0, −distance)
    if (a.own_pos) return a.pos;
    return {float(-dist * rot[2]), float(-dist * rot[5]), float(-dist * rot[8])};
}
} // namespace

bool viewer_anim_jump(ViewerAnim& a, ViewerClip* c, std::array<double, 9>& rot, double& dist) {
    if (!c || c->pos.empty()) return false;
    c->frame = int(c->pos.size()) - 1;
    a.cam_clip = c;
    apply_clip(a, c, rot);
    dist = double(lengthf(a.pos));
    a.clip = c;
    return true;
}

bool viewer_anim_rewind(ViewerAnim& a, std::array<double, 9>& rot) {
    if (!a.clip || clip_step(*a.clip, -1)) return false;
    apply_clip(a, a.clip, rot);
    return true;
}

int viewer_anim_step(ViewerAnim& a, int state, const std::vector<ViewerClip*>* list, bool tick, std::array<double, 9>& rot,
                     double& dist, int& rate_x, int& rate_y) {
    switch (state) {
    case 0:   // 0x4676fc
        if (a.sel == -1) return 0;
        rate_x = rate_y = 0;   // 0x466fa0(0, 0); the port does not read 0x602704 = 0
        if (a.clip) { a.clip->frame = 0; apply_clip(a, a.clip, rot); }
        if (!list || a.sel < 0 || size_t(a.sel) >= list->size()) { a.sel = -1; return 0; }
        a.res = a.sel;
        a.clip = (*list)[size_t(a.sel)];
        if (!a.clip) { a.sel = -1; return 0; }
        a.clip->frame = 0;
        a.cam_clip = a.clip;   // active camera = object 0
        apply_clip(a, a.clip, rot);
        dist = double(lengthf(a.pos));
        a.sel = -1;
        return 9;
    case 1:   // 0x4677fb
        if (a.sel != -1) { if (a.res >= 0) a.recolor = a.res; a.res = -1; return 2; }   // 0x468050(0x60272c, 1), 0x60272c = 0
        if (a.clip && tick) {
            if (clip_step(*a.clip, 1)) return 8;
            apply_clip(a, a.clip, rot);
        }
        return 1;
    case 2:   // without a check of 0x602724: without an animation the state stays (original)
        if (tick && a.clip) {
            if (clip_step(*a.clip, -1)) return 3;
            apply_clip(a, a.clip, rot);
        }
        return 2;
    case 3: {   // 0x4678b8
        if (a.sel == -1 || !list || a.sel < 0 || size_t(a.sel) >= list->size()) return 3;
        ViewerClip* b = (*list)[size_t(a.sel)];
        if (!b || b->pos.empty()) { a.sel = -1; return 8; }   // 0x467c71
        if (b == a.clip) {   // the free camera takes over orientation and position of the active one (0x57d110, 0x467933)
            a.pos = camera_pos(a, rot, dist);
            a.own_pos = true;
            a.cam_clip = nullptr;
            a.clip->frame = 0;
        }
        b->frame = 0;
        apply_clip(a, b, rot);
        a.target = b->rot[0];
        if (!camera_flight_begin(a.flight, camera_pos(a, rot, dist), b->pos[0])) return 0;
        return 4;
    }
    case 4: {   // 0x467c88
        Vec3f cam = camera_pos(a, rot, dist);
        std::array<float, 9> r{};
        for (size_t k = 0; k < 9; ++k) r[k] = float(rot[k]);
        if (!camera_flight_frame(a.flight, tick, cam, r, a.target, {0, 0, 0})) return 0;
        for (size_t k = 0; k < 9; ++k) rot[k] = r[k];
        a.pos = cam;
        a.own_pos = true;
        dist = a.flight.dist;   // 0x467d42
        return 4;
    }
    case 7:   // 0x467f48
        if (a.sel == -1) return 7;
        if (a.res >= 0) a.recolor = a.res;   // 0x468050(0x60272c, 1), 0x60272c = 0 (0x467f61)
        a.res = -1;
        return 2;
    case 8:   // 0x467f77: 0x468050(0x60272c, 2)
        if (a.res >= 0) a.recolor = a.res;
        return 7;
    case 9: return 1;
    default: return state;
    }
}

} // namespace sfa::game

