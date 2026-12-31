#include "formats/lwo.hpp"

#include "formats/image.hpp"

#include <cmath>
#include <cstring>
#include <map>

namespace sfa::formats {

std::string Surface::texture_base() const {
    if (texture.empty() || texture == "(none)") return {};
    auto cut = texture.find_last_of("\\/");
    return cut == std::string::npos ? texture : texture.substr(cut + 1);
}

namespace {
struct Rd {
    const std::vector<uint8_t>& d;
    size_t p;
    size_t end;
    uint16_t u16() { need(2); uint16_t v = uint16_t(d[p] << 8 | d[p + 1]); p += 2; return v; }
    uint32_t u32() { need(4); uint32_t v = uint32_t(d[p]) << 24 | uint32_t(d[p + 1]) << 16 | uint32_t(d[p + 2]) << 8 | d[p + 3]; p += 4; return v; }
    float f32() { uint32_t b = u32(); float f; std::memcpy(&f, &b, 4); return f; }
    void need(size_t n) const { if (p + n > end) throw FormatError("LWO: end of data"); }
    std::string cstr() {   // NUL-terminated, padded to even length
        std::string s;
        while (p < end && d[p]) s.push_back(char(d[p++]));
        ++p;
        if ((s.size() + 1) & 1) ++p;
        return s;
    }
};
}

Lwo read_lwo(const std::vector<uint8_t>& f) {
    if (f.size() < 12 || std::memcmp(f.data(), "FORM", 4) || std::memcmp(f.data() + 8, "LWOB", 4)) throw FormatError("not a LWOB");
    Lwo o;
    std::map<std::string, size_t> by_name;
    size_t p = 12;
    while (p + 8 <= f.size()) {
        char tag[5] = {};
        std::memcpy(tag, &f[p], 4);
        Rd r{f, p + 4, f.size()};
        uint32_t n = r.u32();
        size_t body = p + 8, end = body + n;
        if (end > f.size()) throw FormatError("LWO: chunk extends beyond the end of the file");
        Rd c{f, body, end};
        const std::string t = tag;
        if (t == "PNTS") {
            while (c.p + 12 <= end) { float x = c.f32(), y = c.f32(), z = c.f32(); o.points.push_back({x, y, z}); }
        } else if (t == "SRFS") {
            while (c.p < end) { std::string s = c.cstr(); if (!s.empty()) o.surface_names.push_back(s); }
        } else if (t == "POLS") {
            while (c.p + 2 <= end) {
                LwoPoly pl;
                uint16_t nv = c.u16();
                for (uint16_t i = 0; i < nv; ++i) pl.verts.push_back(c.u16());
                int16_t s = int16_t(c.u16());
                if (s < 0) {   // detail surfaces: further polygons follow that belong to this one
                    uint16_t nd = c.u16();
                    for (uint16_t i = 0; i < nd; ++i) { uint16_t m = c.u16(); c.p += size_t(m) * 2 + 2; }
                    s = int16_t(-s);
                }
                pl.surface = s - 1;
                o.polys.push_back(std::move(pl));
            }
        } else if (t == "SURF") {
            Surface s;
            s.name = c.cstr();
            while (c.p + 6 <= end) {
                char st[5] = {};
                std::memcpy(st, &f[c.p], 4);
                c.p += 4;
                uint16_t sn = c.u16();
                size_t sbeg = c.p, send = sbeg + sn;
                if (send > end) break;
                const std::string tt = st;
                Rd q{f, sbeg, send};
                if (tt == "COLR" && sn >= 3) { s.color = {f[sbeg], f[sbeg + 1], f[sbeg + 2]}; }
                else if (tt == "FLAG") s.flags = q.u16();
                else if (tt == "LUMI") s.luminosity = int16_t(q.u16());
                else if (tt == "DIFF") s.diffuse = int16_t(q.u16());
                else if (tt == "REFL") s.reflection = int16_t(q.u16());   // 0x59036b
                else if (tt == "SPEC") s.specular = int16_t(q.u16());     // 0x5903a5
                else if (tt == "TRAN") s.transparent = q.u16() != 0;     // 0x590545
                else if (tt == "TIMG") s.texture = q.cstr();
                else if (tt == "CTEX") s.ctex = q.cstr();
                else if (tt == "TFLG") s.tflags = q.u16();
                else if (tt == "TSIZ" && sn >= 12) s.tsize = {q.f32(), q.f32(), q.f32()};
                else if (tt == "TCTR" && sn >= 12) s.tcenter = {q.f32(), q.f32(), q.f32()};
                else if (tt == "SMAN" && sn >= 4) s.smooth = q.f32();
                c.p = send;
            }
            by_name[s.name] = o.surfaces.size();
            o.surfaces.push_back(std::move(s));
        }
        p = end + (n & 1);
    }
    return o;
}

std::array<float, 3> poly_normal(const Lwo& m, size_t poly) {
    const auto& v = m.polys[poly].verts;
    auto sub = [&](size_t i, size_t j) {
        const auto& a = m.points[v[i]]; const auto& b = m.points[v[j]];
        return std::array<float, 3>{a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    };
    auto norm = [](std::array<float, 3> x) {
        const float l = float(std::sqrt(double(x[0]) * x[0] + double(x[1]) * x[1] + double(x[2]) * x[2]));
        if (l > 0.f) for (auto& c : x) c /= l;
        return x;
    };
    if (v.size() < 3) return {0, 0, 0};
    size_t k = 0;
    std::array<float, 3> a{}, b{};
    for (; k + 2 < v.size(); ++k) {
        a = norm(sub(k + 1, k));
        b = norm(sub(k + 2, k + 1));
        if (std::fabs(double(a[0]) * b[0] + double(a[1]) * b[1] + double(a[2]) * b[2]) != 1.0) break;
    }
    if (v.size() - k == 2) return {0, 0, 0};                  // only collinear corners (flag 0x40)
    return norm({a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]});
}

} // namespace sfa::formats
