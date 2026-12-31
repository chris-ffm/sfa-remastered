// Script commands: execution of the opcodes for the script VM
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"

namespace sfa::engine {

// check aid (SFA_CHECK=1): stack depth after the command must be before − arguments + returns
bool Engine::op(Script& s, const OpInfo& o) {
    const size_t before = s.stack_size();
    const bool r = op_impl(s, o);
    static const bool check = std::getenv("SFA_CHECK") != nullptr;
    if (check && !s.done() && s.stack_size() + size_t(o.args) != before + size_t(o.rets))
        std::fprintf(stderr, "STACK %s: %s expects -%d+%d, was %zu -> %zu\n", s.name.c_str(), o.name, o.args, o.rets, before, s.stack_size());
    return r;
}

bool Engine::op_impl(Script& s, const OpInfo& o) {
    const std::string n = o.name;
    if (ops_game(s, o, n)) return true;
    if (ops_screen(s, o, n)) return true;
    if (ops_audio(s, o, n)) return true;
    if (ops_dialog(s, o, n)) return true;
    if (ops_util(s, o, n)) return true;
    if (ops_ships(s, o, n)) return true;
    if (ops_space(s, o, n)) return true;
    // not implemented: log the arguments, returns 0
    std::vector<std::string> args;
    for (int i = 0; i < o.args; ++i) args.push_back(s.to_string(s.pop()));
    std::string line = s.name + ":" + s.current_proc() + " " + n + "(";
    for (size_t i = args.size(); i-- > 0;) { line += args[i]; if (i) line += ", "; }
    log_line(line + ")");
    for (int i = 0; i < o.rets; ++i) s.push(Cell::integer(0));
    return true;
}

} // namespace sfa::engine
