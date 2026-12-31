#pragma once
// Space scene with perspective: models (LWO, including the celestial bodies), depth buffer.
#include "formats/image.hpp"
#include "formats/lwo.hpp"
#include "render/light.hpp"
#include "render/raster.hpp"
#include "render/tiles.hpp"
#include "game/starfield.hpp"

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace sfa::render {

using Vec3 = std::array<double, 3>;
using Mat3 = std::array<double, 9>;           // row by row, columns = local axes x, y, z in world coordinates

struct Camera {
    Vec3 pos{0, 0, 0};
    Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};      // camera axes (right, up, forward) as columns
    double fov_deg = 60;
    int width = 640, height = 480;
    // Only for displays on top of an external 3D view (Engine::set_external_scene): > 0 = stereographic instead of central, half the longer
    // image side corresponds to 2 · atan(stereo). Applies to projected_extent, project_point and stereo_bend; rasterising is always central.
    double stereo = 0;
};
// camera point moved so that the central projection puts it at the stereographic image position (z stays); unchanged without stereo
Vec3 stereo_bend(const Camera& cam, Vec3 c);

// edge of drawing mode 1 in pixels (fractions), depth of the middle and colours of the ends
struct OutlineEdge { float x0, y0, x1, y1, z; std::array<uint8_t, 3> c0, c1; };

struct SceneModel {
    const formats::Lwo* mesh = nullptr;
    Vec3 pos{0, 0, 0};
    Mat3 rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
    double scale = 1;
    TextureLookup tex;
    // colour per polygon (index into Lwo::polys), replaces surface and texture (viewers 0x466be0/0x466ce0 set polygon+0x2c); empty = off
    std::vector<std::array<uint8_t, 3>> poly_color;
    // light surcharge per point (mesh +0x24, 0x585460: L = 0x582170 + surcharge, before clamping); empty = 0
    std::vector<float> point_light;
    // Direction to the space light (oldest, last field of SceneLight::set.lights) for this model, replaces its dir: before every ship/object 0x440670 sets
    // the light position to object − sun (0x440d70 → 0x5827a0), so direction = norm(sun − object), (0, 0, 0) at the same position
    std::optional<Vec3> light_dir;
    // Call switch bit 0 of 0x586270 (edx, through 0x586620 and 0x584c60 to 0x584f40): no lighting. Face light = 0 (0x584ff6 → 0x585063),
    // corner light = mesh+0x24 without clamping (0x585160 → 0x585245); L = clamp((light + LUMI)·65536). Set by phaser (0x46ed08) and tractor beams (0x53ec38)
    bool unlit = false;
    // opacity node+0xf8 (0x5865a2 → [0x6159a4]): factor on the diffuse factor of the surface (0x58502c, 0x5851a5, 0x585200), gloss and LUMI stay
    float opacity = 1.f;
    // polygon flag +0x20 bit 0x40 (0x586970: set → skip the polygon), e.g. shield flashes (set initially, visible on a hit); empty = all visible
    std::vector<bool> poly_hidden;
    // 0x50f1b0 sets drawing mode 5 (transparent) for all shield polygons, even if `TRAN` is missing in the .LWB (e.g. QC/SHIELD.LWB)
    bool force_transparent = false;
    // Additional opacity for explicitly transparent models (e.g. warp afterimages).
    float alpha = 1.f;
    // Drawing mode 1 (+0x3c = 1, viewer 0x466be0): routine 0x584b30 draws only the edges of every polygon (corner i → i + 1, finally
    // the last → corner 0) as lines 0x587f60 in the polygon colour +0x84 with the corner light; no face
    bool outline = false;
    // only with outline: collect the edges here instead of drawing them (external view)
    std::vector<OutlineEdge>* edges = nullptr;
    // Drawing order of the polygons (indices into Lwo::polys) like the node recursion 0x586620: per node its polygons, then the siblings
    // (+0x14), then the children (+0x10), child chains reversed (0x57e590); empty = order of the model
    std::vector<size_t> poly_order;
    // Software path of the faces (device without Direct3D, 0x577810 = 0; navigation map): opaque polygons without texture as triangles
    // 0x583520 (flat) or 0x582f20 (smoothed) in palette colours against the integer depth buffer
    bool software = false;
};

// Light like the Direct3D path of the original: face light 0x582170 in world coordinates,
// L = clamp((L + LUMI)·65536, 0x1000, 0x1f000) (0x58509b–0x5850d5), corner colour RGB555 · min(L, 1) (0x5845a0), face T0[RGB555(COLR)],
// texel bilinear from conversion(texel) (0x58d1b6, 0x577759), image RGB555. Without tables the old shading applies.
struct SceneLight {
    LightSet set;                                 // lights (direction to the light in world coordinates), ambient, gloss
    const std::vector<uint8_t>* tables = nullptr; // GamePalette::tables (T0 from 0, T1 from 32772)
    const formats::Palette* palette = nullptr;    // active game palette
    const std::array<uint8_t, 256>* valid = nullptr;   // 0x6436d0 palette entry valid; no light colour (0x800) without it
    // Depth fog (spacesetcolor → 0x538050 → 0x57aa70/0x578320): cut off behind far_clip (4000), corner/depth fog
    // up to max_alpha (192/255: 0x5d3e98 = 255 → 0x5d3e9c = 63) with Direct3D depth sz = 1 − 128/z, from sz = 0.5 on, towards the fog colour
    struct Fog { bool enabled = false; std::array<uint8_t, 3> color{}; float far_clip = 4000.f; float max_alpha = 192.f / 255.f; } fog;
};

// Blend table 0x54f080 (through 0x54f2a0, 16 rows × 256 per colour): row 0 = target unchanged (0x54f0e5); rows 1–7: per channel
// (C·s + D·(7 − s)) / 7 from the 5-bit values of colour C and target D, index through T0; rows 8–15: T1[C, ((s − 8)·65536/7 + 0xffff) >> 9].
void mix_pixel(uint8_t* d, int color, int s, const std::vector<uint8_t>& tables, const formats::Palette& pal);
// hi-colour value RGB565 of an 8-bit colour (masks [0x61b5b0]/[0x61b5b4]/[0x61b394] = 0xf800/0x7e0/0x1f under Wine, gdb)
uint16_t to_rgb565(uint8_t r, uint8_t g, uint8_t b);
// hi-colour table 0x61b3b0 (filled by 0x562df3) under RGB565: 8 bits >> 3 per channel at the top of the mask, so green is 5 bits << 1 (gdb: index 0x59 → 0x0fc1)
uint16_t hi_color(uint8_t r, uint8_t g, uint8_t b);
// Crosshair in the Direct3D path 0x577a70: per channel mask M ((target & M)·(16 − s) + (colour & M)·s) & (M << 4) in 16 bits, OR, >> 4; s = min(source value, 16).
// gdb at 0x577b43/0x577bd3: 300 of 300 pixels equal. The red channel overflows in 16 bits (quirk of the original).
void blend_rgb565(uint8_t* d, uint16_t col, int s);

// image of a sprite in the Direct3D path: texel r, g, b, a from 0 to 1 after the conversion 0x58d4c2 in 16 bits
struct SpriteTexture { int width = 0, height = 0; std::vector<std::array<float, 4>> texels; };
// opaque (0x581d80, class 1 = ARGB1555): image in game colours, palette 0x615140 (hi-colour, 5 bits << 3); index 0 has alpha 0 and keeps its colour
SpriteTexture sprite_texture_opaque(const formats::Indexed& img, const std::array<uint8_t, 256>& remap, const formats::Palette& pal);
// tinted (0x580660, class 3 = ARGB4444): image value 0–7 colour with alpha value · 255 / 8, 8–15 opaque up to white, from 16 on white; value 0 has alpha 0
SpriteTexture sprite_texture_tinted(const formats::Indexed& img, const formats::Rgb& color);
// image in the scene, always facing the camera (0x57eec0): centre and size in world units
// screen_size (switch 0x2000 at +0x24, 0x57f158): rectangle = width × height pixels instead of the projection; the visibility check uses the same numbers as world units
// depth_bias: depth moved forward by this many units, not below 0 (first parameter of 0x57eec0 · 65536, 0x57f132)
// kind: origin, only for external views (Engine::set_external_scene), the drawing routine does not evaluate it
enum class SpriteKind : uint8_t { Other, Explosion, WarpFlash, Torpedo, LensFlare };
struct SceneSprite { Vec3 pos{}; float width = 0, height = 0; const SpriteTexture* tex = nullptr; bool screen_size = false; float depth_bias = 0; SpriteKind kind = SpriteKind::Other; };
// Single pixels of the particles (0x4700d0 → 0x586aa0): drawn before sprites (0x445070 before 0x412060), checks ctx.z > z and writes z.
struct ScenePixel { int x = 0, y = 0; double z = 0; formats::Rgb color{}; };
// image rectangle 0x57eec0 (projection 0x582e90, 16.16), not clipped. false = not visible. depth: depth in the camera frame
struct SpriteRect { int left = 0, top = 0, width = 0, height = 0; };
bool sprite_rect(const Camera& cam, const SceneSprite& s, SpriteRect& out, double& depth);
// Lens flares 0x537ee0: positions of FLARE1–4 for a torpedo p in the camera frame, in the frame of the chain root (0x46fc90).
// d = max(z − 10, 2 · near 2), v = 2 · (−x, −y, d − z), q_i = p + v · 0.8 / 0.66 / 0.33 / 0.25 (0x5d0080)
std::array<Vec3, 4> lens_flare_points(const Vec3& p);

// tiles: tile update of the surface; per model marks the image bounds ± 1, clamped to the surface (0x5860d0 → 0x586600)
// particles: drawn after the models and before sprites (0x445070 before 0x412060)
// sprites: drawn after the models/particles and before the transparent polygons (0x412060 before 0x591130), in the given order
// depth: receives the depth buffer at the end (camera z per pixel, untouched = largest float), for lines drawn later;
// if it already has the image size, it serves as the initial value
// depth_i: integer depth buffer (0x582e90) of the edges and of the software path, likewise the initial value if it has the image size, and returned at the end
void render_scene(formats::Rgba& img, const Camera& cam, const std::vector<SceneModel>& models, const SceneLight* light = nullptr, TileUpdate* tiles = nullptr,
                  const std::vector<SceneSprite>& sprites = {}, std::vector<float>* depth = nullptr,
                  const std::vector<ScenePixel>& particles = {}, std::vector<uint32_t>* depth_i = nullptr);
// Stars 0x5324d0: the first count entries (0x6068a8: 100 with option 0x4, otherwise 200), camera rotation only.
// Type 1 twinkling (phase + 4, brightness + twinkle value, written back), type 2 fixed index, type 3 cross with edge length 5 (0x5d0048),
// type 4 white point (above the model, 0x53296f) only with clear_space ([0x606b4c]). tables: tables of the .PAL (T0 RGB555 → index from 0, T1 from 32772).
// tiles: types 1/2/4 the tile of the point, type 3 the rectangle 0x579200.
void draw_starfield(formats::Rgba& img, const Camera& cam, game::Starfield& field, int count, bool clear_space, const formats::Palette& pal,
                    const std::vector<uint8_t>& tables, TileUpdate* tiles = nullptr);
// corner of a galaxy polygon: image position 16.16 and texel 16.16
struct TexVertex { int x = 0, y = 0, u = 0, v = 0; };
// Galaxy model (type 4, loop 0x5324fb before the star points, drawing switch 4): polygons in file order, clipped at the view frustum
// (0x585966–0x585ae8 → 0x585e10), projected (0x582e90) and clamped to the image (0x585ae8–0x585bda). If the file normal points away from
// the camera (0x584be0 → bit 31), only the corners of clipped polygons run backwards (0x5855c4). pos: node position in the world (float).
std::vector<std::vector<TexVertex>> galaxy_polygons(const Camera& cam, const formats::Lwo& mesh, const std::array<float, 3>& pos, const Mat3& rot,
                                                    const formats::Indexed& tex);
// Draws them opaque with an affine texture: drawing switch 4 gives every corner the depth 0x7fff0000 (0x585cc3), the limit of the depth formula.
// Nothing lies behind it, hence no depth buffer. Tiles as for every model (0x5860d0).
void draw_galaxy(formats::Rgba& img, const Camera& cam, const formats::Lwo& mesh, const std::array<float, 3>& pos, const Mat3& rot,
                 const formats::Indexed& tex, const formats::Palette& pal, const std::vector<uint8_t>& tables, TileUpdate* tiles = nullptr);
// Dust at the end of 0x5324d0 (0x532a58): view point of the player ship 0x510840. ship < 0: no player, then nothing is drawn.
struct DustViewer {
    int ship = -1;
    bool warp = false;                // ship+0x1cc & 0x1000000 (warp entry 0x53fee0 to 0x540010)
    std::array<double, 3> forward{};  // third column of node+0x68 (+0x70/+0x7c/+0x88)
    float speed = 0;                  // ship+0x304 = |v|
    SceneLight::Fog fog;              // space colour (0x538080): streaks end at the far plane 4000 and run through 0x578320
};
// 0x5322e0: position in dust space (world · scale) onto the image. 0 = visible (x, y), 1 = before near, 2 = beyond 23265.28, 3/4 left/right,
// 5/6 above/below outside the frustum; 3/4/7/8 also for pixels outside on the left/right/top/bottom. z: depth in the camera frame.
int dust_project(const Camera& cam, const std::array<float, 3>& pos, float scale, const game::DustView& view, int& x, int& y, float& z);
// end of a line: image position 16.16, colour 5 bits per channel
struct LineVertex { int x = 0, y = 0; std::array<int, 3> c{}; double depth = 0; };   // depth: Direct3D depth 1 − 128/z (0x582ee1–0x582f04)
// 0x594e20 (x major axis) / 0x594490 (y major axis): value and step of a quantity of the software line along the major axis. a, b = ends on
// the major axis (16.16), pixel = start pixel, va/vb = values at the ends. Start = va + offset to the pixel centre · step, step = (vb − va) · (2^32 / (b − a)) >> 16;
// below one pixel of length step 0 and from 0x100 on only the initial offset.
void edge_interp(int32_t a, int32_t b, int pixel, int32_t va, int32_t vb, int32_t& value, int32_t& step);
// Depth of the projection 0x582e90: ftol((1/128 − 1/z) · 4194176 · 65536) through __ftol 0x596b58 (fistp qword, eax = lower 32 bits),
// negative as int32 → 0. So below 128 units the large negative value wraps around and is not simply 0.
uint32_t depth_int(double cz);
// Line 0x587630 → 0x5890f0 in the camera frame: clipping at the view frustum (the colour follows, then rounded to the palette through T0), projection
// 0x582e90, clipping in the image 0x589b40. false = nothing to draw.
bool dust_line(const Camera& cam, const game::DustView& view, std::array<float, 3> a, std::array<float, 3> b, int index_a, int index_b,
               const formats::Palette& pal, const std::vector<uint8_t>& tables, LineVertex& out_a, LineVertex& out_b);
// Line of the map widget 0x587e90 → 0x586f60 (ends in the camera frame, float): clipping at the view frustum like 0x587630 (0x582cd0, 0x5874f0,
// 0x5873e0), projection 0x582e90 with image centre (width/2, height/2), sorted by y (0x587f60), clipping in the image 0x5882d0/0x588770 (border (w−1, h−1) · 65536).
// false = nothing to draw. Output 16.16; it is drawn with map_line_pixels.
bool map_line(const game::DustView& view, int width, int height, std::array<float, 3> a, std::array<float, 3> b, LineVertex& out_a, LineVertex& out_b);
// 0x587f60 → 0x58a160 (software path): starting from the smaller y, ends 16.16 >> 16, Bresenham including both ends (minor axis for error ≥ 0)
void map_line_pixels(LineVertex a, LineVertex b, const std::function<void(int, int)>& plot);
// At warp a streak of four lines per particle (0x532b39). Without warp: point T0[0x529f], from 13107.2 to 16384 darkened with table 1, tile of the point. rand: random numbers of the scripts (0x5c5f2c).
void draw_dust(formats::Rgba& img, const Camera& cam, game::Starfield& field, const DustViewer& viewer, const formats::Palette& pal,
               const std::vector<uint8_t>& tables, const std::function<int()>& rand, TileUpdate* tiles = nullptr);

// Image bounds of a model like 0x585520: min/max of the image coordinates (rounded down to integers, 16.16 >> 16) of all vertices projected
// in front of the camera, not clipped to the image. Empty (max < min) if no point lies in front of the camera (initial values 0x584cb7).
struct ScreenExtent { int xmin = 0x7fffffff, xmax = int(0x80000000u), ymin = 0x7fffffff, ymax = int(0x80000000u); };
ScreenExtent projected_extent(const Camera& cam, const SceneModel& m);
// Pixel of a world point; empty behind the camera or outside the image.
std::optional<std::array<int, 2>> project_point(const Camera& cam, Vec3 world);
// Point routine 0x586aa0 (software path): rounded pixel ((x + 0x8000) >> 16 of the 16.16 projection 0x585520) and camera z;
// empty behind the camera or outside the image.
struct PointPixel { int x = 0, y = 0; double z = 0; };
std::optional<PointPixel> project_pixel(const Camera& cam, Vec3 world);

} // namespace sfa::render
