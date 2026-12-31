// sfa-img: PCX -> PNG   (sfa-img <in.pcx> <out.png> [palette.pal])
#include "formats/image.hpp"

#include <cstdio>

using namespace sfa::formats;

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: sfa-img <in.pcx> <out.png> [palette.pal]\n"); return 2; }
    try {
        Indexed img = read_pcx(read_file(argv[1]));
        Palette pal = img.palette;
        if (argc > 3) pal = read_pal(read_file(argv[3])).palette;
        else if (!img.has_palette) { std::fprintf(stderr, "PCX has no palette – pass a .PAL\n"); return 1; }
        write_file(argv[2], write_png(to_rgba(img, &pal)));
        std::printf("%dx%d -> %s\n", img.width, img.height, argv[2]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
