// Kept pictures of the remaster (Remaster/game/screen2d.hpp): which areas have to be filtered anew
#include "Remaster/game/screen2d.hpp"
#include "Remaster/game/vector_graphics.hpp"
#include "test.hpp"

#include <algorithm>
#include <array>
#include <random>
#include <vector>

using namespace sfa::remaster;

TEST("Kept picture: equal pictures have no changed areas, a point takes its tile and the neighbours") {
    constexpr int w = 640, h = 480;
    std::vector<uint8_t> a(size_t(w) * h * 4, 7), b = a;
    CHECK(changed_areas(a.data(), b.data(), w, h).empty());
    b[(size_t(100) * w + 200) * 4 + 1] = 8;   // tile 12, 6
    const auto r = changed_areas(a.data(), b.data(), w, h);
    CHECK(r.size() == 1);
    if (r.size() == 1) CHECK(r[0].x == 11 * kTile && r[0].y == 5 * kTile && r[0].w == 3 * kTile && r[0].h == 3 * kTile);
}

TEST("Kept picture: the areas cover every changed point with 16 points around it, without overlap, also at the edge of 854 points") {
    constexpr int w = 854, h = 480;
    std::mt19937 rnd(5);
    for (int round = 0; round < 20; ++round) {
        std::vector<uint8_t> a(size_t(w) * h * 4, 0), b = a;
        std::vector<std::array<int, 2>> points{{w - 1, h - 1}, {0, 0}};
        for (int i = 0; i < 12; ++i) points.push_back({int(rnd() % w), int(rnd() % h)});
        for (const auto& p : points) b[(size_t(p[1]) * w + size_t(p[0])) * 4 + 2] = 1;
        std::vector<int> hits(size_t(w) * h, 0);
        bool inside = true;
        for (const Rect& r : changed_areas(a.data(), b.data(), w, h)) {
            inside = inside && r.x >= 0 && r.y >= 0 && r.x + r.w <= w && r.y + r.h <= h;
            for (int y = r.y; inside && y < r.y + r.h; ++y) for (int x = r.x; x < r.x + r.w; ++x) ++hits[size_t(y) * w + size_t(x)];
        }
        CHECK(inside);
        CHECK(*std::max_element(hits.begin(), hits.end()) == 1);
        bool covered = true;
        for (const auto& p : points)
            for (int y = std::max(0, p[1] - kTile); y <= std::min(h - 1, p[1] + kTile); ++y)
                for (int x = std::max(0, p[0] - kTile); x <= std::min(w - 1, p[0] + kTile); ++x) covered = covered && hits[size_t(y) * w + size_t(x)] == 1;
        CHECK(covered);
    }
}

TEST("Running lights next to CONFIRM: right the mirror image of left, as in the films LINEL001/LINER001 and GLINL001/GLINR001") {
    for (const char* pair : {"line?001.flc", "glin?001.flc"}) {
        const auto strokes = [&](char side) {   // centres and brightness, without ground and frame
            std::string name = pair;
            name[4] = side;
            std::vector<std::pair<int, int>> out;
            for (const auto& s : sfa::remaster::vector_graphic(name, 90, 38, {}, 0, .4).shapes)
                if (s.kind == sfa::remaster::VectorShape::Fill && s.points[1][0] - s.points[0][0] < 4)
                    out.push_back({int(std::lround(10 * (side == 'r' ? 90 - (s.points[0][0] + s.points[1][0]) / 2 : (s.points[0][0] + s.points[1][0]) / 2))), s.color[0].r + s.color[0].g});
            return out;
        };
        const auto left = strokes('l'), right = strokes('r');
        CHECK(left.size() > 5 && left.size() == right.size());
        for (size_t i = 0; i < std::min(left.size(), right.size()); ++i) CHECK(left[i].second == right[i].second && std::abs(left[i].first - right[i].first) <= 20);
    }
}

TEST("Mouse pointer: the sign of Starfleet turns the short way to the new direction, other pointers appear at once") {
    using sfa::remaster::pointer_roll;
    CHECK(pointer_roll("star1", 0) == 0 && pointer_roll("star1r", 0) == 90 && pointer_roll("default", 2) == -30);
    CHECK(!pointer_roll("cross", 0) && !pointer_roll("sci", 0));
    sfa::remaster::PointerTurn turn;
    CHECK(turn.update(180, 1000) == 180);   // first picture without a turn
    double last = 180;
    bool even = true;
    uint32_t t = 1000, done = 0;
    for (; t < 1600; t += 16) {
        const double now = *turn.update(-90, t);   // 180 → 270, not back over 0
        const double at = now < 0 ? now + 360 : now;
        even = even && at >= last - 1e-9 && at <= 270;
        last = at;
        if (!done && now == -90) done = t;
    }
    CHECK(even && done > 1100 && done < 1350);
    CHECK(!turn.update({}, t));
    CHECK(turn.update(0, t + 16) == 0);
}
