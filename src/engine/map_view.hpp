#pragma once
// Map widget of the original (module 0x538630–0x53d000), shared by navigation, Helm and Science.
// Pure computation without drawing: picture field, camera (object [0x606f74], matrix +0x68, position +0xbc), rotation, projection.
#include <array>
#include <cstdint>

namespace sfa::engine {

class MapView {
public:
    // picture field from the call of 0x538630 (navigation 0x4549e4: x 0x22, y 0x4e, width 0x13e, height 0xf2)
    MapView(int x, int y, int w, int h);

    int x() const { return x_; }
    int y() const { return y_; }
    int w() const { return w_; }
    int h() const { return h_; }

    // 0x538c90(x, y, z): camera on the line through (x, y, z), looking at the origin, up = +Y (0x57d400(2, 1, 0, 1))
    void look_from(double x, double y, double z);
    // 0x539640 on a change of mode: bring the position to length 1 (0x57ae10), then distance = size · 3.5 (0x5a8108)
    void set_size(double size);
    double distance() const { return dist_; }
    double base_distance() const { return base_; }   // 0x60712c: distance when last set (0x5396d5)
    // 0x5390f0(z): position *= 1 − z (0x57b210), distance := |position| (0x57add0 → 0x607020)
    void zoom(double z);

    // 0x539130: turn rate of the buttons (0x60705c, 0x60710c); 0x539640 applies it at most every 0x21 ms through 0x538bb0
    void set_spin(int dx, int dy) { spin_dx_ = dx; spin_dy_ = dy; }
    int spin_dx() const { return spin_dx_; }
    int spin_dy() const { return spin_dy_; }
    void tick(uint32_t now_ms);
    // 0x538bb0: mouse movement (dx, dy) → angle |(dx/640, dy/480)| · 2 (0x5a80f0) around the axis (dy, dx, 0) in the camera frame,
    // matrix := matrix · R (0x57b600, 0x57b090), position := matrix · (0, 0, −distance) (0x57aed0)
    void rotate(int dx, int dy);

    // columns of the camera matrix in world coordinates: 0 right, 1 up, 2 viewing direction
    const std::array<double, 9>& matrix() const { return m_; }
    const std::array<double, 3>& position() const { return pos_; }

    // perspective 0x5432f0/0x582ba0 with opening angle 0x3f860a92 (60°) over the larger side of the field (0x582a10); false behind the camera
    // depth: depth in the camera frame (z), for the depth fog of the points (0x5869e0)
    bool project(double wx, double wy, double wz, double& sx, double& sy, double* depth = nullptr) const;
    // 0x582e10: ray through the pixel (sx, sy) – camera direction ((sx − centre)/f, −(sy − centre)/f, 1), rotated into the world
    // (0x57aed0) and brought to length 1; the origin is the camera position ([camera]+0xbc)
    std::array<double, 3> ray(double sx, double sy) const;

    double focal() const;   // 0x582a10: focal length over the larger side

private:
    int x_, y_, w_, h_;
    std::array<double, 9> m_{1, 0, 0, 0, 1, 0, 0, 0, 1};   // line by line
    std::array<double, 3> pos_{0, 0, -1};
    double dist_ = 0, base_ = 0;
    int spin_dx_ = 0, spin_dy_ = 0;
    uint32_t last_ms_ = 0;
};

} // namespace sfa::engine
