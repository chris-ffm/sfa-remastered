#pragma once
// Space view of the remaster on the GPU: draws Engine::describe_scene (the same scene description the port rasterises) with the
// camera from Engine::external_scene() into a rectangle of the window.
#include "engine/engine.hpp"
#include "effects.hpp"
#include "gl.hpp"
#include "body_spheres.hpp"
#include "deep_sky.hpp"
#include "scene_target.hpp"
#include "screen2d.hpp"
#include "settings.hpp"
#include "ship_lights.hpp"
#include "star_sky.hpp"
#include "warp_streaks.hpp"
#include "wreckage.hpp"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace sfa::remaster {

class SpaceRenderer {
public:
    bool init(std::string& err);
    bool reload_weapons(std::string& err) { return effects_.reload(err); }   // after weaponfx::load_dir
    void set_settings(const Settings& s);
    void set_lean(const game::Mat3& lean) { lean_ = lean; }   // leading rotation of the own ship in the chase view
    // foreign models: ship folder (lower case, e.g. "ent") → model file; only the rendering changes, hits and weapons stay with the original
    void set_ship_models(std::map<std::string, std::string> files);
    // preview: one ship alone, rotated by angle (radians) around the vertical axis; file empty = the model from m, otherwise this model file
    void draw_model(const render::SceneModel& m, const std::string& file, double angle, const Rect& dst, int win_h, const formats::Rgba& ramp);
    // the same with the camera of a preview of the game and its stars
    void draw_model(const engine::Engine::ShipPreview& v, const std::string& file, const Rect& dst, int win_h, const formats::Rgba& ramp);
    // the planet of such a preview (ShipPreview::planet), turning slowly, in front of a few stars
    void draw_planet(const engine::Engine::ShipPreview& v, uint32_t now, const Rect& dst, int win_h, const formats::Rgba& ramp);
    // surface of a planet for the target displays; changes framebuffer and viewport
    PlanetSurfaces::Maps surface(const std::string& key, const PlanetLook& look, float diameter) { return bodies_.surfaces.get(key, look, diameter, ++frame_); }
    // draws the scene of the last frame() into the rectangle dst of the window (height win_h in pixels)
    // width: instead of the camera of the game its view on width × 480 points, focal length of the main viewer (passage.hpp); 0 = camera of the game
    void draw(const engine::Engine& game, const Rect& dst, int win_h, int width = 0);

private:
    void draw_points(const std::vector<float>& pts, const std::array<float, 16>& proj, float size);
    void draw_model(const render::SceneModel& m, const std::string& file, const std::array<float, 16>& turn, const engine::Engine::ShipPreview* video, const Rect& dst, int win_h, const formats::Rgba& ramp);
    struct Batch { GLint first = 0; GLsizei count = 0; GLuint tex = 0, spec = 0; std::array<float, 3> color{1, 1, 1}; float lumi = 0; bool transparent = false; float rock = 0; };   // rock: 1 / mean radius of an asteroid (asteroid.hpp), 0 = no rock; color then the rock colour
    struct GpuMesh { GLuint vao = 0, vbo = 0; std::vector<Batch> batches; uint64_t used = 0; std::array<float, 3> lo{}, hi{}; std::vector<Emitter> emitters; };
    struct Foreign { bool ok = false; GpuMesh mesh; std::vector<float> verts; std::vector<GLuint> textures; std::array<float, 3> lo{}, hi{}; };
    const Foreign* foreign(const std::string& file);   // loaded model, otherwise nullptr
    static std::array<float, 16> fit(const formats::Lwo& original, const Foreign& f);   // size and centre of the hull as for the original
    using NetKey = std::array<size_t, 4>;   // mesh, points, polygons, split off parts: after damage a different mesh
    static NetKey net_key(const formats::Lwo& m);
    struct MeshKey {
        NetKey net; std::vector<const void*> tex;
        bool operator<(const MeshKey& o) const { return std::tie(net, tex) < std::tie(o.net, o.tex); }
    };
    // vertices: position 3, normal 3, u/v 2, colour 3 (poly_color), light addition 1 (point_light)
    static constexpr int kStride = 12;
    // uv_mesh: mesh for the texture projection (same polygons, for the rounded mesh the positions without curvature), otherwise mesh
    void build(const render::SceneModel& m, const formats::Lwo& mesh, const formats::Lwo& uv_mesh, bool smooth, std::vector<float>& verts,
               std::vector<Batch>& batches, const std::vector<float>& rock = {});
    struct Rounded { formats::Lwo mesh, uv_mesh; std::vector<float> rock; };   // rock: RockMesh::height, empty except for asteroids
    const Rounded& rounded(const formats::Lwo* m);   // mesh_upscale, once per mesh
    GLuint texture(const formats::Indexed* img);
    GLuint sprite_texture(const render::SpriteTexture* t);
    static render::SceneModel soft_shield(const render::SceneModel& m);
    void draw_batch(const Batch& b, bool foreign);   // set textures and colour, draw (prog_ and mesh bound)
    const GpuMesh& mesh_for(const render::SceneModel& m);   // immutable mesh, built the first time
    void upload(GpuMesh& g, const std::vector<float>& verts);

    // shadows of the ships on themselves: per ship a tile with the depth from the light
    struct Shadow { bool on = false; std::array<float, 16> mat{}; };   // mat: position relative to the camera → tile (u, v, depth)
    static constexpr int kShadowTile = 1024, kShadowTiles = 3;         // tiles per side
    void begin_shadows();
    Shadow cast_shadow(const GpuMesh& mesh, const std::array<float, 16>& model, std::array<float, 3> sun, int tile, bool broken = false);
    void use_lights(const std::vector<Emitter>& emitters, const std::array<float, 16>& model, const Levels& levels, const std::vector<float>& rest = {});   // rest: ShipState::rest
    static constexpr size_t kMaxEmitters = 16;
    void use_shadow(const Shadow& s);                                  // uniforms of prog_

    // ship destruction (wreckage.hpp). Foreign models: parts that the game splits off disappear and fly away as pieces of the same model with the
    // debris of the game. Every ship: at the end of the death phase glowing wreck parts drift apart (picture only, the game does not know them).
    struct Mark { std::array<float, 3> at{}, into{}; float radius = 0; uint32_t born = 0; };   // burn spot of a phaser in the space of the mesh
    static constexpr size_t kMaxMarks = 16;
    struct ShipState {
        std::string id, file;             // class and foreign model ("" = original)
        bool dying = false;
        size_t lost = 0;                  // damage state of the game model
        std::array<float, 16> at{};       // foreign model → ship
        std::vector<float> rest;          // per vertex of the foreign model as remaining(), empty = intact
        GpuMesh cut;                      // foreign model with rest
        std::vector<Mark> marks;
        uint32_t since = 0;               // last loss
        Levels levels;                    // brightness of the drives, tracked sluggishly
        ShipPower power;
        uint32_t seed = 0;                // flickering different per ship
        WarpTrail trail;                  // path of a jump
        bool streaks = false;             // draws streaks of light at the moment
        std::vector<std::array<float, 3>> skin;   // hull_points, from the first jump on
        std::vector<Emitter> lamps;       // light sources of the model last drawn, in the space of the ship
        std::optional<game::Vec3> light;  // direction to the light at the last frame
    };
    struct Wreck {
        std::string system;
        GpuMesh mesh;
        bool foreign = false;
        std::vector<Chunk> chunks;
        std::vector<const void*> pieces;          // per part the debris body of the game it follows; empty = own path
        std::vector<std::array<double, 3>> from;  // its first position
        std::vector<Mark> marks;
        std::array<float, 9> turn{};              // mesh → world: rotation and size (column wise)
        std::array<double, 3> pos{};              // world, origin of the mesh
        uint32_t born = 0;
        render::SceneModel scene;                 // light
    };
    struct Broken { float grain = 0, heat = 0, burn = 0; const Wreck* wreck = nullptr; int chunk = -1; };   // uniforms, grain 0 = intact
    void update_damage(const engine::Engine& game, const engine::Engine::RemasterView& v);
    void add_wreck(const engine::ShipInst& s, const ShipState& st, std::vector<float> verts, std::vector<Batch> batches,
                   const std::vector<const engine::Engine::Debris*>& pieces, bool whole_ship, uint32_t now);
    void clear_damage();
    std::array<float, 16> chunk_matrix(const Wreck& w, size_t i, const render::Vec3& cam, uint32_t now) const;
    void use_broken(const Broken& b);
    void use_marks(const std::vector<Mark>* marks, uint32_t now);   // nullptr = none
    std::array<double, 3> debris_shift(const void* key, uint32_t now) const;   // addition on the position in the game
    std::map<size_t, ShipState> ship_states_;     // Index in Engine::ships()
    std::vector<Wreck> wrecks_;
    std::map<const void*, std::array<double, 3>> debris_at_;   // debris of the game in the last frame → position
    std::map<const void*, int> debris_life_;                   // ms
    struct Launch { std::array<double, 3> from{}, base{}; uint32_t born = 0; };
    std::map<const void*, Launch> debris_from_;                // start of the debris; base = speed of the ship
    std::map<uint64_t, Point> hull_hits_;                      // shot → hit point on the hull of the foreign model, in the space of the ship
    std::set<uint64_t> burned_;                                // shots whose burn spot is already there
    uint32_t damage_ms_ = 0;

    using Bend = std::function<std::array<float, 3>(std::array<float, 3>)>;   // camera point → shifted for the wide angle
    void update_trails(const engine::Engine& game, const std::set<size_t>& jumping, uint32_t now);
    void collect_streaks(const engine::Engine& game, const render::SceneLight::Fog& fog, const std::string& system, uint32_t now, float pixel,
                         const std::function<std::array<float, 3>(const render::Vec3&)>& to_cam);
    void draw_dust(const engine::Engine::ExternalScene& ext, const render::Camera& cam, const std::array<float, 16>& proj, float px, const Bend& bend);
    void draw_galaxy(const engine::Engine::ExternalScene::Galaxy& g, GLuint image, const render::Camera& cam, const std::array<float, 16>& view,
                     const std::array<float, 16>& proj, const Bend& bend);
    void ensure_cube(int size);   // cube render target for wide fields of view

    GLuint prog_ = 0, sprite_prog_ = 0, flash_prog_ = 0, point_prog_ = 0, compose_prog_ = 0, shadow_prog_ = 0;
    GLuint shadow_tex_ = 0, shadow_depth_ = 0, shadow_fbo_ = 0;
    float film_ = 1;
    game::Mat3 lean_{1, 0, 0, 0, 1, 0, 0, 0, 1};
    GLuint cube_tex_ = 0, cube_fbo_ = 0, cube_depth_ = 0;
    int cube_size_ = 0;
    GLuint quad_vao_ = 0, quad_vbo_ = 0, pt_vao_ = 0, pt_vbo_ = 0;
    std::map<MeshKey, GpuMesh> meshes_;
    std::map<const formats::Indexed*, GLuint> textures_;
    std::map<GLuint, formats::Rgba> glow_images_;     // original pictures with glow mask for find_emitters
    std::map<GLuint, std::array<float, 3>> sun_color_;   // mean linear colour of a sun picture
    std::map<const render::SpriteTexture*, GLuint> sprites_;
    std::map<NetKey, Rounded> rounded_;
    std::map<std::string, std::string> ship_files_;   // ship folder → file
    std::map<std::string, Foreign> foreign_;          // file → model; only assigned ones and those of the preview
    std::string preview_file_;
    DeepSky deep_sky_;     // galaxies, gas nebulae, star clusters
    BodySpheres bodies_;   // planets and suns as spheres
    StarSky sky_;   // star sky, straight into the picture before the scene
    SceneTarget target_;
    Effects effects_;
    StreakRenderer streaks_, dust_streaks_;   // jumping ships, stars passing by in warp
    uint64_t frame_ = 0;
    bool rounded_on_ = true;
    std::vector<std::array<double, 3>> dust_;
};

} // namespace sfa::remaster
