#pragma once
// Adaptive music (original: music.c, parser 0x452ee0, streamer 0x453810/0x4539a0, script commands 0x422170/0x422240).
// The music consists of ten groups in the order of MUSIC.TXT: 0 BKG (ambience), 1 EX1, 2 CL1, 3 CT1, 4 CW1, 5 EX2, 6 CL2, 7 CT2, 8 CW2, 9 DTH.
// Every group has sections (file <GROUP><SECTION>, .mus in the original, .ACM on the CD). The table <GROUP>.TXT says per section into which section
// of which group to jump at the end. Engine and mixer do decoding and playing; here is only the logic, 1:1 after the exe.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sfa::engine {

constexpr int kMusicGroups = 10;

// script number (musicsetsong, 0..8) → group index: jump table 0x422214 (0, 1, 5, 2, 6, 3, 7, 4, 8), otherwise -1
int music_set_index(int arg);
// musictransong (0x4222c0): current group (−1 = none) and kind 0 nothing, 1 explore, 2 lose, 3 draw, 4 win → group index, −1 for an invalid kind
int music_trans_index(int current, int arg);

struct MusicRow {
    std::string segment;                                     // section name (at most 7 characters, as in the original)
    std::vector<std::pair<std::string, std::string>> pairs;  // key/value as in the file: "CT1 A", "@TAG 1", "BKG L1"
    std::string tag;                                         // resolved: name of the transition file ("@TAG"), empty = none
    std::vector<int> next;                                   // resolved: per target group the target section, −1 = none
};

struct MusicTable {
    std::string name;
    std::vector<MusicRow> rows;
    int find(const std::string& segment) const;   // line index (case does not matter) or −1
};

// reading a group file (parser 0x452ee0): comment lines (#) are dropped; line 1 name, line 2 number of lines, then exactly that many lines
// "<section> <key> <value> …". An empty line is "Not enough info" and ends the reading of the group.
MusicTable parse_music_table(const std::string& text);
// target translation (second pass of the parser): fills tag and next of every line. Default per line: following line of the own group (last line → 0),
// then the pairs override; "none"/"end" as target section = −1; "@TAG x" sets the transition file, "@TAG end" removes the following line.
void link_music_tables(std::vector<MusicTable>& tables);

class MusicPlayer {
public:
    void set_tables(std::vector<MusicTable> tables);
    bool ready() const { return tables_.size() == size_t(kMusicGroups); }

    // musicsetsong/musictransong (both through 0x453d80): remember the wanted group (clamped to 0..10); if no music is running yet, it begins at once with
    // line 0 of this group, otherwise the wish only takes effect at the end of the running section
    void want(int group);
    void set_song(int arg) { want(music_set_index(arg)); }
    void trans_song(int arg) { const int g = music_trans_index(cur_group_, arg); if (g >= 0) want(g); }
    void stop() { want(kMusicGroups); }   // 0x453e00: wish "end" (only acts at a mark "end")
    // 0x453810 directly (end credits 0x405a5d): close the running stream, G = W = group, line 0 at once
    void start(int group);
    // 0x453e20: close the stream at once, G = −1 (W stays)
    void halt();
    // counter of the aborts (start while music is running, halt): the mixer then discards the buffered sections
    uint32_t cuts() const { return cuts_; }

    int group() const { return cur_group_; }
    int wanted() const { return want_; }
    int section() const { return section_; }
    bool playing() const { return started_; }

    // file of the next section (name without suffix, e.g. "CL1A"), empty = end/silence. Ask at the end of every section and at the start.
    std::string next_file();

private:
    std::vector<MusicTable> tables_;
    int cur_group_ = -1, want_ = 0, section_ = 0;
    bool started_ = false, pending_open_ = false;
    uint32_t cuts_ = 0;
};

// battle music (timer 0x525b90, entry 0x525a00, restore 0x525de0): chooses the wanted music group from the course of the battle.
class CombatMusic {
public:
    // a participant has fired or been fired at (the caller checks: not the player, not friendly). Time in milliseconds.
    void fired(int ship, uint32_t now, const MusicPlayer& music);
    // advance the timers. health(ship) = health 0..1; delay_ms = shipsetcombatmusicdelay
    void tick(uint32_t now, MusicPlayer& music, int player_ship, int delay_ms, const std::function<double(int)>& health);
    void reset() { *this = CombatMusic(); }
    int saved_group() const { return saved_; }
    size_t participants() const { return list_.size(); }
    bool tick_pending() const { return tick_due_.has_value(); }

private:
    std::vector<std::pair<int, uint32_t>> list_;   // ship, expiry time (+60 000 ms from the last entry)
    std::optional<uint32_t> tick_due_, restore_due_;
    int saved_ = -1;                               // 0x5cdce8: group before the battle
    bool waiting_ = false;                         // 0x603cf8: waiting time after the last participant is running
};

} // namespace sfa::engine
