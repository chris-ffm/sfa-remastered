#include "render/light.hpp"
#include "test.hpp"

#include <cmath>
#include <set>

using namespace sfa::render;

static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

TEST("Light 0x582170: ambient · diffuse factor, directional light from the front only") {
    LightSet ls;
    ls.ambient = 0.5f;
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0), 0.5f));
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 0.5f, 0), 0.25f));
    ls.lights.push_back(Light{true, false, {0, 0, 1}, {}, 0x100, 0.75f});   // space: 0.75 / 0.5 (0x4435c7/0x4435d6)
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0), 1.25f));
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, -1}, {0, 0, 10}, 1.0f, 0), 0.5f));   // back side: ambient only
    ls.lights[0].on = false;
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0), 0.5f));
}

TEST("Light 0x582170: specular s^8·g with a non normalised eye vector (0x57ae90)") {
    LightSet ls;
    ls.lights.push_back(Light{true, false, {0, 0, 1}, {}, 0x100, 1.0f});
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 1}, 0.5f, 0.25f), 0.5f));   // specular off
    ls.specular = true;
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 1}, 0.5f, 0.25f), 0.75f));
    // eye (3,0,1): h = (3,0,2)/√13, s = 2/√13, s^8 = (4/13)^4
    const float s8 = std::pow(4.0f / 13.0f, 4.0f);
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {3, 0, 1}, 1.0f, 1.0f), 1.0f + s8));
}

TEST("Light 0x582170: point light with falloff range/|v| − 1, limited to 1.99998") {
    LightSet ls;
    ls.lights.push_back(Light{true, true, {}, {0, 0, 128}, 256, 1.0f});
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0), 1.0f));
    ls.lights[0].pos = {0, 0, 64};
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0), 1.9999847f));
    ls.lights[0].pos = {0, 0, 300};
    CHECK(near(surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0), 0.0f));
}

TEST("Light colour 0x582170: C = T1[ambient], per light with colour byte C = T2[C·256 + T1[colour·256 + (clamp(i)·65536 >> 9)]]") {
    std::vector<uint8_t> t1(65536), t2(65536);
    for (size_t i = 0; i < t1.size(); ++i) { t1[i] = uint8_t(i * 7 + 3); t2[i] = uint8_t((i >> 8) * 5 + (i & 0xff) * 3 + 1); }
    LightSet ls;
    ls.t1 = t1.data(); ls.t2 = t2.data();
    ls.ambient = 0.5f;
    uint8_t c = 0xee;
    surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0, &c);
    CHECK(c == t1[64]);                                                  // ambient 0.5 → level 64, ambient colour 0
    ls.lights.push_back(Light{true, false, {0, 0, 1}, {}, 0x100, 0.75f});  // space light without colour byte: no mixing
    surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0, &c);
    CHECK(c == t1[64]);
    ls.lights.push_back(Light{true, true, {}, {0, 0, 64}, 128, 0.5f, 9});   // point light: i = 0.5 · (128/64 − 1) = 0.5 → level 64
    surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0, &c);
    CHECK(c == t2[size_t(t1[64]) * 256 + t1[9 * 256 + 64]]);
    ls.lights[1].strength = 1.5f;                                        // i = 1.5 · 1 = 1.5 → level 192
    ls.lights[1].pos = {0, 0, 64};
    surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0, &c);
    CHECK(c == t2[size_t(t1[64]) * 256 + t1[9 * 256 + 192]]);
    ls.lights[1].pos = {0, 0, 300};                                      // out of range: light skipped (0x582333 → 0x5824b4)
    surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0, &c);
    CHECK(c == t1[64]);
    ls.ambient = 0;                                                      // cross check: without ambient C starts at 0
    ls.lights[1].pos = {0, 0, 64};
    surface_light(ls, {0, 0, 0}, {0, 0, 1}, {0, 0, 10}, 1.0f, 0, &c);
    CHECK(c == t2[0 * 256 + t1[9 * 256 + 192]]);
}

#include "render/scene.hpp"
#include <limits>

TEST("Scene with original light (Direct3D way 0x5845a0): vertex colour RGB555(T0[COLR]) · min(clamp(L + LUMI), 1), without specular, picture RGB565 (gdb masks)") {
    using namespace sfa::formats;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t((200 >> 3) << 10 | (100 >> 3) << 5 | (50 >> 3))] = 7;          // T0: COLR (200, 100, 50) → Index 7
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);   // T1[7][level] = level
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{uint8_t(i), uint8_t(i), uint8_t(i)};
    pal[7] = Rgb{200, 100, 50};                    // hi colour (25, 12, 6) → channels 200, 96, 48
    SceneLight light;
    light.set.ambient = 0.5f;
    light.set.lights.push_back(Light{true, false, {0, 0, -1}, {}, 0x100, 0.75f});
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.poly_color = {{200, 100, 50}};
    Rgba img;
    img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, &light);
    // without surface: k = 1, L = 0.5 + 0.75 = 1.25 → limited to 1: 200/255·31 = 24.3 → 24 → 197; green 6 bits: 96/255·63 = 23.7 → 24 → 97; 48 → 6 → 49
    CHECK(img.data[(24 * 64 + 32) * 4] == 197 && img.data[(24 * 64 + 32) * 4 + 1] == 97 && img.data[(24 * 64 + 32) * 4 + 2] == 49);
    light.set.lights.clear();                      // cross check L = 0.5: 0x8000·200 >> 16 = 100 → 12.2 → 12 → 99
    img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, &light);
    CHECK(img.data[(24 * 64 + 32) * 4] == 99);
    light.set.lights.push_back(Light{true, false, {0, 0, -1}, {}, 0x100, 0.75f});
    Surface s;
    s.name = "S";
    s.luminosity = 256;                            // 256 → 255 (0x59030d): L = 2.246 → 0x1f000; specular part has no effect (SPECULARENABLE off)
    mesh.surface_names = {"S"};
    mesh.surfaces = {s};
    img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, &light);
    CHECK(img.data[(24 * 64 + 32) * 4] == 197);
}

TEST("Vertex light 0x585460 with smoothing (FLAG bit 4): vertex normal = sum of the face normals (0x57bad0), level interpolated in the picture") {
    using namespace sfa::formats;
    Lwo mesh;                                      // roof: ridge at x = 0 closer to the camera, edges at z = 10
    mesh.points = {{-5, -5, 10}, {0, -5, 6}, {0, 5, 6}, {-5, 5, 10}, {5, -5, 10}, {5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    mesh.polys.push_back(LwoPoly{{1, 4, 5, 2}, 0});
    Surface s;
    s.name = "S";
    s.color = {200, 100, 50};
    mesh.surface_names = {"S"};
    mesh.surfaces = {s};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t((200 >> 3) << 10 | (100 >> 3) << 5 | (50 >> 3))] = 7;
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{uint8_t(i), uint8_t(i), uint8_t(i)};
    pal[7] = Rgb{200, 100, 50};
    SceneLight light;
    light.set.ambient = 0.0f;
    light.set.lights.push_back(Light{true, false, {0, 0, -1}, {}, 0x100, 0.75f});
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    auto row = [&](int& lo, int& hi, int& at_ridge) {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, {m}, &light);
        lo = 256; hi = -1; at_ridge = img.data[(24 * 64 + 32) * 4];
        for (int x = 0; x < 64; ++x)
            if (int v = img.data[(24 * 64 + x) * 4]; v > 0) { lo = std::min(lo, v); hi = std::max(hi, v); }
    };
    int lo = 0, hi = 0, ridge = 0;
    row(lo, hi, ridge);
    CHECK(hi > 0 && lo == hi);                     // without smoothing: one level per face, both faces equally tilted
    mesh.surfaces[0].flags = 4;
    int slo = 0, shi = 0, sridge = 0;
    row(slo, shi, sridge);
    CHECK(shi > slo);                              // smoothing: gradient across the face
    CHECK(sridge > hi);                            // ridge: vertex normal (0, 0, −1) points to the light, brighter than the face
    CHECK(sridge >= shi - 2);                      // brightest spot at the ridge
}

TEST("Direct3D way: texel filtered bilinearly (MAG/MIN LINEAR, 0x577759), RGB555 from the game palette, MODULATE with white 248") {
    using namespace sfa::formats;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface s;
    s.name = "S";
    s.texture = "C:\\T\\CHECK.PCX";
    s.ctex = "Planar Image Map";
    s.tflags = 4;                                  // axis Z: u = x/10 + 0.5, v = −y/10 + 0.5
    s.tsize = {10, 10, 1};
    mesh.surface_names = {"S"};
    mesh.surfaces = {s};
    Indexed tex;                                   // 2×2 chessboard: white (own index 1) and black (index 2)
    tex.width = 2; tex.height = 2;
    tex.pixels = {1, 2, 2, 1};
    tex.palette[1] = Rgb{255, 255, 255};
    tex.palette[2] = Rgb{0, 0, 0};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[0x7fff] = 1;                            // T0: white → game index 1, black → 0
    Palette pal{};
    pal[1] = Rgb{255, 255, 255};
    SceneLight light;
    light.set.ambient = 1.0f;                      // L = 1 → Eckfarbe 248
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.tex = [&](const std::string&) { return &tex; };
    Rgba img;
    img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, &light);
    int peak = 0;                                  // texel centre (u = v = 0.25) lies between pixel centres: peak just below white
    bool steps555 = true;                          // picture RGB555: only values round(q·255/31)
    for (size_t i = 0; i < img.data.size(); i += 4) {
        peak = std::max(peak, int(img.data[i]));
        const int q = int(std::lround(img.data[i] * 31 / 255.0));
        steps555 = steps555 && img.data[i] == std::lround(q * 255 / 31.0);
    }
    CHECK(peak >= 239 && peak <= 247);             // 31·248/255 = 30.2 → at most level 30 = 247 (cross check full white 255 excluded)
    CHECK(steps555);
    std::set<int> row;
    for (int x = 8; x < 56; ++x) row.insert(img.data[(size_t(10) * 64 + size_t(x)) * 4]);
    CHECK(row.size() > 6);                         // cross check: nearest texel would give only two values (black, white)
    const int mid = img.data[(24 * 64 + 32) * 4];  // meeting point of the four texels: mean
    CHECK(mid > 90 && mid < 160);
}

TEST("Sunlight per object (0x440670 → 0x440d70): SceneModel::light_dir replaces the direction of light 0 for this model only") {
    using namespace sfa::formats;
    Lwo mesh;                                      // face at z = 10 towards the camera (normal (0, 0, −1))
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface s;
    s.name = "S";
    s.color = {200, 100, 50};
    mesh.surface_names = {"S"};
    mesh.surfaces = {s};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t((200 >> 3) << 10 | (100 >> 3) << 5 | (50 >> 3))] = 7;
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{uint8_t(i), uint8_t(i), uint8_t(i)};
    pal[7] = Rgb{200, 100, 50};
    SceneLight light;
    light.set.ambient = 0.0f;
    light.set.lights.push_back(Light{true, false, {0, 0, 1}, {}, 0x100, 0.75f});   // space light from behind: face unlit
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    auto mid = [&](const std::vector<SceneModel>& ms) {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, ms, &light);
        return int(img.data[(24 * 64 + 32) * 4]);
    };
    const int dark = mid({m});
    SceneModel lit = m;
    lit.light_dir = Vec3{0, 0, -1};                // sun in front of the face
    const int bright = mid({lit});
    CHECK(bright > dark + 50);                     // cross check: without light_dir the face stays dark
    CHECK(mid({m}) == dark);                       // the global direction stays unchanged
    lit.light_dir = Vec3{0, 0, 0};                 // object in the sun: zero direction, ambient only (0x57ae10)
    CHECK(mid({lit}) == dark);
}

TEST("Transparent faces through Direct3D (0x592980 → 0x578770): colour·a + target·(1 − a), a = min(L, 1)·255 >> 16") {
    using namespace sfa::formats;
    auto quad = [](float z) {
        Lwo q;
        q.points = {{-5, -5, z}, {5, -5, z}, {5, 5, z}, {-5, 5, z}};
        q.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
        q.surface_names = {"S"};
        return q;
    };
    Lwo glass = quad(10), wall = quad(20);
    Surface g;
    g.name = "S"; g.color = {248, 0, 0}; g.transparent = true; g.luminosity = 128;   // L = 0.5 (LUMI only, no light)
    glass.surfaces = {g};
    Surface w;
    w.name = "S"; w.color = {0, 0, 248}; w.luminosity = 256;                          // opaque, L = 255/256
    wall.surfaces = {w};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t(31 << 10)] = 7;
    tables[size_t(31)] = 8;
    Palette pal{};
    pal[7] = Rgb{248, 0, 0};
    pal[8] = Rgb{0, 0, 248};
    SceneLight light;
    light.set.ambient = 0.0f;
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    auto mid = [&](const std::vector<SceneModel>& ms) {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, ms, &light);
        const uint8_t* p = &img.data[(24 * 64 + 32) * 4];
        return std::array<int, 3>{p[0], p[1], p[2]};
    };
    SceneModel mg, mw;
    mg.mesh = &glass; mw.mesh = &wall;
    const auto blue = mid({mw});
    CHECK(blue[0] == 0 && blue[2] > 200);
    const auto over_black = mid({mg});                 // a = 0x8000·255 >> 16 = 127: Rot 248·127/255 → 5 Bit 15 → 123
    CHECK(over_black[0] == 123 && over_black[1] == 0 && over_black[2] == 0);
    const auto over_blue = mid({mw, mg});              // cross check: the blue behind shines through by half
    CHECK(over_blue[0] == 123 && over_blue[2] > 100 && over_blue[2] < blue[2]);
    glass.points = quad(30).points;                     // behind the wall: z test hides the transparent face
    CHECK(mid({mw, mg}) == blue);
}

TEST("Crosshairs 0x577a70: RGB565 blend as measured (gdb 0x577b43/0x577bd3), red overflows in 16 bits") {
    auto run = [](uint16_t dst, int s) {
        uint8_t d[4] = {uint8_t(std::lround((dst >> 11) * 255 / 31.0)), uint8_t(std::lround((dst >> 5 & 63) * 255 / 63.0)), uint8_t(std::lround((dst & 31) * 255 / 31.0)), 255};
        CHECK(to_rgb565(d[0], d[1], d[2]) == dst);   // lossless there and back
        blend_rgb565(d, 0x0fc1, s);
        return to_rgb565(d[0], d[1], d[2]);
    };
    CHECK(run(0xbdf7, 3) == 0x0632);
    CHECK(run(0xbdf7, 1) == 0x0df5);
    CHECK(run(0xa554, 8) == 0x068a);
    CHECK(run(0x9cf3, 1) == 0x0d11);
    CHECK(run(0x52aa, 1) == 0x0ae9);
    // cross check: without overflow red would be preserved (0xbdf7, s 3: red 23·13/16 = 18 instead of 0)
    CHECK((run(0xbdf7, 3) >> 11) == 0);
    uint8_t z[4] = {10, 20, 30, 255};
    blend_rgb565(z, 0x0fc1, 0);                       // source value 0: transparent
    CHECK(z[0] == 10 && z[1] == 20 && z[2] == 30);
}

TEST("Beams without light (0x586270 with switch 1, 0x46ed08/0x53ec38): surface 0 (0x585063), vertices only mesh+0x24 (0x585245); gdb: phaser L = 0x8000") {
    using namespace sfa::formats;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface s;
    s.name = "phaserSur";
    s.color = {200, 100, 50};
    s.luminosity = 128;                            // PHASER1.LWO: LUMI 0,5 (gdb [esp+0x44] = 0,5)
    mesh.surface_names = {"phaserSur"};
    mesh.surfaces = {s};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t((200 >> 3) << 10 | (100 >> 3) << 5 | (50 >> 3))] = 7;
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{uint8_t(i), uint8_t(i), uint8_t(i)};
    pal[7] = Rgb{200, 100, 50};
    SceneLight light;
    light.set.ambient = 0.5f;
    light.set.lights.push_back(Light{true, false, {0, 0, -1}, {}, 0x100, 0.75f});
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    auto px = [&] {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, {m}, &light);
        return int(img.data[(24 * 64 + 32) * 4]);
    };
    CHECK(px() == 197);                            // cross check with light: 0.5 + 0.75 + 0.5 → limited to 1
    m.unlit = true;
    CHECK(px() == 99);                             // face: L = 0 + LUMI = 0.5 (as original 123 at red 247)
    mesh.surfaces[0].flags = 4;                    // FLAG 4 (phaserSur): Eckenweg
    CHECK(px() == 99);                             // gdb 0x58527e: corner 0 + LUMI 0.5 → 0x8000
    m.point_light.assign(4, 0.5f);
    CHECK(px() == 197);                            // mesh+0x24 keeps acting (tractor beam)
}

TEST("Cloak: opacity node+0xf8 damps the diffuse factor (0x5865a2 → [0x6159a4], 0x58502c), LUMI stays") {
    using namespace sfa::formats;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface s;
    s.name = "hull";
    s.color = {200, 100, 50};
    s.reflection = 256;
    mesh.surface_names = {"hull"};
    mesh.surfaces = {s};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t((200 >> 3) << 10 | (100 >> 3) << 5 | (50 >> 3))] = 7;
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{uint8_t(i), uint8_t(i), uint8_t(i)};
    pal[7] = Rgb{200, 100, 50};
    SceneLight light;
    light.set.ambient = 0.25f;
    light.set.lights.push_back(Light{true, false, {0, 0, -1}, {}, 0x100, 0.25f});
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    auto px = [&] {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, {m}, &light);
        return int(img.data[(24 * 64 + 32) * 4]);
    };
    const int full = px();
    m.opacity = 0.5f;
    const int half = px();
    m.opacity = 0.f;
    const int none = px();
    CHECK(full > half && half > none);             // cross check: opacity 1 computes as before, below it darker
    CHECK(std::abs(2 * half - full) <= 2);         // L linear in the diffuse factor: (0.25 + 0.25)·k
    mesh.surfaces[0].luminosity = 128;
    CHECK(px() == 99);                             // opacity 0: only LUMI 0.5 as without light
}

TEST("Transparent texture 0x592980/0x578ab0 (untinted white and tinted flag 0x800) and near plane clipping z >= 2") {
    using namespace sfa::formats;
    Lwo mesh;
    mesh.points = {{-4, -4, 10}, {4, -4, 10}, {4, 4, 10}, {-4, 4, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface s;
    s.name = "glass";
    s.color = {200, 200, 200};
    s.transparent = true;
    s.reflection = 256;
    s.luminosity = 128;   // alpha ~ 0,5
    s.ctex = "Planar Image Map";
    s.texture = "red.pcx";
    s.tflags = 4;   // Z axis
    s.tsize = {8.f, 8.f, 8.f};
    mesh.surface_names = {"glass"};
    mesh.surfaces = {s};
    Indexed tex;
    tex.width = 4; tex.height = 4; tex.pixels.assign(16, 1);
    for (size_t i = 0; i < 256; ++i) tex.palette[i] = Rgb{uint8_t(i), uint8_t(i), uint8_t(i)};
    tex.palette[1] = Rgb{248, 0, 0};   // red texture
    std::vector<uint8_t> tables(32772 + 2 * 65536, 0);
    tables[size_t((248 >> 3) << 10)] = 2;   // rot
    tables[size_t((248 >> 3) << 10 | (248 >> 3) << 5 | (248 >> 3))] = 3;   // white
    tables[size_t((200 >> 3) << 10 | (200 >> 3) << 5 | (200 >> 3))] = 4;   // grey
    Palette pal{};
    pal[1] = Rgb{0, 248, 0};   // target background green
    pal[2] = Rgb{248, 0, 0};
    pal[3] = Rgb{248, 248, 248};
    pal[4] = Rgb{200, 200, 200};
    pal[5] = Rgb{0, 0, 248};   // T2 tint blue
    SceneLight light;
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.unlit = true;
    m.tex = [&](const std::string&) -> const Indexed* { return &tex; };

    Rgba img;
    img.width = 64; img.height = 48;
    img.data.assign(64 * 48 * 4, 255);
    for (size_t i = 0; i < 64 * 48; ++i) { img.data[i * 4] = 0; img.data[i * 4 + 1] = 248; img.data[i * 4 + 2] = 0; }
    render_scene(img, cam, {m}, &light);
    const size_t c = (24 * 64 + 32) * 4;
    CHECK(img.data[c] > 100 && img.data[c + 1] > 100 && img.data[c + 2] < 20);   // untinted: red blended with green

    // cross check flag 0x800 (colored valid, T2 tints to blue -> red*blue = black, blended with green -> darker green)
    m.unlit = false;
    std::array<uint8_t, 256> valid{};
    valid.fill(1);
    light.valid = &valid;
    std::fill(tables.begin() + 32772 + 65536, tables.end(), uint8_t(5));
    Rgba img_tint;
    img_tint.width = 64; img_tint.height = 48;
    img_tint.data.assign(64 * 48 * 4, 255);
    for (size_t i = 0; i < 64 * 48; ++i) { img_tint.data[i * 4] = 0; img_tint.data[i * 4 + 1] = 248; img_tint.data[i * 4 + 2] = 0; }
    render_scene(img_tint, cam, {m}, &light);
    CHECK(img_tint.data[c] < 10 && img_tint.data[c + 1] > 90 && img_tint.data[c + 2] < 20);

    // near plane clipping (tractor beam case: rectangle spans from z = -40 behind the camera to z = +100)
    Lwo beam;
    beam.points = {{-10, -10, -40}, {10, -10, -40}, {10, 10, 100}, {-10, 10, 100}};
    beam.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface bs;
    bs.name = "beam";
    bs.color = {200, 200, 200};
    bs.luminosity = 256;
    beam.surface_names = {"beam"};
    beam.surfaces = {bs};
    SceneModel bm;
    bm.mesh = &beam;
    bm.unlit = true;
    bm.force_transparent = true;
    bm.poly_color = {{0, 0, 248}};
    bm.point_light = {1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<uint8_t> btabs(32772 + 65536, 0);
    btabs[size_t(248 >> 3)] = 1;
    Palette bpal{};
    bpal[1] = Rgb{0, 0, 248};
    SceneLight blight;
    blight.tables = &btabs;
    blight.palette = &bpal;
    Rgba bimg;
    bimg.width = 64; bimg.height = 48;
    bimg.data.assign(64 * 48 * 4, 255);
    for (size_t i = 0; i < bimg.data.size(); i += 4) bimg.data[i] = bimg.data[i + 1] = bimg.data[i + 2] = 0;
    TileUpdate btiles;
    btiles.reset(64, 48);
    render_scene(bimg, cam, {bm}, &blight, &btiles);
    CHECK(bimg.data[(47 * 64 + 32) * 4 + 2] > 200);   // lower screen edge reached despite a vertex at z = -40
    btiles.clear_pass(bimg, Rgb{0, 0, 0});
    CHECK(bimg.data[(47 * 64 + 32) * 4 + 2] == 0);    // tiles of clipped polygons are cleared completely
}

TEST("Draw kind 1 (viewer 0x466be0 → 0x584b30 → software line 0x58a160): edges with pixel = T1[colour·256 + (light >> 9)], inside empty, back side omitted") {
    using namespace sfa::formats;
    using namespace sfa::render;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 3, 2, 1}, 0});   // turned to the camera
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t(31 << 5)] = 7;                       // T0: (0, 248, 0) → Index 7
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);   // T1[7][level] = level
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{0, uint8_t(i), 0};
    SceneLight light;
    light.set.ambient = 0.5f;                          // L = 0.5 → level 64 → green 64 >> 2 = 16 → 65
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.poly_color = {{0, 248, 0}};
    m.outline = true;
    auto draw = [&] {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, {m}, &light);
        return img;
    };
    Rgba img = draw();
    auto green = [&](int x, int y) { return int(img.data[size_t(y * 64 + x) * 4 + 1]); };
    CHECK(green(32, 24) == 0);                     // the inside stays black
    int edge = 0, value = 0;
    for (int x = 0; x < 64; ++x) if (green(x, 24) > 0) { ++edge; value = green(x, 24); }
    CHECK(edge == 2);                              // left and right edge one point each
    CHECK(value == 65);
    mesh.polys[0].verts = {0, 1, 2, 3};            // back side
    img = draw();
    int any = 0;
    for (size_t i = 1; i < img.data.size(); i += 4) any += img.data[i] > 0;
    CHECK(any == 0);
}

TEST("Draw kind 1: common edge of two polygons, at equal depth the one drawn first wins (drawing order 0x586620, poly_order)") {
    using namespace sfa::formats;
    using namespace sfa::render;
    Lwo mesh;
    mesh.points = {{-6, -5, 10}, {0, -5, 10}, {0, 5, 10}, {-6, 5, 10}, {6, -5, 10}, {6, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 3, 2, 1}, 0});   // left, edge 2 → 1 at x = 0
    mesh.polys.push_back(LwoPoly{{1, 2, 5, 4}, 0});   // right, edge 1 → 2 at x = 0
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t(31 << 5)] = 7;                       // (0, 248, 0) → 7
    tables[size_t(16 << 5)] = 9;                       // (0, 128, 0) → 9
    for (size_t lv = 0; lv < 256; ++lv) {
        tables[32772 + 7 * 256 + lv] = 100;
        tables[32772 + 9 * 256 + lv] = 200;
    }
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{0, uint8_t(i), 0};
    SceneLight light;
    light.set.ambient = 0.5f;
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.poly_color = {{0, 248, 0}, {0, 128, 0}};
    m.outline = true;
    auto shared = [&](std::vector<size_t> order) {
        m.poly_order = std::move(order);
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, {m}, &light);
        return int(img.data[size_t(24 * 64 + 32) * 4 + 1]);
    };
    const int left = shared({0, 1}), right = shared({1, 0});
    CHECK(left == shared({}));                     // empty = order of the model
    CHECK(left == ((100 >> 2) * 255 + 31) / 63);   // green 100 to 6 bits
    CHECK(right == ((200 >> 2) * 255 + 31) / 63);
}

TEST("Software way of the faces (0x584810 → 0x583520, 0x5844d0 → 0x582f20): T1 colour, integer depth strictly smaller, dither grid with smoothing") {
    using namespace sfa::formats;
    using namespace sfa::render;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    std::vector<uint8_t> tables(32772 + 65536, 0);
    tables[size_t(31 << 5)] = 7;                                      // (0, 248, 0) → 7
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = uint8_t(lv);   // T1 of colour 7 = light level
    Palette pal;
    for (size_t i = 0; i < 256; ++i) pal[i] = Rgb{0, uint8_t(i), 0};
    SceneLight light;
    light.set.ambient = 0.5f;
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.poly_color = {{0, 248, 0}};
    m.software = true;
    const size_t mid = 24 * 64 + 32;
    auto draw = [&](std::vector<uint32_t>& zi) {
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        render_scene(img, cam, {m}, &light, nullptr, {}, nullptr, {}, &zi);
        return img;
    };
    auto green = [](int lv) { return ((lv >> 2) * 255 + 31) / 63; };   // green to 6 bits
    std::vector<uint32_t> zi(64 * 48, 0xffffffffu);
    zi[mid + 1] = depth_int(10.0);        // equally deep: not drawn (strictly smaller)
    zi[mid + 2] = depth_int(10.0) + 1;    // behind it: drawn
    Rgba img = draw(zi);
    const int flat = img.data[mid * 4 + 1];
    CHECK(flat != 0);
    for (int x = 0; x < 64; ++x)          // flat: one colour over the whole face
        if (img.data[(24 * 64 + size_t(x)) * 4 + 1] != 0) CHECK(img.data[(24 * 64 + size_t(x)) * 4 + 1] == flat);
    CHECK(zi[mid] == depth_int(10.0));
    CHECK(img.data[(mid + 1) * 4 + 1] == 0);
    CHECK(img.data[(mid + 2) * 4 + 1] == flat);
    CHECK(zi[mid + 2] == depth_int(10.0));
    // smoothing (FLAG bit 4 → polygon flag 0x80): equal vertex light, per pixel scattered by the 4 × 4 grid 0x5d6af8
    Surface sf;
    sf.name = "s"; sf.color = {0, 248, 0}; sf.flags = 4;
    mesh.surfaces = {sf};
    mesh.surface_names = {"s"};
    m.poly_color.clear();
    std::vector<uint32_t> zi2(64 * 48, 0xffffffffu);
    img = draw(zi2);
    std::set<int> seen;
    for (size_t y = 22; y < 26; ++y)
        for (size_t x = 30; x < 34; ++x) seen.insert(img.data[(y * 64 + x) * 4 + 1]);
    CHECK(seen.size() > 1);
    // grid ±0x800 / 0x200 = ±4 levels around the face light
    for (int v : seen) CHECK(v >= green(0) && std::abs(v - flat) <= green(8));
}

TEST("Software way of the blend queue (0x592980 → 0x593980, blend table 0x54f080): row 0 leaves the target, from row 7 opaque") {
    using namespace sfa::formats;
    using namespace sfa::render;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Surface sf;
    sf.name = "s"; sf.color = {0, 248, 0}; sf.transparent = true;
    mesh.surfaces = {sf};
    mesh.surface_names = {"s"};
    std::vector<uint8_t> tables(32772 + 65536, 0);
    for (size_t k = 0; k < 32768; ++k) tables[k] = (k >> 5 & 31) >= 16 ? 7 : 0;   // T0: green from half on → 7, otherwise 0 (black)
    for (size_t lv = 0; lv < 256; ++lv) tables[32772 + 7 * 256 + lv] = 7;
    Palette pal{};
    pal[7] = Rgb{0, 248, 0};
    SceneLight light;
    light.tables = &tables;
    light.palette = &pal;
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.software = true;
    m.unlit = true;   // light = LUMI
    auto draw = [&](int lumi, std::vector<uint32_t>& zi) {
        mesh.surfaces[0].luminosity = int16_t(lumi);
        Rgba img;
        img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
        for (size_t i = 0; i < 64 * 48; ++i) img.data[i * 4 + 2] = 255;   // blue ground
        render_scene(img, cam, {m}, &light, nullptr, {}, nullptr, {}, &zi);
        return img;
    };
    const size_t mid = 24 * 64 + 32;
    std::vector<uint32_t> zi(64 * 48, 0xffffffffu);
    Rgba img = draw(256, zi);             // LUMI 1.0 → 0xff00 · 8 = row 7 or 8: opaque in the colour
    for (size_t y = 22; y < 26; ++y)
        for (size_t x = 30; x < 34; ++x) {
            const size_t o = (y * 64 + x) * 4;
            CHECK(img.data[o + 1] == (62 * 255 + 31) / 63);   // green 248 to 6 bits
            CHECK(img.data[o + 2] == 0);
        }
    CHECK(zi[mid] == depth_int(10.0));
    std::vector<uint32_t> zi2(64 * 48, 0xffffffffu);
    img = draw(0, zi2);                   // without light: 0x1000 · 8 ± scatter → row 0 (target stays) or 1 (1/7 colour)
    int kept = 0;
    for (size_t y = 22; y < 26; ++y)
        for (size_t x = 30; x < 34; ++x) if (img.data[(y * 64 + x) * 4 + 2] == 255) ++kept;
    CHECK(kept > 0);
    CHECK(zi2[mid] == depth_int(10.0));   // row 0 writes the depth too
}

TEST("Scene: a preset depth buffer hides models (map of navigation, lines and points in front of the models)") {
    using namespace sfa::formats;
    using namespace sfa::render;
    Lwo mesh;
    mesh.points = {{-5, -5, 10}, {5, -5, 10}, {5, 5, 10}, {-5, 5, 10}};
    mesh.polys.push_back(LwoPoly{{0, 1, 2, 3}, 0});
    Camera cam;
    cam.width = 64; cam.height = 48;
    SceneModel m;
    m.mesh = &mesh;
    m.poly_color = {{200, 100, 50}};
    Rgba img;
    img.width = 64; img.height = 48; img.data.assign(64 * 48 * 4, 0);
    std::vector<float> depth(64 * 48, std::numeric_limits<float>::max());
    depth[24 * 64 + 32] = 5.f;     // in front of it (z 5 < 10): hidden
    depth[24 * 64 + 33] = 20.f;    // behind it: model drawn
    render_scene(img, cam, {m}, nullptr, nullptr, {}, &depth);
    CHECK(img.data[(24 * 64 + 32) * 4] == 0);
    CHECK(img.data[(24 * 64 + 33) * 4] != 0);
    CHECK(depth[24 * 64 + 32] == 5.f);   // stays
    CHECK(depth[24 * 64 + 33] < 20.f);   // overwritten by the model
    std::vector<float> empty;      // empty buffer: as before, output only
    img.data.assign(64 * 48 * 4, 0);
    render_scene(img, cam, {m}, nullptr, nullptr, {}, &empty);
    CHECK(img.data[(24 * 64 + 32) * 4] != 0);
    CHECK(empty.size() == size_t(64 * 48));
}
