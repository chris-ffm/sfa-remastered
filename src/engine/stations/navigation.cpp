#include "engine/navigation.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>

namespace sfa::engine {

namespace {
double cells_dist(const NavPos& a, const NavPos& b) {
    double sq = 0;
    for (int ax = 0; ax < 3; ++ax) {
        // ((Δq * 16 + Δs) * 16 + Δr) as in 0x456810 (differences per level, then weighted)
        const double d = (double(int(a[size_t(ax)]) - int(b[size_t(ax)])) * 16 + double(int(a[size_t(3 + ax)]) - int(b[size_t(3 + ax)]))) * 16
                         + double(int(a[size_t(6 + ax)]) - int(b[size_t(6 + ax)]));
        sq += d * d;
    }
    return std::sqrt(sq);
}

// random generator 0x454080 (seed) / 0x454090
struct NavRng {
    uint32_t s;
    int next() { s = s * 0x41c64e6du + 0x3039u; return int((s & 0x7fff0000u) >> 16); }
};

// table 0x606af0, filled in 0x5335d0ff: seed 0, per entry sum of five random values / 5 (unsigned)
const std::array<int32_t, 16>& hash_table() {
    static const std::array<int32_t, 16> t = [] {
        std::array<int32_t, 16> r{};
        NavRng g{0};
        for (auto& v : r) { uint32_t sum = 0; for (int i = 0; i < 5; ++i) sum += uint32_t(g.next()); v = int32_t(sum / 5); }
        return r;
    }();
    return t;
}

// star rows 0x6068b8 + category · 0x24 (built in 0x533700ff): star type (arr1) and RGB555 of the colour (arr2)
struct StarRow { std::vector<int> type, rgb; };
const std::array<StarRow, 7>& star_rows() {
    static const std::array<StarRow, 7> r = [] {
        const StarRow base{{0, 1, 2, 3, 4}, {0x1f, 0x3dff, 0x7fff, 0x7de0, 0x7c00}};
        return std::array<StarRow, 7>{base, base, base, base,
            StarRow{{0, 1, 2, 5, 6, 3, 4}, {0x1f, 0x3dff, 0x7fff, 0x7fef, 0x7fe0, 0x7de0, 0x7c00}},
            StarRow{{6, 3, 4}, {0x7fe0, 0x7de0, 0x7c00}}, StarRow{{7}, {0x7fff}}};
    }();
    return r;
}
} // namespace

int32_t nav_hash(const std::array<int, 3>& a, const std::array<int, 3>& b, const std::array<int, 3>& c) {
    const auto& T = hash_table();
    auto t = [&](int v) { return uint32_t(T[size_t(v & 15)]); };
    uint32_t e = t(c[1]) + t(b[0]);
    e = t(b[1]) + e * 4;
    e += t(c[0]);
    e = t(b[2]) + e * 2;
    return int32_t(e + t(a[2]) + t(a[1]) + t(c[2]) + t(a[0]));
}

data::StarSystem nav_generated_system(int32_t hash) {
    // size classes 0x6068b0 + 36 · k (0x5336d5–0x534137). Stars k 0–6: radius +0x1c, number of planets +0x14; planets k 8–14: textures +8.
    // Name (record +4) = name from the OBJ file for the class (0x536740: pl20 → "planet 20")
    struct StarClass { float radius; int planets; const char* name; };
    static const std::array<StarClass, 7> stars{{{20000, 16, "planet 20"}, {20000, 16, "planet 20"}, {15000, 16, "planet 15"}, {10000, 16, "planet 10"},
                                                 {10000, 14, "planet 10"}, {9000, 2, "planet 9"}, {5000, 2, "planet 5"}}};
    struct PlanetClass { std::vector<int> textures; const char* name; };
    static const std::array<PlanetClass, 7> planets{{{{8, 10, 11, 16, 20, 22, 24}, "planet 2"}, {{10, 11, 14, 16, 20, 22, 24}, "planet 3"},
                                                     {{13, 15, 19, 23, 25}, "planet 8"}, {{8, 12, 18, 21}, "planet 9"}, {{8, 12, 17, 18}, "planet 10"},
                                                     {{8, 9, 12, 17}, "planet 15"}, {{8, 9, 12, 17}, "planet 20"}}};
    data::StarSystem sys;
    NavRng g{uint32_t(hash)};
    if ((g.next() & 0xff) >= 2) return sys;   // 0x533364: no star
    const int k = g.next() % 7;
    const StarRow& row = star_rows()[size_t(k)];
    data::Body sun;
    sun.kind = data::BodyKind::Sun;
    sun.name = stars[size_t(k)].name;
    sun.packed = uint32_t(k << 8) | uint32_t(row.type[size_t(g.next() % int(row.type.size()))]);
    sys.bodies.push_back(sun);
    // 0x536800 → 0x536850: orbits from 50 · star radius to 0x4a7f63c0 in N steps, per orbit a planet with probability 96/256
    const int n = stars[size_t(k)].planets;
    const float hi = std::bit_cast<float>(0x4a7f63c0u);
    float r = float(double(stars[size_t(k)].radius) * 50.0);              // [0x5a8008]
    const float step = float((double(hi) - double(r)) / n);
    const float kMajor = 0.71125f, kMinor = 0.65f;                         // [0x5a8074], [0x5a8070]
    float major = float(double(r) * double(kMajor)), minor = float(double(r) * double(kMinor));
    const float dmajor = float(double(step) * double(kMajor)), dminor = float(double(step) * double(kMinor));
    // 0x536af3 only counts created planets; otherwise the end by the distance (0x5368cc)
    for (int made = 0; made < n && hi > r;) {
        if ((g.next() & 0xff) < 0x60) {
            data::Body b;
            const int c = g.next() % 7;                                    // 0x534b3f: class 8 + c
            const auto& pc = planets[size_t(c)];
            b.packed = uint32_t((8 + c) << 8) | uint32_t(pc.textures[size_t(g.next() % int(pc.textures.size()))]);
            b.name = pc.name;
            b.parent = 0;
            auto angle = [&] { return float((double(g.next()) * double(std::bit_cast<float>(0xba840108u)) + 17.5) * double(std::bit_cast<float>(0x3c8efa35u))); };   // ±17.5° in radians
            b.angle_a = angle();
            b.angle_b = angle();
            if ((g.next() & 0xff) < 0xf) { b.angle_a *= 5.0f; b.angle_b *= -5.0f; }   // [0x5a803c], [0x5a8084]
            b.semi_major = major;
            b.semi_minor = minor;
            b.focal_distance = float(double(r) - double(major));
            b.period_ms = float(double(g.next()) * double(std::bit_cast<float>(0x3cfa01f4u)) + 100.0);   // [0x5a8088], [0x5a7fe8]
            b.period_ms = float(double(b.period_ms) * 86400.0);
            sys.bodies.push_back(b);
            ++made;
        }
        minor += dminor;
        major += dmajor;
        r += step;
    }
    return sys;
}

std::vector<int32_t> nav_sector_table(const std::array<int, 3>& quadrant, const std::vector<NavKnown>& known, uint8_t (*colour)(int, const void*), const void* ctx) {
    std::vector<int32_t> tab(4096, -1);
    const std::array<int, 3> a{0, 0, 0};
    for (int x = 0; x < 16; ++x)
        for (int y = 0; y < 16; ++y)
            for (int z = 0; z < 16; ++z) {
                // 0x533330: known system (0x534a10, first match of the list) → its value, otherwise random with the hash as seed
                const int32_t h = nav_hash(a, quadrant, {x, y, z});
                int32_t v = -1;
                const auto it = std::find_if(known.begin(), known.end(), [h](const NavKnown& k) { return k.hash == h; });
                if (it != known.end()) v = it->sun;
                else {
                    NavRng g{uint32_t(h)};
                    if ((g.next() & 0xff) < 2) {
                        // 0x534b20 case 4 (0x534bae): category rnd % 7, entry rnd % count, result 0x534ad0
                        const int cat = g.next() % 7;
                        const StarRow& row = star_rows()[size_t(cat)];
                        const size_t j = size_t(g.next() % int(row.type.size()));
                        v = int32_t((uint32_t(colour(row.rgb[j], ctx)) << 16) | uint32_t(cat << 8) | uint32_t(row.type[j]));
                    }
                }
                tab[size_t(x + y * 16 + z * 256)] = v;
            }
    return tab;
}

double nav_distance_ly(const NavPos& a, const NavPos& b) { return cells_dist(a, b) * kParsecPerCell * kLightYearsPerParsec; }
double nav_distance_parsec(const NavPos& a, const NavPos& b) { return nav_distance_ly(a, b) * double(float(1.0 / 3.26)); }

double warp_factorial(double w) {
    // Numerical Recipes gammln (5 coefficients) for Γ(w + 1); table at 0x5c5f68
    static const double cof[5] = {76.18009173, -86.50532033, 24.01409822, -1.231739516, 0.00120858003};
    double x = w;
    double tmp = x + 5.5;
    tmp -= (x + 0.5) * std::log(tmp);
    double ser = 1.0;
    for (double c : cof) { x += 1.0; ser += c / x; }
    return std::exp(-tmp + std::log(2.50662827465 * ser));
}

double nav_time_at_warp(double warp, double distance_ly) {
    if (warp == 0.0) return -1.0;
    return distance_ly / warp_factorial(warp);
}

double warp_from_slider(int y, double max_warp) {
    y = std::clamp(y, 0, kSliderH - 1);
    const int up = kSliderH - y - 1;
    const double v = double(float(double(up) / double(kSliderH) * double(float(kMaxWarpFactor))));
    return std::min(v, max_warp);
}

int slider_from_warp(double w) {
    const int up = int(std::lround(w / kMaxWarpFactor * kSliderH));
    return std::clamp(kSliderH - 1 - up, 0, kSliderH - 1);
}

NavStation::NavStation(std::vector<NavSystem> systems, NavPos ship_pos, std::string ship_system, double max_warp)
    : systems_(std::move(systems)), ship_pos_(ship_pos), ship_system_(std::move(ship_system)), max_warp_(max_warp), warp_(std::min(max_warp, kNoWarpMax)),
      quad_{int(ship_pos[3] & 15), int(ship_pos[4] & 15), int(ship_pos[5] & 15)},     // 0x538630: ship+0x288.. & 0xf
      cursor_{int(ship_pos[6] & 15), int(ship_pos[7] & 15), int(ship_pos[8] & 15)} {} // 0x5387a2: ship+0x294.. & 0xf

int NavStation::ship_index() const {
    for (size_t i = 0; i < systems_.size(); ++i) if (systems_[i].id == ship_system_) return int(i);
    return -1;
}

bool NavStation::set_course() {
    // 0x456660: pick [0x606fd4] → 0x4558a0(pick, quadrant, sector, pick+0x24). Kind 4 (body of the system view): cell = map cursor,
    // body = record index; kind 1/2: pick+0x24 = −1
    const int target = body_pick_ ? cell_index() : sel_;
    if (target < 0) return false;
    set_course(target, body_pick_ ? body_ : -1);
    return true;
}

void NavStation::set_course(int system, int body) {
    course_ = system;
    panel_ = -1;   // 0x45595d: 0x455820(0) empties the selection field
    course_body_ = body;
    // 0x455952: map cursor to the destination (0x539200), the sector view then shows its quadrant
    const NavPos& t = systems_[size_t(system)].pos;
    quad_ = {int(t[3] & 15), int(t[4] & 15), int(t[5] & 15)};
    cursor_ = {int(t[6] & 15), int(t[7] & 15), int(t[8] & 15)};   // 0x539200: also the sector cursor 0x607040
}

bool NavStation::execute() {
    if (course_ < 0) return false;    // callback 0x456700: only with a course set
    done_ = true;
    warp_requested_ = true;
    return true;
}

const NavSystem* NavStation::target() const {
    if (sel_ >= 0) return &systems_[size_t(sel_)];
    if (course_ >= 0) return &systems_[size_t(course_)];
    return nullptr;
}

double NavStation::distance_parsec() const {
    const NavSystem* t = target();
    return t ? nav_distance_parsec(ship_pos_, t->pos) : -1.0;
}

void NavStation::press_position(int b) {
    // 0x456280 → 0x538f50(dx, dy, dz): map cursor [0x606f9c] (galaxy: quadrant 0x606f68, sector: 0x607040) by one cell, limited to 0..15
    static constexpr int kStep[6][3] = {{0, 1, 0}, {0, -1, 0}, {-1, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    // system view (mode 4): 0x5393e2 sets the pointer to 0 and 0x538f50 returns at once (0x538f59). The station always starts
    // in sector mode (0x454888), the picture centres 0x607028/0x60702c are then already loaded, so 0x53a392 does not restore
    // the pointer; they are only released on leaving (0x454e34 → 0x53d010). The buttons have no effect there.
    if ((map_mode() == 1 || map_mode() == 2) && b >= 0 && b < 6) {
        auto& c = map_mode() == 1 ? quad_ : cursor_;
        for (int k = 0; k < 3; ++k) c[size_t(k)] = std::clamp(c[size_t(k)] + kStep[b][k], 0, 15);
        pick_cell();
    }
}

void NavStation::pick_cell() {
    sel_ = cell_index();
    panel_ = sel_;
    body_ = -1;   // 0x53905a / 0x5392fb
    body_pick_ = false;
}

void NavStation::set_picking(bool on) {
    if (on && !picking_) hover_ = map_mode() == 1 ? quad_ : cursor_;   // without choice mode 0x53a2e0 takes over the cursor every frame
    picking_ = on;
}

const std::array<int, 3>& NavStation::hover() const {
    return picking_ ? hover_ : map_mode() == 1 ? quad_ : cursor_;
}

void NavStation::hover_at(double sx, double sy, bool shift) {
    if (!picking_) return;
    // size s = 8: cell c is at (c − 7.5) · s · 0.125; cell from the coordinate X: __ftol(X / (s · 2) · 16 − 0.5) (truncates),
    // limited to −8..7, then + 8 (0x5a8118, 0x5a8130, 0x5a8134)
    const auto& p = map_.position();
    const auto d = map_.ray(sx, sy);
    const int fixed = shift ? 1 : 2;               // Shift (DIK 0x2a/0x36, 0x61b5ea/0x61b5f6): plane y fixed, otherwise z
    if (d[size_t(fixed)] == 0) return;
    const double t = (hover_[size_t(fixed)] - 7.5 - p[size_t(fixed)]) / d[size_t(fixed)];
    auto cell = [&](int ax) { return std::clamp(int(p[size_t(ax)] + t * d[size_t(ax)] - 0.5), -8, 7) + 8; };
    hover_[0] = cell(0);
    hover_[size_t(shift ? 2 : 1)] = cell(shift ? 2 : 1);
}

void NavStation::commit_pick() {
    // 0x53cf00/0x53cb60 (parameter 2): [0x606f9c] := target cell; selection 0x606fe0 = (0, quadrant & 0xf, sector cursor & 0xf),
    // result 2 → station 0x454af3 → 0x455820 (selection field)
    if (map_mode() == 1) quad_ = hover_;
    else if (map_mode() == 2) cursor_ = hover_;
    else return;
    pick_cell();
}

void NavStation::press_rotation(int b) {
    switch (b) {
    case 0: map_.set_spin(0, -step_); break;
    case 1: map_.set_spin(0, step_); break;
    case 2: map_.set_spin(-step_, 0); break;
    case 3: map_.set_spin(step_, 0); break;
    case 4:
        if (map_mask_ & 1) map_mask_ = (map_mask_ & ~1) | 2;
        else if (map_mask_ & 2) map_mask_ = (map_mask_ & ~2) | 0xa4;
        return;
    case 5:
        if (map_mask_ & 4) map_mask_ = (map_mask_ & ~0xa4) | 2;
        else if (map_mask_ & 2) map_mask_ = (map_mask_ & ~2) | 1;
        return;
    default: return;
    }
    step_ = std::min(step_ + 5, 100);
}

void NavStation::set_galaxy(const std::vector<uint8_t>& file) {
    // file: x outer, z inner; table [z][y][x] (access 0x53ce20). Checked by gdb dump of 0x6054b0: equal
    galaxy_.assign(4096, 0);
    if (file.size() < 4096) return;    // without the file the table stays empty (0x5345e0 fills with 0)
    for (int x = 0; x < 16; ++x)
        for (int y = 0; y < 16; ++y)
            for (int z = 0; z < 16; ++z) galaxy_[size_t(z * 256 + y * 16 + x)] = file[size_t(x * 256 + y * 16 + z)];
}

bool nav_clip_segment(std::array<float, 3>& a, std::array<float, 3>& b, float d) {
    float t0 = 0, t1 = d;
    auto clip = [&](float p, float q) {   // 0x53a230
        if (p == 0) return !(q > 0);
        const double x = double(q) / double(p);   // first the unrounded quotient is compared, then the stored one
        const float r = float(x);
        if (p > 0) { if (x > t1) return false; if (t0 < r) t0 = r; }
        else { if (x < t0) return false; if (t1 > r) t1 = r; }
        return true;
    };
    std::array<float, 3> v{};
    for (size_t k = 0; k < 3; ++k) {
        v[k] = b[k] - a[k];
        if (!clip(-v[k], float(double(a[k]) - d)) || !clip(v[k], float(-(double(a[k]) + d)))) return false;
    }
    if (t1 < 1) for (size_t k = 0; k < 3; ++k) b[k] = float(double(t1) * v[k] + a[k]);
    if (t0 > 0) for (size_t k = 0; k < 3; ++k) a[k] = float(double(t0) * v[k] + a[k]);
    return true;
}

std::array<float, 3> nav_system_cell_offset(const std::array<int, 3>& q, const std::array<int, 3>& s, const std::array<int, 3>& cq,
                                            const std::array<int, 3>& cs, float d) {
    std::array<float, 3> r{};
    for (size_t k = 0; k < 3; ++k) r[k] = float((double(q[k] - cq[k]) * d * 2.0 + double(s[k] - cs[k])) * d * 2.0);
    return r;
}

int NavStation::cursor_system() const {
    for (size_t i = 0; i < systems_.size(); ++i) {
        const NavPos& q = systems_[i].pos;
        bool same = true;
        for (int k = 0; k < 3; ++k)
            same = same && int(q[size_t(3 + k)] & 15) == quad_[size_t(k)] && int(q[size_t(6 + k)] & 15) == cursor_[size_t(k)];
        if (same) return int(i);
    }
    return -1;
}

std::string NavStation::cell_id(const NavPos& pos) {
    char b[16];
    std::snprintf(b, sizeof b, "cell%x%x%x%x%x%x", pos[3] & 15u, pos[4] & 15u, pos[5] & 15u, pos[6] & 15u, pos[7] & 15u, pos[8] & 15u);
    return b;
}

int NavStation::cell_index() {
    if (const int i = cursor_system(); i >= 0) return i;
    NavPos p{};
    for (size_t k = 0; k < 3; ++k) { p[3 + k] = NavPos::value_type(quad_[k]); p[6 + k] = NavPos::value_type(cursor_[k]); }
    systems_.push_back({cell_id(p), "", p});
    return int(systems_.size()) - 1;
}

} // namespace sfa::engine
