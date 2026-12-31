#include "game/tractor_beam.hpp"

#include <bit>
#include <cstdint>
#include <cstring>

namespace sfa::game {

namespace {
// comparisons of the original on the bit patterns (cmp with integer, 0x53e752, 0x53eb5b, 0x53eb7b, 0x53eba5)
int32_t bits(float f) { int32_t i; std::memcpy(&i, &f, 4); return i; }
constexpr int32_t kOne = 0x3f800000, kMax = 0x3f400000;   // 1.0 and 0.75
constexpr float kWide = std::bit_cast<float>(0x3f2aaaabu);    // [0x5a8180] = 2/3
constexpr float kInv = std::bit_cast<float>(0x38000100u);     // [0x5a818c] ≈ 1/32767
}

float tractor_beam_width(float target_radius) {
    return target_radius < 30.0f ? target_radius * 1.5f : target_radius * kWide;
}

TractorBeamFx tractor_beam_init(const std::vector<std::array<float, 3>>& tmpl, float width, float len, const std::function<int()>& rand) {
    TractorBeamFx fx;
    fx.points = tmpl;
    fx.light.assign(tmpl.size(), 0.0f);
    fx.dir.assign(tmpl.size(), 1);
    fx.len = len;
    for (const auto& p : tmpl) if (p[2] > fx.max_z) fx.max_z = p[2];   // 0x53e6f0: fcomp, Start 0
    for (size_t i = 0; i < tmpl.size(); ++i) {
        fx.dir[i] = (rand() & 1) ? 1 : -1;                                      // 0x53e72c
        fx.light[i] = bits(tmpl[i][2]) > kOne ? 0.0f : float(rand()) * kInv;   // 0x53e752–0x53e781
        if ((bits(tmpl[i][2]) & 0x7fffffff) == 0) continue;                    // 0x53e78f
        fx.points[i][0] *= width;
        fx.points[i][1] *= width;
        fx.points[i][2] = tmpl[i][2] / fx.max_z * len;
    }
    return fx;
}

void tractor_beam_step(TractorBeamFx& fx, const std::vector<std::array<float, 3>>& tmpl, float len, const std::function<int()>& rand) {
    fx.len = len;
    for (size_t i = 0; i < tmpl.size() && i < fx.points.size(); ++i) {
        if (bits(tmpl[i][2]) <= kOne) {   // 0x53eb5b: jg skips bonus and random number
            float& l = fx.light[i];
            if (fx.dir[i] > 0) {
                l = l + 0.05f;
                if (bits(l) >= kMax) { l = 0.75f; fx.dir[i] = -1; }
            } else {
                l = l - 0.05f;
                if (bits(l) <= 0) { l = 0.0f; fx.dir[i] = 1; }
            }
            if (rand() < 0x7ff) fx.dir[i] = -fx.dir[i];   // 0x53ebb2
        }
        if ((bits(tmpl[i][2]) & 0x7fffffff) != 0) fx.points[i][2] = tmpl[i][2] / fx.max_z * len;   // 0x53ebc4
    }
}

} // namespace sfa::game
