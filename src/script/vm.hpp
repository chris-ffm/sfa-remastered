#pragma once
// Script machine of the .INT files (original: Intrpret.c). Stack machine with typed 6-byte cells,
// a second ("aux") stack, frames (base/global base) and reference-counted strings.
#include "script/int_file.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sfa::script {

enum : uint16_t { T_INT = 0xC001, T_FLOAT = 0xA001, T_STR = 0x9001, T_DSTR = 0x9801 };

struct Cell {
    uint32_t v = 0;
    uint16_t t = T_INT;
    float f() const { float x; static_assert(sizeof x == 4); __builtin_memcpy(&x, &v, 4); return x; }
    static Cell integer(int32_t x) { return {uint32_t(x), T_INT}; }
    static Cell real(float x) { Cell c; __builtin_memcpy(&c.v, &x, 4); c.t = T_FLOAT; return c; }
};

struct ScriptError : std::runtime_error { using std::runtime_error::runtime_error; };

struct OpInfo {
    uint16_t op;
    const char* name;
    int args, rets;
    char evidence;   // T, V or ?
};
const OpInfo* op_info(uint16_t opcode);   // nullptr if not registered

class Script;
class ScriptHost;
// Engine function: receives the script (fetch arguments by pop, result by push). false = not handled.
using Builtin = std::function<bool(Script&, const OpInfo&)>;

class Script {
public:
    Script(IntFile f, ScriptHost* host = nullptr, int id = -1);

    // flags of the original (+0x8c)
    enum : uint16_t { F_DONE = 1, F_ERROR = 4, F_PAUSE = 8, F_WAIT = 0x10, F_CHILD = 0x20, F_HOLD = 0x40, F_ATOMIC = 0x80, F_SPAWN = 0x100 };   // F_SPAWN: waits for a child started by spawn (original 0x100, 0x42e2c0)

    void set_builtin(Builtin b) { builtin_ = std::move(b); }
    void set_clock(std::function<uint32_t()> ms) { clock_ = std::move(ms); }

    // Executes at most max_steps instructions; returns on end, wait or step limit.
    // Yields the number of executed instructions.
    uint64_t run(uint64_t max_steps);

    bool done() const { return flags_ & F_DONE; }
    bool waiting() const { return (flags_ & F_WAIT) != 0; }
    bool removed() const { return removed_; }
    uint16_t flags() const { return flags_; }
    const std::string& error() const { return error_; }
    [[noreturn]] void fail(const std::string& msg) const;   // 0x429720: "Error during execution: %s", abort by longjmp   // last abort message (0x429720), empty = none
    uint32_t ip() const { return ip_; }
    size_t stack_size() const { return stack_.size(); }
    const Cell& peek(size_t k) const { return stack_[stack_.size() - 1 - k]; }   // k-th cell from the top (trace)
    const IntFile& file() const { return file_; }
    std::string current_proc() const;

    // Call a procedure from outside (timers, keys, regions): as the return points in the start code expect it.
    // If the script is still running, the call is queued and executed once it stands still.
    void invoke(uint32_t proc, const std::vector<Cell>& args = {});
    void add_wait(uint32_t ms) { flags_ |= F_WAIT; wake_ = now_ms() + ms; }   // for engine functions that block
    // Timers/conditional calls (call_delayed, call_if): called by the host every frame
    bool poll();   // true: something was started
    // 0x42f9b0 (end of pause): timed calls (flag 1, entry +4) get the pause duration added to the due time +8
    void shift_timed(uint32_t d) { for (auto& e : prt_) if (e.flags & 1) e.due += d; }
    // A blocking command can interrupt the call. The frame lives until the return or until the script aborts.
    struct SyncFrame {};
    std::weak_ptr<SyncFrame> call_sync(uint32_t proc, const std::vector<Cell>& args = {});
    // Execute a procedure with arguments immediately and yield the return value (return point 0x26 = ret_value_pause), e.g. for event handlers
    Cell call_proc(uint32_t proc, const std::vector<Cell>& args);
    // 0x42e9f0 (handler call from the engine): if it fails, the result cell of the caller stays unchanged (nullopt) and msg
    // receives the log line of the original. Reasons: argument count ≠ +0x14 (0x42eb1e, "Wrong number of args to procedure %s");
    // external procedure (flag 4, 0x42ea14) is not implemented.
    std::optional<Cell> call_handler(uint32_t proc, const std::vector<Cell>& args, std::string& msg);
    void block(bool on) { flags_ = on ? uint16_t(flags_ | F_CHILD) : uint16_t(flags_ & ~F_CHILD); }   // stop/release the script (dialogues)
    std::string describe_triggers() const;   // debug: waiting timed/conditional calls
    bool idle() const { return (flags_ & F_DONE) != 0; }
    size_t pending() const { return pending_calls_.size(); }

    // access for engine functions
    Cell pop();                          // releases a string reference
    void push(Cell c);
    std::string to_string(const Cell& c) const;
    Cell new_string(const std::string& s);   // dynamic, counter 0 (push increases it)
    size_t depth() const { return stack_.size(); }
    uint32_t now_ms() const;
    uint32_t timed_now_ms() const;
    int id() const { return id_; }
    Script* parent = nullptr;   // parent script (waits for this one on callstart)
    Script* child = nullptr;
    Cell debug_global(uint32_t idx) { return slot(gp_, idx, "debug"); }   // tests: read a global variable
    std::string debug_global_text(uint32_t idx) const { const int64_t i = gp_ + int64_t(idx); return gp_ < 0 || i >= int64_t(stack_.size()) ? std::string() : to_string(stack_[size_t(i)]); }   // debug window: empty = does not exist
    void debug_set_global(uint32_t idx, int value) { Cell& d = slot(gp_, idx, "debug"); release(d); d = Cell::integer(value); }   // development aid (screenshots, tests)
    std::string name;

    // debug trace: called per instruction before it is executed
    std::function<void(const Script&, uint32_t ip, uint16_t word)> trace;

    friend class ScriptHost;
private:
    IntFile file_;
    std::vector<Cell> stack_, aux_;
    std::vector<uint8_t> pool_;   // dynamic strings, layout like script+0x30 (see new_string)
    int16_t pool16(size_t at) const;
    void pool16(size_t at, int16_t v);
    bool pool_entry(const Cell& c) const;
    void compact_strings();
    uint32_t ip_ = 0;
    int64_t bp_ = -1, gp_ = -1;
    uint16_t flags_ = 0;
    std::string error_;
    uint16_t word_ = 0;
    uint32_t wake_ = 0;
    struct ProcRt { uint32_t flags = 0, due = 0, cond = 0; };   // flags: 1 = timed call, 2 = condition call
    std::vector<ProcRt> prt_;
    Cell eval_condition(uint32_t addr);
    struct Pending { uint32_t proc; std::vector<Cell> args; };
    std::vector<Pending> pending_calls_;
    std::map<size_t, std::shared_ptr<SyncFrame>> suspended_sync_;   // depth of the return point on the aux stack
    void start_call(const Pending& p);
    void start_at(uint32_t start, bool atomic, const std::vector<Cell>& args);
    void start_polled(uint32_t proc);
    Builtin builtin_;
    std::function<uint32_t()> clock_;
    ScriptHost* host_ = nullptr;
    int id_ = -1;
    bool released_ = false;   // +0x94: release already reported (0x429be0)
    bool removed_ = false;    // taken out of the script list 0x5f82ac (0x42f8c0): no longer runs, no timed/conditional calls
    void release_once();      // 0x429be0

    void step();
    Cell pop_aux();
    void push_aux(Cell c);
    void addref(const Cell& c);
    void release(const Cell& c);
    void exec(uint16_t op);
    void state_restore();
    void ret_family(uint16_t op);
    void external_call(uint32_t proc);
    Script* fork_script(const std::string& file);
    void binary_arith(uint16_t op);
    void compare(uint16_t op);
    int compare_values(const Cell& a, const Cell& b) const;
    bool truthy(const Cell& c) const;
    Cell& slot(int64_t base, uint32_t idx, const char* what);
};

} // namespace sfa::script

namespace sfa::script {

// Manages all running scripts (original: list from Intrpret.c/FUN_0042f620), exports and external variables.
class ScriptHost {
public:
    using Resolver = std::function<std::vector<uint8_t>(const std::string& name)>;   // file name -> bytes (empty = not found)

    void set_resolver(Resolver r) { resolver_ = std::move(r); }
    void set_builtin(Builtin b) { builtin_ = std::move(b); }
    void set_clock(std::function<uint32_t()> ms) { clock_ = std::move(ms); }
    void set_timed_clock(std::function<uint32_t()> ms) { timed_clock_ = std::move(ms); }   // base for call_delayed during a pause (0x42a789/0x42f9b0)
    uint32_t now() const { return clock_ ? clock_() : 0; }
    uint32_t timed_now() const { return timed_clock_ ? timed_clock_() : now(); }

    Script* load(const std::string& name);                 // new script from a file, not run yet
    // One round: every running script up to steps instructions. Yields the number of executed instructions.
    uint64_t tick(uint64_t steps);
    bool poll() {   // 0x42f6f0: likewise the youngest script first
        bool started = false;
        for (size_t i = scripts_.size(); i-- > 0;) if (!scripts_[i]->removed_ && !scripts_[i]->released_) started |= scripts_[i]->poll();
        return started;
    }
    void shift_timed(uint32_t d) { for (auto& sc : scripts_) sc->shift_timed(d); }   // 0x42f9b0: end of the pause
    size_t count() const { return scripts_.size(); }
    Script* at(size_t i) { return scripts_[i].get(); }
    const Script* at(size_t i) const { return scripts_[i].get(); }

    struct Export { Script* owner; uint32_t start; uint32_t nargs; };
    std::map<std::string, Export> exports;                 // keys in lower case
    std::map<std::string, Cell> extvars;
    std::map<std::string, std::string> extstrings;         // strings of external variables
    std::map<std::string, std::string> extowners;          // owner per external variable: name of the creating script (0x410ca0, entry +0x20); empty = unknown
    std::function<void(const Script&, uint32_t, uint16_t)> trace;   // set for every newly loaded script
    // Abort through 0x429720 (longjmp to script+0x3c): 0x42e660 catches it, sets +0x8c |= 5 (F_DONE|F_ERROR) and returns.
    // Without a callback the error is thrown on (tests without the engine).
    std::function<void(const Script&, const std::string&)> on_error;
    std::function<void(Script&)> on_release;               // 0x429be0 → 0x429600: subscribers of the list 0x5f6fe8 (registered through 0x429530)
    bool auto_extvars = false;                             // create unknown external variables on first access (test mode)

private:
    friend class Script;
    Resolver resolver_;
    Builtin builtin_;
    std::function<uint32_t()> clock_;
    std::function<uint32_t()> timed_clock_;
    std::vector<std::unique_ptr<Script>> scripts_;
};

} // namespace sfa::script
