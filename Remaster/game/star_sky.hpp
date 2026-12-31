#pragma once
// Star sky of the space view (remaster, decision 2026-12-07). Replaces the star points of the original, which were drawn as squares of equal size into
// the scene (or into the cube sides of the wide view): there they were stretched with the picture on zooming out,
// smeared and jumped from pixel to pixel.
//
// Here the sky is drawn straight into the window, before the scene, with the same mapping as the picture (central or
// stereographic). Every star sits exactly to fractions of a pixel and has the same size on the screen independent of the field of view
// (soft profile instead of a square). Brightness by a power law: few bright stars (the 200 of the original, position and
// colour from there, different per system), many faint ones (additionally generated, clustering towards the band), slight hues. Behind it a
// faint diffuse background: band of a galaxy with clouds and dust lanes, computed per pixel from the view direction.
// No twinkling: in space stars do not flicker (the twinkling of the original is deliberately dropped here).
#include "game/starfield.hpp"
#include "gl.hpp"
#include "render/scene.hpp"

#include <array>
#include <string>

namespace sfa::remaster {

class StarSky {
public:
    bool init(std::string& err);
    void set_strength(float nebula, float milky_way) { nebula_ = nebula; milky_way_ = milky_way; }   // 1 = default, 0 = single colour nebula or stars only
    // draws background and stars into the current viewport (x, y, w, h in window pixels, bottom left as glViewport).
    // rot = camera rotation (render::Camera::rot); wide = stereographic with stereo_s, otherwise central with tan_half (half vertical
    // field of view); bg = space colour of the system: not black = nebula around the camera position pos instead of stars
    // before draw and before the picture is bound: star list, Milky Way (once per system) and nebula into targets of their own
    void prepare(const game::Starfield* field, const render::Mat3& rot, bool wide, double tan_half, double stereo_s,
                 const std::array<int, 4>& viewport, const std::array<float, 3>& bg, const render::Vec3& pos, float seconds);
    void draw(const game::Starfield* field, const render::Mat3& rot, bool wide, double tan_half, double stereo_s,
              const std::array<int, 4>& viewport, const std::array<float, 3>& bg, float stars = 1);   // stars: brightness of the points

private:
    void build(const game::Starfield& field, uint64_t key);   // star list per system
    static constexpr GLsizei kSkySize = 1536;   // side of the cube with the Milky Way
    GLuint sky_prog_ = 0, mist_prog_ = 0, fbo_ = 0, cube_ = 0, mist_ = 0;
    int mist_w_ = 0, mist_h_ = 0;
    bool stored_ = false;                       // cube_ belongs to the present system
    GLuint bg_prog_ = 0, star_prog_ = 0, vao_ = 0, vbo_ = 0, empty_vao_ = 0;
    uint64_t key_ = 0;
    int count_ = 0;
    float nebula_ = 1, milky_way_ = 1;
    std::array<float, 3> band_{0, 0, 1}, core_{1, 0, 0};   // pole of the band, direction to the brightest spot
};

} // namespace sfa::remaster
