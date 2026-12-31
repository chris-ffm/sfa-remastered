#include "script/vm.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace sfa::script {

namespace {
const OpInfo kOps[] = {
#include "script/opcode_table.inc"
};
constexpr uint16_t kMaskNoStr = 0xF7FF;
}

const OpInfo* op_info(uint16_t opcode) {
    for (const auto& o : kOps)
        if (o.op == opcode) return &o;
    return nullptr;
}

Script::Script(IntFile f, ScriptHost* host, int id) : file_(std::move(f)), host_(host), id_(id) {
    prt_.resize(file_.procs.size());
}

uint32_t Script::now_ms() const {
    if (clock_) return clock_();
    return host_ ? host_->now() : 0;
}

uint32_t Script::timed_now_ms() const {
    if (clock_) return clock_();
    return host_ ? host_->timed_now() : 0;
}

std::string Script::current_proc() const {
    const ProcEntry* best = nullptr;
    for (const auto& p : file_.procs)
        if (p.start && p.start <= ip_ && (!best || p.start > best->start)) best = &p;
    return best ? best->name : "?";
}

void Script::fail(const std::string& msg) const {
    char buf[64];
    std::snprintf(buf, sizeof buf, " (ip %06x)", ip_);
    throw ScriptError("Error during execution: " + msg + " [" + name + ": procedure " + current_proc() + "]" + buf);
}

// ------------------------------------------------------------------ Strings
// Pool as in the original (script+0x30): header int32 total length, entries from 4 on with int16 length (negative = free), int16 counter, text + null byte
// padded to even length, ends with length 0x8000. The raw value of a T_DSTR cell is the byte offset of the entry (scripts calculate with it, e.g. M02 neg).
int16_t Script::pool16(size_t at) const { return int16_t(uint16_t(pool_[at] | (pool_[at + 1] << 8))); }
void Script::pool16(size_t at, int16_t v) { pool_[at] = uint8_t(uint16_t(v)); pool_[at + 1] = uint8_t(uint16_t(v) >> 8); }

Cell Script::new_string(const std::string& s) {   // 0x429dc0
    const std::string t = s.substr(0, s.find('\0'));
    int len = int(t.size()) + 1;
    if (len & 1) ++len;
    auto put = [&](size_t at) {
        std::memset(&pool_[at + 4], 0, size_t(len));
        std::memcpy(&pool_[at + 4], t.data(), t.size());
        pool16(at + 2, 0);
        return Cell{uint32_t(at), T_DSTR};
    };
    if (pool_.empty()) {
        pool_.assign(8, 0);
        pool16(4, int16_t(-0x8000));
        pool16(6, 1);
    } else {
        for (size_t at = 4; pool16(at) != -0x8000;) {
            const int l = pool16(at);
            if (l < 0) {
                if (len < -l) {   // only strictly larger free blocks; a remainder below 5 bytes stays with the entry
                    if (-l - len < 5) pool16(at, int16_t(-l));
                    else { pool16(at + size_t(len) + 4, int16_t(len + l + 4)); pool16(at + size_t(len) + 6, 0); pool16(at, int16_t(len)); }
                    return put(at);
                }
                at += size_t(-l) + 4;
            } else {
                if (l == len && t == reinterpret_cast<const char*>(&pool_[at + 4])) return {uint32_t(at), T_DSTR};   // same text: reuse the entry
                at += size_t(l) + 4;
            }
        }
    }
    const size_t at = pool_.size() - 4;   // old end marker
    pool_.resize(pool_.size() + size_t(len) + 4, 0);
    int32_t total;
    std::memcpy(&total, pool_.data(), 4);
    total += len + 4;
    std::memcpy(pool_.data(), &total, 4);
    pool16(at, int16_t(len));
    put(at);
    pool16(at + size_t(len) + 4, int16_t(-0x8000));
    pool16(at + size_t(len) + 6, 1);
    return {uint32_t(at), T_DSTR};
}

bool Script::pool_entry(const Cell& c) const { return c.t == T_DSTR && size_t(c.v) + 4 < pool_.size(); }

void Script::addref(const Cell& c) {
    if (pool_entry(c)) pool16(c.v + 2, int16_t(pool16(c.v + 2) + 1));
}

void Script::release(const Cell& c) {   // 0x4298e0: only lowers the counter, the entry is freed no earlier than the clean-up after the run
    if (!pool_entry(c)) return;
    if (pool16(c.v + 2) == 0) fail("Reference count zero for string");
    pool16(c.v + 2, int16_t(pool16(c.v + 2) - 1));
}

void Script::compact_strings() {   // 0x42e8e0: counter 0 becomes free, a free block swallows a free successor (once per pass)
    if (pool_.empty()) return;
    for (size_t at = 4; pool16(at) != -0x8000;) {
        const int l = pool16(at);
        size_t step = size_t(l < 0 ? -l : l);
        if (l > 0) {
            if (pool16(at + 2) == 0) { pool16(at, int16_t(-l)); pool16(at + 2, 0); }
        } else {
            const size_t nx = at + step + 4;
            const int nl = pool16(nx);
            if (nl != -0x8000 && nl < 0 && int(step) + 4 - nl < 0x7ffe) {
                pool16(at, int16_t(l + nl - 4));
                step = step - size_t(nl) + 4;
            }
        }
        at += step + 4;
    }
}

std::string Script::to_string(const Cell& c) const {
    char b[64];
    switch (c.t & kMaskNoStr) {
    case T_STR: return (c.t & 0x800) ? (pool_entry(c) ? std::string(reinterpret_cast<const char*>(&pool_[c.v + 4])) : std::string()) : file_.static_string(c.v);
    case T_FLOAT: std::snprintf(b, sizeof b, "%.5f", double(c.f())); return b;
    default: std::snprintf(b, sizeof b, "%d", int32_t(c.v)); return b;
    }
}

// ------------------------------------------------------------------ Stack
Cell Script::pop() {
    if (stack_.empty()) fail("Stack underflow");
    Cell c = stack_.back();
    stack_.pop_back();
    release(c);
    return c;
}

void Script::push(Cell c) {
    addref(c);
    stack_.push_back(c);
}

Cell Script::pop_aux() {
    if (aux_.empty()) fail("Aux stack underflow");
    Cell c = aux_.back();
    aux_.pop_back();
    release(c);
    return c;
}

void Script::push_aux(Cell c) {
    addref(c);
    aux_.push_back(c);
}

Cell& Script::slot(int64_t base, uint32_t idx, const char* what) {
    int64_t i = base + int64_t(idx);
    if (base < 0 || i < 0 || i >= int64_t(stack_.size())) fail(std::string("stack access out of range at ") + what);
    return stack_[size_t(i)];
}

bool Script::truthy(const Cell& c) const {
    switch (c.t & kMaskNoStr) {
    case T_STR: return true;
    case T_FLOAT: return (c.v & 0x7fffffff) != 0;
    default: return c.v != 0;
    }
}

// ------------------------------------------------------------------ Arithmetic
namespace {
bool is_num(uint16_t t) { return t == T_INT || t == T_FLOAT; }
double as_double(const Cell& c) { return c.t == T_FLOAT ? double(c.f()) : double(int32_t(c.v)); }
}

void Script::binary_arith(uint16_t op) {
    Cell b = pop(), a = pop();   // a = left (taken off second), b = right
    uint16_t ta = a.t & kMaskNoStr, tb = b.t & kMaskNoStr;
    if (op == 0x8039 && (ta == T_STR || tb == T_STR)) {          // concatenation
        std::string l = ta == T_STR ? to_string(a) : (ta == T_FLOAT ? [&] { char x[64]; std::snprintf(x, sizeof x, "%.5f", as_double(a)); return std::string(x); }() : to_string(a));
        std::string r = tb == T_STR ? to_string(b) : (tb == T_FLOAT ? [&] { char x[64]; std::snprintf(x, sizeof x, "%.5f", as_double(b)); return std::string(x); }() : to_string(b));
        push(new_string(l + r));
        return;
    }
    if (!is_num(ta) || !is_num(tb)) { push(Cell::integer(0)); return; }
    const bool fl = ta == T_FLOAT || tb == T_FLOAT;
    if (fl) {
        // Mixed integer/floating point: sub, mul, div convert the integer as unsigned (fild QWORD with 0 in the upper part, 0x42c75f/0x42c87c), add as signed (fild DWORD, 0x42c4f5)
        const bool uns = op != 0x8039;
        auto num = [&](const Cell& c) { return c.t == T_FLOAT ? double(c.f()) : (uns ? double(c.v) : double(int32_t(c.v))); };
        float x = float(num(a)), y = float(num(b)), r = 0;
        switch (op) {
        case 0x8039: r = x + y; break;
        case 0x803a: r = x - y; break;
        case 0x803b: r = x * y; break;
        case 0x803c: if (y == 0) fail("Division (DIV) by zero"); r = x / y; break;
        default: break;
        }
        push(Cell::real(r));
    } else {
        int32_t x = int32_t(a.v), y = int32_t(b.v), r = 0;
        switch (op) {
        case 0x8039: r = int32_t(uint32_t(x) + uint32_t(y)); break;
        case 0x803a: r = int32_t(uint32_t(x) - uint32_t(y)); break;
        case 0x803b: r = int32_t(uint32_t(x) * uint32_t(y)); break;
        case 0x803c: if (y == 0) fail("Division (DIV) by zero"); r = int32_t(uint32_t(x) / uint32_t(y)); break;   // original 0x42ca56: unsigned division (div, not idiv)
        default: break;
        }
        push(Cell::integer(r));
    }
}

int Script::compare_values(const Cell& a, const Cell& b) const {
    uint16_t ta = a.t & kMaskNoStr, tb = b.t & kMaskNoStr;
    if (ta == T_STR || tb == T_STR) {
        char x[64], y[64];
        auto str = [&](const Cell& c, uint16_t t, char* buf) -> std::string {
            if (t == T_STR) return to_string(c);
            if (t == T_FLOAT) std::snprintf(buf, 64, "%.05f", as_double(c)); else std::snprintf(buf, 64, "%d", int32_t(c.v));
            return buf;
        };
        int r = std::strcmp(str(a, ta, x).c_str(), str(b, tb, y).c_str());
        return r < 0 ? -1 : r > 0 ? 1 : 0;
    }
    double x = as_double(a), y = as_double(b);
    return x < y ? -1 : x > y ? 1 : 0;
}

void Script::compare(uint16_t op) {
    Cell b = pop(), a = pop();
    int c = compare_values(a, b);
    bool r = false;
    switch (op) {
    case 0x8033: r = c == 0; break;
    case 0x8034: r = c != 0; break;
    // Source code view (a = left = pushed last+1, b = right); the original compares (top element OP second one),
    // checked against the assembly of 0042b3a0/0042b720/0042baa0/0042be20 and pow() in M01X.INT
    case 0x8035: r = c <= 0; break;   // a <= b
    case 0x8036: r = c >= 0; break;   // a >= b
    case 0x8037: r = c < 0; break;    // a <  b
    case 0x8038: r = c > 0; break;    // a >  b
    }
    push(Cell::integer(r));
}


// ------------------------------------------------------------------ Several scripts
Script* Script::fork_script(const std::string& file) {
    if (!host_) fail("no host for " + file);
    Script* c = host_->load(file);
    if (!c) fail("couldn't fork script " + file);
    c->run(0x18);   // like the original: ScriptRun(s, 0x18)
    return c;
}

// 801f: saved state values from the stack (stack mark, wait function, flags)
void Script::state_restore() {
    pop();                          // +0x90: stack mark (not modelled)
    Cell h = pop();                 // +0x88: wait state (here: wake-up time)
    Cell f = pop();                 // +0x8c: Flags
    wake_ = h.v;
    flags_ = uint16_t(f.v);
}

// 8020–8026: return to one of the return points of the start code (0x16 … 0x28)
void Script::ret_family(uint16_t op) {
    Cell rv;
    const bool has_value = op == 0x8024 || op == 0x8025 || op == 0x8026;
    if (has_value) rv = pop();
    state_restore();
    auto wake_caller = [&]() -> Script* {
        Cell sp = pop_aux();            // pointer (id) of the calling script
        Cell h = pop_aux();
        Cell f = pop_aux();
        Script* caller = (host_ && sp.v < host_->scripts_.size()) ? host_->scripts_[sp.v].get() : nullptr;
        if (!caller) fail("caller not found");
        caller->wake_ = h.v;
        caller->flags_ = uint16_t(f.v);
        return caller;
    };
    auto copy_in = [&](Script* dst, Cell v) {
        if ((v.t & kMaskNoStr) == T_STR) { dst->push(dst->new_string(to_string(v))); }
        else dst->push(v);
    };
    switch (op) {
    case 0x8020: ip_ = pop_aux().v; break;
    case 0x8021:
        ip_ = pop_aux().v;
        // After a dialogue the host runs the rest of the procedure. Only a call_sync that is still active waits for F_HOLD.
        if (!suspended_sync_.erase(aux_.size())) flags_ |= F_HOLD;
        break;
    case 0x8022: wake_caller(); ip_ = pop_aux().v; break;
    case 0x8023: wake_caller(); ip_ = pop_aux().v; flags_ |= F_HOLD; break;
    case 0x8024: {
        Script* c = wake_caller();
        copy_in(c, rv);
        if (c->flags_ & F_ATOMIC) flags_ = uint16_t(flags_ & ~F_ATOMIC);
        ip_ = pop_aux().v;
        c->ip_ = c->pop_aux().v;
        break;
    }
    case 0x8025: ip_ = pop_aux().v; flags_ |= F_HOLD; push(rv); break;
    case 0x8026: wake_caller(); ip_ = pop_aux().v; flags_ |= F_HOLD; push(rv); break;
    }
}

// 8005 with extern flag: look up the procedure in another script through the export table and start it there
void Script::external_call(uint32_t procidx) {
    const ProcEntry& p = file_.procs[procidx];
    std::string key = p.name;
    for (auto& ch : key) ch = char(std::tolower((unsigned char)ch));
    if (!host_) fail("External procedure " + p.name + " not found");
    auto it = host_->exports.find(key);
    if (it == host_->exports.end() || !it->second.owner) fail("External procedure " + p.name + " not found");
    Script* c = it->second.owner;
    Cell nargs = pop();
    if (nargs.v != it->second.nargs) fail("Wrong number of arguments to external procedure " + p.name);
    // save the state of the target: aux = [ip, flags of the caller, wait state, caller, return 0x24]
    c->push_aux(Cell::integer(int32_t(c->ip_)));
    c->push_aux(Cell::integer(int32_t(flags_)));
    c->push_aux(Cell::integer(int32_t(wake_)));
    c->push_aux(Cell::integer(int32_t(id_)));
    c->push_aux(Cell::integer(0x24));
    c->push(Cell::integer(int32_t(c->flags_)));
    c->push(Cell::integer(int32_t(c->wake_)));
    c->push(Cell::integer(0));
    std::vector<Cell> args;
    for (uint32_t i = 0; i < nargs.v; ++i) args.push_back(pop());
    for (uint32_t i = nargs.v; i-- > 0;) {
        Cell v = args[i];
        if ((v.t & kMaskNoStr) == T_STR) v = c->new_string(to_string(v));
        c->push(v);
    }
    c->push(Cell::integer(int32_t(nargs.v)));
    flags_ |= F_CHILD;
    c->flags_ = 0;
    c->ip_ = it->second.start;
    if ((file_.procs[procidx].flags & 0x10) || (flags_ & F_ATOMIC)) c->flags_ |= F_ATOMIC;
}

// Synchronous call of a procedure; the return value is discarded (return point 0x18 = drop + ret_restore_pause)
std::weak_ptr<Script::SyncFrame> Script::call_sync(uint32_t proc, const std::vector<Cell>& args) {
    const size_t depth = aux_.size();
    push(Cell::integer(int32_t(flags_)));
    push(Cell::integer(int32_t(wake_)));
    push(Cell::integer(0));
    push_aux(Cell::integer(int32_t(ip_)));
    push_aux(Cell::integer(0x18));
    for (const Cell& arg : args) push(arg);
    push(Cell::integer(int32_t(args.size())));   // argument count
    flags_ = 0;
    ip_ = file_.procs[proc].start;
    if (file_.procs[proc].flags & 0x10) flags_ |= F_ATOMIC;
    run(2000000);
    if (flags_ & F_HOLD) flags_ = uint16_t(flags_ & ~F_HOLD);
    else if (!done() && !released_ && aux_.size() > depth) {
        auto frame = std::make_shared<SyncFrame>();
        suspended_sync_[depth] = frame;
        return frame;
    }
    return {};
}

Cell Script::call_proc(uint32_t proc, const std::vector<Cell>& args) {
    if (proc >= file_.procs.size()) fail("call_proc: procedure out of range");
    const size_t depth = stack_.size();
    push(Cell::integer(int32_t(flags_)));
    push(Cell::integer(int32_t(wake_)));
    push(Cell::integer(0));
    push_aux(Cell::integer(int32_t(ip_)));
    push_aux(Cell::integer(0x26));   // ret_value_pause: restore the state, return value onto the stack, flag HOLD
    for (const Cell& a : args) push(a);
    push(Cell::integer(int32_t(args.size())));
    flags_ = 0;
    ip_ = file_.procs[proc].start;
    if (file_.procs[proc].flags & 0x10) flags_ |= F_ATOMIC;
    run(2000000);
    Cell r = Cell::integer(0);
    if (flags_ & F_HOLD) {
        flags_ = uint16_t(flags_ & ~F_HOLD);
        if (stack_.size() > depth) r = pop();
    }
    return r;
}

std::optional<Cell> Script::call_handler(uint32_t proc, const std::vector<Cell>& args, std::string& msg) {
    if (proc >= file_.procs.size()) { msg = "handler: procedure " + std::to_string(proc) + " outside the table"; return std::nullopt; }
    const ProcEntry& p = file_.procs[proc];
    if (p.flags & 4) {   // 0x42ea14: external procedure through 0x410e50 (name) – not implemented
        msg = "not implemented: handler with external procedure " + p.name + " (0x42ea1f)";
        return std::nullopt;
    }
    if (args.size() != p.nargs) { msg = "Wrong number of args to procedure " + p.name; return std::nullopt; }   // 0x5c1dc4
    return call_proc(proc, args);
}

// Evaluate a condition expression: code from addr runs up to `pause` and leaves the result on the stack
Cell Script::eval_condition(uint32_t addr) {
    const uint32_t sip = ip_, swake = wake_;
    const uint16_t sflags = flags_;
    const size_t depth = stack_.size();
    ip_ = addr;
    flags_ = 0;
    run(1000000);
    Cell r = Cell::integer(0);
    if (stack_.size() > depth) { r = stack_.back(); while (stack_.size() > depth) pop(); }
    ip_ = sip; wake_ = swake; flags_ = sflags;
    return r;
}

std::string Script::describe_triggers() const {
    std::string o;
    char b[160];
    for (size_t i = 0; i < prt_.size(); ++i) {
        if (!prt_[i].flags) continue;
        std::snprintf(b, sizeof b, "  %s: %s%s due %u condition @%06x -> %s\n", name.c_str(), prt_[i].flags & 1 ? "time" : "", prt_[i].flags & 2 ? "condition" : "", prt_[i].due, prt_[i].cond, file_.procs[i].name.c_str());
        o += b;
    }
    return o;
}

// 0x42f6f0: procedure table in ascending order. A procedure that is due is only started here (0x42f350 → 0x42ecd0 creates the frame), it
// runs in the next pass of the main loop. Of several that are due at once the one started last (highest index) therefore runs
// first, the others afterwards. Only "atomic" procedures (flag 0x10) run immediately (0x42f45a → 0x42e660).
bool Script::poll() {
    bool started = false;
    for (size_t i = 0; i < prt_.size(); ++i) {
        ProcRt& e = prt_[i];
        if (e.flags & 2) {
            const Cell r = eval_condition(e.cond);
            if (r.v == 0 || (r.t & kMaskNoStr) == T_STR) continue;
        } else if (!(e.flags & 1) || e.due >= now_ms()) {   // 0x42f86e jbe
            continue;
        }
        e.flags = 0;   // 0x42f82e / 0x42f876: 0x429a10(0, …, 4) clears the whole flag field
        start_polled(uint32_t(i));
        started = true;
    }
    return started;
}

// 0x42f350: external procedures (flag 4) start in the owning script (0x410e50 → 0x42f4b0), otherwise in the own one (0x42f480)
void Script::start_polled(uint32_t proc) {
    const ProcEntry& p = file_.procs[proc];
    Script* s = this;
    uint32_t start = p.start;
    if (p.flags & 4) {
        std::string key = p.name;
        for (auto& ch : key) ch = char(std::tolower((unsigned char)ch));
        const auto it = host_ ? host_->exports.find(key) : decltype(host_->exports.find(key)){};
        if (!host_ || it == host_->exports.end() || !it->second.owner || it->second.nargs != 0) return;   // 0x42f3c8 / 0x42f3e8: message only
        s = it->second.owner;
        start = it->second.start;
    }
    s->start_at(start, (p.flags & 0x10) != 0, {});
    if (p.flags & 0x10) s->run(0);
}

void Script::invoke(uint32_t proc, const std::vector<Cell>& args) {
    if (proc >= file_.procs.size()) fail("invoke: procedure out of range");
    pending_calls_.push_back({proc, args});
    for (const Cell& a : args) addref(a);   // port queue: waiting strings survive the clean-up after the run
    if (idle()) { Pending p = pending_calls_.front(); pending_calls_.erase(pending_calls_.begin()); start_call(p); }
}

// The call uses the return points of the start code: 0x14 = drop + ret_restore (restores state and ip of the script)
void Script::start_call(const Pending& p) {
    start_at(file_.procs[p.proc].start, (file_.procs[p.proc].flags & 0x10) != 0, p.args);
    for (const Cell& a : p.args) release(a);
}

void Script::start_at(uint32_t start, bool atomic, const std::vector<Cell>& args) {
    push(Cell::integer(int32_t(flags_)));
    push(Cell::integer(int32_t(wake_)));
    push(Cell::integer(0));
    push_aux(Cell::integer(int32_t(ip_)));
    push_aux(Cell::integer(0x14));
    for (const Cell& a : args) push(a);
    push(Cell::integer(int32_t(args.size())));
    flags_ = atomic ? F_ATOMIC : 0;
    ip_ = start;
}

// ------------------------------------------------------------------ Execution
uint64_t Script::run(uint64_t max_steps) {
    // 0x42e660: in the atomic state (0x80) no instruction counts against the quota (0x42e74a), on entry it is then at least 3
    // (0x42e71c). The upper limit of 2000000 exists only in the port (protection against endless loops).
    if ((flags_ & F_ATOMIC) && max_steps < 3) max_steps = 3;
    uint64_t n = 0, left = max_steps;
    const uint64_t limit = std::max<uint64_t>(max_steps, 2000000);
    const bool runs = !(flags_ & (F_CHILD | F_SPAWN));   // 0x42e6ae: if the script is waiting (0x120), the run ends without clean-up
    try {
        while (n < limit && ((flags_ & F_ATOMIC) || left > 0) && !(flags_ & (F_DONE | F_PAUSE | F_CHILD | F_HOLD | F_SPAWN))) {
            if (flags_ & F_WAIT) {
                if (now_ms() < wake_) break;
                flags_ = uint16_t(flags_ & ~F_WAIT);
            }
            if (!(flags_ & F_ATOMIC)) --left;
            step();
            ++n;
        }
        if (runs) compact_strings();   // 0x42e8ad, not after a script error (return through setjmp)
    } catch (const ScriptError& ex) {   // 0x42e6f6 setjmp, return through 0x429720: 0x42e705 or [s+0x8c], 5 and end of the run
        flags_ |= F_DONE | F_ERROR;
        error_ = ex.what();
        if (!host_ || !host_->on_error) throw;
        host_->on_error(*this, error_);
    }
    if (idle()) suspended_sync_.clear();
    if (idle() && !pending_calls_.empty()) { Pending p = pending_calls_.front(); pending_calls_.erase(pending_calls_.begin()); start_call(p); }
    // The end of a child script wakes the waiting parent script: when removing the child (0x429bb0) the original clears the wait flags 0x20 (callstart)
    // and 0x100 (spawn) of the parent script and its child pointer. F_CHILD alone (dialogue lock through block()) does not belong to a child.
    // (callstart parents: epilogue 0x42e85b releases them on "done"; spawn parents (0x100) are released only by the command exit, an idle child (halt) keeps them waiting)
    if ((flags_ & F_DONE) && parent && parent->child == this && (parent->flags_ & F_CHILD)) {
        parent->flags_ = uint16_t(parent->flags_ & ~F_CHILD);
        parent->child = nullptr;
        parent = nullptr;
    }
    return n;
}

void Script::step() {
    if (ip_ + 2 > file_.data.size()) fail("ip beyond the end of the file");
    const uint32_t at = ip_;
    word_ = file_.u16(ip_);
    ip_ += 2;
    if (!(word_ & 0x8000)) { char b[64]; std::snprintf(b, sizeof b, "Bad opcode %x", word_); fail(b); }
    if (trace) trace(*this, at, word_);
    exec(uint16_t(0x8000 | (word_ & 0x3ff)));
}

void Script::exec(uint16_t op) {
    auto need_int = [&](const Cell& c, const char* what) {
        if ((c.t & kMaskNoStr) != T_INT) fail(std::string("Invalid type given to ") + what);
    };
    switch (op) {
    case 0x8000: return;
    case 0x8001: {   // push: immediate, type from the instruction word
        Cell c{file_.u32(ip_), word_};
        ip_ += 4;
        push(c);
        return;
    }
    case 0x8002: case 0x804a: flags_ |= F_ATOMIC; return;
    case 0x8003: case 0x804b: flags_ = uint16_t(flags_ & ~F_ATOMIC); return;
    case 0x8004: { Cell a = pop(); need_int(a, "jmp"); ip_ = a.v; return; }
    case 0x8005: {   // call
        Cell a = pop();
        need_int(a, "call");
        if (a.v >= file_.procs.size()) fail("Invalid address given to call");
        const ProcEntry& p = file_.procs[a.v];
        if (p.flags & 4) { external_call(a.v); return; }
        ip_ = p.start;
        if (p.flags & 0x10) flags_ |= F_ATOMIC;
        return;
    }

    case 0x8006: {   // call_delayed(seconds, procedure)
        Cell p = pop(), t = pop();
        if ((p.t & kMaskNoStr) != T_INT) fail("Invalid procedure type given to call");
        if ((t.t & kMaskNoStr) != T_INT) fail("Invalid time given to call");
        if (p.v >= prt_.size()) fail("Invalid procedure offset given to call");
        prt_[p.v].flags |= 1;
        prt_[p.v].due = timed_now_ms() + t.v * 1000;
        return;
    }
    case 0x8007: {   // call_if(address, procedure): calls the procedure as soon as the expression at the address is true
        Cell p = pop(), a = pop();
        if ((p.t & kMaskNoStr) != T_INT) fail("Invalid procedure type given to conditional call");
        if ((a.t & kMaskNoStr) != T_INT) fail("Invalid address given to conditional call");
        if (p.v >= prt_.size()) fail("Invalid procedure offset given to conditional call");
        prt_[p.v].flags |= 2;
        prt_[p.v].cond = a.v;
        return;
    }
    case 0x8048: {   // cancel
        Cell p = pop();
        if ((p.t & kMaskNoStr) != T_INT) fail("invalid type given to cancel");
        if (p.v >= prt_.size()) fail("Invalid procedure offset given to cancel");
        prt_[p.v].flags = 0;
        return;
    }
    case 0x8008: case 0x800a: case 0x800b: case 0x8009: {   // callstart, spawn, fork, become
        Cell nm = pop();
        if ((nm.t & kMaskNoStr) != T_STR) fail(op == 0x8008 ? "Invalid type given to callstart" : op == 0x800a ? "Invalid type given to spawn" : "Invalid type given to fork");
        if ((op == 0x8008 || op == 0x800a) && child) fail("Error: already have a child process");
        std::string file = to_string(nm);
        if (op == 0x8008) flags_ |= F_CHILD;
        if (op == 0x800a) flags_ |= F_SPAWN;
        Script* c = fork_script(file);
        if (op == 0x8008 || op == 0x800a) { child = c; c->parent = this; }
        if (op == 0x800a && (flags_ & F_ATOMIC)) { c->flags_ |= F_ATOMIC; c->run(~0ull >> 1); }
        if (op == 0x8009) {   // become (0x42e450): the child takes the place of the parent script, which calls exit (0x42e1b0 → 0x429be0)
            Script* oldp = parent;
            if (oldp) { c->parent = oldp; oldp->child = c; }
            parent = nullptr;
            flags_ |= F_DONE;
            release_once();
        }
        return;
    }
    case 0x8014: {   // read an external variable
        Cell nm = pop();
        std::string key = file_.symbol(nm.v);
        if (host_ && host_->auto_extvars && !host_->extvars.count(key)) {
            host_->extvars[key] = Cell::integer(0);
            if (std::getenv("SFA_EXTMISS")) std::fprintf(stderr, "EXT missing: %s (%s)\n", key.c_str(), name.c_str());
        }
        auto it = host_ ? host_->extvars.find(key) : decltype(host_->extvars.end())();
        if (!host_ || it == host_->extvars.end()) fail("External variable " + key + " does not exist");
        Cell v = it->second;
        if (v.t == T_DSTR) v = new_string(host_->extstrings[key]);
        push(v);
        return;
    }
    case 0x8015: {   // write an external variable
        Cell nm = pop(); Cell v = pop();
        std::string key = file_.symbol(nm.v);
        if (host_ && host_->auto_extvars && !host_->extvars.count(key)) host_->extvars[key] = Cell::integer(0);
        if (!host_ || !host_->extvars.count(key)) fail("External variable " + key + " does not exist");
        if ((v.t & kMaskNoStr) == T_STR) { host_->extstrings[key] = to_string(v); v = Cell{0, T_DSTR}; }
        host_->extvars[key] = v;
        return;
    }
    case 0x8016: {   // create an external variable
        Cell nm = pop();
        std::string key = file_.symbol(nm.v);
        if (!host_) fail("no host");
        // 0x42e130 → 0x410ca0(script name, name): exists and is owned by another script (strcmpi) → error; exists in the own
        // script → free the string, value int 0 (0x410d5d/0x410d64); new → remember the owner, int 0.
        // Port: an unknown owner (saved game version 1, console) counts as the own script (assumption, no counterpart in the original).
        if (host_->extvars.count(key)) {
            const std::string& own = host_->extowners[key];
            auto low = [](std::string t) { for (auto& ch : t) ch = char(std::tolower((unsigned char)ch)); return t; };
            if (!own.empty() && low(own) != low(name)) fail("External variable " + key + " already exists");
            host_->extstrings.erase(key);
        }
        host_->extowners[key] = name;
        host_->extvars[key] = Cell::integer(0);
        return;
    }
    case 0x8017: {   // export a procedure: first the procedure number, then the argument count from the stack
        Cell idx = pop(); Cell nargs = pop();
        if (idx.v >= file_.procs.size() || !host_) fail("Error exporting procedure");
        std::string key = file_.procs[idx.v].name;
        for (auto& ch : key) ch = char(std::tolower((unsigned char)ch));
        host_->exports[key] = {this, file_.procs[idx.v].start, nargs.v};
        return;
    }
    case 0x801d: { Cell a = pop_aux(); ip_ = a.v; flags_ |= F_HOLD; return; }
    case 0x801f: state_restore(); return;
    case 0x8020: case 0x8021: case 0x8022: case 0x8023: case 0x8024: case 0x8025: case 0x8026: ret_family(op); return;
    case 0x800c: push(pop_aux()); return;
    case 0x800d: push_aux(pop()); return;
    case 0x8010: flags_ |= F_DONE; return;   // halt: only "done" (idle until the next call)
    case 0x800e:   // exit (0x42e1b0): done and release the parent script waiting on spawn
        flags_ |= F_DONE;
        if (parent && parent->child == this) { parent->flags_ = uint16_t(parent->flags_ & ~(F_SPAWN | F_CHILD)); parent->child = nullptr; parent = nullptr; }
        release_once();   // 0x42e1d5: jmp 0x429be0
        return;
    case 0x800f:   // release_parent (0x42e1e0 → 0x429bb0): release the parent script (clear flags 0x20 and 0x100, drop the child reference); the child keeps running
        if (parent) {
            parent->flags_ = uint16_t(parent->flags_ & ~(F_CHILD | F_SPAWN));
            if (parent->child == this) parent->child = nullptr;
        }
        return;
    case 0x8011: flags_ |= F_PAUSE; return;
    case 0x8012: { Cell i = pop(); need_int(i, "fetchg"); push(slot(gp_, i.v, "fetchg")); return; }
    case 0x8013: { Cell i = pop(); Cell v = pop(); need_int(i, "storeg"); Cell& d = slot(gp_, i.v, "storeg"); release(d); d = v; addref(d); return; }
    case 0x8018: { Cell a = pop(), b = pop(); push(a); push(b); return; }
    case 0x8019: { Cell a = pop_aux(), b = pop_aux(); push_aux(a); push_aux(b); return; }
    case 0x801a: pop(); return;
    case 0x801b: { Cell a = pop(); push(a); push(a); return; }
    case 0x801c: { Cell a = pop_aux(); ip_ = a.v; return; }
    case 0x801e: pop_aux(); return;
    case 0x8027: {
        Cell n = pop(), p = pop();
        if (p.v >= file_.procs.size() || n.v != file_.procs[p.v].nargs) fail("Wrong number of args to procedure");
        return;
    }
    case 0x8028: {
        Cell s = pop();
        if ((s.t & kMaskNoStr) != T_STR) fail("Wrong type given to lookup string procedure");
        std::string pname = to_string(s);
        for (size_t i = 1; i + 1 < file_.procs.size(); ++i) {
            const std::string& pn = file_.procs[i].name;
            if (pn.size() == pname.size() && std::equal(pn.begin(), pn.end(), pname.begin(), [](char x, char y) { return std::tolower((unsigned char)x) == std::tolower((unsigned char)y); })) {
                push(Cell::integer(int32_t(i)));
                return;
            }
        }
        fail("Couldn't find string procedure " + pname);
    }
    case 0x8029: { Cell a = pop_aux(); if (a.t != T_INT) fail("Invalid type given to pop base"); bp_ = int64_t(a.v); return; }
    case 0x802a: while (int64_t(stack_.size()) != bp_) pop(); return;
    case 0x802b: {
        Cell n = pop();
        push_aux(Cell::integer(int32_t(bp_)));
        bp_ = int64_t(stack_.size()) - int64_t(n.v);
        return;
    }
    case 0x802c: gp_ = int64_t(stack_.size()); return;
    case 0x8049:   // cancelall / init_globals (0x42aa20): zeroes every entry of the procedure table (+4 flags, +8 time, +0xc condition)
        for (auto& p : file_.procs) p.flags = 0;
        for (auto& p : prt_) p = ProcRt{};
        return;
    case 0x802d: { Cell i = pop(); if (i.t != T_INT) fail("Invalid type given to fetch proc"); if (i.v >= file_.procs.size()) fail("procedure out of range"); push(Cell::integer(int32_t(file_.procs[i.v].start))); return; }
    case 0x802e: { Cell n = pop(); need_int(n, "dump"); for (uint32_t k = 0; k < n.v; ++k) pop(); return; }
    case 0x802f: { Cell c = pop(); Cell a = pop(); if (c.v == 0) ip_ = a.v; return; }
    case 0x8030: { Cell c = pop(); if (c.v == 0) { Cell a = pop(); ip_ = a.v; } return; }
    case 0x8031: { Cell i = pop(); Cell v = pop(); if (i.t != T_INT) fail("Invalid type given to store"); Cell& d = slot(bp_, i.v, "store"); release(d); d = v; addref(d); return; }
    case 0x8032: { Cell i = pop(); if (i.t != T_INT) fail("Invalid type given to fetch"); push(slot(bp_, i.v, "fetch")); return; }
    case 0x8033: case 0x8034: case 0x8035: case 0x8036: case 0x8037: case 0x8038: compare(op); return;
    case 0x8039: case 0x803a: case 0x803b: case 0x803c: binary_arith(op); return;
    case 0x803d: {
        Cell b = pop(), a = pop();
        if (a.t == T_FLOAT) { fail("Trying to MOD a float"); }
        if (b.t == T_FLOAT) { fail("Trying to MOD with a float"); }
        if (b.v == 0) fail("Division (MOD) by zero");
        push(Cell::integer(int32_t(a.v % b.v)));   // original 0x42cb61: unsigned remainder (div)
        return;
    }
    case 0x803e: { Cell b = pop(), a = pop(); push(Cell::integer(truthy(a) && truthy(b))); return; }
    case 0x803f: { Cell b = pop(), a = pop(); push(Cell::integer(truthy(a) || truthy(b))); return; }
    case 0x8040: case 0x8041: case 0x8042: {
        Cell b = pop(), a = pop();
        auto iv = [](const Cell& c) { return c.t == T_FLOAT ? int32_t(c.f()) : int32_t(c.v); };
        int32_t x = iv(a), y = iv(b);
        push(Cell::integer(op == 0x8040 ? (x & y) : op == 0x8041 ? (x | y) : (x ^ y)));
        return;
    }
    case 0x8043: { Cell a = pop(); push(Cell::integer(~int32_t(a.v))); return; }
    case 0x8044: {
        Cell a = pop();
        if (a.t == T_STR) fail("Invalid arg given to floor()");
        if (a.t == T_FLOAT) a = Cell::integer(int32_t(a.f()));
        push(a);
        return;
    }
    case 0x8045: { Cell a = pop(); push(Cell::integer(a.v == 0)); return; }
    case 0x8046: { Cell a = pop(); push(Cell::integer(-int32_t(a.v))); return; }
    case 0x8047: {   // wait
        Cell t = pop();
        need_int(t, "wait");
        flags_ |= F_WAIT;
        wake_ = now_ms() + t.v;
        return;
    }
    default: break;
    }
    // engine/library function or core instruction that is not implemented (yet)
    const OpInfo* info = op_info(op);
    if (!info) { char b[48]; std::snprintf(b, sizeof b, "Undefined opcode %x", op); fail(b); }
    if (builtin_ && builtin_(*this, *info)) return;
    if (host_ && host_->builtin_ && host_->builtin_(*this, *info)) return;
    fail(std::string("Opcode ") + info->name + " not handled");
}

} // namespace sfa::script

namespace sfa::script {

Script* ScriptHost::load(const std::string& name) {
    if (!resolver_) return nullptr;
    std::vector<uint8_t> bytes = resolver_(name);
    if (bytes.empty()) return nullptr;
    auto sc = std::make_unique<Script>(load_int(std::move(bytes)), this, int(scripts_.size()));
    sc->name = name;
    if (trace) sc->trace = trace;
    scripts_.push_back(std::move(sc));
    return scripts_.back().get();
}

void Script::release_once() {   // 0x429be0: once per script (+0x94) → 0x429600
    if (released_) return;
    released_ = true;
    for (auto& p : prt_) p = ProcRt{};
    pending_calls_.clear();
    suspended_sync_.clear();
    if (host_ && host_->on_release) host_->on_release(*this);
}

uint64_t ScriptHost::tick(uint64_t steps) {
    uint64_t n = 0;
    // 0x42f630 inserts new scripts at the front of the list, 0x42f6a0 walks it from the front: the youngest first. Scripts loaded during the run
    // get their turn only in the next pass.
    for (size_t i = scripts_.size(); i-- > 0;) {
        Script* s = scripts_[i].get();
        if (s->removed_) continue;
        if (!s->done()) n += s->run(steps);
        // 0x42f6a0: after the run a released script (+0x94, exit/become) is taken out of the list (0x42f8c0 → 0x429ac0) before the
        // poller 0x42f6f0 runs; its timed and conditional calls lapse. 0x429ac0 also frees the chain of children (+0xc).
        if (s->released_) {
            s->removed_ = true;
            for (Script* c = s->child; c; ) {
                c->release_once();
                c->removed_ = true;
                c->parent = nullptr;
                Script* next = c->child;
                c->child = nullptr;
                c = next;
            }
            s->child = nullptr;
        }
    }
    return n;
}

} // namespace sfa::script
