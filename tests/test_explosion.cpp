#include "formats/image.hpp"
#include "game/explosion.hpp"
#include "render/scene.hpp"
#include "test.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace sfa;

TEST("Explosion table 0x411790: kinds, comment, colour and frame count up to the first gap") {
    const std::string cfg = "fire1:opaque:a\r\nfire1:opaque: b\r\n#fire2:opaque:x\r\nfire2:opaque:c\r\nphaser:transparent:0,0,31:d\r\n";
    const auto t = game::parse_explosions(cfg, [](const std::string& n, int i) { return n == "a" ? i <= 3 || i == 5 : n != "x" && i <= 2; });
    CHECK(t[0].size() == 2 && t[1].size() == 1 && t[2].size() == 1);
    if (t[0].size() != 2 || t[1].size() != 1 || t[2].size() != 1) return;
    CHECK(t[0][0].name == "a" && t[0][0].frames == 3 && !t[0][0].tinted);
    CHECK(t[0][1].name == "b" && t[0][1].frames == 2);
    CHECK(t[1][0].name == "c");
    CHECK(t[2][0].name == "d" && t[2][0].tinted && t[2][0].color == (std::array<int, 3>{0, 0, 31}));
}

TEST("Explosion table from explos.cfg: frame counts as in the original (gdb 22/13/28/24/10; only with game data)") {
    const std::string dir = "gamefiles/cd1-data/GFX/EXPLOS/";
    if (!std::filesystem::exists(dir + "EXPLOS.CFG")) SKIP("no game data");
    std::ifstream in(dir + "EXPLOS.CFG", std::ios::binary);
    const std::string cfg{std::istreambuf_iterator<char>(in), {}};
    const auto t = game::parse_explosions(cfg, [&](std::string n, int i) {
        for (char& c : n) c = char(std::toupper(c));
        return std::filesystem::exists(dir + n + (i < 10 ? "0" : "") + std::to_string(i) + ".PCX");
    });
    CHECK(t[0].size() == 2 && t[1].size() == 2 && t[2].size() == 1);
    if (t[0].size() != 2 || t[1].size() != 2 || t[2].size() != 1) return;
    CHECK(t[0][0].frames == 22 && t[0][1].frames == 13 && t[1][0].frames == 28 && t[1][1].frames == 24 && t[2][0].frames == 10);
}

TEST("Explosion frame 0x57ede0: first step at once, then 20 per second, skips frames and ends after the last") {
    game::ExplosionAnim a;
    CHECK(!game::explosion_step(a, 10, 1000) && a.frame == 1 && a.last_ms == 1000);
    CHECK(!game::explosion_step(a, 10, 1049) && a.frame == 1 && a.last_ms == 1000);   // 0 steps: time stays
    CHECK(!game::explosion_step(a, 10, 1070) && a.frame == 2 && a.last_ms == 1070);   // gdb: 63–70 ms = one frame
    CHECK(!game::explosion_step(a, 10, 1201) && a.frame == 4);                        // gdb: 131 ms = two frames
    CHECK(!game::explosion_step(a, 10, 1451) && a.frame == 9);
    CHECK(game::explosion_step(a, 10, 1501));
}

TEST("Explosion quad 0x57eec0: rectangles of the original (gdb at 0x578ab0)") {
    render::Camera cam;
    cam.width = 640; cam.height = 480; cam.fov_deg = 60;
    // measure 64 · 0.5 · 0.6673 at z = 128 / (1 − 0.7168375): 26 × 27, the height is rounded up
    render::SceneSprite s;
    const double z = 128.0 / 0.2831624746322632;
    s.width = s.height = 64 * 0.5f * 0.6673f;
    s.pos = {(304.5 - 320) * z / 554.256226, (240 - 261.5) * z / 554.256226, z};
    render::SpriteRect r;
    double depth = 0;
    CHECK(render::sprite_rect(cam, s, r, depth));
    CHECK(r.left == 291 && r.top == 248 && r.width == 26 && r.height == 27);
    CHECK(std::fabs(1 - 128 / depth - 0.7168375253677368) < 1e-6);
    // phaser, size 20: 320 units, 48 × 49
    const double zp = 128.0 / 0.03489315;
    s.width = s.height = 32 * 0.5f * 20;
    s.pos = {(319.5 - 320) * zp / 554.256226, (240 - 240.5) * zp / 554.256226, zp};
    CHECK(render::sprite_rect(cam, s, r, depth));
    CHECK(r.width == 48 && r.height == 49 && r.left == 295 && r.top == 216);
    s.width = s.height = 32 * 0.5f * 0.25f;   // size 0.25 at this distance: width 0, nothing drawn
    CHECK(!render::sprite_rect(cam, s, r, depth));
    s.width = s.height = 320;
    s.pos[2] = -zp;                            // behind the camera
    CHECK(!render::sprite_rect(cam, s, r, depth));
}

TEST("Explosion texture: phaser gradient ARGB4444 (gdb palette 0x580660), opaque ARGB1555 with alpha 0 for index 0") {
    formats::Indexed img;
    img.width = 18; img.height = 1;
    for (int i = 0; i < 18; ++i) img.pixels.push_back(uint8_t(i));
    const auto t = render::sprite_texture_tinted(img, {0x13, 0x10, 0xff});   // hi colour truncates to 0x10, 0x10, 0xf8
    static constexpr uint32_t pal[18] = {0x00f81010, 0x1ff81010, 0x3ff81010, 0x5ff81010, 0x7ff81010, 0x9ff81010, 0xbff81010, 0xdff81010, 0xfff81010,
                                         0xfff83131, 0xfff95353, 0xfffa7676, 0xfffb9797, 0xfffcbaba, 0xfffddcdc, 0xffffffff, 0xffffffff, 0xffffffff};
    CHECK(t.texels.size() == 18);
    if (t.texels.size() != 18) return;
    for (size_t i = 0; i < 18; ++i)
        for (size_t c = 0; c < 4; ++c) CHECK(std::fabs(t.texels[i][c] - float((pal[i] >> (8 * c) & 255) / 17) / 15.f) < 1e-6f);
    formats::Palette p{};
    p[0] = {80, 0, 0}; p[5] = {255, 8, 7};
    std::array<uint8_t, 256> remap{};
    remap[1] = 5;
    const auto o = render::sprite_texture_opaque(img, remap, p);
    CHECK(o.texels[0][3] == 0.f && std::fabs(o.texels[0][0] - 10 / 31.f) < 1e-6f);   // the colour is preserved
    CHECK(o.texels[1][3] == 1.f && o.texels[1][0] == 1.f && std::fabs(o.texels[1][1] - 1 / 31.f) < 1e-6f && o.texels[1][2] == 0.f);
}

TEST("Sprite in the scene: depth test LESSEQUAL against models, alpha 0 leaves the picture, tiles 0x579200") {
    render::Camera cam;
    cam.width = 640; cam.height = 480; cam.fov_deg = 60;
    formats::Lwo wall;   // triangle across in front of the camera at z = 1000
    wall.points = {{-2000, -2000, 0}, {0, 3000, 0}, {2000, -2000, 0}};
    formats::LwoPoly poly;
    poly.verts = {0, 1, 2};
    wall.polys.push_back(poly);
    render::SceneModel m;
    m.mesh = &wall;
    m.pos = {0, 0, 1000};
    m.poly_color = {{10, 10, 10}};
    render::SpriteTexture tex{2, 1, {{1, 0, 0, 1}, {0, 1, 0, 0}}};   // left opaque red, right transparent
    auto draw = [&](double z, render::TileUpdate* tiles = nullptr) {
        formats::Rgba img;
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        render::render_scene(img, cam, {m}, nullptr, tiles, {{{0, 0, z}, 100, 100, &tex}});
        return img;
    };
    auto red = [](const formats::Rgba& img, int x) { return int(img.data[size_t(240 * 640 + x) * 4]); };
    CHECK(red(draw(900), 305) > 200);
    CHECK(red(draw(1100), 305) < 50);      // behind the wall
    const auto near = draw(900);
    CHECK(red(near, 335) < 50);            // transparent half (texel centre)
    {   // same depth: the later picture covers the earlier one (LESSEQUAL), a more distant one does not (z is written)
        const render::SpriteTexture blue{1, 1, {{0, 0, 1, 1}}};
        auto two = [&](double z2) {
            formats::Rgba img;
            img.width = 640; img.height = 480;
            img.data.assign(640 * 480 * 4, 0);
            render::render_scene(img, cam, {}, nullptr, nullptr, {{{0, 0, 900}, 100, 100, &tex}, {{0, 0, z2}, 100, 100, &blue}});
            return red(img, 305);
        };
        CHECK(two(900) < 50);
        CHECK(two(901) > 200);
    }
    render::TileUpdate tiles;
    tiles.reset(640, 480);
    draw(1100, &tiles);                    // noted even if the picture is hidden
    CHECK(tiles.scene[size_t(15 * tiles.cols + 20)] == 2);
}

TEST("Warp flash as a sprite (switch 0x2000, 0x580660): rectangle = picture measures around the projection, depth test against models") {
    render::Camera cam;
    cam.width = 640; cam.height = 480; cam.fov_deg = 60;
    render::SceneSprite s;
    s.width = 64; s.height = 128; s.screen_size = true;
    s.pos = {0, 0, 50000};   // far: projected the rectangle would be 0 wide
    render::SpriteRect r;
    double depth = 0;
    CHECK(render::sprite_rect(cam, s, r, depth));
    CHECK(r.left == 288 && r.top == 176 && r.width == 64 && r.height == 128 && depth == 50000);
    s.screen_size = false;   // cross check: without switch world measure → width 0, nothing
    CHECK(!render::sprite_rect(cam, s, r, depth));
    formats::Lwo wall;
    wall.points = {{-2000, -2000, 0}, {0, 3000, 0}, {2000, -2000, 0}};
    formats::LwoPoly poly;
    poly.verts = {0, 1, 2};
    wall.polys.push_back(poly);
    render::SceneModel m;
    m.mesh = &wall;
    m.pos = {0, 0, 1000};
    m.poly_color = {{10, 10, 10}};
    const render::SpriteTexture blue{1, 1, {{0, 0, 1, 1}}};
    auto blue_at_centre = [&](double z) {
        formats::Rgba img;
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        render::render_scene(img, cam, {m}, nullptr, nullptr, {{{0, 0, z}, 64, 128, &blue, true}});
        return int(img.data[size_t(240 * 640 + 320) * 4 + 2]);
    };
    CHECK(blue_at_centre(900) > 200);    // in front of the wall
    CHECK(blue_at_centre(1100) < 50);    // hidden behind it
}

TEST("Lens flares 0x537ee0: positions of the four flares as in the original (gdb outside view), near limit, depth brought forward") {
    // gdb 2026-11-30, mission 1 at red, F2: list point, chain root (+0x68, +0xbc) and world positions at 0x537ff3
    const render::Vec3 p{-28.848934173583984, 9.616987228393555, 420.5562438964844};
    const double rot[9] = {0.7071067690849304, 0.2357022613286972, 0.6666666865348816, 5.72835974518895e-18, 0.9428090453147888,
                           -0.3333333432674408, -0.7071067690849304, 0.2357022613286972, 0.6666666865348816};
    const double pos[3] = {49737.76171875, 131.11842346191406, -262.2368469238281};
    const double want[4][3] = {{50018.34375, -9.173858642578125, -6.132293701171875}, {50015.13671875, -7.56842041015625, 2.080841064453125},
                               {50007.56640625, -3.7842254638671875, 21.4404296875}, {50005.734375, -2.8668365478515625, 26.1336669921875}};
    const auto q = render::lens_flare_points(p);
    for (size_t i = 0; i < 4; ++i)
        for (size_t k = 0; k < 3; ++k)
            CHECK(std::fabs(rot[k * 3] * q[i][0] + rot[k * 3 + 1] * q[i][1] + rot[k * 3 + 2] * q[i][2] + pos[k] - want[i][k]) < 0.01);
    // cross check near limit: z − 10 below 2 · 2 → d = 4, v_z = 2 · (4 − 5)
    const auto n = render::lens_flare_points({10, -4, 5});
    CHECK(std::fabs(n[3][0] - 5) < 1e-9 && std::fabs(n[3][1] + 2) < 1e-9 && std::fabs(n[3][2] - 4.5) < 1e-9);
    CHECK(std::fabs(n[0][2] - (5 - 2 * 0.800000011920929)) < 1e-9);

    // depth brought forward by depth_bias: a picture 2 units behind the wall only appears from a bias of 2 (LESSEQUAL)
    render::Camera cam;
    cam.width = 640; cam.height = 480; cam.fov_deg = 60;
    formats::Lwo wall;
    wall.points = {{-2000, -2000, 0}, {0, 3000, 0}, {2000, -2000, 0}};
    formats::LwoPoly poly;
    poly.verts = {0, 1, 2};
    wall.polys.push_back(poly);
    render::SceneModel m;
    m.mesh = &wall;
    m.pos = {0, 0, 1000};
    m.poly_color = {{10, 10, 10}};
    const render::SpriteTexture tex{1, 1, {{1, 0, 0, 1}}};
    auto red = [&](float bias) {
        formats::Rgba img;
        img.width = 640; img.height = 480;
        img.data.assign(640 * 480 * 4, 0);
        render::render_scene(img, cam, {m}, nullptr, nullptr, {{{0, 0, 1002}, 100, 100, &tex, false, bias}});
        return int(img.data[size_t(240 * 640 + 320) * 4]);
    };
    CHECK(red(3) > 200 && red(2) > 200);
    CHECK(red(1) < 50 && red(0) < 50);
}

TEST("Depth 0x582e90 through __ftol 0x596b58 (fistp qword, lower 32 bits): below 128 units wrap around instead of 0, negative as int32 → 0") {
    using sfa::render::depth_int;
    CHECK(depth_int(200.0) == 773070520u);    // (1/128 − 1/200) · 4194176 · 65536, without wrap around
    CHECK(depth_int(1000.0) == 1872548593u);
    CHECK(depth_int(28.0) == 920584193u);     // −7669350399 → lower 32 bits 920584193 (camera of the navigation map)
    CHECK(depth_int(20.0) == 1288844084u);    // closer but larger: the original hides there seemingly at random
    CHECK(depth_int(14.0) == 0u);             // −17486118912 → lower 32 bits negative as int32 → 0
}

TEST("Software line 0x594e20/0x594490: start value to the pixel centre, step through 2^32/length, below one pixel no step") {
    int32_t v = 0, st = 0;
    render::edge_interp(0xA4000, 0x144000, 10, 0, 0x14000, v, st);   // 10.25 → 20.25: inv 6553, step 8191, offset 0x4000
    CHECK(st == 8191 && v == 2047);
    render::edge_interp(0x140000, 0xA0000, 20, 0, 0xA000, v, st);    // backwards: inv −6553, step (−268410880 >> 16) = −4096
    CHECK(st == -4096 && v == -2048);
    render::edge_interp(0x50000, 0x58000, 5, 100, 300, v, st);       // half pixel: start offset only (0x8000 << 16) / 0x8000
    CHECK(st == 0 && v == 300);
    render::edge_interp(0x50000, 0x50080, 5, 100, 300, v, st);       // below 0x100: value of the start
    CHECK(st == 0 && v == 100);
}
