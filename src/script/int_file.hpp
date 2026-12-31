#pragma once
// Load format of the scripts (*.INT). All numbers big-endian.
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::script {

struct ProcEntry {
    std::string name;
    uint32_t flags = 0;    // +4: bit 2 = external, bit 4 = atomic (0x10)
    uint32_t start = 0;    // +0x10: start ip (0 = variable/symbol without code)
    uint32_t nargs = 0;    // +0x14
};

struct IntFile {
    std::vector<uint8_t> data;       // complete file, ip is an offset into it
    std::vector<ProcEntry> procs;    // procedure/symbol table
    uint32_t symbols = 0;            // offset of the symbol area ("o2"): names as C strings at symbols + value
    uint32_t strings = 0;            // offset of the static strings ("cs")
    uint32_t code_end = 0;

    // static string: characters at cs + 4 + value
    std::string static_string(uint32_t value) const;
    std::string symbol(uint32_t value) const;   // name from the symbol area
    uint16_t u16(uint32_t off) const;
    uint32_t u32(uint32_t off) const;
};

struct LoadError : std::runtime_error { using std::runtime_error::runtime_error; };

IntFile load_int(std::vector<uint8_t> bytes);
IntFile load_int_file(const std::string& path);

} // namespace sfa::script
