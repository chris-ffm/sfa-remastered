#include "engine/textlayout.hpp"
#include "test.hpp"

using namespace sfa::engine;

static int mono(const std::string& s) { return int(s.size()) * 8; }   // 8 pixels per character

TEST("Text wrapping: blank as break position, hyphen not") {
    auto l = wrap_text("AB CD EF", 40, mono);          // 5 characters per line; the 6th character (blank) overflows, searched backwards from \"D\"
    CHECK(l.size() == 2 && l[0] == "AB" && l[1] == "CD EF");   // (0x5443c2: the overflowing blank does not count, Wine: \"müssen\" in the M01 briefing)
    auto h = wrap_text("KADETT-EINLOGGEN", 64, mono);   // 8 characters: no blank, hard cut at the character boundary
    CHECK(h.size() == 2 && h[0] == "KADETT-E" && h[1] == "INLOGGEN");
}

TEST("Text wrapping: hard break, following blanks are dropped, empty text") {
    auto l = wrap_text("A\nB", 100, mono);
    CHECK(l.size() == 2 && l[0] == "A" && l[1] == "B");
    auto s = wrap_text("AAAA   BB", 32, mono);          // after the break the three blanks are skipped
    CHECK(s.size() == 2 && s[0] == "AAAA" && s[1] == "BB");
    CHECK(wrap_text("", 100, mono).size() == 1);
    CHECK(wrap_text("X", 4, mono).size() == 1);         // a character wider than the field stays
}

TEST("Text wrapping: the spacing of the last character does not count (0x544397 before 0x54439c)") {
    // 7 pixel glyph + 1 spacing: 5 characters = 4 · 8 + 7 = 39 fit into 39; without gap (old measure 40) not
    CHECK(wrap_text("AAAAA", 39, mono, 1).size() == 1);
    CHECK(wrap_text("AAAAA", 39, mono).size() == 2);
    auto w = wrap_text("AAA AA", 39, mono, 1);           // \"AAA A\" = 39 fits, the 6th character overflows → break at the blank
    CHECK(w.size() == 2 && w[0] == "AAA" && w[1] == "AA");
}

TEST("Text alignment: left, right, centred, too wide text") {
    CHECK(align_offset(100, 40, 0) == 0);
    CHECK(align_offset(100, 40, 1) == 60);
    CHECK(align_offset(100, 41, 2) == 29);
    CHECK(align_offset(100, 150, 1) == 0 && align_offset(100, 150, 2) == 0);
    CHECK(align_offset(7, 2, 2) == 2);                 // (7 - 2) / 2 = 2,5 → 2
}
