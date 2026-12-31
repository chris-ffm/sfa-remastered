#include "engine/textlayout.hpp"

namespace sfa::engine {

std::vector<std::string> wrap_text(const std::string& text, int width, const std::function<int(const std::string&)>& measure, int gap) {
    std::vector<std::string> lines;
    const size_t n = text.size();
    auto glyph = [&](size_t k) { return measure(text.substr(k, 1)) - gap; };   // glyph width without spacing ([0x5d1130])
    size_t i = 0;
    while (true) {
        const size_t start = i;
        size_t j = start;
        int sum = 0;
        bool hard = false, over = false;
        for (; j < n; ++j) {     // 0x544383–0x5443a4: add the width, check, only then the spacing ([0x5d1138])
            if (text[j] == '\n') { hard = true; break; }
            sum += glyph(j);
            if (width < sum) { over = true; break; }
            sum += gap;
        }
        size_t end = j;
        if (over) {
            size_t k = j;        // 0x5443ad: back until the sum fits; k = first character that does not fit
            sum -= glyph(k);
            while (width < sum && k > start) { --k; sum -= glyph(k); }
            // 0x5443c2–0x5443e2: search backwards from the last fitting character for a space (the overflowing character
            // itself does not count); none before the start of the line → split at the character boundary k
            size_t m = k > start ? k - 1 : start;
            while (m != start && text[m] != ' ') --m;
            end = m == start ? k : m;
            if (end == start) end = start + 1;   // port: at least one character per line (the original would run before the start of the line here)
        }
        lines.push_back(text.substr(start, end - start));
        i = end;
        if (hard) ++i;
        else while (i < n && text[i] == ' ') ++i;   // 0x54444e: skip spaces after a break
        if (i >= n) break;
    }
    return lines;
}

int align_offset(int field_width, int text_width, int align) {
    const int tw = text_width > field_width ? field_width : text_width;
    const int diff = field_width - tw;
    if (align == 1) return diff;
    if (align == 2) return diff >= 0 ? diff / 2 : (diff - 1) / 2;   // floor like CDQ; SUB EAX,EDX; SAR EAX,1
    return 0;
}

} // namespace sfa::engine
