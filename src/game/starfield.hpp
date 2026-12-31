#pragma once
// Star background of the original (table 0x603d84, 200 entries of 24 bytes).
// It is generated with the random numbers of the scripts (0x454080/0x454090), at simulation start and anew on every system change.
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

constexpr int kStarCount = 200;   // fixed loop 0x603d8c … 0x605048 in 0x5375f0

enum StarType : int { kStarNone = 0, kStarTwinkle = 1, kStarFixed = 2, kStarCross = 3, kStarGalaxy = 4 };

struct Star {
    std::array<float, 3> pos{};   // direction (length 16; galaxies 24)
    int type = kStarNone;         // +0x0c
    int param = 0;                // +0x10: type 1 base brightness 0…0x8000, in the frame continually the twinkled brightness
    uint32_t value = 0;           // +0x14: type 1 twinkle phase 0…255, type 2 palette index, type 3 RGB555 colour
    std::string galaxy;           // type 4: object name (folder under OBJECTS)
    std::array<double, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};   // type 4: rotation of the model node (node+0x68), row by row
};

constexpr int kDustCount = 48;   // [0x6054a8] = 0x30 (0x537c70)

// Space dust (table 0x6065a0, 16 bytes per entry): state 1 = create anew, 2 = visible. The position is in the space world · 9
// (in warp · 0.04, 0x531fc0), so that the particles pass the camera nine times faster than the world.
struct DustParticle {
    int state = 0;                // +0
    std::array<float, 3> pos{};   // +4 … +0xc
};

struct Starfield {
    std::array<Star, kStarCount> stars{};
    std::array<DustParticle, kDustCount> dust{};
    int dust_count = 0;           // [0x6054a8]: 0 before 0x537c70
    int dust_ship = -1;           // [0x603d58]: player ship in the last frame (−1 = none)
    bool dust_warp = false;       // [0x5d0054]: warp bit of the player in the last frame
    std::array<int, 256> twinkle{};                       // 0x605048: twinkle values ±8191
    std::array<int, 5> cross_levels{0x2666, 0x4ccc, 0x9999, 0x4ccc, 0x2666};   // 0x606b38: brightness of the cross arms from outside inwards and out again
};

using RandFn = std::function<int()>;        // 0x454090
using ShadeFn = std::function<int(int)>;    // table 1 of the palette for white: T1[T0[0x7fff]·256 + level] (byte 0x6336cf)

// 0x537950: direction (1, 0, 0) with twelve rotations X Y Z X Z Y Y X Z Y Z X by rand · 2π/32767 (0x5a8094), then ·16
std::array<float, 3> star_direction(const RandFn& rand);
// 0x5375f0: all 200 entries anew; existing galaxies are freed first (0x469d90 → callback 0x537bb0, one rand).
// backgrounds: objects with "Type: background" as 0x4682b0 returns them (OBJECTS folders by strcmp, first contiguous run)
void starfield_generate(Starfield& f, const std::vector<std::string>& backgrounds, const RandFn& rand, const ShadeFn& white_shade);
// 0x537c70: twinkle table of 256 rand (the caller has set srand(0)), cross levels, then 0x5375f0
void starfield_init(Starfield& f, const std::vector<std::string>& backgrounds, const RandFn& rand, const ShadeFn& white_shade);
// viewing limits of the dust from the view [0x61b1a0] (640 × 480, 60°): +0x1c tan 30°, +0x20 tan 30° · 0.75, +0x24 near
struct DustView {
    float slope_x = 0.577350259f;  // 0x3f13cd3a
    float slope_y = 0.433012724f;  // 0x3eddb3d8
    float near = 2.0f;
    float focal = 554.256226f;     // +0x10/+0x14 (0x440a9066) = 240 / slope_y; 320 / slope_x would be one float step higher
    float line_far = 80000.0f;     // +0x28 (0x479c4000): rear limit of the warp streaks (0x582cd0); the points use 23265.28 (0x5322e0)
};
constexpr float kDustScale = 9.0f;        // 0x531fc0 without the warp bit
constexpr float kDustScaleWarp = 0.04f;   // 0x3d23d70a with the warp bit 0x1000000 (ship+0x1cc)

// 0x531dd0: new position in front of the camera. mode 0: anywhere in the viewing cone; 1: at the very back (z = 16384); 2: just before the camera
// (z = near + 1); 3/4: right/left half, 5/6: lower/upper half (the particle left the cone on the opposite side).
// rot/cam_pos: camera (node+0x68, +0xbc), scale from 0x531fc0. State 1 becomes 2; states other than 1 and 2 stay unchanged.
void dust_spawn(DustParticle& d, int mode, const std::array<double, 9>& rot, const std::array<double, 3>& cam_pos, float scale,
                const DustView& view, const RandFn& rand);

// 0x537d10 (end of the simulation): every galaxy is freed (one rand) and a fixed star (second rand)
void starfield_release(Starfield& f, const RandFn& rand, const ShadeFn& white_shade);

} // namespace sfa::game
