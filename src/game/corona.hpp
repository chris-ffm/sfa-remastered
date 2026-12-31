#pragma once
// Haze (planets) and corona (suns) as the ring `crna` around the body.
#include <array>
#include <bit>
#include <cstdint>
#include <functional>
#include <vector>

namespace sfa::game {

// 0x536d70(+0x2c): haze only for texture index − 7 ∈ {6, 8, 16, 18} (pltxt6/8/16/18)
bool body_has_haze(int texture);
// Dunstfarbe: Byte [0x62e866] = T0[RGB555(12, 12, 22)] (0x536bb0)
constexpr std::array<int, 3> kHazeRgb5{12, 12, 22};
// corona colour: table 0x6064b0[texture index] (set at 0x533525–0x5335de), 5 bit channels
std::array<int, 3> corona_rgb5(int texture);
// scaling of the ring to the body radius: haze 0.9 (0x5a8060), corona 1.0
constexpr double kHazeScale = 0.9, kCoronaScale = 1.0;

// light bonus per ring point (mesh +0x24, 0x585460: L = 0x582170 + bonus) and flicker of the corona
struct CoronaState {
    std::vector<float> light;    // per point of the model
    std::vector<int> points;     // list of the inner points (helper structure +0xc), count +0x14
    std::vector<int> dir;        // direction per list point (+0x10): +1 / −1
    uint32_t acc_ms = 0;         // time sum +0x18
    float spin = 0.0f;           // rotation angle of the ring about its z axis (node +0x94)
    float spin_step = std::bit_cast<float>(0x393702d3u);   // rotation step +0xa0 from 0x57cf10, consumed in the first node tick
    std::array<double, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};  // ring node +0x68: 0x57d400 turns it from the previous orientation towards the camera
    bool aim_due = false;        // corona: 0x4684f8 aligns only in the 125 ms step, haze (0x4684c3) in every frame
};

// haze (0x535285–0x5352ab): 1.0 for |p| ≤ 1, otherwise 0 (points in model units, ring r = 0.9 / 1.25): bright at the body, fading outwards
CoronaState haze_init(const std::vector<std::array<float, 3>>& points);
// corona (0x535499–0x5355b8): inner points (|p| ≤ 1) in model order into the list, then per list point rand() (0x596f40) > 0x3fff → direction −1
// and start 0.33 (0x3ea8f5c3), otherwise +1 and 1.0; outside 0
CoronaState corona_init(const std::vector<std::array<float, 3>>& points, const std::function<int()>& crt_rand);
// tick 0x468420 (kind 4, per frame): sum += frame time; above 125 ms sum −= 125 · ((sum − 1) / 125), then per list point
// bonus ± rand15 (0x454090) · [0x5a63d0]; +: ≥ 1.0 → 1.0 and −1; −: < 0.66 (0x3f28f5c3) → 0.66 and +1 (0x468559–0x4685f6)
void corona_step(CoronaState& c, uint32_t frame_ms, const std::function<int()>& script_rand);
// ring rotation: 0x5352e5 (haze) / 0x5355dd (corona) set 0x57cf10(0, 0, 1.745e−4 = 0x393702d3) on the ring node; the node tick
// 0x57d260 → 0x57cf40 adds it (0x57ae70, float), sets the steps to 0 (0x57cf5d → 0x57b1c0) and forms +0x44 = +0x68 · Rz
// (0x57b380, 0x57b090). So the ring turns only once by 1.745e−4 rad (gdb 2026-11-30: the only write access to +0xa0 after the
// setting is 0x57b1d5 in the first tick).
// The body itself gets no rotation (no further 0x57cf10 calls in the system setup 0x534de0).
void ring_spin_step(CoronaState& c);

} // namespace sfa::game
