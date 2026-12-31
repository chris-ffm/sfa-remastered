#include "console_view.hpp"

#include <algorithm>

namespace sfa::remaster {

// top and bottom stay horizontal: w depends on y only and behaves inversely to the width
Projection console_projection(const ConsoleScreen& s) {
    const auto [x0, y0, x1, y1] = s.flat;
    const auto [tl, tr, bl, br] = s.edges;
    const double width = x1 - x0, h = y1 - y0, wt = width / (tr - tl), wb = width / (br - bl);   // w at the top and bottom edge
    const double wy = (wb - wt) / h, w0 = wt - wy * y0;
    // X·w = x + b·y + c: at the top edge x − x0 + tl·wt, at the bottom x − x0 + bl·wb
    const double b = (bl * wb - tl * wt) / h, c = tl * wt - x0 - b * y0;
    const double e = (y1 * wb - y0 * wt) / h, f = y0 * wt - e * y0;
    return {1, b, c, 0, e, f, 0, wy, w0};
}

Projection inverse(const Projection& m) {
    const auto& [a, b, c, d, e, f, g, h, i] = m;
    return {e * i - f * h, c * h - b * i, b * f - c * e, f * g - d * i, a * i - c * g, c * d - a * f, d * h - e * g, b * g - a * h, a * e - b * d};
}

std::array<double, 2> project(const Projection& m, double x, double y) {
    const double w = m[6] * x + m[7] * y + m[8];
    return {(m[0] * x + m[1] * y + m[2]) / w, (m[3] * x + m[4] * y + m[5]) / w};
}

std::array<float, 9> gl_matrix(const Projection& m) {
    std::array<float, 9> o{};
    for (size_t r = 0; r < 3; ++r) for (size_t c = 0; c < 3; ++c) o[c * 3 + r] = float(m[r * 3 + c]);
    return o;
}

bool console_visible(const engine::TextLayer& layer) {
    if (layer.width != 640) return false;
    for (size_t n = layer.runs.size(); n-- > 0;) {
        const engine::TextRun& r = layer.runs[n];
        if (r.x != 360 || r.y != 326 || (r.image != "sralert.flc" && r.image != "syalert.flc" && r.image != "sgalert.gfx")) continue;
        for (int y = r.clip.y; y < r.clip.y + r.clip.h; ++y)   // completely hidden: a station lies above
            for (int x = r.clip.x; x < r.clip.x + r.clip.w; ++x)
                if (layer.cover[size_t(y) * size_t(layer.width) + size_t(x)] <= n) return true;
        return false;
    }
    return false;
}

const ConsoleScreen* console_screen(const engine::TextRun& r) {
    const bool text = r.image.empty();
    const double x0 = text ? r.x : r.clip.x, y0 = text ? r.y : r.clip.y, x1 = x0 + (text ? r.width : r.clip.w), y1 = y0 + (text ? 8 : r.clip.h);
    for (const ConsoleScreen& s : kConsoleScreens)
        if (x0 >= s.flat[0] && x1 <= s.flat[2] && y0 >= s.flat[1] && y1 <= s.flat[3]) return &s;
    return nullptr;
}

} // namespace sfa::remaster
