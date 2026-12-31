#pragma once
// AI conditions FleeWhen/AttackWhen of the .SHP files (parser 0x4c6040, evaluation through the node vtables 0x5a7328/0x5a7338/0x5a7348).
// Postfix notation per line: "begin", "<name> <op> <number>", "and", "or", "end". Name: resource first (0x512630),
// otherwise system (0x5125e0); '_' stands for a space (0x482730). Op: "<=", ">=", ">", "<", "=="/"=".
// Value: resource = health (+0x3c), system = 1 − damage/hit points (+0x20/+0x24, hit points ≤ 0 → 0).
// The FleeWhen condition is checked in 0x4894a0 (node Evade, result 1 = excluded), AttackWhen in 0x489fd0
// (node Target, 2 = forced), both in the attack tree.
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sfa::game {

struct AiCondition {
    enum class Op { Ge = 0, Le = 1, Gt = 2, Lt = 3, Eq = 4 };   // codes as in the original (">=" = 0, "<=" = 1, …)
    struct Node {
        bool leaf = true;
        bool system = false;          // leaf: false = resource (0x5a7328), true = system (0x5a7338)
        std::string name;             // leaf: name with spaces instead of '_'
        Op op = Op::Ge;
        double value = 0;             // "%f" → float, stored as double
        bool is_or = false;           // combination: and = 0, or = 1 (0x4c5f50)
        int left = -1, right = -1;    // combination: left = second from the top, right = top stack entry
    };
    std::vector<Node> nodes;
    int root = -1;                    // −1: no condition (evaluation always false)
};

// Name resolution like 0x512630/0x5125e0: yields whether the name is a resource (false) or a system (true).
using AiNameKind = std::function<std::optional<bool>(const std::string& name)>;
// Error messages of the original (resource not found, unknown op, wrong stack) go to errors.
AiCondition parse_ai_condition(const std::vector<std::string>& lines, const AiNameKind& kind, std::vector<std::string>* errors = nullptr);

// Values at run time: health of a resource or a system (0..1); nullopt = not present (leaf false).
using AiValue = std::function<std::optional<double>(const AiCondition::Node& leaf)>;
bool eval_ai_condition(const AiCondition& c, const AiValue& value);

} // namespace sfa::game
