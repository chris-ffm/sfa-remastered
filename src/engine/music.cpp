#include "engine/music.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace sfa::engine {

namespace {
const char* const kGroupNames[kMusicGroups] = {"BKG", "EX1", "CL1", "CT1", "CW1", "EX2", "CL2", "CT2", "CW2", "DTH"};

std::string upper(std::string s) { for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c))); return s; }
bool same(const std::string& a, const char* b) { return upper(a) == upper(b); }
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (std::isspace(static_cast<unsigned char>(s[a])) || static_cast<unsigned char>(s[a]) == 0x1a)) ++a;
    while (b > a && (std::isspace(static_cast<unsigned char>(s[b - 1])) || static_cast<unsigned char>(s[b - 1]) == 0x1a)) --b;
    return s.substr(a, b - a);
}
std::string cut7(const std::string& s) { return s.substr(0, 7); }   // the name fields of the original hold 7 characters
}

int music_set_index(int arg) {
    static const int map[9] = {0, 1, 5, 2, 6, 3, 7, 4, 8};
    return arg >= 0 && arg < 9 ? map[arg] : -1;
}

int music_trans_index(int cur, int arg) {
    // 0x4222c4: base index depending on the running group (−1 and groups 1, 2, 4 → 1; 0 → 0; 3 → 3; 5, 6, 8, 9 → 5; 7 → 7)
    int base;
    if (cur < 5) base = cur == 0 ? 0 : cur == 3 ? 3 : 1;
    else base = cur == 7 ? 7 : 5;
    switch (arg) {   // jump table 0x42239c
    case 0: return 0;           // "Chose none"
    case 1: return base;        // "Chose explore"
    case 2: return base + 1;    // "Chose loose"
    case 3: return base + 2;    // "Chose tie"
    case 4: return base + 3;    // "Chose win"
    default: return -1;         // "No song of specified type"
    }
}

int MusicTable::find(const std::string& segment) const {
    for (size_t i = 0; i < rows.size(); ++i) if (same(rows[i].segment, segment.c_str())) return int(i);
    return -1;
}

MusicTable parse_music_table(const std::string& text) {
    MusicTable t;
    std::istringstream in(text);
    std::string raw;
    auto next_line = [&](std::string& out) {   // skips comment lines; an empty line stays empty (aborts the caller)
        while (std::getline(in, raw)) { out = trim(raw); if (out.empty() || out[0] != '#') return true; }
        return false;
    };
    std::string line;
    if (!next_line(line)) return t;
    t.name = cut7(line);
    if (!next_line(line)) return t;
    const int n = std::atoi(line.c_str());
    for (int i = 0; i < n; ++i) {
        if (!next_line(line) || line.empty()) break;   // "Not enough info in jumpList"
        std::istringstream ls(line);
        MusicRow r;
        std::string tok;
        ls >> tok;
        r.segment = cut7(tok);
        for (std::string k, v; ls >> k >> v;) r.pairs.emplace_back(k, v);
        t.rows.push_back(std::move(r));
    }
    return t;
}

void link_music_tables(std::vector<MusicTable>& tables) {
    const int ng = int(tables.size());
    for (int g = 0; g < ng; ++g) {
        auto& rows = tables[size_t(g)].rows;
        for (size_t ri = 0; ri < rows.size(); ++ri) {
            MusicRow& r = rows[ri];
            r.tag.clear();
            r.next.assign(size_t(ng), -1);
            r.next[size_t(g)] = ri + 1 == rows.size() ? 0 : int(ri) + 1;   // 0x453431: last line → 0, otherwise the following line
            for (const auto& [key, val] : r.pairs) {
                if (!key.empty() && key[0] == '@') {
                    if (!same(key.substr(1), "tag")) continue;
                    r.tag = cut7(val);
                    if (same(val, "end")) r.next[size_t(g)] = -1;
                    continue;
                }
                int gi = -1;
                for (int k = 0; k < ng; ++k) if (same(key, tables[size_t(k)].name.c_str())) { gi = k; break; }
                if (gi < 0) continue;   // "Couldn't find list"
                int idx = -1;
                if (!same(val, "none") && !same(val, "end")) idx = tables[size_t(gi)].find(val);   // 0x453730
                r.next[size_t(gi)] = idx;
            }
        }
    }
}

void MusicPlayer::set_tables(std::vector<MusicTable> tables) {
    tables_ = std::move(tables);
    link_music_tables(tables_);
}

void MusicPlayer::want(int group) {
    want_ = std::clamp(group, 0, kMusicGroups);   // 0x453d80: clamp to 0..number of groups
    if (!ready() || started_ || want_ >= kMusicGroups) return;
    started_ = true;   // 0x453810: start with line 0 of the wanted group
    cur_group_ = want_;
    section_ = 0;
    pending_open_ = true;
}

void MusicPlayer::start(int group) {
    if (!ready()) return;
    if (started_) ++cuts_;   // 0x45385a: an open stream is closed (0x530230)
    want_ = cur_group_ = group;
    section_ = 0;
    started_ = true;
    pending_open_ = true;
}

void MusicPlayer::halt() {
    if (started_) ++cuts_;
    started_ = false;
    pending_open_ = false;
    cur_group_ = -1;   // 0x453e5c
}

std::string MusicPlayer::next_file() {
    if (!ready() || !started_) return {};
    auto file = [&](int g, const std::string& s) { return std::string(kGroupNames[g]) + s; };
    if (pending_open_) {
        pending_open_ = false;
        const auto& rows = tables_[size_t(cur_group_)].rows;
        if (rows.empty()) { started_ = false; return {}; }
        return file(cur_group_, rows[0].segment);
    }
    // end of a section (callback 0x4539a0). section_ == −1: a transition file was just running, continue with line 0 of the wanted group
    const int N = kMusicGroups;
    int s;
    bool set_group = true;
    std::string tag_file;
    if (section_ == -1) {
        s = 0;
    } else {
        const MusicRow& row = tables_[size_t(cur_group_)].rows[size_t(section_)];
        s = want_ == N ? -1 : row.next[size_t(want_)];
        if (s == -1) {   // no jump to the wanted group: transition file of the line
            if (row.tag.empty()) { s = row.next[size_t(cur_group_)]; set_group = false; }   // 0x453bd2: continue in the group
            else if (same(row.tag, "none")) { s = 0; }
            else if (same(row.tag, "end")) { started_ = false; section_ = -1; cur_group_ = N; return {}; }   // "Ending song"
            else { tag_file = file(cur_group_, row.tag); s = -1; }   // "Opening tag": first the file, then line 0 of the wanted group
        }
    }
    if (set_group) cur_group_ = want_;
    section_ = s;
    if (!tag_file.empty()) return tag_file;
    if (section_ < 0 || cur_group_ >= N || size_t(section_) >= tables_[size_t(cur_group_)].rows.size()) { started_ = false; return {}; }
    return file(cur_group_, tables_[size_t(cur_group_)].rows[size_t(section_)].segment);
}

void CombatMusic::fired(int ship, uint32_t now, const MusicPlayer& music) {
    bool found = false;
    for (auto& e : list_) if (e.first == ship) { e.second = now + 60000; found = true; }
    if (!found) list_.emplace_back(ship, now + 60000);
    const int g = music.group();
    if (!tick_due_) { if (g <= 0 || g == 1 || g == 5) saved_ = g; }   // 0x525b14: only exploring/ambience is remembered
    tick_due_ = now + 1000;   // new or re-wound 1 s timer
    waiting_ = false;
    restore_due_.reset();
}

void CombatMusic::tick(uint32_t now, MusicPlayer& music, int player_ship, int delay_ms, const std::function<double(int)>& health) {
    if (restore_due_ && now >= *restore_due_) {   // 0x525de0
        restore_due_.reset();
        if (music.wanted() == music.group()) { if (saved_ != -1) music.want(saved_); else music.stop(); }
        saved_ = -1;
    }
    if (!tick_due_ || now < *tick_due_) return;
    tick_due_.reset();   // 0x525b90
    list_.erase(std::remove_if(list_.begin(), list_.end(), [&](const auto& e) { return e.second < now; }), list_.end());
    const int g = music.group();
    const int base = g > 4 ? 5 : 1;   // 0x525e20
    if (!list_.empty()) {
        double sum = 0;
        for (const auto& e : list_) sum += health(e.first);
        const double diff = health(player_ship) - sum / double(list_.size());
        int w;
        if (g <= 0 || g == 1 || g == 5) w = base + 2;   // from exploring/ambience: draw first
        else if (diff > 0.5) w = base + 3;
        else if (float(diff) >= -0.2f) w = base + 2;
        else w = base + 1;
        music.want(w);
        tick_due_ = now + 1000;
        waiting_ = false;
        return;
    }
    if (!waiting_) { waiting_ = true; tick_due_ = now + uint32_t(std::max(0, delay_ms)); return; }
    if (base - g == -2) { music.want(base + 3); tick_due_ = now + 4000; return; }   // "draw" was running: victory
    restore_due_ = now + 1000;
    waiting_ = false;
}

} // namespace sfa::engine
