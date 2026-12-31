// Script commands dialogs: texts, options, messages, log, info lines (billboards)
#include "game/ai_steer.hpp"
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"

namespace sfa::engine {

bool Engine::ops_dialog(Script& s, const OpInfo& o, const std::string& n) {
    // docaptainslog(ship, speaker, text, sound, seconds, reference, distance) – 0x421ea0 → 0x432ad0: external camera flies around the ship
    // (view = camera), message through 0x40b570 (window only without sound or with subtitles, y 320); ends by ESC/space,
    // end of the media or after max(seconds, 20) s; then view and player = ship (0x525680).
    // Proven (gdb 2026-11-18, M01: reference starbase R 371.98, ship R 60.14, distance 3000 → z 22195.9, target 26195.9):
    // 0x432b3d–0x432be9: position = reference − (0, 0, 2·R_reference + R_ship + distance + 4000), without reference its own; both rotations identity
    // (0x57b1e0 on +0x68/+0x44, looking towards +z); 0x482f70: AI command "goto" (plan 3, [+0x40c]) to the point 4000 further ahead.
    // 0x432ca0/0x432fe2: history 0 during the scene (no info line), 1 afterwards.
    // goto approach: GoToPlan through step_ai_goto, camera flight: CameraFollowPlan through step_camera_follow (game/ai_steer). Not implemented: halt 0x5286b0 (0x432db5).
    if (n == "docaptainslog") {
        const double dist = numd(s.pop());
        const int ref = poph(s);
        const int secs = std::max(20, int(popi(s)));
        std::string voice = pops(s); std::string text = pops(s); std::string speaker = pops(s);
        const int h = poph(s);
        if (h >= 0 && size_t(h) < ships_.size()) {
            player_ = h;
            ShipInst& me = ships_[size_t(h)];
            if (ref >= 0 && size_t(ref) < ships_.size() && ref != h) {
                const ShipInst& r = ships_[size_t(ref)];
                me.flight.pos = {r.flight.pos[0], r.flight.pos[1], r.flight.pos[2] - (2.0 * double(r.radius) - r.grown + double(me.radius) + dist) - 4000.0};   // grown: distance from the hull as in the original
            } else me.flight.pos[2] -= 4000.0;
            me.flight.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            // 0x432bee–0x432bf6 → 0x482f70: goto to the point 4000 further ahead (measured 26195.9), 0x482f70 reads the target as float, plan anew (rule+0x2c = 0)
            me.ai_goto.on = true;
            me.ai_goto.last_dir = {0, 0, 0};
            me.ai_goto.target = {double(float(me.flight.pos[0])), double(float(me.flight.pos[1])), double(float(me.flight.pos[2] + 4000.0))};
            // 0x432bff–0x432c94: external camera (0x432520 "External Camera") with +0x2f4 = 200; random 0x454090: y = r1 % (4·ftol R) − 2·ftol R,
            // x = ±2·ftol R · 2 (r2 & 1 → +); 0x482c70(ship; x, y, 2000) places it, 0x482ba0(ship, 200, π/10) gives it the follow plan.
            // gdb M01: (240, −9, 2000), camera at position + (240, −9, 2000), looking at the ship.
            const int ci = camera_index();
            ShipInst& ship = ships_[size_t(h)];
            ShipInst& cam = ships_[size_t(ci)];
            cam.cam_max_speed = 200.f;
            auto rnd = [&]() { script_rand_ = script_rand_ * 0x41C64E6Du + 0x3039u; return int((script_rand_ & 0x7fff0000u) >> 16); };   // 0x454090
            const int r2x = 2 * int(ship.radius);   // ftol truncates (0x596b58)
            const int y = rnd() % (2 * r2x) - r2x;
            const int sgn = (rnd() & 1) ? 1 : -1;
            const game::Vec3 off{double(sgn * r2x) * 2.0, double(y), 2000.0};
            const game::Vec3 w = game::mat_vec(ship.flight.rot, off);
            const game::Vec3 q{ship.flight.pos[0] + w[0], ship.flight.pos[1] + w[1], ship.flight.pos[2] + w[2]};
            game::Vec3 dir{ship.flight.pos[0] - q[0], ship.flight.pos[1] - q[1], ship.flight.pos[2] - q[2]};
            const double dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            if (dl > 0) for (auto& c : dir) c /= dl;
            cam.system = ship.system;
            game::place_camera(cam.flight, &ship.flight, q, dir, 1.0 / game::kTicksPerSecond);   // 0x4c95e0(camera, ship, Q, direction)
            cam.cam_follow = {};
            cam.cam_follow.on = true;
            cam.cam_follow.target = h;
            logbook_ = {};
            view_open_ = true;
            logbook_.cam = ci; logbook_.ship = h;   // 0x525680(camera): view = camera until the end of the scene
            // 0x432c9b: 0x424290(0) at once to the picture palette 0x5d0d98; lifts the fadeout(0) of doLog (M01X 0x0090b6)
            fade_from_ = fade_to_ = 1.f; fade_start_ = now_; fade_len_ = 0; color_fade_.reset();
        } else s.fail("docaptainslog: couldn't find player ship");   // 0x4220e4 through 0x429720: abort
        const int old_to = msg_timeout_s_;
        msg_timeout_s_ = secs;
        history_ = 0;
        say_message(&s, speaker, text, voice);
        if (logbook_.cam >= 0) {
            // 0x432ccc–0x432d06: medium (0x40b560), start time, limit seconds · 1000; the scene waits itself (loop 0x432d0d),
            // so the message window does not release the script
            logbook_.media = speech_on() && !voice.empty() && !sound_path(lower(voice)).empty();
            logbook_.media_until = logbook_.media ? now_ + sound_ms(voice) : 0;
            logbook_.t0 = now_;
            logbook_.script = lower(s.name);
            logbook_.limit = uint32_t(secs) * 1000u;
            logbook_.window = dialog_.active && dialog_.message;
            if (dialog_.active && dialog_.waiter == &s) dialog_.waiter = nullptr;
            logbook_.waiter = &s;
            s.block(true);
        }
        history_ = 1;
        if (dialog_.message) dialog_.message_y = 0x140;   // 0x432cb7: message window for the scene at y 320 (0x40a380 → [0x5d8f58]), 0 at the end (0x432ffe)
        msg_timeout_s_ = old_to;
        log_line("log: " + text);
        return true;
    }
    if (n == "billboardinsert") {   // (name, text): new line, default colour 2, at most 12 lines (FUN_0045e370)
        std::string text = pops(s), name = pops(s);
        if (billboards_.size() < 11) billboards_.push_back({name, text, 2});
        return true;
    }
    if (n == "billboardupdate") {
        std::string text = pops(s), name = pops(s);
        for (auto& b : billboards_) if (b.name == name) b.text = text;
        return true;
    }
    if (n == "billboardcolor") {   // colour index 0..11 (0 = invisible)
        int c = popi(s); std::string name = pops(s);
        for (auto& b : billboards_) if (b.name == name) b.color = c;
        return true;
    }
    if (n == "billboarddelete") {   // (name) or 0 = all
        auto v = s.pop();
        if ((v.t & 0xF7FF) == script::T_STR) { std::string name = s.to_string(v); billboards_.erase(std::remove_if(billboards_.begin(), billboards_.end(), [&](const Billboard& b) { return b.name == name; }), billboards_.end()); }
        else billboards_.clear();
        return true;
    }
    if (n == "stringsget") {   // (file, no) 0x422940 → 0x5383e0: text or, if there is none (warning in the log), the integer 0
        int idx = popi(s); std::string f = pops(s);
        const auto& db = strings(f);
        if (idx < 0 || size_t(idx) >= db.strings.size()) { log_line("op_stringsGet: WARNING no string " + std::to_string(idx) + " in " + f); s.push(Cell::integer(0)); }
        else s.push(s.new_string(db.strings[size_t(idx)]));
        return true;
    }
    if (n == "saystart" || n == "saystart_ex") {
        if (o.args) popi(s);
        dialog_ = Dialog{};
        if (!font_loaded_) { auto b = read_rel("font3.aaf"); if (!b.empty()) { font_dialog_ = formats::read_aaf(b); font_loaded_ = true; } }
        return true;
    }
    if (n == "mmsayoptionx") {   // (node name or 0 for the root, text, film): answer of the node with film; following mmsayoption calls belong to it
        std::string movie = pops(s); const Cell tc = s.pop(); Cell nc = s.pop();
        const std::string text = (tc.t & 0xF7FF) == script::T_STR ? s.to_string(tc) : std::string();   // number (0) = no text: without speaker and text 0x406a20 builds no window
        std::string name = (nc.t & 0xF7FF) == script::T_STR ? lower(s.to_string(nc)) : std::string();
        // 0x40b9b0 appends every node, also a second one without a name (M26X BeamDownDia): it does not overwrite the root and is
        // reachable through no option (0x40a239: target 0 → end; target "g1" does not find it, 0x40a2ba). Only during the setup before sayrun.
        if (name.empty() && !dialog_.run && dialog_.has_first_node && dialog_.first_node.empty())
            name = "\x01" + std::to_string(dialog_.nodes.size());
        dialog_.building = name;
        if (!dialog_.has_first_node) { dialog_.has_first_node = true; dialog_.first_node = name; }
        if (name.empty()) { dialog_.title = text; dialog_.movie = movie; dialog_.speaker = say_title_; }
        else { auto& nd = dialog_.nodes[name]; nd.title = text; nd.movie = movie; nd.speaker = say_title_; nd.opts.clear(); }
        return true;
    }
    if (n == "mmsayoption" || n == "mmsayoptscored") {    // (text, procedure or node name, [rating,] sound track)
        DialogOpt op; op.media = pops(s);
        if (n == "mmsayoptscored") op.score = int(popi(s));   // rating → option +0x34 (0x41babe → 0x40c160); on the choice 0x40a172 calls the callback 0x424130: [0x61b1a4] += rating (Engine::dialog_choose)
        { Cell pc = s.pop(); if ((pc.t & 0xF7FF) == script::T_STR) op.node = lower(s.to_string(pc)); else op.proc = int32_t(pc.v); }
        op.text = pops(s); op.owner = &s; if (font_id_ > 0) op.font = font_id_;
        if (dialog_.building.empty()) dialog_.opts.push_back(std::move(op)); else dialog_.nodes[dialog_.building].opts.push_back(std::move(op));
        return true;
    }
    if (n == "mmqmessage") {   // 0x422820 → 0x40a920: (speaker, text, sound) into the queue; the script keeps running
        std::string voice = pops(s); std::string text = pops(s); std::string speaker = pops(s);
        if (!dialogs_enabled_) media_done(voice);   // 0x40a9c0: dialog system off → the media callback at once
        else msg_queue_.push_back({speaker, text, voice});
        return true;
    }
    if (n == "saymsgtimeout") { msg_timeout_s_ = popi(s); return true; }   // 0x426b83: timeout of the message windows in seconds
    if (n == "mmsaymessage") {   // (speaker, text, name) → say_message
        std::string voice = pops(s); std::string text = pops(s); std::string speaker = pops(s);
        say_message(&s, speaker, text, voice);
        return true;
    }
    if (n == "saygoto") { const Cell c = s.pop(); dialog_.pending_goto = (c.t & 0xF7FF) == script::T_STR ? lower(s.to_string(c)) : dialog_.first_node; return true; }   // 0x426850 → 0x406da0: jump to the named node (_stricmp) or 0 → node 0 (0x406d70)
    if (n == "sayrun") {
        if (!dialogs_enabled_) { dialog_ = Dialog{}; return true; }   // 0x407620: dialog system off → result −1, nothing is shown
        // 0x42673a → 0x4076e8: saystart sets start node 0, sayrun starts at the first created node (even if named)
        const bool has_start = dialog_.has_first_node
            ? (dialog_.first_node.empty()
                ? (!dialog_.opts.empty() || !dialog_.movie.empty() || !dialog_.title.empty() || !dialog_.speaker.empty())
                : dialog_.nodes.count(dialog_.first_node) != 0)
            : (!dialog_.opts.empty() || !dialog_.movie.empty());
        dialog_.active = has_start;
        if (dialog_.active) { cut_speech(); movie_.reset(); dialog_.run = true; dialog_.waiter = &s; dialog_.owner = &s; dialog_enter(dialog_.first_node); s.block(true); }   // 0x407a00–0x407a10: end the running radio sound
        return true;
    }
    if (n == "setdiamediacallback") { media_cb_ = {&s, popi(s)}; return true; }
    if (n == "sayreply") {   // (title, text) 0x426b90 → 0x407530: modal loop inside the command, the game stands still
        // text window 0x406a20 like the message window (0x40b5e8: title = speaker, y −1, font [0x5d8f48]), but without medium,
        // info line, dialog switch and "grnd" substitute. End: space/ESC (0x407600), click in the window (0x556070) or
        // (now − start)/1000 > saymsgtimeout (0x40757a–0x40758e). 0x407530 always returns 0, "Error setting option." is unreachable.
        auto str = [&](const Cell& c) { return (c.t & 0xF7FF) == script::T_STR ? s.to_string(c) : std::string(); };   // otherwise pointer 0 (0x426c08, 0x426c18)
        const std::string text = str(s.pop()); const std::string title = str(s.pop());
        if (text.empty() && title.empty()) return true;   // 0x406a20 builds no window → no waiting (0x407567)
        if (!font_loaded_) { auto b = read_rel("font3.aaf"); if (!b.empty()) { font_dialog_ = formats::read_aaf(b); font_loaded_ = true; } }
        dialog_ = Dialog{};
        dialog_.speaker = title; dialog_.title = text; dialog_.message = true; dialog_.reply = true;
        dialog_.msg_until = msg_timeout_s_ > 0 ? now_ + uint32_t(msg_timeout_s_ + 1) * 1000u : 0;
        dialog_.active = true; dialog_.say = true; dialog_.waiter = &s; dialog_.owner = &s; s.block(true);
        log_line("confirmation (" + title + "): " + text);
        return true;
    }
    if (n == "unk_816b") { msg_queue_.clear(); return true; }   // 0x422a50 → 0x40a870: empty the message queue (0x5d900c)
    if (n == "saysettitle") { const Cell c = s.pop(); say_title_ = (c.t & 0xF7FF) == script::T_STR ? s.to_string(c) : std::string(); return true; }   // number (0) = no speaker (pointer 0, 0x406a20)   // 0x4267e0 → 0x406e50 (0x5d8e44), copied to +0 when the node is built (0x407110); shown as speaker of the text window (0x409cbf → 0x406a20)
    return false;
}

} // namespace sfa::engine
