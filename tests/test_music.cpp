#include "engine/music.hpp"
#include "test.hpp"

using namespace sfa::engine;

TEST("Music: musicsetsong table 0x422214") {
    const int want[9] = {0, 1, 5, 2, 6, 3, 7, 4, 8};
    for (int i = 0; i < 9; ++i) CHECK(music_set_index(i) == want[i]);
    CHECK(music_set_index(-1) == -1 && music_set_index(9) == -1);
}

TEST("Music: musictransong formula 0x4222c0") {
    CHECK(music_trans_index(-1, 0) == 0);
    CHECK(music_trans_index(-1, 1) == 1 && music_trans_index(-1, 4) == 4);   // no running music → group 1 (EX1)
    CHECK(music_trans_index(0, 2) == 1 && music_trans_index(1, 3) == 3);     // BKG → 0+1…, EX1 → 1+…
    CHECK(music_trans_index(3, 4) == 6);                                     // CT1 → 3+3
    CHECK(music_trans_index(5, 1) == 5 && music_trans_index(9, 2) == 6);     // EX2/DTH → 5+…
    CHECK(music_trans_index(7, 3) == 9);                                     // CT2 → 7+2
    CHECK(music_trans_index(1, 5) == -1);
}

TEST("Music: reading the table, comments, line count and 7 character names") {
    auto t = parse_music_table("CL1\r\n2\r\n# comment\r\nA CT1 A CW1 B @TAG 1 BKG L1\r\nB CT1 N\r\nZ CT1 Z\r\n\x1a");
    CHECK(t.name == "CL1" && t.rows.size() == 2);   // exactly the given number of lines
    CHECK(t.rows[0].segment == "A" && t.rows[0].pairs.size() == 4 && t.rows[0].pairs[2].first == "@TAG");
    CHECK(parse_music_table("LANGERNAME\n1\nABCDEFGHIJ X Y\n").rows[0].segment == "ABCDEFG");
    CHECK(parse_music_table("X\n3\nA\n\nB\n").rows.size() == 1);   // empty line = \"Not enough info\", reading ends
}

static std::vector<MusicTable> sample() {
    std::vector<MusicTable> v(kMusicGroups);
    for (int i = 0; i < kMusicGroups; ++i) v[size_t(i)].name = std::vector<std::string>{"BKG", "EX1", "CL1", "CT1", "CW1", "EX2", "CL2", "CT2", "CW2", "DTH"}[size_t(i)];
    v[0] = parse_music_table("BKG\n3\n_1 BKG _3 EX1 E1\n_2 CL1 B\nL1 BKG _2\n");
    v[1] = parse_music_table("EX1\n2\nE1\nE2 @TAG T\n");
    v[2] = parse_music_table("CL1\n3\nA CT1 A @TAG 1 BKG L1\nB CL1 A BKG _1\nC @TAG end\n");
    v[3] = parse_music_table("CT1\n1\nA\n");
    return v;
}

TEST("Music: target translation (default next line, none/end, @TAG)") {
    auto v = sample();
    link_music_tables(v);
    const auto& a = v[2].rows[0];
    CHECK(a.next[2] == 1 && a.next[3] == 0 && a.next[0] == 2 && a.next[1] == -1 && a.tag == "1");   // own group: following line
    CHECK(v[2].rows[1].next[2] == 0);                      // explicit \"CL1 A\" overrides the next line
    CHECK(v[2].rows[2].tag == "end" && v[2].rows[2].next[2] == -1);   // \"@TAG end\" takes the next line away
    CHECK(v[0].rows[2].next[0] == 1);                      // "L1 BKG _2"
    CHECK(v[1].rows[1].next[1] == 0);                      // last line without value: back to line 0
}

TEST("Music: the player begins with line 0, a request takes effect at the end of the section") {
    MusicPlayer p;
    p.set_tables(sample());
    CHECK(p.ready() && p.next_file().empty());          // nothing requested → silence
    p.set_song(3);                                      // Skriptzahl 3 → CL1
    CHECK(p.next_file() == "CL1A");                     // line 0 of the group, not from a region
    p.trans_song(4);                                    // from CL1 (2): base index 1 + 3 = CW1; takes effect only now at the end
    CHECK(p.wanted() == 4 && p.group() == 2);
    CHECK(p.next_file() == "CL11");                     // no jump CL1→CW1: transition file \"@TAG 1\" (group CL1 + mark)
    CHECK(p.group() == 4 && p.section() == -1);
    CHECK(p.next_file().empty());                       // CW1 empty in this sample → end
}

TEST("Music: jump, next line, mark none/end") {
    MusicPlayer p;
    p.set_tables(sample());
    p.set_song(3);                                      // CL1
    CHECK(p.next_file() == "CL1A");
    p.want(3);                                          // CT1: line A has \"CT1 A\"
    CHECK(p.next_file() == "CT1A" && p.group() == 3);
    p.want(3);
    CHECK(p.next_file() == "CT1A");                     // only one line: the next line is line 0
    p.want(2);                                          // back to CL1: CT1 has no jump, no mark → stays in CT1
    CHECK(p.next_file() == "CT1A" && p.group() == 3);
    MusicPlayer q;
    q.set_tables(sample());
    q.want(2); q.next_file(); q.want(2);
    CHECK(q.next_file() == "CL1B");                     // same group: next line
    CHECK(q.next_file() == "CL1A");                     // \"CL1 A\" explicit
    q.want(2); q.next_file();                           // → B
    q.want(0);
    CHECK(q.next_file() == "BKG_1" && q.group() == 0);   // line B has \"BKG _1\"
}

TEST("Music: mark end ends, a new request starts again") {
    MusicPlayer q;
    auto t = sample();
    t[2] = parse_music_table("CL1\n1\nC @TAG end\n");
    q.set_tables(t);
    q.want(2);
    CHECK(q.next_file() == "CL1C");
    q.want(3);
    CHECK(q.next_file().empty() && !q.playing());       // "Ending song"
    q.want(2);
    CHECK(q.playing() && q.next_file() == "CL1C");
}

TEST("Music: a request is clamped, an invalid script number becomes group 0") {
    MusicPlayer p;
    p.set_tables(sample());
    p.want(-5);
    CHECK(p.wanted() == 0);
    p.want(99);
    CHECK(p.wanted() == kMusicGroups);
    MusicPlayer q;
    q.set_tables(sample());
    q.set_song(99);                                     // 0x4221d0 returns −1, 0x453d80 clamps to 0 → BKG
    CHECK(q.wanted() == 0 && q.next_file() == "BKG_1");
    q.trans_song(7);                                    // invalid kind: nothing
    CHECK(q.wanted() == 0);
}

#include "engine/engine.hpp"
#include "formats/acm.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

TEST("Music: the real tables are resolved completely, all files present (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-music/MUSIC/CL1.TXT")) SKIP("no music data");
    namespace fs = std::filesystem;
    static const char* const names[kMusicGroups] = {"BKG", "EX1", "CL1", "CT1", "CW1", "EX2", "CL2", "CT2", "CW2", "DTH"};
    std::vector<MusicTable> tabs;
    for (const char* n : names) {
        std::ifstream in(std::string("gamefiles/cd1-music/MUSIC/") + n + ".TXT", std::ios::binary);
        std::stringstream ss; ss << in.rdbuf();
        tabs.push_back(parse_music_table(ss.str()));
    }
    const size_t counts[kMusicGroups] = {73, 26, 34, 52, 36, 25, 64, 71, 46, 8};   // line count from the head of each file
    for (int g = 0; g < kMusicGroups; ++g) CHECK(tabs[size_t(g)].rows.size() == counts[g]);
    link_music_tables(tabs);
    int missing = 0;
    for (int g = 0; g < kMusicGroups; ++g)
        for (const auto& r : tabs[size_t(g)].rows) {
            if (!fs::exists(std::string("gamefiles/cd1-music/MUSIC/") + names[g] + "/" + names[g] + r.segment + ".ACM")) ++missing;
            if (!r.tag.empty() && r.tag != "end" && r.tag != "none" && !fs::exists(std::string("gamefiles/cd1-music/MUSIC/") + names[g] + "/" + names[g] + r.tag + ".ACM")) ++missing;
        }
    CHECK(missing == 0);
}

TEST("Music: the engine delivers decoded sections (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-music/MUSIC/CL1.TXT")) SKIP("no music data");
    Engine e("gamefiles/cd1-data");
    CHECK(e.music().ready());
    CHECK(e.music_next().pcm == nullptr);   // nothing requested yet
    e.debug_cmd("music 3");
    auto m = e.music_next();
    CHECK(m.pcm && !m.pcm->samples.empty() && m.name == "CL1A");
    e.debug_cmd("music 0");
    CHECK(e.music_next().pcm != nullptr);   // follows the table (transition file or jump)
}

static std::vector<MusicTable> sample_fight() {   // every combat group is reachable from every one
    auto v = sample();
    v[1] = parse_music_table("EX1\n1\nE1 CT1 A CL1 A CW1 A\n");
    v[2] = parse_music_table("CL1\n1\nA CT1 A CL1 A CW1 A EX1 E1\n");
    v[3] = parse_music_table("CT1\n1\nA CT1 A CL1 A CW1 A EX1 E1\n");
    v[4] = parse_music_table("CW1\n1\nA CT1 A CL1 A CW1 A EX1 E1\n");
    return v;
}

TEST("Combat music: entry, choice by health, waiting time, return") {
    MusicPlayer m;
    m.set_tables(sample_fight());
    CombatMusic c;
    double hp = 1.0, he = 1.0;
    auto health = [&](int i) { return i == 0 ? hp : he; };   // ship 0 = player
    m.want(1);                                            // explore (EX1)
    m.next_file();                                        // group 1 runs
    c.fired(5, 1000, m);
    CHECK(c.saved_group() == 1 && c.participants() == 1 && c.tick_pending());
    c.tick(1500, m, 0, 5000, health);                     // timer not due yet
    CHECK(m.wanted() == 1);
    c.tick(2000, m, 0, 5000, health);                     // from exploring: draw = base group 1 + 2
    CHECK(m.wanted() == 3);
    m.next_file();                                        // end of section: group 3 (CT1) runs
    he = 0.2;                                             // enemy weak: difference 0.8 > 0.5 → win (1 + 3)
    c.tick(3000, m, 0, 5000, health);
    CHECK(m.wanted() == 4);
    hp = 0.1; he = 0.9;                                   // difference −0.8 → losing (1 + 1)
    c.tick(4000, m, 0, 5000, health);
    CHECK(m.wanted() == 2);
    // participants expire after 60 s; then waiting time; if \"draw\" ran (group 3), the win comes
    c.tick(70000, m, 0, 5000, health);
    CHECK(c.participants() == 0);
    c.tick(75000, m, 0, 5000, health);
    CHECK(m.wanted() == 4);

    // return: if \"losing\" ran last (group 2), after one second it goes back to the noted group
    MusicPlayer m2;
    m2.set_tables(sample_fight());
    CombatMusic c2;
    m2.want(1); m2.next_file();
    c2.fired(5, 0, m2);
    CHECK(m2.group() == 1 && m2.wanted() == 1);
    m2.want(2);                                           // another request not reached yet: restoring does not happen
    c2.tick(100000, m2, 0, 1000, health);
    c2.tick(101000, m2, 0, 1000, health);
    c2.tick(102000, m2, 0, 1000, health);
    CHECK(m2.wanted() == 2 && c2.saved_group() == -1);
    c2.fired(5, 200000, m2);                              // second combat, group 1 still runs (request 2 not reached)
    m2.want(1);                                           // request = running group again
    m2.want(1);
    c2.tick(300000, m2, 0, 1000, health);                 // participant expired → waiting time
    c2.tick(301000, m2, 0, 1000, health);                 // no \"draw\" group → restoring in 1 s
    c2.tick(302000, m2, 0, 1000, health);
    CHECK(m2.wanted() == 1 && c2.saved_group() == -1);
}

TEST("Unpacked sound and music files are all readable by SFAD (block head 0x8000 = unpacked in MUSIC.DAT/data.dat) (only with game data)") {
    if (!std::filesystem::exists("gamefiles/cd1-music/MUSIC/CL1.TXT")) SKIP("no music data");
    namespace fs = std::filesystem;
    int n = 0, bad = 0;
    for (const char* root : {"gamefiles/cd1-music", "gamefiles/cd1-data/SOUNDS"})
        for (const auto& f : fs::recursive_directory_iterator(root)) {
            std::string ext = f.path().extension().string();
            for (auto& c : ext) c = char(std::toupper(static_cast<unsigned char>(c)));
            if (ext != ".ACM" && ext != ".SCM") continue;
            ++n;
            try { (void)sfa::formats::read_sfad(sfa::formats::read_file(f.path().string())); } catch (...) { ++bad; std::printf("  unreadable: %s\n", f.path().string().c_str()); }
        }
    CHECK(n > 400);
    CHECK(bad == 0);
}
