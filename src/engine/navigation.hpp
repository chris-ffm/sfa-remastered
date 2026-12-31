#pragma once
// Navigation station (original: module 0x454070–0x457100, entry doNav 0x53d880, loop 0x4541f0).
// Pure logic without display: system list with positions, selection, course, warp factor slider, distance, map view.
#include "data/starsystem.hpp"
#include "engine/map_view.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::engine {

// position of a system: QSS chunk of the .SYS file = quadrant (3), sector (3), grid (3), 0..15 per axis.
// cell = (quadrant * 16 + sector) * 16 + grid (FUN_00456810).
using NavPos = std::array<uint32_t, 9>;

constexpr double kParsecPerCell = 0.3125;        // 0x5a6308
constexpr double kLightYearsPerParsec = 3.26;    // 0x5a6310
constexpr double kMaxWarpFactor = 9.9;           // 0x5a62dc: upper end of the slider
constexpr double kNoWarpMax = 5.0;               // 0x40a00000: default without a navigation/warp system

// FUN_00456810: distance in light years (cell distance * 0.3125 * 3.26)
double nav_distance_ly(const NavPos& a, const NavPos& b);
// display "Distance" (FUN_00455490): light years * (1 / 3.26) = parsec
double nav_distance_parsec(const NavPos& a, const NavPos& b);
// FUN_00456770: factorial for real values, exp(gammln(w + 1)) with the 5 coefficient Lanczos approximation of the original
double warp_factorial(double w);
// FUN_00456740: time = distance / warp!, at warp 0: -1 (constant 0x5a62c8)
double nav_time_at_warp(double warp, double distance_ly);
// slider (0x456540): mouse row y (0..h-1, from the top) → warp factor, limited to the maximum of the ship
constexpr int kSliderX = 0x170, kSliderY = 0x53, kSliderW = 0x0d, kSliderH = 0x109;
double warp_from_slider(int y, double max_warp);
int slider_from_warp(double w);                       // opposite direction for the display (row from the top)

struct NavSystem {
    std::string id;      // file name without suffix, lower case
    std::string name;    // display name (NAME chunk)
    NavPos pos{};
};

class NavStation {
public:
    NavStation(std::vector<NavSystem> systems, NavPos ship_pos, std::string ship_system, double max_warp);

    const std::vector<NavSystem>& systems() const { return systems_; }
    const NavPos& ship_pos() const { return ship_pos_; }
    int ship_index() const;                             // index of the current system or -1

    // selection (pointer over the map) → button COURSE sets the course (0x456660/0x4558a0), ENGAGE ends the station (0x456700)
    int selected() const { return sel_; }
    void select(int i) { sel_ = i >= 0 && i < int(systems_.size()) ? i : -1; panel_ = sel_; }
    void show_ship_system() { panel_ = ship_index(); }                 // 0x454a3e: display only, no pick (COURSE reads the pick, 0x456660)
    int panel() const { return panel_; }                               // selection field 0x601150 with [0x5c5f34], −1 empty; COURSE empties it (0x45595d), the pick stays
    bool set_course();                                  // COURSE: false without a selection
    void set_course(int system, int body);               // 0x4558a0 with a finished target (setup: warp destination of the ship including body +0x24)
    int course() const { return course_; }
    bool has_course() const { return course_ >= 0; }
    bool execute();                                     // ENGAGE: only with a course (flag 0x5c5f30); ends the station
    bool done() const { return done_; }
    bool warp_requested() const { return warp_requested_; }   // 0x5c5f38: after leaving start the warp to the course target with warp()
    void leave() { done_ = true; }                      // leaving without warp (region "Exit")

    double warp() const { return warp_; }
    double max_warp() const { return max_warp_; }
    void set_warp_from_slider(int y) { warp_ = warp_from_slider(y, max_warp_); }
    void set_warp(double w) { warp_ = w; }
    // distance to the selection or (without a selection) to the course, in parsec; negative = nothing chosen
    double distance_parsec() const;
    const NavSystem* target() const;                    // selection, otherwise course

    // map view (button groups 0x455a00): group "Position" on the left (callback 0x456280, cases 0..5: +Y, −Y, −X, +X, +Z, −Z → call 0x538f50),
    // group "Rotation" on the right (callback 0x4540b0): cases 0..3 set the turn rate 0x539130 (0, −v), (0, v), (−v, 0), (v, 0) with v = 0x5c5f40,
    // which grows by 5 with every press (at most 100); release 0x4541a9: rate 0, v = 2. Cases 4/5 switch the zoom level in the mask 0x6010e0:
    // 4: galaxy 1 → sector 2 (0x454152), sector 2 → system 4 | 0xa0 (0x454163); 5: system → sector (0x45417b), sector → galaxy (0x45418e).
    // position in galaxy/sector: 0x538f50 moves the map cursor; in the system view (mode 4) they have no effect (0x5393e2).
    // After that the map cell is chosen (0x538fef–0x5390c3: pick 0x606fe0, body −1, result 2 → station 0x454af3 → selection field)
    void press_position(int button);
    void press_rotation(int button);
    void release_rotation() { step_ = 2; map_.set_spin(0, 0); }
    int map_mask() const { return map_mask_; }
    int map_mode() const { return map_mask_ & 7; }        // 1 galaxy, 2 sector, 4 system (dispatcher 0x539360)
    void set_map_mask(int m) { map_mask_ = m; }
    MapView& map() { return map_; }
    const MapView& map() const { return map_; }
    // galaxy table 0x6054b0 (loader 0x5345e0, file quadrant.qad = SYSTEMS/QUADRANT.DAT, 4096 bytes): owner 0..8 per quadrant
    void set_galaxy(const std::vector<uint8_t>& file);
    int galaxy(int x, int y, int z) const { return galaxy_.empty() ? 0 : int(galaxy_[size_t(z * 256 + y * 16 + x)]); }
    // quadrant of the sector view 0x606f68: start from the ship position (0x538630), COURSE sets it to the target quadrant (0x4558a0 → 0x539200)
    const std::array<int, 3>& sector_quadrant() const { return quad_; }
    void set_sector_quadrant(const std::array<int, 3>& q) { quad_ = q; }
    // sector cursor 0x607040: start ship position (ship+0x294), COURSE sets it onto the target (0x539200), position buttons in the sector view
    const std::array<int, 3>& sector_cursor() const { return cursor_; }
    // cell choice with the mouse (0x539640, 0x53a2e0, callbacks 0x53cf00 galaxy / 0x53cb60 sector): a short click (< 125 ms) in the map field
    // switches the choice mode 0x607124 on, in choice mode the target cell 0x607100/0x6070fc/0x607104 follows the mouse pointer, the next
    // short click takes it into the cursor (callback with 2); a press outside the field ends the mode
    bool picking() const { return picking_; }
    void set_picking(bool on);
    // target cell: in choice mode the cell under the pointer, otherwise the cursor
    const std::array<int, 3>& hover() const;
    // 0x53a2e0: ray through the pixel intersects the plane z = target cell (with Shift: y), new x/y or x/z cell
    void hover_at(double sx, double sy, bool shift);
    // callback with 2: target cell → cursor, selection = map position (quadrant, sector cursor); chosen record −1 (0x53905a/0x5392fb)
    void commit_pick();
    // system view, callback 0x53c300 with 2: body hit → [0x607004] = record index, pick 0x606fe0 = map cell with kind 4 ([0x6070e0]);
    // the selection (0x455820) stays (station 0x454b71: debug output only)
    void pick_body(int record) { body_ = record; body_pick_ = true; }
    int picked_body() const { return body_; }
    // target body of the course (0x4558a0: [0x6011a4] = pick+0x24, 0x538d40 → [0x607094]); −1 for a system course (kind 1/2, 0x53905a)
    int course_body() const { return course_body_; }
    // system view 0x539390: known system of the map cell (quadrant 0x606f68, sector cursor 0x607040; galaxy 0x607050 = 0) or −1
    int cursor_system() const;
    // id of a map cell without a .SYS file: "cell" + six hex digits (quadrant, sector); Engine::system creates the system from it
    static std::string cell_id(const NavPos& pos);
    // 0x539640(size): reset the camera only for a changed size ([0x5d06d4], 0x539689); galaxy/sector 8 (push 0x41000000),
    // system the distance from 0x537150 (0x5395c5)
    void set_map_size(double s) { if (s != map_size_) { map_size_ = s; map_.set_size(s); } }
    double map_size() const { return map_size_; }

private:
    int cell_index();                                   // system of the map cell; unknown cells are added as an entry without a name
    void pick_cell();                                   // pick 0x606fe0 = map cell, body −1
    std::vector<NavSystem> systems_;
    NavPos ship_pos_;
    std::string ship_system_;
    double max_warp_, warp_ = 0;
    int sel_ = -1, course_ = -1, step_ = 2;
    int panel_ = -1;
    bool done_ = false, warp_requested_ = false;
    MapView map_{0x22, 0x4e, 0x13e, 0xf2};   // picture field from 0x4549e4
    int map_mask_ = 0x7002;                    // 0x454888
    double map_size_ = 8;
    std::vector<uint8_t> galaxy_;
    std::array<int, 3> quad_{};
    std::array<int, 3> cursor_{};
    std::array<int, 3> hover_{};
    bool picking_ = false;
    int body_ = -1, course_body_ = -1;
    bool body_pick_ = false;   // [0x6070e0] = 4: pick from the system view
};

// sector view (mode 2) of the map widget: star table 16³ (0x533290), per cell entry (colour byte << 16) | (category << 8) | star type,
// −1 = empty. Galaxy vector A (0x607050) is always (0,0,0) (0x53875d, 0x538867, 0x539204); compared with a gdb dump 4096/4096.
struct NavKnown { int32_t hash; int32_t sun; };   // list 0x606b30 (loader 0x5341xx): hash from "QSS ", value from " SUN" (+0x28, otherwise −1)
// generated system of a star without a .SYS file (0x536540): sun and planets from the random numbers with the cell value as seed, so always
// the same. Without a star in the cell empty. The moons (0x536b50) are omitted: the system view shows none (kind 3, 0x5394f6), they are
// drawn after all planets and lie closer than any planet orbit, so they change neither planets nor scale.
data::StarSystem nav_generated_system(int32_t hash);
int32_t nav_hash(const std::array<int, 3>& a, const std::array<int, 3>& b, const std::array<int, 3>& c);   // 0x5330a0
// colour: table 0 of the palette (RGB555 → index, 0x62b6d0)
std::vector<int32_t> nav_sector_table(const std::array<int, 3>& quadrant, const std::vector<NavKnown>& known, uint8_t (*colour)(int rgb555, const void* ctx), const void* ctx);

// 0x53a060 with 0x53a230 (Liang-Barsky against the cube ±d, values as float): d = b − a, start values t0 = 0, t1 = d (not 1);
// per axis (−d_k, a_k − d) and (d_k, −(a_k + d)). false = rejected; then t1 < 1 → b = a + t1·d, t0 > 0 → a = a + t0·d
bool nav_clip_segment(std::array<float, 3>& a, std::array<float, 3>& b, float d);
// 0x539dc0: position of the cell (quadrant q, sector s) relative to the map cursor (quadrant cq, sector cs) with map size d:
// ((q − cq) · d · 2 + (s − cs)) · d · 2 per axis ([0x5a8118] = 2, x87 extended, stored as float)
std::array<float, 3> nav_system_cell_offset(const std::array<int, 3>& q, const std::array<int, 3>& s, const std::array<int, 3>& cq,
                                            const std::array<int, 3>& cs, float d);

constexpr double cell_of(const NavPos& p, int axis) { return double((p[size_t(axis)] * 16 + p[size_t(3 + axis)]) * 16 + p[size_t(6 + axis)]); }

} // namespace sfa::engine
