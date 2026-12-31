#pragma once
// Rule tree interpreter of the AI plans.
// A plan is a tree of nodes; every node has a status (+8 in the original): 1/2 = ended, 3 = running, 4 = fresh.
// Composite nodes keep two children (+0x2c/+0x30) and their last reported status (+0x34/+0x36).
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sfa::game {

namespace rule {
constexpr int kDone1 = 1;    // ended (success)
constexpr int kDone2 = 2;    // ended (second kind of end, e.g. RCantGetAwayFrom "escape failed")
constexpr int kRunning = 3;  // running
constexpr int kFresh = 4;    // fresh, not ticked yet (basic setup 0x4a839f, reset vtbl[4])
}  // namespace rule

struct RuleNode {
    enum class Kind { Leaf, Disabling, Concurrent, Sequential, Succeed, Fail, IfThenElse };
    Kind kind = Kind::Leaf;
    std::string name;                     // class name from the basic constructor 0x4a8460
    int status = rule::kFresh;            // +8
    int child_status[3]{rule::kFresh, rule::kFresh, rule::kFresh};   // +0x34/+0x36 (RIfThenElse: +0x38/+0x3a/+0x3c)
    std::unique_ptr<RuleNode> child[3];   // +0x2c/+0x30 (RIfThenElse additionally +0x34)
    // Leaf rule: step (pointer +0xc, called by the common tick 0x471aa0). It sees the node, so also status == kFresh
    // (that is how RWaitNSeconds 0x4cf8a0 for example checks the start through [arg+8] = 4); its return value becomes the new status.
    std::function<int(RuleNode&)> step;
};
using RulePtr = std::unique_ptr<RuleNode>;

// tick vtbl[1]: compound 0x4a9650, parallel 0x4a90e0, sequence 0x4a8da0, RSucceed 0x4a9970, RFail 0x4a99c0, RIfThenElse 0x4a98c0, leaf 0x471aa0. Returns the new status.
int rule_tick(RuleNode& n);
// reset vtbl[4]: compound 0x4a95d0, parallel 0x4a9060, sequence 0x4a8d20 (children recursively, child status and status to 4);
// leaves 0x471ad0 and RSucceed 0x48b410 only status 4. Own fields of the leaves stay.
void rule_reset(RuleNode& n);

RulePtr rule_leaf(std::string name, std::function<int(RuleNode&)> step);
RulePtr rule_succeed();                       // "RSucceed" 0x5cb328, vtbl 0x5a6b78
RulePtr rule_fail();                          // "RFail" 0x5cb624, vtbl 0x5a6c98: always reports 2
// "RIfThenElse" 0x5cb62c, vtbl 0x5a6cb8 (0x40 bytes): tick the condition; 1 → then branch, 2 → else branch, whose status applies; otherwise that of the condition.
RulePtr rule_if_then_else(RulePtr cond, RulePtr then_branch, RulePtr else_branch);
RulePtr rule_disabling(RulePtr a, RulePtr b); // "RDisabling" 0x5cb18c, vtbl 0x5a6b28
RulePtr rule_concurrent(RulePtr a, RulePtr b);// "RConcurrent" 0x5cb334, vtbl 0x5a6b58
RulePtr rule_sequential(RulePtr a, RulePtr b);// "RSequential" 0x5c9ff0, vtbl 0x5a6658
// Helper constructors of the original:
RulePtr rule_disabling3(RulePtr a, RulePtr b, RulePtr c);   // 0x4a9390: Verbund(a, Verbund(b, c))
RulePtr rule_concurrent3(RulePtr a, RulePtr b, RulePtr c);  // 0x4a8e20: Parallel(a, Parallel(b, c))
RulePtr rule_sequential3(RulePtr a, RulePtr b, RulePtr c);  // 0x4a8920: Folge(a, Folge(b, c))
RulePtr rule_sequential4(RulePtr a, RulePtr b, RulePtr c, RulePtr d);  // 0x4a8a50: Folge(Folge(a, b), Folge(c, d))

// Action list of an agent (agent+8, head +4, chaining +0x1c). tick = 0x4a8220: tick every action once; if it reports 1 or 2,
// it is unhung and deleted. If the list is empty afterwards, tick reports true (original: 0x476bd0(5, 0, 0) on the executor +0x14,
// if present).
class RuleActionList {
public:
    void add(RulePtr r) { items_.push_back(std::move(r)); }   // 0x4a8180: append at the back
    bool tick();
    void clear() { items_.clear(); }                          // 0x4a82a0
    // 0x4a81d0: look up the action; only if it is still in the list, unhang and delete it (otherwise nothing).
    bool remove(const RuleNode* r);
    bool contains(const RuleNode* r) const;
    std::size_t size() const { return items_.size(); }
private:
    std::vector<RulePtr> items_;
};

}  // namespace sfa::game
