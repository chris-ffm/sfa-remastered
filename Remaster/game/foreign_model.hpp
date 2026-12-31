#pragma once
// Foreign ship models (Bridge Commander mods, obtained by the player): NetImmerse 3.1 (*.nif) with TGA textures.
// Reader only, no shipped data. Axes as LightWave (x right, y up, z forward), textures as true colour.
#include "formats/image.hpp"
#include "game/combat.hpp"

#include <array>
#include <string>
#include <vector>

namespace sfa::remaster {

struct ForeignModel {
    struct Vertex { std::array<float, 3> p, n; std::array<float, 2> uv; };
    struct Part {
        std::vector<Vertex> verts;            // three each = one triangle
        int texture = -1;                     // index into textures, −1 = colour only
        std::array<float, 3> color{1, 1, 1};
    };
    struct Texture {
        formats::Rgba image;                  // alpha = glow strength (names with "_glow"), otherwise 0
        formats::Rgba specular;               // specular "<name>_specular", empty = none
    };
    std::vector<Part> parts;
    std::vector<Texture> textures;
    std::vector<std::string> missing;         // textures that could not be found
    std::array<float, 3> lo{}, hi{};          // hull
};

// labels of a model: "<model>.skins" next to the *.nif, per line "name = texture|replacement" (file names lower case)
struct ForeignSkin { std::string name, texture, replacement; };
std::vector<ForeignSkin> read_skins(const std::string& nif_path);

// phaser points of a model: "<model>.mounts" next to the *.nif (written by the import from the weapon file of the mod). Line "hull" with the
// hull, then per point position, view direction, up, angle (game::PhaserMount). Empty without a file
game::MountSet read_mounts(const std::string& nif_path);
// read the weapon file of a BC mod (scripts/ships/Hardpoints/*.py), never execute it
std::vector<game::PhaserMount> parse_hardpoints(const std::string& python);
std::string write_mounts(const game::MountSet& set);

// textures from the same folder; ".../x.nif|name" selects a label. Error → FormatError
ForeignModel load_foreign_model(const std::string& path);

} // namespace sfa::remaster
