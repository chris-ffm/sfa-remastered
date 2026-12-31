#include "net/lobby.hpp"

#include <algorithm>
#include <cctype>

namespace sfa::net {

namespace {

const std::string kFind = "SFA1 FIND";
const std::string kGame = "SFA1 GAME";

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t a = 0;
    for (;;) {
        const size_t b = s.find(sep, a);
        out.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) return out;
        a = b + 1;
    }
}

int to_int(const std::string& s) {
    int v = 0;
    for (const char c : s) { if (c < '0' || c > '9') return 0; v = v * 10 + (c - '0'); if (v > 1000000) return 0; }
    return v;
}

} // namespace

std::string clean_field(const std::string& s) {
    std::string out;
    for (const char c : s) if (c != '\t' && c != '\n' && c != '\r' && c != '\x1f') out += c;
    return out;
}

bool same_name(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

// --- GameFinder ---

bool GameFinder::open(uint16_t port, std::optional<Endpoint> extra) {
    games_.clear();
    sent_ = false;
    port_ = port;
    extra_ = extra;
    return udp_.open(0);
}

void GameFinder::poll(uint32_t now) {
    if (!udp_.is_open()) return;
    if (!sent_ || now - last_find_ >= kFindInterval) {   // 0x4588b0: every 2000 ms
        sent_ = true;
        last_find_ = now;
        udp_.send({kBroadcast, port_}, kFind);
        if (extra_) udp_.send(*extra_, kFind);
    }
    std::string d;
    Endpoint from;
    while (udp_.recv(d, from)) {
        const auto f = split(d, '\t');
        if (f.size() != 5 || f[0] != kGame) continue;
        GameAd ad{{from.ip, from.port}, f[1], f[2], to_int(f[3]), to_int(f[4]), now};
        auto it = std::find_if(games_.begin(), games_.end(), [&](const GameAd& g) { return g.host == ad.host; });
        if (it != games_.end()) *it = ad;
        else if (games_.size() < 12) games_.push_back(ad);   // 0x458660: at most 12 games
    }
    std::erase_if(games_, [&](const GameAd& g) { return now - g.seen > kGameTimeout; });
}

// --- LobbyHost ---

bool LobbyHost::open(uint16_t port, const std::string& scenario, int max, const Player& me, int team_max, bool closed) {
    close();
    closed_ = closed;
    scenario_ = clean_field(scenario);
    max_ = max;
    team_max_ = team_max;
    roster_ = {me};
    if (!tcp_.open(port)) return false;
    if (!udp_.open(port)) { tcp_.close(); return false; }
    return true;
}

void LobbyHost::close() {
    started_ = closed_ = false;
    lost_.clear();
    late_.clear();
    resume_.clear();
    peers_.clear();
    roster_.clear();
    chat_.clear();
    udp_.close();
    tcp_.close();
}

void LobbyHost::set_me(const Player& me) {
    if (roster_.empty()) return;
    roster_[0] = me;
    broadcast_roster();
}

void LobbyHost::broadcast_roster() {
    std::string line = "ROSTER";
    for (const auto& p : roster_) line += "\t" + clean_field(p.callsign) + "\x1f" + clean_field(p.ship) + "\x1f" + std::to_string(p.team);
    for (auto& pe : peers_) if (pe->joined) pe->s.send_line(line);
}

void LobbyHost::poll() {
    if (!tcp_.is_open()) return;
    std::string d;
    Endpoint from;
    while (udp_.recv(d, from))
        if (d == kFind && !roster_.empty())
            udp_.send(from, kGame + "\t" + scenario_ + "\t" + clean_field(roster_[0].callsign) + "\t" + std::to_string(roster_.size()) + "\t" + std::to_string(max_));
    while (auto s = tcp_.accept()) {
        auto pe = std::make_unique<Peer>();
        pe->s = std::move(*s);
        peers_.push_back(std::move(pe));
    }
    bool changed = false;
    for (auto& pe : peers_) {
        for (const auto& line : pe->s.poll()) {
            const auto f = split(line, '\t');
            if (f[0] == "JOIN" && f.size() == 2 && !pe->joined) {
                const std::string cs = clean_field(f[1]);
                const bool back = std::any_of(resume_.begin(), resume_.end(), [&](const std::string& r) { return same_name(r, cs); });
                if (started_ && closed_ && !back) pe->s.send_line("CLOSED");   // 0x461090: "This is a closed netgame…", reason 1
                else if (cs.empty() || std::any_of(roster_.begin(), roster_.end(), [&](const Player& p) { return same_name(p.callsign, cs); })) pe->s.send_line("NAME");
                else if (int(roster_.size()) >= (team_max_ > 0 ? 16 : max_)) pe->s.send_line("FULL");   // team game: only the 16 slots
                else { pe->joined = true; pe->callsign = cs; roster_.push_back({cs, "", 0}); pe->s.send_line("OK"); changed = true; }
            } else if (f[0] == "SHIP" && f.size() == 3 && pe->joined) {
                const int team = std::clamp(to_int(f[2]), 0, 2);
                // 0x461430: in a team game the players of the team count against teamamax; full → refused (0x460f00 reason 0 → SDB 0x250)
                const auto in_team = std::count_if(roster_.begin(), roster_.end(), [&](const Player& p) { return p.team == team && !same_name(p.callsign, pe->callsign); });
                if (team_max_ > 0 && team > 0 && in_team >= team_max_) {
                    pe->s.send_line("TEAMFULL");
                    std::erase_if(roster_, [&](const Player& p) { return &p != &roster_[0] && same_name(p.callsign, pe->callsign); });
                    pe->joined = false;
                } else for (auto& p : roster_) if (same_name(p.callsign, pe->callsign)) {
                    p.ship = clean_field(f[1]); p.team = team;
                    if (started_ && !pe->late) {   // joining a running game; whoever returns after a change of host keeps playing right away
                        pe->late = true;
                        if (std::erase_if(resume_, [&](const std::string& r) { return same_name(r, p.callsign); })) pe->s.send_line("START");
                        else late_.push_back(p);
                    }
                }
                changed = true;
            } else if (f[0] == "CHAT" && f.size() == 2 && pe->joined) {   // pass on (netchatRelayMessage 0x45d0e0)
                const ChatLine c{pe->callsign, clean_field(f[1])};
                chat_.push_back(c);
                for (auto& o : peers_) if (o->joined && o.get() != pe.get()) o->s.send_line("CHAT\t" + c.from + "\t" + c.text);
            } else if (f[0] == "G" && pe->joined && line.size() > 2) {   // game line: evaluate it here and pass it on to the others
                game_.push_back(line.substr(2));
                for (auto& o : peers_) if (o->joined && o.get() != pe.get()) o->s.send_line(line);
            }
        }
        pe->s.poll();   // send replies out at once
    }
    // broken connections: slot free
    for (auto& pe : peers_)
        if (!pe->s.is_open() && pe->joined) {
            if (started_) lost_.push_back(pe->callsign);
            std::erase_if(roster_, [&](const Player& p) { return &p != &roster_[0] && same_name(p.callsign, pe->callsign); });
            pe->joined = false;
            changed = true;
        }
    std::erase_if(peers_, [](const auto& pe) { return !pe->s.is_open(); });
    if (changed) broadcast_roster();
    for (auto& pe : peers_) pe->s.poll();
}

bool LobbyHost::drop(const std::string& callsign) {
    if (roster_.empty() || same_name(roster_[0].callsign, callsign)) return false;   // 0x45c146: not oneself
    for (auto& pe : peers_)
        if (pe->joined && same_name(pe->callsign, callsign)) {
            pe->s.send_line("DROP");
            pe->s.poll();
            pe->s.close();
            pe->joined = false;
            std::erase_if(roster_, [&](const Player& p) { return &p != &roster_[0] && same_name(p.callsign, callsign); });
            broadcast_roster();
            return true;
        }
    return false;
}

void LobbyHost::chat(const std::string& text) {
    if (roster_.empty()) return;
    for (auto& pe : peers_) if (pe->joined) pe->s.send_line("CHAT\t" + clean_field(roster_[0].callsign) + "\t" + clean_field(text));
}

std::vector<ChatLine> LobbyHost::take_chat() { return std::exchange(chat_, {}); }

std::string LobbyHost::abdicate() {
    // 0x463f90 offers the slot in turn (message 0x14, waiting 2000 ms each for 0x15); here the first player of the list,
    // everybody learns successor and address and reconnects (port: only the host has the list)
    for (size_t i = 1; i < roster_.size(); ++i) if (hand_over(roster_[i].callsign)) return roster_[i].callsign;
    return {};
}

bool LobbyHost::hand_over(const std::string& callsign) {
    for (auto& pe : peers_)
        if (pe->joined && same_name(pe->callsign, callsign))
            if (const auto ep = pe->s.peer()) {
                for (auto& o : peers_) if (o->joined) { o->s.send_line("HOST\t" + pe->callsign + "\t" + ip_text(ep->ip)); o->s.poll(); }
                return true;
            }
    return false;
}

void LobbyHost::resume(const std::vector<std::string>& players) {
    started_ = true;
    resume_ = players;
}

void LobbyHost::send_game(const std::string& payload) {
    for (auto& pe : peers_) if (pe->joined) pe->s.send_line("G\t" + payload);
}

void LobbyHost::start() {
    started_ = true;
    for (auto& pe : peers_) if (pe->joined) { pe->late = true; pe->s.send_line("START"); pe->s.poll(); }
}

void LobbyHost::send_game_to(const std::string& callsign, const std::string& payload) {
    for (auto& pe : peers_) if (pe->joined && same_name(pe->callsign, callsign)) pe->s.send_line("G\t" + payload);
}

void LobbyHost::start_late(const std::string& callsign, const std::vector<std::string>& game) {
    for (auto& pe : peers_)
        if (pe->joined && same_name(pe->callsign, callsign)) {
            pe->s.send_line("START");
            for (const auto& g : game) pe->s.send_line("G\t" + g);
            pe->s.poll();
        }
}

// --- LobbyClient ---

bool LobbyClient::connect(const Endpoint& host) {
    roster_.clear();
    chat_.clear();
    host_ = host;
    state_ = s_.connect(host) ? State::Connecting : State::Lost;
    return state_ == State::Connecting;
}

void LobbyClient::join(const std::string& callsign) {
    callsign_ = clean_field(callsign);
    s_.send_line("JOIN\t" + clean_field(callsign));
    state_ = State::Joining;
}

void LobbyClient::set_ship(const std::string& ship, int team) {
    s_.send_line("SHIP\t" + clean_field(ship) + "\t" + std::to_string(team));
}

void LobbyClient::chat(const std::string& text) { s_.send_line("CHAT\t" + clean_field(text)); }

void LobbyClient::send_game(const std::string& payload) { s_.send_line("G\t" + payload); }

void LobbyClient::take_host(const std::string& callsign, const std::string& ip) {
    if (same_name(callsign, callsign_)) state_ = State::BecomeHost;   // 0x461de0: "Master has chosen me to assume the throne!"
    else if (const auto a = resolve_ipv4(ip)) { new_host_ = {*a, host_.port}; new_master_ = callsign; state_ = State::Moved; }   // 0x462070
}

void LobbyClient::poll() {
    if (state_ == State::Idle || state_ == State::Lost || state_ == State::Dropped || state_ == State::BecomeHost || state_ == State::Moved) return;
    if (state_ == State::Started) {   // game progress: game lines, plus HOST (host leaves during the game, K76)
        for (const auto& line : s_.poll()) {
            if (line.size() > 2 && line.compare(0, 2, "G\t") == 0) game_.push_back(line.substr(2));
            else if (const auto f = split(line, '\t'); f[0] == "HOST" && f.size() == 3) take_host(f[1], f[2]);
        }
        if (state_ != State::Started) s_.close();
        return;
    }
    if (state_ == State::Connecting && s_.connected()) state_ = State::Connected;
    for (const auto& line : s_.poll()) {
        const auto f = split(line, '\t');
        if (f[0] == "OK" && state_ == State::Joining) state_ = State::Joined;
        else if (f[0] == "NAME") state_ = State::NameTaken;
        else if (f[0] == "FULL") state_ = State::Full;
        else if (f[0] == "TEAMFULL") state_ = State::TeamFull;
        else if (f[0] == "CLOSED") state_ = State::Closed;
        else if (f[0] == "CHAT" && f.size() == 3) chat_.push_back({f[1], f[2]});
        else if (f[0] == "HOST" && f.size() == 3) {
            take_host(f[1], f[2]);
            if (state_ == State::BecomeHost || state_ == State::Moved) { s_.close(); return; }
        }
        else if (f[0] == "DROP") state_ = State::Dropped;
        else if (f[0] == "START") state_ = State::Started;
        else if (f[0] == "G" && state_ == State::Started && line.size() > 2) game_.push_back(line.substr(2));   // right after START
        else if (f[0] == "ROSTER") {
            roster_.clear();
            for (size_t i = 1; i < f.size(); ++i) {
                const auto p = split(f[i], '\x1f');
                if (p.size() == 3) roster_.push_back({p[0], p[1], std::clamp(to_int(p[2]), 0, 2)});
            }
        }
    }
    if (!s_.is_open() && state_ != State::Dropped && state_ != State::Started && state_ != State::NameTaken && state_ != State::Full && state_ != State::TeamFull && state_ != State::Closed) state_ = State::Lost;
}

} // namespace sfa::net
