// script commands space: systems, positions, movement, orientation, warp
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/script_ops.hpp"
#include "game/flight.hpp"
#include "game/orbit.hpp"
#include "game/warp_plan.hpp"
#include "game/shipmodel.hpp"
#include "game/ship_systems.hpp"

namespace sfa::engine {

// shipsetv (0x419c40, "shipsetrelv" in the original): set the orientation from three angles (radians), then desired forward speed + f4 (0x51e550, below the top speed)
// shipsetaim (0x419f30): turn column 2 to the target (first around y, then around x; without righting), then desired forward speed + n (0x51e550)


bool Engine::ops_space(Script& s, const OpInfo& /*o*/, const std::string& n) {
    if (n == "getobjradius") {   // 0x41dee0: radius (obj+0x30) as integer; port: largest point distance of the model
        const int h = poph(s);
        fail_if_gone(s, h, "Invalid arg 1 given to getObjRadius", true);   // 0x41df24 → 0x41df53
        double r = 0;
        if (h >= 0 && size_t(h) < ships_.size()) {
            if (ships_[size_t(h)].body_radius > 0) r = ships_[size_t(h)].body_radius;
            for (const auto& p : ships_[size_t(h)].model.points) r = std::max(r, std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2]));
            r -= ships_[size_t(h)].grown;   // port addition: script distances to the enlarged station count from the hull (here, objectrange, inrangeof, place_near)
        }
        s.push(Cell::integer(uint32_t(int32_t(r))));
        return true;
    }
    if (n == "objectrange") {   // (A, B, distance) 0x418930 → 0x4307e0: −1 inside, 1 outside (also: another system), 0 exactly on the edge
        const int32_t r = int32_t(popi(s)); const int b = poph(s); const int a = poph(s);
        for (int h : {a, b}) fail_if_gone(s, h, "Error calculating range", true);   // 0x4307e0 = −99 → 0x418a2d
        int res = 1;
        if (a >= 0 && b >= 0 && size_t(a) < ships_.size() && size_t(b) < ships_.size() && !ships_[size_t(a)].system.empty() && ships_[size_t(a)].system == ships_[size_t(b)].system) {
            const auto& pa = ships_[size_t(a)].flight.pos; const auto& pb = ships_[size_t(b)].flight.pos;
            const double dx = std::fabs(pa[0] - pb[0]), dy = std::fabs(pa[1] - pb[1]), dz = std::fabs(pa[2] - pb[2]), rr = double(r) + ships_[size_t(a)].grown + ships_[size_t(b)].grown;
            if (dx > rr || dy > rr || dz > rr) res = 1;
            else if (dx < rr && dy < rr && dz < rr) res = -1;   // original: box test before the sphere test
            else { const double d2 = dx * dx + dy * dy + dz * dz; res = rr * rr > d2 ? -1 : (d2 > rr * rr ? 1 : 0); }
        }
        s.push(Cell::integer(uint32_t(res)));
        return true;
    }
    if (n == "shipsetcourse") {   // (ship, target, duration) 0x41a080
        const script::Cell c = s.pop(); const int tg = poph(s); const int h = poph(s);
        ShipInst* sh = live_ship(h);
        if (!sh) { log_line("Bad ship parameter to shipsetcourse."); return true; }   // 0x41a1e0
        if (!live_object(tg)) { log_line("Bad object passed to shipsetcourse."); return true; }   // 0x41a148: objects only, 0x41a1cb
        const ShipInst& t = ships_[size_t(tg)];
        // 0x41a16b: 0x57d4a0(ship node, target node, 2, 1, 0, −1) as shipsetaim: nose to the target
        game::point_axes(sh->flight.rot, sh->flight.pos, t.flight.pos, 2, 1, 0, -1);
        // 0x41a17d: duration through 0x4183b0 (integer fild, float fld, otherwise "Invalid type given to shipsetcourse" and 0.0 [0x5a60dc])
        const int ty = c.t & 0xF7FF;
        if (ty != script::T_INT && ty != script::T_FLOAT) s.fail("Invalid type given to shipsetcourse");
        const float dur = ty == script::T_INT || ty == script::T_FLOAT ? float(numd(c)) : 0.f;
        // 0x41a18c–0x41a1a1: +0x2f4 = (centre distance 0x4316c0 (node+0xbc…) − target node+0x30) / duration, as float. Node+0x30 is
        // the model radius for celestial bodies (body_radius), otherwise ship+0x3b0 (radius). Port: +0x2f4 = def.max_velocity · 20.
        const double dx = sh->flight.pos[0] - t.flight.pos[0], dy = sh->flight.pos[1] - t.flight.pos[1], dz = sh->flight.pos[2] - t.flight.pos[2];
        const double r = double(float(t.body_radius > 0 ? t.body_radius : t.radius));
        const float v = float((std::sqrt(dx * dx + dy * dy + dz * dz) - r) / double(dur));
        sh->def.max_velocity = double(v) / game::kShpVelScale;
        log_line("Crash into object given velocity of s " + std::to_string(double(v)));   // 0x41a1ab, "%f"
        order_crash_into(h, tg);   // 0x41a1be: 0x486ff0(ship, "crashintoobject", 0, target)
        return true;
    }
    if (n == "setwarppositionoffset") {   // (ship, reference, dx, dy, dz) 0x41fc60 → 0x432270: end position of the next warp = position of the reference + (dx,dy,dz) (ship+0x490…); if reference or ship is missing: error message
        auto num = [&](const Cell& c) { return (c.t & 0xF7FF) == script::T_FLOAT ? double(c.f()) : double(int32_t(c.v)); };
        const double dz = num(s.pop()), dy = num(s.pop()), dx = num(s.pop());
        const int ref = poph(s); const int h = poph(s);
        if (!(h >= 0 && size_t(h) < ships_.size())) { log_line("couldn't find ship"); return true; }
        if (!(ref >= 0 && size_t(ref) < ships_.size())) { log_line("couldn't find object"); return true; }
        ships_[size_t(h)].warp_final = place_near(h, ref, {dx, dy, dz});
        ships_[size_t(h)].warp_final_set = true;
        return true;
    }
    if (n == "inrangeof") {   // (object, mask, distance) 0x41a460 → 0x431750: first object within the distance (centres) or 0
        // mask & 1 = ships; if the mask is ≠ 1, then celestial bodies by kind +0x54 (0x468340): mask & 2 → 1, & 8 → 4, & 0x16 → 3,
        // & 0x32 → 2 (0x431822–0x431850). The SYS loader sets +0x30 → +0x54: PLAN 1, MOON 3, SUN 4, BELT 6 (0x536313, 0x5361f3,
        // 0x53642a, 0x5360d7); no loader sets kind 2, so belts never match. Hit at distance ≤ r (fcompp, 0x4317be/0x431878).
        const int32_t r = int32_t(popi(s)); const int mask = popi(s); const int h = poph(s);
        int res = 0;
        if (h >= 0 && size_t(h) < ships_.size()) {
            const ShipInst& me = ships_[size_t(h)];
            auto dist = [&](const game::Vec3& p) { const double dx = p[0] - me.flight.pos[0], dy = p[1] - me.flight.pos[1], dz = p[2] - me.flight.pos[2]; return std::sqrt(dx * dx + dy * dy + dz * dz); };
            if (mask & 1)
                for (size_t i = 0; i < ships_.size() && !res; ++i)
                    if (int(i) != h && ships_[i].combat.alive && !ships_[i].deleted && ships_[i].system == me.system && dist(ships_[i].flight.pos) <= double(r) + me.grown + ships_[i].grown) res = int(to_handle(int(i)));
            if (!res && mask != 1)
                if (const data::StarSystem* sy = system(me.system))
                    for (const auto& b : sy->bodies) {
                        const bool want = (b.kind == data::BodyKind::Planet && (mask & 2)) || (b.kind == data::BodyKind::Sun && (mask & 8)) || (b.kind == data::BodyKind::Moon && (mask & 0x16));
                        if (want && dist({double(b.pos[0]), double(b.pos[1]), double(b.pos[2])}) <= double(r)) { res = int(to_handle(planet_object(lower(b.name)))); break; }
                    }
        }
        if (!res) log_line("inRangeOf: no match, but everything's cool.");   // 0x4318ac
        s.push(Cell::integer(uint32_t(res)));
        return true;
    }
    if (n == "moveto") {   // (ship, system, position) 0x41df60 → 0x432570: change of system 0x527e10; new position only for position ≠ −1 (0x537450 → 0x51e650)
        int pos = popi(s); std::string sysn = pops(s); int h = poph(s);
        if (h >= 0 && size_t(h) < ships_.size()) {
            const std::string sysname = resolve_system(sysn);
            enter_system(h, sysname);
            if (pos != -1) {   // 0x537450 after the change of system, result through 0x51e650 as position. The call pushes y twice
                               // (0x4325f2–0x432602: push [esp+0x14], push [esp+0x14], push [esp+0x10]), so the position is (x, y, y); run log M02
                const std::string nu = ships_[size_t(h)].system;
                const data::StarSystem* sy = system(nu);
                std::array<float, 3> p{0, 0, 0};   // 0x57b230
                if (nu == view_system_) {   // displayed (0x5370c0): scene object, 0 = sun (kind 4), otherwise planet with id pos (0x4683a0/0x46a180)
                    const data::Body* b = sy ? game::body_by_id(sy->bodies, pos) : nullptr;
                    if (b) ships_[size_t(h)].flight.pos = {double(b->pos[0]), double(b->pos[1]), double(b->pos[1])};
                    else log_line("not implemented: moveto to a missing body " + std::to_string(pos) + " (0x5374b6/0x537503, position from an unset stack cell)");
                } else {   // not displayed (0x53754c): record list freshly loaded (0x535c30, orbit position at the stardate), record pos
                    std::vector<data::Body> fresh = sy ? sy->bodies : std::vector<data::Body>{};
                    game::place_bodies(fresh, game::stardate(now_));
                    if (!game::record_position(fresh, pos, p)) log_line("moveto: no record " + std::to_string(pos) + " in " + nu + " (0x5375ad), position 0");
                    ships_[size_t(h)].flight.pos = {double(p[0]), double(p[1]), double(p[1])};
                }
            }
        }
        return true;
    }
    if (n == "movetooffset" || n == "safemovetooffset") {   // (ship, reference, dx, dy, dz) 0x4320f0 / 0x4321b0: position of the reference + offset in world axes (0x43211e–0x432138 / 0x4321d0–0x4321ea, float); safe… then calls 0x430440 (centre, same in the port)
        auto num = [&](const Cell& c) { return (c.t & 0xF7FF) == script::T_FLOAT ? double(c.f()) : double(int32_t(c.v)); };
        double dz = num(s.pop()), dy = num(s.pop()), dx = num(s.pop());
        int ref = poph(s); int h = poph(s);
        if (h >= 0 && ref >= 0 && size_t(h) < ships_.size() && size_t(ref) < ships_.size()) {
            const auto& r = ships_[size_t(ref)].flight;
            const double d[3] = {dx, dy, dz};
            for (int k = 0; k < 3; ++k) ships_[size_t(h)].flight.pos[size_t(k)] = double(float(r.pos[size_t(k)]) + float(d[k]));
            if (ships_[size_t(ref)].grown > 0) ships_[size_t(h)].flight.pos = place_near(h, ref, {dx, dy, dz});
            else ships_[size_t(h)].flight.pos = clear_of_station(h, ships_[size_t(ref)].system, ships_[size_t(h)].flight.pos);
        }
        return true;
    }
    if (n == "getrelpos") {   // game version 1.20, 0x424850: (ship, axis, x, y, z) world coordinate of a point given in ship space, axis 0–2
        const double z = numd(s.pop()), y = numd(s.pop()), x = numd(s.pop());
        const int axis = popi(s), h = poph(s);
        if (axis < 0 || axis > 2) s.fail("Index out of range in getrelpos");                                // 0x4249a6
        if (h < 0 || size_t(h) >= ships_.size()) s.fail("getrelpos: Couldn't find object/ship");            // 0x4249cb
        const auto& f = ships_[size_t(h)].flight;
        s.push(Cell::real(float(f.pos[size_t(axis)] + game::mat_vec(f.rot, {x, y, z})[size_t(axis)])));   // 0x4249d8–0x4249ff
        return true;
    }
    if (n == "moveobject") {   // (ship, x, y, z) 0x41ff20: called "setwarpposition" in the original – only sets the end position of the next warp (ship+0x490…), moves nothing
        auto num = [&](const Cell& c) { return (c.t & 0xF7FF) == script::T_FLOAT ? double(c.f()) : double(int32_t(c.v)); };
        const double z = num(s.pop()), y = num(s.pop()), x = num(s.pop());
        const int h = poph(s);
        fail_if_gone(s, h, "setwarpposition: Couldn't find ship\n");   // K79
        if (h >= 0 && size_t(h) < ships_.size()) { ships_[size_t(h)].warp_final = {x, y, z}; ships_[size_t(h)].warp_final_set = true; }
        else s.fail("setwarpposition: Couldn't find ship\n");   // 0x420056
        return true;
    }
    if (n == "moveobject_ex" || n == "moveobject3") {   // (ship, x, y, z) 0x418280 / 0x418410: position in the system (absolute); …3 additionally sets the centre (0x430440, same in the port)
        auto num = [&](const Cell& c) { return (c.t & 0xF7FF) == script::T_FLOAT ? double(c.f()) : double(int32_t(c.v)); };
        double z = num(s.pop()), y = num(s.pop()), x = num(s.pop());
        int h = poph(s);
        fail_if_gone(s, h, "Error moving object", true);   // 0x418391 / 0x418521 = 0 → 0x41839f / 0x41852f
        if (h >= 0 && size_t(h) < ships_.size()) {
            ships_[size_t(h)].flight.pos = clear_of_station(h, ships_[size_t(h)].system, {x, y, z});   // 0x4302a0 → 0x51e650: the position only, the sector comes from loadship (0x5104e0)
        }
        return true;
    }
    if (n == "regsolarsystem" || n == "regsolarsystem2") {   // (name, procedure): begin/end of the stay in the system
        int proc = popi(s); std::string nm = pops(s);
        const std::string key = lower(nm);
        std::string pname = proc >= 0 && size_t(proc) < s.file().procs.size() ? s.file().procs[size_t(proc)].name : "";
        std::string digits;
        for (char c : pname) if (c >= '0' && c <= '9') digits.push_back(c);
        // 0x5347e0: search by the system name (+0x2c, stricmp); the digit rule stays only for names without a matching .SYS
        std::string sys = resolve_system(key);
        if (sys == key && !digits.empty() && key != "s" + digits) { sys_alias_[key] = "s" + digits; sys_names_["s" + digits] = nm; sys = "s" + digits; }
        auto& hnd = sys_handlers_[sys];
        hnd.s = &s;
        (n == "regsolarsystem" ? hnd.begin : hnd.exit) = proc;
        if (std::find(warp_list_.begin(), warp_list_.end(), sys) == warp_list_.end()) warp_list_.push_back(sys);
        return true;
    }
    if (n == "warpaddsys" || n == "warpdelsys" || n == "warpquerysys") {   // (System)
        const std::string sys = resolve_system(lower(pops(s)));
        const auto it = std::find(warp_added_.begin(), warp_added_.end(), sys);
        if (n == "warpquerysys") { s.push(Cell::integer(it != warp_added_.end())); return true; }
        warp_added_used_ = true;
        if (n == "warpaddsys" && it == warp_added_.end()) warp_added_.push_back(sys);
        if (n == "warpdelsys" && it != warp_added_.end()) warp_added_.erase(it);
        return true;
    }
    if (n == "getsystemname") {   // (ship) -> NAME of the system file ("Starbase", "s1222")
        int h = poph(s);
        fail_if_gone(s, h, "getSystemName: couldn't find ship");   // K79
        std::string r;
        if (h >= 0 && size_t(h) < ships_.size()) r = system_display_name(ships_[size_t(h)].system);
        s.push(s.new_string(r));
        return true;
    }
    if (n == "setwarpname") {   // (ship, name, body) 0x41dc00 → 0x5408f0: the body goes into warp destination+0x24 (arrival 0x53fbc0); an unknown system empties the destination (0x5408f0(0,0,0))
        const int planet = int32_t(popi(s)); std::string nm = pops(s); int h = poph(s);
        if (auto* sh = live_ship(h)) {   // K79
            const std::string sys = resolve_system(lower(nm));
            if (nm.empty() || !system(sys)) { sh->warp_name.clear(); sh->warp_planet = -1; }
            else { sh->warp_name = nm; sh->warp_planet = planet; }
        }
        return true;
    }
    if (n == "shipgetwarpname") {   // (ship) 0x41f980 → 0x432920: name of the warp destination; without a destination or with an invalid ship the integer 0
        // 0x432920 reads the name like getsystemname through 0x534a60(destination+0xc, +0x18) from the system, not the text from setwarpname
        // (M19: setwarpname 'starbase', PreWarp compares with 'Starbase')
        const int h = poph(s);
        const ShipInst* sh = live_ship(h);
        if (!sh) log_line("Error invalid ship passed to shipgetwarpname");
        if (sh && !sh->warp_name.empty()) s.push(s.new_string(system_display_name(resolve_system(lower(sh->warp_name)))));
        else s.push(Cell::integer(0));
        return true;
    }
    if (n == "prewarp") { warp_pre_ = {&s, popi(s)}; return true; }
    if (n == "setwarpsuccess") { warp_success_ = {&s, popi(s)}; return true; }
    if (n == "setwarpcomplete") { warp_complete_ = {&s, popi(s)}; return true; }
    if (n == "warp" || n == "warp2") {   // warp(ship, system, body, text) 0x419930 / warp2(ship, system, body) 0x421700
        const bool two = n == "warp2";
        script::Cell c4{};
        if (!two) c4 = s.pop();   // fourth argument (e.g. 'empty'), type check only
        const script::Cell cp = s.pop(), cs = s.pop(), ch = s.pop();
        if ((ch.t & 0xF7FF) != script::T_INT) s.fail("Invalid arg 1 to warp");   // 0x5bbeb4 through 0x429720: abort
        if ((cs.t & 0xF7FF) != script::T_STR) s.fail("Invalid arg 2 to warp");
        if (two ? (cp.t & 0xF7FF) != script::T_INT : (c4.t & 0xF7FF) != script::T_STR) s.fail("Invalid arg 3 to warp");
        const std::string sys = resolve_system(lower(s.to_string(cs)));
        if (!system(sys)) s.fail("Invalid system name passed to warp.");   // 0x536df0 fails (0x5bbe60)
        const int h = from_handle(ch.v);
        if (h < 0 || size_t(h) >= ships_.size()) s.fail("Invalid ship handle passed to warp.");   // 0x5bbe3c
        fail_if_gone(s, h, "Invalid ship handle passed to warp.");   // K79
        // 0x5408f0: warp destination ship+0x460 anew (sector from 0x536df0, body +0x24 = third argument); then 0x53f790 with edx = 0
        // (warp, 0x540890 → 0x53f780: like the key, 750 ms timer) or edx = 1 (warp2, 0x5408c0 → 0x540880: at once)
        ShipInst& sh = ships_[size_t(h)];
        sh.warp_name = s.to_string(cs);
        sh.warp_planet = int32_t(cp.v);
        start_warp(h, sys, two);
        return true;
    }
    if (n == "setdefaultentercall") { default_enter_ = {&s, popi(s)}; return true; }   // 0x420c80 → 0x5347c0: entry without regsolarsystem
    if (n == "setdefaultexitcall") { default_exit_ = {&s, popi(s)}; return true; }     // 0x420cd0 → 0x5347d0: exit without regsolarsystem2
    if (n == "getshipspeed") { const ShipInst* sh = ship_at(poph(s)); s.push(Cell::integer(sh ? uint32_t(int(game::speed(sh->flight))) : 0u)); return true; }   // 0x430fe0: ftol(speed)
    if (n == "setshipspeed") {   // (ship, x, y, z) 0x41d150 → 0x431080: limited to ±100 per axis, desired motion +0x2dc… = (value / 100 as integer,
        // idiv 0x431121) · top speed +0x2f4; so only ±100 move, everything in between gives 0
        int v[3];
        for (int i = 2; i >= 0; --i) v[i] = std::clamp(int(popi(s)), -100, 100);
        if (auto* sh = ship_at(poph(s)))
            for (size_t i = 0; i < 3; ++i) sh->flight.target_vel[i] = float(v[i] / 100) * float(sh->def.max_velocity * game::kShpVelScale);
        return true;
    }
    if (n == "shipsetv") {
        const double v = numd(s.pop()), rz = numd(s.pop()), ry = numd(s.pop()), rx = numd(s.pop());
        const int h = poph(s);
        fail_if_gone(s, h, "Bad parameter to interpretGetShip.");   // K79
        if (auto* sh = ship_at(h)) {
            // 0x57d130: node+0x68 = Rz · Ry · Rx (0x57b2a0/0x57b310/0x57b380, product 0x57b090 = right · left), angle 0 skipped
            double cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry), cz = std::cos(rz), sz = std::sin(rz);
            game::Vec3 f{0, 0, 1}, r{1, 0, 0}, u{0, 1, 0};
            auto rotx = [&](game::Vec3 a) { return game::Vec3{a[0], a[1] * cx - a[2] * sx, a[1] * sx + a[2] * cx}; };
            auto roty = [&](game::Vec3 a) { return game::Vec3{a[0] * cy + a[2] * sy, a[1], -a[0] * sy + a[2] * cy}; };
            auto rotz = [&](game::Vec3 a) { return game::Vec3{a[0] * cz - a[1] * sz, a[0] * sz + a[1] * cz, a[2]}; };
            f = rotz(roty(rotx(f))); r = rotz(roty(rotx(r))); u = rotz(roty(rotx(u)));
            sh->flight.rot = {r[0], u[0], f[0], r[1], u[1], f[1], r[2], u[2], f[2]};
            game::add_target_velocity(sh->flight, {0.f, 0.f, float(v)}, ai_max_speed(*sh));   // 0x51e550(ship, 0, 0, v)
        }
        return true;
    }
    if (n == "shipsetabsv") {
        // 0x419dd0: v = (float x, y, z) (0x4183b0, 0x57b1c0), speed = |v| (0x57ae10, float) → 0x480af0(ship, v, speed).
        // Aborts through 0x429720: ship not an integer (0x419e88), number neither integer nor float (0x4183f0, in the order z, y, x),
        // unknown ship (0x419ee2)
        const script::Cell cz = s.pop(), cy = s.pop(), cx = s.pop(), ch = s.pop();
        if ((ch.t & 0xF7FF) != script::T_INT) s.fail("Invalid arg 1 to shipsetabsv");
        for (const script::Cell* c : {&cz, &cy, &cx})
            if ((c->t & 0xF7FF) != script::T_INT && (c->t & 0xF7FF) != script::T_FLOAT) s.fail("Invalid type given to shipsetabsv");
        const int h = from_handle(ch.v);
        if (!ship_at(h)) s.fail("Bad parameter to shipsetabsv.");
        fail_if_gone(s, h, "Bad parameter to shipsetabsv.");   // K79
        const float fx = float(numd(cx)), fy = float(numd(cy)), fz = float(numd(cz));
        start_fly_in_direction(h, {double(fx), double(fy), double(fz)}, std::sqrt(fx * fx + fy * fy + fz * fz));
        return true;
    }
    if (n == "shipsetaim") {
        const double v = numd(s.pop()); const int tg = poph(s); const int h = poph(s);
        fail_if_gone(s, h, "Bad parameter to shipsetaim.");                          // K79: ship 0x431290 (0x5bc05c)
        fail_if_gone(s, tg, "shipsetaim: target seems neither ship nor object.", true);   // target 0x431290, otherwise object 0x431600 (0x5bc028)
        auto* sh = ship_at(h);
        if (sh && ship_at(tg)) {
            game::point_axes(sh->flight.rot, sh->flight.pos, ships_[size_t(tg)].flight.pos, 2, 1, 0, -1);   // 0x41a044: 0x57d4a0 → 0x57d400(2, 1, 0, −1), from the current position
            game::add_target_velocity(sh->flight, {0.f, 0.f, float(v)}, ai_max_speed(*sh));   // 0x41a067: 0x51e550(ship, 0, 0, v)
        } else if (sh) log_line("shipsetaim: target seems neither ship nor object");
        return true;
    }
    if (n == "getwarptargetname") {   // 0x41d430: warp destination +0x460 → system name through 0x534a60(+0xc, +0x18) as string (0x9801); without destination or name the integer 0 (0xc001)
        // Port: system name like getsystemname (system_display_name) instead of the reverse search from the galaxy coordinates (0x534a10/0x533330/0x534c40)
        const ShipInst* sh = ship_at(poph(s));
        if (sh && !sh->warp_name.empty()) s.push(s.new_string(system_display_name(resolve_system(lower(sh->warp_name))))); else s.push(Cell::integer(0));
        return true;
    }
    if (n == "getwarptargetplanet") {   // 0x41ef50 → 0x432900: warp destination ship+0x460 → +0x24 (body from setwarpname, navigation −1), without destination −1
        const int h = poph(s);
        fail_if_gone(s, h, "Invalid Ship passed to getwarptargetplanet");   // K79
        const ShipInst* sh = ship_at(h);
        s.push(Cell::integer(uint32_t(sh && !sh->warp_name.empty() ? sh->warp_planet : -1)));
        return true;
    }
    if (n == "getpos" || n == "shipgetwarppos") {   // (object, axis 0..2) → coordinate (floating point): getpos 0x4314f0 = position (+0xbc…), shipgetwarppos 0x4204d0 = warp end position (+0x490…)
        const int ax = popi(s); const int h = poph(s);
        const bool warp = n == "shipgetwarppos";
        if (warp) fail_if_gone(s, h, "shipGetWarpPos: Couldn't find ship\n");   // K79
        else fail_if_gone(s, h, "getPos: couldn't find object/ship", true);      // 0x420652 → 0x4314f0 = 0 → 0x420660
        const ShipInst* sh = ship_at(h);
        s.push(Cell::real(sh && ax >= 0 && ax < 3 ? float((warp ? sh->warp_final : sh->flight.pos)[size_t(ax)]) : 0.f));
        return true;
    }
    if (n == "getplanet") {   // 0x41fa90: (id) → handle; 0 = sun, otherwise planet with record index after the reordering (0x4683a0, 0x535790), otherwise 0
        const int k = popi(s); int r = 0;
        if (player_ >= 0 && size_t(player_) < ships_.size())
            if (const data::StarSystem* sy = system(ships_[size_t(player_)].system))
                if (const data::Body* b = game::body_by_id(sy->bodies, k)) r = int(to_handle(planet_object(lower(b->name))));
        s.push(Cell::integer(uint32_t(r)));
        return true;
    }
    if (n == "movebetween" || n == "movebetween2") {   // (ship, A, B, fraction) 0x41adb0 → 0x432300 / 0x41fde0 → 0x4323b0
        // A + (B − A) · fraction in float (0x57b210 scale, 0x57ae90 add). movebetween writes the position (node +0xbc),
        // movebetween2 only the end position of the next warp (ship +0x490 through 0x431290, like setwarpposition)
        const float f = float(numd(s.pop())); const int b = poph(s), a = poph(s); auto* sh = ship_at(poph(s));
        if (sh && ship_at(a) && ship_at(b)) {
            const auto& pa = ships_[size_t(a)].flight.pos; const auto& pb = ships_[size_t(b)].flight.pos;
            std::array<double, 3> r{};
            for (size_t k = 0; k < 3; ++k) r[k] = double(float(pa[k]) + (float(pb[k]) - float(pa[k])) * f);
            if (n == "movebetween") for (size_t k = 0; k < 3; ++k) sh->flight.pos[k] = r[k];
            else { for (size_t k = 0; k < 3; ++k) sh->warp_final[k] = r[k]; sh->warp_final_set = true; }
        }
        return true;
    }
    if (n == "moveinfrontof") {   // (ship, object, name, distance) 0x422530 → 0x433050: type check name 0x9001 (0x4225dd), only call m29x
        const double d = numd(s.pop()); const std::string nm = lower(pops(s)); const int ob = poph(s); auto* sh = ship_at(poph(s));
        const ShipInst* tgt = ship_at(ob);
        if (sh && tgt) {   // invalid handles: no effect (0x433067, 0x4330bc)
            if (!tgt->def.id.empty()) {   // the target is a ship: 0x433110 searches a resource (0x512630) and takes its geometry point
                log_line("not implemented: moveinfrontof with a ship as target (0x433110, resource geometry +0x24)");
                return true;
            }
            // object 0x433260: named area (objsettarget, obj+0x78); mesh point (+0x24 = mark, otherwise ray p), turned into world coordinates with the object orientation (0x57aed0 = mat_vec), normalised (0x57ae10), · distance (0x57b210), + object position (+0xbc)
            game::Vec3 dir{0, 0, 1};   // not found: (0,0,1) without rotation (0x4332a9) and message 0x5c30c4
            bool found = false;
            for (const auto& st : tgt->subtargets) if (lower(st.name) == nm) {
                const game::Vec3 local = st.has_mark ? game::Vec3{st.mark[0], st.mark[1], st.mark[2]} : game::Vec3{st.p[0], st.p[1], st.p[2]};
                const game::Vec3 wdir = game::mat_vec(tgt->flight.rot, local);
                const double l = std::sqrt(wdir[0] * wdir[0] + wdir[1] * wdir[1] + wdir[2] * wdir[2]);
                if (l > 1e-9) dir = {wdir[0] / l, wdir[1] / l, wdir[2] / l};
                found = true;
                break;   // first hit (0x433284)
            }
            if (!found) log_line("Couldn't find subtarget " + nm);
            for (size_t m = 0; m < 3; ++m) sh->flight.pos[m] = tgt->flight.pos[m] + dir[m] * d;   // 0x51e650 sets the position only, no rotation
        }
        return true;
    }
    if (n == "shipgetrelativepos") {   // (A, B) 0x420690: B − A, turned into A's ship space with 0x57af30 (= mat_tvec), then as flag
        const int b = poph(s), a = poph(s); int r = 0;
        fail_if_gone(s, a, "shipGetRelativePos: Couldn't find ship 1\n");   // K79: A checked before B (0x5be890, 0x5be864)
        fail_if_gone(s, b, "shipGetRelativePos: Couldn't find ship 2\n");
        if (ship_at(a) && ship_at(b)) {
            const auto& fa = ships_[size_t(a)].flight; const auto& pb = ships_[size_t(b)].flight.pos;
            r = game::relative_position_flags(game::mat_tvec(fa.rot, {pb[0] - fa.pos[0], pb[1] - fa.pos[1], pb[2] - fa.pos[2]}));
        }
        s.push(Cell::integer(uint32_t(r)));
        return true;
    }
    return false;
}

} // namespace sfa::engine
