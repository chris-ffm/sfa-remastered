#pragma once
// Only for the source files of the class Engine (src/engine/*.cpp that define Engine:: functions): common includes, short names, helpers.
#include "engine/handle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <strings.h>
#include <utility>
#include <vector>

namespace sfa::engine {

namespace fs = std::filesystem;
// combat.cpp: tractor beam check 0x4e0fd0 (ECX = target, EDX = own) with its log lines (0x54d790); false → reason in reason
double tractor_pull_now(ShipList& ships, int target, int own, int player);   // combat.cpp: pulling force 0x4e0ea0
bool tractor_check(ShipList& ships, int target, int own, int player, const std::function<void(const std::string&)>& log, int& reason);
int process_order(const ShipList& ships, int k);   // combat.cpp: 0x4f3940 place in the processing order
// combat.cpp: 0x4f3940(ECX = a, EDX = b) = 1 only if a stands before b in the order and b occurs at all (ship with tractor target +0x4b8 missing)
bool processed_before(const ShipList& ships, int a, int b);   // combat.cpp: shared random state 0x47abe0
// combat.cpp: weapon mask of an AI shot for fire_phasers/fire_photon. RTailGunner 0x5008e0 fires with bit 8 (rear banks only,
// 0x4f0460) and on the subtarget path with a fixed bank (0x4f39b0 with a bank index instead of −1). Set only for the duration of one call;
// a detour, because engine.hpp (signatures of fire_*) is not changed in this round of work.
// point: fixed aim point without lead and without a living target ship (0x4f2210: object node position, bank 0x4f1b60, shot 0x4f5850).
// direct: shot without 0x4f39b0/0x4f5850, so without their cloak lock (blindlyshoot: 0x525940/0x525f10 directly).
struct WeaponOverride { int bank = -1; bool rear = false; const game::Vec3* point = nullptr; bool direct = false; int object = -1; };   // object: target of 0x4f5850
WeaponOverride& weapon_override();
// combat.cpp: resource of the bank detached (flag 0x400, 0x4fd98d / 0x4fda6d) → bank not ready (0x4fd970 / 0x4fda50)
bool bank_res_detached(const ShipInst& s, bool secondary, int bank);
// space/scene.cpp: space light of the flight start 0x4435a0 (direction 0.75, ambient 0.5, gloss by bit 0x1) with the .PAL tables
render::SceneLight space_light(uint32_t option_flags, const std::vector<uint8_t>& tables, const formats::Palette& pal, const std::array<uint8_t, 256>& valid);
// space/scene.cpp: direction to the space light for a ship/object (0x440670 → 0x440d70): norm(sun − object), zero vector for the same position
game::Vec3 sun_light_dir(const game::Vec3& obj, const game::Vec3& sun);
using script::Cell;
using script::OpInfo;
using script::Script;

// fill colour of the 3D area when somebody else draws it (Engine::set_external_scene): occurs in no 6 bit palette (v << 2 | v >> 4)
constexpr formats::Rgb kSceneKey{1, 2, 1};

inline std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// point in polygon (regions of the screen definitions)
inline bool point_in(const std::vector<std::pair<int, int>>& poly, int x, int y) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        auto [xi, yi] = poly[i];
        auto [xj, yj] = poly[j];
        if (((yi > y) != (yj > y)) && x < (xj - xi) * (y - yi) / double(yj - yi == 0 ? 1 : yj - yi) + xi) in = !in;
    }
    return in;
}

} // namespace sfa::engine
