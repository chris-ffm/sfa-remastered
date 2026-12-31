#include "engine/netgame.hpp"

#include <algorithm>
#include <string_view>

namespace sfa::engine {

namespace {
// message types of the original (dispatcher 0x5c74a8), here as decimal number at the start of the line
constexpr int kMsgSyncPing = 8;       // T_SYNC, player → host (0x4617a0)
constexpr int kMsgSyncComplete = 9;   // "synchronisation done" (0x461880)

std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> r(1);
    for (const char c : line) {
        if (c == '\t') r.emplace_back();
        else r.back() += c;
    }
    return r;
}
} // namespace

void NetGame::begin(const std::vector<net::Player>& roster, int me, std::function<void(const std::string&)> send) {
    slots_.clear();
    for (const auto& p : roster) slots_.push_back({p.callsign, p.ship, p.team, -1});
    me_ = me;
    master_ = 0;
    my_callsign_ = me >= 0 && me < int(slots_.size()) ? slots_[size_t(me)].callsign : std::string();
    enum_ = -1;
    synced_ = false;
    tries_ = 0;
    send_ = std::move(send);
}

void NetGame::end() { *this = NetGame{}; }

int NetGame::slot_of(const std::string& callsign) const {
    for (size_t i = 0; i < slots_.size(); ++i) if (net::same_name(slots_[i].callsign, callsign)) return int(i);
    return kNoSlot;
}

std::string NetGame::master_name() const { return master_ < int(slots_.size()) ? slots_[size_t(master_)].callsign : std::string(); }

std::string NetGame::enum_players() {
    if (slots_.empty()) return {};
    if (enum_ == -1) { enum_ = 0; return slots_[size_t(me_)].callsign; }   // first the own slot (0x465665)
    while (enum_ < std::min(int(slots_.size()), kBallSlot)) {   // 0x465692: up to slot 15, the ball does not count
        const int i = enum_++;
        if (i != me_ && !slots_[size_t(i)].left) return slots_[size_t(i)].callsign;   // skip the own and free ones (0x32) (0x46569b)
    }
    enum_ = -1;
    return {};
}

std::string NetGame::enum_ship(const std::string& callsign) const {
    const int i = slot_of(callsign);
    return i == kNoSlot ? std::string() : slots_[size_t(i)].ship;
}

int NetGame::join(const net::Player& p) {
    int i = 0;
    while (i < int(slots_.size()) && !slots_[size_t(i)].left) ++i;
    if (i >= kBallSlot) return kNoSlot;
    set_slot(i, p);
    slots_[size_t(i)].jip = true;
    return i;
}

int NetGame::register_robot(const net::Player& p) {
    const int i = join(p);
    if (i != kNoSlot) { slots_[size_t(i)].robot = true; slots_[size_t(i)].jip = false; }
    return i;
}

bool NetGame::register_ball(const net::Player& p) {
    const bool used = int(slots_.size()) > kBallSlot && !slots_[size_t(kBallSlot)].left;
    if (used) { slots_[size_t(kBallSlot)].callsign = p.callsign; slots_[size_t(kBallSlot)].ship = p.ship; }   // 0x465d70: only the names
    else set_slot(kBallSlot, p, false, true);
    return used;
}

int NetGame::num_players() const {
    return int(std::count_if(slots_.begin(), slots_.end(), [](const Slot& s) { return !s.left; }));
}

void NetGame::set_slot(int slot, const net::Player& p, bool master, bool robot) {
    if (slot < 0 || slot > kBallSlot) return;
    for (size_t i = 0; i < slots_.size(); ++i)
        if (int(i) != slot && !slots_[i].left && net::same_name(slots_[i].callsign, p.callsign)) leave(int(i));
    while (int(slots_.size()) <= slot) slots_.push_back({{}, {}, 0, -1, true});
    slots_[size_t(slot)] = {p.callsign, p.ship, p.team, -1, false, robot};
    if (net::same_name(p.callsign, my_callsign_)) me_ = slot;
    if (master) master_ = slot;
}

bool NetGame::add_ship(const std::string& callsign, int handle) {
    const int i = slot_of(callsign);
    if (i == kNoSlot) return false;
    slots_[size_t(i)].handle = handle;
    return true;
}

void NetGame::sync_begin(uint32_t now) {
    tries_ = 0;
    last_ = now;
    if (master() && !synced_) {   // 0x4654e0: all slots 0x36 → 0x465390(own) finds nobody waiting, reports 9 to all, 0x138b
        synced_ = true;
        send(std::to_string(kMsgSyncComplete));
    }
}

NetGame::Sync NetGame::sync_step(uint32_t now, bool escape) {
    if (synced_) return Sync::Done;
    if (now - last_ > 1000) {   // 0x465568: every second T_SYNC to the host
        ++tries_;
        send(std::to_string(kMsgSyncPing) + "\t" + std::to_string(me_));
        last_ = now;
        if (tries_ > 0x3c && escape) return Sync::Failed;   // "Sync aborted by user"
        if (tries_ > 0x5a) return Sync::Failed;             // "Sync aborted by timeout"
    }
    return Sync::Waiting;
}

void NetGame::receive(const std::string& line) {
    const auto f = fields(line);
    const int type = std::atoi(f[0].c_str());
    if (type == kMsgSyncComplete) synced_ = true;   // 0x461880
    else if (type == kMsgSyncPing && master() && synced_) send(std::to_string(kMsgSyncComplete));   // 0x465390: "Resending"
}

std::string NetGame::state_list() const {
    std::string r(size_t(kBallSlot) + 1, '2');
    for (size_t k = 0; k < slots_.size() && k < r.size(); ++k) if (!slots_[k].left && !slots_[k].callsign.empty()) r[k] = '8';
    return r;
}

} // namespace sfa::engine
