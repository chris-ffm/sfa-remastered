#pragma once
// Interplay MVE (video, 8 bits with palette). Structure and block operations as in the video library of the executable
// (segment type at 0x56f320, block operations 0x571908..0x573250, vector tables 0x5d292c/0x5d2b2c).
// Sound is read but not decoded.
#include "formats/image.hpp"

#include <vector>

namespace sfa::formats {

struct Mve {
    std::vector<uint8_t> data;   // complete file
    int width = 0, height = 0;   // pixels (from "create video buffers")
    double frame_ms = 66.7;      // timer: rate * divider in microseconds

    class Player {
    public:
        explicit Player(const Mve& m);
        bool next();                                   // decodes up to the next "show frame"; false at the end
        const Indexed& image() const { return shown_; }
        int index() const { return n_; }
        int unknown_ops() const { return unknown_; }
        // sound (Interplay DPCM): samples since the last next(); channels/rate from "create sound buffer"
        const std::vector<int16_t>& audio() const { return audio_; }
        int audio_channels() const { return a_channels_; }
        int audio_rate() const { return a_rate_; }
        void audio_only(bool v) { audio_only_ = v; }   // do not decode video (fast sound pass)   // counter for unsupported block operations (test aid)
    private:
        const Mve& m_;
        size_t pos_ = 26;
        int n_ = 0, unknown_ = 0;
        int w_ = 0, h_ = 0;
        std::vector<uint8_t> buf_[2];                  // double buffer: page 0/1, cur_ is written to
        int cur_ = 0;
        std::vector<uint8_t> map_;
        Palette pal_{};
        Indexed shown_;
        void video(const uint8_t* p, size_t n);
        void sound(const uint8_t* p, size_t n, bool silence);
        std::vector<int16_t> audio_;
        int a_channels_ = 1, a_rate_ = 22050, a_bits_ = 16;
        bool a_compressed_ = false, audio_only_ = false;
        int16_t pred_[2] = {0, 0};
    };
};

Mve read_mve(std::vector<uint8_t> file);

// Mask for a film sprite (.MRA): header "MRA0", u16 version, u16, u32 largest frame size, u16 width, u16 height (all big-endian);
// then per frame u32 length and line by line markers (u16 BE): 0x8000|n n pixels transparent, 0x4000|n n pixels fully opaque,
// 0x0000|n followed by n alpha bytes (0..128, padded to even length). Result: per frame one alpha plane width*height (0..255).
struct Mra {
    int width = 0, height = 0;
    std::vector<std::vector<uint8_t>> frames;
};
Mra read_mra(const std::vector<uint8_t>& file);

} // namespace sfa::formats
