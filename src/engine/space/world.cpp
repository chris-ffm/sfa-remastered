// World: star systems, loading and placing ships, warp, flight ticks, proximity to planets
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"
#include "game/warp_plan.hpp"
#include "game/orbit.hpp"
#include "game/ai_steer.hpp"

namespace sfa::engine {

const data::StarSystem* Engine::system(const std::string& name) {
    std::string key = lower(name);
    auto it = systems_.find(key);
    if (it != systems_.end()) return &it->second;
    std::string p = find("systems/" + key + ".sys");
    if (p.empty() && key.size() == 10 && key.rfind("cell", 0) == 0 && key.find_first_not_of("0123456789abcdef", 4) == std::string::npos) {
        // map cell without a .SYS file (NavStation::cell_id): 0x535c30 creates the content from the hash of the cell (0x536540). Name 0x534a60:
        // empty cell SDB 0x3e "Unknown", with a star 0x534c40 "Undefined name" (0x5d0250)
        auto nib = [&](size_t i) { return int(key[4 + i] <= '9' ? key[4 + i] - '0' : key[4 + i] - 'a' + 10); };
        data::StarSystem sy = nav_generated_system(nav_hash({0, 0, 0}, {nib(0), nib(1), nib(2)}, {nib(3), nib(4), nib(5)}));
        for (size_t i = 0; i < 6; ++i) sy.qss[3 + i] = NavPos::value_type(nib(i));
        sy.name = sy.bodies.empty() ? strings("sfa_").get(0x3e) : "Undefined name";
        game::place_bodies(sy.bodies, game::stardate(now_));
        return &systems_.emplace(key, std::move(sy)).first->second;
    }
    if (p.empty()) return nullptr;
    try {
        data::StarSystem& sy = systems_.emplace(key, data::parse_starsystem(formats::read_file(p))).first->second;
        game::place_bodies(sy.bodies, game::stardate(now_));   // 0x535c30 on loading
        return &sy;
    } catch (...) { return nullptr; }
}

// The original loads the system anew on every entry (0x534d40 → 0x534de0, warp arrival 0x53fbc0 → 0x5372d0/0x537450) and thereby
// sets the bodies to the orbit position of the current stardate (0x535c30). During the stay the orbit controller (0x482880,
// "ObjectOrbitObject") moves every body with a reference body as soon as the stardate changes (0x483650 → 0x483e90, centre = position of the
// parent object); called from the object list 0x468880 after the ships (Engine::step_flight_ticks).
void Engine::place_system_bodies(const std::string& name) {
    if (!system(name)) return;
    data::StarSystem& sy = systems_.find(lower(name))->second;
    game::place_bodies(sy.bodies, game::stardate(now_));
    for (auto& o : ships_)   // carry along body objects already created (planet_object)
        if (o.body_radius > 0 && o.system == lower(name))
            for (const auto& b : sy.bodies)
                if (lower(b.name) == lower(o.name)) { o.flight.pos = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}; break; }
}

// simstart 0x443600: only without a running simulation ([0x5c3ec8] == 0, 0x443607; otherwise 0x4433b0 only loading bar 1.0, 0x4433bc).
// 0x4433b0 sets the flag and calls the basic space setup 0x526b40; of it only [0x603c9c] = 0 acts in the port (0x526c78,
// death state). The port does not have the other steps (tables 0x603588 ff., subscribers 0x429530/0x5102f0, 0x40da50).
void Engine::sim_start() {
    if (sim_running_) return;
    sim_running_ = true;
    view_open_ = false;
    death_state_ = 0;
    cockpit_view_ = {};
    // 0x4433b0 → 0x533440 (address 0) → 0x536e60 → 0x534de0: star field for nav_hash(0, 0, 0); then 0x537c70: srand(0), twinkle table,
    // cross levels and 0x5375f0 again
    starfield_seed({});
    script_rand_ = 0;
    auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };
    const int white = hud_index(31, 31, 31);
    game::starfield_init(starfield_, star_backgrounds(), rnd, [&](int level) { return shade_index(white, level); });
}

// 0x534de0 (from 0x536e60): srand(nav_hash(QSS)), then 0x5375f0. White = byte 0x6336cf (T0[0x7fff]), level through table 1.
void Engine::starfield_seed(const std::array<uint32_t, 9>& q) {
    script_rand_ = uint32_t(nav_hash({int(q[0]), int(q[1]), int(q[2])}, {int(q[3]), int(q[4]), int(q[5])}, {int(q[6]), int(q[7]), int(q[8])}));
    auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };
    const int white = hud_index(31, 31, 31);
    game::starfield_generate(starfield_, star_backgrounds(), rnd, [&](int level) { return shade_index(white, level); });
}

// 0x4682b0: object list (OBJECTS folder by name, Objmgr.c 0x46a2bf ff.), then sorted by kind (0x46a67d–0x46a72f: selection sort
// with swapping, so not stable): GAL2…GAL9, GA10…GA15, GAL1. 0x537b00 draws from the run of kind 5. Entries are the folder names.
const std::vector<std::string>& Engine::star_backgrounds() {
    if (!star_backgrounds_.empty()) return star_backgrounds_;
    // kind numbers 0x46a3ce–0x46a470
    static const std::map<std::string, int> kTypes{{"planet", 1}, {"asteroid", 2}, {"moon", 3}, {"sun", 4}, {"background", 5}, {"corona", 8}};
    std::vector<std::pair<std::string, int>> objs;
    for (const auto& [rel, path] : files_) {
        if (rel.rfind("objects/", 0) != 0 || rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".obj") != 0) continue;
        const auto txt = formats::read_file(path);
        const auto def = data::parse_shipdef(std::string(txt.begin(), txt.end()), "");
        const std::string dir = path.substr(0, path.rfind('/'));
        objs.emplace_back(dir.substr(dir.rfind('/') + 1), kTypes.contains(def.object_type) ? kTypes.at(def.object_type) : 0);
    }
    std::sort(objs.begin(), objs.end());
    for (size_t i = 0; i + 1 < objs.size(); ++i) {
        size_t k = i;
        for (size_t j = i + 1; j < objs.size(); ++j) if (objs[j].second < objs[k].second) k = j;
        std::swap(objs[i], objs[k]);
    }
    for (const auto& [name, type] : objs) if (type == 5) star_backgrounds_.push_back(name);
    if (star_backgrounds_.empty()) star_backgrounds_.push_back("");   // without data: rand % 1 as with exactly one entry
    return star_backgrounds_;
}

// simstop 0x443650 → 0x4432e0 (only with a running simulation, 0x4432e7) → space dismantling 0x5279a0: player to 0 (0x5279c0
// 0x5257b0(0)), delete all objects of the ship list (0x5279c5–0x5279e6: 0x510440 next, 0x5133c0 release), empty the message
// list (0x527aec → 0x527b60). Derived: torpedoes, beams, warp flashes and handlers per ship refer to deleted
// objects and go along. 0x4432e0 also calls 0x5334c0: displayed sector [0x603d38]/[0x605038] = −1 (0x5334c0–0x5334ef),
// without exit handler; otherwise 0x5370c0 considers the old sector displayed at the next start and the entry (loading the
// station in M01) does not happen. Speech: 0x40a310 stops the dialog speech [0x5ba478] (0x530230), 0x40c310 stops it again,
// empties the message queue 0x5d900c (0x40a870, mmqmessage) and calls 0x53f1f0 (stop the speech handle in flight [0x607150],
// otherwise end of speech callback 0x53f190 → 0x53ec90) → port: cut_speech() (channel free, sound callbacks now) and empty msg_queue_.
// Not implemented: in 0x40a310 the closing of the topmost dialog level (0x407790, only with [0x5ba460] == 0, otherwise postponed through
// [0x5ba45c]; meaning of [0x5ba460] open); [0x5d8f9c] = 0 in 0x40a870 is only the end of the list (0x40a988), done in the port with
// msg_queue_.clear(). The other calls of 0x4432e0 (0x463e30, 0x401840,
// 0x52ee20, 0x470070, 0x46ee00, 0x411c70 (sound channels 0x5eed78 of the 3D sounds 0x411590: all 14 handles 0x530230, then 0), 0x537d00, 0x443340,
// 0x46a8b0) and of 0x5279a0 (0x50e900, 0x430d70, 0x440a90, 0x466880, 0x43eb40, 0x53e4f0, table 0x603574, 0x506990).
void Engine::sim_stop() {
    if (!sim_running_) return;
    sim_running_ = false;   // 0x4432e9: [0x5c3ec8] = 0 before everything else
    net_close();   // 0x4432f3 → 0x463e30 before the space dismantling
    cut_speech();
    if (!ev_paused_) {   // 0x40a31b → 0x530230 → 0x4093e0 → 0x409450: media callback at once, the ships are still there (M19, M22, M26)
        for (const auto& m : media_pending_) media_done(m.name);
        media_pending_.clear();
        deliver_media_events();
    }
    msg_queue_.clear();
    media_pending_.clear(); media_deferred_.clear(); media_events_.clear();
    if (dialog_.active) dialog_auto();   // 0x40a310 → 0x407790: close the running dialog at simstop
    space_light_dir_.reset();   // 0x443340
    player_ = -1;
    chase_view_ = false;   // 0x5279be: 0x5257b0(0) detaches the view, 0x5133c0 also deletes the external camera (0x513408); [0x5cd774] stays
    chase_cam_ = {};
    for (size_t h = 0; h < ships_.size(); ++h) {
        cut_sound("warp" + std::to_string(h));
        cut_sound("cloak" + std::to_string(h));
    }
    if (rumble_ship_ >= 0) cut_sound("rumble" + std::to_string(rumble_ship_));
    rumble_ship_ = -1;
    cut_sound("bridge");
    cut_sound("tbm");
    cut_sound("tbmoff");
    ships_.clear();
    ship_msgs_.clear(); ship_msg_cur_ = {};
    torpedoes_.clear(); beams_.clear(); shots_.clear(); tractor_beams_.clear(); hit_lights_.clear(); debris_.clear(); warp_flashes_.clear();
    warp_seqs_.clear();
    net_warp_flag_.clear();   // warp flags of other ships belong to the ship list
    plan_agents_.clear(); plan_tracks_.clear();
    coronas_.clear(); corona_system_.clear();
    prox_ = {}; prox_system_.clear(); planet_warn_[0] = {}; planet_warn_[1] = {};
    target_hidden_ = false; target_hide_until_ = 0;
    submenu_.reset(); hail_at_ = 0;
    radar_noise_ = {};
    space_switch_ = false; space_rgb5_ = 0;
    logbook_ = {};
    cockpit_view_ = {};
    screen_.clear();
    region_inside_.clear(); region_screen_.clear();
    crew_state_.clear();
    nav_.reset(); nav_button_down_ = -1; nav_slider_drag_ = false; nav_map_drag_ = false;
    station_ = Station::None;
    comm_ui_ = {}; eng_ui_ = {}; sci_ui_ = {}; helm_ui_ = {};
    help_page_ = false;
    combat_music_ = {};
    keys_locked_ = false;
    ev_paused_ = false; ev_pause_at_ = 0;
    blink_level_ = 0x14000; blink_dir_ = -1; blink_last_ = 0;
    radar_display_ = 0; radar_long_ = false; radar_facing_ = 3; view_fov_ = 1.0471976f;
    billboards_.clear();
    history_log_.clear(); hist_scroll_ = 0; hist_down_ = 0;
    warp_added_.clear(); warp_added_used_ = false; warp_list_.clear();
    use_handlers_.clear(); activate_handlers_.clear();
    particles_ = {};   // 0x443533 → 0x470060
    for (auto* m : {&death_handlers_, &damage_handlers_, &disable_handlers_})
        for (auto it = m->begin(); it != m->end();) it = it->first >= 0 ? m->erase(it) : std::next(it);
    scan_handlers_.clear();
    view_system_.clear();
    {   // 0x4432e0 → 0x537d00 → 0x537d10: galaxies become fixed stars
        auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };
        const int white = hud_index(31, 31, 31);
        game::starfield_release(starfield_, rnd, [&](int level) { return shade_index(white, level); });
    }
    // rest of 0x443650 after 0x4432e0: 0x424340 releases all 32 soundplay slots (0x5f7058 → 0x424370), 0x453e20 closes the
    // music stream at once, 0x4166d0 empties the info lines (timers, list, [0x5f6fa8] = 0, redraw 0x40abf0), 0x53f1f0 stops the
    // speech handle in flight (already in cut_speech), 0x40c2b0(1) switches the dialog system on ([0x5ba468] = 1).
    for (int k = 0; k < int(sound_slots_.size()); ++k) sound_slot_delete(k);   // 0x424340: all 32 through 0x424370
    for (int k = 0; k < 14; ++k) cut_sound("explo" + std::to_string(k));   // 0x411c70: release the 3D sounds of the explosions
    explosion_sound_slots_ = {};
    music_.halt();
    info_lines_.clear();
    dialogs_enabled_ = true;
}

int Engine::handle_of(const ShipInst& sh) const {
    for (size_t i = 0; i < ships_.size(); ++i) if (&ships_[i] == &sh) return int(i);
    return -1;
}

// default position in the system: near the first planet (otherwise at the origin)
void Engine::place_default(ShipInst& sh) {
    sh.flight.pos = {0, 0, 0};
    const size_t me = size_t(handle_of(sh));   // staggered by handle so that ships do not stand inside each other
    if (const data::StarSystem* sys = system(sh.system))
        for (const auto& b : sys->bodies)
            if (b.kind == data::BodyKind::Planet) { sh.flight.pos = {double(b.pos[0]) + 120.0 * double(me), double(b.pos[1]) + 40.0 * double(me), double(b.pos[2]) - body_model_radius(b) * 4.0 + 1200.0 * double(me)}; break; }
    if (sh.flight.pos[0] == 0 && sh.flight.pos[2] == 0) sh.flight.pos = {120.0 * double(me), 40.0 * double(me), 1200.0 * double(me)};
}

void Engine::index_ships() {
    if (!shipdef_files_.empty()) return;
    for (const auto& [rel, real] : files_) {
        if (rel.compare(0, 6, "ships/") != 0 || rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".shp") != 0) continue;
        if (std::count(rel.begin(), rel.end(), '/') != 2) continue;   // only ships/<id>/<id>.shp
        auto text = formats::read_file(real);
        data::ShipDef d = data::parse_shipdef(std::string(text.begin(), text.end()), fs::path(rel).parent_path().filename().string());
        if (!d.name.empty()) shipdef_files_.emplace(lower(d.name), real);
    }
}

// celestial body as object (for findobj/objectrange/getobjradius): searches all registered systems for the name
int Engine::planet_object(const std::string& lname) {
    for (size_t i = 0; i < ships_.size(); ++i) if (ships_[i].body_radius > 0 && lower(ships_[i].name) == lname) return int(i);
    std::vector<std::string> ids;
    for (const auto& [id, h] : sys_handlers_) ids.push_back(id);
    for (const auto& id : warp_list_) ids.push_back(id);
    for (const auto& id : ids) {
        const data::StarSystem* sy = system(id);
        if (!sy) continue;
        for (const auto& b : sy->bodies) {
            if (lower(b.name) != lname) continue;
            ShipInst o;
            o.name = b.name; o.system = id; o.hidden = true; o.combat.alive = false;
            o.body_radius = std::max(1.0, body_model_radius(b));   // model radius, not +0x28 (focal distance)
            o.flight.pos = {double(b.pos[0]), double(b.pos[1]), double(b.pos[2])};
            ships_.push_back(std::move(o));
            return int(ships_.size()) - 1;
        }
    }
    return -1;
}

const data::Body* Engine::object_body(const ShipInst& o) {
    if (o.body_radius <= 0) return nullptr;
    const data::StarSystem* sy = system(o.system);
    if (!sy) return nullptr;
    for (const auto& b : sy->bodies) if (b.kind != data::BodyKind::Belt && lower(b.name) == lower(o.name)) return &b;
    return nullptr;
}

std::string Engine::body_key(const std::string& system_id, const data::Body& b) const {
    auto* self = const_cast<Engine*>(this);
    size_t n = 0;
    if (const data::StarSystem* sy = self->system(system_id))
        for (const auto& x : sy->bodies) {
            if (&x == &b) break;
            if (x.kind != data::BodyKind::Belt && !self->body_mesh(x).points.empty()) ++n;   // as describe_scene
        }
    // spelling of the system as at the own ship, otherwise it would be another planet than outside
    const bool here = player_ >= 0 && size_t(player_) < ships_.size() && lower(ships_[size_t(player_)].system) == lower(system_id);
    return (here ? ships_[size_t(player_)].system : system_id) + "/" + b.name + "#" + std::to_string(n);
}

// 0x4aa690: controller+0x78 = object. A body (port: ship object with body_radius) is thereby exempted from evasion 0x4c0fc9.
void Engine::set_agent_object(game::PlanAgent& ag, int tg) {
    ag.set_object(tg);
    if (tg < 0 || size_t(tg) >= ships_.size()) return;
    const ShipInst& o = ships_[size_t(tg)];
    if (const data::Body* b = object_body(o)) ag.set_object_body(int(b - system(o.system)->bodies.data()));
}

int Engine::camera_index() {
    for (size_t i = 0; i < ships_.size(); ++i) if (ships_[i].camera) return int(i);
    ShipInst cam;
    cam.name = "external camera"; cam.camera = true; cam.hidden = true; cam.combat.alive = false;
    ships_.push_back(std::move(cam));
    return int(ships_.size()) - 1;
}

namespace {
// factor from the height of the station in the game to the true one
double station_growth(const formats::Lwo& model, double scale) {
    // 5795 m (Memory Alpha, Spacedock One); scale: Enterprise model 257 units long = 305 m
    constexpr double kStationHeight = 5795.0 * 257.0 / 305.0;
    float lo = model.points[0][1], hi = lo;
    for (const auto& p : model.points) { lo = std::min(lo, p[1]); hi = std::max(hi, p[1]); }
    return kStationHeight / (double(hi - lo) * scale);
}
}

void Engine::set_true_station_size(bool on) {
    if (on == true_station_size_) return;
    true_station_size_ = on;
    if (net_game_.active()) return;
    for (ShipInst& s : ships_) {
        if (s.def.id != "FSTA" || s.model.points.empty() || (s.grow != 1) == on || s.model.point_scale != float(s.def.scale)) continue;   // the last: viewer, without scale
        const double k = on ? station_growth(s.model, 1) : 1 / s.grow;
        const auto scale = [k](formats::Lwo& m) { game::scale_model(m, float(k)); };
        s.def.scale *= k;
        scale(s.model);
        s.model.point_scale = float(s.def.scale);
        for (auto& l : s.lods) { scale(l.model); l.model.point_scale = float(s.def.scale); l.min_dist = float(l.min_dist * k); }
        if (s.whole) { auto whole = *s.whole; scale(whole); whole.point_scale = float(s.def.scale); s.whole = std::make_shared<const formats::Lwo>(std::move(whole)); }
        scale(s.shield_model);
        s.shield_radius *= k;
        for (auto* banks : {&s.combat.phaser_banks, &s.combat.photon_banks}) for (auto& b : *banks) for (auto& c : b.start) c *= k;
        for (auto& c : s.combat.tractor_start) c *= k;
        s.radius = game::model_radius(s.model);
        s.box = game::model_box(s.model);
        s.grow = on ? k : 1;
        s.grown = on ? s.radius * (1 - 1 / k) : 0;
    }
    if (!on) return;
    for (size_t i = 0; i < ships_.size(); ++i) {
        ShipInst& o = ships_[i];
        if (o.deleted || o.camera || o.body_radius > 0) continue;
        const game::Vec3 p = clear_of_station(int(i), o.system, o.flight.pos);
        for (size_t k = 0; k < 3; ++k) {
            const double d = p[k] - o.flight.pos[k];
            o.flight.pos[k] = p[k];
            for (auto& h : o.hist_pos) h[k] += d;   // no speed out of the move
        }
    }
}

int Engine::load_ship(const std::string& type_name, bool apply_scale) {
    index_ships();
    auto it = shipdef_files_.find(lower(type_name));
    if (it == shipdef_files_.end()) return -1;
    auto text = formats::read_file(it->second);
    ShipInst s;
    std::string id = fs::path(it->second).parent_path().filename().string();   // folder name (MCN.SHP for instance is in MINC/)
    for (auto& c : id) c = char(std::toupper(static_cast<unsigned char>(c)));
    s.def = data::parse_shipdef(std::string(text.begin(), text.end()), id);
    s.def.file = fs::path(it->second).stem().string();
    for (auto& c : s.def.file) c = char(std::toupper(static_cast<unsigned char>(c)));
    s.name = s.def.name;
    std::vector<data::Ranged> ranges = s.def.ranges;
    // 0x5149dc: sort the detail levels ascending by minimum distance; index 0 stays s.model (default "high")
    std::stable_sort(ranges.begin(), ranges.end(), [](const data::Ranged& a, const data::Ranged& b) { return a.value < b.value; });
    auto read = [this](const std::string& r) { return read_rel(r); };
    const std::string base_lod = ranges.empty() ? "high" : ranges[0].kind;
    s.model = game::build_ship_model(s.def, read, base_lod);
    // 0x514cd0: scale the model with Scale of the .SHP (+0x3a8) if ≠ 0 and ≠ 1 (0x514cd5); radius +0x3b0 then from the scaled model
    double grow = 1;
    if (true_station_size_ && apply_scale && id == "FSTA" && !net_game_.active() && !s.model.points.empty()) {   // port addition: true height
        const double own = s.def.scale != 0 ? s.def.scale : 1.0;
        grow = station_growth(s.model, own);
        s.def.scale = own * grow;
    }
    const float scale = float(s.def.scale);
    const bool scaled = apply_scale && scale != 0.f && scale != 1.f;
    if (scaled) game::scale_model(s.model, scale);
    for (size_t i = 1; i < ranges.size(); ++i) {
        formats::Lwo lm = game::build_ship_model(s.def, read, ranges[i].kind);
        if (scaled) game::scale_model(lm, scale);
        s.lods.push_back({ranges[i].kind, float(ranges[i].value * grow), std::move(lm)});
    }
    s.radius = game::model_radius(s.model);   // ship+0x3b0 (0x51337f)
    if (grow != 1) { s.grow = grow; s.grown = s.radius * (1 - 1 / grow); }
    s.box = game::model_box(s.model);
    s.combat = game::initial_combat(s.def, s.model);
    s.power = game::build_power_net(s.def);
    // %s/%s/%s.dmg (0x5ce0ec) with ships, folder ship+0x60, file ship+0x6c (0x515a6d–0x515a7c): KLID/KLDA.DMG for KLDA.SHP
    const std::string base = "ships/" + id + "/" + s.def.file;
    if (auto dmg = read_rel(base + ".dmg"); !dmg.empty()) {
        try { s.zones = data::parse_damage_areas(std::string(dmg.begin(), dmg.end())); } catch (...) { log_line("setupDamageAreas: " + s.def.file + ".dmg not readable"); }
    } else log_line("setupDamageAreas: Couldn't open " + base + ".dmg for read");
    s.res_areas = game::resource_area_entries(s.zones, s.power);   // res+0x24 (0x516680 from setupDamageAreas)
    s.sys_areas = game::system_area_entries(s.zones, s.power);     // system+0x48 (0x516790, 0x51601c)
    game::set_area_marks(s.res_areas, s.model);                    // mark points +0x8 (0x516090–0x5165fa)
    game::set_area_marks(s.sys_areas, s.model);
    // 0x4fcac0 → 0x4fc2e0: %s\\%s\\%s.atk (0x5ccd80) with ships, folder ship+0x60, file ship+0x6c (0x4fc316–0x4fc336); if the file
    // is missing, the original creates the points anew (0x4fa760)
    s.attack_points = game::parse_attack_points(read_rel(base + ".atk"));
    if (s.attack_points.empty()) log_line("not implemented: regenerate attack points 0x4fa760 (" + s.def.file + ".atk missing or unreadable)");
    if (auto sb = read_rel("ships/" + id + "/shield.lwb"); !sb.empty()) {   // %s/%s/shield.lwb (0x515245 → 0x50f1b0)
        try {
            s.shield_model = formats::read_lwo(sb);
            if (scaled) game::scale_model(s.shield_model, scale);   // 0x514f8e–0x514fa4: shield hull with the same factor
            s.shield_radius = game::model_radius(s.shield_model);
            // 0x50f2c7: <hull>.sld (name of the hull, extension "sld" 0x5cd74c); if it is missing, the original aborts with 0x5cd6c8
            const auto sld = read_rel("ships/" + id + "/shield.sld");
            s.shield_flash = game::parse_shield_hull(sld, s.shield_model);
            if (!s.shield_flash) log_line(sld.empty() ? "Couldn't open shield file ships/" + id + "/shield.sld"
                                                      : "Error, number of points in obj not same as in shield file ships/" + id + "/shield.sld");
            // 0x515522…0x515642: table only with more than one surface; segment = resource with the name of the surface (0x512630)
            if (s.shield_model.surface_names.size() > 1) {
                s.shield_seg.assign(s.shield_model.polys.size(), -1);
                for (size_t i = 0; i < s.shield_model.polys.size(); ++i) {
                    const int sf = s.shield_model.polys[i].surface;
                    if (sf >= 0 && size_t(sf) < s.shield_model.surface_names.size()) s.shield_seg[i] = s.power.find(s.shield_model.surface_names[size_t(sf)]);
                }
            }
        } catch (...) { log_line("Couldn't open shield file ships/" + id + "/shield.lwb"); }
    }
    {   // 0x4fd7d0 → 0x4fa910/0x4f94c0: check the points read; an invalid one discards the file (0x4fc2e0 → 0x4fa760). All 70 .ATK
        // of the CD pass (test "check of all .ATK"). Segment count ship+0x3a0 from the shield hull (0x51556a, only with more than one surface).
        const int segs = s.shield_model.surface_names.size() > 1 ? int(s.shield_model.surface_names.size()) : 0;
        std::vector<std::string> msgs;
        bool ok = true;
        for (const auto& a : s.attack_points)
            if (!game::attack_point_valid(a, s.power, s.res_areas, s.sys_areas, s.model, segs, &msgs)) { ok = false; break; }
        for (const auto& m : msgs) log_line(m);
        if (!ok) {
            s.attack_points.clear();
            log_line("not implemented: regenerate attack points 0x4fa760 (" + s.def.file + ".atk invalid)");
        }
    }
    if (!beam_loaded_) {   // load the beam model once
        auto bb = read_rel("objects/phas/obj/phaser1.lwo");
        if (!bb.empty()) { try { beam_base_ = formats::read_lwo(bb); beam_loaded_ = true; } catch (...) {} }
    }
    if (!tractor_base_loaded_) {   // 0x53e490 → 0x468b20("Trac"): TRAC.OBJ → trac_def.lws; its LoadObject (Phas\obj\tractor.lwo) does not exist, the file is under TRAC/OBJ
        auto tb = read_rel("objects/trac/obj/tractor.lwo");
        if (!tb.empty()) { try { tractor_base_ = formats::read_lwo(tb); tractor_base_loaded_ = true; } catch (...) {} }
    }
    // 0x514aca: load .SHP animations (trigger -> LWS, direction +/-1, optional :next)
    std::string lodu = base_lod;
    for (auto& c : lodu) c = char(std::toupper(static_cast<unsigned char>(c)));
    for (const auto& ae : s.def.anim_list) {
        auto sb = read_rel("ships/" + id + "/" + lodu + "/" + ae.lws + ".lws");
        if (sb.empty() && lodu != "HIGH") sb = read_rel("ships/" + id + "/HIGH/" + ae.lws + ".lws");
        if (sb.empty()) continue;
        try {
            formats::Lws lws = formats::parse_lws(std::string(sb.begin(), sb.end()));
            const int fc = std::max(1, lws.frame_count());
            const int fms = lws.fps > 0 ? std::max(1, int(1000.0f / float(lws.fps))) : 33;   // 0x43f1f1
            s.anims.push_back({ae.trigger, lower(ae.lws), ae.next, ae.dir, fc, fms, std::move(lws)});
        } catch (...) {}
    }
    // 0x515739–0x51574f: after loading immediate switch [0x61a9f4] = 0, then alert level green (0x52b3c0, 0x80000) → red/yellow resources off
    for (const auto& a : s.anims)
        if (a.trigger == "default" && (a.frame_count > 1 || !a.next.empty())) { set_ship_animation(s, "default"); break; }
    apply_alert(s, 2);
    // 0x5104e0 (0x5107cc–0x5107df → 0x536ff0): the new ship is in the displayed sector [0x603d38/0x605038]; position 0 (run log M01)
    s.system = view_system_;
    ships_.push_back(std::move(s));
    return int(ships_.size()) - 1;
}

game::Vec3 Engine::clear_of_station(int ship, const std::string& sys, game::Vec3 p) const {
    const ShipInst& me = ships_[size_t(ship)];
    if (me.grown > 0) return p;
    for (const auto& o : ships_) {
        if (o.grown <= 0 || o.deleted || o.system != sys) continue;
        game::Vec3 d{p[0] - o.flight.pos[0], p[1] - o.flight.pos[1], p[2] - o.flight.pos[2]};
        const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), min = o.radius + me.radius + 100;
        if (l >= min) continue;
        if (l < 1e-6) d = {0, 0, -1};
        for (size_t k = 0; k < 3; ++k) p[k] = o.flight.pos[k] + d[k] / (l < 1e-6 ? 1 : l) * min;
    }
    return p;
}

game::Vec3 Engine::place_near(int ship, int ref, const game::Vec3& offset) const {
    const ShipInst& r = ships_[size_t(ref)];
    const double l = std::sqrt(offset[0] * offset[0] + offset[1] * offset[1] + offset[2] * offset[2]);
    const double k = r.grown > 0 && l > 0 ? (l + r.grown) / l : 1;   // distance to the hull as in the original
    return clear_of_station(ship, r.system, {r.flight.pos[0] + offset[0] * k, r.flight.pos[1] + offset[1] * k, r.flight.pos[2] + offset[2] * k});
}

void Engine::apply_ship_animation(ShipInst& s) {
    if (s.anim_idx < 0 || size_t(s.anim_idx) >= s.anims.size()) return;
    const auto& c = s.anims[size_t(s.anim_idx)];
    game::apply_lws_frame(s.model, c.lws, s.anim_frame);
    for (auto& lod : s.lods) game::apply_lws_frame(lod.model, c.lws, s.anim_frame);
}

void Engine::set_ship_animation(ShipInst& s, const std::string& trig) {
    const std::string t = lower(trig);
    int next_i = -1;
    for (size_t i = 0; i < s.anims.size(); ++i)
        if (lower(s.anims[i].trigger) == t) { next_i = int(i); break; }
    if (next_i < 0) return;

    // 0x512f54: the same trigger is already running -> do not reset
    if (s.anim_idx == next_i && s.anim_dir != 0) return;

    const auto& nxt = s.anims[size_t(next_i)];
    const bool same_lws = (s.anim_idx >= 0 && size_t(s.anim_idx) < s.anims.size() &&
                           s.anims[size_t(s.anim_idx)].lws_name == nxt.lws_name);
    const int dir = nxt.dir < 0 ? -1 : 1;
    const int fc = std::max(1, nxt.frame_count);
    int frame = dir > 0 ? 0 : (fc - 1);
    if (same_lws)
        frame = std::clamp(s.anim_frame, 0, fc - 1);

    s.anim_idx = next_i;
    s.anim_dir = dir;
    s.anim_frame = frame;
    s.anim_accum_ms = 0;
    apply_ship_animation(s);
}

void Engine::step_ship_animation(ShipInst& s, uint32_t dt_ms) {
    if (s.anim_idx < 0 || size_t(s.anim_idx) >= s.anims.size() || s.anim_dir == 0) return;
    s.anim_accum_ms += dt_ms;
    while (s.anim_dir != 0) {
        const auto& c = s.anims[size_t(s.anim_idx)];
        const uint32_t step_ms = uint32_t(std::max(1, c.frame_ms));
        if (s.anim_accum_ms < step_ms) break;
        s.anim_accum_ms -= step_ms;
        const int next_f = s.anim_frame + s.anim_dir;
        if (next_f >= 0 && next_f < c.frame_count) {
            s.anim_frame = next_f;
            apply_ship_animation(s);
        } else {
            const std::string nxt = c.next;
            s.anim_dir = 0;
            s.anim_accum_ms = 0;
            if (!nxt.empty()) set_ship_animation(s, nxt);
            break;
        }
    }
}

std::string Engine::resolve_system(const std::string& name) const {
    const std::string k = lower(name);
    auto a = sys_alias_.find(k);
    if (a != sys_alias_.end()) return a->second;
    // not yet registered (e.g. moveto before regsolarsystem): system file whose name matches ("Starbase" → s1022)
    if (sys_by_name_.empty())
        for (const auto& [rel, path] : files_)
            if (rel.rfind("systems/", 0) == 0 && rel.size() > 12 && rel.compare(rel.size() - 4, 4, ".sys") == 0)
                try { sys_by_name_[lower(data::parse_starsystem(formats::read_file(path)).name)] = rel.substr(8, rel.size() - 12); } catch (...) {}
    auto b = sys_by_name_.find(k);
    return b == sys_by_name_.end() ? k : b->second;
}

// move a ship into another system: 0x527e10 only sets the sector address (ship+0x27c…0x29c), the position stays. If the ship is the
// player (0x510840), the view changes (0x536e60) and the external camera [0x61a9f8] gets the same address. At the end 0x4649d0 reports
// the new sector of the own player ship (net message 0x1a).
std::weak_ptr<script::Script::SyncFrame> Engine::enter_system(int h, const std::string& new_system) {
    if (h < 0 || size_t(h) >= ships_.size()) return {};
    const std::string nu = forced_system_.empty() ? new_system : forced_system_;
    ships_[size_t(h)].system = nu;
    net_system_changed(h);   // 0x527e10 → 0x4649d0 (at the end; the order relative to the change of view is the same for the other players)
    if (h != player_) return {};
    for (auto& o : ships_) if (o.camera) o.system = nu;
    // 0x536e60: only if the displayed sector changes (0x5370c0). Exit: entry of the old sector (0x534a10) +0x60/+0x68
    // (regsolarsystem2), otherwise setdefaultexitcall; then set the address, 0x534de0, entry: entry +0x5c/+0x64 (regsolarsystem), otherwise
    // setdefaultentercall; after that 0x440cd0. 0x42f602 executes the handler synchronously.
    if (view_system_ == nu) return {};
    set_space_switch(false);   // 0x536e92: 0x538050(0) after the search of the old entry, before the exit handler (nebula off, shields on again)
    auto run = [](script::Script* s, int proc) -> std::weak_ptr<script::Script::SyncFrame> {
        if (s && proc >= 0) return s->call_sync(uint32_t(proc));
        return {};
    };
    if (auto it = sys_handlers_.find(view_system_); it != sys_handlers_.end() && it->second.s && it->second.exit >= 0) run(it->second.s, it->second.exit);
    else run(default_exit_.s, default_exit_.proc);
    view_system_ = nu;
    if (const data::StarSystem* sy = system(nu)) starfield_seed(sy->qss);
    place_system_bodies(nu);
    if (auto it = sys_handlers_.find(nu); it != sys_handlers_.end() && it->second.s && it->second.begin >= 0) return run(it->second.s, it->second.begin);
    return run(default_enter_.s, default_enter_.proc);
}

std::string Engine::system_display_name(const std::string& file) {
    if (const auto* sy = system(file); sy && !sy->name.empty()) return sy->name;
    return file;
}

// warp of the player ship, start 0x53f790: destination = setwarpname (ship+0x460). Abort without a destination, without a warp resource
// or while warping (flags 0x9800000). PreWarp (0x607198) may refuse. Warp off → message 8 (M_DEFAULT_ACTIVATE), without switching on.
// Then flag 0x800000, key lock 0x43c000(1) and 750 ms timer → 0x53f980 (step_warp).
void Engine::player_warp() {
    if (player_ < 0 || warp_running()) return;
    ShipInst& me = ships_[size_t(player_)];
    const int w = me.power.find("Warp");
    if (w < 0) return;
    std::string target;
    if (!me.warp_name.empty()) {
        for (const auto& f : warp_targets()) if (lower(system_display_name(f)) == lower(me.warp_name) || f == lower(me.warp_name)) target = f;
        // 0x53f7a1 only checks whether a destination is set: every cell of the map is allowed, also without an entry among the warp destinations
        if (target.empty())
            if (const std::string t = resolve_system(me.warp_name); system(t)) target = t;
    }
    // A destination body in the current system is a valid warp order (e.g.
    // M13X: Pascal/Planet 5 after the localisation). Without a destination body
    // a warp into the own system has no effect.
    if (target.empty() || (target == me.system && me.warp_planet < 0)) return;   // 0x53f7a3: without a warp destination no warp (Wine: Shift+W before setwarpname without effect)
    start_warp(player_, target, false);
}

// 0x53f790 from the destination check (destination +0x460, warp resource +0x348, flags 0x9800000 free); PreWarp (0x607198) with the ship handle may
// refuse. edx = immediate: 0 (key; script warp 0x540890 → 0x53f780) with message 8 when warp is switched off and 750 ms timer
// → 0x53f980; 1 (script warp2 0x5408c0 → 0x540880) calls 0x53f980 at once (0x53f841), without the message. After that flag 0x800000 and only
// for the player ship the key lock 0x43c000(1) (0x53f961).
void Engine::start_warp(int h, const std::string& target, bool immediate) {
    if (h < 0 || size_t(h) >= ships_.size() || warp_running(h)) return;
    ShipInst& sh = ships_[size_t(h)];
    const int w = sh.power.find("Warp");
    if (w < 0) return;
    if (!call_warp_handler(warp_pre_, h, true)) { log_line("warp refused (PreWarp)"); return; }
    if (!immediate && !sh.power.res[size_t(w)].online) res_event(sh, "warp", 8);
    WarpSeq ws{WarpSeq::Delay, ev_due(0), 0, target};   // 0x4107d0: during the pause from the start of the pause
    ws.immediate = immediate;
    warp_seqs_[h] = ws;
    if (immediate) step_warp_ship(h, true, true);
    if (h == player_ && warp_running(h)) lock_keys(true);
}

// script callbacks of the warp through 0x42f0c0: arguments ship handle and (if two) the second argument (setwarpsuccess: ship+0x488)
int Engine::call_warp_handler(const UseHandler& h, int ship, bool ret, int second, std::weak_ptr<script::Script::SyncFrame>* pending) {
    if (!h.s || h.proc < 0) return 1;
    std::vector<Cell> args;
    const uint32_t na = h.s->file().procs[size_t(h.proc)].nargs;
    if (na >= 1) args.push_back(Cell::integer(to_handle(ship)));
    if (na >= 2) args.push_back(Cell::integer(uint32_t(second)));
    if (pending) {
        *pending = h.s->call_sync(uint32_t(h.proc), args);
        return 1;
    }
    Cell r = h.s->call_proc(uint32_t(h.proc), args);
    return ret ? int32_t(r.v) : 1;
}

void Engine::lock_keys(bool on) {
    if (!on) held_dik_.clear();   // 0x43c000(0): [0x5c31f8] = 1, then 0x55b3f0 empty the key table 0x61b5c0; locking (0x43c000(1)) does not empty
    keys_locked_ = on;
}

// 0x4daba0: ships (without itself, flags 0x4400004, "external camera", other sector 0x4c31e0, tractor target +0x4b8) with
// r = r_other + r_own (+0x3b0); objects of kind 1–4 in the same sector (0x4c3280) with r = node+0x30 · 2.5 ([0x5a7520], float) + r_own.
// Ray from the own position along column 2 of the rotation (0x470be0(…, 2)).
bool Engine::warp_path_clear(const ShipInst& sh, const game::Vec3& b) {
    const game::Vec3 a = sh.flight.pos;
    for (size_t j = 0; j < ships_.size(); ++j) {
        const ShipInst& o = ships_[j];
        if (&o == &sh || o.hidden || o.deleted || o.camera || o.name == "external camera") continue;   // bit 0x4 not read (like avoid_obstacles)
        if (o.system != sh.system || sh.combat.tractor_target == int(j)) continue;
        if (game::ray_blocked(a, b, o.flight.pos, double(float(o.radius) + float(sh.radius)))) return false;   // 0x4dac66: float sum
    }
    if (const data::StarSystem* sy = system(sh.system)) for (const auto& bd : sy->bodies) {
        if (bd.kind == data::BodyKind::Belt) continue;
        const game::Vec3 q{double(bd.pos[0]), double(bd.pos[1]), double(bd.pos[2])};
        if (game::ray_blocked(a, b, q, double(float(body_model_radius(bd)) * 2.5f + float(sh.radius)))) return false;
    }
    return true;
}

// 0x4c2890 (ECX ship, EDX &desired, &forward): own motion 0x4f0bb0 (ship axes), lim = motion z · 40; per ship of the list 0x510440
// without itself, flags 0x4400004, "external camera", controller +0x134, other sector (0x4c31e0) and tractor target +0x4b8 the selection
// warp_avoid_candidate, then 0x4c1950. Positions node+0xbc (float), radii +0x3b0 (float), predictions +0x138… (update_path).
void Engine::avoid_ships_warp(int ship, game::Vec3& want, game::Vec3& fwd) {
    const ShipInst& sh = ships_[size_t(ship)];
    const double dt = 1.0 / game::kTicksPerSecond;   // 0x4a9b60
    constexpr int kFrameMs = 50;
    auto motion = [&](const ShipInst& s) {
        return game::estimate_motion(s.flight.pos, s.flight.rot, s.flight.vel, s.hist_pos[0], s.hist_pos[1], s.hist_rot[0], kFrameMs, kFrameMs);
    };
    auto node = [](const ShipInst& s) { return game::Vec3{double(float(s.flight.pos[0])), double(float(s.flight.pos[1])), double(float(s.flight.pos[2]))}; };
    const game::Vec3 vel = motion(sh).vel;
    const double lim = vel[2] * 40.0;                       // [0x5a6ea8]
    const game::Vec3 vw = game::mat_vec(sh.flight.rot, vel);   // 0x4715e0
    const game::Vec3 own = node(sh);
    // 0x4f3940: order of processing – per list entry its tractor target (+0x4b8), otherwise itself if not towed (+0x4bc)
    auto order_of = [&](int k) {
        for (size_t j = 0; j < ships_.size(); ++j) {
            const ShipInst& c = ships_[j];
            const int e = c.combat.tractor_target >= 0 ? c.combat.tractor_target : (c.combat.tractored_by < 0 ? int(j) : -1);
            if (e == k) return int(j);
        }
        return int(ships_.size());
    };
    for (size_t j = 0; j < ships_.size(); ++j) {
        const ShipInst& o = ships_[j];
        if (int(j) == ship || o.hidden || o.deleted || o.camera || o.name == "external camera") continue;   // bit 0x4 not read (like avoid_obstacles)
        if (int(j) == sh.avoid_ctl.ignore) continue;   // controller +0x134
        if (o.system != sh.system || sh.combat.tractor_target == int(j)) continue;
        const game::Vec3 op = node(o);
        const game::Vec3 d{op[0] - own[0], op[1] - own[1], op[2] - own[2]};
        const game::Vec3 vo = game::mat_vec(o.flight.rot, motion(o).vel);
        if (!game::warp_avoid_candidate(d, lim, {vw[0] - vo[0], vw[1] - vo[1], vw[2] - vo[2]})) continue;
        game::avoid_ship_warp(want, fwd, sh.path, o.path, own, op, order_of(ship) < order_of(int(j)),
                              double(float(sh.radius)), double(float(o.radius)), dt);
    }
}

// TurnToClear movement (0x4dada0 from 0x4db07e, every step): direction = column 2 of the rotation; if it is blocked, the evasion direction
// 0x4da980 (0x4db073). Desired position after turn_to_clear_target, then RUpdateShipCoords mode 2 (0x4ca510: turn limiter 0x4c87c0,
// motion limited as in the GoToPlan) and the movement step. The time decision stays in step_warp (per engine tick instead of per flight tick).
bool Engine::step_warp_turn(int h) {
    auto wit = warp_seqs_.find(h);
    if (wit == warp_seqs_.end() || wit->second.phase != WarpSeq::Turn || h < 0 || size_t(h) >= ships_.size()) return false;
    ShipInst& me = ships_[size_t(h)];
    const double dt = 1.0 / game::kTicksPerSecond;
    game::Vec3 dir{me.flight.rot[2], me.flight.rot[5], me.flight.rot[8]};
    game::find_clear_direction(me.flight.rot, dir, [&](const game::Vec3& d) { return warp_path_clear(me, d); });
    const game::Vec3 want = game::turn_to_clear_target(me.flight.pos, dir, me.flight.vel[2], dt);
    game::steer_to(me.flight, me.def, want, dir, dt, ai_max_speed(me), true, true);
    game::FlightFlags f = flight_flags(h);
    f.controlled = true;   // 0x4c4570: plan +0x40c bit 2 (steered)
    game::movement_step(me.flight, me.def, dt, &me.power, f);
    update_path(h);
    return true;
}

// RWarpOut (0x4db440, every step): at the first step remember the starting position (plan +0x2c) and motion z (+0x44); desired position after
// warp_out_target, desired direction = forward; controller bit 0x20000 (0x4db93a) → RUpdateShipCoords mode 2 without limit (0x4ca999) and
// movement step with v = (0, 0, desired z) (0x4c7277). step_warp decides the conclusion after 3000 ms.
bool Engine::step_warp_out(int h) {
    auto wit = warp_seqs_.find(h);
    if (wit == warp_seqs_.end() || wit->second.phase != WarpSeq::Out || h < 0 || size_t(h) >= ships_.size()) return false;
    ShipInst& me = ships_[size_t(h)];
    WarpSeq& ws = wit->second;
    const double dt = 1.0 / game::kTicksPerSecond;
    if (!ws.out_started) { ws.out_started = true; ws.out_start = me.flight.pos; ws.out_u = me.flight.vel[2]; me.ai_target = -1; }   // 0x4aa600(0): empty controller target +0x54 and name +0x58
    game::Vec3 fwd{me.flight.rot[2], me.flight.rot[5], me.flight.rot[8]};
    game::Vec3 want = game::warp_out_target(me.flight.pos, ws.out_start, fwd, ws.out_u, dt);
    avoid_ships_warp(h, want, fwd);   // 0x4db8bd, before the outputs 0/1 (0x4db8c2)
    game::steer_to(me.flight, me.def, want, fwd, dt, ai_max_speed(me), false, true);
    game::FlightFlags f = flight_flags(h);
    f.controlled = true;   // 0x4c4570: plan +0x40c bit 2 (steered)
    f.free_vel = true;
    game::movement_step(me.flight, me.def, dt, &me.power, f);
    update_path(h);
    return true;
}

// RWarpIn2 (0x4dcbb0, every step): shift the target around objects (kind 1–4, up to 5 passes 0x4dc4d0) and ships (up to 5 passes 0x4dc860),
// step warp_in_step, evasion 0x4c2890, controller bit 0x20000 (RUpdateShipCoords mode 2 without limit) like RWarpOut.
// callback 0x540010: flag 0x1000000 off, warp off (0x510e60), log "in warp complete callback", setwarpcomplete.
bool Engine::step_warp_in(int h) {
    auto wit = warp_seqs_.find(h);
    if (wit == warp_seqs_.end() || wit->second.phase != WarpSeq::In || h < 0 || size_t(h) >= ships_.size()) return false;
    ShipInst& me = ships_[size_t(h)];
    WarpSeq& ws = wit->second;
    const double dt = 1.0 / game::kTicksPerSecond;
    game::Vec3 t = ws.in_target;
    const data::StarSystem* sy = system(me.system);
    for (int i = 0; sy && i < 5; ++i) {
        bool hit = false;
        for (const auto& bd : sy->bodies) {
            if (bd.kind == data::BodyKind::Belt) continue;
            const game::Vec3 q{double(bd.pos[0]), double(bd.pos[1]), double(bd.pos[2])};
            if (game::warp_in_push_target(t, me.flight.pos, q, double(float(body_model_radius(bd)) * 2.5f + float(me.radius) * 2.0f))) { hit = true; break; }
        }
        if (!hit) break;
    }
    for (int i = 0; i < 5; ++i) {
        bool hit = false;
        for (size_t j = 0; j < ships_.size(); ++j) {
            const ShipInst& o = ships_[j];
            if (int(j) == h || o.hidden || o.deleted || o.camera || o.name == "external camera") continue;
            if (int(j) == me.avoid_ctl.ignore || o.system != me.system || me.combat.tractor_target == int(j)) continue;
            if (game::warp_in_push_target(t, me.flight.pos, o.flight.pos, double((float(o.radius) + float(me.radius)) * 2.0f))) { hit = true; break; }
        }
        if (!hit) break;
    }
    std::vector<game::WarpSphere> obs;   // 0x4dbcc0: bodies as obstacles, radius as when shifting
    for (const auto& bd : sy ? sy->bodies : std::vector<data::Body>{}) {
        if (bd.kind == data::BodyKind::Belt) continue;
        obs.push_back({{double(bd.pos[0]), double(bd.pos[1]), double(bd.pos[2])}, double(float(body_model_radius(bd)) * 2.5f + float(me.radius) * 2.0f)});
    }
    // 0x4dbf30: evasion object of the controller (+0x9c) with radius +0xc0; the port keeps both on the agent.
    game::WarpSphere avoid;
    const game::WarpSphere* avoid_p = nullptr;
    if (auto it = plan_agents_.find(h); it != plan_agents_.end() && it->second) {
        const int ao = it->second->avoid_object;
        if (ao >= 0 && size_t(ao) < ships_.size()) { avoid = {ships_[size_t(ao)].flight.pos, it->second->avoid_dist}; avoid_p = &avoid; }
    }
    game::WarpInStep st = game::warp_in_step(ws.in, me.flight.pos, me.flight.rot, ws.in_target, t, dt, obs, avoid_p);
    avoid_ships_warp(h, st.want, st.dir);   // 0x4c2890
    game::steer_to(me.flight, me.def, st.want, st.dir, dt, ai_max_speed(me), false, true);
    game::FlightFlags f = flight_flags(h);
    f.controlled = true;
    f.free_vel = true;
    game::movement_step(me.flight, me.def, dt, &me.power, f);
    update_path(h);
    if (st.callback) {
        ws = WarpSeq{};
        warp_complete(h);
    }
    return true;
}

// callback 0x540010: net message 0x19 (0x464890(ship, 0)), log, setwarpcomplete (0x60717c) with the ship handle (0x540059).
// 0x54007c: external camera [0x61a9f8] present → 0x486ff0(camera, "off", 0, 0), for every ship: its follow plan (warp start 0x482ba0,
// camerafollow, log) stops. Without a controller (+0x408 = 0) 0x486ff0 discards "off"; so without a follow plan nothing changes.
void Engine::warp_complete(int h) {
    net_warp_done(h);
    log_line("in warp complete callback");     // 0x5d08f0
    call_warp_handler(warp_complete_, h, false);
    for (auto& c : ships_)
        if (c.camera) c.cam_follow.on = false;
}

// timers and plans of the warp sequence. Delay/Finish are entries of the event list (also run with an open station, stand still during the
// pause 0x410920), Turn/Out manoeuvre nodes (only while flying) with the wall clock 0x5520a0 (0x4dafe4, 0x4db622).
void Engine::step_warp(bool flight_runs) {
    std::vector<int> hs;
    for (const auto& [h, ws] : warp_seqs_) hs.push_back(h);
    for (int h : hs) step_warp_ship(h, flight_runs);
}

void Engine::step_warp_ship(int h, bool flight_runs, bool direct) {
    auto wit = warp_seqs_.find(h);
    if (wit == warp_seqs_.end()) return;
    if (wit->second.phase == WarpSeq::None || h < 0 || size_t(h) >= ships_.size()) { warp_seqs_.erase(wit); return; }
    ShipInst& me = ships_[size_t(h)];
    WarpSeq& ws = wit->second;   // The reference stays valid even if callbacks insert other ships (std::map)
    const uint32_t el = now_ - ws.t0;
    switch (ws.phase) {
    case WarpSeq::None: break;
    case WarpSeq::Delay:   // 0x53f980
        // event list 0x4107d0 (0x53f945, 750 ms), stands still during the pause; warp2 calls 0x53f980 directly (0x53f841), after a
        // station abort then through a 0 ms timer (0x53f9e8)
        if (!direct && (ev_halted() || el < (ws.immediate ? 0u : 750u))) break;
        if (station_ != Station::None) { end_station(); log_line("Warp: Aborting interface screen"); break; }   // 0x53e470/0x53d640, again after 0 ms
        if (ws.immediate) ws.turn_ms = 0;   // 0x53fa24: TurnToClear duration 0.0 s
        else {
            const int w = me.power.find("Warp");
            const double s = w >= 0 ? double(me.power.res[size_t(w)].activate_ms) * 0.001 - 0.75 : 0.0;   // 0x483160 → 0x4a36f0
            ws.turn_ms = uint32_t(std::max(0.0, s * 1000.0));   // 0x596b58 ftol
        }
        if (h == player_) {
            // 0x5400a0 (player ship only): 0x52d1b0(0, 0) camera mode 0; view = external camera [0x61a9f8] (0x525680), into the system of the
            // ship (0x527e10). Random 0x454090: s1 = r1 & 1 ? −1 : +1, s2 = r2 & 1 ? +1 : −1; 0x482c70(ship; s1·R·4, s2·R·0.5, R·4)
            // (R = +0x3b0, constants 0x5a8218 = 4, 0x5a821c = 0.5, float) places the camera and aligns it to the ship;
            // 0x482ba0(ship; |offset| · 0.75 (0x57add0, 0x5a8228), π/4) gives it the follow plan. Pause 0x440cf0(1)/(0) without
            // effect on the game; 0x5257b0 resets the proximity level (below).
            camera_mode_ = 0; chase_view_ = false;
            const int ci = camera_index();
            ShipInst& ship = ships_[size_t(player_)];
            ShipInst& cam = ships_[size_t(ci)];
            auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
            const float s1 = (rnd() & 1) ? -1.f : 1.f, s2 = (rnd() & 1) ? 1.f : -1.f;
            const float r = float(ship.radius);
            const float off[3] = {s1 * r * 4.f, s2 * r * 0.5f, r * 4.f};
            const game::Vec3 w = game::mat_vec(ship.flight.rot, {double(off[0]), double(off[1]), double(off[2])});
            const game::Vec3 q{ship.flight.pos[0] + w[0], ship.flight.pos[1] + w[1], ship.flight.pos[2] + w[2]};
            game::Vec3 dir{ship.flight.pos[0] - q[0], ship.flight.pos[1] - q[1], ship.flight.pos[2] - q[2]};
            const double dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            if (dl > 0) for (auto& c : dir) c /= dl;
            cam.system = ship.system;
            game::place_camera(cam.flight, &ship.flight, q, dir, 1.0 / game::kTicksPerSecond);   // 0x482c70 → 0x4c95e0
            cam.cam_follow = {};
            cam.cam_follow.on = true;
            prox_.stage = 0;   // 0x5401d1 → 0x5257b0(ship): same player → only proximity level ship+0x2b0 = 0 (0x5257bd, 0x5257d6)
            cam.cam_follow.target = player_;
            cam.cam_follow.radius = double(float(std::sqrt(double(off[0]) * off[0] + double(off[1]) * off[1] + double(off[2]) * off[2]))) * 0.75;
            cam.cam_follow.cone = 0.78539818525314331;   // 0x3fe921fb60000000
            ws.cam = ci;
        }
        play_warp_sound(me, ws.immediate ? "warpent2" : "warpent1");   // 0x53f390(ship+0x1b8, "warpent1"/"warpent2" 0x5d084c/0x5d0858)
        ws.phase = WarpSeq::Turn; ws.t0 = now_;
        break;
    case WarpSeq::Turn: {   // 0x4dada0
        if (!flight_runs) break;
        const game::Vec3 fwd{me.flight.rot[2], me.flight.rot[5], me.flight.rot[8]};
        const game::TurnStep st = game::turn_to_clear_step(el, ws.turn_ms, warp_path_clear(me, fwd), me.combat.disabled);
        if (st != game::TurnStep::Warp) break;   // Wait/Turn: movement per flight tick in step_warp_turn
        if (!warp_them(me)) {   // +0x40c = 0; clean-up 0x54035d: 0x53fae0, key lock off, view back to the ship (0x540376)
            ws.phase = WarpSeq::None;
            ws.cam = -1;
            if (h == player_) lock_keys(false);   // 0x540364: player ship only
            break;
        }
        // 0x5403a0 → 0x540430 → 0x540470: the destination only comes here from ship+0x460 (setwarpname, also from PreWarp) to +0x464
        if (const std::string t = resolve_system(me.warp_name); !me.warp_name.empty() && system(t)) ws.target = t;
        ws.phase = WarpSeq::Out; ws.t0 = now_;
        net_warp_done(h, true);   // 0x5404f0: +0x1cc |= 0x8000000, then 0x464890 with flag 1
        break;
    }
    case WarpSeq::Out:   // RWarpOut: finished if elapsed > 3.0 · 1000 ms (0x4db686 seta), then callback 0x53faf0
        if (!flight_runs || el <= 3000) break;
        // 0x53faf0 (flags 0x82000081 not mapped): +0x388 = 0; 0x52b680(ship, 1) hides (+0x1cc |= 0x400000); 0x57b230 sets
        // node+0xb0 (motion) = 0; 0x53f280(ship, 0): warp flash (entry in [0x607188] at the node position, see WarpFlash) and sound
        // "warpexp" (0x5d082c) through 0x53f390 into the ship sound slot +0x1b8 (ends warpent1/warpent2)
        set_ship_hidden(me, h, true);
        me.flight.vel = {0, 0, 0};
        warp_flashes_.push_back({me.system, me.flight.pos});
        play_warp_sound(me, "warpexp");
        ws.phase = WarpSeq::Finish; ws.t0 = ev_due(0);   // 1000 ms timer → 0x53fb80 (0x4107d0)
        break;
    case WarpSeq::In: break;   // RWarpIn2 per flight tick in step_warp_in
    case WarpSeq::Finish: {   // 0x53fb80 → 0x53fbc0 → 0x53fee0 → 0x540010
        if (ev_halted() || el < 1000) break;   // event list 0x4107d0 (0x53fb72), stands still during the pause
        const std::string target = ws.target;
        ws = WarpSeq{};           // 0x53fae0: flags 0x800000/0x8000000 off
        me.warp_name.clear();     // 0x53fbd3–0x53fbea: release warp destination +0x460 (before setwarpsuccess; +0x488 stays)
        set_ship_hidden(me, h, false);   // 0x53fb80: +0x388 = 0, 0x52b680(ship, 0) before 0x53fbc0
        // 0x53fbc0: arrival position +0x490 is written anew in every branch (planet data or error case 0), an end position set before
        // (setwarppositionoffset) therefore does not apply; the callback setwarpsuccess (ship, +0x488) may change it, only after that
        // comes the position from +0x490 (0x53fdb5). Arrival position from the planet data (game::warp_arrival_position), otherwise position 0.
        me.warp_final_set = false;
        // 0x53fbf7: take the tractor target +0x4b8 along; offset = Mᵀ·(target − own) in the own frame (0x57af30, float), change of system for
        // both (0x527e10)
        ws.tow = me.combat.tractor_target;
        if (ws.tow >= 0 && size_t(ws.tow) < ships_.size()) {
            const auto& tp = ships_[size_t(ws.tow)].flight.pos;
            ws.tow_offset = game::frame_offset(me.flight.rot, {float(tp[0]) - float(me.flight.pos[0]), float(tp[1]) - float(me.flight.pos[1]),
                                                              float(tp[2]) - float(me.flight.pos[2])});
        }
        ws.phase = WarpSeq::Arrival;
        ws.target = target;
        ws.pending_handler = enter_system(h, target);
        [[fallthrough]];
    }
    case WarpSeq::Arrival: {
        // 0x53fc67 also waits across a sayrun in the entry handler. Only then follow arrival position and warpdown.
        if (!ws.pending_handler.expired()) break;
        const int tow = ws.tow;

        if (tow >= 0 && size_t(tow) < ships_.size()) enter_system(tow, ws.target);
        {
            std::array<float, 3> p{0, 0, 0};
            const data::StarSystem* sy = system(me.system);
            bool ok = false;
            if (sy && me.system == view_system_) ok = game::warp_arrival_position(sy->bodies, me.warp_planet, p);
            else if (sy) {   // 0x5370c0 false: fresh record list at the stardate (0x535c30)
                std::vector<data::Body> fresh = sy->bodies;
                game::place_bodies(fresh, game::stardate(now_));
                ok = game::warp_arrival_position_records(fresh, me.warp_planet, p);
            }
            if (!ok) {
                p = {0, 0, 0};
                log_line("Couldn't get planet info, planet " + std::to_string(me.warp_planet) + " (" + me.system + ")");   // 0x5d08b4
            }
            me.flight.pos = {double(p[0]), double(p[1]), double(p[2])};
        }
        me.warp_final = me.flight.pos;
        ws.phase = WarpSeq::AfterWarpSuccess;
        call_warp_handler(warp_success_, h, false, me.warp_planet, &ws.pending_handler);   // setwarpsuccess (0x60719c)
        [[fallthrough]];
    }
    case WarpSeq::AfterWarpSuccess: {
        // M07 plays M07BARRI in the success handler. Its rest too belongs before the approach.
        if (!ws.pending_handler.expired()) break;
        ws.phase = WarpSeq::None;
        const int tow = ws.tow;
        const auto tow_off = ws.tow_offset;
        if (me.warp_final_set) { me.flight.pos = me.warp_final; me.warp_final_set = false; }   // 0x53fdb5: position = +0x490
        {   // 0x53fdf4–0x53fe22: z −= 400000 (clamp 0xca7ffffc), then 0x53f280(ship, 1): warp flash at this position (branch as when
            // disappearing, 0x53f29f–0x53f34c) and end the ship sound slot +0x1b8 (0x53f36e); for every ship before 0x53fee0
            game::Vec3 p = me.flight.pos;
            p[2] = double(game::warp_in_start_z(float(p[2])));
            warp_flashes_.push_back({.system = me.system, .pos = p, .arrival = true});
            cut_sound("warp" + std::to_string(h));
        }
        if (me.system != view_system_) {
            // 0x53fee0 → 0x5370c0 false (not in the shown system): only in a net game (0x463cd0, 0x53ffbe) the callback 0x540010; the position
            // is the end position +0x490 right away (0x53ffce), no approach, rotation stays; flag 0x1000000 is not set
            if (net_game_.active()) warp_complete(h);
            if (tow >= 0 && size_t(tow) < ships_.size()) {
                const auto o = game::frame_apply(me.flight.rot, tow_off);
                ships_[size_t(tow)].flight.pos = {double(float(me.flight.pos[0]) + o[0]), double(float(me.flight.pos[1]) + o[1]),
                                                  double(float(me.flight.pos[2]) + o[2])};
            }
            break;
        }
        // 0x53fdd5: start 400000 behind the end position (z), then WarpInPlan 0x483090 (target +0x490, acc 20000, vmax 600000, callback
        // 0x540010) from 0x53fee0. The player ship is always in the shown system (branch 0x463cd0 without approach is omitted).
        ws.in_target = me.flight.pos;
        me.flight.pos[2] = double(game::warp_in_start_z(float(me.flight.pos[2])));
        me.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // 0x53ff24: 0x57b1e0 on node+0x68 (branch 0x5370c0, player in the shown system)
        game::point_axes(me.flight.rot, me.flight.pos, ws.in_target, 2, 1, 0, 1);   // 0x53ff39: 0x57d400(2, 1, 0, 1) to the target +0x490
        if (h == player_) lock_keys(false);        // 0x53ff80/0x53ffa4: player ship only
        play_warp_sound(me, "warpdown");           // 0x53ffb6: 0x53f390(ship+0x1b8, 0x5d08e4)
        if (tow >= 0 && size_t(tow) < ships_.size()) {   // 0x53fe32: target = own position + M·offset (0x57aed0, M = new rotation), 0x57ae70
            const auto o = game::frame_apply(me.flight.rot, tow_off);
            ships_[size_t(tow)].flight.pos = {double(float(me.flight.pos[0]) + o[0]), double(float(me.flight.pos[1]) + o[1]),
                                              double(float(me.flight.pos[2]) + o[2])};
        }
        // 0x53ff7b–0x53ff9d: view back to the player ship (0x525680; with [0x61a9cc] 0x525690 with table 0x5d0d98), ws.cam is emptied above
        // +0x40c = 3 (0x483107): bit 1 = plan running (0x47ffc3) → phase In, bit 2 = steered (0x4c4570) → f.controlled
        ws.phase = WarpSeq::In; ws.t0 = now_;
        break;
    }
    }
}

// 0x5401f0 warpThem: [0x61a9f4] = 1, switch warp on silently (0x511a60 → 0x510fc0(res, 0), immediate path without activation time), [0x61a9f4] = 0.
// No warp resource or switched on → doWarp (0x540430 → 0x540510); if it succeeds, end position (0x540470) and warp off (0x510e60).
// Otherwise log "warpThem failed, warp not on" (0x5d090c/0x5d0924), message 1 (0x510bc0) and callback 0x51c1c0(warp, 1).
// The caller checks the destination ship+0x460 (player_warp). Port: if doWarp fails, it ends without a jump (clean-up 0x54035d not implemented).
bool Engine::warp_them(ShipInst& sh) {
    const int w = sh.power.find("Warp");   // ship+0x348
    if (w >= 0) { res_quiet_ = true; power_engage(sh, w); res_quiet_ = false; }
    if (w >= 0 && !sh.power.res[size_t(w)].online) {
        log_line("warpThem failed: warp not switched on");
        res_event(sh, "warp", 1);
        res_fail_callback(sh, "warp", 1);
        return false;
    }
    if (!do_warp(sh, w)) return false;
    power_disengage(sh, w);
    return true;
}

// 0x540510 doWarp: ship flags 0x82000081 (not mapped) or no warp resource → 0. Not switched on → message 1 and 0x51c1c0(warp, 1).
// Otherwise power for the jump (game::warp_engage); effective factor 0 → message 4 (M_DEFAULT_NOPOWER), 0x51c1c0(warp, 4), warp off (0x510e60).
// Then useWarp (callback res+0x70 = 0x51c5d0): towed (ship+0x4bc) or disabled (+0x1cc & 0x400) → 1; otherwise gate 0x51c270 with the
// script handler (setusehandler 'Warp'). If useWarp returns ≠ 0: log "doWarp failed, use() returned nonzero" (0x5d0940/0x5d0954), allocation
// stays; otherwise allocation and demand back (0x5407a2). Net game branch 0x463cd0/+0x4b8 → 0x528640 is omitted (no net game).
bool Engine::do_warp(ShipInst& sh, int w) {
    if (w < 0) return false;
    if (!sh.power.res[size_t(w)].online) {
        res_event(sh, "warp", 1);
        res_fail_callback(sh, "warp", 1);
        return false;
    }
    const game::WarpJump j = game::warp_engage(sh.power, w, sh.warp_desired);
    if (j.result < 0) {
        res_event(sh, "warp", 4);
        res_fail_callback(sh, "warp", 4);
        power_disengage(sh, w);
        return false;
    }
    bool fail = sh.combat.tractored_by >= 0 || sh.combat.disabled;
    if (!fail) {
        const int st = res_gate_state(sh, "warp");
        fail = st != 0;
        if (st) res_gate_reject(sh, "warp", st);
        else if (auto it = use_handlers_.find(std::to_string(handle_of(sh)) + ":warp"); it != use_handlers_.end() && it->second.s && it->second.proc >= 0) {
            // argument in the original &ship+0x460 (pointer to the warp destination, read by getwarptargetname 0x41d430 as *v); the port
            // resolves getwarptargetname through the ship, hence the ship handle. Through 0x42e9f0; allowed only for an integer ≠ 0 (0x51c432).
            const script::Cell arg = script::Cell::integer(to_handle(handle_of(sh)));
            std::string msg;
            const script::Cell c = it->second.s->call_handler(uint32_t(it->second.proc), {arg}, msg).value_or(arg);
            if (!msg.empty()) log_line(msg);
            fail = !((c.t & 0xF7FF) == script::T_INT && c.v != 0);
        }
        // lock time 0x51bc60 (+0x90, "Recharge: Warp"): no .SHP of the CD has one for Warp
    }
    if (fail) { log_line("doWarp failed: use() returned ≠ 0"); return false; }
    game::warp_restore(sh.power, w, j);
    return true;
}

// model of a background galaxy (0x537b00 chooses the folder)
const formats::Lwo& Engine::galaxy_mesh(const std::string& folder) {
    const std::string key = "#galaxy/" + folder;
    auto it = body_mesh_cache_.find(key);
    if (it == body_mesh_cache_.end())
        it = body_mesh_cache_.emplace(key, game::build_scene_model("objects/" + folder, folder + "_def", [this](const std::string& f) { return read_rel(f); }, "high")).first;
    return it->second;
}

// ring "sun corona" (OBJECTS/CRNA, 0x5d0298), the same model for haze and corona (0x469d10)
const formats::Lwo& Engine::corona_mesh() {
    auto it = body_mesh_cache_.find("#crna");
    if (it == body_mesh_cache_.end()) it = body_mesh_cache_.emplace("#crna", object_model("sun corona", nullptr)).first;
    return it->second;
}

// create the state at the first tick in the system (system setup 0x534de0: haze 0x535285, corona 0x535499 with crt_rand per outer point;
// the moment of the rand() draws is derived, not checked against the original), after that 0x468420 per 50 ms tick for kind 4.
void Engine::step_coronas(const std::string& name) {
    const data::StarSystem* sy = system(name);
    if (!sy) return;
    const formats::Lwo& ring = corona_mesh();
    if (ring.points.empty()) return;
    if (corona_system_ != name) {
        coronas_.clear();
        corona_system_ = name;
        for (const auto& b : sy->bodies) {
            if (b.kind == data::BodyKind::Sun) coronas_[b.name] = game::corona_init(ring.points, [this] { return crt_rand(); });
            else if (b.kind == data::BodyKind::Planet && game::body_has_haze(b.texture())) coronas_[b.name] = game::haze_init(ring.points);
        }
    }
    auto rnd = [this] { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
    // object list 0x468880 (in the main step after 0x5228a0, 0x444f41): per object tick 0x468420, then node tick 0x468950 → 0x57d260
    for (const auto& b : sy->bodies)
        if (auto it = coronas_.find(b.name); it != coronas_.end()) {
            if (b.kind == data::BodyKind::Sun) game::corona_step(it->second, 50, rnd);
            game::ring_spin_step(it->second);
        }
}

void Engine::step_flight_ticks(uint32_t now) {
    if (!space_view_ || dialog_halts_sim() || player_ < 0 || size_t(player_) >= ships_.size()) { flight_last_ms_ = now; return; }
    flight_accum_ += double(now - flight_last_ms_) * game::kTicksPerSecond / 1000.0;
    flight_last_ms_ = now;
    int n = int(flight_accum_);
    flight_accum_ -= n;
    n = std::min(n, 10);
    // 0x4341f0: handlers of held keys (also mouse buttons, 0x434750) run at most every 100 ms; held fire therefore repeats
    // 0x4341f0 is only called by the main loop 0x444e30 (after 0x5430e0), not by the frame body 0x444ea0: in navigation and stations
    // (own loops through 0x53d670) the held keys and joystick buttons therefore have no effect, the flight goes on.
    const bool keys_off = keys_locked_ || nav_ || station_ != Station::None;
    if (keys_off || !mouse_fire_view()) mouse_fire_ = {};
    const bool mouse1 = mouse_fire_[0].held || mouse_fire_[0].pressed, mouse2 = mouse_fire_[1].held || mouse_fire_[1].pressed;   // port addition
    const bool fire1 = mouse1 || (!keys_off && bindings_.direct_held(20, held_dik_, shift_held())), fire2 = mouse2 || (!keys_off && bindings_.direct_held(19, held_dik_, shift_held()));
    const bool poll_due = now >= held_poll_next_ms_;   // 0x434231: esi = deadline reached
    // 0x434229/0x434288: the timer continues as soon as a key is pressed and the time is up; then 0x434299 (without Shift,
    // table [0x5f9458]) or 0x4343b3 (Shift 0x61b5ea/0x61b5f6, table [0x5f9d44]) calls the handler of every held key (0x4341c0).
    // The port computes fire (19, 20) separately here; all other actions (also flight 3–15: steps 0x4371e0/0x4372b0, stop 0x437410)
    // run through trigger_action.
    if (!keys_off && (!held_dik_.empty() || mouse1 || mouse2) && poll_due) {
        held_poll_next_ms_ = now + 100;
        for (MouseFire& m : mouse_fire_) m.pressed = false;
        if (fire1 && player_ >= 0) fire_phasers(player_);                   // 20 primary fire
        if (fire2 && player_ >= 0) fire_photon(player_);                    // 19 secondary fire
        std::set<int> due;
        for (int d : held_dik_)
            for (int a : bindings_.actions_for(shift_held() ? KeyList::Shift : KeyList::Direct, d))
                if (a != 19 && a != 20) due.insert(a);
        for (int a : due) trigger_action(a);
    }
    // 0x4344a8–0x434543: after that the joystick buttons 1–8 through the direct table [0x5f9458] (also with Shift); without a pressed key
    // 0x434236 jumps past the new deadline (0x434288), so with the joystick alone the handlers run at every poll
    if (!keys_off && poll_due && player_ >= 0)
        for (size_t i = 0; i < 8; ++i)
            if (joy_state_[i])
                for (int a : bindings_.actions_for(KeyList::Direct, kJoyButtons[i].direct)) {
                    if (a == 20) fire_phasers(player_);
                    else if (a == 19) fire_photon(player_);
                    else trigger_action(a);
                }
    log_held_actions();
    ShipInst& me = ships_[size_t(player_)];
    // 0x43458b: if no turning step ran in this call ([0x5f9d00] == 0) and the deadline has passed, the desired rotation decays (0x4345c0),
    // axis 0 only without a joystick (0x443140 = [0x5c3e74]). Without a held key the deadline stays, the decay then runs per frame.
    if (!keys_off && poll_due && !rot_key_step_) game::decay_target_ang(me.flight, me.def, !joy_on_);
    rot_key_step_ = false;   // 0x434218: [0x5f9d00] = 0 at the start of the next call
    // 0x445600 (after the keys 0x4341f0 in the same frame, 0x444e8d/0x444f2d): with a joystick ([0x5c3e74]) desired ω axis 0 = y · +0x2d0 · −1/64,
    // axis 1 = x · +0x2d4 · 1/64 (0x5a6258/0x5a625c) through 0x51e3e0 (limit 0x51e430). 0x445600 does not check the key lock [0x5c31f8].
    if (joy_on_ && joy_cal_ && joy_.present) {
        int jx = 0, jy = 0;
        joy_axes(*joy_cal_, joy_, jx, jy);
        me.flight.target_ang[0] = float(-jy / 64.0 * float(me.def.max_angular_velocity[0] * game::kShpVelScale));
        me.flight.target_ang[1] = float(jx / 64.0 * float(me.def.max_angular_velocity[1] * game::kShpVelScale));
        game::clamp_target_ang(me.flight, me.def);
    }
    for (int i = 0; i < n; ++i) {
        step_coronas(ships_[size_t(player_)].system);   // order relative to the ships open (object tick 0x468420)
        // 0x5228a0 runs the ship list from [0x6035e0] through +0x4c8; the external camera is at the front there (0x4435a0 → 0x527dd0), its plan
        // (0x51ed10 → 0x51f206 0x4c7d50 → 0x4aafc0) therefore reads the player position before the player's step in the same tick
        step_chase_cam();
        // player ship with an AI plan (log scene, 0x432bf6): the plan sets the desired values instead of the keys
        if (!step_ai_goto(player_) && !step_warp_turn(player_) && !step_warp_out(player_) && !step_warp_in(player_)) {
            ShipInst& p = ships_[size_t(player_)];
            game::movement_step(p.flight, p.def, 1.0 / game::kTicksPerSecond, &p.power, flight_flags(player_));
            update_path(player_);
        }
        // frame sequence 0x444f3c → 0x444f46 → 0x444f4b → 0x444f50: first all ships (movement/AI), then torpedoes/beams, then collisions
        step_ai(); drag_tractored(); step_torpedoes(); step_ship_collisions();
        for (auto& o : ships_) if (!o.object_dir.empty() && !o.deleted) step_ship_animation(o, uint32_t(1000 / game::kTicksPerSecond));   // object tick 0x468880 (0x4688d6–0x468921)
        for (size_t k = 0; k < ships_.size(); ++k) {   // 0x51ed10 per ship: shield flashes (0x51f218) before the cloak (0x51f3f9)
            auto& s = ships_[k];
            if (s.deleted) { s.combat.handle_gone = true; continue; }   // 0x5228e0: 0x2000000 (deleteobject 0x512ec8) → removal 0x5133c0 zeroes the handle entry
            if (s.combat.alive && !s.deleted) {   // 0x51ed80/0x51eebf before the shield flashes; death of the crew returns from the tick (0x51eebe)
                const bool dying = s.crew_dying;
                step_life_support(int(k));
                if (dying) continue;
            }
            if (s.combat.alive && s.shield_flash) game::shield_flash_step(*s.shield_flash, int(1000 / game::kTicksPerSecond), script_rand_);
            if (s.combat.dying && !s.deleted) {   // 0x51f21d: flag 1 → dying phase instead of cloak
                auto& c = s.combat;
                if (c.death_waiting) {   // 0x51ed2a: bit 0x8000 → per tick a light like 0x51f3e2 (0x51ed6c), then 0x5260d0 again
                    add_hit_light(int(k), {0, 0, 0}, 10.f, game::kExplosionFire2, 4, s.system);
                    finish_ship(int(k)); continue;
                }
                if (c.dying_fx_ms == -1 || s.model.points.empty()) { finish_ship(int(k)); continue; }   // 0x51f231 / without scene 0x51f286 → 0x51f398
                const int dt = int(1000 / game::kTicksPerSecond);   // 0x4431a0: frame time
                c.dying_ms += dt; c.dying_fx_ms += dt;
                if (c.dying_ms >= 1500) {   // 0x51f269: +0x1d8 ≤ +0x1d4 → large explosion, +0x1dc = −1 (0x51f3e7)
                    add_hit_light(int(k), {0, 0, 0}, 10.f, game::kExplosionFire2, 4, s.system);   // 0x51f3e2: size 10, light 1, node = ship, position 0 (0x57b230)
                    c.dying_fx_ms = -1;
                }
                else if (c.dying_fx_ms >= 250) {               // 0x51f271: small explosion at a random point of the model
                    // part list [ship+0x3e8]+4 = scene objects in LWS order, +0x36 point count, +0x1c points (file × scale);
                    // gdb 2026-11-29 (Grissom, parts 81/218/44/47/47): draw & 1 = 0 → none (0x51f29e); otherwise part = draw % count, draw
                    // again until one has points (0x51f2a6–0x51f2cf, the counter 0x51f2d1 is unreachable), point = draw % point count
                    // (0x51f2ff); size 4 · +0x1d4/+0x1d8 + 0.5, light 1, node = part (0x51f350)
                    auto rnd = [this] { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
                    const auto& base = s.model.part_point_base;
                    const size_t parts = base.empty() ? 0 : base.size() - 1;
                    bool any = false;   // port guard: without points the original would draw endlessly
                    for (size_t p = 0; p < parts; ++p) any = any || base[p + 1] > base[p];
                    if (any && (rnd() & 1)) {
                        size_t part = 0;
                        do part = size_t(rnd()) % parts; while (base[part + 1] == base[part]);
                        const size_t pt = base[part] + size_t(rnd()) % (base[part + 1] - base[part]);
                        add_hit_light(int(k), s.model.points[pt], 4.f * float(c.dying_ms) / 1500.f + 0.5f, game::kExplosionFire1, 5, s.system);
                        if (pt < s.model.uv_points.size())   // node point +0x1c for 0x412130
                            for (size_t a = 0; a < 3; ++a) hit_lights_.front().part_local[a] = s.model.uv_points[pt][a] * s.model.point_scale;
                    }
                    c.dying_fx_ms = 0;                         // 0x51f355
                }
                continue;
            }
            step_cloak(s);
            step_ship_animation(s, uint32_t(1000 / game::kTicksPerSecond));
            // 0x51f637: clear area damage bit 0x1000, noted blowups through 0x529560 (dying 0x2000000: 0x51ed24 skips
            // the tick). The port does not distinguish special states of the tick with early return (0x51ed2a bit 0x80, 0x51eebe, 0x51f3a4).
            if (!s.combat.alive || !s.combat.blowup_deferred) continue;
            s.combat.blowup_deferred = false;
            for (const int b : game::take_pending_blowups(s.power)) {
                log_line("Resource " + s.power.res[size_t(b)].name + " blowing up");   // 0x5cf45c
                if (game::blowup_hits_main_body(s.res_areas[size_t(b)], s.model)) {
                    destroy_ship(int(k));                                               // 0x529955
                    log_line("Found main body, blowing up ship");                       // 0x5cf438
                    continue;   // the loop 0x51f669 keeps running; destroy_ship returns for the dead ship
                }
                game::DamageOutcome det;   // 0x529601: split off the part (game::blowup_detach)
                det.off = [this, &s](int rr) { power_disengage(s, rr); };
                std::vector<int> walked;
                const auto removed = game::blowup_detach(b, s.power, s.res_areas, s.model, s.combat.disabled, det, &walked);
                game::clear_bank_parts(s.combat, walked);
                blowup_parts(int(k), removed);
                const OutcomeFlags h = apply_outcome(int(k), det);
                if (h.newly_disabled) ship_disabled_events(int(k));
                if (h.destroyed) destroy_ship(int(k));
            }
        }
        // 0x4120a0 (frame sequence 0x444f5a after ship tick 0x5228a0, torpedoes, beams and collisions 0x445460): every explosion light
        // created in this frame fades once in the same frame
        step_hit_lights();
        // 0x468880 after 0x5228a0: orbit controller 0x483600 → 0x483650 only computes when the stardate has changed (+0x2c, 0x48367b)
        if (const uint32_t sd = game::stardate(now_); sd != orbit_stardate_) {
            orbit_stardate_ = sd;
            place_system_bodies(ships_[size_t(player_)].system);
        }
    }
    if (movie_mode_ && player_ >= 0) ships_[size_t(player_)].power.limping = true;   // stays set while an external camera is the player for a moment
    step_planet_proximity();
}

double Engine::body_model_radius(const data::Body& b) {
    const std::string label = lower(b.texture_label);
    if (label.empty()) return 0;
    if (const auto it = body_radius_cache_.find(label); it != body_radius_cache_.end()) return it->second;
    const double r = game::model_radius(body_mesh(b));
    body_radius_cache_[label] = r;
    return r;
}

const formats::Lwo& Engine::body_mesh(const data::Body& b) {
    const std::string label = lower(b.texture_label);
    auto it = body_mesh_cache_.find(label);
    if (it == body_mesh_cache_.end()) it = body_mesh_cache_.emplace(label, label.empty() ? formats::Lwo{} : object_model(label, nullptr)).first;
    return it->second;
}

// object definition by "Name:" of objects/<dir>/<dir>.obj (0x4682f0, case-insensitive), model of the scene "default"
// (otherwise <dir>_def) in high level. Unknown: empty model.
formats::Lwo Engine::object_model(const std::string& label, std::string* dir_out, std::string* type_out, std::vector<ShipInst::AnimClip>* anims_out) {
    for (const auto& [rel, path] : files_) {
        if (rel.rfind("objects/", 0) != 0 || rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".obj") != 0) continue;
        const auto txt = formats::read_file(path);
        const auto def = data::parse_shipdef(std::string(txt.begin(), txt.end()), "");
        if (lower(def.name) != lower(label)) continue;
        const std::string dir = rel.substr(0, rel.rfind('/'));
        const std::string scene = def.animations.count("default") ? def.animations.at("default") : dir.substr(dir.rfind('/') + 1) + "_def";
        if (dir_out) *dir_out = dir;
        if (type_out) *type_out = def.object_type;
        if (anims_out)
            if (const auto sb = read_rel(dir + "/HIGH/" + scene + ".lws"); !sb.empty())
                try {
                    formats::Lws lws = formats::parse_lws(std::string(sb.begin(), sb.end()));
                    const int fc = std::max(1, lws.frame_count()), fms = lws.fps > 0 ? std::max(1, int(1000.0f / float(lws.fps))) : 33;   // 0x43f1f1
                    anims_out->push_back({"default", lower(scene), "", 1, fc, fms, std::move(lws)});
                } catch (...) {}
        return game::build_scene_model(dir, scene, [this](const std::string& f) { return read_rel(f); }, "high");
    }
    return {};
}

// proximity to celestial bodies (0x445460 → 0x52c550, player ship only). Sphere test 0x52c430 with
// ship radius (ship+0x3b0) + body radius·k: planet/sun crash at k = 1.5 (0x5a7f14), moon/asteroid at k = 1.
// Crash: "Ran into planet/sun" or "asteroid/moon", "Hull Body" 100 points in mode 4, ship destroyed (0x526020).
// Planet/sun only: level 1 at 2.5·r ("Getting too close to planet"), level 2 at 2·r ("Too close to planet"), plus every 100 ms
// "Hull Body" 2 points in mode 4; if the ship is disabled after that (ship+0x1cc 0x400), it is destroyed (0x52c8e7).
// No special case after moving/jumping (0x52c60a checks on every call); exempt is the external camera [0x61a9f8] (0x52c57c),
// which the scripts briefly make the player before moving (shipsetplayer, e.g. M06X 0x00bfa8).
// kinds from the .SYS (0x535e80…): PLAN 1, MOON 3, SUN 4, BELT 6 (without a model, does not take part); the port has no asteroids (kind 2) yet.
// body radius from the model (body_model_radius), not from the .SYS field +0x28 (Body::focal_distance is an orbit value, sign = direction of revolution, 0x5350b5).
void Engine::step_planet_proximity() {
    if (player_ < 0) return;
    ShipInst& me = ships_[size_t(player_)];
    if (!me.combat.alive || me.deleted || me.hidden || me.camera) return;   // ship+0x1cc 0x2400001 (part: hidden); camera 0x52c57c
    const data::StarSystem* sy = system(me.system);
    if (!sy) return;
    // after a change of system ship+0x2b4 still points to a body of the old system and matches no new one; the level +0x2b0 stays.
    if (prox_system_ != me.system) { prox_system_ = me.system; if (prox_.body >= 0) prox_.body = -2; }
    for (size_t i = 0; i < sy->bodies.size(); ++i) {
        const auto& b = sy->bodies[i];
        if (b.kind == data::BodyKind::Belt) continue;
        const double r = body_model_radius(b);
        if (r <= 0) continue;
        const bool big = b.kind == data::BodyKind::Planet || b.kind == data::BodyKind::Sun;   // kind 1/4 ("planet/sun"), otherwise 2/3
        const game::Vec3 bp{double(b.pos[0]), double(b.pos[1]), double(b.pos[2])};
        const bool inside = game::spheres_touch(me.flight.pos, bp, me.radius, big ? double(float(r) * 1.5f) : r);
        if (inside && !god_ && !movie_mode_) {
            log_line(std::string("Ran into ") + (big ? "planet/sun" : "asteroid/moon"));
            collision_hull_hit(player_, 100);
            destroy_ship(player_);
            return;
        }
        if (!big) continue;
        const bool in25 = game::spheres_touch(me.flight.pos, bp, me.radius, double(float(r) * 2.5f));
        const bool in2 = game::spheres_touch(me.flight.pos, bp, me.radius, double(float(r) * 2.0f));
        const game::ProximityStep st = game::proximity_step(prox_, int(i), in25, in2, now_);
        if (st.warn) {
            log_line(st.warn == 2 ? "Too close to planet" : "Getting too close to planet");
            const auto& m = planet_warn_[st.warn - 1];
            if (!m.text.empty() && dialogs_enabled_) msg_queue_.push_back({m.speaker, m.text, m.voice});
        }
        if (st.heat) {
            collision_hull_hit(player_, 2);
            if (me.combat.disabled && !god_ && !movie_mode_) { destroy_ship(player_); return; }
        }
        if (prox_.body != int(i) && !st.left) continue;
        // rumble sound (0x52c887, 0x52c8f6–0x52ca2f) in sound slot +0x1c0: off on leaving both zones; otherwise x = max(0, distance of the centres − 2·r),
        // above 0.5·r off, below it volume ftol((0.5·r − x) / (0.5·r) · 32767); created anew as rumble.sfx (channel 0x15, kind 8, repeat count 0xffff)
        const std::string ch = "rumble" + std::to_string(player_);
        if (st.left || (!in25 && !in2)) { if (rumble_ship_ >= 0) { cut_sound("rumble" + std::to_string(rumble_ship_)); rumble_ship_ = -1; } continue; }
        const float r2 = float(r) * 2.0f, r25 = float(r) * 2.5f;
        float d[3];   // node positions +0xbc as float, difference per axis as float (0x52c8f6)
        for (int k = 0; k < 3; ++k) d[k] = float(double(b.pos[size_t(k)]) - double(float(me.flight.pos[size_t(k)])));
        const float span = r25 - r2;
        float x = float(std::sqrt(double(d[0]) * d[0] + double(d[1]) * d[1] + double(d[2]) * d[2]) - double(r2));   // 0x57add0
        if (x < 0.f) x = 0.f;
        if (span < x) { if (rumble_ship_ >= 0) { cut_sound("rumble" + std::to_string(rumble_ship_)); rumble_ship_ = -1; } continue; }
        const int vol = int((span - x) / span * 32767.f);
        if (rumble_ship_ == player_) { sound_volumes_.push_back({ch, float(vol) / 32767.f * float(opts_.sound_volume) / 32767.f}); if (sound_volumes_.size() > 64) sound_volumes_.erase(sound_volumes_.begin()); }
        else {
            rumble_ship_ = player_;
            if (play_sound("rumble.sfx", float(vol) / 32767.f)) { sound_queue_.back().name = ch + ":rumble"; sound_queue_.back().loop = true; }
        }
    }
}

} // namespace sfa::engine
