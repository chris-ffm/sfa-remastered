#include "game/starfield.hpp"
#include "game/warp_plan.hpp"

#include <cmath>
#include <cstdlib>

namespace sfa::game {

namespace {
constexpr float kAngleStep = 1.9175345369149e-4f;   // 0x5a8094 (0x3949116d) = 2π/32767

// 0x57b430 / 0x57b470 / 0x57b4a0: rotation about X / Y / Z, every component stored as float
void rot_x(std::array<float, 3>& v, float a) {
    const double s = std::sin(double(a)), c = std::cos(double(a));
    const float y = float(c * v[1] + s * v[2]), z = float(c * v[2] - s * v[1]);
    v[1] = y; v[2] = z;
}
void rot_y(std::array<float, 3>& v, float a) {
    const double s = std::sin(double(a)), c = std::cos(double(a));
    const float x = float(c * v[0] - s * v[2]), z = float(c * v[2] + s * v[0]);
    v[0] = x; v[2] = z;
}
void rot_z(std::array<float, 3>& v, float a) {
    const double s = std::sin(double(a)), c = std::cos(double(a));
    const float x = float(c * v[0] + s * v[1]), y = float(c * v[1] - s * v[0]);
    v[0] = x; v[1] = y;
}

// rand → 0 … 0x10000 (64 bit division by 0x7fff0000 in 0x5375f0/0x537d10)
int rand_level(const RandFn& rand) { return int((int64_t(rand()) << 32) / 0x7fff0000); }

// 0x537c20: new galaxy too close to an existing one (less than 20 units per axis)
bool near_galaxy(const Starfield& f, const std::vector<int>& galaxies, const std::array<float, 3>& p) {
    for (int j : galaxies) {
        const auto& q = f.stars[size_t(j)].pos;
        if (std::fabs(p[0] - q[0]) < 20.0f && std::fabs(p[1] - q[1]) < 20.0f && std::fabs(p[2] - q[2]) < 20.0f) return true;
    }
    return false;
}

void release_galaxy(Star& s, const RandFn& rand) {
    rand();             // 0x469d90 calls the callback 0x537bb0 of the object, which draws 0x454090 once
    s.galaxy.clear();
    s.type = kStarFixed;
}
}

std::array<float, 3> star_direction(const RandFn& rand) {
    std::array<float, 3> v{1.0f, 0.0f, 0.0f};
    for (char axis : {'X', 'Y', 'Z', 'X', 'Z', 'Y', 'Y', 'X', 'Z', 'Y', 'Z', 'X'}) {
        const float a = float(rand()) * kAngleStep;
        if (axis == 'X') rot_x(v, a);
        else if (axis == 'Y') rot_y(v, a);
        else rot_z(v, a);
    }
    for (float& c : v) c *= 16.0f;
    return v;
}

void starfield_generate(Starfield& f, const std::vector<std::string>& backgrounds, const RandFn& rand, const ShadeFn& white_shade) {
    std::vector<int> galaxies;   // at most three (local_68[3])
    for (int i = 0; i < kStarCount; ++i) {
        Star& s = f.stars[size_t(i)];
        if (s.type == kStarGalaxy) release_galaxy(s, rand);
        s.pos = star_direction(rand);
        int k = rand() % 5;
        if (k == 0) {
            k = 1;
            if (galaxies.size() < 3) {
                // 0x537b00: name of a background object; the same name twice → case 1
                std::string name = backgrounds[size_t(rand() % int(backgrounds.size()))];
                bool dup = false;
                for (int j : galaxies) dup = dup || f.stars[size_t(j)].galaxy == name;
                if (!dup) {
                    while (near_galaxy(f, galaxies, s.pos)) s.pos = star_direction(rand);
                    for (float& c : s.pos) c *= 1.5f;   // 0x57b210(1,5)
                    s.type = kStarGalaxy;
                    // 0x5377d7–0x53780c: model turned from the unit position towards the origin, axis z towards the camera (0x57b4f0 with (0, 2) and (1, 2))
                    const Vec3 at{double(s.pos[0]), double(s.pos[1]), double(s.pos[2])};
                    s.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
                    turn_axis_toward(s.rot, at, {0, 0, 0}, 0, 2);
                    turn_axis_toward(s.rot, at, {0, 0, 0}, 1, 2);
                    s.param = 0;
                    s.value = 0;
                    s.galaxy = std::move(name);
                    galaxies.push_back(i);
                    continue;
                }
            }
        }
        if (k == 1) {
            s.param = rand_level(rand) / 2;
            s.value = uint32_t(rand() & 0xff);
            s.type = kStarTwinkle;
        } else if (k == 2 || k == 3) {
            s.value = uint32_t(white_shade(rand_level(rand) >> 9));   // only the lowest byte is written
            s.type = kStarFixed;
        } else {
            s.value = rand() % 2 == 0 ? 0x7ed6u : 0x5adfu;   // RGB555 (31, 22, 22) reddish / (22, 22, 31) bluish
            s.type = kStarCross;
        }
    }
    for (DustParticle& d : f.dust) d.state = 1;   // 0x53790e: every dust entry is created anew
}

void starfield_init(Starfield& f, const std::vector<std::string>& backgrounds, const RandFn& rand, const ShadeFn& white_shade) {
    // (rand − 16383) · 7.629627e−6 (0x5a80ac) · 65536, truncated (0x596b58)
    for (int& t : f.twinkle) t = int((double(rand()) - 16383.0) * double(7.629627361893654e-06f) * 65536.0);
    f.cross_levels = {0x2666, 0x4ccc, 0x9999, 0x4ccc, 0x2666};
    f.dust_count = kDustCount;
    starfield_generate(f, backgrounds, rand, white_shade);
}

void dust_spawn(DustParticle& d, int mode, const std::array<double, 9>& rot, const std::array<double, 3>& cam_pos, float scale,
                const DustView& view, const RandFn& rand) {
    float x = float((rand() & 0x7fff) - 0x4000);
    float y = float((rand() & 0x3fff) - 0x2000);
    float z = 16384.0f;
    if (mode == 2) z = view.near + 1.0f;
    else if (mode != 1) {
        if (mode == 3 && x < 0) x = -x;
        else if (mode == 4 && x > 0) x = -x;
        else if (mode == 5 && y > 0) y = -y;
        else if (mode == 6 && y < 0) y = -y;
        // depth such that the point lies in the cone: rand % |x| · tan, after the larger axis (comparison y < x with sign)
        const int n = std::abs(int(y < x ? x : y));
        if (n > 0) z = float(double(rand() % n) * double(y < x ? view.slope_x : view.slope_y));
        if (z != 16384.0f && z < view.near) z = view.near;
    }
    if (d.state != 1 && d.state != 2) return;
    const double v[3] = {double(x), double(y), double(z)};
    for (size_t k = 0; k < 3; ++k) {
        const float w = float(rot[k * 3] * v[0] + rot[k * 3 + 1] * v[1] + rot[k * 3 + 2] * v[2]);   // 0x57aed0
        d.pos[k] = w + float(cam_pos[k]) * scale;                                                    // 0x531fc0, 0x57ae70
    }
    d.state = 2;
}

void starfield_release(Starfield& f, const RandFn& rand, const ShadeFn& white_shade) {
    for (Star& s : f.stars) {
        if (s.type != kStarGalaxy) continue;
        release_galaxy(s, rand);
        s.value = uint32_t(white_shade(rand_level(rand) >> 9));
    }
}

} // namespace sfa::game
