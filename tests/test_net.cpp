#include "net/lobby.hpp"
#include "test.hpp"

#include <chrono>
#include <functional>
#include <thread>

using namespace sfa::net;

namespace {

// query all sides until the condition holds (real sockets over 127.0.0.1, at most 3 s)
bool pump(const std::function<void(uint32_t)>& step, const std::function<bool()>& done) {
    for (uint32_t t = 0; t < 3000; t += 5) {
        step(t);
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

uint16_t test_port(int i) { return uint16_t(47700 + i); }

} // namespace

TEST("Net lobby: find game (SETUP address 127.0.0.1), join, choose ship, list, start") {
    const uint16_t port = test_port(0);
    LobbyHost host;
    CHECK(host.open(port, "N04", 8, {"Kirk", "USS Enterprise", 0}));
    GameFinder finder;
    CHECK(finder.open(port, Endpoint{kLoopback, port}));
    CHECK(pump([&](uint32_t t) { host.poll(); finder.poll(t); }, [&] { return !finder.games().empty(); }));
    const GameAd ad = finder.games()[0];
    CHECK(ad.scenario == "N04" && ad.host_name == "Kirk" && ad.players == 1 && ad.max == 8 && ad.host.port == port);

    LobbyClient c;
    CHECK(c.connect(ad.host));
    CHECK(pump([&](uint32_t) { host.poll(); c.poll(); }, [&] { return c.state() == LobbyClient::State::Connected; }));
    c.join("kirk");   // call sign taken (strcmpi as 0x45c330)
    CHECK(pump([&](uint32_t) { host.poll(); c.poll(); }, [&] { return c.state() == LobbyClient::State::NameTaken; }));
    c.join("Spock");
    CHECK(pump([&](uint32_t) { host.poll(); c.poll(); }, [&] { return c.state() == LobbyClient::State::Joined; }));
    c.set_ship("Klingon D7", 0);
    CHECK(pump([&](uint32_t) { host.poll(); c.poll(); }, [&] { return c.roster().size() == 2 && c.roster()[1].ship == "Klingon D7"; }));
    CHECK(host.roster().size() == 2 && host.roster()[1] == (Player{"Spock", "Klingon D7", 0}));
    CHECK(c.roster()[0] == (Player{"Kirk", "USS Enterprise", 0}));
    host.start();
    CHECK(pump([&](uint32_t) { host.poll(); c.poll(); }, [&] { return c.state() == LobbyClient::State::Started; }));
}

TEST("Net lobby: game full, drop (not yourself), a lost connection frees the slot") {
    const uint16_t port = test_port(1);
    LobbyHost host;
    CHECK(host.open(port, "N06", 2, {"Kirk", "", 0}));
    LobbyClient a, b;
    CHECK(a.connect({kLoopback, port}) && b.connect({kLoopback, port}));
    auto step = [&](uint32_t) { host.poll(); a.poll(); b.poll(); };
    CHECK(pump(step, [&] { return a.state() == LobbyClient::State::Connected && b.state() == LobbyClient::State::Connected; }));
    a.join("Sulu");
    CHECK(pump(step, [&] { return a.state() == LobbyClient::State::Joined; }));
    b.join("Uhura");
    CHECK(pump(step, [&] { return b.state() == LobbyClient::State::Full; }));
    CHECK(!host.drop("KIRK"));                 // not yourself (SDB 0x17e)
    CHECK(host.drop("sulu"));
    CHECK(pump(step, [&] { return a.state() == LobbyClient::State::Dropped; }));
    CHECK(host.roster().size() == 1);

    LobbyClient c;
    CHECK(c.connect({kLoopback, port}));
    auto step2 = [&](uint32_t) { host.poll(); c.poll(); };
    CHECK(pump(step2, [&] { return c.state() == LobbyClient::State::Connected; }));
    c.join("Chekov");
    CHECK(pump(step2, [&] { return host.roster().size() == 2; }));
    c.close();
    CHECK(pump(step2, [&] { return host.roster().size() == 1; }));
    CHECK(host.take_lost().empty());           // before START only slot free, no sign off in the game

    LobbyClient d;                             // after START: break reported as forced leaving (0x0b)
    CHECK(d.connect({kLoopback, port}));
    auto step3 = [&](uint32_t) { host.poll(); d.poll(); };
    CHECK(pump(step3, [&] { return d.state() == LobbyClient::State::Connected; }));
    d.join("Chekov");
    CHECK(pump(step3, [&] { return d.state() == LobbyClient::State::Joined; }));
    host.start();
    CHECK(pump(step3, [&] { return d.state() == LobbyClient::State::Started; }));
    d.close();
    CHECK(pump(step3, [&] { return host.roster().size() == 1; }));
    const auto lost = host.take_lost();
    CHECK(lost.size() == 1 && lost[0] == "Chekov" && host.take_lost().empty());
    host.close();
}

TEST("Net lobby: joining the running game (jip, 0x461090) only with the ship; flag=closed refuses (reason 1)") {
    for (const bool closed : {false, true}) {
        const uint16_t port = test_port(closed ? 3 : 2);
        LobbyHost host;
        CHECK(host.open(port, "N04", 4, {"Kirk", "", 0}, 0, closed));
        host.start();
        LobbyClient late;
        CHECK(late.connect({kLoopback, port}));
        auto step = [&](uint32_t) { host.poll(); late.poll(); };
        CHECK(pump(step, [&] { return late.state() == LobbyClient::State::Connected; }));
        late.join("Sulu");
        if (closed) {
            CHECK(pump(step, [&] { return late.state() == LobbyClient::State::Closed; }));
            CHECK(host.take_late().empty() && host.roster().size() == 1);
            continue;
        }
        CHECK(pump(step, [&] { return late.state() == LobbyClient::State::Joined; }));
        CHECK(host.take_late().empty());       // still without ship
        late.set_ship("USS Enterprise", 0);
        std::vector<Player> got;
        CHECK(pump(step, [&] { for (auto& p : host.take_late()) got.push_back(p); return !got.empty(); }));
        CHECK(got.size() == 1 && got[0].callsign == "Sulu" && got[0].ship == "USS Enterprise");
        late.set_ship("USS Enterprise", 0);    // reported only once
        host.start_late("sulu", {"6\t1\tSulu\tUSS Enterprise\t0"});
        CHECK(pump(step, [&] { return late.state() == LobbyClient::State::Started; }));
        CHECK(host.take_late().empty());
        std::vector<std::string> g;
        CHECK(pump(step, [&] { for (auto& l : late.take_game()) g.push_back(l); return !g.empty(); }));
        CHECK(g.size() == 1 && g[0] == "6\t1\tSulu\tUSS Enterprise\t0");
        host.close();
    }
}

TEST("Net lobby: host gone → players \"connection lost\"; the game disappears from the search") {
    const uint16_t port = test_port(2);
    auto host = std::make_unique<LobbyHost>();
    CHECK(host->open(port, "N01", 8, {"Kirk", "", 0}));
    GameFinder finder;
    CHECK(finder.open(port, Endpoint{kLoopback, port}));
    LobbyClient c;
    CHECK(c.connect({kLoopback, port}));
    uint32_t now = 0;
    CHECK(pump([&](uint32_t t) { now = t; host->poll(); finder.poll(t); c.poll(); }, [&] { return !finder.games().empty() && c.state() == LobbyClient::State::Connected; }));
    host.reset();
    CHECK(pump([&](uint32_t) { c.poll(); }, [&] { return c.state() == LobbyClient::State::Lost; }));
    finder.poll(now + kGameTimeout + 1);
    CHECK(finder.games().empty());
}

TEST("Net lobby: fields without separators, call signs compared case insensitively") {
    CHECK(clean_field("a\tb\nc\x1f" "d") == "abcd");
    CHECK(same_name("Kirk", "KIRK") && !same_name("Kirk", "Kir"));
    CHECK(resolve_ipv4("127.0.0.1") == kLoopback);
    CHECK(ip_text(0xc0a80114) == "192.168.1.20");
}
