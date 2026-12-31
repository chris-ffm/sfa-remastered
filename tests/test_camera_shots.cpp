// Camera moves around the ship (Remaster/game/camera_shots.hpp): smooth, never in the hull, start and end, warp
#include "Remaster/game/camera_shots.hpp"
#include "engine/engine.hpp"
#include "game/shipmodel.hpp"
#include "test.hpp"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <filesystem>
#include <iterator>

using namespace sfa;
using remaster::Backdrop;
using remaster::CameraShots;
using remaster::HullField;
using remaster::ShotPath;

namespace {
double distance(const game::Vec3& a, const game::Vec3& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
formats::Lwo box(float x, float y, float z) {   // half edges
    formats::Lwo m;
    for (int i = 0; i < 8; ++i) m.points.push_back({i & 1 ? x : -x, i & 2 ? y : -y, i & 4 ? z : -z});
    for (const auto& f : {std::array{0, 1, 3, 2}, std::array{4, 5, 7, 6}, std::array{0, 1, 5, 4}, std::array{2, 3, 7, 6}, std::array{0, 2, 6, 4}, std::array{1, 3, 7, 5}}) {
        formats::LwoPoly p;
        for (const int v : f) p.verts.push_back(uint16_t(v));
        m.polys.push_back(p);
    }
    return m;
}
void check_paths(const formats::Lwo& mesh) {
    const HullField hull(mesh);
    const double size = hull.ship_length();
    float half = 0;
    for (const auto& p : mesh.points) half = std::max(half, std::abs(p[0]));
    const double span = std::max(size, 2.0 * double(half));   // birds of prey are wider than long
    std::vector<const remaster::Shot*> all{&remaster::warp_shot()};
    for (const auto& s : remaster::camera_shots()) all.push_back(&s);
    for (const auto* s : all)
        for (const game::Vec3& back : {game::Vec3{0, 0, -1}, game::Vec3{0, 0, 1}, game::Vec3{.6, -.5, .3}, game::Vec3{-1, .1, 0}, game::Vec3{0, 1, 0}}) {
            const ShotPath path(*s, hull, back);
            const int n = 400;
            ShotPath::Pose last = path.at(0, back);
            for (int i = 0; i <= n; ++i) {
                const auto p = path.at(path.seconds() * i / n, back);
                CHECK(std::abs(hull.push(p.pos)) < .012 * size);          // the margin is .03
                CHECK(distance(p.pos, last.pos) < .12 * span);
                CHECK(p.rot[2] * last.rot[2] + p.rot[5] * last.rot[5] + p.rot[8] * last.rot[8] > .98);
                last = p;
            }
        }
}
CameraShots::Frame flight(const formats::Lwo& mesh) {
    CameraShots::Frame f;
    f.active = true; f.mesh = &mesh; f.pos = {1000, 200, -300}; f.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};
    return f;
}
}

TEST("Camera moves: table and console know the same names") {
    const auto& all = remaster::camera_shots();
    CHECK(all.size() == std::size(engine::kShotNames));
    for (size_t i = 0; i < all.size(); ++i) CHECK(std::string(all[i].name) == engine::kShotNames[i]);
}

TEST("Camera moves: smooth and outside the hull, also for flat and tall ships and every direction of the backdrop") {
    check_paths(box(70, 30, 128));
    check_paths(box(150, 15, 100));
    check_paths(box(40, 90, 60));
}

TEST("Camera moves: the backdrop ends up behind the ship") {
    const auto mesh = box(70, 30, 128);
    const HullField hull(mesh);
    const game::Vec3 sun{.6, .3, .74};
    for (const auto& s : remaster::camera_shots()) {
        if (s.backdrop != Backdrop::Sun) continue;
        const auto p = ShotPath(s, hull, sun).at(s.keys.back().t, sun);
        CHECK(p.rot[2] * sun[0] + p.rot[5] * sun[1] + p.rot[8] * sun[2] > .97);
    }
}

TEST("Camera moves: start, cut, end, stop on alert, dialog and hit, choice after the surroundings") {
    const auto mesh = box(70, 30, 128);
    CameraShots c;
    auto f = flight(mesh);
    uint32_t t = 1000;
    const auto run = [&](uint32_t ms) { for (const uint32_t end = t + ms; t < end;) c.update(f, t += 20); };
    CHECK(!c.start("sun", -1, f, t).empty() && !c.start("nothing", -1, f, t).empty() && !c.running());
    CHECK(c.start("tos", -1, f, t).empty());
    run(100);
    CHECK(!c.view() && c.hud() < 1 && c.glow() > 0);
    run(1000);
    CHECK(c.view() && c.view()->own && !c.view()->aimed && c.hud() == 0 && c.glow() == 0);
    run(9000);
    CHECK(!c.view() && !c.running() && c.hud() == 1);
    for (int reason = 0; reason < 4; ++reason) {
        f = flight(mesh);
        CHECK(c.start("tng", -1, f, t).empty());
        run(1000);
        CHECK(c.running() && c.view());
        if (reason == 0) f.alert = 0; else if (reason == 1) f.dialog = true; else if (reason == 2) f.hit = true; else c.stop();
        run(20);
        CHECK(!c.view() && !c.running());
        run(400);
        CHECK(c.hud() == 1);
    }
    f = flight(mesh);
    CHECK(c.start("tos", 4, f, t).empty());   // held
    run(300);
    const auto held = c.view()->pos;
    run(20000);
    CHECK(c.view() && c.view()->pos == held);
    c.stop(); run(400);
    f.backdrops[size_t(Backdrop::Sun)] = game::Vec3{0, 0, 1};
    CameraShots fresh;
    CHECK(fresh.start("", -1, f, t).empty());   // "farewell" (17 s) is the first that fits
    for (int i = 0; i < 800; ++i) fresh.update(f, t += 20);
    CHECK(fresh.running());
    CameraShots off;
    f.active = false;
    CHECK(!off.start("tos", -1, f, t).empty());
}

TEST("Camera moves: during warp the camera rides along, then stays behind and follows the ship with its view") {
    const auto mesh = box(70, 30, 128);
    CameraShots c;
    auto f = flight(mesh);
    f.active = false; f.warp = true; f.turn = 2;
    uint32_t t = 1000;
    for (int i = 0; i < 100; ++i) { f.pos[0] += 5; c.update(f, t += 20); }
    CHECK(c.view() && c.hud() == 1 && c.view()->pos[0] < f.pos[0]);   // behind the ship, bow towards +x
    f.jump = true;
    c.update(f, t += 20);
    const auto at = c.view()->pos;
    for (int i = 0; i < 100; ++i) { f.pos[0] += 2000; c.update(f, t += 20); }
    CHECK(c.view()->pos == at && c.view()->rot[2] > .999);
    f.warp = false;
    c.update(f, t += 20);
    CHECK(!c.view() && !c.running());
}

TEST("Camera moves: zones at the station and behind planets, the key alternates between zone and general shots") {
    const game::Vec3 planet{-300000, 40000, 200000}, sun{0, 0, 0};
    const double r = 5000;
    const auto z = remaster::sunrise_zone(planet, r, sun);
    CHECK(z.contains(z.pos) && !z.contains(planet));
    for (int i = 0; i < 200; ++i) {   // everywhere in the zone: far enough away, sun not hidden by the planet and near it
        const double a = i * 2.4, h = 1 - 2 * (i + .5) / 200, w = std::sqrt(1 - h * h);
        const game::Vec3 p{z.pos[0] + z.radius * w * std::cos(a), z.pos[1] + z.radius * h, z.pos[2] + z.radius * w * std::sin(a)};
        const double to_planet = distance(p, planet), to_sun = distance(p, sun);
        double c = 0;
        for (size_t k = 0; k < 3; ++k) c += (planet[k] - p[k]) * (sun[k] - p[k]);
        const double angle = std::acos(c / to_planet / to_sun);
        CHECK(to_planet > 2.5 * r && angle > std::asin(r / to_planet) && angle < .9);
    }
    const auto mesh = box(70, 30, 128);
    CameraShots c;
    auto f = flight(mesh);
    f.backdrops[size_t(Backdrop::Station)] = game::Vec3{0, 0, 1};
    uint32_t t = 1000;
    const auto seconds = [&] { CHECK(c.start("", -1, f, t).empty()); int n = 0; do { c.update(f, t += 20); ++n; } while (c.running()); for (int i = 0; i < 20; ++i) c.update(f, t += 20); return n / 50; };
    CHECK(seconds() == 15);   // dock
    CHECK(seconds() == 8);    // tos, the first general one without sun and nebula
    CHECK(seconds() == 15);   // dock again
}

TEST("Camera moves: outside the hull of all ships (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SHIPS")) SKIP("no game data");
    int seen = 0;
    for (const auto& dir : std::filesystem::directory_iterator("gamefiles/cd1-data/SHIPS")) {
        const std::string id = dir.path().filename().string(), file = dir.path().string() + "/" + id + ".SHP";
        if (id.rfind("DB", 0) == 0 || id.rfind("HLK", 0) == 0 || id == "MIN2" || !std::filesystem::exists(file)) continue;   // debris, wrecks, a mine
        const auto text = formats::read_file(file);
        const auto read = [](const std::string& rel) {
            const std::string base = "gamefiles/cd1-data/";
            std::string p = base + rel;
            for (size_t i = base.size(); i < p.size(); ++i) p[i] = p[i] == '\\' ? '/' : char(std::toupper(static_cast<unsigned char>(p[i])));
            return std::filesystem::exists(p) ? formats::read_file(p) : std::vector<uint8_t>();
        };
        const auto mesh = game::build_ship_model(data::parse_shipdef(std::string(text.begin(), text.end()), id), read);
        if (mesh.points.size() < 9) continue;
        check_paths(mesh);
        ++seen;
    }
    CHECK(seen >= 29);
}

TEST("Radar zones: only noted in the alternative display, random numbers stay equal (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    engine::Engine a("gamefiles/cd1-data"), b("gamefiles/cd1-data");
    uint32_t t = 0;
    for (auto* e : {&a, &b}) {
        e->set_external_scene(true, 854);
        std::bitset<256> chars; chars.set();
        e->set_external_text(chars, {engine::TextRun::kZone, engine::TextRun::kBlips, engine::TextRun::kRing});
        e->start("m17x.int");
    }
    const auto run = [&](uint32_t ms) { for (const uint32_t end = t + ms; t < end; t += 40) { a.update(t); b.update(t); (void)a.frame(); (void)b.frame(); } };
    run(1000);
    for (int i = 0; i < 12; ++i) { a.key(41); b.key(41); run(400); }
    a.debug_cmd("con view full"); b.debug_cmd("con view full");
    b.set_radar_zones({{b.debug_player()->flight.pos, 3000, true}, {{1e7, 0, 0}, 3000, false}});
    run(400);
    const auto zones = [](const engine::Engine& e) { std::vector<engine::TextRun::Zone> z; for (const auto& r : e.external_text(true).runs) if (r.image == engine::TextRun::kZone) z.push_back(r.zone); return z; };
    CHECK(zones(a).empty() && zones(b).size() == 1 && zones(b)[0].inside);
    CHECK(a.debug_crt_seed() == b.debug_crt_seed());
}

TEST("Console god: the own ship takes no damage, others do (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    for (const bool god : {false, true}) {
        engine::Engine e("gamefiles/cd1-data");
        e.start("m17x.int");
        uint32_t t = 0;
        const auto run = [&](uint32_t ms) { for (const uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(1000);
        for (int i = 0; i < 12; ++i) { e.key(41); run(400); }
        if (god) e.console_command("god");
        CHECK(e.god() == god);
        CHECK((std::count(e.log().begin(), e.log().end(), "\"What does God need with a starship?\"") == 1) == god);
        const auto health = [&] { double sum = 0; for (const auto& r : e.debug_player()->power.res) sum += double(r.health); return sum; };
        const double before = health();
        for (int i = 0; i < (god ? 30 : 1); ++i) { e.debug_area_damage(e.debug_player()->flight.pos, 500, 40, e.player()); if (god) run(200); }
        CHECK(god ? health() == before && e.debug_player()->combat.alive : health() < before);
        e.console_command("god off");
        CHECK(!e.god());
    }
}

TEST("Console movie: the own ship is damaged down to the limit, nothing fails and it survives (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M17X.INT")) SKIP("no game data");
    for (const bool movie : {false, true}) {
        engine::Engine e("gamefiles/cd1-data");
        e.start("m17x.int");
        uint32_t t = 0;
        const auto run = [&](uint32_t ms) { for (const uint32_t end = t + ms; t < end; t += 20) e.update(t); };
        run(1000);
        for (int i = 0; i < 12; ++i) { e.key(41); run(400); }
        if (movie) e.console_command("movie");
        CHECK(e.movie_mode() == movie);
        run(100);
        const auto& net = e.debug_player()->power;
        const auto lowest = [&] { float low = 1; for (const auto& r : net.res) low = std::min(low, r.health); return low; };
        const auto failed = [&] { return std::count_if(net.res.begin(), net.res.end(), [](const auto& r) { return r.destroyed; }); };
        const auto before = failed();
        for (int i = 0; i < 40 && e.debug_player()->combat.alive; ++i) { e.debug_area_damage(e.debug_player()->flight.pos, 500, 40, e.player()); run(100); }
        CHECK(e.debug_player()->combat.alive == movie);
        if (!movie) continue;
        CHECK(failed() == before && !e.debug_player()->combat.disabled);
        CHECK(lowest() > .01f && lowest() < .1f);
        CHECK(std::all_of(net.systems.begin(), net.systems.end(), [](const auto& y) { return y.damage < y.hit_points || y.hit_points <= 0; }));
        e.console_command("movie off");
        CHECK(!e.movie_mode() && !net.limping);
    }
}
