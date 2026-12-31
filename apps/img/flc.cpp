// sfa-flc: FLC frame as PNG (sfa-flc <anim.flc> <out.png> [frame number])
#include "formats/flc.hpp"

#include <cstdio>
#include <cstdlib>

using namespace sfa::formats;

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: sfa-flc <anim.flc> <out.png> [frame]\n"); return 2; }
    try {
        Flc f = read_flc(read_file(argv[1]));
        Flc::Player pl(f);
        int want = argc > 3 ? std::atoi(argv[3]) : 0;
        for (int i = 0; i <= want; ++i) if (!pl.next()) { std::fprintf(stderr, "only %d frames\n", i); break; }
        write_file(argv[2], write_png(to_rgba(pl.image())));
        std::printf("%dx%d, %d frames, %d ms -> frame %d\n", f.width, f.height, f.frames, f.speed_ms, pl.index() - 1);
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
}
