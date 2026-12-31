#include "formats/image.hpp"
#include "formats/lwo.hpp"
#include "game/starfield.hpp"
#include "render/scene.hpp"
#include "test.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <tuple>

using namespace sfa;

namespace {
// random of the scripts 0x454080/0x454090
struct ScriptRand {
    uint32_t s;
    int operator()() { s = s * 0x41C64E6Du + 0x3039u; return int((s & 0x7fff0000u) >> 16); }
};
const std::vector<std::string> kBackgrounds{"GA10", "GA11", "GA12", "GA13", "GA14", "GA15", "GAL1", "GAL2", "GAL3",
                                            "GAL4", "GAL5", "GAL6", "GAL7", "GAL8", "GAL9"};
struct Dumped { uint32_t x, y, z; int type, param; uint32_t value; };
uint32_t bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
int count_type(const game::Starfield& f, int t) {
    int n = 0;
    for (const auto& s : f.stars) n += s.type == t;
    return n;
}
// position, type and (type 1) base brightness/phase or (type 3) colour against the memory dump; type 2 depends on the palette
bool matches(const game::Star& s, const Dumped& d) {
    if (bits(s.pos[0]) != d.x || bits(s.pos[1]) != d.y || bits(s.pos[2]) != d.z || s.type != d.type) return false;
    if (d.type == 1) return s.param == d.param && s.value == d.value;
    if (d.type == 3) return s.value == d.value;
    return true;
}
}

TEST("Star field 0x5375f0/0x537c70: simulation start and system S1022 as in the gdb extract of the original (mission 1)") {
    const auto shade = [](int level) { return level; };
    game::Starfield f;
    ScriptRand r{0x45aa6};   // srand(nav_hash(0, 0, 0)) in 0x534de0 at simulation start
    game::starfield_generate(f, kBackgrounds, std::ref(r), shade);
    const Dumped first[8] = {{0xc02562b9, 0xc17ca2e1, 0xbd97cc64, 1, 21811, 0x6e}, {0x41648cf0, 0x409e15dc, 0xc0a7f68f, 2, 0, 0},
                             {0xc1035cfc, 0xc123ad5b, 0xc11297c9, 2, 0, 0}, {0x4122f988, 0xc0f84924, 0x41198149, 3, 0, 0x7ed6},
                             {0xc040f242, 0x415f989a, 0xc19a3810, 4, 0, 0}, {0xc0332387, 0x3e02ff11, 0x417c0b3f, 1, 16919, 0x91},
                             {0xc0caa29e, 0xc0f0bcd9, 0xc149f21c, 2, 0, 0}, {0xc1935c53, 0x4037aec3, 0x4171d714, 4, 0, 0}};
    for (int i = 0; i < 8; ++i) CHECK(matches(f.stars[size_t(i)], first[i]));
    CHECK(count_type(f, 1) == 80 && count_type(f, 2) == 82 && count_type(f, 3) == 35 && count_type(f, 4) == 3);
    CHECK(r.s == 0x615ca676u);

    r.s = 0;                 // 0x537c70: srand(0)
    game::starfield_init(f, kBackgrounds, std::ref(r), shade);
    CHECK(f.twinkle[0] == -8191 && f.twinkle[1] == 2542 && f.twinkle[2] == -3197 && f.twinkle[3] == 2867);
    CHECK(f.twinkle[255] == -4228);   // gdb breakpoint 0x537cf0 (before 0x5375f0): random state 0x1ef73300 = 256 draws from 0

    r.s = 0x5942a;           // system S1022: srand(nav_hash(qss)) in 0x534de0, old galaxies draw one rand each
    game::starfield_generate(f, kBackgrounds, std::ref(r), shade);
    const Dumped second[8] = {{0xc141ee02, 0xc086c715, 0xc118ecc3, 3, 0, 0x7ed6}, {0x40d5c430, 0x402f48aa, 0xc1647480, 2, 0, 0},
                              {0x400738ce, 0x416bffab, 0xc0ba8628, 1, 20748, 0x3d}, {0x41b7be5f, 0xc0dc4b40, 0x3f851541, 4, 0, 0},
                              {0x407929b0, 0x41745e1d, 0x4030324d, 1, 16891, 0x41}, {0x40eb9d51, 0x4161d337, 0x3fcd99b5, 2, 0, 0},
                              {0x414b1b85, 0x41a2c3e1, 0x3f746994, 4, 0, 0}, {0x3fe01838, 0xc13476a4, 0x41336659, 2, 0, 0}};
    for (int i = 0; i < 8; ++i) CHECK(matches(f.stars[size_t(i)], second[i]));
    CHECK(count_type(f, 1) == 72 && count_type(f, 2) == 81 && count_type(f, 3) == 44 && count_type(f, 4) == 3);
    CHECK(r.s == 0xac54eb19u);
    // rotation of the three galaxy nodes (node+0x68, gdb)
    const std::pair<int, std::array<double, 9>> nodes[] = {
        {3, {0.2900940179824829, 0, -0.9569981694221497, 0.9462669491767883, -0.1493353694677353, 0.2868410646915436, -0.14291366934776306, -0.9887865781784058, -0.04332129657268524}},
        {6, {0.848668098449707, 0, -0.5289257764816284, -0.5283443927764893, -0.046874191612005234, -0.8477352261543274, -0.02479296736419201, 0.9989007711410522, -0.0397806316614151}},
        {9, {0.27896609902381897, 0, 0.9603009223937988, -0.959926426410675, 0.027926107868552208, 0.2788572907447815, -0.02681746706366539, -0.9996100068092346, 0.007790437433868647}}};
    for (const auto& [i, rot] : nodes) {
        CHECK(f.stars[size_t(i)].type == 4);
        for (size_t k = 0; k < 9; ++k) CHECK(std::fabs(f.stars[size_t(i)].rot[k] - rot[k]) < 2e-7);
    }
}

TEST("Star field 0x537d10: simulation end turns every galaxy into a fixed star, two rand each") {
    game::Starfield f;
    ScriptRand r{0x45aa6};
    const auto shade = [](int level) { return 1000 + level; };
    game::starfield_generate(f, kBackgrounds, std::ref(r), shade);
    ScriptRand probe = r;
    game::starfield_release(f, std::ref(r), shade);
    probe();                                                        // release of the first galaxy (entry 4)
    const int level = int((int64_t(probe()) << 32) / 0x7fff0000) >> 9;
    for (int k = 0; k < 4; ++k) probe();                            // entries 7 and the third galaxy
    CHECK(count_type(f, 4) == 0 && f.stars[4].type == 2 && f.stars[4].galaxy.empty());
    CHECK(f.stars[4].value == uint32_t(1000 + level));
    CHECK(r.s == probe.s);
}

TEST("Drawing stars 0x5324d0: twinkling with phase and write back, fixed index, cross clipped at the edge, galaxy only without space colour") {
    std::vector<uint8_t> tables(32772 + 256 * 256, 0);
    tables[0x7fff] = 7;                                       // T0: white
    tables[0x7ed6] = 9;                                       // T0: reddish cross
    for (size_t i = 0; i < 256 * 256; ++i) tables[32772 + i] = uint8_t(((i >> 8) * 16 + (i & 255)) & 255);   // T1
    formats::Palette pal{};
    for (int k = 0; k < 256; ++k) pal[size_t(k)] = {uint8_t(k), uint8_t(k), uint8_t(k)};
    render::Camera cam;                                       // view along +z, 640 × 480, 60°
    const double f = 320.0 / std::tan(3.14159265358979 / 6.0);
    auto at = [&](double px, double py) { return std::array<float, 3>{float((px - 320.0) * 16.0 / f), float((240.0 - py) * 16.0 / f), 16.0f}; };
    auto fresh = [] {
        formats::Rgba img;
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        return img;
    };
    auto pix = [](const formats::Rgba& img, int x, int y) { return int(img.data[(size_t(y) * 640 + size_t(x)) * 4]); };

    game::Starfield field;
    field.twinkle[2] = 500;
    auto& s = field.stars;
    s[0].type = game::kStarFixed;   s[0].pos = at(320.5, 240.5); s[0].value = 0x1234;
    s[1].type = game::kStarTwinkle; s[1].pos = at(42.5, 240.5);  s[1].value = 254; s[1].param = 1000;
    s[2].type = game::kStarTwinkle; s[2].pos = {0, 0, -16};      s[2].value = 10;  s[2].param = 1000;   // behind the camera
    s[3].type = game::kStarCross;   s[3].pos = at(1.5, 240.5);   s[3].value = 0x7ed6;
    s[4].type = game::kStarGalaxy;  s[4].pos = at(320.5, 101.5);

    formats::Rgba img = fresh();
    render::TileUpdate tiles;
    tiles.reset(640, 480);
    render::draw_starfield(img, cam, field, 200, false, pal, tables, &tiles);
    CHECK(pix(img, 320, 240) == 0x34);                                    // only the lowest byte
    CHECK(s[1].value == 2 && s[1].param == 1500 && pix(img, 42, 240) == 7 * 16 + (1500 >> 9));
    CHECK(s[2].value == 14 && s[2].param == 1000);                        // the phase runs on, the brightness does not
    // cross: x0 = −1 → horizontal x = 0…3 with levels 1…4, vertical y = 238…242
    CHECK(pix(img, 0, 240) == 144 + (0x4ccc >> 9) && pix(img, 1, 240) == 144 + (0x9999 >> 9) && pix(img, 3, 240) == 144 + (0x2666 >> 9));
    CHECK(pix(img, 1, 238) == 144 + (0x2666 >> 9) && pix(img, 1, 242) == 144 + (0x2666 >> 9) && pix(img, 1, 243) == 0 && pix(img, 4, 240) == 0);
    CHECK(tiles.scene[size_t(14 * tiles.cols)] == 2 && tiles.scene[size_t(15 * tiles.cols)] == 2 && tiles.scene[size_t(14 * tiles.cols + 1)] == 0);
    CHECK(pix(img, 320, 101) == 0);                                       // space colour set: no galaxy

    img = fresh();
    render::draw_starfield(img, cam, field, 200, true, pal, tables);
    CHECK(pix(img, 320, 101) == 7);
    img = fresh();
    render::draw_starfield(img, cam, field, 1, true, pal, tables);        // number limited (option 0x4: 100)
    CHECK(pix(img, 320, 240) == 0x34 && pix(img, 320, 101) == 0);
}

namespace {
float fbits(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
std::array<double, 9> mat(const uint32_t (&m)[9]) { std::array<double, 9> r{}; for (size_t i = 0; i < 9; ++i) r[i] = double(fbits(m[i])); return r; }
std::array<double, 3> vec(const uint32_t (&v)[3]) { return {double(fbits(v[0])), double(fbits(v[1])), double(fbits(v[2]))}; }
}

TEST("Dust 0x531dd0: new position bit exact as in the gdb extract of the original (mode 0 and 1), state 1 → 2") {
    const game::DustView view;
    CHECK(bits(view.slope_x) == 0x3f13cd3au && bits(view.slope_y) == 0x3eddb3d8u);   // view +0x1c/+0x20 from the extract
    {
        const uint32_t rot[9] = {0xbf7e2b7b, 0x3a0c0d6f, 0xbdf472d8, 0xadbaa878, 0x3f7fff58, 0x3b92ab4f, 0x3df47379, 0x3b919ee1, 0xbf7e2ad4};
        const uint32_t pos[3] = {0x46ec3fd3, 0x46ea4e02, 0x46bcff03};
        ScriptRand r{0x4fef8dbf};
        game::DustParticle d;
        d.state = 1;
        game::dust_spawn(d, 0, mat(rot), vec(pos), game::kDustScale, view, std::ref(r));
        CHECK(d.state == 2 && bits(d.pos[0]) == 0x4887fb02u && bits(d.pos[1]) == 0x4884f41cu && bits(d.pos[2]) == 0x48537ae4u);
        CHECK(r.s == 0xcdbea3eau);
        ScriptRand r2{0x4fef8dbf};                           // cross check: mode 1 fixes z and draws one rand less
        game::DustParticle e;
        e.state = 1;
        game::dust_spawn(e, 1, mat(rot), vec(pos), game::kDustScale, view, std::ref(r2));
        CHECK(bits(e.pos[2]) != 0x48537ae4u && r2.s != 0xcdbea3eau);
    }
    {
        const uint32_t rot[9] = {0xbf7e0d8b, 0x3a14f512, 0xbdfc1bce, 0xad625265, 0x3f7fff4d, 0x3b974142, 0x3dfc1c7e, 0x3b961abf, 0xbf7e0cd9};
        const uint32_t pos[3] = {0x46ec3d62, 0x46ea4e19, 0x46bc85d6};
        ScriptRand r{0xfdfc5f1f};
        game::DustParticle d;
        d.state = 2;
        game::dust_spawn(d, 1, mat(rot), vec(pos), game::kDustScale, view, std::ref(r));
        CHECK(d.state == 2 && bits(d.pos[0]) == 0x48794da7u && bits(d.pos[1]) == 0x487ff80au && bits(d.pos[2]) == 0x4845f8f3u);
        CHECK(r.s == 0x8135c035u);
        d.state = 0;                                         // neither 1 nor 2: position stays
        game::dust_spawn(d, 1, mat(rot), vec(pos), game::kDustScale, view, std::ref(r));
        CHECK(d.state == 0 && bits(d.pos[0]) == 0x48794da7u);
    }
}

TEST("Drawing dust 0x532a58: dot T0[0x529f], dimming from 13107.2, regeneration behind the camera, conversion after the warp") {
    std::vector<uint8_t> tables(32772 + 256 * 256, 0);
    tables[0x529f] = 5;
    for (size_t i = 0; i < 256 * 256; ++i) tables[32772 + i] = uint8_t(((i >> 8) * 16 + (i & 255)) & 255);
    formats::Palette pal{};
    for (int k = 0; k < 256; ++k) pal[size_t(k)] = {uint8_t(k), uint8_t(k), uint8_t(k)};
    formats::Rgba img;
    img.width = 640; img.height = 480;
    img.data.assign(640 * 480 * 4, 0);
    auto pix = [&](int x, int y) { return int(img.data[(size_t(y) * 640 + size_t(x)) * 4]); };
    render::Camera cam;
    cam.pos = {10, 20, 30};
    game::Starfield field;
    field.dust_count = game::kDustCount;
    const std::array<float, 3> c9{90, 180, 270};               // camera · 9
    for (auto& d : field.dust) { d.state = 2; d.pos = {c9[0], c9[1], c9[2] + 20000.0f}; }   // beyond 16384: invisible
    field.dust[0].pos = {c9[0], c9[1], c9[2] + 100.0f};         // picture centre, near
    field.dust[1].pos = {c9[0], c9[1] + 10.0f, c9[2] + 14745.6f};   // half dimmed
    field.dust[2].pos = {c9[0], c9[1], c9[2] - 5.0f};           // behind the camera → mode 1 (z = 16384, invisible)
    ScriptRand r{1234};
    render::DustViewer v;
    v.ship = 0;
    render::TileUpdate tiles;
    tiles.reset(640, 480);
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
    CHECK(pix(320, 240) == 5 && tiles.scene[size_t(15 * tiles.cols + 20)] == 2);
    const double f = 320.0 / std::tan(3.14159265358979 / 6.0);
    const int y1 = int(std::floor(240.0 - 10.0 * f / 14745.6));
    const float t = (14745.6f - 13107.2001953125f) * -3.0517578125e-4f + 1.0f;
    CHECK(pix(320, y1) == 5 * 16 + (int(t * 65536.0f) >> 9));
    CHECK(field.dust[2].state == 2 && field.dust[2].pos[2] != c9[2] - 5.0f);
    CHECK(r.s != 1234u && field.dust_ship == 0 && !field.dust_warp);

    // warp end: position + camera · 8.96
    field.dust_warp = true;
    const float before = field.dust[3].pos[0];
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
    CHECK(field.dust[3].pos[0] == before + 10.0f * 8.96f && !field.dust_warp);
    // without player: flag cleared, nothing changed
    v.ship = -1;
    field.dust_warp = true;
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
    CHECK(field.dust_ship == -1 && !field.dust_warp && field.dust[3].pos[0] == before + 10.0f * 8.96f);
}

TEST("Warp streaks 0x587630/0x589b40: projection, cone and picture clipping, colours as in the gdb extract of the original (only with game data)") {
    if (!std::ifstream("gamefiles/cd1-data/PALETTES/COLOR.PAL").good()) throw test::Skipped{"no game data"};
    const formats::GamePalette g = formats::read_pal(formats::read_file("gamefiles/cd1-data/PALETTES/COLOR.PAL"));
    CHECK(g.tables[0] == 0x3 && g.tables[0x1f] == 0xde && g.tables[0x320] == 0x5a && g.tables[0x7c00] == 0x7e);
    const render::Camera cam;
    const game::DustView view;
    CHECK(bits(view.line_far) == 0x479c4000u && bits(view.focal) == 0x440a9066u);
    // depths of a streak newly created at z = 16384 (extract l2 1–4), x/y integer in the camera frame
    const float z0 = 16384.0f, z1 = 17185.875f, z2 = 18789.62109375f, z3 = 20393.37109375f;
    struct Line { float x, y, za, zb; int ia, ib, sx, sy; std::array<int, 3> c; };   // vertex A: x16, y16 and colour (vertex colour >> 3)
    const Line lines[] = {
        {-4623, -3595, z0, z1, 0x03, 0xde, 10722214, 23698844, {0, 0, 0}},           // unclipped
        {-4623, -3595, z1, z2, 0xde, 0x5a, 11200436, 23326963, {2, 2, 31}},
        {-4623, -3595, z2, z3, 0x5a, 0x7e, 12034425, 22678425, {0, 25, 0}},
        {-11704, 8152, z2, z3, 0x5a, 0x7e, 3, 1121685, {26, 0, 0}},                  // linker Kegelrand, Index 0x7d
        {-10698, 1512, z1, z2, 0xde, 0x5a, 3, 12764635, {4, 20, 6}},                 // linker Kegelrand, Index 0x2d
        {450, 7200, z0, z1, 0x03, 0xde, 21954559, 1, {0, 0, 10}},                    // upper cone edge, index 0xbd
    };
    for (const Line& l : lines) {
        render::LineVertex a, b;
        CHECK(render::dust_line(cam, view, {l.x, l.y, l.za}, {l.x, l.y, l.zb}, l.ia, l.ib, g.palette, g.tables, a, b));
        CHECK(a.x == l.sx && a.y == l.sy && a.c == l.c);
    }
    // right/bottom the cone section hits 640 or 480, only 0x589b40 clips to 639/479 (prim 15, 21, 39; picture position as float x16/65536)
    const Line edge[] = {
        {11633, 5400, z2, z3, 0x5a, 0x7e, 639 << 16, 0, {27, 0, 0}},
        {-2764, -7115, z0, z1, 0x03, 0xde, 0, 479 << 16, {0, 0, 2}},
        {9809, -6480, z0, z1, 0x03, 0xde, 639 << 16, 0, {1, 1, 24}},
    };
    const float other[] = {91.92123413085938f, 227.1544189453125f, 450.737060546875f};
    for (size_t i = 0; i < 3; ++i) {
        const Line& l = edge[i];
        render::LineVertex a, b;
        CHECK(render::dust_line(cam, view, {l.x, l.y, l.za}, {l.x, l.y, l.zb}, l.ia, l.ib, g.palette, g.tables, a, b));
        CHECK(l.sx ? a.x == l.sx && std::fabs(float(a.y / 65536.0) - other[i]) < 2e-5f : a.y == l.sy && std::fabs(float(a.x / 65536.0) - other[i]) < 2e-5f);
        CHECK(a.c == l.c);
    }
    render::LineVertex a, b;
    CHECK(!render::dust_line(cam, view, {20000, 0, z0}, {20000, 0, z1}, 3, 0xde, g.palette, g.tables, a, b));          // both right
    CHECK(!render::dust_line(cam, view, {0, 0, 80001}, {0, 0, 81000}, 3, 0xde, g.palette, g.tables, a, b));            // both behind 80000
    CHECK(render::dust_line(cam, view, {100, 0, 79000}, {100, 0, 81000}, 3, 0xde, g.palette, g.tables, a, b));         // B to 80000 …
    CHECK(b.x == int(double(fbits(0x440a9066)) * 100 * (1.0 / 80000) * 65536) + (320 << 16) && b.c[2] < 31);          // … the colour runs along
}

TEST("Warp streaks 0x532b39: four lines black–blue–green–red–black, position stays, tiles ± 1, regeneration without skipping") {
    std::vector<uint8_t> tables(32772 + 256 * 256, 0);
    formats::Palette pal{};
    tables[0x1f] = 1; tables[0x320] = 2; tables[0x7c00] = 3;
    pal[1] = {0, 0, 248}; pal[2] = {0, 200, 0}; pal[3] = {248, 0, 0};
    formats::Rgba img;
    img.width = 640; img.height = 480;
    img.data.assign(640 * 480 * 4, 0);
    render::Camera cam;
    game::Starfield field;
    field.dust_count = 1;
    field.dust[0].state = 2;
    field.dust[0].pos = {4000.0f, 0.0f, 10000.0f};
    render::DustViewer v;
    v.ship = 0; v.warp = true; v.forward = {0, 0, 1}; v.speed = 150000.0f;   // steps 1000, 2000, 2000, 1000
    ScriptRand r{1234};
    render::TileUpdate tiles;
    tiles.reset(640, 480);
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
    CHECK(r.s == 1234u && field.dust[0].pos[0] == 4000.0f && field.dust[0].pos[2] == 10000.0f && field.dust_warp);
    const double f = 320.0 / std::tan(3.14159265358979 / 6.0);
    auto col = [&](double z) { return int(320 + 4000 * f / z); };            // picture column
    auto px = [&](int x, int c) { return int(img.data[(240 * 640 + size_t(x)) * 4 + size_t(c)]); };
    const int blue = col(11000), green = col(13000), red = col(15000);
    CHECK(px(blue, 2) > 200 && px(blue, 0) == 0);
    CHECK(px(green, 1) > 180 && px(green, 2) < 30);
    CHECK(px(red, 0) > 220 && px(red, 1) < 30);
    int lit = 0;
    for (int x = col(16000) + 1; x < col(10000) - 1; ++x) lit += px(x, 0) + px(x, 1) + px(x, 2) > 0;
    CHECK(lit == col(10000) - col(16000) - 2);                              // without gaps
    CHECK(px(col(16000) - 1, 0) == 0 && px(col(10000) + 1, 2) == 0);
    for (int x = col(16000); x <= col(10000); ++x) CHECK(tiles.scene[size_t(15 * tiles.cols + x / 16)] == 2);
    CHECK(tiles.scene[size_t(14 * tiles.cols + col(12000) / 16)] == 2);    // y 240 − 1 lies in tile row 14

    // nebula (0x538080): far plane 4000, the whole streak behind it is dropped; position and random stay. before that blend to the nebula colour (0x578320)
    auto lit_pixels = [&]() { int n = 0; for (size_t i = 0; i < img.data.size(); i += 4) n += img.data[i] + img.data[i + 1] + img.data[i + 2] > 0; return n; };
    v.fog = {true, {0, 8, 96}, 4000.f, 192.f / 255.f};
    img.data.assign(640 * 480 * 4, 0);
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
    CHECK(lit_pixels() == 0 && r.s == 1234u && field.dust[0].pos[2] == 10000.0f);
    field.dust[0].pos = {800.0f, 0.0f, 2000.0f};
    v.speed = 75000.0f;                                                      // steps 500, 1000, 1000, 500: green at z 3500, end at 4000
    img.data.assign(640 * 480 * 4, 0);
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
    const int g = px(int(320 + 800 * f / 3500), 1), gb = px(int(320 + 800 * f / 3500), 2);
    CHECK(g > 48 && g < 72 && gb > 60 && gb < 84);                           // 200 · 0.30 + 8 · 0.70 or 96 · 0.70
    CHECK(px(int(320 + 800 * f / 4000) - 2, 1) == 0 && px(int(320 + 800 * f / 4000) + 2, 1) > 0);
    v.fog = {};
    v.speed = 150000.0f;

    // behind the camera: mode 1 (z = 16384) with the position in warp scale, after that drawn all the same
    cam.pos = {1000, 0, 0};
    int inside = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        img.data.assign(640 * 480 * 4, 0);
        field.dust[0].pos = {0.0f, 0.0f, -10.0f};
        r.s = seed;
        render::draw_dust(img, cam, field, v, pal, tables, std::ref(r), &tiles);
        CHECK(r.s != seed && field.dust[0].pos[2] == 16384.0f);
        const float x = field.dust[0].pos[0] - 1000.0f * game::kDustScaleWarp, y = field.dust[0].pos[1];
        CHECK(x == std::floor(x));                                          // rand integer + camera · 0.04
        if (std::fabs(x) >= 9400 || std::fabs(y) >= 7000) continue;
        ++inside;
        int any = 0;
        for (uint8_t b : img.data) any += b != 0 && b != 255;
        CHECK(any > 0);
    }
    CHECK(inside > 3);
}

TEST("Galaxy model 0x585580: vertex order, cone section, picture position and texels as in the gdb extract of the original (only with game data)") {
    if (!std::ifstream("gamefiles/cd1-data/OBJECTS/GA13/OBJ/CARTWHE1.PCX").good()) throw test::Skipped{"no game data"};
    render::Camera cam;
    cam.pos = {29999.98046875, 29999.99609375, 26195.8984375};
    cam.rot = {-0.9286519885063171, -0.12223324924707413, 0.3502349555492401, -0.15829704701900482, 0.9844507575035095, -0.0761496052145958,
               -0.33548104763031006, -0.12615764141082764, -0.9335613250732422};
    const formats::GamePalette pal = formats::read_pal(formats::read_file("gamefiles/cd1-data/PALETTES/COLOR.PAL"));
    struct Galaxy { const char* dir; std::array<float, 3> pos; render::Mat3 rot; std::vector<std::vector<std::array<float, 4>>> polys;   // x, y, u, v
                    std::vector<std::tuple<int, int, std::array<int, 3>>> pixels; };
    const Galaxy galaxies[] = {
        {"GA13", {30003.31640625f, 30001.251953125f, 26172.1640625f},
         {0.990294873714447, 0, -0.138982355594635, -0.007345059886574745, 0.9986025094985962, -0.0523359589278698, 0.1387881338596344, 0.05284886434674263, 0.988910973072052},
         {{{431.320435f, 148.78978f, 0.5f, 0.5f}, {387.044647f, 209.601822f, 0.99999994f, 0.99999994f}, {493.666962f, 192.637756f, 0.0f, 0.99999994f}},
          {{370.072571f, 105.714508f, 0.99999994f, 0.0f}, {387.044647f, 209.601822f, 0.99999994f, 0.99999994f}, {431.320435f, 148.78978f, 0.5f, 0.5f}},
          {{478.618347f, 83.8268433f, 0.0f, 0.0f}, {370.072571f, 105.714508f, 0.99999994f, 0.0f}, {431.320435f, 148.78978f, 0.5f, 0.5f}},
          {{478.618347f, 83.8268433f, 0.0f, 0.0f}, {431.320435f, 148.78978f, 0.5f, 0.5f}, {493.666962f, 192.637756f, 0.0f, 0.99999994f}}},
         {{427, 156, {49, 210, 173}}, {452, 137, {8, 138, 33}}, {429, 134, {0, 89, 0}}, {451, 130, {0, 57, 0}}}},
        {"GA12", {29997.109375f, 30004.576171875f, 26172.515625f},   // clipped top right
         {0.9928185343742371, 0, 0.11963026225566864, 0.022991642355918884, 0.9813578724861145, -0.1908089816570282, -0.11740010231733322, 0.19218918681144714, 0.9743102788925171},
         {{{639.0f, 64.3885651f, 0.12725991f, 0.872739971f}, {639.0f, 80.4838715f, 0.135353148f, 0.99999994f}, {528.461243f, 101.352524f, 0.99999994f, 0.99999994f}, {584.899109f, 28.5911255f, 0.5f, 0.5f}},
          {{540.890503f, 1.52587891e-05f, 0.806742549f, 0.193257391f}, {584.899109f, 28.5911255f, 0.5f, 0.5f}, {528.461243f, 101.352524f, 0.99999994f, 0.99999994f}, {515.937805f, 1.52587891e-05f, 0.99999994f, 0.14159894f}},
          {{607.075989f, 1.52587891e-05f, 0.322655559f, 0.322655559f}, {584.899109f, 28.5911255f, 0.5f, 0.5f}, {540.890503f, 1.52587891e-05f, 0.806742549f, 0.193257391f}},
          {{639.0f, 3.05175781e-05f, 0.0961275101f, 0.383207321f}, {639.0f, 64.3885651f, 0.12725991f, 0.872739971f}, {584.899109f, 28.5911255f, 0.5f, 0.5f}, {607.075989f, 1.52587891e-05f, 0.322655618f, 0.322655618f}}},
         {{584, 31, {156, 162, 156}}, {585, 23, {66, 69, 58}}, {545, 51, {49, 49, 25}}, {593, 19, {16, 16, 8}}}},
    };
    for (const Galaxy& g : galaxies) {
        const std::string dir = std::string("gamefiles/cd1-data/OBJECTS/") + g.dir;
        const formats::Indexed tex = formats::read_pcx(formats::read_file(dir + "/OBJ/CARTWHE1.PCX"));
        const formats::Lwo mesh = formats::read_lwo(formats::read_file(dir + "/OBJ/SPRITE.LWO"));
        const auto polys = render::galaxy_polygons(cam, mesh, g.pos, g.rot, tex);
        CHECK(polys.size() == g.polys.size());
        for (size_t i = 0; i < polys.size(); ++i) {
            CHECK(polys[i].size() == g.polys[i].size());
            for (size_t k = 0; k < polys[i].size(); ++k) {
                const render::TexVertex& v = polys[i][k];
                const std::array<float, 4>& o = g.polys[i][k];
                CHECK(std::fabs(v.x / 65536.0 - o[0]) < 1e-3 && std::fabs(v.y / 65536.0 - o[1]) < 1e-3);
                CHECK(std::fabs(v.u / 65536.0 / tex.width - o[2]) < 1e-5 && std::fabs(v.v / 65536.0 / tex.height - o[3]) < 1e-5);
                if (o[0] == 639.0f) CHECK(v.x == 639 << 16);
                if (o[1] < 1e-4f) CHECK(v.y >= 1 && v.y <= 2);
            }
        }
        // pixels from the screenshot of the original (Wine); the right edge 639 does not belong any more, line 0 does
        formats::Rgba img;
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        render::draw_galaxy(img, cam, mesh, g.pos, g.rot, tex, pal.palette, pal.tables);
        for (const auto& [x, y, c] : g.pixels)
            for (size_t k = 0; k < 3; ++k) CHECK(img.data[(size_t(y) * 640 + size_t(x)) * 4 + k] == c[k]);
        if (g.pos[1] > 30004.0f) CHECK(img.data[(30 * 640 + 639) * 4 + 3] == 0 && img.data[(30 * 640 + 638) * 4 + 3] == 255 && img.data[560 * 4 + 3] == 255);
    }
}

TEST("Dust in zoom out (135°): particles and warp streaks fill the full cone instead of a 60° inner box") {
    std::vector<uint8_t> tables(32772 + 256 * 256, 0);
    tables[0x529f] = 5;
    for (size_t i = 0; i < 256 * 256; ++i) tables[32772 + i] = 5;
    tables[0x1f] = 1; tables[0x320] = 2; tables[0x7c00] = 3;
    formats::Palette pal{};
    pal[5] = {200, 200, 200};
    pal[1] = {0, 0, 248}; pal[2] = {0, 200, 0}; pal[3] = {248, 0, 0};
    render::Camera cam;
    cam.fov_deg = 135.0;   // 3π/4: tan(67.5°) ≈ 2.414 (outside the 60° cone x > 0.577·z)
    game::Starfield field;
    field.dust_count = 1;
    field.dust[0].state = 2;
    field.dust[0].pos = {1800.0f, 0.0f, 1000.0f};   // x/z = 1.8 > 0.577, but < 2.414 → must be visible
    ScriptRand r{1};
    render::DustViewer v;
    v.ship = 0;
    formats::Rgba img;
    img.width = 640; img.height = 480;
    img.data.assign(640 * 480 * 4, 0);
    render::draw_dust(img, cam, field, v, pal, tables, std::ref(r));
    const double f = 320.0 / std::tan(135.0 * 3.14159265358979 / 360.0);
    const int x = int(std::floor(320.0 + 1800.0 * f / 1000.0));
    CHECK(x > 500 && x < 640);
    CHECK(img.data[(240 * 640 + size_t(x)) * 4] == 200);
}

TEST("Map line 0x587e90: picture clipping 0x588770 drops lines below (h−1)·65536, drawn from the smaller y (0x587fad)") {
    // map field 221×154 as science/helm: focal length 221 / (2 tan 30°), slopes tan 30° and tan 30° · 154/221
    game::DustView v;
    v.slope_x = 0.577350259f;
    v.slope_y = float(0.577350259 * 154 / 221);
    v.focal = float(221 / (2 * 0.5773502691896257));
    v.near = 1;
    v.line_far = 100000;
    render::LineVertex a, b;
    // front bottom edge: y = −0.4 · z → picture line 77 + 0.4 · 191.4 = 153.56 > 153: both ends outside at the bottom, nothing drawn
    CHECK(!render::map_line(v, 221, 154, {-10000, -10000, 25000}, {10000, -10000, 25000}, a, b));
    // a bit higher (line 152.x) it stays
    CHECK(render::map_line(v, 221, 154, {-10000, -9800, 25000}, {10000, -9800, 25000}, a, b));
    CHECK((a.y >> 16) == 152 && (b.y >> 16) == 152);
    // the same line in both directions yields the same pixels
    std::vector<std::pair<int, int>> p1, p2;
    render::LineVertex u{3 << 16, 2 << 16, {}}, w{20 << 16, 9 << 16, {}};
    render::map_line_pixels(u, w, [&](int x, int y) { p1.emplace_back(x, y); });
    render::map_line_pixels(w, u, [&](int x, int y) { p2.emplace_back(x, y); });
    CHECK(p1 == p2);
    CHECK(p1.front() == std::make_pair(3, 2) && p1.back() == std::make_pair(20, 9));
}
