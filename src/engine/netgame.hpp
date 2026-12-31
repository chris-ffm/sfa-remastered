#pragma once

// Course of a game in the net (stage 3): player slots (table 0x601db0), enumeration for the N scripts and synchronisation
// (0x4654e0). Pure logic without sockets; game lines go out through `send` (host: to all, player: to the host,
// who passes them on) and come in through receive(). Slot = order of the player list of the lobby, slot 0 = host.

#include "net/lobby.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace sfa::engine {

class NetGame {
public:
    struct Slot {
        std::string callsign, ship;   // call sign (+0x00), loading name of the ship (+0x20)
        int team = 0;                 // 0 without teams, 1/2 (flags 0x1000/0x2000)
        int handle = -1;              // ship of the slot (0x6023cc), −1 = none
        bool left = false;            // slot state 0x32: signed off (0x4618d0)
        bool robot = false;           // without flag 0x100 (not a human): robot of the host or ball (N13X, 0x465ca0)
        bool jip = false;             // [0x601dfc] bit 0x20: late joiner, gets the update at the synchronisation (0x4613c4, 0x4617a0)
    };
    enum class Sync { Waiting, Done, Failed };
    static constexpr int kNoSlot = 0x11;   // 0x45fc40: call sign not found
    static constexpr int kBallSlot = 0x10; // 0x6023b0: robot BALL, behind the 16 player slots

    void begin(const std::vector<net::Player>& roster, int me, std::function<void(const std::string&)> send);
    void end();
    bool active() const { return !slots_.empty(); }
    bool master() const { return me_ == master_; }           // Flag 8 in 0x601a74
    void set_master(int slot) { if (slot >= 0 && slot < int(slots_.size())) master_ = slot; }   // slot flag 0x400 (0x460380/0x462070)
    int master_slot() const { return master_; }               // 0x4602a0
    int me() const { return me_; }
    const std::vector<Slot>& slots() const { return slots_; }
    int slot_of(const std::string& callsign) const;          // 0x45fc40 (strcmpi)
    std::string master_name() const;                         // 0x4604e0
    std::string enum_players();                              // netEnumShip 0x465650: own slot, then all others, then "" (from the start)
    std::string enum_ship(const std::string& callsign) const;   // 0x465760: load name, "" = unknown
    void leave(int slot) { if (slot >= 0 && slot < int(slots_.size())) { slots_[size_t(slot)].handle = -1; slots_[size_t(slot)].left = true; } }
    // locally controlled (slot flag 0x200): the own slot and, for the host, the robots (0x465ca0, 0x465d40, 0x461f20)
    bool local(int slot) const {
        return slot == me_ || (slot >= 0 && slot < int(slots_.size()) && slots_[size_t(slot)].robot && !slots_[size_t(slot)].left && master());
    }
    int num_players() const;                                 // 0x601d64: occupied slots including robots and ball
    int register_robot(const net::Player& p);                // 0x465bb0: first free slot below 16, kNoSlot = full
    bool register_ball(const net::Player& p);                // 0x465d40: slot 16; true = was already occupied (names replaced)
    int join(const net::Player& p);
    std::string state_list() const;   // 0x29: state bytes [0x601df8] of the 17 slots; the port only knows free ('2' = 0x32) and in the game ('8' = 0x38)
    bool take_jip(int slot) { return slot >= 0 && slot < int(slots_.size()) && std::exchange(slots_[size_t(slot)].jip, false); }                          // 0x461090/0x461430: first free slot (0x32), otherwise new; kNoSlot = all 16 occupied
    // 0x461620: slot from message 6 (master: flag 0x400, robot: without 0x100); the same call sign elsewhere becomes free
    void set_slot(int slot, const net::Player& p, bool master = false, bool robot = false);
    bool add_ship(const std::string& callsign, int handle);  // 0x4657b0 (part without ship data): false = call sign unknown

    void sync_begin(uint32_t now);                           // netenabled: the host reports "ready" at once (0x465390)
    Sync sync_step(uint32_t now, bool escape);               // player: T_SYNC every second, abort after 90 or ESC after 60
    bool synced() const { return synced_; }                  // [0x601a78] == 0x138b
    int sync_tries() const { return tries_; }
    void receive(const std::string& line);

private:
    void send(const std::string& line) { if (send_) send_(line); }
    std::vector<Slot> slots_;
    int me_ = 0;
    int master_ = 0;                                         // slot with flag 0x400; after START the host of the lobby (slot 0)
    std::string my_callsign_;
    int enum_ = -1;                                          // [0x60159c]
    bool synced_ = false;
    int tries_ = 0;
    uint32_t last_ = 0;
    std::function<void(const std::string&)> send_;
};

} // namespace sfa::engine
