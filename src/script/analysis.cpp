#include "script/analysis.hpp"
#include "script/vm.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

namespace sfa::script {

namespace {

// expression on the symbolic stack
struct Expr {
    std::string text;
    bool lit_int = false, lit_str = false, side = false;   // side: call with an effect (output as a statement on drop)
    int32_t iv = 0;
    uint32_t raw = 0;
};

std::string hex(uint32_t v) { char b[16]; std::snprintf(b, sizeof b, "%06x", v); return b; }

// Engine commands with procedure numbers as argument: distance from the argument pushed last (0 = last), as the implementations
// in src/engine/script_ops/ take them off the stack
const std::map<std::string, std::vector<int>>& proc_args() {
    static const std::map<std::string, std::vector<int>> m = {
        {"addkey", {0}}, {"shipdeathhandler", {0}}, {"shipdamagehandler", {0}}, {"shipdisablehandler", {0}},
        {"shipdeletehandler", {0}}, {"shipalerthandler", {0}}, {"shipsetscan", {0}}, {"setusehandler", {0}},
        {"setactivatehandler", {0}}, {"prewarp", {0}}, {"setwarpsuccess", {0}}, {"setwarpcomplete", {0}},
        {"setdefaultentercall", {0}}, {"setdefaultexitcall", {0}}, {"regsolarsystem", {0}}, {"regsolarsystem2", {0}},
        {"setdiamediacallback", {0}}, {"setexitmissioncallback", {0}}, {"addnamedhandler", {0}}, {"cancel", {0}},
        {"addregionproc", {0, 1, 2, 3}}, {"mmsayoption", {1}}, {"mmsayoptscored", {2}},
        {"mainmenu", {1, 2, 3, 4, 5}}, {"mainmenubutton", {2, 3, 4, 5, 6}},
    };
    return m;
}

const std::map<std::string, std::string>& binops() {
    static const std::map<std::string, std::string> m = {
        {"eq", "=="}, {"ne", "!="}, {"le", "<="}, {"ge", ">="}, {"lt", "<"}, {"gt", ">"}, {"add", "+"}, {"sub", "-"},
        {"mul", "*"}, {"div", "/"}, {"mod", "%"}, {"land", "&&"}, {"lor", "||"}, {"and", "&"}, {"or", "|"}, {"xor", "^"},
    };
    return m;
}

bool is_objective_op(const std::string& n) {
    return n == "shipaddobjective" || n == "setobjectivestate" || n == "setobjectivevisible" || n == "shipdeleteobjective" || n == "shipdeleteobjectives";
}

struct CallSite { std::string from, to; std::vector<std::string> args; std::vector<std::string> conds; };

class Reader {
public:
    explicit Reader(const IntFile& f) : f_(f) {}
    ScriptAnalysis out;
    std::vector<CallSite> calls;

    std::string proc_name(int32_t i) const {
        return i >= 0 && size_t(i) < f_.procs.size() ? f_.procs[size_t(i)].name : "proc#" + std::to_string(i);
    }
    bool code_proc(const Expr& e) const { return e.lit_int && e.iv > 0 && size_t(e.iv) < f_.procs.size() && f_.procs[size_t(e.iv)].start; }

    // expression of a call_if condition from addr on (atomic_begin … atomic_end; pause)
    std::string condition_at(uint32_t addr) {
        Reader sub(f_);
        sub.cur_ = cur_;
        sub.cond_only_ = true;
        sub.read(addr, std::min<uint32_t>(uint32_t(f_.data.size()), addr + 0x200));
        return sub.st_.empty() ? "?" : sub.st_.back().text;
    }

    void read(uint32_t a, uint32_t b) {
        for (uint32_t ip = a; ip + 2 <= b && ip + 2 <= f_.data.size();) {
            while (!ends_.empty() && ip >= ends_.back()) { ends_.pop_back(); conds_.pop_back(); }
            const uint16_t w = f_.u16(ip);
            const uint16_t op = uint16_t(0x8000 | (w & 0x3ff));
            const uint32_t at = ip;
            ip += 2;
            if (op == 0x8001) {
                Expr e;
                e.raw = f_.u32(ip);
                ip += 4;
                if (w & 0x1000) { e.lit_str = true; e.text = "'" + f_.static_string(e.raw) + "'"; }
                else if (w & 0x2000) { float x; __builtin_memcpy(&x, &e.raw, 4); char buf[32]; std::snprintf(buf, sizeof buf, "%g", double(x)); e.text = buf; }
                else { e.lit_int = true; e.iv = int32_t(e.raw); e.text = std::to_string(e.iv); }
                st_.push_back(e);
                continue;
            }
            const OpInfo* info = op_info(op);
            const std::string n = info ? info->name : "op_" + hex(op);
            if (cond_only_ && (n == "atomic_end" || n == "pause" || n == "halt")) return;
            if (!step(at, ip, n, info)) return;
        }
    }

    void set_proc(const std::string& p) { cur_ = p; }
    void reset() { st_.clear(); aux_.clear(); ends_.clear(); conds_.clear(); lines_.clear(); }
    std::vector<std::string> take_lines() { return std::move(lines_); }

private:
    const IntFile& f_;
    std::string cur_;
    bool cond_only_ = false;
    std::vector<Expr> st_, aux_;
    std::vector<uint32_t> ends_;          // end of the open if blocks
    std::vector<std::string> conds_;
    std::vector<std::string> lines_;

    Expr pop() { if (st_.empty()) return Expr{"?"}; Expr e = st_.back(); st_.pop_back(); return e; }
    Expr pop_aux() { if (aux_.empty()) return Expr{"?"}; Expr e = aux_.back(); aux_.pop_back(); return e; }
    void push(std::string t, bool side = false) { Expr e; e.text = std::move(t); e.side = side; st_.push_back(std::move(e)); }
    void emit(const std::string& s) { if (!cond_only_) lines_.push_back(std::string(2 * ends_.size(), ' ') + s); }
    std::string ext_name(const Expr& e) const { return e.lit_str ? "$" + f_.symbol(e.raw) : "$[" + e.text + "]"; }
    static std::string join(const std::vector<Expr>& a) {
        std::string s;
        for (size_t i = 0; i < a.size(); ++i) s += (i ? ", " : "") + a[i].text;
        return s;
    }
    void ref(const std::string& to, const std::string& stmt) { if (!cond_only_) out.refs.push_back({cur_, to, stmt, conds_}); }

    bool step(uint32_t at, uint32_t next, const std::string& n, const OpInfo* info) {
        if (n == "nop" || n == "atomic_begin" || n == "atomic_end" || n == "set_gbase") return true;
        if (n == "pop_base") { pop_aux(); return true; }
        if (n == "check_args") { pop(); pop(); return true; }
        if (n == "enter") { pop(); aux_.push_back(Expr{"bp"}); return true; }
        if (n == "unwind") { st_.clear(); return true; }
        if (n == "to_aux") { aux_.push_back(pop()); return true; }
        if (n == "from_aux") { st_.push_back(pop_aux()); return true; }
        if (n == "swap_aux") { if (aux_.size() >= 2) std::swap(aux_[aux_.size() - 1], aux_[aux_.size() - 2]); return true; }
        if (n == "drop_aux") { pop_aux(); return true; }
        if (n == "drop") { Expr e = pop(); if (e.side) emit(e.text); return true; }
        if (n == "dup") { Expr e = pop(); st_.push_back(e); st_.push_back(e); return true; }
        if (n == "swap") { if (st_.size() >= 2) std::swap(st_[st_.size() - 1], st_[st_.size() - 2]); return true; }
        if (n == "fetch_global") { push("g" + pop().text); return true; }
        if (n == "store_global") { Expr i = pop(), v = pop(); emit("g" + i.text + " = " + v.text); return true; }
        if (n == "fetch_local") { push("l" + pop().text); return true; }
        if (n == "store_local") { Expr i = pop(), v = pop(); emit("l" + i.text + " = " + v.text); return true; }
        if (n == "ext_fetch") { push(ext_name(pop())); return true; }
        if (n == "ext_store") { Expr nm = pop(), v = pop(); emit(ext_name(nm) + " = " + v.text); return true; }
        if (n == "ext_declare") { emit("extern " + ext_name(pop())); return true; }
        if (auto it = binops().find(n); it != binops().end()) { Expr b = pop(), a = pop(); push("(" + a.text + " " + it->second + " " + b.text + ")"); return true; }
        if (n == "lnot") { push("!" + pop().text); return true; }
        if (n == "neg") { push("-" + pop().text); return true; }
        if (n == "not") { push("~" + pop().text); return true; }
        if (n == "jmp_if_else") {
            Expr c = pop(), t = pop();
            if (t.lit_int && uint32_t(t.iv) > at && (ends_.empty() || uint32_t(t.iv) <= ends_.back())) {
                emit("if " + c.text + ":");
                ends_.push_back(uint32_t(t.iv));
                conds_.push_back(c.text);
            } else emit("if not " + c.text + ": continue at " + hex(uint32_t(t.iv)));
            return true;
        }
        if (n == "jmp") {
            Expr t = pop();
            if (!t.lit_int) { emit("jump to " + t.text); return true; }
            const uint32_t to = uint32_t(t.iv);
            if (!ends_.empty() && next == ends_.back() && to > next) {   // last instruction of the if part: else part up to to
                const std::string c = conds_.back();
                ends_.pop_back(); conds_.pop_back();
                emit("else:");
                ends_.push_back(to);
                conds_.push_back("!" + c);
            } else if (to <= at) emit("back to " + hex(to) + " (loop)");
            else emit("continue at " + hex(to));
            return true;
        }
        if (n == "call") {
            Expr p = pop(), na = pop();
            pop_aux();   // return address (push; to_aux before the arguments), the callee takes it along with ret
            std::vector<Expr> a(na.lit_int && na.iv >= 0 && na.iv < 64 ? size_t(na.iv) : 0);
            for (size_t i = a.size(); i-- > 0;) a[i] = pop();
            const std::string to = p.lit_int ? proc_name(p.iv) : "[" + p.text + "]";
            push(to + "(" + join(a) + ")", true);
            if (!cond_only_ && p.lit_int) {
                ref(to, st_.back().text);
                CallSite cs{cur_, to, {}, conds_};
                for (const auto& e : a) cs.args.push_back(e.text);
                calls.push_back(std::move(cs));
            }
            return true;
        }
        if (n == "call_delayed") {
            Expr p = pop(), t = pop();
            const std::string to = p.lit_int ? proc_name(p.iv) : "[" + p.text + "]";
            const std::string s = "after " + t.text + " s: " + to;
            emit(s);
            if (p.lit_int) ref(to, s);
            return true;
        }
        if (n == "call_if") {
            Expr p = pop(), a = pop();
            const std::string to = p.lit_int ? proc_name(p.iv) : "[" + p.text + "]";
            const std::string c = a.lit_int && !cond_only_ ? condition_at(uint32_t(a.iv)) : a.text;
            const std::string s = "as soon as " + c + ": " + to;
            emit(s);
            if (p.lit_int) ref(to, s);
            return true;
        }
        if (n == "lookup_proc") {   // procedure by name: pass it on as a number so that handlers can resolve it
            Expr s = pop();
            Expr e; e.text = s.text;
            if (s.lit_str) {
                const std::string nm = f_.static_string(s.raw);
                for (size_t i = 1; i < f_.procs.size(); ++i)
                    if (std::equal(nm.begin(), nm.end(), f_.procs[i].name.begin(), f_.procs[i].name.end(), [](char x, char y) { return std::tolower((unsigned char)x) == std::tolower((unsigned char)y); })) {
                        e.lit_int = true; e.iv = int32_t(i); e.text = f_.procs[i].name; break;
                    }
            }
            st_.push_back(e);
            return true;
        }
        if (n.rfind("ret", 0) == 0) {
            if (!st_.empty() && !(ends_.empty() && st_.back().text == "0")) emit("return " + st_.back().text);   // leave out the final "return 0"
            st_.clear();
            return true;
        }
        if (n == "exit" || n == "halt") { emit(n); return true; }
        if (!info) { emit(n + " ?"); st_.clear(); return true; }
        // engine/library function: argument count and result from the opcode table
        std::vector<Expr> a(size_t(std::max(0, info->args)));
        for (size_t i = a.size(); i-- > 0;) a[i] = pop();
        std::vector<std::string> targets;
        if (auto it = proc_args().find(n); it != proc_args().end())
            for (int o : it->second)
                if (size_t(o) < a.size() && code_proc(a[a.size() - 1 - size_t(o)])) {
                    Expr& e = a[a.size() - 1 - size_t(o)];
                    e.text = proc_name(e.iv);
                    targets.push_back(e.text);
                }
        const std::string text = n + "(" + join(a) + ")";
        for (const auto& t : targets) ref(t, text);
        if (is_objective_op(n) && !cond_only_) {
            ObjectiveUse u{cur_, n, {}, conds_, {}};
            for (const auto& e : a) u.args.push_back(e.text);
            out.objectives.push_back(std::move(u));
        }
        if (info->rets > 0) push(text, true);
        else emit(text);
        return true;
    }
};

} // namespace

ScriptAnalysis analyse_script(const IntFile& f) {
    Reader r(f);
    std::vector<std::pair<uint32_t, size_t>> starts;
    for (size_t i = 0; i < f.procs.size(); ++i) if (f.procs[i].start && !(f.procs[i].flags & 4)) starts.push_back({f.procs[i].start, i});
    std::sort(starts.begin(), starts.end());
    for (size_t k = 0; k < starts.size(); ++k) {
        const ProcEntry& p = f.procs[starts[k].second];
        const uint32_t end = k + 1 < starts.size() ? starts[k + 1].first : uint32_t(f.data.size());
        r.reset();
        r.set_proc(p.name);
        r.read(p.start, end);
        r.out.procs.push_back({p.name, p.start, p.nargs, r.take_lines()});
    }
    // wrapper procedures: target command with parameters (lN, N < argument count) → insert the arguments per call site
    std::map<std::string, uint32_t> nargs;
    for (const auto& p : f.procs) nargs[p.name] = p.nargs;
    std::vector<ObjectiveUse> res;
    for (const auto& u : r.out.objectives) {
        bool param = false;
        for (const auto& a : u.args) if (a.size() > 1 && a[0] == 'l' && std::isdigit((unsigned char)a[1]) && uint32_t(std::stoi(a.substr(1))) < nargs[u.proc]) param = true;
        if (!param) { res.push_back(u); continue; }
        for (const auto& c : r.calls) {
            if (c.to != u.proc) continue;
            ObjectiveUse v{c.from, u.op, {}, c.conds, u.proc};
            for (const auto& a : u.args) {
                const bool is_p = a.size() > 1 && a[0] == 'l' && std::all_of(a.begin() + 1, a.end(), [](char ch) { return std::isdigit((unsigned char)ch); });
                const size_t k = is_p ? size_t(std::stoi(a.substr(1))) : size_t(-1);
                v.args.push_back(k < c.args.size() ? c.args[k] : a);
            }
            res.push_back(std::move(v));
        }
    }
    r.out.objectives = std::move(res);
    return std::move(r.out);
}

} // namespace sfa::script
