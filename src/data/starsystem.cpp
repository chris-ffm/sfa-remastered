#include "data/starsystem.hpp"

#include <cstring>

namespace sfa::data {

namespace {
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
float bef(const uint8_t* p) { uint32_t u = be32(p); float f; std::memcpy(&f, &u, 4); return f; }
// u32 length, characters, padded to multiples of 4
std::string pstr(const uint8_t* b, size_t n, size_t& p) {
    if (p + 4 > n) throw StarSystemError("SYS: end of data");
    const uint32_t len = be32(b + p);
    if (p + 4 + len > n) throw StarSystemError("SYS: string extends beyond the chunk");
    std::string s(reinterpret_cast<const char*>(b + p + 4), len);
    s.resize(strnlen(s.c_str(), s.size()));
    p += 4 + ((len + 3) & ~3u);
    return s;
}
}

StarSystem parse_starsystem(const std::vector<uint8_t>& f) {
    if (f.size() < 12 || std::memcmp(f.data(), "FORM", 4) || std::memcmp(f.data() + 8, "SFAS", 4)) throw StarSystemError("not a star system (FORM SFAS)");
    StarSystem s;
    int sun = -1, last_planet = -1;
    size_t p = 12;
    while (p + 8 <= f.size()) {
        const std::string tag(reinterpret_cast<const char*>(&f[p]), 4);
        const uint32_t n = be32(&f[p + 4]);
        if (p + 8 + n > f.size()) throw StarSystemError("SYS: chunk extends beyond the file");
        const uint8_t* b = &f[p + 8];
        if (tag == "NAME") { size_t q = 0; s.name = pstr(b, n, q); }
        else if (tag == "QSS " && n >= 36) { for (size_t i = 0; i < 9; ++i) s.qss[i] = be32(b + i * 4); }
        else if (tag == "SUN ") {
            Body o; o.kind = BodyKind::Sun;
            o.pos = {bef(b), bef(b + 4), bef(b + 8)};
            o.packed = be32(b + 12);
            size_t q = 16;
            o.texture_label = pstr(b, n, q);
            o.name = pstr(b, n, q);
            o.parent = -1;
            sun = int(s.bodies.size());
            s.bodies.push_back(std::move(o));
        } else if (tag == "PLAN" || tag == "MOON" || tag == "BELT") {
            Body o;
            o.kind = tag == "PLAN" ? BodyKind::Planet : tag == "MOON" ? BodyKind::Moon : BodyKind::Belt;
            o.kind_field = int(be32(b));
            o.pos = {bef(b + 4), bef(b + 8), bef(b + 12)};
            o.packed = be32(b + 16);
            size_t q = 20;
            o.texture_label = pstr(b, n, q);
            o.name = pstr(b, n, q);
            if (q + 24 > n) throw StarSystemError("SYS: too short for orbit data");
            o.semi_major = bef(b + q); o.semi_minor = bef(b + q + 4); o.angle_a = bef(b + q + 8);
            o.angle_b = bef(b + q + 12); o.focal_distance = bef(b + q + 16); o.period_ms = bef(b + q + 20);
            o.parent = o.kind == BodyKind::Moon ? last_planet : sun;
            if (o.kind != BodyKind::Moon) last_planet = int(s.bodies.size());
            s.bodies.push_back(std::move(o));
        }
        p += 8 + n + (n & 1);
    }
    return s;
}

} // namespace sfa::data
