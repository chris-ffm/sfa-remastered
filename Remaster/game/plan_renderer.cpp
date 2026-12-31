#include "plan_renderer.hpp"
#include "console_view.hpp"

#include "engine/engine.hpp"
#include "mesh_upscale.hpp"
#include "palette23.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

namespace sfa::remaster {

namespace {
constexpr int kW = 182, kH = 110, kFine = 4;   // size of the base pictures; grid for covering and distance field per pixel
constexpr int kRow = 6;                        // height of the stripes in View::rows, of 480 grid points
constexpr size_t kMaxSections = 32;
constexpr float kFar = 40;                     // the distance field reaches this many pixels
constexpr float kGap = 6.5f, kRound = 7;       // shield band without a template: distance to the ship, rounding of reentrant corners
constexpr int kPad = 16;                        // margin of the distance field around the base picture, larger than kGap + kRound
// shield display of the tactical station (158 × 83), pixels of the display: scale, distance of the shields from the hull, rounding, space around
struct Station { float zoom, gap, round, rim; };
constexpr Station kDots{.78f, 6.5f, 4, 10}, kBand{.6f, 8, 4, 18};   // points as on the monitor of the Reliant in Star Trek II; band as in entsld.flc
constexpr float kDotStep = 8, kDotSize = 1.2f;   // distance of the points from each other, radius
constexpr std::array<float, 4> kEgg{7, 99, 5.6f, 9.5f};   // ring of the top and bottom shield in the HUD: centre, radii (place of the egg in kShieldFs)
constexpr size_t kEggDots = 8;
constexpr int kStationPad = 48, kStationFine = 2;

#define SFA_PLAN_COVER \
    "\n" \
    "uniform vec4 clip;\n" \
    "uniform float number;\n" \
    "uniform sampler2D cover;\n" \
    "bool hidden(vec2 at) {\n" \
    "    if (any(lessThan(at, clip.xy)) || any(greaterThanEqual(at, clip.xy + clip.zw))) return true;\n" \
    "    vec2 c = texelFetch(cover, clamp(ivec2(floor(at)), ivec2(0), textureSize(cover, 0) - 1), 0).rg * 255.0;\n" \
    "    return c.r + c.g * 256.0 > number - 0.5;\n" \
    "}\n"
// opacity of the shield in direction u (outline = unit circle) from the strengths left, right, top, bottom
#define SFA_SHIELD_SIDE \
    "\n" \
    "float strength(vec2 u, vec4 side) {\n" \
    "    float s = mix(mix(side.z, side.w, smoothstep(-0.05, 0.05, u.y)), mix(side.x, side.y, smoothstep(-0.05, 0.05, u.x)), smoothstep(-0.07, 0.07, abs(u.x) - abs(u.y)));\n" \
    "    return smoothstep(0.0, 0.04, s) * mix(0.2, 1.0, s);   // stays visible as long as the shield is up\n" \
    "}\n"
const char* kLineVs = R"(layout(location = 0) in vec4 ends;     // edge in pixels of the base picture
layout(location = 1) in vec2 corner;   // end 0/1, side −1/1
layout(location = 2) in vec3 style;    // section (0 = base picture), light at both ends
uniform vec4 place;
uniform vec2 origin;
uniform vec4 fit;                      // base picture → display: scale (x < 0 mirrored), shift
uniform float scale;
uniform vec3 colors[33];
out vec2 at;
flat out vec4 line;
flat out vec3 tint;
flat out vec2 light;
flat out float width;
void main() {
    line = ends * fit.xyxy + fit.zwzw + origin.xyxy;
    width = max(0.62, 1.2 / scale);   // like the grid of the stations (wire_renderer.cpp)
    vec2 d = line.zw - line.xy;
    float len = length(d);
    d = len > 1e-4 ? d / len : vec2(1.0, 0.0);
    float reach = width * 0.5 + 1.0 / scale;
    at = (corner.x < 0.5 ? line.xy - d * reach : line.zw + d * reach) + vec2(-d.y, d.x) * corner.y * reach;
    tint = colors[int(style.x + 0.5)];
    light = style.yz;
    gl_Position = console_place(at, place);
})";
const char* kLineFs = SFA_PLAN_COVER R"(
in vec2 at;
flat in vec4 line;
flat in vec3 tint;
flat in vec2 light;
flat in float width;
uniform float scale;
out vec4 color;
void main() {
    if (hidden(at)) discard;
    vec2 e = line.zw - line.xy, w = at - line.xy;
    float t = clamp(dot(w, e) / max(dot(e, e), 1e-9), 0.0, 1.0);
    float a = clamp(0.5 - (length(w - e * t) - width * 0.5) * scale, 0.0, 1.0);
    if (a <= 0.0) discard;
    color = vec4(in_room(ui23(tint * mix(light.x, light.y, t))) * a, a);
})";
const char* kShieldVs = R"(layout(location = 0) in vec2 corner;
uniform vec4 place;
uniform vec4 clip;
out vec2 at;
void main() {
    at = clip.xy + corner * clip.zw;
    gl_Position = console_place(at, place);
})";
// shield: gradient of the shield masks of the original (*_for.pcx …), cross section of the shield animation of the tactical station (entsld.flc, last frame):
// full continuous line of 3 points, outside the wider glow of the masks (219 178 162 117 85 60 20), inside 3 points from a quarter
// (measured ENT, from inside: 24 41 66 | 231 255 255 198 | 115 82 57 33 16 8). The strengths of the four sides merge softly into each other.
// top/bottom: egg bottom left, brighter towards the middle
// raising (rise < 1) after the sequence of entsld.flc: frames 1–9 a weak wave from the hull to the band, from 8 a thin line, 9–15 a second, stronger wave,
// 15–18 the full line with glow ignites
const char* kShieldFs = SFA_PLAN_COVER SFA_SHIELD_SIDE R"(
in vec2 at;
uniform sampler2D field;   // pixels of the base picture: distance to the inner edge of the band, positive outside; distance to the hull
uniform float pad;
uniform vec2 origin;
uniform vec4 fit;
uniform vec4 area;         // display field: corner, size
uniform float rise;
uniform vec4 box;
uniform vec4 side;         // left, right, top, bottom: strength 0 to 1
uniform vec2 dome;         // dome, shell
uniform vec3 tint;
uniform float scale;
out vec4 color;
void main() {
    if (hidden(at)) discard;
    vec2 p = (at - origin - fit.zw) / fit.xy;
    vec2 dist = texture(field, (p + pad) / (vec2(182.0, 110.0) + 2.0 * pad)).rg * 40.0 * fit.y;
    vec2 u = (p - box.xy) / (box.zw + 6.0);
    float s = strength(u, side);
    float fire = smoothstep(0.74, 0.87, rise);
    // line centre 2.2 points before the inner edge of the mask; line and glow are both 1 in the middle and run into each other without a step
    float t = dist.r - 2.2, off = max(abs(t) - mix(0.2, 0.5, fire), 0.0), line = off / mix(0.7, t > 0.0 ? 1.9 : 1.6, fire);
    vec2 soft = vec2(exp(-line * line), exp((1.0 - sqrt(1.0 + off * off)) / (t > 0.0 ? 5.0 : 1.8)) * smoothstep(18.0, 5.0, off));   // line, glow
    float a = mix(soft.x, soft.y, (t > 0.0 ? 0.7 : 0.45) * smoothstep(0.76, 0.95, rise)) * mix(0.55 * smoothstep(0.36, 0.52, rise) + 0.35 * smoothstep(0.62, 0.76, rise), 1.0, fire);
    if (rise < 1.0 && t < 0.0) {
        float way = dist.g / max(dist.g - t, 0.01);   // 0 at the hull, 1 at the band
        vec2 wave = (vec2(way) - min(vec2(rise / 0.45, (rise - 0.42) / 0.36), 1.0)) / vec2(0.2, 0.24);
        wave = exp(-wave * wave) * vec2(0.24 * smoothstep(0.55, 0.4, rise), mix(0.28, 0.65, smoothstep(0.45, 0.78, rise)) * smoothstep(0.4, 0.48, rise) * (1.0 - fire));
        a = max(a, max(wave.x, wave.y) * smoothstep(0.0, 1.0, dist.g));
    }
    vec2 edge = min(at - area.xy, area.xy + area.zw - at);
    a *= smoothstep(0.0, 2.0, min(edge.x, edge.y));   // runs out before the edge of the display field
    vec2 q = (p - vec2(7.0, 99.0)) / vec2(6.4, 10.5);
    float r = length(q), aa = 1.0 / (6.4 * scale), egg = smoothstep(1.0 + aa, 1.0 - aa, r) * mix(1.0, 0.3, r) * mix(dome.x, dome.y, clamp(0.5 + q.y * 10.5 * scale, 0.0, 1.0)) * fire;
    float k = max(a * s, egg);
    if (k <= 0.002) discard;
    color = vec4(in_room(ui23(tint)) * k, k);
})";

using P2 = std::array<float, 2>;
struct Segment { P2 a, b; int section; float la, lb; };   // la, lb: light at the ends
// grid from one direction: picture axes u to the right, v downwards (model units), hidden edges removed; rows: hull area as horizontal stripes (direction 4 only)
struct View { std::vector<Segment> lines, rows; std::vector<std::array<P2, 3>> faces; P2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f}; };

View look(const UpscaledMesh& up, int dir) {   // 0 from above with bow left, 1 side, 2 from the front, 3 from above with bow up, 4 obliquely from behind above
    const auto& m = up.mesh;
    const auto project = [&](const std::array<float, 3>& p) {   // u, v, nearness to the viewer
        if (dir == 4) {
            const float along = .6f * p[0] + .8f * p[2], near = .8f * p[0] - .6f * p[2];
            return std::array<float, 3>{along, .469f * near - .883f * p[1], .883f * near + .469f * p[1]};
        }
        return dir == 0 ? std::array<float, 3>{-p[2], -p[0], p[1]} : dir == 1 ? std::array<float, 3>{-p[2], -p[1], -p[0]}
             : dir == 2 ? std::array<float, 3>{p[0], -p[1], p[2]} : std::array<float, 3>{p[0], -p[2], p[1]};
    };
    std::vector<std::array<float, 3>> pt(m.points.size());
    for (size_t i = 0; i < pt.size(); ++i) pt[i] = project(m.points[i]);
    View v;
    for (const auto& poly : m.polys)
        for (const auto i : poly.verts) for (size_t k = 0; k < 2; ++k) { v.lo[k] = std::min(v.lo[k], pt[i][k]); v.hi[k] = std::max(v.hi[k], pt[i][k]); }
    const float span = std::max(v.hi[0] - v.lo[0], v.hi[1] - v.lo[1]);
    if (!(span > 0)) return v;
    // depth per grid point
    constexpr int n = 480;
    const float k = float(n - 4) / span;
    const auto raster = [&](const std::array<float, 3>& p) { return P2{(p[0] - v.lo[0]) * k + 2, (p[1] - v.lo[1]) * k + 2}; };
    std::vector<float> depth(size_t(n) * size_t(n), -1e30f);
    for (const auto& poly : m.polys) {
        for (size_t c = 1; c + 1 < poly.verts.size(); ++c) {
            const std::array<float, 3>* q[3] = {&pt[poly.verts[0]], &pt[poly.verts[c]], &pt[poly.verts[c + 1]]};
            const P2 a = raster(*q[0]), b = raster(*q[1]), d = raster(*q[2]);
            v.faces.push_back({P2{(*q[0])[0], (*q[0])[1]}, P2{(*q[1])[0], (*q[1])[1]}, P2{(*q[2])[0], (*q[2])[1]}});
            const float area = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]);
            if (std::abs(area) < 1e-6f) continue;
            for (int y = std::max(0, int(std::min({a[1], b[1], d[1]}))); y <= std::min(n - 1, int(std::max({a[1], b[1], d[1]})) + 1); ++y)
                for (int x = std::max(0, int(std::min({a[0], b[0], d[0]}))); x <= std::min(n - 1, int(std::max({a[0], b[0], d[0]})) + 1); ++x) {
                    const float w1 = ((float(x) - a[0]) * (d[1] - a[1]) - (float(y) - a[1]) * (d[0] - a[0])) / area, w2 = ((b[0] - a[0]) * (float(y) - a[1]) - (b[1] - a[1]) * (float(x) - a[0])) / area;
                    if (w1 < 0 || w2 < 0 || w1 + w2 > 1) continue;
                    float& z = depth[size_t(y) * size_t(n) + size_t(x)];
                    z = std::max(z, (*q[0])[2] * (1 - w1 - w2) + (*q[1])[2] * w1 + (*q[2])[2] * w2);
                }
        }
    }
    if (dir == 4)
        for (int y = kRow / 2; y < n; y += kRow)
            for (int x = 0, x0 = -1; x <= n; ++x) {
                const bool in = x < n && depth[size_t(y) * size_t(n) + size_t(x)] > -1e29f;
                if (in && x0 < 0) x0 = x;
                if (in || x0 < 0) continue;
                const float row = (float(y) - 2) / k + v.lo[1];
                v.rows.push_back({{(float(x0) - 2) / k + v.lo[0], row}, {(float(x) - 2) / k + v.lo[0], row}, 0, 0, 0});
                x0 = -1;
            }
    // edges by the position of the points (parts of the model do not share numbers); drawn is what lies on an edge of the original model
    std::map<std::array<long, 3>, int> ids;
    std::vector<int> id(pt.size());
    for (size_t i = 0; i < pt.size(); ++i) id[i] = ids.try_emplace({std::lround(pt[i][0] / span * 1e4f), std::lround(pt[i][1] / span * 1e4f), std::lround(pt[i][2] / span * 1e4f)}, int(ids.size())).first->second;
    struct Side { std::pair<int, int> key; size_t poly; uint16_t a, b; };
    std::vector<Side> sides;
    std::set<std::vector<int>> known;   // coincident faces (parts built in twice, MEL2) only once
    for (size_t p = 0; p < m.polys.size(); ++p) {
        const auto& vs = m.polys[p].verts;
        std::vector<int> corners;
        for (const auto i : vs) corners.push_back(id[i]);
        std::sort(corners.begin(), corners.end());
        if (!known.insert(std::move(corners)).second) continue;
        for (size_t c = 0; c < vs.size(); ++c) {
            const uint16_t a = vs[c], b = vs[(c + 1) % vs.size()];
            if (id[a] != id[b]) sides.push_back({{std::min(id[a], id[b]), std::max(id[a], id[b])}, p, a, b});
        }
    }
    std::stable_sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.key < b.key; });
    const auto normal = [&](size_t p) {
        const auto& vs = m.polys[p].verts;
        std::array<float, 3> o{};
        if (vs.size() < 3) return o;
        const auto &a = pt[vs[0]], &b = pt[vs[1]], &c = pt[vs[2]];
        for (size_t i = 0; i < 3; ++i) { const size_t j = (i + 1) % 3, l = (i + 2) % 3; o[i] = (b[j] - a[j]) * (c[l] - a[l]) - (b[l] - a[l]) * (c[j] - a[j]); }
        const float len = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        if (len > 0) for (float& e : o) e /= len;
        return o;
    };
    // light from the viewer as for the grid of the stations (ambient 0.1, strength 0.75, there times 1.3), per point averaged over the visible faces.
    // lower limit, so that the outline stays readable also on steep faces
    std::vector<std::array<float, 2>> facing(ids.size(), {0, 0});
    for (size_t p = 0; p < m.polys.size(); ++p) {
        const float nz = std::abs(normal(p)[2]);
        for (const auto i : m.polys[p].verts) { facing[size_t(id[i])][0] += nz; ++facing[size_t(id[i])][1]; }
    }
    const auto light = [&](int i) { const auto& f = facing[size_t(i)]; return std::clamp(1.3f * (.1f + .75f * (f[1] > 0 ? f[0] / f[1] : 0.f)), .3f, 1.f); };
    std::set<std::array<long, 4>> seen;   // top and bottom can fall onto each other
    for (size_t from = 0, to = 0; from < sides.size(); from = to) {
        while (to < sides.size() && sides[to].key == sides[from].key) ++to;
        const Side& e = sides[from];
        bool grid = to - from < 2;
        for (size_t i = from; i < to; ++i) grid = grid || up.source_poly[sides[i].poly] != up.source_poly[e.poly];
        if (!grid) continue;
        if (dir == 4 && to - from >= 2) {   // small symbol: only outline and hard edges
            const auto f = normal(e.poly);
            for (size_t i = from + 1; i < to; ++i) {
                const auto o = normal(sides[i].poly);
                grid = f[2] * o[2] <= 0 || f[0] * o[0] + f[1] * o[1] + f[2] * o[2] < .8f;
                if (grid) break;
            }
            if (!grid) continue;
        }
        const auto &a = pt[e.a], &b = pt[e.b];
        const P2 c = raster({(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, 0});
        float front = 1e30f;
        for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
            const int px = std::clamp(int(std::lround(c[0])) + x, 0, n - 1), py = std::clamp(int(std::lround(c[1])) + y, 0, n - 1);
            front = std::min(front, depth[size_t(py) * size_t(n) + size_t(px)]);
        }
        if ((a[2] + b[2]) / 2 < front - span * .012f) continue;   // hidden
        std::array<long, 2> ra{std::lround(a[0] / span * 2000), std::lround(a[1] / span * 2000)}, rb{std::lround(b[0] / span * 2000), std::lround(b[1] / span * 2000)};
        if (rb < ra) std::swap(ra, rb);
        if (ra == rb || !seen.insert({ra[0], ra[1], rb[0], rb[1]}).second) continue;
        v.lines.push_back({{a[0], a[1]}, {b[0], b[1]}, 0, light(id[e.a]), light(id[e.b])});
    }
    return v;
}

const char* kDotVs = SFA_SHIELD_SIDE R"(
layout(location = 0) in vec3 dot;      // centre in pixels of the base picture, number in the sequence
layout(location = 1) in vec3 corner;   // −1 to 1; 1 = point of the ring bottom left (top and bottom shield)
uniform vec4 place;
uniform vec2 origin;
uniform vec4 fit;
uniform float size;
uniform float count;
uniform vec4 box;
uniform vec4 side;                     // left, right, top, bottom: strength 0 to 1
uniform vec2 dome;                     // strength of the points bottom left: top shield, bottom shield
uniform float egg;                     // y of their middle
uniform float lit;                     // glowing fraction; the first of the sequence go out first and come on last
out vec2 at;
out vec2 off;
flat out float on;
void main() {
    off = corner.xy * size * 3.5;
    at = dot.xy * fit.xy + fit.zw + origin + off;
    on = clamp(dot.z + 1.0 - count * (1.0 - lit), 0.0, 1.0) * (corner.z > 0.5 ? strength(vec2(0.0, dot.y - egg), vec4(0.0, 0.0, dome)) : strength((dot.xy - box.xy) / (box.zw + 6.0), side));
    gl_Position = console_place(at, place);
})";
const char* kDotFs = SFA_PLAN_COVER R"(
in vec2 at;
in vec2 off;
flat in float on;
uniform float size;
uniform float scale;
out vec4 color;
void main() {
    if (on <= 0.0 || hidden(at)) discard;
    float r = length(off), a = clamp(0.5 + (size - r) * scale, 0.0, 1.0), glow = 0.4 * exp(-r * r / (size * size * 2.6));
    vec3 c = mix(vec3(0.42, 0.56, 1.0), vec3(1.0), smoothstep(1.05, 0.5, r / size));   // white, bluish at the edge
    a = max(a, glow) * on;
    color = vec4(in_room(c) * a, a);
})";

struct Fit { float k = 1, sx = 1, sy = 1; P2 mid{}, at{}; P2 map(P2 p) const { return {at[0] + (p[0] - mid[0]) * k * sx, at[1] + (p[1] - mid[1]) * k * sy}; } };

// distance of every grid point to the set (0 inside), Felzenszwalb/Huttenlocher, separately by rows and columns
void distance_pass(std::vector<float>& f, size_t start, size_t step, size_t n) {
    std::vector<float> src(n), z(n + 1);
    std::vector<size_t> v(n);
    for (size_t i = 0; i < n; ++i) src[i] = f[start + i * step];
    size_t k = 0;
    z[0] = -1e30f; z[1] = 1e30f;
    const auto cross = [&](size_t q, size_t p) { return ((src[q] + float(q * q)) - (src[p] + float(p * p))) / float(2 * (q - p)); };
    for (size_t q = 1; q < n; ++q) {
        float s = cross(q, v[k]);
        while (k > 0 && s <= z[k]) s = cross(q, v[--k]);
        v[++k] = q; z[k] = s; z[k + 1] = 1e30f;
    }
    k = 0;
    for (size_t q = 0; q < n; ++q) {
        while (z[k + 1] < float(q)) ++k;
        const float d = float(q) - float(v[k]);
        f[start + q * step] = d * d + src[v[k]];
    }
}

// averages per row over reach points on both sides
void smooth_pass(std::vector<float>& f, size_t start, size_t step, int n, int reach) {
    std::vector<float> src(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) src[size_t(i)] = f[start + size_t(i) * step];
    const auto at = [&](int i) { return src[size_t(std::clamp(i, 0, n - 1))]; };
    float sum = 0;
    for (int i = -reach; i <= reach; ++i) sum += at(i);
    for (int i = 0; i < n; ++i) {
        f[start + size_t(i) * step] = sum / float(2 * reach + 1);
        sum += at(i + reach + 1) - at(i - reach);
    }
}

// split the grid into short pieces and assign each to the section whose mask lies there (or nearest); small sections come first
std::vector<Segment> divide(const std::vector<Segment>& lines, const Fit& fit, const formats::Indexed* base, const std::vector<engine::TextRun::Plan::Section>& sections) {
    std::vector<Segment> out;
    for (const Segment& s : lines) {
        const P2 a = fit.map(s.a), b = fit.map(s.b);
        const int n = std::max(1, int(std::lround(std::hypot(b[0] - a[0], b[1] - a[1]) / 2.5f)));
        const auto on = [&](int i) { const float t = float(i) / float(n); return P2{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t}; };
        for (int i = 0; i < n; ++i) { const float u = (s.lb - s.la) / float(n); out.push_back({on(i), on(i + 1), 0, s.la + u * float(i), s.la + u * float(i + 1)}); }
    }
    struct Mark { size_t count = 0; std::vector<float> field; };   // distance field of the mask
    std::vector<Mark> marks(1 + std::min(sections.size(), kMaxSections));   // 0 = Grundbild
    std::vector<uint8_t> taken(size_t(kW) * size_t(kH), 0);
    for (size_t k = marks.size(); k-- > 0;) {
        const formats::Indexed* m = k ? sections[k - 1].mask : base;
        if (!m) continue;
        marks[k].field.assign(taken.size(), 1e9f);
        for (int y = 0; y < std::min(kH, int(m->height)); ++y)
            for (int x = 0; x < std::min(kW, int(m->width)); ++x) {
                uint8_t& t = taken[size_t(y) * size_t(kW) + size_t(x)];
                if (m->pixels[size_t(y) * size_t(m->width) + size_t(x)] < 0x10 || (!k && t)) continue;
                t = 1;
                marks[k].field[size_t(y) * size_t(kW) + size_t(x)] = 0;
                ++marks[k].count;
            }
        for (size_t x = 0; x < size_t(kW); ++x) distance_pass(marks[k].field, x, size_t(kW), size_t(kH));
        for (size_t y = 0; y < size_t(kH); ++y) distance_pass(marks[k].field, y * size_t(kW), 1, size_t(kW));
    }
    const auto away = [&](const Segment& s, size_t k) {
        const int x = std::clamp(int((s.a[0] + s.b[0]) / 2), 0, kW - 1), y = std::clamp(int((s.a[1] + s.b[1]) / 2), 0, kH - 1);
        return std::sqrt(marks[k].field[size_t(y) * size_t(kW) + size_t(x)]);
    };
    std::vector<char> used(marks.size(), 0);
    for (Segment& s : out) {
        float best = 1e30f;
        for (size_t k = 0; k < marks.size(); ++k) {
            if (!marks[k].count) continue;
            const float d = std::max(1.f, away(s, k)) + float(marks[k].count) * 5e-4f;
            if (d < best) { best = d; s.section = int(k); }
        }
        used[size_t(s.section)] = 1;
    }
    for (size_t k = 1; k < marks.size(); ++k) {   // section without an edge nearby: the nearest pieces
        if (used[k] || !marks[k].count) continue;
        float least = 1e30f;
        for (const Segment& s : out) least = std::min(least, away(s, k));
        for (Segment& s : out) if (away(s, k) <= least + 1.5f) s.section = int(k);
    }
    // join successive pieces in a straight line and the same section again (otherwise the joints show)
    size_t last = 0;
    for (size_t i = 1; i < out.size(); ++i) {
        Segment& p = out[last];
        const Segment& q = out[i];
        const float ux = p.b[0] - p.a[0], uy = p.b[1] - p.a[1], vx = q.b[0] - q.a[0], vy = q.b[1] - q.a[1];
        const bool straight = p.b == q.a && std::abs(ux * vy - uy * vx) <= .02f * std::hypot(ux, uy) * std::hypot(vx, vy) && ux * vx + uy * vy > 0;
        if (straight && p.section == q.section) { p.b = q.b; p.lb = q.lb; } else out[++last] = q;
    }
    if (!out.empty()) out.resize(last + 1);
    return out;
}


// everything that cannot be reached from outside belongs to the inner area (> 0.5)
void drop_holes(std::vector<float>& inside, int w, int h) {
    std::vector<uint8_t> outside(inside.size(), 0);
    std::vector<int> todo;
    const auto visit = [&](int x, int y) {
        const size_t i = size_t(y) * size_t(w) + size_t(x);
        if (!outside[i] && inside[i] <= .5f) { outside[i] = 1; todo.push_back(int(i)); }
    };
    for (int x = 0; x < w; ++x) { visit(x, 0); visit(x, h - 1); }
    for (int y = 0; y < h; ++y) { visit(0, y); visit(w - 1, y); }
    while (!todo.empty()) {
        const int x = todo.back() % w, y = todo.back() / w;
        todo.pop_back();
        if (x > 0) visit(x - 1, y);
        if (x + 1 < w) visit(x + 1, y);
        if (y > 0) visit(x, y - 1);
        if (y + 1 < h) visit(x, y + 1);
    }
    for (size_t i = 0; i < inside.size(); ++i) inside[i] = outside[i] ? 0.f : 1.f;
}

// longest closed zero line of a field (w × h), clockwise (y downwards)
std::vector<P2> outline(const std::vector<float>& f, int w, int h) {
    std::map<size_t, std::array<size_t, 2>> links;   // intersection on a grid edge → its two neighbours
    std::map<size_t, P2> points;
    constexpr size_t none = size_t(-1);
    const auto value = [&](int x, int y) { return f[size_t(y) * size_t(w) + size_t(x)]; };
    const auto cut = [&](int x, int y, bool down) {
        const float a = value(x, y), b = down ? value(x, y + 1) : value(x + 1, y);
        if ((a > 0) == (b > 0)) return none;
        const size_t key = (size_t(y) * size_t(w) + size_t(x)) * 2 + down;
        points[key] = {float(x) + (down ? 0 : a / (a - b)), float(y) + (down ? a / (a - b) : 0)};
        return key;
    };
    const auto link = [&](size_t a, size_t b) {
        for (const auto& [p, q] : {std::pair{a, b}, {b, a}}) { auto& l = links.try_emplace(p, std::array{none, none}).first->second; l[l[0] != none] = q; }
    };
    for (int y = 0; y + 1 < h; ++y) for (int x = 0; x + 1 < w; ++x) {
        size_t cuts[4], n = 0;
        for (const size_t c : {cut(x, y, false), cut(x, y, true), cut(x, y + 1, false), cut(x + 1, y, true)}) if (c != none) cuts[n++] = c;
        for (size_t i = 0; i + 1 < n; i += 2) link(cuts[i], cuts[i + 1]);
    }
    std::vector<P2> best;
    while (!links.empty()) {
        std::vector<P2> loop;
        for (size_t at = links.begin()->first; at != none;) {
            const auto l = links.find(at);
            const auto next = l->second;
            loop.push_back(points[at]);
            links.erase(l);
            at = links.count(next[0]) ? next[0] : links.count(next[1]) ? next[1] : none;
        }
        if (loop.size() > best.size()) best = std::move(loop);
    }
    float area = 0;
    for (size_t i = 0; i < best.size(); ++i) { const P2 &a = best[i], &b = best[(i + 1) % best.size()]; area += a[0] * b[1] - a[1] * b[0]; }
    if (area < 0) std::reverse(best.begin(), best.end());
    return best;
}

// points at equal distance (about step, even number) on a closed line from its point start
std::vector<P2> spaced(const std::vector<P2>& line, size_t start, float step) {
    const auto at = [&](size_t i) { return line[(start + i) % line.size()]; };
    const auto len = [&](size_t i) { return std::hypot(at(i + 1)[0] - at(i)[0], at(i + 1)[1] - at(i)[1]); };
    float all = 0;
    for (size_t i = 0; i < line.size(); ++i) all += len(i);
    const size_t n = std::max<size_t>(2, size_t(std::lround(all / step / 2)) * 2);
    std::vector<P2> out;
    float gone = 0;
    for (size_t i = 0; i < line.size() && out.size() < n; ++i) {
        const float l = len(i);
        for (float want; out.size() < n && (want = all * float(out.size()) / float(n)) < gone + l;) {
            const float t = (want - gone) / l;
            out.push_back({at(i)[0] + (at(i + 1)[0] - at(i)[0]) * t, at(i)[1] + (at(i + 1)[1] - at(i)[1]) * t});
        }
        gone += l;
    }
    return out;
}

// area inside the shield masks of the ship on the fine grid (w × h), edge smoothed; empty without a closed ring
std::vector<float> shield_inside(const engine::TextRun::Plan& plan, int w, int h) {
    constexpr int cw = kW + 2 * kPad, ch = kH + 2 * kPad;
    std::vector<float> ring(size_t(cw) * size_t(ch), 0);
    bool any = false;
    for (const auto& sh : plan.shields)
        if (const formats::Indexed* m = sh.mask)
            for (int y = 0; y < ch; ++y) for (int x = 0; x < cw; ++x) {   // continue the edge rows outwards: cut off bands stay closed
                const int mx = std::clamp(x - kPad, 0, std::min(kW, int(m->width)) - 1), my = std::clamp(y - kPad, 0, std::min(kH, int(m->height)) - 1);
                if (m->pixels[size_t(my) * size_t(m->width) + size_t(mx)] >= 0x10) { ring[size_t(y) * size_t(cw) + size_t(x)] = 1; any = true; }
            }
    if (!any) return {};
    std::vector<float> filled = ring;
    drop_holes(filled, cw, ch);
    for (size_t i = 0; i < filled.size(); ++i) filled[i] = filled[i] > .5f && ring[i] <= 0 ? 1.f : 0.f;
    // Gauss, spread 2 pixels: takes away the steps of the template; after that linear onto the fine grid
    constexpr int reach = 6;
    std::array<float, 2 * reach + 1> weight{};
    float sum = 0;
    for (int i = -reach; i <= reach; ++i) sum += weight[size_t(i + reach)] = std::exp(-float(i * i) / 8);
    std::vector<float> tmp(filled.size());
    for (const int pass : {0, 1}) {
        for (int y = 0; y < ch; ++y) for (int x = 0; x < cw; ++x) {
            float v = 0;
            for (int i = -reach; i <= reach; ++i) v += weight[size_t(i + reach)] * filled[size_t(pass ? std::clamp(y + i, 0, ch - 1) : y) * size_t(cw) + size_t(pass ? x : std::clamp(x + i, 0, cw - 1))];
            tmp[size_t(y) * size_t(cw) + size_t(x)] = v / sum;
        }
        std::swap(filled, tmp);
    }
    std::vector<float> out(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const float fx = std::clamp((float(x) + .5f) / float(kFine) - .5f, 0.f, float(cw - 1)), fy = std::clamp((float(y) + .5f) / float(kFine) - .5f, 0.f, float(ch - 1));
        const int x0 = std::min(int(fx), cw - 2), y0 = std::min(int(fy), ch - 2);
        const float tx = fx - float(x0), ty = fy - float(y0);
        const size_t i = size_t(y0) * size_t(cw) + size_t(x0);
        out[size_t(y) * size_t(w) + size_t(x)] = std::lerp(std::lerp(filled[i], filled[i + 1], tx), std::lerp(filled[i + size_t(cw)], filled[i + size_t(cw) + 1], tx), ty);
    }
    return out;
}
} // namespace

bool PlanRenderer::init(std::string& err) {
    const std::string head = std::string("#version 330 core\n") + kPalette;
    const std::string vertex = std::string("#version 330 core\n") + kConsoleGlsl;
    line_prog_ = gl::program((vertex + kLineVs).c_str(), (head + kLineFs).c_str(), err);
    shield_prog_ = gl::program((vertex + kShieldVs).c_str(), (head + kShieldFs).c_str(), err);
    dot_prog_ = gl::program((vertex + kDotVs).c_str(), (head + kDotFs).c_str(), err);
    if (!line_prog_ || !shield_prog_ || !dot_prog_) return false;
    for (const GLuint p : {line_prog_, shield_prog_, dot_prog_}) { gl::UseProgram(p); gl::Uniform1i(gl::location(p, "cover"), 1); }
    gl::Uniform1i(gl::location(shield_prog_, "field"), 0);
    gl::GenVertexArrays(1, &line_vao_);
    gl::GenVertexArrays(1, &quad_vao_);
    gl::GenVertexArrays(1, &dot_vao_);
    gl::GenBuffers(1, &quad_);
    gl::BindVertexArray(quad_vao_);
    gl::BindBuffer(GL_ARRAY_BUFFER, quad_);
    const float q[] = {0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 1};
    gl::BufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STATIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    gl::BindVertexArray(0);
    return true;
}

static std::string shape_key(const engine::ShipInst& ship) {
    size_t filled = 0;   // split off parts have empty polygons
    for (const auto& p : ship.model.polys) filled += !p.verts.empty();
    return ship.def.id + "/" + ship.def.file + "/" + std::to_string(ship.model.points.size()) + "/" + std::to_string(filled);
}

const PlanRenderer::Symbol& PlanRenderer::symbol(const engine::ShipInst& ship) {
    const auto [it, fresh] = symbols_.try_emplace(shape_key(ship));
    if (!fresh) return it->second;
    const View v = look(upscale_mesh(ship.model), 4), whole = ship.whole ? look(upscale_mesh(*ship.whole), 4) : v;   // size and centre stay when a part is severed
    const float k = 1 / std::max({1e-6f, whole.hi[0] - whole.lo[0], whole.hi[1] - whole.lo[1]}), mx = (whole.lo[0] + whole.hi[0]) / 2, my = (whole.lo[1] + whole.hi[1]) / 2;
    it->second.stripe = 1.6f * float(kRow) / 480;
    for (const auto* part : {&v.rows, &v.lines}) for (const Segment& s : *part) {
        const auto tone = [](float l) { const auto c = uint8_t(std::lround(255 * l)); return std::array<uint8_t, 3>{c, c, c}; };
        (part == &v.rows ? it->second.hull : it->second.lines).push_back({(s.a[0] - mx) * k, (s.a[1] - my) * k, (s.b[0] - mx) * k, (s.b[1] - my) * k, 0, tone(s.la), tone(s.lb)});
    }
    return it->second;
}

const PlanRenderer::Drawing& PlanRenderer::drawing(const engine::TextRun::Plan& plan) {
    const engine::ShipInst& ship = *plan.ship;
    const formats::Indexed* mask = plan.mask;
    const auto [it, fresh] = cache_.try_emplace(shape_key(ship) + (plan.station ? "/station" : "") + (dots_ ? "/dots" : ""));
    Drawing& out = it->second;
    if (!fresh) return out;
    const Station& st = dots_ ? kDots : kBand;
    // direction, scale and shield outline always come from the whole ship as the bitmaps of the original; severed parts are only missing in the grid
    const formats::Lwo& model = ship.whole ? *ship.whole : ship.model;
    const UpscaledMesh up = upscale_mesh(model);
    // lines of the base picture (hull area: index 11) and their rectangle
    std::vector<uint8_t> want(size_t(kW) * size_t(kH), 0);
    int view = 0, x0 = kW, y0 = kH, x1 = -1, y1 = -1;
    if (mask)
        for (int y = 0; y < std::min(kH, int(mask->height)); ++y)
            for (int x = 0; x < std::min(kW, int(mask->width)); ++x)
                if (mask->pixels[size_t(y) * size_t(mask->width) + size_t(x)] >= 0x10) {
                    want[size_t(y) * size_t(kW) + size_t(x)] = 1;
                    x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
    const bool guide = x1 > x0 && y1 > y0;
    if (!guide) { x0 = 20; x1 = 162; y0 = 15; y1 = 95; }
    const auto near = [&](const std::vector<uint8_t>& set, int x, int y) {
        for (int b = -1; b <= 1; ++b) for (int a = -1; a <= 1; ++a)
            if (x + a >= 0 && y + b >= 0 && x + a < kW && y + b < kH && set[size_t(y + b) * size_t(kW) + size_t(x + a)]) return true;
        return false;
    };
    View best;
    Fit fit;
    double score = -1;
    // only compute directions whose aspect ratio fits the base picture, at least the most similar one
    std::array<float, 4> misfit{};
    {
        std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& p : model.polys) for (const auto i : p.verts) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], model.points[i][k]); hi[k] = std::max(hi[k], model.points[i][k]); }
        const float x = std::max(1e-6f, hi[0] - lo[0]), y = std::max(1e-6f, hi[1] - lo[1]), z = std::max(1e-6f, hi[2] - lo[2]);
        const float sides[] = {z / x, z / y, x / y, x / z}, want_side = float(x1 - x0) / float(y1 - y0);
        for (size_t d = 0; d < 4; ++d) misfit[d] = std::abs(std::log(sides[d] / want_side));
    }
    const float nearest = *std::min_element(misfit.begin(), misfit.end());
    for (int dir = 0; dir < (guide ? 4 : 1); ++dir) {
        if (guide && misfit[size_t(dir)] > std::max(.3f, nearest)) continue;
        View v = look(up, dir);
        if (v.lines.empty()) continue;
        Fit f;
        f.k = std::min(float(x1 - x0) / std::max(1e-6f, v.hi[0] - v.lo[0]), float(y1 - y0) / std::max(1e-6f, v.hi[1] - v.lo[1]));
        f.mid = {(v.lo[0] + v.hi[0]) / 2, (v.lo[1] + v.hi[1]) / 2};
        f.at = {float(x0 + x1 + 1) / 2, float(y0 + y1 + 1) / 2};
        bool better = false;
        for (const float sx : {1.f, -1.f}) for (const float sy : {1.f, -1.f}) {
            f.sx = sx; f.sy = sy;
            std::vector<uint8_t> got(want.size(), 0);
            for (const Segment& s : v.lines) {
                const P2 a = f.map(s.a), b = f.map(s.b);
                const int n = int(std::hypot(b[0] - a[0], b[1] - a[1])) + 1;
                for (int i = 0; i <= n; ++i) {
                    const int x = int(a[0] + (b[0] - a[0]) * float(i) / float(n)), y = int(a[1] + (b[1] - a[1]) * float(i) / float(n));
                    if (x >= 0 && y >= 0 && x < kW && y < kH) got[size_t(y) * size_t(kW) + size_t(x)] = 1;
                }
            }
            double hit = 0, all = 0, right = 0, drawn = 0;
            for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) {
                const size_t i = size_t(y) * size_t(kW) + size_t(x);
                if (want[i]) { ++all; hit += near(got, x, y); }
                if (got[i]) { ++drawn; right += near(want, x, y); }
            }
            const double r = all > 0 ? hit / all : 0, p = drawn > 0 ? right / drawn : 0, s = (r + p > 0 ? 2 * r * p / (r + p) : 0) - (sx + sy < 2 ? .02 : 0) - (dir ? .02 : 0);   // in case of doubt from above, bow left
            if (s > score) { score = s; fit = f; view = dir; better = true; }
        }
        if (better) best = std::move(v);
    }
    if (best.lines.empty()) return out;
    best.lines = divide(best.lines, fit, mask, plan.sections);
    std::vector<Segment> lines = ship.whole ? divide(look(upscale_mesh(ship.model), view).lines, fit, mask, plan.sections) : best.lines;
    std::stable_sort(lines.begin(), lines.end(), [](const Segment& a, const Segment& b) { return a.la + a.lb < b.la + b.lb; });   // bright ones last
    std::vector<float> verts;
    for (const Segment& s : lines) {
        const P2 a = s.a, b = s.b;
        for (const auto& c : {P2{0, -1}, {0, 1}, {1, -1}, {1, -1}, {0, 1}, {1, 1}}) verts.insert(verts.end(), {a[0], a[1], b[0], b[1], c[0], c[1], float(s.section), s.la, s.lb});
    }
    gl::GenBuffers(1, &out.lines);
    gl::BindBuffer(GL_ARRAY_BUFFER, out.lines);
    gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts.size() * sizeof(float)), verts.data(), GL_STATIC_DRAW);
    out.count = GLsizei(verts.size() / 9);
    // Silhouette → Abstandsfeld
    const int pad = plan.station ? kStationPad : kPad, fine = plan.station ? kStationFine : kFine, w = (kW + 2 * pad) * fine, h = (kH + 2 * pad) * fine;
    std::vector<float> field(size_t(w) * size_t(h), 1e9f);
    P2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    for (const auto& t : best.faces) {
        P2 q[3];
        for (size_t i = 0; i < 3; ++i) { q[i] = fit.map(t[i]); for (size_t k = 0; k < 2; ++k) { lo[k] = std::min(lo[k], q[i][k]); hi[k] = std::max(hi[k], q[i][k]); q[i][k] = (q[i][k] + float(pad)) * float(fine); } }
        const float area = (q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[1][1] - q[0][1]) * (q[2][0] - q[0][0]);
        if (std::abs(area) < 1e-6f) continue;
        for (int y = std::max(0, int(std::min({q[0][1], q[1][1], q[2][1]}))); y <= std::min(h - 1, int(std::max({q[0][1], q[1][1], q[2][1]}))); ++y)
            for (int x = std::max(0, int(std::min({q[0][0], q[1][0], q[2][0]}))); x <= std::min(w - 1, int(std::max({q[0][0], q[1][0], q[2][0]}))); ++x) {
                const float px = float(x) + .5f, py = float(y) + .5f;
                const float w1 = ((px - q[0][0]) * (q[2][1] - q[0][1]) - (py - q[0][1]) * (q[2][0] - q[0][0])) / area, w2 = ((q[1][0] - q[0][0]) * (py - q[0][1]) - (q[1][1] - q[0][1]) * (px - q[0][0])) / area;
                if (w1 >= 0 && w2 >= 0 && w1 + w2 <= 1) field[size_t(y) * size_t(w) + size_t(x)] = 0;
            }
    }
    if (plan.station)   // the edges too: thin rods otherwise fall through the grid
        for (const Segment& l : best.lines) {
            const int n = int(std::hypot(l.b[0] - l.a[0], l.b[1] - l.a[1]) * float(fine)) + 1;
            for (int i = 0; i <= n; ++i) {
                const float t = float(i) / float(n);
                const int x = int((l.a[0] + (l.b[0] - l.a[0]) * t + float(pad)) * float(fine)), y = int((l.a[1] + (l.b[1] - l.a[1]) * t + float(pad)) * float(fine));
                if (x >= 0 && y >= 0 && x < w && y < h) field[size_t(y) * size_t(w) + size_t(x)] = 0;
            }
        }
    out.box = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (hi[0] - lo[0]) / 2, (hi[1] - lo[1]) / 2};
    const float zoom = std::min({st.zoom, (158 - 2 * st.rim) / (hi[0] - lo[0]), (83 - 2 * st.rim) / (hi[1] - lo[1])});
    if (plan.station) out.zoom = {view == 3 ? zoom : -zoom, view == 0 ? -zoom : zoom};   // bow right: from above rotated (starboard stays starboard), from the side mirrored
    // place of the shields: where their mask lies (0 left, 1 right, 2 top, 3 bottom in the band); without an own mask bottom left (4 dome, 5 shell).
    // if the ship has none at all (ROM1, NC, NC2: the original paints all six on top of each other into the corner), by the view direction
    constexpr int left[] = {4, 0, 2, 1, 3, 5}, up_[] = {4, 2, 1, 3, 0, 5}, corner[] = {4, 4, 4, 5, 5, 5};
    const bool own = std::any_of(plan.shields.begin(), plan.shields.end(), [](const auto& s) { return s.mask; });
    for (size_t i = 0; i < 6; ++i) {
        out.slot[i] = own ? corner[i] : view == 3 ? up_[i] : left[i];
        const formats::Indexed* m = plan.shields[i].mask;
        if (!m) continue;
        double sx = 0, sy = 0, n = 0;
        for (int y = 0; y < int(m->height); ++y) for (int x = 0; x < int(m->width); ++x)
            if (m->pixels[size_t(y) * size_t(m->width) + size_t(x)] >= 0x10) { sx += x; sy += y; ++n; }
        if (n < 1) continue;
        const double ux = (sx / n - out.box[0]) / out.box[2], uy = (sy / n - out.box[1]) / out.box[3];
        out.slot[i] = std::abs(ux) > std::abs(uy) ? (ux < 0 ? 0 : 1) : (uy < 0 ? 2 : 3);
    }
    for (int x = 0; x < w; ++x) distance_pass(field, size_t(x), size_t(w), size_t(h));
    for (int y = 0; y < h; ++y) distance_pass(field, size_t(y) * size_t(w), 1, size_t(w));
    const auto spread = [&](std::vector<float>& f) {
        for (int x = 0; x < w; ++x) distance_pass(f, size_t(x), size_t(w), size_t(h));
        for (int y = 0; y < h; ++y) distance_pass(f, size_t(y) * size_t(w), 1, size_t(w));
        for (float& d : f) d = std::sqrt(d) / float(fine);
    };
    for (float& d : field) d = std::sqrt(d) / float(fine);   // distance to the hull
    std::vector<float> inside;   // inner area, 1 = inside
    if (!plan.station) inside = shield_inside(plan, w, h);
    size_t hull = 0, covered = 0;
    if (!inside.empty()) for (size_t i = 0; i < field.size(); ++i) if (field[i] <= 0) { ++hull; covered += inside[i] > .5f; }
    if (covered * 10 >= hull * 9 && hull > 0) {
        for (size_t i = 0; i < field.size(); ++i) if (field[i] < 3) inside[i] = 1;   // the model protrudes beyond the drawing
    } else {
        // without a (usable) template: at distance kGap, reentrant corners rounded (form the area up to kGap + kRound, take it back from outside by kRound)
        const float gap = plan.station ? st.gap / zoom : kGap, round = plan.station ? st.round / zoom : kRound;
        std::vector<float> back(field.size());
        for (size_t i = 0; i < field.size(); ++i) back[i] = field[i] >= gap + round ? 0.f : 1e9f;
        spread(back);
        inside.assign(field.size(), 0);
        for (size_t i = 0; i < field.size(); ++i) inside[i] = back[i] >= round;
    }
    drop_holes(inside, w, h);
    std::vector<float> to_in(field.size()), to_out(field.size());
    for (size_t i = 0; i < field.size(); ++i) { to_in[i] = inside[i] > .5f ? 0.f : 1e9f; to_out[i] = inside[i] > .5f ? 1e9f : 0.f; }
    spread(to_in);
    spread(to_out);
    for (size_t i = 0; i < field.size(); ++i) to_in[i] -= to_out[i];
    for (int pass = 0; pass < 2; ++pass) {   // otherwise the grid steps of the edge show as grooves in the glow
        for (int x = 0; x < w; ++x) smooth_pass(to_in, size_t(x), size_t(w), h, fine);
        for (int y = 0; y < h; ++y) smooth_pass(to_in, size_t(y) * size_t(w), 1, w, fine);
    }
    if (dots_) {
        if (!plan.station) for (float& d : to_in) d -= 2.2f;   // the middle of the band, see kShieldFs
        const std::vector<P2> line = outline(to_in, w, h);
        if (line.empty()) return out;
        // the sequence starts at the bow (left or top, view 3) and runs clockwise
        const P2 bow = view == 3 ? P2{out.box[0], 0} : P2{0, out.box[1]};
        size_t start = 0;
        float least = 1e30f;
        for (size_t i = 0; i < line.size(); ++i) {
            const float x = (line[i][0] + .5f) / float(fine) - float(pad) - bow[0], y = (line[i][1] + .5f) / float(fine) - float(pad) - bow[1];
            const float d = view == 3 ? std::abs(x) * 4 + y : std::abs(y) * 4 + x;
            if (d < least) { least = d; start = i; }
        }
        const std::vector<P2> dots = spaced(line, start, kDotStep / (plan.station ? zoom : 1) * float(fine));
        verts.clear();
        for (size_t i = 0; i < dots.size(); ++i)
            for (const auto& c : {P2{-1, -1}, {-1, 1}, {1, -1}, {1, -1}, {-1, 1}, {1, 1}})
                verts.insert(verts.end(), {(dots[i][0] + .5f) / float(fine) - float(pad), (dots[i][1] + .5f) / float(fine) - float(pad), float(i), c[0], c[1], 0});
        if (!plan.station)   // top and bottom shield: small ring instead of the egg, goes out along with the large one
            for (size_t i = 0; i < kEggDots; ++i) {
                const float a = (float(i) + .5f) / float(kEggDots) * 6.2831853f, n = float(i) / float(kEggDots) * float(dots.size());
                for (const auto& c : {P2{-1, -1}, {-1, 1}, {1, -1}, {1, -1}, {-1, 1}, {1, 1}}) verts.insert(verts.end(), {kEgg[0] + kEgg[2] * std::sin(a), kEgg[1] - kEgg[3] * std::cos(a), n, c[0], c[1], 1});
            }
        gl::GenBuffers(1, &out.dots);
        gl::BindBuffer(GL_ARRAY_BUFFER, out.dots);
        gl::BufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts.size() * sizeof(float)), verts.data(), GL_STATIC_DRAW);
        out.dot_count = GLsizei(dots.size());
        out.dot_verts = GLsizei(verts.size() / 6);
        return out;
    }
    std::vector<float> both(field.size() * 2);
    for (size_t i = 0; i < field.size(); ++i) { both[2 * i] = std::clamp(to_in[i] / kFar, -1.f, 1.f); both[2 * i + 1] = std::min(field[i] / kFar, 1.f); }
    gl::GenTextures(1, &out.field);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, out.field);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl::TexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, w, h, 0, GL_RG, GL_FLOAT, both.data());
    for (const GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
    for (const GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
    return out;
}

void PlanRenderer::draw(const engine::TextRun& run, const std::array<float, 4>& place, float scale, float number, const float (&tone)[2],
                        const std::array<float, 9>& warp, const std::function<float(formats::Rgb, int)>& level) {
    if (!run.plan || !run.plan->ship) return;
    const auto& plan = *run.plan;
    const Drawing& d = drawing(plan);
    if (!d.count) return;
    const float ox = float(run.x) + float(run.width - kW) / 2, oy = float(run.y) + float(run.height - kH) / 2;
    const bool dots = dots_, band = plan.station && !dots_;
    const formats::Rgb cyan{0, 255, 255};   // colour of the film, band of the station
    for (const GLuint prog : {dots ? dot_prog_ : shield_prog_, line_prog_}) {
        if (prog == shield_prog_ && !plan.raised) continue;
        const auto loc = [&](const char* n) { return gl::location(prog, n); };
        gl::UseProgram(prog);
        gl::Uniform4f(loc("place"), place[0], place[1], place[2], place[3]);
        gl::UniformMatrix3fv(loc("warp"), 1, GL_FALSE, warp.data());
        gl::Uniform4f(loc("clip"), float(run.clip.x), float(run.clip.y), float(run.clip.w), float(run.clip.h));
        gl::Uniform1f(loc("number"), number);
        gl::Uniform2f(loc("alert_tone"), tone[0], tone[1]);
        gl::Uniform1f(loc("scale"), scale);
        gl::Uniform1f(loc("palette"), band ? 0 : 1);
        gl::Uniform2f(loc("origin"), ox, oy);
        const auto [zx, zy] = d.zoom;
        gl::Uniform4f(loc("fit"), zx, zy, plan.station ? float(kW) / 2 - d.box[0] * zx : 0, plan.station ? float(kH) / 2 - d.box[1] * zy : 0);
        float s[6] = {};
        for (size_t i = 0; i < 6; ++i) s[d.slot[i]] = std::max(s[d.slot[i]], plan.shields[i].level);
        gl::Uniform4f(loc("side"), s[0], s[1], s[2], s[3]);
        gl::Uniform4f(loc("box"), d.box[0], d.box[1], d.box[2], d.box[3]);
        if (prog == dot_prog_) {
            gl::Uniform1f(loc("size"), kDotSize);
            gl::Uniform1f(loc("count"), float(d.dot_count));
            gl::Uniform1f(loc("lit"), plan.lit);
            gl::Uniform2f(loc("dome"), s[4], s[5]);
            gl::Uniform1f(loc("egg"), kEgg[1]);
            gl::BindVertexArray(dot_vao_);
            gl::BindBuffer(GL_ARRAY_BUFFER, d.dots);
            for (const int i : {0, 1}) {
                gl::EnableVertexAttribArray(GLuint(i));
                gl::VertexAttribPointer(GLuint(i), 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<const void*>(size_t(i) * 3 * sizeof(float)));
            }
            gl::DrawArrays(GL_TRIANGLES, 0, d.dot_verts);
            continue;
        }
        if (prog == shield_prog_) {
            gl::Uniform2f(loc("dome"), band ? 0 : s[4], band ? 0 : s[5]);
            gl::Uniform1f(loc("pad"), float(band ? kStationPad : kPad));
            gl::Uniform1f(loc("rise"), float(plan.raised) / float(engine::TextRun::Plan::kRise));
            if (band) gl::Uniform4f(loc("area"), float(run.x), float(run.y), float(run.width), float(run.height));
            else gl::Uniform4f(loc("area"), ox, oy, float(kW), float(kH));
            const formats::Rgb tint = band ? cyan : plan.shield_color;
            gl::Uniform3f(loc("tint"), level(tint, 0), level(tint, 1), level(tint, 2));
            gl::ActiveTexture(GL_TEXTURE0);
            gl::BindTexture(GL_TEXTURE_2D, d.field);
            gl::BindVertexArray(quad_vao_);
            gl::DrawArrays(GL_TRIANGLES, 0, 6);
            continue;
        }
        for (size_t i = 0; i <= std::min(plan.sections.size(), kMaxSections); ++i) {
            const formats::Rgb c = i ? plan.sections[i - 1].color : band ? cyan : plan.base;
            gl::Uniform3f(loc(("colors[" + std::to_string(i) + "]").c_str()), level(c, 0), level(c, 1), level(c, 2));
        }
        gl::BindVertexArray(line_vao_);
        gl::BindBuffer(GL_ARRAY_BUFFER, d.lines);
        const int sizes[] = {4, 2, 3};
        for (int i = 0, at = 0; i < 3; at += sizes[i++]) {
            gl::EnableVertexAttribArray(GLuint(i));
            gl::VertexAttribPointer(GLuint(i), sizes[i], GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<const void*>(size_t(at) * sizeof(float)));
        }
        gl::DrawArrays(GL_TRIANGLES, 0, d.count);
    }
}

} // namespace sfa::remaster
