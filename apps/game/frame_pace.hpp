#pragma once
// Pace of the main loop and frame rate: about 60 pictures per second on every screen, since some displays of the game move once per picture.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sfa {

// Shortest duration of one pass of the main loop. A little less than the wanted number of refreshes, so that waiting for the screen (vsync) sets
// the exact moment; without vsync this alone keeps the loop from running freely. refresh in Hz, 0 = unknown.
inline uint64_t shortest_frame_ns(double refresh) {
    if (!(refresh >= 20)) refresh = 60;
    const double refreshes = std::max(1.0, std::round(refresh / 60));
    return uint64_t(0.9 * refreshes / refresh * 1e9);
}

// Frames per second as shown by the console command "fps": mean over half a second, so that the number stays readable.
class FrameRate {
public:
    int frame(uint64_t now_ns) {   // once per frame shown
        if (!count_++) begin_ = now_ns;
        else if (const uint64_t passed = now_ns - begin_; passed >= 500'000'000u) {
            rate_ = int(std::lround(double(count_ - 1) * 1e9 / double(passed)));
            begin_ = now_ns;
            count_ = 1;
        }
        return rate_;
    }

private:
    uint64_t begin_ = 0;
    int count_ = 0, rate_ = 0;
};

} // namespace sfa
