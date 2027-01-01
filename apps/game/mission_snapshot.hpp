#pragma once
#include "engine/engine.hpp"

#include <algorithm>
#include <bit>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string_view>

namespace snapshot {
namespace fs = std::filesystem;
using sfa::engine::Engine;

struct Workspace {
    fs::path path;
    Workspace() {
        for (unsigned i = 0; ; ++i) {
            path = fs::temp_directory_path() / ("sfa-missionsstand-" + std::to_string(i));
            if (fs::create_directory(path)) break;
        }
    }
    ~Workspace() { std::error_code ec; fs::remove_all(path, ec); }
};

struct Journal {
    std::string bytes;

    void number(uint32_t value) {
        for (int i = 0; i < 4; ++i) bytes.push_back(char(value >> (8 * i)));
    }
    void string(std::string_view value) {
        if (value.size() > UINT32_MAX) throw std::runtime_error("snapshot too large");
        number(uint32_t(value.size()));
        bytes.append(value);
    }
    void event(char type, std::initializer_list<uint32_t> args = {}) {
        bytes.push_back(type);
        for (auto arg : args) number(arg);
    }
};

// pages REMASTER and MODELS in the menu: their buttons must lie just the same and have the same values when replaying
inline void note_display(Journal& j, const Engine& e) {
    j.event('O', {uint32_t(e.display_options().size())});
    for (const auto& o : e.display_options()) { j.string(o.key); j.number(uint32_t(o.choices.size())); j.number(uint32_t(o.choice)); j.number(uint32_t(o.amount)); }
    j.event('I', {uint32_t(e.display_items().size())});
    for (const auto& i : e.display_items()) { j.string(i.key); j.number(uint32_t(i.choices.size())); j.number(uint32_t(i.choice)); }
}

// phaser points of foreign models (Engine::set_phaser_mounts) belong to the combat rules; before every tick if they have changed
inline void note_mounts(Journal& j, const Engine& e, int& seen) {
    if (seen == e.phaser_mounts_revision()) return;
    seen = e.phaser_mounts_revision();
    j.event('S', {uint32_t(e.phaser_mounts().size())});
    auto put = [&](double v) { const auto b = std::bit_cast<uint64_t>(v); j.number(uint32_t(b)); j.number(uint32_t(b >> 32)); };
    for (const auto& [ship, set] : e.phaser_mounts()) {
        j.string(ship);
        for (const auto* v : {&set.lo, &set.hi}) for (double c : *v) put(c);
        j.number(uint32_t(set.mounts.size()));
        for (const auto& m : set.mounts) {
            for (const auto* v : {&m.pos, &m.fwd, &m.up}) for (double c : *v) put(c);
            for (double c : {m.yaw0, m.yaw1, m.pitch0, m.pitch1}) put(c);
        }
    }
}

// true size of the space station (Engine::set_true_station_size): before every tick if switched
inline void note_station(Journal& j, const Engine& e, int& seen) {
    if (seen == int(e.true_station_size())) return;
    seen = int(e.true_station_size());
    j.event('G', {uint32_t(seen)});
}

struct Reader {
    std::string_view rest;
    std::string_view take(size_t n) {
        if (n > rest.size()) throw std::runtime_error("snapshot incomplete");
        auto data = rest.substr(0, n);
        rest.remove_prefix(n);
        return data;
    }
    uint32_t number() {
        auto b = take(4);
        uint32_t n = 0;
        for (int i = 3; i >= 0; --i) n = (n << 8) | uint8_t(b[i]);
        return n;
    }
    std::string string() { return std::string(take(number())); }
};

inline std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("file not readable: " + path.string());
    in.exceptions(std::ios::badbit | std::ios::failbit);
    const auto length = in.tellg();
    std::string bytes(static_cast<size_t>(length), char(0));
    in.seekg(0);
    in.read(bytes.data(), std::streamsize(bytes.size()));
    return bytes;
}
inline void write(const fs::path& path, std::string_view data) {
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(data.data(), std::streamsize(data.size()));
    out.close();
}
inline uint32_t checksum(std::string_view bytes) {
    uint32_t hash = 2166136261u;
    for (unsigned char c : bytes) hash = (hash ^ c) * 16777619u;
    return hash;
}

inline void save(const fs::path& path, const Journal& journal) {
    auto temp = path;
    temp += ".tmp";
    Journal footer;
    footer.number(checksum(journal.bytes));
    std::ofstream out(temp, std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(journal.bytes.data(), std::streamsize(journal.bytes.size()));
    out.write(footer.bytes.data(), 4);
    out.close();
    fs::rename(temp, path);
}

inline Journal load(const fs::path& path) {
    Journal j{read(path)};
    if (j.bytes.size() < 9) throw std::runtime_error("snapshot incomplete");
    size_t size = j.bytes.size() - 4;
    Reader footer{std::string_view(j.bytes).substr(size)};
    if (checksum(std::string_view(j.bytes).substr(0, size)) != footer.number())
        throw std::runtime_error("snapshot damaged");
    j.bytes.resize(size);
    return j;
}

inline bool save_file(const fs::path& p) {
    return p == p.filename() && (p.extension() == ".sav" || p == "options.cfg" || p == "custom.kbf");
}

// the initial files belong to the snapshot because mission scripts read slots during the game.
inline Journal begin(const fs::path& dir, const fs::path& keys, const std::string& script,
                     const std::string& system, bool caps) {
    Journal j{"SFAQ1"};
    j.string(script); j.string(system); j.number(caps);
    j.string(fs::is_regular_file(keys) ? read(keys) : "");
    std::map<std::string, std::string> files;
    if (fs::is_directory(dir))
        for (const auto& entry : fs::directory_iterator(dir))
            if (entry.is_regular_file() && save_file(entry.path().filename()))
                files.emplace(entry.path().filename().string(), read(entry.path()));
    j.number(uint32_t(files.size()));
    for (const auto& [name, data] : files) { j.string(name); j.string(data); }
    return j;
}

inline uint32_t restore(Reader r, Engine& e, const fs::path& scratch,
                        const std::function<void(int)>& progress = {}) {
    if (r.take(5) != "SFAQ1") throw std::runtime_error("Unknown snapshot format");
    auto script = r.string();
    auto system = r.string();
    bool caps = r.number() != 0;
    auto keys = r.string();
    auto count = r.number();
    while (count--) {
        fs::path name = r.string();
        if (!save_file(name)) throw std::runtime_error("invalid slot name");
        write(scratch / name, r.string());
    }
    e.set_save_dir(scratch.string());
    if (!keys.empty()) {
        auto path = scratch / "start.kbf";
        write(path, keys);
        e.keys().load(path.string());
    }
    if (!system.empty()) e.force_system(system);
    e.start(script);
    e.set_caps_lock(caps);
    uint32_t t = 0;
    const auto total = r.rest.size();
    unsigned events = 0;
    while (!r.rest.empty()) {
        if (progress && events++ % 32 == 0) progress(int(100.0 * double(total - r.rest.size()) / double(total)));
        switch (r.take(1)[0]) {
        case 'U': t = r.number(); e.update(t); break;
        case 'F': (void)e.frame(true); break;
        case 'A': (void)e.music_next(); break;
        case 'D': e.take_sound_cuts(); e.take_sounds(); break;
        case 'K': {
            sfa::engine::InputEvent k;
            k.scancode = int(r.number()); k.keycode = int(r.number());
            auto m = r.number();
            k.shift = m & 1; k.ctrl = m & 2; k.alt = m & 4; k.altgr = m & 8;
            e.key_event(k, m & 16);
            break;
        }
        case 'T': e.text_input(r.string()); break;
        case 'M': { int x = int(r.number()); int y = int(r.number()); e.mouse_move(x, y); break; }
        case 'B': {
            int x = int(r.number()); int y = int(r.number()); bool down = r.number();
            e.mouse_button(x, y, down, int(r.number())); break;
        }
        case 'W': e.mouse_wheel(int(int32_t(r.number()))); break;
        case 'J': {
            sfa::engine::JoyState joy;
            joy.present = r.number(); joy.pov_cap = r.number();
            joy.x = int(r.number()); joy.y = int(r.number());
            joy.buttons = r.number(); joy.pov = r.number(); e.joystick(joy); break;
        }
        case 'O': {
            std::vector<sfa::engine::DisplayOption> options(std::min(r.number(), 256u));
            for (auto& o : options) {
                o.key = r.string();
                o.name = sfa::engine::PortText::DisplayPage;
                o.choices.assign(std::clamp(r.number(), 1u, 16u), sfa::engine::PortText::ChoiceOn);
                o.choice = int(r.number()); o.amount = int(int32_t(r.number()));
            }
            e.set_display_options(std::move(options)); break;
        }
        case 'I': {
            std::vector<sfa::engine::DisplayItem> items(std::min(r.number(), 1000u));
            for (auto& i : items) { i.key = r.string(); i.choices.resize(std::min(r.number(), 10000u)); i.choice = int(r.number()); }
            e.set_display_items(std::move(items), {}); break;
        }
        case 'S': {
            std::map<std::string, sfa::game::MountSet> all;
            auto get = [&] { const uint64_t lo = r.number(); return std::bit_cast<double>(lo | uint64_t(r.number()) << 32); };
            for (uint32_t n = std::min(r.number(), 1000u); n; --n) {
                auto& set = all[r.string()];
                for (auto* v : {&set.lo, &set.hi}) for (double& c : *v) c = get();
                set.mounts.resize(std::min(r.number(), 1000u));
                for (auto& m : set.mounts) {
                    for (auto* v : {&m.pos, &m.fwd, &m.up}) for (double& c : *v) c = get();
                    for (double* c : {&m.yaw0, &m.yaw1, &m.pitch0, &m.pitch1}) *c = get();
                }
            }
            e.set_phaser_mounts(std::move(all)); break;
        }
        case 'V': e.enter_hud(); break;   // Shift+F2/F3 on the bridge
        case 'G': e.set_true_station_size(r.number() != 0); break;
        case 'R': {   // debug window: destroy/repair a resource
            int ship = int(r.number()); bool destroy = r.number() != 0;
            e.debug_resource(ship, r.string(), destroy); break;
        }
        default: throw std::runtime_error("invalid snapshot event");
        }
    }
    return t;
}
}
