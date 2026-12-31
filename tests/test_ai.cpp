#include "data/shipdef.hpp"
#include "game/ai_conditions.hpp"
#include "game/ai_learning.hpp"
#include "game/ai_steer.hpp"
#include "test.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <set>
#include <map>
#include <strings.h>
#include <algorithm>

using namespace sfa::game;
namespace fs = std::filesystem;

TEST("AI condition: postfix as ROMH.SHP, evaluation with short circuit (0x4c6040, 0x4c5b70)") {
    const std::vector<std::string> lines = {"begin", "Disruptors <= 0.50", "Plasma <  0.25", "and", "Hull_Body <= 0.50",
                                            "Engineering < 0.50", "or", "or", "end"};
    std::vector<std::string> err;
    const auto c = parse_ai_condition(lines, [](const std::string& n) -> std::optional<bool> {
        if (n == "Engineering") return true;
        if (n == "Disruptors" || n == "Plasma" || n == "Hull Body") return false;
        return std::nullopt; }, &err);
    CHECK(err.empty() && c.root >= 0);
    CHECK(c.nodes[size_t(c.root)].is_or && !c.nodes[size_t(c.root)].leaf);
    double dis = 1, pla = 1, hull = 1, eng = 1;
    auto val = [&](const AiCondition::Node& n) -> std::optional<double> {
        if (n.name == "Disruptors") return dis;
        if (n.name == "Plasma") return pla;
        if (n.name == "Hull Body") return hull;
        if (n.name == "Engineering") return eng;
        return std::nullopt; };
    CHECK(!eval_ai_condition(c, val));
    dis = 0.5; CHECK(!eval_ai_condition(c, val));             // and: plasma still missing
    pla = 0.2; CHECK(eval_ai_condition(c, val));
    dis = pla = 1; hull = 0.5; CHECK(eval_ai_condition(c, val));  // <= includes 0.5
    hull = 1; eng = 0.5; CHECK(!eval_ai_condition(c, val));        // < excludes 0.5
}

TEST("AI condition: error cases as in the original") {
    std::vector<std::string> err;
    auto any = [](const std::string&) -> std::optional<bool> { return false; };
    auto c = parse_ai_condition({"begin", "A <= 0.5", "B >= 0.5", "end"}, any, &err);
    CHECK(c.root == -1 && err.size() == 1);                   // > 1 entry at the end
    err.clear();
    c = parse_ai_condition({"begin", "A ~ 0.5", "end"}, any, &err);
    CHECK(c.root == -1 && err.size() == 2);                   // unknown op, then stack empty
    err.clear();
    c = parse_ai_condition({"begin", "A <= 0.5", "or", "end"}, any, &err);
    CHECK(c.root >= 0 && err.size() == 1);                    // or with one entry: message, leaf stays
    CHECK(!eval_ai_condition(AiCondition{}, [](const AiCondition::Node&) -> std::optional<double> { return 1.0; }));
}

TEST("AI condition: all FleeWhen/AttackWhen of the ships without errors (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int ships = 0, conds = 0;
    std::vector<std::string> bad;
    for (const auto& dir : fs::directory_iterator(root)) {
        if (!dir.is_directory()) continue;
        for (const auto& f : fs::directory_iterator(dir.path())) {
            if (f.path().extension() != ".SHP") continue;
            std::ifstream in(f.path(), std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            sfa::data::ShipDef d;
            try { d = sfa::data::parse_shipdef(ss.str(), f.path().stem().string()); } catch (...) { continue; }
            ++ships;
            auto kind = [&](const std::string& n) -> std::optional<bool> {
                for (const auto& r : d.resources) if (strcasecmp(r.name.c_str(), n.c_str()) == 0) return false;
                for (const auto& s : d.systems) if (strcasecmp(s.name.c_str(), n.c_str()) == 0) return true;
                return std::nullopt; };
            for (const auto* lines : {&d.flee_when, &d.attack_when}) {
                if (lines->empty()) continue;
                std::vector<std::string> err;
                const auto c = parse_ai_condition(*lines, kind, &err);
                ++conds;
                if (!err.empty() || c.root < 0) bad.push_back(f.path().filename().string() + ": " + (err.empty() ? "empty" : err[0]));
            }
        }
    }
    for (const auto& b : bad) std::printf("    %s\n", b.c_str());
    CHECK(ships > 50 && conds > 50);
    CHECK(bad.empty());
}

TEST("FncTarget-Lagemerkmale 10–16 (0x4cad50 … 0x4cc4f0)") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    // own ship 10 in front of the enemy (+z): feature 10 (u · column 2) = 1, feature 11 = 0 (limited negatively), rest 0, ln 10
    auto f = target_geometry_features({0, 0, 10}, {0, 0, 0}, {0, 0, 0}, id);
    CHECK(f[0] == 1.0 && f[1] == 0.0 && f[2] == 0.0 && f[3] == 0.0 && f[4] == 0.0 && f[5] == 0.0);
    CHECK(std::fabs(f[6] - std::log(10.0)) < 1e-15);
    // behind (−z), below (−y), left (−x): the negated feature each
    f = target_geometry_features({0, 0, -3}, {0, 0, 0}, {0, 0, 0}, id); CHECK(f[0] == 0.0 && f[1] == 1.0);
    f = target_geometry_features({0, -3, 0}, {0, 0, 0}, {0, 0, 0}, id); CHECK(f[2] == 0.0 && f[3] == 1.0);
    f = target_geometry_features({-3, 0, 0}, {0, 0, 0}, {0, 0, 0}, id); CHECK(f[4] == 0.0 && f[5] == 1.0);
    // column choice: rotation with column 2 = (1, 0, 0) → own ship at +x lies "in front"
    const Mat3 r{0, 0, 1, 0, 1, 0, -1, 0, 0};
    f = target_geometry_features({5, 0, 0}, {0, 0, 0}, {0, 0, 0}, r); CHECK(f[0] == 1.0 && f[4] == 0.0 && f[5] == 0.0);
    f = target_geometry_features({0, 0, 5}, {0, 0, 0}, {0, 0, 0}, r); CHECK(f[0] == 0.0 && f[5] == 1.0);   // column 0 = (0, 0, −1)
    // sensor position instead of the true position for 10–15; 16 takes the true position: same position → −1e30 (0x5a7410), u = 0 → all 0
    f = target_geometry_features({1, 2, 3}, {1, 2, 3}, {1, 2, 3}, id);
    CHECK(f[0] == 0.0 && f[1] == 0.0 && f[6] == -1e30);
}

TEST("FncTarget features and sum (0x488c70, 0x488b20, 0x4fd810)") {
    // 0x488b20: missing → 0, negative → 0, −0 stays, above 1.5 → 1.5
    CHECK(health_feature(false, 0.7f) == 0.0 && health_feature(true, -0.25f) == 0.0 && health_feature(true, 2.0f) == 1.5);
    CHECK(health_feature(true, 0.5f) == 0.5 && std::signbit(health_feature(true, -0.0f)));
    // 0x4fd810: ready bank → 0; otherwise smallest positive remaining time; only unusable or no banks → 1000
    CHECK(bank_wait({300, 0, 50}) == 0 && bank_wait({300, -1, 50}) == 50 && bank_wait({-1, -1}) == 1000 && bank_wait({}) == 1000);
    FncTargetInput in;
    for (size_t k = 0; k < 10; ++k) in.health[k] = 0.1 * double(k);
    in.geometry = {1, 0, 0, 0, 0, 0, std::log(10.0)};
    in.phaser_wait = 1000; in.torpedo_wait = 0; in.dt = 0.05;
    const auto f = fnc_target_features(in);
    CHECK(f[3] == in.health[3] && f[9] == in.health[9] && f[10] == 1.0 && f[16] == std::log(10.0));
    CHECK(f[17] == std::log(51.0) && f[18] == 0.0);   // ln(1 + 1000 · 0,05), ln(1 + 0)
    std::vector<double> w(19, 0.0);
    w[10] = 2.0; w[17] = 1.0;
    CHECK(fnc_target_sum(w, f) == 2.0 + std::log(51.0));
    std::vector<std::string> log;
    CHECK(fnc_target_sum({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3.0}, f, &log) == 3.0);
    CHECK(log.size() == 1 && log[0] == "Wrong # params for FncTarget (11)");
}

TEST("AI learning: .lrn reader, utility and learning step (0x477a00, 0x4772e0, 0x477370)") {
    std::string b = {0x00, 0x65,  0x00, 0x05,  0x00, 0x01, 0x3f, char(0x80), 0x00, 0x00,   // id 5: reward [1,0]
                     0x00, 0x02, char(0xc5), 0x00, 0x00, 0x00, 0x45, 0x00, 0x00, 0x00};   // damage [−2048 → −1000, 2048 → 1000]
    auto d = parse_lrn(b);
    CHECK(d && d->reward[5].size() == 1 && d->reward[5][0] == 1.0);
    CHECK(d->harm[5].size() == 2 && d->harm[5][0] == -1000.0 && d->harm[5][1] == 1000.0);
    CHECK(!parse_lrn(std::string{0x00, 0x66}));
    CHECK(ai_plan_utility(0, 5, 1, 1, 1) == 1.0);           // novice: all plans equal
    CHECK(ai_plan_utility(2, 5, 1, 0.5, 2) == 0.5);         // 5 · 0,5 − 1 · 2
    CHECK(ai_level_from_difficulty(0x200) == 0 && ai_level_from_difficulty(0x400) == 1 && ai_level_from_difficulty(0x800) == 2);
    CHECK(ai_td_error(1.0, 0.5, 0.25) == 0.75);
    CHECK(ai_weight_step(1.0, 0.1, 1.0, 1.0) == 1.1);       // Δ 0,1 < L 0,2
    CHECK(ai_weight_step(1.0, 1.0, 1.0, 1.0) == 1.2);       // limited to 0.2 · 1
    CHECK(ai_weight_step(10.0, 1.0, -50.0, 1.0) == 8.0);    // L = 2
    CHECK(ai_weight_step(-10.0, 1.0, -50.0, 1.0) == -10.2); // negatives w: L = 0,2
}

TEST("Learning key, weights and personality (0x488ad0, 0x476fb0, 0x474e10)") {
    // 0x488ad0: own .SHP name (4) + enemy (5); beyond 4 own characters unset bytes
    CHECK(lrn_key("KLDA", "ENT") == std::optional<std::string>("KLDAENT") && lrn_key("MCN", "GRIS") == std::optional<std::string>("MCNGRIS"));
    CHECK(lrn_key("AVEN", "FSTAXY") == std::optional<std::string>("AVENFSTAX") && !lrn_key("ABCDE", "ENT"));
    // 0x476fb0: copied to n, rest 0; without a file n zeros
    LearnData d;
    d.reward[7] = {1.5, 2.5};
    d.harm[7] = std::vector<double>(25, 3.0);
    const auto r = lrn_weights(&d, 7, false, 19), h = lrn_weights(&d, 7, true, 19), none = lrn_weights(nullptr, 7, false, 19);
    CHECK(r.size() == 19 && r[0] == 1.5 && r[1] == 2.5 && r[2] == 0.0 && r[18] == 0.0);
    CHECK(h.size() == 19 && h[18] == 3.0 && none == std::vector<double>(19, 0.0) && lrn_weights(&d, 8, false, 19)[0] == 0.0);
    // 0x474e10: limited to 0..1, value as float of the .SHP
    CHECK(personality_weight(-0.1) == 0.0 && personality_weight(1.2) == 1.0 && personality_weight(0.7) == double(0.7f));
    CHECK(personality_weight(std::nan("")) == 1.0);   // unordered: first check carries on, second sets 1
}

TEST("Learning key: every .lrn of the CD follows from two .SHP names (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    std::map<std::string, std::vector<std::string>> stems;   // folder → .SHP names
    std::set<std::string> all;
    for (const auto& dir : fs::directory_iterator(root))
        if (dir.is_directory())
            for (const auto& f : fs::directory_iterator(dir.path()))
                if (f.path().extension() == ".SHP") { stems[dir.path().filename().string()].push_back(f.path().stem().string()); all.insert(f.path().stem().string()); }
    int files = 0, matched = 0;
    for (const auto& dir : fs::directory_iterator(root)) {
        if (!dir.is_directory()) continue;
        for (const auto& f : fs::directory_iterator(dir.path())) {
            if (f.path().extension() != ".LRN") continue;
            ++files;
            const std::string n = f.path().stem().string();
            bool ok = false;
            for (const auto& own : stems[dir.path().filename().string()])
                for (const auto& enemy : all)
                    if (lrn_key(own, enemy) == n) ok = true;
            if (ok) ++matched;
        }
    }
    CHECK(files == 49 && matched == 49);
}

TEST("AI learning: all .lrn of the CD readable (only with game data)") {
    const fs::path root = "gamefiles/cd1-data/SHIPS";
    if (!fs::exists(root)) throw test::Skipped{"no game data"};
    int files = 0, ok = 0;
    for (const auto& dir : fs::directory_iterator(root)) {
        if (!dir.is_directory()) continue;
        for (const auto& f : fs::directory_iterator(dir.path())) {
            if (f.path().extension() != ".LRN") continue;
            std::ifstream in(f.path(), std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            ++files;
            if (parse_lrn(ss.str())) ++ok;
        }
    }
    CHECK(files == 49 && ok == 49);
    std::ifstream in(root / "ENT" / "ENTROMH.LRN", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const auto d = parse_lrn(ss.str());
    CHECK(d && d->reward[5].size() == 19 && d->harm[194].size() == 19);
    CHECK(std::fabs(d->reward[5][0] - 0.012687914073467255) < 1e-12);
}

TEST("AttackApprFnc 0x489050: 23 weights, FncTarget + w17..w20 · point features, messages above 1000") {
    std::array<double, 19> f{};
    f[0] = 1.0; f[17] = 2.0; f[18] = 3.0;
    std::vector<double> w(23, 0.0);
    w[0] = 10.0; w[17] = 100.0; w[18] = 1000.0; w[19] = 7.0; w[20] = 0.5; w[21] = 1e6; w[22] = 1e6;
    const std::array<double, 4> a{0.25, 0.5, 2.0, 1500.0};
    std::vector<std::string> log;
    // FncTarget: 10·1 + 100·2 + 1000·3 = 3210; then 100·0.25 + 1000·0.5 + 7·2 + 0.5·1500 = 1289 (w17/w18 twice, w21/w22 never)
    CHECK(attack_appr_sum(w, f, a, 3, "KLDA", &log) == 3210.0 + 1289.0);
    CHECK(log.size() == 1 && log[0] == "targets high (1500.000000) on KLDA");
    log.clear();
    CHECK(attack_appr_sum(std::vector<double>(19, 1.0), f, a, 3, "KLDA", &log) == 0.0);
    CHECK(log.size() == 1 && log[0] == "Invalid #parameters for AttackApprFnc 3");
    log.clear();
    attack_appr_sum(w, f, {1000.0, 1000.5, 0, 0}, 0, "X", &log);   // exactly 1000 does not report (fcom, test ah,0x41)
    CHECK(log.size() == 1 && log[0] == "phasers high (1000.500000) on X");
}

TEST("attack point features 0x4fab50/0x4fabc0/0x4fac00/0x4fac40") {
    CHECK(attack_shield_feature({}) == 0.0);
    CHECK(attack_shield_feature({0.5f, 1.0f, 0.0f}) == 0.5);
    CHECK(attack_weapon_feature(0, 5, 10) == 0.0);                     // .atk points: lengths 0
    CHECK(attack_weapon_feature(2, 3, 10) == std::log(4.0) * 10.0);    // ln(1 + 0,5·2·3)·10
    CHECK(attack_subtarget_feature({}) == 0.0);
    CHECK(attack_subtarget_feature({{3.0, false, 0.0}, {2.1, false, 1.0}}) == 3.0 + 0.6 * 2.1);
    CHECK(attack_subtarget_feature({{1.0, true, 0.0}, {1.5, false, 0.0}}) == 2.0 + 0.6 * 1.5);   // preferred · 2
    CHECK(std::fabs(attack_subtarget_feature({{1.0, false, 0.5}}) - 1.2) < 1e-12);         // centre: · 1.2
    CHECK(std::fabs(attack_subtarget_feature({{1.0, false, 0.25}}) - 1.1) < 1e-12);
    CHECK(attack_subtarget_feature({{2.0, false, 0.0}, {2.0, false, 0.0}, {1.0, false, 0.0}}) == 2.0 + 0.6 * 2.0);   // a tie replaces place 2 only
    CHECK(attack_subtarget_feature({{-1.0, false, 0.0}}) == 0.0);      // both start at 0
}

TEST("Formation commands 0x4ab2e0/0x481040: name → short form and offset per short form") {
    CHECK(std::string(follow_pattern_location("fptl")) == "tl");
    CHECK(std::string(follow_pattern_location("fpr")) == "r");
    CHECK(std::string(follow_pattern_location("fpbra")) == "bra");
    CHECK(follow_pattern_location("fp") == nullptr && follow_pattern_location("fpx") == nullptr && follow_pattern_location("tl") == nullptr);
    CHECK(follow_pattern_location("follow") == nullptr);
    const double d = 300.0;
    auto eq = [](const Vec3& a, double x, double y, double z) { return std::fabs(a[0] - x) < 1e-12 && std::fabs(a[1] - y) < 1e-12 && std::fabs(a[2] - z) < 1e-12; };
    CHECK(eq(follow_pattern_offset("tl", d), -d, d, 0));
    CHECK(eq(follow_pattern_offset("br", d), d, -d, 0));
    CHECK(eq(follow_pattern_offset("tlf", d), -0.7 * d, 0.7 * d, 2 * d));
    CHECK(eq(follow_pattern_offset("bf", d), 0, -d, 2 * d));
    CHECK(eq(follow_pattern_offset("brf", d), 0.7 * d, -0.7 * d, 2 * d));
    CHECK(eq(follow_pattern_offset("tla", d), -d, d, -2 * d));
    CHECK(eq(follow_pattern_offset("ra", d), d, 0, -2 * d));
    CHECK(eq(follow_pattern_offset("bra", d), d, -d, -2 * d));
    CHECK(eq(follow_pattern_offset("zz", d), 0, 0, 0));   // 0x48158f
}
TEST("RFollowPattern 0x4d7920: straight to the formation point, blend into the target direction, tangent and Thales circle") {
    const Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const Vec3 t0{0, 0, 0}, off{0, 0, 100};   // P = (0, 0, 100), L1 = 100
    auto arc = [](double d) { return std::min(50.0, d * 0.5); };
    auto len = [](const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const double dt = 0.05, vmax = 50.0, acc = 20.0;
    // straight (0x4d9681): own ship ahead of P in direction ê, x = 0x47b610(−400, dt, 0, vmax, acc·0.5), position E + b·(x + 400), direction b
    {
        const FollowPatternStep st = follow_pattern_step({0, 0, 500}, 10.0, t0, id, off, dt, vmax, acc, arc);
        double x = 0.0;
        profile_position(x, -400.0, dt, 0.0, vmax, acc * 0.5);
        CHECK(st.status == 3);
        CHECK(st.dir[0] == 0 && st.dir[1] == 0 && st.dir[2] == -1.0);
        CHECK(std::fabs(st.pos[2] - (500.0 - (x + 400.0))) < 1e-9 && st.pos[0] == 0 && st.pos[1] == 0);
    }
    // 0x4d97c2: |E − P| = 0.1 < 0.05 · R = 0.5 → direction = column 2 of the target rotation
    {
        const Mat3 m{0, 0, 1, 0, 1, 0, -1, 0, 0};   // column 2 = (1, 0, 0)
        const FollowPatternStep st = follow_pattern_step({100.1, 0, 0}, 10.0, t0, m, off, dt, vmax, acc, arc);   // P = M·(0,0,100) = (100,0,0)
        CHECK(st.dir[0] == 1.0 && st.dir[1] == 0 && st.dir[2] == 0);
    }
    // tangent (|T − E| = 500 > L1) and Thales circle (|T − E| = 36 < L1): direction normalised, hardly any way in the first step
    for (const Vec3 e : {Vec3{300, 0, -400}, Vec3{30, 0, -20}}) {
        const FollowPatternStep st = follow_pattern_step(e, 10.0, t0, id, off, dt, vmax, acc, arc);
        CHECK(std::fabs(len(st.dir) - 1.0) < 1e-9);
        CHECK(len(sub(st.pos, e)) < vmax * dt + 1e-6);
        CHECK(std::isfinite(st.pos[0]) && std::isfinite(st.pos[1]) && std::isfinite(st.pos[2]));
    }
}
