#pragma once
// Planets and suns as true spheres (remaster, decision 2026-12-07). In the original celestial bodies are sphere meshes (objects/pl*, 208 points,
// radius 500) with a "Spherical Image Map"; from close up and at high resolution the edges show. Here the sphere is made per pixel:
// a rectangle turned to the camera covers the outline, the fragment shader intersects the view ray with the sphere, computes normal,
// depth and texture coordinate exactly as render/texmap.cpp (heading around the axis, latitude), edge smoothed.
// Light: planets Lambert with a soft day-night boundary and a faint atmosphere rim on the day side; suns glow themselves
// (limb darkening). Bodies are recognised by the mesh (sphere around the origin with a sphere mapping); suns are described as self luminous (SceneModel::unlit).
// If the scene describes the body (SceneDesc::bodies), the surface is newly generated: planet_surface.hpp or star() in the shader.
// Rings of the original (corona of the suns, haze of the planets, polygons with a gap to the sphere) become a soft glow in their colour:
// corona falls off outwards, haze lies as a thin rim on the day side.
#include "formats/lwo.hpp"
#include "gl.hpp"
#include "planet_surface.hpp"

#include <array>
#include <map>
#include <string>

namespace sfa::remaster {

class BodySpheres {
public:
    bool init(std::string& err);
    // mesh a textured sphere around the origin? radius = radius in model units, surface = face with sphere mapping
    bool sphere(const formats::Lwo* mesh, float& radius, int& surface);

    struct Body {
        std::array<float, 3> center{};   // camera frame (x right, y up, −z forward)
        float radius = 1;
        std::array<float, 9> eye_to_local{};   // camera frame → model (column wise), for the texture coordinate
        int axis = 2;                    // axis of the sphere mapping (TFLG: 1 X, 2 Y, otherwise Z)
        GLuint tex = 0;
        bool sun = false;
        std::array<float, 3> light{0, 1, 0};   // direction to the light in the camera frame
        float light_strength = 0.75f, ambient = 0.25f;
        std::array<float, 3> glow{0, 0, 0};   // colour of the ring (0 = no glow)
        float glow_radius = 0;            // outer edge of the ring
        bool made = false;                // surface generated (maps, look) instead of original picture tex; sun: colour star (linear)
        PlanetLook look;
        PlanetSurfaces::Maps maps;
        std::array<float, 3> star{1, 1, 1};
        float time = 0;                   // s
        std::array<float, 3> pole{0, 1, 0};   // axis of look.pole in the camera frame (ring plane)
    };
    PlanetSurfaces surfaces;
    struct Fog { bool on = false; float far = 4000; };
    // one body in one pass (face/proj as the models); fcoef = factor of the logarithmic depth
    void draw(const Body& b, const std::array<float, 16>& face, const std::array<float, 16>& proj, float fcoef, const Fog& fog);
    // ring of the body (translucent, premultiplied): after all opaque models, without writing depth
    void draw_ring(const Body& b, const std::array<float, 16>& face, const std::array<float, 16>& proj, float fcoef, const Fog& fog);

private:
    struct Info { bool sphere = false; float radius = 0; int surface = -1; };
    std::map<const formats::Lwo*, Info> cache_;
    GLuint prog_ = 0, ring_prog_ = 0, vao_ = 0, vbo_ = 0;
};

} // namespace sfa::remaster
