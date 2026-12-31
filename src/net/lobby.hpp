#pragma once

// Network lobby over TCP/IP (port addition, stage 2). The original looks for games by IPX broadcast
// (every 2000 ms "Looking for games", 0x4588b0) and keeps the player list at the host (0x601df8, at most 16 slots).
// Here: search by UDP broadcast in the home network (project decision: automatic) plus optionally the SETUP address directly,
// lobby by TCP. Text lines, fields separated by tabs:
//   UDP  seeker → "SFA1 FIND"; host → "SFA1 GAME\t<scenario file>\t<call sign>\t<players>\t<maximum>"
//   TCP  player → "JOIN\t<call sign>", "SHIP\t<ship>\t<team>"; host → "OK", "NAME" (call sign taken, SDB 0x179),
//        "FULL" (game full, SDB 0x177), "ROSTER\t<call sign>\x1f<ship>\x1f<team>\t…", "DROP" (dropped, SDB 0x169), "START",
//        "TEAMFULL" (team full, SDB 0x250, 0x461430/0x460f6b), "HOST\t<call sign>\t<IPv4>" (host leaves, successor, 0x463f90),
//        "CLOSED" (running game with flag=closed, reason 1, SDB 0x178, 0x461090);
//   chat (netchat, 0x45d080/0x45d0e0): player → "CHAT\t<text>"; host → "CHAT\t<call sign>\t<text>" to everybody else.
// Game progress over the network (synchronising the N scripts) is stage 3 and not included here.

#include "net/socket.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sfa::net {

constexpr uint32_t kFindInterval = 2000;   // 0x4588b0: search every 2000 ms
constexpr uint32_t kGameTimeout = 6000;    // a game disappears after three missing answers (port)

struct GameAd {
    Endpoint host;            // TCP address of the host (port = lobby port)
    std::string scenario;     // file of the scenario without extension, e.g. "N04"
    std::string host_name;    // call sign of the host
    int players = 0, max = 0;
    uint32_t seen = 0;
};

struct ChatLine { std::string from, text; bool operator==(const ChatLine&) const = default; };

struct Player {
    std::string callsign, ship;   // ship: load name (NDF "ship="), empty = none yet
    int team = 0;                 // 0 without teams, 1 team A, 2 team B
    bool operator==(const Player&) const = default;
};

std::string clean_field(const std::string& s);   // tab, line end and 0x1f removed
bool same_name(const std::string& a, const std::string& b);   // strcmpi like 0x45c330

class GameFinder {
public:
    bool open(uint16_t port, std::optional<Endpoint> extra = std::nullopt);   // extra: SETUP address (outside the home network)
    void close() { udp_.close(); games_.clear(); }
    bool is_open() const { return udp_.is_open(); }
    void poll(uint32_t now);
    const std::vector<GameAd>& games() const { return games_; }
private:
    Udp udp_;
    uint16_t port_ = 0;
    std::optional<Endpoint> extra_;
    uint32_t last_find_ = 0;
    bool sent_ = false;
    std::vector<GameAd> games_;
};

class LobbyHost {
public:
    // team_max > 0: team game, at most team_max per team (0x461430: then only the team counts, not gamemax; 16 slots)
    // closed: NDF flag=closed (flag 4, 0x45c802) – no joining a running game
    bool open(uint16_t port, const std::string& scenario, int max, const Player& me, int team_max = 0, bool closed = false);
    void close();
    bool is_open() const { return tcp_.is_open(); }
    void poll();
    void set_me(const Player& me);                   // own entry (slot 0)
    const std::vector<Player>& roster() const { return roster_; }
    bool drop(const std::string& callsign);          // button DROP (0x45fc20); not oneself (SDB 0x17e)
    void start();                                    // START (0x464180): notify all players
    void chat(const std::string& text);              // own chat line to everybody (0x464ee0)
    std::vector<ChatLine> take_chat();               // received chat lines (already passed on to the others)
    std::string abdicate();                          // 0x463f90: the first player becomes host (HOST to everybody); call sign or empty
    bool hand_over(const std::string& callsign);     // HOST with call sign and address of this player to everybody
    void resume(const std::vector<std::string>& players);   // successor during the game: these call signs reconnect and get START right away
    // Game progress (stage 3): lines "G\t…" after START; the host passes each one on to the others (star)
    void send_game(const std::string& payload);
    std::vector<std::string> take_game() { return std::exchange(game_, {}); }
    std::vector<std::string> take_lost() { return std::exchange(lost_, {}); }   // connections lost after START (call signs)
    std::vector<Player> take_late() { return std::exchange(late_, {}); }       // joined after START, ship chosen (jip, 0x461090)
    void start_late(const std::string& callsign, const std::vector<std::string>& game);   // START and game lines to a latecomer
    void send_game_to(const std::string& callsign, const std::string& payload);          // game line only to this player
private:
    struct Peer { TcpStream s; std::string callsign; bool joined = false, late = false; };   // late: got START or is marked for it
    void broadcast_roster();
    Udp udp_;
    TcpListener tcp_;
    std::string scenario_;
    int max_ = 0, team_max_ = 0;
    std::vector<Player> roster_;
    std::vector<ChatLine> chat_;
    std::vector<std::string> game_;
    std::vector<std::unique_ptr<Peer>> peers_;
    bool started_ = false, closed_ = false;
    std::vector<std::string> lost_;
    std::vector<Player> late_;
    std::vector<std::string> resume_;
};

class LobbyClient {
public:
    enum class State { Idle, Connecting, Connected, Joining, Joined, NameTaken, Full, TeamFull, Closed, Dropped, Started, Lost, BecomeHost, Moved };
    bool connect(const Endpoint& host);
    void close() { s_.close(); state_ = State::Idle; roster_.clear(); }
    void join(const std::string& callsign);
    void set_ship(const std::string& ship, int team);
    void chat(const std::string& text);
    void poll();
    State state() const { return state_; }
    const std::vector<Player>& roster() const { return roster_; }
    std::vector<ChatLine> take_chat() { return std::exchange(chat_, {}); }
    const Endpoint& new_host() const { return new_host_; }   // State::Moved: address of the successor (port as before)
    const std::string& new_master() const { return new_master_; }   // State::Moved: call sign of the successor
    void send_game(const std::string& payload);              // game line to the host (who passes it on)
    std::vector<std::string> take_game() { return std::exchange(game_, {}); }
private:
    void take_host(const std::string& callsign, const std::string& ip);   // HOST: become host oneself or move to the successor
    TcpStream s_;
    Endpoint host_;
    Endpoint new_host_;
    std::string callsign_, new_master_;
    std::vector<ChatLine> chat_;
    std::vector<std::string> game_;
    State state_ = State::Idle;
    std::vector<Player> roster_;
};

} // namespace sfa::net
