#include "engine/netlobby.hpp"
#include "test.hpp"

#include <chrono>
#include <thread>

using namespace sfa::engine;

namespace {

NetLobby::Env env() {
    return {[](int id) { return id == 0x186 ? std::string("%s's %s") : id == 0x179 ? std::string("Name %s %s") : "#" + std::to_string(id); },
            [](const std::string& s) { return s == "USS Enterprise" ? std::string("Constitution Class") : s; }};
}

std::vector<NetScenario> scenarios() {
    std::vector<NetScenario> v;
    v.push_back(parse_ndf("N04", "file=n04.int\nname=Angriff\ngamemax=8\nship=Klingon D7\nship=USS Enterprise\n"));
    v.push_back(parse_ndf("N05X", "file=n05x.int\nname=Galactic War\nflag=teams\nflag=closed\nshipteama=Bird of Prey\nshipteamb=USS Reliant\nshipteamb=USS Enterprise"));
    v.push_back(parse_ndf("N13X", "file=n13x.int\nname=Net Profit\n#ship=Tenkai Star\nship=Cygnus\nbadname=Geetus's Palace\ngamemax=6\n"));
    return v;
}

bool pump(NetLobby& a, NetLobby& b, const std::function<bool()>& done) {
    for (uint32_t t = 0; t < 3000; t += 5) {
        a.poll(t); b.poll(t);
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

void type(NetLobby& l, const std::string& s) { for (char c : s) l.key(c); }

} // namespace

TEST("Reading NDF: file, name, maximum, ships, teams, forbidden call signs, comments") {
    const auto v = scenarios();
    CHECK(v[0].script == "n04.int" && v[0].max == 8 && v[0].ships.size() == 2 && !v[0].teams);
    CHECK(v[1].teams && v[1].closed && v[1].max == 16 && v[1].ships_a.size() == 1 && v[1].ships_b.size() == 2);   // without gamemax 16 (0x457120)
    CHECK(v[2].ships.size() == 1 && v[2].badnames.size() == 1 && v[2].max == 6);
}

TEST("Net lobby (states 2–7): host and players over 127.0.0.1 up to START") {
    const uint16_t port = 47710;
    NetLobby host, cl;
    host.begin(false, scenarios(), env(), port, std::nullopt, "");
    CHECK(host.state() == 2 && host.rows(0) == (std::vector<std::string>{"Angriff", "Galactic War", "Net Profit"}));   // sorted
    CHECK(host.status_text() == "#367");   // 0x16f
    host.button(10);
    CHECK(host.state() == 3 && host.rows(0) == std::vector<std::string>{"Angriff"} && host.status_text() == "#369");   // 0x171
    host.button(12);
    CHECK(host.state() == 3 && host.status_text() == "#362");   // 0x16a: first a call sign
    type(host, "Kirk");
    host.button(12);
    CHECK(host.state() == 5 && host.rows(0) == (std::vector<std::string>{"Klingon D7", "Constitution Class"}));
    CHECK(host.take_callsign_changed());
    host.select(0, 1);
    CHECK(host.picture_ship() == "USS Enterprise");
    host.button(16);
    CHECK(host.state() == 7 && host.rows(0) == std::vector<std::string>{"Kirk: Constitution Class"});
    CHECK(host.button_visible(21) && host.button_visible(20));

    cl.begin(true, scenarios(), env(), port, sfa::net::Endpoint{sfa::net::kLoopback, port}, "kirk");
    CHECK(cl.state() == 2 && cl.status_text() == "#368");   // 0x170
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));
    CHECK(cl.rows(0)[0] == "Kirk's Angriff");
    cl.button(10);
    CHECK(cl.state() == 3 && cl.status_text() == "kirk#327");   // call sign + 0x147
    cl.button(12);   // call sign taken → back to the game list with 0x179
    CHECK(pump(host, cl, [&] { return cl.state() == 2 && cl.status_text() == "Name Kirk Angriff"; }));
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));
    cl.button(10);
    for (int i = 0; i < 4; ++i) cl.key(8);
    type(cl, "Spock");
    cl.button(12);
    CHECK(pump(host, cl, [&] { return cl.state() == 5; }));
    cl.button(16);
    CHECK(cl.state() == 7 && !cl.button_visible(21));
    CHECK(pump(host, cl, [&] { return host.rows(0).size() == 2 && host.rows(0)[1] == "Spock: Klingon D7" && cl.rows(0).size() == 2; }));
    CHECK(cl.rows(0)[0] == "Kirk: Constitution Class");
    host.button(21);
    CHECK(host.result() == NetLobby::Result::Start && host.scenario()->script == "n04.int");
    CHECK(pump(host, cl, [&] { return cl.result() == NetLobby::Result::Start; }));
    CHECK(cl.scenario()->script == "n04.int");
    host.end(); cl.end();
}

TEST("Net lobby with teams (N05X): DONE, drop, START only with both teams; forbidden call sign") {
    const uint16_t port = 47711;
    NetLobby host, cl;
    host.begin(false, scenarios(), env(), port, std::nullopt, "Kirk");
    host.select(0, 1);
    host.button(10);
    host.button(12);
    CHECK(host.state() == 4 && host.rows(0) == std::vector<std::string>{"Bird of Prey"} && host.rows(1).size() == 2);
    host.select(1, 1);
    CHECK(host.team_list() == 1 && host.selected(0) == -1 && host.selected(1) == 1);
    host.button(14);
    CHECK(host.state() == 6 && host.rows(1) == std::vector<std::string>{"Kirk: Constitution Class"});
    host.button(18);
    CHECK(host.status_text() == "#389" && host.status_red());   // 0x185
    host.button(19);
    CHECK(host.status_text() == "#382");   // 0x17e: not yourself

    cl.begin(true, scenarios(), env(), port, sfa::net::Endpoint{sfa::net::kLoopback, port}, "Kang");
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));
    cl.button(10);
    cl.button(12);
    CHECK(pump(host, cl, [&] { return cl.state() == 4; }));
    cl.button(14);   // Team A, Bird of Prey
    CHECK(pump(host, cl, [&] { return host.rows(0).size() == 1; }));
    host.select(0, 0);
    host.button(19);
    CHECK(pump(host, cl, [&] { return cl.result() == NetLobby::Result::Back && cl.back_message() == 0x169; }));
    CHECK(host.rows(0).empty());

    NetLobby n13;
    n13.begin(false, scenarios(), env(), 47712, std::nullopt, "geetus's palace");
    n13.select(0, 2);
    n13.button(10);
    n13.button(12);
    CHECK(n13.state() == 3 && n13.status_text() == "#332");   // 0x14c
    host.end();
}

TEST("Net lobby: PREVIOUS in 2 clears up (state 0), no games → 0x14d, host gone → 0x252") {
    NetLobby cl;
    cl.begin(true, scenarios(), env(), 47713, sfa::net::Endpoint{sfa::net::kLoopback, 47713}, "Sulu");
    cl.button(10);
    CHECK(cl.state() == 2 && cl.status_text() == "#333");
    cl.button(9);
    CHECK(cl.result() == NetLobby::Result::Back && cl.back_message() == 0);

    NetLobby host;
    host.begin(false, scenarios(), env(), 47714, std::nullopt, "Kirk");
    host.button(10); host.button(12);
    cl.begin(true, scenarios(), env(), 47714, sfa::net::Endpoint{sfa::net::kLoopback, 47714}, "Sulu");
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));
    cl.button(10);
    cl.button(12);
    CHECK(pump(host, cl, [&] { return cl.state() == 5; }));
    host.button(15);   // back to 3 keeps the game
    host.end();
    CHECK(pump(host, cl, [&] { return cl.result() == NetLobby::Result::Back; }));
    CHECK(cl.back_message() == 0x252);
}

TEST("Net lobby: team full (teamamax, 0x461430) → game list with 0x250; the original does not read teambmax") {
    auto v = scenarios();
    v[1] = parse_ndf("N05X", "file=n05x.int\nname=Galactic War\nflag=teams\nteamamax=1\nteambmax=4\nshipteama=Bird of Prey\nshipteamb=USS Reliant\n");
    CHECK(v[1].team_max == 1);
    const uint16_t port = 47715;
    NetLobby host, cl;
    host.begin(false, v, env(), port, std::nullopt, "Kirk");
    host.select(0, 1); host.button(10); host.button(12);
    host.button(14);   // Team A
    CHECK(host.state() == 6);
    cl.begin(true, v, env(), port, sfa::net::Endpoint{sfa::net::kLoopback, port}, "Kang");
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));
    cl.button(10); cl.button(12);
    CHECK(pump(host, cl, [&] { return cl.state() == 4; }));
    cl.button(14);   // team A too: full
    CHECK(pump(host, cl, [&] { return cl.state() == 2 && cl.status_text() == "#592"; }));   // 0x250
    CHECK(pump(host, cl, [&] { return host.roster().size() == 1; }));
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));   // the search runs again
    cl.button(10); cl.button(12);
    CHECK(pump(host, cl, [&] { return cl.state() == 4; }));
    cl.select(1, 0);
    cl.button(14);   // team B is free
    CHECK(pump(host, cl, [&] { return host.rows(1).size() == 1 && cl.state() == 6; }));
    CHECK(cl.status_text() == "#372");   // 0x174
    host.end(); cl.end();
}

TEST("Net lobby: chat in the waiting room (0x45a960/0x45ce00): ENTER, text, ENTER; ESC aborts; forwarded to all") {
    const uint16_t port = 47716;
    NetLobby host, cl;
    host.begin(false, scenarios(), env(), port, std::nullopt, "Kirk");
    host.button(10); host.button(12); host.button(16);
    cl.begin(true, scenarios(), env(), port, sfa::net::Endpoint{sfa::net::kLoopback, port}, "Spock");
    CHECK(pump(host, cl, [&] { return !cl.rows(0).empty(); }));
    cl.button(10); cl.button(12);
    CHECK(pump(host, cl, [&] { return cl.state() == 5; }));
    cl.button(16);
    CHECK(pump(host, cl, [&] { return host.rows(0).size() == 2; }));
    CHECK(!cl.chat_active());
    cl.key(0x0d);
    CHECK(cl.chat_active() && cl.chat_line().size() == 1);
    type(cl, "Hallo");
    CHECK(cl.chat_line().substr(0, 5) == "Hallo");
    cl.key(8);
    type(cl, "o!");
    cl.key(0x0d);
    CHECK(!cl.chat_active());
    CHECK(cl.take_chat() == (std::vector<sfa::net::ChatLine>{{"Spock", "Hallo!"}}));   // shown by oneself (0x45d09e)
    std::vector<sfa::net::ChatLine> got;
    CHECK(pump(host, cl, [&] { for (auto& c : host.take_chat()) got.push_back(c); return !got.empty(); }));
    CHECK(got == (std::vector<sfa::net::ChatLine>{{"Spock", "Hallo!"}}));
    host.key(0x0d); type(host, "Ja"); host.key(0x0d);
    got.clear();
    CHECK(pump(host, cl, [&] { for (auto& c : cl.take_chat()) got.push_back(c); return !got.empty(); }));
    CHECK(got == (std::vector<sfa::net::ChatLine>{{"Kirk", "Ja"}}));
    cl.key(0x0d); type(cl, "weg"); cl.key(0x1b);   // ESC: nothing sent
    CHECK(!cl.chat_active() && cl.take_chat().empty());
    cl.key(0x0d); cl.key(0x0d);   // empty: only closes
    CHECK(!cl.chat_active() && cl.take_chat().empty());
    cl.key(0x0d);
    for (int i = 0; i < 80; ++i) cl.key('x');
    CHECK(cl.chat_line().size() == size_t(NetLobby::kMaxChat) + 1);   // at most 70 characters + dash
    host.end(); cl.end();
}

TEST("Net lobby: host leaves (0x463f90) → first player becomes host, the others sign on anew there") {
    const uint16_t port = 47717;
    NetLobby host, a, b;
    auto pump3 = [&](const std::function<bool()>& done) {
        for (uint32_t t = 0; t < 4000; t += 5) {
            host.poll(t); a.poll(t); b.poll(t);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    };
    host.begin(false, scenarios(), env(), port, std::nullopt, "Kirk");
    host.button(10); host.button(12); host.button(16);
    for (const auto& guest : {std::pair<NetLobby*, const char*>{&a, "Spock"}, {&b, "Sulu"}}) {
        NetLobby* const l = guest.first;
        const char* const name = guest.second;
        l->begin(true, scenarios(), env(), port, sfa::net::Endpoint{sfa::net::kLoopback, port}, name);
        CHECK(pump3([&] { return !l->rows(0).empty(); }));
        l->button(10); l->button(12);
        CHECK(pump3([&] { return l->state() == 5; }));
        l->select(0, 1);
        l->button(16);
        CHECK(pump3([&] { return l->state() == 7; }));
    }
    CHECK(pump3([&] { return host.rows(0).size() == 3 && b.rows(0).size() == 3; }));
    CHECK(host.roster()[1].callsign == "Spock");
    host.button(20);   // PREVIOUS: clear up the game, hand over before
    CHECK(host.result() == NetLobby::Result::Back);
    CHECK(pump3([&] { return !a.joining() && b.rows(0).size() == 2 && a.rows(0).size() == 2 && a.rows(0)[1] == "Sulu: Constitution Class"; }));
    CHECK(a.state() == 7 && a.button_visible(21) && a.status_text() == "#371");   // 0x173: now game master
    CHECK(a.rows(0)[0] == "Spock: Constitution Class" && a.rows(0)[1] == "Sulu: Constitution Class");
    CHECK(b.joining() && b.result() == NetLobby::Result::Running && b.state() == 7);
    a.button(21);
    CHECK(pump3([&] { return b.result() == NetLobby::Result::Start; }));
    a.end(); b.end();
}
