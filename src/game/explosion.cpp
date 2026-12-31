#include "game/explosion.hpp"

#include <cstdio>
#include <sstream>

namespace sfa::game {

ExplosionTable parse_explosions(const std::string& cfg, const std::function<bool(const std::string&, int)>& frame_exists) {
    ExplosionTable out;
    std::istringstream in(cfg);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f;   // fields at ":", spaces after it skipped
        for (size_t p = 0;;) {
            const size_t e = line.find(':', p);
            f.push_back(line.substr(p, e == std::string::npos ? e : e - p));
            if (e == std::string::npos) break;
            p = e + 1;
            while (p < line.size() && line[p] == ' ') ++p;
        }
        const int type = f[0] == "fire1" ? kExplosionFire1 : f[0] == "fire2" ? kExplosionFire2 : f[0] == "phaser" ? kExplosionPhaser : -1;
        if (type < 0 || f.size() < 3) continue;
        ExplosionSet s;
        if (f[1] == "transparent") {
            if (f.size() < 4 || std::sscanf(f[2].c_str(), "%d,%d,%d", &s.color[0], &s.color[1], &s.color[2]) != 3) continue;
            s.tinted = true;
            s.name = f[3];
        } else if (f[1] == "opaque") {
            s.name = f[2];
        } else {
            continue;
        }
        while (frame_exists(s.name, s.frames + 1)) ++s.frames;
        if (s.frames > 0) out[size_t(type)].push_back(std::move(s));
    }
    return out;
}

bool explosion_step(ExplosionAnim& a, int frames, int64_t now) {
    const int64_t steps = a.last_ms < 0 ? 1 : (now - a.last_ms) * kExplosionRate / 1000;
    if (steps <= 0) return false;
    a.last_ms = now;
    for (int64_t i = 0; i < steps; ++i)
        if (++a.frame >= frames) return true;
    return false;
}

} // namespace sfa::game
