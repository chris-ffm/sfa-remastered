#include "engine/netgame.hpp"
#include "engine/netlobby.hpp"
#include "test.hpp"

#include <chrono>
#include <thread>

using namespace sfa::engine;

namespace {
std::vector<sfa::net::Player> roster() { return {{"Kirk", "USS Enterprise", 0}, {"Spock", "Klingon D7", 0}, {"Sulu", "USS Enterprise", 0}}; }
}

TEST("Network game: netEnumShip (0x465650) returns the own slot first, then the others, then empty and starts over") {
    NetGame g;
    g.begin(roster(), 1, nullptr);
    CHECK(g.active() && !g.master() && g.me() == 1);
    for (int round = 0; round < 2; ++round) {
        CHECK(g.enum_players() == "Spock");
        CHECK(g.enum_players() == "Kirk");
        CHECK(g.enum_players() == "Sulu");
        CHECK(g.enum_players().empty());
    }
    CHECK(g.enum_ship("spock") == "Klingon D7" && g.enum_ship("Chekov").empty());   // 0x465760, strcmpi
    CHECK(g.slot_of("SULU") == 2 && g.slot_of("Chekov") == NetGame::kNoSlot);
    CHECK(g.master_name() == "Kirk");
    CHECK(g.slots()[0].handle == -1 && g.add_ship("Sulu", 7) && g.slots()[2].handle == 7 && !g.add_ship("Chekov", 3));
    g.leave(2);                                // 0x4618d0: slot free (0x6023cc = 0), state 0x32
    CHECK(g.slots()[2].handle == -1 && g.slots()[2].left && !g.slots()[1].left);
    g.leave(9);                                // outside: nothing
    CHECK(g.enum_players() == "Spock" && g.enum_players() == "Kirk" && g.enum_players().empty());   // free slots (0x32) skipped
    CHECK(g.join({"Chekov", "Romulan Warbird", 0}) == 2 && !g.slots()[2].left && g.slots()[2].ship == "Romulan Warbird");   // first free one
    CHECK(g.join({"Uhura", "", 0}) == 3 && g.slots().size() == 4);
    CHECK(g.take_jip(3) && !g.take_jip(3) && !g.take_jip(0));   // bit 0x20 only once (0x4617a0 clears it)
    g.end();

    // later join (0x461620): the lines 6 of the host replace the lobby order, the own slot follows the call sign
    g.begin({{"Kirk", "", 0}, {"Sulu", "", 0}, {"Chekov", "", 0}}, 2, nullptr);
    g.set_slot(0, {"Kirk", "", 0});
    g.set_slot(2, {"Sulu", "", 0});
    g.set_slot(3, {"Chekov", "", 0});
    CHECK(g.slots().size() == 4 && g.slots()[1].left && g.slots()[2].callsign == "Sulu" && g.me() == 3);
    g.set_slot(17, {"Q", "", 0});              // at most 16 slots and the ball (16)
    CHECK(g.slots().size() == 4);
    CHECK(g.master_slot() == 0 && g.master_name() == "Kirk" && !g.master());
    g.set_slot(2, {"Sulu", "", 0}, true);      // line 6 with flag 0x400
    CHECK(g.master_slot() == 2 && g.master_name() == "Sulu");
    g.set_master(3);                           // 0x460380: game master oneself
    CHECK(g.master() && g.master_name() == "Chekov");
    g.end();

    // robots and ball (N13X, 0x465bb0/0x465d40): slot without flag 0x100, local (0x200) only at the host
    g.begin({{"Kirk", "", 0}, {"Spock", "", 0}}, 0, nullptr);
    CHECK(g.register_robot({"Mongo", "Mechlanti Heavy Cruiser", 0}) == 2 && g.slots()[2].robot && g.local(2) && !g.local(1));
    CHECK(!g.take_jip(2));                     // robots do not synchronise
    CHECK(!g.register_ball({"Ball", "Mechlanti Heavy Cruiser", 0}) && g.slots().size() == 17 && g.local(NetGame::kBallSlot));
    CHECK(g.register_ball({"Ball2", "X", 0}) && g.slots()[NetGame::kBallSlot].callsign == "Ball2");   // occupied: only names replaced
    CHECK(g.num_players() == 4 && g.slot_of("ball2") == NetGame::kBallSlot);
    CHECK(g.state_list() == "8882222222222222" "8");   // 0x29: slots 0–2 and ball in the game
    CHECK(g.enum_players() == "Kirk" && g.enum_players() == "Spock" && g.enum_players() == "Mongo" && g.enum_players().empty());   // ball not
    g.leave(1);
    CHECK(g.state_list() == "8282222222222222" "8");
    g.end();
    g.begin({{"Kirk", "", 0}, {"Spock", "", 0}}, 1, nullptr);   // players: robots from line 6 and ball are foreign
    g.set_slot(2, {"Mongo", "Mechlanti Heavy Cruiser", 0}, false, true);
    g.register_ball({"Ball", "Mechlanti Heavy Cruiser", 0});
    CHECK(g.local(1) && !g.local(2) && !g.local(NetGame::kBallSlot));
    g.set_master(1);                           // host change: robots go along (0x461f20)
    CHECK(g.local(2) && g.local(NetGame::kBallSlot));
    g.end();
    CHECK(!g.active() && g.enum_players().empty());
}

TEST("Network game: synchronisation (0x4654e0) – the host reports 9 at once, players send 8 every second until 9; abort after 90 or ESC after 60") {
    std::vector<std::string> out_m, out_c;
    NetGame m, c;
    m.begin(roster(), 0, [&](const std::string& l) { out_m.push_back(l); });
    c.begin(roster(), 1, [&](const std::string& l) { out_c.push_back(l); });
    c.sync_begin(1000);
    CHECK(c.sync_step(1500, false) == NetGame::Sync::Waiting && out_c.empty());
    CHECK(c.sync_step(2001, false) == NetGame::Sync::Waiting && out_c == std::vector<std::string>{"8\t1"});
    m.receive(out_c.back());   // host not in the synchronisation yet: no answer
    CHECK(out_m.empty());
    m.sync_begin(2100);
    CHECK(m.synced() && out_m == std::vector<std::string>{"9"});
    m.receive("8\t1");   // later T_SYNC: \"Resending\"
    CHECK(out_m.size() == 2 && out_m[1] == "9");
    c.receive("9");
    CHECK(c.sync_step(2200, false) == NetGame::Sync::Done);

    NetGame t;   // without host: ESC counts only after 60 rounds, at 90 it is over
    t.begin(roster(), 2, [](const std::string&) {});
    t.sync_begin(0);
    uint32_t now = 0;
    NetGame::Sync r = NetGame::Sync::Waiting;
    while (r == NetGame::Sync::Waiting && t.sync_tries() < 60) r = t.sync_step(now += 1001, true);
    CHECK(r == NetGame::Sync::Waiting && t.sync_tries() == 60);
    CHECK(t.sync_step(now += 1001, true) == NetGame::Sync::Failed && t.sync_tries() == 61);
    NetGame u;
    u.begin(roster(), 2, [](const std::string&) {});
    u.sync_begin(0);
    now = 0;
    r = NetGame::Sync::Waiting;
    while (r == NetGame::Sync::Waiting) r = u.sync_step(now += 1001, false);
    CHECK(r == NetGame::Sync::Failed && u.sync_tries() == 91);
}

TEST("Network game over 127.0.0.1: after START the connections stay open, the host forwards game lines, synchronisation works") {
    const uint16_t port = 47718;
    NetLobby::Env env{[](int id) { return "#" + std::to_string(id); }, [](const std::string& s) { return s; }};
    std::vector<NetScenario> sc{parse_ndf("N04", "file=n04.int\nname=Angriff\nship=Klingon D7\n")};
    NetLobby host, a, b;
    auto pump3 = [&](const std::function<bool()>& done) {
        for (uint32_t t = 0; t < 4000; t += 5) {
            host.poll(t); a.poll(t); b.poll(t);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    };
    host.begin(false, sc, env, port, std::nullopt, "Kirk");
    host.button(10); host.button(12); host.button(16);
    for (const auto& guest : {std::pair<NetLobby*, const char*>{&a, "Spock"}, {&b, "Sulu"}}) {
        NetLobby* const l = guest.first;
        const char* const name = guest.second;
        l->begin(true, sc, env, port, sfa::net::Endpoint{sfa::net::kLoopback, port}, name);
        CHECK(pump3([&] { return !l->rows(0).empty(); }));
        l->button(10); l->button(12);
        CHECK(pump3([&] { return l->state() == 5; }));
        l->button(16);
        CHECK(pump3([&] { return l->state() == 7; }));
    }
    CHECK(pump3([&] { return host.rows(0).size() == 3 && a.rows(0).size() == 3 && b.rows(0).size() == 3; }));
    host.button(21);
    CHECK(pump3([&] { return a.result() == NetLobby::Result::Start && b.result() == NetLobby::Result::Start; }));
    CHECK(host.my_slot() == 0 && a.my_slot() == 1 && b.my_slot() == 2);

    NetGame gh, ga, gb;
    gh.begin(host.roster(), host.my_slot(), [&](const std::string& l) { host.send_game(l); });
    ga.begin(a.roster(), a.my_slot(), [&](const std::string& l) { a.send_game(l); });
    gb.begin(b.roster(), b.my_slot(), [&](const std::string& l) { b.send_game(l); });
    CHECK(ga.enum_players() == "Spock" && ga.enum_players() == "Kirk" && ga.enum_players() == "Sulu");
    std::vector<std::string> seen_b;
    auto run = [&](uint32_t& now, const std::function<bool()>& done) {
        for (int i = 0; i < 800; ++i, now += 5) {
            for (const auto& l : host.pump_game()) gh.receive(l);
            for (const auto& l : a.pump_game()) { ga.receive(l); }
            for (const auto& l : b.pump_game()) { gb.receive(l); seen_b.push_back(l); }
            ga.sync_step(now, false); gb.sync_step(now, false);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    };
    uint32_t now = 0;
    ga.sync_begin(now); gb.sync_begin(now);
    CHECK(run(now, [&] { return std::count(seen_b.begin(), seen_b.end(), "8\t1") > 0; }));   // T_SYNC of Spock forwarded through the host
    CHECK(!ga.synced() && !gb.synced());
    gh.sync_begin(now);
    CHECK(run(now, [&] { return ga.synced() && gb.synced(); }));

    // host change in the game (K76): Kirk hands over to Spock, Sulu signs on anew at Spock, game lines then run through Spock
    host.send_game("10\t0");
    CHECK(host.hand_over("Spock"));
    (void)host.pump_game();
    host.end();
    std::string who_a, who_b;
    NetLobby::Handover ha = NetLobby::Handover::None, hb = NetLobby::Handover::None;
    std::vector<std::string> got_a, got_b;
    for (int i = 0; i < 400 && (ha == NetLobby::Handover::None || hb == NetLobby::Handover::None); ++i, now += 5) {
        for (auto& l : a.pump_game()) got_a.push_back(l);
        for (auto& l : b.pump_game()) got_b.push_back(l);
        if (ha == NetLobby::Handover::None && (ha = a.handover(now, who_a)) == NetLobby::Handover::Master) CHECK(a.become_host({"Sulu"}));
        if (hb == NetLobby::Handover::None) hb = b.handover(now, who_b);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(ha == NetLobby::Handover::Master && who_a == "Spock" && hb == NetLobby::Handover::Moved && who_b == "Spock");
    CHECK(std::count(got_a.begin(), got_a.end(), "10\t0") == 1 && std::count(got_b.begin(), got_b.end(), "10\t0") == 1);   // 0x0a before HOST
    got_a.clear(); got_b.clear();
    for (int i = 0; i < 800 && got_a.empty(); ++i, now += 5) {
        std::string w;
        for (auto& l : a.pump_game()) got_a.push_back(l);
        for (auto& l : b.pump_game()) got_b.push_back(l);
        (void)b.handover(now, w);
        if (i % 50 == 49) b.send_game("12\t2");   // only after signing on anew the line arrives at the successor
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(!got_a.empty() && got_a[0] == "12\t2");
    a.send_game("13\t1\t1");
    for (int i = 0; i < 200 && got_b.empty(); ++i) { for (auto& l : b.pump_game()) got_b.push_back(l); (void)a.pump_game(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    CHECK(got_b.size() == 1 && got_b[0] == "13\t1\t1");
    CHECK(a.take_late().empty());              // Sulu comes back, is not a later join
    a.end(); b.end();
}

#include "game/net_track.hpp"

#include <cmath>

TEST("Network controller (0x4ad180/0x4ad3d0): blend steps 3, extrapolating with rotation and travel in ship space, ω limited") {
    using namespace sfa::game;
    CHECK(net_blend_steps(50) == 3 && net_blend_steps(80000) == 4);   // 0x460699: frame time / 20000, at least 3
    NetTrack n;
    net_track_set(n, {10, 20, 30}, {0, 0, 100}, {0, 3.141592653589793 / 2, 0}, {0, 5, 0}, 3);   // view towards +x (rotation around y)
    CHECK(std::abs(n.rot[2] - 1.0) < 1e-12);   // column 2 (forward) = +x
    net_track_predict(n, {1, 1, 1}, 0.05);
    CHECK(n.ang[1] == 1.0);   // 0x4aa450: limited to ±1
    // turned on by 0.05 rad, then position += rotation · v·dt (5 units forward)
    const double a = 3.141592653589793 / 2 + 0.05;
    CHECK(std::abs(n.pos[0] - (10 + 5 * std::sin(a))) < 1e-9 && std::abs(n.pos[2] - (30 + 5 * std::cos(a))) < 1e-9 && n.pos[1] == 20);
}

TEST("Network controller: blending f = 1/3, 1/2, then 1 (0x4ad9c3); turn vectors across ±π the short way (0x47e640)") {
    using namespace sfa::game;
    NetTrack n;
    net_track_set(n, {300, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, 3);
    FlightState s;
    s.accel = {9, 0, 0};
    net_track_blend(n, s);
    CHECK(std::abs(s.pos[0] - 100.0) < 1e-4 && n.blend == 2 && std::abs(s.accel[0] - 6.0) < 1e-5);   // acceleration only (1 − f)·step
    net_track_blend(n, s);
    CHECK(std::abs(s.pos[0] - 200.0) < 1e-4 && n.blend == 1);
    net_track_blend(n, s);
    CHECK(s.pos[0] == 300.0f && n.blend == 1);
    // r = 3.0 around z, net −3.0: replacement r̂·(|r| − 2π) = −3.283 is closer → middle at −3.1416 instead of 0
    const Vec3 m = net_rotvec_mix({0, 0, -3.0}, 0.5, {0, 0, 3.0});
    CHECK(std::abs(m[2] - (-3.0 + (3.0 - 2 * 3.141592653589793)) * 0.5 + 0.0) < 1e-12 && std::abs(m[2] + 3.141592653589793) < 1e-12);
    const Vec3 k = net_rotvec_mix({0, 0, 1.0}, 0.25, {0, 0, 0.2});
    CHECK(std::abs(k[2] - 0.4) < 1e-12);
}
