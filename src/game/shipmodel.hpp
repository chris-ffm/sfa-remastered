#pragma once
// Ship model: assemble the parts (LWO) after the scene `Animation:default:` of the SHP file.
#include "data/shipdef.hpp"
#include "formats/lwo.hpp"
#include "formats/lws.hpp"
#include "game/collision.hpp"

#include <array>
#include <functional>
#include <optional>
#include <string>

namespace sfa::game {

// Reads a file (path relative to the data folder, ignoring case); empty = not found.
using FileReader = std::function<std::vector<uint8_t>(const std::string& relpath)>;

// Assembled model of a ship in the given level of detail ("high", "medium", "low").
formats::Lwo build_ship_model(const data::ShipDef& def, const FileReader& read, const std::string& lod = "high");
// The same for any object directory (e.g. "objects/pl10") with the scene name from `Animation:default:`.
formats::Lwo build_scene_model(const std::string& dir, const std::string& scene, const FileReader& read, const std::string& lod = "high");
// Blowup detaching 0x529b13–0x529c55: the detached scene object `obj` is replaced by ships/<id>/<lod>/pieces1/<object file>
// (0x440d90/0x466410, Scale of the .SHP), with pivot +0x38, matrix +0x68 and position +0xbc of the object (0x57e5e0, 0x529bfa–0x529c42)
// under its parent node (0x57e590). Here as a new part at the end of the model (new object number, no zones of the .dmg).
// false = no file (original: empty object, 0x4664a3).
bool append_piece_model(formats::Lwo& model, const data::ShipDef& def, int obj, const FileReader& read, const std::string& lod = "high");
// 0x52a6c0: particle start of the replacement part just attached (surfaces from surf_base, polygons from poly_base): the first two surfaces named
// "ParticleStart"/"ParticleDir" (comparison of the first 13/11 characters 0x5a5590); only if two are found: the first corner of their
// first polygon as point index {start, direction} (points = ship space, uv_points = object space without Scale). The same surface twice
// leaves the other index unset in the original (stack leftover, checked in the data: does not occur), here 0.
std::optional<std::array<uint32_t, 2>> piece_particle_points(const formats::Lwo& model, size_t surf_base, size_t poly_base);
// Lists the files directly in a folder (paths relative to the data folder, as FileReader reads them).
using FileLister = std::function<std::vector<std::string>(const std::string& reldir)>;
// Blowup 0x529ca2–0x529e9d: number of debris pieces of the scene object `obj`: files ships/<id>/<lod>/pieces2/<object file up to the
// dot>/*.lwo, then *.lwb (%s/*.lw%c, 0x5cf254; list 0x50e890), counted only with ≥ 1 polygon (obj+0x34, 0x529de9); each flies
// through 0x52a340. −1 = no scene object (obj+0x114 = −1, e.g. a replacement part pieces1, 0x529c55): then the object itself flies (0x529eb5).
int debris_piece_count(const data::ShipDef& def, int obj, const FileLister& list, const FileReader& read, const std::string& lod = "high");
// The same pieces as meshes in the order of the flights: points · Scale (0x466410 → 0x57ce10), uv_points = file points.
std::vector<formats::Lwo> debris_piece_models(const data::ShipDef& def, int obj, const FileLister& list, const FileReader& read,
                                              const std::string& lod = "high");
// Replacement part pieces1 of the scene object obj as its own mesh (points · Scale, uv_points = file points); empty without a file.
formats::Lwo piece_model(const data::ShipDef& def, int obj, const FileReader& read, const std::string& lod = "high");
// Node of a scene object of the ship scene: rotation +0x68 = lws_key_matrix(hpb), position +0xbc = scale · pos, pivot +0x38 = scale · PivotPoint
// (like the assembled model after scale_model with the same factor, 0 = none); per scene object, empty without a scene.
struct PartNode { std::array<double, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1}; std::array<double, 3> pos{}, pivot{}; };
std::vector<PartNode> ship_part_nodes(const data::ShipDef& def, float scale, const FileReader& read, const std::string& lod = "high");

// Ray test against the model (ship space): nearest polygon hit on the segment from → to.
// Original 0x57d4d0/0x57d500: ray against the object tree (bounding sphere 0x57dc40, polygons 0x57e050), nearest hit;
// here geometrically equivalent through triangle fans (Möller-Trumbore), polygons with < 3 corners never hit.
struct RayHit { int poly = -1; double t = 0; };   // poly = index into Lwo::polys, t = share of the segment (0..1)
RayHit ray_hit_model(const formats::Lwo& m, const std::array<double, 3>& from, const std::array<double, 3>& to);

// Ray test of a model node like 0x57d500 → 0x57e050 (mode 3), all in float: origin o, direction d (normalised).
// Per polygon the plane from poly_normal and −(n · v0) (0x57bd70); |n · d| < 2^-16 → no hit (0x57e1e0, two-sided);
// t = −(n · o + e) / (n · d), valid from t ≥ 0; the smallest t wins (strictly smaller). Point in polygon (0x57e2a0) through
// quadrant winding in the plane without the normal component of largest magnitude. The bounding box test 0x57dc40 only cuts off rays
// that can hit no polygon and is left out. poly = −1 → no hit; t = distance along d.
RayHit ray_hit_polys(const formats::Lwo& m, const std::array<float, 3>& o, const std::array<float, 3>& d);
// Hit part of a polygon (part_poly_base/part_source) and conversion ship space → part space (inverse of part_xform · point_scale, 0x412130).
int model_poly_part(const formats::Lwo& m, int poly);
// Looks for the part in `dst_model` (level of detail ≥ 1, 0x529f80) that corresponds to part `src_part` from `src_model` (level of detail 0)
// through the path of child indices from the root (−1 = not found). Call before remove_model_subtree.
int find_matching_part(const formats::Lwo& src_model, int src_part, const formats::Lwo& dst_model);
// Applies frame `frame` of the scene `lws` to all scene parts of the assembled model that are not detached (0x4404d0 / 0x57c3b0).
void apply_lws_frame(formats::Lwo& model, const formats::Lws& lws, int frame);
std::array<float, 3> model_ship_to_part_local(const formats::Lwo& m, int part, const std::array<float, 3>& p);

// ship radius ship+0x3b0 = radius of the model node +0x30 (0x51337f, 0x515351), computed in 0x57be70 → 0x57c430:
// largest distance of a corner (in the space of the root object, 0x57c4c0 → 0x57c3b0) from the origin, over all parts.
// 0x57ce10: multiply all points (float) by the factor; radius and box anew afterwards (0x57c120/0x57c240 → model_radius/model_box).
// The ship calls it with the Scale of the .SHP (+0x3a8, 0x5183cc) for model and shield hull (0x514cd0, 0x514f7a–0x514fa4), only if ≠ 0 and ≠ 1.
void scale_model(formats::Lwo& m, float s);
double model_radius(const formats::Lwo& m);
// 0x57bea0: axis-parallel box over all points (start min = 1e6, max = −1e6, "<" or ">"), obj+0xe0/+0xec
Box model_box(const formats::Lwo& m);

// Orientation of an animation key (Lw.c 0x43f6b5–0x43f778): angle · 0x5a61d0 (π/180), M = Rz(b) · Ry(h) · Rx(p);
// Rx 0x57b2a0, Ry 0x57b310, Rz 0x57b380, product 0x57b090 (left times right). Row by row like render::Mat3.
std::array<double, 9> lws_key_matrix(const std::array<float, 3>& hpb);

// One rotation step of the viewer camera flight 0x47b310 → 0x47ad70 (double; the caller copies float in and back).
// C = camera matrix, T = matrix of the first animation object, d = view target − camera position, n = steps.
// normalise d (0x478280); A = 0x479620(C, d, 2) brings column 2 of C onto d; B = 0x479620(C, column 2 of T, 2), N = C · B;
// θ = atan2(c · N₁, c · N₀) with c = column 0 of T; R = 0x4788c0((0, 0, θ / n)); result (C · A) · R (0x478620).
std::array<double, 9> camera_turn_step(const std::array<double, 9>& c, const std::array<double, 9>& t,
                                       const std::array<double, 3>& d, int n);

// Arc flight of the viewer to the part animation, states 3 → 4 (0x4679bf–0x467c6c, 0x467c88–0x467da0), all float as in the original.
// Start: Ŝ = normalised(camera) (0x57ae10), P = T − (Ŝ·T)Ŝ normalised (0x57b210); P = 0 → P = normalised(T); Ŝ·P = −1 → P = rotation about
// normalised(1, 1, 0) by π/2 (0x57b600) times Ŝ (0x57aed0). Angle = acos(Ŝ·T̂) clamped to [−1, 1] (0x5a63a0/0x5a6398, 0x59837c),
// steps = ftol(angle · 9.549296) (0x5a63b0), step = π/30 (0x3dd67750), t = 0, distance = |camera|,
// increment = (|T| − distance) / (angle / step). |angle| < 1e−6 (0x5a63b8/0x5a63c0) → state 0 (false).
struct CameraFlight {
    std::array<float, 3> s{}, p{};
    float angle = 0, step = 0, t = 0, dist = 0, inc = 0;
    int steps = 0;
};
bool camera_flight_begin(CameraFlight& f, const std::array<float, 3>& cam, const std::array<float, 3>& target_pos);
// State 4 per frame: t + step > angle → state 0 (false, nothing changed). Otherwise only on the beat: camera = (cos t · Ŝ + sin t · P)
// · (distance += increment) (0x57ae90, 0x57b210), steps < 1 → 1, orientation = 0x47b310(orientation, camera, view target look, target matrix, steps),
// t += step, steps − 1. The distance 0x60269c is f.dist afterwards.
bool camera_flight_frame(CameraFlight& f, bool tick, std::array<float, 3>& cam, std::array<float, 9>& rot,
                         const std::array<double, 9>& target_rot, const std::array<float, 3>& look);

// Part animation of a resource (res+0x20): loaded separately per resource when the Resource line is read (0x518c9d → 0x43ec90, also for
// the same file), file ships/<id>/<name>.lws; if it is missing, log and res+0x20 = 0 (0x43ee5b). All ENT_*.LWS have only object 0, a
// null object = the camera; the port keeps only its frames. Frame +0x10, frame count +0x12 (0x43fb40). Apply frame 0x4404d0: object 0
// orientation +0x68 = lws_key_matrix(hpb), position +0xbc. The time flag +0xc bit 0 is set by 0x43fc23, 0x518cc0 (0x440c20(anim, 0)) clears it again.
struct ViewerClip {
    std::vector<std::array<float, 3>> pos;
    std::vector<std::array<double, 9>> rot;
    int frame = 0;
};
ViewerClip viewer_clip(const formats::Lws& l);   // empty (pos.empty()) without an object or frames
// frame step 0x440740 without the time flag (resource animation): one frame per call, +0x10 += dir; ≥ frame count → frame − 1, true;
// < 0 → 0, true; otherwise false. dir = 0 → false (0x440765).
bool clip_step(ViewerClip& c, int dir);

// Camera state of the viewer 0x467120 next to the state 0x6026cc (ViewerDrag::state): the active camera 0x602684 is either the free
// camera 0x6026dc (cam_clip = nullptr) or object 0 of a part animation (cam_clip); applying that animation sets the orientation.
// own_pos: position set freely (animation, flight); otherwise −distance · column 2 like after 0x466eb0. sel = 0x61a9d8 (list index, −1 none),
// res = 0x60272c (resource flown to, −1 = 0).
struct ViewerAnim {
    ViewerClip* clip = nullptr;       // 0x602724
    ViewerClip* cam_clip = nullptr;
    bool own_pos = false;
    std::array<float, 3> pos{};
    int sel = -1, res = -1;
    int recolor = -1;                 // 0x468050(0x60272c): recolour this resource (list index), Engine::viewer_tint clears it
    CameraFlight flight;              // 0x6026e8 ff.
    std::array<double, 9> target{};   // 0x6026a0: position of object 0 in the first frame of the new animation
};
// States 0–4, 7–9 (jump table 0x467fc4, by head, drag and click; 5/6 in Engine::viewer_drag). list: part animation per
// list entry (nullptr = res+0x20 empty), nullptr = no list. rot = camera orientation, dist = 0x60269c (absolute), rate = 0x6026e4/0x602744.
// View target of the flight = model object 0x6026fc +0xbc: clone 0x57ca70 of the model template, in the port the origin. 0x468050 (colouring of the
// zones) notes recolor (state 1 0x46780f, 7 0x467f5c, 8 0x467f82). Returns = new state.
// 0x4670a0 (helm 0x4149a3): part animation c without a flight to its last frame (+0x10 = frame count − 1), object 0 active camera, apply,
// 0x60269c = |position|, 0x602724 = c; the caller sets state 8 (0x467103). 0x60272c and the old animation stay. false = no
// animation (res+0x20 = 0, 0x4670b9): nothing changed.
bool viewer_anim_jump(ViewerAnim& a, ViewerClip* c, std::array<double, 9>& rot, double& dist);
// State 5 on the beat (0x467db9–0x467ddd): if the animation still runs backwards (0x440740(−1) without end), apply and true (state stays).
bool viewer_anim_rewind(ViewerAnim& a, std::array<double, 9>& rot);
int viewer_anim_step(ViewerAnim& a, int state, const std::vector<ViewerClip*>* list, bool tick, std::array<double, 9>& rot,
                     double& dist, int& rate_x, int& rate_y);

} // namespace sfa::game
