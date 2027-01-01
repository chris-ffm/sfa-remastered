// 3D view: scene, space picture, cockpit
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "game/ai_steer.hpp"
#include "game/combat.hpp"
#include "game/orbit.hpp"
#include "game/power.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"
#include "render/raster.hpp"
#include "render/text.hpp"

namespace sfa::engine {

// space colour: not the script value but the entry of the palette index in the hi colour table 0x61b3b0, widened to 8 bits (0x5773c8–0x577488);
// that is how it goes to Direct3D as fog colour.
formats::Rgb Engine::fog_color() const {
    if (space_rgb5_ == 0) return {0, 0, 0};
    const formats::Rgb c = hud_rgb((space_rgb5_ >> 10) & 31, (space_rgb5_ >> 5) & 31, space_rgb5_ & 31);
    return {uint8_t(c.r & 0xf8), uint8_t(c.g & 0xfc), uint8_t(c.b & 0xf8)};
}

// 0x538080–0x5380ba: with a space colour fog on (2..4000, colour from spacesetcolor)
render::SceneLight::Fog Engine::space_fog() const {
    if (space_rgb5_ == 0) return {};
    const formats::Rgb c = fog_color();
    return {true, {c.r, c.g, c.b}, 4000.f, 192.f / 255.f};
}

// background: the same colour as fraction c/255 ([0x5a82fc], 0x5774c9 → 0x58b4d0), rounded to RGB565 by Direct3D. Measured (Wine 2026-12-23,
// original picture): index 190 → (0,8,99), index 218 → (33,45,156), so blue 19 instead of 20 from the table.
formats::Rgb Engine::space_color() const {
    const formats::Rgb c = fog_color();
    auto q = [](int v, int m) { const int n = int(std::lround(v / 255.0 * m)); return uint8_t(std::lround(n * 255.0 / m)); };
    return {q(c.r, 31), q(c.g, 63), q(c.b, 31)};
}

// sensor noise in the nebula (0x4450f7–0x4451e6 → 0x50fb30, mask 0x10, period 0 → 0x5100f0): with the switch [0x5cd770] set, only if the
// camera is attached to the player ship (0x46fcb0). Strength s = effectiveness of the sensors · (0.25 + drift + 0..0.15). Every third line; per pixel a
// draw & 3 (s > 0.33) or & 7, values > 2 set a grey tone (table 0x603c90 from 0x526be3). img = nullptr: only follow random and drift.
void Engine::nebula_noise(const ShipInst& sh, int w, int h, formats::Rgba* img) const {
    if (!space_switch_) return;
    const int sr = sh.power.find("sensors");   // ship+0x34c
    if (sr < 0) return;
    auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    const float base = float(double(rnd()) * double(4.5777765080856625e-06f) + double(nebula_drift_) + 0.25);   // with the drift before the step
    nebula_drift_ = nebula_step_ + nebula_drift_;
    if (nebula_drift_ >= 0.25f) { nebula_drift_ = 0.25f; nebula_step_ = -0.005f; }
    else if (nebula_drift_ <= 0.f) { nebula_drift_ = 0.f; nebula_step_ = 0.005f; }
    const float s = float(game::power_efficiency(sh.power, sr) * double(base));
    if (double(s) > 0.66) return;
    if (!sh.nebula_noise) {   // [ship+0x404] = −1: trigger with probability 1 − 1.333 · s, after that permanent (period 0)
        const int thr = int((1.0 + double(s) * double(-1.3333333730697632f)) * 32767.0);
        if (thr <= 0 || rnd() >= thr) return;
        sh.nebula_noise = true;
    }
    const int mask = double(s) > 0.33 ? 3 : 7;
    for (int i = 0; i < 8; ++i) rnd();   // 0x50fcf8: eight line offsets, unused here
    std::array<formats::Rgb, 8> col{};
    for (int k = 0; k < 8; ++k) col[size_t(k)] = pal_color(shade_index(hud_index(31, 31, 31), ((k - 7) * 0x10000 / 7 + 0x10000) >> 9));
    for (int y = 0; y < h; y += 3)
        for (int x = 0; x < w; ++x) {
            const int k = rnd() & mask;
            if (k <= 2 || !img) continue;
            uint8_t* d = &img->data[(size_t(y) * size_t(img->width) + size_t(x)) * 4];
            d[0] = col[size_t(k)].r; d[1] = col[size_t(k)].g; d[2] = col[size_t(k)].b;
        }
    if (img) cockpit_view_.tiles.mark_overlay(0, 0, w - 1, h - 1);   // 0x579020: mark the whole area in the overlay
}

// space light of the flight start 0x4435a0: 0x582510(0.75, 743, −1296, 875) → direction to the light −position/|position| (0x57aeb0, fixed in the world),
// ambient 0.5 (0x4435d6), specular by setting "specular" (bit 0x1, 0x44361f → 0x582160); no depth fog (render-light.md).
render::SceneLight space_light(uint32_t option_flags, const std::vector<uint8_t>& tables, const formats::Palette& pal, const std::array<uint8_t, 256>& valid) {
    render::SceneLight light;
    light.set.ambient = 0.5f;
    light.set.specular = (option_flags & 0x1) != 0;
    render::Light sun;
    sun.strength = 0.75f;
    const float len = std::sqrt(743.0f * 743.0f + 1296.0f * 1296.0f + 875.0f * 875.0f);
    sun.dir = {-743.0f / len, 1296.0f / len, -875.0f / len};
    light.set.lights.push_back(sun);
    light.tables = &tables;
    light.palette = &pal;
    light.valid = &valid;
    return light;
}

game::Vec3 sun_light_dir(const game::Vec3& obj, const game::Vec3& sun) {
    const game::Vec3 d{sun[0] - obj[0], sun[1] - obj[1], sun[2] - obj[2]};
    const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l == 0) return {0, 0, 0};   // 0x57ae10 leaves the zero vector (gdb: +0xc = −0)
    return {d[0] / l, d[1] / l, d[2] / l};
}

void Engine::render_scene_into(formats::Rgba& img, const render::Camera& cam, const ShipInst& sh, bool include_own, render::TileUpdate* tiles,
                               std::vector<float>* depth, const ShipInst* cam_parent, bool draw_reticles) const {
    const SceneDesc d = describe_scene(cam, sh, include_own, cam_parent, draw_reticles);
    render::render_scene(img, cam, d.models, &d.light, tiles, d.sprites, depth, d.particles);
}

Engine::SceneDesc Engine::describe_scene(const render::Camera& cam, const ShipInst& sh, bool include_own, const ShipInst* cam_parent,
                                         bool draw_reticles) const {
    SceneDesc desc;
    std::vector<render::SceneModel>& models = desc.models;
    // celestial bodies are objects (0x534efc): model from objects/<dir> (0x469d10), texture of the model replaced by planets/<name>
    // (0x4068c0/0x5799b0 → model+0x80), position from body+0x8/+0xc/+0x10 (0x57d090); light: body tick 0x468420 (from 0x468773) calls
    // 0x440670 (0x468620) and then draws body and ring without setting the light again (gdb 2026-11-28, S1222) → body − sun as for
    // ships, the sun itself zero direction. Open: feature +0x4c 0x80000000 (no reader found). No
    // body tilt: 0x57b430/0x57b4a0 with +0x20/+0x24 only tilt the orbit plane (0x5350c8). Haze and corona: ring crna per body (game/corona, Engine::step_coronas).
    // sun = first object of kind 4 ([0x603d70] from 0x4683a0(0, 4), 0x5357cf)
    const data::Body* sun = nullptr;
    if (const data::StarSystem* sys = const_cast<Engine*>(this)->system(sh.system))
        for (const auto& b : sys->bodies) if (b.kind == data::BodyKind::Sun) { sun = &b; break; }
    // without a sun 0x440670 sets no light (0x4406a0): the last set direction applies (space_light_dir_), also from the previous system.
    // With a sun it is set last by the body loop 0x468720 at the end of the list: haze rings (kind 8) are appended at the back (0x468e31), so the ring of the last
    // planet with haze (0x536d70), otherwise the ring of the sun (position equal to the sun → zero direction; gdb S1022/S1222). 0x5370c0 only checks the system, not the view.
    if (sun) {
        space_light_dir_ = game::Vec3{0, 0, 0};
        for (const auto& b : const_cast<Engine*>(this)->system(sh.system)->bodies)
            if (b.kind == data::BodyKind::Planet && game::body_has_haze(b.texture()))
                space_light_dir_ = sun_light_dir({b.pos[0], b.pos[1], b.pos[2]}, {sun->pos[0], sun->pos[1], sun->pos[2]});
    }
    if (const data::StarSystem* sys = const_cast<Engine*>(this)->system(sh.system)) {
        for (const auto& b : sys->bodies) {
            if (b.kind == data::BodyKind::Belt) continue;
            const std::optional<game::Vec3> body_light = sun ? std::optional<game::Vec3>(sun_light_dir({b.pos[0], b.pos[1], b.pos[2]}, {sun->pos[0], sun->pos[1], sun->pos[2]})) : space_light_dir_;
            const formats::Lwo& mesh = const_cast<Engine*>(this)->body_mesh(b);
            if (mesh.points.empty()) continue;
            // texture from body+0x2c & 0xff through the name table [0x6068a4] (0x534ec1): 0–6 = sun1–sun7, from 8 = pltxt(t−7) (0x533652–0x5336d3)
            const int t = b.texture();
            const std::string key = t < 8 ? "sun" + std::to_string(t + 1) : "pltxt" + std::to_string(t - 7), slot = (expansion_on_ ? "planet6/" : "planet/") + key;   // the expansion has other planet pictures
            auto it = const_cast<Engine*>(this)->textures_.find(slot);
            if (it == textures_.end()) {
                std::string path = find("planets/" + key + "/planetxt.pcx");
                if (!path.empty()) { try { it = const_cast<Engine*>(this)->textures_.emplace(slot, formats::read_pcx(formats::read_file(path))).first; } catch (...) {} }
            }
            const formats::Indexed* tex = it != textures_.end() ? &it->second : nullptr;
            render::SceneModel mdl;
            mdl.mesh = &mesh; mdl.pos = {b.pos[0], b.pos[1], b.pos[2]};
            // node angles +0x98…+0xa0 stay 0 (0x57cf10 only on the ring); +0x68 is set by the orbit controller for bodies with a reference body
            // (0x483b34, game::body_spin), otherwise identity (sun)
            if (b.parent >= 0) mdl.rot = game::body_spin(double(game::stardate(now_)));
            mdl.tex = [tex](const std::string&) { return tex; };
            mdl.light_dir = body_light;
            if (b.kind == data::BodyKind::Sun) {   // 0x535423: +0x50 = 1 → 0x468620 draws without light; 0x535434: self illumination (node +0xfc) 1.0
                mdl.unlit = true;
                mdl.point_light.assign(mesh.points.size(), 1.0f);
            }
            desc.bodies.push_back({models.size(), b.name, t, b.kind == data::BodyKind::Sun});
            models.push_back(std::move(mdl));
            // ring (0x57d4a0 with camera 0x46fc90 → 0x57d400(2, 1, 0, −1)): position = body; turned from the previous ring position first around its own
            // y, then around its own x axis until z points to the camera. No roll step, the camera up does not enter.
            const auto cs = corona_system_ == sh.system ? coronas_.find(b.name) : coronas_.end();
            if (cs == coronas_.end()) continue;
            const formats::Lwo& ring = const_cast<Engine*>(this)->corona_mesh();
            const bool is_sun = b.kind == data::BodyKind::Sun;
            const std::array<int, 3> c5 = is_sun ? game::corona_rgb5(t) : game::kHazeRgb5;
            render::SceneModel rm;
            rm.mesh = &ring; rm.pos = {b.pos[0], b.pos[1], b.pos[2]};
            rm.scale = (is_sun ? game::kCoronaScale : game::kHazeScale) * const_cast<Engine*>(this)->body_model_radius(b);
            if (!is_sun || cs->second.aim_due) {
                game::point_axes(cs->second.rot, rm.pos, cam.pos, 2, 1, 0, -1);
                cs->second.aim_due = false;
            }
            const auto& m = cs->second.rot;
            const game::Vec3 x{m[0], m[3], m[6]}, y{m[1], m[4], m[7]}, z{m[2], m[5], m[8]};
            // +0x44 = +0x68 · Rz(rotation) (0x57cf40/0x57b090): the ring rotates in its plane
            const double ca = std::cos(double(cs->second.spin)), sa = std::sin(double(cs->second.spin));
            const game::Vec3 xr{x[0] * ca + y[0] * sa, x[1] * ca + y[1] * sa, x[2] * ca + y[2] * sa};
            const game::Vec3 yr{y[0] * ca - x[0] * sa, y[1] * ca - x[1] * sa, y[2] * ca - x[2] * sa};
            rm.rot = {xr[0], yr[0], z[0], xr[1], yr[1], z[1], xr[2], yr[2], z[2]};
            rm.poly_color.assign(ring.polys.size(), {uint8_t(c5[0] << 3), uint8_t(c5[1] << 3), uint8_t(c5[2] << 3)});
            rm.point_light = cs->second.light;
            rm.unlit = true;   // 0x535313/0x53560d: +0x50 = 1 → only the supplement per point, no sunlight (0x468620, 0x585245)
            models.push_back(std::move(rm));
        }
    }
    // sunlight per ship/object (0x440670, proven by gdb 2026-11-28): sun = first object of kind 4 ([0x603d70] from 0x4683a0(0, 4),
    // 0x5357cf); if there is one, 0x440d70 sets the position of the space light [0x5f9f14] to object − sun (0x4406a2–0x4406e1), direction
    // −position normalised (0x582750 → 0x57aeb0/0x57ae10). Without a sun the last direction stays (space_light_dir_). Beams compute no light (SceneModel::unlit).
    auto make_tex = [this](const std::string& id) {
        return [this, id](const std::string& name) -> const formats::Indexed* {
            std::string key = id + "/" + lower(name);
            auto it = const_cast<Engine*>(this)->textures_.find(key);
            if (it != textures_.end()) return &it->second;
            std::string p = find(id + "/texture/" + name);
            if (p.empty()) return nullptr;
            try { return &const_cast<Engine*>(this)->textures_.emplace(key, formats::read_pcx(formats::read_file(p))).first->second; } catch (...) { return nullptr; }
        };
    };
    decltype(render::SceneModel::light_dir) last_light = space_light_dir_;   // space light after the last drawn ship (gdb 2026-11-30: [obj+0x50]=0 via 0x586270 without 0x440670)
    for (size_t k = 0; k < ships_.size(); ++k) {
        const ShipInst& o = ships_[k];
        const bool object = !o.object_dir.empty();   // loadobject: object list, hidden/!alive only as exclusion from the ship list
        if (o.system != sh.system || o.deleted || (!object && (!(o.combat.alive || o.combat.dying) || o.hidden))) continue;
        if ((!include_own && &o == &sh) || &o == cam_parent) continue;
        const std::string id = object ? lower(o.object_dir) : "ships/" + lower(o.def.id);
        const formats::Lwo* ship_mesh = &o.model;
        if (!object && !o.lods.empty()) {   // 0x523e70–0x523ec2: largest detail level with min_dist ≤ camera distance
            const double dx = o.flight.pos[0] - cam.pos[0], dy = o.flight.pos[1] - cam.pos[1], dz = o.flight.pos[2] - cam.pos[2];
            const float dist = float(std::sqrt(dx * dx + dy * dy + dz * dz));
            for (size_t li = o.lods.size(); li-- > 0;)
                if (o.lods[li].min_dist <= dist && !o.lods[li].model.points.empty()) { ship_mesh = &o.lods[li].model; break; }
        }
        if (!(o.cloak & 4) && !ship_mesh->points.empty()) {   // node flag +0x108 bit 0 (0x57d3e0 in 0x51e8b0, 0x57d3f0 in 0x51e810): 0x584c93 draws nothing
            render::SceneModel mdl;
            mdl.mesh = ship_mesh; mdl.pos = o.flight.pos; mdl.rot = o.flight.rot; mdl.scale = 1;
            mdl.light_dir = sun ? std::optional<game::Vec3>(sun_light_dir(o.flight.pos, {sun->pos[0], sun->pos[1], sun->pos[2]})) : space_light_dir_;
            mdl.opacity = o.cloak_alpha;   // node+0xf8 (0x57d3c0/0x57d3a0)
            mdl.tex = make_tex(id);
            last_light = mdl.light_dir;
            models.push_back(std::move(mdl));
            // 0x524180: afterimages at the jump, for towed ships also during
            // the approach of their tower. 0x523fe3 takes the last detail level for this.
            const auto own_warp = warp_seqs_.find(int(k));
            const auto tow_warp = warp_seqs_.find(o.combat.tractored_by);
            const bool departing = own_warp != warp_seqs_.end() && own_warp->second.phase == WarpSeq::Out;
            const bool towed = tow_warp != warp_seqs_.end() && (tow_warp->second.phase == WarpSeq::Out ||
                               (tow_warp->second.phase == WarpSeq::In && int(k) != player_));
            if (departing || towed) {
                render::SceneModel trail = models.back();
                if (!o.lods.empty() && !o.lods.back().model.points.empty()) trail.mesh = &o.lods.back().model;
                trail.force_transparent = true;   // drawing switch 8 → draw kind 5 (0x584d17)
                trail.opacity = 0.9f;
                for (size_t i = 0; i < 3; ++i) {   // 0x5240e2: oldest position first
                    trail.pos = o.hist_pos[i];
                    trail.rot = i == 0 ? o.oldest_rot : o.hist_rot[i - 1];
                    if (sun) trail.light_dir = sun_light_dir(trail.pos, {sun->pos[0], sun->pos[1], sun->pos[2]});
                    models.push_back(trail);
                    trail.opacity -= 0.3f;
                }
            }
        }
        // shield flashes (0x523fc9 → 0x50f070): also while cloaked with an active hit (+8 ≠ 0), unlit (edx = 3), all faces transparent (0x50f1b0)
        if (!object && o.shield_flash && !o.shield_flash->flashes.empty() && !o.shield_model.points.empty()) {
            render::SceneModel sm;
            sm.mesh = &o.shield_model; sm.pos = o.flight.pos; sm.rot = o.flight.rot; sm.scale = 1;
            sm.unlit = true; sm.force_transparent = true;
            sm.point_light = o.shield_flash->intensity;
            sm.poly_hidden = o.shield_flash->poly_hidden;
            models.push_back(std::move(sm));
        }
    }
    // flight debris (object list kind 0, 0x468720 → 0x586270): rotation red · spin around the point mean, textures of the ship
    for (const auto& d : debris_) {
        if (d.system != sh.system) continue;
        render::SceneModel mdl;
        mdl.mesh = &d.piece.mesh; mdl.pos = game::debris_draw_pos(d.piece); mdl.rot = game::debris_draw_rot(d.piece); mdl.scale = 1;
        mdl.light_dir = last_light;
        mdl.tex = make_tex(d.tex_id);
        models.push_back(std::move(mdl));
    }
    // phaser beams: PHASER1.LWO (tip of length 400 in z) at the beam start in beam direction; after a hit
    // points with z > length to z = length (0x46f410 with length = t for both arguments, x and y stay)
    std::deque<formats::Lwo>& beam_meshes = desc.meshes;
    for (const auto& bm : beams_) {
        if (bm.system != sh.system || !beam_loaded_) continue;
        const game::Vec3 st = bm.start, d = bm.dir;
        formats::Lwo m = beam_base_;
        for (auto& p : m.points) if (p[2] > float(bm.len)) p[2] = float(bm.len);
        for (auto& sf : m.surfaces) if (sf.name == "phaserSur") sf.color = bm.color;
        beam_meshes.push_back(std::move(m));
        render::SceneModel mdl;
        mdl.mesh = &beam_meshes.back(); mdl.pos = st;
        game::Vec3 up{0, 1, 0};
        if (std::fabs(d[1]) > 0.99) up = {1, 0, 0};
        game::Vec3 rt{up[1] * d[2] - up[2] * d[1], up[2] * d[0] - up[0] * d[2], up[0] * d[1] - up[1] * d[0]};
        const double rl = std::sqrt(rt[0] * rt[0] + rt[1] * rt[1] + rt[2] * rt[2]);
        for (auto& v : rt) v /= rl;
        const game::Vec3 u{d[1] * rt[2] - d[2] * rt[1], d[2] * rt[0] - d[0] * rt[2], d[0] * rt[1] - d[1] * rt[0]};
        mdl.rot = {rt[0], u[0], d[0], rt[1], u[1], d[1], rt[2], u[2], d[2]};
        mdl.unlit = true;   // 0x46ed08: 0x586270(node, 1)
        models.push_back(std::move(mdl));
    }
    // tractor beams (0x53e990 → 0x53ec20): mesh 0x586270(node, 1), only if the tower is not hidden (+0x1cc & 0x400000);
    // all polygons in the disable colour of the tower (+0x141, 0x53e660), light supplement per point (+0x24)
    std::deque<formats::Lwo>& tractor_meshes = desc.meshes;
    for (const auto& tb : tractor_beams_) {
        const ShipInst& o = ships_[size_t(tb.own)];
        if (o.system != sh.system || o.hidden) continue;
        formats::Lwo m = tractor_base_;
        for (size_t i = 0; i < m.points.size() && i < tb.fx.points.size(); ++i) m.points[i] = tb.fx.points[i];
        tractor_meshes.push_back(std::move(m));
        render::SceneModel mdl;
        mdl.mesh = &tractor_meshes.back(); mdl.pos = tb.pos; mdl.rot = tb.rot;
        mdl.poly_color.assign(tractor_base_.polys.size(), beam_color(o.def.phaser_color, true));
        mdl.point_light = tb.fx.light;
        mdl.unlit = true;   // 0x53ec38: 0x586270(node, 1)
        models.push_back(std::move(mdl));
    }
    render::SceneLight& light = desc.light;
    light = space_light(opts_.flags, pal_tables_, pal_, pal_valid_);
    light.fog = space_fog();
    // beam lights (0x46f9cf–0x46fa25): per beam a point light 0.99 at the tip (beam+0x24, range 128, follows the tip 0x46eb65)
    // and at the start (beam+0x28, range 64), colour byte = beam colour (0x582620). Hit lights (0x411e90–0x411ec0): fading by 0.075,
    // range 128, colour from the gradient 0x5eed70 (T0 of the RGB555 values), position = hit point carried along with the ship (0x411f50).
    // The light list is global (all systems) and newest first (0x582510): creation order descending, per beam start before tip,
    // the space light last. Beam lights end with the beam (0x46ebb0).
    auto hit_pos = [&](const HitLight& hl) {   // 0x411f50; without a node: world position (0x412036)
        const auto p = hl.ship >= 0 ? ship_to_world(ships_[size_t(hl.ship)], hl.local) : hl.local;
        return game::Vec3{double(p[0]), double(p[1]), double(p[2])};
    };
    if (pal_tables_.size() >= 32768) {
        static constexpr uint16_t kHitGradient[8] = {0x7c20, 0x7c41, 0x7dc3, 0x7e85, 0x7f28, 0x7fc8, 0x7fd0, 0x7ff8};
        std::vector<std::pair<uint64_t, render::Light>> extra;
        auto point = [&](uint64_t serial, const game::Vec3& p, int range, float strength, uint8_t ci) {
            render::Light l; l.point = true; l.pos = {float(p[0]), float(p[1]), float(p[2])}; l.range = range; l.strength = strength; l.color = ci;
            extra.emplace_back(serial, l);
        };
        for (auto it = beams_.rbegin(); it != beams_.rend(); ++it) {
            const uint8_t ci = pal_tables_[size_t((it->color[0] >> 3) << 10 | (it->color[1] >> 3) << 5 | (it->color[2] >> 3))];
            if (it->start_light) point(it->light_serial, it->start, 0x40, 0.99f, ci);
            point(it->light_serial, it->tip, 0x80, 0.99f, ci);
        }
        for (const auto& hl : hit_lights_) {
            if (hl.strength == 0.0f) continue;   // off (0x582814)
            point(hl.light_serial, hit_pos(hl), 0x80, hl.strength, pal_tables_[kHitGradient[hl.counter]]);
        }
        std::stable_sort(extra.begin(), extra.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        std::vector<render::Light> ls;
        for (const auto& e : extra) ls.push_back(e.second);
        light.set.lights.insert(light.set.lights.begin(), ls.begin(), ls.end());
    }
    std::vector<render::SceneSprite>& sprites = desc.sprites;   // 0x412060: explosion pictures, newest first
    for (const auto& hl : hit_lights_)
        if (const auto* tex = explosion_texture(hl)) {
            const float scale = game::kExplosionFrameScale * hl.size;
            sprites.push_back({hit_pos(hl), float(tex->width) * scale, float(tex->height) * scale, tex, false, 0, render::SpriteKind::Explosion});
        }
    // warp flash 0x53f500 (right after 0x412060, 0x44507c) → 0x57eec0 with switch 0x2000 (0x582100(…, 0) in 0x53f280): fixed
    // screen size = image dimensions (64 × 128), visibility check with the same dimension in world units, depth offset 0 (0x53f52f). Under Direct3D
    // 0x57f680 draws through 0x580660 (gdb 2026-11-30: [0x5d3e70] = 1, [0x614d78] = 4) like the tinted explosions: gradient of the colour
    // [0x62b6ef] = index of (0, 0, 31) (0x53f631). The second pass 0x4450d7 runs into nothing after the end of the scene ([0x5d3e70] = 0).
    for (const auto& f : warp_flashes_) {
        if (f.fresh || f.system != sh.system) continue;
        char nm[24];
        std::snprintf(nm, sizeof nm, "warp%02d", f.frame + 1);
        const std::string key = std::string(nm) + "#" + std::to_string(pal_gen_);
        auto it = explosion_textures_.find(key);
        if (it == explosion_textures_.end()) {
            const std::string path = find(std::string("gfx/") + nm + ".pcx");
            if (path.empty()) continue;
            it = explosion_textures_.emplace(key, render::sprite_texture_tinted(formats::read_pcx(formats::read_file(path)), hud_rgb(0, 0, 31))).first;
        }
        sprites.push_back({f.pos, float(it->second.width), float(it->second.height), &it->second, true, 0, render::SpriteKind::WarpFlash});
    }
    // torpedoes 0x52efc0 (right after the flash, 0x445081): sector shown (0x5370c0), then 0x57eea0 → 0x57eec0 with scale 1. Images
    // GFX/PHOTONnn.PCX or PLASMAnn.PCX (10 images, 0x52d720 "%s%02d.gfx") with factor 0.25 (0x52d77b → 0x446c90 → 0x57ed40): world size
    // PHOTON 16, PLASMA 32. Under Direct3D through 0x580660 (gdb 2026-11-30, mission 1 on red: [0x5d3e70] = 1, [0x614d78] = 4) as a gradient
    // of the colour +0x98 (0x52e23b → 0x57f570; Enterprise "red" → hi colour 0xf800), depth test like the explosions.
    std::vector<game::Vec3> flare_pts;
    for (const auto& t : torpedoes_) {
        if (ships_[size_t(t.owner)].system != sh.system) continue;
        char nm[24];
        std::snprintf(nm, sizeof nm, "%s%02d", t.plasma ? "plasma" : "photon", t.frame + 1);   // frame +0x10 (0x57ede0); file 01 = frame 0
        const std::string key = std::string(nm) + "#" + std::to_string(t.color5[0]) + "," + std::to_string(t.color5[1]) + "," +
                                std::to_string(t.color5[2]) + "#" + std::to_string(pal_gen_);
        auto it = explosion_textures_.find(key);
        if (it == explosion_textures_.end()) {
            const std::string path = find(std::string("gfx/") + nm + ".pcx");
            if (path.empty()) continue;
            it = explosion_textures_.emplace(key, render::sprite_texture_tinted(formats::read_pcx(formats::read_file(path)),
                                                                                hud_rgb(t.color5[0], t.color5[1], t.color5[2]))).first;
        }
        sprites.push_back({t.pos, float(it->second.width) * 0.25f, float(it->second.height) * 0.25f, &it->second, false, 0, render::SpriteKind::Torpedo});
        // list 0x605448 (0x52f01b → 0x537e90, at most 8): only drawn torpedoes whose shooter is not in the camera chain (0x46fcb0)
        render::SpriteRect r;
        double dz = 0;
        if (flare_pts.size() < 8 && (!cam_parent || &ships_[size_t(t.owner)] != cam_parent) && render::sprite_rect(cam, sprites.back(), r, dz)) {
            const double d[3] = {t.pos[0] - cam.pos[0], t.pos[1] - cam.pos[1], t.pos[2] - cam.pos[2]};   // camera position 0x582120
            flare_pts.push_back({cam.rot[0] * d[0] + cam.rot[3] * d[1] + cam.rot[6] * d[2], cam.rot[1] * d[0] + cam.rot[4] * d[1] + cam.rot[7] * d[2],
                                 cam.rot[2] * d[0] + cam.rot[5] * d[1] + cam.rot[8] * d[2]});
        }
    }
    // lens flares 0x537ee0, drawn in the first call 0x4450c8 after the torpedoes (gdb 2026-11-30: per torpedo 4 × 0x580660 with
    // [0x5d3e70] = 1; the second 0x4450eb runs into nothing after the end of the scene and empties the list). Option 0x40 (lensflare), not with
    // a set space colour ([0x603d50], 0x538130). FLARE1–4 (0x537db0: size 1, colour [0x62d3d4] = RGB555 (7,8,4), FLARE4 [0x62c75c] =
    // (4,4,12)) at lens_flare_points, back with rotation and position of the chain root (0x46fc90, +0x68/+0xbc; on the bridge that is the ship,
    // not the offset camera), depth brought forward by 0/1/2/3 (0x538006 → 0x57eea0).
    if ((opts_.flags & 0x40) && !space_switch_) {
        game::Vec3 rpos = cam.pos;
        game::Mat3 rrot = cam.rot;
        if (cam_parent) {
            rpos = {cam_parent->flight.pos[0], cam_parent->flight.pos[1], cam_parent->flight.pos[2]};
            for (size_t i = 0; i < 9; ++i) rrot[i] = cam_parent->flight.rot[i];
        }
        for (const auto& p : flare_pts) {
            const auto q = render::lens_flare_points(p);
            for (size_t i = 0; i < 4; ++i) {
                const std::string key = "flare" + std::to_string(i + 1) + "#" + std::to_string(pal_gen_);
                auto it = explosion_textures_.find(key);
                if (it == explosion_textures_.end()) {
                    const std::string path = find("gfx/flare" + std::to_string(i + 1) + ".pcx");
                    if (path.empty()) continue;
                    it = explosion_textures_.emplace(key, render::sprite_texture_tinted(formats::read_pcx(formats::read_file(path)),
                                                                                        i < 3 ? hud_rgb(7, 8, 4) : hud_rgb(4, 4, 12))).first;
                }
                game::Vec3 w;
                for (size_t k = 0; k < 3; ++k) w[k] = rrot[k * 3] * q[i][0] + rrot[k * 3 + 1] * q[i][1] + rrot[k * 3 + 2] * q[i][2] + rpos[k];   // 0x57aed0, 0x57ae70
                sprites.push_back({w, float(it->second.width), float(it->second.height), &it->second, false, float(i), render::SpriteKind::LensFlare});
            }
        }
    }
    std::vector<render::ScenePixel>& particles = desc.particles;   // 0x4700d0 (0x445070 before the explosion images 0x412060)
    for (const auto& p : particles_.particles) {
        if (p.system != sh.system) continue;
        const auto px = render::project_pixel(cam, {p.pos[0], p.pos[1], p.pos[2]});
        if (!px) continue;
        particles.push_back({px->x, px->y, px->z, pal_color(shade_index(shade_index(p.color, game::particle_shade(p)), game::particle_fog_level(px->z, space_switch_)))});
    }
    // lead markers PHLK/PTLK (0x522ec4–0x522fad → 0x523d58–0x523da7): target = active ship, targeting mode active, weapon on the grid, point from 0x4f6ff0
    if (draw_reticles && sh.combat.target >= 0 && size_t(sh.combat.target) < ships_.size()) {
        const ShipInst& tg = ships_[size_t(sh.combat.target)];
        if (&tg != &sh && tg.system == sh.system && !tg.deleted && tg.object_dir.empty() && !tg.def.id.empty() && tg.combat.alive && !tg.hidden && !(tg.cloak & 4)) {
            for (const bool photon : {false, true}) {
                if (!(photon ? sh.combat.aim_photon : sh.combat.aim_phaser)) continue;
                const int wr = sh.power.find(photon ? sh.def.secondary_name : sh.def.primary_name);
                if (wr < 0 || !sh.power.res[size_t(wr)].online) continue;
                const std::optional<game::Vec3> pt = weapon_lead_point(sh, tg, photon);
                if (!pt) continue;
                const int nframes = photon ? 9 : 7;
                const int fr = int((now_ * 15u / 1000u) % uint32_t(nframes)) + 1;   // 15 fps (0x57edf0 / [0x57f5c9])
                char nm[24];
                std::snprintf(nm, sizeof nm, "%s%04d", photon ? "ptlk" : "phlk", fr);
                const std::string key = std::string(nm) + "#" + std::to_string(pal_gen_);
                auto it = explosion_textures_.find(key);
                if (it == explosion_textures_.end()) {
                    const std::string path = find(std::string("gfx/") + nm + ".pcx");
                    if (path.empty()) continue;
                    const formats::Indexed pcx = formats::read_pcx(formats::read_file(path));
                    it = explosion_textures_.emplace(key, render::sprite_texture_opaque(pcx, formats::palette_remap(pcx.palette, pal_tables_), pal_)).first;
                }
                sprites.push_back({*pt, float(it->second.width), float(it->second.height), &it->second, true});
            }
        }
    }
    return desc;
}

// stars 0x5324d0: count [0x6068a8] 100 with option 0x4 (0x46e1a0(4)), otherwise 200; type 4 only with [0x606b4c], which 0x538050 sets with colour 0
// and clears with a space colour (so the opposite of space_switch_).
void Engine::advance_stars(const render::Camera& cam) const {
    // same projection for twinkling, dust and random sequence, without pixel output.
    formats::Rgba viewport{cam.width, cam.height, {}};
    draw_stars(viewport, cam);
}

const formats::Indexed* Engine::galaxy_texture(const std::string& galaxy, const formats::Lwo& mesh) const {
    if (mesh.surfaces.empty()) return nullptr;
    const std::string base = mesh.surfaces[0].texture_base();   // CARTWHE1.iff, in the folder as .PCX
    const std::string key = "objects/" + galaxy + "/obj/" + base.substr(0, base.rfind('.')) + ".pcx";
    auto it = textures_.find(key);
    if (it == textures_.end()) {
        const std::string path = find(key);
        if (path.empty()) return nullptr;
        try { it = const_cast<Engine*>(this)->textures_.emplace(key, formats::read_pcx(formats::read_file(path))).first; } catch (...) { return nullptr; }
    }
    return &it->second;
}

render::DustViewer Engine::dust_viewer() const {
    render::DustViewer v;
    if (player_ >= 0 && size_t(player_) < ships_.size()) {
        const ShipInst& me = ships_[size_t(player_)];
        auto it = warp_seqs_.find(player_);
        v.ship = player_;
        v.warp = it != warp_seqs_.end() && it->second.phase == WarpSeq::In;   // flag 0x1000000: 0x53fee0 to 0x540010
        v.forward = {me.flight.rot[2], me.flight.rot[5], me.flight.rot[8]};
        const float vx = float(me.flight.vel[0]), vy = float(me.flight.vel[1]), vz = float(me.flight.vel[2]);
        v.speed = std::sqrt(vx * vx + vy * vy + vz * vz);                       // ship+0x304 (0x4c7bc0)
    }
    v.fog = space_fog();
    return v;
}

// alternative 3D rendering (engine.hpp): remember the scene instead of rasterising it
void Engine::note_external(render::Camera cam, int x, int y, const ShipInst& focus, bool include_own, const ShipInst* parent, bool reticles) const {
    external_ = {true, x, y, cam, &focus, parent, include_own, reticles, {}, dust_viewer(), cam.width > 640, {}};
    if ((opts_.flags & 4) || space_switch_) return;
    for (const game::Star& s : starfield_.stars) {   // like draw_stars
        if (s.type != game::kStarGalaxy || s.galaxy.empty()) continue;
        const formats::Lwo& mesh = const_cast<Engine*>(this)->galaxy_mesh(s.galaxy);
        if (const formats::Indexed* tex = galaxy_texture(s.galaxy, mesh))
            external_.galaxies.push_back({&mesh, tex, {s.pos[0] + cam.pos[0], s.pos[1] + cam.pos[1], s.pos[2] + cam.pos[2]}, s.rot, s.galaxy});
    }
}

int Engine::external_width() const {
    return external_on_ && !nav_ && station_ == Station::None && !menu_ && !help_page_ ? external_wide_ : 640;
}

namespace {
void fill_canvas(formats::Rgba& img, formats::Rgb c) {   // one row, then copies of it
    const size_t row = size_t(img.width) * 4;
    img.data.resize(row * size_t(img.height));
    if (img.data.empty()) return;
    for (size_t i = 0; i < row; i += 4) { img.data[i] = c.r; img.data[i + 1] = c.g; img.data[i + 2] = c.b; img.data[i + 3] = 255; }
    for (size_t y = 1; y < size_t(img.height); ++y) std::memcpy(&img.data[y * row], img.data.data(), row);
}
} // namespace

formats::Rgba Engine::external_canvas(int w) const {
    formats::Rgba img{w, 480, {}};
    fill_canvas(img, kSceneKey);
    return img;
}

formats::Rgba Engine::external_finish(formats::Rgba img) const {
    if (img.width == 640) return img;
    external_.overlay = std::move(img);
    return external_canvas(640);
}

namespace {
// wider view with the same focal length as at 640; zoomed out stereographically so that spheres stay round at the edge.
// The width of cam keeps the field of view of the original.
render::Camera external_camera(render::Camera cam, int w) {
    const double half = cam.fov_deg * 3.14159265358979 / 360.0, k = double(w) / double(cam.width);
    if (cam.fov_deg > 61.0) cam.stereo = std::tan(half / 2) * k;
    cam.fov_deg = 2 * std::atan(std::tan(half) * k) * 180.0 / 3.14159265358979;
    cam.width = w;
    return cam;
}
} // namespace

void Engine::draw_stars(formats::Rgba& img, const render::Camera& cam, render::TileUpdate* tiles) const {
    // galaxy models before the star points (0x5324fb–0x532598): not with option 0x4; node position = star + camera as float
    if (!img.data.empty() && !(opts_.flags & 4) && !space_switch_)
        for (const game::Star& s : starfield_.stars) {
            if (s.type != game::kStarGalaxy || s.galaxy.empty()) continue;
            const formats::Lwo& mesh = const_cast<Engine*>(this)->galaxy_mesh(s.galaxy);
            const formats::Indexed* tex = galaxy_texture(s.galaxy, mesh);
            if (!tex) continue;
            std::array<float, 3> pos{};
            for (size_t k = 0; k < 3; ++k) pos[k] = float(double(s.pos[k]) + cam.pos[k]);
            render::draw_galaxy(img, cam, mesh, pos, s.rot, *tex, pal_, pal_tables_, tiles);
        }
    render::draw_starfield(img, cam, starfield_, (opts_.flags & 4) ? 100 : 200, !space_switch_, pal_, pal_tables_, tiles);
    // dust 0x532a58 in the same call, viewpoint player ship (0x510840)
    const render::DustViewer v = dust_viewer();
    auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };
    render::draw_dust(img, cam, starfield_, v, pal_, pal_tables_, rnd, tiles);
}

formats::Rgba Engine::render_space(bool replay) const {
    formats::Rgba img;
    if (replay) img = take_replay_canvas();
    else {
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        const formats::Rgb bg = space_color();
        for (size_t i = 0; i < img.data.size(); i += 4) { img.data[i] = bg.r; img.data[i + 1] = bg.g; img.data[i + 2] = bg.b; img.data[i + 3] = 255; }
    }
    const int pi = player_;
    if (pi < 0 || size_t(pi) >= ships_.size()) return img;
    const ShipInst& sh = ships_[size_t(pi)];
    render::Camera cam;
    // external camera (action 160, 0x52d1b0): position and rotation from the tick (step_chase_cam, CameraFollow2 0x4e43a0 with tracking 0x4e3640).
    // Before the first tick the desired point as in the first three steps.
    game::FlightState cf = chase_cam_.flight;
    if (chase_cam_.steps == 0) {
        const game::CamFollowStep st = game::camera_follow2_target(sh.flight.pos, sh.flight.rot, game::camera_mode_offset(chase_mode_, float(sh.radius)));
        game::place_camera(cf, &sh.flight, st.pos, st.dir, 1.0 / game::kTicksPerSecond);
    }
    cam.pos = cf.pos;
    cam.rot = cf.rot;
    cam.fov_deg = view_fov_ * 180.0 / 3.14159265358979;
    if (replay) { advance_stars(cam); return img; }
    if (external_on_) { advance_stars(cam); note_external(external_camera(cam, external_width()), 0, 0, sh, true, nullptr, true); return external_finish(external_canvas(external_width())); }
    draw_stars(img, cam);
    render_scene_into(img, cam, sh, true, nullptr, nullptr, nullptr, true);
    return img;
}

// docaptainslog: full screen from the external camera (0x525680(camera)): position and rotation of the camera unchanged, no cockpit.
// camera chain (gdb 2026-11-30, log M01): camera node [[0x660548]] with position 0 under the node of the camera object (+0xfc), which is the
// root (0x46fc90) → lens flares come back with position/rotation of the camera ship, its torpedoes drop out (0x46fcb0).
// field of view 60° horizontal (gdb: view [0x660548] +0x18 = 0x3f860a92, 640×480, focal length +0x10/+0x14 = 554.26 = 320/tan 30°, square pixels;
// 0x582a10 puts the angle on the longer side of the picture).
formats::Rgba Engine::render_camera_view(const ShipInst& camship, const ShipInst& focus, bool replay) const {
    formats::Rgba img;
    if (replay) img = take_replay_canvas();
    else {
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        const formats::Rgb bg = space_color();
        for (size_t i = 0; i < img.data.size(); i += 4) { img.data[i] = bg.r; img.data[i + 1] = bg.g; img.data[i + 2] = bg.b; img.data[i + 3] = 255; }
    }
    render::Camera cam;
    cam.fov_deg = 60;
    cam.pos = {camship.flight.pos[0], camship.flight.pos[1], camship.flight.pos[2]};
    for (size_t i = 0; i < 9; ++i) cam.rot[i] = camship.flight.rot[i];
    if (replay) { advance_stars(cam); return img; }
    if (external_on_) {
        advance_stars(cam);
        if (external_view_ && logbook_.cam < 0 && !player_is_camera()) { cam.pos = external_view_->pos; cam.rot = external_view_->rot; }   // warp of the player seen by the remaster
        note_external(external_camera(cam, external_width()), 0, 0, focus, true, &camship, false);
        return external_finish(external_canvas(external_width()));
    }
    draw_stars(img, cam);
    render_scene_into(img, cam, focus, true, nullptr, nullptr, &camship);
    return img;
}

// camera in the ship with view direction 0x52d350: camera+0x68 = yaw 0x57b310 with rows (c,0,s), (0,1,0), (−s,0,c); world = ship · camera.
// Angles: r0 3π/2 (0x4096cbe4), r1 π (0x40490fdb), r2 π/2 (0x3fc90fdb), r3 identity (0x57b1e0).
std::pair<game::Vec3, game::Mat3> Engine::cockpit_axes() const {
    if (player_ < 0 || size_t(player_) >= ships_.size()) return {{}, {1, 0, 0, 0, 1, 0, 0, 0, 1}};
    const auto& fl = ships_[size_t(player_)].flight;
    game::Mat3 rot = fl.rot;
    if (!chase_view_ && radar_facing_ >= 0 && radar_facing_ <= 2) {
        const double a = radar_facing_ == 0 ? 4.712389 : radar_facing_ == 1 ? 3.14159265358979 : 1.5707963;
        const double c = std::cos(a), sn = std::sin(a);
        for (int i = 0; i < 3; ++i) {
            const double x = fl.rot[size_t(i * 3)], z = fl.rot[size_t(i * 3 + 2)];
            rot[size_t(i * 3)] = c * x - sn * z;
            rot[size_t(i * 3 + 2)] = sn * x + c * z;
        }
    }
    return {fl.pos, rot};
}

// bridge view: background, 3D window with the view out of the ship, frame, radar, speed display
formats::Rgba Engine::render_cockpit(bool replay) const {
    formats::Rgba img;
    if (replay) img = take_replay_canvas();
    else {
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        for (size_t i = 3; i < img.data.size(); i += 4) img.data[i] = 255;
    }
    const int pi = player_;
    if (pi < 0 || size_t(pi) >= ships_.size()) return img;
    const ShipInst& sh = ships_[size_t(pi)];
    const data::ScreenDef* sd = active_screen_def();
    if (!sd) { if (replay) replay_canvas_ = std::move(img); return render_space(replay); }
    // alternative 3D rendering in widescreen: full screen HUD with inner margin kHudMargin. Left target, mission objectives, own ship, top right the radar;
    // weapons and alert are below it, the speed display at the bottom centre (hud.cpp). Other displays of the right block (from x = 191) move to the right.
    data::ScreenDef wide_def;
    if (const int w = external_width(); !replay && w > 640 && sd->has_3d && sd->view3d.w == 640 && sd->view3d.h == 480) {
        wide_def = *sd;
        wide_def.view3d.w = w;
        for (auto& i : wide_def.interfaces) {
            data::Rect& r = i.rect;
            if (i.name == "targetDamage") { r.x = kHudMargin; r.y = kHudMargin - 2; }           // the distance is at y 2
            else if (i.name == "myDamage") { r.x = kHudMargin; r.y = 480 - kHudMargin - r.h; }
            else if (i.name == "bbInterface") { r.x = kHudMargin - 16; r.y = 240 - r.h / 2; }   // lines with indent 16
            else if (i.name == "radarInterface") { r.x = w - kHudMargin - r.w; r.y = kHudMargin; }
            else if (i.name == "menuInterface") { r.x += (w - 640) / 2; r.y = external_view_ && external_view_->clear_low ? kHudMargin + 41 : 480 - kHudMargin - 41 - r.h; }   // at the speed display
            else if (r.x >= 191) r.x += w - 640;
        }
        sd = &wide_def;
        img = external_canvas(w);
    }
    auto blit = [&](const formats::Rgba& src, int dx, int dy) {
        if (replay) return;   // the composed cockpit view is discarded on loading.
        // whole pixels without a branch, see key_to_alpha
        uint32_t opaque = 0;
        const uint8_t a[4] = {0, 0, 0, 255};
        std::memcpy(&opaque, a, 4);
        const uint32_t add = external_on_ ? 0 : opaque;   // alpha stays: crosshair above the alternative 3D surface
        const int x0 = std::max(0, -dx), x1 = std::min(src.width, img.width - dx);
        for (int y = std::max(0, -dy); y < std::min(src.height, 480 - dy) && x0 < x1; ++y) {
            const uint8_t* sp = &src.data[(size_t(y) * size_t(src.width) + size_t(x0)) * 4];
            uint8_t* dp = &img.data[(size_t(dy + y) * size_t(img.width) + size_t(dx + x0)) * 4];
            for (size_t i = 0, n = size_t(x1 - x0); i < n; ++i) {
                uint32_t s, d;
                std::memcpy(&s, sp + i * 4, 4);
                std::memcpy(&d, dp + i * 4, 4);
                d = (s & opaque) != 0 ? s | add : d;
                std::memcpy(dp + i * 4, &d, 4);
            }
        }
    };
    if (!replay) {
        if (const formats::Rgba* bg = gfx_rgba(sd->background, false)) blit(*bg, 0, 0);
        // line "anim x,y,w,h file.flc" (FUN_00524c40): display animation of the station, in an endless loop at this place (size = picture size of the animation)
        for (const auto& line : sd->other) {
            if (line.compare(0, 5, "anim ") != 0) continue;
            int ax = 0, ay = 0, aw = 0, ah = 0;
            char file[64] = {0};
            if (std::sscanf(line.c_str() + 5, "%d,%d,%d,%d %63s", &ax, &ay, &aw, &ah, file) != 5) continue;
            if (const formats::Rgba* af = anim_frame(file, now_)) {
                blit(*af, ax, ay);
                const auto& film = anim_cache_.at(lower_(file));   // alternative rendering: drawing above the film
                const uint32_t loop = uint32_t(film.first) * uint32_t(film.second.size());
                note_image(img, file, nullptr, ax, ay, af->width, af->height, {ax, ay, af->width, af->height}, {}, loop ? double(now_ % loop) / loop : 0);
            }
        }
    }
    auto draw_view = [&] {
        if (!sd->has_3d) return;
        // camera at the ship origin: 0x46fce0 hangs a new node without offset (0x57baa0) on the ship node (0x57e590); view along the nose
        render::Camera cam;
        cam.width = sd->view3d.w; cam.height = sd->view3d.h; cam.fov_deg = view_fov_ * 180.0 / 3.14159265358979;   // gdb: own view 554×192 after the log (0x432f88), +0x18 = 60°, focal length 479.78 = 277/tan 30°; zoom 0–2
        std::tie(cam.pos, cam.rot) = cockpit_axes();
        const render::Camera cam43 = [&] { render::Camera c = cam; c.width = std::min(c.width, 640); return c; }();   // dust and random always as in the original picture
        if (external_on_ && !replay) cam = external_camera(cam43, cam.width);
        const ExternalView* moved = external_on_ && !replay && cam.width > 640 && external_view_ ? &*external_view_ : nullptr;
        if (moved) { cam.pos = moved->pos; cam.rot = moved->rot; }
        // standing surface with tile update (render/tiles.hpp): two buffers in turn, only marked tiles are cleared
        CockpitView& cv = cockpit_view_;
        const bool external = external_on_ && !replay;
        const bool reset = external || cv.external || cv.x != sd->view3d.x || cv.y != sd->view3d.y || cv.w != cam.width || cv.h != cam.height || cv.bg_rgb5 != space_rgb5_;
        // only the offset marked crosshair can stay for more than two frames.
        // Keep its buffers completely up to date from the first use until the next change of surface.
        const bool offset_crosshair = (sd->view3d.x || sd->view3d.y) && (sh.combat.aim_phaser || sh.combat.aim_photon);
        if (replay && !offset_crosshair && (reset || cv.buffers[0].data.empty())) {
            if (!cv.buffers[0].data.empty()) cv = {};
            advance_stars(cam);
            nebula_noise(sh, cam.width, cam.height, nullptr);
            return;
        }
        const formats::Rgb fill_rgb = external ? kSceneKey : space_color();
        if (reset) {
            cv.external = external;
            cv.x = sd->view3d.x; cv.y = sd->view3d.y; cv.w = cam.width; cv.h = cam.height; cv.next = 0; cv.bg_rgb5 = space_rgb5_;
            for (auto& b : cv.buffers) {
                b.width = cam.width; b.height = cam.height;
                fill_canvas(b, fill_rgb);
                if (external) break;   // starts anew in every frame and only needs the first one
            }
            cv.tiles.reset(cam.width, cam.height);
        }
        formats::Rgba& view = cv.buffers[cv.next];
        cv.next ^= 1;
        cv.tiles.clear_pass(view, fill_rgb);
        std::vector<float> depth;
        if (external) {
            note_external(cam, sd->view3d.x, sd->view3d.y, sh, moved && moved->own, moved ? nullptr : &sh, true);
            advance_stars(cam43);
            if (sh.subtarget.idx >= 0 && !external_images_.count(TextRun::kTarget)) {   // the subsystem marks check the depth of the scene; the vector marker does not need it
                formats::Rgba scratch{cam.width, cam.height, std::vector<uint8_t>(size_t(cam.width) * size_t(cam.height) * 4, 0)};
                render_scene_into(scratch, cam, sh, false, nullptr, &depth, &sh, true);
            }
        } else {
            draw_stars(view, cam, &cv.tiles);
            render_scene_into(view, cam, sh, false, &cv.tiles, &depth, &sh, true);
        }
        std::optional<TextRun::Target> marker;
        struct Mark { double x, y, z; };
        std::vector<Mark> marks;   // sections of the sub target
        // target frame 0x522b80 (call 0x445086): ship targets (kind 1) and objects (kind 2: loadobject and celestial bodies)
        if (const int t = sh.combat.target; t >= 0 && size_t(t) < ships_.size() && &ships_[size_t(t)] != &sh) {
            const ShipInst& tg = ships_[size_t(t)];
            const data::Body* tg_body = const_cast<Engine*>(this)->object_body(tg);
            const bool obj_tg = !tg.object_dir.empty() || tg_body != nullptr;
            const formats::Lwo* tg_mesh = !tg.model.points.empty() ? &tg.model : (tg_body ? &const_cast<Engine*>(this)->body_mesh(*tg_body) : nullptr);
            if (tg.system == sh.system && !tg.deleted && (obj_tg || (tg.combat.alive && !tg.hidden)) && tg_mesh && !tg_mesh->points.empty()) {   // 0x46fcb0: node in the scene
                // quality 0x51e270: sensors effectiveness 0x510930 (off/not online 0, space colour · 0.5), level 0x510410 (ship, 0x20)
                const int q = target_quality_for(sh, tg);
                const game::TargetFrameStyle st = game::target_frame_style(sh.alert_set && sh.alert == 0, q);   // +0x1cc & 0x20000
                render::SceneModel mdl;
                mdl.mesh = tg_mesh; mdl.pos = tg.flight.pos;
                mdl.rot = tg_body && tg_body->parent >= 0 ? game::body_spin(double(game::stardate(now_))) : tg.flight.rot;
                mdl.scale = 1;
                const render::ScreenExtent e = render::projected_extent(cam, mdl);
                // +0x2a0…+0x2ac = limits ± 1 (0x586150); if empty they stay empty
                const bool empty = e.xmax < e.xmin;
                const auto rect = game::target_frame_rect(empty ? 1 : e.xmin - 1, empty ? 0 : e.xmax + 1, empty ? 1 : e.ymin - 1, empty ? 0 : e.ymax + 1,
                                                          render::project_point(cam, tg.flight.pos), view.width, view.height);
                // line drawer 0x58a160 (marking 0x58a2ce: min./max. of the end points); here clipped per pixel. Depth: Direct3D
                // LESSEQUAL on 1 − 128/z (global 0x577724–0x577754, below 128 equal to 0); the frame has z = 1 and always passes.
                auto draw = [&](const std::vector<game::PixelStroke>& strokes, const formats::Rgb& c, std::optional<double> z) {
                    const float zt = z ? float(std::max(*z, 128.0)) : 0.f;
                    for (const auto& s : strokes) {
                        cv.tiles.mark_scene(std::min(s.x0, s.x1), std::min(s.y0, s.y1), std::max(s.x0, s.x1), std::max(s.y0, s.y1));
                        for (int y = std::min(s.y0, s.y1); y <= std::max(s.y0, s.y1); ++y)
                            for (int x = std::min(s.x0, s.x1); x <= std::max(s.x0, s.x1); ++x) {
                                if (x < 0 || y < 0 || x >= view.width || y >= view.height) continue;
                                const size_t i = size_t(y) * size_t(view.width) + size_t(x);
                                if (z && i < depth.size() && zt > std::max(depth[i], 128.f)) continue;
                                uint8_t* d = &view.data[i * 4];
                                d[0] = c.r; d[1] = c.g; d[2] = c.b;
                            }
                    }
                };
                if (external && external_images_.count(TextRun::kTarget)) {
                    const double d[3] = {tg.flight.pos[0] - cam.pos[0], tg.flight.pos[1] - cam.pos[1], tg.flight.pos[2] - cam.pos[2]};
                    const auto at = [&](size_t i) { return cam.rot[i] * d[0] + cam.rot[i + 3] * d[1] + cam.rot[i + 6] * d[2]; };
                    const game::Vec3 c = render::stereo_bend(cam, {at(0), at(1), at(2)});
                    const double f = (cam.width / 2.0) / std::tan(cam.fov_deg * 3.14159265358979 / 360.0);
                    marker.emplace();
                    marker->tone = st.quality <= 3 ? TextRun::Target::Red : st.quality == 4 ? TextRun::Target::Green : TextRun::Target::Blue;
                    marker->bearing = std::atan2(-c[1], c[0]);
                    marker->away = 1;
                    if (c[2] > 0) {
                        marker->x = cam.width / 2.0 + f * c[0] / c[2]; marker->y = cam.height / 2.0 - f * c[1] / c[2];
                        marker->box = empty ? std::array{marker->x, marker->y, marker->x, marker->y} : std::array{double(e.xmin), double(e.ymin), double(e.xmax), double(e.ymax)};
                        const double in = target_clock_.out ? 8 : 0;   // back only a bit inside, otherwise the frame flutters at the edge
                        if (marker->x >= in && marker->y >= in && marker->x <= cam.width - in && marker->y <= cam.height - in) marker->away = 0;
                    }
                } else if (rect) {
                    game::FrameRect r = *rect;
                    std::vector<game::PixelStroke> strokes = game::target_corner_strokes(r, 10, view.width, view.height);
                    if (st.ticks) for (const auto& s : game::target_mid_ticks(r, 5, view.width, view.height)) strokes.push_back(s);
                    draw(strokes, hud_rgb(st.r5, st.g5, st.b5), std::nullopt);
                }
                // subsystem marks 0x523bd0/0x523950 (quality ≤ 3 = only on red): kind 1 resource, kind 2 system (bias 10), kind 3 object area (bias 200, 0x522e60)
                const auto& sub = sh.subtarget;
                if (rect && st.quality <= 3 && sub.owner == t && sub.idx >= 0) {
                    const double focal = (cam.width / 2.0) / std::tan(cam.fov_deg * 3.14159265358979 / 360.0);
                    auto draw_mark = [&](const game::Vec3& local_pt, double bias) {
                        const game::Vec3 w = game::mat_vec(mdl.rot, local_pt);
                        const double d[3] = {tg.flight.pos[0] + w[0] - cam.pos[0], tg.flight.pos[1] + w[1] - cam.pos[1], tg.flight.pos[2] + w[2] - cam.pos[2]};
                        const std::array<double, 3> cc = render::stereo_bend(cam, {cam.rot[0] * d[0] + cam.rot[3] * d[1] + cam.rot[6] * d[2],
                                                       cam.rot[1] * d[0] + cam.rot[4] * d[1] + cam.rot[7] * d[2],
                                                       cam.rot[2] * d[0] + cam.rot[5] * d[1] + cam.rot[8] * d[2]});
                        if (marker) {
                            if (cc[2] > 0) marks.push_back({cam.width / 2.0 + focal * cc[0] / cc[2], cam.height / 2.0 - focal * cc[1] / cc[2], cc[2]});
                        } else if (const auto mk = game::subtarget_mark(cc, focal, view.width, view.height, bias))
                            draw(game::target_corner_strokes(mk->r, 4, view.width, view.height), hud_rgb(0, 10, 0), mk->depth);
                    };
                    if (sub.type == 3) {
                        if (size_t(sub.idx) < tg.subtargets.size()) {
                            const auto& nmd = tg.subtargets[size_t(sub.idx)];
                            game::Vec3 pt{nmd.mark[0], nmd.mark[1], nmd.mark[2]};
                            if (!nmd.has_mark) {
                                const double l = std::sqrt(nmd.p[0] * nmd.p[0] + nmd.p[1] * nmd.p[1] + nmd.p[2] * nmd.p[2]);
                                const double sc = (l > 0.0 && tg.radius > 0.0) ? tg.radius / l : 1.0;
                                pt = {nmd.p[0] * sc, nmd.p[1] * sc, nmd.p[2] * sc};
                            }
                            draw_mark(pt, 200.0);
                        }
                    } else {
                        std::vector<const std::vector<game::AreaEntry>*> lists;
                        if (sub.type == 1 && size_t(sub.idx) < tg.res_areas.size()) {
                            lists.push_back(&tg.res_areas[size_t(sub.idx)]);
                            if (size_t(sub.idx) < tg.power.res.size())
                                for (const int ch : tg.power.res[size_t(sub.idx)].children)
                                    if (ch >= 0 && size_t(ch) < tg.res_areas.size()) lists.push_back(&tg.res_areas[size_t(ch)]);
                        } else if (sub.type == 2 && size_t(sub.idx) < tg.sys_areas.size()) {
                            lists.push_back(&tg.sys_areas[size_t(sub.idx)]);
                        }
                        for (const auto* list : lists)
                            for (const auto& en : *list)
                                if (en.object >= 0 && !en.polys.empty()) draw_mark(en.mark, 10.0);
                    }
                }
            }
        }
        if (view.width == cam43.width) nebula_noise(sh, view.width, view.height, &view);
        else if (external_view_ && external_view_->clear_low) nebula_noise(sh, cam43.width, view.height, nullptr);   // camera outside the ship: no sensor picture, same random numbers
        else {   // widescreen: as many random numbers as 640 × 480, the margins repeat the pattern
            formats::Rgba noise = external_canvas(cam43.width);
            nebula_noise(sh, noise.width, noise.height, &noise);
            const int off = (view.width - noise.width) / 2;
            for (int y = 0; y < view.height; ++y)
                for (int x = 0; x < view.width; ++x) {
                    const uint8_t* n = &noise.data[(size_t(y) * size_t(noise.width) + size_t((x - off + noise.width) % noise.width)) * 4];
                    if (n[0] != kSceneKey.r || n[1] != kSceneKey.g) std::copy_n(n, 3, &view.data[(size_t(y) * size_t(view.width) + size_t(x)) * 4]);
                }
        }
        // crosshair in alternative rendering: fixed in the centre of the 3D surface, where the shots go (without the offset error of draw_crosshair). A camera
        // that does not look along the line of fire (target zoom) shows none. While it stands, target frame and target ring are off.
        const bool aiming = sh.combat.aim_phaser || sh.combat.aim_photon, replaced = external && external_images_.count("croshair.gfx");
        const formats::Indexed* ch = aiming && replaced && (!moved || moved->aimed) ? mask_image("gfx/croshair") : nullptr;
        if (!replaced) draw_crosshair(view, sh, *sd);
        blit(view, sd->view3d.x, sd->view3d.y);
        if (external) {
            TargetClock& k = target_clock_;
            using Shown = TextRun::Target;
            if (ch) { marker.reset(); k.target = -2; }   // afterwards the frame starts anew
            const bool fresh = k.target != sh.combat.target || now_ < k.last;
            if (fresh) { TargetClock start; start.target = sh.combat.target; start.picked = start.last = now_; k = start; }   // not as a braced list: GCC 12 and 13 reject it
            if (marker) {
                const double dt = double(now_ - k.last);
                const auto go = [&](double& v, bool on, uint32_t up, uint32_t down) { v = std::clamp(v + (on ? dt / up : -dt / down), 0.0, 1.0); };
                Shown& s = k.shown;
                k.out = marker->away > 0;
                s.tone = marker->tone;
                s.picked = now_ - k.picked;
                if (fresh) { s.away = marker->away; s.bearing = marker->bearing; }
                if (!k.out || (fresh && marker->box[2] <= marker->box[0])) { s.x = marker->x; s.y = marker->y; s.box = marker->box; }
                go(s.away, k.out, Shown::kAway, Shown::kAway);
                s.bearing += std::remainder(marker->bearing - s.bearing, 2 * 3.14159265358979) * (1 - std::exp(-dt / 120));
                int phaser = 0, photon = 0;
                const int rings = target_ring();
                if (!k.out && s.away <= 0 && s.tone == Shown::Red) {
                    const int me = pi;
                    phaser = weapon_locked(me, false);
                    photon = weapon_locked(me, true);
                }
                go(s.phaser, phaser > 0, Shown::kLock, Shown::kUnlock);
                go(s.photon, photon > 0, Shown::kLockPhoton, Shown::kUnlock);
                if (const auto& w = sh.subtarget; w.type != 0 && (w.type != k.sub.type || w.idx != k.sub.idx)) { k.sub = w; k.ring[0] = k.ring[1] = {}; }   // new sub target: show the lock again
                const auto ring = [&](TargetClock::Ring& r, double lock, bool on) {
                    r.gone = on ? 0 : r.gone + dt;
                    if (r.gone >= Shown::kForget) r.held = 0;   // a lock that only flickers in the turn does not bring the ring back
                    if (lock >= 1) r.held += dt;
                    return rings == 2 ? 1.0 : rings == 0 ? 0.0 : std::clamp(1 - (r.held - Shown::kHold) / Shown::kFade, 0.0, 1.0);
                };
                s.phaser_ring = ring(k.ring[0], s.phaser, phaser > 0);
                s.photon_ring = ring(k.ring[1], s.photon, photon > 0);
                const bool sub = !marks.empty() && phaser != 1 && photon != 1 && phaser + photon > 0;   // every weapon covered hits the subtarget
                if (sub) {   // next area; it only changes at a clear distance, otherwise the ring jumps
                    const auto near = size_t(std::min_element(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.z < b.z; }) - marks.begin());
                    if (k.main >= marks.size() || s.aim <= 0 || marks[near].z < marks[k.main].z - ships_[size_t(k.target)].radius * .2) k.main = near;
                    s.aim_at = {marks[k.main].x - s.x, marks[k.main].y - s.y};
                }
                if (phaser + photon > 0) go(s.aim, sub, Shown::kMove, Shown::kMove);
                else if (s.phaser + s.photon <= 0) s.aim = 0;
                const auto& v = sd->view3d;
                if (note_image(img, TextRun::kTarget, nullptr, v.x, v.y, v.w, v.h, {v.x, v.y, v.w, v.h})) text_[img.width != 640].runs.back().target = s;
            }
            k.last = now_;
        }
        if (ch) {
            const int x = sd->view3d.x + (sd->view3d.w - ch->width) / 2, y = sd->view3d.y + (sd->view3d.h - ch->height) / 2;
            note_image(img, "croshair.gfx", nullptr, x, y, ch->width, ch->height, {x, y, ch->width, ch->height}, pal_[size_t(hud_index(0, 31, 0) & 255)]);
        }
        if (const formats::Rgba* bd = gfx_rgba(sd->view3d_border, true)) blit(*bd, sd->view3d.x, sd->view3d.y);
    };
    draw_view();
    // radar, speed, weapons, alert, damage diagrams: after the widget lines of the SDF (hud.cpp)
    draw_crew(img, *sd, replay);
    draw_widgets(img, *sd, sh, pi, replay);
    return external_finish(std::move(img));
}

void Engine::draw_crosshair(formats::Rgba& view, const ShipInst& sh, const data::ScreenDef& sd) const {
    // crosshair (FUN_005200b0 at the end, image croshair.gfx, FUN_005215e0): in the targeting mode of phasers or photons. Position 0x521509–0x52154c:
    // ((width − image width)/2, (height − image height)/2) of the 3D surface [0x660548] without its offset; Wine picture: (255, 74) at 554 × 192, not (299, 116)
    // colouring: under Direct3D (0x577810 ≠ 0, 0x52157e) the hardware path 0x577a70 (render::blend_rgb565) with hi colour of the colour [0x62bab0]
    // (green 0, 31, 0; gdb: index 0x59, value 0x0fc1); source value 0 stays transparent. The software path 0x5215e0 (mixing table) only applies without Direct3D.
    if (sh.combat.aim_phaser || sh.combat.aim_photon) {
        auto it = textures_.find("shot/croshair");
        if (it == textures_.end()) {
            const std::string path = find("gfx/croshair.pcx");
            if (!path.empty()) try { it = const_cast<Engine*>(this)->textures_.emplace("shot/croshair", formats::read_pcx(formats::read_file(path))).first; } catch (...) {}
        }
        if (it != textures_.end()) {
            const formats::Indexed& ch = it->second;
            const formats::Rgb cc = pal_[size_t(hud_index(0, 31, 0) & 255)];
            const uint16_t col = render::hi_color(cc.r, cc.g, cc.b);
            const int x0 = (sd.view3d.w - ch.width) / 2, y0 = (sd.view3d.h - ch.height) / 2;
            // Drawing goes into the picture buffer, so in the surface at (x0 − offset, y0 − offset); but marked (0x44d7f0 → 0x579120) is
            // (x0, y0, x0 + width, y0 + height) as surface coordinates. The tiles thus only hit the top left corner: the rest accumulates,
            // except where scene tiles clear.
            const int ox = x0 - sd.view3d.x, oy = y0 - sd.view3d.y;
            for (int yy = 0; yy < ch.height; ++yy)
                for (int xx = 0; xx < ch.width; ++xx) {
                    const int px = ox + xx, py = oy + yy, s = ch.pixels[size_t(yy) * size_t(ch.width) + size_t(xx)];
                    if (s == 0 || px < 0 || py < 0 || px >= view.width || py >= view.height) continue;
                    if (uint8_t* d = &view.data[(size_t(py) * size_t(view.width) + size_t(px)) * 4]; external_on_ && d[0] == kSceneKey.r && d[1] == kSceneKey.g && d[2] == kSceneKey.b) {
                        d[0] = cc.r; d[1] = cc.g; d[2] = cc.b; d[3] = uint8_t(std::min(s, 16) * 255 / 16);   // mixing only happens above the alternative scene
                    } else render::blend_rgb565(&view.data[(size_t(py) * size_t(view.width) + size_t(px)) * 4], col, s);
                }
            cockpit_view_.tiles.mark_overlay(x0, y0, x0 + ch.width, y0 + ch.height);
        }
    }
}

// read access for the remaster (engine.hpp): only copy values, advance nothing
int Engine::bridge_screen() const {
    if (menu_in_flight_) return 9;
    if (nav_) return 7;
    if (station_ != Station::None) return int(station_);
    const data::ScreenDef* sd = active_screen_def();
    return sd && lower(sd->view3d_border) == "simbdr.gfx" ? 0 : 8;
}

std::string Engine::shown_picture() const {
    if (movie_ && movie_->img.width > 0) return lower(movie_->name);
    return dialog_.active && dialog_.image.width > 0 ? lower(dialog_.image_name) : std::string();
}

int Engine::bridge_alert() const {
    if (!space_view_ || (menu_ && !menu_in_flight_) || help_page_ || credits_on_ || station_ == Station::History || player_ < 0 || size_t(player_) >= ships_.size()) return -1;
    const ShipInst& s = ships_[size_t(player_)];
    return s.alert_set ? std::clamp(s.alert, 0, 2) : 2;
}

Engine::RemasterView Engine::remaster_view() const {
    RemasterView v;
    v.space_view = space_view_;
    v.menu_in_flight = menu_in_flight_;
    v.dialog_active = dialog_.active;
    v.chase_view = chase_view_;
    v.chase_mode = chase_mode_;
    v.chase_steps = chase_cam_.steps;
    v.chase_cam = chase_cam_.flight;
    v.logbook_cam = logbook_.cam;
    v.logbook_ship = logbook_.ship;
    if (auto wc = warp_seqs_.find(player_); wc != warp_seqs_.end()) {
        v.warp_cam = wc->second.cam;
        v.warp_turn_ms = wc->second.turn_ms;
        v.warp_away = wc->second.phase == WarpSeq::Out || wc->second.phase == WarpSeq::Finish;
    }
    v.player_is_camera = player_is_camera();
    for (const auto& [i, w] : warp_seqs_) if (warp_running(i)) v.at_warp.insert(i);
    v.at_warp.insert(net_warp_flag_.begin(), net_warp_flag_.end());
    v.space_rgb5 = space_rgb5_;
    v.sensor_noise = space_switch_;
    v.lens_flare = (opts_.flags & 0x40) && !space_switch_;
    v.starfield = &starfield_;
    for (const auto& l : info_lines_) v.info_lines.push_back(l.text);
    v.now_ms = now_;
    for (const auto& b : beams_) v.beams.push_back({b.owner, b.bank, b.system, b.start, b.tip, b.dir, b.len, b.age, b.hit, b.color});
    for (const Shot& s : shots_) {
        if (s.owner < 0 || size_t(s.owner) >= ships_.size()) continue;
        const ShipInst& o = ships_[size_t(s.owner)];
        auto vec = [](const std::array<float, 3>& p) { return game::Vec3{double(p[0]), double(p[1]), double(p[2])}; };
        const bool hit = s.hit_ship >= 0 && size_t(s.hit_ship) < ships_.size();
        v.shots.push_back({s.owner, s.system, vec(ship_to_world(o, s.from)), hit ? vec(ship_to_world(ships_[size_t(s.hit_ship)], s.hit)) : s.tip,
                           game::mat_vec(o.flight.rot, vec(s.along)), s.born_ms, s.hit_ms, s.color, s.id, hit ? s.hit_ship : -1, s.burns, s.hit, s.into});
    }
    for (const auto& f : warp_flashes_)
        if (f.born_ms >= 0) v.warp_flashes.push_back({f.pos, f.system, float(int64_t(now_) - f.born_ms) / 1000.f, f.arrival});
    for (const auto& t : torpedoes_) v.torpedoes.push_back({t.owner, t.pos, t.vel, t.born_ms, t.plasma, t.color5});
    for (const auto& hl : hit_lights_) {
        const auto* tex = explosion_texture(hl);
        if (!tex) continue;
        const auto& set = explosions_[size_t(hl.type)][size_t(hl.set)];
        const auto p = hl.ship >= 0 ? ship_to_world(ships_[size_t(hl.ship)], hl.local) : hl.local;
        const double part = hl.anim.last_ms < 0 ? 0 : std::clamp(double(int64_t(now_) - hl.anim.last_ms) * game::kExplosionRate / 1000.0, 0.0, 1.0);
        v.blasts.push_back({{double(p[0]), double(p[1]), double(p[2])}, float(tex->width) * game::kExplosionFrameScale * hl.size / 2,
                            float(std::min(1.0, (hl.anim.frame + part) / std::max(1, set.frames))), float(set.frames) / float(game::kExplosionRate), hl.type, hl.light_serial});
    }
    return v;
}

} // namespace sfa::engine
