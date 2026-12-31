#pragma once
// Asteroids of the remaster (decision 2026-12-28): in the original they are blocks of 8 to 22 points with a distorted texture. The original mesh stays the
// skeleton (outline, size, hits in the game unchanged); from it a fine mesh with bumps, fracture faces and craters is made. Colour and fine
// structure are computed by the shader (space_renderer.cpp, u_rock), of the original picture the mean colour remains. Same mesh, same rock.
#include "formats/lwo.hpp"

#include <vector>

namespace sfa::remaster {

// rock face of an asteroid (ast<n>, as<n>; on the "Asteroid Ship" pl2)
bool rock_surface(const formats::Surface& s);
// mesh completely of rock? Asteroid stations also have other faces: there the shape stays so that the attachments sit
bool rock_only(const formats::Lwo& m);

struct RockMesh {
    formats::Lwo mesh;          // triangles only
    std::vector<float> height;  // per point: 0 deep in the crater … 0.5 surroundings … 1 ridge
};
RockMesh rock_mesh(const formats::Lwo& m, size_t most = 0);   // most: largest number of triangles, 0 = by size

} // namespace sfa::remaster
