#include "game/plan_tree.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sfa::game {

PlanNode& PlanNode::add(std::shared_ptr<PlanNode> c) {
    if (!children.empty()) children.back()->next = c.get();
    children.push_back(std::move(c));
    return *children.back();
}

PlanPtr plan_node(PlanNode::Type t, std::string name, int repeat_limit) {
    auto n = std::make_unique<PlanNode>();
    n->type = t;
    n->name = std::move(name);
    n->repeat_limit = repeat_limit;
    return n;
}

double plan_child_weight(double v, double min, double max, double t, int n) {
    if (t >= 1.0 || max == min) return 1.0;                         // 0x475c00–0x475c21 → 1,0 [0x5a6610]
    if (!(t > 0.0)) return v == max ? 1.0 : 0.0;                    // 0x475c27–0x475c58: 0,0 [0x5a6608]
    double m = min - (max - min) / std::max(1.0, static_cast<double>(n - 1));   // 0x475c5b–0x475c81
    return std::pow((v - m) / (max - m), (1.0 - t) / t);           // 0x475c85–0x475cc0 (ln, ·, 2^x)
}

void PlanAgent::logf(const char* fmt, const PlanNode& n) {
    char buf[160];
    std::snprintf(buf, sizeof buf, fmt, n.name.c_str());
    log.emplace_back(buf);
}

void PlanAgent::post(int kind, PlanPtr p) {
    if (kind < 0 || kind > 8) {   // 0x476bd0
        log.emplace_back("Message to planner not recognized!");
        return;
    }
    messages_.push_back({kind, std::move(p)});
}

// 0x476260: call the setup function; for leaves build sequence(rule, RNewLeaf); hang it into the action list (0x4a8180).
void PlanAgent::start_node(PlanNode& n) {
    if (!n.build) return;
    RulePtr r = n.build(*this, n);
    if (!r) return;
    if (n.type == PlanNode::Type::Leaf) {
        // RNewLeaf 0x476e20 (name 0x5ca160), step 0x476e00: planner message 6 (0, 0), result 1.
        auto leaf = rule_leaf("RNewLeaf", [this](RuleNode&) { post(6); return rule::kDone1; });
        r = rule_sequential(std::move(r), std::move(leaf));   // "RSequential" 0x5c9ff0, child status 4
    }
    n.action = r.get();
    actions.add(std::move(r));
}

// 0x4764c0: vtbl[2] 0x476220 (learning step), 0x476550 (unhang the rule), 0x476570 → 0x477790 (unhang the side rule), +0x30 = 0.
void PlanAgent::end_node(PlanNode& n) {
    if (n.learning && learning && n.learning->active) {
        n.learning->active = false;                 // vtbl[2] 0x477260
        if (n.learning->learn) n.learning->learn(); // 0x477370
    }
    actions.remove(n.action);                       // 0x4a81d0: only if still in the list
    n.action = nullptr;
    if (n.learning) {
        actions.remove(n.learning->side);
        n.learning->side = nullptr;
    }
    n.running = nullptr;
}

void PlanAgent::end_branch(PlanNode& n) {   // 0x4764e0
    if (n.running) {
        end_branch(*n.running);
        n.running = nullptr;
    }
    end_node(n);
}

namespace {
// 0x4761d0: utility through the LearningInfo; without it log 0x5c9f74 and 0.0.
double node_utility(PlanAgent& a, const PlanNode& c) {
    if (!c.learning) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "Trying to compute utility of plan %s without LearningInfo!", c.name.c_str());
        a.log.emplace_back(buf);
        return 0.0;
    }
    return c.learning->utility ? c.learning->utility() : 0.0;
}
double stored_value(const PlanNode& c) { return c.learning ? c.learning->value : 0.0; }   // 0x475de1–0x475dfc
void prune_actions(const RuleActionList& actions, PlanNode& n) {
    if (n.action && !actions.contains(n.action)) n.action = nullptr;
    if (n.learning && n.learning->side && !actions.contains(n.learning->side)) n.learning->side = nullptr;
    for (const auto& c : n.children) if (c) prune_actions(actions, *c);
}
}  // namespace

PlanNode* PlanAgent::choose_child(PlanNode& n) {
    PlanNode* sel = nullptr;
    int count = 0;
    double mn = 0, mx = 0;   // original: stack values, set only at the first child (if it is excluded, they stay undefined)
    for (auto& cp : n.children) {
        PlanNode& c = *cp;
        // 0x4767f0: clear the flags, check +0x3c of the LearningInfo
        c.excluded = c.forced = false;
        int r = (c.learning && c.learning->check) ? c.learning->check() : 0;
        if (r == 1) c.excluded = true;
        if (r == 2) c.forced = true;
        if (c.forced) { sel = &c; break; }   // 0x475d06
        double v = 0;
        if (!c.excluded) { ++count; v = node_utility(*this, c); }
        if (c.learning) c.learning->value = v;   // 0x475d28–0x475d36
        if (c.excluded) continue;
        if (&c == n.children.front().get()) {
            mn = mx = v;
        } else {
            if (v < mn) mn = v;   // 0x475d5d
            if (v > mx) mx = v;   // 0x475d7c
        }
    }
    if (!sel) {
        double sum = 0;
        for (auto& cp : n.children)
            if (!cp->excluded) sum += plan_child_weight(stored_value(*cp), mn, mx, curiosity, count);
        double r = rng ? rng->next(0) : 0.0;   // 0x475e4a: ran2(0)
        double cum = 0;
        for (auto& cp : n.children) {
            if (cp->excluded) continue;
            cum += plan_child_weight(stored_value(*cp), mn, mx, curiosity, count) / sum;
            // 0x475ebb: continue only if cum < r (with NaN also "smaller") and there is a sibling
            if (cum >= r || !cp->next) { sel = cp.get(); break; }
        }
        if (!sel)   // 0x475ee6: first child that is not excluded
            for (auto& cp : n.children)
                if (!cp->excluded) { sel = cp.get(); break; }
    }
    // 0x476250 → LearningInfo vtbl[1] 0x4777b0: side rule (0x477740), flag active.
    if (sel && sel->learning) {
        PlanLearning& l = *sel->learning;
        if (l.side_build) {
            if (l.side) logf("ERROR - Monitor already exists for node %s!", *sel);
            RulePtr s = l.side_build();
            l.side = s.get();
            if (s) actions.add(std::move(s));
        }
        l.active = true;
    }
    return sel;
}

void PlanAgent::plan_tick(PlanNode& n, bool& start, bool& placed) {
    if (placed) return;
    if (!n.parent && !n.running) start = true;
    if (start) ++n.starts;
    switch (n.type) {
    case PlanNode::Type::Select:
        if (start) {
            n.repeat = 0;
            n.running = choose_child(n);
            if (!n.running) {   // the original carries on and accesses address 0
                logf("Error EPG004a: null current node found at plan node %s.", n);
                return;
            }
            start_node(n);
            n.running->parent = &n;
            plan_tick(*n.running, start, placed);
            if (!placed) logf("Error EPG005: no new leaf node found below plan node %s.", n);
            break;
        }
        n.running->parent = &n;
        plan_tick(*n.running, start, placed);
        if (!start) {
            logf("Error EPG006: no current leaf node found below plan node %s.", n);
            break;
        }
        if (placed) break;
        if (n.parent) ++n.repeat;
        if (n.repeat_limit > n.repeat || !n.parent) {
            n.running = choose_child(n);   // without start_node for this node
            if (!n.running) {
                logf("Error EPG006a: null current node found at plan node %s.", n);
                return;
            }
            n.running->parent = &n;
            plan_tick(*n.running, start, placed);
            if (!placed) logf("Error EPG006b: no leaf node found off plan node %s.", n);
        }
        break;
    case PlanNode::Type::Sequence:
        if (start) {
            n.repeat = 0;
            n.running = n.children.empty() ? nullptr : n.children.front().get();
            if (!n.running) {
                logf("Error EPG001: No child off sequence node %s.", n);
                return;
            }
            start_node(n);
            n.running->parent = &n;
            plan_tick(*n.running, start, placed);
            if (!placed) logf("Error EPG002: no new leaf node found below plan node %s.", n);
            break;
        }
        n.running->parent = &n;
        plan_tick(*n.running, start, placed);
        if (!start) {
            logf("Error EPG003: no current leaf node found below plan node %s.", n);
            break;
        }
        if (placed) break;
        n.running = n.running->next;
        if (n.running) {
            n.running->parent = &n;
            plan_tick(*n.running, start, placed);
            if (!placed) logf("Error EPG004: no leaf node found off plan node %s.", n);
            break;
        }
        n.running = n.children.front().get();   // 0x47614f
        if (n.parent) ++n.repeat;
        if (n.repeat_limit > n.repeat || !n.parent) {
            n.running->parent = &n;
            plan_tick(*n.running, start, placed);
            if (!placed) logf("Error EPG004b: no leaf node found off plan node %s.", n);
        }
        break;
    case PlanNode::Type::Leaf:
        if (start) {
            start_node(n);
            placed = true;
        } else {
            start = true;
        }
        break;
    }
    if (start && !placed) end_node(n);   // 0x4761ad
}

// 0x476af0: empty the list (0x4a82a0), then 0x476d30: delete the old plan (0x476cf0), set the new one, agent into all nodes (0x475bd0),
// +0x30 = 0, tick the root (0x476d60).
void PlanAgent::set_plan(PlanPtr p) {
    actions.clear();
    plan_ = std::move(p);
    if (!plan_) return;
    plan_->running = nullptr;
    bool start = false, placed = false;
    plan_tick(*plan_, start, placed);
}

// 0x476a90: tick the action list (0x4a8220; empty → message 5), then messages (0x476d90).
void PlanAgent::tick() {
    if (actions.tick()) post(5);
    if (plan_) prune_actions(actions, *plan_);
    // The loop reads the counter +0x10 anew every pass (0x476de7): messages sent during the loop run along.
    for (std::size_t i = 0; i < messages_.size(); ++i) {
        int kind = messages_[i].kind;
        if (kind == 6) {   // 0x476d60
            if (plan_) {
                bool start = false, placed = false;
                plan_tick(*plan_, start, placed);
            }
        } else if (kind == 7) {   // 0x476af0, then abort the loop
            PlanPtr p = std::move(messages_[i].plan);
            set_plan(std::move(p));
            break;
        } else if (kind == 8) {   // 0x476500
            if (plan_) {
                if (plan_->running) {
                    end_branch(*plan_->running);
                    plan_->running = nullptr;
                }
                end_node(*plan_);
                bool start = true, placed = false;
                plan_tick(*plan_, start, placed);
            }
        }   // 5 and others: no effect
    }
    messages_.clear();   // 0x476dec: counter +0x10 = 0, remaining messages lapse
}

}  // namespace sfa::game
