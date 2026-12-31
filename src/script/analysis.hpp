#pragma once
// Static script analysis for the debug window (port addition, not in the original): reads the code of an .INT file symbolically
// (stack as expressions) without running it. Yields per procedure a readable listing with if/else blocks, the edges of the
// call graph (calls, timed/conditional calls, registered handlers) and the mission objective commands with their condition.
// Globals are called gN, parameters/locals lN (frame index), external variables $Name.
#include "script/int_file.hpp"

#include <string>
#include <vector>

namespace sfa::script {

struct ProcRef {
    std::string from, to;    // procedure names
    std::string stmt;        // triggering statement, e.g. "shipdeathhandler($MINE1, onMine)" or "after 5 s: doFirstEvent"
    std::vector<std::string> conds;   // open conditions at this place, outermost first
};

struct ObjectiveUse {
    std::string proc;        // procedure containing the command (or the call of the wrapper)
    std::string op;          // shipaddobjective, setobjectivestate, setobjectivevisible, shipdeleteobjective(s)
    std::vector<std::string> args;   // arguments in writing order (ship, ID, ...)
    std::vector<std::string> conds;
    std::string via;         // wrapper procedure the command runs through (empty = direct)
};

struct ProcCode {
    std::string name;
    uint32_t start = 0, nargs = 0;
    std::vector<std::string> lines;   // indented listing
};

struct ScriptAnalysis {
    std::vector<ProcCode> procs;
    std::vector<ProcRef> refs;
    std::vector<ObjectiveUse> objectives;   // ID resolved as a literal where the wrapper receives it as a parameter
};

ScriptAnalysis analyse_script(const IntFile& f);

} // namespace sfa::script
