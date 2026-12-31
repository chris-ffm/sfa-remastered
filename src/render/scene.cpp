#include "render/scene.hpp"
#include "render/texmap.hpp"
#include "game/starfield.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>

namespace sfa::render {

using formats::Indexed;
using formats::Lwo;
using formats::Rgba;
using formats::Surface;

namespace {
// maximum channel values in the RGB565 frame buffer (Direct3D path under Wine)
constexpr double kRgb565Max[3] = {31.0, 63.0, 31.0};
Vec3 sub(Vec3 a, Vec3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(Vec3 a, Vec3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(Vec3 a, Vec3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec3 norm(Vec3 a) { double l = std::sqrt(dot(a, a)); return l > 0 ? Vec3{a[0] / l, a[1] / l, a[2] / l} : a; }
Vec3 apply(const Mat3& m, Vec3 v) { return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]}; }
Vec3 apply_t(const Mat3& m, Vec3 v) { return {m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]}; }

struct Proj { double x, y, z; bool ok; };

struct Context {
    const Camera& cam;
    double f;                 // focal length in pixels
    std::vector<float> z;     // depth (camera z), smaller = closer
    std::vector<uint32_t> zi; // depth of the edges in drawing mode 1 in the form of the original (0x582e90), created with the first edge
    Vec3 to_cam(Vec3 w) const {   // world point -> camera coordinates (x right, y up, z forward)
        Vec3 d = sub(w, cam.pos);
        return {cam.rot[0] * d[0] + cam.rot[3] * d[1] + cam.rot[6] * d[2],
                cam.rot[1] * d[0] + cam.rot[4] * d[1] + cam.rot[7] * d[2],
                cam.rot[2] * d[0] + cam.rot[5] * d[1] + cam.rot[8] * d[2]};
    }
    Proj project(Vec3 c) const {
        if (c[2] < 1e-3) return {0, 0, c[2], false};
        return {double(cam.width / 2) + c[0] * f / c[2], double(cam.height / 2) - c[1] * f / c[2], c[2], true};   // image centre as integer (viewer 0x466e26–0x466e3a)
    }
};

void put(Rgba& img, int x, int y, double r, double g, double b) {
    uint8_t* d = &img.data[(size_t(y) * size_t(img.width) + size_t(x)) * 4];
    d[0] = uint8_t(std::clamp(r, 0.0, 255.0)); d[1] = uint8_t(std::clamp(g, 0.0, 255.0)); d[2] = uint8_t(std::clamp(b, 0.0, 255.0)); d[3] = 255;
}

// SRCALPHA/INVSRCALPHA onto the RGB565 image, rounded; c: source colour 0 to 1
void blend_put(Rgba& img, int x, int y, const double* c, double alpha) {
    const uint8_t* dst = &img.data[(size_t(y) * size_t(img.width) + size_t(x)) * 4];
    int q[3];
    for (size_t k = 0; k < 3; ++k) {
        const double m = kRgb565Max[k];
        q[k] = int(std::lround(std::clamp(c[k] * alpha + double(std::lround(dst[k] * m / 255.0)) / m * (1 - alpha), 0.0, 1.0) * m));
    }
    put(img, x, y, double(std::lround(q[0] * 255 / 31.0)), double(std::lround(q[1] * 255 / 63.0)), double(std::lround(q[2] * 255 / 31.0)));
}

// near plane for polygon clipping (matches DustView::near / view+0x24 = 2.0)
constexpr double kNearClip = 2.0;

double cam_focal(const Camera& cam) {
    return (std::max(cam.width, cam.height) / 2.0) / std::tan(cam.fov_deg * 3.14159265358979 / 360.0);
}

// 0x582a10: field of view along the longer image side, square pixels (fx == fy)
game::DustView make_dust_view(const Camera& cam) {
    game::DustView view;
    if (cam.width != 640 || cam.height != 480 || cam.fov_deg != 60) {
        const double t = std::tan(cam.fov_deg * 3.14159265358979 / 360.0);
        if (cam.width > cam.height) {
            view.slope_x = float(t);
            view.slope_y = float(t * cam.height / cam.width);
        } else {
            view.slope_y = float(t);
            view.slope_x = float(t * cam.width / cam.height);
        }
        view.focal = float(cam_focal(cam));
    }
    return view;
}

// texel bilinear (MAG/MIN LINEAR, no mipmaps, 0x577759), texture RGB555 from the game palette (0x58d1b6), tiles repeated
std::array<double, 3> sample_bilinear(const Indexed& timg, const std::array<uint8_t, 256>& remap, const formats::Palette& pal, double u, double v) {
    const double sx = u * timg.width - 0.5, sy = v * timg.height - 0.5;
    const double fx0 = std::floor(sx), fy0 = std::floor(sy), fx = sx - fx0, fy = sy - fy0;
    std::array<double, 3> out{0, 0, 0};
    for (int j = 0; j < 4; ++j) {
        int tx = (int(fx0) + (j & 1)) % timg.width, ty = (int(fy0) + (j >> 1)) % timg.height;
        if (tx < 0) tx += timg.width;
        if (ty < 0) ty += timg.height;
        const auto& pc = pal[remap[timg.pixels[size_t(ty) * size_t(timg.width) + size_t(tx)]]];
        const double wt = ((j & 1) ? fx : 1 - fx) * ((j >> 1) ? fy : 1 - fy);
        out[0] += wt * (pc.r >> 3) / 31.0; out[1] += wt * (pc.g >> 3) / 31.0; out[2] += wt * (pc.b >> 3) / 31.0;
    }
    return out;
}

struct PolyVert { Vec3 cam; Proj pr; std::array<float, 2> uv{0.f, 0.f}; int light_raw = 0; int tr_light = 0; };

std::vector<PolyVert> clip_poly_near(const std::vector<PolyVert>& in, double near_z) {
    std::vector<PolyVert> out;
    if (in.size() < 3) return out;
    auto lerp_v = [](const PolyVert& a, const PolyVert& b, double t) -> PolyVert {
        return {{a.cam[0] + (b.cam[0] - a.cam[0]) * t, a.cam[1] + (b.cam[1] - a.cam[1]) * t, a.cam[2] + (b.cam[2] - a.cam[2]) * t},
                {},
                {float(a.uv[0] + (b.uv[0] - a.uv[0]) * t), float(a.uv[1] + (b.uv[1] - a.uv[1]) * t)},
                int(std::lround(a.light_raw + (b.light_raw - a.light_raw) * t)),
                int(std::lround(a.tr_light + (b.tr_light - a.tr_light) * t))};
    };
    for (size_t i = 0; i < in.size(); ++i) {
        const PolyVert& cur = in[i];
        const PolyVert& nxt = in[(i + 1) % in.size()];
        const bool ci = cur.cam[2] >= near_z, ni = nxt.cam[2] >= near_z;
        if (ci && ni) out.push_back(nxt);
        else if (ci && !ni) out.push_back(lerp_v(cur, nxt, (near_z - cur.cam[2]) / (nxt.cam[2] - cur.cam[2])));
        else if (!ci && ni) {
            out.push_back(lerp_v(cur, nxt, (near_z - cur.cam[2]) / (nxt.cam[2] - cur.cam[2])));
            out.push_back(nxt);
        }
    }
    return out;
}

// 0x5860d0: x0 = xmin > 0 ? xmin − 1 : 0, x1 = xmax < width − 1 ? xmax + 1 : width − 1 (y likewise), empty for x1 < x0 or y1 < y0
void mark_model(TileUpdate& tiles, const Camera& cam, const SceneModel& m, const Rgba& img) {
    const ScreenExtent e = projected_extent(cam, m);
    const int x0 = e.xmin > 0 ? e.xmin - 1 : 0, x1 = e.xmax < img.width - 1 ? e.xmax + 1 : img.width - 1;
    const int y0 = e.ymin > 0 ? e.ymin - 1 : 0, y1 = e.ymax < img.height - 1 ? e.ymax + 1 : img.height - 1;
    if (x1 >= x0 && y1 >= y0) tiles.mark_scene(x0, y0, x1, y1);
}
}

void draw_starfield(Rgba& img, const Camera& cam, game::Starfield& field, int count, bool clear_space, const formats::Palette& pal,
                    const std::vector<uint8_t>& tables, TileUpdate* tiles) {
    if (tables.size() < 32772 + 256 * 256) return;
    const double f = cam_focal(cam);
    const int white = tables[0x7fff];                                                     // Byte 0x6336cf
    auto t1 = [&](int index, int level) { return int(tables[32772 + size_t(index) * 256 + size_t(level)]); };
    auto set = [&](int x, int y, int index) {
        const formats::Rgb c = pal[size_t(index & 255)];
        uint8_t* d = &img.data[(size_t(y) * size_t(img.width) + size_t(x)) * 4];
        d[0] = c.r; d[1] = c.g; d[2] = c.b;
    };
    // 0x532000: direction only rotated (0x57af30); discarded behind the camera (forward part < 0, 0x5a7fc0) or outside the image
    auto project = [&](const std::array<float, 3>& p, int& x, int& y) {
        const Vec3 c = apply_t(cam.rot, {double(p[0]), double(p[1]), double(p[2])});
        if (c[2] <= 0.0) return false;
        x = int(std::floor(cam.width / 2.0 + c[0] * f / c[2]));
        y = int(std::floor(cam.height / 2.0 - c[1] * f / c[2]));
        return x >= 0 && x < img.width && y >= 0 && y < img.height;
    };
    auto mark = [&](int x, int y) { if (tiles) tiles->mark_scene(x, y, x, y); };
    for (int i = 0; i < std::min(count, game::kStarCount); ++i) {
        game::Star& s = field.stars[size_t(i)];
        int x = 0, y = 0;
        if (s.type == game::kStarTwinkle) {
            s.value += 4;                                                                 // 0x53260f: phase before the projection
            if (s.value >= 0x100) s.value -= 0x100;
            if (!project(s.pos, x, y)) continue;
            const int v = std::clamp(field.twinkle[s.value] + s.param, 0, 0xffff);
            s.param = v;                                                                  // 0x53271b
            if (img.data.empty()) continue;
            set(x, y, t1(white, v >> 9));
            mark(x, y);
        } else if (img.data.empty()) {
            continue;
        } else if (s.type == game::kStarFixed) {
            if (!project(s.pos, x, y)) continue;
            set(x, y, int(s.value & 0xff));                                               // only the lowest byte (0x532759)
            mark(x, y);
        } else if (s.type == game::kStarCross) {
            if (!project(s.pos, x, y)) continue;
            constexpr int kSize = 5;                                                      // [0x5d0048]
            const int x0 = x - kSize / 2, y0 = y - kSize / 2;
            const int c0 = x0 < 0 ? -x0 : 0, c1 = x0 + kSize >= img.width ? img.width - x0 : kSize;
            const int r0 = y0 < 0 ? -y0 : 0, r1 = y0 + kSize >= img.height ? img.height - y0 : kSize;
            const int base = tables[s.value & 0x7fff];                                    // T0 of the RGB555 colour
            for (int k = r0; k < r1; ++k) set(x, y0 + k, t1(base, field.cross_levels[size_t(k)] >> 9));   // vertical arm
            for (int k = c0; k < c1; ++k) set(x0 + k, y, t1(base, field.cross_levels[size_t(k)] >> 9));   // horizontal arm
            if (tiles) tiles->mark_scene(x0 + c0, y0 + r0, x0 + c1, y0 + r1);              // 0x532955 → 0x579200
        } else if (s.type == game::kStarGalaxy && clear_space) {   // 0x53296f: point above the model (draw_galaxy)
            if (!project(s.pos, x, y)) continue;
            set(x, y, white);
            mark(x, y);
        }
    }
}

std::vector<std::vector<TexVertex>> galaxy_polygons(const Camera& cam, const Lwo& mesh, const std::array<float, 3>& pos, const Mat3& rot,
                                                    const Indexed& tex) {
    const game::DustView view = make_dust_view(cam);
    const double sx = view.slope_x, sy = view.slope_y, f = view.focal;
    const Vec3 node{double(pos[0]), double(pos[1]), double(pos[2])};
    const Vec3 eye = apply_t(rot, sub(cam.pos, node));                                     // camera in the model frame
    struct Corner { Vec3 p; int u, v; };
    auto inside = [&](int plane, const Vec3& p) -> double {
        switch (plane) {
            case 0: return p[2] - double(view.near);                                       // 0x585d20
            case 1: return p[2] * sx + p[0];                                               // 0x585d60
            case 2: return p[2] * sx - p[0];                                               // 0x585d90
            case 3: return p[2] * sy - p[1];                                               // 0x585df0
            default: return p[2] * sy + p[1];                                              // 0x585dc0
        }
    };
    // limits 0x585ae8–0x585bda: right/bottom a full pixel (639/479), left/top only just above 0
    auto bound = [&](int v, int size, double slope) {
        const int c = (size / 2) << 16, half = int(slope * f * 65536.0);
        return std::clamp(v, c - half, int(uint32_t(c + half) & 0xffff0000u));
    };
    std::vector<std::vector<TexVertex>> out;
    std::vector<std::array<float, 2>> uv;
    for (const auto& pl : mesh.polys) {
        if (pl.verts.size() < 3 || pl.surface < 0 || size_t(pl.surface) >= mesh.surfaces.size()) continue;
        if (!polygon_uv(mesh.surfaces[size_t(pl.surface)], mesh, pl, uv)) continue;        // also checks the point numbers
        std::vector<Corner> poly;
        std::array<Vec3, 3> file{};
        for (size_t i = 0; i < pl.verts.size(); ++i) {
            const auto& q = mesh.points[pl.verts[i]];
            const Vec3 p{double(q[0]), double(q[1]), double(q[2])};
            if (i < 3) file[i] = p;
            poly.push_back({apply_t(cam.rot, sub(apply(rot, p), sub(cam.pos, node))),
                            int(double(uv[i][0]) * tex.width * 65536.0), int(double(uv[i][1]) * tex.height * 65536.0)});   // 0x5858d8
        }
        // 0x584d50: only if a corner lies outside, 0x585580 builds the polygon and reverses the order for bit 31 (0x584be0);
        // otherwise 0x584f40, which does run backwards but writes every corner to its own place (0x585103, 0x5852fa)
        bool clip = false;
        for (const Corner& c : poly)
            for (int plane = 0; plane < 5; ++plane) clip = clip || inside(plane, c.p) < 0;
        if (clip && dot(sub(eye, file[0]), cross(sub(file[1], file[0]), sub(file[2], file[1]))) < 0) std::reverse(poly.begin(), poly.end());
        for (int plane = 0; plane < 5 && !poly.empty(); ++plane) {                         // 0x585e10, starts with the last corner as predecessor
            std::vector<Corner> next;
            Corner prev = poly.back();
            double dp = inside(plane, prev.p);
            for (const Corner& cur : poly) {
                const double dc = inside(plane, cur.p);
                if ((dc < 0) != (dp < 0) && dc != 0) {
                    const double t = dp / (dp - dc);
                    Corner c;
                    for (size_t k = 0; k < 3; ++k) c.p[k] = double(float(prev.p[k] + (cur.p[k] - prev.p[k]) * t));
                    c.u = int(prev.u + (cur.u - prev.u) * t);
                    c.v = int(prev.v + (cur.v - prev.v) * t);
                    next.push_back(c);
                }
                if (dc >= 0) next.push_back(cur);
                prev = cur;
                dp = dc;
            }
            poly = std::move(next);
        }
        if (poly.size() < 3) continue;
        std::vector<TexVertex> r;
        for (const Corner& c : poly)
            r.push_back({bound(int(f * c.p[0] / c.p[2] * 65536.0) + ((cam.width / 2) << 16), cam.width, sx),
                         bound(int(-(f * c.p[1] / c.p[2]) * 65536.0) + ((cam.height / 2) << 16), cam.height, sy), c.u, c.v});
        out.push_back(std::move(r));
    }
    return out;
}

void draw_galaxy(Rgba& img, const Camera& cam, const Lwo& mesh, const std::array<float, 3>& pos, const Mat3& rot, const Indexed& tex,
                 const formats::Palette& pal, const std::vector<uint8_t>& tables, TileUpdate* tiles) {
    if (tex.width <= 0 || tex.height <= 0) return;
    if (tiles) {
        SceneModel m;
        m.mesh = &mesh;
        m.pos = {double(pos[0]), double(pos[1]), double(pos[2])};
        m.rot = rot;
        mark_model(*tiles, cam, m, img);
    }
    const std::array<uint8_t, 256> remap = formats::palette_remap(tex.palette, tables);
    auto draw = [&](TexVertex a, TexVertex b, TexVertex c) {
        for (TexVertex* v : {&a, &b, &c}) { v->x = (v->x + 128) >> 8; v->y = (v->y + 128) >> 8; }   // K50: grid 1/256 pixel
        auto edge = [](const TexVertex& p, const TexVertex& q, int64_t x, int64_t y) {
            return int64_t(q.x - p.x) * (y - p.y) - int64_t(q.y - p.y) * (x - p.x);
        };
        int64_t area = edge(a, b, c.x, c.y);
        if (area == 0) return;
        if (area < 0) { std::swap(b, c); area = -area; }
        // K50: sampling at the integer pixel, edge rule top-left
        auto covered = [](int64_t e, const TexVertex& p, const TexVertex& q) { return e > 0 || (e == 0 && (q.y < p.y || (q.y == p.y && q.x > p.x))); };
        const int x0 = std::max(0, std::min({a.x, b.x, c.x}) >> 8), x1 = std::min(img.width - 1, std::max({a.x, b.x, c.x}) >> 8);
        const int y0 = std::max(0, std::min({a.y, b.y, c.y}) >> 8), y1 = std::min(img.height - 1, std::max({a.y, b.y, c.y}) >> 8);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const int64_t ea = edge(b, c, x * 256, y * 256), eb = edge(c, a, x * 256, y * 256), ec = edge(a, b, x * 256, y * 256);
                if (!covered(ea, b, c) || !covered(eb, c, a) || !covered(ec, a, b)) continue;
                const double wa = double(ea) / double(area), wb = double(eb) / double(area), wc = double(ec) / double(area);
                // affine, bilinear, repeated (0x577759); texel RGB555 of the game palette (0x58d1b6)
                const double u = (a.u * wa + b.u * wb + c.u * wc) / 65536.0 - 0.5, v = (a.v * wa + b.v * wb + c.v * wc) / 65536.0 - 0.5;
                const double fu = std::floor(u), fv = std::floor(v);
                double col[3] = {0, 0, 0};
                for (int j = 0; j < 4; ++j) {
                    const int tx = ((int(fu) + (j & 1)) % tex.width + tex.width) % tex.width, ty = ((int(fv) + (j >> 1)) % tex.height + tex.height) % tex.height;
                    const formats::Rgb& pc = pal[remap[tex.pixels[size_t(ty) * size_t(tex.width) + size_t(tx)]]];
                    const double w = ((j & 1) ? u - fu : 1 - (u - fu)) * ((j >> 1) ? v - fv : 1 - (v - fv));
                    col[0] += w * (pc.r >> 3) / 31.0; col[1] += w * (pc.g >> 3) / 31.0; col[2] += w * (pc.b >> 3) / 31.0;
                }
                constexpr double kDiffuse[3] = {247 / 255.0, 251 / 255.0, 247 / 255.0};    // gdb 0xf7fbf7 at every corner (L = 0xff00)
                int q[3];
                for (size_t k = 0; k < 3; ++k) q[k] = int(col[k] * kDiffuse[k] * kRgb565Max[k]);   // K50: truncated to RGB565
                put(img, x, y, double(std::lround(q[0] * 255 / 31.0)), double(std::lround(q[1] * 255 / 63.0)), double(std::lround(q[2] * 255 / 31.0)));
            }
    };
    for (const auto& p : galaxy_polygons(cam, mesh, pos, rot, tex)) {
        size_t v[3] = {0, 1, p.size() - 1};                                                // 0x58cae0: (0, 1, n−1), (n−1, 1, 2), (n−1, 2, n−2) …
        for (size_t i = 0; i + 2 < p.size(); ++i) {
            draw(p[v[0]], p[v[1]], p[v[2]]);
            const size_t lo = v[1], hi = i % 2 == 0 ? v[2] : v[0];
            if (i % 2 == 0) { v[0] = hi; v[1] = lo; v[2] = lo + 1; }
            else { v[0] = hi; v[1] = v[2]; v[2] = hi - 1; }
        }
    }
}

int dust_project(const Camera& cam, const std::array<float, 3>& pos, float scale, const game::DustView& view, int& x, int& y, float& z) {
    std::array<float, 3> d{};
    for (size_t k = 0; k < 3; ++k) d[k] = pos[k] - float(cam.pos[k]) * scale;   // 0x531fc0, difference as float
    const Vec3 r = apply_t(cam.rot, {double(d[0]), double(d[1]), double(d[2])});   // 0x57af30
    const float cx = float(r[0]), cy = float(r[1]), cz = float(r[2]);
    z = cz;
    if (cz < view.near) return 1;
    if (cz > 23265.28f) return 2;
    if (cx > view.slope_x * cz) return 4;
    if (cx < -(view.slope_x * cz)) return 3;
    if (cy > view.slope_y * cz) return 5;
    if (cy < -(view.slope_y * cz)) return 6;
    const double f = cam_focal(cam);                                              // 0x582e90 (16.16, >> 16)
    x = int(std::floor(cam.width / 2.0 + double(cx) * f / double(cz)));
    y = int(std::floor(cam.height / 2.0 - double(cy) * f / double(cz)));
    if (x < 0) return 3;
    if (x >= cam.width) return 4;
    if (y < 0) return 7;
    if (y >= cam.height) return 8;
    return 0;
}

namespace {
using Vec3f = std::array<float, 3>;
// 0x531fc0 + 0x57af30: dust space → camera frame, every component as float
Vec3f dust_to_cam(const Camera& cam, const Vec3f& pos, float scale) {
    Vec3 d{};
    for (size_t k = 0; k < 3; ++k) d[k] = double(pos[k] - float(cam.pos[k]) * scale);
    const Vec3 r = apply_t(cam.rot, d);
    return {float(r[0]), float(r[1]), float(r[2])};
}

// 0x582cd0: position relative to the view frustum (0x587630 evaluates only these bits, mask 0x7e000000)
enum : unsigned { kNear = 0x4000000, kFar = 0x2000000, kLeft = 0x40000000, kRight = 0x20000000, kTop = 0x10000000, kBottom = 0x8000000 };
unsigned cone_code(const Vec3f& p, const game::DustView& v) {
    unsigned c = 0;
    if (p[2] < v.near) c |= kNear;
    if (p[2] > v.line_far) c |= kFar;
    const double sx = double(v.slope_x) * p[2], sy = double(v.slope_y) * p[2];
    if (p[0] > sx) c |= kRight;
    if (p[0] < -sx) c |= kLeft;
    if (p[1] > sy) c |= kTop;
    if (p[1] < -sy) c |= kBottom;
    return c;
}

// 0x5874f0: move p to the plane z = plane in the direction of other; return value negative if it moves towards other
float clip_z(Vec3f& p, const Vec3f& other, float plane) {
    const double dz = double(other[2]) - p[2];
    if (dz == 0) return 0;
    const float t = float((double(p[2]) - plane) / dz);
    p[0] = float(p[0] - double(t) * (double(other[0]) - p[0]));
    p[1] = float(p[1] - double(t) * (double(other[1]) - p[1]));
    p[2] = plane;
    return t;
}

// 0x5873e0: move p to the side plane z · slope + p[axis] = 0
float clip_side(Vec3f& p, const Vec3f& other, float slope, size_t axis) {
    const double d[3] = {double(other[0]) - p[0], double(other[1]) - p[1], double(other[2]) - p[2]};
    const double den = d[2] * slope + d[axis];
    if (den == 0) return 0;
    const float t = float((double(p[2]) * slope + p[axis]) / den);
    for (size_t k = 0; k < 3; ++k) p[k] = float(p[k] - double(t) * d[k]);
    return t;
}

// One end from 0x587630: planes in the order of the original, after every cut update the colour and determine the position anew
void clip_end(Vec3f& p, Vec3f& col, const Vec3f& other, const Vec3f& other_col, unsigned& code, const game::DustView& v) {
    for (unsigned bit : {kNear, kFar, kLeft, kRight, kTop, kBottom}) {
        if (!(code & bit)) continue;
        float t = 0;
        switch (bit) {
        case kNear: t = clip_z(p, other, v.near); break;
        case kFar: t = clip_z(p, other, v.line_far); break;
        case kLeft: t = clip_side(p, other, v.slope_x, 0); break;
        case kRight: t = clip_side(p, other, -v.slope_x, 0); break;
        case kTop: t = clip_side(p, other, -v.slope_y, 1); break;
        default: t = clip_side(p, other, v.slope_y, 1); break;
        }
        for (size_t k = 0; k < 3; ++k) col[k] = float(col[k] - (double(other_col[k]) - col[k]) * t);
        code = cone_code(p, v);
    }
}

// 0x589b40: clipping in the image (16.16). Deltas computed once, one edge bit per pass (0x588770) in the order 8, 4, 2, 1.
bool clip_screen(LineVertex& a, LineVertex& b, int width, int height) {
    const int xmax = (width - 1) << 16, ymax = (height - 1) << 16;
    auto outcode = [&](const LineVertex& v) { return (v.y > ymax ? 8 : v.y < 0 ? 4 : 0) | (v.x > xmax ? 2 : v.x < 0 ? 1 : 0); };
    int ca = outcode(a), cb = outcode(b);
    const int64_t dx = int64_t(b.x) - a.x, dy = int64_t(b.y) - a.y;
    const std::array<int, 3> dc{b.c[0] - a.c[0], b.c[1] - a.c[1], b.c[2] - a.c[2]};
    const double dd = b.depth - a.depth;
    while (ca | cb) {
        if (ca & cb) return false;
        const int code = ca ? ca : cb;
        LineVertex n;
        int64_t t = 0;
        if (code & 12) {
            n.y = code & 8 ? ymax : 0;
            t = (int64_t(n.y) - a.y) * 65536 / dy;
            n.x = int(a.x + ((dx * t) >> 16));
        } else {
            n.x = code & 2 ? xmax : 0;
            t = (int64_t(n.x) - a.x) * 65536 / dx;
            n.y = int(a.y + ((dy * t) >> 16));
        }
        for (size_t k = 0; k < 3; ++k) n.c[k] = a.c[k] + (dc[k] * int(t) >> 16);
        n.depth = a.depth + dd * double(t) / 65536.0;
        if (code == ca) { a = n; ca = outcode(a); }
        else { b = n; cb = outcode(b); }
    }
    return true;
}

// Direct3D line (0x5784a0, Gouraud, same depth rhw at both ends, so the colour is linear in the image): corner colour = 5 bits << 3, image RGB565
// truncated. One point per step of the major axis, sampled at the pixel centre, far end open (approved assumption K49).
// Fog (0x578556 → 0x578320): alpha per vertex 255 − 192 · (depth − 0.5) / 0.5 (truncated), linear in between towards the fog colour.
void draw_line(Rgba& img, const LineVertex& a, const LineVertex& b, const SceneLight::Fog& fog) {
    auto fog_at = [&](const LineVertex& v) {
        return fog.enabled ? -int(-double(fog.max_alpha) * 255.0 * std::clamp((v.depth - 0.5) / 0.5, 0.0, 1.0)) / 255.0 : 0.0;
    };
    const double fa = fog_at(a), fb = fog_at(b);
    const double ax = a.x / 65536.0, ay = a.y / 65536.0, bx = b.x / 65536.0, by = b.y / 65536.0;
    const bool xmajor = std::fabs(bx - ax) >= std::fabs(by - ay);
    const double m0 = xmajor ? ax : ay, m1 = xmajor ? bx : by, n0 = xmajor ? ay : ax, n1 = xmajor ? by : bx;
    if (m0 == m1) return;
    const int first = int(std::ceil(std::min(m0, m1) - 0.5)), end = int(std::ceil(std::max(m0, m1) - 0.5));
    for (int m = first; m < end; ++m) {
        const double t = (m + 0.5 - m0) / (m1 - m0);
        const int n = int(std::floor(n0 + t * (n1 - n0)));
        const int x = xmajor ? m : n, y = xmajor ? n : m;
        if (x < 0 || y < 0 || x >= img.width || y >= img.height) continue;
        std::array<uint8_t, 3> c{};
        for (size_t k = 0; k < 3; ++k) {
            const double ff = fa + t * (fb - fa);
            c[k] = uint8_t((a.c[k] + t * (b.c[k] - a.c[k])) * 8.0 * (1.0 - ff) + fog.color[k] * ff);
        }
        const int q = to_rgb565(c[0], c[1], c[2]);
        put(img, x, y, double(std::lround((q >> 11) * 255 / 31.0)), double(std::lround((q >> 5 & 63) * 255 / 63.0)), double(std::lround((q & 31) * 255 / 31.0)));
    }
}
}

void edge_interp(int32_t a, int32_t b, int pixel, int32_t va, int32_t vb, int32_t& value, int32_t& step) {
    const int32_t d = int32_t(uint32_t(b) - uint32_t(a));
    const int32_t off = int32_t(uint32_t(pixel) * 65536u - uint32_t(a) + 0x8000u);   // offset to the pixel centre
    const int32_t dv = int32_t(uint32_t(vb) - uint32_t(va));
    auto mul = [](int64_t x, int64_t y) { return int32_t(uint32_t(uint64_t((x * y) >> 16))); };   // imul + shrd 16
    step = 0;
    if (std::abs(int64_t(d)) < 0x10000) {   // below one pixel: no step, from 0x100 on only the initial offset
        const int32_t t = std::abs(int64_t(d)) > 0xff ? int32_t((int64_t(off) * 65536) / int64_t(d)) : 0;
        value = int32_t(uint32_t(va) + uint32_t(mul(t, dv)));
    } else {
        const int32_t inv = int32_t(int64_t(0x100000000LL) / int64_t(d));
        step = mul(dv, inv);
        value = int32_t(uint32_t(va) + uint32_t(mul(off, step)));
    }
}

uint32_t depth_int(double cz) {   // 0x582e90
    const int32_t z = int32_t(uint32_t(uint64_t(int64_t((1.0 / 128.0 - 1.0 / cz) * 4194176.0 * 65536.0))));
    return z < 0 ? 0u : uint32_t(z);
}

namespace {
// Edge of drawing mode 1, software path (0x587f60 → 0x58a160, device without Direct3D: 0x577810 = 0; proven by the colour levels in the original image,
// which match the levels of T1 exactly). Integer arithmetic like the original:
// - vertices like the projection 0x582e90: x, y = ftol(±f·c/z · 65536) + centre << 16, z = ftol((1/128 − 1/z) · 4194176 · 65536), at least 0.
// - 0x587f60: the start is the vertex with the smaller y (16.16), the first one on a tie.
// - 0x5882d0: clipping at the image (clip_screen); depth and light of the ends stay unchanged.
// - 0x58a160: Bresenham over the ends >> 16 including both end points, x major axis only for |dy| < |dx|. Depth and light run in 16.16 from
//   the start (x axis 0x594e20, y axis 0x594490): offset to the pixel centre (start pixel << 16 − start + 0x8000), step (d · (2^32 / length)) >> 16;
//   no step below one pixel of length, from 0x100 on only the initial offset (offset << 16) / length. Light at the start > 0x20000 → 0x1fd70, < 0 → 0,
//   per pixel < 0 → 0 and ≥ 0x20000 → 0x1fd70 (the running value is replaced). Pixel = T1[colour·256 + (light >> 9)] only for z < buffer
//   (unsigned), then buffer = z (0x58a35c–0x58a37c).

void outline_edge(Rgba& img, std::vector<float>& zbuf, std::vector<uint32_t>& zi, Proj a, Proj b, int la, int lb, int color,
                  const std::vector<uint8_t>& tab, const formats::Palette& pal) {
    const int w = img.width, h = img.height;
    if (zi.size() != zbuf.size()) {   // first edge: bring the depth buffer into the form of the original
        zi.resize(zbuf.size());
        for (size_t i = 0; i < zbuf.size(); ++i) zi[i] = zbuf[i] >= std::numeric_limits<float>::max() ? 0xffffffffu : depth_int(double(zbuf[i]));
    }
    struct V { int32_t x, y; uint32_t z; int32_t l; };
    auto vert = [&](const Proj& p, int l) {
        return V{int32_t((p.x - double(w / 2)) * 65536.0) + ((w / 2) << 16), int32_t((p.y - double(h / 2)) * 65536.0) + ((h / 2) << 16),
                 depth_int(p.z), l};
    };
    V s = vert(a, la), e = vert(b, lb);
    if (s.y > e.y) std::swap(s, e);   // 0x587fad–0x587fc1
    LineVertex cs, ce;
    cs.x = s.x; cs.y = s.y; ce.x = e.x; ce.y = e.y;
    if (!clip_screen(cs, ce, w, h)) return;
    s.x = cs.x; s.y = cs.y; e.x = ce.x; e.y = ce.y;
    int px = s.x >> 16, py = s.y >> 16;
    const int ex = e.x >> 16, ey = e.y >> 16;
    const int adx = std::abs(ex - px), ady = std::abs(ey - py), sx = ex - px < 0 ? -1 : 1, sy = ey - py < 0 ? -1 : 1;
    const bool xmajor = ady < adx;
    // 0x594e20 / 0x594490: initial values and steps along the major axis (light clamped afterwards)
    int32_t zv = 0, zs = 0, l = 0, ls = 0;
    edge_interp(xmajor ? s.x : s.y, xmajor ? e.x : e.y, xmajor ? px : py, int32_t(s.z), int32_t(e.z), zv, zs);
    edge_interp(xmajor ? s.x : s.y, xmajor ? e.x : e.y, xmajor ? px : py, s.l, e.l, l, ls);
    uint32_t z = uint32_t(zv);
    if (l > 0x20000) l = 0x1fd70;
    else if (l < 0) l = 0;
    if ((xmajor ? sx : sy) < 0) { zs = -zs; ls = -ls; }
    int err = xmajor ? 2 * ady - adx : 2 * adx - ady;
    for (;;) {
        if (l < 0) l = 0;
        if (l >= 0x20000) l = 0x1fd70;
        const size_t idx = size_t(py) * size_t(w) + size_t(px);
        if (z < zi[idx]) {
            const formats::Rgb c = pal[tab[size_t(32772 + color * 256 + (l >> 9))]];
            put(img, px, py, double(std::lround((c.r >> 3) * 255 / 31.0)), double(std::lround((c.g >> 2) * 255 / 63.0)),
                double(std::lround((c.b >> 3) * 255 / 31.0)));
            zi[idx] = z;
            zbuf[idx] = float(1.0 / (1.0 / 128.0 - double(z) / (4194176.0 * 65536.0)));   // camera z for the other drawing routines
        }
        if (xmajor) {
            if (px == ex) break;
            if (err >= 0) { err -= 2 * adx; py += sy; }
            px += sx; err += 2 * ady;
        } else {
            if (py == ey) break;
            if (err >= 0) { err -= 2 * ady; px += sx; }
            py += sy; err += 2 * adx;
        }
        z += uint32_t(zs);
        l += ls;
    }
}
}

// Software path of the faces (device without Direct3D, e.g. navigation map): triangles 0x582f20 (Gouraud, routine 0x5844d0) and 0x583520
// (flat, routine 0x584810) on corners in 16.16 (x, y), depth 0x582e90 (depth_int) and light +0x64.
struct SoftVert { int32_t x, y; uint32_t z; int32_t l; };

namespace {
int32_t mul16(int32_t a, int32_t b) { return int32_t(uint32_t(uint64_t((int64_t(a) * int64_t(b)) >> 16))); }
int32_t ftol32(long double v) { return int32_t(uint32_t(uint64_t(int64_t(v)))); }   // __ftol 0x596b58: fistp qword, eax

// Edge 0x594730: values in line row (pixel centre) and steps per line for x, z and light; light at the start > 0x20000 → 0x1fd70, < 0 → 0
// the 32-bit registers of the original wrap around when advancing; added as unsigned, otherwise undefined in C++
int32_t add32(int32_t v, int32_t d) { return int32_t(uint32_t(v) + uint32_t(d)); }
struct SoftEdge { int32_t x = 0, z = 0, l = 0, dx = 0, dz = 0, dl = 0; };
SoftEdge soft_edge(const SoftVert& t, const SoftVert& b, int row) {
    SoftEdge e;
    edge_interp(t.y, b.y, row, t.x, b.x, e.x, e.dx);
    edge_interp(t.y, b.y, row, int32_t(t.z), int32_t(b.z), e.z, e.dz);
    edge_interp(t.y, b.y, row, t.l, b.l, e.l, e.dl);
    if (e.l > 0x20000) e.l = 0x1fd70;
    else if (e.l < 0) e.l = 0;
    return e;
}

// Target of the spans: 8-bit pixel as a palette colour into the RGB image (channels reduced to 5/6/5 bits like the lines) and integer depth buffer;
// the float buffer receives camera z for the other drawing routines (transparent faces)
struct SoftTarget { Rgba& img; std::vector<float>& zbuf; std::vector<uint32_t>& zi; const std::vector<uint8_t>& tab; const formats::Palette& pal; };
void soft_put(SoftTarget& t, int x, int y, uint8_t index, uint32_t z) {
    t.zi[size_t(y) * size_t(t.img.width) + size_t(x)] = z;
    t.zbuf[size_t(y) * size_t(t.img.width) + size_t(x)] = float(1.0 / (1.0 / 128.0 - double(z) / (4194176.0 * 65536.0)));
    const formats::Rgb c = t.pal[index];
    put(t.img, x, y, double(std::lround((c.r >> 3) * 255 / 31.0)), double(std::lround((c.g >> 2) * 255 / 63.0)), double(std::lround((c.b >> 3) * 255 / 31.0)));
}

// Triangle skeleton of both triangles (0x582f20/0x583520): corners sorted by y (16.16), lines (y + 0x8000) >> 16, long edge top → bottom,
// short one top → middle, then middle → bottom; left/right per section after the x of its first line
template <class Span>
void soft_triangle(SoftTarget& t, SoftVert a, SoftVert b, SoftVert c, Span&& span) {
    if (c.y < a.y) std::swap(a, c);
    if (b.y < a.y) std::swap(a, b);
    if (c.y < b.y) std::swap(b, c);
    const int w = t.img.width, h = t.img.height;
    int row = (a.y + 0x8000) >> 16;
    if (row >= h) return;
    if (row < 0) row = 0;
    const int bot_row = (c.y + 0x8000) >> 16;
    int mid_row = (b.y + 0x8000) >> 16;
    SoftEdge lng, sht;
    if (bot_row > row) lng = soft_edge(a, c, row);
    if (mid_row > row) sht = soft_edge(a, b, row);
    auto run = [&](int end) {
        end = std::min(end, h);
        const bool long_left = sht.x > lng.x;
        for (; row < end; ++row) {
            span(row, long_left ? lng : sht, long_left ? sht : lng, w);
            for (SoftEdge* e : {&lng, &sht}) { e->x = add32(e->x, e->dx); e->z = add32(e->z, e->dz); e->l = add32(e->l, e->dl); }
        }
    };
    run(std::min(mid_row, bot_row));
    if (row >= h) return;
    if (bot_row > row && mid_row <= row) {   // 0x58337d: middle → bottom as the short edge
        mid_row = bot_row;
        if (mid_row > row) sht = soft_edge(b, c, row);
    }
    run(std::min(mid_row, bot_row));
}

// Plane of the triangle like 0x582f20/0x583520: slope per pixel in x = ((v_m − v_o)·dy_u − (v_u − v_o)·dy_m) / denominator · 65536,
// dy and denominator stored as float, the rest in x87 precision; denominator 0 → nothing
bool soft_gradient(const SoftVert& top, const SoftVert& mid, const SoftVert& bot, float& den, float& f50, float& f54) {
    f50 = float((long double)(bot.y - top.y) * (1.0L / 65536.0L));
    f54 = float((long double)(mid.y - top.y) * (1.0L / 65536.0L));
    const long double d = (long double)(mid.x - top.x) * (1.0L / 65536.0L) * f50 - (long double)(bot.x - top.x) * (1.0L / 65536.0L) * f54;
    den = float(d);
    return d != 0.0L;
}
int32_t soft_slope(int32_t vt, int32_t vm, int32_t vb, float den, float f50, float f54) {
    const long double n = (long double)int32_t(uint32_t(vm) - uint32_t(vt)) * (1.0L / 65536.0L) * f50
                        - (long double)int32_t(uint32_t(vb) - uint32_t(vt)) * (1.0L / 65536.0L) * f54;
    return ftol32(n / den * 65536.0L);
}
void soft_sorted(SoftVert& a, SoftVert& b, SoftVert& c) {
    if (c.y < a.y) std::swap(a, c);
    if (b.y < a.y) std::swap(a, b);
    if (c.y < b.y) std::swap(b, c);
}

// 0x583520 → span 0x5950e0: x from (L + 0xffff) >> 16 (≥ 0) to R >> 16 (< width), z from the first pixel on, pixel = colour for z < buffer
void soft_flat(SoftTarget& t, SoftVert a, SoftVert b, SoftVert c, uint8_t color) {
    SoftVert o = a, m = b, u = c;
    soft_sorted(o, m, u);
    float den, f50, f54;
    if (!soft_gradient(o, m, u, den, f50, f54)) return;
    const int32_t dz = soft_slope(int32_t(o.z), int32_t(m.z), int32_t(u.z), den, f50, f54);
    soft_triangle(t, a, b, c, [&](int y, const SoftEdge& l, const SoftEdge& r, int w) {
        const int x0 = std::max((l.x + 0xffff) >> 16, 0), x1 = std::min(r.x >> 16, w - 1);
        if (x0 > x1) return;
        uint32_t z = uint32_t(l.z + mul16(dz, int32_t(uint32_t(x0) << 16) - l.x));
        for (int x = x0; x <= x1; ++x, z += uint32_t(dz)) {
            if (z < t.zi[size_t(y) * size_t(w) + size_t(x)]) soft_put(t, x, y, color, z);
        }
    });
}

// 0x582f20 → span 0x5951e0: z and light from the first pixel on (only if the span is longer than one pixel), light dithered with the
// 4 x 4 pattern 0x5d6af8 ([0x5d6b8c] = 1) and clamped to 0 from below after every step; pixel = T1[colour · 256 + (light >> 9)]
void soft_gouraud(SoftTarget& t, SoftVert a, SoftVert b, SoftVert c, uint8_t color) {
    static constexpr int32_t kDither[4][4] = {{-2048, 0, -1536, 512}, {1024, -1024, 1536, -512}, {-1280, 768, -1792, 256}, {1792, -256, 1280, -768}};
    SoftVert o = a, m = b, u = c;
    soft_sorted(o, m, u);
    float den, f50, f54;
    if (!soft_gradient(o, m, u, den, f50, f54)) return;
    const int32_t dz = soft_slope(int32_t(o.z), int32_t(m.z), int32_t(u.z), den, f50, f54);
    const int32_t dl = soft_slope(o.l, m.l, u.l, den, f50, f54);
    soft_triangle(t, a, b, c, [&](int y, const SoftEdge& le, const SoftEdge& re, int w) {
        const int x0 = std::max((le.x + 0xffff) >> 16, 0), x1 = std::min(re.x >> 16, w - 1);
        if (x0 > x1) return;
        uint32_t z = uint32_t(le.z);
        int32_t l = le.l;
        if (x0 < x1) {
            const int32_t off = int32_t(uint32_t(x0) << 16) - le.x;
            z += uint32_t(mul16(off, dz));
            l += mul16(off, dl);
        }
        const int32_t* d = kDither[y & 3];
        l += d[x0 & 3];
        for (int x = x0; x <= x1; ++x) {
            if (z < t.zi[size_t(y) * size_t(w) + size_t(x)]) {
                const long i = 32772L + long(color) * 256 + long(l >> 9);   // the light at the start of the span can be below 0 because of the dithering
                soft_put(t, x, y, i >= 0 && size_t(i) < t.tab.size() ? t.tab[size_t(i)] : 0, z);
            }
            l += dl + d[(x + 1) & 3] - d[x & 3];
            if (l < 0) l = 0;
            z += uint32_t(dz);
        }
    });
}

// Blend queue in the software path (0x591130 → 0x592980 → 0x593980, span 0x5922a0). Blend table 0x54f080 per polygon colour c, row
// k = (light · 8) >> 16: k = 0 target unchanged, 1..7 T0[(k·C + (7 − k)·Z) / 7] per channel (5 bits, C colour, Z target pixel), 8..15
// T1[c · 256 + (((k − 8) · 0x10000 / 7 + 0xffff) >> 9)].
uint8_t trans_mix(const SoftTarget& t, int color, int row, int x, int y, bool& keep) {
    keep = row <= 0;   // row 0 (and below: memory before the table in the original) leaves the target as it is
    if (keep) return 0;
    if (row >= 8) {
        const size_t i = 32772 + size_t(color) * 256 + size_t((((row - 8) * 0x10000) / 7 + 0xffff) >> 9);
        return i < t.tab.size() ? t.tab[i] : 0;
    }
    const size_t o = (size_t(y) * size_t(t.img.width) + size_t(x)) * 4;
    const int zr = int(std::lround(t.img.data[o] * 31 / 255.0)), zg = int(std::lround(t.img.data[o + 1] * 63 / 255.0)) >> 1,
              zb = int(std::lround(t.img.data[o + 2] * 31 / 255.0));   // target pixel back to the 5 bits of the palette (6-bit value >> 1)
    const formats::Rgb c = t.pal[size_t(color)];
    const int cr = c.r >> 3, cg = c.g >> 3, cb = c.b >> 3;
    return t.tab[size_t(((row * cr + (7 - row) * zr) / 7) << 10 | ((row * cg + (7 - row) * zg) / 7) << 5 | ((row * cb + (7 - row) * zb) / 7))];
}

// Edge 0x594000: like 0x594730, but below one pixel of height the step has the factor ±1.0 (instead of none) and the light is not clamped
SoftEdge trans_edge(const SoftVert& t, const SoftVert& b, int row) {
    SoftEdge e;
    const int32_t dy = int32_t(uint32_t(b.y) - uint32_t(t.y));
    const int32_t inv = std::abs(int64_t(dy)) < 0x10000 ? (dy < 0 ? -0x10000 : 0x10000) : int32_t(int64_t(0x100000000LL) / int64_t(dy));
    const int32_t off = int32_t(uint32_t(row) * 65536u - uint32_t(t.y) + 0x8000u);
    e.dx = mul16(int32_t(uint32_t(b.x) - uint32_t(t.x)), inv);
    e.dz = mul16(int32_t(b.z - t.z), inv);
    e.dl = mul16(int32_t(uint32_t(b.l) - uint32_t(t.l)), inv);
    e.x = int32_t(uint32_t(t.x) + uint32_t(mul16(off, e.dx)));
    e.z = int32_t(t.z + uint32_t(mul16(off, e.dz)));
    e.l = int32_t(uint32_t(t.l) + uint32_t(mul16(off, e.dl)));
    return e;
}

// 0x593980: skeleton like 0x582f20 with edge 0x594000; denominator as double, set to ±1 between −1 and 1 (excluding 0) (0x593ac9–0x593af1);
// span 0x5922a0: light at the start clamped to 0..0x1ffff, · 8, dither pattern 0x5d6af8 >> 11, in odd frames ([0x5d6adc] bit 0) combined with
// 0xffff8000; clamped to 0..0xfffff after every step
void soft_trans(SoftTarget& t, SoftVert a, SoftVert b, SoftVert c, int color, bool odd) {
    static constexpr int32_t kDither[4][4] = {{-0x8000, 0, -0x6000, 0x2000}, {0x4000, -0x4000, 0x6000, -0x2000}, {-0x5000, 0x3000, -0x7000, 0x1000}, {0x7000, -0x1000, 0x5000, -0x3000}};
    SoftVert o = a, m = b, u = c;
    soft_sorted(o, m, u);
    const long double k = 1.0L / 65536.0L;
    const float qdy = float((long double)(u.y - o.y) * k);
    const long double pdy = (long double)(m.y - o.y) * k;
    const long double d = (long double)(m.x - o.x) * k * qdy - (long double)(u.x - o.x) * k * pdy;
    if (d == 0.0L) return;
    double den = double(d);
    if (den > -1.0 && den < 1.0) den = std::fabs(den) / den;
    auto slope = [&](int32_t vt, int32_t vm, int32_t vb) {
        const long double n = (long double)int32_t(uint32_t(vm) - uint32_t(vt)) * k * qdy - (long double)int32_t(uint32_t(vb) - uint32_t(vt)) * k * pdy;
        return ftol32(n / den * 65536.0L);
    };
    const int32_t dz = slope(int32_t(o.z), int32_t(m.z), int32_t(u.z)), dl = slope(o.l, m.l, u.l);
    // skeleton like soft_triangle, only with the edge 0x594000
    const int w = t.img.width, h = t.img.height;
    int row = (o.y + 0x8000) >> 16;
    if (row >= h) return;
    if (row < 0) row = 0;
    const int bot_row = (u.y + 0x8000) >> 16;
    int mid_row = (m.y + 0x8000) >> 16;
    SoftEdge lng, sht;
    if (bot_row > row) lng = trans_edge(o, u, row);
    if (mid_row > row) sht = trans_edge(o, m, row);
    auto span = [&](int y, const SoftEdge& le, const SoftEdge& re) {
        const int x0 = std::max((le.x + 0xffff) >> 16, 0), x1 = std::min(re.x >> 16, w - 1);
        if (x0 > x1) return;
        uint32_t z = uint32_t(le.z);
        int32_t l = le.l;
        if (x0 < x1) {
            const int32_t off = int32_t(uint32_t(x0) << 16) - le.x;
            z += uint32_t(mul16(off, dz));
            l += mul16(off, dl);
        }
        l = l < 0 ? 0 : l > 0x20000 ? 0x1ffff : l;
        auto dith = [&](int x) { const int32_t v = kDither[y & 3][x & 3]; return odd ? int32_t(uint32_t(v) ^ 0xffff8000u) : v; };
        int32_t v = l * 8 + dith(x0);
        for (int x = x0;; ++x) {
            const size_t zi = size_t(y) * size_t(w) + size_t(x);
            if (z < t.zi[zi]) {
                bool keep = false;
                const uint8_t idx = trans_mix(t, color, v >> 16, x, y, keep);
                if (keep) { t.zi[zi] = z; t.zbuf[zi] = float(1.0 / (1.0 / 128.0 - double(z) / (4194176.0 * 65536.0))); }
                else soft_put(t, x, y, idx, z);
            }
            if (x + 1 > x1) break;
            z += uint32_t(dz);
            v += dl * 8 + dith(x + 1) - dith(x);
            v = v < 0 ? 0 : v > 0xfffff ? 0xfffff : v;
        }
    };
    auto run = [&](int end) {
        end = std::min(end, h);
        const bool long_left = sht.x > lng.x;
        for (; row < end; ++row) {
            span(row, long_left ? lng : sht, long_left ? sht : lng);
            for (SoftEdge* e : {&lng, &sht}) { e->x = add32(e->x, e->dx); e->z = add32(e->z, e->dz); e->l = add32(e->l, e->dl); }
        }
    };
    run(std::min(mid_row, bot_row));
    if (row >= h) return;
    if (bot_row > row && mid_row <= row) {
        mid_row = bot_row;
        if (mid_row > row) sht = trans_edge(m, u, row);
    }
    run(std::min(mid_row, bot_row));
}

// Decomposition by the routines 0x584810/0x5844d0: strips zigzagging from both ends, (v[n−1], v[0], v[1]), (v[n−1], v[1], v[2]),
// (v[n−2], v[n−1], v[2]), (v[n−2], v[2], v[3]), …
template <class Tri>
void soft_strip(const std::vector<SoftVert>& v, Tri&& tri) {
    int hi = int(v.size()) - 1, lo = 0, next = 1;
    if (hi == 1) return;
    int top = hi;
    for (;;) {
        tri(v[size_t(top)], v[size_t(lo)], v[size_t(next)]);
        lo = next; ++next;
        if (hi == next) return;
        tri(v[size_t(top)], v[size_t(lo)], v[size_t(next)]);
        lo = top; --hi; top = hi;
        if (hi == next) return;
    }
}
}

bool dust_line(const Camera& cam, const game::DustView& view, std::array<float, 3> a, std::array<float, 3> b, int index_a, int index_b,
               const formats::Palette& pal, const std::vector<uint8_t>& tables, LineVertex& out_a, LineVertex& out_b) {
    unsigned ca = cone_code(a, view), cb = cone_code(b, view);
    if (ca & cb) return false;
    auto rgb5 = [&](int i) { const formats::Rgb c = pal[size_t(i & 255)]; return Vec3f{float(c.r >> 3), float(c.g >> 3), float(c.b >> 3)}; };   // 0x54e720
    Vec3f col_a = rgb5(index_a), col_b = rgb5(index_b);
    clip_end(a, col_a, b, col_b, ca, view);   // 0x587a7f: after this A stands clipped in 0x653d40 …
    clip_end(b, col_b, a, col_a, cb, view);   // … and B is clipped against this A (0x587abc)
    if (ca & cb) return false;
    const double f = view.focal;
    auto vertex = [&](const Vec3f& p, const Vec3f& col) {
        LineVertex v;
        const double inv = 1.0 / p[2];                                           // 0x582e90
        v.x = int(f * p[0] * inv * 65536.0) + ((cam.width / 2) << 16);
        v.y = int(-(f * p[1] * inv) * 65536.0) + ((cam.height / 2) << 16);
        const size_t t0 = size_t(int(col[0]) << 10 | int(col[1]) << 5 | int(col[2])) & 0x7fff;   // through the palette (0x587d7e ff.)
        const Vec3f q = rgb5(tables[t0]);
        v.c = {int(q[0]), int(q[1]), int(q[2])};
        v.depth = std::max(0.0, 1.0 - 128.0 * inv);                              // (1/128 − 1/z) · 4194176 · 65536 · 2^-31 (0x582ee1, 0x5891ef)
        return v;
    };
    out_a = vertex(a, col_a);
    out_b = vertex(b, col_b);
    return clip_screen(out_a, out_b, cam.width, cam.height);
}

bool map_line(const game::DustView& view, int width, int height, std::array<float, 3> a, std::array<float, 3> b, LineVertex& out_a, LineVertex& out_b) {
    unsigned ca = cone_code(a, view), cb = cone_code(b, view);
    if (ca & cb) return false;
    Vec3f col_a{}, col_b{};   // without a colour gradient (0x586f60 draws in one colour)
    clip_end(a, col_a, b, col_b, ca, view);
    clip_end(b, col_b, a, col_a, cb, view);
    if (ca & cb) return false;
    const double f = view.focal;
    auto vertex = [&](const Vec3f& p) {
        LineVertex v;
        const double inv = 1.0 / p[2];   // 0x582e90: ftol (truncated) + centre << 16
        v.x = int(f * p[0] * inv * 65536.0) + ((width / 2) << 16);
        v.y = int(-(f * p[1] * inv) * 65536.0) + ((height / 2) << 16);
        return v;
    };
    out_a = vertex(a);
    out_b = vertex(b);
    // 0x587f60 sorts before 0x58a160 → 0x5882d0: the clipping at the image starts from the end with the smaller y (deltas once, rounding per end)
    if (out_a.y > out_b.y) std::swap(out_a, out_b);
    return clip_screen(out_a, out_b, width, height);
}

void map_line_pixels(LineVertex a, LineVertex b, const std::function<void(int, int)>& plot) {
    if (a.y > b.y) std::swap(a, b);   // 0x587fad–0x587fc1
    int px = a.x >> 16, py = a.y >> 16;
    const int ex = b.x >> 16, ey = b.y >> 16;
    const int dx = std::abs(ex - px), dy = std::abs(ey - py), sx = ex < px ? -1 : 1, sy = ey < py ? -1 : 1;
    if (dy < dx) {
        for (int e = 2 * dy - dx;; e += 2 * dy, px += sx) {
            plot(px, py);
            if (px == ex) break;
            if (e >= 0) { e -= 2 * dx; py += sy; }
        }
    } else {
        for (int e = 2 * dx - dy;; e += 2 * dx, py += sy) {
            plot(px, py);
            if (py == ey) break;
            if (e >= 0) { e -= 2 * dy; px += sx; }
        }
    }
}

void draw_dust(Rgba& img, const Camera& cam, game::Starfield& field, const DustViewer& viewer, const formats::Palette& pal,
               const std::vector<uint8_t>& tables, const std::function<int()>& rand, TileUpdate* tiles) {
    if (field.dust_count <= 0) return;
    if (viewer.ship < 0) { field.dust_ship = -1; field.dust_warp = false; return; }   // 0x53302c
    // warp has just ended: convert the position from world · 0.04 to world · 9 (+ camera · 8.96) so that the particles stay where they were
    const bool rebase = viewer.ship == field.dust_ship && !viewer.warp && field.dust_warp;
    field.dust_ship = viewer.ship;
    field.dust_warp = viewer.warp;
    const float scale = viewer.warp ? game::kDustScaleWarp : game::kDustScale;
    const game::DustView view = make_dust_view(cam);
    game::DustView line_view = view;                                                   // streaks: far plane of the view (+0x28), 4000 in the nebula (0x538080)
    if (viewer.fog.enabled) line_view.line_far = viewer.fog.far_clip;
    if (tables.size() < 32772 + 256 * 256) return;
    const int base = tables[0x529f];                                                   // Byte 0x63096f: RGB555 (20, 20, 31)
    auto set = [&](int px, int py, int index) {
        const formats::Rgb c = pal[size_t(index & 255)];
        uint8_t* d = &img.data[(size_t(py) * size_t(img.width) + size_t(px)) * 4];
        d[0] = c.r; d[1] = c.g; d[2] = c.b;
    };
    for (int i = 0; i < std::min(field.dust_count, game::kDustCount); ++i) {
        game::DustParticle& p = field.dust[size_t(i)];
        if (p.state == 1) game::dust_spawn(p, 0, cam.rot, cam.pos, scale, view, rand);
        if (rebase)
            for (size_t k = 0; k < 3; ++k) p.pos[k] += float(cam.pos[k]) * 8.96f;     // 0x57b210, 0x57ae70
        if (p.state != 2) continue;
        int x = 0, y = 0;
        float z = 0;
        if (viewer.warp) {   // 0x532b39: streak of four lines along the direction of flight, always drawn, even after being created anew
            if (const int r = dust_project(cam, p.pos, scale, view, x, y, z)) game::dust_spawn(p, r, cam.rot, cam.pos, scale, view, rand);
            if (img.data.empty()) continue;
            const float steps[4] = {std::bit_cast<float>(0x3bda740eu), std::bit_cast<float>(0x3c5a740eu),   // 0x5a7fa4 = 1/150, 0x5a7fa8 = 2/150
                                    std::bit_cast<float>(0x3c5a740eu), std::bit_cast<float>(0x3bda740eu)};
            const int colors[5] = {tables[0], tables[0x1f], tables[0x320], tables[0x7c00], tables[0]};       // 0x62b6d0, 0x62b6ef, 0x62b9f0, 0x6332d0
            std::array<float, 3> a = p.pos;
            for (size_t s = 0; s < 4; ++s) {
                std::array<float, 3> b{};
                for (size_t k = 0; k < 3; ++k) b[k] = a[k] + float(viewer.forward[k] * viewer.speed * steps[s]);   // 0x57ae90
                LineVertex va, vb;
                if (dust_line(cam, line_view, dust_to_cam(cam, a, scale), dust_to_cam(cam, b, scale), colors[s], colors[s + 1], pal, tables, va, vb)) {
                    if (tiles) tiles->mark_scene((std::min(va.x, vb.x) >> 16) - 1, (std::min(va.y, vb.y) >> 16) - 1,
                                                 (std::max(va.x, vb.x) >> 16) + 1, (std::max(va.y, vb.y) >> 16) + 1);   // 0x579200
                    draw_line(img, va, vb, viewer.fog);
                }
                a = b;
            }
            continue;
        }
        int r = dust_project(cam, p.pos, scale, view, x, y, z);
        if (r == 1 || r == 2) {
            game::dust_spawn(p, r, cam.rot, cam.pos, scale, view, rand);
            r = dust_project(cam, p.pos, scale, view, x, y, z);
        }
        if (r != 0 || img.data.empty()) continue;
        uint32_t zb = 0;
        std::memcpy(&zb, &z, 4);
        if (zb < 0x464ccccdu) set(x, y, base);                                         // z < 13107.2 (comparison of the bits)
        else if (zb < 0x46800000u) {                                                   // z < 16384
            const float t = (z - 13107.2001953125f) * -3.0517578125e-4f + 1.0f;        // 0x5a7fac/0x5a7fb4/0x5a7fb8, as float (fst)
            set(x, y, int(tables[32772 + size_t(base) * 256 + size_t(int(t * 65536.0f) >> 9)]));
        } else continue;
        if (tiles) tiles->mark_scene(x, y, x, y);
    }
}

Vec3 stereo_bend(const Camera& cam, Vec3 c) {
    const double lxy = std::hypot(c[0], c[1]);
    if (cam.stereo <= 0 || lxy <= 0 || c[2] <= 0) return c;
    const double k = std::tan(std::atan2(lxy, c[2]) / 2) / cam.stereo * std::tan(cam.fov_deg * 3.14159265358979 / 360.0) * c[2] / lxy;
    return {c[0] * k, c[1] * k, c[2]};
}

ScreenExtent projected_extent(const Camera& cam, const SceneModel& m) {
    ScreenExtent e;
    if (!m.mesh) return e;
    const Context ctx{cam, cam_focal(cam), {}, {}};
    for (const auto& pt : m.mesh->points) {
        Vec3 w = apply(m.rot, {pt[0] * m.scale, pt[1] * m.scale, pt[2] * m.scale});
        const Proj p = ctx.project(stereo_bend(cam, ctx.to_cam({w[0] + m.pos[0], w[1] + m.pos[1], w[2] + m.pos[2]})));
        if (!p.ok) continue;
        const int x = int(std::floor(p.x)), y = int(std::floor(p.y));
        e.xmin = std::min(e.xmin, x); e.xmax = std::max(e.xmax, x);
        e.ymin = std::min(e.ymin, y); e.ymax = std::max(e.ymax, y);
    }
    return e;
}

std::optional<std::array<int, 2>> project_point(const Camera& cam, Vec3 world) {
    const Context ctx{cam, cam_focal(cam), {}, {}};
    const Proj p = ctx.project(stereo_bend(cam, ctx.to_cam(world)));
    if (!p.ok || p.x < 0 || p.y < 0 || p.x >= cam.width || p.y >= cam.height) return std::nullopt;
    return std::array<int, 2>{int(std::floor(p.x)), int(std::floor(p.y))};
}

std::optional<PointPixel> project_pixel(const Camera& cam, Vec3 world) {
    const Context ctx{cam, cam_focal(cam), {}, {}};
    const Proj p = ctx.project(ctx.to_cam(world));
    if (!p.ok) return std::nullopt;
    const int x = int(std::floor(p.x + 0.5)), y = int(std::floor(p.y + 0.5));
    if (x < 0 || y < 0 || x >= cam.width || y >= cam.height) return std::nullopt;
    return PointPixel{x, y, p.z};
}

uint16_t to_rgb565(uint8_t r, uint8_t g, uint8_t b) { return uint16_t((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
uint16_t hi_color(uint8_t r, uint8_t g, uint8_t b) { return uint16_t((r >> 3) << 11 | (g >> 3) << 6 | (b >> 3)); }

void blend_rgb565(uint8_t* d, uint16_t col, int s) {
    if (s <= 0) return;
    s = std::min(s, 16);
    const uint32_t dst = to_rgb565(d[0], d[1], d[2]);
    uint32_t o = 0;
    for (const uint32_t m : {0x1fu, 0x7e0u, 0xf800u})   // 16-bit arithmetic (imul di/ax/bp): red overflows, only bit 15 remains
        o |= ((dst & m) * uint32_t(16 - s) + (col & m) * uint32_t(s)) & 0xffff & ((m << 4) & 0xffff);
    o >>= 4;
    d[0] = uint8_t(std::lround((o >> 11 & 31) * 255 / 31.0));
    d[1] = uint8_t(std::lround((o >> 5 & 63) * 255 / 63.0));
    d[2] = uint8_t(std::lround((o & 31) * 255 / 31.0));
}

void mix_pixel(uint8_t* d, int color, int s, const std::vector<uint8_t>& tab, const formats::Palette& pal) {
    if (s <= 0) return;
    formats::Rgb o;
    if (s < 8) {
        const formats::Rgb c = pal[size_t(color & 255)];
        const size_t k = size_t(((c.r >> 3) * s + (d[0] >> 3) * (7 - s)) / 7 << 10 | ((c.g >> 3) * s + (d[1] >> 3) * (7 - s)) / 7 << 5 |
                                ((c.b >> 3) * s + (d[2] >> 3) * (7 - s)) / 7);
        o = pal[tab.size() > k ? tab[k] : 0];
    } else {
        const size_t k = 32772 + size_t(color & 255) * 256 + size_t((((s - 8) << 16) / 7 + 0xffff) >> 9);   // T1 after T0 and "CWEN"
        o = pal[tab.size() > k ? tab[k] : size_t(color & 255)];
    }
    d[0] = o.r; d[1] = o.g; d[2] = o.b;
}

SpriteTexture sprite_texture_opaque(const Indexed& img, const std::array<uint8_t, 256>& remap, const formats::Palette& pal) {
    SpriteTexture t{img.width, img.height, {}};
    t.texels.reserve(img.pixels.size());
    for (const uint8_t px : img.pixels) {
        const uint8_t i = remap[px];
        const auto& c = pal[i];
        t.texels.push_back({float(c.r >> 3) / 31.f, float(c.g >> 3) / 31.f, float(c.b >> 3) / 31.f, i == 0 ? 0.f : 1.f});
    }
    return t;
}

SpriteTexture sprite_texture_tinted(const Indexed& img, const formats::Rgb& color) {
    const int c[3] = {color.r >> 3 << 3, color.g >> 3 << 3, color.b >> 3 << 3};   // Hi-Color: 5 Bit << 3
    std::array<std::array<float, 4>, 256> lut;
    for (int i = 0; i < 256; ++i) {
        const int k = std::clamp(i - 8, 0, 7);   // 0x580807: (c · (7 − k)) / 7 + (255 · k) / 7, both integer
        auto& e = lut[size_t(i)];
        for (size_t ch = 0; ch < 3; ++ch) e[ch] = float((c[ch] * (7 - k) / 7 + 255 * k / 7) / 17) / 15.f;
        e[3] = float((i < 8 ? i * 255 / 8 : 255) / 17) / 15.f;
    }
    SpriteTexture t{img.width, img.height, {}};
    t.texels.reserve(img.pixels.size());
    for (const uint8_t px : img.pixels) t.texels.push_back(lut[px]);
    return t;
}

std::array<Vec3, 4> lens_flare_points(const Vec3& p) {
    static constexpr double kStep[4] = {0.800000011920929, 0.6600000262260437, 0.33000001311302185, 0.25};
    const double d = std::max(p[2] - 10.0, 4.0);   // 0x5a80b4, near plane · 2.0 (0x5a8028)
    const double v[3] = {-p[0] * 2, -p[1] * 2, (d - p[2]) * 2};
    std::array<Vec3, 4> q{};
    for (size_t i = 0; i < 4; ++i)
        for (size_t k = 0; k < 3; ++k) q[i][k] = p[k] + v[k] * kStep[i];
    return q;
}

bool sprite_rect(const Camera& cam, const SceneSprite& s, SpriteRect& out, double& depth) {
    const double f = cam_focal(cam);
    const Context ctx{cam, f, {}, {}};
    const Vec3 c = ctx.to_cam(s.pos);
    const double w = double(s.width), h = double(s.height), z = c[2];
    if (!(z > 0)) return false;
    // view frustum with the full size (not half of it)
    const double sx = cam.width / 2.0 / f, sy = cam.height / 2.0 / f;
    if (c[0] - w > sx * z || -(sx * z) > c[0] + w || c[1] - h > sy * z || -(sy * z) > c[1] + h) return false;
    auto fix = [](double v) { return int32_t(int64_t(v * 65536.0)); };   // 0x582e90: truncated (0x596b58)
    const int cx = add32(fix(f * c[0] / z), cam.width / 2 << 16) >> 16, cy = add32(fix(-(c[1] * f / z)), cam.height / 2 << 16) >> 16;   // wraps around like 0x582ebf
    if (s.screen_size) {   // 0x57f15d: image size [0x6150f4]/[0x6150f8]
        out.width = int(w);
        out.height = int(h);
    } else {
        out.width = fix(f * w / z) >> 16;
        out.height = -(fix(-(h * f / z)) >> 16);   // the negative value rounds down: the height is rounded up
    }
    if (out.width == 0 || out.height == 0) return false;
    out.left = cx - out.width / 2;
    out.top = cy - out.height / 2;
    depth = z;
    return out.left + out.width >= 0 && out.left < cam.width && out.top + out.height >= 0 && out.top < cam.height;
}

void render_scene(Rgba& img, const Camera& cam, const std::vector<SceneModel>& models, const SceneLight* light, TileUpdate* tiles,
                  const std::vector<SceneSprite>& sprites, std::vector<float>* depth, const std::vector<ScenePixel>& particles,
                  std::vector<uint32_t>* depth_i) {
    Context ctx{cam, cam_focal(cam), std::vector<float>(size_t(img.width) * size_t(img.height), std::numeric_limits<float>::max()), {}};
    if (depth && depth->size() == ctx.z.size()) ctx.z = *depth;   // preset depth buffer (navigation map: points in front of the models)
    if (depth_i && depth_i->size() == ctx.z.size()) ctx.zi = *depth_i;
    // ---- Models: perspective-correct triangles
    const bool lit = light && light->tables && light->palette && light->tables->size() >= 32772 + 65536;
    const bool fog_on = light && light->fog.enabled;
    const std::array<double, 3> fog_rgb = fog_on ? std::array<double, 3>{light->fog.color[0] / 255.0, light->fog.color[1] / 255.0, light->fog.color[2] / 255.0}
                                                 : std::array<double, 3>{0, 0, 0};
    // 0x578320: starts at 0.5 ([0x5d3e90], written only by 0x577505), ends at 1.0 ([0x5d3e94]) of the Direct3D depth 1 − 128/z; so no fog closer than 256
    auto fog_frac = [&](double z) { return fog_on ? double(light->fog.max_alpha) * std::clamp((1.0 - 128.0 / z - 0.5) / 0.5, 0.0, 1.0) : 0.0; };
    static const std::vector<uint8_t> no_tables;
    const std::vector<uint8_t>& tab = lit ? *light->tables : no_tables;
    std::map<const Indexed*, std::array<uint8_t, 256>> remaps;   // conversion per texture into the game palette (0x406810)
    // Transparent polygons (kind 5, 0x5941a0): collected, at the end of the scene (0x586180 → 0x591130) sorted by the key +0x90 = smallest
    // corner depth (0x584f5b, 0x5852f6–0x585303) in descending order (qsort 0x597250, comparison 0x594180) and drawn back to front
    struct Translucent {
        struct Tri { std::array<Proj, 3> pr; std::array<std::array<float, 2>, 3> uv; std::array<int, 3> light; };
        std::vector<Tri> tris;
        int color = 0;
        const Indexed* timg = nullptr;
        const std::array<uint8_t, 256>* remap = nullptr;
        bool tinted = false;
        float alpha = 1.f;
        double key = 0;
        bool soft = false;              // software path (0x592980 without Direct3D): corners sv, key ikey = smallest depth +0x90 (0x5852f6)
        std::vector<SoftVert> sv;
        int32_t ikey = 0;
    };
    std::vector<Translucent> translucent;
    std::vector<PolyVert> poly;
    for (const auto& m : models) {
        if (!m.mesh) continue;
        if (tiles) mark_model(*tiles, cam, m, img);
        const Lwo& L = *m.mesh;
        std::vector<Vec3> cam_p(L.points.size()), world_p(L.points.size());
        std::vector<Proj> pr(L.points.size());
        for (size_t i = 0; i < L.points.size(); ++i) {
            Vec3 p{L.points[i][0] * m.scale, L.points[i][1] * m.scale, L.points[i][2] * m.scale};   // LightWave: x right, y up, z forward (like the camera)
            Vec3 w = apply(m.rot, p);
            w = {w[0] + m.pos[0], w[1] + m.pos[1], w[2] + m.pos[2]};
            world_p[i] = w;
            cam_p[i] = ctx.to_cam(w);
            pr[i] = ctx.project(cam_p[i]);
        }
        auto surf_of = [&](const formats::LwoPoly& pl) -> const Surface* {
            if (pl.surface < 0 || size_t(pl.surface) >= L.surface_names.size()) return nullptr;
            const std::string& nm = L.surface_names[size_t(pl.surface)];
            size_t k = size_t(pl.surface) < L.surfaces.size() && L.surfaces[size_t(pl.surface)].name == nm ? size_t(pl.surface) : 0;
            for (; k < L.surfaces.size(); ++k) if (L.surfaces[k].name == nm) return &L.surfaces[k];
            return nullptr;
        };
        // Corner normals (0x57bad0): sum of the face normals norm(norm(p1−p0) × norm(p2−p1)) of all polygons at the corner, normalised;
        // polygons with fewer than 3 corners or |cos| = 1 of the first edges do not contribute (flag 0x40). Computed in world orientation (rotation does not change them).
        std::vector<Vec3> vnorm;
        if (lit)
            for (const auto& pl : L.polys)
                if (const Surface* sf = surf_of(pl); m.outline || (sf && (sf->flags & 4))) {   // viewer: polygon flag 0x80 everywhere (0x466be0)
                    vnorm.assign(L.points.size(), Vec3{0, 0, 0});
                    for (const auto& q : L.polys) {
                        if (q.verts.size() < 3 || q.verts[0] >= world_p.size() || q.verts[1] >= world_p.size() || q.verts[2] >= world_p.size()) continue;
                        const Vec3 e1 = norm(sub(world_p[q.verts[1]], world_p[q.verts[0]])), e2 = norm(sub(world_p[q.verts[2]], world_p[q.verts[1]]));
                        if (std::fabs(dot(e1, e2)) >= 1.0) continue;
                        const Vec3 fn = norm(cross(e1, e2));
                        for (uint16_t v : q.verts)
                            if (v < vnorm.size()) vnorm[v] = {vnorm[v][0] + fn[0], vnorm[v][1] + fn[1], vnorm[v][2] + fn[2]};   // 0x57ae70
                    }
                    for (auto& v : vnorm) if (v[0] != 0 || v[1] != 0 || v[2] != 0) v = norm(v);   // 0x57ae10
                    break;
                }
        LightSet mset = lit ? light->set : LightSet{};
        // the light colour (0x582170 → [0x660544]) needs T1 (0x6336d0), T2 (0x61b6d0) and the validity table 0x6436d0
        const bool colored = lit && light->valid && tab.size() >= 32772 + 2 * 65536;
        if (colored) { mset.t1 = tab.data() + 32772; mset.t2 = tab.data() + 32772 + 65536; }
        if (m.light_dir && !mset.lights.empty()) mset.lights.back().dir = {float((*m.light_dir)[0]), float((*m.light_dir)[1]), float((*m.light_dir)[2])};
        const Vec3 old_light = norm({0.4, 0.6, -0.7});
        // eye in model space (points before placement, rotation and scale) for the back face test 0x584be0
        std::array<float, 3> eye_m{};
        if (m.outline) {
            const Vec3 e = apply_t(m.rot, sub(cam.pos, m.pos));
            for (size_t r = 0; r < 3; ++r) eye_m[r] = float(e[r] / m.scale);
        }
        std::vector<int> vlight;                            // corner light +0x64 per corner of the polygon (empty = face light)
        std::vector<std::array<float, 2>> uv;
        for (size_t oi = 0; oi < L.polys.size(); ++oi) {
            const size_t pi = m.poly_order.size() == L.polys.size() ? m.poly_order[oi] : oi;
            if (pi < m.poly_hidden.size() && m.poly_hidden[pi]) continue;   // 0x586970: hide polygon flag 0x40
            const auto& pl = L.polys[pi];
            if (pl.verts.size() < 3) continue;
            // 0x586970: a back face (bit 31, 0x584be0: (eye − corner 0) · normal < 0) is dropped without flag 0x20/0x8. The viewer sets
            // +0x20 = 0x90 (0x466be0), so neither: back faces of its models are dropped. Otherwise the port treats all as double-sided.
            // Like the original in model space in float with the normal computed when loading (polygon +0x10, 0x57bad0)
            if (m.outline && pl.verts[0] < L.points.size()) {
                const auto n = formats::poly_normal(L, pi);
                const auto& q0 = L.points[pl.verts[0]];
                if ((eye_m[2] - q0[2]) * n[2] + (eye_m[1] - q0[1]) * n[1] + (eye_m[0] - q0[0]) * n[0] < 0.f) continue;
            }
            const bool tinted = pi < m.poly_color.size();
            const Surface* s = tinted ? nullptr : surf_of(pl);
            std::array<uint8_t, 3> col = tinted ? m.poly_color[pi] : s ? s->color : std::array<uint8_t, 3>{190, 190, 190};
            const Indexed* timg = nullptr;
            if (s && m.tex && !s->ctex.empty() && !s->texture_base().empty()) timg = m.tex(s->texture_base());
            if (timg && !polygon_uv(*s, L, pl, uv)) timg = nullptr;   // u/v per corner like the original (0x590660), interpolated perspective-correct within the triangle
            int level = 0, light_raw = 0, flat_index = 0;   // light path: brightness level, light +0x64 and face index per polygon
            bool gouraud = false;                            // polygon flag 0x80 (smoothed): routine 0x5844d0
            bool tinted_light = false;                       // polygon flag 0x800: index +0x84 carries the light colour (also with a texture)
            const std::array<uint8_t, 256>* remap = nullptr;
            if (lit) {
                if (pl.verts[0] >= world_p.size() || pl.verts[1] >= world_p.size() || pl.verts[2] >= world_p.size()) continue;
                const Surface* sf = s ? s : surf_of(pl);    // tinted polygons keep the factors of their surface (only +0x2c changes)
                const Vec3& p0 = world_p[pl.verts[0]];
                Vec3 n = norm(cross(sub(world_p[pl.verts[1]], p0), sub(world_p[pl.verts[2]], p0)));
                if (dot(n, sub(cam.pos, p0)) < 0) n = {-n[0], -n[1], -n[2]};   // back face: reversed normal (0x584f8d, 0x585024 → 0x57aeb0)
                const float k = (sf ? float(sf->reflection) / 256.0f : 1.0f) * m.opacity, g = sf ? float(sf->specular) / 256.0f : 0.0f;
                const double lumi = sf ? double(std::min<int>(sf->luminosity, 255)) / 256.0 : 0.0;   // LUMI 256 → 255 (0x59030d)
                const LightVec lp{float(p0[0]), float(p0[1]), float(p0[2])}, ln{float(n[0]), float(n[1]), float(n[2])},
                               le{float(cam.pos[0]), float(cam.pos[1]), float(cam.pos[2])};
                uint8_t face_color = 0;                     // [esp+0x13] = [0x660544] (0x58504e); switch bit 0: 0 (0x585063)
                const double sum = (m.unlit ? 0.0 : double(surface_light(mset, lp, ln, le, k, g, &face_color))) + lumi;   // switch bit 0: 0x585063
                light_raw = std::clamp(int(sum * 65536.0), 0x1000, 0x1f000);
                level = light_raw >> 9;
                vlight.clear();
                std::vector<uint8_t> vcolor;                // corner +0x28: face colour (0x585254) or corner colour from 0x585460
                const bool smooth = (m.outline || (sf && (sf->flags & 4))) && !vnorm.empty();   // smoothing (FLAG bit 4 → polygon flag 0x80, 0x5902d1/0x590897; viewer 0x90)
                gouraud = smooth;
                if (smooth || !m.point_light.empty()) {
                    const double flat_no_lumi = sum - lumi;
                    const bool back = smooth && dot(cross(sub(world_p[pl.verts[1]], p0), sub(world_p[pl.verts[2]], p0)), sub(cam.pos, p0)) < 0;   // 0x584f85
                    for (uint16_t v : pl.verts) {
                        if (v >= world_p.size()) { vlight.clear(); break; }
                        const double extra = v < m.point_light.size() ? double(m.point_light[v]) : 0.0;   // mesh +0x24
                        uint8_t vc = face_color;
                        double lv = extra;
                        if (!m.unlit) {   // switch bit 0: only mesh+0x24 (0x585245)
                            if (smooth) {
                                const Vec3 vn = back ? Vec3{-vnorm[v][0], -vnorm[v][1], -vnorm[v][2]} : vnorm[v];   // 0x58519d → 0x57aeb0
                                const LightVec vp{float(world_p[v][0]), float(world_p[v][1]), float(world_p[v][2])}, vnl{float(vn[0]), float(vn[1]), float(vn[2])};
                                lv = std::clamp(double(surface_light(mset, vp, vnl, le, k, g, &vc)) + extra, 0.0625, 1.9375);   // 0x585460, fog 0
                            } else {
                                lv = flat_no_lumi + extra;   // 0x585254: face light + mesh+0x24
                            }
                        }
                        vcolor.push_back(vc);
                        vlight.push_back(std::clamp(int((lv + lumi) * 65536.0), 0x1000, 0x1f000));   // 0x58526c–0x585298
                    }
                }
                flat_index = tab[size_t((col[0] >> 3) << 10 | (col[1] >> 3) << 5 | (col[2] >> 3))];
                // 0x585309–0x58532e: acc = T2[acc·256 + corner+0x28] over all corners; 0x585364: switch bit 0 → +0x84 = polygon colour; otherwise only
                // if polygon colour and acc are valid (0x6436d0): +0x84 = T2[acc·256 + white [0x6336cf]] with a texture (polygon flag bit 0 = texture
                // loaded, 0x5907af; detail level 6 ≥ 5), otherwise T2[acc·256 + polygon colour], plus +0x88 |= 0x800.
                if (colored && !m.unlit) {
                    const uint8_t* t2 = mset.t2;
                    uint8_t acc = 0;
                    for (size_t v = 0; v < pl.verts.size(); ++v) acc = t2[size_t(acc) * 256 + (vlight.empty() ? face_color : vcolor[v])];
                    if ((*light->valid)[size_t(flat_index)] && (*light->valid)[acc]) {
                        flat_index = t2[size_t(acc) * 256 + (timg ? tab[0x7fff] : size_t(flat_index))];
                        tinted_light = true;
                    }
                }
                if (timg) {
                    auto it = remaps.find(timg);
                    if (it == remaps.end()) it = remaps.emplace(timg, formats::palette_remap(timg->palette, tab)).first;
                    remap = &it->second;
                }
            }
            const Surface* tsf = lit ? (s ? s : surf_of(pl)) : nullptr;
            const bool is_translucent = lit && (m.force_transparent || (tsf && tsf->transparent));
            poly.clear();
            bool any_near_clip = false, any_in = false;
            for (size_t vi = 0; vi < pl.verts.size(); ++vi) {
                const uint16_t vid = pl.verts[vi];
                if (vid >= cam_p.size()) { poly.clear(); break; }
                const double cz = cam_p[vid][2];
                if (cz < kNearClip) any_near_clip = true;
                else any_in = true;
                poly.push_back({cam_p[vid], pr[vid], timg ? uv[vi] : std::array<float, 2>{0.f, 0.f},
                                vlight.empty() ? light_raw : vlight[vi], vlight.empty() ? (level << 9) : vlight[vi]});
            }
            if (poly.size() < 3 || !any_in) continue;
            double lam = 1.0;
            if (!lit) {
                const Vec3 unlit_n = norm(cross(sub(poly[1].cam, poly[0].cam), sub(poly[2].cam, poly[0].cam)));
                lam = std::max(0.2, std::fabs(dot(unlit_n, old_light)));
                if (s && s->luminosity > 0) lam = std::min(1.5, lam + double(s->luminosity) / 256.0);
            }
            if (any_near_clip) {
                poly = clip_poly_near(poly, kNearClip);
                if (poly.size() < 3) continue;
                for (PolyVert& pv : poly) pv.pr = ctx.project(pv.cam);
            }
            double min_z = poly[0].cam[2];
            for (size_t vi = 1; vi < poly.size(); ++vi) min_z = std::min(min_z, poly[vi].cam[2]);
            Translucent tr_poly;
            if (is_translucent) {
                tr_poly.color = flat_index;
                tr_poly.timg = timg;
                tr_poly.remap = remap;
                tr_poly.tinted = tinted_light;
                tr_poly.alpha = m.alpha;
                tr_poly.key = min_z;
            }
            const std::array<int, 3> c8 = [&] {
                if (!lit) return std::array<int, 3>{};
                const auto& fc = (*light->palette)[size_t(flat_index)];
                return (timg && !tinted_light) ? std::array<int, 3>{248, 248, 248}
                                              : std::array<int, 3>{(fc.r >> 3) << 3, (fc.g >> 3) << 3, (fc.b >> 3) << 3};
            }();
            if (m.outline) {   // drawing mode 1 (0x584b30): edges 0→1, 1→2, …, last→0
                for (size_t k = 0; k < poly.size(); ++k) {
                    const PolyVert &va = poly[k], &vb = poly[(k + 1) % poly.size()];
                    if (!va.pr.ok || !vb.pr.ok || !lit) continue;
                    if (m.edges) {
                        const auto rgb = [&](int l) {
                            const formats::Rgb c = (*light->palette)[tab[size_t(32772 + flat_index * 256 + (l >> 9))]];
                            return std::array<uint8_t, 3>{uint8_t(std::lround((c.r >> 3) * 255 / 31.0)), uint8_t(std::lround((c.g >> 2) * 255 / 63.0)), uint8_t(std::lround((c.b >> 3) * 255 / 31.0))};
                        };
                        m.edges->push_back({float(va.pr.x), float(va.pr.y), float(vb.pr.x), float(vb.pr.y), float((va.pr.z + vb.pr.z) / 2), rgb(va.light_raw), rgb(vb.light_raw)});
                        continue;
                    }
                    outline_edge(img, ctx.z, ctx.zi, va.pr, vb.pr, va.light_raw, vb.light_raw, flat_index, tab, *light->palette);
                }
                if (tiles) {
                    double x0 = poly[0].pr.x, x1 = x0, y0 = poly[0].pr.y, y1 = y0;
                    for (const PolyVert& v : poly) { x0 = std::min(x0, v.pr.x); x1 = std::max(x1, v.pr.x); y0 = std::min(y0, v.pr.y); y1 = std::max(y1, v.pr.y); }
                    tiles->mark_scene(std::max(0, int(x0)), std::max(0, int(y0)), std::min(img.width - 1, int(x1)), std::min(img.height - 1, int(y1)));
                }
                continue;
            }
            if (m.software && lit && !timg) {
                // Routine 0x584810 (flat: colour T1[polygon colour · 256 + (light >> 9)]) or 0x5844d0 (smoothed, polygon flag 0x80:
                // corner light through T1 per pixel), corners like the edges in 16.16 with depth 0x582e90, triangles zigzagging (soft_strip)
                if (ctx.zi.size() != ctx.z.size()) {
                    ctx.zi.resize(ctx.z.size());
                    for (size_t i = 0; i < ctx.z.size(); ++i)
                        ctx.zi[i] = ctx.z[i] >= std::numeric_limits<float>::max() ? 0xffffffffu : depth_int(double(ctx.z[i]));
                }
                std::vector<SoftVert> sv;
                for (const PolyVert& v : poly) {
                    if (!v.pr.ok) { sv.clear(); break; }
                    sv.push_back({int32_t((v.pr.x - double(img.width / 2)) * 65536.0) + ((img.width / 2) << 16),
                                  int32_t((v.pr.y - double(img.height / 2)) * 65536.0) + ((img.height / 2) << 16), depth_int(v.pr.z), v.light_raw});
                }
                if (sv.size() < 3) continue;
                if (is_translucent) {   // queue 0x5941a0, drawn at the end of the scene
                    tr_poly.soft = true;
                    tr_poly.ikey = int32_t(sv[0].z);
                    for (const SoftVert& v : sv) tr_poly.ikey = std::min(tr_poly.ikey, int32_t(v.z));
                    tr_poly.sv = std::move(sv);
                    translucent.push_back(std::move(tr_poly));
                    continue;
                }
                SoftTarget st{img, ctx.z, ctx.zi, tab, *light->palette};
                const uint8_t flat_color = tab[size_t(32772 + flat_index * 256 + (light_raw >> 9))];
                soft_strip(sv, [&](const SoftVert& a, const SoftVert& b, const SoftVert& c) {
                    if (gouraud) soft_gouraud(st, a, b, c, uint8_t(flat_index));
                    else soft_flat(st, a, b, c, flat_color);
                });
                if (tiles) {
                    double x0 = poly[0].pr.x, x1 = x0, y0 = poly[0].pr.y, y1 = y0;
                    for (const PolyVert& v : poly) { x0 = std::min(x0, v.pr.x); x1 = std::max(x1, v.pr.x); y0 = std::min(y0, v.pr.y); y1 = std::max(y1, v.pr.y); }
                    tiles->mark_scene(std::max(0, int(x0)), std::max(0, int(y0)), std::min(img.width - 1, int(x1)), std::min(img.height - 1, int(y1)));
                }
                continue;
            }
            for (size_t k = 1; k + 1 < poly.size(); ++k) {
                const PolyVert &v0 = poly[0], &v1 = poly[k], &v2 = poly[k + 1];
                if (!v0.pr.ok || !v1.pr.ok || !v2.pr.ok) continue;
                if (fog_on && std::min({v0.cam[2], v1.cam[2], v2.cam[2]}) > double(light->fog.far_clip)) continue;   // 0x5829d0(view, 2, 4000)
                if (is_translucent) {
                    tr_poly.tris.push_back({{v0.pr, v1.pr, v2.pr}, {v0.uv, v1.uv, v2.uv}, {v0.tr_light, v1.tr_light, v2.tr_light}});
                    continue;
                }
                auto texel_at = [&](double w1, double w2, double w3) -> uint8_t {   // texel at the perspective-correct weights
                    const double u = v0.uv[0] * w1 + v1.uv[0] * w2 + v2.uv[0] * w3, v = v0.uv[1] * w1 + v1.uv[1] * w2 + v2.uv[1] * w3;
                    int tx = int(std::floor(u * timg->width)) % timg->width, ty = int(std::floor(v * timg->height)) % timg->height;
                    if (tx < 0) tx += timg->width;
                    if (ty < 0) ty += timg->height;
                    return timg->pixels[size_t(ty) * size_t(timg->width) + size_t(tx)];
                };
                // Direct3D path (hardware device, 0x5848f0/0x584810 → 0x5845a0): corner colour = hi-colour(index) · min(light, 1), channel = 5 bits << 3
                // (hi-colour places 8 bits >> 3 per channel at the top of the mask, shift "highest mask bit − 7", 0x562671), index = white [0x6336cf]
                // with a texture, otherwise face index +0x84. Frame buffer RGB565 (gdb: masks 0xf800/0x7e0/0x1f), so green has 6 bits.
                // Gloss (light > 1) has no effect: the game never sets SPECULARENABLE, Wine leaves it off for version 1 devices.
                std::array<std::array<int, 3>, 3> diffuse{};
                if (lit) {
                    const int lc[3] = {v0.light_raw, v1.light_raw, v2.light_raw};
                    for (int i = 0; i < 3; ++i)
                        for (int c = 0; c < 3; ++c) diffuse[size_t(i)][size_t(c)] = std::min(lc[i], 0x10000) * c8[size_t(c)] >> 16;   // 0x584735–0x584762
                }
                const Proj &a = v0.pr, &b = v1.pr, &d = v2.pr;
                double den = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
                if (std::fabs(den) < 1e-12) continue;
                int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, d.x})))), x1 = std::min(img.width - 1, int(std::ceil(std::max({a.x, b.x, d.x}))));
                int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, d.y})))), y1 = std::min(img.height - 1, int(std::ceil(std::max({a.y, b.y, d.y}))));
                if (x1 < x0 || y1 < y0) continue;
                if (tiles) tiles->mark_scene(x0, y0, x1, y1);
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        double px = x + 0.5, py = y + 0.5;
                        double l1 = ((b.y - d.y) * (px - d.x) + (d.x - b.x) * (py - d.y)) / den;
                        double l2 = ((d.y - a.y) * (px - d.x) + (a.x - d.x) * (py - d.y)) / den;
                        double l3 = 1 - l1 - l2;
                        if (l1 < 0 || l2 < 0 || l3 < 0) continue;
                        // perspective-correct: 1/z linear in image space
                        double iw1 = l1 / a.z, iw2 = l2 / b.z, iw3 = l3 / d.z, iw = iw1 + iw2 + iw3;
                        double zc = 1.0 / iw;
                        size_t idx = size_t(y) * size_t(img.width) + size_t(x);
                        if (zc >= ctx.z[idx]) continue;
                        ctx.z[idx] = float(zc);
                        if (lit) {   // Gouraud (SHADEMODE 2) perspective-correct, MODULATE (0x5789b0), image RGB565 without dithering
                            const double w1 = iw1 * zc, w2 = iw2 * zc, w3 = iw3 * zc;
                            const std::array<double, 3> t = timg
                                ? sample_bilinear(*timg, *remap, *light->palette, v0.uv[0] * w1 + v1.uv[0] * w2 + v2.uv[0] * w3,
                                                  v0.uv[1] * w1 + v1.uv[1] * w2 + v2.uv[1] * w3)
                                : std::array<double, 3>{1, 1, 1};
                            const double ff = fog_frac(zc);
                            int q[3];
                            for (size_t c = 0; c < 3; ++c) {
                                const double dc = (w1 * diffuse[0][c] + w2 * diffuse[1][c] + w3 * diffuse[2][c]) / 255.0;
                                const double colf = std::clamp(t[c] * dc, 0.0, 1.0) * (1.0 - ff) + fog_rgb[c] * ff;
                                q[c] = int(std::lround(std::clamp(colf, 0.0, 1.0) * kRgb565Max[c]));
                            }
                            put(img, x, y, double(std::lround(q[0] * 255 / 31.0)), double(std::lround(q[1] * 255 / 63.0)), double(std::lround(q[2] * 255 / 31.0)));
                            continue;
                        }
                        double r = col[0], g = col[1], bl = col[2];
                        if (timg) {
                            const auto& pc = timg->palette[texel_at(iw1 * zc, iw2 * zc, iw3 * zc)];
                            r = pc.r; g = pc.g; bl = pc.b;
                        }
                        put(img, x, y, r * lam, g * lam, bl * lam);
                    }
            }
            if (is_translucent && !tr_poly.tris.empty()) translucent.push_back(std::move(tr_poly));
        }
    }
    // Particles 0x4700d0 (0x445070, before explosion images 0x412060): one pixel per point through 0x586aa0; z buffer > z, then write
    for (const ScenePixel& pt : particles) {
        if (pt.x < 0 || pt.y < 0 || pt.x >= img.width || pt.y >= img.height) continue;
        const size_t i = size_t(pt.y) * size_t(img.width) + size_t(pt.x);
        if (double(ctx.z[i]) > pt.z) {
            ctx.z[i] = float(pt.z);
            uint8_t* d = &img.data[i * 4];
            d[0] = pt.color.r; d[1] = pt.color.g; d[2] = pt.color.b;
            if (tiles) tiles->mark_scene(pt.x, pt.y, pt.x, pt.y);
        }
    }
    // Sprites 0x57eec0 → quad 0x578ab0: SRCALPHA/INVSRCALPHA, alpha test ≠ 0, LESSEQUAL on 1 − 128/z (equal to 0 below 128) with
    // writing, bilinear. Integer corners lie on pixel centres, the image rounds to RGB565 (K51: comparison with photos)
    for (const SceneSprite& s : sprites) {
        SpriteRect r;
        double sdepth = 0;
        if (!s.tex || s.tex->texels.empty() || !sprite_rect(cam, s, r, sdepth)) continue;
        sdepth = std::max(0.0, sdepth - double(s.depth_bias));
        const int x0 = std::max(0, r.left), x1 = std::min(img.width, r.left + r.width), y0 = std::max(0, r.top), y1 = std::min(img.height, r.top + r.height);
        if (x0 >= x1 || y0 >= y1) continue;
        if (tiles) tiles->mark_scene(x0, y0, x1 - 1, y1 - 1);   // 0x579200
        const SpriteTexture& t = *s.tex;
        const double du = double((t.width << 16) / r.width) / 65536.0, dv = double((t.height << 16) / r.height) / 65536.0;
        const float z = float(std::max(sdepth, 128.0));
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const size_t idx = size_t(y) * size_t(img.width) + size_t(x);
                if (z > std::max(ctx.z[idx], 128.f)) continue;
                const double u = (x - r.left) * du - 0.5, v = (y - r.top) * dv - 0.5;
                const int u0 = int(std::floor(u)), v0 = int(std::floor(v));
                const double fu = u - u0, fv = v - v0;
                double c[4] = {0, 0, 0, 0};
                for (int j = 0; j < 4; ++j) {
                    const int tx = ((u0 + (j & 1)) % t.width + t.width) % t.width, ty = ((v0 + (j >> 1)) % t.height + t.height) % t.height;
                    const double wt = ((j & 1) ? fu : 1 - fu) * ((j >> 1) ? fv : 1 - fv);
                    const auto& e = t.texels[size_t(ty) * size_t(t.width) + size_t(tx)];
                    for (size_t k = 0; k < 4; ++k) c[k] += wt * double(e[k]);
                }
                if (std::lround(c[3] * 255) <= 0) continue;   // alpha test NOTEQUAL 0
                ctx.z[idx] = float(sdepth);
                if (fog_on) {
                    const double ff = fog_frac(double(z));
                    for (size_t k = 0; k < 3; ++k) c[k] = c[k] * (1.0 - ff) + fog_rgb[k] * ff;
                }
                blend_put(img, x, y, c, c[3]);
            }
    }
    // Transparent ones at the end of the scene (0x591130: back to front) through the Direct3D path 0x592980 → 0x578770 / 0x578ab0:
    // corner colour = hi-colour[face index +0x84] (5 bits << 3), with a texture without flag 0x800 white (0xff), image RGB565, alpha = min(L, 0x10000) · 255 >> 16 (0x592c6d–0x592c8b),
    // SRCALPHA/INVSRCALPHA, MODULATEALPHA, alpha test ≠ 0 (0x5787e5–0x578850); [0x614d68] = 1 under Wine (gdb) → no STIPPLEDALPHA
    // software path: qsort 0x594180 by +0x90 descending (signed), zigzag like the drawing routines, frame counter [0x5d6adc] per call
    static uint32_t trans_frames = 0;
    const bool odd_frame = (++trans_frames & 1) != 0;
    std::stable_sort(translucent.begin(), translucent.end(), [](const Translucent& a, const Translucent& b) {
        return a.soft && b.soft ? a.ikey > b.ikey : a.key > b.key;
    });
    for (const Translucent& t : translucent) {
        if (t.soft) {
            SoftTarget st{img, ctx.z, ctx.zi, *light->tables, *light->palette};
            soft_strip(t.sv, [&](const SoftVert& a, const SoftVert& b, const SoftVert& c) { soft_trans(st, a, b, c, t.color, odd_frame); });
            continue;
        }
        const auto& fc = (*light->palette)[size_t(t.color)];
        const std::array<double, 3> c = (t.timg && !t.tinted)
            ? std::array<double, 3>{1.0, 1.0, 1.0}
            : std::array<double, 3>{((fc.r >> 3) << 3) / 255.0, ((fc.g >> 3) << 3) / 255.0, ((fc.b >> 3) << 3) / 255.0};
        for (const Translucent::Tri& tri : t.tris) {
            const Proj &a = tri.pr[0], &b = tri.pr[1], &d = tri.pr[2];
            int al[3];
            for (size_t v = 0; v < 3; ++v) al[v] = std::clamp(tri.light[v], 0, 0x10000) * 255 >> 16;
            const double den = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
            if (std::fabs(den) < 1e-12) continue;
            const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, d.x})))), x1 = std::min(img.width - 1, int(std::ceil(std::max({a.x, b.x, d.x}))));
            const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, d.y})))), y1 = std::min(img.height - 1, int(std::ceil(std::max({a.y, b.y, d.y}))));
            if (x1 < x0 || y1 < y0) continue;
            if (tiles) tiles->mark_scene(x0, y0, x1, y1);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const double px = x + 0.5, py = y + 0.5;
                    const double l1 = ((b.y - d.y) * (px - d.x) + (d.x - b.x) * (py - d.y)) / den;
                    const double l2 = ((d.y - a.y) * (px - d.x) + (a.x - d.x) * (py - d.y)) / den;
                    const double l3 = 1 - l1 - l2;
                    if (l1 < 0 || l2 < 0 || l3 < 0) continue;
                    const double iw1 = l1 / a.z, iw2 = l2 / b.z, iw3 = l3 / d.z, zc = 1.0 / (iw1 + iw2 + iw3);
                    const size_t idx = size_t(y) * size_t(img.width) + size_t(x);
                    if (zc >= ctx.z[idx]) continue;
                    const double al8 = (iw1 * al[0] + iw2 * al[1] + iw3 * al[2]) * zc;   // Gouraud perspective-correct as in the opaque path
                    if (al8 <= 0) continue;                                                // alpha test NOTEQUAL 0
                    ctx.z[idx] = float(zc);
                    double cc[3] = {c[0], c[1], c[2]};
                    if (t.timg) {
                        const double w1 = iw1 * zc, w2 = iw2 * zc, w3 = iw3 * zc;
                        const auto tex = sample_bilinear(*t.timg, *t.remap, *light->palette,
                                                         tri.uv[0][0] * w1 + tri.uv[1][0] * w2 + tri.uv[2][0] * w3,
                                                         tri.uv[0][1] * w1 + tri.uv[1][1] * w2 + tri.uv[2][1] * w3);
                        for (size_t k = 0; k < 3; ++k) cc[k] *= tex[k];
                    }
                    if (fog_on) {
                        const double ff = fog_frac(zc);
                        for (size_t k = 0; k < 3; ++k) cc[k] = cc[k] * (1.0 - ff) + fog_rgb[k] * ff;
                    }
                    blend_put(img, x, y, cc, al8 / 255.0 * t.alpha);
                }
        }
    }
    if (depth) *depth = std::move(ctx.z);
    if (depth_i) *depth_i = std::move(ctx.zi);
}

} // namespace sfa::render
