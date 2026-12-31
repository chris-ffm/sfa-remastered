#include "engine/map_view.hpp"

#include <cmath>

namespace sfa::engine {

namespace {
constexpr double kFov = 1.0471975511965976;     // 0x3f860a92, opening angle across the field width (checked against the picture of the original)
} // namespace

MapView::MapView(int x, int y, int w, int h) : x_(x), y_(y), w_(w), h_(h) {}

void MapView::look_from(double x, double y, double z) {
    // 0x538c90: direction (x, y, z) into the position, length = distance 0x607020 (if 0, the length of the vector, 0x57add0)
    const double len = std::sqrt(x * x + y * y + z * z);
    if (len == 0) return;
    if (dist_ == 0) dist_ = len;
    pos_ = {x / len * dist_, y / len * dist_, z / len * dist_};
    // 0x57d400(2, 1, 0, 1): look at the origin, aligned up towards +Y; result for (1, 1, −1) checked with gdb
    // (matrix cam+0x68 = right (0.7071, 0, 0.7071), up (−0.4082, 0.8165, 0.4082), front (−0.5774, −0.5774, 0.5774))
    const double f[3] = {-x / len, -y / len, -z / len};
    double u[3] = {-f[1] * f[0], 1 - f[1] * f[1], -f[1] * f[2]};
    const double ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (double& v : u) v /= ul;
    const double r[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};
    m_ = {r[0], u[0], f[0], r[1], u[1], f[1], r[2], u[2], f[2]};
}

void MapView::set_size(double size) {
    const double len = std::sqrt(pos_[0] * pos_[0] + pos_[1] * pos_[1] + pos_[2] * pos_[2]);
    dist_ = base_ = size * 3.5;    // 0x5a8108
    if (len != 0) for (double& v : pos_) v = v / len * dist_;
}

void MapView::zoom(double z) {
    for (double& v : pos_) v *= 1 - z;
    dist_ = std::sqrt(pos_[0] * pos_[0] + pos_[1] * pos_[1] + pos_[2] * pos_[2]);
}

void MapView::tick(uint32_t now_ms) {
    if (now_ms - last_ms_ < 0x21) return;
    last_ms_ = now_ms;
    if (spin_dx_ || spin_dy_) rotate(spin_dx_, spin_dy_);
}

void MapView::rotate(int dx, int dy) {
    // screen size 0x6072f4/0x6072f8 (640 x 480)
    const double a = double(dx) / 640.0 * 2.0, b = double(dy) / 480.0 * 2.0;
    const double ang = std::sqrt(a * a + b * b);
    if (ang == 0) return;
    const double x = b / ang, y = a / ang, z = 0;
    const double c = std::cos(ang), s = std::sin(ang), t = 1 - c;
    // 0x57b600: rotation matrix around the axis, row by row
    const double r[9] = {t * x * x + c, t * x * y - s * z, t * x * z + s * y,
                         t * x * y + s * z, t * y * y + c, t * y * z - s * x,
                         t * x * z - s * y, t * y * z + s * x, t * z * z + c};
    std::array<double, 9> n{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            n[size_t(i * 3 + j)] = m_[size_t(i * 3)] * r[j] + m_[size_t(i * 3 + 1)] * r[3 + j] + m_[size_t(i * 3 + 2)] * r[6 + j];
    m_ = n;
    for (int i = 0; i < 3; ++i) pos_[size_t(i)] = -dist_ * m_[size_t(i * 3 + 2)];
}

// 0x582a10: aspect ratio +0xc = (480 / 640) · 4/3 = 1 (0x5386c3); focal length over the larger side of the field
// (h < w: w / (2 · tan(angle / 2)), otherwise h / (2 · tan(angle / 2)))
double MapView::focal() const { return (h_ < w_ ? w_ : h_) / (2.0 * std::tan(kFov / 2)); }

bool MapView::project(double wx, double wy, double wz, double& sx, double& sy, double* depth) const {
    const double d[3] = {wx - pos_[0], wy - pos_[1], wz - pos_[2]};
    double c[3];
    for (int k = 0; k < 3; ++k) c[k] = d[0] * m_[size_t(k)] + d[1] * m_[size_t(3 + k)] + d[2] * m_[size_t(6 + k)];
    if (c[2] <= 1.0) return false;    // front plane 1.0 (0x539700)
    if (depth) *depth = c[2];
    const double f = focal();
    sx = x_ + w_ / 2 + f * c[0] / c[2];
    sy = y_ + h_ / 2 - f * c[1] / c[2];
    return true;
}

std::array<double, 3> MapView::ray(double sx, double sy) const {
    const double f = focal();
    const double c[3] = {(sx - x_ - w_ / 2) / f, -(sy - y_ - h_ / 2) / f, 1.0};
    std::array<double, 3> d{};
    for (int i = 0; i < 3; ++i) d[size_t(i)] = m_[size_t(i * 3)] * c[0] + m_[size_t(i * 3 + 1)] * c[1] + m_[size_t(i * 3 + 2)] * c[2];
    const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (double& v : d) v /= l;
    return d;
}

} // namespace sfa::engine
