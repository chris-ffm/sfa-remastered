#pragma once
// Interplay ACM sound (the .ACM files of the game): "SFAD" (big-endian) + u32 length of a preview block (1024 bytes, skipped),
// then the ACM stream (signature 0x01032897). Decoder modelled on the sound library in the executable (open 0x56ad40, fill functions 0x569ad0..0x56a4f0,
// block 0x56a680, synthesis 0x56a890/0x56a940/0x56ab60, tables 0x56a7e0).
#include "formats/image.hpp"

#include <cstdint>
#include <vector>

namespace sfa::formats {

struct Pcm {
    int channels = 1, rate = 22050;
    std::vector<int16_t> samples;   // interleaved, 16 bit
};

Pcm decode_acm_stream(const uint8_t* data, size_t size);   // starts at the signature 0x97 0x28 0x03 0x01
Pcm read_sfad(const std::vector<uint8_t>& file);           // complete .ACM file of the game

} // namespace sfa::formats
