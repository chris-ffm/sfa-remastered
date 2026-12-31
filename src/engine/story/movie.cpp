// Films: files, subtitles, playback
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"

namespace sfa::engine {

Engine::MovieFiles Engine::movie_files(const std::string& name) const {
    const std::string n = lower(name);
    MovieFiles r;
    if (n.size() < 4) return r;
    const std::string base = "movies/" + n.substr(0, 3) + "/" + n;
    if (r.path = find(base + ".mve"); !r.path.empty()) { r.sub_ext = "gve"; return r; }
    auto variant = [&](int k) {
        char b[16];
        std::snprintf(b, sizeof b, ".%03d", k);
        std::string pth = find(base + b);
        if (pth.empty()) return false;
        r.path = pth;
        std::snprintf(b, sizeof b, "g%02d", k);
        r.sub_ext = b;
        return true;
    };
    if (last_pick_ >= 0 && variant(last_pick_)) return r;
    for (int k = 0; k < 100; ++k) if (variant(k)) return r;   // no matching variant: the first one present
    return r;
}

std::vector<std::pair<int, std::string>> Engine::load_subtitles(const std::string& movie) const {
    std::vector<std::pair<int, std::string>> out;
    const std::string n = lower(movie);
    if (n.size() < 3) return out;
    const MovieFiles mf = movie_files(movie);
    if (mf.path.empty()) return out;
    const std::string path = find("movies/" + n.substr(0, 3) + "/" + n + "." + mf.sub_ext);
    if (path.empty()) return out;
    std::string txt;
    try { const auto b = formats::read_file(path); txt.assign(b.begin(), b.end()); } catch (...) { return out; }
    for (size_t pos = 0; pos < txt.size();) {   // CP1252 lines "<frame>:<text>" (CRLF); a text can come several times in parts
        size_t nl = txt.find('\n', pos);
        if (nl == std::string::npos) nl = txt.size();
        std::string line = txt.substr(pos, nl - pos);
        pos = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == '\x1a')) line.pop_back();
        const size_t colon = line.find(':');
        if (colon == std::string::npos || colon == 0 || colon > 6) continue;
        bool num = true;
        for (size_t i = 0; i < colon; ++i) num = num && std::isdigit(static_cast<unsigned char>(line[i]));
        if (!num) continue;
        std::string t = line.substr(colon + 1);
        while (!t.empty() && t.front() == ' ') t.erase(t.begin());
        // spaces at the end of a line stay: the original measures them when centring (picture evidence M01IN100, line 156 ends in ' ',
        // text in the original 3 px further left)
        out.emplace_back(std::atoi(line.c_str()), std::move(t));
    }
    return out;
}

// picture and sound of a film run in the same MVE player in the original and end together (abort by key/click, moviestop 0x450d10).
// The port queues the sound as a whole at the start; if the film ends earlier, cut_sound("film") stops the film track.
void Engine::cut_film_sound() {
    if (!film_sound_) return;
    film_sound_ = false;
    cut_sound("film");
}

void Engine::update_movie() {
    if (film_pal_ && !dialog_.active) {   // end of dialog: palette from the stack (0x54ff40)
        film_pal_ = false;
        if (!pal_stack_.empty()) { pal_ = pal_stack_.back().pal; pal_tables_ = std::move(pal_stack_.back().tables); pal_valid_ = pal_stack_.back().valid; pal_stack_.pop_back(); ++pal_gen_; }
    }
    if (!dialog_.active) dialog_.image = {};
    const bool want = dialog_.active && !dialog_.movie.empty() && !dialog_.node_sound && !dialog_.node_gfx;   // media kinds 1 and 3 are not a film
    if (!want || !movie_ || movie_->name != dialog_.movie) cut_film_sound();   // film ended, skipped or changed: end the sound with the picture
    if (!want) { movie_.reset(); return; }
    if (!movie_ || movie_->name != dialog_.movie) {
        movie_.reset();
        const std::string n = lower(dialog_.movie);
        const std::string path = n.size() > 3 ? movie_files(dialog_.movie).path : std::string();
        if (path.empty()) { if (film_missing_ != n) { film_missing_ = n; log_line("film missing: " + dialog_.movie); } return; }
        try {
            auto m = std::make_unique<Movie>();
            m->mve = formats::read_mve(formats::read_file(path));
            m->name = dialog_.movie;
            log_line("film: " + path.substr(path.rfind('/') + 1));
            m->subs = load_subtitles(dialog_.movie);
            m->start_ms = double(now_);
            {   // decode the sound completely once and queue it as one playback
                formats::Mve::Player ap(m->mve);
                ap.audio_only(true);
                auto pcm = std::make_shared<formats::Pcm>();
                while (ap.next()) { pcm->channels = ap.audio_channels(); pcm->rate = ap.audio_rate(); pcm->samples.insert(pcm->samples.end(), ap.audio().begin(), ap.audio().end()); }
                if (!pcm->samples.empty()) { sound_queue_.push_back({pcm, 1.f, "film:" + n}); film_sound_ = true; }
            }
            m->pl = std::make_unique<formats::Mve::Player>(m->mve);
            movie_ = std::move(m);
            info_shown_ = false; dialog_media_ = true;   // 0x4091c9
            leave_outside_view();   // 0x4091e7
            dialog_.image = {};   // 0x409180 fills the window "fullscreen" (bottom), a standing full screen picture is thereby gone
            if (!film_pal_) {   // first film of the dialog: store the palette (0x54fec0, at most 16), load movies.pal (0x409269)
                if (pal_stack_.size() < 16) pal_stack_.push_back({pal_, pal_tables_, pal_valid_});
                load_palette_table("movies");
                film_pal_ = true;
            }
            // The film plays with its own palette (0x409180: movies.pal 0x40926e, MVE palette blocks) and overwrites the hardware palette with its
            // standing colour or fade; at the end 0x40b922 or 0x409613 sets the picture palette 0x5d0d98 → both are cancelled after that
            color_fade_.reset(); fade_from_ = fade_to_ = 1.f; fade_len_ = 0;
            fb_picture_.clear();
            std::fill(fb_.begin(), fb_.end(), uint8_t(0));   // fill the window "fullscreen" with index 0 (0x4092bb–0x4092da, 0x5550f0), black in movies.pal
        } catch (...) { movie_.reset(); if (film_missing_ != n) { film_missing_ = n; log_line("film unreadable: " + dialog_.movie); } return; }
    }
    Movie& m = *movie_;
    if (m.done) return;
    const int target = int((double(now_) - m.start_ms) / m.mve.frame_ms) + 1;
    while (m.shown < target) {
        if (!m.pl->next()) { m.done = true; break; }
        m.img = formats::to_rgba(m.pl->image(), nullptr, -1);
        ++m.shown;
    }
}

} // namespace sfa::engine
