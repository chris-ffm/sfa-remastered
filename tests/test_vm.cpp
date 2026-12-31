#include "script/vm.hpp"
#include "test.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace sfa::script;

namespace {

// Small assembler: builds a valid .INT file with start code, a procedure \"start\" and static strings.
struct Asm {
    std::vector<uint8_t> code;
    std::vector<std::string> strs;
    struct Proc { uint32_t flags; size_t at; };
    std::vector<Proc> procs;   // further procedures (number 2, 3, …), at = position in code
    static void w16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }
    static void w32(std::vector<uint8_t>& v, uint32_t x) { w16(v, uint16_t(x >> 16)); w16(v, uint16_t(x)); }
    Asm& op(uint16_t o) { w16(code, o); return *this; }
    Asm& pushi(int32_t x) { w16(code, 0xC001); w32(code, uint32_t(x)); return *this; }
    Asm& pushf(float f) { uint32_t b; std::memcpy(&b, &f, 4); w16(code, 0xA001); w32(code, b); return *this; }
    std::vector<uint8_t> build() const {
        std::vector<uint8_t> f;
        // start code 0x00..0x2a: atomic_begin, push 0x12, to_aux, push <start>, jmp, halt at the end
        Asm a;
        a.op(0x8002).pushi(0x12).op(0x800d);
        std::vector<uint8_t> head = a.code;
        // the rest is filled below
        const std::string names = std::string("..\0start\0", 9);   // name 'start' at offset 3
        const uint32_t n = 2 + uint32_t(procs.size());
        const uint32_t o2 = 0x2a + 4 + n * 24;
        const uint32_t strsize = uint32_t(strs.size() * 16);
        const uint32_t cs = o2 + 4 + uint32_t(names.size());
        const uint32_t codestart = cs + 8 + strsize + 4;
        // start code complete
        std::vector<uint8_t> stub = head;
        w16(stub, 0xC001); w32(stub, codestart);   // push start
        w16(stub, 0x8004);                          // jmp
        // 0x12: halt
        while (stub.size() < 0x12) stub.push_back(0);
        w16(stub, 0x8010);
        for (int o : {0x801a, 0x8020, 0x801a, 0x8021, 0x801a, 0x8022, 0x801a, 0x8023, 0x8024, 0x8025, 0x8026}) w16(stub, uint16_t(o));   // 0x14 … 0x29 as in every .INT
        f = stub;
        w32(f, n);
        auto entry = [&](uint32_t nameoff, uint32_t flags, uint32_t start, uint32_t nargs) {
            w32(f, nameoff); w32(f, flags); w32(f, 0); w32(f, 0); w32(f, start); w32(f, nargs);
        };
        entry(0, 0, 0, 0);
        entry(3, 0, codestart, 0);
        for (const Proc& p : procs) entry(3, p.flags, codestart + uint32_t(p.at), 0);
        w32(f, uint32_t(names.size()));
        f.insert(f.end(), names.begin(), names.end());
        w32(f, 0xFFFFFFFF);                      // cs: 4 byte head
        w32(f, strsize);
        for (const auto& s : strs) {
            std::string t = s;
            t.resize(16, '\0');
            f.insert(f.end(), t.begin(), t.end());
        }
        // characters of a string lie at cs + 4 + value: value i*16 -> cs+4+i*16 = first byte after the u32 of the size? we leave 4 bytes offset
        // (layout above: cs, 4 bytes ffffffff, 4 bytes size, then data at cs+8) -> so the value must be shifted by + 4.
        f.insert(f.end(), 4, 0);
        f.insert(f.end(), code.begin(), code.end());
        return f;
    }
};

// runs a script until it is done (at most 10000 steps) and returns the cell at the top of the stack.
struct Result { Script s; Result(std::vector<uint8_t> b) : s(load_int(std::move(b))) {} };

} // namespace

TEST("Opcode table contains 395 entries and the push instruction") {
    CHECK(op_info(0x8001) != nullptr);
    CHECK(std::string(op_info(0x8001)->name) == "push");
    CHECK(op_info(0x8193) != nullptr);
    CHECK(op_info(0x8194) == nullptr);
}

TEST("Arithmetic: int and float") {
    Asm a;
    a.pushi(2).pushi(3).op(0x8039);                       // 2 + 3
    a.pushi(10).pushi(4).op(0x803a);                      // 10 - 4
    a.pushi(6).pushi(7).op(0x803b);                       // 6 * 7
    a.pushi(9).pushi(2).op(0x803c);                       // 9 / 2 = 4
    a.pushf(1.5f).pushi(2).op(0x803b);                    // 1.5 * 2 = 3.0
    a.op(0x8010);                                         // halt
    Result r(a.build());
    r.s.run(1000);
    CHECK(r.s.done());
    CHECK(r.s.pop().f() == 3.0f);
    CHECK(int32_t(r.s.pop().v) == 4);
    CHECK(int32_t(r.s.pop().v) == 42);
    CHECK(int32_t(r.s.pop().v) == 6);
    CHECK(int32_t(r.s.pop().v) == 5);
}

TEST("Comparisons and logic") {
    Asm a;
    a.pushi(3).pushi(5).op(0x8037);   // 3 < 5  -> 1
    a.pushi(3).pushi(5).op(0x8038);   // 3 > 5  -> 0
    a.pushi(5).pushi(5).op(0x8036);   // 5 >= 5 -> 1
    a.pushi(1).pushi(0).op(0x803f);   // 1 || 0 -> 1
    a.pushi(1).pushi(0).op(0x803e);   // 1 && 0 -> 0
    a.op(0x8010);
    Result r(a.build());
    r.s.run(1000);
    CHECK(int32_t(r.s.pop().v) == 0);
    CHECK(int32_t(r.s.pop().v) == 1);
    CHECK(int32_t(r.s.pop().v) == 1);
    CHECK(int32_t(r.s.pop().v) == 0);
    CHECK(int32_t(r.s.pop().v) == 1);
}

TEST("Division by zero reports a script error") {
    Asm a;
    a.pushi(1).pushi(0).op(0x803c).op(0x8010);
    Result r(a.build());
    CHECK_THROWS(r.s.run(100), ScriptError);
}

TEST("Script abort 0x429720 with host: 0x42e660 catches it, sets +0x8c |= 5 and the run ends without exception") {
    Asm a;
    a.pushi(1).pushi(0).op(0x803c).op(0x8010);
    ScriptHost host;
    std::string seen;
    host.on_error = [&](const Script&, const std::string& m) { seen = m; };
    Script sc(load_int(a.build()), &host);
    bool threw = false;
    try { sc.run(100); } catch (const ScriptError&) { threw = true; }
    CHECK(!threw);
    CHECK((sc.flags() & (Script::F_DONE | Script::F_ERROR)) == (Script::F_DONE | Script::F_ERROR));
    CHECK(seen.rfind("Error during execution: ", 0) == 0);
    CHECK(sc.error() == seen);
}

TEST("Strings: concatenation and comparison") {
    // static strings lie at cs+4+value; the assembler puts 4 bytes of head before -> values are index*16 + 4
    Asm a;
    a.strs = {"Hallo ", "Welt"};
    a.pushi(0);
    a.w16(a.code, 0x9001); a.w32(a.code, 0 * 16 + 4);
    a.w16(a.code, 0x9001); a.w32(a.code, 1 * 16 + 4);
    a.op(0x8039);                                          // "Hallo " + "Welt"
    a.op(0x8010);
    Result r(a.build());
    r.s.run(1000);
    Cell c = r.s.pop();
    r.s.pop();   // the int 0
    CHECK(r.s.to_string(c) == "Hallo Welt");
}

TEST("Call with frame: call, enter, fetch_local, ret") {
    // main: push 7; push 1 (number of arguments); push <proc 1>; call  – here 'start' does not call itself,
    // but we test enter/fetch_local/store_local with an own base.
    Asm a;
    a.pushi(10).pushi(20);                                 // two locals
    a.pushi(2).op(0x802b);                                 // enter 2: base = depth-2
    a.pushi(0).op(0x8032);                                 // fetch_local 0 -> 10
    a.pushi(1).op(0x8032);                                 // fetch_local 1 -> 20
    a.op(0x8039);                                          // 30
    a.pushi(99).pushi(0).op(0x8031);                       // store_local 0 := 99
    a.pushi(0).op(0x8032);                                 // fetch_local 0 -> 99
    a.op(0x8010);
    Result r(a.build());
    r.s.run(1000);
    CHECK(int32_t(r.s.pop().v) == 99);
    CHECK(int32_t(r.s.pop().v) == 30);
}

TEST("Waiting halts the script until the wake up time") {
    Asm a;
    a.pushi(500).op(0x8047).pushi(1).op(0x8010);
    Result r(a.build());
    uint32_t t = 0;
    r.s.set_clock([&] { return t; });
    r.s.run(1000);
    CHECK(r.s.waiting());
    CHECK(!r.s.done());
    t = 499; r.s.run(1000);
    CHECK(!r.s.done());
    t = 500; r.s.run(1000);
    CHECK(r.s.done());
}

TEST("MAIN.INT starts window, palette and intro (only with game data)") {
    const char* path = "gamefiles/cd1-data/SCRIPTS/MAIN.INT";
    std::ifstream in(path, std::ios::binary);
    if (!in) throw test::Skipped{"gamefiles/cd1-data not present"};
    ScriptHost host;
    host.set_resolver([&](const std::string& name) {
        std::string up = name;
        for (auto& c : up) c = char(std::toupper(static_cast<unsigned char>(c)));
        std::ifstream f("gamefiles/cd1-data/SCRIPTS/" + up, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
    });
    std::vector<std::string> calls;
    host.set_builtin([&](Script& sc, const OpInfo& o) {
        for (int i = 0; i < o.args; ++i) sc.pop();
        for (int i = 0; i < o.rets; ++i) sc.push(Cell::integer(0));
        calls.push_back(o.name);
        return true;
    });
    Script* s = host.load("main.int");
    CHECK(s != nullptr);
    s->run(2000);
    auto has = [&](const char* n) { return std::find(calls.begin(), calls.end(), std::string(n)) != calls.end(); };
    CHECK(has("createwin"));
    CHECK(has("loadpalettetable"));
    CHECK(has("displayraw"));
    CHECK(has("fadein"));
}

TEST("ext_declare (0x42e130 → 0x410ca0): own script creates anew → int 0; foreign owner → error (only with game data)") {
    std::ifstream in("gamefiles/cd1-data/SCRIPTS/CONTROL.INT", std::ios::binary);
    if (!in) throw test::Skipped{"gamefiles/cd1-data not present"};
    ScriptHost host;
    host.set_resolver([&](const std::string& name) {
        std::string up = name;
        for (auto& c : up) c = char(std::toupper(static_cast<unsigned char>(c)));
        std::ifstream f("gamefiles/cd1-data/SCRIPTS/" + up, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
    });
    host.set_builtin([&](Script& sc, const OpInfo& o) {
        for (int i = 0; i < o.args; ++i) sc.pop();
        for (int i = 0; i < o.rets; ++i) sc.push(Cell::integer(0));
        return true;
    });
    host.auto_extvars = true;   // other scripts (mainmenu.int …) create further variables that are missing here
    auto find = [&](const char* k) { for (auto& [n, v] : host.extvars) { std::string l = n; for (auto& c : l) c = char(std::tolower((unsigned char)c)); if (l == k) return n; } return std::string(); };
    host.load("control.int")->run(200);
    const std::string key = find("exited");
    CHECK(!key.empty());
    if (key.empty()) return;
    CHECK(host.extowners[key] == host.at(0)->name);
    host.extvars[key] = Cell::integer(5);
    bool threw = false;
    try { host.load("CONTROL.INT")->run(200); } catch (const std::exception&) { threw = true; }   // load a saved game: control.int starts again
    CHECK(!threw);
    CHECK(host.extvars[key].v == 0);
    host.extowners[key] = "other.int";
    threw = false;
    try { host.load("control.int")->run(200); } catch (const std::exception& ex) { threw = std::string(ex.what()).find("already exists") != std::string::npos; }
    CHECK(threw);
}

TEST("exit: 0x42f6a0 takes the released script out of the list (0x42f8c0), its call_delayed expires") {
    Asm a;
    a.op(0x80ff).pushi(1).pushi(1).op(0x8006).op(0x800e);   // counter, call_delayed(1 s, start), exit
    ScriptHost host;
    uint32_t t = 0;
    int runs = 0;
    host.set_clock([&] { return t; });
    host.set_resolver([&](const std::string&) { return a.build(); });
    host.set_builtin([&](Script&, const OpInfo& o) { if (o.op == 0x80ff) ++runs; return true; });
    host.load("a.int");
    host.tick(100);
    CHECK(runs == 1);
    t = 2000;
    host.poll();
    host.tick(100);
    CHECK(runs == 1);
}

TEST("Poller 0x42f6f0: calls due at the same time are only started, the last one runs first; atomic ones (0x10) at once") {
    Asm a;
    for (int p : {2, 3, 4}) a.pushi(1).pushi(p).op(0x8006);   // call_delayed(1 s, p)
    a.op(0x8010);
    for (int k = 0; k < 3; ++k) {
        a.procs.push_back({k == 2 ? 0x10u : 0u, a.code.size()});
        a.op(0x801a).op(uint16_t(0x80fd + k)).pushi(0).op(0x801c);   // argument count gone, mark, return value, back to 0x14
    }
    ScriptHost host;
    uint32_t t = 0;
    std::string order;
    host.set_clock([&] { return t; });
    host.set_resolver([&](const std::string&) { return a.build(); });
    host.set_builtin([&](Script&, const OpInfo& o) { if (o.op >= 0x80fd && o.op <= 0x80ff) order += char('2' + (o.op - 0x80fd)); return true; });
    Script* s = host.load("a.int");
    host.tick(100);
    t = 1000;
    CHECK(!host.poll());          // 0x42f86e jbe: only after the due time
    t = 1001;
    CHECK(host.poll());
    CHECK(order == "43");         // 4 atomic: runs in the poller, plus 3 instructions of the procedure below (0x42e72d)
    host.tick(100);
    CHECK(order == "432");
    CHECK(s->idle() && s->stack_size() == 0);
    CHECK(!host.poll());
}

TEST("Main loop 0x42f6a0/0x42f6f0: the script loaded last first (list 0x5f82ac, 0x42f630 prepends)") {
    Asm a, b;
    a.op(0x80fe).op(0x8010);
    b.op(0x80ff).op(0x8010);
    ScriptHost host;
    std::string order;
    host.set_resolver([&](const std::string& n) { return n == "a.int" ? a.build() : b.build(); });
    host.set_builtin([&](Script&, const OpInfo& o) { order += o.op == 0x80fe ? 'a' : 'b'; return true; });
    host.load("a.int"); host.load("b.int");
    host.tick(100);
    CHECK(order == "ba");
}

TEST("exit (0x42e1b0 → 0x429be0): release once to the subscribers (0x429600), halt reports nothing") {
    Asm ex, ha;
    ex.op(0x800e);
    ha.op(0x8010);
    ScriptHost host;
    host.set_resolver([&](const std::string& name) { return name == "ex.int" ? ex.build() : ha.build(); });
    std::vector<const Script*> got;
    host.on_release = [&](Script& sc) { got.push_back(&sc); };
    Script* a = host.load("ex.int");
    Script* b = host.load("ha.int");
    a->run(100); b->run(100);
    CHECK(a->done());
    CHECK(got.size() == 1);
    CHECK(!got.empty() && got[0] == a);
}

TEST("String pool as 0x429dc0: the raw value is the byte offset, equal text shares the entry, clean up 0x42e8e0 after the run") {
    Asm a;
    a.op(0x8010);
    Result r(a.build());
    const Cell lang = r.s.new_string("abcdefghij");   // 11 -> 12 Byte
    CHECK(lang.v == 4);
    CHECK(r.s.new_string("abcdefghij").v == 4);       // same text, counter 0, not cleaned up yet
    const Cell kurz = r.s.new_string("xy");           // 3 -> 4 bytes, behind the first entry
    CHECK(kurz.v == 4 + 12 + 4);
    r.s.push(kurz);
    r.s.run(100);                                     // run ends: counter 0 becomes free, \"xy\" stays
    CHECK(r.s.to_string(kurz) == "xy");
    CHECK(r.s.new_string("ab").v == 4);               // free block 12 > 4, rest 8 becomes a free block at 12
    CHECK(r.s.new_string("cd").v == 4 + 12 + 4 + 4 + 4);   // free rest (4) is not larger than 4: append at the end
    CHECK(r.s.new_string("x").v == 12);               // 2 < 4, rest below 5: whole block
    CHECK(r.s.to_string(kurz) == "xy");
}

TEST("String pool 0x42e8e0: a free block swallows a free successor, once per pass") {
    Asm a;
    a.op(0x8010);
    Result r(a.build());
    CHECK(r.s.new_string("aaaaa").v == 4);    // 6 Byte
    CHECK(r.s.new_string("bbbbb").v == 14);
    CHECK(r.s.new_string("ccccc").v == 24);
    r.s.run(100);                             // all three free, not merged yet
    CHECK(r.s.new_string("dddddddddddddd").v == 34);   // 16 bytes do not fit into any 6 block
    r.s.run(100);                             // 4+14 become one block (16), 24 stays single, 34 free
    CHECK(r.s.new_string("eeeeeeeeeeeee").v == 4);     // 14 bytes < 16, remainder 2: whole block
    CHECK(r.s.new_string("fff").v == 24);
}

TEST("become (0x8009 → 0x42e450 → exit 0x42e1b0): the old script is released and removed from the host, its call_delayed expires") {
    Asm a;
    a.strs.push_back("b.int");
    a.op(0x80ff);                                         // counter for a.int
    a.pushi(1).pushi(1).op(0x8006);                       // call_delayed(1 s, start)
    a.w16(a.code, 0x9001); a.w32(a.code, 0 * 16 + 4);     // push "b.int"
    a.op(0x8009);                                         // become("b.int")
    Asm b;
    b.op(0x80fe).op(0x8010);                              // counter for b.int, halt
    ScriptHost host;
    uint32_t t = 0;
    int runs_a = 0, runs_b = 0;
    std::vector<const Script*> released;
    host.set_clock([&] { return t; });
    host.on_release = [&](Script& sc) { released.push_back(&sc); };
    host.set_resolver([&](const std::string& name) { return name == "a.int" ? a.build() : b.build(); });
    host.set_builtin([&](Script&, const OpInfo& o) {
        if (o.op == 0x80ff) ++runs_a;
        if (o.op == 0x80fe) ++runs_b;
        return true;
    });
    const Script* sa = host.load("a.int");
    host.tick(100);
    CHECK(runs_a == 1);
    CHECK(runs_b == 1);
    CHECK(released.size() == 1 && released[0] == sa);
    CHECK(sa->removed());
    CHECK(host.count() == 2 && host.at(1)->name == "b.int" && !host.at(1)->removed());
    t = 2000;
    host.poll();
    host.tick(100);
    CHECK(runs_a == 1);   // the old call_delayed of a.int must never fire again
    CHECK(runs_b == 1);
}

TEST("cancelall / init_globals (0x8049 → 0x42aa20): deletes all pending call_delayed entries in the same script") {
    Asm a;
    a.op(0x80ff);                       // counter
    a.pushi(1).pushi(1).op(0x8006);     // call_delayed(1 s, start)
    a.op(0x8049);                       // cancelall / init_globals (0x42aa20)
    a.op(0x8010);                       // halt
    ScriptHost host;
    uint32_t t = 0;
    int runs = 0;
    host.set_clock([&] { return t; });
    host.set_resolver([&](const std::string&) { return a.build(); });
    host.set_builtin([&](Script&, const OpInfo& o) { if (o.op == 0x80ff) ++runs; return true; });
    host.load("a.int");
    host.tick(100);
    CHECK(runs == 1);
    t = 2000;
    host.poll();
    host.tick(100);
    CHECK(runs == 1);   // deleted by 0x8049 → no second run
}
