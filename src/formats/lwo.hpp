#pragma once
// LightWave Object (LWOB, version 5), big-endian. Surface properties only as far as the game needs them.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::formats {

struct Surface {
    std::string name;
    std::array<uint8_t, 3> color{200, 200, 200};
    uint16_t flags = 0;
    int16_t luminosity = 0, diffuse = 256;     // LUMI/DIFF in 1/256 (the original does not read DIFF)
    bool transparent = false;                  // TRAN ≠ 0 → surface attribute 0x20 (0x590545–0x59056b), drawn through the blend table (0x5941a0)
    int16_t reflection = 256, specular = 0;    // REFL/SPEC in 1/256; defaults 1.0/0 (0x58fb1a–0x58fb38), REFL = scatter factor k, SPEC = gloss factor g (0x590837–0x59085b)
    std::string texture;                       // TIMG (Windows path of the original), empty/"(none)" = none
    std::string texture_base() const;          // file name without directory, with extension
    std::string ctex;                          // texture type (e.g. "Planar Image Map")
    uint16_t tflags = 0;                       // TFLG: bit0/1/2 = axis X/Y/Z, bit3 world coordinates, bit4 negative, bit5 pixel blending, bit6 antialias
    float smooth = 0;                          // SMAN: smoothing angle (radians)
    std::array<float, 3> tsize{1, 1, 1}, tcenter{0, 0, 0};
};

struct LwoPoly {
    std::vector<uint16_t> verts;
    int surface = 0;                           // index into surfaces (0-based); -1 for detail surfaces without assignment
};

struct Lwo {
    std::vector<std::array<float, 3>> points;
    std::vector<std::string> surface_names;    // SRFS
    std::vector<Surface> surfaces;             // SURF, matched to SRFS by name
    std::vector<LwoPoly> polys;
    std::vector<size_t> part_poly_base;        // assembled ship models only: first polygon per scene object (index = object of the .dmg)
    std::vector<int> part_parent;              // with it: parent object per scene object (0-based), −1 = scene root
    std::vector<int> part_source;              // with it: scene object per part (replacement part pieces1: the replaced object, whose node it takes over)
    std::vector<size_t> part_point_base;       // with it: first point per scene object of the scene, last entry = end (without replacement parts)
    std::vector<std::array<float, 12>> part_xform;   // with it: placement per scene object including parents (0x57c3b0), ship space = M · file point + t (M row by row, then t), without point_scale
    std::vector<uint8_t> part_detached;        // parts detached by remove_model_subtree (also marked as detached if they have no polygons)
    float point_scale = 1.f;                   // factor applied by scale_model: node points +0x1c = file points × factor (0x514dc1 → 0x57ce10)
    // Points as in the file, for the texture coordinates: the loader 0x590660 stores u/v per corner, placement (0x57c3b0) and Scale
    // (0x57ce10, only points +0x1c and pivot +0x38) do not change them. Empty or a different count = points.
    std::vector<std::array<float, 3>> uv_points;
};

Lwo read_lwo(const std::vector<uint8_t>& file);

// Polygon normal like 0x57bad0 (mesh polygon +0x10): a = norm(v[k+1] − v[k]), b = norm(v[k+2] − v[k+1]), k advances while |a·b| = 1;
// normal = norm(a × b) (0x57b240). Fewer than three usable corners → (0, 0, 0).
std::array<float, 3> poly_normal(const Lwo& model, size_t poly);

} // namespace sfa::formats
