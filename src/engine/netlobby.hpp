#pragma once

// Network lobby of the network page (menu 6), substates 2–7 of the original (table 0x5c6178, button dispatcher 0x45b7e0, netface.c),
// port stage 2 over TCP/IP (src/net/lobby.hpp). Pure logic without display; the engine draws and passes on clicks and keys.
//   2 choose scenario (host) or choose open game (player)                        init 0x4582f0, buttons 10 ACTION, 9 PREVIOUS
//   3 call sign                                                                 init 0x458a30, buttons 12 ACTION, 11 PREVIOUS
//   4 team and ship (scenario with "flag=teams")                                init 0x458dc0, buttons 14 DONE, 13 PREVIOUS
//   5 ship                                                                       init 0x4592b0, buttons 16 ACTION, 15 PREVIOUS
//   6 waiting with teams                                                         init 0x45af30, buttons 18 START, 19 DROP, 17 PREVIOUS
//   7 waiting without teams                                                      init 0x459620, buttons 21 START, 20 PREVIOUS
// PREVIOUS in 2/6/7 dismantles the game (0x45b7a0) and leads to the protocol page (state 0).

#include "net/lobby.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sfa::engine {

// scenario from SCRIPTS/<file>.NDF; name and text from <file><language>.SDB no. 0/1, otherwise from the NDF (0x45c5b0 → 0x45cb60/0x45cb00)
struct NetScenario {
    std::string file;                        // "N04"
    std::string script;                      // NDF "file=", e.g. "n04.int" (argument of networkStart, 0x44c26e)
    std::string name, text;
    int max = 16;                            // "gamemax", missing → 16 (0x457120)
    int team_max = 16;                       // "teamamax" for both teams (0x457120: types 5 and 6 both read "teamamax"), missing → 16
    bool teams = false, closed = false;      // "flag=teams" / "flag=closed" (0x45c5b0 type 0xd)
    std::vector<std::string> ships, ships_a, ships_b;   // load names ("ship=", "shipteama=", "shipteamb=")
    std::vector<std::string> badnames;       // call signs not permitted (0x45c330, SDB 0x14c)
    std::string team_a, team_b;              // "teamaname=" / "teambname=" (title "%s %s" with SDB 0x155/0x156)
};

NetScenario parse_ndf(const std::string& file, const std::string& text);

class NetLobby {
public:
    struct Env {
        std::function<std::string(int)> sdb;                           // SFA_??.SDB
        std::function<std::string(const std::string&)> ship_class;      // load name → class name (ALIAS.TXT, 0x45f060)
    };
    enum class Result { Running, Back, Start };

    void begin(bool join, std::vector<NetScenario> scenarios, Env env, uint16_t port, std::optional<net::Endpoint> extra, std::string callsign);
    void end();                                 // dismantle the game, close the connections
    void poll(uint32_t now);
    int state() const { return state_; }
    bool joining() const { return join_; }
    Result result() const { return result_; }
    int back_message() const { return back_msg_; }   // after Result::Back: SDB message for the protocol page (0 = none)
    void button(int id);
    void select(int list, int row);             // list 0 (or team A), 1 = team B
    void key(int code);                         // state 3: type the call sign (printable characters, 8 = backspace); 6/7: chat (0x45a960)

    // display
    std::vector<std::string> rows(int list) const;
    int selected(int list) const;
    int team_list() const { return team_list_; }  // chosen team list (states 4/6) [0x6012e0]
    bool button_visible(int id) const;
    static constexpr int button_y(int id) { return id == 19 ? 336 : (id % 2 == 0 && id != 20) || id == 21 ? 288 : 312; }
    std::string status_text() const;
    bool status_red() const { return status_red_; }
    const std::string& callsign() const { return callsign_; }
    bool take_callsign_changed() { const bool c = callsign_changed_; callsign_changed_ = false; return c; }   // 0x4437f0: options.cfg
    const NetScenario* scenario() const { return scen_ >= 0 ? &scenarios_[size_t(scen_)] : nullptr; }
    std::string picture_ship() const;            // state 5: loading name of the chosen ship (picture 0x45de50)
    const std::vector<net::Player>& roster() const;
    bool chat_active() const { return chat_len_ >= 0; }       // input line "chat input" open (0x45d020)
    std::string chat_line() const;                            // text with a turning bar (0x45cf50)
    std::vector<net::ChatLine> take_chat() { return std::exchange(chat_in_, {}); }   // to be shown (0x40b6b0), also one's own
    static constexpr int kMaxChat = 0x46;                     // 0x45cef9: at most 70 characters

    // course of the game after START (stage 3): the connection stays open, game lines run through the host
    int my_slot() const;                                      // own slot in the player list (0 = host)
    void send_game(const std::string& line) { if (join_) client_.send_game(line); else host_.send_game(line); }
    std::vector<std::string> pump_game();                     // poll and fetch received game lines
    std::vector<std::string> take_lost() { return join_ ? std::vector<std::string>{} : host_.take_lost(); }   // host: players whose connection broke
    std::vector<net::Player> take_late() { return join_ ? std::vector<net::Player>{} : host_.take_late(); }   // host: joiners of the running game
    void start_late(const std::string& callsign, const std::vector<std::string>& game) { if (!join_) host_.start_late(callsign, game); }
    // change of host in the game (K76): the host hands over (HOST), the successor opens the lobby anew, the others reconnect
    // there and report call sign and ship as when changing in the lobby
    bool hand_over(const std::string& callsign) { return !join_ && host_.hand_over(callsign); }
    void send_game_to(const std::string& callsign, const std::string& line) { if (!join_) host_.send_game_to(callsign, line); }
    enum class Handover { None, Master, Moved };
    Handover handover(uint32_t now, std::string& master);   // after pump_game: new host (call sign in master)
    bool become_host(const std::vector<std::string>& players);   // successor: open the lobby, these call signs come back

    static constexpr int kMaxCallsign = 20;      // line editor 0x5409b0 with 0x14 characters

private:
    void go(int state);
    void set_status(int sdb, bool red = false, std::vector<std::string> args = {}, std::string prefix = {});
    void back_to_protocol();
    void back_to_games(int msg, std::vector<std::string> args = {});   // 0x460560 + 0x45d130: give up the game, state 2 with a message
    void chat_key(int code);
    void leave_host();                           // 0x463e30 → 0x463f90: the host hands over
    void joined();                               // call sign accepted: continue to state 4 or 5
    void enter_wait();
    std::vector<std::string> ship_list(int team) const;   // 0 without teams, 1 A, 2 B
    std::string player_row(const net::Player& p) const;
    int find_scenario(const std::string& file) const;

    bool join_ = false;
    int state_ = 2;
    Result result_ = Result::Running;
    std::vector<NetScenario> scenarios_;
    std::vector<int> order_;                     // state 2 (host): scenarios sorted by name (qsort 0x458890)
    Env env_;
    uint16_t port_ = 0;
    int scen_ = -1;
    std::string callsign_;
    bool callsign_changed_ = false;
    int sel_[2] = {0, 0};
    int team_list_ = 0;
    int status_sdb_ = 0;
    std::vector<std::string> status_args_;
    std::string status_prefix_;
    bool status_red_ = false;
    std::string ship_;
    int team_ = 0;
    bool join_sent_ = false, is_joined_ = false;
    net::GameFinder finder_;
    std::vector<net::GameAd> games_;             // state of the list in state 2 (player)
    net::LobbyHost host_;
    net::LobbyClient client_;
    std::optional<net::Endpoint> extra_;
    std::string game_host_;                      // call sign of the host of the chosen game
    int back_msg_ = 0;
    int chat_len_ = -1;                          // [0x5c61dc]: −1 = no input
    std::string chat_buf_;                       // 0x601398
    int chat_spin_ = 0;                          // [0x6012fc]: spinner "\" / "/"
    uint32_t chat_blink_ = 0;                    // [0x601318]: redraw every 250 ms
    std::vector<net::ChatLine> chat_in_;
    uint32_t now_ = 0;
    uint32_t moved_until_ = 0;                   // successor of the host: reconnect until this time
    bool rejoin_ = false;
};

} // namespace sfa::engine
