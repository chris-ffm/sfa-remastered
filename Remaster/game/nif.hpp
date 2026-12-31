#pragma once
// Remaster: reader for NetImmerse 3.1 models (*.nif, Bridge Commander). Only the block types used by BC ship models:
// NiNode, NiTriShape, NiTriShapeData, NiTextureProperty, NiImage (external), NiMaterialProperty, NiTextureModeProperty,
// NiVertexColorProperty, NiZBufferProperty, NiSpecularProperty. Unknown types → FormatError (the length of a block is not in the file).
// The node hierarchy is resolved: every sub mesh comes out with world coordinates and the inherited properties.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::remaster {

struct NifMaterial {
    std::array<float, 3> ambient{}, diffuse{1, 1, 1}, specular{}, emissive{};
    float gloss = 0, alpha = 1;
};

struct NifShape {
    std::string name;
    std::vector<std::array<float, 3>> points, normals;   // world coordinates (axes as in the file: BC x right, y forward, z up)
    std::vector<std::array<float, 2>> uv;                 // first UV set, v = 0 at the top of the picture
    std::vector<std::array<uint16_t, 3>> tris;
    std::string texture;                                  // file name from NiImage, empty = no texture
    NifMaterial material;
};

struct NifModel {
    std::vector<NifShape> shapes;
    int transformed_nodes = 0;   // nodes with rotation/translation/scale ≠ identity (0 in the BC ships; sense of rotation unchecked)
};

NifModel read_nif(const std::vector<uint8_t>& file);

} // namespace sfa::remaster
