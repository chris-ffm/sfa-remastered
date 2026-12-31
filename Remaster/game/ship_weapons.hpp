#pragma once
// Own weapons of single ships in the remaster, otherwise nullptr (then weapon kind and colour decide). Look from weaponfx.
#include <string>

namespace sfa::remaster {

inline bool gorn(const std::string& ship_id) { return ship_id == "GRNL" || ship_id == "GRNP"; }
inline bool venturi(const std::string& ship_id) { return ship_id == "VEN" || ship_id == "VENM" || ship_id == "AVEN" || ship_id == "AS17"; }

// photon-st6 (Bird of Prey in Star Trek VI) is ready but does not belong to a ship yet
inline const char* ship_torpedo(const std::string& ship_id) {
    if (ship_id == "KLID" || ship_id == "KLDA") return "photon-st1";   // D7 and D7-A
    if (ship_id == "BOP") return "photon-st3";                         // Bird of Prey, matching its disruptor
    return gorn(ship_id) ? "photon-gorn" : venturi(ship_id) ? "photon-venturi" : nullptr;
}

// phasers only; the Venturi station (AS17) has disruptors and keeps their pulses
inline const char* ship_phaser(const std::string& ship_id) { return gorn(ship_id) ? "phaser-gorn" : venturi(ship_id) ? "phaser-venturi" : nullptr; }

// sounds of the CD that the original never plays (sounds/*.acm)
inline const char* cd_sound(const std::string& weapon) {
    if (weapon == "phaser-gorn") return "gbmfire";
    if (weapon == "photon-gorn") return "gtpfire";
    if (weapon == "phaser-venturi") return "vbmfire";
    if (weapon == "photon-venturi") return "vtpfire";
    return nullptr;
}

} // namespace sfa::remaster
