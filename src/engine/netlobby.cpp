#include "engine/netlobby.hpp"

#include <algorithm>
#include <cctype>

namespace sfa::engine {

namespace {

std::string lower_str(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

// replace "%s" in order (sprintf of messages 0x177/0x179/0x186/0x259)
std::string format(const std::string& f, const std::vector<std::string>& args) {
    std::string out;
    size_t ai = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] == '%' && i + 1 < f.size() && f[i + 1] == 's') { if (ai < args.size()) out += args[ai++]; ++i; }
        else out += f[i];
    }
    return out;
}

} // namespace

NetScenario parse_ndf(const std::string& file, const std::string& text) {
    // lines "key=value", "#" = comment (N13X "#ship=Tenkai Star"); keys case-insensitive
    NetScenario sc;
    sc.file = file;
    size_t a = 0;
    while (a <= text.size()) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        const std::string line = trim(text.substr(a, b - a));
        a = b + 1;
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = lower_str(trim(line.substr(0, eq))), v = trim(line.substr(eq + 1));
        if (k == "file") sc.script = v;
        else if (k == "name") sc.name = v;
        else if (k == "text") sc.text = v;
        else if (k == "gamemax") { const int m = std::atoi(v.c_str()); if (m != 0) sc.max = m; }
        else if (k == "teamamax") { const int m = std::atoi(v.c_str()); if (m != 0) sc.team_max = m; }   // "teambmax" is not read by the original
        else if (k == "ship") sc.ships.push_back(v);
        else if (k == "shipteama") sc.ships_a.push_back(v);
        else if (k == "shipteamb") sc.ships_b.push_back(v);
        else if (k == "badname") sc.badnames.push_back(v);
        else if (k == "teamaname") sc.team_a = v;
        else if (k == "teambname") sc.team_b = v;
        else if (k == "flag") { if (lower_str(v) == "teams") sc.teams = true; else if (lower_str(v) == "closed") sc.closed = true; }
    }
    return sc;
}

void NetLobby::begin(bool join, std::vector<NetScenario> scenarios, Env env, uint16_t port, std::optional<net::Endpoint> extra, std::string callsign) {
    end();
    join_ = join;
    scenarios_ = std::move(scenarios);
    env_ = std::move(env);
    port_ = port;
    extra_ = extra;
    callsign_ = callsign.substr(0, size_t(kMaxCallsign));
    result_ = Result::Running;
    back_msg_ = 0;
    order_.clear();
    for (int i = 0; i < int(scenarios_.size()); ++i) order_.push_back(i);
    std::stable_sort(order_.begin(), order_.end(), [&](int x, int y) {   // qsort 0x458890 by the displayed name
        return lower_str(scenarios_[size_t(x)].name) < lower_str(scenarios_[size_t(y)].name); });
    if (join_) finder_.open(port_, extra_);   // 0x4588b0: the search runs in state 2
    go(2);
}

void NetLobby::end() {
    result_ = Result::Running;
    finder_.close();
    host_.close();
    client_.close();
    games_.clear();
    scen_ = -1;
    join_sent_ = is_joined_ = false;
    ship_.clear();
    team_ = 0;
    chat_len_ = -1;
    chat_buf_.clear();
    chat_in_.clear();
    rejoin_ = false;
}

const std::vector<net::Player>& NetLobby::roster() const { return join_ ? client_.roster() : host_.roster(); }

int NetLobby::my_slot() const {
    const auto& r = roster();
    for (size_t i = 0; i < r.size(); ++i) if (net::same_name(r[i].callsign, callsign_)) return int(i);
    return 0;
}

std::vector<std::string> NetLobby::pump_game() {
    if (join_) { client_.poll(); return client_.take_game(); }
    host_.poll();
    return host_.take_game();
}

NetLobby::Handover NetLobby::handover(uint32_t now, std::string& master) {
    if (!join_) return Handover::None;
    using S = net::LobbyClient::State;
    const S s = client_.state();
    if (rejoin_) {   // as in the lobby: log in again at the successor, START comes right after SHIP
        if (s == S::Connected) client_.join(callsign_);
        else if (s == S::Joined) { client_.set_ship(ship_, team_); rejoin_ = false; }
        else if (s == S::Lost && now < moved_until_) client_.connect(client_.new_host());   // the successor may not be listening yet
        else if (s != S::Connecting && s != S::Joining) rejoin_ = false;
        return Handover::None;
    }
    if (s == S::BecomeHost) { master = callsign_; return Handover::Master; }
    if (s == S::Moved) {
        master = client_.new_master();
        client_.connect(client_.new_host());
        rejoin_ = true;
        moved_until_ = now + 5000;
        return Handover::Moved;
    }
    return Handover::None;
}

bool NetLobby::become_host(const std::vector<std::string>& players) {
    const NetScenario* sc = scenario();
    client_.close();
    join_ = false;
    if (!host_.open(port_, sc ? sc->file : std::string(), sc ? sc->max : 16, {callsign_, ship_, team_}, sc && sc->teams ? sc->team_max : 0,
                    sc && sc->closed))
        return false;
    host_.resume(players);
    return true;
}

int NetLobby::find_scenario(const std::string& file) const {
    for (int i = 0; i < int(scenarios_.size()); ++i) if (net::same_name(scenarios_[size_t(i)].file, file)) return i;
    return -1;
}

void NetLobby::set_status(int sdb, bool red, std::vector<std::string> args, std::string prefix) {
    status_sdb_ = sdb;
    status_red_ = red;
    status_args_ = std::move(args);
    status_prefix_ = std::move(prefix);
}

std::string NetLobby::status_text() const {
    if (status_sdb_ == 0) return {};
    return status_prefix_ + format(env_.sdb(status_sdb_), status_args_);
}

void NetLobby::go(int state) {
    state_ = state;
    sel_[0] = sel_[1] = 0;   // [0x601310] = 0 in every init
    switch (state) {
    case 2: set_status(join_ ? 0x170 : 0x16f); break;   // 0x4582f0: player "choose game", host "start scenario"
    case 3:   // 0x458a30: without a call sign 0x171, otherwise "<call sign>" + 0x147 (", confirm your current call sign.")
        if (callsign_.empty()) set_status(0x171); else set_status(0x147, false, {}, callsign_);
        break;
    case 4: team_list_ = 0; set_status(0x148); break;   // 0x458dc0: [0x6012e0] = 0
    case 5: set_status(0x149); break;                   // 0x4592b0
    case 6:   // 0x45af30: host 0x173, list A selected if it has entries
        team_list_ = std::none_of(roster().begin(), roster().end(), [](const net::Player& p) { return p.team == 1; }) ? 1 : 0;
        set_status(join_ ? 0x174 : 0x173);
        break;
    case 7: set_status(join_ ? 0x174 : 0x173); break;   // 0x459620: player 0x174 ("press ENTER to chat"), host 0x173
    default: break;
    }
}

void NetLobby::leave_host() {
    if (!join_ && host_.is_open()) host_.abdicate();
}

void NetLobby::back_to_protocol() {   // 0x45b7a0: "Scrubbing game", state 0 (0x463e30: as host hand over first)
    leave_host();
    end();
    result_ = Result::Back;
}

void NetLobby::back_to_games(int msg, std::vector<std::string> args) {
    client_.close();
    join_sent_ = is_joined_ = rejoin_ = false;
    chat_len_ = -1;
    scen_ = -1;
    finder_.open(port_, extra_);
    games_.clear();
    go(2);
    set_status(msg, false, std::move(args));
}

std::vector<std::string> NetLobby::ship_list(int team) const {
    const NetScenario* sc = scenario();
    if (!sc) return {};
    return team == 1 ? sc->ships_a : team == 2 ? sc->ships_b : sc->ships;
}

std::string NetLobby::player_row(const net::Player& p) const {   // "%s: %s" (0x5c348c) call sign and class name
    return p.callsign + ": " + (p.ship.empty() ? std::string() : env_.ship_class(p.ship));
}

std::vector<std::string> NetLobby::rows(int list) const {
    std::vector<std::string> r;
    switch (state_) {
    case 2:
        if (list != 0) break;
        if (join_) {   // 0x458660: "%s's %s" (SDB 0x186) with call sign of the host and scenario name
            for (const auto& g : games_) {
                const int si = find_scenario(g.scenario);
                r.push_back(format(env_.sdb(0x186), {g.host_name, si >= 0 ? scenarios_[size_t(si)].name : g.scenario}));
            }
        } else for (int i : order_) r.push_back(scenarios_[size_t(i)].name);
        break;
    case 3: if (list == 0 && scenario()) r.push_back(scenario()->name); break;   // 0x458a30: one entry, the scenario
    case 4: case 5:
        for (const auto& s : ship_list(state_ == 5 ? 0 : list + 1)) r.push_back(env_.ship_class(s));   // 0x45f060
        if (state_ == 5 && list != 0) r.clear();
        break;
    case 6:
        for (const auto& p : roster()) if (p.team == list + 1) r.push_back(player_row(p));
        break;
    case 7:
        if (list == 0) for (const auto& p : roster()) r.push_back(player_row(p));
        break;
    default: break;
    }
    return r;
}

int NetLobby::selected(int list) const {
    if (state_ == 4 || state_ == 6) return team_list_ == list ? sel_[list] : -1;
    return list == 0 ? sel_[0] : -1;
}

bool NetLobby::button_visible(int id) const {
    switch (state_) {
    case 2: return id == 9 || id == 10;
    case 3: return id == 11 || id == 12;
    case 4: return id == 13 || id == 14;
    case 5: return id == 15 || id == 16;
    case 6: return id == 17 || (!join_ && (id == 18 || id == 19));   // 0x45af30: START/DROP only for the host
    case 7: return id == 20 || (!join_ && id == 21);
    default: return false;
    }
}

std::string NetLobby::picture_ship() const {
    const auto s = ship_list(0);
    return state_ == 5 && sel_[0] >= 0 && sel_[0] < int(s.size()) ? s[size_t(sel_[0])] : std::string();
}

void NetLobby::select(int list, int row) {
    const int n = int(rows(list).size());
    if (row < 0 || row >= n) return;
    if (state_ == 4 || state_ == 6) team_list_ = list;
    sel_[list] = row;
}

std::string NetLobby::chat_line() const {
    if (chat_len_ < 0) return {};
    return chat_buf_ + (chat_spin_ == 1 ? '\\' : '/');   // 0x45cfc3: counter 1 → "\", 2 → "/" (then 0)
}

void NetLobby::chat_key(int code) {
    // 0x45ce00: ESC closes; ENTER opens, closes when empty or sends (0x45d080: first show it here, then to all); backspace/Del;
    // printable characters (_isctype 0x157) up to 70; every change redraws and turns the bar on
    auto redraw = [&] { if (++chat_spin_ == 2) chat_spin_ = 0; };
    if (code == 0x1b) { chat_len_ = -1; chat_buf_.clear(); return; }
    if (code == 0x0d) {
        if (chat_len_ < 0) { chat_len_ = 0; chat_buf_.clear(); return; }
        if (!chat_buf_.empty()) {
            chat_in_.push_back({callsign_, chat_buf_});
            if (join_) client_.chat(chat_buf_); else host_.chat(chat_buf_);
        }
        chat_len_ = -1;
        chat_buf_.clear();
        return;
    }
    if (chat_len_ < 0) return;
    if (code == 8 || code == 0x7f) { if (!chat_buf_.empty()) { chat_buf_.pop_back(); chat_len_ = int(chat_buf_.size()); redraw(); } return; }
    if (code < 0x20 || code > 0xff || code == 0x7f) return;
    if (chat_len_ == kMaxChat) return;
    chat_buf_ += char(code);
    chat_len_ = int(chat_buf_.size());
    redraw();
}

void NetLobby::key(int code) {
    if (state_ == 6 || state_ == 7) { chat_key(code); return; }
    if (state_ != 3) return;
    if (code == 8) { if (!callsign_.empty()) callsign_.pop_back(); }
    else if (code >= 0x20 && code < 0x7f && int(callsign_.size()) < kMaxCallsign && code != '\t') callsign_ += char(code);
}

void NetLobby::joined() {
    is_joined_ = true;
    go(scenario() && scenario()->teams ? 4 : 5);   // 0x45bea3: bit 1 of the attributes → 4, otherwise 5
}

void NetLobby::enter_wait() {
    const NetScenario* sc = scenario();
    if (join_) client_.set_ship(ship_, team_);
    else host_.set_me({callsign_, ship_, team_});
    go(sc && sc->teams ? 6 : 7);
}

void NetLobby::button(int id) {
    if (!button_visible(id)) return;
    switch (id) {
    case 9: case 17: case 20: back_to_protocol(); return;   // 0x45b7a0
    case 10:   // ACTION: take over scenario or game (0x45ba2d)
        if (join_) {
            if (games_.empty()) { set_status(0x14d); return; }   // "There are currently no games to join."
            const net::GameAd g = games_[size_t(std::clamp(sel_[0], 0, int(games_.size()) - 1))];
            scen_ = find_scenario(g.scenario);
            if (scen_ < 0) { set_status(0x259, true, {g.scenario}); return; }   // mission not installed
            finder_.close();
            game_host_ = g.host_name;
            client_.connect(g.host);
        } else {
            if (order_.empty()) return;
            scen_ = order_[size_t(std::clamp(sel_[0], 0, int(order_.size()) - 1))];
        }
        go(3);
        return;
    case 11:   // 0x45bb8b: back to 2, give up the session (0x460560)
        leave_host();
        host_.close();
        client_.close();
        join_sent_ = is_joined_ = false;
        scen_ = -1;
        if (join_) { finder_.open(port_, extra_); games_.clear(); }
        go(2);
        return;
    case 12: {   // 0x45bdb0: check the call sign
        if (callsign_.empty()) { set_status(0x16a); return; }
        const NetScenario* sc = scenario();
        if (sc && std::any_of(sc->badnames.begin(), sc->badnames.end(), [&](const std::string& b) { return net::same_name(b, callsign_); })) {
            set_status(0x14c); return;   // "Unfortunately this call sign is not permitted in this mission."
        }
        callsign_changed_ = true;   // 0x4437f0
        if (join_) {
            if (is_joined_) { joined(); return; }
            client_.join(callsign_);   // answer in poll
            join_sent_ = true;
            return;
        }
        if (!host_.is_open() && !host_.open(port_, sc ? sc->file : std::string(), sc ? sc->max : 16, {callsign_, "", 0}, sc && sc->teams ? sc->team_max : 0, sc && sc->closed)) {
            set_status(0x24f, true);   // the protocol cannot be started (port occupied): message red as 0x45b86c
            return;
        }
        host_.set_me({callsign_, "", 0});
        joined();
        return;
    }
    case 13: case 15: go(3); return;   // 0x45be2f / 0x45bfa7
    case 14: {   // DONE (0x45bf2b): ship from the chosen team list
        const auto s = ship_list(team_list_ + 1);
        if (s.empty()) return;
        ship_ = s[size_t(std::clamp(sel_[team_list_], 0, int(s.size()) - 1))];
        team_ = team_list_ + 1;
        enter_wait();
        return;
    }
    case 16: {   // ACTION (0x45bfc4)
        const auto s = ship_list(0);
        if (s.empty()) return;
        ship_ = s[size_t(std::clamp(sel_[0], 0, int(s.size()) - 1))];
        team_ = 0;
        enter_wait();
        return;
    }
    case 18: {   // START with teams (0x45c01b): every team needs a player
        const auto& r = roster();
        const bool a = std::any_of(r.begin(), r.end(), [](const net::Player& p) { return p.team == 1; });
        const bool b = std::any_of(r.begin(), r.end(), [](const net::Player& p) { return p.team == 2; });
        if (!a || !b) { set_status(0x185, true); return; }
        host_.start();
        result_ = Result::Start;
        return;
    }
    case 19: {   // DROP (0x45c0c5): chosen player of the chosen team list
        std::vector<const net::Player*> l;
        for (const auto& p : roster()) if (p.team == team_list_ + 1) l.push_back(&p);
        if (sel_[team_list_] < 0 || sel_[team_list_] >= int(l.size())) return;
        const std::string cs = l[size_t(sel_[team_list_])]->callsign;
        if (net::same_name(cs, callsign_)) { set_status(0x17e); return; }   // not oneself
        host_.drop(cs);
        return;
    }
    case 21: host_.start(); result_ = Result::Start; return;   // START without teams (0x45c1bf → 0x464180)
    default: return;
    }
}

void NetLobby::poll(uint32_t now) {
    if (result_ != Result::Running) return;
    now_ = now;
    if (chat_len_ >= 0 && now - chat_blink_ >= 250) { chat_blink_ = now; if (++chat_spin_ == 2) chat_spin_ = 0; }   // 0x45ce62
    if (join_) {
        if (state_ == 2 && finder_.is_open()) {
            finder_.poll(now);
            games_ = finder_.games();
            if (sel_[0] >= int(games_.size())) sel_[0] = std::max(0, int(games_.size()) - 1);
        }
        if (state_ < 3) return;
        client_.poll();
        using S = net::LobbyClient::State;
        const S s = client_.state();
        const NetScenario* sc = scenario();
        for (auto& c : client_.take_chat()) chat_in_.push_back(std::move(c));   // 0x45d0e0 → 0x40b6b0
        if (rejoin_) {   // log in again at the successor, ship and team stay
            if (s == S::Connected) client_.join(callsign_);
            else if (s == S::Joined) { client_.set_ship(ship_, team_); rejoin_ = false; }
            else if (s == S::Lost && now < moved_until_) client_.connect(client_.new_host());   // the successor may not be listening yet
            else if (s == S::Lost || s == S::NameTaken || s == S::Full || s == S::TeamFull || s == S::Closed) { back_to_protocol(); back_msg_ = 0x252; }
            return;
        }
        if (s == S::Joined && join_sent_ && !is_joined_) { join_sent_ = false; joined(); }
        else if (s == S::NameTaken || s == S::Full) {   // 0x179 / 0x177: back to the game list
            back_to_games(s == S::NameTaken ? 0x179 : 0x177, {game_host_, sc ? sc->name : std::string()});
        } else if (s == S::TeamFull) back_to_games(0x250);   // 0x460f6b: "The team is full...choose again."
        else if (s == S::Closed) back_to_games(0x178, {game_host_, sc ? sc->name : std::string()});   // 0x460f79: reason 1, running closed game
        else if (s == S::BecomeHost) {   // 0x461de0 → 0x460380: host oneself, same page with START
            const NetScenario* cur = scenario();
            client_.close();
            join_ = false;
            if (!host_.open(port_, cur ? cur->file : std::string(), cur ? cur->max : 16, {callsign_, ship_, team_}, cur && cur->teams ? cur->team_max : 0, cur && cur->closed)) {
                back_to_protocol(); back_msg_ = 0x24f; return;
            }
            go(state_);
        } else if (s == S::Moved) {   // 0x462070: "The great %s assumes the throne!" – log in again at the successor
            const net::Endpoint ep = client_.new_host();
            client_.connect(ep);
            rejoin_ = true;
            moved_until_ = now + 5000;
        } else if (s == S::Dropped) { back_to_protocol(); back_msg_ = 0x169; }   // "You have been dropped by the game controller."
        else if (s == S::Lost) { back_to_protocol(); back_msg_ = 0x252; }        // "Connection timed out." (assumption K68)
        else if (s == S::Started) result_ = Result::Start;
    } else if (state_ >= 3) {
        host_.poll();
        for (auto& c : host_.take_chat()) chat_in_.push_back(std::move(c));
        if (state_ == 6) {   // keep the selection within limits when players leave
            const int n = int(rows(team_list_).size());
            if (sel_[team_list_] >= n) sel_[team_list_] = std::max(0, n - 1);
        }
    }
}

} // namespace sfa::engine
