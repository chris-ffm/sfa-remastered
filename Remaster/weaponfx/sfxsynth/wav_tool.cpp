// Writes a sound as WAV: sfxsynth-wav phaser phaser.wav [rate] [soundfile.sfx]
#include "sfxsynth.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

int main(int argc, char** argv) {
    if (argc > 4) {
        std::ifstream in(argv[4], std::ios::binary);
        std::string err;
        if (!in || !sfxsynth::load(std::string(std::istreambuf_iterator<char>(in), {}), err)) { std::cerr << argv[4] << ": " << (in ? err : "not readable") << '\n'; return 1; }
    }
    const sfxsynth::Sound* s = argc > 2 ? sfxsynth::find(argv[1]) : nullptr;
    const int rate = argc > 3 ? std::atoi(argv[3]) : 44100;
    const auto pcm = s ? sfxsynth::render(*s, rate) : std::vector<int16_t>();
    if (pcm.empty()) {
        std::cerr << "usage: sfxsynth-wav SOUND FILE.wav [rate] [soundfile.sfx]\nsounds:";
        for (const auto& [name, sound] : sfxsynth::sounds()) std::cerr << ' ' << name;
        std::cerr << '\n';
        return 1;
    }
    std::ofstream f(argv[2], std::ios::binary);
    auto put = [&](uint32_t v, int bytes) { for (; bytes; --bytes, v >>= 8) f.put(char(v & 255)); };
    const auto r = uint32_t(rate), size = uint32_t(pcm.size() * 2);
    f << "RIFF"; put(36 + size, 4); f << "WAVEfmt "; put(16, 4); put(1, 2); put(1, 2); put(r, 4); put(r * 2, 4); put(2, 2); put(16, 2); f << "data"; put(size, 4);
    for (int16_t v : pcm) put(uint16_t(v), 2);
    f.close();
    return f ? 0 : 1;
}
