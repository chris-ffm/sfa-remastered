#include "data/damage_areas.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace sfa::data {

namespace {
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(uint8_t(s[a]))) ++a;
    while (b > a && std::isspace(uint8_t(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// List after the colon, separated by commas (0x515bde: skip leading white space)
std::vector<std::string> list_after_colon(const std::string& line) {
    std::vector<std::string> out;
    const auto c = line.find(':');
    if (c == std::string::npos) return out;
    std::stringstream ss(line.substr(c + 1));
    std::string item;
    while (std::getline(ss, item, ',')) {
        item = trim(item);
        for (auto& ch : item) ch = char(std::tolower(uint8_t(ch)));
        if (!item.empty()) out.push_back(item);
    }
    return out;
}
}

int DamageAreas::zone_of(int object, int poly) const {
    if (object < 0 || size_t(object) >= poly_zone.size()) return 0;
    const auto& v = poly_zone[size_t(object)];
    return poly >= 0 && size_t(poly) < v.size() ? v[size_t(poly)] : 0;
}

int DamageAreas::zone_of_model_poly(const std::vector<size_t>& base, size_t poly) const {
    for (size_t o = base.size(); o-- > 0;)
        if (poly >= base[o]) return zone_of(int(o), int(poly - base[o]));
    return 0;
}

DamageAreas parse_damage_areas(const std::string& text) {
    DamageAreas d;
    std::stringstream in(text);
    std::string line;
    // Line reader 0x54a4f0: loose file, opened with fopen (0x5497b0 → 0x597d70, flag 0x4) → fgets 0x599530. At end of file
    // the buffer stays unchanged (0x599587…0x59958b), so the last line is evaluated once more.
    auto next = [&]() -> const std::string& {
        std::string l;
        if (std::getline(in, l)) line = std::move(l);
        return line;
    };
    const int nz = std::atoi(next().c_str());
    for (int i = 0; i < nz; ++i) {
        DamageAreas::Zone z;
        z.resources = list_after_colon(next());
        z.systems = list_after_colon(next());
        d.zones.push_back(std::move(z));
    }
    const int ng = std::atoi(next().c_str());
    int obj = 0, cnt = 0;   // [esp+0x2c]/[esp+0x40]: "%d %d" (0x5c5940) leaves values that were not read as they are (initial value not set in the original)
    for (int g = 0; g < ng; ++g) {
        std::sscanf(next().c_str(), "%d %d", &obj, &cnt);
        if (obj < 0) obj = 0;
        if (d.poly_zone.size() <= size_t(obj)) d.poly_zone.resize(size_t(obj) + 1);
        auto& v = d.poly_zone[size_t(obj)];
        DamageAreas::Group grp{obj, {}};
        for (int p = 0; p < cnt; ++p) {
            const int z = std::atoi(next().c_str());
            grp.zones.push_back(z);
            if (v.size() <= size_t(p)) v.resize(size_t(p) + 1, 0);
            v[size_t(p)] = z;   // 0x57e650: only polygon p, the others stay
        }
        d.groups.push_back(std::move(grp));
    }
    return d;
}

} // namespace sfa::data
