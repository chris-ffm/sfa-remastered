// Plan tree interpreter against the sequences of the original (0x475f20, 0x476260, 0x4764c0, 0x475ce0, 0x475c00, 0x476a90, 0x476d90).
#include "game/plan_tree.hpp"
#include "test.hpp"

#include <array>
#include <cmath>

using namespace sfa::game;

namespace {
using T = PlanNode::Type;

// leaf whose rule plays back the status sequence from *out (the last value stays) and counts how often it was built.
struct LeafProbe {
    std::vector<int> out{3};
    int builds = 0;
    int ticks = 0;
};
PlanPtr probe_leaf(const char* name, LeafProbe& p) {
    auto n = plan_node(T::Leaf, name);
    n->build = [&p](PlanAgent&, PlanNode&) {
        ++p.builds;
        p.ticks = 0;
        return rule_leaf("Probe", [&p](RuleNode&) {
            int r = p.out[static_cast<std::size_t>(std::min<int>(p.ticks, static_cast<int>(p.out.size()) - 1))];
            ++p.ticks;
            return r;
        });
    };
    return n;
}
PlanPtr learned(PlanPtr n, double utility, int check = 0) {
    n->learning = std::make_unique<PlanLearning>();
    n->learning->utility = [utility] { return utility; };
    n->learning->check = [check] { return check; };
    return n;
}
}  // namespace

TEST("Plan tree weight 0x475c00: edge cases and formula") {
    CHECK(plan_child_weight(2, 1, 3, 1.0, 3) == 1.0);    // t ≥ 1
    CHECK(plan_child_weight(2, 3, 3, 0.5, 3) == 1.0);    // max = min
    CHECK(plan_child_weight(3, 1, 3, 0.0, 3) == 1.0);    // t ≤ 0, v = max
    CHECK(plan_child_weight(2, 1, 3, 0.0, 3) == 0.0);    // t ≤ 0, v < max
    // m′ = 1 − (3 − 1)/max(1, 2) = 0 → (2/3)^((1 − 0,5)/0,5) = 2/3
    CHECK(std::fabs(plan_child_weight(2, 1, 3, 0.5, 3) - 2.0 / 3.0) < 1e-12);
    // n = 2: m′ = 1 − 2/1 = −1 → ((2 + 1)/(3 + 1))^((1 − 0,25)/0,25) = 0,75³
    CHECK(std::fabs(plan_child_weight(2, 1, 3, 0.25, 2) - 0.421875) < 1e-12);
}

TEST("Plan tree sequence 0x475f20: leaf runs, RNewLeaf reports 6, next leaf starts, root repeats without limit") {
    LeafProbe a, b;
    auto root = plan_node(T::Sequence, "Root");
    root->add(probe_leaf("A", a));
    root->add(probe_leaf("B", b));
    PlanAgent ag;
    ag.set_plan(std::move(root));
    CHECK(a.builds == 1 && b.builds == 0);
    CHECK(ag.root()->running->name == "A" && ag.root()->starts == 1);
    CHECK(ag.actions.size() == 1);
    ag.tick();                         // A runs (3)
    CHECK(b.builds == 0);
    a.out[0] = 1;
    ag.tick();                         // A ends → RNewLeaf → message 6 → B starts in the same tick
    CHECK(b.builds == 1 && ag.root()->running->name == "B");
    CHECK(ag.actions.size() == 1);
    b.out[0] = 2;
    ag.tick();                         // B ends → back to the first child (root without parent node: no limit)
    CHECK(a.builds == 2 && ag.root()->running->name == "A");
    CHECK(ag.root()->repeat == 0);     // ++[+0xc] only with a parent node
    CHECK(ag.log.empty());
}

TEST("Plan tree repeat limit +8: inner sequence twice, then it ends and the outer one goes on") {
    LeafProbe a, c;
    a.out[0] = 1;
    c.out[0] = 3;
    auto root = plan_node(T::Sequence, "Root");
    auto& inner = root->add(plan_node(T::Sequence, "Do2x", 2));
    inner.add(probe_leaf("A", a));
    root->add(probe_leaf("C", c));
    PlanAgent ag;
    ag.set_plan(std::move(root));
    CHECK(a.builds == 1);
    ag.tick();                         // A done → Do2x: repeat 1 < 2 → A again
    CHECK(a.builds == 2 && c.builds == 0 && inner.repeat == 1);
    ag.tick();                         // A done → repeat 2 → Do2x ends, C starts
    CHECK(a.builds == 2 && c.builds == 1 && inner.repeat == 2);
    CHECK(ag.root()->running->name == "C");
}

TEST("Plan tree choice 0x475ce0: a forced child is taken at once, excluded ones never") {
    LeafProbe a, b, c;
    auto root = plan_node(T::Select, "Root");
    root->add(learned(probe_leaf("A", a), 5.0));
    root->add(learned(probe_leaf("B", b), 1.0, 2));   // forced
    root->add(learned(probe_leaf("C", c), 9.0));
    Ran2 rng;
    PlanAgent ag;
    ag.rng = &rng;
    ag.curiosity = 0.5;
    ag.set_plan(std::move(root));
    CHECK(b.builds == 1 && a.builds == 0 && c.builds == 0);
    CHECK(ag.root()->children[1]->forced);
    CHECK(ag.root()->children[2]->learning->value == 0.0);   // after the forced one not rated any more

    LeafProbe d, e;
    auto r2 = plan_node(T::Select, "Root");
    r2->add(learned(probe_leaf("D", d), 5.0, 1));   // excluded
    r2->add(learned(probe_leaf("E", e), 1.0));
    ag.set_plan(std::move(r2));
    CHECK(e.builds == 1 && d.builds == 0);
}

TEST("Plan tree choice 0x475ce0: random ran2(0) against the cumulative weights") {
    for (int round = 0; round < 6; ++round) {
        LeafProbe p[3];
        double u[3] = {1.0, 4.0, 2.0};
        auto root = plan_node(T::Select, "Root");
        for (int i = 0; i < 3; ++i) root->add(learned(probe_leaf("K", p[i]), u[i]));
        Ran2 rng;
        for (int k = 0; k < round; ++k) rng.next(0);
        Ran2 probe = rng;
        double r = probe.next(0);
        double w[3], s = 0;
        for (int i = 0; i < 3; ++i) s += w[i] = plan_child_weight(u[i], 1.0, 4.0, 0.3, 3);
        int expect = 2;
        double cum = 0;
        for (int i = 0; i < 3; ++i) {
            cum += w[i] / s;
            if (cum >= r) { expect = i; break; }
        }
        PlanAgent ag;
        ag.rng = &rng;
        ag.curiosity = 0.3;
        ag.set_plan(std::move(root));
        CHECK(p[expect].builds == 1);
        CHECK(p[0].builds + p[1].builds + p[2].builds == 1);
    }
}

TEST("Plan tree learning 0x476220/0x4777b0: choice sets active and side rule, the end learns once and unhooks it") {
    LeafProbe a;
    a.out[0] = 1;
    int learns = 0;
    auto root = plan_node(T::Select, "Root");
    auto& k = root->add(learned(probe_leaf("A", a), 1.0));
    k.learning->learn = [&learns] { ++learns; };
    k.learning->side_build = [] { return rule_leaf("Monitor", [](RuleNode&) { return rule::kRunning; }); };
    PlanAgent ag;
    ag.learning = true;
    Ran2 rng;
    ag.rng = &rng;
    ag.set_plan(std::move(root));
    CHECK(k.learning->active && k.learning->side != nullptr);
    CHECK(ag.actions.size() == 2);
    ag.tick();   // A ends → message 6 → A ends in the plan tree (learning step), root chooses anew → A again
    CHECK(learns == 1);
    CHECK(a.builds == 2 && k.learning->active);
    CHECK(ag.actions.size() == 2);   // old side rule unhooked, new one hooked in
}

TEST("Plan tree messages 0x476d90: 8 restarts, 7 changes the plan and aborts, 5 without effect") {
    LeafProbe a, b, n;
    auto root = plan_node(T::Sequence, "Root");
    root->add(probe_leaf("A", a));
    root->add(probe_leaf("B", b));
    PlanAgent ag;
    ag.set_plan(std::move(root));
    a.out[0] = 1;
    ag.tick();
    CHECK(ag.root()->running->name == "B");
    ag.post(8);
    ag.tick();   // B rests (3); 8: end the branch, root anew from the first child
    CHECK(a.builds == 2 && ag.root()->running->name == "A");
    CHECK(ag.actions.size() == 1);   // B unhooked
    auto other = plan_node(T::Sequence, "Neu");
    other->add(probe_leaf("N", n));
    ag.post(5);
    ag.post(7, std::move(other));
    ag.post(8);   // expires after the abort
    int a_before = a.builds;
    ag.tick();
    CHECK(ag.root()->name == "Neu" && n.builds == 1 && a.builds == a_before);
    CHECK(ag.actions.size() == 1);
    ag.post(9);
    CHECK(ag.log.size() == 1 && ag.log[0] == "Message to planner not recognized!");
}

TEST("Plan tree action list 0x4a81d0: removal only if the action is still in the list") {
    RuleActionList list;
    auto r = rule_succeed();
    RuleNode* raw = r.get();
    list.add(std::move(r));
    CHECK(list.remove(raw));
    CHECK(!list.remove(raw));
    CHECK(!list.remove(nullptr));
    CHECK(list.size() == 0);
}

TEST("Rule tree RFail 0x4a99c0 and RIfThenElse 0x4a98c0: branch choice by the condition status") {
    CHECK(rule_tick(*rule_fail()) == rule::kDone2);
    auto run = [](int cond) {
        int then_ticks = 0, else_ticks = 0;
        auto n = rule_if_then_else(rule_leaf("C", [cond](RuleNode&) { return cond; }),
                                   rule_leaf("T", [&then_ticks](RuleNode&) { ++then_ticks; return rule::kRunning; }),
                                   rule_leaf("E", [&else_ticks](RuleNode&) { ++else_ticks; return rule::kDone1; }));
        const int st = rule_tick(*n);
        return std::array<int, 3>{st, then_ticks, else_ticks};
    };
    CHECK((run(rule::kDone1) == std::array<int, 3>{rule::kRunning, 1, 0}));   // 0x4a9917: then branch in the same tick
    CHECK((run(rule::kDone2) == std::array<int, 3>{rule::kDone1, 0, 1}));     // 0x4a993e: else branch
    CHECK((run(rule::kRunning) == std::array<int, 3>{rule::kRunning, 0, 0})); // 0x4a9910: status of the condition
    // reset 0x4a9820: all three children and noted status to 4
    auto n = rule_if_then_else(rule_succeed(), rule_succeed(), rule_fail());
    rule_tick(*n);
    rule_reset(*n);
    CHECK(n->status == rule::kFresh && n->child_status[0] == rule::kFresh && n->child_status[1] == rule::kFresh &&
          n->child_status[2] == rule::kFresh && n->child[1]->status == rule::kFresh);
}
