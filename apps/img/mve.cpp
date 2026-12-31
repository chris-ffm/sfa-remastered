// Shows/checks MVE videos: sfa-mve <video.mve> <out.png> [frame [sound.wav]]
#include "formats/mve.hpp"
#include "formats/image.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace sfa::formats;

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: sfa-mve <video.mve> <out.png> [frame]\n"); return 2; }
    try {
        Mve m = read_mve(read_file(argv[1]));
        Mve::Player pl(m);
        const int want = argc > 3 ? std::atoi(argv[3]) : 0;
        int n = 0;
        std::vector<int16_t> snd;
        while (pl.next()) {
            if (n == want) { { auto png = write_png(to_rgba(pl.image(), nullptr, -1)); FILE* f = std::fopen(argv[2], "wb"); if (f) { std::fwrite(png.data(), 1, png.size(), f); std::fclose(f); } } }
            ++n;
            snd.insert(snd.end(), pl.audio().begin(), pl.audio().end());
        }
        if (argc > 4 && !snd.empty()) {
            FILE* f = std::fopen(argv[4], "wb");
            if (f) {
                const uint32_t bytes = uint32_t(snd.size() * 2), rate = uint32_t(pl.audio_rate()), ch = uint32_t(pl.audio_channels());
                const uint16_t one = 1, bits = 16, ba = uint16_t(ch * 2); const uint32_t sixteen = 16, br = rate * ch * 2, riff = 36 + bytes;
                std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
                std::fwrite(&sixteen, 4, 1, f); std::fwrite(&one, 2, 1, f); const uint16_t c16 = uint16_t(ch); std::fwrite(&c16, 2, 1, f);
                std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f);
                std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f); std::fwrite(snd.data(), 2, snd.size(), f); std::fclose(f);
            }
            std::printf("sound: %u Hz, %u channels, %zu samples\n", pl.audio_rate(), pl.audio_channels(), snd.size());
        }
        std::printf("%dx%d, %d frames, %.1f ms, unknown operations: %d\n", m.width, m.height, n, m.frame_ms, pl.unknown_ops());
    } catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 1; }
}
