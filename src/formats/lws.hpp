#pragma once
// LightWave scene (*.LWS, text): objects with initial pose and parent relation.
// Part animations (Lw.c 0x43ec90): frame range, frame rate and one key per frame for each object (no interpolation).
#include "formats/image.hpp"

#include <array>
#include <string>
#include <vector>

namespace sfa::formats {

struct LwsKey {
    std::array<float, 3> pos{0, 0, 0}, hpb{0, 0, 0};   // x y z, h p b in degrees (the original does not read sx sy sz, 0x43f6b5–0x43f7ff)
};

struct LwsObject {
    std::string path;                         // Windows path of the original
    std::string file() const;                 // file name without directory
    // initial pose (hpb in degrees): position and rotation of the key with frame number FirstFrame (frame 0 of the table, keys outside
    // First..Last do not count, 0x43f69d), if missing, those of the first key; scaling from the first key
    std::array<float, 3> pos{0, 0, 0}, hpb{0, 0, 0}, scale{1, 1, 1};
    std::array<float, 3> pivot{0, 0, 0};      // PivotPoint (0x43f81e) → obj+0x38, subtracted before the rotation when assembling (0x57c3eb)
    int parent = 0;                           // 1-based, 0 = none
    bool null = false;                        // AddNullObject instead of LoadObject (counts as an object as in the original, 0x43fc80)
    std::vector<LwsKey> frames;               // frame i = key with frame number FirstFrame + i (0x43f69d–0x43f6c0); empty without ObjectMotion
};

struct Lws {
    std::vector<LwsObject> objects;
    int first_frame = 0, last_frame = 0;      // FirstFrame/LastFrame; frame count = last − first + 1 (0x43f1b4 ff.)
    int fps = 0;                              // FramesPerSecond through atoi (0x43f1c1), frame duration = 1000/fps ms (0x5a61c8)
    int frame_count() const { return last_frame - first_frame + 1; }
};

Lws parse_lws(const std::string& text);

} // namespace sfa::formats
