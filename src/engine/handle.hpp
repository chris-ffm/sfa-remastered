#pragma once
// Object handles of the scripts as in the original: (table index + 1) | 0xC0000000 (0x4301ae), 0 = no object.
// Reading 0x42fbe0: without bit 0x40000000 no object, otherwise (value & 0x3fffffff) − 1. Scripts compare handles with
// numbers (M01X s01Local00Damage: pShipO != 1), so the port has to deliver the same numeric value.
#include <cstdint>

namespace sfa::engine {

inline uint32_t to_handle(int index) { return index < 0 ? 0u : (uint32_t(index + 1) | 0xC0000000u); }
inline int from_handle(uint32_t v) { return (v & 0x40000000u) ? int(v & 0x3fffffffu) - 1 : -1; }

} // namespace sfa::engine
