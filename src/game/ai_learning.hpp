#pragma once
// Learning system of the ship AI: weights from ships\<ID>\<ID><opponent>.lrn, utility of a plan, learning step.
#include "game/flight.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfa::game {

// .lrn (0x477a00): big-endian, int16 signature 0x65, then records int16 plan id (0..255), int16 n1, n1 × float32 (reward),
// int16 n2, n2 × float32 (damage). Values clamped to ±1000 (bit comparison as in the original), stored as double.
struct LearnData {
    std::array<std::vector<double>, 256> reward, harm;   // +0x38 / +0x3c per plan id
};
// nullopt: wrong signature or file too short for the signature (the original discards the file). Invalid ids are skipped.
std::optional<LearnData> parse_lrn(const std::string& bytes);

// Utility of a plan (0x4761d0 → 0x4772e0). AI level 0 (difficulty "Novice", 0x474d70, 0x5c9cbc) → 1.0 (0x5a6610).
// Otherwise estimate reward · w_reward − estimate damage · w_harm. The pair is at agent +0xc/+0x14 and is the
// Personality of the .SHP (reward seeking, damage avoidance; 0x4ac570 → 0x474e10, clamped to 0..1).
double ai_plan_utility(int ai_level, double reward_est, double harm_est, double w_reward, double w_harm);

// Learning step per weight (0x477370): error = observed − old estimate + new estimate; Δ = alpha · error · feature,
// clamped to ±L with L = max(0.2 · w, 0.2) (0x5a6638; not the absolute value); w += Δ.
double ai_td_error(double observed, double old_est, double new_est);
double ai_weight_step(double w, double alpha, double error, double feature);

// Position features 10–16 of FncTarget (0x488c70). own = position of the own ship (node+0xbc, float), enemy = position of the opponent
// (node+0xbc, float), track_pos/track_rot = detection record of the own agent for the opponent (0x4aaa70: +0x48 through 0x4a2620,
// +0xa8 through 0x4af800). u = normalised(own − track_pos) (0x470cd0, 0x478280: length 0 stays a zero vector).
//   [0] 0x4cad50 u · column 2   [1] 0x4cb160 u · −column 2 (0x47e0f0)   [2] 0x4cb530 u · column 1   [3] 0x4cb940 u · −column 1
//   [4] 0x4cbd10 u · column 0   [5] 0x4cc120 u · −column 0   each < 0 → 0 ([0x5a7380]); sum u0·d0 + (u1·d1 + u2·d2).
//   [6] 0x4cc4f0 ln |own − enemy| (true positions, no detection record); length 0 → −1e30 ([0x5a7410]).
std::array<double, 7> target_geometry_features(const Vec3& own, const Vec3& enemy, const Vec3& track_pos, const Mat3& track_rot);

// Feature from the health +0x3c of a resource (0x488b20): resource missing (0x512630 returns 0) → 0; bit pattern negative
// (> 0x80000000, −0 stays −0) → 0; above 1.5 ([0x5a69c8]) → 1.5; otherwise the health.
double health_feature(bool present, float health);

// Waiting time of the banks (0x4fd810 phasers through ship+0x12c, 0x4fd890 torpedoes through ship+0x130). rest per bank from 0x4fd970/0x4fda50:
// −1 = no bank resource, destroyed (0x400) or off (without bit 2); 0 = ready; > 0 = ceil(remaining time +0x94 in ms, 0x598af0).
// One ready bank → 0; otherwise the smallest positive remaining time; none → 1000 (0x3e8).
int bank_wait(const std::vector<int>& rest);

// Features of FncTarget (0x488c70; order of the calls 0x488cb0–0x488f0f):
//   0–4 health_feature of primary weapon (name ship+0x118), secondary weapon (ship+0x14c), "Shields", "Impulse", "Life Support"
//       of the own ship (agent+0x50); 5–9 the same for the opponent (agent+0x54) with its names.
//   10–16 target_geometry_features.
//   17 ln(1 + bank_wait(phasers) · dt), 18 ln(1 + bank_wait(torpedoes) · dt); dt = frame time ms · 0.001 (0x4a9b60, [0x5a6e38];
//       dt ≤ 0 → last valid value [0x5cbea8] and "WARNING: dt <= 0!").
struct FncTargetInput {
    std::array<double, 10> health{};
    std::array<double, 7> geometry{};
    int phaser_wait = 0, torpedo_wait = 0;
    double dt = 0;
};
std::array<double, 19> fnc_target_features(const FncTargetInput& in);
// Sum Σ w[i] · f[i] in call order (0x488b20/0x488c00, start 0 [0x5a69c0]). The original allocates n1 = n2 = 19 weights
// (0x489401/0x48940e → 0x476fb0, missing ones filled with 0 from the .lrn, 0x47713f). Fewer than 19 → "Wrong # params for
// FncTarget" and missing weights as 0 (the original would read behind the array; does not happen with 19).
double fnc_target_sum(const std::vector<double>& weights, const std::array<double, 19>& f, std::vector<std::string>* log = nullptr);

// AttackApprFnc 0x489050 (utility of the attack points A0–A13, 23 weights from 0x489160). Count ≠ 23 → "Invalid #parameters for
// AttackApprFnc %d" with the point index (node+0x48) and 0 ([0x5a69c0]). Otherwise FncTarget 0x488c70 over the first 19 weights, then
// + w[17]·a[0] + w[18]·a[1] + w[19]·a[2] + w[20]·a[3] in this order (0x4890ba–0x48912c). So the weights 17/18 count
// twice (FncTarget uses them for the bank waiting times, 0x488c00 writes slot 17/18, 0x489050 overwrites it); 21/22 stay
// unused. Taken over as in the original. Between FncTarget and the sum 0x488f60 reports every feature > 1000 ([0x5a69d8]) as
// "shields|phasers|photons|targets high (%f) on %s" (0x5cb25c/0x5cb240/0x5cb224/0x5cb208, %s = target ship).
double attack_appr_sum(const std::vector<double>& weights, const std::array<double, 19>& f, const std::array<double, 4>& a, int site,
                       const std::string& target_name, std::vector<std::string>* log = nullptr);
// 0x4fab50: mean of shield segment +0x3c (float) over the subtargets of the point with a segment (+0x18 ≥ 0, ship+0x39c[…] ≠ 0); none → 0.
double attack_shield_feature(const std::vector<float>& seg_health);
// 0x4fabc0 (phasers: list lengths +0x30, +0x40, damage ship+0x134) or 0x4fac00 (torpedoes: +0x38, +0x48, ship+0x168):
// ln(1 + 0.5 · n_a · n_b) · damage (uint16, 0x51a730 = atoi of the .SHP line).
double attack_weapon_feature(int n_a, int n_b, int damage);
// 0x4fac40 per subtarget in list order: w = agent+0xdc→+4[entry+0xc]; same name as agent+0xcc (0x598a60) → w · 2.0
// ([0x5a79f8]); 0 < state h (0x4f9740) < 1 → w · ((|h − 0.5| · −2 + 1) · 0.2 + 1). Result best + 0.6 ([0x5a7a98]) · second best;
// replaced only by a strictly larger value (0x4fad06/0x4fad37), both start at 0.
struct AttackSubInput {
    double slot_weight = 0;
    bool preferred = false;
    double health = 0;
};
double attack_subtarget_feature(const std::vector<AttackSubInput>& subs);

// Key of the learning file (0x488ad0): strncpy(buffer [ebp-0x20], ship+0x6c of the own ship, 4), then from strlen(own name) on
// strncpy(ship+0x6c of the opponent, 5). ship+0x6c is the name of the .SHP without extension (0x515102, e.g. "KLDA" in folder KLID).
// An own name of more than 4 characters would leave bytes from 4 on unset → nullopt (all .SHP files of the CD have ≤ 4 characters).
std::optional<std::string> lrn_key(const std::string& own_file, const std::string& enemy_file);
// Weights of a LearningInfo (0x4780c0 → +0x38/+0x3c[id] with count +0x30/+0x34[id]; 0x476fb0 copies up to n and fills
// with 0, 0x47710b–0x47714d or 0x4771a0–0x4771e0). The original copies more than n weights beyond the array; only the
// first n are read, hence cut off here. Without a file (0x477a00 returns 0) all counts are 0 → n zeros.
std::vector<double> lrn_weights(const LearnData* d, int id, bool harm, size_t n);
// Personality weight (0x4acb02 → 0x474e10): float of the .SHP (ship+0x414/+0x418, sscanf "%f %f %f" 0x5182c0) clamped to 0..1.
double personality_weight(double shp_value);

// AI level from the difficulty (0x46c150, flag 0x200 Novice / 0x400 Cadet / 0x800 Graduate): 0x400 → 1, 0x800 → 2, otherwise 0.
int ai_level_from_difficulty(uint32_t flags);

} // namespace sfa::game
