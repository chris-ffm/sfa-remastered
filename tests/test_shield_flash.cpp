#include "engine/engine.hpp"
#include "formats/lwo.hpp"
#include "game/shield_flash.hpp"
#include "render/scene.hpp"
#include "test.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace sfa;
using namespace sfa::game;
namespace fs = std::filesystem;

namespace {
std::vector<uint8_t> bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
// Two triangles with a common edge: 0 = {0,1,2}, 1 = {1,2,3}
formats::Lwo two_tris() {
    formats::Lwo m;
    m.points.resize(4);
    m.polys.push_back({{0, 1, 2}, 0});
    m.polys.push_back({{1, 2, 3}, 0});
    return m;
}
// .sld for them: point → polygons, twice (big endian)
std::vector<uint8_t> two_tris_sld() {
    const std::vector<std::vector<int>> adj = {{0}, {0, 1}, {0, 1}, {1}};
    std::vector<uint8_t> b = {0, 4};
    for (int t = 0; t < 2; ++t)
        for (const auto& l : adj) {
            b.insert(b.end(), {0, 0, 0, uint8_t(l.size())});
            for (int p : l) b.insert(b.end(), {0, uint8_t(p)});
        }
    return b;
}
} // namespace

TEST("Shield flash: read .sld; the point count must fit the hull (0x50f337)") {
    const auto h = parse_shield_hull(two_tris_sld(), two_tris());
    CHECK(h.has_value());
    if (!h) return;
    CHECK(h->point_polys.size() == 4 && h->point_polys[1].size() == 2 && h->point_polys[3][0] == 1);
    CHECK(h->poly_hidden.size() == 2 && h->poly_hidden[0] && h->poly_hidden[1]);   // 0x50f3b2: hidden at first
    auto bad = two_tris_sld();
    bad[1] = 5;
    CHECK(!parse_shield_hull(bad, two_tris()).has_value());
    CHECK(!parse_shield_hull({0, 4, 0, 0}, two_tris()).has_value());   // too short
}

TEST("Shield flash: schedule 100 ms, from 200 ms on spacing 133, the entry ends without glowing polygons (0x50e910)") {
    auto h = *parse_shield_hull(two_tris_sld(), two_tris());
    uint32_t rng = 0;
    shield_flash_add(h, 0);
    CHECK(h.flashes.size() == 1 && h.flashes.front().next == 100 && h.flashes.front().slow_at == 200);
    shield_flash_step(h, 50, rng);
    CHECK(h.flashes.front().step == 0 && rng == 0);   // 50 < 100: nothing
    shield_flash_step(h, 50, rng);
    // step 0: points of polygon 0 with 0.75 − random · 1.5259e-5; the first random at counter 0 is 0 (0x454090)
    const auto& f = h.flashes.front();
    CHECK(f.step == 1 && f.next == 200 && f.active == 2);
    CHECK(h.intensity[0] == 0.75f && h.intensity[3] == 0.f);
    CHECK(!h.poly_hidden[0] && !h.poly_hidden[1] && h.poly_refs[0] == 1 && h.poly_refs[1] == 1);
    shield_flash_step(h, 50, rng);
    shield_flash_step(h, 50, rng);   // 200: step 1, then slowing down (0x50ea68)
    CHECK(h.flashes.front().interval == 133 && h.flashes.front().slow_at == 0 && h.flashes.front().next == 300);
    // second hit: newest in front, counter per polygon over both entries
    shield_flash_add(h, 1);
    CHECK(h.flashes.size() == 2 && h.flashes.front().poly == 1);
    int ticks = 0;
    while (!h.flashes.empty() && ticks < 100000) { shield_flash_step(h, 50, rng); ++ticks; }
    CHECK(h.flashes.empty());
    CHECK(h.poly_hidden[0] && h.poly_hidden[1] && h.poly_refs[0] == 0 && h.poly_refs[1] == 0);
    for (float x : h.intensity) CHECK(x == 0.f);
}

TEST("Shield flash: all 44 SHIELD.SLD fit their SHIELD.LWB; KSC 162 points (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) SKIP("no game data");
    int n = 0;
    for (const auto& dir : fs::directory_iterator(root)) {
        const fs::path sld = dir.path() / "SHIELD.SLD", lwb = dir.path() / "SHIELD.LWB";
        if (!fs::exists(sld) || !fs::exists(lwb)) continue;
        ++n;
        CHECK(parse_shield_hull(bytes(sld), formats::read_lwo(bytes(lwb))).has_value());
    }
    CHECK(n == 44);
    const auto h = parse_shield_hull(bytes(root / "KSC/SHIELD.SLD"), formats::read_lwo(bytes(root / "KSC/SHIELD.LWB")));
    CHECK(h && h->point_polys.size() == 162);
    // file starts 00a2 | 00000005 | 0056 005f …
    if (h) CHECK(h->point_polys[0].size() == 5 && h->point_polys[0][0] == 0x56 && h->point_polys[0][1] == 0x5f);
}

TEST("Drawing shield flashes: flag 0x40 hides, brightness controls transparency without smoothing/TRAN too (0x50f070, 0x586970)") {
    using namespace sfa::formats;
    using namespace sfa::render;
    Lwo mesh;
    // polygon 0 on the left (x = −6..−1), polygon 1 on the right (x = 1..6), both at z = 10; surface without FLAG 4 and without TRAN (as USCH/QC)
    mesh.points = {{-6, -4, 10}, {-1, -4, 10}, {-1, 4, 10}, {-6, 4, 10}, {1, -4, 10}, {6, -4, 10}, {6, 4, 10}, {1, 4, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    mesh.polys.push_back(LwoPoly{{4, 5, 6, 7}, 0});
    Surface sf;
    sf.name = "Shield";
    sf.color = {0, 0, 248};
    mesh.surface_names = {"Shield"};
    mesh.surfaces = {sf};

    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t(0 << 10 | 0 << 5 | (248 >> 3))] = 7;
    Palette pal;
    pal[7] = Rgb{0, 0, 248};
    SceneLight light;
    light.tables = &tables;
    light.palette = &pal;

    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.unlit = true;
    m.force_transparent = true;
    m.point_light = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    m.poly_hidden = {false, true};

    Rgba img;
    img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, &light);
    // left (x = 20, y = 24) visibly blue; right (x = 44, y = 24) left out by flag 0x40
    CHECK(img.data[(24 * 64 + 20) * 4 + 2] >= 240);
    CHECK(img.data[(24 * 64 + 44) * 4 + 2] == 0);

    // half brightness → alpha ~ 0x8000 * 255 >> 16 = 127 → half transparent over black
    std::fill(m.point_light.begin(), m.point_light.end(), 0.5f);
    img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, &light);
    const uint8_t half_b = img.data[(24 * 64 + 20) * 4 + 2];
    CHECK(half_b > 80 && half_b < 180);
}

TEST("Engine: shield flashes, setshiprate generator and fire action without a not implemented log (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    using namespace sfa::engine;
    Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(300);
    e.key(44); run(8000);
    for (int i = 0; i < 10 && e.player() < 0; ++i) {
        e.mouse_move(320, 338); e.mouse_button(320, 338, true, 1); e.mouse_button(320, 338, false, 1);
        e.key(44);
        run(500);
    }
    CHECK(e.player() >= 0);
    if (e.player() < 0) return;
    // M02X sets setshiprate(\"Generator\", 15000) when loading the Banting
    const auto& me = e.ships()[size_t(e.player())];
    CHECK(!me.power.gens.empty() && me.power.gens[0].max == 15000);
    e.trigger_action(20);
    e.trigger_action(19);
    CHECK(std::none_of(e.log().begin(), e.log().end(), [](const std::string& l) {
        return l.find("Drawing the shield flashes") != std::string::npos ||
               l.find("generator not modelled") != std::string::npos ||
               l.find("not implemented yet") != std::string::npos;
    }));
}

TEST("Bridge: destroyed shields and warp stay visible in red, switched off or restored systems do not") {
    if (!fs::exists("gamefiles/cd1-data/SCRIPTS/M02X.INT")) SKIP("no game data");
    engine::Engine e("gamefiles/cd1-data");
    e.start("m02x.int");
    for (unsigned t = 0; t <= 9000; t += 20) {
        if (t == 300) e.key(44);
        if (t == 800) e.key(57);
        if (t == 3000) e.key(41);
        e.update(t);
    }
    auto* player = e.debug_player();
    CHECK(player != nullptr);
    e.debug_cmd("con view full");
    const int shields = player->power.find("Shields"), warp = player->power.find("Warp");
    CHECK(shields >= 0 && warp >= 0);
    auto red = [&](const formats::Rgba& img) {
        int count = 0;
        for (int y = 320; y < 339; ++y) for (int x = 180; x < 460; ++x) {
            const auto* p = &img.data[4 * (y * img.width + x)];
            if (p[0] > 160 && p[1] < 60 && p[2] < 60) ++count;
        }
        return count;
    };
    game::DamageOutcome outcome;
    const int intact = red(e.frame());
    game::destroy_resource(player->power, shields, false, outcome);
    const int shield_warning = red(e.frame());
    CHECK(shield_warning > intact + 15);
    game::destroy_resource(player->power, warp, false, outcome);
    const auto both = e.frame();
    CHECK(red(both) > shield_warning + 15);
    if (const char* path = std::getenv("SFA_TEST_PNG")) {
        const auto png = formats::write_png(both);
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    }
    game::restore_resource(player->power, shields);
    game::restore_resource(player->power, warp);
    CHECK(red(e.frame()) == intact);
}

TEST("setshiprate/getshiprate (0x431d90/0x431a10): flight fields raw in the scaled measure, M21 PumpUpSpeed → 15000/s = 750 per tick (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-data/SCRIPTS/M21X.INT")) SKIP("no game data");
    using namespace sfa::engine;
    Engine e("gamefiles/cd1-data");
    e.start("m21x.int");
    uint32_t t = 0;
    auto run = [&](uint32_t ms) { for (uint32_t end = t + ms; t < end; t += 20) e.update(t); };
    run(3000); e.key(41); run(30000);
    e.debug_cmd("con warp"); run(40000);
    int snake = -1;
    for (size_t i = 0; i < e.ships().size(); ++i) if (e.ships()[i].name == "Sun Creature") snake = int(i);
    CHECK(snake >= 0);
    if (snake < 0) return;
    const auto& d = e.ships()[size_t(snake)].def;
    CHECK(d.max_velocity == 120.0);   // SNAK.SHP maxVelocity (per tick)
    CHECK(e.debug_call("m21x.int", "PumpUpSpeed"));   // setshiprate MaxVelocity 15000, MaxAccelZ 2000 (original: +0x2f4/+0x300 raw)
    run(40);
    CHECK(d.max_velocity == 750.0);
    CHECK(d.max_acceleration[2] == 5.0);
    CHECK(e.debug_call("m21x.int", "UnPumpSpeed"));   // resets MaxVelocity only (noted with getshiprate: 2400/s); MaxAccelZ stays
    run(40);
    CHECK(std::abs(d.max_velocity - 120.0) < 1e-9);
    CHECK(d.max_acceleration[2] == 5.0);
}
