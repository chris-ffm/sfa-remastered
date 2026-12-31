// Core: data root, start, tick (update) and frame composition (frame)
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "render/text.hpp"
#include "setup/game_data.hpp"
#include "setup/source.hpp"

namespace sfa::engine {

Engine::Engine(std::string data_root) : root_(std::move(data_root)) {
    game::ran2_startup(ai_rng_, 0);   // 0x47ff80 at program start
    fb_.assign(640 * 480, 0);
    window_created();   // program start 0x4442c0 → 0x543d00 → 0x554590 (gdb 2026-11-17: the only window before the main menu)
    for (int i = 0; i < 256; ++i) pal_[size_t(i)] = {uint8_t(i), uint8_t(i), uint8_t(i)};
    for (const auto& e : fs::recursive_directory_iterator(root_)) {
        if (!e.is_regular_file()) continue;
        files_[lower(fs::relative(e.path(), root_).generic_string())] = e.path().generic_string();
    }
    // language automatic: the first existing string table SFA_??.SDB (German CD: ge); options.cfg "language" takes precedence (load_options)
    for (int l = 0; l < kLanguageCount; ++l)
        if (files_.count(std::string("strings/sfa_") + language_sdb_suffix(l) + ".sdb")) { set_language(l); break; }
    // the films are on the CDs: directory "cd-movies" next to the data root (unpacked from the ISOs), same paths "movies/<mission>/…"
    // or in the folder of an installed game (GOG), which the launcher remembers; own files come first
    if (const std::string link = setup::linked_media(setup::to_utf8(fs::path(root_).parent_path())); !link.empty()) {
        std::error_code ec;
        const fs::path from = setup::to_path(link);
        for (fs::directory_iterator top(from, ec), end; !ec && top != end; top.increment(ec)) {
            if (const std::string name = lower(top->path().filename().generic_string()); (name != "movies" && name != "sounds") || !top->is_directory()) continue;
            for (const auto& e : fs::recursive_directory_iterator(top->path()))
                if (e.is_regular_file()) files_[lower(fs::relative(e.path(), from).generic_string())] = e.path().generic_string();
        }
    }
    if (const fs::path extra = fs::path(root_).parent_path() / "cd-movies"; fs::is_directory(extra))
        for (const auto& e : fs::recursive_directory_iterator(extra))
            if (e.is_regular_file()) files_[lower(fs::relative(e.path(), extra).generic_string())] = e.path().generic_string();
    // the music is on a CD of its own: directory "cd1-music" next to the data root, paths "music/<group>/…" (assumption for the layout)
    if (const fs::path mus = fs::path(root_).parent_path() / "cd1-music" / "MUSIC"; fs::is_directory(mus)) {
        for (const auto& e : fs::recursive_directory_iterator(mus))
            if (e.is_regular_file()) files_["music/" + lower(fs::relative(e.path(), mus).generic_string())] = e.path().generic_string();
        static const char* const names[kMusicGroups] = {"bkg", "ex1", "cl1", "ct1", "cw1", "ex2", "cl2", "ct2", "cw2", "dth"};
        std::vector<MusicTable> tabs;
        for (const char* n : names) {
            auto b = formats::read_file(files_.count(std::string("music/") + n + ".txt") ? files_[std::string("music/") + n + ".txt"] : "");
            tabs.push_back(parse_music_table(std::string(b.begin(), b.end())));
        }
        music_.set_tables(std::move(tabs));
    }
    index_expansion();
    {
        auto b = formats::read_file(files_.count("font3.aaf") ? files_["font3.aaf"] : "");
        font_dialog_ = formats::read_aaf(b);
        font_loaded_ = true;
    }
    if (std::getenv("SFA_TRACE")) {   // development aid: print calls, starts and ends of the scripts with address (mapping through gamefiles/int-listings)
        host_.trace = [](const script::Script& sc, uint32_t ip, uint16_t w) {
            const uint16_t op = uint16_t(0x8000 | (w & 0x3ff));
            if (op == 0x8005 || op == 0x8006 || op == 0x800a || op == 0x8009 || op == 0x800e || op == 0x8008 || op == 0x8010) {
                const script::OpInfo* oi = script::op_info(op);
                std::fprintf(stderr, "TRACE %s %06x %s\n", sc.name.c_str(), ip, oi ? oi->name : "?");
            }
        };
    }
    if (const char* sel = std::getenv("SFA_TRACE_CMDS")) {   // run log
        // line <ms> <script> <ip> <command> <arguments from the top> <snapshot>; the snapshot follows with the next command, so after the handler.
        struct Pending { std::string line; int h = -1; bool ret = false; const script::Script* s = nullptr; };
        auto pend = std::make_shared<Pending>();
        const std::string want = std::string(",") + sel + ",";
        host_.trace = [this, pend, want](const script::Script& sc, uint32_t ip, uint16_t w) {
            if (!pend->line.empty()) {
                int h = pend->h;
                if (pend->ret && pend->s->stack_size()) { h = int32_t(pend->s->peek(0).v); pend->line += "\t=" + std::to_string(h); }
                std::string snap = "-";
                if (h >= 1 && size_t(h - 1) < ships_.size()) {
                    const ShipInst& sh = ships_[size_t(h - 1)];
                    char b[160]; std::snprintf(b, sizeof b, "%s|%s|%.1f,%.1f,%.1f", sh.name.c_str(), sh.system.c_str(), sh.flight.pos[0], sh.flight.pos[1], sh.flight.pos[2]);
                    snap = b;
                }
                std::fprintf(stderr, "%s\t%s\n", pend->line.c_str(), snap.c_str());
                pend->line.clear();
            }
            const script::OpInfo* oi = script::op_info(uint16_t(0x8000 | (w & 0x3ff)));
            if (!oi || want.find(std::string(",") + oi->name + ",") == std::string::npos) return;
            std::string args;
            for (size_t k = 0; k < size_t(oi->args) && k < sc.stack_size(); ++k) {
                const script::Cell& c = sc.peek(k);
                if (k) args += ",";
                if (c.t & 0x1800) args += "\"" + sc.to_string(c) + "\"";
                else if ((c.t & 0xF7FF) == script::T_FLOAT) { char b[32]; std::snprintf(b, sizeof b, "%g", double(c.f())); args += b; }
                else args += std::to_string(int32_t(c.v));
            }
            char b[96]; std::snprintf(b, sizeof b, "%u\t%s\t%x\t%s\t", sc.now_ms(), sc.name.c_str(), ip, oi->name);
            pend->line = b + args;
            pend->s = &sc;
            pend->ret = std::string(oi->name) == "loadship";
            pend->h = pend->ret || !oi->args || sc.stack_size() < size_t(oi->args) ? -1 : int32_t(sc.peek(size_t(oi->args) - 1).v);
        };
    }
    // release of a script (exit 0x42e1b0 → 0x429be0 → 0x429600): subscriber 0x53f5d0 (registered at 0x53f64d) deletes the
    // warp callbacks of this script (0x60719c/0x607194, 0x607198/0x607184, 0x60717c/0x607190). 0x429600 first calls 0x4240c0: general
    // handlers (ship 0, here key −1) of shipdisablehandler 0x5f6fc0, shipdeathhandler 0x5f6fd0, shipdamagehandler 0x5f6fd8.
    // subscriber 0x40a670: setdiamediacallback 0x5ba474. Nobody deletes the handlers of individual ships (handle table 0x5f82c0, 0x42fe20) and shipalerthandler
    // (0x5f82bc). Right at the front 0x429600 zeroes the script in the addkey table 0x5f7140 (256 × {script, procedure}), not
    // the default key 0x5f7c48. Open: subscribers 0x4660b0, 0x526f50, 0x545060.
    host_.on_error = [this](const script::Script&, const std::string& msg) { log_line(msg); };
    host_.on_release = [this](script::Script& sc) {
        for (UseHandler* h : {&warp_pre_, &warp_success_, &warp_complete_})
            if (h->s == &sc) *h = UseHandler{};
        for (auto* m : {&disable_handlers_, &death_handlers_, &damage_handlers_})
            for (auto it = m->begin(); it != m->end();) it = it->second.s == &sc ? m->erase(it) : std::next(it);
        if (media_cb_.s == &sc) { media_cb_ = Handler{}; media_events_.clear(); }
        // subscriber 0x534730: delete entry/exit of the system entries (+0x5c/+0x64, +0x60/+0x68) and the default procedures of this script
        for (auto& [k, v] : sys_handlers_) if (v.s == &sc) v = SysHandlers{};
        for (UseHandler* h : {&default_enter_, &default_exit_}) if (h->s == &sc) *h = UseHandler{};
        for (auto* m : {&use_handlers_, &activate_handlers_})
            for (auto it = m->begin(); it != m->end();) it = it->second.s == &sc ? m->erase(it) : std::next(it);
        for (auto it = scan_handlers_.begin(); it != scan_handlers_.end();)
            it = it->second.s == &sc ? scan_handlers_.erase(it) : std::next(it);
        if (alert_handler_.s == &sc) alert_handler_ = {};
        if (default_key_.s == &sc) default_key_ = {};
        if (exit_cb_script_ == &sc) { exit_cb_script_ = nullptr; exit_cb_proc_ = 0; }
        if (key_waiter_ == &sc) key_waiter_ = nullptr;
        if (net_sync_waiter_ == &sc) net_sync_waiter_ = nullptr;
        for (auto& cb : net_callbacks_) if (cb.first == &sc) cb = {};
        if (menu_owner_ == &sc) menu_owner_ = nullptr;
        timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [&](const Timer& t) { return t.s == &sc; }), timers_.end());
        for (auto& r : regions_)
            if (r.owner == &sc) { r.owner = nullptr; for (int& p : r.proc) p = -1; }
        for (KeyBinding& k : keys_)
            if (k.s == &sc) k.s = nullptr;
    };
    host_.auto_extvars = true;
    host_.set_clock([this] { return now_; });
    host_.set_timed_clock([this] { return ev_due(0); });
    host_.set_resolver([this](const std::string& name) {
        std::string p = find("scripts/" + name);
        return p.empty() ? std::vector<uint8_t>() : formats::read_file(p);
    });
    host_.set_builtin([this](Script& s, const OpInfo& o) { return op(s, o); });
}

std::string Engine::find(const std::string& rel) const {
    std::string key = lower(rel);
    auto it = files_.find(key);
    // LightWave partly references the IFF source file, on the CD the game texture is a PCX.
    if (it == files_.end() && key.ends_with(".iff") && key.find("/texture/") != std::string::npos) {
        key.replace(key.size() - 3, 3, "pcx");
        it = files_.find(key);
    }
    return it == files_.end() ? std::string() : it->second;
}

// "Chekov's Lost Missions" (CD 6): directory "cd6-data" next to the data root. The expansion comes with game version 1.20. Its missions, their texts
// and its main menu script (knows the seven missions and unlocks them) are always there. Its star systems, ships, objects and planets partly
// replace those of the base game (Divan, Ruhanga, Anansi), so they only apply while one of its missions runs. The base missions stay as they are.
void Engine::index_expansion() {
    const fs::path dir = fs::path(root_).parent_path() / "cd6-data";
    if (!fs::is_regular_file(dir / "SCRIPTS" / "MAINMENU.INT") || fs::exists(dir / "import-unfinished.txt")) return;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        if (!e.is_regular_file()) continue;
        const std::string rel = lower(fs::relative(e.path(), dir).generic_string()), real = e.path().generic_string();
        if (rel.rfind("scripts/", 0) == 0 || rel.rfind("strings/", 0) == 0) files_[rel] = real;
        else expansion_files_[rel] = real;
    }
}

void Engine::use_expansion(bool on) {
    if (on == expansion_on_ || expansion_files_.empty()) return;
    expansion_on_ = on;
    if (on) base_files_ = files_;
    if (on) for (const auto& [rel, real] : expansion_files_) files_[rel] = real;
    else files_ = std::move(base_files_);
    systems_.clear(); sys_by_name_.clear(); star_backgrounds_.clear(); shipdef_files_.clear(); nav_known_.clear();   // filled again on demand
}

// path of a scene file, as 0x43ec90 builds it: cut off the directory part (last '/' or '\'), a name without suffix gets ".scs" (0x5c3d20)
// and goes through the path resolution 0x440d90. Its branch "scs" (0x442f9c) returns "ships/" + name up to the first '_' + "/", without '_'
// the name unchanged; other suffixes (not in the table) come back unchanged. Then "%s%s" (0x5c3d18) with the directory part and
// "%s%s.lws" (0x5c3d0c) with the name without suffix. So the directory comes from the file name, not from the ship: GRIS names
// ent_shld and loads ships/ent/ent_shld.lws.
std::string Engine::scene_file_path(const std::string& field) {
    const std::string n = lower(field);
    const auto slash = n.find_last_of("/\\");
    const std::string dir = slash == std::string::npos ? std::string() : n.substr(0, slash) + "/";
    std::string name = slash == std::string::npos ? n : n.substr(slash + 1);
    const auto dot = name.rfind('.');
    std::string res = dot == std::string::npos ? name + ".scs" : name;
    if (res.ends_with(".scs"))
        if (const auto us = res.find('_'); us != std::string::npos) res = "ships/" + res.substr(0, us) + "/";
    if (dot != std::string::npos) name.resize(dot);
    std::string p = res + dir + name + ".lws";
    for (char& c : p) if (c == '\\') c = '/';
    return p;
}

std::vector<uint8_t> Engine::load_asset(const std::string& dir, const std::string& name, const char* ext) {
    std::string n = name;
    auto dot = n.rfind('.');
    if (dot != std::string::npos) n = n.substr(0, dot);   // replace the extension of the script (.gfx/.pal)
    std::string p = find(dir + "/" + n + ext);
    if (p.empty()) throw formats::FormatError("file not found: " + dir + "/" + n + ext);
    return formats::read_file(p);
}

std::vector<uint8_t> Engine::read_rel(const std::string& rel) const {
    std::string p = find(rel);
    return p.empty() ? std::vector<uint8_t>() : formats::read_file(p);
}

std::string Engine::lower_name(std::string s) { return lower(std::move(s)); }

void Engine::start(const std::string& script_name) {
    if (lower(script_name) != "main.int") {   // MAIN.INT loads mouse.int itself; on a direct start make up for it as there
        if (Script* m = host_.load("mouse.int")) m->run(0x18);
        // mission script mNNx.int directly: make up for setspacemissionnum of the ground script (menu2DoSpawn, [0x5c52b0]), otherwise the sound directory is missing
        const std::string n = lower(script_name);
        if (n.size() == 8 && n[0] == 'm' && std::isdigit(static_cast<unsigned char>(n[1])) && std::isdigit(static_cast<unsigned char>(n[2])) && n.substr(3) == "x.int")
            space_mission_num_ = std::stoi(n.substr(1, 2));
        use_expansion(is_expansion_mission(space_mission_num_));
    }
    Script* s = host_.load(script_name);
    if (!s) throw std::runtime_error("script not found: " + script_name);
}

float Engine::brightness(uint32_t t) const {
    if (fade_len_ == 0 || t >= fade_start_ + fade_len_) return fade_to_;
    if (t <= fade_start_) return fade_from_;
    float k = float(t - fade_start_) / float(fade_len_);
    return fade_from_ + (fade_to_ - fade_from_) * k;
}

formats::Rgba Engine::take_replay_canvas() const {
    formats::Rgba img = std::move(replay_canvas_);
    img.width = 640; img.height = 480;
    img.data.resize(640 * 480 * 4);
    return img;
}

formats::Rgba Engine::frame(bool replay) const {
    formats::Rgba o;
    if (!replay) {
        external_.active = false;
        external_pointer_ = {};
        ship_preview_.reset();
        if (external_chars_.any()) { text_[0].reset(640, 480); text_[1].reset(external_wide_, 480); }
    }
    const float b = brightness(now_);
    if (!space_view_ || menu_in_flight_ || view_pending()) {
        if (replay) o = take_replay_canvas();
        else {
            o.width = 640; o.height = 480;
            o.data.resize(640 * 480 * 4);
            const auto& pal = view_pending() && status_bar_.on ? loading_pal_ : pal_;
            uint8_t lut[256][4];
            for (size_t i = 0; i < 256; ++i) { const auto c = pal[i]; lut[i][0] = uint8_t(c.r * b); lut[i][1] = uint8_t(c.g * b); lut[i][2] = uint8_t(c.b * b); lut[i][3] = 255; }
            for (size_t i = 0; i < fb_.size(); ++i) std::memcpy(&o.data[i * 4], lut[fb_[i]], 4);
            if (!fb_picture_.empty()) { const auto v = uint8_t(255 * b); note_image(o, fb_picture_ + "@screen", nullptr, 0, 0, 640, 480, {0, 0, 640, 480}, {v, v, v}); }   // logo in the loading screen
        }
    } else {
        if (logbook_.cam >= 0 && size_t(logbook_.cam) < ships_.size() && logbook_.ship >= 0 && size_t(logbook_.ship) < ships_.size())
            o = render_camera_view(ships_[size_t(logbook_.cam)], ships_[size_t(logbook_.ship)], replay);
        else if (auto wc = warp_seqs_.find(player_); wc != warp_seqs_.end() && wc->second.cam >= 0 && size_t(wc->second.cam) < ships_.size() && size_t(player_) < ships_.size())
            o = render_camera_view(ships_[size_t(wc->second.cam)], ships_[size_t(player_)], replay);   // warp 0x5400a0 → 0x525680(external camera)
        else if (player_is_camera())   // view [0x6034dc] = camera (0x525680): picture rectangle 640 × 480 without background, no cockpit (gdb 2026-11-29)
            o = render_camera_view(ships_[size_t(player_)], ships_[size_t(player_)], replay);
        else o = chase_view_ ? render_space(replay) : render_cockpit(replay);
    }
    if (nav_) draw_nav(o);
    if (station_ != Station::None) station_draw(o);
    if (menu_) draw_menu(o);
    // HUD, star field and menu have now moved their state on.
    if (replay) { replay_canvas_ = std::move(o); return {}; }
    if (help_page_) draw_help_page(o);
    if (dialog_.active) draw_dialog(o);
    if (!info_lines_.empty() && info_shown_) draw_info(o);   // window always on top (0x554758) as long as it exists (info_shown_)
    if (console_) draw_console(o);
    if (help_page_ || console_ || credits_on_ || (dialog_.active && (dialog_.image.width > 0 || (movie_ && movie_->img.width > 0)))) ship_preview_.reset();   // field covered
    const int side = (external_.overlay.width - 640) / 2, wide_x = wide_pointer_x_ < 0 ? mx_ + side : wide_pointer_x_;
    if (external_.wide) draw_pointer(external_.overlay, wide_x);
    if (!external_.wide || wide_x - side == mx_) draw_pointer(o, mx_);   // beside the centre only in widescreen
    if (external_chars_.any()) {
        finish_text(text_[0], o, 0, true);
        if (external_.wide) finish_text(text_[1], external_.overlay, 0, true);
    }
    if (external_.active) key_to_alpha(o);
    if (external_.wide) { key_to_alpha(external_.overlay); apply_levels(external_.overlay); }
    apply_levels(o);
    if (credits_on_ && external_.active) for (size_t i = 3; i < o.data.size(); i += 4) o.data[i] = 255;
    if (credits_on_) {   // end credits cover everything
        external_pointer_ = {};
        const size_t first = text_[0].runs.size();
        if (external_chars_.any()) text_[0].cover_all();
        draw_credits(o);
        if (external_chars_.any()) finish_text(text_[0], o, first, false);
    }
    return o;
}

// texts from first on: evaluate the overlap, colours through fade and gamma like the picture
void Engine::finish_text(TextLayer& layer, formats::Rgba& img, size_t first, bool levels) const {
    layer.resolve(img);
    if (!levels || first >= layer.runs.size()) return;
    formats::Rgba c{int(layer.runs.size() - first) * 2, 1, {}};   // colour and background per entry
    for (size_t i = first; i < layer.runs.size(); ++i) {
        const auto &r = layer.runs[i].color, &g = layer.runs[i].fill;
        c.data.insert(c.data.end(), {r.r, r.g, r.b, 255, g.r, g.g, g.b, 255});
    }
    apply_levels(c);
    for (size_t i = first; i < layer.runs.size(); ++i) {
        const uint8_t* p = &c.data[(i - first) * 8];
        layer.runs[i].color = {p[0], p[1], p[2]};
        layer.runs[i].fill = {p[4], p[5], p[6]};
    }
}

void Engine::apply_levels(formats::Rgba& o) const {
    const float b = brightness(now_);
    // brightness fade also in flight: the palette fade 0x424160 covers the whole picture there, 3D view, HUD and box
    // (original under Wine 2026-11-28, end of the log scene: all picture parts dimmed alike, 100 ms frames)
    if (space_view_ && !menu_in_flight_ && !view_pending() && b < 1.f)
        for (size_t i = 0; i + 3 < o.data.size(); i += 4)
            for (int k = 0; k < 3; ++k) o.data[i + size_t(k)] = uint8_t(o.data[i + size_t(k)] * b);
    if (color_fade_) {   // colour fade in the 6 bit palette (0x424160), before the gamma as in the original (0x54e980 → table 0x60b940)
        const ColorFade& f = *color_fade_;
        const uint32_t e = now_ - f.start;
        const int col[3] = {f.r, f.g, f.b};
        for (size_t i = 0; i + 3 < o.data.size(); i += 4)
            for (int k = 0; k < 3; ++k) {
                // standing colour: fadeout (0x424250) fades from the hardware palette, so from it to black
                const int pic = o.data[i + size_t(k)] >> 2, src = f.to_color ? pic : col[k], dst = f.to_color ? int(float(col[k]) * b) : pic;
                const int v = e >= f.len ? dst : src + (dst - src) * int(e) / int(f.len);
                o.data[i + size_t(k)] = uint8_t(v << 2 | v >> 4);
            }
    }
    // gamma (0x46c630: g = (value + 50) · 0.01f → 0x54f350): table over the 6 bit palette, t[i] = i^g truncated, at most 63 (0x54f37c–0x54f3cf),
    // every component of the palette runs through it (0x54f3d3–0x54f3f9). All picture parts depend on the palette (original under Wine 2026-11-17, gamma 1.49:
    // frame, background and buttons follow this table, green 5 → 11, 16 → 62, 17 → 63). Applied here to the output: palette colours are
    // v << 2 | v >> 4, so c >> 2 returns the 6 bit value.
    if (opts_.gamma != 1.0) {
        const double g = opts_.gamma;   // [0x5d0d80], stored by the slider as float (0x46c646), read from options.cfg as %f
        uint8_t lut[256];
        for (int i = 0; i < 256; ++i) {
            const int t = int(std::min(63.0, std::pow(double(i >> 2), g)));
            lut[i] = uint8_t(t << 2 | t >> 4);
        }
        for (size_t i = 0; i + 3 < o.data.size(); i += 4) { o.data[i] = lut[o.data[i]]; o.data[i + 1] = lut[o.data[i + 1]]; o.data[i + 2] = lut[o.data[i + 2]]; }
    }
}

// key colour of the alternative 3D surface → transparent
void Engine::key_to_alpha(formats::Rgba& o) {
    // whole pixels at once, without a branch: the compiler can process several of them together
    uint32_t key = 0, rgb = 0;
    const uint8_t k[4] = {kSceneKey.r, kSceneKey.g, kSceneKey.b, 0}, m[4] = {255, 255, 255, 0};
    std::memcpy(&key, k, 4);
    std::memcpy(&rgb, m, 4);
    for (size_t i = 0, n = o.data.size() / 4; i < n; ++i) {
        uint32_t p;
        std::memcpy(&p, &o.data[i * 4], 4);
        p &= (p & rgb) == key ? rgb : ~0u;
        std::memcpy(&o.data[i * 4], &p, 4);
    }
}

std::string Engine::mission_list(const std::string& file) const {
    const auto raw = read_rel("scripts/" + file);
    std::string out(raw.begin(), raw.end());
    if (expansion_files_.empty() || file == "missions.txt") return out;
    const auto english = read_rel("scripts/missions.txt");   // only the English list of the expansion names its missions
    const std::string all(english.begin(), english.end());
    for (size_t pos = 0; pos < all.size();) {
        const size_t end = std::min(all.find_first_of("\r\n", pos), all.size());
        const std::string line = all.substr(pos, end - pos);
        pos = end + 1;
        if (line.size() > 9 && line.compare(3, 6, "x.int:") == 0 && std::isdigit(static_cast<unsigned char>(line[1])) && is_expansion_mission(std::atoi(line.c_str() + 1))) out += "\r\n" + line;
    }
    return out;
}

Engine::MissionTitle Engine::mission_title() const {
    if (view_pending()) return {.text = {}, .ms = 0, .loading = true};
    if (logbook_.cam < 0 || logbook_.phase > 1 || logbook_.abort || logbook_.script == "m30x.int") return {};   // M30: self created, the list only shows "Create mission"
    constexpr const char* lists[] = {"missions.txt", "miss_fr.txt", "miss_ge.txt", "miss_it.txt", "miss_sp.txt"};   // order of the languages "efgis"
    const std::string text = mission_list(lists[port_language()]);
    for (size_t pos = 0; pos < text.size();) {
        const size_t end = std::min(text.find_first_of("\r\n", pos), text.size());
        const std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (lower(line.substr(0, line.find(':') + 1)) != logbook_.script + ":") continue;
        const std::string name = line.substr(logbook_.script.size() + 1);
        return {name.substr(0, name.find_last_not_of(' ') + 1), now_ - logbook_.t0};
    }
    return {};
}

formats::Rgba Engine::display_ramp() const {
    formats::Rgba r;
    r.width = 64; r.height = 1;
    for (int i = 0; i < 64; ++i) { const uint8_t v = uint8_t(i << 2 | i >> 4); r.data.insert(r.data.end(), {v, v, v, 255}); }
    apply_levels(r);
    return r;
}

void Engine::sync_ev_pause() {
    // the pause 0x440cf0 (menu loop 0x44bed0, help 0x46dca0, dialog loop 0x4079b0, history 0x40acf0, end credits 0x405780) holds the
    // event list (0x410920): info lines 0x416170, submenu 0x439350, hail 0x43a550, repair 0x51baf0, power 0x51144f,
    // life support 0x51dcb0; 0x52ccb0 shifts the repair start and the reload lock,
    // 0x42f990/0x42f9b0 the timed calls of the scripts. The ship messages run on the wall clock (0x510d88) and are not shifted.
    // The message window of mmsaymessage (0x41b5b0 → 0x40b6b0) does not call the pause: in the wait loop 0x40b7cd the picture body keeps
    // running (K77). Only a film with an info line (history ≠ 0) still halts the port without shifting (ev_halted; the original does not wait, approved K77).
    const bool p = menu_ || help_page_ || (dialog_modal() && !dialog_.say) || station_ == Station::History || credits_on_;
    if (p == ev_paused_) return;
    if (p) ev_pause_at_ = now_;
    else {
        const uint32_t d = now_ - ev_pause_at_;
        for (auto& l : info_lines_) l.until += d;
        if (submenu_) submenu_->until += d;
        if (hail_at_) hail_at_ += d;
        repair_next_ += d;
        host_.shift_timed(d);
        if (speech_timer_ && speech_end_ > ev_pause_at_) speech_end_ += d;   // speech timer 0x53f190 through 0x4107d0
        if (!speech_on() && msg_busy_until_ > ev_pause_at_) msg_busy_until_ += d;   // SPEECH off: the queue waits on the same timer
        for (auto& [wh, ws] : warp_seqs_) if (ws.phase == WarpSeq::Delay || ws.phase == WarpSeq::Finish) ws.t0 += d;   // 0x53f945/0x53fb72 through 0x4107d0
        for (auto& sh : ships_) {
            for (auto& t : sh.power_timers) t.due += d;
            if (sh.ls_kind) sh.ls_due += d;
            // 0x52ccb0 per ship: resources +0x328 (also children +0x4c) with flag 0x4 (repair, 0x51dbdc) → start +0x80, with flag 0x10
            // (reload lock 0x51bc84) → start +0x8c; systems +0x320 with flag 1 → start +0x3c, each by the length of the pause
            for (auto& [n, st] : sh.res) if (st.repairing) st.repair_last += double(d);
            for (auto& sy : sh.power.systems) if (sy.repairing) sy.repair_start += double(d);
            for (auto* banks : {&sh.combat.phaser_banks, &sh.combat.photon_banks})
                for (auto& b : *banks) if (b.ready_ms > double(ev_pause_at_) && b.ready_ms < 1e300) b.ready_ms += double(d);
        }
    }
    ev_paused_ = p;
}

// media callback (setdiamediacallback, 0x409450): calls the procedure with the name of the finished message
void Engine::deliver_media_events() {
    while (!media_events_.empty() && media_cb_.s && media_cb_.proc >= 0) {
        const std::string nm = media_events_.front();
        media_events_.pop_front();
        script::Script* const callback_script = media_cb_.s;
        callback_script->call_proc(uint32_t(media_cb_.proc), {callback_script->new_string(nm)});
        // M13X sets the objective Pascal/Planet 5 in the callback for M13SC003. In the
        // current run log this callback arrives, but the objective is then
        // at first missing in the navigation. So we secure the
        // mission specific objective through the same script helper routine.
        if (nm == "M13SC003" && lower(callback_script->name) == "m13x.int" && player_ >= 0 && size_t(player_) < ships_.size() &&
            (ships_[size_t(player_)].warp_name != "Pascal" || ships_[size_t(player_)].warp_planet != 5)) {
            const auto& procs = callback_script->file().procs;
            const auto helper = std::find_if(procs.begin(), procs.end(), [](const script::ProcEntry& proc) {
                return lower(proc.name) == "mysetwarpname";
            });
            if (helper != procs.end()) {
                callback_script->call_proc(uint32_t(std::distance(procs.begin(), helper)),
                    {Cell::integer(to_handle(player_)), callback_script->new_string("Pascal"), Cell::integer(5)});
                log_line("M13X: warp point Pascal ensured after M13SC003.");
            }
        }
    }
}

void Engine::update(uint32_t now_ms) {
    now_ = now_ms;
    // end of dialog (sayrun, 0x4079b0 → 0x407ace) and message window (0x40b6b0 → 0x40b894): without a station (0x61a9e4 == 0) and without warp
    // (ship+0x1cc & 0x8800000) the original rebuilds the view, 0x525690 → 0x50a7c0 (pointer of the region under the mouse, otherwise default.mdf 0)
    if (dialog_was_active_ && !dialog_.active && station_ == Station::None && !nav_ && player_ >= 0 && size_t(player_) < ships_.size() && !warp_running())
        screen_setup_pointer();
    // info line window (info_shown_). Stations first: the wrappers doX remove it on entering and leaving, Science (0x5084c7) and
    // Engineering (0x40d225/0x40e7c9) rebuild it in their setup; Science and library are in the same wrapper doScience (0x53d6f0),
    // changing between the two does not remove it
    if (station_ != info_was_station_) {
        const auto sci = [](Station st) { return st == Station::Science || st == Station::Library; };
        if (!(sci(station_) && sci(info_was_station_))) info_shown_ = false;
        if (station_ == Station::Science || station_ == Station::Engineering) info_shown_ = true;
    }
    if (bool(nav_) != info_was_nav_) info_shown_ = false;   // doNav 0x53d880
    // menu: 0x44bf64 and 0x44c144 depend on the "in mission" remembered on opening ([0x5c3ec8] through 0x4433a0, 0x44bede)
    if (menu_ && !info_was_menu_) info_menu_mission_ = space_view_;
    if (bool(menu_) != info_was_menu_ && info_menu_mission_) info_shown_ = false;
    if (help_page_ != info_was_help_) info_shown_ = false;   // 0x46dcc7 / 0x46e106
    // 0x407aa5 / 0x40b86b: end of dialog after a film or picture ([0x5ba424] ≠ 0), only with a player ship and without an open station (0x53e470 = [0x61a9e0])
    if (dialog_was_active_ && !dialog_.active && dialog_media_ && station_ == Station::None && !nav_ && player_ >= 0 && size_t(player_) < ships_.size())
        info_shown_ = false;
    if (!dialog_.active) dialog_media_ = false;
    dialog_was_active_ = dialog_.active;
    info_was_menu_ = bool(menu_); info_was_help_ = help_page_; info_was_station_ = station_; info_was_nav_ = bool(nav_);
    if (credits_on_) {   // sequence as in the menu (credits_frame, 0x405780)
        if (credits_finished()) { credits_end_ = 0; credits_script_end(); }
        else credits_frame(credits_abort_);
    }
    update_movie();
    sync_ev_pause();
    net_game_tick();
    for (auto& [sc, r] : poll_repeat_)   // 0x44da3a: deadline passed → queue the code again, new deadline
        if (now_ > r.second) { const InputEvent ev = r.first; r.second = now_ + 500; key_event(ev, true); break; }
    poll_joystick();
    while (!ev_halted() && !info_lines_.empty() && now_ >= info_lines_.front().until) { info_lines_.erase(info_lines_.begin()); info_shown_ = true; }   // 0x416270: remove the oldest line, new window (0x4162b4)
    if (!ev_halted() && submenu_ && now_ >= submenu_->until) close_submenu();   // expiry of the submenu (0x439460)
    if (!ev_halted() && hail_at_ && now_ >= hail_at_) { hail_at_ = 0; if (player_ >= 0 && size_t(player_) < ships_.size()) comm_call(); }   // 0x43a5d0: hail after the selection in menu 43
    if (color_fade_ && !color_fade_->to_color && now_ - color_fade_->start >= color_fade_->len) color_fade_.reset();   // fadefromcolor ends at the picture
    // node with a choice: 0x408710 reports the end of the media after the wait, before the choice window is created
    if (dialog_.active && !dialog_.opts.empty() && !dialog_.node_media.empty() && !dialog_waiting_for_film() && !dialog_waiting_for_sound()) dialog_media_end();
    if (dialog_.active && dialog_.opts.empty() && !dialog_waiting_for_film() && !dialog_waiting_for_sound() && !dialog_waiting_for_message() && (!dialog_.node_text || dialog_.node_sound)) {
        dialog_auto();   // sound with a window: also ends with the sound (0x409d6d)
        sync_ev_pause(); // 0x407b4b: the dialog loop lifts the pause (0x440cf0(0) → 0x42f9b0) BEFORE the script continues after sayrun
    }
    if (logbook_.cam >= 0 || logbook_.phase == 3) step_logbook_scene();   // scene loop of docaptainslog (0x432d0d) including the fade in
    // message queue (0x40a9f0 in the picture body, 0x444ea5): play the next message as sound (0x409350), text into the log. It rests only
    // in the sayrun dialog ([0x5ba460], 0x40a9fd) and while a speech sound is running ([0x5ba478], 0x40aa7f), not in the message window (0x40b7cd keeps calling
    // the picture body, K77). The history [0x5d8e6c] only decides about the info line (0x40aadb), not about the sound
    // 0x40a9f0 rests in the pause ([0x5d8fa8] ≠ 0, 0x40aa03); after that first the pending end of sound [0x5d8f60] (0x40aa2d → 0x409450)
    if (!ev_paused_ && !media_deferred_.empty()) { media_done(media_deferred_); media_deferred_.clear(); }
    // 0x408a26: the choice window queries the pointer position in every pass, so an option counts as touched even without mouse movement.
    if (dialog_.active && !dialog_.opts.empty() && mouse_seen_) dialog_hover_update();
    const bool queue_rests = dialog_.active && !(dialog_.say && dialog_.body_runs);
    if (!ev_paused_ && !queue_rests && !msg_queue_.empty() && now_ >= msg_busy_until_ && dialogs_enabled_) {
        const QueuedMsg m = msg_queue_.front();
        msg_queue_.pop_front();
        uint32_t busy = 0;
        const bool snd = play_speech(m.voice, busy);
        msg_busy_until_ = now_ + (speech_on() ? (snd ? std::max<uint32_t>(busy, 500u) : 0u) : busy);   // SPEECH off: timer even without a file (2000 ms)
        log_line("radio (" + m.speaker + "): " + m.text);
        if (history_ != 0 && logbook_.cam < 0) add_info(m.speaker, m.text);   // 0x40aad3–0x40ab50; in the log scene the history is 0 (0x432ca2)
        media_done_after(m.voice, snd, busy);
    }
    for (size_t i = 0; i < media_pending_.size();)   // end of sound: callback 0x4093e0 (status 1) → 0x409450
        if (now_ >= media_pending_[i].at) { if (ev_paused_) media_deferred_ = media_pending_[i].name; else media_done(media_pending_[i].name); media_pending_.erase(media_pending_.begin() + long(i)); } else ++i;
    deliver_media_events();
    if (!media_cb_.s) media_events_.clear();
    if (menu_) menu_tick();
    if (nav_ && !dialog_.active) nav_tick();   // the dialog loop halts the loop of the station
    if (station_ != Station::None && !dialog_.active) station_tick();
    if (player_ >= 0 && !ev_halted()) tick_repairs();
    // the ship tick 0x5228a0 runs only in the picture body 0x444ea0 (call 0x444f3c), which stands still in the modal loops (menu, dialog,
    // log) (in the wait loop of the message window 0x40b7cd it runs, K77): there neither warp flashes nor tractor beam nor ship messages (otherwise a message would talk into a dialog film)
    const bool modal = menu_ || help_page_ || station_ == Station::History || dialog_halts_sim();
    if (player_ >= 0 && !modal) tick_warp_flashes();   // 0x522926 in the ship tick 0x5228a0
    if (player_ >= 0 && !modal) step_tractor_beams();  // 0x52292b
    if (player_ >= 0 && !modal) tick_ship_msgs();   // 0x522930: end of the ship tick
    if (!ev_halted()) tick_power_timers();
    // Menu loop and dialog loop (0x408640) of the original are modal: the game stands still. The message loop 0x40b7cd does not (K77). The window of the
    // log scene does not either: docaptainslog only shows it (0x40b570) and continues in its own loop 0x432d0d (fly-by)
    // navigation and bridge stations (loops 0x4541f0, 0x413570, 0x5077d0/0x43d9e0, 0x403120, 0x40c410/0x40e600) fetch events through
    // 0x53d670 → 0x550cc0, which calls the callback list [0x60c8c0] and thus the picture body 0x444ea0 (registered 0x444e00): the flight
    // keeps running there. The log (0x40acf0) sets the pause 0x440cf0 and stands still.
    if (!menu_) step_warp(!modal);   // warp sequence 0x53f790 … 0x540010
    if (modal) {
        flight_last_ms_ = now_ms;
        frame_last_ms_ = now_ms;
    } else {
        const bool active = space_view_ && player_ >= 0 && size_t(player_) < ships_.size();
        const int frame_ms = active && now_ms > frame_last_ms_ ? int(now_ms - frame_last_ms_) : 0;
        frame_last_ms_ = now_ms;
        step_flight_ticks(now_ms);
        if (active && !dialog_halts_sim()) {
            step_debris(frame_ms);      // 0x444f41 → 0x468880 / 0x468720 in frame time
            step_particles(frame_ms);   // 0x444f5f → 0x4703d0 in frame time
        }
    }
    if (player_ >= 0) combat_music_.tick(now_ms, music_, player_, combat_music_delay_, [this](int i) { return ship_health(i); });
    // 0x444ea0 → 0x42f6a0: per pass of the event loop 10 instructions per script ([0x5c1874]), then the timed and conditional calls 0x42f6f0,
    // these only with pause counter [0x5f82b0] = 0 (0x42f6ff). The loop runs unthrottled in the original (drawing only from 10 ms on,
    // 0x444f28), in the port therefore several passes per tick until nothing runs any more.
    for (int pass = 0; pass < 200; ++pass) {
        const uint64_t ran = host_.tick(10);
        sync_ev_pause();
        const bool started = !ev_halted() && host_.poll();
        if (!ran && !started) break;
    }
}

} // namespace sfa::engine
