// sfa-vm: runs an .INT script including scripts loaded later; engine functions are only logged
// (arguments taken, return values 0). Usage: sfa-vm <file.INT> [ticks] [--trace]
#include "script/vm.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace sfa::script;
namespace fs = std::filesystem;

static std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: sfa-vm <file.INT> [ticks] [--trace]\n"); return 2; }
    uint64_t ticks = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 50;
    bool trace = argc > 3 && std::string(argv[3]) == "--trace";
    fs::path first = argv[1];
    fs::path dir = first.has_parent_path() ? first.parent_path() : fs::path(".");
    try {
        ScriptHost host;
        host.auto_extvars = true;
        uint32_t t = 0;
        host.set_clock([&] { return t; });
        host.set_resolver([&](const std::string& name) {
            std::string want = lower(name);
            for (const auto& e : fs::directory_iterator(dir))
                if (lower(e.path().filename().string()) == want) {
                    std::ifstream in(e.path(), std::ios::binary);
                    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
                }
            return std::vector<uint8_t>();
        });
        host.set_builtin([&](Script& sc, const OpInfo& o) {
            std::vector<std::string> a;
            for (int i = 0; i < o.args; ++i) a.push_back(sc.to_string(sc.pop()));
            std::string args;
            for (size_t i = a.size(); i-- > 0;) { if (!args.empty()) args += ", "; args += a[i]; }
            std::printf("  [%s:%s] %s(%s)%s\n", sc.name.c_str(), sc.current_proc().c_str(), o.name, args.c_str(), o.evidence == '?' ? "  ?" : "");
            for (int i = 0; i < o.rets; ++i) sc.push(Cell::integer(0));
            return true;
        });
        if (lower(first.filename().string()) != "mouse.int") { Script* m = host.load("mouse.int"); if (m) m->run(0x18); }   // library as loaded by MAIN.INT
        Script* main_script = host.load(first.filename().string());
        (void)main_script;
        if (!main_script) { std::fprintf(stderr, "script not found\n"); return 1; }
        if (trace) host.trace = [](const Script& sc, uint32_t ip, uint16_t w) {
            const OpInfo* oi = op_info(uint16_t(0x8000 | (w & 0x3ff)));
            std::printf("%s %06x %04x %s\n", sc.name.c_str(), ip, w, oi ? oi->name : "?");
        };
        if (trace) for (size_t k = 0; k < host.count(); ++k) host.at(k)->trace = host.trace;
        for (uint64_t i = 0; i < ticks; ++i) {
            host.tick(1000);
            t += 100;
        }
        for (size_t i = 0; i < host.count(); ++i) {
            Script* s = host.at(i);
            std::printf("script %zu %s: %s, flags %02x, ip %06x (%s), stack %zu\n", i, s->name.c_str(), s->done() ? "finished" : "running", s->flags(), s->ip(), s->current_proc().c_str(), s->depth());
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
