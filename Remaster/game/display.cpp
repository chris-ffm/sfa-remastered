#include "display.hpp"
#include "model_library.hpp"

#include "alert_light.hpp"
#include "camera_shots.hpp"
#include "chase_camera.hpp"
#include "console_view.hpp"
#include "hud_glitch.hpp"
#include "foreign_model.hpp"
#include "frame_bench.hpp"
#include "gl.hpp"
#include "mission_title.hpp"
#include "passage.hpp"
#include "screen2d.hpp"
#include "settings.hpp"
#include "space_renderer.hpp"
#include "text_renderer.hpp"
#include "vector_graphics.hpp"
#include "weapon_sounds.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <set>
#include <tuple>

namespace sfa::remaster {

namespace {
constexpr int kWide = 854;   // 16:9 at 480 lines
}

struct Display::Impl {
    SDL_Window* win = nullptr;
    SDL_GLContext ctx = nullptr;
    Screen2D screen;
    SpaceRenderer space;
    TextRenderer text;
    MissionTitle title;
    Passage passage;
    HudGlitch glitch;
    ChaseCamera chase;
    CameraShots shots;
    AlertLight alert;
    formats::Rgba last;   // picture of the engine shown last
    bool on = false;
    std::vector<engine::DisplayOption> options = default_options();   // state with the rendering switched off, or for a new engine
    bool options_read = false;   // options.cfg applies only at the first switching on
    bool wide = false;    // picture shown last in widescreen
    ModelLibrary library;
    WeaponSounds sounds;
    std::vector<std::string> ship_ids;               // ship folder per entry of the page MODELS
    std::vector<std::vector<std::string>> ship_files;   // plus the files of the choices (0 = original, empty)
    std::vector<std::string> notes;                  // result of the last import
    std::map<std::string, game::MountSet> mounts;    // phaser points per ship folder, state mounts_revision of the library
    int mounts_revision = -1;
    int shown_revision = -1, shown_language = -1;
    bool foreign_on = true, shown_foreign = true;

    void push_mounts(engine::Engine& game, bool want) {   // give the phaser points of the assigned models to the game
        if (mounts_revision != library.revision()) {
            mounts.clear();
            for (const auto& [ship, file] : library.files())
                if (auto m = read_mounts(file.substr(0, file.rfind('|'))); !m.mounts.empty()) mounts[ship] = std::move(m);
            mounts_revision = library.revision();
        }
        static const std::map<std::string, game::MountSet> none;
        if (const auto& set = want ? mounts : none; game.phaser_mounts() != set) game.set_phaser_mounts(set);
    }
    void show_items(engine::Engine& game) {   // build the page MODELS from the library
        using engine::PortText;
        const int lang = game.text_language();
        std::vector<std::pair<std::string, engine::DisplayItem>> rows;
        for (const auto& t : game.ship_types()) {
            const std::string& id = t.id;
            if (id.rfind("db", 0) == 0 || id.rfind("hlk", 0) == 0) continue;   // debris, wrecks, animals, probes, mines and jokes have no counterpart
            if (const std::set<std::string> skip{"bomb", "cage", "face", "fprb", "hcp", "prob", "mimk", "snak", "min2"}; skip.count(id)) continue;
            const size_t c = t.ship_class.find(" Class ");
            rows.push_back({id, {t.name, c == std::string::npos || id == "klid" ? t.name : t.ship_class.substr(0, c), {port_text(PortText::ItemOriginal, lang)}, 0}});
        }
        std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.name < b.second.name; });
        std::vector<engine::DisplayItem> items;
        ship_ids.clear(); ship_files.clear();
        for (auto& [id, item] : rows) {
            std::vector<std::string> files{{}};
            const auto* now = library.assigned(id);
            for (const auto* m : library.models_for(id)) {
                if (m == now) item.choice = int(files.size());
                files.push_back(m->file);
                item.choices.push_back(m->name);
            }
            ship_ids.push_back(id); ship_files.push_back(std::move(files)); items.push_back(std::move(item));
        }
        std::vector<std::string> lines = notes;
        if (lines.empty()) lines.push_back(port_text(PortText::ItemsHint, lang));
        if (!foreign_on) lines.insert(lines.begin(), port_text(PortText::ItemsOff, lang));
        game.set_display_items(std::move(items), std::move(lines));
        space.set_ship_models(foreign_on ? library.files() : std::map<std::string, std::string>());
        shown_revision = library.revision(); shown_language = lang; shown_foreign = foreign_on;
    }
    void take_items(engine::Engine& game) {   // take over the choice of the player
        const auto& items = game.display_items();
        for (size_t i = 0; i < items.size() && i < ship_files.size(); ++i) {
            const auto* now = library.assigned(ship_ids[i]);
            const std::string& want = ship_files[i][size_t(items[i].choice)];
            if (want != (now ? now->file : std::string())) library.assign(ship_ids[i], want);
        }
        if (shown_revision != library.revision() || shown_language != game.text_language() || shown_foreign != foreign_on) show_items(game);
    }
    void draw_preview(const engine::Engine& game, const Rect& area, int h) {
        const double k = double(area.h) / 480.0;
        const auto field = [&](const engine::MenuRect& p) { return Rect{area.x + int(std::lround(p.x * k)), area.y + int(std::lround(p.y * k)), int(std::lround(p.w * k)), int(std::lround(p.h * k))}; };
        if (const auto& v = game.ship_preview(); v && !v->planet.empty()) space.draw_planet(*v, game.clock_ms(), field({v->x, v->y, v->w, v->h}), h, game.display_ramp());
        else if (v) {
            const auto* own = foreign_on ? library.assigned(v->id) : nullptr;
            space.draw_model(*v, own ? library.path(own->file) : std::string(), field({v->x, v->y, v->w, v->h}), h, game.display_ramp());
        }
        const auto m = game.display_item_model();
        if (!m) return;
        const auto& items = game.display_items();
        const size_t i = size_t(std::find_if(items.begin(), items.end(), [&](const auto& x) { return &x == game.display_item(); }) - items.begin());
        if (i >= ship_files.size()) return;
        const std::string& file = ship_files[i][size_t(items[i].choice)];
        space.draw_model(*m, file.empty() ? file : library.path(file), double(game.remaster_view().now_ms % 12000u) / 12000.0 * 6.28318530718, field(engine::kItemPreview), h, game.display_ramp());
    }

    PointerTurn pointer_turn;
    int pointer_x = 0, pointer_y = 0; uint32_t pointer_ms = 0;   // last movement
    void pointer(const engine::Engine& game, const Rect& area, int width, int w, int h) {
        const auto& p = game.external_pointer();
        if (p.x != pointer_x || p.y != pointer_y) { pointer_x = p.x; pointer_y = p.y; pointer_ms = game.clock_ms(); }
        // space pictures without a pointer; at the edge of the full screen HUD, where a click changes the view, only while it moves
        if (game.pointer_idle() || (game.hud_active() && game.clock_ms() - pointer_ms > 2000)) return;
        const auto roll = pointer_turn.update(pointer_roll(p.name, p.frame), game.clock_ms());
        if (p.visible) text.draw_pointer(pointer_graphic(p.name, p.frame, roll), p.x + .5, p.y + .5, width, game.display_ramp(), area, w, h);
    }
    enum Click { kRadarClick = 1, kChaseClick, kHudClick, kBridgeClick };
    static engine::Engine::ExtraRegion radar_field() {   // dark area of the radar computer on the double console
        const ConsoleScreen& c = kConsoleScreens[0];
        const auto at = [](double v) { return int(std::lround(v)); };
        const int top = at(c.flat[1]), bottom = at(c.flat[3]);
        return {kRadarClick, false, {{at(c.edges[0]), top}, {at(c.edges[1]), top}, {at(c.edges[3]), bottom}, {at(c.edges[2]), bottom}}, "chase", 0, "FullView"};
    }
    // upper and lower edge of the full screen HUD (areas "history" and "go-back" of fullscr.sdf): one leads to the bridge, the other between HUD and chase view
    static std::vector<engine::Engine::ExtraRegion> mouse_fields(bool chase) {
        const auto edge = [](int id, bool top, const char* target) {
            const int y0 = top ? 0 : 433, y1 = top ? 55 : 480;
            return engine::Engine::ExtraRegion{id, true, {{0, y0}, {640, y0}, {640, y1}, {0, y1}}, "default", top ? 0 : 12, target};
        };
        return {radar_field(), edge(chase ? kBridgeClick : kChaseClick, true, chase ? "Mainview" : ""), edge(chase ? kHudClick : kBridgeClick, false, chase ? "" : "Mainview")};
    }
    bool outside_wanted = false, shot_wanted = false;   // keys on the bridge: chase view at once, camera move after the travel through the main viewer
    void start_shot(engine::Engine& game, const CameraShots::Frame& f) {
        if (const std::string why = shots.start({}, -1, f, game.clock_ms()); !why.empty()) game.log_line("shot: " + why);
    }
    std::string hint; uint64_t hint_until = 0;          // answer to a key at the bottom right of the window
    const std::string& corner_text(const std::string& corner) const { return SDL_GetTicks() < hint_until ? hint : corner; }
    void set_chase(engine::Engine& game, bool want) {
        chase.set_chase(want);
        game.save_display_value("chase", {want, 0});
    }
    void place_camera(engine::Engine& game) {   // before frame(): chase view and target zoom
        ChaseCamera::Setup s;
        s.size = game.chase_tuning("size"); s.low = game.chase_tuning("low"); s.tilt = game.chase_tuning("tilt");
        s.turn = game.chase_tuning("turn"); s.bank = game.chase_tuning("bank"); s.zoom = game.chase_tuning("zoom");
        ChaseCamera::Frame f;
        const auto& ships = game.ships();
        const auto v = game.remaster_view();
        if (const int me = game.player(); on && me >= 0 && size_t(me) < ships.size()) {
            const auto& sh = ships[size_t(me)];
            f.active = v.space_view && !v.menu_in_flight && !v.chase_view && !v.player_is_camera && v.logbook_cam < 0 && v.warp_cam < 0 &&
                       game.debug_active_screen() == "fullview";
            f.hold = passage.view() == Passage::View::Bridge || passage.running();
            std::tie(f.pos, f.rot) = game.cockpit_axes();
            f.ang = sh.flight.ang;
            for (size_t i = 0; i < 3; ++i) f.max_ang[i] = sh.def.max_angular_velocity[i] * game::kShpVelScale;
            f.radius = sh.radius;
            if (const int t = sh.combat.target; t >= 0 && size_t(t) < ships.size() && t != me) {
                const auto& tg = ships[size_t(t)];
                if (tg.system == sh.system && !tg.deleted && !tg.cloaked() && tg.radius > 0 && (!tg.object_dir.empty() || (tg.combat.alive && !tg.hidden)))
                    f.target = ChaseCamera::Target{t, tg.flight.pos, tg.radius};
            }
        }
        if (f.active)
            if (const auto& sh = ships[size_t(game.player())]; sh.combat.aim_phaser || sh.combat.aim_photon) {
                f.aim = game::kPhaserRange;
                if (f.target) f.aim = std::clamp(std::hypot(f.target->pos[0] - f.pos[0], f.target->pos[1] - f.pos[1], f.target->pos[2] - f.pos[2]), 1.0, game::kPhaserRange);
            }
        // from the bridge the main viewer always leads into the HUD, the radar field straight into the chase view
        const int click = game.take_extra_click();
        if (click == kChaseClick || click == kHudClick) set_chase(game, click == kChaseClick);
        game.set_extra_regions(on ? mouse_fields(chase.chase()) : std::vector<engine::Engine::ExtraRegion>{});
        if (click == kRadarClick || std::exchange(outside_wanted, false)) chase.start_outside();
        else if (f.active && passage.view() == Passage::View::Bridge) chase.set_chase(false);
        chase.update(s, f, game.clock_ms());
        const CameraShots::Frame sf = shot_frame(game, v, f);
        if (const auto r = game.take_shot_request())
            if (const std::string why = shots.start(r->name, r->second, sf, game.clock_ms()); !why.empty()) game.log_line("shot " + r->name + ": " + why);
        if (shot_wanted && sf.active) { shot_wanted = false; start_shot(game, sf); }
        if (!game.hud_active()) shot_wanted = false;
        shots.update(sf, game.clock_ms());
        show_zones(game);
        game.set_external_view(shots.view() ? shots.view() : chase.view());
        space.set_lean(shots.view() ? game::Mat3{1, 0, 0, 0, 1, 0, 0, 0, 1} : chase.lean());
    }
    // places for the camera moves that need one
    std::vector<std::pair<ShotZone, Backdrop>> shot_zones(engine::Engine& game, const std::string& system) const {
        std::vector<std::pair<ShotZone, Backdrop>> zones;
        for (const auto& o : game.ships())
            if (o.def.id == "FSTA" && o.system == system && !o.deleted && !o.hidden && o.combat.alive) zones.push_back({station_zone(o.flight.pos, o.radius), Backdrop::Station});
        const auto at = [](const data::Body& b) { return game::Vec3{double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}; };
        if (const data::StarSystem* sys = game.debug_system(system)) {
            const auto sun = std::find_if(sys->bodies.begin(), sys->bodies.end(), [](const data::Body& b) { return b.kind == data::BodyKind::Sun; });
            if (sun != sys->bodies.end())
                for (const auto& b : sys->bodies)
                    if (b.kind == data::BodyKind::Planet) zones.push_back({sunrise_zone(at(b), game.body_radius(b), at(*sun)), Backdrop::SunAndPlanet});
        }
        return zones;
    }
    void show_zones(engine::Engine& game) {
        std::vector<engine::Engine::RadarZone> list;
        const int me = game.player();
        if (on && me >= 0 && size_t(me) < game.ships().size() && game.bridge_alert() > 0 && !shots.running()) {   // red alert: the radar belongs to the fight
            const auto& sh = game.ships()[size_t(me)];
            for (const auto& [zone, backdrop] : shot_zones(game, sh.system)) list.push_back({zone.pos, zone.radius, zone.contains(sh.flight.pos)});
        }
        game.set_radar_zones(std::move(list));
    }
    // what the camera moves know of the game: ship, warp and what can stand behind the ship
    CameraShots::Frame shot_frame(engine::Engine& game, const engine::Engine::RemasterView& v, const ChaseCamera::Frame& c) {
        CameraShots::Frame f;
        const auto& ships = game.ships();
        const int me = game.player();
        if (!on || me < 0 || size_t(me) >= ships.size()) return f;
        const auto& sh = ships[size_t(me)];
        f.active = c.active && !c.hold;
        f.warp = v.warp_cam >= 0 && v.space_view && !v.menu_in_flight && v.logbook_cam < 0 && game.warp_shots();
        f.jump = v.warp_away;
        f.turn = v.warp_turn_ms / 1000.0;
        f.mesh = &sh.model;
        f.pos = sh.flight.pos; f.rot = sh.flight.rot;
        f.alert = game.bridge_alert();
        f.dialog = v.dialog_active;
        double strength = sh.combat.hull;
        for (const double side : sh.combat.shield) strength += side;
        f.hit = strength < last_strength - .002;
        last_strength = strength;
        if (!f.active) return f;
        const auto to = [&](const auto& p) { return game::Vec3{double(p[0]) - f.pos[0], double(p[1]) - f.pos[1], double(p[2]) - f.pos[2]}; };
        auto& sun = f.backdrops[size_t(Backdrop::Sun)];
        for (const auto& [zone, backdrop] : shot_zones(game, sh.system))
            if (zone.contains(f.pos)) f.backdrops[size_t(backdrop)] = to(backdrop == Backdrop::Station ? zone.pos : f.pos);
        if (const data::StarSystem* sys = game.debug_system(sh.system))
            for (const auto& b : sys->bodies) if (b.kind == data::BodyKind::Sun) { sun = to(b.pos); break; }
        if (auto& rise = f.backdrops[size_t(Backdrop::SunAndPlanet)]) rise = sun;
        const auto& ext = game.external_scene();   // of the last frame
        for (const auto& g : ext.galaxies)
            if (deep_sky_kind(g.folder) == DeepSkyKind::Nebula && !f.backdrops[size_t(Backdrop::Nebula)])
                f.backdrops[size_t(Backdrop::Nebula)] = game::Vec3{g.pos[0] - ext.cam.pos[0], g.pos[1] - ext.cam.pos[1], g.pos[2] - ext.cam.pos[2]};
        return f;
    }
    double last_strength = 0;
    void begin_measure(engine::Engine& game) {
        if (!game.console_open())
            if (const int seconds = game.take_bench_request()) bench().start(seconds, SDL_GetTicksNS(), true, game.bench_sync());
        bench().begin_frame(SDL_GetTicksNS());
    }
    void end_measure(engine::Engine& game, int w, int h) {
        if (!bench().end_frame(SDL_GetTicksNS())) return;
        game.log_line("---- performance: " + std::to_string(w) + " × " + std::to_string(h) + ", " + (on ? "Remaster" : "Original") + (chase.chase() ? ", Verfolgersicht" : "") + ", view " + game.debug_active_screen());
        game.log_line(std::string("graphics: ") + reinterpret_cast<const char*>(gl::GetString(GL_RENDERER)) + ", OpenGL " + reinterpret_cast<const char*>(gl::GetString(GL_VERSION)));
        if (on) {
            std::string list = "settings:";
            for (const auto& o : options) list += " " + o.key + "=" + std::to_string(o.choice) + (o.amount >= 0 ? "/" + std::to_string(o.amount) : "");
            game.log_line(list);
        }
        for (const std::string& line : bench().report()) game.log_line(line);
        game.log_line("---- end of measurement");
    }
    void render(engine::Engine& game, int w, int h) {
        render_game(game, w, h);
        if (on) title.draw(game.mission_title(), fit_aspect(w, h, 4, 3), w, h);
    }
    void render_game(engine::Engine& game, int w, int h) {
        if (on) {
            options = game.display_options();
            const Settings s = settings_from(options);
            screen.set_strength(s.filter, s.console);
            text.set_console_light(s.console);
            text.set_year(s.year);
            text.set_language(game.language());
            space.set_settings(s);
            foreign_on = s.foreign;
            take_items(game);
            push_mounts(game, s.side_banks && s.foreign);
        }
        place_camera(game);
        {
            const FrameBench::Span span("engine picture");
            last = game.frame();
        }
        const Ambience room = on ? alert.update(game, last, settings_from(options).alert) : Ambience{};
        const auto& runs = game.external_text(false).runs;
        const bool menu = on && std::any_of(runs.begin(), runs.end(), [](const engine::TextRun& r) { return menu_screen(r.image); });
        const auto& mouse = game.external_pointer();
        text.set_pointer(mouse.visible, mouse.wide, mouse.x, mouse.y);
        if (on)
            for (const bool wide_layer : {false, true})   // before the picture: a new surface changes the framebuffer
                for (const engine::TextRun& r : game.external_text(wide_layer).runs)
                    if (r.image == engine::TextRun::kGlobe && !r.globe.sun) {
                        const PlanetLook look = planet_look(r.globe.texture, r.globe.key);
                        text.set_globe(space.surface(r.globe.key, look, float(2 * r.phase * h / 480)), look.kind);
                    }
        gl::Viewport(0, 0, w, h);
        gl::ClearColor(0, 0, 0, 1);
        gl::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const auto& ext = game.external_scene();
        const Rect r43 = fit_aspect(w, h, 4, 3);
        // if the 2D picture covers everything (film, station, menu), it stays 4:3 with black borders
        const bool scene = on && ext.active && [&] {
            for (size_t i = 3; i < last.data.size(); i += 4) if (last.data[i] != 255) return true;
            return false;
        }();
        wide = scene && ext.wide;
        // travel through the main viewer: only between the Starfleet bridge and the full screen HUD
        const auto view = [&] {
            if (!scene) return Passage::View::Other;
            const auto v = game.remaster_view();
            if (v.chase_view || v.player_is_camera || v.logbook_cam >= 0 || v.warp_cam >= 0) return Passage::View::Other;
            const std::string name = game.debug_active_screen();
            return wide && name == "fullview" ? Passage::View::Screen : !wide && name == "mainview" ? Passage::View::Bridge : Passage::View::Other;
        }();
        passage.update(view, game.clock_ms());
        const Rect screen_area = fit_aspect(w, h, 16, 9);
        if (!scene) {
            const FrameBench::Span span("displays and text");
            screen.draw(last, r43, h, false, on, menu, room, on && console_visible(game.external_text(false)));
            text.set_ambience(room);
            if (on) {
                text.draw(game.external_text(false), game.display_ramp(), r43, w, h);
                draw_preview(game, r43, h);
                gl::Viewport(0, 0, w, h);
            }
            pointer(game, r43, 640, w, h);
            return;
        }
        const Rect area = wide ? fit_aspect(w, h, 16, 9) : r43;
        const double k = double(area.h) / 480.0;
        Rect dst = area;
        if (!wide) {
            dst.x = area.x + int(std::floor(ext.x * k)); dst.y = area.y + int(std::floor(ext.y * k));
            dst.w = area.x + int(std::ceil((ext.x + ext.cam.width) * k)) - dst.x;
            dst.h = area.y + int(std::ceil((ext.y + ext.cam.height) * k)) - dst.y;
        }
        if (view == Passage::View::Bridge && passage.running()) {   // back to the bridge: the room as the main viewer showed it just now
            space.draw(game, screen_area, h, kWide);
            passage.keep(Passage::kScene, w, h);
            gl::Viewport(0, 0, w, h);
            gl::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        }
        space.draw(game, dst, h);
        if (view == Passage::View::Screen && passage.running()) passage.keep(Passage::kScene, w, h);
        const bool rush = view == Passage::View::Screen && !passage.running() && (chase.blur() > .01f || chase.glow() > .01f || chase.hud() < 1 || shots.glow() > .01f || (shots.hud() > 0 && shots.hud() < 1));
        const bool bare = shots.hud() <= 0;   // camera move: no displays, messages stay
        const float hud = std::min(chase.hud(), bare ? 1.f : shots.hud());
        if (rush) {
            const FrameBench::Span span("camera move");
            passage.keep(Passage::kScene, w, h);
            passage.draw_rush(screen_area, chase.blur(), std::max(chase.glow(), shots.glow()), 0, w, h);
            passage.keep(Passage::kScene, w, h);
        }
        const bool flicker = view == Passage::View::Screen && !passage.running() && !rush && !bare && game.remaster_view().sensor_noise;   // nebula
        if (flicker) passage.keep(Passage::kScene, w, h);
        const FrameBench::Span span_hud("displays and text");
        if (wide) {
            if (!bare) screen.draw(ext.overlay, area, h, true, on);
            text.set_ambience({});
            if (!bare) text.draw(game.external_text(true), game.display_ramp(), area, w, h);
            if (flicker) {   // before the messages in the middle layer: they stay readable
                const auto& layer = game.external_text(true);
                passage.keep(Passage::kScreen, w, h);
                glitch.draw(hud_elements(layer), layer.width, layer.height, passage.kept(Passage::kScene), passage.kept(Passage::kScreen), area, game.clock_ms(), w, h);
            }
        }
        // 640×480 in the middle of the widescreen, otherwise congruent with area
        Rect mid = area;
        if (wide) { mid.w = int(std::lround(double(area.w) * 640.0 / kWide)); mid.x = area.x + (area.w - mid.w) / 2; }
        screen.draw(last, mid, h, true, on, menu, wide ? Ambience{} : room, !wide && console_visible(game.external_text(false)));
        text.set_ambience(wide ? Ambience{} : room);
        text.draw(game.external_text(false), game.display_ramp(), mid, w, h);
        if (view == Passage::View::Bridge) { passage.keep(Passage::kBridge, w, h); passage.keep_window(last); }
        if (view == Passage::View::Screen) passage.keep(Passage::kScreen, w, h);
        if (rush && hud < 1) passage.draw_rush(screen_area, 0, 0, hud, w, h);
        if (passage.running()) passage.draw(r43, screen_area, w, h);
        if (bare) return;
        if (game.external_pointer().wide) pointer(game, area, kWide, w, h); else pointer(game, mid, 640, w, h);
    }
};

Display::Display() : p_(std::make_unique<Impl>()) {}
Display::~Display() { close(); }

void Display::prepare_window() {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);   // macOS requires this
}

bool Display::open(SDL_Window* win, std::string& err) {
    p_->win = win;
    p_->ctx = SDL_GL_CreateContext(win);
    if (!p_->ctx) { err = SDL_GetError(); return false; }
    if (!gl::load()) { err = "OpenGL functions missing"; close(); return false; }
    if (!p_->screen.init(err) || !p_->space.init(err) || !p_->text.init(err) || !p_->title.init(err) || !p_->passage.init(err) || !p_->glitch.init(err)) { close(); return false; }
    SDL_GL_SetSwapInterval(1);
    return true;
}

void Display::close() {
    if (p_->ctx) SDL_GL_DestroyContext(p_->ctx);
    p_->ctx = nullptr;
}

void Display::set_enabled(bool on, engine::Engine& game) {
    game.take_bench_request();   // commands replayed on loading a mission state measure nothing
    p_->on = on;
    if (on && !p_->options_read) {
        for (engine::DisplayOption& o : p_->options)
            if (const auto v = game.saved_display_option(o.key)) { o.choice = v->first; if (o.amount >= 0) o.amount = v->second; }
        p_->options_read = true;
    }
    game.set_display_options(on ? p_->options : std::vector<engine::DisplayOption>());
    if (on) p_->show_items(game); else game.set_display_items({}, {});
    const Settings s = settings_from(p_->options);
    p_->push_mounts(game, on && s.side_banks && s.foreign);
    game.set_true_station_size(on);
    const auto chase = game.saved_display_option("chase");
    p_->chase.set_chase(chase && chase->first);
    if (!on) { game.set_external_view({}); game.set_radar_zones({}); }
    game.set_external_scene(on, kWide);
    game.set_external_text(on ? p_->text.chars() : std::bitset<256>(), on ? vector_graphic_names() : std::set<std::string>());
}

bool Display::enabled() const { return p_->on; }
const formats::Rgba& Display::last() const { return p_->last; }

void Display::set_model_dir(const std::string& dir) {
    p_->library.open(dir);
    std::string err;   // own weapon files (weapons.wfx, sounds.sfx, effects.frag), e.g. from the workbench weaponfx-demo
    if (!weaponfx::load_dir(dir + "/weaponfx", err)) std::fprintf(stderr, "weapon files: %s\n", err.c_str());
    if (std::string shader; !p_->space.reload_weapons(shader)) std::fprintf(stderr, "weapon files: %s\n", shader.c_str());
    p_->sounds.open(p_->library.sound_dir());
}

void Display::replace_sound(engine::Engine::SoundPlay& sound, const engine::Engine& game) const { if (p_->on && settings_from(p_->options).sounds) p_->sounds.replace(sound, game); }

namespace {
std::string import_reason(ModelError e, const std::string& detail, int lang) {
    using engine::PortText;
    const PortText t = e == ModelError::NotArchive ? PortText::ItemNotArchive : e == ModelError::NoModel ? PortText::ItemNoModel : e == ModelError::Stock ? PortText::ItemStock
                     : e == ModelError::MissingTexture ? PortText::ItemMissing : e == ModelError::NoGlow ? PortText::ItemNoGlow : PortText::ItemUnreadable;
    return port_text(t, lang) + (e == ModelError::MissingTexture ? " " + detail : "");
}
}

Display::ModelImport Display::import_models(const std::string& dir, const std::string& path) {
    using engine::PortText;
    ModelLibrary library;
    library.open(dir);
    const ImportReport r = library.import(path);
    const std::string rejected = port_text(PortText::ItemsRejected, 0) + " ";
    ModelImport out{path.substr(path.find_last_of("/\\") + 1), r.error == ModelError::None};
    const auto line = [&](const std::string& s) { out.text += "\n" + s; };
    if (r.error != ModelError::None) line(rejected + import_reason(r.error, {}, 0));
    if (r.taken()) line(port_text(PortText::ItemsTaken, 0) + " " + std::to_string(r.taken()));
    if (!r.sounds.empty()) line(port_text(PortText::ItemsSounds, 0) + " " + std::to_string(r.sounds.size()));
    for (const auto& i : r.items)
        if (i.error != ModelError::None) { line(rejected + i.model + ", " + import_reason(i.error, i.detail, 0)); out.complete = false; }
    return out;
}

int Display::model_count(const std::string& dir) {
    ModelLibrary library;
    library.open(dir);
    return int(library.models().size());
}

void Display::import_models(const std::string& path, engine::Engine& game) {
    using engine::PortText;
    const ImportReport r = p_->library.import(path);
    if (!r.sounds.empty()) p_->sounds.open(p_->library.sound_dir());
    const int lang = game.text_language();
    const auto reason = import_reason;
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    game.log_line("model import " + name + ": " + std::to_string(r.taken()) + " of " + std::to_string(r.items.size()) + " taken over" +
                  (r.error == ModelError::None ? "" : " (" + reason(r.error, {}, engine::kLanguageGerman) + ")"));
    for (const auto& i : r.items)
        if (i.error != ModelError::None) game.log_line("  " + i.model + ": " + reason(i.error, i.detail, engine::kLanguageGerman) + (i.error == ModelError::Unreadable ? " (" + i.detail + ")" : ""));
    for (const auto& [ship, model] : r.assigned) game.log_line("  assigned: " + ship + " = " + model);
    if (!r.sounds.empty()) {
        std::string list;
        for (const auto& s : r.sounds) list += " " + s;
        game.log_line("  weapon sounds:" + list);
    }
    p_->notes.clear();
    if (!r.sounds.empty()) p_->notes.push_back(port_text(PortText::ItemsSounds, lang) + " " + std::to_string(r.sounds.size()));
    if (r.error != ModelError::None) p_->notes.push_back(port_text(PortText::ItemsRejected, lang) + " " + reason(r.error, {}, lang));
    if (r.taken()) p_->notes.push_back(port_text(PortText::ItemsTaken, lang) + " " + std::to_string(r.taken()));
    for (const auto& i : r.items)
        if (i.error != ModelError::None && p_->notes.size() < 3) p_->notes.push_back(port_text(PortText::ItemsRejected, lang) + " " + i.model + ", " + reason(i.error, i.detail, lang));
    if (p_->on) p_->show_items(game);
}

void Display::draw(engine::Engine& game, const std::string& corner) {
    SDL_GL_MakeCurrent(p_->win, p_->ctx);   // the debug window may have set its own context
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(p_->win, &w, &h);
    p_->begin_measure(game);
    {
        const FrameBench::Span span("whole frame");
        p_->render(game, w, h);
        p_->text.draw_corner(p_->corner_text(corner), !p_->on, w, h);
    }
    {
        const FrameBench::Span span("waiting for buffer swap");
        SDL_GL_SwapWindow(p_->win);
    }
    p_->end_measure(game, w, h);
}

void Display::draw_image(const formats::Rgba& image) {
    SDL_GL_MakeCurrent(p_->win, p_->ctx);
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(p_->win, &w, &h);
    gl::Viewport(0, 0, w, h);
    gl::ClearColor(0, 0, 0, 1);
    gl::Clear(GL_COLOR_BUFFER_BIT);
    p_->screen.draw(image, fit_aspect(w, h, 4, 3), h, false, p_->on);
    SDL_GL_SwapWindow(p_->win);
}

void Display::to_game(engine::Engine& game, float wx, float wy, int& x, int& y) const {
    int w = 0, h = 0;
    SDL_GetWindowSize(p_->win, &w, &h);
    const Rect r = p_->wide ? fit_aspect(w, h, 16, 9) : fit_aspect(w, h, 4, 3);
    const int span = p_->wide ? kWide : 640;
    const int px = int(std::floor((wx - float(r.x)) * float(span) / float(std::max(1, r.w))));
    y = std::clamp(int(std::floor((wy - float(r.y)) * 480.0f / float(std::max(1, r.h)))), 0, 479);
    // widescreen: the 640 picture lies in the middle; outside the respective picture edge applies (the edge regions lie there too), the pointer
    // is drawn at the true place
    x = std::clamp(px - (span - 640) / 2, 0, 639);
    game.set_wide_pointer(std::clamp(px, 0, span - 1));
}

void Display::toggle_chase(engine::Engine& game) {
    if (p_->on && game.bridge_active()) { game.enter_hud(); p_->outside_wanted = true; return; }
    p_->set_chase(game, !p_->chase.chase());
}

void Display::start_shot(engine::Engine& game) {
    const int me = game.player();
    if (!p_->on || me < 0) return;
    if (game.bridge_active()) { game.enter_hud(); p_->shot_wanted = true; return; }
    ChaseCamera::Frame f;
    f.active = game.hud_active();
    p_->start_shot(game, p_->shot_frame(game, game.remaster_view(), f));
}
void Display::toggle_models(engine::Engine& game) {
    if (!p_->on) return;
    auto options = game.display_options();
    for (auto& o : options)
        if (o.key == "bcmodels") {
            o.choice = !o.choice;
            game.save_display_value(o.key, {o.choice, o.amount});
            const int lang = game.text_language();
            p_->hint = p_->library.files().empty() ? port_text(engine::PortText::ItemsHint, lang)
                                                   : port_text(engine::PortText::DisplayForeign, lang) + ": " + port_text(o.choice ? engine::PortText::ChoiceOn : engine::PortText::ChoiceOff, lang);
            p_->hint = engine::KeyBindings::to_font_bytes(p_->hint);
            p_->hint_until = SDL_GetTicks() + 4000;
            game.log_line(std::string("ship models: ") + (o.choice ? "Bridge Commander" : "original") + (p_->library.files().empty() ? " (none assigned, see SETTINGS, MODELS)" : ""));
        }
    game.set_display_options(options);
}

bool Display::stop_shot() { const bool was = p_->shots.running() || std::exchange(p_->shot_wanted, false); p_->shots.stop(); return was; }

void Display::note_update(double ms) { bench().add("game tick", ms); }
void Display::set_zoom(bool on) { p_->chase.set_zoom(on); }

formats::Rgba Display::screenshot(engine::Engine& game, const std::string& corner) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(p_->win, &w, &h);
    SDL_GL_MakeCurrent(p_->win, p_->ctx);
    p_->begin_measure(game);
    {
        const FrameBench::Span span("whole frame");
        p_->render(game, w, h);
        p_->text.draw_corner(p_->corner_text(corner), !p_->on, w, h);
    }
    p_->end_measure(game, w, h);
    formats::Rgba img{w, h, std::vector<uint8_t>(size_t(w) * size_t(h) * 4)};
    gl::PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl::ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, img.data.data());
    for (int y = 0; y < h / 2; ++y)   // GL counts from the bottom
        std::swap_ranges(img.data.begin() + long(y) * w * 4, img.data.begin() + long(y + 1) * w * 4, img.data.begin() + long(h - 1 - y) * w * 4);
    for (size_t i = 3; i < img.data.size(); i += 4) img.data[i] = 255;
    return img;
}

std::string Display::driver() const {
    return std::string("OpenGL ") + reinterpret_cast<const char*>(gl::GetString(GL_VERSION)) + ", " + reinterpret_cast<const char*>(gl::GetString(GL_RENDERER));
}

} // namespace sfa::remaster
