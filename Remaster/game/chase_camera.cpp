#include "chase_camera.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sfa::remaster {

namespace {
using game::Mat3;
using game::Vec3;
constexpr double kDeg = 3.14159265358979 / 180;
const double kFocal = 320 / std::tan(30 * kDeg) / 480;   // focal length of the full screen HUD in picture heights (60° on 640 of 480 lines)
constexpr double kAim = 400;                             // ms: camera onto the line of fire and back
constexpr double kOutside = .34;                         // fraction of the travel from which the camera has left the hull

double ease(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * (3 - 2 * t); }
double hump(double t, double mid, double width) { return std::exp(-std::pow((t - mid) / width, 2)); }
double length(const Vec3& v) { return std::hypot(v[0], v[1], v[2]); }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec3 unit(const Vec3& v) { const double l = std::max(length(v), 1e-9); return {v[0] / l, v[1] / l, v[2] / l}; }
Vec3 column(const Mat3& m, size_t c) { return {m[c], m[c + 3], m[c + 6]}; }

Mat3 look(const Vec3& ahead, const Vec3& up) {
    const Vec3 z = unit(ahead), x = unit(cross(up, z)), y = cross(z, x);
    return {x[0], y[0], z[0], x[1], y[1], z[1], x[2], y[2], z[2]};
}

// a → b on the shortest way: rotation axis and angle of aᵀ·b
Mat3 between(const Mat3& a, const Mat3& b, double t) {
    const Mat3 at{a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8]}, d = game::mat_mul(at, b);
    Vec3 axis{d[7] - d[5], d[2] - d[6], d[3] - d[1]};
    const double s = length(axis) / 2, c = (d[0] + d[4] + d[8] - 1) / 2, angle = std::atan2(s, c);
    if (s < 1e-6) {
        if (c > 0) return b;
        axis = {0, 1, 0};   // exactly opposite: over the side
    }
    axis = unit(axis);
    return game::mat_mul(a, game::rotation_from_vector({axis[0] * angle * t, axis[1] * angle * t, axis[2] * angle * t}));
}
} // namespace

void ChaseCamera::update(const Setup& s, const Frame& f, uint32_t ms) {
    const double dt = std::min(ms - last_, 50u);   // do not jump after a loading pause
    last_ = ms;
    view_.reset();
    glow_ = blur_ = 0;
    hud_ = 1;
    if (!f.active || f.radius <= 0) {
        was_active_ = zoom_ = false;
        near_ = 0;
        return;
    }
    if (!was_active_) out_ = chase_ && (!f.hold || outside_) ? 1 : 0;   // out of menu, film, station without travel; from the bridge only after the travel through the viewer
    was_active_ = true;
    outside_ = false;
    const double before = out_, near_before = near_;
    if (!f.hold) out_ = std::clamp(out_ + (chase_ ? dt : -dt) / kPull, 0.0, 1.0);
    if (!f.target) zoom_ = false;
    else {
        if (target_ && target_->id != f.target->id) near_ = 0;   // new target: the flight starts at the ship again
        target_ = f.target;
    }
    near_ = std::clamp(near_ + (zoom_ ? dt : -dt) / kFly, 0.0, 1.0);
    if (near_ <= 0 && !f.target) target_.reset();

    // leading rotation: follows the turn rate, at full turn up to the limit, after that only the picture turns
    const auto part = [&](size_t i) { return f.max_ang[i] > 0 ? std::clamp(f.ang[i] / f.max_ang[i], -1.0, 1.0) : 0.0; };
    const double follow = 1 - std::exp(-dt / 280);
    pitch_ += (part(0) * s.turn * kDeg - pitch_) * follow;
    yaw_ += (part(1) * s.turn * kDeg - yaw_) * follow;
    roll_ += (std::clamp(part(2) - part(1), -1.0, 1.0) * s.bank * kDeg - roll_) * follow;
    const double lean = ease(out_);
    lean_ = game::mat_mul(game::mat_mul(game::rotation_from_vector({0, yaw_ * lean, 0}), game::rotation_from_vector({pitch_ * lean, 0, 0})),
                          game::rotation_from_vector({0, 0, roll_ * lean}));

    if (out_ != before || (out_ > 0 && out_ < 1)) {
        glow_ = float(hump(out_, kOutside, .13));
        blur_ = float(hump(out_, .45, .25));
        hud_ = float(1 - ease(std::min(out_, 1 - out_) / .2));
    }
    if (out_ <= 0 && near_ <= 0) return;

    if (f.aim) aim_near_ = aim_ > 0 ? aim_near_ + (1 / std::max(*f.aim, 1.0) - aim_near_) * follow : 1 / std::max(*f.aim, 1.0);
    aim_ = std::clamp(aim_ + (f.aim ? dt : -dt) / kAim, 0.0, 1.0);

    // chase: first upwards out of the hull, then backwards
    const double away = 2 * f.radius * kFocal / (s.size / 100), low = std::atan((s.low / 100 - .5) / kFocal);
    double tilt = s.tilt * kDeg;
    if (aim_ > 0) {   // the ship stays at its place in the picture, only the look down changes until the line of fire passes the centre
        double a = tilt;
        for (int i = 0; i < 20; ++i) a = std::atan2(away * std::sin(a + low), 1 / aim_near_ + away * std::cos(a + low));
        tilt += (a - tilt) * ease(aim_);
    }
    const double below = tilt + low;
    const double t = ease(out_), up = away * std::sin(below) * std::sin(t * 90 * kDeg), back = away * std::cos(below) * t * t;
    engine::ExternalView v;
    for (size_t i = 0; i < 3; ++i) v.pos[i] = f.pos[i] + f.rot[i * 3 + 1] * up - f.rot[i * 3 + 2] * back;
    v.rot = game::mat_mul(f.rot, game::rotation_from_vector({tilt * t, 0, 0}));
    v.own = out_ > kOutside;
    v.clear_low = out_ > .5;
    v.aimed = near_ <= 0;

    if (near_ > 0 && target_) {   // flight to the target: the view swings first, the distance shrinks uniformly in proportion
        const Vec3 way{v.pos[0] - target_->pos[0], v.pos[1] - target_->pos[1], v.pos[2] - target_->pos[2]};
        const double from = std::max(length(way), 1.0), to = std::min(from, 2 * target_->radius * kFocal / (s.zoom / 100));
        const double dist = from * std::pow(to / from, ease(near_));
        for (size_t i = 0; i < 3; ++i) v.pos[i] = target_->pos[i] + way[i] / from * dist;
        v.rot = between(v.rot, look({-way[0], -way[1], -way[2]}, column(f.rot, 1)), ease(near_ / .45));
        if (near_ != near_before) blur_ = std::max(blur_, float(.6 * hump(near_, .6, .22)));
        v.own = v.own || length({v.pos[0] - f.pos[0], v.pos[1] - f.pos[1], v.pos[2] - f.pos[2]}) > 1.5 * f.radius;
    }
    view_ = v;
}

} // namespace sfa::remaster
