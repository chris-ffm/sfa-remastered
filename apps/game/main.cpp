#include <fstream>
#include <atomic>
#include <future>
#include <iostream>
#include <sstream>
#include <algorithm>
// sfa-game: game with an SDL3 window. --debug opens the debug window (ship values, F4 pause, Shift+F4 single step). Without a screen: --headless <ms> <png> [--key <ms> <code>]... [--click <ms> <x> <y>]... writes a picture after <ms> virtual milliseconds.
// Without arguments (or with --launcher) the launcher opens first (apps/launcher); every other argument starts directly.
// --fullscreen starts in full screen (Shift+F10), --remaster with the remaster rendering (Shift+F9); --size WxH: window size.
#include "debug_window.hpp"
#include "frame_pace.hpp"
#include "mission_snapshot.hpp"
#include "screen.hpp"
#include "engine/crash.hpp"
#include "engine/debug_view.hpp"
#include "engine/engine.hpp"
#include "setup/game_data.hpp"
#ifdef SFA_LAUNCHER
#include "launcher.hpp"
#endif

#include <SDL3/SDL.h>
#ifdef _WIN32
#include <SDL3/SDL_main.h>   // WinMain
#endif

#ifdef __APPLE__
#include <pthread.h>
#include <pthread/qos.h>
#endif

#include <cstdio>
#include <filesystem>
#include <memory>
#include <deque>
#include <mutex>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

using namespace sfa;

// simple mixer: all voices (mono or stereo, 22050 Hz) are summed to stereo 16 bit in the callback.
namespace {
struct Voice { std::shared_ptr<const formats::Pcm> pcm; size_t pos = 0; float vol = 1.f; std::string channel; bool held = false; float gl = 1.f, gr = 1.f; bool loop = false; };   // loop: from the start (repeat count 0xffff, 0x5309b0)   // gl/gr: stereo position (Engine::SoundPlay::pan)   // channel: name part before ":" (Engine::take_sound_cuts)   // held: halted in the dialog loop (0x530c90)
std::mutex g_mix_mutex;
std::vector<Voice> g_voices;
std::deque<Voice> g_music;   // music sections one after another (gapless), the mixer plays the first
float g_music_gain = 1.f;     // music volume, takes effect at once (0x453eb0 → 0x530ac0)
bool g_music_held = false;    // music stream halted in the dialog loop (0x531230), resumed at the same position (0x531270)

void SDLCALL mix_callback(void*, SDL_AudioStream* stream, int additional, int) {
    const int frames = additional / 4;
    if (frames <= 0) return;
    std::vector<int16_t> out(size_t(frames) * 2, 0);
    {
        std::lock_guard<std::mutex> lock(g_mix_mutex);
        std::vector<int> acc(size_t(frames) * 2, 0);
        for (auto& v : g_voices) {
            if (v.held) continue;
            const int ch = std::max(1, v.pcm->channels);
            const size_t total = v.pcm->samples.size() / size_t(ch);
            for (int i = 0; i < frames && v.pos < total; ++i, ++v.pos) {
                const int l = v.pcm->samples[v.pos * size_t(ch)], r = ch > 1 ? v.pcm->samples[v.pos * size_t(ch) + 1] : l;
                acc[size_t(i) * 2] += int(float(l) * v.vol * v.gl);
                acc[size_t(i) * 2 + 1] += int(float(r) * v.vol * v.gr);
                if (v.loop && v.pos + 1 >= total) v.pos = size_t(-1);   // ++v.pos → 0
            }
        }
        for (int i = 0; i < frames && !g_music_held && !g_music.empty();) {   // music: append sections to each other
            Voice& v = g_music.front();
            const int ch = std::max(1, v.pcm->channels);
            const size_t total = v.pcm->samples.size() / size_t(ch);
            for (; i < frames && v.pos < total; ++i, ++v.pos) {
                const int l = v.pcm->samples[v.pos * size_t(ch)], r = ch > 1 ? v.pcm->samples[v.pos * size_t(ch) + 1] : l;
                acc[size_t(i) * 2] += int(float(l) * g_music_gain);
                acc[size_t(i) * 2 + 1] += int(float(r) * g_music_gain);
            }
            if (v.pos >= total) g_music.pop_front();
        }
        g_voices.erase(std::remove_if(g_voices.begin(), g_voices.end(), [](const Voice& v) { return v.pos >= v.pcm->samples.size() / size_t(std::max(1, v.pcm->channels)); }), g_voices.end());
        for (size_t i = 0; i < acc.size(); ++i) out[i] = int16_t(std::clamp(acc[i], -32768, 32767));
    }
    SDL_PutAudioStreamData(stream, out.data(), int(out.size() * 2));
}

#ifdef __APPLE__
std::filesystem::path macos_bundle_resources() {
    uint32_t sz = 0;
    _NSGetExecutablePath(nullptr, &sz);
    if (sz == 0) return {};
    std::string buf(sz, '\0');
    if (_NSGetExecutablePath(buf.data(), &sz) != 0) return {};
    std::error_code ec;
    const auto exe = std::filesystem::weakly_canonical(std::filesystem::path(buf.c_str()), ec);
    const auto macos_dir = exe.parent_path();
    const auto contents_dir = macos_dir.parent_path();
    if (macos_dir.filename() == "MacOS" && contents_dir.filename() == "Contents") return contents_dir / "Resources";
    return {};
}
#endif
}

int main(int argc, char** argv) {
    std::string root = "gamefiles/cd1-data", script = "main.int", system_override, saves = "saves";
    std::string logfile = engine::default_log_path(), keysfile = "keys.cfg";
    bool launcher = argc == 1, root_arg = false, saves_arg = false, keys_arg = false;
    bool headless = false, debug = false, control = false, fullscreen = false, remaster = false;
    int win_w = 640, win_h = 480;
    uint32_t until = 0;
    std::string png;
    struct K { uint32_t t; int code; };
    struct Hold { uint32_t t0, t1; int code; };
    std::vector<K> keys;
    std::vector<Hold> holds;
    struct Call { uint32_t t; std::string script, proc; };
    std::vector<Call> calls;
    struct Cmd { uint32_t t; std::string c; };
    std::vector<Cmd> cmds;
    struct Click { uint32_t t; int x, y; };
    std::vector<Click> clicks;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--root" && i + 1 < argc) { root = argv[++i]; root_arg = true; }
        else if (a == "--script" && i + 1 < argc) script = argv[++i];
        else if (a == "--log" && i + 1 < argc) logfile = argv[++i];
        else if (a == "--keys" && i + 1 < argc) { keysfile = argv[++i]; keys_arg = true; }
        else if (a == "--system" && i + 1 < argc) system_override = argv[++i];
        else if (a == "--saves" && i + 1 < argc) { saves = argv[++i]; saves_arg = true; }
        else if (a == "--launcher") launcher = true;
        else if (a == "--debug") debug = true;
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--remaster") remaster = true;
        else if (a == "--size" && i + 1 < argc) { if (std::sscanf(argv[++i], "%dx%d", &win_w, &win_h) != 2 || win_w < 320 || win_h < 240) { win_w = 640; win_h = 480; } }
        else if (a == "--control") { headless = true; control = true; }   // without a window, commands through stdin (analyser)
        else if (a == "--headless" && i + 2 < argc) { headless = true; until = uint32_t(std::atoi(argv[++i])); png = argv[++i]; }
        else if (a == "--hold" && i + 3 < argc) { uint32_t t0 = uint32_t(std::atoi(argv[++i])); uint32_t t1 = uint32_t(std::atoi(argv[++i])); holds.push_back({t0, t1, std::atoi(argv[++i])}); }
        else if (a == "--call" && i + 3 < argc) { uint32_t t = uint32_t(std::atoi(argv[++i])); std::string sc = argv[++i]; calls.push_back({t, sc, argv[++i]}); }
        else if (a == "--cmd" && i + 2 < argc) { uint32_t t = uint32_t(std::atoi(argv[++i])); cmds.push_back({t, argv[++i]}); }
        else if (a == "--key" && i + 2 < argc) { uint32_t t = uint32_t(std::atoi(argv[++i])); keys.push_back({t, std::atoi(argv[++i])}); }
        else if (a == "--click" && i + 3 < argc) { uint32_t t = uint32_t(std::atoi(argv[++i])); int x = std::atoi(argv[++i]); clicks.push_back({t, x, std::atoi(argv[++i])}); }
    }
    std::stable_sort(cmds.begin(), cmds.end(), [](const Cmd& a, const Cmd& b) { return a.t < b.t; });
    std::stable_sort(keys.begin(), keys.end(), [](const K& a, const K& b) { return a.t < b.t; });
    std::stable_sort(clicks.begin(), clicks.end(), [](const Click& a, const Click& b) { return a.t < b.t; });
    [[maybe_unused]] bool in_macos_bundle = false;
#ifdef __APPLE__
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path res = macos_bundle_resources();
        const fs::path support = std::filesystem::path(setup::user_dir());
        in_macos_bundle = !res.empty();
        // if the bundle lies in the repo (e.g. releases/macos/sfa.app), recognise the repo root folder through gamefiles/cd1-data
        fs::path repo_dir;
        if (!res.empty()) {
            fs::path dir = res.parent_path().parent_path().parent_path();
            for (int up = 0; up < 4 && !dir.empty(); ++up, dir = dir.parent_path()) {
                if (fs::is_directory(dir / "gamefiles/cd1-data", ec)) { repo_dir = dir; break; }
            }
        }
        // in the .app bundle (Finder start, working directory "/"): game data from Contents/Resources, Application Support or repo;
        // an existing repo saves/ is kept, otherwise writable under setup::user_dir()/saves.
        if (!root_arg && !fs::is_directory(root, ec)) {
            if (!res.empty() && fs::is_directory(res / "cd1-data", ec)) root = (res / "cd1-data").string();
            else if (!support.empty() && fs::is_directory(support / "cd1-data", ec)) root = (support / "cd1-data").string();
            else if (!repo_dir.empty()) root = (repo_dir / "gamefiles/cd1-data").string();
        }
        if (!saves_arg && in_macos_bundle && !fs::is_directory(saves, ec)) {
            if (!repo_dir.empty() && fs::is_directory(repo_dir / "saves", ec)) {
                saves = (repo_dir / "saves").string();
            } else if (!support.empty()) {
                saves = (support / "saves").string();
                fs::create_directories(saves, ec);
            }
        }
        if (!keys_arg && !fs::exists(keysfile, ec)) {
            if (!repo_dir.empty() && fs::exists(repo_dir / "keys.cfg", ec)) keysfile = (repo_dir / "keys.cfg").string();
            else if (!support.empty() && fs::exists(support / "keys.cfg", ec)) keysfile = (support / "keys.cfg").string();
            else if (!res.empty() && fs::exists(res / "keys.cfg", ec)) keysfile = (res / "keys.cfg").string();
        }
    }
#endif
    if (std::error_code ec; !headless && !root_arg && !std::filesystem::is_directory(root, ec) && !std::filesystem::is_directory("gamefiles", ec)) {   // not started in the repo: storage of the user
        const std::filesystem::path home = setup::user_dir();
        root = (home / "cd1-data").string();
        if (!saves_arg && !std::filesystem::is_directory(saves, ec)) saves = (home / "saves").string();
        if (!keys_arg && !std::filesystem::exists(keysfile, ec)) keysfile = (home / "keys.cfg").string();
        std::filesystem::create_directories(saves, ec);
    }
    // log file (headless only on request); the crash handler writes into the same file, otherwise only to stderr
    const bool use_log = !logfile.empty() && (!headless || std::getenv("SFA_LOGDATEI"));
    if (use_log && !engine::prepare_log_file(logfile, 8u << 20)) std::fprintf(stderr, "cannot create the log folder: %s\n", logfile.c_str());
    engine::install_crash_handler(use_log ? logfile : std::string());
    std::string cmdline;
    for (int i = 1; i < argc; ++i) cmdline += std::string(i > 1 ? " " : "") + argv[i];
    try {
#ifdef SFA_LAUNCHER
        if (launcher && !headless) {
            launcher::Choice choice;
#ifdef SFA_REMASTER
            constexpr bool has_remaster = true;
#else
            constexpr bool has_remaster = false;
#endif
            launcher::Setup setup{std::filesystem::path(root).parent_path().string(), saves, use_log ? logfile : std::string(), has_remaster, {}, {}};
#ifdef SFA_REMASTER
            const std::string model_dir = saves + "/models";
            setup.import_model = [model_dir](const std::string& path) { const auto r = remaster::Display::import_models(model_dir, path); return launcher::ModelImport{r.text, !r.complete}; };
            setup.model_count = [model_dir] { return remaster::Display::model_count(model_dir); };
#endif
            const auto result = launcher::run(setup, choice);
            if (result == launcher::Result::Quit) return 0;
            if (result == launcher::Result::Start) { remaster = choice.remaster; fullscreen = choice.fullscreen; win_w = choice.width; win_h = choice.height; debug = debug || choice.debug; if (choice.skip_intro && script == "main.int") script = "mainmenu.int"; }
            else std::fprintf(stderr, "launcher not available (OpenGL 3.3 missing): %s\n", SDL_GetError());
        }
#endif
        {
            std::error_code ec;
            if (!headless && !std::filesystem::is_directory(root, ec)) {
                std::string msg = "Game data (cd1-data) not found.\n\nSearched in: " + root;
                msg += "\n\nStart without arguments: the launcher takes the game data from the CD images.";
                std::fprintf(stderr, "%s\n", msg.c_str());
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SFA Remastered", msg.c_str(), nullptr);
                return 1;
            }
        }
        auto game = std::make_unique<engine::Engine>(root);
        auto& eng = *game;
        eng.set_save_dir(headless && !control ? std::string() : saves);   // the headless mode (screenshots) writes no saved games; --control uses --saves (analyser: settings of the original)
        if (use_log) { eng.set_log_file(logfile, "command: sfa-game " + cmdline); if (!headless) std::fprintf(stderr, "log: %s\n", logfile.c_str()); }
        if (!keysfile.empty()) {
            std::string error;
            if (std::ifstream(keysfile).good()) eng.log_line(eng.keys().load(keysfile, &error) ? "KeyBindings loaded: " + keysfile : "KeyBindings faulty (" + error + "), the default stays");
        }
        if (!system_override.empty()) eng.force_system(system_override);
        eng.start(script);
        // without a window: with --remaster the pictures come from a hidden window of size --size
        GameScreen offscreen;
        if (headless && remaster) {
            if (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
            std::string note;
            if (!SDL_Init(SDL_INIT_VIDEO) || !offscreen.open("sfa", win_w, win_h, true, note) || !offscreen.has_remaster()) { std::fprintf(stderr, "Remaster: %s %s\n", note.c_str(), SDL_GetError()); return 1; }
            offscreen.set_model_dir(saves + "/models");
            offscreen.set_remaster(true, eng);
        }
        auto picture = [&] { return remaster ? offscreen.screenshot(eng) : eng.frame(); };
        if (headless && !control) {
            size_t ki = 0, ci = 0, di = 0, li = 0, shown = 0;
            const bool live = std::getenv("SFA_LIVE") != nullptr;
            for (uint32_t t = 0; t <= until; t += 20) {
                while (ci < calls.size() && calls[ci].t <= t) { if (!eng.debug_call(calls[ci].script, calls[ci].proc)) std::printf("no such call: %s\n", calls[ci].proc.c_str()); ++ci; }
                while (di < cmds.size() && cmds[di].t <= t) eng.debug_cmd(cmds[di++].c);
                while (ki < keys.size() && keys[ki].t <= t) eng.key(keys[ki++].code);
                for (; li < clicks.size() && clicks[li].t <= t; ++li) { const Click& c = clicks[li]; eng.mouse_move(c.x, c.y); eng.mouse_button(c.x, c.y, true); eng.mouse_button(c.x, c.y, false); }   // left click (dialog choice)
                for (const auto& h : holds) { if (t >= h.t0 && t < h.t1) eng.key_hold(h.code); else eng.key_up(h.code); }
                eng.update(t);
                if (live) { while (shown < eng.log().size()) std::printf("[%u] %s\n", t, eng.log()[shown++].c_str()); std::fflush(stdout); }
            }
            formats::write_file(png, formats::write_png(picture()));
            for (const auto& l : eng.log()) std::printf("  %s\n", l.c_str());
            std::printf("ships:\n%s", eng.combat_report().c_str());
            std::printf("pending calls:\n%s", eng.describe_triggers().c_str());
            std::printf("-> %s\n", png.c_str());
            return 0;
        }
        if (control) {
            // lockstep with an external driver: one line per command on stdin, every answer ends with ".".
            // time stands still until "step" advances it (tick 20 ms as --headless); held keys take effect in every tick.
            uint32_t t = 0, target = 0;   // target: requested time, t: last tick (the rest below 20 ms stays for the next step)
            size_t shown = 0;
            std::vector<int> held;
            std::string line;
            eng.update(0);
            std::printf("ready\n.\n"); std::fflush(stdout);
            while (std::getline(std::cin, line)) {
                std::istringstream in(line);
                std::string c; in >> c;
                if (c == "quit") break;
                else if (c == "step") {
                    uint32_t ms = 0; in >> ms;
                    for (target += ms; t + 20 <= target;) { t += 20; for (int h : held) eng.key_hold(h); eng.update(t); }
                    std::printf("t %u\n", t);
                }
                else if (c == "key") { int k = 0; in >> k; eng.key(k); }
                else if (c == "down") { int k = 0; in >> k; held.push_back(k); eng.key_hold(k); }
                else if (c == "up") { int k = 0; in >> k; std::erase(held, k); eng.key_up(k); }
                else if (c == "move") { int x = 0, y = 0; in >> x >> y; eng.mouse_move(x, y); }
                else if (c == "click") {
                    int x = 0, y = 0, b = 1; in >> x >> y >> b;
                    eng.mouse_move(x, y); eng.mouse_button(x, y, true, b); eng.mouse_button(x, y, false, b);
                }
                else if (c == "wheel") { int n = 0; in >> n; eng.mouse_wheel(n); }   // mouse wheel: notches, > 0 = up
                else if (c == "mdown" || c == "mup") {   // press/release a mouse button separately (analyser: at the pace of the original)
                    int x = 0, y = 0, b = 1; in >> x >> y >> b;
                    eng.mouse_move(x, y); eng.mouse_button(x, y, c == "mdown", b);
                }
                else if (c == "frame") (void)eng.frame();   // draw without output (dust and twinkling run per frame)
                else if (c == "shot") { std::string f; in >> f; formats::write_file(f, formats::write_png(picture())); }
                else if (c == "remaster") { int on = 1; in >> on; remaster = on && offscreen.has_remaster(); if (offscreen.has_remaster()) offscreen.set_remaster(remaster, eng); }   // switch the rendering (start with --remaster)
                else if (c == "cmd") { std::string rest; std::getline(in >> std::ws, rest); eng.debug_cmd(rest); }
                else if (c == "con") { std::string rest; std::getline(in >> std::ws, rest); eng.console_command(rest); }   // console command (target, warp, …)
                else if (c == "call") { std::string sc, pr; in >> sc >> pr; if (!eng.debug_call(sc, pr)) std::printf("no such call: %s\n", pr.c_str()); }
                else if (c == "import") { std::string f; std::getline(in >> std::ws, f); offscreen.import_models(f, eng); }
                else if (c == "chase") offscreen.toggle_chase(eng);   // like Shift+F3, remaster only
                else if (c == "models") offscreen.toggle_models(eng);   // like Shift+F4
                else if (c == "beauty") offscreen.start_shot(eng);      // like Shift+F2
                else if (c == "zoom") { int on = 1; in >> on; offscreen.set_zoom(on != 0); }   // like holding Y
                else if (c == "ships") std::printf("%s", eng.combat_report().c_str());
                else if (c == "skey") { engine::InputEvent k; in >> k.scancode; k.shift = true; k.keycode = 0; eng.key_event(k, true); eng.key_event(k, false); }   // key with Shift
                else if (c == "state") {   // state for a mission driver
                    std::printf("dialog %d menu %d nav %d station %d logbook %d player %d ships %zu warp %d target %d\n", eng.dialog_active(), eng.menu_active(), eng.nav_active(),
                                int(eng.station()), eng.logbook_camera(), eng.player(), eng.debug_ship_count(), eng.debug_warp_running(), eng.debug_target());
                    int x = 0, y = 0;
                    for (int i = 0; eng.dialog_option_point(i, x, y); ++i) std::printf("option %d %d\n", x, y);
                }
                else if (c == "agentlog") {   // logs of the plan agents (per line: ship | entry)
                    for (size_t i = 0; i < eng.debug_ship_count(); ++i)
                        if (const auto* ag = eng.plan_agent(int(i)))
                            for (const auto& l : ag->log) std::printf("%s | %s\n", eng.ships()[i].name.c_str(), l.c_str());
                }
                else if (c == "log") { while (shown < eng.log().size()) std::printf("%s\n", eng.log()[shown++].c_str()); }
                else if (c == "sounds") {
                    for (const auto& s : eng.take_sound_cuts()) std::printf("cut %s\n", s.c_str());
                    for (auto& s : eng.take_sounds()) offscreen.replace_sound(s, eng), std::printf("play %s %.3f\n", s.name.c_str(), double(s.volume));
                }
                else std::printf("unknown: %s\n", c.c_str());
                std::printf(".\n"); std::fflush(stdout);
            }
            return 0;
        }
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK)) { std::fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
#ifdef __APPLE__
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);   // otherwise the short bursts of work per frame may run on the slow efficiency cores
#endif
        GameScreen screen;
        {
            std::string note;
            if (!screen.open("SFA Remastered", win_w, win_h, false, note)) { std::fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
            if (!note.empty()) eng.log_line("graphics: " + note);
        }
        SDL_Window* const win = screen.window();
#if defined(SFA_LAUNCHER) && !defined(__APPLE__)   // macOS takes the icon of the application bundle
        launcher::set_window_icon(win);
#endif
        screen.set_model_dir(saves + "/models");
        if (remaster) screen.set_remaster(true, *game);
        if (fullscreen) screen.toggle_fullscreen();
        SDL_StartTextInput(win);
        SDL_AudioStream* audio = nullptr;
        {
            SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 22050};
            audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, mix_callback, nullptr);
            if (audio) SDL_ResumeAudioStreamDevice(audio); else std::fprintf(stderr, "sound not available: %s\n", SDL_GetError());
        }
        const bool caps = (SDL_GetModState() & SDL_KMOD_CAPS) != 0;
        game->set_caps_lock(caps);
        const auto snapshot_path = std::filesystem::path(saves) / "mission.snapshot";
        auto journal = snapshot::begin(saves, keysfile, script, system_override, caps);
        snapshot::note_display(journal, *game);
        int seen_mounts = 0, seen_station = 0;
        SDL_HideCursor();   // the pointer is drawn into the picture (shapes from POINTERS/)
        DebugWindow dbg;
        if (debug && !dbg.open(win)) std::fprintf(stderr, "debug window: %s\n", SDL_GetError());
        engine::DebugClock clock;   // game time; without --debug it always runs with real time
        uint32_t last_game_ms = 0;
        bool updated = false;
        bool run = true;
        uint32_t music_cuts = 0;
        bool sounds_paused = false;
        std::optional<std::array<uint32_t, 6>> last_joystick;
        using SnapshotAction = DebugWindow::SnapshotAction;
        struct LoadedMission {
            std::unique_ptr<engine::Engine> engine;
            snapshot::Journal journal;
            uint32_t time;
        };
        std::atomic<int> progress{0};
        std::atomic<bool> cancel_load{false};
        std::future<LoadedMission> loading;
        std::vector<SDL_Event> pending_releases;
        auto input_of = [](const SDL_Event& e) {
            engine::InputEvent in;
            in.scancode = int(e.key.scancode);
            in.keycode = e.key.key < 0x80 ? int(e.key.key) : 0;
            in.shift = (e.key.mod & SDL_KMOD_SHIFT) != 0; in.ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0; in.alt = (e.key.mod & SDL_KMOD_LALT) != 0;
            in.altgr = (e.key.mod & (SDL_KMOD_RALT | SDL_KMOD_MODE)) != 0;
            return in;
        };
        auto deliver_key = [&](const SDL_Event& e) {
            const engine::InputEvent in = input_of(e);
            const bool down = e.type == SDL_EVENT_KEY_DOWN;
            journal.event('K', {uint32_t(in.scancode), uint32_t(in.keycode),
                uint32_t(in.shift | in.ctrl << 1 | in.alt << 2 | in.altgr << 3 | down << 4)});
            game->key_event(in, down);
        };
        auto apply_snapshot = [&](SnapshotAction action) {
            try {
                if (action == SnapshotAction::Save) {
                    snapshot::save(snapshot_path, journal);
                    SDL_SetWindowTitle(win, "SFA Remastered – mission snapshot saved");
                } else {
                    progress = 0;
                    cancel_load = false;
                    loading = std::async(std::launch::async, [&] {
                        auto saved = snapshot::load(snapshot_path);
                        snapshot::Workspace scratch;
                        auto restored = std::make_unique<engine::Engine>(root);
                        auto time = snapshot::restore({saved.bytes}, *restored, scratch.path, [&](int percent) {
                            if (cancel_load) throw std::runtime_error("loading cancelled");
                            progress = percent;
                        });
                        return LoadedMission{std::move(restored), std::move(saved), time};
                    });
                    if (audio) SDL_PauseAudioStreamDevice(audio);
                    SDL_SetWindowTitle(win, "SFA Remastered – loading mission state");
                }
            } catch (const std::exception& error) {
                game->log_line(std::string("Missionsstand: ") + error.what());
                SDL_SetWindowTitle(win, "SFA Remastered – mission snapshot failed");
            }
        };
        float wheel_rest = 0;   // mouse wheel: not yet a whole notch
        SDL_Scancode zoom_key = SDL_SCANCODE_UNKNOWN;   // held key of the target zoom
        while (run) {
            const uint64_t frame_begin = SDL_GetTicksNS();
            if (game->quit_requested()) run = false;
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_EVENT_QUIT) run = false;
                else if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(win)) run = false;
                else if (loading.valid()) {
                    if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) cancel_load = true;
                    if (dbg.owns(e)) dbg.process(e);
                    else if (e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_MOUSE_BUTTON_UP) pending_releases.push_back(e);
                }
                // debug pause (only with --debug): F4 is unused in the original (not in the binding table, locked on the keyboard page 0x46cce0, no comparison in the program)
                else if (dbg.is_open() && e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F4) {
                    if (!e.key.repeat || (e.key.mod & SDL_KMOD_SHIFT)) { if (e.key.mod & SDL_KMOD_SHIFT) clock.step(); else clock.toggle_pause(); }
                    SDL_SetWindowTitle(win, clock.paused() ? "SFA Remastered [Pause]" : "SFA Remastered");
                }
                else if (dbg.is_open() && e.type == SDL_EVENT_KEY_UP && e.key.scancode == SDL_SCANCODE_F4) {}
                else if (dbg.owns(e) || (dbg.is_open() && e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST && e.window.windowID != SDL_GetWindowID(win))) dbg.process(e);
                else if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) {
                    if ((e.key.mod & SDL_KMOD_CTRL) && (e.key.scancode == SDL_SCANCODE_F5 || e.key.scancode == SDL_SCANCODE_F9)) {
                        if (e.type == SDL_EVENT_KEY_UP || e.key.repeat) continue;
                        apply_snapshot(e.key.scancode == SDL_SCANCODE_F5 ? SnapshotAction::Save : SnapshotAction::Load);
                        continue;
                    }
                    // Shift+F9/F10: remaster rendering and full screen (port addition, unused in the original)
                    if ((e.key.mod & SDL_KMOD_SHIFT) && ((e.key.scancode == SDL_SCANCODE_F9 && screen.has_remaster()) || e.key.scancode == SDL_SCANCODE_F10)) {
                        if (e.type == SDL_EVENT_KEY_UP || e.key.repeat) continue;
                        if (e.key.scancode == SDL_SCANCODE_F10) screen.toggle_fullscreen();
                        else { screen.set_remaster(!screen.remaster(), *game); snapshot::note_display(journal, *game); game->log_line(screen.remaster() ? "rendering: remaster" : "rendering: original"); }
                        continue;
                    }
                    // Shift+F4: BC or original ship models
                    if (const engine::InputEvent in = input_of(e); e.type == SDL_EVENT_KEY_DOWN && in.scancode == SDL_SCANCODE_F4 && in.shift && !in.ctrl && !in.alt && !in.altgr &&
                        screen.remaster() && game->bridge_alert() >= 0 && game->key_unused(in)) {
                        if (!e.key.repeat) screen.toggle_models(*game);
                        continue;
                    }
                    // Shift+F2: camera move around the ship; any key ends it and does its usual work
                    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && screen.remaster()) {
                        const engine::InputEvent in = input_of(e);
                        const bool shot_key = in.scancode == SDL_SCANCODE_F2 && in.shift && !in.ctrl && !in.alt && !in.altgr && (game->hud_active() || game->bridge_active()) && game->key_unused(in);
                        const bool modifier = in.scancode >= SDL_SCANCODE_LCTRL && in.scancode <= SDL_SCANCODE_RGUI;
                        const bool was = !modifier && screen.stop_shot();
                        if (shot_key) { if (!was) { if (game->bridge_active()) journal.event('V'); screen.start_shot(*game); } continue; }
                    }
                    // Shift+F3 and Y (German keyboard, otherwise Z): chase view and target zoom (while held) of the remaster in the full screen HUD while the keys are free
                    if (const engine::InputEvent in = input_of(e); e.type == SDL_EVENT_KEY_DOWN && screen.remaster() && !in.ctrl && !in.alt && !in.altgr &&
                        (in.scancode == SDL_SCANCODE_F3 ? in.shift : in.scancode == SDL_SCANCODE_Z && !in.shift) && (game->hud_active() || (game->bridge_active() && in.scancode == SDL_SCANCODE_F3)) && game->key_unused(in)) {
                        if (e.key.repeat) continue;
                        if (in.scancode == SDL_SCANCODE_F3) { if (game->bridge_active()) journal.event('V'); screen.toggle_chase(*game); } else { screen.set_zoom(true); zoom_key = e.key.scancode; }
                        continue;
                    }
                    if (e.type == SDL_EVENT_KEY_UP || !e.key.repeat) deliver_key(e);
                }
                else if (e.type == SDL_EVENT_TEXT_INPUT) { journal.event('T'); journal.string(e.text.text); game->text_input(e.text.text); }
                else if (e.type == SDL_EVENT_MOUSE_MOTION) { int x = 0, y = 0; screen.to_game(*game, e.motion.x, e.motion.y, x, y); journal.event('M', {uint32_t(x), uint32_t(y)}); game->mouse_move(x, y); }
                else if (e.type == SDL_EVENT_MOUSE_WHEEL) {   // port addition: whole notches (trackpads deliver fractions, the rest stays)
                    wheel_rest += e.wheel.y;
                    const int n = int(wheel_rest);
                    wheel_rest -= float(n);
                    if (n != 0) { journal.event('W', {uint32_t(n)}); game->mouse_wheel(n); }
                }
                else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                    int x = 0, y = 0;
                    screen.to_game(*game, e.button.x, e.button.y, x, y);
                    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) screen.stop_shot();
                    const int button = (e.button.button == SDL_BUTTON_RIGHT ? 2 : 1) | (e.button.button == SDL_BUTTON_MIDDLE ? 0 : engine::Engine::kMouseFire);
                    journal.event('B', {uint32_t(x), uint32_t(y), uint32_t(e.type == SDL_EVENT_MOUSE_BUTTON_DOWN), uint32_t(button)});
                    game->mouse_button(x, y, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN, button);
                }
            }
            if (zoom_key != SDL_SCANCODE_UNKNOWN && !SDL_GetKeyboardState(nullptr)[zoom_key]) { screen.set_zoom(false); zoom_key = SDL_SCANCODE_UNKNOWN; }   // also after a change of window
            if (loading.valid()) {
                if (!run) { cancel_load = true; break; }
                if (loading.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
                    try {
                        auto loaded = loading.get();
                        if (cancel_load) throw std::runtime_error("loading cancelled");
                        loaded.engine->resume_save_dir(saves);
                        if (use_log) loaded.engine->set_log_file(logfile, "mission state loaded");
                        game.swap(loaded.engine);
                        journal = std::move(loaded.journal);
                        last_game_ms = loaded.time;
                        clock.restore(loaded.time, uint32_t(SDL_GetTicks()));
                        updated = true;
                        last_joystick.reset();
                        {
                            std::lock_guard<std::mutex> lock(g_mix_mutex);
                            g_voices.clear();
                            g_music.clear();
                            g_music_held = false;
                        }
                        if (audio) SDL_ClearAudioStream(audio);
                        sounds_paused = false;
                        music_cuts = game->music().cuts();
                        screen.set_remaster(screen.remaster(), *game);
                        snapshot::note_display(journal, *game);
                        seen_mounts = seen_station = -1;
                        SDL_SetWindowTitle(win, "SFA Remastered – mission state loaded");
                    } catch (const std::exception& error) {
                        for (const SDL_Event& release : pending_releases) {
                            if (release.type == SDL_EVENT_KEY_UP) deliver_key(release);
                            else {
                                int x = 0, y = 0;
                                screen.to_game(*game, release.button.x, release.button.y, x, y);
                                const int button = release.button.button == SDL_BUTTON_RIGHT ? 2 : 1;
                                journal.event('B', {uint32_t(x), uint32_t(y), 0u, uint32_t(button)});
                                game->mouse_button(x, y, false, button);
                            }
                        }
                        clock.restore(last_game_ms, uint32_t(SDL_GetTicks()));
                        game->log_line(error.what());
                        SDL_SetWindowTitle(win, error.what());
                    }
                    pending_releases.clear();
                    if (audio) SDL_ResumeAudioStreamDevice(audio);
                } else {
                    int percent = progress.load();
                    screen.present_overlay([&](SDL_Renderer* ren) {
                        SDL_FRect panel{152, 208, 336, 64};
                        SDL_SetRenderDrawColor(ren, 16, 24, 36, 255);
                        SDL_RenderFillRect(ren, &panel);
                        SDL_SetRenderDrawColor(ren, 230, 235, 245, 255);
                        SDL_RenderDebugTextFormat(ren, 168, 222, "Missionsstand laden: %d %%", percent);
                        SDL_RenderDebugText(ren, 168, 240, "Esc to cancel");
                        SDL_FRect bar{168, 258, 3.04f * float(percent), 4};
                        SDL_SetRenderDrawColor(ren, 82, 174, 218, 255);
                        SDL_RenderFillRect(ren, &bar);
                    });
                    dbg.draw(*game, clock, last_game_ms, percent);
                    SDL_Delay(16);
                }
                continue;
            }
            {   // joystick 1 like joyGetPosEx (port adapter): first SDL device, axes 0–65535, buttons as bits, hat in 1/100 degrees
                static SDL_Joystick* joy = nullptr;
                if (joy && !SDL_JoystickConnected(joy)) { SDL_CloseJoystick(joy); joy = nullptr; }
                if (!joy) { int n = 0; if (SDL_JoystickID* ids = SDL_GetJoysticks(&n)) { if (n > 0) joy = SDL_OpenJoystick(ids[0]); SDL_free(ids); } }
                engine::JoyState j;
                if (joy) {
                    j.present = true;
                    j.pov_cap = SDL_GetNumJoystickHats(joy) > 0;
                    j.x = int(SDL_GetJoystickAxis(joy, 0)) + 32768;
                    j.y = int(SDL_GetJoystickAxis(joy, 1)) + 32768;
                    for (int b = 0; b < std::min(32, SDL_GetNumJoystickButtons(joy)); ++b) if (SDL_GetJoystickButton(joy, b)) j.buttons |= 1u << b;
                    switch (j.pov_cap ? SDL_GetJoystickHat(joy, 0) : SDL_HAT_CENTERED) {
                        case SDL_HAT_UP: j.pov = 0; break;
                        case SDL_HAT_RIGHTUP: j.pov = 4500; break;
                        case SDL_HAT_RIGHT: j.pov = 9000; break;
                        case SDL_HAT_RIGHTDOWN: j.pov = 13500; break;
                        case SDL_HAT_DOWN: j.pov = 18000; break;
                        case SDL_HAT_LEFTDOWN: j.pov = 22500; break;
                        case SDL_HAT_LEFT: j.pov = 27000; break;
                        case SDL_HAT_LEFTUP: j.pov = 31500; break;
                        default: break;
                    }
                }
                const std::array<uint32_t, 6> sample{j.present, j.pov_cap, uint32_t(j.x), uint32_t(j.y), j.buttons, j.pov};
                if (sample != last_joystick) {
                    journal.event('J');
                    for (auto v : sample) journal.number(v);
                    last_joystick = sample;
                }
                game->joystick(j);
            }
            const uint32_t game_ms = clock.advance(uint32_t(SDL_GetTicks()));
            snapshot::note_mounts(journal, *game, seen_mounts);
            snapshot::note_station(journal, *game, seen_station);
            if (!updated || game_ms != last_game_ms) { journal.event('U', {game_ms}); const uint64_t t0 = SDL_GetTicksNS(); game->update(game_ms); screen.note_update(double(SDL_GetTicksNS() - t0) / 1e6); updated = true; last_game_ms = game_ms; }   // pause: scripts, flight and timers stand still
            journal.event('D');
            for (const auto& ch : game->take_sound_cuts()) {   // halted channels (end of film, change of speech, alarm, sounddelete, simstop): before lifting the pause (otherwise the callback briefly mixes a cut voice) and before the new sounds
                if (!audio) continue;
                std::lock_guard<std::mutex> lock(g_mix_mutex);
                g_voices.erase(std::remove_if(g_voices.begin(), g_voices.end(), [&](const Voice& v) { return v.channel == ch; }), g_voices.end());
            }
            if (audio && game->sounds_paused() != sounds_paused) {   // dialog loop 0x4079b0: halt running sounds (before the new sounds: film and speech of the dialog keep running)
                sounds_paused = game->sounds_paused();
                std::lock_guard<std::mutex> lock(g_mix_mutex);
                for (auto& v : g_voices) v.held = sounds_paused;
                g_music_held = sounds_paused && !g_music.empty();   // without a running stream 0x530c90 halts nothing
            }
            for (auto& sp : game->take_sounds()) {
                if (!audio) continue;
                screen.replace_sound(sp, *game);
                std::lock_guard<std::mutex> lock(g_mix_mutex);
                const size_t colon = sp.name.find(':');
                if (g_voices.size() >= 24) continue;
                // DirectSound stereo position: the opposite side attenuated by |pan|/100 dB
                const float att = std::pow(10.f, -float(std::abs(sp.pan)) / 2000.f);
                g_voices.push_back({sp.pcm, 0, sp.volume, colon == std::string::npos ? std::string() : sp.name.substr(0, colon), false,
                                    sp.pan > 0 ? att : 1.f, sp.pan < 0 ? att : 1.f, sp.loop});
            }
            for (const auto& [ch, vol] : game->take_sound_volumes()) {   // 0x530ac0 on running sounds
                if (!audio) continue;
                std::lock_guard<std::mutex> lock(g_mix_mutex);
                for (auto& v : g_voices) if (v.channel == ch) v.vol = vol;
            }
            if (audio) {   // abort of the stream (0x453810/0x453e20): discard buffered sections; take over the volume
                std::lock_guard<std::mutex> lock(g_mix_mutex);
                if (game->music().cuts() != music_cuts) { music_cuts = game->music().cuts(); g_music.clear(); }
                g_music_gain = game->music_gain();
            }
            if (audio) {   // refill the music: the next section is determined shortly before the end of the running one
                bool need;
                {   // only ask when the running section is almost over: the original decides only at the end of the section
                    std::lock_guard<std::mutex> lock(g_mix_mutex);
                    need = !g_music_held && (g_music.empty() || (g_music.size() == 1 && g_music.front().pcm->samples.size() / size_t(std::max(1, g_music.front().pcm->channels)) - g_music.front().pos < 11025));
                }
                if (need) {
                    journal.event('A');
                    auto m = game->music_next();
                    if (m.pcm) { std::lock_guard<std::mutex> lock(g_mix_mutex); g_music.push_back({m.pcm, 0, m.volume, {}, false, 1.f, 1.f}); }
                }
            }
            journal.event('F');
            screen.present(*game);
            const auto action = dbg.draw(*game, clock, game_ms);
            if (action != SnapshotAction::None) apply_snapshot(action);
            if (auto ra = dbg.take_resource_action()) {
                journal.event('R', {uint32_t(ra->ship), uint32_t(ra->destroy)});
                journal.string(ra->name);
                game->debug_resource(ra->ship, ra->name, ra->destroy);
            }
            const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
            const uint64_t least = shortest_frame_ns(mode ? double(mode->refresh_rate) : 0), used = SDL_GetTicksNS() - frame_begin;
            if (used < least) SDL_DelayNS(least - used);
        }
        if (loading.valid()) { cancel_load = true; loading.wait(); }
        dbg.close();
        screen.close();
        SDL_Quit();
        return 0;
    } catch (const std::exception& e) {
        engine::crash_note(std::string("!!!! aborted: ") + e.what());   // log and stderr
#ifdef _WIN32
        const bool no_console = true;
#else
        const bool no_console = in_macos_bundle;
#endif
        if (!headless && no_console) {
            const std::string msg = std::string("error at start:\n") + e.what() + (use_log ? "\n\nlog: " + logfile : "");
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SFA Remastered", msg.c_str(), nullptr);
        }
        return 1;
    }
}
