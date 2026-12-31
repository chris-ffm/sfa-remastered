#include "data/shipdef.hpp"
#include "data/damage_areas.hpp"
#include "test.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace sfa::data;
namespace fs = std::filesystem;

static std::string slurp(const fs::path& p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

TEST("SHP: Enterprise read completely (only with game data)") {
    fs::path p = "gamefiles/cd1-data/SHIPS/ENT/ENT.SHP";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    ShipDef d = parse_shipdef(slurp(p), "ENT");
    CHECK(d.name == "USS Enterprise");
    CHECK(d.max_velocity == 30.0);
    CHECK(d.generators.size() == 2 && d.generators[0].max_power == 14500);
    CHECK(d.resources.size() > 20);
    CHECK(d.resources[0].name == "Warp" && !d.resources[0].on);
    bool shield = false;
    for (auto& r : d.resources) if (r.name == "ShieldTop") shield = r.parent == "Shields";
    CHECK(shield);
    CHECK(d.systems.size() == 5 && d.systems[4].resources.size() == 8);
    CHECK(d.primary.size() > 15 && d.primary.back().permanent);
    CHECK(d.death_condition == "(Hull Body)");
    CHECK(d.unknown.empty());
}

TEST("SHP: all 70 ship files without unknown lines (only with game data)") {
    fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int n = 0;
    for (auto& e : fs::recursive_directory_iterator(root)) {
        if (!e.is_regular_file()) continue;
        std::string ext = e.path().extension().string();
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".shp") continue;
        ShipDef d = parse_shipdef(slurp(e.path()), e.path().stem().string());
        ++n;
        if (!d.unknown.empty()) throw test::Failure{e.path().string() + ": unknown line: " + d.unknown.front()};
        CHECK(d.max_velocity >= 0);
    }
    CHECK(n == 70);
}

// manual p. 44–56 (ship classes): torpedo stock and number of weapon banks per playable or described class.
// decisive are the .SHP (children of the resources PrimaryName/SecondaryName); the manual serves as a cross check.
TEST("SHP against the manual p. 44–56: torpedo stock and weapon banks per class (only with game data)") {
    if (!fs::exists("gamefiles/cd1-data/SHIPS/EXC/EXC.SHP")) throw test::Skipped{"no game data"};
    struct Row { const char* file; const char* cls; int torpedoes, primary, secondary; };
    const Row rows[] = {
        {"EXC/EXC.SHP", "Excelsior Class Heavy Cruiser", 200, 7, 6},       // 5 fore + 2 aft, 4 fore + 2 aft, 200 torpedoes
        {"ENT/ENT.SHP", "Constitution Class Heavy Cruiser", 100, 4, 2},    // 4 fore, 2 fore, 100
        {"REL/REL.SHP", "Miranda Class Cruiser", 60, 2, 4},                // manual: phasers 2 front + 2 rear; .SHP only Forward Bank 1/2 (the data counts)
        {"GRIS/GRIS.SHP", "Oberth Class Exploration Ship", 20, 2, 1},      // 2 fore, 1 fore, 20
        {"BOP/BOP.SHP", "Klingon Light Cruiser", -1, 2, 1},                // 2 disruptors, 1 photon (stock in the manual "–")
        {"KLID/KLID.SHP", "Klingon D7 Class Heavy Cruiser", 100, 4, 2},    // 4 disruptors front, 1 front + 1 rear; without NumTorpedoes 100 (0x510751)
        {"ROM1/ROM1.SHP", "Romulan Light Cruiser", -1, 2, 1},              // 2 Disruptoren, 1 Plasmatorpedo
    };
    for (const Row& r : rows) {
        const ShipDef d = parse_shipdef(slurp(fs::path("gamefiles/cd1-data/SHIPS") / r.file), "T");
        auto banks = [&](const std::string& parent) { int n = 0; for (const auto& x : d.resources) n += x.parent == parent; return n; };
        CHECK(d.klass == r.cls);
        if (r.torpedoes >= 0) CHECK(d.num_torpedoes == r.torpedoes);
        CHECK(banks(d.primary_name) == r.primary);
        CHECK(banks(d.secondary_name) == r.secondary);
    }
}

#include "data/stringdb.hpp"
#include "formats/image.hpp"
#include "formats/lws.hpp"
#include <cmath>

TEST("SDB: M01GE.SDB has 71 strings (only with game data)") {
    fs::path p = "gamefiles/cd1-data/STRINGS/M01GE.SDB";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    StringDb db = parse_sdb(sfa::formats::read_file(p.string()));
    CHECK(db.strings.size() == 71);
    CHECK(db.get(0) == "Minenkontrolle");
    CHECK(db.get(7).find("kampfunf") != std::string::npos);
    CHECK(db.get(1000).empty());
}

TEST("LWS: ENT_DEF.LWS has a hull and two nacelles (only with game data)") {
    fs::path p = "gamefiles/cd1-data/SHIPS/ENT/HIGH/ENT_DEF.LWS";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    auto l = sfa::formats::parse_lws(slurp(p));
    CHECK(l.objects.size() == 3);
    CHECK(l.objects[0].file() == "Body.lwo");
    CHECK(l.objects[1].parent == 1);
}

TEST("LWS: initial position = key at FirstFrame, keys before it do not count (0x43f69d; GRIS warpRt, gdb edges 2026-12-13)") {
    const std::string text =
        "LWSC\n1\n\nFirstFrame 1\nLastFrame 1\nFrameStep 1\nFramesPerSecond 30.000000\n\n"
        "LoadObject D:\\obj\\warpRt.lwo\nShowObject 7 7\nObjectMotion (unnamed)\n  9\n  2\n"
        "  -69.57185 0 -10.60835 0 0 0 1 1 1\n  0 0 0 0 0\n  -66.75 0 0 5 0 0 1 1 1\n  1 0 0 0 0\nEndBehavior 1\n"
        "LoadObject D:\\obj\\x.lwo\nObjectMotion (unnamed)\n  9\n  1\n  3 4 5 6 0 0 1 1 1\n  0 0 0 0 0\nEndBehavior 1\n";
    const auto l = sfa::formats::parse_lws(text);
    CHECK(l.objects.size() == 2);
    CHECK(l.objects[0].pos[0] == -66.75f && l.objects[0].pos[2] == 0.f && l.objects[0].hpb[0] == 5.f);
    CHECK(l.objects[1].pos[0] == 3.f && l.objects[1].hpb[0] == 6.f);   // without a key in the frame range: the first
}

TEST("LWS: part animation ENT_WRP has a null object with 15 frame keys (only with game data)") {
    fs::path p = "gamefiles/cd1-data/SHIPS/ENT/ENT_WRP.LWS";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    auto l = sfa::formats::parse_lws(slurp(p));
    CHECK(l.first_frame == 1 && l.last_frame == 15 && l.fps == 30);
    CHECK(l.frame_count() == 15);
    CHECK(l.objects.size() == 1);
    CHECK(l.objects[0].null);
    CHECK(l.objects[0].frames.size() == 15);   // key 0 lies before FirstFrame and is dropped (0x43f69f)
    const auto& f1 = l.objects[0].frames[1];   // frame number 2
    CHECK(std::fabs(f1.pos[0] - 217.0791f) < 1e-3f && std::fabs(f1.pos[2] + 8.341828f) < 1e-4f);
    CHECK(std::fabs(f1.hpb[0] + 87.39461f) < 1e-4f && std::fabs(f1.hpb[1] - 1.548421f) < 1e-5f);
}

#include "data/starsystem.hpp"

TEST("SYS: S1222 has a sun and three planets (only with game data)") {
    fs::path p = "gamefiles/cd1-data/SYSTEMS/S1222.SYS";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    auto b = sfa::formats::read_file(p.string());
    StarSystem s = parse_starsystem(b);
    CHECK(s.name == "s1222");
    CHECK(s.bodies.size() == 4);
    CHECK(s.bodies[0].kind == BodyKind::Sun);
    CHECK(s.bodies[1].name == "s1222 I");
    CHECK(s.bodies[1].parent == 0);
    CHECK(s.bodies[1].focal_distance > 100000);
    CHECK(s.bodies[0].texture_label == "planet 5");   // SUN record: type text as PLAN (0x53640c → 0x4682f0), created through 0x469d10
    CHECK(s.bodies[0].name == "s1222");
}

TEST("SYS: all star systems can be read (only with game data)") {
    fs::path root = "gamefiles/cd1-data/SYSTEMS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int n = 0;
    for (auto& e : fs::directory_iterator(root)) {
        std::string ext = e.path().extension().string();
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".sys") continue;
        StarSystem s = parse_starsystem(sfa::formats::read_file(e.path().string()));
        (void)s;
        ++n;
    }
    CHECK(n > 70);
}

#include "data/screendef.hpp"

TEST("SDF: SIM.SDF describes background, 3D window, radar and regions (only with game data)") {
    fs::path p = "gamefiles/cd1-data/SCREENS/SIM.SDF";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    auto d = sfa::data::parse_screendef(slurp(p));
    CHECK(d.background == "sim.gfx");
    CHECK(d.has_3d && d.view3d.x == 44 && d.view3d.y == 42 && d.view3d.w == 554 && d.view3d.h == 192);
    CHECK(d.view3d_border == "simbdr.gfx");
    CHECK(d.interfaces.size() >= 6);
    bool radar = false;
    for (auto& w : d.widgets) if (w.type == "radar" && w.gfx.size() == 6 && w.mask == 7) radar = true;
    CHECK(radar);
    CHECK(d.regions.size() >= 6 && d.regions[0].target == "LibraryScreen");
}

TEST("SDF: FULLSCR.SDF (full screen) knows all display types including full screen weapon displays (only with game data)") {
    fs::path p = "gamefiles/cd1-data/SCREENS/FULLSCR.SDF";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    auto d = sfa::data::parse_screendef(slurp(p));
    CHECK(d.has_3d && d.view3d.w == 640 && d.view3d.h == 480 && d.background.empty());
    std::map<std::string, int> n;
    for (auto& w : d.widgets) ++n[w.type];
    CHECK(n["radar"] == 1 && n["playerdamage"] == 1 && n["targetdamage"] == 1 && n["speed"] == 1 && n["alert"] == 1);
    CHECK(n["fphaser"] == 1 && n["fphoton"] == 1 && n["fnumphoton"] == 1);
    CHECK(d.interfaces.size() == 12);
}

TEST("SDF: all 15 screen files readable (only with game data)") {
    fs::path root = "gamefiles/cd1-data/SCREENS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int n = 0;
    for (auto& e : fs::directory_iterator(root)) { auto d = sfa::data::parse_screendef(slurp(e.path())); (void)d; ++n; }
    CHECK(n == 15);
}

TEST("hit zones: read ENT.DMG (setupDamageAreas 0x5159f0)") {
    const auto d = parse_damage_areas("2\nResources: Hull Body, Disabler,  Tractor Beam\nSystems:\nResources: Warp\nSystems: Navigation, Helm\n"
                                      "2\n0 3\n1\n0\n2\n2 1\n2\n");
    CHECK(d.zones.size() == 2);
    CHECK(d.zones[0].resources.size() == 3 && d.zones[0].resources[2] == "tractor beam" && d.zones[0].systems.empty());
    CHECK(d.zones[1].systems.size() == 2 && d.zones[1].systems[1] == "helm");
    CHECK(d.zone_of(0, 0) == 1 && d.zone_of(0, 1) == 0 && d.zone_of(0, 2) == 2);
    CHECK(d.zone_of(1, 0) == 0 && d.zone_of(2, 0) == 2 && d.zone_of(5, 0) == 0);
    const std::vector<size_t> base{0, 3, 3};                      // object 1 without polygons
    CHECK(d.zone_of_model_poly(base, 2) == 2 && d.zone_of_model_poly(base, 3) == 2 && d.zone_of_model_poly(base, 4) == 0);
    fs::path p = "gamefiles/cd1-data/SHIPS/ENT/ENT.DMG";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    const auto e = parse_damage_areas(slurp(p));
    CHECK(e.zones.size() == 17);
    CHECK(e.poly_zone.size() == 3 && e.poly_zone[0].size() == 399 && e.poly_zone[1].size() == 32 && e.poly_zone[2].size() == 26);
    CHECK(e.zones[16].resources.size() == 2 && e.zones[16].resources[1] == "hull nacelle right");
}

TEST("Hit zones: missing groups at the end of the file read the last line again (fgets 0x599530, HLK8.DMG, 0x515f19)") {
    // 3 groups announced, 2 present; last line "0" → header "0" sets the object only (0), count stays 2 → zone 0 on polygons 0, 1
    const auto d = parse_damage_areas("1\nResources: Hull\nSystems:\n3\n0 3\n1\n1\n1\n1 2\n1\n0");
    CHECK(d.groups.size() == 3 && d.groups[2].object == 0 && d.groups[2].zones == std::vector<int>({0, 0}));
    CHECK(d.groups[0].zones == std::vector<int>({1, 1, 1}));   // entries are created from the zones on reading
    CHECK(d.zone_of(0, 0) == 0 && d.zone_of(0, 1) == 0 && d.zone_of(0, 2) == 1 && d.zone_of(1, 0) == 1);
    fs::path p = "gamefiles/cd1-data/SHIPS/HLK8/HLK8.DMG";
    if (!fs::exists(p)) throw test::Skipped{"no game data"};
    const auto h = parse_damage_areas(slurp(p));
    CHECK(h.groups.size() == 9 && h.groups[7].object == 0 && h.groups[7].zones.size() == 8 && h.poly_zone[0].size() == 127);
    for (int i = 0; i < 8; ++i) CHECK(h.zone_of(0, i) == 0);
    CHECK(h.zone_of(0, 8) == 1 && h.groups[0].zones[0] == 1);
}

TEST("Hit zones: all .DMG of the ships readable, zone numbers valid") {
    fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int files = 0;
    for (const auto& dir : fs::directory_iterator(root)) {
        if (!dir.is_directory()) continue;
        for (const auto& f : fs::directory_iterator(dir.path())) {
            if (f.path().extension() != ".DMG") continue;
            const auto d = parse_damage_areas(slurp(f.path()));
            ++files;
            CHECK(!d.zones.empty());
            for (const auto& v : d.poly_zone) for (int z : v) CHECK(z >= 0 && size_t(z) <= d.zones.size());
        }
    }
    CHECK(files == 69);
}

TEST("SHP: cloak limits MinTimeInSecToRecloak/MaxAITimeInSecCloaked (0x518330/0x518360), otherwise 10/30 (0x51067e/0x510688) (only with game data)") {
    const fs::path romh = "gamefiles/cd1-data/SHIPS/ROMH/ROMH.SHP", klda = "gamefiles/cd1-data/SHIPS/KLID/KLDA.SHP", ent = "gamefiles/cd1-data/SHIPS/ENT/ENT.SHP";
    if (!fs::exists(romh) || !fs::exists(klda) || !fs::exists(ent)) throw test::Skipped{"no game data"};
    const ShipDef r = parse_shipdef(slurp(romh), "ROMH"), k = parse_shipdef(slurp(klda), "KLDA"), e = parse_shipdef(slurp(ent), "ENT");
    CHECK(r.min_recloak == 5.f && r.max_ai_cloaked == 30.f);
    CHECK(k.min_recloak == 15.f && k.max_ai_cloaked == 30.f);
    CHECK(e.min_recloak == 10.f && e.max_ai_cloaked == 30.f);
    CHECK(parse_shipdef("MinTimeInSecToRecloak: 2.5\nMaxAITimeInSecCloaked: 7\n", "X").min_recloak == 2.5f);
}

TEST("PhotonColor 0x519db0: names case insensitive, \"r,g,b\" · 31 truncated, otherwise default") {
    const std::array<int, 3> gold{30, 24, 6};
    CHECK((shp_color5("red", gold) == std::array<int, 3>{31, 0, 0}));
    CHECK((shp_color5("Red", gold) == std::array<int, 3>{31, 0, 0}));
    CHECK((shp_color5("green", gold) == std::array<int, 3>{0, 31, 0}));
    CHECK((shp_color5("blue", gold) == std::array<int, 3>{0, 0, 31}));
    CHECK((shp_color5(".5,.2,.7", gold) == std::array<int, 3>{15, 6, 21}));   // 15.5 / 6.2 / 21.7 truncated
    // cross check: without two commas or empty the default stays
    CHECK(shp_color5("1,0", gold) == gold);
    CHECK(shp_color5("", gold) == gold);
    CHECK(shp_color5("purple", gold) == gold);
}
