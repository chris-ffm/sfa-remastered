// Close range map of the map widget (0x538630, callback 0x53c4c0, mask 0x7ff0), shared by helm and science.
// Grid 0x53b140, objects in the ship frame of the observer (0x57af30), symbols from GFX/ICONS, plumb line (bit 0x800), label
// of the chosen object, click 0x53c850 with pixel test 0x53c440.
#include "engine/engine.hpp"
#include "render/scene.hpp"
#include "game/orbit.hpp"
#include "game/warp_plan.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace sfa::engine {

namespace {
struct Item { int idx; double depth; int x0, y0, w, h; const formats::Rgba* icon; int body = -1; };   // body: record of the system view
// integer screen position as 0x58a160 (16.16 truncated); epsilon as in draw_nav_galaxy
int snap(double v) { return int(std::floor(v + 1e-6)); }
// source column/line of the reduction: step (32 << 16) / target size (0x57f26e–0x57f298), source = (i · step) >> 16 (painter 0x57f680)
int src_of(int i, int dst) { return int((int64_t(i) * ((32 << 16) / dst)) >> 16); }
}  // namespace

// object (ship) relative to the observer in the frame of the observer: Mᵀ · (position − position of the observer) (0x57af30)
static std::array<double, 3> to_local(const game::FlightState& v, const game::FlightState& o) {
    const double d[3] = {o.pos[0] - v.pos[0], o.pos[1] - v.pos[1], o.pos[2] - v.pos[2]};
    std::array<double, 3> l{};
    for (size_t i = 0; i < 3; ++i) l[i] = v.rot[i] * d[0] + v.rot[3 + i] * d[1] + v.rot[6 + i] * d[2];
    return l;
}

void Engine::local_map_reset(LocalMap& m) const {
    m.view = MapView(m.view.x(), m.view.y(), m.view.w(), m.view.h());
    m.view.set_size(m.size);
    m.step = 2;
    m.pad = -1;
    m.zoom = 0.05;
    m.drag = m.picking = false;   // 0x5389da, 0x538a26
}

// 0x539640 as in navigation: a press in the field remembers place and time and starts turning (local_map_hold), a press outside ends the
// choice mode 0x607124 (0x539993). Release in the field within less than 0x7d ms: in choice mode callback with 2 (choice), otherwise choice mode on (0x539a5b–0x539a78)
bool Engine::local_map_mouse(LocalMap& m, int x, int y, bool down) const {
    const bool in = x >= m.view.x() && y >= m.view.y() && x < m.view.x() + m.view.w() && y < m.view.y() + m.view.h();
    if (down) {
        if (in) { m.drag = true; m.drag_x = x; m.drag_y = y; m.press_ms = now_; }
        else m.picking = false;
        return false;
    }
    const bool click = m.drag && in && now_ - m.press_ms < 0x7d;
    m.drag = false;
    if (click && m.picking) return true;
    if (click) m.picking = true;
    return false;
}

void Engine::local_map_set_size(LocalMap& m, double size) const {
    m.size = size;
    m.view.set_size(size);
}

// callback 0x53dca0: Up (0,−s), Down (0,+s), Left (−s,0), Right (+s,0) through 0x539130, after that s += 5 up to 100;
// ZoomIn/ZoomOut 0x5390f0(±z), after that z += 0.05 (0x5a8168) up to 0.5. Release: turn pads turn rate 0 and s = 2, zoom pads z = 0.05
void Engine::local_map_pad(LocalMap& m, int pad, bool down) const {
    if (!down) {
        if (m.pad >= 4) m.zoom = 0.05;
        else { m.view.set_spin(0, 0); m.step = 2; }
        m.pad = -1;
        return;
    }
    m.pad = pad;
    m.repeat = now_ + kWidgetRepeatMs;
    switch (pad) {
    case 0: m.view.set_spin(0, -m.step); break;
    case 1: m.view.set_spin(0, m.step); break;
    case 2: m.view.set_spin(-m.step, 0); break;
    case 3: m.view.set_spin(m.step, 0); break;
    case 4: case 5:
        m.view.zoom(pad == 4 ? m.zoom : -m.zoom);
        m.zoom = std::min(m.zoom + 0.05, 0.5);
        return;
    default: return;
    }
    m.step = std::min(m.step + 5, 100);
}

// holding: after more than 250 ms the mouse layer sets bit 1 again (0x5539b6–0x5539ff), the button tick calls event 0 again (0x55a64a)
void Engine::local_map_hold(LocalMap& m) const {
    if (m.pad >= 0 && now_ >= m.repeat) local_map_pad(m, m.pad, true);
    if (m.drag && (mx_ != m.drag_x || my_ != m.drag_y)) {   // 0x539cab–0x539d1b: mouse travel turns (0x538bb0)
        m.view.rotate(mx_ - m.drag_x, my_ - m.drag_y);
        m.drag_x = mx_; m.drag_y = my_;
    }
}

// 0x502ad0: identified → name; without sensors SDB 69, sensors off SDB 70, level ≤ 8 → class, otherwise SDB 71
std::string Engine::ship_label(const ShipInst& viewer, const ShipInst& t) const {
    auto& sdb = const_cast<Engine*>(this)->strings("sfa_");
    if (t.identified) return t.name;
    const int level = &t == &viewer ? 0 : sci_level(viewer, t);
    return level == 11 ? sdb.get(69) : level == 10 ? sdb.get(70) : level <= 8 ? t.def.klass : sdb.get(71);
}

static std::vector<Item> local_items(const ShipList& ships, const MapView& mv, double size, int viewer,
                                     const std::function<const formats::Rgba*(const std::string&)>& icon) {
    std::vector<Item> out;
    const ShipInst& me = ships[size_t(viewer)];
    for (size_t i = 0; i < ships.size(); ++i) {
        const ShipInst& s = ships[i];
        if (s.deleted || s.system != me.system || s.camera || s.hidden || !s.combat.alive) continue;
        const formats::Rgba* ic = icon(s.def.id);
        if (!ic || ic->width <= 0) continue;   // a substitute def%04d.gfx does not exist in the data
        const auto l = to_local(me.flight, s.flight);
        double sx, sy, z;
        if (!mv.project(l[0], l[1], l[2], sx, sy, &z)) continue;
        // size 96 · size / depth · distance / initial distance (0x53babf: 0x607020 / 0x60712c), width rounded down, height rounded up
        const double k = 96.0 * size / z * (mv.base_distance() > 0 ? mv.distance() / mv.base_distance() : 1.0);
        const int w = int(std::floor(k)), h = int(std::ceil(k));
        if (w <= 0 || h <= 0) continue;
        out.push_back({int(i), z, snap(sx) - w / 2, snap(sy) - h / 2, w, h, ic});
    }
    return out;
}

// system view 0x539390 (mask bit 4): own ship (kind 0x20, world position ship+0xfc → +0xbc) and per record except moons
// (+0x30 = 3; PLAN 1, SUN 4, BELT 6 from 0x535e80–0x53642a) a body. Symbol 0x535b50: texture +0x2c & 0xff < 8 → "%02dsun000" with n + 1,
// otherwise "%02dplt000" with n − 7 (GFX/ICONS). Size as local_items (0x53bab2, size = distance from system_map_size).
static std::vector<Item> system_items(const ShipList& ships, const data::StarSystem* sys, const MapView& mv, double size, int viewer, bool own_ship,
                                      double time, const std::function<const formats::Rgba*(const std::string&)>& icon) {
    std::vector<Item> out;
    // base size 32 · factor of the symbol: ships 3.0 (0x51570b), bodies 1.0 (0x535bfd), loader 0x416830 (picture evidence: sun 9 instead of 27 pixels)
    auto add = [&](const double* p, int idx, int body, const formats::Rgba* ic) {
        if (!ic || ic->width <= 0) return;
        double sx, sy, z;
        if (!mv.project(p[0], p[1], p[2], sx, sy, &z)) return;
        const double k = (body >= 0 ? 32.0 : 96.0) * size / z * (mv.base_distance() > 0 ? mv.distance() / mv.base_distance() : 1.0);
        const int w = int(std::floor(k)), h = int(std::ceil(k));
        if (w <= 0 || h <= 0) return;
        out.push_back({idx, z, snap(sx) - w / 2, snap(sy) - h / 2, w, h, ic, body});
    };
    const ShipInst& me = ships[size_t(viewer)];
    if (own_ship) add(me.flight.pos.data(), viewer, -1, icon(me.def.id + "0000"));   // only if ship+0x27c/0x288/0x294 = map cell (0x539405)
    if (!sys) return out;
    // node id (Item[0], 0x53bbe0) = record position after the reordering of the reader 0x535c30 (suns, then planets)
    const std::vector<int> order = game::body_record_order(sys->bodies);
    std::vector<int> record(order.size(), -1);
    for (size_t r = 0; r < order.size(); ++r) record[size_t(order[r])] = int(r);
    for (size_t i = 0; i < sys->bodies.size(); ++i) {
        const data::Body& b = sys->bodies[i];
        if (b.kind == data::BodyKind::Moon) continue;
        const int t = b.texture();
        char name[16];
        std::snprintf(name, sizeof name, "%02d%s000", t < 8 ? t + 1 : t - 7, t < 8 ? "sun" : "plt");
        const auto f = game::map_body_position(sys->bodies, i, time);
        const double p[3] = {f[0], f[1], f[2]};
        add(p, -1, record[i], icon(name));   // GFX/ICONS/NNsun000.PCX or NNplt000.PCX
    }
    return out;
}

void Engine::draw_local_map(formats::Rgba& img, const LocalMap& m, int viewer, int selected, const data::StarSystem* sys) const {
    const MapView& mv = m.view;
    const int vx = mv.x(), vy = mv.y(), vw = mv.w(), vh = mv.h();
    fill_rect(img, vx, vy, vw, vh, hud_rgb(0, 0, 0));   // clear colour table 0 at RGB555 0 (DAT_0062b6d0, 0x578cf0)
    if (viewer < 0 || size_t(viewer) >= ships_.size()) return;
    auto put = [&](int x, int y, formats::Rgb c) {
        if (x < vx || y < vy || x >= vx + vw || y >= vy + vh) return;
        uint8_t* p = &img.data[(size_t(y) * size_t(img.width) + size_t(x)) * 4];
        p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
    };
    // lines 0x587e90: ends into the camera frame (float, 0x57aed0), cone and picture clipping, projection 16.16 (render::map_line), then
    // 0x58a160 from the smaller y. Cone of the map camera (0x582a10): slope tan 30° over the larger side; near/far from 0x539640:
    // near = 1 if size · √3 < distance, otherwise distance − size · √3; far = distance + size · √3 (0x5396db–0x539730)
    game::DustView cone;
    {
        const float t = 0.577350259f;   // 0x3f13cd3a
        cone.slope_x = vw >= vh ? t : float(double(t) * vw / vh);
        cone.slope_y = vw >= vh ? float(double(t) * vh / vw) : t;
        cone.focal = float(mv.focal());
        const float s3 = float(m.size) * 1.73205078f, d = float(mv.distance());
        cone.near = s3 < d ? 1.0f : d - s3;
        cone.line_far = d + s3;
    }
    const auto& cm = mv.matrix();
    const auto& cp = mv.position();
    // alternative rendering with TextRun::kWire: lines as edges instead of pixels
    const bool wire = external_images_.count(TextRun::kWire) && external_chars_.any() && img.height == 480 && text_[img.width != 640].width == img.width;
    auto edges = wire ? std::make_shared<std::vector<render::OutlineEdge>>() : nullptr;
    auto line = [&](const double* a, const double* b, formats::Rgb c) {
        auto to_cam = [&](const double* p) {
            const float d[3] = {float(p[0] - cp[0]), float(p[1] - cp[1]), float(p[2] - cp[2])};
            std::array<float, 3> r{};
            for (size_t k = 0; k < 3; ++k) r[k] = float(double(d[0]) * cm[k] + double(d[1]) * cm[3 + k] + double(d[2]) * cm[6 + k]);
            return r;
        };
        render::LineVertex la, lb;
        if (!render::map_line(cone, vw, vh, to_cam(a), to_cam(b), la, lb)) return;
        if (wire) {   // 16.16, pixel n = [n, n + 1)
            const auto f = [](int v) { return float(v / 65536.0); };
            edges->push_back({f(la.x), f(la.y), f(lb.x), f(lb.y), 0, {c.r, c.g, c.b}, {c.r, c.g, c.b}});
            return;
        }
        render::map_line_pixels(la, lb, [&](int x, int y) { put(vx + x, vy + y, c); });
    };
    // report the collected lines as one edge picture; what is drawn afterwards (symbols) covers them
    auto flush = [&] {
        if (!edges || edges->empty()) return;
        if (note_image(img, TextRun::kWire, nullptr, vx, vy, vw, vh, {vx, vy, vw, vh})) text_[img.width != 640].runs.back().edges = std::move(edges);
        edges = std::make_shared<std::vector<render::OutlineEdge>>();
    };
    // grid 0x53b140: half edge = size, 17 lines per direction at a distance of size · 0.125, colour (0, 8, 0).
    // wall per axis: x/y with camera ≥ −size on −size, otherwise +size; z with camera ≤ size on +size, otherwise −size
    const formats::Rgb grid = hud_rgb(0, 8, 0);
    const auto& cam = mv.position();
    const double a = m.size;
    for (int ax = 0; ax < 3; ++ax) {
        const double wall = ax < 2 ? (cam[size_t(ax)] >= -a ? -a : a) : (cam[2] <= a ? a : -a);
        const int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
        for (int i = 0; i <= 16; ++i) {
            const double v = -a + i * a * 0.125;
            double p[3], q[3];
            p[ax] = q[ax] = wall; p[a1] = q[a1] = v; p[a2] = -a; q[a2] = a;
            line(p, q, grid);
            p[a2] = q[a2] = v; p[a1] = -a; q[a1] = a;
            line(p, q, grid);
        }
    }
    const ShipInst& me = ships_[size_t(viewer)];
    // system view without system data: no body nodes (0x5371f0 then returns 0 records)
    if (!m.system) sys = nullptr;
    const double time = double(game::stardate(now_));   // 0x5312e0
    auto icon = [&](const std::string& n) { return gfx_remapped("icons/" + n, true, true); };   // 0x406810: index 0 transparent
    std::vector<Item> items = m.system ? system_items(ships_, sys, mv, m.size, viewer, m.own_ship, time, icon)
                                  : local_items(ships_, mv, m.size, viewer, [&](const std::string& id) { return icon(id + "0000"); });
    // depth buffer of the original between the objects: here from back to front (derived)
    std::sort(items.begin(), items.end(), [](const Item& p, const Item& q) { return p.depth > q.depth; });
    if (sys) {
        // orbit lines 0x53bdf0 per body with an orbit, colour byte 0x62b6e9 = (0, 0, 25): position at time 0, then steps T · [0x5a8148]
        // (1/30, sum as float) while t < T, finally back to the start. The symbols lie above (original: depth test, derived)
        for (size_t i = 0; i < sys->bodies.size(); ++i) {
            const data::Body& b = sys->bodies[i];
            if (b.kind == data::BodyKind::Moon || (b.semi_major == 0 && b.semi_minor == 0)) continue;
            std::array<float, 3> c{0, 0, 0};
            if (b.parent >= 0 && size_t(b.parent) < sys->bodies.size()) c = sys->bodies[size_t(b.parent)].pos;
            auto at = [&](double t) {
                const auto f = game::orbit_position(c, b.semi_major, b.semi_minor, b.angle_a, b.angle_b, b.focal_distance, b.period_ms, t);
                return std::array<double, 3>{f[0], f[1], f[2]};
            };
            const float step = b.period_ms * (1.0f / 30.0f);
            if (!(step < b.period_ms)) continue;   // T ≤ 0: loop empty, the closing piece would only be a point (0x53bf10)
            const auto first = at(0.0);
            auto prev = first;
            float t = step;
            for (bool more = true; more;) {
                const auto p = at(double(t));
                line(prev.data(), p.data(), hud_rgb(0, 0, 25));
                prev = p;
                const double nt = double(t) + double(step);   // 0x53bf73: comparison before rounding
                more = nt < double(b.period_ms);
                t = float(nt);
            }
            line(prev.data(), first.data(), hud_rgb(0, 0, 25));
        }
    }
    if (m.system && m.course) {
        // course line 0x539dc0 (navigation): A + position of the course body (node +0x28, set every frame from 0x57f550 0x53baad), then
        // 0x53a060 against ±size; drawn if A ≠ B, with 0x587e90 in colour byte 0x62bab0 = (0, 31, 0)
        std::array<float, 3> A = m.course_a, B = m.course_b;
        if (m.course_body >= 0) {
            const std::vector<int> order = sys ? game::body_record_order(sys->bodies) : std::vector<int>{};
            const size_t r = size_t(m.course_body);
            if (r < order.size() && sys->bodies[size_t(order[r])].kind != data::BodyKind::Moon) {
                const auto f = game::map_body_position(sys->bodies, size_t(order[r]), time);
                for (size_t k = 0; k < 3; ++k) A[k] = float(double(A[k]) + double(f[k]));
            } else const_cast<Engine*>(this)->log_line("course line: no node for record " + std::to_string(m.course_body));   // 0x5d0708 (moon or missing: pointer 0)
        }
        if (nav_clip_segment(A, B, float(m.size)) && A != B) {
            const double pa[3] = {A[0], A[1], A[2]}, pb[3] = {B[0], B[1], B[2]};
            line(pa, pb, hud_rgb(0, 31, 0));
        }
    }
    flush();
    const formats::Rgb drop = hud_rgb(15, 0, 0);
    for (const Item& it : items) {
        // plumb line (bit 0x800) to the floor (y = −size); the symbol covers it (original: depth test, derived).
        // SYST. clears bit 0x800 (0x6033e8 & ~0x808/~0x810), the system view has none.
        if (!m.system) {
            const auto l = to_local(me.flight, ships_[size_t(it.idx)].flight);
            const double foot[3] = {l[0], -a, l[2]};
            line(l.data(), foot, drop);
            flush();
        }
        if (it.idx >= 0 && !ships_[size_t(it.idx)].model.polys.empty() && note_image(img, TextRun::kShip, nullptr, it.x0, it.y0, it.w, it.h, {vx, vy, vw, vh}, hud_rgb(0, 31, 0))) {
            const auto plan = std::make_shared<TextRun::Plan>();
            plan->ship = &ships_[size_t(it.idx)];
            text_[img.width != 640].runs.back().plan = plan;
            continue;
        }
        for (int j = 0; j < it.h; ++j)
            for (int i = 0; i < it.w; ++i) {
                const int sx = src_of(i, it.w), sy = src_of(j, it.h);
                if (sx >= it.icon->width || sy >= it.icon->height) continue;
                const uint8_t* s = &it.icon->data[(size_t(sy) * size_t(it.icon->width) + size_t(sx)) * 4];
                if (s[3]) put(it.x0 + i, it.y0 + j, {s[0], s[1], s[2]});
            }
    }
    // label only on the chosen object: font 8, colour (0, 25, 0); left/above in the left/upper half, otherwise right/below
    // system view 0x53bbe0: body (kind 0x40000) if Item[0] = [0x607004], name = record +0x4; ship (kind 0x20) if it is chosen
    for (const Item& it : items) {
        if (it.body >= 0 ? it.body != m.body : it.idx != selected) continue;
        std::string t;
        if (it.body >= 0) {
            const std::vector<int> order = game::body_record_order(sys->bodies);
            t = sys->bodies[size_t(order[size_t(it.body)])].name;
        } else t = ship_label(me, ships_[size_t(it.idx)]);
        const int tw = text_width(8, t), th = font_height(8);
        const int x0 = it.x0 - vx, y0 = it.y0 - vy;
        int x = x0 < vw / 2 ? std::max(0, x0 - tw) : x0 + it.w;
        int y = y0 < vh / 2 ? std::max(0, y0 - th) : y0 + it.h;
        if (x + tw > vw) x = vw - tw;
        if (y + th > vh) y = vh - th;
        draw_text(img, 8, vx + x, vy + y, t, hud_rgb(0, 25, 0));
    }
}

// 0x53c850 / 0x53c440: the nearest object (smallest depth) in whose rectangle the pixel of the symbol is not 0; −1 none.
// system view 0x53c300: the same over the body nodes only (kind 0x80 in the draw tree), returns the record index (node[+0xc])
int Engine::pick_local_map(const LocalMap& m, int viewer, int x, int y, const data::StarSystem* sys) const {
    if (viewer < 0 || size_t(viewer) >= ships_.size()) return -1;
    auto icon = [&](const std::string& n) { return gfx_remapped("icons/" + n, true, true); };
    const std::vector<Item> items = m.system ? system_items(ships_, sys, m.view, m.size, viewer, false, double(game::stardate(now_)), icon)
                                             : local_items(ships_, m.view, m.size, viewer, [&](const std::string& id) { return icon(id + "0000"); });
    int best = -1;
    double bz = 0;
    for (const Item& it : items) {
        if (x < it.x0 || y < it.y0 || x >= it.x0 + it.w || y >= it.y0 + it.h) continue;
        const int sx = src_of(x - it.x0, it.w), sy = src_of(y - it.y0, it.h);
        if (sx >= it.icon->width || sy >= it.icon->height) continue;
        if (!it.icon->data[(size_t(sy) * size_t(it.icon->width) + size_t(sx)) * 4 + 3]) continue;
        if (best < 0 || it.depth < bz) { best = m.system ? it.body : it.idx; bz = it.depth; }
    }
    return best;
}

}  // namespace sfa::engine
