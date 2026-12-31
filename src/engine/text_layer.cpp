#include "engine/text_layer.hpp"

#include <algorithm>
#include <cstring>

namespace sfa::engine {

namespace {
uint32_t word(uint8_t rgb, uint8_t a) {   // pixel as it lies in memory
    const uint8_t b[4] = {rgb, rgb, rgb, a};
    uint32_t w;
    std::memcpy(&w, b, 4);
    return w;
}
}

void TextLayer::reset(int w, int h) {
    width = w; height = h;
    runs.clear();
    const size_t n = size_t(w) * size_t(h);
    cover.assign(n, 0);
    top_.assign(n, 0);
    under_.resize(n * 4);
}

// A run of n pixels gets the mark id. Whole pixels at once and without branches, so that the compiler can process several of them together:
// this runs over most of the picture in every frame.
// Overwritten since the last mark? Drawing paths over text must set alpha (otherwise black on black would go unnoticed) or change the colour.
void TextLayer::mark(formats::Rgba& img, size_t first, size_t n, uint16_t id) {
    const uint32_t alpha = word(0, 255), set = word(0, kMark);
    uint8_t *p = &img.data[first * 4], *u = &under_[first * 4];
    uint16_t *top = &top_[first], *cov = &cover[first];
    for (size_t i = 0; i < n; ++i) {
        uint32_t now, old;
        std::memcpy(&now, p + i * 4, 4);
        std::memcpy(&old, u + i * 4, 4);
        const uint32_t marked = (now & ~alpha) | set, was = (old & ~alpha) | set;
        const uint16_t t = top[i];
        cov[i] = (t != 0) & (now != was) ? t : cov[i];
        const uint32_t kept = (now & ~alpha) | (old & alpha);
        const uint32_t under = (t != 0) & (now == marked) ? kept : now;
        std::memcpy(u + i * 4, &under, 4);
        std::memcpy(p + i * 4, &marked, 4);
        top[i] = id;
    }
}

void TextLayer::add(formats::Rgba& img, TextRun run, int box_h, int clip) {
    if (runs.size() >= 65535) return;
    runs.push_back(std::move(run));
    const TextRun& r = runs.back();
    const auto id = uint16_t(runs.size());
    const int x0 = std::max(0, r.x), x1 = std::min(width, r.x + r.width), cut = std::clamp(r.x + clip, x0, std::max(x0, x1));
    if (x0 >= x1) return;
    for (int y = std::max(0, r.y); y < std::min(height, r.y + box_h); ++y) {
        const size_t row = size_t(y) * size_t(width);
        mark(img, row + size_t(x0), size_t(cut - x0), id);
        std::fill(cover.begin() + std::ptrdiff_t(row) + cut, cover.begin() + std::ptrdiff_t(row) + x1, id);
    }
}

void TextLayer::add_window(formats::Rgba& img, TextRun run, const formats::Rgba& pixels) {
    const int x0 = run.x, y0 = run.y;
    const auto before = uint16_t(runs.size());
    if (before == 65535) return;
    add(img, std::move(run), pixels.height, pixels.width);
    for (int y = std::max(0, -y0); y < std::min(pixels.height, height - y0); ++y)
        for (int x = std::max(0, -x0); x < std::min(pixels.width, width - x0); ++x)
            if (pixels.data[(size_t(y) * size_t(pixels.width) + size_t(x)) * 4 + 3]) cover[size_t(y0 + y) * size_t(width) + size_t(x0 + x)] = before;
}

void TextLayer::add_image(formats::Rgba& img, TextRun run, const formats::Rgba* pixels) {
    if (runs.size() >= 65535) return;
    const auto before = uint16_t(runs.size());
    runs.push_back(std::move(run));
    const TextRun& r = runs.back();
    const int x0 = std::max(0, r.clip.x), x1 = std::min(width, r.clip.x + r.clip.w);
    if (x0 >= x1) return;
    // columns with a pixel of the original picture
    const int from = pixels ? std::max(x0, r.x) : x1, to = pixels ? std::min(x1, r.x + pixels->width) : x1;
    for (int y = std::max(0, r.clip.y); y < std::min(height, r.clip.y + r.clip.h); ++y) {
        const size_t row = size_t(y) * size_t(width);
        mark(img, row + size_t(x0), size_t(x1 - x0), uint16_t(before + 1));
        if (!pixels || y < r.y || y - r.y >= pixels->height || from >= to) continue;
        const uint8_t* q = &pixels->data[(size_t(y - r.y) * size_t(pixels->width) + size_t(from - r.x)) * 4];
        uint16_t* cov = &cover[row + size_t(from)];
        for (int x = 0; x < to - from; ++x) cov[x] = q[x * 4 + 3] ? before : cov[x];
    }
}

void TextLayer::resolve(formats::Rgba& img) {
    const uint32_t alpha = word(0, 255), set = word(0, kMark);
    uint8_t *p = img.data.data(), *u = under_.data();
    for (size_t i = 0, n = top_.size(); i < n; ++i) {
        uint32_t now, old;
        std::memcpy(&now, p + i * 4, 4);
        std::memcpy(&old, u + i * 4, 4);
        const uint16_t t = top_[i];
        cover[i] = (t != 0) & (now != ((old & ~alpha) | set)) ? t : cover[i];
        const uint32_t back = (now & ~alpha) | (old & alpha);
        now = (t != 0) & ((now & alpha) == set) ? back : now;
        std::memcpy(p + i * 4, &now, 4);
        top_[i] = 0;
    }
}

void TextLayer::cover_all() { std::fill(cover.begin(), cover.end(), uint16_t(runs.size())); }

} // namespace sfa::engine
