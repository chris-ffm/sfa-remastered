#pragma once
// Saved games (original: menus 2/3, opcodes saveexports 0x8147 and read 0x8148).
// As in the original the slot index savegame.sav is a text file with 48 lines "%d:%s\n"; the slot data savegNN.sav contain the
// exported script variables. The binary format of the original is the native stream output of the exe; the port writes its own
// fixed format (little endian, version 1) and reads no saved games of the original.
#include "script/vm.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace sfa::engine {

constexpr int kSaveSlots = 48;

using SlotNames = std::array<std::string, kSaveSlots>;   // empty = free slot

std::string format_save_index(const SlotNames& names);
SlotNames parse_save_index(const std::string& text);     // missing or invalid lines stay empty

struct ExportSet {
    std::map<std::string, script::Cell> vars;
    std::map<std::string, std::string> strings;           // content of the string variables (cell of type T_DSTR)
    std::map<std::string, std::string> owners;            // owner (script name) per variable, saved along as in the original (0x4111e0 → 0x410ca0); version 1: empty
};

std::vector<uint8_t> serialize_exports(const ExportSet& e);
bool deserialize_exports(const std::vector<uint8_t>& bytes, ExportSet& out);   // false on a format or length error

class SaveStore {
public:
    explicit SaveStore(std::string dir) : dir_(std::move(dir)) {}
    const std::string& dir() const { return dir_; }
    SlotNames load_index() const;
    bool save_index(const SlotNames& names) const;
    bool write_slot(int slot, const ExportSet& e) const;
    bool read_slot(int slot, ExportSet& e) const;
    std::string slot_path(int slot) const;                // saveg%02d.sav

private:
    std::string dir_;
};

} // namespace sfa::engine
