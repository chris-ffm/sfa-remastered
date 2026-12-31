#pragma once
// Plan tree interpreter of the enemy AI.
// A plan is a tree of nodes (0x4756c0): selection (type 0), sequence (type 1), leaf (type 2). On being entered a node starts
// a rule tree (rule_tree.hpp) through its setup function and hangs it into the action list of the agent.
#include "game/combat.hpp"
#include "game/rule_tree.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sfa::game {

class PlanAgent;

// LearningInfo at the node (+0x20, vtbl 0x5a66b8, constructor 0x476fb0).
struct PlanLearning {
    std::function<int()> check;           // +0x3c (call 0x4767f0): 1 = excluded, 2 = forced, otherwise 0
    std::function<double()> utility;      // 0x4772e0 (through 0x4761d0); ai_plan_utility in ai_learning.hpp
    std::function<RulePtr()> side_build;  // +0x40: side rule on selection (0x477740)
    std::function<void()> learn;          // 0x477370: learning step at the end (0x476220)
    double value = 0;                     // +0x68: utility computed last (0 if excluded)
    RuleNode* side = nullptr;             // +0x44
    bool active = false;                  // +0x78 bit 1: set on selection (0x4777b0), cleared before the learning step (0x477260)
};

struct PlanNode {
    enum class Type { Select = 0, Sequence = 1, Leaf = 2 };
    Type type = Type::Leaf;               // +4
    std::string name;                     // +0x14
    int repeat_limit = 1;                 // +8 (Do1x/Do2x/Do3x)
    int repeat = 0;                       // +0xc
    int starts = 0;                       // +0x10
    std::function<RulePtr(PlanAgent&, PlanNode&)> build;   // +0x18 (ECX = agent +0x34, EDX = node)
    RuleNode* action = nullptr;           // +0x1c: started rule (belongs to the action list)
    std::unique_ptr<PlanLearning> learning;   // +0x20
    PlanNode* next = nullptr;             // +0x24: next sibling
    std::vector<std::shared_ptr<PlanNode>> children;   // +0x28 first child (chain through +0x24); a child can belong to several parents (+0x38 counter)
    PlanNode* parent = nullptr;           // +0x2c: set on entry
    PlanNode* running = nullptr;          // +0x30: running child
    bool excluded = false;                // +0x44 Bit 1
    bool forced = false;                  // +0x44 Bit 2

    PlanNode& add(std::shared_ptr<PlanNode> c);   // append at the back, carry the sibling chain along (0x4756c0: child+0x24 = next)
};
using PlanPtr = std::unique_ptr<PlanNode>;
PlanPtr plan_node(PlanNode::Type t, std::string name, int repeat_limit = 1);

// weight of a child (0x475c00): t ≥ 1 or max = min → 1; t ≤ 0 → 1 only for v = max, otherwise 0;
// otherwise ((v − m′)/(max − m′))^((1 − t)/t) with m′ = min − (max − min)/max(1, n − 1).
double plan_child_weight(double v, double min, double max, double t, int n);

struct PlanMessage {
    int kind = 0;    // 5 list empty (discarded), 6 tick the root, 7 plan change, 8 restart
    PlanPtr plan;    // only for 7 (entry +8)
};

class PlanAgent {
public:
    RuleActionList actions;               // Agent+8
    double curiosity = 0;                 // agent+0x1c (double), t of the child choice
    bool learning = false;                // LearningInfo+0xc → +0x40 bit 2: learning step at the end of the node
    Ran2* rng = nullptr;                  // ran2 0x47abe0 (common state of the game)
    std::vector<std::string> log;         // log lines EPG… (0x54d790)
    uint32_t flags = 0;                   // agent+0x12c: activity 0x1f8, cloak wish 0x40000/0x80000 (agent_flag); the ship keeps the stay flags
                                          // 0x800/0x1000 (stay_cloak)
    // agent+0xc8: pointer to the chosen attack point (0x48a4c0 → 0x4aa520 → 0x4aa4e0, point i of the list target+0x410), constructor 0
    // (0x4ac5de). Port: ship and point index; −1 = none (the original would then read from address 0, 0x48e650).
    int attack_site_ship = -1, attack_site = -1;
    int avoid_object = -1;                // controller+0x9c (name +0xa0): AvoidShip/ClearAvoidShip 0x4aa640; only reader 0x4dbcc0 (warp approach)
    double avoid_dist = 10000.0;          // controller+0xc0: radius for it, constructor 0x4ac5e4; AvoidShipDist 0x4ab866 never arrives from scripts
    int object = -1;                      // agent+0x78 (0x4aa690, name in +0x7c): object of the object plans, excluded from evasion 0x4c0870
    int object_body = -1;                 // the same field if the object is a celestial body (body index in the system; object commands, hiding leaf 0x4e530f)
    void set_object(int ship) { object = ship; object_body = -1; }   // 0x4aa690 with a ship (0 → both −1)
    // body as object: in the original it replaces the ship in +0x78. `object` stays here because the port also keeps the plan object
    // (+0x48) of HideBehindPlanet there; evasion reads +0x78 only in the body branch (0x4c0fc9), never a ship there.
    void set_object_body(int body) { object_body = body; }
    Vec3 pattern_offset{0, 0, 0};         // controller+0xe0: offset of the formation (0x481040 → 0x470b20), plan FollowPattern reads it (0x49e020)
    std::string preferred;                // agent+0xcc: preferred subtarget (0x4aa5b0), constructor empty (0x4ac774)

    PlanNode* root() const { return plan_.get(); }
    void post(int kind, PlanPtr p = nullptr);   // 0x476bd0
    void set_plan(PlanPtr p);                   // 0x476af0 / 0x476d30
    void tick();                                // 0x476a90

    // building blocks, also for tests:
    void plan_tick(PlanNode& n, bool& start, bool& placed);   // 0x475f20
    void start_node(PlanNode& n);                             // 0x476260
    void end_node(PlanNode& n);                               // 0x4764c0
    void end_branch(PlanNode& n);                             // 0x4764e0
    PlanNode* choose_child(PlanNode& n);                      // 0x475ce0
private:
    PlanPtr plan_;
    std::vector<PlanMessage> messages_;
    void logf(const char* fmt, const PlanNode& n);
};

}  // namespace sfa::game
