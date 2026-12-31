#include "script/int_file.hpp"

#include <fstream>
#include <iterator>

namespace sfa::script {

uint16_t IntFile::u16(uint32_t off) const {
    if (off + 2 > data.size()) throw LoadError("u16 outside the file");
    return static_cast<uint16_t>(data[off] << 8 | data[off + 1]);
}

uint32_t IntFile::u32(uint32_t off) const {
    if (off + 4 > data.size()) throw LoadError("u32 outside the file");
    return uint32_t(data[off]) << 24 | uint32_t(data[off + 1]) << 16 | uint32_t(data[off + 2]) << 8 | data[off + 3];
}

std::string IntFile::symbol(uint32_t value) const {
    uint32_t o = symbols + value;
    std::string s;
    while (o < data.size() && data[o]) s.push_back(static_cast<char>(data[o++]));
    return s;
}

std::string IntFile::static_string(uint32_t value) const {
    uint32_t o = strings + 4 + value;
    std::string s;
    while (o < data.size() && data[o]) s.push_back(static_cast<char>(data[o++]));
    return s;
}

IntFile load_int(std::vector<uint8_t> bytes) {
    IntFile f;
    f.data = std::move(bytes);
    if (f.data.size() < 0x2e) throw LoadError("file too short");
    const uint32_t n = f.u32(0x2a);
    const uint32_t o2 = 0x2a + 4 + n * 24;
    if (o2 + 4 > f.data.size()) throw LoadError("procedure table extends beyond the file");
    const uint32_t n2 = f.u32(o2);
    f.symbols = o2;
    f.strings = o2 + 4 + n2;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t e = 0x2e + i * 24;
        ProcEntry p;
        uint32_t no = o2 + f.u32(e);
        for (; no < f.data.size() && f.data[no]; ++no) p.name.push_back(static_cast<char>(f.data[no]));
        p.flags = f.u32(e + 4);
        p.start = f.u32(e + 0x10);
        p.nargs = f.u32(e + 0x14);
        f.procs.push_back(std::move(p));
    }
    f.code_end = static_cast<uint32_t>(f.data.size());
    return f;
}

IntFile load_int_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw LoadError("cannot open " + path);
    return load_int(std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {}));
}

} // namespace sfa::script
