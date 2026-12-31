// Performance measurement (Remaster/game/frame_bench.hpp): evaluation and assignment to frames, without graphics card
#include "Remaster/game/frame_bench.hpp"
#include "test.hpp"

#include <cmath>

using sfa::remaster::FrameBench;

TEST("Performance measurement: means, shares and maximum") {
    std::vector<double> v;
    for (int i = 100; i >= 1; --i) v.push_back(i);
    const auto s = FrameBench::stats(v);
    CHECK(std::abs(s.mean - 50.5) < 1e-9 && s.p95 == 95 && s.p99 == 99 && s.max == 100);
    CHECK(FrameBench::stats({}).max == 0 && FrameBench::stats({3}).p95 == 3);
}

TEST("Performance measurement: nested and repeated sections add up per frame, ends after the requested time") {
    FrameBench b;
    constexpr uint64_t ms = 1000000;
    CHECK(b.enter("before", 0) < 0 && !b.end_frame(0));
    b.start(.05, 1000 * ms, false);
    int frames = 0;
    bool done = false;
    for (uint64_t t = 1000 * ms; !done && frames < 100; t += 10 * ms, ++frames) {
        b.add("step", 2);
        b.begin_frame(t);
        const int all = b.enter("everything", t);
        for (uint64_t k = 0; k < 2; ++k) b.leave(b.enter("part", t + k * 3 * ms), t + (k * 3 + 1) * ms);
        if (frames == 2) b.leave(b.enter("rare", t), t + 4 * ms);
        b.leave(all, t + 7 * ms);
        done = b.end_frame(t + 8 * ms);
    }
    CHECK(done && frames == 6 && !b.running());
    std::string text;
    for (const auto& line : b.report()) text += line + "\n";
    CHECK(text.find("6 frames, 100.0 frames/s on average") != std::string::npos);
    CHECK(text.find("everything                     7.00   7.00   7.00") != std::string::npos);
    CHECK(text.find("  part                         2.00   2.00   2.00") != std::string::npos);
    CHECK(text.find("  rare                         0.67   4.00   4.00") != std::string::npos);
    CHECK(text.find("step                           2.00   2.00   2.00") != std::string::npos);
}
