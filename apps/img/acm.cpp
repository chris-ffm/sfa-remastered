// Decodes a game ACM to WAV: sfa-acm <sound.acm> <out.wav>
#include "formats/acm.hpp"

#include <cstdio>
#include <cstring>

using namespace sfa::formats;

static void put32(FILE* f, uint32_t v) { std::fwrite(&v, 4, 1, f); }
static void put16(FILE* f, uint16_t v) { std::fwrite(&v, 2, 1, f); }

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: sfa-acm <sound.acm> <out.wav>\n"); return 2; }
    try {
        Pcm p = read_sfad(read_file(argv[1]));
        FILE* f = std::fopen(argv[2], "wb");
        if (!f) return 1;
        const uint32_t bytes = uint32_t(p.samples.size() * 2);
        std::fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
        put32(f, 16); put16(f, 1); put16(f, uint16_t(p.channels)); put32(f, uint32_t(p.rate));
        put32(f, uint32_t(p.rate * p.channels * 2)); put16(f, uint16_t(p.channels * 2)); put16(f, 16);
        std::fwrite("data", 1, 4, f); put32(f, bytes);
        std::fwrite(p.samples.data(), 2, p.samples.size(), f);
        std::fclose(f);
        std::printf("%d Hz, %d channels, %zu samples\n", p.rate, p.channels, p.samples.size());
    } catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 1; }
}
