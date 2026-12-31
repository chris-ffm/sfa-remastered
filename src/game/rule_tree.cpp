#include "game/rule_tree.hpp"

namespace sfa::game {

namespace {
bool open(int s) { return s == rule::kRunning || s == rule::kFresh; }
bool done(int s) { return s == rule::kDone1 || s == rule::kDone2; }

RulePtr make(RuleNode::Kind k, const char* name, RulePtr a, RulePtr b) {
    auto n = std::make_unique<RuleNode>();
    n->kind = k;
    n->name = name;
    n->child[0] = std::move(a);
    n->child[1] = std::move(b);
    return n;
}

// Common beginning of the three ticks: if the node is fresh (+8 = 4), reset both children (0x4a9652–0x4a9668 etc.).
void fresh_reset_children(RuleNode& n) {
    if (n.status != rule::kFresh) return;
    rule_reset(*n.child[0]);
    rule_reset(*n.child[1]);
}

// Tick child i if its remembered status is 3 or 4 (otherwise the remembered final status stays).
void tick_child(RuleNode& n, int i) {
    if (open(n.child_status[i])) n.child_status[i] = rule_tick(*n.child[i]);
}
}  // namespace

int rule_tick(RuleNode& n) {
    switch (n.kind) {
    case RuleNode::Kind::Leaf:   // 0x471aa0
        n.status = n.step(n);
        break;
    case RuleNode::Kind::Succeed:   // 0x4a9970
        n.status = rule::kDone1;
        break;
    case RuleNode::Kind::Fail:   // 0x4a99c0
        n.status = rule::kDone2;
        break;
    case RuleNode::Kind::IfThenElse:   // 0x4a98c0
        if (n.status == rule::kFresh)   // 0x4a98c2–0x4a98e0: reset all three children (remembered statuses stay)
            for (auto& c : n.child) rule_reset(*c);
        tick_child(n, 0);
        if (n.child_status[0] == rule::kDone1) {          // 0x4a9917: then branch
            tick_child(n, 1);
            n.status = n.child_status[1];
        } else if (n.child_status[0] == rule::kDone2) {   // 0x4a993e: else branch
            tick_child(n, 2);
            n.status = n.child_status[2];
        } else {
            n.status = n.child_status[0];                 // 0x4a9910
        }
        break;
    case RuleNode::Kind::Disabling:   // 0x4a9650
        // First child; if it ends, its status applies (0x4a96d1). Otherwise the second child, whose status applies, also 3 (0x4a96c3/0x4a96ca).
        fresh_reset_children(n);
        tick_child(n, 0);
        if (done(n.child_status[0])) {
            n.status = n.child_status[0];
            break;
        }
        tick_child(n, 1);
        n.status = n.child_status[1];
        break;
    case RuleNode::Kind::Concurrent:   // 0x4a90e0
        // Both children; if one is still running → 3 (0x4a9160), otherwise 1, even if a child ended with 2 (0x4a9153).
        fresh_reset_children(n);
        tick_child(n, 0);
        tick_child(n, 1);
        n.status = open(n.child_status[0]) || open(n.child_status[1]) ? rule::kRunning : rule::kDone1;
        break;
    case RuleNode::Kind::Sequential:   // 0x4a8da0
        // First child while it reports 3/4 → 3 (0x4a8e0e). Then in the same tick the second one, whose status applies (0x4a8e07),
        // no matter whether the first ended with 1 or 2.
        fresh_reset_children(n);
        tick_child(n, 0);
        if (open(n.child_status[0])) {
            n.status = rule::kRunning;
            break;
        }
        tick_child(n, 1);
        n.status = n.child_status[1];
        break;
    }
    return n.status;
}

void rule_reset(RuleNode& n) {
    if (n.child[0]) {   // compound 0x4a95d0, parallel 0x4a9060, sequence 0x4a8d20, RIfThenElse 0x4a9820 (three children)
        for (int i = 0; i < 3; ++i) {
            if (!n.child[i]) continue;
            rule_reset(*n.child[i]);
            n.child_status[i] = rule::kFresh;
        }
    }
    n.status = rule::kFresh;   // leaves 0x471ad0, RSucceed 0x48b410, RFail 0x498ed0
}

RulePtr rule_leaf(std::string name, std::function<int(RuleNode&)> step) {
    auto n = std::make_unique<RuleNode>();
    n->name = std::move(name);
    n->step = std::move(step);
    return n;
}

RulePtr rule_succeed() { return make(RuleNode::Kind::Succeed, "RSucceed", nullptr, nullptr); }
RulePtr rule_fail() { return make(RuleNode::Kind::Fail, "RFail", nullptr, nullptr); }
RulePtr rule_if_then_else(RulePtr cond, RulePtr then_branch, RulePtr else_branch) {
    RulePtr n = make(RuleNode::Kind::IfThenElse, "RIfThenElse", std::move(cond), std::move(then_branch));
    n->child[2] = std::move(else_branch);
    return n;
}
RulePtr rule_disabling(RulePtr a, RulePtr b) { return make(RuleNode::Kind::Disabling, "RDisabling", std::move(a), std::move(b)); }
RulePtr rule_concurrent(RulePtr a, RulePtr b) { return make(RuleNode::Kind::Concurrent, "RConcurrent", std::move(a), std::move(b)); }
RulePtr rule_sequential(RulePtr a, RulePtr b) { return make(RuleNode::Kind::Sequential, "RSequential", std::move(a), std::move(b)); }

RulePtr rule_disabling3(RulePtr a, RulePtr b, RulePtr c) {
    return rule_disabling(std::move(a), rule_disabling(std::move(b), std::move(c)));
}
RulePtr rule_concurrent3(RulePtr a, RulePtr b, RulePtr c) {
    return rule_concurrent(std::move(a), rule_concurrent(std::move(b), std::move(c)));
}
RulePtr rule_sequential3(RulePtr a, RulePtr b, RulePtr c) {
    return rule_sequential(std::move(a), rule_sequential(std::move(b), std::move(c)));
}
RulePtr rule_sequential4(RulePtr a, RulePtr b, RulePtr c, RulePtr d) {
    return rule_sequential(rule_sequential(std::move(a), std::move(b)), rule_sequential(std::move(c), std::move(d)));
}

bool RuleActionList::tick() {
    for (std::size_t i = 0; i < items_.size();) {
        if (done(rule_tick(*items_[i])))
            items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));   // 0x4a824a–0x4a8273: unhang, vtbl[0](1)
        else
            ++i;
    }
    return items_.empty();   // 0x4a827a–0x4a828e
}

bool RuleActionList::remove(const RuleNode* r) {
    if (!r) return false;
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (items_[i].get() == r) {
            items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    return false;
}

bool RuleActionList::contains(const RuleNode* r) const {
    if (!r) return false;
    for (const auto& x : items_) if (x.get() == r) return true;
    return false;
}

}  // namespace sfa::game
