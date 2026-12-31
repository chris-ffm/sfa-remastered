// Attack plan PRoot (0x4a5380) against the structure read from the disassembly and the checks 0x4a1e40, 0x489880, 0x49fd10.
#include "game/ai_attack_plan.hpp"
#include "game/ai_agent.hpp"
#include "test.hpp"

#include <map>
#include <set>

using namespace sfa::game;

namespace {
std::vector<std::string> child_names(const PlanNode& n) {
    std::vector<std::string> v;
    for (const auto& c : n.children) v.push_back(c->name);
    return v;
}
const PlanNode& child(const PlanNode& n, const std::string& name) {
    for (const auto& c : n.children)
        if (c->name == name) return *c;
    static PlanNode none;
    return none;
}
}  // namespace

TEST("Attack plan 0x4a5380: children of PRoot in argument order, types") {
    PlanPtr r = build_attack_root({});
    CHECK(r->name == "PRoot" && r->type == PlanNode::Type::Select && !r->learning);
    CHECK((child_names(*r) == std::vector<std::string>{"LoiterAroundShip", "Fake", "TractorFightTarget", "FaceAndShootPlan",
                                                        "Target", "Evade", "WaitToSeeEnemy"}));
    CHECK((child_names(child(*r, "Target")) ==
           std::vector<std::string>{"TargetPhotons", "TargetPhasers", "TargetWarp", "TargetImpulse", "TargetSensors",
                                    "TargetEngineering", "TargetTractor", "TargetHull", "TargetCloak"}));
    CHECK((child_names(child(*r, "Evade")) == std::vector<std::string>{"SpiralAway", "EvasiveRun", "HideBehindPlanetPlan"}));
    CHECK((child_names(child(*r, "TractorFightTarget")) ==
           std::vector<std::string>{"TargetPhotons", "TargetPhasers", "TargetTractor", "TargetHull"}));
}

TEST("Attack plan: plan ids go to the utility, Do1x/Do2x/Do3x with limit 1/2/3") {
    std::vector<int> ids;
    AttackPlanHooks h;
    h.utility = [&ids](int id) { ids.push_back(id); return 0.0; };
    PlanPtr r = build_attack_root(h);
    auto id_of = [&ids](const PlanNode& n) { ids.clear(); n.learning->utility(); return ids.at(0); };
    CHECK(id_of(child(*r, "LoiterAroundShip")) == 21 && id_of(child(*r, "WaitToSeeEnemy")) == 20);
    CHECK(id_of(child(*r, "Fake")) == 5 && id_of(child(*r, "Target")) == 50 && id_of(child(*r, "Evade")) == 30);
    CHECK(id_of(child(*r, "TractorFightTarget")) == 25 && id_of(child(*r, "FaceAndShootPlan")) == 22);
    const PlanNode& t = child(*r, "Target");
    CHECK(id_of(child(t, "TargetHull")) == 51 && id_of(child(t, "TargetPhotons")) == 57 && id_of(child(t, "TargetCloak")) == 59);
    const PlanNode& fake = child(*r, "Fake");
    for (int k = 0; k < 3; ++k) {
        CHECK(fake.children[size_t(k)]->repeat_limit == k + 1);
        CHECK(id_of(*fake.children[size_t(k)]) == 6 + k);
    }
    const PlanNode& sos = *child(t, "TargetHull").children[0];
    CHECK(sos.name == "SlugOrStrafe" && !sos.learning);
    CHECK(id_of(child(sos, "RepeatStrafe")) == 70 && id_of(child(sos, "RepeatSlug")) == 60);
    CHECK(id_of(*child(sos, "RepeatSlug").children[2]) == 63);
    const PlanNode& tft = child(*r, "TractorFightTarget");
    CHECK(id_of(child(tft, "TargetPhasers")) == 26 && id_of(child(tft, "TargetHull")) == 29);
}

TEST("Attack plan: shared sub trees are one node (reference counter +0x38)") {
    PlanPtr r = build_attack_root({});
    const PlanNode& t = child(*r, "Target");
    for (const auto& c : t.children) CHECK(c->children[0].get() == t.children[0]->children[0].get());
    const PlanNode& tft = child(*r, "TractorFightTarget");
    CHECK(tft.children[0]->children[0]->name == "TractorFight");
    CHECK(tft.children[3]->children[0].get() == tft.children[0]->children[0].get());
    const PlanNode& fake = child(*r, "Fake");
    CHECK(fake.children[0]->children[0].get() == fake.children[2]->children[0].get());
    CHECK((child_names(*fake.children[0]->children[0]) == std::vector<std::string>{"DiveNow2500", "DiveNow2000"}));
}

TEST("Attack plan: checks land on the nodes, VMCTarget with its name") {
    AttackPlanHooks h;
    std::string asked;
    h.vmc_target = [&asked](const std::string& n) { asked = n; return 2; };
    h.evade = [] { return 1; };
    PlanPtr r = build_attack_root(h);
    CHECK(child(child(*r, "Target"), "TargetSensors").learning->check() == 2 && asked == "TargetSensors");
    CHECK(child(*r, "Evade").learning->check() == 1);
    CHECK(!child(*r, "Fake").learning->check);   // 0x4893b0: always free
}

TEST("Attack plan: start forces the leaf, gaps report themselves, root builds RDisabling") {
    AttackPlanHooks h;
    int root_starts = 0;
    h.root_start = [&root_starts] { ++root_starts; };
    h.monitor_target = [] { return rule_leaf("MonitorTarget", [](RuleNode&) { return rule::kRunning; }); };
    h.monitor_cloaking = [] { return rule_leaf("MonitorCloaking", [](RuleNode&) { return rule::kRunning; }); };
    h.loiter = [] { return 2; };
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    ag.set_plan(build_attack_root(h));
    CHECK(root_starts == 1 && ag.actions.size() == 1);
    CHECK(ag.root()->running->name == "LoiterAroundShip");
    CHECK(!ag.log.empty() && ag.log.back() == "not implemented: setup LoiterAroundShip 0x4899d0");
}

TEST("Checks 0x4a1e40, 0x489880, 0x49fd10") {
    int calls = 0;
    auto lost = [&calls](int v) { return [&calls, v] { ++calls; return v; }; };
    CHECK(wait_to_see_enemy_check(true, lost(40), [] { return false; }) == 2);
    CHECK(wait_to_see_enemy_check(true, lost(39), [] { return true; }) == 1);
    calls = 0;
    CHECK(wait_to_see_enemy_check(false, lost(99), [] { return false; }) == 0 && calls == 0);

    std::vector<std::string> log;
    CHECK(loiter_check(false, lost(99), true, [] { return true; }, "X", log) == 0);
    CHECK(loiter_check(true, lost(-1), false, [] { return false; }, "X", log) == 2);
    CHECK(loiter_check(true, lost(50), false, [] { return false; }, "X", log) == 2);
    CHECK(loiter_check(true, lost(49), false, [] { return true; }, "X", log) == 0 && log.empty());
    CHECK(loiter_check(true, lost(0), true, [] { return true; }, "Kontrollschiff", log) == 2);
    CHECK(log.size() == 1 && log[0] == "Mandating loitering since Kontrollschiff disabled");

    CHECK(tractor_fight_target_check(1, true, [] { return true; }) == 1);
    CHECK(tractor_fight_target_check(2, true, [] { return true; }) == 2);
    CHECK(tractor_fight_target_check(2, true, [] { return false; }) == 1);
    CHECK(tractor_fight_target_check(2, false, [] { return true; }) == 1);
}

TEST("Attack plan 0x4a47a0: weapon chains PStrafeAp/PSlugAp with ids, order and shared children") {
    std::vector<int> ids;
    std::vector<std::pair<int, int>> sites;
    AttackPlanHooks h;
    h.utility = [&ids](int id) { ids.push_back(id); return 0.0; };
    h.attack_site_utility = [&sites](int id, int s) { sites.emplace_back(id, s); return 0.0; };
    PlanPtr r = build_attack_root(h);
    auto id_of = [&ids](const PlanNode& n) { ids.clear(); n.learning->utility(); return ids.at(0); };
    const PlanNode& sos = *child(child(*r, "Target"), "TargetHull").children[0];

    const PlanNode& ps = *child(sos, "RepeatStrafe").children[0]->children[0];
    CHECK(ps.name == "PStrafeAp" && ps.type == PlanNode::Type::Select && !ps.learning && ps.children.size() == 14);
    CHECK(ps.children[0]->name == "A0" && ps.children[13]->name == "A13");
    CHECK(child(sos, "RepeatStrafe").children[2]->children[0].get() == &ps);
    ps.children[13]->learning->utility();
    CHECK(sites.size() == 1 && sites[0] == std::make_pair(113, 13));
    CHECK(ps.children[13]->type == PlanNode::Type::Sequence && !ps.children[13]->learning->check);
    CHECK(ps.children[0]->children[0].get() == ps.children[13]->children[0].get());

    const PlanNode& pa = *ps.children[0]->children[0];
    CHECK(pa.name == "PhaserDa" && !pa.learning);
    CHECK((child_names(pa) == std::vector<std::string>{"D1000", "D1500", "D2000", "D2500", "D3000"}));
    CHECK(id_of(*pa.children[0]) == 140 && id_of(*pa.children[4]) == 144);
    const PlanNode& pd = *pa.children[2]->children[0];
    CHECK(pd.name == "PhotonDa" && (child_names(pd) == std::vector<std::string>{"D1000", "D1500", "D2000"}));
    CHECK(id_of(*pd.children[0]) == 150 && id_of(*pd.children[2]) == 152);
    const PlanNode& st = *pd.children[1]->children[0];
    CHECK((child_names(st) == std::vector<std::string>{"DiveToSide", "DiveAndVeer1500", "DiveAndVeer2000", "DiveAndVeer2500",
                                                       "DiveAttackSiteAndVeer"}));
    CHECK(id_of(*st.children[0]) == 190 && id_of(*st.children[4]) == 194 && !st.learning);

    const PlanNode& pl = *child(sos, "RepeatSlug").children[0]->children[0];
    CHECK(pl.name == "PSlugAp" && pl.children.size() == 14);
    sites.clear();
    pl.children[0]->learning->utility();
    CHECK(sites.at(0) == std::make_pair(80, 0));
    const PlanNode& pb = *pl.children[0]->children[0];
    CHECK(pb.name == "PhaserDb" && id_of(*pb.children[0]) == 120);
    const PlanNode& pdb = *pb.children[0]->children[0];
    CHECK(pdb.name == "PhotonDb" && id_of(*pdb.children[0]) == 130);
    const PlanNode& sl = *pdb.children[0]->children[0];
    CHECK((child_names(sl) == std::vector<std::string>{"StickToTargetShipPlan", "StickToAttackSiteAndVeer"}));
    CHECK(id_of(*sl.children[0]) == 170 && id_of(*sl.children[1]) == 171);
}

TEST("attack plan: constructions 0x48a1c0 ff. (agent+0xf8), 0x48a220 ff. (+0x100), 0x48a4c0 (+0xc8)") {
    double photon = -1, phaser = -1;
    int site = -1;
    AttackPlanHooks h;
    h.set_photon_distance = [&photon](double d) { photon = d; };
    h.set_phaser_distance = [&phaser](double d) { phaser = d; };
    h.select_attack_site = [&site](int i) { site = i; };
    PlanPtr r = build_attack_root(h);
    const PlanNode& sos = *child(child(*r, "Target"), "TargetHull").children[0];
    PlanNode& ps = *child(sos, "RepeatStrafe").children[0]->children[0];
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(!ps.children[7]->build(ag, *ps.children[7]) && site == 7);
    PlanNode& pa = *ps.children[0]->children[0];
    CHECK(!pa.children[3]->build(ag, *pa.children[3]) && phaser == 2500.0);
    PlanNode& pd = *pa.children[0]->children[0];
    Ran2 probe = rng;
    const double x = probe.next(0);
    CHECK(!pd.children[2]->build(ag, *pd.children[2]) && photon == x * 500.0 + 1750.0);
    CHECK(photon >= 1750.0 && photon <= 2250.0);
}

namespace {
// rule factories that record their arguments; leaf rules keep running (3).
struct ManeuverProbe {
    std::vector<std::string> made;
    double dive_r = 0, dive_u = 0, veer_d = 0, veer_theta = 0, veer_v = 0, veer_dist = 0;
    std::vector<SteerOut> outs;
    std::vector<double> waits, ranges;
    Vec3 flyby_p{0, 0, 0};
    double fly_far = 0, fly_near = 0;
    Vec3 fly_p{0, 0, 0};
    int esc_a = 0, esc_b = 0;
    double esc_c = 0, side_r = 0, stick_r = 0, stick_v = 0;
    int stick_a = 0, stick_b = 0;
    double site_r = 0, site_near = 0, buzz_d = 0, node_radii = 1000;
    Vec3 site_p{0, 0, 0};
    Vec3 spiral_w{0, 0, 0};
    double spiral_a = 0, spiral_b = 0, spiral_r = 0;
    std::vector<double> behind;
    double stop_a = 0;
    ManeuverRules rules() {
        ManeuverRules m;
        m.ship_name = "Kobayashi";
        m.radius_sum = [] { return 300.0; };
        m.arc_speed = [](double d) { return d * 0.01; };
        auto mk = [this](const char* n) { made.emplace_back(n); return rule_leaf(n, [](RuleNode&) { return rule::kRunning; }); };
        m.evasive_dive = [this, mk](double r, double u, SteerOut o) { dive_r = r; dive_u = u; outs.push_back(o); return mk("REvasiveDive"); };
        m.evasive_veer = [this, mk](double d, double th, double v, double dist, SteerOut o) {
            veer_d = d; veer_theta = th; veer_v = v; veer_dist = dist; outs.push_back(o);
            return mk("REvasiveVeer");
        };
        m.cant_get_away = [mk] { return mk("RCantGetAwayFrom"); };
        m.update_coords = [this, mk](SteerOut o) { outs.push_back(o); return mk("RUpdateShipCoords"); };
        m.shoot = [mk] { return mk("RShootAtEnemies"); };
        m.cloak = [mk] { return mk("RCloakShip"); };
        m.uncloak = [mk] { return mk("RUncloakShip"); };
        m.wait_seconds = [this, mk](double sec) { waits.push_back(sec); return mk("RWaitNSeconds"); };
        m.within_range = [this, mk](double r) { ranges.push_back(r); return mk("RWithinRange"); };
        m.attack_site = [] { return Vec3{1, 2, 3}; };
        m.prepare_flyby = [this, mk](const Vec3& pt, SteerOut o) { flyby_p = pt; outs.push_back(o); return mk("RPrepareFlybyApproachC"); };
        m.time_to_decloak = [mk] { return mk("TimeToDecloak"); };
        m.target_radius = [] { return 100.0; };
        m.attack_site_local = [] { return Vec3{4, 5, 6}; };
        m.fly_to_attack_site = [this, mk](double far, double near, const Vec3& pt, SteerOut o) {
            fly_far = far; fly_near = near; fly_p = pt; outs.push_back(o);
            return mk("RFlyToAttackSite");
        };
        m.evasive_escape = [this, mk](int a, int b, double c, SteerOut o) {
            esc_a = a; esc_b = b; esc_c = c; outs.push_back(o);
            return mk("REvasiveEscape");
        };
        m.dive_to_side = [this, mk](double r, SteerOut o) { side_r = r; outs.push_back(o); return mk("RDiveToSide"); };
        m.top_speed = [] { return 250.0; };
        m.max_acceleration = [] { return 30.0; };
        m.fly_to_point_behind = [this, mk](double d, double r, double v1, double v2, SteerOut o) {
            behind = {d, r, v1, v2};
            outs.push_back(o);
            return mk("RFlyToPointBehind");
        };
        m.slow_to_stop = [this, mk](double a, SteerOut o) { stop_a = a; outs.push_back(o); return mk("RSlowToStop"); };
        m.tractor_ship = [this, mk](double r) { ranges.push_back(r); return mk("RTractorShip"); };
        m.cloak_when_not_facing = [mk] { return mk("RCloakShipWhenNotFacing"); };
        m.node_radius_sum = [this] { return node_radii; };
        m.buzz_around_ship = [this, mk](double d, SteerOut o) { buzz_d = d; outs.push_back(o); return mk("RBuzzAroundShip"); };
        m.set_loitering_flag = [mk] { return mk("SetLoiteringFlagProcess"); };
        m.target_name = "Gorkon";
        m.tractor_fight1 = [this, mk](SteerOut o) { outs.push_back(o); return mk("RTractorFight1"); };
        m.make_enemy = [mk] { return mk("MakeEnemyProcess"); };
        m.red_alert = [mk] { return mk("GoToRedAlertProcess"); };
        m.stick_to_attack_site = [this, mk](double r, double nr, const Vec3& pp, SteerOut o) {
            site_r = r; site_near = nr; site_p = pp; outs.push_back(o);
            return mk("RStickToAttackSite");
        };
        m.stick_to_target = [this, mk](double r, double v, int a, int b, SteerOut o) {
            stick_r = r; stick_v = v; stick_a = a; stick_b = b; outs.push_back(o);
            return mk("RStickToTargetShip");
        };
        m.own_pos = [] { return Vec3{100, 0, 0}; };
        m.target_pos = [] { return Vec3{0, 0, 0}; };
        m.fly_spiral_from = [this, mk](const Vec3& w, double a, double b, double r, SteerOut o) {
            spiral_w = w; spiral_a = a; spiral_b = b; spiral_r = r; outs.push_back(o);
            return mk("RFlySpiralFrom");
        };
        m.engage_target = [this] { made.emplace_back("engage"); };
        m.cruise = [this, mk](SteerOut o) { outs.push_back(o); return mk("RCruise"); };
        m.hide_behind_object = [this, mk](SteerOut o, std::shared_ptr<int>) { outs.push_back(o); return mk("RHideFromShipBehindObject"); };
        m.find_closest_planet = [this, mk](double r, std::shared_ptr<int>) { ranges.push_back(r); return mk("RFindClosestNearbyPlanet"); };
        m.tracked_target_pos = [this] { made.emplace_back("track"); return Vec3{7, 8, 9}; };
        m.buzz_around_point = [this, mk](const Vec3& pp, double d, SteerOut o) {
            site_p = pp; buzz_d = d; outs.push_back(o);
            return mk("RBuzzAroundPoint");
        };
        m.can_see = [mk] { return mk("RCanSee"); };
        m.stop_and_face = [this, mk](double d, SteerOut o) { buzz_d = d; outs.push_back(o); return mk("RStopAndFace"); };
        m.set_facing_and_shooting_flag = [mk] { return mk("SetFacingAndShootingFlagProcess"); };
        m.spin_at = [mk] { return mk("RSpinAt"); };
        m.set_attacking_flag = [mk] { return mk("SetAttackingFlagProcess"); };
        m.set_fleeing_flag = [mk] { return mk("SetFleeingFlagProcess"); };
        m.set_fighting_tractoring_flag = [mk] { return mk("SetFightingTractoringFlagProcess"); };
        return m;
    }
};
}  // namespace

TEST("DiveNow 0x48c3d0: values d, v, distance, θ and tree shape") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = dive_now_rules(p.rules(), 2500.0, rng, log);
    CHECK(root != nullptr);
    const double d = r * 500.0 + 1250.0;
    CHECK(p.veer_d == d && p.veer_v == d * 0.01 && p.dive_u == d * 0.01);
    CHECK(p.dive_r == 2800.0 && p.veer_dist == 2800.0);
    CHECK(p.veer_theta == 3.141592653589793 * 0.5);
    CHECK(log.size() == 1 && log[0] == "  Loading DiveNow2500 for Kobayashi");
    CHECK(p.outs.size() == 4 && p.outs[0] == p.outs[1] && p.outs[1] == p.outs[2] && p.outs[2] == p.outs[3]);
    // root = compound(N1, RShootAtEnemies), N1 = compound(N2, RUpdateShipCoords), N2 = sequence(C_dive, sequence(C_veer, X))
    CHECK(root->kind == RuleNode::Kind::Disabling && root->child[1]->name == "RShootAtEnemies");
    const RuleNode& n1 = *root->child[0];
    CHECK(n1.kind == RuleNode::Kind::Disabling && n1.child[1]->name == "RUpdateShipCoords");
    const RuleNode& n2 = *n1.child[0];
    CHECK(n2.kind == RuleNode::Kind::Sequential);
    const RuleNode& c_dive = *n2.child[0];
    CHECK(c_dive.kind == RuleNode::Kind::Concurrent && c_dive.child[0]->name == "REvasiveDive" && c_dive.child[1]->name == "RUncloakShip");
    const RuleNode& rest = *n2.child[1];
    CHECK(rest.kind == RuleNode::Kind::Sequential);
    const RuleNode& c_veer = *rest.child[0];
    CHECK(c_veer.kind == RuleNode::Kind::Concurrent && c_veer.child[0]->name == "RCloakShip");
    CHECK(c_veer.child[1]->kind == RuleNode::Kind::Disabling && c_veer.child[1]->child[0]->name == "REvasiveVeer" &&
          c_veer.child[1]->child[1]->name == "RCantGetAwayFrom");
    const RuleNode& x = *rest.child[1];
    CHECK(x.kind == RuleNode::Kind::Disabling && x.child[0]->name == "RUpdateShipCoords" && x.child[1]->kind == RuleNode::Kind::Succeed);
    // exactly one random draw
    CHECK(rng.next(0) == probe.next(0));
}

TEST("DiveNow in the attack tree: WhichFake builds 2500/2000 through the callbacks, without a callback the gap remains") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    const PlanNode& which = *child(*r, "Fake").children[0]->children[0];
    CHECK((child_names(which) == std::vector<std::string>{"DiveNow2500", "DiveNow2000"}));
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(which.children[1]->build(ag, *which.children[1]) != nullptr);
    CHECK(ag.log.size() == 1 && ag.log[0] == "  Loading DiveNow2000 for Kobayashi" && p.dive_r == 2300.0);
    std::vector<std::string> log;
    CHECK(dive_now_rules(ManeuverRules{}, 2000.0, rng, log) == nullptr && log.size() == 1);
}

TEST("DiveAndVeer 0x48d150: three draws, distance = plan parameter, tree shape") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r1 = probe.next(0), r2 = probe.next(0), r3 = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = dive_and_veer_rules(p.rules(), 1500.0, rng, log);
    CHECK(root != nullptr);
    const double d = r1 * 500.0 + 1250.0;
    CHECK(p.veer_d == d && p.veer_v == d * 0.01 && p.dive_u == d * 0.01);
    CHECK(p.dive_r == 1500.0 && p.veer_dist == 1500.0);   // without sum of radii
    CHECK((p.waits == std::vector<double>{r3 * 20.0 + 40.0, r2 * 5.0 + 12.0}));   // A built first, W after it
    CHECK((p.ranges == std::vector<double>{2500.0}));
    CHECK((p.flyby_p == Vec3{1, 2, 3}));
    CHECK(log.size() == 1 && log[0] == "  Loading DiveAndVeer1500 for Kobayashi");
    for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
    // root = compound(F, compound(RUpdateShipCoords, A))
    CHECK(root->kind == RuleNode::Kind::Disabling);
    const RuleNode& tail = *root->child[1];
    CHECK(tail.kind == RuleNode::Kind::Disabling && tail.child[0]->name == "RUpdateShipCoords");
    const RuleNode& a = *tail.child[1];
    CHECK(a.kind == RuleNode::Kind::Disabling && a.child[0]->name == "RWaitNSeconds" && a.child[1]->name == "RShootAtEnemies");
    const RuleNode& f = *root->child[0];
    CHECK(f.kind == RuleNode::Kind::Sequential);
    const RuleNode& w = *f.child[0];
    CHECK(w.kind == RuleNode::Kind::Disabling && w.child[0]->kind == RuleNode::Kind::Disabling);
    CHECK(w.child[0]->child[0]->name == "RWithinRange" && w.child[0]->child[1]->name == "RWaitNSeconds");
    CHECK(w.child[1]->kind == RuleNode::Kind::Concurrent && w.child[1]->child[0]->name == "RPrepareFlybyApproachC" &&
          w.child[1]->child[1]->name == "TimeToDecloak");
    const RuleNode& f2 = *f.child[1];
    const RuleNode& c_dive = *f2.child[0];
    CHECK(c_dive.kind == RuleNode::Kind::Concurrent && c_dive.child[0]->name == "REvasiveDive" && c_dive.child[1]->name == "RUncloakShip");
    const RuleNode& c_veer = *f2.child[1]->child[0];
    CHECK(c_veer.kind == RuleNode::Kind::Disabling && c_veer.child[1]->name == "RCantGetAwayFrom");
    CHECK(c_veer.child[0]->kind == RuleNode::Kind::Concurrent && c_veer.child[0]->child[0]->name == "RCloakShip" &&
          c_veer.child[0]->child[1]->name == "REvasiveVeer");
    CHECK(f2.child[1]->child[1]->child[1]->kind == RuleNode::Kind::Succeed);
    CHECK(rng.next(0) == probe.next(0));   // exactly three draws
}

TEST("DiveAndVeer in the attack tree: Strafe builds 1500/2000/2500 through the callbacks") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    std::function<const PlanNode*(const PlanNode&, const std::string&)> find = [&](const PlanNode& n, const std::string& name) -> const PlanNode* {
        if (n.name == name) return &n;
        for (const auto& c : n.children)
            if (const PlanNode* x = find(*c, name)) return x;
        return nullptr;
    };
    const PlanNode* n = find(*r, "DiveAndVeer2000");
    CHECK(n != nullptr);
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr);
    CHECK(ag.log.size() == 1 && ag.log[0] == "  Loading DiveAndVeer2000 for Kobayashi" && p.dive_r == 2000.0);
    AttackPlanHooks none;
    PlanPtr r0 = build_attack_root(none);
    const PlanNode* g = find(*r0, "DiveAndVeer1500");
    PlanAgent ag0;
    CHECK(g->build(ag0, const_cast<PlanNode&>(*g)) == nullptr && ag0.log[0] == "not implemented: setup DiveAndVeer1500 0x48d150");
}

namespace {
const PlanNode* find_node(const PlanNode& n, const std::string& name) {
    if (n.name == name) return &n;
    for (const auto& c : n.children)
        if (const PlanNode* x = find_node(*c, name)) return x;
    return nullptr;
}
}  // namespace

TEST("DiveAttackSiteAndVeer 0x48e7e0: three draws, distance with target radius, unrotated attack site, tree shape") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r1 = probe.next(0), r2 = probe.next(0), r3 = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = dive_attack_site_and_veer_rules(p.rules(), rng, log);
    CHECK(root != nullptr);
    const double dist = r1 * 500.0 + 100.0 + 1200.0;
    CHECK(p.veer_d == 1000.0 && p.veer_v == 10.0 && p.dive_u == 10.0);
    CHECK(p.dive_r == dist && p.veer_dist == dist);
    CHECK(p.veer_theta == 3.141592653589793 * 0.5);
    CHECK(p.fly_far == 3600.0 && p.fly_near == 2000.0 && (p.fly_p == Vec3{4, 5, 6}));
    CHECK((p.waits == std::vector<double>{r3 * 20.0 + 40.0, r2 * 5.0 + 10.0}));
    CHECK(log.size() == 1 && log[0] == "  Loading DiveAttackSiteAndVeer for Kobayashi (    4.0     5.0     6.0)");
    for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
    // root = compound(F, compound(RUpdateShipCoords, A)), F = sequence(sequence(W, C_dive), sequence(C_veer, X))
    CHECK(root->kind == RuleNode::Kind::Disabling);
    const RuleNode& tail = *root->child[1];
    CHECK(tail.child[0]->name == "RUpdateShipCoords");
    CHECK(tail.child[1]->child[0]->name == "RWaitNSeconds" && tail.child[1]->child[1]->name == "RShootAtEnemies");
    const RuleNode& f = *root->child[0];
    CHECK(f.kind == RuleNode::Kind::Sequential && f.child[0]->kind == RuleNode::Kind::Sequential &&
          f.child[1]->kind == RuleNode::Kind::Sequential);
    const RuleNode& w = *f.child[0]->child[0];
    CHECK(w.kind == RuleNode::Kind::Disabling && w.child[1]->name == "RWaitNSeconds");
    const RuleNode& par = *w.child[0];
    CHECK(par.kind == RuleNode::Kind::Concurrent && par.child[0]->name == "RCloakShip" && par.child[1]->kind == RuleNode::Kind::Concurrent &&
          par.child[1]->child[0]->name == "RFlyToAttackSite" && par.child[1]->child[1]->name == "TimeToDecloak");
    const RuleNode& c_dive = *f.child[0]->child[1];
    CHECK(c_dive.kind == RuleNode::Kind::Concurrent && c_dive.child[0]->name == "RUncloakShip" && c_dive.child[1]->name == "REvasiveDive");
    const RuleNode& c_veer = *f.child[1]->child[0];
    CHECK(c_veer.kind == RuleNode::Kind::Disabling && c_veer.child[1]->name == "RCantGetAwayFrom" &&
          c_veer.child[0]->child[0]->name == "RCloakShip" && c_veer.child[0]->child[1]->name == "REvasiveVeer");
    CHECK(f.child[1]->child[1]->child[1]->kind == RuleNode::Kind::Succeed);
    CHECK(rng.next(0) == probe.next(0));   // exactly three draws
    std::vector<std::string> log0;
    CHECK(dive_attack_site_and_veer_rules(ManeuverRules{}, rng, log0) == nullptr && log0.size() == 1);
}

TEST("DiveAttackSiteAndVeer in the attack tree: Strafe builds it through the callbacks") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    const PlanNode* n = find_node(*r, "DiveAttackSiteAndVeer");
    CHECK(n != nullptr);
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr);
    CHECK(ag.log.size() == 1 && p.fly_near == 2000.0);
}

TEST("DiveToSide 0x490a20: two draws, radius + 500, evasion 40/80/5000, tree shape and building order") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r1 = probe.next(0), r2 = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = dive_to_side_rules(p.rules(), rng, log);
    CHECK(root != nullptr);
    CHECK(p.side_r == 800.0 && p.esc_a == 40 && p.esc_b == 80 && p.esc_c == 5000.0);
    CHECK((p.waits == std::vector<double>{r2 * 20.0 + 40.0, r1 * 5.0 + 15.0}));
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RWaitNSeconds", "RUpdateShipCoords", "RCantGetAwayFrom", "RUpdateShipCoords",
                                              "REvasiveEscape", "RCloakShip", "RWaitNSeconds", "RDiveToSide", "RUncloakShip"}));
    CHECK(log.size() == 1 && log[0] == "  Loading DiveToSide for Kobayashi");
    for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
    // root = compound(compound(F, Cant), compound(Update, A))
    CHECK(root->kind == RuleNode::Kind::Disabling);
    const RuleNode& fc = *root->child[0];
    CHECK(fc.kind == RuleNode::Kind::Disabling && fc.child[1]->name == "RCantGetAwayFrom");
    const RuleNode& tail = *root->child[1];
    CHECK(tail.child[0]->name == "RUpdateShipCoords" && tail.child[1]->child[0]->name == "RWaitNSeconds" &&
          tail.child[1]->child[1]->name == "RShootAtEnemies");
    const RuleNode& f = *fc.child[0];   // Folge(D, Folge(C_esc, X))
    CHECK(f.kind == RuleNode::Kind::Sequential && f.child[1]->kind == RuleNode::Kind::Sequential);
    const RuleNode& d = *f.child[0];
    CHECK(d.kind == RuleNode::Kind::Disabling && d.child[1]->name == "RWaitNSeconds" && d.child[0]->kind == RuleNode::Kind::Concurrent &&
          d.child[0]->child[0]->name == "RUncloakShip" && d.child[0]->child[1]->name == "RDiveToSide");
    const RuleNode& c_esc = *f.child[1]->child[0];
    CHECK(c_esc.kind == RuleNode::Kind::Concurrent && c_esc.child[0]->name == "RCloakShip" && c_esc.child[1]->name == "REvasiveEscape");
    const RuleNode& x = *f.child[1]->child[1];
    CHECK(x.kind == RuleNode::Kind::Disabling && x.child[0]->name == "RUpdateShipCoords" && x.child[1]->kind == RuleNode::Kind::Succeed);
    CHECK(rng.next(0) == probe.next(0));   // exactly two draws
    std::vector<std::string> log0;
    CHECK(dive_to_side_rules(ManeuverRules{}, rng, log0) == nullptr && log0.size() == 1);
}

TEST("DiveToSide in the attack tree: Strafe builds it through the callbacks") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    const PlanNode* n = find_node(*r, "DiveToSide");
    CHECK(n != nullptr);
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr);
    CHECK(ag.log.size() == 1 && p.side_r == 800.0);
}

TEST("StickToTargetShip 0x48a4d0: discarded first draw, R = 500·r + radii + 1400, tree shape and building order") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    probe.next(0);
    const double r2 = probe.next(0), r3 = probe.next(0), r4 = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = stick_to_target_ship_rules(p.rules(), rng, log);
    CHECK(root != nullptr);
    CHECK(p.stick_r == r2 * 500.0 + 300.0 + 1400.0 && p.stick_v == 25.0 && p.stick_a == 40 && p.stick_b == 80);
    CHECK(p.esc_a == 40 && p.esc_b == 80 && p.esc_c == 5000.0);
    CHECK((p.waits == std::vector<double>{r4 * 4.0 + 20.0, r3 * 4.0 + 20.0}));   // w_b built first
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RCantGetAwayFrom", "RUpdateShipCoords", "RUpdateShipCoords", "RWaitNSeconds",
                                              "REvasiveEscape", "RCloakShip", "RUpdateShipCoords", "RWaitNSeconds", "RStickToTargetShip",
                                              "RUncloakShip"}));
    CHECK(log.size() == 1 && log[0] == "  Loading StickToTargetShip for Kobayashi");
    for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
    CHECK(root->kind == RuleNode::Kind::Disabling && root->child[1]->name == "RShootAtEnemies");
    const RuleNode& fc = *root->child[0];
    CHECK(fc.kind == RuleNode::Kind::Disabling && fc.child[1]->name == "RCantGetAwayFrom");
    const RuleNode& f = *fc.child[0];   // Folge(S, Folge(E, X))
    CHECK(f.kind == RuleNode::Kind::Sequential && f.child[1]->kind == RuleNode::Kind::Sequential);
    const RuleNode& st = *f.child[0];   // Verbund(Parallel(Uncloak, Stick), Verbund(Wait, Update))
    CHECK(st.kind == RuleNode::Kind::Disabling && st.child[0]->child[0]->name == "RUncloakShip" &&
          st.child[0]->child[1]->name == "RStickToTargetShip" && st.child[1]->child[0]->name == "RWaitNSeconds" &&
          st.child[1]->child[1]->name == "RUpdateShipCoords");
    const RuleNode& e = *f.child[1]->child[0];
    CHECK(e.kind == RuleNode::Kind::Disabling && e.child[0]->kind == RuleNode::Kind::Concurrent && e.child[0]->child[0]->name == "RCloakShip" &&
          e.child[0]->child[1]->name == "REvasiveEscape" && e.child[1]->child[0]->name == "RWaitNSeconds");
    CHECK(f.child[1]->child[1]->child[1]->kind == RuleNode::Kind::Succeed);
    CHECK(rng.next(0) == probe.next(0));   // exactly four draws
    std::vector<std::string> log0;
    CHECK(stick_to_target_ship_rules(ManeuverRules{}, rng, log0) == nullptr && log0.size() == 1);
}

TEST("StickToTargetShip2 0x48b490 (command stickto): discarded first draw, R = 500·r + radii + 1400, tree shape") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    probe.next(0);
    const double r2 = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = stick_to_target_ship2_rules(p.rules(), rng, log);
    CHECK(root != nullptr);
    CHECK(p.stick_r == r2 * 500.0 + 300.0 + 1400.0 && p.stick_v == 25.0 && p.stick_a == 40 && p.stick_b == 80);
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RUpdateShipCoords", "RStickToTargetShip", "RUncloakShip"}));
    CHECK(log.size() == 1 && log[0] == "  Loading StickToTargetShip2 for Kobayashi");
    for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
    CHECK(root->kind == RuleNode::Kind::Disabling && root->child[1]->name == "RShootAtEnemies");
    const RuleNode& d = *root->child[0];
    CHECK(d.kind == RuleNode::Kind::Disabling && d.child[1]->name == "RUpdateShipCoords");
    CHECK(d.child[0]->kind == RuleNode::Kind::Concurrent && d.child[0]->child[0]->name == "RUncloakShip" &&
          d.child[0]->child[1]->name == "RStickToTargetShip");
    CHECK(rng.next(0) == probe.next(0));   // exactly two draws
    std::vector<std::string> log0;
    CHECK(stick_to_target_ship2_rules(ManeuverRules{}, rng, log0) == nullptr && log0.size() == 1);
}

TEST("StickToTargetShip in the attack tree: Slug builds it through the callbacks") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    const PlanNode* n = find_node(*r, "StickToTargetShipPlan");
    CHECK(n != nullptr);
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr);
    CHECK(ag.log.size() == 1 && p.stick_a == 40);
}

TEST("DiveAttackSiteAndVeerB 0x48f9c0: two draws, no log line, building order and tree shape") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r1 = probe.next(0), r2 = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = dive_attack_site_and_veer_b_rules(p.rules(), rng, log);
    CHECK(root != nullptr);
    const double dist = r1 * 500.0 + 100.0 + 1200.0;   // 0x48fc3b
    CHECK(p.veer_d == 1000.0 && p.veer_v == 10.0 && p.dive_u == 10.0 && p.veer_theta == 3.141592653589793 * 0.5);
    CHECK(p.dive_r == dist && p.veer_dist == dist);
    CHECK(p.fly_far == 3600.0 && p.fly_near == 2000.0 && (p.fly_p == Vec3{4, 5, 6}));
    CHECK((p.waits == std::vector<double>{r2 * 20.0 + 40.0}));   // 0x48fd4b
    CHECK(log.empty());
    CHECK(rng.next(0) == probe.next(0));   // exactly two draws
    CHECK((p.made == std::vector<std::string>{"RWaitNSeconds", "RUpdateShipCoords", "RUpdateShipCoords", "RCantGetAwayFrom", "REvasiveVeer",
                                              "RCloakShip", "RShootAtEnemies", "REvasiveDive", "RUncloakShip", "TimeToDecloak",
                                              "RFlyToAttackSite", "RCloakShip"}));
    for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
    // root = compound(F, compound(RUpdateShipCoords, RWaitNSeconds)), F = sequence(sequence(W, C_dive), sequence(C_veer, X))
    CHECK(root->kind == RuleNode::Kind::Disabling);
    CHECK(root->child[1]->child[0]->name == "RUpdateShipCoords" && root->child[1]->child[1]->name == "RWaitNSeconds");
    const RuleNode& f = *root->child[0];
    CHECK(f.kind == RuleNode::Kind::Sequential);
    const RuleNode& w = *f.child[0]->child[0];
    CHECK(w.kind == RuleNode::Kind::Concurrent && w.child[0]->name == "RCloakShip" && w.child[1]->child[0]->name == "RFlyToAttackSite" &&
          w.child[1]->child[1]->name == "TimeToDecloak");
    const RuleNode& c_dive = *f.child[0]->child[1];
    CHECK(c_dive.kind == RuleNode::Kind::Disabling && c_dive.child[1]->name == "RShootAtEnemies" &&
          c_dive.child[0]->kind == RuleNode::Kind::Sequential && c_dive.child[0]->child[0]->name == "RUncloakShip" &&
          c_dive.child[0]->child[1]->name == "REvasiveDive");
    const RuleNode& c_veer = *f.child[1]->child[0];
    CHECK(c_veer.kind == RuleNode::Kind::Sequential && c_veer.child[1]->name == "RCantGetAwayFrom" &&
          c_veer.child[0]->kind == RuleNode::Kind::Concurrent && c_veer.child[0]->child[1]->name == "REvasiveVeer");
    const RuleNode& x = *f.child[1]->child[1];
    CHECK(x.kind == RuleNode::Kind::Disabling && x.child[0]->name == "RUpdateShipCoords" && x.child[1]->name == "RSucceed");
    std::vector<std::string> log0;
    CHECK(dive_attack_site_and_veer_b_rules(ManeuverRules{}, rng, log0) == nullptr && log0.size() == 1);
}

TEST("DumbAttackPlan 0x49f9d0: sequence LoiterAroundShip → A4 (point 4) → DiveAttackSiteAndVeerB, construction 0x49f8d0") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    h.monitor_target = [] { return rule_leaf("MonitorTarget", [](RuleNode&) { return rule::kRunning; }); };
    std::vector<int> sites;
    h.select_attack_site = [&sites](int k) { sites.push_back(k); };
    PlanPtr r = build_dumb_attack_plan(h);
    CHECK(r->name == "DumbAttackPlan" && r->type == PlanNode::Type::Sequence && r->children.size() == 2);
    CHECK(r->children[0]->name == "LoiterAroundShip" && r->children[0]->type == PlanNode::Type::Leaf && !r->children[0]->learning);
    const PlanNode& a4 = *r->children[1];
    CHECK(a4.name == "A4" && a4.type == PlanNode::Type::Sequence && !a4.learning && a4.children.size() == 1 &&
          a4.children[0]->name == "DiveAttackSiteAndVeerB");
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    RulePtr rr = r->build(ag, *r);
    CHECK(rr != nullptr && rr->name == "MonitorTarget");
    CHECK((ag.flags & 2u) != 0);   // Agent+0x12c |= 2
    CHECK(!p.made.empty() && p.made[0] == "engage");   // Alarm, 0x4aa540, 0x4aa7d0
    CHECK(a4.build(ag, const_cast<PlanNode&>(a4)) == nullptr && (sites == std::vector<int>{4}));
    CHECK(r->children[0]->build(ag, *r->children[0]) != nullptr);
    CHECK(a4.children[0]->build(ag, *a4.children[0]) != nullptr);
}

TEST("StickToAttackSiteAndVeer 0x491770: R by difficulty, draws w1/w2, tree shape and building order") {
    for (int diff : {1, 2}) {
        ManeuverProbe p;
        ManeuverRules m = p.rules();
        m.difficulty = diff;
        Ran2 rng;
        Ran2 probe = rng;
        const double r1 = probe.next(0), r2 = probe.next(0);
        std::vector<std::string> log;
        RulePtr root = stick_to_attack_site_and_veer_rules(m, rng, log);
        CHECK(root != nullptr);
        const double r = 300.0 + (diff < 2 ? 1200.0 : 1700.0);
        CHECK(p.site_r == r && p.site_near == 2000.0 && (p.site_p == Vec3{4, 5, 6}));
        CHECK(p.veer_d == 1000.0 && p.veer_v == 10.0 && p.veer_dist == r && p.veer_theta == 3.141592653589793 * 0.5);
        CHECK((p.waits == std::vector<double>{r2 * 20.0 + 40.0, r1 * 8.0 + 8.0}));
        CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RWaitNSeconds", "RUpdateShipCoords", "RCantGetAwayFrom",
                                                  "RUpdateShipCoords", "RCloakShip", "REvasiveVeer", "RCloakShipWhenNotFacing",
                                                  "RWaitNSeconds", "RStickToAttackSite", "RCloakShip"}));
        CHECK(log.size() == 1 && log[0] == "  Loading StickToAttackSiteAndVeer for Kobayashi");
        for (const SteerOut& o : p.outs) CHECK(o == p.outs[0]);
        // root = compound(compound(F, Cant), compound(Update, A))
        CHECK(root->kind == RuleNode::Kind::Disabling && root->child[1]->child[0]->name == "RUpdateShipCoords");
        const RuleNode& a = *root->child[1]->child[1];
        CHECK(a.child[0]->name == "RWaitNSeconds" && a.child[1]->name == "RShootAtEnemies");
        const RuleNode& fc = *root->child[0];
        CHECK(fc.kind == RuleNode::Kind::Disabling && fc.child[1]->name == "RCantGetAwayFrom");
        const RuleNode& f = *fc.child[0];
        CHECK(f.kind == RuleNode::Kind::Sequential);
        const RuleNode& st = *f.child[0];
        CHECK(st.kind == RuleNode::Kind::Disabling && st.child[0]->kind == RuleNode::Kind::Concurrent &&
              st.child[0]->child[0]->name == "RCloakShip" && st.child[0]->child[1]->name == "RStickToAttackSite" &&
              st.child[1]->name == "RWaitNSeconds");
        const RuleNode& vv = *f.child[1]->child[0];
        CHECK(vv.kind == RuleNode::Kind::Concurrent && vv.child[0]->name == "RCloakShipWhenNotFacing" && vv.child[1]->name == "REvasiveVeer");
        const RuleNode& x = *f.child[1]->child[1];   // Verbund(Cloak, Verbund(Update, Succeed))
        CHECK(x.kind == RuleNode::Kind::Disabling && x.child[0]->name == "RCloakShip" && x.child[1]->child[0]->name == "RUpdateShipCoords" &&
              x.child[1]->child[1]->kind == RuleNode::Kind::Succeed);
        CHECK(rng.next(0) == probe.next(0));   // exactly two draws
    }
    Ran2 rng;
    std::vector<std::string> log0;
    CHECK(stick_to_attack_site_and_veer_rules(ManeuverRules{}, rng, log0) == nullptr && log0.size() == 1);
}

TEST("StickToAttackSiteAndVeer in the attack tree: Slug builds it through the callbacks") {
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    const PlanNode* n = find_node(*r, "StickToAttackSiteAndVeer");
    CHECK(n != nullptr);
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr);
    CHECK(ag.log.size() == 1 && p.site_near == 2000.0);
}

TEST("LoiterAroundShip 0x4899d0: d = max(1.5·node radii, 4000), waiting time, start direction, tree") {
    for (double radii : {1000.0, 3000.0}) {
        ManeuverProbe p;
        p.node_radii = radii;
        Ran2 rng;
        Ran2 probe = rng;
        const double r1 = probe.next(0);
        std::vector<std::string> log;
        RulePtr root = loiter_rules(p.rules(), rng, log);
        CHECK(root != nullptr && log.empty());
        CHECK(p.buzz_d == (radii * 1.5 > 4000.0 ? radii * 1.5 : 4000.0));
        CHECK((p.waits == std::vector<double>{r1 * 5.0 + 2.0}));
        CHECK((p.made == std::vector<std::string>{"RWaitNSeconds", "RUpdateShipCoords", "RBuzzAroundShip", "SetLoiteringFlagProcess"}));
        CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}) && (p.outs[0]->pos == Vec3{0, 0, 0}));
        CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "SetLoiteringFlagProcess");
        const RuleNode& v = *root->child[1];
        CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RBuzzAroundShip" &&
              v.child[1]->child[0]->name == "RUpdateShipCoords" && v.child[1]->child[1]->name == "RWaitNSeconds");
        CHECK(rng.next(0) == probe.next(0));
    }
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    const PlanNode* n = find_node(*r, "LoiterAroundShip");
    CHECK(n != nullptr);
    PlanAgent ag;
    Ran2 rng;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr && p.buzz_d == 4000.0);
}

TEST("TractorFight1Process 0x49ff20: log, warning, start direction, tree, both leaves") {
    for (bool tow : {true, false}) {
        ManeuverProbe p;
        ManeuverRules m = p.rules();
        m.tow_is_target = tow;
        m.difficulty = 2;
        std::vector<std::string> log;
        RulePtr root = tractor_fight_rules(m, log);
        CHECK(root != nullptr);
        std::vector<std::string> want;
        if (!tow) want.emplace_back("Warning - TargetShip differs from tractoring ship in TractorFight1 process for Kobayashi!");
        want.emplace_back("  Loading TractorFight1Process (Kobayashi fights tractoring ship Gorkon)");
        want.emplace_back("AI difficulty 2");
        CHECK(log == want);
        CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RUpdateShipCoords", "RTractorFight1", "MakeEnemyProcess",
                                                  "GoToRedAlertProcess"}));
        CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}) && (p.outs[0]->pos == Vec3{0, 0, 0}));
        // sequence3(a, b, c) = sequence(a, sequence(b, c)); compound3 likewise
        CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "GoToRedAlertProcess");
        const RuleNode& s2 = *root->child[1];
        CHECK(s2.child[0]->name == "MakeEnemyProcess");
        const RuleNode& v = *s2.child[1];
        CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RTractorFight1" &&
              v.child[1]->child[0]->name == "RUpdateShipCoords" && v.child[1]->child[1]->name == "RShootAtEnemies");
    }
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr r = build_attack_root(h);
    for (const char* name : {"TractorFight1Plan", "TractorFight2Plan"}) {   // 0x4a05d0 = jmp 0x49ff20
        const PlanNode* n = find_node(*r, name);
        CHECK(n != nullptr);
        PlanAgent ag;
        Ran2 rng;
        ag.rng = &rng;
        CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr);
        CHECK(ag.log.size() == 2 && ag.log[0].find("TractorFight1Process") != std::string::npos);
    }
}

TEST("Tractor 0x49b880: values, building order, tree, log") {
    ManeuverProbe p;
    std::vector<std::string> log;
    RulePtr root = tractor_rules(p.rules(), log);
    CHECK(root != nullptr);
    CHECK((log == std::vector<std::string>{"  Loading TractorProcess for Kobayashi"}));
    CHECK((p.behind == std::vector<double>{1300.0, 0.0, 250.0 * 0.05, 250.0 * 0.1}));
    CHECK(p.stop_a == 30.0 * double(1.0f / 3.0f) && p.stop_a != 10.0);   // float third 0.3333333433
    CHECK((p.ranges == std::vector<double>{2000.0, 2000.0}));
    CHECK((p.made == std::vector<std::string>{"RUpdateShipCoords", "RSlowToStop", "RTractorShip", "RWithinRange", "RUpdateShipCoords",
                                              "RFlyToPointBehind"}));
    CHECK(p.outs.size() == 4 && p.outs[0] == p.outs[3] && (p.outs[0]->dir == Vec3{0, 0, 1}) && (p.outs[0]->pos == Vec3{0, 0, 0}));
    CHECK(root->kind == RuleNode::Kind::Sequential);
    const RuleNode& go = *root->child[0];
    CHECK(go.kind == RuleNode::Kind::Disabling);
    CHECK(go.child[0]->kind == RuleNode::Kind::Disabling && go.child[0]->child[0]->name == "RFlyToPointBehind" &&
          go.child[0]->child[1]->name == "RUpdateShipCoords");
    CHECK(go.child[1]->kind == RuleNode::Kind::Sequential && go.child[1]->child[0]->name == "RWithinRange" &&
          go.child[1]->child[1]->name == "RTractorShip");
    const RuleNode& stop = *root->child[1];
    CHECK(stop.kind == RuleNode::Kind::Disabling && stop.child[0]->name == "RSlowToStop" && stop.child[1]->name == "RUpdateShipCoords");
    ManeuverRules bare;
    log.clear();
    CHECK(tractor_rules(bare, log) == nullptr && log.size() == 1 && log[0].find("not implemented") != std::string::npos);
}

TEST("SpiralAway 0x492780: perpendicular to P_own − P_target, angle, waiting time, tree, leaf") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = spiral_away_rules(p.rules(), rng, log);
    CHECK(root != nullptr && log.empty());
    // n = (1,0,0): smallest |n_i| is axis 1 (first of two zeros) → w = (0,1,0) (0x478d10)
    CHECK((p.spiral_w == Vec3{0, 1, 0}));
    CHECK(p.spiral_a == 3.141592653589793 * (1.0 / 7.0));   // [0x5a69a0]·[0x5a6ab0]
    CHECK(p.spiral_b == 3.141592653589793 * (1.0 / 9.0) && p.spiral_r == 1000.0);
    CHECK(p.waits.size() == 1 && p.waits[0] == r * 2.0 + 5.0);
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RWaitNSeconds", "RUpdateShipCoords", "RFlySpiralFrom", "RCloakShip"}));
    CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}));
    // Verbund3(Parallel(RCloakShip, RFlySpiralFrom), RUpdateShipCoords, Verbund(RWaitNSeconds, RShootAtEnemies))
    CHECK(root->kind == RuleNode::Kind::Disabling);
    const RuleNode& c = *root->child[0];
    CHECK(c.kind == RuleNode::Kind::Concurrent && c.child[0]->name == "RCloakShip" && c.child[1]->name == "RFlySpiralFrom");
    const RuleNode& v = *root->child[1];
    CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RUpdateShipCoords");
    CHECK(v.child[1]->kind == RuleNode::Kind::Disabling && v.child[1]->child[0]->name == "RWaitNSeconds" &&
          v.child[1]->child[1]->name == "RShootAtEnemies");

    // oblique distance: n = (3,4,0)/5 → axis 2, w = e_2 − n·0 = (0,0,1); target on the ship: n = 0 → w = (1,0,0)
    ManeuverProbe q;
    ManeuverRules m = q.rules();
    m.own_pos = [] { return Vec3{3, 4, 0}; };
    CHECK(spiral_away_rules(m, rng, log) != nullptr && (q.spiral_w == Vec3{0, 0, 1}));
    m.own_pos = [] { return Vec3{0, 0, 0}; };
    CHECK(spiral_away_rules(m, rng, log) != nullptr && (q.spiral_w == Vec3{1, 0, 0}));
    m.cloak = nullptr;
    CHECK(spiral_away_rules(m, rng, log) == nullptr && log.back() == "not implemented: setup SpiralAway 0x492780 (rule factory missing)");

    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr pr = build_attack_root(h);
    const PlanNode* n = find_node(*pr, "SpiralAway");
    CHECK(n != nullptr);
    PlanAgent ag;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr && ag.log.empty());
}

TEST("EvasiveRun 0x493170: waiting time, escape values, build order, tree, leaf") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = evasive_run_rules(p.rules(), rng, log);
    CHECK(root != nullptr && log.empty());
    CHECK(p.waits.size() == 1 && p.waits[0] == r * 20.0 + 40.0);
    CHECK(p.esc_a == 40 && p.esc_b == 80 && p.esc_c == 5000.0);
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RWaitNSeconds", "RUpdateShipCoords", "RCantGetAwayFrom",
                                              "RUpdateShipCoords", "REvasiveEscape", "RCloakShip"}));
    CHECK(p.outs.size() == 3 && p.outs[0] == p.outs[1] && p.outs[1] == p.outs[2] && (p.outs[0]->dir == Vec3{0, 0, 0}));
    CHECK(root->kind == RuleNode::Kind::Disabling);
    const RuleNode& d = *root->child[0];
    CHECK(d.kind == RuleNode::Kind::Disabling && d.child[1]->name == "RCantGetAwayFrom");
    const RuleNode& f = *d.child[0];
    CHECK(f.kind == RuleNode::Kind::Sequential);
    CHECK(f.child[0]->kind == RuleNode::Kind::Concurrent && f.child[0]->child[0]->name == "RCloakShip" &&
          f.child[0]->child[1]->name == "REvasiveEscape");
    CHECK(f.child[1]->kind == RuleNode::Kind::Disabling && f.child[1]->child[0]->name == "RUpdateShipCoords");
    const RuleNode& v = *root->child[1];
    CHECK(v.child[0]->name == "RUpdateShipCoords" && v.child[1]->kind == RuleNode::Kind::Disabling &&
          v.child[1]->child[0]->name == "RWaitNSeconds" && v.child[1]->child[1]->name == "RShootAtEnemies");

    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr pr = build_attack_root(h);
    const PlanNode* n = find_node(*pr, "EvasiveRun");
    CHECK(n != nullptr);
    PlanAgent ag;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr && ag.log.empty());
}

TEST("HideBehindPlanet 0x498480: plan start, waiting time, build order, tree, leaf") {
    ManeuverProbe p;
    Ran2 rng;
    Ran2 probe = rng;
    const double r = probe.next(0);
    std::vector<std::string> log;
    RulePtr root = hide_behind_planet_rules(p.rules(), rng, log);
    CHECK(root != nullptr && log.empty());
    CHECK(p.waits.size() == 1 && p.waits[0] == r * 8.0 + 12.0);
    CHECK(p.ranges.size() == 1 && p.ranges[0] == 20000.0);
    CHECK((p.made == std::vector<std::string>{"engage", "RUpdateShipCoords", "RCruise", "RWaitNSeconds", "RUpdateShipCoords",
                                              "RHideFromShipBehindObject", "RFindClosestNearbyPlanet", "RShootAtEnemies"}));
    CHECK(p.outs.size() == 4 && p.outs[0] == p.outs[3] && (p.outs[0]->dir == Vec3{0, 0, 1}) && (p.outs[0]->pos == Vec3{0, 0, 0}));
    CHECK(root->kind == RuleNode::Kind::Disabling && root->child[0]->name == "RShootAtEnemies");
    const RuleNode& ite = *root->child[1];
    CHECK(ite.kind == RuleNode::Kind::IfThenElse && ite.child[0]->name == "RFindClosestNearbyPlanet");
    const RuleNode& y = *ite.child[1];
    CHECK(y.child[0]->name == "RHideFromShipBehindObject" && y.child[1]->child[0]->name == "RUpdateShipCoords" &&
          y.child[1]->child[1]->name == "RWaitNSeconds");
    const RuleNode& x = *ite.child[2];
    CHECK(x.child[0]->name == "RCruise" && x.child[1]->child[0]->name == "RUpdateShipCoords" &&
          x.child[1]->child[1]->kind == RuleNode::Kind::Fail);

    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr pr = build_attack_root(h);
    const PlanNode* n = find_node(*pr, "HideBehindPlanetPlan");
    CHECK(n != nullptr);
    PlanAgent ag;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr && ag.log.empty());
}

TEST("WaitToSeeEnemy 0x4a1f70: detected position, distance max(1.5·radii, 2000), building order, tree, leaf") {
    for (double radii : {1000.0, 2000.0}) {
        ManeuverProbe p;
        p.node_radii = radii;
        std::vector<std::string> log;
        RulePtr root = wait_to_see_enemy_rules(p.rules(), log);
        CHECK(root != nullptr && log.empty());
        CHECK((p.site_p == Vec3{7, 8, 9}));
        CHECK(p.buzz_d == (radii == 1000.0 ? 2000.0 : 3000.0));
        CHECK((p.made == std::vector<std::string>{"track", "RCanSee", "RUpdateShipCoords", "RBuzzAroundPoint", "SetLoiteringFlagProcess"}));
        CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}));
        CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "SetLoiteringFlagProcess");
        const RuleNode& v = *root->child[1];
        CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RBuzzAroundPoint" &&
              v.child[1]->child[0]->name == "RUpdateShipCoords" && v.child[1]->child[1]->name == "RCanSee");
    }
    ManeuverProbe p;
    AttackPlanHooks h;
    h.maneuvers = [&p] { return p.rules(); };
    PlanPtr pr = build_attack_root(h);
    const PlanNode* n = find_node(*pr, "WaitToSeeEnemy");
    CHECK(n != nullptr);
    Ran2 rng;
    PlanAgent ag;
    ag.rng = &rng;
    CHECK(n->build(ag, const_cast<PlanNode&>(*n)) != nullptr && ag.log.empty());
}

TEST("FaceAndShootProcess 0x49a960: flag 0x100/8 as activity, error line, distance 1.5·radii + 1000, no random draw, building order, tree") {
    ManeuverProbe p;
    std::vector<std::string> log;
    uint32_t f = 0x400u | 0x40u;
    RulePtr root = face_and_shoot_process_rules(p.rules(), f, 0x100, log);
    CHECK(root != nullptr && f == (0x400u | 0x100u));
    CHECK((log == std::vector<std::string>{"  Loading FaceAndShootProcess"}));
    CHECK(p.waits.empty());
    CHECK(p.buzz_d == 300.0 * 1.5 + 1000.0);
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RUpdateShipCoords", "RStopAndFace", "MakeEnemyProcess", "GoToRedAlertProcess"}));
    CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}));
    CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "GoToRedAlertProcess");
    const RuleNode& s2 = *root->child[1];
    CHECK(s2.kind == RuleNode::Kind::Sequential && s2.child[0]->name == "MakeEnemyProcess");
    const RuleNode& v = *s2.child[1];
    CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RStopAndFace");
    const RuleNode& w = *v.child[1];
    CHECK(w.kind == RuleNode::Kind::Disabling && w.child[0]->name == "RUpdateShipCoords" && w.child[1]->name == "RShootAtEnemies");

    ManeuverProbe q;
    std::vector<std::string> log2;
    uint32_t g = 0x100u;
    CHECK(face_and_shoot_process_rules(q.rules(), g, 8, log2) != nullptr && g == 8u);
    ManeuverProbe r;
    std::vector<std::string> log3;
    uint32_t k = 0x40u;
    CHECK(face_and_shoot_process_rules(r.rules(), k, 0x20, log3) != nullptr && k == 0x40u);   // 0x49a9ef: error, construction carries on
    CHECK((log3 == std::vector<std::string>{"Error in FaceAndShootProcess - unknown plan flag passed.", "  Loading FaceAndShootProcess"}));
}

TEST("SpinAndShootProcess 0x49c310: log, no flag, no RUpdateShipCoords, building order, tree") {
    ManeuverProbe p;
    std::vector<std::string> log;
    RulePtr root = spin_and_shoot_rules(p.rules(), log);
    CHECK(root != nullptr);
    CHECK((log == std::vector<std::string>{"  Loading SpinAndShootProcess"}));
    CHECK(p.waits.empty() && p.outs.empty());
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RSpinAt", "MakeEnemyProcess", "GoToRedAlertProcess"}));
    CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "GoToRedAlertProcess");
    const RuleNode& s2 = *root->child[1];
    CHECK(s2.kind == RuleNode::Kind::Sequential && s2.child[0]->name == "MakeEnemyProcess");
    const RuleNode& v = *s2.child[1];
    CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RSpinAt" && v.child[1]->name == "RShootAtEnemies");
    ManeuverRules m = p.rules();
    m.spin_at = nullptr;
    std::vector<std::string> log2;
    CHECK(spin_and_shoot_rules(m, log2) == nullptr);
    CHECK((log2 == std::vector<std::string>{"not implemented: setup SpinAndShootProcess 0x49c310 (rule factory missing)"}));
}

TEST("FollowAndShoot 0x49e160: values D = 2·radii, R = target·0.25, v = vmax·0.02/0.04, no log, building order, tree") {
    ManeuverProbe p;
    std::vector<std::string> log;
    RulePtr root = follow_and_shoot_rules(p.rules(), log);
    CHECK(root != nullptr);
    CHECK(log.empty());
    CHECK((p.behind == std::vector<double>{600.0, 25.0, 250.0 * 0.02, 250.0 * 0.04}));
    CHECK((p.made == std::vector<std::string>{"RShootAtEnemies", "RUpdateShipCoords", "RFlyToPointBehind", "GoToRedAlertProcess"}));
    CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}) && (p.outs[0]->pos == Vec3{0, 0, 0}));
    CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "GoToRedAlertProcess");
    const RuleNode& v = *root->child[1];
    CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RFlyToPointBehind");
    CHECK(v.child[1]->kind == RuleNode::Kind::Disabling && v.child[1]->child[0]->name == "RUpdateShipCoords" &&
          v.child[1]->child[1]->name == "RShootAtEnemies");
    ManeuverRules m = p.rules();
    m.target_radius = nullptr;
    std::vector<std::string> log2;
    CHECK(follow_and_shoot_rules(m, log2) == nullptr);
    CHECK((log2 == std::vector<std::string>{"not implemented: setup FollowAndShoot 0x49e160 (rule factory missing)"}));
}

TEST("FaceAndShoot 0x49af40: log, waiting time ran2·4 + 3, distance 1.5·radii + 1000, building order, tree, both leaves") {
    ManeuverProbe p;
    Ran2 rng, ref;
    const double t = ref.next(0) * 4.0 + 3.0;
    std::vector<std::string> log;
    RulePtr root = face_and_shoot_rules(p.rules(), rng, log);
    CHECK(root != nullptr);
    CHECK((log == std::vector<std::string>{"  Loading FaceAndShootProcess2"}));
    CHECK((p.waits == std::vector<double>{t}));
    CHECK(p.buzz_d == 300.0 * 1.5 + 1000.0);
    CHECK((p.made == std::vector<std::string>{"RWaitNSeconds", "RShootAtEnemies", "RUpdateShipCoords", "RStopAndFace",
                                              "SetFacingAndShootingFlagProcess", "MakeEnemyProcess", "GoToRedAlertProcess"}));
    CHECK(p.outs.size() == 2 && p.outs[0] == p.outs[1] && (p.outs[0]->dir == Vec3{0, 0, 1}));
    CHECK(root->kind == RuleNode::Kind::Sequential && root->child[0]->name == "GoToRedAlertProcess");
    const RuleNode& s2 = *root->child[1];
    CHECK(s2.kind == RuleNode::Kind::Sequential && s2.child[0]->name == "MakeEnemyProcess");
    const RuleNode& s3 = *s2.child[1];
    CHECK(s3.kind == RuleNode::Kind::Sequential && s3.child[0]->name == "SetFacingAndShootingFlagProcess");
    const RuleNode& v = *s3.child[1];
    CHECK(v.kind == RuleNode::Kind::Disabling && v.child[0]->name == "RStopAndFace" &&
          v.child[1]->child[0]->name == "RUpdateShipCoords");
    const RuleNode& x = *v.child[1]->child[1];
    CHECK(x.kind == RuleNode::Kind::Disabling && x.child[0]->name == "RShootAtEnemies" && x.child[1]->name == "RWaitNSeconds");

    ManeuverProbe q;
    AttackPlanHooks h;
    h.maneuvers = [&q] { return q.rules(); };
    PlanPtr pr = build_attack_root(h);
    int found = 0;
    std::function<void(const PlanNode&)> walk = [&](const PlanNode& n) {
        if (n.name == "FaceAndShootPlan") {
            ++found;
            Ran2 r2;
            PlanAgent ag;
            ag.rng = &r2;
            CHECK(n.build(ag, const_cast<PlanNode&>(n)) != nullptr && ag.log.size() == 1);
        }
        for (auto& c : n.children) walk(*c);
    };
    walk(*pr);
    CHECK(found >= 2);   // PRoot (flag 0x100) and SlugOrStrafe (flag 8)
}

TEST("Intermediate constructions 0x48a4b0/0x49fe40/0x48a0f0/0x4895c0: sub target = constructor name, flag rules, no gap any more") {
    ManeuverProbe q;
    std::vector<std::string> preferred;
    AttackPlanHooks h;
    h.maneuvers = [&q] { return q.rules(); };
    h.set_preferred_target = [&preferred](const std::string& s) { preferred.push_back(s); };
    PlanPtr pr = build_attack_root(h);
    std::map<std::string, std::vector<std::string>> logs;
    std::map<std::string, std::string> rules;
    std::set<const PlanNode*> seen;
    std::function<void(const PlanNode&, const std::string&)> walk = [&](const PlanNode& n, const std::string& parent) {
        if (!seen.insert(&n).second) return;
        if (n.build && n.type != PlanNode::Type::Leaf) {
            Ran2 r2;
            PlanAgent ag;
            ag.rng = &r2;
            RulePtr r = n.build(ag, const_cast<PlanNode&>(n));
            const std::string key = parent + "/" + n.name;
            logs[key] = ag.log;
            rules[key] = r ? r->name : "";
        }
        for (auto& c : n.children) walk(*c, n.name);
    };
    walk(*pr, "");
    CHECK((rules["PRoot/Target"] == "SetAttackingFlagProcess" && logs["PRoot/Target"].empty()));
    CHECK((rules["PRoot/Evade"] == "SetFleeingFlagProcess" && logs["PRoot/Evade"].empty()));
    CHECK((rules["PRoot/TractorFightTarget"] == "SetFightingTractoringFlagProcess" &&
           logs["PRoot/TractorFightTarget"] == std::vector<std::string>{"  loading TractorFightProcess"}));
    CHECK(rules["Target/TargetEngineering"].empty() && rules["TractorFightTarget/TargetHull"].empty());
    // built exactly once per node: 9 below Target, 4 below TractorFightTarget (with "TF" as in the constructor argument).
    std::set<std::string> got(preferred.begin(), preferred.end());
    CHECK(preferred.size() == 13);
    CHECK((got == std::set<std::string>{"Photons", "Phasers", "Warp", "Impulse", "Sensors", "Engineering", "Tractor", "Hull", "Cloak",
                                        "TFPhotons", "TFPhasers", "TFTractor", "TFHull"}));
    for (const auto& [k, l] : logs)
        for (const auto& line : l) CHECK(line.rfind("not implemented: setup", 0) != 0);
}

TEST("Root construction 0x4886d0: PRoot+0x48 (15 characters, 0x4a6160) sets bit 0x400 and the preferred sub target, empty nothing") {
    PlanAgent a;
    a.set_plan(build_attack_root({}, "Klingon Bird of Prey 2"));   // Ship name of the tug (MonitorTarget 0x4fe41b)
    CHECK((a.flags & agent_flag::kPreferredTarget) != 0);          // 0x48888f
    CHECK(a.preferred == "Klingon Bird of");                        // 15 characters
    bool set = false, chosen = false;
    for (const auto& l : a.log) {
        set |= l.find("Setting preferred target to Klingon Bird of") == 0;   // 0x5cbec4
        chosen |= l.find("node->GetChosenTarget() Klingon Bird of") == 0;    // 0x5cb170, after 0x4aa5b0
    }
    CHECK(set && chosen);
    PlanAgent b;
    b.set_plan(build_attack_root({}));
    CHECK(b.flags == 0 && b.preferred.empty());
}
