#pragma once
// Distant objects in the sky (remaster, decision 2026-12-28): the original hangs up to three pictures with 64 to 256 points edge length into the sky
// (OBJECTS/GAL1 … GA15). Here each one is computed anew. Kind and position are determined by the original: galaxy seen edge on, globular cluster,
// planetary nebula, quasar; its two spiral galaxies are dropped. For gas nebulae the blurred colours of the original picture give outline and hue, wisps and dust are added,
// its bright points become sharp stars. The GPU computes each picture once; the position in the sky changes the details.
#include "formats/image.hpp"
#include "gl.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sfa::remaster {

enum class DeepSkyKind { Nebula, EdgeOn, Cluster, PlanetaryNebula, Quasar, None };   // order = u_kind in the shader; None = do not draw
DeepSkyKind deep_sky_kind(const std::string& folder);   // folder under OBJECTS, case does not matter
float deep_sky_scale(DeepSkyKind kind);   // enlargement compared with the original: large and pale instead of small and colourful (decision 2026-12-28)

struct DeepSkyStar { float x = 0, y = 0; std::array<float, 3> color{1, 1, 1}; float size = 1; };   // position in the picture 0 … 1, colour linear, size in 1/1000 of the edge
std::vector<DeepSkyStar> image_stars(const formats::Rgba& img);                           // bright points of the original picture
std::vector<DeepSkyStar> deep_sky_stars(const std::string& folder, const formats::Rgba& img, uint32_t seed);

class DeepSky {
public:
    bool init(std::string& err);
    // texture with linear light (RGBA16F). guide = original picture as a texture with mipmaps. Changes framebuffer and viewport
    GLuint get(const std::string& folder, uint32_t seed, GLuint guide, const formats::Rgba& img, uint64_t frame);

private:
    struct Image { GLuint tex = 0; uint64_t used = 0; };
    std::map<std::pair<std::string, uint32_t>, Image> images_;
    GLuint prog_ = 0, star_prog_ = 0, vao_ = 0, star_vao_ = 0, vbo_ = 0, fbo_ = 0;
};

} // namespace sfa::remaster
