#pragma once
// weaponfx: weapons for a space game, picture and sound from one source. Everything is computed (shader and synthesiser), there are no picture or
// sound files. Independent: C++20, OpenGL 3.3 Core through a loader passed in; knows neither the game nor SDL.
//
// The module only draws and sounds. Flight, hit and damage are computed by the game, which reports per frame what is to be seen:
//   renderer.begin(time);  renderer.beam(…); renderer.bolt(…); renderer.torpedo(…); renderer.explosion(…);  renderer.draw(view);
// all points in the camera frame: x right, y up, −z forward. Measures in game units (the defaults fit ships of about 300 length).
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace weaponfx {

using Vec3 = std::array<float, 3>;
using Mat4 = std::array<float, 16>;                 // column wise as in OpenGL

enum class Look { Beam, Pulse, Bolt, Star, Photon, Plasma, Flare, Pod, Storm, Arc, Rings };   // standing beam, flying pulses, film bolts, star
// with a tail, film torpedo, cloud of embers; Klingon torpedoes: long rays, glowing body, flashes with a tail of fire; plus two standing beams: wreathed by lightning, thread with wandering rings

struct Weapon {
    std::string name;
    Look look = Look::Beam;
    float half = 14;                                // half width
    float half_start = 0, grow_seconds = 0;         // grows in flight from half_start to half (0 = not at all)
    float hold = 0, fade = 0;                       // Beam: stays after the hit, fades out (seconds)
    float trail = 0;                                // Star: largest length of the tail
    float spin = 0;                                 // Flare, Pod: spatial rotation of the rays around the core, degrees per second
    std::string sound;                              // sound from sfxsynth, empty = none
    std::array<Vec3, 3> red{{{1, 0.02f, 0.01f}, {1, 0.05f, 0.02f}, {1, 0.33f, 0.10f}}};   // Beam, Photon: coat, hull, core for red weapons
    bool own_colors = false;                        // red always applies, whatever colour the game reports
};
// weapons, at first the shipped weapons.wfx: phaser, disruptor, disruptor-film, photon, photon-film, plasma, photon-st1,
// photon-st3, photon-st6, phaser-gorn, photon-gorn, phaser-venturi, photon-venturi
const std::vector<Weapon>& weapons();
const Weapon* find(std::string_view name);          // nullptr for an unknown name
std::vector<int16_t> sound(const Weapon& weapon, int rate);   // mono, 16 bits; empty without a sound

// reads weapons.wfx, sounds.sfx and effects.frag from a folder as far as present: weapons and sounds of the same name are replaced, new ones are added.
// errors (file, line, reason) are in err, the affected file then does not count. Old pointers from find are invalid afterwards; for a new
// shader call Renderer::reload afterwards.
bool load_dir(const std::string& dir, std::string& err);

Vec3 light_color(float r, float g, float b);        // screen colour 0–1 → light colour for the renderer
bool is_red(const Vec3& light);                     // red gets its own tones for beam and film torpedo (Weapon::red)
float seed_of(uint64_t id);                         // random value 0–1 for a shot number
bool is_beam(const Weapon& weapon);                 // standing beam (Beam, Arc, Rings), drawn with Renderer::beam
float beam_strength(const Weapon& weapon, double since_hit);   // strength of a standing beam, 0 = over

struct Fog { bool on = false; Vec3 color{}; float max = 0, far = 4000; };
struct View {
    Mat4 face{}, proj{};                            // rotation of the camera frame into this pass (otherwise identity), projection
    float pixel = 0.001f;                           // tangent of a pixel: distant weapons do not get thinner than a few points
    float log_depth = 0;                            // 2 / log2(far plane + 1) with logarithmic depth, 0 = ordinary depth
    Fog fog;
};

class Renderer {
public:
    using Loader = void* (*)(const char* name);     // z. B. SDL_GL_GetProcAddress, glfwGetProcAddress
    // needs an active context (OpenGL 3.3 Core). On error false and a message in err. The context cleans up on closing.
    bool init(Loader loader, std::string& err);
    bool reload(std::string& err);                  // recompile the shader (after load_dir); on error the old one stays

    void begin(double seconds);                     // new frame; seconds = running time for the flickering
    struct Beam { float strength = 1, age = 1, seed = 0; bool hit = false, muzzle = true; };   // age in seconds since the shot
    void beam(const Weapon& weapon, const Vec3& from, const Vec3& to, const Vec3& light, const Beam& state);
    void bolt(const Weapon& weapon, const Vec3& tail, const Vec3& head, const Vec3& light, float age, float seed, bool hit = false);   // Pulse, Bolt
    void muzzle_flash(const Vec3& pos, const Vec3& light, float age, float seed);   // white flash, 0.12 s
    void torpedo(const Weapon& weapon, const Vec3& pos, const Vec3& velocity, const Vec3& light, float age, float seed);
    void explosion(const Vec3& pos, float radius, float progress, float seed, bool small = false);   // progress 0–1; small = hit on the hull
    // draws everything reported, also several times per frame (cube view). Sets blending GL_ONE, GL_ONE_MINUS_SRC_ALPHA; depth test on, depth write off
    // are the caller's business. Colours are linear and may be above 1 (nicest into an HDR target with bloom).
    void draw(const View& view);

private:
    enum Kind { kBeam, kBolt, kGlow, kStar, kPlasma, kTrail, kBlast, kSpark, kPhoton, kPulse, kFlare, kPod, kStorm, kArc, kRings };
    struct Quad { Kind kind; Vec3 a, b; float half = 1, age = 0 /* flare, pod: angle of rotation */, seed = 0, strength = 1; Vec3 color{}, shell{}, core{}, dir{}; };   // band a → b or picture around a
    std::vector<Quad> quads_;
    bool sorted_ = false;
    float time_ = 0;
    unsigned prog_ = 0, vao_ = 0, vbo_ = 0;
};

} // namespace weaponfx
