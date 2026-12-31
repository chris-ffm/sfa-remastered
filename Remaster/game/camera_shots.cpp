#include "camera_shots.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::remaster {

namespace {
using game::Mat3;
using game::Vec3;
constexpr double kPi = 3.14159265358979, kDeg = kPi / 180;
constexpr Vec3 kEnterprise{.46, .23, 1};   // width, height and length of the hull the tables are measured on
constexpr double kClear = .03;             // ship lengths between camera and hull

double ease(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * (3 - 2 * t); }
double length(const Vec3& v) { return std::hypot(v[0], v[1], v[2]); }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec3 mul(const Vec3& v, double k) { return {v[0] * k, v[1] * k, v[2] * k}; }
Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 unit(const Vec3& v) { return mul(v, 1 / std::max(length(v), 1e-9)); }
Vec3 to_ship(const Mat3& m, const Vec3& v) { return {m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]}; }

Mat3 look(const Vec3& ahead, const Vec3& up) {
    const Vec3 z = unit(ahead), x = unit(cross(up, z)), y = cross(z, x);
    return {x[0], y[0], z[0], x[1], y[1], z[1], x[2], y[2], z[2]};
}

Vec3 swing(const Vec3& a, const Vec3& b, double t) {   // unit vectors, on the shortest way
    const double angle = std::acos(std::clamp(dot(a, b), -1.0, 1.0));
    if (angle < 1e-6) return b;
    if (angle > kPi - 1e-3) return swing(a, unit(add(b, {.01, .02, 0})), t);   // exactly opposite: any side
    return unit(add(mul(a, std::sin((1 - t) * angle)), mul(b, std::sin(t * angle))));
}

// smooth curve through the values of the keys (cubic, slopes from the neighbours; standing at both ends)
template <class Get> double along(const std::vector<ShotKey>& k, double t, Get get) {
    if (t <= k.front().t) return get(k.front());
    if (t >= k.back().t) return get(k.back());
    size_t i = 0;
    while (k[i + 1].t <= t) ++i;
    const auto slope = [&](size_t n) {
        if (n == 0 || n + 1 == k.size()) return 0.0;
        const double a = (get(k[n]) - get(k[n - 1])) / (k[n].t - k[n - 1].t), b = (get(k[n + 1]) - get(k[n])) / (k[n + 1].t - k[n].t);
        return a * b <= 0 ? 0.0 : 2 * a * b / (a + b);   // no overshoot
    };
    const double h = k[i + 1].t - k[i].t, u = (t - k[i].t) / h, v = 1 - u;
    return (1 + 2 * u) * v * v * get(k[i]) + u * v * v * h * slope(i) + u * u * (3 - 2 * u) * get(k[i + 1]) - u * u * v * h * slope(i + 1);
}
Vec3 along(const std::vector<ShotKey>& k, double t, Vec3 ShotKey::*part) {
    Vec3 r{};
    for (size_t i = 0; i < 3; ++i) r[i] = along(k, t, [&](const ShotKey& s) { return (s.*part)[i]; });
    return r;
}
} // namespace

bool ShotZone::contains(const Vec3& p) const { return length(sub(p, pos)) < radius; }
ShotZone station_zone(const Vec3& station, double radius) { return {station, 8 * radius}; }
ShotZone sunrise_zone(const Vec3& planet, double radius, const Vec3& sun) {
    const Vec3 away = unit(sub(planet, sun)), side = unit(cross({0, 1, 0}, away));
    return {add(planet, add(mul(away, 3.5 * radius), mul(side, 2.3 * radius))), 1.1 * radius};   // nowhere closer than the warning of the game (2.5 radii)
}

const std::vector<Shot>& camera_shots() {
    static const std::vector<Shot> shots{
        {"sun", Backdrop::SunAndPlanet, 0, {   // The Motion Picture: out of the light of the sun above the planet, then over the bow
            {0, {0, .25, 3}, {0, 0, 0}, 0, 1}, {4.5, {0, .2, 2}, {0, 0, 0}, 0, 1}, {9, {0, .13, 1.25}, {0, 0, .1}, 0, 0},
            {12, {0, .17, .85}, {0, .04, .2}, 0, 0}, {16, {0, .2, .62}, {0, .07, .1}, 0, 0}}},
        {"dock", Backdrop::Station, 17, {      // The Search for Spock: the ship becomes small in front of the station
            {0, {.45, .55, -.6}, {.05, 0, .1}, 0, 0}, {5, {.9, 1.1, -1.4}, {0, 0, 0}, 0, .15}, {10, {1.6, 1.6, -3}, {0, 0, 0}, 0, .8}, {15, {2.4, 1.8, -5}, {0, 0, 0}, 0, 1}}},
        {"farewell", Backdrop::Sun, 0, {       // The Undiscovered Country: past the bridge and a nacelle, then the ship in front of the sun
            {0, {-.3, .17, .6}, {-.05, .05, .1}, 0, 0}, {3, {-.42, .16, .0}, {0, .02, .1}, 0, 0}, {6, {-.62, .14, -.75}, {0, 0, .05}, 0, 0},
            {10, {-.75, .1, -1.7}, {0, 0, 0}, 0, 1}, {17, {-1, .1, -4.5}, {0, 0, 0}, 0, 1}}},
        {"nebula", Backdrop::Nebula, 12, {     // First Contact: from the side in front of the nebula, then over the camera
            {0, {1.6, .1, .2}, {0, 0, 0}, 0, .9}, {6, {1.25, .12, .6}, {0, 0, 0}, 0, .7}, {10, {.65, .02, 1.05}, {0, 0, .15}, -18, .15},
            {13, {.22, -.16, .75}, {0, -.02, .1}, -28, 0}, {16, {.14, -.24, .25}, {.02, -.04, -.35}, -12, 0}}},
        {"tos", Backdrop::None, 0, {           // The Cage: from the front quarter to the bridge
            {0, {.85, -.1, .75}, {0, 0, 0}, 0, 0}, {3, {.6, .02, .72}, {0, .01, .1}, 0, 0}, {5.5, {.33, .16, .62}, {0, .07, .2}, 0, 0}, {8.5, {.14, .16, .43}, {0, .11, .2}, 0, 0}}},
        {"tng", Backdrop::None, 0, {           // The Next Generation: sinks into the picture from above and passes below
            {0, {0, -.45, 2.2}, {0, -.75, 0}, 0, 0}, {5, {0, -.25, 1.6}, {0, -.12, 0}, 0, 0}, {9, {0, .0, 1.15}, {0, 0, 0}, 0, 0},
            {12, {0, .13, .85}, {0, .05, 0}, 0, 0}, {15, {0, .19, .62}, {0, .09, 0}, 0, 0}}},
        {"flyby", Backdrop::None, 0, {         // The Motion Picture: close below the saucer, past the deflector, back to the whole ship
            {0, {.14, -.13, .62}, {.02, .02, .25}, 0, 0}, {4, {.2, -.14, .42}, {.0, .0, .1}, 40, 0}, {7.5, {.3, -.14, .22}, {.0, -.03, -.05}, 25, 0},
            {11, {.42, -.17, -.1}, {0, -.02, .0}, 0, 0}, {17, {.8, -.33, -1.05}, {0, 0, .05}, 0, 0}}},
        {"above", Backdrop::None, 0, {         // Into Darkness: from above down behind the nacelles
            {0, {-.35, 1.25, -.25}, {0, 0, .05}, 28, 0}, {4, {-.45, .75, -.7}, {0, 0, .05}, 18, 0}, {8, {-.42, .25, -1.05}, {0, 0, 0}, 4, 0}, {11, {-.35, .1, -1.1}, {0, .02, 0}, 0, 0}}},
    };
    return shots;
}

const Shot& warp_shot() {
    static const Shot shot{"warp", Backdrop::None, 0, {{0, {-.4, .8, -.65}, {0, 0, .05}, 18, 0}, {1, {-.35, .12, -1.15}, {0, .02, 0}, 0, 0}}};
    return shot;   // times 0–1: the length follows the turn before the jump
}

// ------------------------------------------------------------------ hull
HullField::HullField(const formats::Lwo& mesh) {
    if (mesh.points.empty()) return;
    Vec3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    for (const auto& p : mesh.points) for (size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], double(p[i])); hi[i] = std::max(hi[i], double(p[i])); }
    for (size_t i = 0; i < 3; ++i) { mid_[i] = (lo[i] + hi[i]) / 2; size_[i] = std::max(hi[i] - lo[i], 1e-3); }
    cells_.assign(size_t(kCells * kCells), {1e30f, -1e30f});
    const auto cell = [&](double v, size_t axis) { return std::clamp(int((v - lo[axis]) / size_[axis] * kCells), 0, kCells - 1); };
    const double step = std::min(size_[0], size_[2]) / kCells / 2;
    for (const auto& poly : mesh.polys)
        for (size_t k = 2; k < poly.verts.size(); ++k) {
            const auto point = [&](size_t i) { const auto& p = mesh.points[poly.verts[i]]; return Vec3{double(p[0]), double(p[1]), double(p[2])}; };
            const Vec3 a = point(0), ab = sub(point(k - 1), a), ac = sub(point(k), a);
            const int n = std::clamp(int(std::max({length(ab), length(ac), length(sub(ab, ac))}) / step) + 1, 1, 4 * kCells);
            for (int i = 0; i <= n; ++i)
                for (int j = 0; j <= n - i; ++j) {
                    const Vec3 p = add(a, add(mul(ab, double(i) / n), mul(ac, double(j) / n)));
                    auto& c = cells_[size_t(cell(p[2], 2) * kCells + cell(p[0], 0))];
                    c = {std::min(c[0], float(p[1])), std::max(c[1], float(p[1]))};
                }
        }
}

Vec3 HullField::place(const Vec3& q) const {
    const double whole = std::max(size_[2], size_[0]), far = ease((length(q) - .7) / .9);   // near: follow the shape, far: keep the angle
    Vec3 p = mid_;
    for (size_t i = 0; i < 3; ++i) p[i] += q[i] * (size_[i] / kEnterprise[i] * (1 - far) + whole * far);
    return p;
}

double HullField::push(const Vec3& p) const {
    if (cells_.empty()) return 0;
    const double clear = kClear * size_[2];
    double low = 1e30, high = -1e30;
    const auto range = [&](size_t axis) {
        const double at = (p[axis] - mid_[axis]) / size_[axis] + .5, more = clear / size_[axis];
        return std::pair{std::max(0, int(std::floor((at - more) * kCells))), std::min(kCells - 1, int(std::floor((at + more) * kCells)))};
    };
    const auto [x0, x1] = range(0);
    const auto [z0, z1] = range(2);
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            const auto& c = cells_[size_t(z * kCells + x)];
            low = std::min(low, double(c[0])); high = std::max(high, double(c[1]));
        }
    if (low > high || p[1] > high + clear || p[1] < low - clear) return 0;
    return p[1] >= (low + high) / 2 ? high + clear - p[1] : low - clear - p[1];
}

// ------------------------------------------------------------------ path
ShotPath::ShotPath(const Shot& shot, const HullField& hull, const std::optional<Vec3>& backdrop) : shot_(&shot), hull_(&hull) {
    std::vector<double> up(kSteps + 1), down(kSteps + 1);
    for (size_t i = 0; i <= kSteps; ++i) {
        const double d = hull.push(raw(seconds() * double(i) / kSteps, backdrop, 0).pos);
        up[i] = std::max(d, 0.0); down[i] = std::max(-d, 0.0);
    }
    const auto spread = [](std::vector<double>& v) {   // widen, then average over the same width: never less than needed
        constexpr int kWide = 9;
        const int n = int(v.size());
        const std::vector<double> a = v;
        std::vector<double> b(v.size());
        for (int i = 0; i < n; ++i) for (int k = std::max(0, i - kWide); k <= std::min(n - 1, i + kWide); ++k) b[size_t(i)] = std::max(b[size_t(i)], a[size_t(k)]);
        for (int i = 0; i < n; ++i) {
            double sum = 0, weight = 0;
            for (int k = -kWide; k <= kWide; ++k) { const double w = 1 + std::cos(k * kPi / (kWide + 1)); sum += w * b[size_t(std::clamp(i + k, 0, n - 1))]; weight += w; }
            v[size_t(i)] = sum / weight;
        }
    };
    spread(up); spread(down);
    lift_.resize(up.size());
    for (size_t i = 0; i < up.size(); ++i) lift_[i] = up[i] - down[i];
}

ShotPath::Pose ShotPath::raw(double t, const std::optional<Vec3>& backdrop, double lift) const {
    const auto& k = shot_->keys;
    Pose r;
    const Vec3 centre = hull_->place({0, 0, 0});
    r.pos = hull_->place(along(k, t, &ShotKey::at));
    if (const double face = backdrop ? along(k, t, [](const ShotKey& s) { return s.face; }) : 0; face > 0) {
        const Vec3 way = sub(r.pos, centre), back = mul(unit(*backdrop), -1);
        const Vec3 side = unit(cross(std::fabs(back[1]) > .95 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, back));
        const double a = shot_->aside * kDeg;
        const Vec3 to = unit(add(mul(back, std::cos(a)), add(mul(side, std::sin(a)), Vec3{0, std::sin(a) * .35, 0})));
        r.pos = add(centre, mul(swing(unit(way), to, face), length(way)));
    }
    r.pos[1] += lift;
    r.rot = game::mat_mul(look(sub(hull_->place(along(k, t, &ShotKey::look)), r.pos), {0, 1, 0}),
                          game::rotation_from_vector({0, 0, along(k, t, [](const ShotKey& s) { return s.roll; }) * kDeg}));
    return r;
}

ShotPath::Pose ShotPath::at(double t, const std::optional<Vec3>& backdrop) const {
    const double f = std::clamp(t / seconds(), 0.0, 1.0) * kSteps;
    const size_t i = std::min(size_t(f), size_t(kSteps - 1));
    return raw(t, backdrop, lift_[i] + (lift_[i + 1] - lift_[i]) * (f - double(i)));
}

// ------------------------------------------------------------------ running shot
const HullField& CameraShots::hull(const formats::Lwo& mesh) {
    if (hull_mesh_ != &mesh || hull_points_ != mesh.points.size()) { hull_ = HullField(mesh); hull_mesh_ = &mesh; hull_points_ = mesh.points.size(); }
    return hull_;
}

std::optional<Vec3> CameraShots::backdrop(const Frame& f) const {
    const auto& b = f.backdrops[size_t(shot_->backdrop)];
    return b ? std::optional(to_ship(f.rot, unit(*b))) : std::nullopt;
}

std::string CameraShots::start(const std::string& name, double second, const Frame& f, uint32_t ms) {
    if (!f.active || !f.mesh || f.mesh->points.empty()) return "only in the full screen HUD of the remaster";
    const auto& all = camera_shots();
    const auto fits = [&](const Shot& s) { return s.backdrop == Backdrop::None || f.backdrops[size_t(s.backdrop)]; };
    const Shot* found = nullptr;
    if (name.empty()) {
        for (const Shot& s : all) if (needs_zone(s.backdrop) && fits(s) && &s != zone_shot_ && !found) found = &s;
        zone_shot_ = found;
        for (size_t i = 0; i < all.size() && !found; ++i)
            if (const size_t n = (size_t(next_) + i) % all.size(); fits(all[n]) && !needs_zone(all[n].backdrop)) { found = &all[n]; next_ = int(n) + 1; }
    } else for (const Shot& s : all) if (name == s.name) found = &s;
    if (!found) return "unknown shot";
    if (!fits(*found)) return found->backdrop == Backdrop::SunAndPlanet ? "only in the zone behind a planet (radar)" : found->backdrop == Backdrop::Sun ? "needs a sun"
                            : found->backdrop == Backdrop::Station ? "only in the zone around a station (radar)" : "needs a gas nebula in the sky";
    shot_ = found;
    path_ = ShotPath(*shot_, hull(*f.mesh), backdrop(f));
    hold_ = second < 0 ? -1 : std::min(second, path_.seconds() - .001);
    time_ = hold_ >= 0 ? hold_ : -kCut;
    last_ = ms;
    alert_ = f.alert;
    dialog_ = f.dialog;
    return {};
}

void CameraShots::stop() { if (shot_) { time_ = std::max(time_, path_.seconds()); hold_ = -1; } }

void CameraShots::update_warp(const Frame& f, double dt) {
    if (!warp_) {
        shot_ = &warp_shot();
        path_ = ShotPath(*shot_, hull(*f.mesh), {});
        time_ = 0; hold_ = -1;
        warp_ = true; away_ = false;
    }
    hud_ = 1; glow_ = 0;
    if (!away_) {
        time_ += dt / std::max(f.turn, .5);
        const auto pose = path_.at(std::min(time_, 1.0), {});
        engine::ExternalView v;
        v.pos = add(f.pos, game::mat_vec(f.rot, pose.pos));
        v.rot = game::mat_mul(f.rot, pose.rot);
        v.own = v.clear_low = true;
        view_ = v;
        away_ = f.jump;
        return;
    }
    // the camera stays behind and turns after the ship
    const Vec3 up{view_->rot[1], view_->rot[4], view_->rot[7]};
    if (const Vec3 way = sub(f.pos, view_->pos); length(way) > 1) view_->rot = look(way, up);
}

void CameraShots::update(const Frame& f, uint32_t ms) {
    const double dt = std::min(ms - last_, 200u) / 1000.0;   // do not jump after a loading pause
    last_ = ms;
    if (f.warp && f.mesh && !f.mesh->points.empty()) { update_warp(f, dt); return; }
    if (warp_) { warp_ = away_ = false; shot_ = nullptr; }
    view_.reset();
    hud_ = 1; glow_ = 0;
    if (!shot_) return;
    if (!f.active || !f.mesh) { shot_ = nullptr; return; }
    if (running() && (f.alert != alert_ || (f.dialog && !dialog_) || f.hit)) stop();
    dialog_ = f.dialog;
    if (hold_ < 0) time_ += dt;
    const double end = path_.seconds();
    if (time_ >= end + kCut) { shot_ = nullptr; return; }
    const double cut = std::min(std::fabs(time_), std::fabs(time_ - end));
    if (hold_ < 0) glow_ = float(ease(1 - cut / kCut));
    hud_ = time_ < 0 ? float(ease(-time_ / kCut)) : time_ < end ? 0.f : float(ease((time_ - end) / kCut));
    if (time_ < 0 || time_ >= end) return;
    const auto pose = path_.at(time_, backdrop(f));
    engine::ExternalView v;
    v.pos = add(f.pos, game::mat_vec(f.rot, pose.pos));
    v.rot = game::mat_mul(f.rot, pose.rot);
    v.own = v.clear_low = true;
    view_ = v;
}

} // namespace sfa::remaster
