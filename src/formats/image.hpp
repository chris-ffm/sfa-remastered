#pragma once
// Simple image types and readers for the formats of the original (PCX, PAL) plus PNG output.
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfa::formats {

struct FormatError : std::runtime_error { using std::runtime_error::runtime_error; };

struct Rgb { uint8_t r = 0, g = 0, b = 0; };
using Palette = std::array<Rgb, 256>;

struct Indexed {                // 8-bit image with palette
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;   // width*height
    Palette palette{};
    bool has_palette = false;
};

struct Rgba {
    int width = 0, height = 0;
    std::vector<uint8_t> data;     // RGBA8
};

// PCX version 5, 8 bits, 1 plane (palette at the end of the file after 0x0C). Note: width/height from the header (max-min+1).
Indexed read_pcx(const std::vector<uint8_t>& file);

// *.PAL of the game: 768 bytes VGA palette (6 bits per channel), then 7 tables of 32768 bytes each (RGB555 -> index/shading).
struct GamePalette {
    Palette palette{};
    std::vector<uint8_t> tables;   // 7 * 32768 + 4 bytes, unchanged
    std::array<uint8_t, 256> valid{};   // 0x6436d0: entry valid (PAL: all three raw values ≤ 0x3f, 0x54ea61–0x54ea8d)
};
GamePalette read_pal(const std::vector<uint8_t>& file);
// Colour system built at run time from an 8-bit palette (FUN_0054f430, in the main menu with the palette of main.gfx, 0x44c006):
// palette = value >> 2 (6 bits), table 0 = inverse colour map (RGB555 → index), signature "CWEN", table 1 = gradients to black/white.
// Tables 2 and 3 (0x54ed70) are not generated; taken from base (unchanged), otherwise zeros.
// keep: protected entries (mask in edx, 0x54f4c1–0x54f4dd): not selectable in table 0, palette and row in table 1 stay as in base.
GamePalette derive_palette_tables(const Palette& rgb8, const GamePalette* base = nullptr, const std::array<bool, 256>* keep = nullptr);

// Conversion of an image into the active palette (FUN_00406810): index 0 stays 0, every other index i becomes table 0 at the RGB555 of the
// image's own 8-bit colour ((r >> 3) << 10 | (g >> 3) << 5 | b >> 3).
std::array<uint8_t, 256> palette_remap(const Palette& own, const std::vector<uint8_t>& tables);

// Scale an image to w × h like FUN_005476c0: same size → copy; otherwise nearest neighbour with step (source << 16) / target
// (integer, truncated) and a 16.16 fixed-point sum from 0, separately per axis. Buttons (0x545c20) and bars (0x50b130) bring
// their images to their own size this way.
Indexed scale_indexed(const Indexed& img, int w, int h);

Rgba to_rgba(const Indexed& img, const Palette* override_palette = nullptr, int transparent_index = -1);
std::vector<uint8_t> write_png(const Rgba& img);   // uncompressed PNG file (zlib "stored")
Rgba read_png(const std::vector<uint8_t>& data);   // images made for the port (8-bit RGB/RGBA); FormatError

std::vector<uint8_t> read_file(const std::string& path);
void write_file(const std::string& path, const std::vector<uint8_t>& data);

} // namespace sfa::formats
