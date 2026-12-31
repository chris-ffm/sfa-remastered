#pragma once
// Only for the files script_ops*.cpp: fetch arguments from the script stack.
#include "engine/handle.hpp"
#include "script/vm.hpp"

#include <cstdint>
#include <string>

namespace sfa::engine {

inline int32_t popi(script::Script& s) { return int32_t(s.pop().v); }
inline std::string pops(script::Script& s) { return s.to_string(s.pop()); }
// ship handle (engine/handle.hpp) → index, −1 = none
inline int32_t poph(script::Script& s) { return from_handle(s.pop().v); }
// number as floating point (cells of type float or integer)
inline double numd(const script::Cell& c) { return (c.t & 0xF7FF) == script::T_FLOAT ? double(c.f()) : double(int32_t(c.v)); }

// seed for srand from a string (0x41cf50)
uint32_t script_string_seed(const std::string& s);

} // namespace sfa::engine
