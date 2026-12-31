#pragma once
// Autodesk FLI/FLC (standard format, no big-endian involved here: little-endian). Yields single frames as indexed images.
#include "formats/image.hpp"

#include <vector>

namespace sfa::formats {

struct Flc {
    int width = 0, height = 0, frames = 0, speed_ms = 70;
    std::vector<uint8_t> data;   // complete file
    size_t first_frame = 0;      // offset of the first frame chunk

    // Decodes all frames in sequence (delta frames build on each other).
    class Player {
    public:
        explicit Player(const Flc& f);
        bool next();                         // next frame; false at the end (then start over with rewind())
        void rewind();
        const Indexed& image() const { return img_; }   // contains the current palette
        int index() const { return n_; }
    private:
        const Flc& f_;
        size_t pos_;
        int n_ = 0;
        Indexed img_;
        void chunk(const uint8_t* p, size_t n, uint16_t type);
    };
};

Flc read_flc(std::vector<uint8_t> file);

} // namespace sfa::formats
