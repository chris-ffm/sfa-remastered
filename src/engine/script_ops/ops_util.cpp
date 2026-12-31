// Script commands helpers: strings, numbers, random, fields (arrays)
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sfa::engine {

// 0x41cf50: checksum of a string: digit sequences to base 36 (strtol 0x597690) with rising weight, plus the separators (signed).
// Result −1: from the two halves √(h1 · 100) + √(h2 · 1000) (0x5a60e0/0x5a60e4). No script of the game passes a string to srand.
uint32_t script_string_seed(const std::string& s) {
    uint32_t h = 0, weight = 1;
    const char* p = s.c_str();
    const char* const end = p + s.size();
    do {
        char* q = nullptr;
        const long v = std::strtol(p, &q, 36);
        h += uint32_t(int32_t(std::clamp<long>(v, INT32_MIN, INT32_MAX))) * weight;
        p = q;
        if (*p) { ++weight; h += uint32_t(int32_t(int8_t(*p))); ++p; }
    } while (p != end);
    if (h != 0xffffffffu) return h;
    const uint32_t a = script_string_seed(s.substr(0, s.size() / 2)), b = script_string_seed(s.substr(s.size() / 2));
    return uint32_t(int64_t(std::sqrt(a * 100.0) + std::sqrt(b * 1000.0)));
}

bool Engine::ops_util(Script& s, const OpInfo& /*o*/, const std::string& n) {
    if (n == "srand") {   // 0x41ced0: integer = seed; string: checksum (0x41cf50)
        const Cell c = s.pop();
        if ((c.t & 0xF7FF) == script::T_STR) script_rand_ = script_string_seed(s.to_string(c));
        else script_rand_ = c.v;
        return true;
    }
    if (n == "op_random") {   // (n) 0x41d070: random number 1 … n; counter = counter·0x41C64E6D + 0x3039, result (counter & 0x7fff0000) >> 16 (0x454090); n = 0: error
        const int m = popi(s);
        if (m == 0) { log_line("op_random: this isn't a valid choice"); s.push(Cell::integer(0)); return true; }
        script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u;
        s.push(Cell::integer(uint32_t(((script_rand_ & 0x7fff0000u) >> 16) % uint32_t(m) + 1u)));
        return true;
    }
    if (n == "strlen") { s.push(Cell::integer(uint32_t(pops(s).size()))); return true; }
    if (n == "atoi") { s.push(Cell::integer(uint32_t(std::atoi(pops(s).c_str())))); return true; }
    if (n == "unk_8171") return true;   // 0x423120: frees DAT_005bafec (cache): without visible effect
    if (n == "tokenize") {   // (text, previous part or 0, separator) 0x425290: the part following `previous`, for number 0 the first one
        const char dl = char(popi(s)); const Cell pc = s.pop(); const std::string src = pops(s);
        size_t from = 0;
        if ((pc.t & 0xF7FF) == script::T_STR) {   // search `previous` as a whole part (0x425500), empty finds nothing (0x425518)
            const std::string prev = s.to_string(pc);
            size_t at = prev.empty() ? std::string::npos : src.find(prev);
            while (at != std::string::npos && ((at > 0 && src[at - 1] != dl) || (at + prev.size() < src.size() && src[at + prev.size()] != dl)))
                at = src.find(prev, at + prev.size());
            if (at == std::string::npos || at + prev.size() >= src.size()) { s.push(Cell::integer(0)); return true; }   // missing or last one: integer 0 (0x4254bb–0x4254c6)
            from = at + prev.size() + 1;
        }
        s.push(s.new_string(src.substr(from, src.find(dl, from) - from)));
        return true;
    }
    // string lists (Slist.c 0x52f040…): handle = index in the table; element 0/"none" is −1 (here: empty string)
    if (n == "arraynew") { arrays_.emplace_back(); s.push(Cell::integer(int32_t(arrays_.size() - 1))); return true; }   // 0x4233d0 → 0x52f040
    if (n == "arrayadd") {   // (field, text|0) 0x423160 → 0x52f120: appends, result = index of the new element, invalid field −1
        const Cell c = s.pop(); const int h = popi(s);
        const std::string v = c.t == script::T_INT ? std::string() : s.to_string(c);
        if (h < 0 || size_t(h) >= arrays_.size()) { log_line("arrayAdd: Error handle greater than number of arrays"); s.push(Cell::integer(-1)); return true; }
        arrays_[size_t(h)].push_back(v);
        s.push(Cell::integer(int32_t(arrays_[size_t(h)].size() - 1)));
        return true;
    }
    if (n == "arraysetelement") {   // (field, index, text|0) 0x423240 → 0x52f1f0
        const Cell c = s.pop(); const int idx = popi(s); const int h = popi(s);
        const std::string v = c.t == script::T_INT ? std::string() : s.to_string(c);
        if (h < 0 || size_t(h) >= arrays_.size()) log_line("arraySetElement: Error handle greater than number of arrays");
        else if (idx >= 0 && size_t(idx) < arrays_[size_t(h)].size()) arrays_[size_t(h)][size_t(idx)] = v;
        return true;
    }
    if (n == "arrayquery") {   // (field, index) 0x4233f0 → 0x52f2a0: element as string, if missing: integer 0
        const int idx = popi(s); const int h = popi(s);
        if (h < 0 || size_t(h) >= arrays_.size() || idx < 0 || size_t(idx) >= arrays_[size_t(h)].size()) s.push(Cell::integer(0));
        else s.push(s.new_string(arrays_[size_t(h)][size_t(idx)]));
        return true;
    }
    if (n == "arraygetnumelements") { const int h = popi(s); s.push(Cell::integer(h >= 0 && size_t(h) < arrays_.size() ? int32_t(arrays_[size_t(h)].size()) : 0)); return true; }   // 0x423520 → 0x52f4a0
    return false;
}

} // namespace sfa::engine
