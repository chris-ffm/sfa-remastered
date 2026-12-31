#pragma once
// Explosion images of the original (0x411790 table, 0x411de0 creation, 0x4120a0 tick)
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfa::game {

// kind of the call 0x411de0: line "fire1", "fire2", "phaser" of explos.cfg
enum ExplosionType : int { kExplosionFire1 = 0, kExplosionFire2 = 1, kExplosionPhaser = 2 };

// one image set: name01, name02, … up to the first missing image
struct ExplosionSet {
    std::string name;
    int frames = 0;
    bool tinted = false;              // "transparent": image values 0–15 onto the colour gradient (0x580660), otherwise opaque (0x581d80)
    std::array<int, 3> color{};       // RGB555 of the line "transparent"
};
using ExplosionTable = std::array<std::vector<ExplosionSet>, 3>;

// 0x411790: lines "kind:opaque:set" and "kind:transparent:r,g,b:set", "#" = comment. frame_exists(name, number from 1)
ExplosionTable parse_explosions(const std::string& cfg, const std::function<bool(const std::string&, int)>& frame_exists);

constexpr int kExplosionRate = 20;          // 0x411de0: 20 images per second (the table has 15)
constexpr float kExplosionFrameScale = 0.5f;   // image size → world units (0x57f470), times the size of the call

struct ExplosionAnim {
    int frame = 0;          // +0x10
    int64_t last_ms = -1;   // last step, −1 = none yet
};
// 0x57ede0/0x57edf0 without repetition (flag 1 not set): (now − last) · rate / 1000 steps, one on the first time.
// true = finished (0x411cd0 then removes the whole object with its light)
bool explosion_step(ExplosionAnim& a, int frames, int64_t now);

} // namespace sfa::game
