// Settings (options.cfg), key assignment, saved games (exports)
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"

namespace sfa::engine {

// options.cfg as in the original (file in the game directory, here in the saved game directory): lines "key = value", text mode (CRLF).
// Read at start 0x445880 (0x4449bb), written per key through 0x4437f0. Only the keys of the settings pages are evaluated;
// paths, callsign, comm/serial/initModem/chat0–3 are not implemented in the port and stay unchanged in the file.
namespace {
std::string cfg_text_mode_read(const std::string& path, bool& ok) {   // Textmodus: \r\n → \n
    std::ifstream f(path, std::ios::binary);
    ok = bool(f);
    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()), t;
    for (size_t i = 0; i < raw.size(); ++i)
        if (!(raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n')) t += raw[i];
    return t;
}
std::vector<std::string> cfg_lines(const std::string& t) {   // fgets with 0x50 bytes (0x54a4f0): at most 79 characters, \n stays attached
    std::vector<std::string> out;
    for (size_t p = 0; p < t.size();) {
        std::string l;
        while (p < t.size() && l.size() < 79) { const char c = t[p++]; l += c; if (c == '\n') break; }
        out.push_back(l);
    }
    return out;
}
std::string cfg_crlf(const std::string& s) { std::string o; for (char c : s) { if (c == '\n') o += '\r'; o += c; } return o; }
bool cfg_split(const std::string& line, std::string& key) {   // sscanf "%s = %s" == 2
    char k[256], v[256];
    if (std::sscanf(line.c_str(), "%255s = %255s", k, v) != 2) return false;
    key = k;
    return true;
}
} // namespace

void Engine::cfg_update(const std::string& line) {   // 0x4437f0
    if (save_dir_.empty()) return;
    const std::string path = save_dir_ + "/options.cfg";
    std::string key;
    if (!cfg_split(line, key)) { log_line("Error parsing malformed line (" + line + ") for file (" + path + ")"); return; }
    bool ok = false;
    const std::string text = cfg_text_mode_read(path, ok);
    std::error_code ec;
    std::filesystem::create_directories(save_dir_, ec);
    if (!ok) {   // 0x443897–0x4438f5: create, write the line, then '\n', except if strlen + line[0] == 11 (so in the binary, 0x4438c8–0x4438e5)
        log_line("Couldn't open " + path + "...creating it.");
        std::ofstream o(path, std::ios::binary);
        o << cfg_crlf(line);
        if (int(line.size()) + int(static_cast<signed char>(line[0])) != 11) o << "\r\n";
        return;
    }
    std::vector<std::string> lines = cfg_lines(text);
    bool done = false;   // the first line with the same key (_stricmp, 0x44396b) is replaced, all others stay (0x443916–0x4439d9)
    for (std::string& l : lines) {
        std::string k;
        if (!done && cfg_split(l, k) && strcasecmp(k.c_str(), key.c_str()) == 0) { l = line; done = true; }
    }
    if (!done) lines.push_back(line);   // 0x443a24–0x443a2e: otherwise append
    std::ofstream o(path, std::ios::binary);
    for (const std::string& l : lines) o << cfg_crlf(l);
}

void Engine::load_options() {   // 0x445880
    if (save_dir_.empty()) return;
    bool ok = false;
    const std::string text = cfg_text_mode_read(save_dir_ + "/options.cfg", ok);
    if (!ok) return;
    auto flag = [&](uint32_t bit, int v) { if (v) opts_.flags |= bit; else opts_.flags &= ~bit; };   // 0x46e1b0 set / 0x46e180 clear
    for (std::string l : cfg_lines(text)) {
        if (!l.empty() && l[0] == ';') continue;   // comment
        if (auto n = l.find('\n'); n != std::string::npos) l.erase(n);
        if (auto n = l.find('\r'); n != std::string::npos) l.erase(n);
        const auto eq = l.find('=');
        if (eq == std::string::npos) continue;
        size_t e = eq == 0 ? 0 : eq - 1;   // 0x4459e0 ff.: whitespace before '=' removed, the first character stays
        while (e > 0 && std::isspace(static_cast<unsigned char>(l[e]))) --e;
        const std::string key = l.substr(0, e + 1);
        size_t vb = eq + 1;
        while (vb < l.size() && std::isspace(static_cast<unsigned char>(l[vb]))) ++vb;
        const char* val = l.c_str() + vb;
        auto is = [&](const char* k) { return strcasecmp(key.c_str(), k) == 0; };
        int i = 0;
        float f = 0;
        if (is("gamma")) { if (std::sscanf(val, "%f", &f) == 1) opts_.gamma = double(f); }   // 0x54f350
        else if (is("efxvolume")) opts_.sound_volume = std::atoi(val);                       // 0x46ba40 → [0x5c940c]
        else if (is("musicvolume")) opts_.music_volume = int(uint16_t(std::atoi(val)));      // 0x453eb0 → word [0x5c5d38]
        else if (is("infospeed")) {                                                            // 0x416650: only 0.5 … 10, ms = seconds · 1000 truncated
            if (std::sscanf(val, "%f", &f) == 1) {
                int32_t bits; std::memcpy(&bits, &f, 4);
                if (bits >= 0x3f000000 && bits <= 0x41200000) opts_.info_seconds = int(double(f) * 1000.0) / 1000.0;
            }
        }
        else if (is("soundenable")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x1000, i); }
        else if (is("music")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x2000, i); }
        else if (is("lensflare")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x40, i); }
        else if (is("difficulty")) {                                                           // 0x46c150: clear 0xe00, then set
            if (std::sscanf(val, "%d", &i) == 1) opts_.flags = (opts_.flags & ~0xe00u) | (i == 1 ? 0x400u : i == 2 ? 0x800u : 0x200u);
        }
        else if (is("specular")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x1, i); }
        else if (is("texture_off")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x2, i); }
        else if (is("gamespeed")) opts_.joy_speed = double(float(std::atof(val)));            // 0x44ecc0 → float [0x5c53c0]
        else if (is("subtitle")) { if (std::sscanf(val, "%d", &i) == 1 && (i != 0) != !(opts_.sound_flags & 2)) opts_.sound_flags ^= 2; }   // 0x40c2d0 toggles
        else if (is("speech")) { if (std::sscanf(val, "%d", &i) == 1 && (i != 0) != !(opts_.sound_flags & 4)) opts_.sound_flags ^= 4; }
        else if (is("few_stars")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x4, i); }
        else if (is("moviesprite")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x100, i); }
        else if (is("anims")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x4000, i); }
        else if (is("fullscreen")) { if (std::sscanf(val, "%d", &i) == 1) flag(0x80, i); }
        else if (is("language")) {   // 0x445b42: atoi → index into "efgis"; in the port only valid values (the original crashes without a matching SDB)
            if (std::sscanf(val, "%d", &i) == 1 && i >= 0 && i < kLanguageCount) set_language(i);
        }
        else if (is("tcpaddress")) {   // the port's own (network page, stage 1): "-" = no address
            char a[256];
            if (std::sscanf(val, "%255s", a) == 1) opts_.net_address = std::string(a) == "-" ? std::string() : std::string(a).substr(0, size_t(MainMenu::kNetMaxText));
        }
        else if (is("callsign")) {   // 0x4461cf: rest of the line; the line editor of the lobby takes at most 0x14 characters
            std::string v(val);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r' || v.back() == '\n')) v.pop_back();
            opts_.callsign = v.substr(0, size_t(NetLobby::kMaxCallsign));
        }
        else if (is("tcpport")) { if (std::sscanf(val, "%d", &i) == 1 && i >= 1 && i <= 65535) opts_.net_port = i; }
        else if (int a = 0; strncasecmp(key.c_str(), "remaster_", 9) == 0) {   // the port's own: settings of the alternative display (menu 21)
            if (std::sscanf(val, "%d %d", &i, &a) == 2) display_saved_[key.substr(9)] = {i, a};
        }
        else if (is("joystick")) {   // 0x445bc5: "%d %d %d %d %d %d %d" (0x5c470c) = device, xmin, ymin, xmax, ymax, xCentre, yCentre; scale 0x40/0x40
            int v[7];
            if (std::sscanf(val, "%d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) == 7) {
                if (v[0] == 0) { joy_on_ = true; joy_cal_ = joy_calibrate(v[1], v[2], v[3], v[4], v[5], v[6], 0x40, 0x40); }   // 0x445c5e
                else log_line("Config: no joystick detected...ignoring config.");   // 0x5c46d8; the port only knows joystick 1
            }
        }
    }
}

// writing from the settings pages. Comparison values = state on entering (init 0x46c1a0: [0x602870] gamma, [0x60287c] info time as float;
// init 0x46ba50: [0x6030c8]/[0x603060] subtitles/speech on, [0x60288c]/[0x6030ac] volumes; init 0x46acf0: [0x602878] game speed).
namespace {
long double info_value(double seconds) { return static_cast<long double>(std::lround(seconds * 1000.0)) * static_cast<long double>(0.001f); }   // 0x416630: ms · 0,001f (x87)
} // namespace

void Engine::options_page_track() {
    const int page = menu_ ? menu_->current() : -1;
    if (page == opt_snap_.page) return;
    char b[64];
    switch (opt_snap_.page) {   // leave of the page being left
    case 13:                    // 0x46c8b0
        if (static_cast<long double>(opts_.gamma) != static_cast<long double>(opt_snap_.gamma)) { std::snprintf(b, sizeof b, "gamma = %2.2f\n", opts_.gamma); cfg_update(b); }
        if (info_value(opts_.info_seconds) != static_cast<long double>(opt_snap_.info)) {
            std::snprintf(b, sizeof b, "infospeed = %1.1f\n", double(info_value(opts_.info_seconds))); cfg_update(b);
        }
        cfg_update((opts_.flags & 0x400) ? "difficulty = 1\n" : (opts_.flags & 0x800) ? "difficulty = 2\n" : "difficulty = 0\n");
        break;
    case 14: options_write_audio(); break;   // 0x46bd60 → 0x46bdb0
    case kDisplayMenu: display_options_write(); break;
    case 15:                                 // 0x46b1f0
        if (float(opts_.joy_speed) != opt_snap_.speed) { std::snprintf(b, sizeof b, "gamespeed = %3.2f\n", double(float(opts_.joy_speed))); cfg_update(b); }
        break;
    }
    opt_snap_ = {};
    opt_snap_.page = page;
    if (page == 13) { opt_snap_.gamma = float(opts_.gamma); opt_snap_.info = float(info_value(opts_.info_seconds)); }
    if (page == 14) {
        opt_snap_.subtitle = !(opts_.sound_flags & 2); opt_snap_.speech = !(opts_.sound_flags & 4);
        opt_snap_.music_vol = opts_.music_volume & 0xffff; opt_snap_.efx_vol = opts_.sound_volume;
    }
    if (page == 15) opt_snap_.speed = float(opts_.joy_speed);
}

void Engine::options_write_audio() {   // 0x46bdb0
    char b[64];
    const int sub = !(opts_.sound_flags & 2), speech = !(opts_.sound_flags & 4);
    if (sub != opt_snap_.subtitle) { std::snprintf(b, sizeof b, "subtitle = %d\n", sub); cfg_update(b); }
    if (speech != opt_snap_.speech) { std::snprintf(b, sizeof b, "speech = %d\n", speech); cfg_update(b); }
    if ((opts_.music_volume & 0xffff) != opt_snap_.music_vol) { std::snprintf(b, sizeof b, "musicvolume = %d\n", opts_.music_volume & 0xffff); cfg_update(b); }
    if (opts_.sound_volume != opt_snap_.efx_vol) { std::snprintf(b, sizeof b, "efxvolume = %d\n", opts_.sound_volume); cfg_update(b); }
}

// key assignment as 0x435490: custom.kbf in the saved game directory, otherwise the default file of the language version (0x46e690:
// "default%s.kbf" with "", f, g, i, s: English DEFAULT.KBF, German DEFAULTG.KBF), otherwise the built-in assignment (0x434b30), which is then saved as custom.kbf (0x43bf30)
void Engine::load_keys() {
    if (save_dir_.empty()) return;
    if (bindings_.load(save_dir_ + "/custom.kbf")) return;
    const std::string suffix = language_ == 0 ? "" : std::string(1, language_letter(language_));
    if (const std::string p = find("default" + suffix + ".kbf"); !p.empty() && bindings_.load(p)) return;
    bindings_.set_defaults();
    save_keys();
}

void Engine::save_keys() const {
    if (save_dir_.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(save_dir_, ec);
    bindings_.save(save_dir_ + "/custom.kbf");
}

// ------------------------------------------------------------------ Engine functions of the scripts
bool Engine::save_exports(int slot) {
    if (save_dir_.empty()) return false;
    return SaveStore(save_dir_).write_slot(slot, ExportSet{host_.extvars, host_.extstrings, host_.extowners});
}

bool Engine::load_exports(int slot) {
    if (save_dir_.empty()) return false;
    ExportSet e;
    if (!SaveStore(save_dir_).read_slot(slot, e)) return false;
    for (const auto& [k, v] : e.vars) host_.extvars[k] = v;
    for (const auto& [k, v] : e.strings) host_.extstrings[k] = v;
    for (const auto& [k, v] : e.vars) { const auto o = e.owners.find(k); host_.extowners[k] = o == e.owners.end() ? std::string() : o->second; }
    return true;
}

void Engine::set_display_options(std::vector<DisplayOption> options) {
    if (menu_ && menu_->current() == kDisplayMenu) display_options_write();
    display_options_ = std::move(options);
    for (DisplayOption& o : display_options_) {   // values can come from a file
        o.choice = std::clamp(o.choice, 0, std::max(0, int(o.choices.size()) - 1));
        o.amount = std::clamp(o.amount, -1, 200);
    }
    apply_display_language();
    if (menu_) { menu_->set_display(&display_options_); menu_sync_list(); }
}

void Engine::apply_display_language() {
    int want = -1;
    for (const DisplayOption& o : display_options_) if (o.key == kDisplayLanguage) want = std::min(o.choice, kLanguageCount) - 1;
    if (want == display_language_) return;
    if (display_language_ < 0) auto_language_ = language_;
    display_language_ = want;
    const bool there = want >= 0 && files_.count(std::string("strings/sfa_") + language_sdb_suffix(want) + ".sdb") != 0;
    set_language(there ? want : auto_language_);
}

void Engine::display_options_write() {
    for (const DisplayOption& o : display_options_) {
        const std::pair<int, int> v{o.choice, o.amount};
        if (saved_display_option(o.key) == v) continue;
        save_display_value(o.key, v);
    }
}

void Engine::save_display_value(const std::string& key, std::pair<int, int> v) {
    display_saved_[key] = v;
    cfg_update("remaster_" + key + " = " + std::to_string(v.first) + " " + std::to_string(v.second) + "\n");
}

double Engine::chase_tuning(const std::string& name) const {
    for (const ChaseTuning& t : kChaseTuning)
        if (name == t.name) {
            const auto v = saved_display_option("chase_" + name);
            return v ? std::clamp(v->second / 10.0, t.lo, t.hi) : t.value;
        }
    return 0;
}

bool Engine::warp_shots() const {
    const auto v = saved_display_option("warp_shots");
    return !v || v->first != 0;
}

int Engine::target_ring() const {
    const auto v = saved_display_option("ring");
    return v ? std::clamp(v->first, 0, 2) : 1;
}

void Engine::net_options_write() {
    if (!menu_ || !menu_->take_net_changed()) return;
    cfg_update("tcpaddress = " + (opts_.net_address.empty() ? std::string("-") : opts_.net_address) + "\n");
    cfg_update("tcpport = " + std::to_string(opts_.net_port) + "\n");
}

// change language: reload string tables (empty the cache) and build the keyboard layout of the language (0x55b4e0, index = language)
void Engine::set_language(int lang) {
    if (lang < 0 || lang >= kLanguageCount || lang == language_) return;
    language_ = lang;
    sdb_.clear();
    bindings_.change_layout(lang);
    const auto& texts = strings("sfa_");
    bindings_.set_texts([&](size_t i) { return texts.get(i); });
}

} // namespace sfa::engine
