#include "data/shipdef.hpp"

#include <cstdint>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace sfa::data {

namespace {
std::string trim(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> o;
    std::string cur;
    for (char c : s) { if (c == sep) { o.push_back(trim(cur)); cur.clear(); } else cur.push_back(c); }
    o.push_back(trim(cur));
    return o;
}
std::array<double, 3> vec3(const std::string& v) {
    std::array<double, 3> a{};
    std::istringstream in(v);
    in >> a[0] >> a[1] >> a[2];
    return a;
}
}

ShipDef parse_shipdef(const std::string& text, const std::string& id) {
    ShipDef d;
    d.id = id;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t colon = line.find(':');
        if (colon == std::string::npos) { d.unknown.push_back(line); continue; }
        const std::string key = lower(trim(line.substr(0, colon)));
        const std::string val = trim(line.substr(colon + 1));
        auto num = [&] { return std::atof(val.c_str()); };
        if (key == "name") d.name = val;
        else if (key == "class") d.klass = val;
        else if (key == "type") { d.object_type = val; for (char& ch : d.object_type) ch = char(std::tolower(static_cast<unsigned char>(ch))); }
        else if (key == "maxacceleration") d.max_acceleration = vec3(val);
        else if (key == "maxangularacceleration") d.max_angular_acceleration = vec3(val);
        else if (key == "maxangularvelocity") d.max_angular_velocity = vec3(val);
        else if (key == "maxvelocity") d.max_velocity = num();
        else if (key == "scale") d.scale = num();
        else if (key == "armorrating") d.armor_rating *= num();   // 0x518730: FMUL [ESI+0x104], multiplied by DamageModifier (0x518810)
        else if (key == "generator") {
            auto f = split(val, ':');
            Generator g;
            g.name = f.size() > 0 ? f[0] : "";
            g.max_power = f.size() > 1 ? std::atoi(f[1].c_str()) : 0;
            g.max_connections = f.size() > 2 ? std::atoi(f[2].c_str()) : 0;
            g.damage_func = f.size() > 3 ? f[3] : "";
            d.generators.push_back(g);
        } else if (key == "resource") {
            auto f = split(val, ':');
            Resource r;
            r.name = f.size() > 0 ? f[0] : "";
            auto lp = r.name.find('(');
            if (lp != std::string::npos && r.name.back() == ')') { r.parent = r.name.substr(lp + 1, r.name.size() - lp - 2); r.name = trim(r.name.substr(0, lp)); }
            if (f.size() > 1) r.activate = f[1];
            if (f.size() > 2) r.use = f[2];
            if (f.size() > 3) r.damage = f[3];
            if (f.size() > 4) r.repair = f[4];
            if (f.size() > 5) r.repair_ms = std::atoi(f[5].c_str());
            if (f.size() > 6) r.power = std::atoi(f[6].c_str());
            if (f.size() > 7) r.on = lower(f[7]) != "off";
            if (f.size() > 8) r.animation = f[8];
            d.resources.push_back(std::move(r));
        } else if (key == "primary" || key == "secondary") {
            auto f = split(val, ':');
            Connection c;
            std::string p = f.size() > 0 ? f[0] : "";
            if (!p.empty() && p[0] == '*') { c.permanent = true; p = p.substr(1); }
            c.max_power = std::atoi(p.c_str());
            c.resource = f.size() > 1 ? f[1] : "";
            (key == "primary" ? d.primary : d.secondary).push_back(c);
        } else if (key == "system") {
            // System: name:value:doFunc:damFunc:repairFunc:ms:(list)
            const size_t lp = val.find('(');
            auto f = split(lp == std::string::npos ? val : val.substr(0, lp), ':');
            System s;
            s.name = f.size() > 0 ? f[0] : "";
            if (f.size() > 1) s.value = std::atoi(f[1].c_str());
            if (f.size() > 2) s.run_func = f[2];
            if (f.size() > 3) s.damage_func = f[3];
            if (f.size() > 4) s.repair_func = f[4];
            if (f.size() > 5) s.repair_ms = std::atoi(f[5].c_str());
            if (lp != std::string::npos) {
                size_t rp = val.rfind(')');
                std::string list = val.substr(lp + 1, (rp == std::string::npos ? val.size() : rp) - lp - 1);
                for (auto& n : split(list, ',')) if (!n.empty()) s.resources.push_back(n);
            }
            d.systems.push_back(std::move(s));
        } else if (key == "screen") { auto f = split(val, ':'); d.screens.push_back({f[0], f.size() > 1 ? f[1] : ""}); }
        else if (key == "selectscreen") d.select_screen = val;
        else if (key == "radarbase") d.radar_base = val;
        else if (key == "radarsection") { auto f = split(val, ':'); d.radar_sections.push_back({f[0], f.size() > 1 ? f[1] : ""}); }
        else if (key == "damagemodifier") {   // 0x518810: without a name → ArmorRating × value (like 0x518730 FMUL)
            auto f = split(val, ':');
            if (f.size() == 1) d.armor_rating *= std::atof(f[0].c_str());
            else d.damage_modifier[f[0]] = std::atof(f[1].c_str());
        }
        else if (key == "immunephaser") d.immune_phaser.push_back(val);
        else if (key == "immunephoton") d.immune_photon.push_back(val);
        else if (key == "immunedisable") d.immune_disable.push_back(val);
        else if (key == "immunenormal") d.immune_normal.push_back(val);
        else if (key == "disable") d.disable.push_back(val);
        else if (key == "disablewithship") d.disable_with_ship.push_back(val);
        else if (key == "blowup") d.blow_up.push_back(val);
        else if (key == "hide") d.hide.push_back(val);
        else if (key == "redalert") d.red_alert.push_back(val);
        else if (key == "yellowalert") d.yellow_alert.push_back(val);
        else if (key == "greenalert") d.green_alert.push_back(val);   // 0x51ac30; not used in any .SHP
        else if (key == "recharge") { auto f = split(val, ':'); d.recharge.push_back({f[0], f.size() > 1 ? std::atoi(f[1].c_str()) : 0}); }
        else if (key == "activatetime") { auto f = split(val, ':'); d.activate_time.push_back({f[0], f.size() > 1 ? std::atoi(f[1].c_str()) : 0}); }
        else if (key == "deathcondition") d.death_condition = val;
        else if (key == "primaryname") d.primary_name = val;
        else if (key == "secondaryname") d.secondary_name = val;
        else if (key == "primarydamage") d.primary_damage = num();
        else if (key == "secondarydamage") d.secondary_damage = num();
        else if (key == "photoncolor") d.photon_color = val;
        else if (key == "phasercolor") d.phaser_color = val;
        else if (key == "texture") d.texture = val;
        else if (key == "numtorpedoes") d.num_torpedoes = int16_t(std::atoi(val.c_str()));   // 0x51ab80: atoi 0x596ee0, as WORD
        else if (key == "animation") {
            auto f = split(val, ':');
            d.animations[f[0]] = f.size() > 1 ? f[1] : "";
            if (f.size() > 1 && !f[1].empty()) {
                const bool rev = f[1][0] == '-';
                d.anim_list.push_back({lower(f[0]), rev ? f[1].substr(1) : f[1], f.size() > 2 ? lower(f[2]) : "", rev ? -1 : 1});
            }
        }
        else if (key == "range") { auto f = split(val, ':'); d.ranges.push_back({lower(f[0]), f.size() > 1 ? std::atof(f[1].c_str()) : 0}); }
        else if (key == "personality") d.personality = vec3(val);
        else if (key == "fleewhen") d.flee_when.push_back(val);
        else if (key == "attackwhen") d.attack_when.push_back(val);
        else if (key == "mintimeinsectorecloak") std::sscanf(val.c_str(), "%f", &d.min_recloak);   // 0x518330
        else if (key == "maxaitimeinseccloaked") std::sscanf(val.c_str(), "%f", &d.max_ai_cloaked);   // 0x518360
        else if (key == "primaryefficiency" || key == "secondaryefficiency" || key == "secondaryvelocity" || key == "secondarytracking" ||
                 key == "secondarydissipationrate" || key == "secondaryangularvelocity" || key == "secondaryangularacceleration" ||
                 key == "secondaryacceleration" || key == "secondarytype" || key == "photonsound" || key == "phasersound" ||
                 key == "immunephaser" || key == "animspeed")
            d.other[key] = val;
        else d.unknown.push_back(line);
    }
    // 0x517f85: without RadarBase and RadarSection the original loads <ship folder>.rad.
    if (d.radar_base.empty() && d.radar_sections.empty()) d.radar_base = d.id + ".rad";
    return d;
}

std::array<int, 3> shp_color5(const std::string& value, const std::array<int, 3>& fallback) {
    std::string n = value;
    for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (n == "red") return {31, 0, 0};
    if (n == "green") return {0, 31, 0};
    if (n == "blue") return {0, 0, 31};
    const size_t a = n.find(',');
    if (a == std::string::npos) return fallback;
    const size_t b = n.find(',', a + 1);
    if (b == std::string::npos) return fallback;
    auto part = [](const std::string& t) { return int(std::atof(t.c_str()) * 31.0); };
    return {part(n.substr(0, a)), part(n.substr(a + 1, b - a - 1)), part(n.substr(b + 1))};
}

} // namespace sfa::data
