// Rule tree interpreter against the ticks of the original (0x4a9650, 0x4a90e0, 0x4a8da0, 0x4a9970, 0x471aa0, 0x4a8220).
#include "game/rule_tree.hpp"
#include "test.hpp"

#include <vector>

using namespace sfa::game;

namespace {
// leaf that plays a fixed status sequence and counts how often it was ticked and which status it found.
struct Script {
    explicit Script(std::vector<int> o) : out(std::move(o)) {}
    std::vector<int> out;
    int calls = 0;
    std::vector<int> seen;
};
RulePtr scripted(Script& s) {
    return rule_leaf("Test", [&s](RuleNode& n) {
        s.seen.push_back(n.status);
        int r = s.out[static_cast<std::size_t>(s.calls < static_cast<int>(s.out.size()) ? s.calls : static_cast<int>(s.out.size()) - 1)];
        ++s.calls;
        return r;
    });
}
}  // namespace

TEST("Rule tree compound 0x4a9650: if the first child ends, its status counts, the second rests") {
    Script a{{3, 2}}, b{{3}};
    auto r = rule_disabling(scripted(a), scripted(b));
    CHECK(rule_tick(*r) == 3);   // a runs → b is ticked, whose 3 counts
    CHECK(a.calls == 1 && b.calls == 1);
    CHECK(rule_tick(*r) == 2);   // a ends with 2 → result 2, b not ticked
    CHECK(b.calls == 1);
}

TEST("Rule tree compound 0x4a9650: if the second child ends, the compound ends; ended children rest") {
    Script a{{3}}, b{{1}};
    auto r = rule_disabling(scripted(a), scripted(b));
    CHECK(rule_tick(*r) == 1);
    CHECK(r->child_status[0] == 3 && r->child_status[1] == 1);
    // further tick (the caller would have removed the node): a keeps running, b is not ticked anew, the result stays 1.
    CHECK(rule_tick(*r) == 1);
    CHECK(a.calls == 2 && b.calls == 1);
}

TEST("Rule tree parallel 0x4a90e0: both children, end only when both are done, always with 1") {
    Script a{{2}}, b{{3, 3, 2}};
    auto r = rule_concurrent(scripted(a), scripted(b));
    CHECK(rule_tick(*r) == 3);
    CHECK(rule_tick(*r) == 3);
    CHECK(a.calls == 1 && b.calls == 2);   // a has been done since tick 1 and is not ticked any more
    CHECK(rule_tick(*r) == 1);             // both ended with 2 → 1 all the same
}

TEST("Rule tree sequence 0x4a8da0: second child in the same tick, whether the first ends with 1 or 2") {
    Script a{{3, 2}}, b{{3, 1}};
    auto r = rule_sequential(scripted(a), scripted(b));
    CHECK(rule_tick(*r) == 3);
    CHECK(b.calls == 0);
    CHECK(rule_tick(*r) == 3);   // a ends with 2, b starts at once and reports 3
    CHECK(b.calls == 1);
    CHECK(rule_tick(*r) == 1);
    CHECK(a.calls == 2);
}

TEST("Rule tree RSucceed 0x4a9970 and leaf 0x471aa0: the step sees the fresh status") {
    auto s = rule_succeed();
    CHECK(s->status == 4);
    CHECK(rule_tick(*s) == 1);
    Script a{{3, 3}};
    auto l = scripted(a);
    rule_tick(*l);
    rule_tick(*l);
    CHECK(a.seen.size() == 2 && a.seen[0] == 4 && a.seen[1] == 3);
}

TEST("Rule tree reset: only for a fresh node, recursively into the leaves") {
    Script a{{1}}, b{{3}};
    auto r = rule_sequential(scripted(a), scripted(b));
    rule_tick(*r);
    CHECK(r->status == 3 && r->child[0]->status == 1);
    rule_tick(*r);   // not fresh → no reset, a stays ended
    CHECK(a.calls == 1);
    rule_reset(*r);
    CHECK(r->status == 4 && r->child_status[0] == 4 && r->child_status[1] == 4);
    CHECK(r->child[0]->status == 4 && r->child[1]->status == 4);
    rule_tick(*r);   // fresh → a starts running again and sees status 4
    CHECK(a.calls == 2 && a.seen.back() == 4);
}

TEST("rule tree helper constructors 0x4a9390/0x4a8e20/0x4a8920/0x4a8a50: construction") {
    auto v = rule_disabling3(rule_succeed(), rule_succeed(), rule_succeed());
    CHECK(v->name == "RDisabling" && v->child[1]->name == "RDisabling" && v->child[0]->kind == RuleNode::Kind::Succeed);
    auto p = rule_concurrent3(rule_succeed(), rule_succeed(), rule_succeed());
    CHECK(p->name == "RConcurrent" && p->child[1]->name == "RConcurrent");
    auto f3 = rule_sequential3(rule_succeed(), rule_succeed(), rule_succeed());
    CHECK(f3->child[0]->kind == RuleNode::Kind::Succeed && f3->child[1]->name == "RSequential");
    auto f4 = rule_sequential4(rule_succeed(), rule_succeed(), rule_succeed(), rule_succeed());
    CHECK(f4->child[0]->name == "RSequential" && f4->child[1]->name == "RSequential");
    CHECK(rule_tick(*f4) == 1);   // four RSucceed in a row run through in one tick
}

TEST("Rule tree action list 0x4a8220: ended actions drop out, an empty list reports true") {
    Script a{{3, 1}}, b{{2}};
    RuleActionList list;
    list.add(scripted(a));
    list.add(scripted(b));
    CHECK(!list.tick());
    CHECK(list.size() == 1);
    CHECK(list.tick());
    CHECK(list.size() == 0);
}
