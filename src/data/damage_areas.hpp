#pragma once
// Hit zones of a ship: ships/<ID>/<ID>.dmg (setupDamageAreas 0x5159f0…0x516052).
// Layout: number of zones, per zone one line "Resources: a, b, …" and one line "Systems: …";
// then the number of groups, per group "object polygon-count" (object = index in the scene of the model)
// and per polygon one line with the zone number (1-based, 0 = no zone).
#include <string>
#include <vector>

namespace sfa::data {

struct DamageAreas {
    struct Zone { std::vector<std::string> resources, systems; };   // names in lower case
    std::vector<Zone> zones;
    std::vector<std::vector<int>> poly_zone;                        // [object][polygon] → zone (1-based, 0 = none)
    // Groups in file order with the zones read (setupDamageAreas 0x515f19); the hit zone entries are built from them
    // (0x516680/0x516790 per polygon while reading). poly_zone is the state after all groups (0x57e650 overwrites).
    struct Group { int object = 0; std::vector<int> zones; };
    std::vector<Group> groups;

    int zone_of(int object, int poly) const;                        // 0 = none
    // Polygon of the assembled model (index into Lwo::polys) → zone; part_poly_base from game::build_ship_model
    int zone_of_model_poly(const std::vector<size_t>& part_poly_base, size_t poly) const;
};

DamageAreas parse_damage_areas(const std::string& text);

} // namespace sfa::data
