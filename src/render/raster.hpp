#pragma once
// Simple software rasteriser with depth buffer (preview for models; the renderer true to the game is scene.hpp).
#include "formats/image.hpp"
#include "formats/lwo.hpp"

#include <functional>

namespace sfa::render {

struct View {
    int width = 640, height = 480;
    float yaw = 0.6f, pitch = 0.35f;   // radians
    float fov_fill = 0.85f;            // share of the image filled by the model
};

// Yields the indexed image with palette for a texture file name (e.g. "Dishbas.pcx"), or nullptr.
using TextureLookup = std::function<const formats::Indexed*(const std::string&)>;

formats::Rgba render_lwo(const formats::Lwo& m, const View& v, const TextureLookup& tex = {});

} // namespace sfa::render
