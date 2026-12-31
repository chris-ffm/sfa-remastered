// Workbench and integration example for weaponfx: keys 1–9 fire the weapons at a target, with sound. L switches continuous fire, ESC quits.
// Reads weapons.wfx, sounds.sfx and effects.frag from the source folder (or --dir FOLDER) and reloads them after every save, without compiling.
// weaponfx-demo [--dir FOLDER] --shot PICTURE.bmp [weapon] [seconds] draws a picture unattended and quits.
#include "weaponfx.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using weaponfx::Vec3;

namespace {

struct Shot { std::string weapon; double born; uint64_t id; };
constexpr Vec3 kGun{-130, -70, -330}, kTarget{190, 90, -1000};
constexpr double kBeamSpeed = 8000, kTorpedoSpeed = 450, kBlast = 1.2;   // flight and hit are the business of the game, here the simplest version

Vec3 along(double distance) {
    const Vec3 d{kTarget[0] - kGun[0], kTarget[1] - kGun[1], kTarget[2] - kGun[2]};
    const double len = std::hypot(double(d[0]), double(d[1]), double(d[2])), k = std::clamp(distance / len, 0.0, 1.0);
    return {kGun[0] + d[0] * float(k), kGun[1] + d[1] * float(k), kGun[2] + d[2] * float(k)};
}

// reports a shot to the renderer; false once it is over
bool show(weaponfx::Renderer& r, const Shot& s, double now) {
    const auto* found = weaponfx::find(s.weapon);
    if (!found) return false;
    const auto& w = *found;
    const bool bolt = w.look == weaponfx::Look::Bolt || w.look == weaponfx::Look::Pulse, beam = weaponfx::is_beam(w);
    const double age = now - s.born, len = std::hypot(double(kTarget[0] - kGun[0]), double(kTarget[1] - kGun[1]), double(kTarget[2] - kGun[2]));
    const double speed = beam || bolt ? kBeamSpeed : kTorpedoSpeed, since = age - (len + (bolt ? 400 : 0)) / speed;
    const float seed = weaponfx::seed_of(s.id);
    const Vec3 light = bolt || w.name == "photon" ? weaponfx::light_color(0, 1, 0) : weaponfx::light_color(1, 0, 0);
    if (beam) r.beam(w, kGun, along(age * speed), light, {.strength = weaponfx::beam_strength(w, since), .age = float(age), .seed = seed, .hit = since >= 0});
    else if (bolt) {
        if (w.look == weaponfx::Look::Bolt) r.muzzle_flash(kGun, light, float(age), seed);
        if (since < 0) r.bolt(w, along(age * speed - 400), along(age * speed), light, float(age), seed);
    } else if (since < 0) {
        const Vec3 a = along(0), b = along(speed);
        r.torpedo(w, along(age * speed), {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, light, float(age), seed);
    }
    if (since >= 0 && since < kBlast) r.explosion(kTarget, beam || bolt ? 60.f : 160.f, float(since / kBlast), seed, beam || bolt);
    return since < kBlast;
}

// latest change of the three files
std::filesystem::file_time_type changed(const std::string& dir) {
    auto t = std::filesystem::file_time_type::min();   // {} would lie in the year 2174
    for (const char* f : {"weapons.wfx", "sounds.sfx", "sfxsynth/sounds.sfx", "effects.frag"}) {
        std::error_code ec;
        if (const auto m = std::filesystem::last_write_time(std::filesystem::path(dir) / f, ec); !ec) t = std::max(t, m);
    }
    return t;
}

int fail(const std::string& what) { std::cerr << what << '\n'; return 1; }

} // namespace

int main(int argc, char** argv) {
    std::string dir = WEAPONFX_DIR;
    if (argc > 2 && std::string(argv[1]) == "--dir") { dir = argv[2]; argc -= 2; argv += 2; }
    const std::string shot = argc > 2 && std::string(argv[1]) == "--shot" ? argv[2] : "";
    if (!SDL_Init(SDL_INIT_VIDEO | (shot.empty() ? SDL_INIT_AUDIO : 0u))) return fail(SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, 1);
    int w = 1280, h = 720;
    SDL_Window* window = SDL_CreateWindow("weaponfx", w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    SDL_GLContext context = window ? SDL_GL_CreateContext(window) : nullptr;
    if (!context) return fail(SDL_GetError());
    SDL_GL_SetSwapInterval(1);

    const auto clear = reinterpret_cast<decltype(&glClear)>(SDL_GL_GetProcAddress("glClear"));
    const auto clear_color = reinterpret_cast<decltype(&glClearColor)>(SDL_GL_GetProcAddress("glClearColor"));
    const auto enable = reinterpret_cast<decltype(&glEnable)>(SDL_GL_GetProcAddress("glEnable"));
    const auto viewport = reinterpret_cast<decltype(&glViewport)>(SDL_GL_GetProcAddress("glViewport"));
    const auto read_pixels = reinterpret_cast<decltype(&glReadPixels)>(SDL_GL_GetProcAddress("glReadPixels"));

    enable(GL_FRAMEBUFFER_SRGB);   // the renderer delivers linear light

    weaponfx::Renderer renderer;
    std::string err;
    auto stamp = changed(dir);
    auto load = [&] {   // in the source folder the sounds lie with the synthesiser
        std::string sounds;
        const bool ok = weaponfx::load_dir(dir, err) & weaponfx::load_dir(dir + "/sfxsynth", sounds);
        if (!sounds.empty()) err += (err.empty() ? "" : "; ") + sounds;
        return ok;
    };
    if (!load()) std::cerr << err << '\n';
    if (!renderer.init([](const char* n) { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(n)); }, err)) return fail(err);
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, 44100};
    SDL_AudioStream* audio = shot.empty() ? SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr) : nullptr;
    if (audio) SDL_ResumeAudioStreamDevice(audio);

    std::vector<Shot> shots;
    uint64_t id = 0;
    double now = 0;
    if (!shot.empty()) {
        const std::string name = argc > 3 ? argv[3] : "phaser";
        if (!weaponfx::find(name)) return fail("unknown weapon");
        shots.push_back({name, 0, ++id});
        now = argc > 4 ? std::atof(argv[4]) : 0.4;
    }
    std::string last;   // last fired, for continuous fire and after reloading
    bool repeat = false;
    double next = 0, check = 0;
    auto fire = [&](const std::string& name) {
        const auto* weapon = weaponfx::find(name);
        if (!weapon) return;
        last = name;
        next = now + 2.5;
        shots.push_back({name, now, ++id});
        const auto pcm = weaponfx::sound(*weapon, spec.freq);
        if (audio) { SDL_ClearAudioStream(audio); SDL_PutAudioStreamData(audio, pcm.data(), int(pcm.size() * 2)); }
    };
    for (bool run = true; run;) {
        for (SDL_Event e; SDL_PollEvent(&e);) {
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)) run = false;
            if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) continue;
            if (e.key.key == SDLK_L) repeat = !repeat;
            if (e.key.key >= SDLK_1 && e.key.key <= SDLK_9 && e.key.key - SDLK_1 < weaponfx::weapons().size()) fire(weaponfx::weapons()[e.key.key - SDLK_1].name);
        }
        if (shot.empty()) {
            now = double(SDL_GetTicks()) / 1000;
            if (now >= check) {
                check = now + 0.3;
                if (const auto t = changed(dir); t != stamp) {
                    stamp = t;
                    std::string shader;
                    const bool ok = load() & renderer.reload(shader);
                    std::cerr << (ok ? "reloaded" : err + shader) << '\n';
                    if (ok) fire(last);
                }
            }
            if (repeat && now >= next) fire(last);
        }
        SDL_GetWindowSizeInPixels(window, &w, &h);
        viewport(0, 0, w, h);
        clear_color(0.0005f, 0.0006f, 0.0015f, 1);
        clear(GL_COLOR_BUFFER_BIT);

        renderer.begin(now);
        std::erase_if(shots, [&](const Shot& s) { return !show(renderer, s, now); });
        const float t = 0.4f, near = 5, far = 20000;   // tangent of half the field of view
        weaponfx::View view;
        view.face = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        view.proj = {float(h) / (float(w) * t), 0, 0, 0, 0, 1 / t, 0, 0, 0, 0, -(far + near) / (far - near), -1, 0, 0, -2 * far * near / (far - near), 0};
        view.pixel = 2 * t / float(h);
        renderer.draw(view);

        if (!shot.empty()) {
            SDL_Surface* image = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
            if (!image) return fail(SDL_GetError());
            read_pixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, image->pixels);
            SDL_FlipSurface(image, SDL_FLIP_VERTICAL);
            if (!SDL_SaveBMP(image, shot.c_str())) return fail(SDL_GetError());
            run = false;
        }
        SDL_GL_SwapWindow(window);
    }
    SDL_Quit();
    return 0;
}
