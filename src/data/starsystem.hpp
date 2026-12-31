#pragma once
// Star system (*.SYS, IFF "FORM SFAS"): sun, planets, moons, belts. Big-endian.
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::data {

enum class BodyKind { Sun, Planet, Moon, Belt };

struct Body {
    BodyKind kind = BodyKind::Planet;
    std::string name, texture_label;          // texture_label e.g. "planet 10" (old name); the number is in `packed`
    std::array<float, 3> pos{0, 0, 0};        // position in the system
    uint32_t packed = 0;                      // bytes: [1] colour(?), [2] size class(?), [3] texture number (planet PLTXT<n>, sun SUN<n>)
    int kind_field = 0;                       // first u32 of planets/moons/belts
    // Orbit data (file order, record +0x18 +0x1c +0x20 +0x24 +0x28 +0x14): semi-major/semi-minor axis, tilt angle around x, rotation angle around z,
    // focal distance c = √(a² − b²) (not a body radius; sign = direction of revolution, 0x535ccc), orbital period in ticks of 50 ms (game/orbit.hpp)
    float semi_major = 0, semi_minor = 0, angle_a = 0, angle_b = 0, focal_distance = 0, period_ms = 0;
    int parent = -1;                          // index of the parent body (sun or planet)
    int texture() const { return int(packed & 0xff); }
};

struct StarSystem {
    std::string name;
    std::array<uint32_t, 9> qss{};            // QSS chunk (quadrant/sector/grid, 36 bytes)
    std::vector<Body> bodies;
};

struct StarSystemError : std::runtime_error { using std::runtime_error::runtime_error; };

StarSystem parse_starsystem(const std::vector<uint8_t>& file);

} // namespace sfa::data
