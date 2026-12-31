#include "game/ship_systems.hpp"
#include "test.hpp"

#include <cmath>

using namespace sfa::game;

TEST("Ship systems: effectiveness – linear up to 1, after that the curve of the original") {
    CHECK(efficiency_curve(0.5) == 0.5);
    CHECK(std::fabs(efficiency_curve(1.0) - 1.0) < 1e-12);
    CHECK(std::fabs(efficiency_curve(1.0001) - 1.0) < 1e-3);   // continuous at 1
    CHECK(std::fabs(efficiency_curve(3.0) - (std::sqrt(3300.0) + 190.0) * 0.005) < 1e-12);
    CHECK(efficiency_curve(6.0) > efficiency_curve(3.0));      // keeps growing, but slowly
    CHECK(std::fabs(resource_efficiency(1.0, 500, 500, true) - 1.0) < 1e-12);
    CHECK(std::fabs(resource_efficiency(0.5, 500, 500, true) - 0.5) < 1e-12);   // half health, same power
    CHECK(std::fabs(resource_efficiency(0.5, 500, 1000, true) - 1.0) < 1e-12);  // double power makes up for it
    CHECK(resource_efficiency(0.7, 0, 0, true) == 0.7);        // without demand only health and online count
    CHECK(resource_efficiency(0.7, 0, 0, false) == 0.0);
}

TEST("Ship systems: repair – 1 % per period = repair time / rate, never destroyed") {
    CHECK(repair_period_ms(5000, 1.0) == 5000);
    CHECK(repair_period_ms(5000, 2.0) == 2500);
    CHECK(repair_period_ms(5000, 0.0) < 0);                    // rate 0: no repair
    double last = 0, h = 0.5;
    CHECK(!repair_step(4999, 5000, 1.0, false, last, h) && h == 0.5);
    CHECK(repair_step(5000, 5000, 1.0, false, last, h) && std::fabs(h - 0.51) < 1e-12 && last == 5000);
    CHECK(!repair_step(9999, 5000, 1.0, false, last, h));
    CHECK(repair_step(10000, 5000, 2.0, false, last, h) && std::fabs(h - 0.52) < 1e-12);
    h = 0.999; last = 0;
    CHECK(repair_step(5000, 5000, 1.0, false, last, h) && h == 1.0);   // limited to 1
    h = 0.0; last = 0;
    CHECK(!repair_step(5000, 5000, 1.0, true, last, h) && h == 0.0);   // destroyed
}

TEST("Ship systems: alert lists lock resources that are listed for other levels only") {
    const AlertLists phasers{true, false, false};   // RedAlert: Phasers
    const AlertLists shields{true, true, false};    // RedAlert + YellowAlert: Shields
    const AlertLists none{};
    CHECK(alert_allows(phasers, Alert::Red) && !alert_allows(phasers, Alert::Yellow) && !alert_allows(phasers, Alert::Green));
    CHECK(alert_allows(shields, Alert::Red) && alert_allows(shields, Alert::Yellow) && !alert_allows(shields, Alert::Green));
    CHECK(alert_allows(none, Alert::Green) && alert_allows(none, Alert::Red));   // not listed: free
    CHECK(alert_switch(phasers, Alert::Red) == 1 && alert_switch(phasers, Alert::Yellow) == -1);   // level change toggles
    CHECK(alert_switch(shields, Alert::Yellow) == 1 && alert_switch(shields, Alert::Green) == -1);
    CHECK(alert_switch(none, Alert::Red) == 0);
}

static std::vector<DcSlot> slots(int n) { return std::vector<DcSlot>(size_t(n)); }

TEST("Damage control: slider position and time are reversible, top = shortest time") {
    DcSlot s;   // target time 5000: range 500 … 15000
    CHECK(std::fabs(dc_position(s) - (1.0 - 4500.0 / 14500.0)) < 1e-12);
    CHECK(dc_time_at(s, 1.0) == 500 && dc_time_at(s, 0.0) == 15000);
    CHECK(std::fabs(dc_time_at(s, dc_position(s)) - 5000) < 1e-9);
    s.destroyed = true;
    CHECK(dc_position(s) == 0.0);
}

TEST("Damage control: shifting keeps the total time constant and takes the time from the others") {
    auto v = slots(4);
    const double total = dc_total(v);
    CHECK(dc_set_position(v, 0, 0.95));                       // repair resource 0 faster
    CHECK(v[0].time < 5000 && std::fabs(dc_position(v[0]) - 0.95) < 1e-9);
    for (size_t k = 1; k < 4; ++k) CHECK(v[k].time > 5000);   // all others slower
    CHECK(std::fabs(dc_total(v) - total) < 1e-6);
    CHECK(std::fabs(v[1].time - v[2].time) < 1e-9 && std::fabs(v[2].time - v[3].time) < 1e-9);   // equal shares
    dc_reset(v);
    CHECK(v[0].time == 5000 && v[3].time == 5000);
}

TEST("Damage control: locked resources stay, the reachable range is limited") {
    auto v = slots(3);
    v[2].locked = true;
    CHECK(dc_set_position(v, 0, 0.9));
    CHECK(v[2].time == 5000);                                   // locked: untouched
    CHECK(std::fabs(dc_total(v) - 15000) < 1e-6);
    // the only counterpart is resource 1: upwards to time 500 (there the slider is at the top), downwards its stock limits
    CHECK(dc_set_position(v, 0, 1.0));
    CHECK(v[0].time == 500 && std::fabs(v[1].time - 9500) < 1e-6);
    CHECK(dc_min_position(v, 0) > 0.3 && dc_min_position(v, 0) < 0.4);   // resource 1 can give up only to 500
    CHECK(dc_set_position(v, 0, 0.0));                                    // 0x40e1e0: |d| = 14500 ≥ stock 9000 → nothing
    CHECK(v[0].time == 500 && std::fabs(v[1].time - 9500) < 1e-6);
    auto w = slots(2);
    w[1].locked = true;                                         // 0x40dff0: no other unlocked resource → nothing moves
    CHECK(dc_set_position(w, 0, 0.9));
    CHECK(w[0].time == 5000 && w[1].time == 5000);
    auto z = slots(4);
    z[0].destroyed = true;                                      // 0x40df2e: destroyed → position 0 (time 15000), the others give 10000/3 each
    CHECK(dc_set_position(z, 0, 0.9));
    CHECK(std::fabs(z[0].time - 15000) < 1e-9 && std::fabs(z[1].time - (5000 - 10000.0 / 3)) < 1e-9);
    CHECK(std::fabs(dc_total(z) - 20000) < 1e-6);
}

TEST("Damage control 0x40df10 for a sub resource outside the DC list (0x40dff0, 0x40dda0)") {
    auto v = slots(3);
    DcSlot sub;
    sub.base = sub.time = 3000;
    // desired 500, d = 2500; n = 3 − 1 = 2 (the target counts although it is not in the list) → each of the three gets 1250
    CHECK(dc_set_position(v, 99, 1.0, &sub));
    CHECK(sub.time == 500);
    for (const auto& e : v) CHECK(e.child_time == 6250);   // 0x40e0d9: sub resources take over the time before the balancing
    // 0x40dda0: desired 15000 − actual 18750 = −3750 to the first entry with the longest time
    CHECK(v[0].time == 2500 && v[1].time == 6250 && v[2].time == 6250);
    // there are no locked sub resources: the lock field applies to list entries only (0x40df4f)
    DcSlot sub2;
    sub2.locked = true;
    auto w = slots(3);
    CHECK(dc_set_position(w, 0, 0.0, &sub2));
    // desired 15000, d = −10000, −5000 each to three entries: all hit 500 and return −5000 → target 15000 + 15000.
    // the sub resource runs above 3·base; the list is balanced by 0x40dda0 (+13500 to the first with the smallest time).
    CHECK(sub2.time == 30000);
    CHECK(w[0].time == 14000 && w[1].time == 500 && w[2].time == 500);
}

TEST("Detection level (0x502c40): thresholds, sensors missing/off") {
    using namespace sfa::game;
    CHECK(detection_level(false, true, 1, 0) == 11);
    CHECK(detection_level(true, false, 1, 0) == 10);
    CHECK(detection_level(true, true, 0, 0) == 10);
    CHECK(detection_level(true, true, 1, 0) == 1);
    CHECK(detection_level(true, true, 1, 2.6e7) == 2);
    CHECK(detection_level(true, true, 1, 1.1e10) == 9);
    CHECK(detection_level(true, true, 0.5, 2.6e7) == 5);   // half effectiveness: distance counts double (q × 4)
}

TEST("Science: course (0x5036e0), mass and diameter (0x5a7c60/0x5a7c64)") {
    using namespace sfa::game;
    CHECK(science_course({1, 0, 0, 0, 1, 0, 0, 0, 1}) == "000-mark-0");   // original picture: resting ship \"Course: 000-mark-0\"
    CHECK(science_course({0, 0, 1, 0, 1, 0, -1, 0, 0}) == "090-mark-0");
    CHECK(science_course({1, 0, 0, 0, 1, -0.5, 0, 0, 1}) == "000-mark-329");   // negative pitch → +360; 57.29578 > 180/π and truncating give 329
    CHECK(science_mass(60.136) == 16346);                                        // original picture USS Banting: mass 16346u, diameter 120
    CHECK(science_mass(500.0) == 9395813);                                       // float [0x5a7c60] = 0.07516650855 (before 0.0751665: 9395812)
    CHECK(science_mass(double(371.979675f)) == 3868851);                         // starbase, original picture 2026-12-24 (before 3868850)
    CHECK(science_diameter(60.136) == 120);
}

TEST("Science resource details (0x503204–0x5033f3, 0x504470 … 0x505be0): lines by name and flags 1/2/4") {
    auto ids = [](const std::string& n, unsigned f, bool rep) {
        std::vector<int> v;
        for (const auto& l : science_detail(n, f, rep)) v.push_back(l.percent ? -l.sdb : l.sdb);   // negative = percent line
        return v;
    };
    CHECK(ids("phasers", 0, true) == std::vector<int>{79});                 // flag 1 missing: \"Disabled\" only, no repair line (0x5044d8)
    CHECK(ids("photons", 1, false) == std::vector<int>{80});                // flag 2 missing: \"Switched off\" and end (0x50452d)
    CHECK(ids("disruptors", 3, true) == (std::vector<int>{81, -82, 83}));
    CHECK(ids("warp", 1, false) == std::vector<int>{420});
    CHECK(ids("transporter", 3, false) == (std::vector<int>{419, -82}));
    CHECK(ids("shields", 1, false) == std::vector<int>{86});
    CHECK(ids("shields", 3, true) == (std::vector<int>{87, -88, 83}));
    CHECK(ids("hull", 0, true) == std::vector<int>{89});
    CHECK(ids("hull", 1, true) == (std::vector<int>{-90, 83}));
    CHECK(ids("disabler", 0, false) == std::vector<int>{79});               // otherwise 0x505be0: flag 2 is not checked
    CHECK(ids("disabler", 1, false) == std::vector<int>{-88});
}

TEST("Science celestial bodies (0x503ad0): mass/diameter from size class 0x6068b0, lines from the tables of 0x506130") {
    auto pk = [](int cls, int k) { return uint32_t(cls) | uint32_t(k) << 8; };
    auto ids = [](const BodyScan& s) { return std::vector<int>{s.type.value_sdb, s.second.value_sdb, s.third.value_sdb}; };
    BodyScan p = body_scan(1, pk(10, 9));                        // planet, class 10 (c = 2), size class 9: r 3000, ρ 3
    CHECK(p.mass == 42411 && p.unit == "u" && p.diameter == 3000);
    CHECK(ids(p) == (std::vector<int>{118, 137, 140}));         // type T78[1], rock T028[2]/T070[2]
    CHECK(p.type.label == 91 && p.second.label == 92 && p.third.label == 94);
    BodyScan g = body_scan(1, pk(17, 12));                       // Gasriese: r 80000, ρ 1,5 (edi 0x3fc00000)
    CHECK(g.mass == 402123 && g.unit == "Ku");
    CHECK(ids(g) == (std::vector<int>{121, 127, 132}));         // T78[4], T98[9], Te0[9]
    CHECK(ids(body_scan(1, pk(8, 7))) == (std::vector<int>{-1, -1, -1}));   // planet size class 7 → fallback
    CHECK(ids(body_scan(3, pk(8, 7))) == (std::vector<int>{118, 135, 139}));   // moon: ecx = 7, class 7 valid
    CHECK(ids(body_scan(1, pk(7, 9))) == (std::vector<int>{-1, -1, -1}));   // class − 8 < 0
    CHECK(ids(body_scan(1, pk(26, 9))) == (std::vector<int>{-1, -1, -1}));  // class − 8 ≥ 18
    CHECK(body_scan(1, pk(10, 14)).mass == 8181 && body_scan(1, pk(10, 14)).unit == "Mu");
    CHECK(body_scan(3, pk(10, 6)).mass == 65449 && body_scan(3, pk(10, 6)).unit == "Ku");
    BodyScan s = body_scan(4, pk(6, 4));                         // sun: r 1.5e6, ρ 40
    CHECK(s.mass == 70685 && s.unit == "Gu" && s.diameter == 1500000);
    CHECK(s.type.value_sdb == 115 && s.second.text == "G" && s.third.text == "5500K");
    CHECK(s.second.label == 95 && s.third.label == 96);
    BodyScan s0 = body_scan(4, pk(7, 0));                        // size class 0: ·1e-15 overflows 32 bits (ftol, eax)
    CHECK(s0.mass == -545057780 && s0.type.value_sdb == 111);
    CHECK(s0.second.value_sdb == 144 && s0.third.text == "30000K");
    BodyScan s8 = body_scan(4, pk(8, 7));                        // class 8, size class 7: labels only
    CHECK(s8.type.value_sdb == -1 && s8.second.value_sdb == -1 && s8.second.text.empty() && s8.third.text.empty());
}

TEST("Science extra lines 0x505d00: tech level, friendly with, life forms from packed >> 16") {
    auto v = [](const std::vector<BodyLine>& l) { std::vector<int> r; for (const auto& x : l) { r.push_back(x.label); r.push_back(x.value_sdb); } return r; };
    CHECK(v(body_civ(1, 0x02610a09u)) == (std::vector<int>{97, 150, 98, 158, 78, 145}));   // tech 2 nuclear, 6 independent (table 0x5cd128, filled 0x5068d3), life 1 simple
    CHECK(v(body_civ(3, 0x001f0a09u)) == (std::vector<int>{98, 153, 78, 144}));           // life 15 ≥ 5 → entry 0 \"none\"
    CHECK(v(body_civ(1, 0x00000a09u)).empty());
    CHECK(v(body_civ(1, 0x09000000u)) == (std::vector<int>{97, 144}));                     // tech 9 ≥ 5 → "Keine"
    CHECK(body_civ(4, 0x7f7f0000u).empty() && body_civ(2, 0x7f7f0000u).empty());
    CHECK(v(body_civ(6, 0)) == (std::vector<int>{97, 72, 98, 72, 78, 72}));
}

TEST("Science typewriter 0x508dc0: 125 ms tick, level 0 fills, one character per tick, a finished line costs one tick") {
    Typewriter t;
    const size_t len[5] = {2, 0, 1, 0, 0};
    typewriter_step(t, 1000, len);
    CHECK(t.stage == 6);                                      // nothing without start (level > 5, 0x508dd6)
    typewriter_start(t, 1000);
    typewriter_step(t, 1124, len); CHECK(t.stage == 0);       // < 0x7d ms
    typewriter_step(t, 1125, len); CHECK(t.stage == 1 && t.count == 0 && typewriter_shown(t, 0, 2) == 0);
    typewriter_step(t, 1200, len); CHECK(t.count == 0);       // time from the last tick (0x508e01)
    typewriter_step(t, 1250, len); CHECK(typewriter_shown(t, 0, 2) == 1);
    typewriter_step(t, 1375, len); CHECK(typewriter_shown(t, 0, 2) == 2 && t.stage == 1);
    typewriter_step(t, 1500, len); CHECK(t.stage == 2 && t.count == 0 && typewriter_shown(t, 0, 2) == 2);
    typewriter_step(t, 1625, len); CHECK(t.stage == 3);       // empty line: one tick
    typewriter_step(t, 1750, len); CHECK(typewriter_shown(t, 2, 1) == 1 && typewriter_shown(t, 3, 0) == 0);
    for (uint32_t k = 1; k <= 3; ++k) typewriter_step(t, 1750 + 125 * k, len);
    CHECK(t.stage == 6 && typewriter_shown(t, 4, 7) == 7);
    t.count = 3; typewriter_start(t, 0); CHECK(t.stage == 0 && t.count == 3);   // 0x509f30 does not set the counter
}

TEST("Science probe choice 0x52b260/0x52b2f0: without choice first/last, cyclic, foreign probe → none") {
    const std::vector<int> l{7, 9, 12};
    CHECK(probe_step(l, -1, true) == 7 && probe_step(l, -1, false) == 12);
    CHECK(probe_step(l, 7, true) == 9 && probe_step(l, 12, true) == 7);    // after the last the first again (0x52b2b4)
    CHECK(probe_step(l, 7, false) == 12 && probe_step(l, 9, false) == 7);  // before the first the last (0x52b348)
    CHECK(probe_step(l, 5, true) == -1 && probe_step(l, 5, false) == -1);  // not in the list (0x5cf4e0)
    CHECK(probe_step({}, -1, true) == -1 && probe_step({4}, 4, true) == 4);
}
