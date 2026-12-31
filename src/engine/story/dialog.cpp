// Dialogs and messages: sequence (nodes, choice, waiting for films)
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/textlayout.hpp"

namespace sfa::engine {

// mmsaymessage (0x41b5b0 → 0x40b6b0): film → film message (full screen, the game stands still);
// otherwise sound (0x40b570) and message window "speaker: text" (0x406a20). Without subtitles (0x5ba464 & 2) with sound: no window,
// the script keeps running at once. Window: ends with the sound, by click/key or without sound after saymsgtimeout seconds.
void Engine::say_message(script::Script* s, const std::string& speaker, std::string text, const std::string& voice) {
    if (!dialogs_enabled_) { media_done(voice); return; }   // 0x40b6c5: dialog system off → only the media callback
    const int info = history_ != 0 ? add_info(speaker, text) : 0;   // 0x40b74f–0x40b766: with history ≠ 0 as info line (text as passed)
    if (!font_loaded_) { auto b = read_rel("font3.aaf"); if (!b.empty()) { font_dialog_ = formats::read_aaf(b); font_loaded_ = true; } }
    dialog_ = Dialog{};
    auto wait = [&] { dialog_.active = true; dialog_.say = true; dialog_.body_runs = info == 0; dialog_.waiter = s; dialog_.owner = s; if (s) s->block(true); };
    if (lower(voice).size() > 3 && !movie_files(voice).path.empty()) {
        dialog_.movie = voice;
        dialog_.media_name = voice;
        wait();
        log_line("film message (" + speaker + "): " + voice);
        return;
    }
    const bool has_voice = !voice.empty() && lower(voice) != "empty";
    if (info > 0) {
        // 0x40b74f–0x40b81b: info line shown → only the medium now (0x409040), no window, no waiting; without speech
        // ([0x5ba478] = 0) the media callback at once (0x409450)
        uint32_t busy = 0;
        const bool sound = has_voice && play_speech(voice, busy);
        if (sound) msg_busy_until_ = std::max(msg_busy_until_, now_ + busy);
        log_line("message (" + speaker + ", info line): " + text);
        media_done_after(voice, sound, busy);   // with sound only at its end (callback 0x4093e0)
        return;
    }
    if (lower(text) == "grnd" || lower(text) == "empty") {   // the text is in the subtitle file
        text.clear();
        for (const auto& [frame, t] : load_subtitles(voice)) { (void)frame; if (!t.empty()) text += (text.empty() ? "" : " ") + t; }
    }
    uint32_t busy = 0;
    const bool sound = has_voice && play_speech(voice, busy);
    // speech through 0x409040 case 1 → 0x409300 → 0x409350 with [0x5ba478]: the queue (0x40a9f0) waits until it ends
    if (sound) msg_busy_until_ = std::max(msg_busy_until_, now_ + busy);
    if (sound && !subtitles_on()) { log_line("message (" + speaker + ", sound only): " + voice); media_done_after(voice, sound, busy); return; }
    dialog_.title = text;
    dialog_.speaker = speaker;
    dialog_.message_y = 0;
    dialog_.message = true;
    dialog_.media_name = voice;
    // SPEECH off: no handle, [0x5d8f40] = 0 (0x4093ce), 0x409d00 never reports the end (0x409d6d) → window until click/key; time limit only without sound (0x40b7dd)
    const uint32_t dur = sound && speech_on() ? sound_ms(voice) : 0;
    dialog_.media_sound = dur != 0;
    dialog_.msg_until = dur ? now_ + dur : (!sound && msg_timeout_s_ > 0 ? now_ + uint32_t(msg_timeout_s_) * 1000u : 0);
    wait();
    log_line("message (" + speaker + "): " + text);
}

// enter a node: take over answer/film/options; "empty" options are hidden and chosen automatically after the film
void Engine::dialog_enter(const std::string& node) {
    dialog_media_end();
    dialog_.entered = true;
    if (!node.empty()) {
        const auto it = dialog_.nodes.find(lower(node));
        if (it == dialog_.nodes.end()) { dialog_.opts.clear(); dialog_.title.clear(); dialog_.movie.clear(); }
        else { dialog_.title = it->second.title; dialog_.movie = it->second.movie; dialog_.speaker = it->second.speaker; dialog_.opts = it->second.opts; }
    }
    dialog_.hover = -1; dialog_.has_auto = false;
    if (lower(dialog_.title) == "empty") dialog_.title.clear();
    if (lower(dialog_.movie) == "empty") dialog_.movie.clear();
    std::vector<DialogOpt> shown;
    for (auto& o : dialog_.opts) {
        if (lower(o.text) == "empty" || lower(o.text).rfind("forwarding", 0) == 0) { if (!dialog_.has_auto) { dialog_.has_auto = true; dialog_.auto_opt = o; } }
        else shown.push_back(o);
    }
    // exactly one option (visible or not): no choice window, it is chosen itself after the waiting (0x4086af ≤ 1 → 0x408740)
    if (dialog_.opts.size() == 1 && shown.size() == 1) { dialog_.has_auto = true; dialog_.auto_opt = shown[0]; shown.clear(); }
    // media kind (0x407e10): film, otherwise sound (%s.msf), otherwise none. Without a medium 0x409bf0 builds the text window "speaker: text" (0x406a20),
    // unless the node is skipped silently: exactly one option, and it leads to a node (0x407c73–0x407d38).
    const bool film = !dialog_.movie.empty() && !movie_files(dialog_.movie).path.empty();
    const bool sound = !dialog_.movie.empty() && !film && !sound_path(lower(dialog_.movie)).empty();
    // media kind 3 (0x407e10: "%s.gfx" loadable): GFX/<name>.PCX, e.g. romulan in M22
    const bool gfx = !dialog_.movie.empty() && !film && !sound && !find("gfx/" + lower(dialog_.movie) + ".pcx").empty();
    const bool no_media = !film && !sound && !gfx;
    dialog_.node_media = no_media ? std::string() : dialog_.movie;   // 0x409040: the name is only remembered for media kinds 1–3 ([0x5d8f44])
    const bool skipped = dialog_.opts.size() == 1 && !dialog_.opts[0].node.empty();
    // media kind 1 (0x409bf0 → 0x409040 case 1 → 0x409300): sound on the speech channel; window only with subtitles (0x409c4d–0x409c5d),
    // end after 0x409d00: end of the sound, space/ESC (0x407600) or with a window a click into it (0x409d22–0x409d64)
    dialog_.node_sound = sound;
    dialog_.sound_until = 0;
    if (sound) {
        uint32_t busy = 0;
        const bool played = play_speech(dialog_.movie, busy);
        const uint32_t dur = played && speech_on() ? sound_ms(dialog_.movie) : 0;
        dialog_.sound_until = !speech_on() ? 0 : now_ + dur;   // SPEECH off: end never reported (as mmsaymessage); without a file/length at once
        log_line("sound of the node: " + dialog_.movie);
    }
    // media kind 3 (0x409490): the first medium of the dialog ([0x5ba424] = 0) stores the palette (0x54fec0) and lifts colour fades
    // (0x5424f0(1, 1, 1)); then colour system from the picture palette without protection mask (0x406990 → 0x54f430, EDX = 0), picture raw 640×480 opaque
    // (0x544c10). No text window (0x409bf0: kind 3 builds none), 0x409d00 reports the end at once (0x409d99).
    dialog_.node_gfx = gfx;
    if (gfx) {
        if (!film_pal_) {
            if (pal_stack_.size() < 16) pal_stack_.push_back({pal_, pal_tables_, pal_valid_});
            film_pal_ = true;
            color_fade_.reset(); fade_from_ = fade_to_ = 1.f; fade_len_ = 0;
        }
        dialog_.image = formats::read_pcx(load_asset("gfx", dialog_.movie, ".pcx"));
        dialog_.image_name = dialog_.movie;
        if (dialog_.image.width > 0) { info_shown_ = false; dialog_media_ = true; leave_outside_view(); }   // 0x40951f, 0x40953d
        formats::GamePalette base; base.palette = pal_; base.tables = pal_tables_;
        formats::GamePalette g = formats::derive_palette_tables(dialog_.image.palette, &base);
        pal_ = g.palette; pal_tables_ = std::move(g.tables); pal_valid_ = g.valid; ++pal_gen_;
        log_line("picture of the node: " + dialog_.movie);
    }
    // the title (saysettitle, node +0) is the speaker: 0x409cbf passes it with the text (+8) to 0x406a20, which only builds no window without both (0x406a5b–0x406a61)
    dialog_.node_text = (no_media ? !skipped : sound && subtitles_on()) && (!dialog_.title.empty() || !dialog_.speaker.empty());
    if (dialog_.node_text) log_line("text window: " + (dialog_.speaker.empty() ? dialog_.title : dialog_.speaker + ": " + dialog_.title));
    dialog_.opts = std::move(shown);
}

// waits while the film of the node is running or not yet loaded (otherwise the node would be "without a film" for one tick and a
// choice or the advance would come before the film); a missing film (film_missing_) does not wait.
bool Engine::dialog_film_loading() const {
    return !dialog_.movie.empty() && !dialog_.node_sound && !dialog_.node_gfx && film_missing_ != lower(dialog_.movie) && (!movie_ || movie_->name != dialog_.movie);
}

bool Engine::dialog_waiting_for_film() const {
    if (dialog_.movie.empty() || dialog_.node_sound || dialog_.node_gfx || film_missing_ == lower(dialog_.movie)) return false;
    return !movie_ || movie_->name != dialog_.movie || !movie_->done;
}

// node with a choice (0x4086af, more than one option): the original waits in 0x408763–0x40878f until the film ends (0x409d00 → 0x451a20)
// or space/ESC arrives (0x407600, only 0x20/0x1b; the mouse is not polled there), halts the film (0x409e10) and only then builds
// the choice window (0x406c40 at 0x40899a, painter 0x409960). Wine 2026-11-17: film without window, window above the last frame.
bool Engine::dialog_options_pending() const { return dialog_.active && !dialog_.opts.empty() && dialog_waiting_for_film(); }

void Engine::dialog_skip_film() {
    if (!movie_) { cut_speech(); return; }
    movie_->done = true;   // the last frame stays
    cut_film_sound();
    cut_speech();          // 0x409e10, media kind 1: end the speech
}

// dialog run (0x408710, 0x40a089, 0x408f07): after waiting for the medium of the node 0x409e10 (halt), then 0x409e90: with a remembered
// name ([0x5d8f44]) media callback 0x409450 (setdiamediacallback), release the name. Scripts recognise single nodes this way, e.g. M19X DiaCallback
// "M19CO006" after the film of the outpost destruction (outpostdistress) → objective 4 and warp destination s1423.
void Engine::dialog_media_end() {
    if (dialog_.node_media.empty()) return;
    media_done(dialog_.node_media);
    dialog_.node_media.clear();
}

void Engine::dialog_auto() {
    if (!dialog_.active || !dialog_.opts.empty()) return;
    dialog_media_end();
    if (dialog_.has_auto) { DialogOpt o = dialog_.auto_opt; dialog_.has_auto = false; dialog_choose(o); }
    else { dialog_.active = false; script::Script* w = dialog_.waiter;
        // A message with window and sound reports its end twice: first the sound (end callback 0x4093e0, also on halting: 0x530ea0 → 0x530ed7),
        // then 0x409e90 with [0x5d8f44]. Runtime: M05CA000 and M06CA000 twice each in the log of the original.
        if (dialog_.media_sound) { dialog_.media_sound = false; media_done(dialog_.media_name); }
        media_done(dialog_.media_name); dialog_.media_name.clear(); dialog_.movie.clear(); dialog_.title.clear(); if (w) w->block(false); }
}

void Engine::dialog_pick(int index) {
    if (!dialog_.active || dialog_options_pending() || index < 0 || size_t(index) >= dialog_.opts.size()) return;
    // click path 0x408f4c → 0x408fd0: film and dialog speech [0x5ba478] off, so also the sound track of the hovered option (Wine 2026-12-14,
    // M22 Tenek: M22CA009, 2.43 s, started on hovering, off at the latest 200 ms after the click, speech handle [0x607150] = 0). The
    // automatic advance (dialog_auto) does not go through this path.
    cut_speech();
    const DialogOpt o = dialog_.opts[size_t(index)];   // copy: dialog_choose empties dialog_.opts and keeps reading the option afterwards
    dialog_choose(o);
}

void Engine::dialog_choose(const DialogOpt& o) {
    dialog_media_end();
    script::Script* w = dialog_.waiter;
    log_line("dialog: chose " + o.text + (!o.node.empty() ? " -> node " + o.node : o.owner && o.proc >= 0 && size_t(o.proc) < o.owner->file().procs.size() ? " -> " + o.owner->name + ":" + o.owner->file().procs[size_t(o.proc)].name : ""));
    if (std::getenv("SFA_LIVE")) std::fprintf(stderr, "%s\n", log_.back().c_str());
    if (!o.media.empty() && lower(o.media) != "empty") {
        // 0x408f2a: the original only remembers the name ([0x5d8e90], variants of the answer films) and plays no sound here;
        // the sound track runs when hovering over the option (Engine::mouse_move, 0x408cca)
        if (o.media.size() >= 3 && std::isdigit(static_cast<unsigned char>(o.media.back()))) last_pick_ = std::atoi(o.media.c_str() + o.media.size() - 3);   // "G02CA005" → 5
    }
    if (o.score != 0) score_ += o.score;   // 0x40a169: before branching by node/procedure (+0x28) callback 0x424130, [0x61b1a4] += option+0x34
    if (!o.node.empty() && dialog_.nodes.count(o.node)) { dialog_enter(o.node); movie_.reset(); return; }
    if (!o.node.empty()) {   // 0x40a241–0x40a2ba: no node of this name → return 1, the dialog ends (M26X BeamDownDia "g1")
        log_line("dialog: target node missing: " + o.node);
        dialog_.opts.clear(); dialog_.title.clear(); dialog_.movie.clear();
        dialog_.active = false;
        if (w) w->block(false);
        return;
    }
    // empty the page; the procedure of the option may create a new answer/options (nested dialog)
    dialog_.opts.clear();
    dialog_.title.clear();
    dialog_.movie.clear();
    dialog_.hover = -1;
    dialog_.building.clear();
    dialog_.pending_goto.clear();
    dialog_.entered = false;
    if (o.proc >= 0) { if (script::Script* os = o.owner ? o.owner : w) os->call_sync(uint32_t(o.proc)); }
    if (dialog_.entered && dialog_.active) return;   // the procedure has started a new dialog by sayrun
    if (!dialog_.pending_goto.empty()) {   // the procedure jumped into the tree by saygoto
        const std::string g = dialog_.pending_goto;
        dialog_.pending_goto.clear();
        if (dialog_.nodes.count(g)) { dialog_enter(g); movie_.reset(); return; }
    }
    if (!dialog_.title.empty() || !dialog_.opts.empty() || !dialog_.movie.empty()) {
        dialog_enter("");
        return;
    }
    dialog_.active = false;
    if (w) w->block(false);
}

int Engine::add_info(const std::string& speaker, const std::string& text) {
    if (opts_.sound_flags & 0x10) return 0;   // 0x40b4e3: bit 0x10 of [0x5ba464] set → no info line
    const std::string msg = speaker + ":  " + text;   // "%s:  %s" (0x5ba5a4)
    const uint32_t dur = uint32_t(opts_.info_seconds * 1000.0 + 0.5);   // [0x5f6fb0] (0x416650: seconds · 1000)
    int n = 0;
    for (const std::string& l : wrap_text(msg, 0x203, [&](const std::string& t) { return text_width(100, t); })) {
        info_lines_.push_back({l, ev_due(dur), n > 0});
        if (info_lines_.size() > 3) info_lines_.erase(info_lines_.begin());   // 0x416460: at most [0x5f6fa0] = 3 visible lines (0x40a621)
        history_log_.push_back(l);   // 0x40b535 → 0x416370: every wrapped line into the history; 0x4163d0 deletes the oldest at 100 ≤ count → at most 99
        if (history_log_.size() >= 100) history_log_.erase(history_log_.begin());
        ++n;
    }
    if (n) info_shown_ = true;   // callers build the window anew if lines arose (0x40ab62, 0x40b778)
    return n;   // 0x416510: number of lines
}

} // namespace sfa::engine
