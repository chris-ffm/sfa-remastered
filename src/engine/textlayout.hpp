#pragma once
// Text fields of the original (FUN_005447a0 → FUN_005446d0 → FUN_00544560): wrapping and alignment.
#include <functional>
#include <string>
#include <vector>

namespace sfa::engine {

// line wrapping as FUN_00544340: per character add the glyph width, compare with the width, then add the character spacing gap
// (measure returns the width of a string including spacings; gap = spacing per character, 0 = old measurement including the last spacing).
// 0x0a is a hard break. On overflow the line is split at a space searching backwards from the last fitting character
// (hyphens are not break points; the overflowing character itself does not count), if there is none, at the character boundary.
// Spaces directly after a break are dropped.
std::vector<std::string> wrap_text(const std::string& text, int width, const std::function<int(const std::string&)>& measure, int gap = 0);

// x offset of a line in the field (FUN_00544560, 0x5441fd–0x544245): 0 left, 1 right, 2 centred; text that is too wide is limited to the
// field width, centring rounds down for a negative difference
int align_offset(int field_width, int text_width, int align);

} // namespace sfa::engine
