#include "data/screendef.hpp"

#include <cctype>
#include <cstdlib>
#include <sstream>

namespace sfa::data {

namespace {
std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> o; std::string cur;
    for (char c : s) { if (c == sep) { o.push_back(cur); cur.clear(); } else cur.push_back(c); }
    o.push_back(cur);
    return o;
}
}

ScreenDef parse_screendef(const std::string& text) {
    ScreenDef d;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t a = 0;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t')) ++a;
        line = line.substr(a);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        key = lower(key);
        if (key == "background") ls >> d.background;
        else if (key == "3d") {
            std::string rest; ls >> rest;
            auto f = split(rest, ',');
            if (f.size() >= 4) { d.has_3d = true; d.view3d = {std::atoi(f[0].c_str()), std::atoi(f[1].c_str()), std::atoi(f[2].c_str()), std::atoi(f[3].c_str())}; }
            if (f.size() >= 5) d.view3d_border = f[4];
        } else if (key == "interface") {
            Interface i; std::string rect;
            ls >> i.name >> i.mask >> rect;
            auto f = split(rect, ',');
            if (f.size() >= 4) i.rect = {std::atoi(f[0].c_str()), std::atoi(f[1].c_str()), std::atoi(f[2].c_str()), std::atoi(f[3].c_str())};
            if (f.size() >= 5) i.gfx = f[4];
            d.interfaces.push_back(std::move(i));
        } else if (key == "radar" || key == "playerdamage" || key == "targetdamage" || key == "submenu" || key == "billboard" || key == "phaser" ||
                   key == "photon" || key == "numphoton" || key == "speed" || key == "alert" || key == "fphaser" || key == "fphoton" ||
                   key == "fnumphoton") {
            Widget w; w.type = key; std::string gfx;
            ls >> w.iface >> w.mask >> gfx;
            if (!gfx.empty()) w.gfx = split(gfx, ',');
            d.widgets.push_back(std::move(w));
        } else if (key == "region") {
            ScreenRegion r; std::string pts;
            ls >> r.name >> pts >> r.target >> r.mdf >> r.sound;
            auto f = split(pts, ',');
            for (size_t i = 0; i + 1 < f.size(); i += 2) r.pts.push_back({std::atoi(f[i].c_str()), std::atoi(f[i + 1].c_str())});
            d.regions.push_back(std::move(r));
        } else d.other.push_back(line);
    }
    return d;
}

} // namespace sfa::data
