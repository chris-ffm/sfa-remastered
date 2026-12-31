#include "game/ai_conditions.hpp"

#include <cstdio>
#include <sstream>
#include <strings.h>

namespace sfa::game {

namespace {
bool ieq(const std::string& a, const char* b) { return strcasecmp(a.c_str(), b) == 0; }

bool compare(double h, AiCondition::Op op, double t) {   // h = value, t = threshold (0x4c56d0…0x4c5724)
    switch (op) {
        case AiCondition::Op::Ge: return h >= t;
        case AiCondition::Op::Le: return h <= t;
        case AiCondition::Op::Gt: return h > t;
        case AiCondition::Op::Lt: return h < t;
        case AiCondition::Op::Eq: return h == t;
    }
    return false;
}

bool eval_node(const AiCondition& c, int i, const AiValue& value) {
    if (i < 0) return false;
    const auto& n = c.nodes[size_t(i)];
    if (n.leaf) {
        const auto v = value(n);
        return v && compare(*v, n.op, n.value);
    }
    const bool l = eval_node(c, n.left, value);   // 0x4c5b70: left first, short-circuit
    if (n.is_or) return l || eval_node(c, n.right, value);
    return l && eval_node(c, n.right, value);
}
}

AiCondition parse_ai_condition(const std::vector<std::string>& lines, const AiNameKind& kind, std::vector<std::string>* errors) {
    AiCondition c;
    std::vector<int> stack;
    bool open = false;
    auto err = [&](const std::string& m) { if (errors) errors->push_back(m); };
    for (const auto& line : lines) {
        char a[64] = {}, b[64] = {};
        float f = 0;
        if (std::sscanf(line.c_str(), "%63s %63s %f", a, b, &f) == 3) {   // "%s %s %f" (0x5cc7e4)
            if (!open) err("condition without begin");
            std::string name = a;
            for (auto& ch : name) if (ch == '_') ch = ' ';
            const auto k = kind(name);
            if (!k) { err("Resource/system " + name + " not found"); continue; }
            AiCondition::Node n;
            n.system = *k;
            n.name = name;
            const std::string op = b;
            if (op == "<=") n.op = AiCondition::Op::Le;
            else if (op == ">=") n.op = AiCondition::Op::Ge;
            else if (op == ">") n.op = AiCondition::Op::Gt;
            else if (op == "<") n.op = AiCondition::Op::Lt;
            else if (op == "=" || op == "==") n.op = AiCondition::Op::Eq;
            else { err("Operation " + op + " not recognized"); continue; }
            n.value = double(f);
            if (stack.size() < 32) { c.nodes.push_back(n); stack.push_back(int(c.nodes.size()) - 1); }   // stack of 0x20 entries (0x4c5c60)
            continue;
        }
        std::istringstream in(line);
        std::string w;
        if (!(in >> w)) continue;
        if (ieq(w, "begin")) {
            if (open) err("begin twice");
            open = true;
            stack.clear();
            c.root = -1;
        } else if (ieq(w, "end")) {
            if (!open) err("end without begin");
            if (stack.size() == 1) c.root = stack.back();
            else err(stack.empty() ? "Instruction stack empty at end" : "Instruction stack has > 1 entries at end");
            stack.clear();
            open = false;
        } else if (ieq(w, "and") || ieq(w, "or")) {
            if (stack.size() < 2) { err("instruction stack too small for " + w); continue; }
            AiCondition::Node n;
            n.leaf = false;
            n.is_or = ieq(w, "or");
            n.right = stack.back(); stack.pop_back();
            n.left = stack.back(); stack.pop_back();
            c.nodes.push_back(n);
            stack.push_back(int(c.nodes.size()) - 1);
        }
    }
    return c;
}

bool eval_ai_condition(const AiCondition& c, const AiValue& value) { return eval_node(c, c.root, value); }

} // namespace sfa::game
