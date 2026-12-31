#pragma once
// Image of the tractor beam (0x53e510 … 0x53ec20): model OBJECTS/TRAC (TRACTOR.LWO, cone along +z)
// from the attachment point of the tug to the target, colour = disabling colour of the tug (+0x141), light bonus per point flickers.
#include <array>
#include <functional>
#include <vector>

namespace sfa::game {

struct TractorBeamFx {
    std::vector<std::array<float, 3>> points;   // mesh points of the copy (0x57ca70)
    std::vector<float> light;                   // light bonus per point (mesh +0x24)
    std::vector<int> dir;                       // direction per point +1 / −1 (beam +0xc)
    float max_z = 0;                            // largest z of the template ([0x607134], 0x53e6dd–0x53e71a)
    float len = 0;                              // length (beam +0x14)
};

// cross-section 0x53e5c2: r_target < 30 (0x41f00000) → r · 1.5 (0x5a817c), otherwise r · 2/3 (0x5a8180)
float tractor_beam_width(float target_radius);

// 0x53e660 (on attaching): per point rand15 & 1 → direction +1, otherwise −1; template z > 1.0 → bonus 0, otherwise rand15 · 1/32767 (0x5a818c);
// only points with z ≠ 0: x, y · width and z = z / max_z · length. rand = common random generator 0x454090.
TractorBeamFx tractor_beam_init(const std::vector<std::array<float, 3>>& tmpl, float width, float len, const std::function<int()>& rand);

// 0x53eb30 (per ship tick from 0x53e9d0): points with template z ≤ 1.0: bonus ± 0.05 (0x5a8194), at ≥ 0.75 → 0.75 and −1,
// at ≤ 0 → 0 and +1, then rand15 < 0x7ff → reverse the direction. Points with z ≠ 0: z = z / max_z · length.
void tractor_beam_step(TractorBeamFx& fx, const std::vector<std::array<float, 3>>& tmpl, float len, const std::function<int()>& rand);

} // namespace sfa::game
