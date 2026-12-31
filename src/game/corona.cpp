#include "game/corona.hpp"

#include <bit>
#include <cmath>

namespace sfa::game {

bool body_has_haze(int texture) {
    const int t = texture - 7;
    return t == 6 || t == 8 || t == 16 || t == 18;
}

std::array<int, 3> corona_rgb5(int texture) {
    static constexpr std::array<std::array<int, 3>, 8> kTable{{{3, 3, 22}, {22, 22, 31}, {29, 29, 29}, {31, 15, 4},
                                                              {28, 0, 0}, {31, 28, 23}, {31, 25, 6}, {24, 24, 24}}};
    return kTable[size_t(texture) & 7];
}

namespace {
// fcom |p| (0x57add0) against the body radius, "test ah, 0x41; jne" = less than or equal (0x535291–0x5352a0, 0x5354ae–0x5354ba)
bool inside(const std::array<float, 3>& p) { return std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) <= 1.0f; }
}

CoronaState haze_init(const std::vector<std::array<float, 3>>& points) {
    CoronaState c;
    for (const auto& p : points) c.light.push_back(inside(p) ? 1.0f : 0.0f);
    return c;
}

CoronaState corona_init(const std::vector<std::array<float, 3>>& points, const std::function<int()>& crt_rand) {
    CoronaState c;
    for (size_t i = 0; i < points.size(); ++i) {
        c.light.push_back(0.0f);
        if (inside(points[i])) c.points.push_back(int(i));
    }
    for (int p : c.points) {
        c.dir.push_back(crt_rand() > 0x3fff ? -1 : 1);
        c.light[size_t(p)] = c.dir.back() > 0 ? 1.0f : std::bit_cast<float>(0x3ea8f5c3u);
    }
    return c;
}

void corona_step(CoronaState& c, uint32_t frame_ms, const std::function<int()>& script_rand) {
    c.acc_ms += frame_ms;
    if (c.acc_ms <= 125) return;
    c.acc_ms -= 125 * ((c.acc_ms - 1) / 125);
    c.aim_due = true;   // 0x468554
    const float step = std::bit_cast<float>(0x36000100u), lo = std::bit_cast<float>(0x3f28f5c3u);   // [0x5a63d0] ≈ 1,907e−6; 0,66
    for (size_t i = 0; i < c.points.size(); ++i) {
        float& v = c.light[size_t(c.points[i])];
        const float d = float(script_rand()) * step;
        if (c.dir[i] > 0) {
            v += d;
            if (v >= 1.0f) { v = 1.0f; c.dir[i] = -1; }
        } else {
            v -= d;
            if (v < lo) { v = lo; c.dir[i] = 1; }
        }
    }
}

void ring_spin_step(CoronaState& c) {
    c.spin += c.spin_step;
    c.spin_step = 0.0f;
}

} // namespace sfa::game
